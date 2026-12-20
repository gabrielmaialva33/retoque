//! Compose one review without writes. Prerequisites touch app data only and must finish before `prepare`.
use super::{ComponentChange, Request, components, recommend, sm86};
use crate::{error::AppError, model::Edit};
use std::path::PathBuf;

pub fn first_run_eligible(gpus: &[retoque_data::gpu::Gpu]) -> bool {
    retoque_data::gpu::primary(gpus).is_some_and(|gpu| {
        gpu.vendor == retoque_data::gpu::Vendor::Nvidia
            && gpu
                .name
                .as_bytes()
                .windows(6)
                .any(|name| name.eq_ignore_ascii_case(b"RTX 20") || name.eq_ignore_ascii_case(b"RTX 30"))
    })
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Prerequisite {
    Sm86,
    LsfgShaders,
    NrModel,
}
impl Prerequisite {
    pub fn unavailable_key(self) -> &'static str {
        match self {
            Self::Sm86 => "sm86.download_help",
            Self::LsfgShaders => "optimize.lsfg_unavailable",
            Self::NrModel => "nr_fetch.unavailable",
        }
    }
}
#[derive(Default)]
pub struct Selection<'a> {
    pub install: Option<retoque_core::InstallOptions>,
    pub recommendations: &'a [recommend::Recommendation],
    pub component: Option<&'a components::Component>,
    pub installed_ids: &'a [String],
    pub model_edit: Option<Edit>,
    pub need_nr_model: bool,
    pub include_experimental: bool,
    pub choose_lsfg: bool,
    pub lsfg_ready: bool,
    pub lsfg_edits: Vec<Edit>,
}
pub struct Composition {
    pub request: Request,
    pub prerequisites: Vec<Prerequisite>,
    pub experimental_omitted: bool,
}
pub fn recommendations_for_optimize(
    current: &[recommend::Recommendation],
    gpu: Option<&retoque_data::gpu::Gpu>,
    facts: &recommend::GameFacts,
    has_install_inputs: bool,
) -> Vec<recommend::Recommendation> {
    let needs_install = current.iter().any(|r| r.is_primary_install_action())
        || facts.untracked
        || (!facts.installed && has_install_inputs);
    if !needs_install {
        return current.to_vec();
    }
    let mut out = if current.is_empty() {
        recommend::recommend(gpu, facts)
    } else {
        current.to_vec()
    };
    if !out.iter().any(|r| !r.is_primary_install_action()) {
        let mut post_install = facts.clone();
        post_install.installed = true;
        post_install.untracked = false;
        out.extend(recommend::recommend(gpu, &post_install));
    }
    out
}
pub fn compose(selection: Selection<'_>) -> Result<Composition, &'static str> {
    let mut request = Request::default();
    let mut prerequisites = Vec::new();
    let mut experimental_omitted = false;
    let mut lsfg_omitted = false;
    let mut need_install = false;
    let mut adopt_legacy = false;
    for rec in selection.recommendations {
        // ReShade/add-ons are always an explicit user operation, never a one-click prerequisite.
        if rec.needs
            == Some(recommend::Need::Component(
                retoque_data::components::ComponentKind::ReShade,
            ))
        {
            continue;
        }
        if rec.is_primary_install_action() {
            need_install = true;
            adopt_legacy |= rec.id == "adopt_retoque";
            continue;
        }
        if rec.confidence == recommend::Confidence::ExperimentalUnderProton && !selection.include_experimental {
            experimental_omitted = true;
            continue;
        }
        if rec.needs == Some(recommend::Need::LosslessScaling) {
            if !selection.choose_lsfg {
                lsfg_omitted = true;
                continue;
            }
            if !selection.lsfg_ready {
                prerequisites.push(Prerequisite::LsfgShaders);
            } else {
                request.edits.extend(selection.lsfg_edits.clone());
            }
            continue;
        }
        for action in &rec.actions {
            match action {
                recommend::Action::SetIni { section, key, value } => {
                    request.edits.push((section.clone(), key.clone(), value.clone()))
                }
                recommend::Action::InstallComponent(_) => {
                    if let Some(c) = selection.component {
                        request.set_component(ComponentChange::Install(c.clone()));
                    } else {
                        prerequisites.push(Prerequisite::Sm86);
                    }
                }
                recommend::Action::RemoveComponent(_) => {
                    if let Some(id) = selection.installed_ids.first() {
                        request.set_component(ComponentChange::Remove(id.clone()));
                    } else {
                        return Err("optimize.identity_missing");
                    }
                }
            }
        }
    }
    if let Some(edit) = selection.model_edit {
        request.edits.push(edit);
    } else if selection.need_nr_model {
        prerequisites.push(Prerequisite::NrModel);
    }
    // Duplicate/conflicting recommendations must never silently change the resulting setting.
    let mut values = std::collections::BTreeMap::new();
    for (section, key, value) in &request.edits {
        let k = (section.to_ascii_lowercase(), key.to_ascii_lowercase());
        if values.insert(k, value).is_some_and(|old| old != value) {
            return Err("optimize.conflict");
        }
    }
    request.edits.dedup();
    let has_post_install_work = request.component.is_some() || !request.edits.is_empty() || !prerequisites.is_empty();
    let install_wanted =
        adopt_legacy || has_post_install_work || (need_install && !experimental_omitted && !lsfg_omitted);
    if (need_install || selection.install.is_some()) && install_wanted {
        if let Some(options) = selection.install {
            request.set_install(options);
        } else if need_install {
            return Err("optimize.install_first");
        }
    }
    Ok(Composition {
        request,
        prerequisites,
        experimental_omitted,
    })
}
#[derive(Clone, Copy)]
pub enum Consent {
    Download,
    Check,
}
pub struct Pending {
    pub target: PathBuf,
    pub generation: u64,
    pub review_request: u64,
    pub request: Request,
}
pub struct CachedRecs {
    pub target: Option<PathBuf>,
    pub generation: u64,
    pub recs_ptr: usize,
    pub facts_ptr: usize,
    pub has_install_inputs: bool,
    pub combined: std::sync::Arc<Vec<recommend::Recommendation>>,
}
#[derive(Default)]
pub struct UiState {
    pub consent: Option<Consent>,
    /// The consent was offered by the app on its own (first run), so it is dismissed with "Not now".
    pub offered: bool,
    pub busy: bool,
    pub downloaded: u64,
    pub release: Option<sm86::Release>,
    pub available: bool,
    pub kit_cache: Option<PathBuf>,
    pub error: Option<AppError>,
    pub record: Option<sm86::Record>,
    pub pending: Option<Pending>,
    pub experimental_for: Option<PathBuf>,
    pub lsfg_for: Option<PathBuf>,
    pub cached_recs: Option<CachedRecs>,
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::app::*;
    use crate::autotune::{apply, prepare};
    use egui_kittest::{
        Harness,
        kittest::{NodeT as _, Queryable},
    };
    use std::{
        fs,
        sync::Arc,
        time::{Duration, Instant},
    };
    fn only_nr_profile(edits: &[(String, String, String)]) -> bool {
        !edits.is_empty()
            && edits
                .iter()
                .all(|(section, key, _)| recommend::RTX30_NR.iter().any(|(s, k, _)| s == section && k == key))
    }
    fn recs(runtime: recommend::Runtime, dlssg: bool) -> Vec<recommend::Recommendation> {
        let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
        recommend::recommend(
            Some(&gpu),
            &recommend::GameFacts {
                installed: true,
                has_dlssg: dlssg,
                runtime,
                ..Default::default()
            },
        )
    }
    /// A real install of a synthetic payload, so the game's status agrees with the facts a test sets: a status read
    /// that lands mid-test (the model download refreshes it) must not turn "Optimize" into "Install and optimize".
    fn install_retoque(root: &Path, game: &Path) {
        let payload = root.join("payload");
        fs::create_dir_all(&payload).unwrap();
        fs::write(payload.join("OptiScaler.dll"), b"MZ OptiScaler working as %s").unwrap();
        fs::write(payload.join(retoque_core::FORWARDER_NAME), b"MZ dlssnr_call_create").unwrap();
        fs::write(payload.join(retoque_core::INI_NAME), b"[DlssNr]\nEnabled=true\n").unwrap();
        let options = InstallOptions {
            game_dir: game.to_owned(),
            source_dir: payload,
            copy_nvngx: false,
            ..Default::default()
        };
        let plan = retoque_core::plan_install(&options).unwrap().into_verified().unwrap();
        retoque_core::apply(&plan, &mut |_| {}).unwrap();
    }
    fn installed_app(lang: Lang, game: &Path, ini: &[u8], component: components::Component) -> RetoqueApp {
        let mut app = crate::app_tests::shell_tests::app();
        app.lang = lang;
        // Catalog refreshes rebuild facts from the selected target and status, not the previous facts.
        let status = retoque_core::status(game).unwrap();
        let entry = Game {
            id: "synthetic".into(),
            name: "Synthetic".into(),
            store: Store::Manual,
            install_dir: game.into(),
            runtime: Runtime::Windows,
            targets: vec![retoque_discovery::TargetDir {
                path: game.into(),
                executables: vec!["game.exe".into()],
                score: 1,
                dlss: vec!["nvngx_dlssg.dll".into()],
                has_receipt: status.receipt.is_some(),
                proxies_present: status.optiscaler_proxies.clone(),
                sm86_proxies: vec![],
                loaders: vec![],
            }],
            registered: true,
            dlss_anywhere: vec![],
        };
        app.selected = Some(entry.id.clone());
        app.library_state.games.push(entry);
        app.view.target = Some(game.into());
        app.view.status = Some(Ok(status));
        app.view.ini = Some(Ok(Some(Ini::parse(ini))));
        app.tuning.catalog = Some(Ok(vec![component]));
        app.tuning.installed = Some(Ok(vec![]));
        app.tuning.gpus = Some(retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288"));
        let gpu = app.tuning.gpus.as_deref().and_then(retoque_data::gpu::primary);
        let facts = app.autotune_game_facts();
        app.view.intelligence.recommendations = Arc::new(recommend::recommend(gpu, &facts));
        app.view.intelligence.facts = Arc::new(facts);
        app
    }
    /// Every file under the install's state folder, with its bytes.
    fn state_files(game: &Path) -> Vec<(PathBuf, Vec<u8>)> {
        let mut out = Vec::new();
        let mut dirs = vec![game.join(retoque_core::STATE_DIR)];
        while let Some(dir) = dirs.pop() {
            for entry in fs::read_dir(&dir).into_iter().flatten().flatten() {
                let path = entry.path();
                if path.is_dir() {
                    dirs.push(path);
                } else {
                    out.push((path.clone(), fs::read(&path).unwrap()));
                }
            }
        }
        out.sort();
        out
    }
    fn component(root: &Path) -> components::Component {
        let source = root.join("source");
        for file in [
            "version.dll",
            "dlssg_sm86.ini",
            "dlssg_sm86/backend/sm86_backend.dll",
            "dlssg_sm86/kernels/fg_kernels.dll",
            "dlssg_sm86/runtime/nvngx_dlssg.dll",
            "dlssg_sm86/xefg/xefg_kernels.dll",
        ] {
            let path = source.join(file);
            fs::create_dir_all(path.parent().unwrap()).unwrap();
            fs::write(path, b"MZ synthetic dlssg_sm86").unwrap();
        }
        components::ComponentCatalog::open(Some(&root.join("catalog")))
            .unwrap()
            .import_dir(&source, None)
            .unwrap()
    }
    #[test]
    fn first_run_is_only_for_one_detected_rtx_20_or_30() {
        for (name, cap, expected) in [
            ("RTX 2060", "7.5", true),
            ("RTX 3060", "8.6", true),
            ("GTX 1660", "7.5", false),
            ("RTX 4090", "8.9", false),
            ("A100", "8.0", false),
        ] {
            let gpus = retoque_data::gpu::parse_nvidia_smi_csv(&format!("{name},{cap},1,12288"));
            assert_eq!(first_run_eligible(&gpus), expected);
            assert!(!first_run_eligible(&[gpus[0].clone(), gpus[0].clone()]));
        }
        assert!(!first_run_eligible(&[]));
    }

    #[test]
    fn composition_resolves_one_request_or_explicit_prerequisites() {
        let native = recs(recommend::Runtime::Windows, true);
        let result = compose(Selection {
            recommendations: &native,
            ..Default::default()
        })
        .unwrap();
        assert_eq!(result.prerequisites, [Prerequisite::Sm86]);
        let proton = recs(recommend::Runtime::Proton, true);
        let result = compose(Selection {
            recommendations: &proton,
            ..Default::default()
        })
        .unwrap();
        // Experimental sm86 is left out under Proton; the RTX 30 Neural Rendering profile is not experimental.
        assert!(result.request.component.is_none() && result.prerequisites.is_empty());
        assert!(only_nr_profile(&result.request.edits), "{:?}", result.request.edits);
        assert!(result.experimental_omitted);
        assert_eq!(
            compose(Selection {
                recommendations: &proton,
                include_experimental: true,
                ..Default::default()
            })
            .unwrap()
            .prerequisites,
            [Prerequisite::Sm86]
        );
        let lsfg = recs(recommend::Runtime::Windows, false);
        assert!(only_nr_profile(
            &compose(Selection {
                recommendations: &lsfg,
                ..Default::default()
            })
            .unwrap()
            .request
            .edits
        ));
        assert_eq!(
            compose(Selection {
                recommendations: &lsfg,
                choose_lsfg: true,
                ..Default::default()
            })
            .unwrap()
            .prerequisites,
            [Prerequisite::LsfgShaders]
        );
        let edits = recommend::lsfg_edits(2, Some(Path::new("/synthetic/LS")), false);
        let c = compose(Selection {
            recommendations: &lsfg,
            choose_lsfg: true,
            lsfg_ready: true,
            lsfg_edits: edits.clone(),
            ..Default::default()
        })
        .unwrap();
        assert!(c.prerequisites.is_empty());
        assert_eq!(c.request.edits[..edits.len()], edits[..]);
        assert!(only_nr_profile(&c.request.edits[edits.len()..]));
        assert_eq!(
            compose(Selection {
                need_nr_model: true,
                ..Default::default()
            })
            .unwrap()
            .prerequisites,
            [Prerequisite::NrModel]
        );
    }
    #[test]
    fn sm86_rr_recommendation_composes_into_the_same_review() {
        let recs = recommend::recommend(
            None,
            &recommend::GameFacts {
                installed: true,
                sm86_installed: true,
                has_dlssd: true,
                ..Default::default()
            },
        );
        let composed = compose(Selection {
            recommendations: &recs,
            ..Default::default()
        })
        .unwrap();
        assert!(composed.prerequisites.is_empty());
        assert_eq!(
            composed.request.edits,
            [("DlssNr".into(), "ApplyAfterRR".into(), "true".into())]
        );
    }

    #[test]
    fn combined_component_settings_and_model_do_not_write_until_confirmed() {
        let temp = tempfile::tempdir().unwrap();
        let c = component(temp.path());
        let game = temp.path().join("game");
        fs::create_dir(&game).unwrap();
        let before = b"; unchanged\r\n[LSFG]\r\nEnabled=true\r\n[DlssNr]\r\nModelFile=old.dll\r\n";
        fs::write(game.join("OptiScaler.ini"), before).unwrap();
        let recs = recs(recommend::Runtime::Windows, true);
        let composed = compose(Selection {
            recommendations: &recs,
            component: Some(&c),
            model_edit: Some(("DlssNr".into(), "ModelFile".into(), "synthetic.dll".into())),
            ..Default::default()
        })
        .unwrap();
        let prepared = prepare(&game, composed.request).unwrap();
        assert_eq!(prepared.plans.len(), 2);
        assert_eq!(fs::read(game.join("OptiScaler.ini")).unwrap(), before);
        assert!(!game.join("version.dll").exists());
        assert!(!game.join(".retoque").exists());
        apply(&prepared, &mut |_| {}).unwrap();
        let ini = retoque_core::ini::Ini::parse(&fs::read(game.join("OptiScaler.ini")).unwrap());
        assert_eq!(ini.get("LSFG", "Enabled"), Some("false"));
        assert_eq!(ini.get("DlssNr", "ModelFile"), Some("synthetic.dll"));
        assert!(game.join("version.dll").is_file());
    }
    #[test]
    fn automatic_button_opens_one_read_only_review_in_both_languages() {
        for lang in [Lang::En, Lang::Pt] {
            let temp = tempfile::tempdir().unwrap();
            let component = component(temp.path());
            let game = temp.path().join("game");
            fs::create_dir(&game).unwrap();
            install_retoque(temp.path(), &game);
            let state_before = state_files(&game);
            let before = b"[LSFG]\nEnabled=true\n[DlssNr]\nModelFile=old.dll\n";
            fs::write(game.join("OptiScaler.ini"), before).unwrap();
            let mut app = installed_app(lang, &game, before, component);
            app.view.inspection = Some(ModelInspection {
                compatibility: retoque_data::model_compat::ModelCompatibility {
                    known: true,
                    archs: vec![120],
                },
                ..Default::default()
            });
            app.catalog = Some(Ok(vec![Model {
                sha256: "synthetic".into(),
                version: None,
                size: 2,
                label: "Synthetic".into(),
                path: temp.path().join("model.dll"),
                compatibility: retoque_data::model_compat::ModelCompatibility {
                    known: true,
                    archs: vec![86],
                },
            }]));
            let mut h = Harness::builder().with_size([900., 900.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.context = ui.ctx().clone();
                    app.receive();
                    app.optimize_controls(ui);
                },
                app,
            );
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
            assert_eq!(r.plans.len(), 2);
            assert!(r.allowed());
            let action = t(lang, "shell.optimize").trim_end_matches('…');
            assert_eq!(r.title, format!("{action} · Synthetic"));
            assert!(
                r.plans
                    .iter()
                    .flat_map(|p| p.steps())
                    .any(|s| matches!(s,retoque_core::Step::SetIni {key,..} if key == "ModelFile"))
            );
            assert_eq!(fs::read(game.join("OptiScaler.ini")).unwrap(), before);
            assert!(!game.join("version.dll").exists());
            assert_eq!(
                state_files(&game),
                state_before,
                "a review writes nothing to the install's state"
            );
        }
    }
    #[test]
    fn startup_never_opens_the_sm86_offer_or_contacts_the_network() {
        for lang in [Lang::En, Lang::Pt] {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.tuning.gpus = Some(retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288"));
            app.tuning.catalog = Some(Ok(vec![]));
            let mut h = Harness::builder().with_size([1000., 800.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.sm86_dialog(ui.ctx());
                },
                app,
            );
            h.run_steps(3);
            assert!(h.query_by_label(t(lang, "sm86.consent_title")).is_none());
            assert!(h.state().tuning.sm86.consent.is_none());
            assert!(!h.state().jobs.busy());
        }
    }
    #[cfg(not(windows))]
    #[test]
    fn optimize_prerequisite_fetches_nr_model_in_app_data_then_opens_single_review_in_both_languages() {
        use crate::tabs::model::{NrConsent, synthetic_model_fixture_for_optimize};
        for lang in [Lang::En, Lang::Pt] {
            let temp = tempfile::tempdir().unwrap();
            let component = component(temp.path());
            let game = temp.path().join("game");
            fs::create_dir(&game).unwrap();
            install_retoque(temp.path(), &game);
            let before = b"[LSFG]\nEnabled=true\n[DlssNr]\nEnabled=true\nModelFile=auto\n";
            fs::write(game.join("OptiScaler.ini"), before).unwrap();
            let (entry, fetcher) = synthetic_model_fixture_for_optimize();
            let mut app = installed_app(lang, &game, before, component);
            // Model missing beside the game and empty local catalog: Prerequisite::NrModel must run first.
            app.view.inspection = Some(ModelInspection {
                path: Some(game.join("nvngx_dlssnr.dll")),
                present: false,
                ..Default::default()
            });
            app.catalog = Some(Ok(vec![]));
            app.nr_fetch.entries = vec![entry];
            app.nr_fetch.catalog_root = Some(temp.path().join("nr-catalog"));
            app.nr_fetch.fetcher = Some(fetcher);
            let mut h = Harness::builder().with_size([900., 900.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.context = ui.ctx().clone();
                    app.receive();
                    app.optimize_controls(ui);
                    app.nr_fetch_dialog(ui.ctx());
                },
                app,
            );
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            assert!(matches!(h.state().nr_fetch.consent, Some(NrConsent::Download(_))));
            assert!(h.state().review.is_none());
            // The catalog snapshot can refresh the facts before the download completion resumes Optimize.
            h.state_mut().refresh_intelligence();
            assert_eq!(h.state().optimize_action_key(), "shell.optimize");
            assert!(h.state().view.intelligence.facts.has_dlssg);
            h.get_by_label(t(lang, "nr_fetch.consent_title"));
            h.get_by_role_and_label(egui::Role::Button, &h.state().nr_fetch.download_label(lang))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
            assert_eq!(r.plans.len(), 2);
            assert!(r.allowed());
            let action = t(lang, "shell.optimize").trim_end_matches('…');
            assert_eq!(r.title, format!("{action} · Synthetic"));
            assert!(
                r.plans
                    .iter()
                    .flat_map(|p| p.steps())
                    .any(|s| matches!(s, retoque_core::Step::SetIni { key, .. } if key == "ModelFile"))
            );
            assert_eq!(fs::read(game.join("OptiScaler.ini")).unwrap(), before);
            assert!(!game.join("version.dll").exists());
        }
    }
    fn payload_dir(root: &Path) -> PathBuf {
        let dir = root.join("payload");
        fs::create_dir_all(&dir).unwrap();
        fs::write(
            dir.join("OptiScaler.dll"),
            b"MZ OptiScaler working as new synthetic payload",
        )
        .unwrap();
        fs::write(
            dir.join("nvngx.dll_dlssnr.dll"),
            b"MZ dlssnr_call_ new synthetic forwarder",
        )
        .unwrap();
        fs::write(
            dir.join("OptiScaler.ini"),
            b"; payload ini\r\n[LSFG]\r\nEnabled=true\r\n[DlssNr]\r\nEnabled=false\r\nModelFile=auto\r\n",
        )
        .unwrap();
        dir
    }
    #[test]
    fn legacy_install_with_sm86_and_model_produces_one_review_applies_in_order_and_recovers_in_both_languages() {
        for lang in [Lang::En, Lang::Pt] {
            let temp = tempfile::tempdir().unwrap();
            let payload = payload_dir(temp.path());
            let component = component(temp.path());
            let game = temp.path().join("mortal-shell-ii");
            fs::create_dir(&game).unwrap();
            let old_proxy = b"MZ OptiScaler working as legacy script proxy";
            let old_fwd = b"MZ dlssnr_call_ legacy script forwarder";
            let before_ini =
                b"; legacy\r\n[LSFG]\r\nEnabled=true\r\n[DlssNr]\r\nEnabled=false\r\nModelFile=old.dll\r\n";
            fs::write(game.join("dxgi.dll"), old_proxy).unwrap();
            fs::write(game.join("nvngx.dll_dlssnr.dll"), old_fwd).unwrap();
            fs::write(game.join("OptiScaler.ini"), before_ini).unwrap();

            let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
            let facts = recommend::GameFacts {
                installed: true,
                untracked: true,
                proxy: Some("dxgi.dll".into()),
                has_dlss: true,
                has_dlssg: true,
                runtime: recommend::Runtime::Windows,
                ..Default::default()
            };
            let initial_recs = recommend::recommend(Some(&gpu), &facts);
            assert_eq!(initial_recs.len(), 1);
            assert_eq!(initial_recs[0].id, "adopt_retoque");

            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.payload = Some(payload.clone());
            app.view.target = Some(game.clone());
            app.view.options.proxy = "dxgi.dll".into();
            app.view.options.enable_nr = true;
            app.view.options.copy_nvngx = false;
            app.view.status = Some(Ok(retoque_core::status(&game).unwrap()));
            app.view.ini = Some(Ok(Some(retoque_core::ini::Ini::parse(before_ini))));
            app.view.intelligence.facts = Arc::new(facts);
            app.view.intelligence.recommendations = Arc::new(initial_recs);
            app.tuning.catalog = Some(Ok(vec![component.clone()]));
            app.tuning.installed = Some(Ok(vec![]));
            app.tuning.gpus = Some(vec![gpu]);
            app.view.inspection = Some(ModelInspection {
                compatibility: retoque_data::model_compat::ModelCompatibility {
                    known: true,
                    archs: vec![120],
                },
                ..Default::default()
            });
            app.catalog = Some(Ok(vec![Model {
                sha256: "synthetic".into(),
                version: None,
                size: 2,
                label: "Synthetic".into(),
                path: temp.path().join("model.dll"),
                compatibility: retoque_data::model_compat::ModelCompatibility {
                    known: true,
                    archs: vec![86],
                },
            }]));

            let mut h = Harness::builder().with_size([900., 900.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.context = ui.ctx().clone();
                    app.receive();
                    app.optimize_controls(ui);
                },
                app,
            );
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
            assert_eq!(r.plans.len(), 3, "expected install first, then sm86, then settings");
            assert!(r.allowed());
            assert_eq!(r.title, t(lang, "shell.register_optimize").trim_end_matches('…'));
            // Plan 0: Retoque registration/install plan with backups of the legacy proxy and forwarder.
            assert!(
                r.plans[0]
                    .steps()
                    .iter()
                    .any(|s| matches!(s, retoque_core::Step::Backup { path, .. } if path == "dxgi.dll"))
            );
            assert!(
                r.plans[0]
                    .steps()
                    .iter()
                    .any(|s| matches!(s, retoque_core::Step::Backup { path, .. } if path == "nvngx.dll_dlssnr.dll"))
            );
            // Plan 1: sm86 component install plan.
            assert!(
                r.plans[1]
                    .steps()
                    .iter()
                    .any(|s| matches!(s, retoque_core::Step::Copy { to, .. } if to == "version.dll"))
            );
            // Plan 2: post-install settings & NR model plan.
            assert!(
                r.plans[2]
                    .steps()
                    .iter()
                    .any(|s| matches!(s, retoque_core::Step::SetIni { key, .. } if key == "ModelFile"))
            );
            // Nothing written before confirmation.
            assert_eq!(fs::read(game.join("dxgi.dll")).unwrap(), old_proxy);
            assert_eq!(fs::read(game.join("nvngx.dll_dlssnr.dll")).unwrap(), old_fwd);
            assert_eq!(fs::read(game.join("OptiScaler.ini")).unwrap(), before_ini);
            assert!(!game.join("version.dll").exists());
            assert!(!game.join(".retoque").exists());

            // Verify applied order on the synthetic game: install first, then sm86, then settings.
            let ReviewKind::Autotune(ref req) = r.kind else {
                panic!("expected compound review");
            };
            let prepared = crate::autotune::Prepared {
                target: game.clone(),
                request: (**req).clone(),
                plans: r.plans.clone(),
                groups: r.groups.clone(),
            };
            let n0 = prepared.plans[0].steps().len();
            let n1 = prepared.plans[1].steps().len();
            let n2 = prepared.plans[2].steps().len();
            let mut applied_steps = Vec::new();
            apply(&prepared, &mut |done| {
                assert_eq!(done.index, applied_steps.len());
                assert_eq!(done.total, n0 + n1 + n2);
                if done.index == n0 {
                    // Right when plan 1 starts, plan 0 (install) must already have written the receipt and proxy,
                    // while version.dll from plan 1 is not copied yet.
                    assert!(game.join(".retoque/receipt.txt").is_file());
                    assert_eq!(
                        fs::read(game.join("dxgi.dll")).unwrap(),
                        fs::read(payload.join("OptiScaler.dll")).unwrap()
                    );
                    assert!(!game.join("version.dll").exists());
                }
                if done.index == n0 + n1 {
                    // Right when plan 2 (settings) starts, plan 1 (sm86) must already have written version.dll,
                    // while ModelFile is still old.dll.
                    assert!(game.join("version.dll").is_file());
                    let ini = retoque_core::ini::Ini::parse(&fs::read(game.join("OptiScaler.ini")).unwrap());
                    assert_eq!(ini.get("DlssNr", "ModelFile"), Some("old.dll"));
                }
                applied_steps.push(done.step);
            })
            .unwrap();
            assert_eq!(applied_steps.len(), n0 + n1 + n2);
            let status = retoque_core::status(&game).unwrap();
            let receipt = status.receipt.expect("v1 receipt written");
            assert_eq!(receipt.status, retoque_core::receipt::ReceiptStatus::Complete);
            assert_eq!(retoque_core::installed_components(&game).unwrap(), vec![component.id]);
            let ini = retoque_core::ini::Ini::parse(&fs::read(game.join("OptiScaler.ini")).unwrap());
            assert_eq!(ini.get("DlssNr", "Enabled"), Some("true"));
            assert_eq!(ini.get("LSFG", "Enabled"), Some("false"));
            assert!(ini.get("DlssNr", "ModelFile").unwrap().contains("model.dll"));
        }
    }
    #[test]
    fn uninstalled_game_plans_settings_against_post_install_ini_and_mid_apply_failure_is_recoverable() {
        let temp = tempfile::tempdir().unwrap();
        let payload = payload_dir(temp.path());
        let c = component(temp.path());
        let game = temp.path().join("uninstalled-game");
        fs::create_dir(&game).unwrap();
        let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
        let facts = recommend::GameFacts {
            installed: false,
            untracked: false,
            has_dlss: true,
            has_dlssg: true,
            runtime: recommend::Runtime::Windows,
            ..Default::default()
        };
        let recs = recommendations_for_optimize(&recommend::recommend(Some(&gpu), &facts), Some(&gpu), &facts, true);
        let composed = compose(Selection {
            install: Some(retoque_core::InstallOptions {
                game_dir: game.clone(),
                proxy: "dxgi.dll".into(),
                source_dir: payload.clone(),
                enable_nr: true,
                copy_nvngx: false,
                ..Default::default()
            }),
            recommendations: &recs,
            component: Some(&c),
            model_edit: Some(("DlssNr".into(), "ModelFile".into(), "synthetic.dll".into())),
            ..Default::default()
        })
        .unwrap();
        // OptiScaler.ini does not exist in `game` yet; prepare must still seal all 3 plans cleanly.
        assert!(!game.join("OptiScaler.ini").exists());
        let prepared = prepare(&game, composed.request).unwrap();
        assert_eq!(prepared.plans.len(), 3);
        assert!(prepared.plans.iter().all(|p| p.refusals().is_empty()));
        assert!(!game.join("OptiScaler.ini").exists());
        assert!(!game.join(".retoque").exists());

        // Inject a failure in the middle of plan 1 (after plan 0 completed and plan 1 wrote its first step,
        // before plan 1 finishes or plan 2 starts) and verify the partial receipt state is recoverable.
        let n0 = prepared.plans[0].steps().len();
        let err = apply(&prepared, &mut |done| {
            if done.index == n0 {
                let conflict = game.join("dlssg_sm86/xefg");
                fs::create_dir_all(&conflict).unwrap();
                fs::write(conflict.join("xefg_kernels.dll"), b"MZ unexpected foreign file").unwrap();
            }
        })
        .unwrap_err();
        assert_eq!(err.completed, 1);
        let status = retoque_core::status(&game).unwrap();
        let partial_receipt = status.receipt.expect("partial v1 receipt preserved");
        assert_eq!(partial_receipt.status, retoque_core::receipt::ReceiptStatus::Partial);
        let ini = retoque_core::ini::Ini::parse(&fs::read(game.join("OptiScaler.ini")).unwrap());
        assert_eq!(ini.get("DlssNr", "ModelFile"), Some("auto"));
        fs::remove_dir_all(game.join("dlssg_sm86")).unwrap();
        let uninstall = retoque_core::plan_uninstall(&game).unwrap();
        assert!(uninstall.refusals().is_empty());
        retoque_core::apply(&uninstall.into_verified().unwrap(), &mut |_| {}).unwrap();
        assert!(!game.join(".retoque/receipt.txt").exists());
    }
    #[test]
    fn uninstalled_game_settings_are_never_planned_against_the_payload_folder() {
        // On Windows the app runs from the payload folder: a plan aimed there is refused as "in use" by the running-file
        // check (Rafael's RTX 3060, 2026-11-10, Grounded 2), and could only ever describe the payload's own INI.
        let temp = tempfile::tempdir().unwrap();
        let payload = payload_dir(temp.path());
        let payload_ini = fs::read(payload.join("OptiScaler.ini")).unwrap();
        let c = component(temp.path());
        let game = temp.path().join("fresh-game");
        fs::create_dir(&game).unwrap();
        let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
        let facts = recommend::GameFacts {
            installed: false,
            has_dlss: true,
            has_dlssg: true,
            runtime: recommend::Runtime::Windows,
            ..Default::default()
        };
        let recs = recommendations_for_optimize(&recommend::recommend(Some(&gpu), &facts), Some(&gpu), &facts, true);
        let composed = compose(Selection {
            install: Some(retoque_core::InstallOptions {
                game_dir: game.clone(),
                proxy: "dxgi.dll".into(),
                source_dir: payload.clone(),
                enable_nr: true,
                copy_nvngx: false,
                ..Default::default()
            }),
            recommendations: &recs,
            component: Some(&c),
            model_edit: Some(("DlssNr".into(), "ModelFile".into(), "synthetic.dll".into())),
            ..Default::default()
        })
        .unwrap();
        let prepared = prepare(&game, composed.request).unwrap();
        let canonical_payload = payload.canonicalize().unwrap();
        for plan in &prepared.plans {
            assert!(plan.refusals().is_empty(), "{:?}", plan.refusals());
            assert!(
                !plan.game_dir().starts_with(&payload) && !plan.game_dir().starts_with(&canonical_payload),
                "a plan is aimed at the payload folder: {}",
                plan.game_dir().display()
            );
        }
        apply(&prepared, &mut |_| {}).unwrap();
        let ini = retoque_core::ini::Ini::parse(&fs::read(game.join("OptiScaler.ini")).unwrap());
        assert_eq!(ini.get("DlssNr", "ModelFile"), Some("synthetic.dll"));
        assert_eq!(ini.get("DlssNr", "Enabled"), Some("true"));
        assert_eq!(
            fs::read(payload.join("OptiScaler.ini")).unwrap(),
            payload_ini,
            "payload INI changed"
        );
    }
    #[test]
    fn foreign_proxy_refusal_in_install_plan_is_shown_and_blocks_whole_review_in_both_languages() {
        for lang in [Lang::En, Lang::Pt] {
            let temp = tempfile::tempdir().unwrap();
            let payload = payload_dir(temp.path());
            let component = component(temp.path());
            let game = temp.path().join("foreign-proxy-game");
            fs::create_dir(&game).unwrap();
            let foreign_bytes = b"MZ unknown foreign proxy dll";
            fs::write(game.join("dxgi.dll"), foreign_bytes).unwrap();

            let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
            let facts = recommend::GameFacts {
                installed: false,
                untracked: false,
                has_dlss: true,
                has_dlssg: true,
                runtime: recommend::Runtime::Windows,
                ..Default::default()
            };
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.payload = Some(payload);
            app.view.target = Some(game.clone());
            app.view.options.proxy = "dxgi.dll".into();
            app.view.options.enable_nr = true;
            app.view.options.copy_nvngx = false;
            app.view.status = Some(Ok(retoque_core::status(&game).unwrap()));
            app.view.intelligence.facts = Arc::new(facts.clone());
            app.view.intelligence.recommendations = Arc::new(recommend::recommend(Some(&gpu), &facts));
            app.tuning.catalog = Some(Ok(vec![component]));
            app.tuning.installed = Some(Ok(vec![]));
            app.tuning.gpus = Some(vec![gpu]);

            let mut h = Harness::builder().with_size([1000., 900.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.context = ui.ctx().clone();
                    app.receive();
                    app.optimize_controls(ui);
                    app.review_sheet(ui.ctx());
                    app.handle_commands();
                },
                app,
            );
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            h.run_steps(3);
            let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
            assert!(!r.allowed(), "foreign proxy refusal must block the whole review");
            assert!(
                r.plans[0].refusals().iter().any(
                    |refusal| matches!(refusal, retoque_core::Refusal::Foreign { path, .. } if path == "dxgi.dll")
                )
            );
            assert!(h.query_by_label_contains(t(lang, "ref.foreign")).is_some());
            // The review is titled and confirmed with the clicked action's verb; a refusal keeps that confirm in
            // place, disabled, so the review does not change shape under it.
            assert_eq!(r.title, t(lang, "shell.install_optimize").trim_end_matches('…'));
            let confirm = h.get_by_role_and_label(egui::Role::Button, &r.title);
            assert!(confirm.accesskit_node().is_disabled());
            assert_eq!(fs::read(game.join("dxgi.dll")).unwrap(), foreign_bytes);
            assert!(!game.join(".retoque").exists());
        }
    }
    #[test]
    fn proton_sm86_stays_opt_in_experimental_and_cached_recommendations_do_not_allocate_per_frame() {
        for lang in [Lang::En, Lang::Pt] {
            let temp = tempfile::tempdir().unwrap();
            let payload = payload_dir(temp.path());
            let component = component(temp.path());
            let game = temp.path().join("proton-legacy-game");
            fs::create_dir(&game).unwrap();
            fs::write(game.join("dxgi.dll"), b"MZ OptiScaler working as legacy proxy").unwrap();
            fs::write(game.join("nvngx.dll_dlssnr.dll"), b"MZ dlssnr_call_ legacy forwarder").unwrap();
            fs::write(game.join("OptiScaler.ini"), b"[LSFG]\nEnabled=true\n").unwrap();

            let gpu = retoque_data::gpu::parse_nvidia_smi_csv("RTX 3060,8.6,1,12288").remove(0);
            let facts = recommend::GameFacts {
                installed: false,
                untracked: false,
                has_dlss: true,
                has_dlssg: true,
                runtime: recommend::Runtime::Proton,
                ..Default::default()
            };
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.payload = Some(payload);
            app.view.target = Some(game.clone());
            app.view.options.proxy = "dxgi.dll".into();
            app.view.options.enable_nr = true;
            app.view.options.copy_nvngx = false;
            app.view.status = Some(Ok(retoque_core::status(&game).unwrap()));
            app.view.intelligence.facts = Arc::new(facts.clone());
            app.view.intelligence.recommendations = Arc::new(recommend::recommend(Some(&gpu), &facts));
            app.tuning.catalog = Some(Ok(vec![component]));
            app.tuning.installed = Some(Ok(vec![]));
            app.tuning.gpus = Some(vec![gpu.clone()]);

            // Warm cache once, then verify repeated calls allocate 0 times on the UI thread.
            let _ = app.optimize_recommendations();
            let allocations =
                crate::app_tests::measurements::measure("cached optimize_recommendations access", 1000, || {
                    std::hint::black_box(app.optimize_recommendations());
                });
            assert_eq!(
                allocations, 0,
                "cached optimize_recommendations must not allocate per frame"
            );

            let mut h = Harness::builder().with_size([1000., 900.]).build_ui_state(
                |ui, app: &mut RetoqueApp| {
                    app.context = ui.ctx().clone();
                    app.receive();
                    app.optimize_controls(ui);
                },
                app,
            );
            // Without opting in, experimental Proton sm86 is omitted on an uninstalled game: the review installs
            // Retoque alone ("Install and optimize" always installs) and says what was left out.
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            {
                // Retoque, then the RTX 30 Neural Rendering profile; nothing of sm86 without opting in.
                let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
                assert_eq!(r.plans.len(), 2);
                for plan in &r.plans {
                    for step in plan.steps() {
                        assert!(!matches!(step, retoque_core::Step::Copy { to, .. } if to.starts_with("dlssg_sm86")));
                        assert!(!matches!(step, retoque_core::Step::SetIni { section, .. }
                            if section == "DLSSG" || section == "FrameGen"));
                    }
                }
            }
            assert_eq!(
                h.state().tuning.sm86.error.as_ref().map(|e| e.to_string()).as_deref(),
                Some(t(lang, "optimize.experimental_omitted"))
            );
            // Closing the review: the app reloads the game's facts; the harness restores the same ones.
            h.state_mut().review = None;
            h.state_mut().view.intelligence.facts = Arc::new(facts.clone());
            h.state_mut().view.intelligence.recommendations = Arc::new(recommend::recommend(Some(&gpu), &facts));
            h.run_steps(2);

            // Opting in via the checkbox includes install + sm86 + settings in one review.
            h.get_by_label(t(lang, "optimize.experimental")).click();
            h.run_steps(2);
            h.get_by_role_and_label(egui::Role::Button, t(lang, "optimize.review"))
                .click();
            h.run_steps(3);
            let deadline = Instant::now() + Duration::from_secs(30);
            while h.state().review.is_none() {
                h.state_mut().receive();
                assert!(Instant::now() < deadline);
                std::thread::yield_now();
            }
            let r = h.state().review.as_ref().unwrap().as_ref().unwrap();
            assert_eq!(r.plans.len(), 3);
            assert!(r.allowed());
        }
    }
}
