//! Automatic, cancellable preparation in app data; game settings always use the reviewed Plan flow.
use crate::app::*;
use crate::autotune::{
    Request,
    lsfg::LsfgReadiness,
    recommend::{self, GameFacts},
};
use retoque_data::lsfg_prepare as prepare;
use std::sync::{
    Arc,
    atomic::{AtomicBool, Ordering},
};
#[derive(Default)]
pub(crate) struct State {
    source: Option<PathBuf>,
    mirror_recovery: bool,
    request: u64,
    running: bool,
    download_consent: bool,
    /// The compiler download is being asked for (consent dialog open).
    pub(crate) asking: bool,
    asking_bundle: bool,
    bundle_download: bool,
    downloaded: u64,
    cancel: Arc<AtomicBool>,
    progress: Option<prepare::Progress>,
    result: Option<prepare::Result<prepare::PreparedCache>>,
    /// "Optimize automatically" waiting for these shaders: the game and the facts generation it was asked for.
    pub(crate) then_optimize: Option<(PathBuf, u64)>,
}
impl State {
    pub(crate) fn running(&self) -> bool {
        self.running
    }
    /// The preparation job never reported (it could not start or stopped unexpectedly): stop waiting for it.
    pub(crate) fn failed(&mut self, message: String) {
        self.running = false;
        self.bundle_download = false;
        self.progress = None;
        self.then_optimize = None;
        self.result = Some(Err(prepare::Error::Failed(message)));
    }
}
impl Drop for State {
    fn drop(&mut self) {
        self.cancel.store(true, Ordering::Relaxed);
    }
}
pub enum Event {
    Progress {
        request: u64,
        progress: prepare::Progress,
    },
    Finished {
        request: u64,
        result: prepare::Result<prepare::PreparedCache>,
    },
    BundleProgress {
        request: u64,
        bytes: u64,
    },
    BundleFinished {
        request: u64,
        result: prepare::Result<retoque_data::lsfg_bundle::Downloaded>,
    },
}
impl RetoqueApp {
    fn lsfg_source(&self) -> Option<&Path> {
        if self.lsfg.mirror_recovery || self.lsfg.bundle_download {
            return None;
        }
        self.tuning
            .detected_bundle
            .as_deref()
            .or(self.saved.lossless_dir.as_deref())
            .or(self.tuning.lossless.as_deref())
            .or(self.tuning.detected_lossless.as_deref())
    }
    /// Starts (or joins) shader preparation for "Optimize automatically". Without a local installation, asks for
    /// the pinned ready package; app data only and no network before that separate confirmation.
    pub(crate) fn lsfg_prepare_for_optimize(&mut self, target: PathBuf) -> bool {
        self.lsfg_ensure_started();
        self.lsfg.then_optimize = Some((target, self.tuning.facts_generation));
        if self.lsfg.source.is_none() {
            if !self.lsfg.running {
                self.lsfg.asking_bundle = true;
            }
            return true;
        }
        if !self.lsfg.running {
            self.lsfg_start(false);
        }
        true
    }
    fn lsfg_ensure_started(&mut self) {
        if self.lsfg_source() != self.lsfg.source.as_deref() {
            let source = self.lsfg_source().map(Path::to_path_buf);
            self.lsfg.cancel.store(true, Ordering::Relaxed);
            let mut next = State::default();
            next.request = self.lsfg.request + 1;
            next.source = source;
            self.lsfg = next;
        }
        if self.lsfg.source.is_some() && !self.lsfg.running && self.lsfg.result.is_none() {
            self.lsfg_start(false);
        }
    }
    pub(crate) fn lsfg_recheck(&mut self) {
        // A fresh game inspection may follow a Lossless Scaling update in the same folder.
        // Reverify on the heavy lane next time the card is shown; never hash on a UI frame.
        if !self.lsfg.running && matches!(self.lsfg.result, Some(Ok(_))) {
            self.lsfg.result = None;
        }
    }
    fn lsfg_start(&mut self, consent: bool) {
        let Some(source) = self.lsfg.source.clone() else { return };
        self.lsfg.request += 1;
        let request = self.lsfg.request;
        self.lsfg.running = true;
        self.lsfg.bundle_download = false;
        self.lsfg.downloaded = 0;
        self.lsfg.download_consent |= consent;
        let consent = self.lsfg.download_consent;
        self.lsfg.result = None;
        self.lsfg.progress = Some(prepare::Progress::Inspecting);
        self.lsfg.cancel = Arc::new(AtomicBool::new(false));
        let cancel = self.lsfg.cancel.clone();
        let ctx = self.context.clone();
        self.jobs.spawn("lsfg-prepare", None, move |tx| {
            let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                let data = prepare::data_dir()?;
                let exe = std::env::current_exe().map_err(prepare::Error::from)?;
                let directory = exe
                    .parent()
                    .ok_or_else(|| prepare::Error::Failed("Application directory unavailable".into()))?;
                prepare::ensure_lsfg_shaders(&source, &data, directory, consent, &cancel, &mut |progress| {
                    let _ = tx.send(Outcome::Lsfg(Event::Progress { request, progress }));
                    ctx.request_repaint();
                })
            }))
            .unwrap_or_else(|_| {
                Err(prepare::Error::Failed(
                    "Shader preparation worker stopped unexpectedly".into(),
                ))
            });
            Outcome::Lsfg(Event::Finished { request, result })
        });
    }
    fn lsfg_bundle_start(&mut self) {
        if self.lsfg.running {
            return;
        }
        self.lsfg.request += 1;
        let request = self.lsfg.request;
        self.lsfg.running = true;
        self.lsfg.bundle_download = true;
        self.lsfg.mirror_recovery = true;
        self.lsfg.downloaded = 0;
        self.lsfg.result = None;
        self.lsfg.progress = Some(prepare::Progress::Downloading);
        self.lsfg.cancel = Arc::new(AtomicBool::new(false));
        let cancel = self.lsfg.cancel.clone();
        let ctx = self.context.clone();
        self.jobs.spawn("lsfg-bundle-download", None, move |tx| {
            let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                let data = prepare::data_dir()?;
                let mut previous = 0;
                retoque_data::lsfg_bundle::download(
                    &data,
                    true,
                    &retoque_data::lsfg_bundle::MirrorFetcher,
                    &cancel,
                    &mut |bytes| {
                        if bytes.saturating_sub(previous) >= 256 * 1024
                            || bytes == retoque_data::lsfg_bundle::PACKAGE_SIZE
                        {
                            previous = bytes;
                            let _ = tx.send(Outcome::Lsfg(Event::BundleProgress { request, bytes }));
                            ctx.request_repaint();
                        }
                    },
                )
            }))
            .unwrap_or_else(|_| {
                Err(prepare::Error::Failed(
                    "LSFG package download worker stopped unexpectedly".into(),
                ))
            });
            Outcome::Lsfg(Event::BundleFinished { request, result })
        });
    }
    fn lsfg_recover_mirror(&mut self) {
        let Some(source) = self.lsfg.source.clone() else { return };
        let managed = self.tuning.detected_bundle.as_deref() == Some(source.as_path())
            || prepare::data_dir()
                .ok()
                .is_some_and(|data| retoque_data::lsfg_bundle::source_dir(&data) == source);
        if !managed {
            return;
        }
        self.tuning.detected_bundle = None;
        if self.saved.lossless_dir.as_deref() == Some(source.as_path()) {
            self.saved.lossless_dir = None;
        }
        if self.tuning.lossless.as_deref() == Some(source.as_path()) {
            self.tuning.lossless = None;
        }
        self.lsfg.source = None;
        self.lsfg.mirror_recovery = true;
        self.lsfg.asking_bundle = true;
    }
    pub(crate) fn lsfg_worker_failed(&mut self, message: String) {
        self.lsfg.failed(message);
        self.lsfg_recover_mirror();
    }
    fn lsfg_finished(&mut self, result: prepare::Result<prepare::PreparedCache>) {
        self.lsfg.running = false;
        self.lsfg.bundle_download = false;
        // A local Lossless Scaling we cannot read yet (3.3+): set it aside, as mirror recovery does, so the pinned 3.1
        // package is the only source on offer and its download is not reset by the local folder. A one-click
        // optimization asks for that package and resumes from the bundle's completion.
        if matches!(result, Err(prepare::Error::UnsupportedVersion)) {
            self.lsfg.source = None;
            self.lsfg.mirror_recovery = true;
            self.lsfg.result = Some(result);
            if self.lsfg.then_optimize.is_some() {
                self.lsfg.asking_bundle = true;
            }
            return;
        }
        let failed = result.is_err();
        if matches!(
            &result,
            Err(prepare::Error::Failed(_) | prepare::Error::MissingCompiler)
        ) {
            self.lsfg_recover_mirror();
        }
        self.lsfg.result = Some(result);
        // Resume a one-click optimization only for the same game and facts it was started for.
        if let Some((target, generation)) = self.lsfg.then_optimize.take() {
            let same = self.view.target.as_ref() == Some(&target) && self.tuning.facts_generation == generation;
            if failed {
                if same {
                    self.tuning.sm86.error = Some(self.tr("optimize.lsfg_failed").into());
                }
            } else if same {
                self.optimize_automatically();
            }
        }
    }
    pub(crate) fn lsfg_event(&mut self, event: Event) {
        match event {
            Event::Progress { request, progress } if request == self.lsfg.request => {
                self.lsfg.progress = Some(progress)
            }
            Event::Finished { request, result } if request == self.lsfg.request => self.lsfg_finished(result),
            Event::BundleProgress { request, bytes } if request == self.lsfg.request => {
                self.lsfg.downloaded = bytes;
            }
            Event::BundleFinished { request, result } if request == self.lsfg.request => match result {
                Ok(downloaded) => {
                    self.saved.lossless_dir = Some(downloaded.source.clone());
                    self.tuning.lossless = Some(downloaded.source.clone());
                    self.tuning.detected_bundle = Some(downloaded.source.clone());
                    self.lsfg.source = Some(downloaded.source);
                    self.lsfg.mirror_recovery = false;
                    self.lsfg_finished(Ok(downloaded.cache));
                }
                Err(error) => self.lsfg_finished(Err(error)),
            },
            _ => {}
        }
    }
    pub(crate) fn autotune_ready(&self) -> bool {
        matches!(self.tuning.readiness, Some(LsfgReadiness::Ready))
            || (self.lsfg.source.as_deref() == self.lsfg_source() && matches!(self.lsfg.result, Some(Ok(_))))
    }
    pub(crate) fn autotune_readiness(&mut self, ui: &mut egui::Ui) {
        self.lsfg_ensure_started();
        if self.lsfg.running {
            if self.lsfg.bundle_download {
                widgets::busy(
                    ui,
                    self.lang,
                    self.tr("lsfg.bundle_downloading"),
                    (self.lsfg.downloaded > 0).then_some(self.lsfg.downloaded),
                    Some(retoque_data::lsfg_bundle::PACKAGE_SIZE),
                );
            } else {
                let key = if self.lsfg.progress == Some(prepare::Progress::Downloading) {
                    "lsfg.downloading"
                } else {
                    "lsfg.preparing"
                };
                match self.lsfg.progress {
                    // Shaders, not bytes: the same bar and wording as `widgets::busy`, counted.
                    Some(prepare::Progress::Compiling { done, total }) if total > 0 => {
                        ui.add(egui::ProgressBar::new(done as f32 / total as f32).text(format!(
                            "{} · {done} {} {total}",
                            self.tr(key),
                            self.tr("progress.of")
                        )));
                    }
                    _ => widgets::busy(ui, self.lang, self.tr(key), None, None),
                }
            }
            if ui.button(self.tr("lsfg.cancel")).clicked() {
                self.lsfg.cancel.store(true, Ordering::Relaxed);
            }
        } else if let Some(Err(error)) = &self.lsfg.result {
            match error {
                prepare::Error::MissingCompiler if self.lsfg.mirror_recovery => {
                    ui.add(egui::Label::new(self.tr("lsfg.mirror_recovery")).wrap());
                    if ui.button(self.tr("lsfg.bundle_download_confirm")).clicked() {
                        self.lsfg.asking_bundle = true;
                    }
                }
                prepare::Error::MissingCompiler => {
                    ui.label(self.tr("lsfg.found"));
                    ui.add(egui::Label::new(self.tr("lsfg.need_compiler")).wrap());
                    if ui.button(self.tr("lsfg.download_confirm")).clicked() {
                        self.lsfg.asking = true;
                    }
                    if self.lsfg.asking {
                        let ctx = ui.ctx().clone();
                        self.lsfg_consent(&ctx);
                    }
                }
                prepare::Error::UnsupportedVersion => {
                    ui.colored_label(theme::palette(ui).WARN, self.tr("lsfg.unsupported_version"));
                    ui.add(egui::Label::new(self.tr("lsfg.unsupported_bundle")).wrap());
                    if ui.button(self.tr("lsfg.bundle_download_confirm")).clicked() {
                        self.lsfg.asking_bundle = true;
                    }
                }
                prepare::Error::Cancelled => {
                    ui.label(self.tr("lsfg.cancelled"));
                    if ui.button(self.tr("lsfg.retry")).clicked() {
                        if self.lsfg.source.is_some() {
                            self.lsfg_start(false);
                        } else {
                            self.lsfg.asking_bundle = true;
                        }
                    }
                }
                prepare::Error::Failed(reason) => {
                    // The worker's reason is English and technical: kept under the details fold.
                    let reason = reason.clone();
                    crate::applog::shown_error(&reason);
                    let mut retry = false;
                    widgets::tinted_card(ui, theme::palette(ui).ERROR_CARD, |ui| {
                        ui.add(
                            egui::Label::new(
                                RichText::new(self.tr("lsfg.failed")).color(theme::palette(ui).TEXT_STRONG),
                            )
                            .wrap(),
                        );
                        retry = ui.button(self.tr("lsfg.retry")).clicked();
                        widgets::collapsible(
                            ui,
                            "lsfg-failure-details",
                            self.tr("technical.details"),
                            widgets::Fold::Details,
                            |ui| ui.add(egui::Label::new(RichText::new(&reason).small().monospace()).wrap()),
                        );
                    });
                    if retry {
                        if self.lsfg.source.is_some() {
                            self.lsfg_start(false);
                        } else {
                            self.lsfg.asking_bundle = true;
                        }
                    }
                }
            }
        } else if self.autotune_ready() {
            ui.colored_label(theme::palette(ui).GOOD, self.tr("auto.ls_ready"));
            match self
                .lsfg
                .result
                .as_ref()
                .and_then(|r| r.as_ref().ok())
                .map(|c| &c.lsfg4)
            {
                Some(prepare::Lsfg4::Ready) => {
                    ui.add(egui::Label::new(self.tr("lsfg.v4_ready")).wrap());
                }
                Some(prepare::Lsfg4::Failed(reason)) => {
                    crate::applog::shown_error(reason);
                    ui.add(egui::Label::new(self.tr("lsfg.v4_failed")).wrap())
                        .on_hover_text(reason);
                }
                _ => {}
            }
        } else if self.lsfg.source.is_none() {
            ui.colored_label(theme::palette(ui).WARN, self.tr("auto.ls_missing"));
            ui.add(egui::Label::new(self.tr("lsfg.bundle_help")).wrap());
            if ui.button(self.tr("lsfg.bundle_download_confirm")).clicked() {
                self.lsfg.asking_bundle = true;
            }
        } else {
            ui.label(self.tr("lsfg.found"));
        }
        if let Some(dir) = &self.lsfg.source {
            ui.label(RichText::new(short_path(dir)).small())
                .on_hover_text(crate::format::display_path(dir));
        }
        if ui.button(self.tr("auto.choose_lossless")).clicked()
            && let Some(path) = rfd::FileDialog::new().pick_folder()
        {
            self.lsfg.mirror_recovery = false;
            self.saved.lossless_dir = Some(path);
            if let Some(target) = self.view.target.clone() {
                self.autotune_refresh(target);
            }
            self.lsfg_ensure_started();
        }
    }
    pub(crate) fn lsfg_dialog(&mut self, ctx: &egui::Context) {
        if self.lsfg.asking_bundle {
            self.lsfg_bundle_consent(ctx);
        }
    }
    /// Asks before downloading the shader compiler; preparation starts only on "Download".
    fn lsfg_consent(&mut self, ctx: &egui::Context) {
        use retoque_data::lsfg_prepare::download;
        let lang = self.lang;
        let size = t(lang, "size.up_to").replace("{size}", &size_text(lang, download::MAX_DOWNLOAD));
        let confirm = format!("{} ({size})", t(lang, "download"));
        let details = |ui: &mut egui::Ui| {
            ui.add(egui::Label::new(RichText::new(t(lang, "lsfg.download_details")).small()).wrap());
            let (url, sha) = if cfg!(windows) {
                (download::WINDOWS_URL, download::WINDOWS_SHA256)
            } else {
                (download::LINUX_URL, download::LINUX_SHA256)
            };
            ui.add(egui::Label::new(RichText::new(url).small().monospace()).wrap());
            ui.add(egui::Label::new(RichText::new(format!("SHA-256 {sha}")).small().monospace()).wrap());
        };
        match widgets::consent_modal(
            ctx,
            lang,
            "lsfg-compiler",
            t(lang, "lsfg.consent_title"),
            &[t(lang, "lsfg.download_prompt")],
            &confirm,
            t(lang, "cancel"),
            Some(&details),
        ) {
            Some(widgets::Answer::Confirm) => {
                self.lsfg.asking = false;
                self.lsfg_start(true);
            }
            Some(widgets::Answer::Cancel) => self.lsfg.asking = false,
            None => {}
        }
    }
    fn lsfg_bundle_consent(&mut self, ctx: &egui::Context) {
        use retoque_data::lsfg_bundle as bundle;
        let lang = self.lang;
        let details = |ui: &mut egui::Ui| {
            ui.add(egui::Label::new(RichText::new(t(lang, "lsfg.bundle_details")).small()).wrap());
            ui.add(egui::Label::new(RichText::new(bundle::asset_url()).small().monospace()).wrap());
            ui.add(
                egui::Label::new(
                    RichText::new(format!("SHA-256 {}", bundle::PACKAGE_SHA256))
                        .small()
                        .monospace(),
                )
                .wrap(),
            );
        };
        match widgets::consent_modal(
            ctx,
            lang,
            "lsfg-ready-package",
            t(lang, "lsfg.bundle_title"),
            &[t(lang, "lsfg.bundle_prompt")],
            &download_label(lang, Some(bundle::PACKAGE_SIZE)),
            t(lang, "cancel"),
            Some(&details),
        ) {
            Some(widgets::Answer::Confirm) => {
                self.lsfg.asking_bundle = false;
                self.lsfg_bundle_start();
            }
            Some(widgets::Answer::Cancel) => {
                self.lsfg.asking_bundle = false;
                if self.lsfg.then_optimize.take().is_some() {
                    self.tuning.sm86.error = None;
                }
            }
            None => {}
        }
    }
    pub(crate) fn autotune_lsfg_edits(&self, multiplier: u8, facts: &GameFacts) -> Vec<Edit> {
        let wine = matches!(
            self.selected_game().map(|g| &g.runtime),
            Some(Runtime::Wine { .. } | Runtime::Proton { .. })
        );
        let mut edits = recommend::lsfg_edits(multiplier, self.lsfg_source(), wine);
        edits.extend(recommend::lsfg_input_edits(facts));
        if let Some(Ok(cache)) = &self.lsfg.result
            && self.lsfg.source.as_deref() == self.lsfg_source()
        {
            edits.push(prepare::shader_dir_edit(cache, wine));
        }
        // Option values are case-insensitive for OptiScaler (FGInput=Synthesized == synthesized): do not propose a
        // change that only rewrites letter case. Paths keep exact comparison (case matters on Linux).
        edits.retain(|(section, key, value)| {
            let is_path = key.ends_with("Path") || key.ends_with("Dir");
            let now = match &self.view.ini {
                Some(Ok(Some(ini))) => ini.get(section, key),
                _ => None,
            };
            !matches!(now, Some(now) if !is_path && now.eq_ignore_ascii_case(value) && now != value)
        });
        edits
    }
    pub(crate) fn lsfg_card(&mut self, ui: &mut egui::Ui) {
        widgets::card(ui, |ui| {
            self.lsfg_ensure_started();
            let facts = self.view.intelligence.facts.clone();
            widgets::card_title(ui, self.tr("auto.lsfg"));
            ui.add(egui::Label::new(self.tr("auto.ls_help")).wrap());
            let ini = self
                .view
                .ini
                .as_ref()
                .and_then(|r| r.as_ref().ok())
                .and_then(|i| i.as_ref());
            let current = if facts.lsfg_enabled == Some(true) {
                ini.and_then(|i| i.get("LSFG", "Multiplier"))
                    .and_then(|s| s.parse::<u8>().ok())
                    .unwrap_or(2)
            } else {
                0
            };
            let can_on = self.autotune_ready() && self.autotune_known_components() && !facts.sm86_installed;
            ui.horizontal_wrapped(|ui| {
                for (value, key) in [(0, "auto.off"), (2, "auto.x2"), (3, "auto.x3"), (4, "auto.x4")] {
                    if ui
                        .add_enabled(
                            facts.installed && !self.busy() && (value == 0 || can_on),
                            egui::Button::new(self.tr(key)).selected(current == value),
                        )
                        .clicked()
                    {
                        let edits = if value == 0 {
                            recommend::lsfg_off_edits()
                        } else {
                            self.autotune_lsfg_edits(value, &facts)
                        };
                        self.autotune_request(
                            format!("{} · {}", self.tr("auto.lsfg"), self.tr(key)),
                            Request {
                                component: None,
                                edits,
                                ..Default::default()
                            },
                        );
                    }
                }
            });
            if !facts.installed {
                ui.add(egui::Label::new(self.tr("auto.need_install")).wrap());
            }
            if facts.sm86_installed {
                ui.colored_label(theme::palette(ui).WARN, self.tr("auto.ls_conflict"));
            }
            self.autotune_readiness(ui);
        });
        ui.add_space(theme::CARD_GAP);
    }
}

#[cfg(all(test, not(windows)))]
mod tests {
    use super::*;
    use egui_kittest::{Harness, kittest::Queryable};
    #[test]
    fn download_requires_visible_consent_and_both_languages_work() {
        for lang in [Lang::En, Lang::Pt] {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.saved.lossless_dir = Some("/synthetic/LS".into());
            app.lsfg.source = app.saved.lossless_dir.clone();
            app.lsfg.result = Some(Err(prepare::Error::MissingCompiler));
            let mut harness = Harness::new_ui_state(|ui, app| app.autotune_readiness(ui), app);
            harness.run();
            assert!(harness.query_by_label(t(lang, "lsfg.download_prompt")).is_none());
            harness
                .get_by_role_and_label(egui::Role::Button, t(lang, "lsfg.download_confirm"))
                .click();
            harness.run_steps(3);
            harness.get_by_label(t(lang, "lsfg.download_prompt"));
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
            // "Cancel" starts nothing; the button stays to ask again.
            harness
                .get_by_role_and_label(egui::Role::Button, t(lang, "cancel"))
                .click();
            harness.run_steps(3);
            assert!(harness.query_by_label(t(lang, "lsfg.download_prompt")).is_none());
            harness.get_by_label(t(lang, "lsfg.download_confirm"));
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
        }
    }
    #[test]
    fn optimize_requested_bundle_consent_is_visible_outside_the_lsfg_card() {
        for lang in [Lang::En, Lang::Pt] {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.view.target = Some("/synthetic/game".into());
            assert!(app.lsfg_prepare_for_optimize("/synthetic/game".into()));
            assert!(app.lsfg.asking_bundle);
            let mut harness = Harness::new_ui_state(|ui, app| app.autotune_gpu(ui), app);
            harness.run_steps(3);
            harness.get_by_label(t(lang, "lsfg.bundle_prompt"));
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
        }
    }

    #[test]
    fn ready_bundle_requires_visible_consent_without_local_files() {
        for lang in [Lang::En, Lang::Pt] {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.lsfg.then_optimize = Some(("/synthetic/game".into(), 0));
            app.tuning.sm86.error = Some(AppError::info("pending"));
            let mut harness = Harness::new_ui_state(
                |ui, app| {
                    app.autotune_readiness(ui);
                    app.lsfg_dialog(ui.ctx());
                },
                app,
            );
            harness.run();
            harness
                .get_by_role_and_label(egui::Role::Button, t(lang, "lsfg.bundle_download_confirm"))
                .click();
            harness.run_steps(3);
            harness.get_by_label(t(lang, "lsfg.bundle_prompt"));
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
            harness
                .get_by_role_and_label(egui::Role::Button, t(lang, "cancel"))
                .click();
            harness.run_steps(3);
            assert!(harness.query_by_label(t(lang, "lsfg.bundle_prompt")).is_none());
            assert!(harness.state().lsfg.then_optimize.is_none());
            assert!(harness.state().tuning.sm86.error.is_none());
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
        }
    }
    #[test]
    fn one_click_resumes_only_for_the_same_game_after_shaders_are_ready() {
        let lang = Lang::En;
        let ready = || {
            Ok(prepare::PreparedCache {
                directory: "/synthetic/cache".into(),
                dll_sha256: "hash".into(),
                lsfg4: prepare::Lsfg4::Absent,
            })
        };
        let setup = || {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.saved.lossless_dir = Some("/synthetic/LS".into());
            app.lsfg.source = app.saved.lossless_dir.clone();
            // A preparation already in flight: joining it must not spawn another worker.
            app.lsfg.running = true;
            app.lsfg.request = 7;
            app.view.target = Some("/synthetic/game".into());
            app.tuning.facts_generation = 3;
            assert!(app.lsfg_prepare_for_optimize("/synthetic/game".into()));
            assert!(!app.jobs.busy());
            app
        };
        // Same game and facts: the optimization runs again (here it finds nothing else to do).
        let mut app = setup();
        app.lsfg_event(Event::Finished {
            request: 7,
            result: ready(),
        });
        assert!(app.lsfg.then_optimize.is_none());
        assert!(app.autotune_ready());
        let message = app
            .tuning
            .sm86
            .error
            .as_ref()
            .map(|e| e.to_string())
            .unwrap_or_default();
        assert_ne!(message, t(lang, "optimize.lsfg_preparing"));
        assert!(app.review.is_none());
        // The user moved to another game meanwhile: nothing resumes.
        let mut app = setup();
        app.view.target = Some("/synthetic/other".into());
        app.tuning.sm86.error = None;
        app.lsfg_event(Event::Finished {
            request: 7,
            result: ready(),
        });
        assert!(app.lsfg.then_optimize.is_none());
        assert!(app.tuning.sm86.error.is_none());
        assert!(app.review.is_none());
        // Preparation failed: say so, apply nothing.
        let mut app = setup();
        app.lsfg_event(Event::Finished {
            request: 7,
            result: Err(prepare::Error::Failed("synthetic".into())),
        });
        let message = app
            .tuning
            .sm86
            .error
            .as_ref()
            .map(|e| e.to_string())
            .unwrap_or_default();
        assert_eq!(message, t(lang, "optimize.lsfg_failed"));
        assert!(app.review.is_none());
        // No local folder: wait for the ready-package confirmation, never start a download implicitly.
        let mut app = crate::app_tests::shell_tests::app();
        app.view.target = Some("/synthetic/game".into());
        assert!(app.lsfg_prepare_for_optimize("/synthetic/game".into()));
        assert!(app.lsfg.asking_bundle);
        assert!(app.lsfg.then_optimize.is_some());
        assert!(!app.jobs.busy());
    }
    #[test]
    fn installed_mirror_wins_over_every_local_source() {
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some("/synthetic/saved-local".into());
        app.tuning.lossless = Some("/synthetic/game-local".into());
        app.tuning.detected_lossless = Some("/synthetic/steam-local".into());
        app.tuning.detected_bundle = Some("/synthetic/mirror".into());
        assert_eq!(app.lsfg_source(), Some(Path::new("/synthetic/mirror")));
        app.saved.lossless_dir = Some("/synthetic/other-local".into());
        assert_eq!(app.lsfg_source(), Some(Path::new("/synthetic/mirror")));
    }

    #[test]
    fn failed_mirror_is_cleared_and_reoffered_without_silently_using_local_files() {
        let mirror = PathBuf::from("/synthetic/mirror");
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some(mirror.clone());
        app.tuning.lossless = Some(mirror.clone());
        app.tuning.detected_bundle = Some(mirror.clone());
        app.tuning.detected_lossless = Some("/synthetic/local".into());
        app.lsfg.source = Some(mirror);
        app.lsfg.running = true;
        app.lsfg.request = 9;
        app.lsfg_event(Event::Finished {
            request: 9,
            result: Err(prepare::Error::Failed("missing managed DLL".into())),
        });
        assert!(app.saved.lossless_dir.is_none());
        assert!(app.tuning.lossless.is_none());
        assert!(app.tuning.detected_bundle.is_none());
        assert!(app.lsfg.source.is_none());
        assert!(app.lsfg.mirror_recovery);
        assert!(app.lsfg.asking_bundle);
        assert!(app.lsfg_source().is_none());
        assert!(!app.lsfg.running);
        assert!(!app.autotune_ready());
        assert!(!app.jobs.busy());
    }

    #[test]
    fn saved_mirror_is_recovered_even_when_startup_detection_already_failed() {
        let mirror = retoque_data::lsfg_bundle::source_dir(&prepare::data_dir().unwrap());
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some(mirror.clone());
        app.tuning.detected_lossless = Some("/synthetic/local".into());
        app.lsfg.source = Some(mirror);
        app.lsfg.running = true;
        app.lsfg.request = 10;
        app.lsfg_event(Event::Finished {
            request: 10,
            result: Err(prepare::Error::Failed("corrupt managed DLL".into())),
        });
        assert!(app.saved.lossless_dir.is_none());
        assert!(app.lsfg.mirror_recovery);
        assert!(app.lsfg.asking_bundle);
        assert!(app.lsfg_source().is_none());
    }

    #[test]
    fn missing_compiler_on_saved_mirror_also_recovers_the_package() {
        let mirror = retoque_data::lsfg_bundle::source_dir(&prepare::data_dir().unwrap());
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some(mirror.clone());
        app.lsfg.source = Some(mirror);
        app.lsfg.running = true;
        app.lsfg.request = 12;
        app.lsfg_event(Event::Finished {
            request: 12,
            result: Err(prepare::Error::MissingCompiler),
        });
        assert!(app.saved.lossless_dir.is_none());
        assert!(app.lsfg.mirror_recovery);
        assert!(app.lsfg.asking_bundle);
        assert!(app.lsfg_source().is_none());
        app.lsfg.asking_bundle = false;
        let mut harness = Harness::new_ui_state(|ui, app| app.autotune_readiness(ui), app);
        harness.run();
        harness.get_by_label(t(Lang::En, "lsfg.mirror_recovery"));
        assert!(harness.query_by_label(t(Lang::En, "lsfg.need_compiler")).is_none());
    }

    #[test]
    fn unsupported_local_dll_sets_it_aside_and_offers_the_ready_package() {
        for lang in [Lang::En, Lang::Pt] {
            let mut app = crate::app_tests::shell_tests::app();
            app.lang = lang;
            app.saved.lossless_dir = Some("/synthetic/LS-3.3".into());
            app.lsfg.source = app.saved.lossless_dir.clone();
            app.lsfg.running = true;
            app.lsfg.request = 21;
            app.lsfg_event(Event::Finished {
                request: 21,
                result: Err(prepare::Error::UnsupportedVersion),
            });
            // The user's folder stays saved; it is only set aside while the 3.1 package is on offer.
            assert_eq!(app.saved.lossless_dir, Some("/synthetic/LS-3.3".into()));
            assert!(app.lsfg.source.is_none());
            assert!(app.lsfg_source().is_none());
            assert!(!app.lsfg.asking_bundle);
            assert!(!app.autotune_ready());
            let mut harness = Harness::new_ui_state(
                |ui, app| {
                    app.autotune_readiness(ui);
                    app.lsfg_dialog(ui.ctx());
                },
                app,
            );
            harness.run();
            harness.get_by_label(t(lang, "lsfg.unsupported_version"));
            assert!(harness.query_by_label(t(lang, "lsfg.failed")).is_none());
            // Rendering again does not restart preparation from the unsupported folder.
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
            harness
                .get_by_role_and_label(egui::Role::Button, t(lang, "lsfg.bundle_download_confirm"))
                .click();
            harness.run_steps(3);
            harness.get_by_label(t(lang, "lsfg.bundle_prompt"));
            assert!(!harness.state().lsfg.running);
            assert!(!harness.state().jobs.busy());
        }
    }

    #[test]
    fn unsupported_local_dll_during_optimize_asks_for_the_package_and_keeps_the_request() {
        let mut app = crate::app_tests::shell_tests::app();
        app.view.target = Some("/synthetic/game".into());
        app.saved.lossless_dir = Some("/synthetic/LS-3.3".into());
        app.lsfg.source = app.saved.lossless_dir.clone();
        app.lsfg.running = true;
        app.lsfg.request = 22;
        app.lsfg.then_optimize = Some(("/synthetic/game".into(), app.tuning.facts_generation));
        app.lsfg_event(Event::Finished {
            request: 22,
            result: Err(prepare::Error::UnsupportedVersion),
        });
        assert!(app.lsfg.asking_bundle);
        assert!(app.lsfg.then_optimize.is_some());
        assert!(app.tuning.sm86.error.is_none());
        assert!(app.lsfg_source().is_none());
    }

    #[test]
    fn local_failure_does_not_start_mirror_recovery() {
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some("/synthetic/local".into());
        app.lsfg.source = app.saved.lossless_dir.clone();
        app.lsfg.running = true;
        app.lsfg.request = 11;
        app.lsfg_event(Event::Finished {
            request: 11,
            result: Err(prepare::Error::Failed("unreadable local DLL".into())),
        });
        assert_eq!(app.saved.lossless_dir, Some("/synthetic/local".into()));
        assert!(!app.lsfg.mirror_recovery);
        assert!(!app.lsfg.asking_bundle);
    }

    #[test]
    fn bundle_completion_binds_verified_source_and_stale_completion_is_inert() {
        let downloaded = || retoque_data::lsfg_bundle::Downloaded {
            source: "/synthetic/lsfg-package".into(),
            cache: prepare::PreparedCache {
                directory: "/synthetic/cache".into(),
                dll_sha256: "hash".into(),
                lsfg4: prepare::Lsfg4::Absent,
            },
        };
        let mut app = crate::app_tests::shell_tests::app();
        app.lsfg.running = true;
        app.lsfg.bundle_download = true;
        app.lsfg.request = 8;
        app.lsfg_event(Event::BundleFinished {
            request: 7,
            result: Ok(downloaded()),
        });
        assert!(app.saved.lossless_dir.is_none());
        assert!(!app.autotune_ready());
        assert!(app.lsfg.running);

        app.lsfg_event(Event::BundleFinished {
            request: 8,
            result: Ok(downloaded()),
        });
        assert_eq!(app.saved.lossless_dir, Some("/synthetic/lsfg-package".into()));
        assert_eq!(app.tuning.lossless, app.saved.lossless_dir);
        assert_eq!(app.tuning.detected_bundle, app.saved.lossless_dir);
        assert!(!app.lsfg.mirror_recovery);
        assert!(app.autotune_ready());
        assert!(!app.lsfg.running);
        assert!(app.review.is_none());
        assert!(
            app.autotune_lsfg_edits(2, &GameFacts::default())
                .iter()
                .any(|(section, key, value)| section == "LSFG" && key == "ShaderDir" && value == "/synthetic/cache")
        );
    }
    #[test]
    fn cancel_and_stale_results_do_not_publish_or_enable() {
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some("/synthetic/LS".into());
        app.lsfg.source = app.saved.lossless_dir.clone();
        app.lsfg.running = true;
        app.lsfg.request = 4;
        app.lsfg.progress = Some(prepare::Progress::Compiling { done: 24, total: 99 });
        let mut harness = Harness::new_ui_state(|ui, app| app.autotune_readiness(ui), app);
        harness.get_by_label(t(Lang::En, "lsfg.cancel")).click();
        harness.run_steps(2);
        assert!(harness.state().lsfg.cancel.load(Ordering::Relaxed));
        harness.state_mut().lsfg_event(Event::Finished {
            request: 3,
            result: Ok(prepare::PreparedCache {
                directory: "/synthetic/cache".into(),
                dll_sha256: "hash".into(),
                lsfg4: prepare::Lsfg4::Absent,
            }),
        });
        assert!(!harness.state().autotune_ready());
    }
    #[test]
    fn ready_cache_is_only_a_settings_proposal_and_bound_to_source() {
        let mut app = crate::app_tests::shell_tests::app();
        app.saved.lossless_dir = Some("/synthetic/LS".into());
        app.tuning.lossless = app.saved.lossless_dir.clone();
        app.lsfg.source = app.saved.lossless_dir.clone();
        app.lsfg.result = Some(Ok(prepare::PreparedCache {
            directory: "/synthetic/cache".into(),
            dll_sha256: "hash".into(),
            lsfg4: prepare::Lsfg4::Absent,
        }));
        assert!(app.autotune_ready());
        assert!(
            app.autotune_lsfg_edits(2, &GameFacts::default())
                .iter()
                .any(|(s, k, v)| s == "LSFG" && k == "ShaderDir" && v == "/synthetic/cache")
        );
        assert!(app.review.is_none());
        assert!(!app.jobs.busy());
        app.saved.lossless_dir = Some("/synthetic/other-LS".into());
        assert!(!app.autotune_ready());
    }
}
