# Retoque app

One installer and manager for Linux and Windows: find games, install, update and remove Retoque, change its
settings per game, choose the NR model per game and read the logs. Design and scope:
[2026-11-05 spec](../../docs/superpowers/specs/2026-11-05-retoque-app.md).
The window's building blocks, rules and glossary are in [crates/retoque-app/DESIGN.md](crates/retoque-app/DESIGN.md).

| Crate | What it is |
|---|---|
| `retoque-core` | The install engine: receipt v1, plan and apply, the refusals, `OptiScaler.ini` in-place editing |
| `retoque-discovery` | Steam, Heroic, Lutris, Epic, GOG and manual folders; which folder holds the executable |
| `retoque-data` | NR model catalog, the settings the app edits, log summary, diagnostic bundle |
| `retoque-cli` | `retoque install / uninstall / status`, the scripts' command line |
| `retoque-app` | The egui window on top of the three libraries |
| `retoque-setup` | `Retoque-Setup-<version>.exe`: unpacks the app archive appended to it and opens the app's install or update review |

## Build and run

```bash
cd tools/app
cargo run -p retoque-app                       # the window, from a checkout (uses x64/out as the payload)
cargo run -p retoque-cli -- status "<game dir>"
cargo build --release --target x86_64-pc-windows-gnu -p retoque-app -p retoque-cli   # Windows binaries
cargo build --release --target x86_64-pc-windows-gnu -p retoque-setup                # the setup's stub
cargo test --workspace
```

The Windows build needs `rustup target add x86_64-pc-windows-gnu` and mingw-w64. Run cargo inside a memory-capped
scope on the workstation (see the repository's CLAUDE.md).
Run Cargo from `tools/app` so `.cargo/config.toml` statically links the MinGW C++ runtime. If invoking Cargo with
`--manifest-path` from another directory, also set `CXXSTDLIB_STATIC_x86_64_pc_windows_gnu=1`; the kit script does so.

The payload, the files that go into a game folder, is found beside the executable in a release, under `x64/out` when
the app runs from a checkout, in `RETOQUE_SOURCE_DIR`, in the folder chosen in the window, or downloaded after
confirmation from our official GitHub releases (`gabrielmaialva33/retoque`).

## Install or update the Windows app

`Retoque-Setup-<version>.exe` is the usual way in: it unpacks the app and its Retoque files into a private
temporary folder and runs `retoque-app.exe --setup <folder>`, which opens the install review on a computer without
Retoque, an update review over an older installed version, or says that the same or a newer version is installed.
`tools/app/scripts/make_setup.py` (or `make-app-release.sh --setup-stub`) builds it from the release's app archive.
Windows Preferences offers **Install Retoque on this computer…** for a portable copy with its complete payload
beside the executable. Review the files, per-user program folder, Start Menu/Desktop shortcuts and Apps & features
entry before installing. The installed app offers an explicitly confirmed update check, verified download and
restart to apply a newer official app release. Uninstall through Apps & features preserves app data and all games.
Linux has no app installation/update controls. Packaging, recovery limits and Windows validation requirements:
[Windows app installation and updates](../../docs/releases/APP-UPDATE.md).

## Rules the app keeps

- Every write is a plan first: the window shows it, and nothing is written while the plan has a refusal.
- A running game is never written to: install, uninstall and settings all refuse while a process holds a file in
  the game folder.
- The receipt is the one tools/deploy-to-game.sh and tools/install-windows.ps1 write; each undoes the other's.
- `nvngx_dlssnr.dll` is never copied into, moved in or removed from a game folder. Models imported into the catalog
  are the user's own files, kept in the app's data folder, chosen with `[DlssNr] ModelFile`.
- Settings are written key by key into the ini on disk, so a change the in-game menu made to another key survives.

## Play, favorites and quick actions

The game page offers a plain **Play** button beside its optimization action and a **Play {game}** command in
Ctrl+K. Steam, Heroic (Epic/GOG/Amazon) and Lutris use their own launch protocols; on Windows Epic uses its
backwards-compatible artifact URI. Identifiers are validated/encoded by a pure builder, and all opening goes
through the same OS association boundary as folders and files. The toast says the launcher was asked; only
process inspection establishes that a game is running. A write anywhere under the game's folder disables Play
with a visible explanation and temporarily removes its palette command. The Proton launch-option card stays.

There is no Play for manual/unregistered folders, unknown identifiers, ambiguous numeric Lutris identifiers,
GOG Galaxy (no launch URI verified in its own documentation) or Xbox (discovery has a path, not a Store/Title ID).
No direct executable launch or guessed protocol is used. Source references are beside the builder in [play.rs](crates/retoque-app/src/play.rs).
These are protocol contracts tested with synthetic inputs; real launchers and native Windows still need qualification.

A keyboard-accessible outlined/filled star on the page and cards toggles **Favorites**, saved by game ID
with the rest of app state. Favorites have their own first group in both lists, obey existing filters, and expose
their state and action to screen readers. Sidebar rows retain the spoken favorite state but have no toggle.
Non-favorite card badges appear only on hover or keyboard focus; the controls remain reachable by Tab. The heading disappears when the filtered list has no favorites.
**More actions** adds **Open settings file** and **Open captures folder** only when `OptiScaler.ini` and
`retoque-captures` exist in the selected executable folder, according to the latest INI/status job results. Drawing these actions
performs no filesystem probes. The game-folder action remains in that menu.

## Appearance

Preferences offers **Appearance / Aparência** with **System / Sistema**, **Dark / Escuro** and **Light / Claro**.
The choice applies immediately and survives restarts. New installs and old saved state without this field use
Dark; System follows the operating system's theme, including changes while the window is open. Both palettes
keep the warm accent and readable status words. Artwork and comparison pixels keep their original colours;
art-backed game headers keep their original left-to-right shade in either appearance,
with a dark local surface for controls and the game name shown only when logo art is absent.

Contrast tests cover both palettes, controls, selected text, image labels, focus outlines, stars and charts.
The main-view and Windows NR screen layout matrices also run in light mode in English and pt-BR. Optional `visual-tests` renders are
read-only, including a synthetic settings review, and save outside the repository through `RETOQUE_LOOK_SHOTS`:
`cargo test -p retoque-app --features visual-tests render_light_theme -- --ignored --test-threads=1`
(or `render_dark_theme` for the matching dark views).
Native OS theme event delivery still needs platform qualification; unit tests inject egui's system-theme input.

## Languages

The window speaks English and Brazilian Portuguese, plus German, Spanish, French, Japanese, Korean, Polish, Russian
and Simplified Chinese. Preferences (and the top bar, or its “More actions” menu) list each language by its own
name; a choice applies at once and is saved. On first run the app follows the system locale when it names one of
these languages (any Portuguese locale gives pt-BR; Traditional Chinese does not match), else English.
`RETOQUE_LANG=de` (any of the codes below) forces one for tests and screenshots.

| Code | Language | Source |
|---|---|---|
| `en`, `pt-BR` | English, Português (Brasil) | The `(key, en, pt)` table in `crates/retoque-app/src/i18n.rs`, plus `retoque-data`'s messages and the settings schema |
| `de`, `es`, `fr`, `ja`, `ko`, `pl`, `ru`, `zh-CN` | Deutsch, Español, Français, 日本語, 한국어, Polski, Русский, 简体中文 | `crates/retoque-app/src/i18n/<code>.tsv` |

The eight packs are **machine-translated drafts pending review by native speakers** (each file's header says so,
and Preferences tells the user). A pack is one `key<TAB>text` per line, in the English table's order, `#` starting a
comment; it is embedded at build time and parsed the first time the language is used. A key missing from a pack
shows in English, so a new English string never needs eight translations to ship. Besides the table's keys a pack
translates per-game settings (`setting.<Section>.<Key>` and `.help`), their drop-down values (`choice.<english
label in snake case>`) and, for languages with more plural forms (Polish, Russian), `_few` / `_many` beside a
counted word's `_one`. Tests reject an unknown or duplicate key, a lost or added `{placeholder}`, a final "…" that
does not match the English (DESIGN.md: "…" means a dialog opens) and a missing draft header; they also draw every
pack string with egui's fonts (Latin and Cyrillic) or the system CJK font, failing on a missing glyph, and draw the
main views in every language at 1024×768 and at the window's minimum width (820), with the app's theme. To see what
a pack still shows in English: `cargo test -p retoque-app untranslated_keys -- --ignored --nocapture`.

### Send a language correction

Open **Preferences › Languages…** (**Preferências › Idiomas…**). Choose **App** or **In-game menu** and the
language, search by key/source/translation, or filter to untranslated or changed entries. Select a row to compare
English, current text and your editable draft. The preview fills placeholders with sample values; it does not
execute format strings. App editing covers the eight TSV packs; menu editing also includes the reviewed pt-BR pack.
The English and Portuguese app tables remain built in.

Drafts save in the app data folder under `languages/`, separate from applied corrections. Invalid drafts remain
editable but cannot be applied or exported: keep the placeholders, final dialog ellipsis and, for menu text,
exact percent directives in order. **Apply** activates valid app corrections immediately, with embedded and English
fallbacks for missing keys. For the menu, it selects that language for the next reviewed install/update/Optimize
(including Update all); no game changes in the editor. The installer retains its running-game, stale-source,
foreign-file and receipt safeguards. Restart the game after that installation.

**Export…** saves `<code>.tsv` or `<code>.lang` with the original comments, attribution and row order. Only your
changed rows replace shipped translations; newly translated app fallback keys are appended in stable order.
Send that one file to a Retoque maintainer for review. **Import…** merges valid rows as drafts, leaving omitted rows
alone; select Only changed to review them before applying. Import rejects the entire file on any error (UTF-8,
unknown/repeated keys, controls, malformed formats), with a 1 MiB file / 16 KiB row limit. Imported data never
names a source or destination path. Reset key/pack asks before deleting drafts and applied corrections; games
already installed stay unchanged.

Local JSON stores pending and applied rows separately, with atomic replacement. Menu revisions use immutable,
content-addressed app files so a new Apply cannot change a previously reviewed plan. Prior revisions are retained
for those plans. The borrowed-string translation API interns only validated applied strings, deduplicated with a
16 MiB session ceiling; if reached, save drafts and restart. Native file pickers, Windows operation and in-game
font/layout behavior require platform qualification beyond the synthetic host tests.

Existing shipped pack attribution remains intact.

To add a language: add a `Lang` variant (never rename one; the saved choice is the variant name) with its native
name and code, a `pack_source` arm with `include_str!("i18n/<code>.tsv")`, its decimal separator, date order and
plural rule (`plural_category`), and the pack itself, starting from DESIGN.md's glossary so that each idea keeps
one word. Corrections to an existing pack only touch its `.tsv`.

Chinese, Japanese and Korean need a font egui does not ship and the app does not bundle. A font provider
(`src/fonts.rs`) takes one from the system the first time such a character is drawn: on Windows Yu Gothic, Meiryo,
Malgun Gothic, Microsoft YaHei or SimSun from `%WINDIR%\Fonts`; on Linux Noto Sans CJK (Arch, Debian/Ubuntu and
Fedora paths), IPA Gothic, Nanum Gothic or WenQuanYi Micro Hei, and when none of those paths exists, one bounded
`fc-match` query per script. Han characters use the face of the reader's region. The file is read once per process,
and only when needed. Without such a font the selector lists that language disabled, by its name in the current
language, with the reason, and a saved CJK choice opens in English rather than in boxes.

## What is not proven here

The unit tests and the parity suite run on fake game folders. They do not prove that a game works with Retoque, that
the Windows build behaves on a real Windows machine, or anything about image quality; see
[capabilities](../../docs/capabilities.md).

## Static NR model and version checks

The model picker and autotune compare the detected CUDA compute capability with an exact SHA256/size table of
locally inspected model files. Only hashes, sizes and CUDA target lists ship. A matching target is a prerequisite,
not runtime qualification. Unknown hashes are scanned for CUDA ELF ABI 7/8 and fatbin v1 target headers, including
compressed entries; their compatibility remains explicitly unknown because a union of targets does not prove
complete kernel coverage or rule out a PTX fallback. Results are cached by actual content hash, never filename.
The catalog metadata format remains schema 1. Reads are limited to 512 MiB per pass and bounded header probes.

Game status/diagnostics read the PE VERSIONINFO resource of the recognized OptiScaler proxy and NR forwarder.
Missing, malformed or conflicting resources are unknown; two known unequal file versions produce a warning,
without changing install eligibility. These checks never load a DLL or execute GPU code.

## Read-only doctor and evidence APIs

`retoque doctor [--json] <game-dir>` reads installation status, settings, the selected model, local GPU identity,
LSFG readiness and the newest recognized log. Exit **0** means no findings in the available evidence; **6** means
findings were reported; **1** means usage or inspection failed. The command never repairs or creates a catalog.
Text output supports `RETOQUE_LANG=en` and `RETOQUE_LANG=pt`; JSON carries stable IDs, localized-message keys,
evidence and repair proposals. No findings is not runtime qualification.

`retoque_data::doctor::diagnose(&Inputs)` is pure. `Repair` only describes settings, reinstall/reconciliation or
component removal; a caller must build a fresh core `Plan`, display it and honor all refusals before applying it.
Supply the selected game's runtime, actual launch-configuration evidence, model inspection, catalog and GPU.
Unknown is not absent: an unresolved Wine drive cannot prove a model missing, and an absent log cannot prove a
missing launch override. The CLI deliberately leaves runtime/launch options and catalog alternatives unknown
because a folder alone does not identify the launch configuration. Multiple detected GPUs leave GPU choice unknown.
The API can propose an exact compatible catalog model when the caller supplies one.

`logs::diagnose` uses production NR messages and returns redacted log evidence. It keeps initialization,
CPU-observed evaluation and confirmed GPU timing distinct. A driver probe alone is not proof that `_nvngx.dll`
is missing; that diagnosis also requires Wine/Proton context and an explicit absent-file inspection.
Paths with recognized home/userdata components are redacted; this is not a general secret scanner.

Recommendations include facts, confidence and an optional qualification message (`caveat_key`).
The sm86 0.4.1 README specifies Windows 10/11 x64 and D3D12; its Vulkan note points to community patches and limited
coverage. Therefore Proton/Wine suggestions are experimental, and a last-session D3D11/Vulkan API suppresses the
sm86 proposal. The verified confidence tier is reserved for feature-specific runtime proof: API detection or NR
initialization never upgrades a frame-generation proposal. UI consumers can translate the new keys through
`retoque_data::messages::text`; existing recommendation title/why keys remain unchanged.

## Ready LSFG package and automatic Lossless Scaling shader preparation

Without a local Lossless Scaling installation, the LSFG card offers the separately authorized ready package after an
explicit download confirmation. It offers the same package when the local `lsfg-vk.dll` is a sound PE with another
shader set (`lsfg_prepare::Error::UnsupportedVersion`): that folder stays
saved but is set aside, as in Mirror recovery, and a one-click optimization asks for the package and resumes after it.
A damaged or truncated DLL remains an ordinary failure. Lossless Scaling 3.3's DLL (162 shaders) is read directly: its
ids 0..98 are LSFG 3.1, recognised by the digest of the whole block (`pe.rs`), and the other 63 are ignored. `retoque_data::lsfg_bundle` accepts only the compiled mirror URL, exact archive size
and SHA-256, then an allowlist of 102 members: the x64 `lsfg-vk.dll`, all 99 DXIL shaders and the cache's two JSON
files. It also verifies the source DLL hash, PE architecture, pipeline manifest, layout and every shader hash. The
current `lsfg-3.1-d22b2d3f` package is 1,814,561 bytes, SHA-256
`78b3e378561d7c60e83f4a2ed29890bd068ee0bb8b43be98ce5e4c0aabce8293`. Only GitHub's release-asset CDN may
follow the mirror redirect; cancellation is checked between download chunks and writes. There is no alternate
upstream URL for this generated package.

The source goes to `lsfg-packages/<sha256-of-dll>/`; the verified cache goes independently to
`lsfg-cache/<sha256-of-dll>/`. Existing valid caches are reused, partial destinations are never overwritten, and a
complete result is checked again before the UI marks LSFG ready. A verified Mirror installation always takes
precedence over saved, per-game and Steam-detected local folders. Its download consent is shell-wide, so optimization
from the banner or command palette opens it in any tab. If the managed DLL or cache later fails verification, only
that managed reference is cleared and the same package is offered again instead of retrying an invalid local source;
an unrelated user-chosen local folder is preserved but is not silently selected during Mirror recovery. This is app
data, never a game write. Selecting a multiplier still proposes `[LSFG] DllPath` and `ShaderDir` through the ordinary
settings review. Package readiness is not GPU, image-quality or runtime qualification, and Lossless Scaling terms
continue to apply.

For a different or user-owned build, the LSFG card finds the user's `lsfg-vk.dll` and prepares all 99 shaders on the
heavy worker lane. It uses a bounded
PE resource reader, statically linked SPIRV-Cross (`spirv-cross2` 0.7.2), and dynamically loaded Microsoft DXC
v1.8.2505.1. There is no Python, Wine, command-line compiler, or system DXC dependency. SM 6.0, `main`, `-O3`, and
the binding-to-register-space remap match `tools/lsfg-study/convert.py`; this does not enable native FP16.

DXC libraries are looked up beside the app executable, then in the app data folder under `dxc/v1.8.2505.1`.
If missing, the UI asks before downloading the pinned official Microsoft GitHub release over HTTPS. The only
redirect destination permitted is GitHub's release asset CDN (`release-assets.githubusercontent.com`). The download
has a 64 MiB cap, a timeout and a compiled-in SHA-256; archive extraction only accepts the needed library and
license filenames. Local preparation performs no other network operation. Tests use injected fetchers and never download.

App data is `$XDG_DATA_HOME/retoque` or `$HOME/.local/share/retoque` on Linux, `%LOCALAPPDATA%/Retoque` on Windows.
Completed shaders live in `lsfg-cache/<sha256-of-user-dll>/0.cso` through `98.cso`. Publication uses a temporary
sibling directory followed by rename; a manifest verifies the pipeline version and each shader's SHA-256 before
reuse. Cancel is checked between shaders and download chunks; an active DXC call completes before cancellation.
The source folder and all game folders are untouched during preparation. Enabling LSFG proposes `[LSFG] ShaderDir`
to that cache through the existing settings review, with `Z:\...` mapping under Wine/Proton. Cache readiness is
not GPU, image-quality or Windows runtime qualification.

The library entry point is `retoque_data::lsfg::ensure_lsfg_shaders` (or `lsfg_prepare::ensure_lsfg_shaders`), with
explicit source, data and executable directories, download consent, a cancellation flag and progress callback.
`lsfg_prepare::prepared_cache` verifies the app cache; `lsfg::lsfg_preparation_readiness` returns `Ready` for it. Existing `lsfg_readiness_for_game` continues to inspect the
actual game configuration, so a prepared but unconfigured app cache does not hide a game's invalid ShaderDir.
`lsfg_prepare::shader_dir_edit` returns the settings proposal for callers such as one-click optimization.

Windows kit builds run `bash tools/app/scripts/fetch-dxc.sh <kit-directory>` to download and verify the pinned
Windows package, stage `dxcompiler.dll` and `dxil.dll` beside the app, and include its license files. This is a
build-time download only, not a game payload. The workstation's `build-kit.sh` invokes this helper. Never put
Lossless Scaling DLLs, SPIR-V or generated `.cso` files into Git, the app or a game payload. The separately
authorized, pinned `retoque-components` package is the only distribution route for those files.

Offline parity/diagnostic runner (all paths are supplied explicitly):

```bash
cargo run -p retoque-data --example prepare_lsfg -- '<Lossless Scaling folder>' '<app data folder>' '<DXC library folder>'
```

## Official frame-generation cache and automatic review

The frame-generation card gets `sdli1995/dlssg_for_sm86` after confirmation from Retoque's component mirror (see
[Component mirror](#component-mirror)): the version and SHA-256 pinned by the mirror's `components.json`, else the
official GitHub release. Release 0.4.3 adds the optional `dlssg_sm86/rr` tree (ray reconstruction).
Upstream's `-bugfixN` re-releases (0.4.3-bugfix2) come from the catalog's separate `sm86_bugfix` entry, because apps
up to 0.3.4 refuse such a version in `sm86`; the newer of the two entries is offered.
A single detected RTX 20/30 gets this offer on first run. The download runs on the worker lane (synchronous
ureq/rustls), follows only approved HTTPS GitHub asset redirects, and is capped at 256 MiB compressed,
1 GiB expanded and 8192 entries. GitHub's SHA-256 digest is checked when present; the first accepted hash
for each version is recorded and a changed archive for that version is refused. Checking updates is also
an explicit network confirmation. No telemetry or game-folder writes occur in this step.

Only catalogued payload paths are extracted: `version.dll`, `dlssg_sm86.ini` and
`dlssg_sm86/{backend,kernels,runtime,xefg,sr}`. SR is optional for local FG-only imports but is included from
complete official releases because the M/L INT8 SR presets load it at runtime. Legal texts stay separately
in the app's `sm86-releases/<version>/notices` cache. Other safe members, including alternative proxies,
old archives and unknown future extras, are ignored and listed in `ignored-files.log`; unsafe names, links,
collisions, corrupt/truncated archives, excess sizes and missing required payloads are refused.

“Optimize automatically” combines recommendations and a known compatible NR model repair into one review.
Experimental Proton/Wine sm86 requires explicit selection; LSFG is included only when selected and ready.
`Prerequisite::LsfgShaders` starts (or joins) the automatic shader preparation in app data and resumes the
optimization for the same game and facts once the shaders are ready; a failure or a missing Lossless Scaling
folder applies nothing. App-data prerequisites finish before the game
review. Changing the selected game or opening another review invalidates the pending continuation.
The core's reviewed legacy transition backs up/removes a monolithic proxy and INI before new payload copies;
a second sm86 proxy is refused for manual reconciliation. Receipt v1 and running-game refusals still apply.
The frame-generation tile names `dlssg_for_sm86` and its detected proxy. Install reviews omit colliding Retoque
proxy names and choose a safe alternative before planning, including one-click optimization. With sm86 and a DLSSD
file, an absent/automatic `[DlssNr] ApplyAfterRR` gets a `true` proposal; an explicit user choice is preserved.

The game page's one primary button is this optimization, named for what it does there: “Install and optimize…”
for a game without Retoque, “Register and optimize…” for an install an old script made (registered under the proxy
name it already uses, such as `winmm.dll`), “Update and optimize…” when newer Retoque files are active (the update
goes into the same review), “Optimize…” once installed, and “Finish cleanup…” for an incomplete install. It always
installs when Retoque is missing, even if every other item is left out. The review is titled with the clicked label
without “…”, its confirm repeats that verb, and the toast says what was done (“Retoque installed and optimized ·
{game}”). Install or update alone, reinstall, uninstall, undo and the game folder sit in “More actions” beside it.
Tiles under the banner show the graphics card, Retoque, Neural Rendering, frame generation and the game's DLSS
files from facts already inspected.

The page has five tabs: Overview, Settings, Components, Before / after and Logs. Before install, Overview shows only
“What Retoque will do in this game” (the items that one-click review would include, read-only, with the install
options closed inside), plus the health check when it found something and ReShade when the game has it. After an
install under Proton or Wine, the launch option comes first in an accent card whose words follow the store (Steam
launch options; a `WINEDLLOVERRIDES` variable in Heroic or Lutris; any other launcher) until the newest log shows
Retoque loaded; it then stays under “Reinstall options”. ReShade stays folded unless the game has it. Components
groups the NR model, DLSS and frame generation (sm86 and LSFG side by side). The sm86 download is offered only
inside “Install and optimize” or on its card, never at startup, and the home screen has no model offer of its own.

“Before / after” compares the capture pairs in the game's `retoque-captures` folder. Its “Capture now” asks the
running game for a pair without its menu: only while a process holds the game folder, it leaves the runtime's empty
`dlssnr-capture.trigger` beside OptiScaler, waits for the game to take it and for the new pair to land, then shows
it. A request the game does not take within a few seconds (NR off, or a route that never reads it: Vulkan, native
D3D11, the proxy) is removed again, so it cannot fire at a later launch, and the page points to the in-game button,
which is also in the Neural Rendering panel's simple view.

“Last session” on the Overview tab reads the newest log the page already summarized (`retoque_data::session`,
bounded memory): real and on-screen frame rates from the runtime's periodic status lines, measured from the
time between them; the worst 5% of windows; how much of the session frame generation ran and what it multiplied;
the share of drops below 80% of the median; and the real rate over time. Its advice covers a base too low for
frame generation (under about 40 real fps), frequent drops (game streaming or too little free RAM), the
fakenvapi stand-in that hides DLSS frame generation, and NR switched off mid-session. Without status lines in the
log there is no card.

“Measurement” below it turns the runtime's GPU timing on (“Measure this game…”: `[DlssNr] GpuTiming=true` through
the ordinary settings review, so it is refused while the game runs and Undo takes it back), asks the user to play a
minute and close the game, and then reads the newest log's fence-confirmed evaluation samples
(`retoque_data::measure`): NR GPU time per frame (`dispatch_ms`, the median and the worst 5%), the model calls' part
of it, the pass count, the session's real frame rate and NR's share of the frame time. The runtime logs the passes'
sum, never a time per pass; resets and captures are left out; with model cadence the carried frames are counted
apart and no share is shown, because the samples cannot say how often the model ran. “Turn measurement off…” puts
the key back to Automatic (off). There is no offer on native Vulkan, which the runtime does not time, or with NR off.

The page reads a log through `retoque_data::logs::Follower`: a log that did not change is not read again, one that
only grew is read from where the last read stopped, and one that was replaced (a new session) from its start; the
answer is always what `logs::summarize` gives for the file as it is. The summary skips, in one pass per line, the
per-frame debug and trace lines that name nothing it reads. While a game runs and keeps writing its log, the page
reads what was added at most every two seconds, one read at a time; an older session chosen in the Logs tab stays
on screen meanwhile. The library's install states come from what the scan and status jobs saw in each folder, so
drawing the window reads no game file.

The top bar measures its buttons from their laid-out text: when the full set does not fit, the language selector,
Preferences, the game-list toggle and then Rescan library (least used first) move into one “More actions” menu (⋯)
at its end, each under its own label; the brand, the way back to the library and Commands stay.

Install options (proxy name, NR on, previews) sit closed at the end of the tab; the footer
holds one button naming the Retoque files in use (with “New release available” beside it when there is one), which
opens the “Retoque files” dialog with the payload sources and official releases.

A Wine or Proton prefix inside a scanned folder (a portable emulator kept with its own prefix), or added as a
folder itself, contributes the games installed in it but never its `drive_c/windows` tree (Wine's programs, DXVK's
and vkd3d's `dxgi.dll` / `d3d12.dll`) nor Steam's client stub as a folder to install into.

A store's uninstall removes only the files it installed, so a game folder can outlive its game with Retoque's
files in it. Discovery reports unregistered Steam folders with no executable and a Retoque marker
(`retoque_discovery::leftover`); the home screen offers them under “Left behind by uninstalled games”, and the
review lists per folder what goes and what stays. `retoque_core::leftovers` removes only files Retoque, OptiScaler,
sm86, ReShade or their caches put there, never follows links, keeps every other file (saves, store stamps) and
its folder, refuses a folder with an executable, and refuses a folder that changed since the review.

The app's icon is `crates/retoque-app/assets/retoque.svg` (a retouch stroke across coarse pixels): the window
uses its 256 px PNG, and on Windows `build.rs` embeds `retoque.ico` (16-256 px) and the version into the executable
with the MinGW `windres` (`WINDRES` overrides it; without one the build warns and the exe keeps the default icon).
On Linux the app registers itself at start (`desktop_entry.rs`): `packaging/linux/retoque.desktop` with
`Icon=retoque`, `StartupWMClass=retoque` (the window's app id) and `Exec`/`TryExec` set to the running executable goes
to `$XDG_DATA_HOME/applications/`, the PNG to `icons/hicolor/256x256/apps/retoque.png` and the SVG to
`icons/hicolor/scalable/apps/retoque.svg` there. The entry carries `X-Retoque-Managed=true`; one without it is the
user's and is never replaced. Nothing is written when the app runs from the temporary folder or with
`RETOQUE_NO_DESKTOP_ENTRY` set.

The root README shows the icon in `docs/images/retoque-header.svg` and `retoque-footer.svg`, generated by
`tools/make_readme_svgs.py` from the icon in `retoque-banner.svg` (its shapes repeated, with `theme.rs`'s colours,
as in the generated `retoque-routes*.svg`; change them together), and the window in `docs/images/retoque-app-*.png` (library,
game, settings, components; the wiki uses all four): the real app at 1600×1000 with `RETOQUE_LANG=en` and
`RETOQUE_NO_DESKTOP_ENTRY=1`, on a private X server so the window size is exact, where
`RETOQUE_SELECT=<part of a game's name>` opens that game's page and
`RETOQUE_TAB=settings|model|compare|logs` one of its tabs. Retake them when the look changes; a picture showing a
home path or another personal detail does not go into the repository.

“Preferences…” in the top bar holds what a game without Retoque starts from (NR on, keep ReShade, the loader file
name, and on Linux the driver's `_nvngx.dll`); a game that already has Retoque keeps its own. “In-game menu language”
(default: the app's own) applies to every game: each install, update and Optimize passes it to the engine as
`InstallOptions::menu_language`, which copies `translations/optional/<code>.lang` beside OptiScaler as
`OptiScaler.lang` (recorded in the receipt, so uninstall removes it), replaces or removes the one an install put there,
and leaves a file of the user's own alone with a note. The CLI and the scripts keep the file as it is. It also shows how much
the app's data folder takes. At startup `retoque_data::app_data` clears staging an interrupted import, download or
unpack left there (`.import-…`, `.download-…`, `.unpack-…`, `.prepare-…`, `*.json.tmp`) once it is a day old, in the
data folder and the folders directly inside it only, never following a link; catalogs, models and settings are never
candidates. Games Retoque has been run in are listed, one dated observation per row, in
[docs/games.md](../../docs/games.md).

On RTX 30 (Ampere) two tuning items come from one field session (Dying Light: The Beast, RTX 3060, Windows,
2026-11-10, DLSS-G through sm86 at 4.0x on screen with NR on): with sm86 and a game that ships DLSS-G,
`[FrameGen] FGNvngxReplacement=None` and `[DLSSG] OverrideInterpolationCount=2` (MFG x3; that session's x4 stuttered on
23-27 real frames per second); for a D3D12 game, `[DlssNr] PeripheryCompression=true` and `TransferStrength=1.5`. A
value already set (numbers compare as numbers) is not proposed again, and a frame count the game already has (x4
included) is kept as the user's choice; the "Last session" card still advises x3 on a low base. The card also says to
pick DLSS Balanced or Performance in the game below about 30 real frames per second: the DLSS mode is the game's
setting, which the app does not change. They never choose a frame-generation provider. RTX 20 and RTX 40+ get neither
until a game is measured there; one session is a starting point, not a qualification. With sm86 installed, the RTX 30
NR profile also proposes `WorkingScale=0.5` only when absent/auto: older runtime builds can read the
loader's spoofed Ada architecture and resolve auto to 1.0. Every explicit scale is preserved.

The kit builder can opt into `INCLUDE_OFFICIAL_SM86=1`. The `cache_sm86` example stores the exact archive plus
GitHub metadata in `first-run-cache/sm86`, requiring a published SHA-256 digest. The GUI verifies that cache
again and imports it after confirmation without downloading. `verify_sm86_cache` can exercise that import
against an explicit scratch catalog. These archives/runtimes are never committed. See the additional
[third-party notices](THIRD_PARTY_NOTICES.md); the full upstream package is not covered by its wrapper's MIT license.

## Per-game NVIDIA DLSS updates

The DLSS card downloads NVIDIA DLSS **310.9.16** SR/RR/FG after confirmation from Retoque's component mirror
(release `dlss-310.9.16`), falling back to the official `NVIDIA/DLSS` tag. Only a compiled pin table can introduce another version. SHA-256 and exact sizes are enforced for
each DLL and `LICENSE.txt`; legal text, version, source URL and hashes remain in `dlss/310.9.16` under app data.
These tag files are ordinary Git blobs, not LFS pointers. Redirects are restricted to approved GitHub raw/LFS/asset
hosts, HTTPS only. The app bundles no NVIDIA binary; the mirror hosts byte-identical copies. NVIDIA's separate
license applies.

The card reads bounded PE VERSIONINFO resources and shows each discovered path/version. Unknown PE versions stay
unknown. The additive `retoque_discovery::find_dlss_paths` returns all copies under the known game installation,
excluding links, reparse points and loader/catalog directories. Exhausted scan budgets fail closed. The updater
replaces only SR/RR/FG kinds already present, including Unreal plugin paths; newer/equal known versions are skipped.
It never adds a missing frame-generation DLL. “Optimize automatically” includes this only with its optional checkbox
selected (off by default); obtain the catalog first. Doctor reports known older versions as informational findings.

Every game change uses a sealed reviewed plan with regular v1 File/Backup records and the existing pending journal.
If all DLLs being replaced descend from the executable target, its ordinary receipt is reused. Otherwise the
known `install_dir` holds a separate `.retoque/receipt.txt`, with an owned `.retoque/dlss.txt` identity marker.
An unrelated root receipt is refused. Changing receipt roots requires restoring the previous layout first.
Running-game checks cover the whole install root and target, during planning and before each mutation.

The app's uninstall review restores the root receipt before the executable receipt. Partial operations are visible
in Doctor and can be reviewed again. **Legacy Bash/PowerShell uninstallers restore each v1 receipt only when invoked
at that receipt's directory**; uninstalling only the executable folder does not restore a separate root receipt.
A legacy partial uninstall may remove the root identity marker; preserve its receipt/backups and finish that same
legacy uninstall at the root. The app refuses to guess ownership when the marker has been lost or changed.
Concurrent external filesystem races retain the engine limitations documented in the core README.
Anti-cheat/game compatibility is not inferred from successful download or installation. The game page and
first install review show static anti-cheat evidence when found (see below). Tests use synthetic files and injected transports,
never real games or network requests, and do not qualify native Windows, Proton, GPU behavior or image quality.

## Official Retoque payload releases (`gabrielmaialva33/retoque`)

The “Retoque files” dialog, opened from the bottom status bar, supports three payload sources:

1. **Beside the app** (`OptiScaler.dll` and `nvngx.dll_dlssnr.dll` next to the executable, in `RETOQUE_SOURCE_DIR`, or in `x64/out` from a checkout)
2. **A chosen folder** picked by the user
3. **Our latest GitHub release** from `gabrielmaialva33/retoque` (`retoque_data::payload_fetch` and `retoque-app::payload_ui`)

Release assets follow [docs/releases/PAYLOAD.md](../../docs/releases/PAYLOAD.md):
`retoque-payload-<version>-x64.zip` (containing `OptiScaler.dll`, `nvngx.dll_dlssnr.dll`, release-configured
`OptiScaler.ini`, `Licenses/`, `translations/`, optional `OptiScaler/` and `RetoqueWindowHost.exe`) plus `SHA256SUMS`. Build them locally
from `x64/out` and the repository with:

```bash
bash tools/app/scripts/make-payload-release.sh --build-dir x64/out --out release/payload --version retoque-v0.3.7
```

The script checks the forwarder exports, verifies that `OptiScaler.dll` and `nvngx.dll_dlssnr.dll` have matching
PE `VERSIONINFO` file versions, applies the release INI defaults (`LogToFile=true`, `LogLevel=2`, `ShortcutKey=0x24`,
refusing any `Enabled=true`), enforces the forbidden-file guard (never NVIDIA models, `_nvngx.dll`, `dlssg_for_sm86`,
Lossless Scaling or `.pdb`/`.lib`/`.exp`/`.ilk` files), writes the archive and `SHA256SUMS`, and prints the
`gh release create` command it would run without executing it.

In the app, checking for updates or downloading a release requires explicit confirmation. Network requests use
synchronous `ureq` + `rustls` limited to `api.github.com/repos/gabrielmaialva33/retoque/releases`, that
repository's release download URLs, and GitHub's release asset CDNs (`release-assets.githubusercontent.com`,
`objects.githubusercontent.com`). The archive is verified against both `SHA256SUMS` and the GitHub asset SHA-256
digest, and only allowlisted paths are unpacked into app data (`payload-releases/<version>/payload`). When no
release has been published on GitHub yet, the app states so plainly and keeps the beside-app and chosen-folder
sources. When a newer payload is active, an installed game's page offers “Update and optimize…” (or “Update Retoque…”
under “More actions”), both through the normal reviewed install `Plan`.

When the library reports an available update, “Update all…” reviews every installed game, showing its current
and available build and explaining skipped games (running, incomplete, unregistered, unknown or already current).
Confirmation updates games sequentially through their individual sealed install plans, preserving each game's
loader, NR and ReShade choices rather than the installation defaults. No download is started by this action.
The result stays open with each game's outcome; a refused or stale plan is never silently rebuilt or forced.

## ReShade and add-ons

The game page can prepare **ReShade 6.8.0 with full add-on support** from the official `reshade.me` installer
(fetched from Retoque's component mirror first, same pins), with confirmation before HTTPS access. Both installer and extracted x64 DLL have compiled SHA-256/size pins.
The content-addressed app cache reuses the component catalog's capability-relative I/O and keeps the upstream
BSD-3-Clause license. A local DLL or appended-ZIP setup can also be imported; the standard limited build warns
that it cannot load external add-ons. No ReShade binary is committed or bundled in the app.

## Component mirror

Third-party downloads come first from release assets of `gabrielmaialva33/retoque-components`, kept apart from
this repository. Ordinary mirrored files are byte-identical copies of their upstream release files, and the app keeps
every upstream size/SHA-256 pin: a missing or altered mirror file falls back to the upstream URL and can never install
something the upstream pin would refuse (`retoque-data/src/mirror.rs`). Releases: `dlss-<version>` (NVIDIA DLSS
DLLs and `LICENSE.txt`), `reshade-<version>` (official installer), `sm86-<version>` (the official
`dlssg-release-*.zip`, upstream's `-bugfixN` re-releases included), `dlssnr-*` (the rhi-repo NR model archives, same tag and file names),
`catalog`
(`components.json` naming the offered sm86 release with its SHA-256, and `models.json`, a copy of ApolloF's catalog),
and `lsfg-3.1-<dll-hash-prefix>` (the generated ready package described above). The LSFG package is the explicit
exception to byte-identical upstream mirroring: its source DLL and conversion cache come from a maintainer-supplied
licensed installation, and its own compiled archive/DLL/DXIL pins replace an upstream fallback.

`scripts/build-components-mirror.py` downloads, verifies and stages the ordinary assets. LSFG is staged only by an
explicit local invocation, with no network or publication:

```bash
python3 -I tools/app/scripts/build-components-mirror.py --out <staging-dir> --only lsfg \
  --lsfg-source '<Lossless Scaling folder>' --lsfg-cache '<app-data>/lsfg-cache/<dll-sha256>'
```

The builder reproduces the archive deterministically and refuses any mismatch with the app's compiled pins. It writes
`SHA256SUMS` and a `publish.sh` that the maintainer reviews; every publication, including LSFG, remains a separate
manual `gh` step.

Retoque keeps its proxy and loads `ReShade64.dll` using `[Plugins] LoadReshade=true`. Installation refuses separate
proxy/executable directories, a remaining ReShade proxy (use the existing `keep_reshade` migration), and Special K.
Replacing a recognized limited companion preserves its original DLL in the ordinary v1 backup receipt. Unknown
companions are refused. Settings undo lives in receipt-owned `.retoque/reshade.ini`; the v1 receipt syntax is unchanged.
Uninstalling this component removes its own DLL or restores the original and reverses the loader setting, preserving
`ReShade.ini`, presets and shaders. Exact INI undo requires the recorded resulting bytes; changed unrelated settings
use a conservative key undo, while a changed loader key refuses restoration.

The add-on list follows `[ADDON] AddonPath` (non-recursive) and the case-sensitive ReShade `DisabledAddons` rules:
comma-separated entries with `,,` escaping and `name@filename` identities. Files are statically inspected, never loaded.
Drops and file selection propose receipt-owned copies, never moves; different same-name files are refused, and
identical preexisting files retain their ownership. Imports into the game root are refused when AddonPath points
elsewhere. Add-on toggles preserve other INI bytes and record sparse undo in `.retoque/addon-<hash>.ini`. Removing
an imported add-on restores its previous disabled state. External files are never removed by the add-on command.
Unresolved Wine drives, linked files, ambiguous casing and scan/size budgets fail closed. A custom AddonPath outside
the watched target needs a manual refresh after outside edits.

Only enabled modules whose filenames contain `renodx-dlss` are NR candidates; HDR-only RenoDX mods never change the
owner. The game page offers `[DlssNr] YieldToAddons=true` (absent/`auto` default) or expert `false`,
writing only after a choice and review. This is configured/static ownership, not proof that ReShade or the add-on
loaded; the runtime side is `[DlssNr] YieldToAddons` in OptiScaler (retoque/dlssnr/DlssNr_Consumers.h).
Doctor offers the same reviewed ReShade repair for missing/limited builds. Automatic optimization never installs
ReShade, even when it recommends it.

```sh
retoque reshade install --dry-run <game-dir> <ReShade64.dll-or-setup.exe>
retoque reshade install <game-dir>                    # cached official build, or explicit download prompt
retoque reshade uninstall --dry-run <game-dir>
retoque addon list <game-dir>
retoque addon add --dry-run <game-dir> <mod.addon64>
retoque addon disable <game-dir> <mod.addon64>
retoque addon enable <game-dir> <mod.addon64>
retoque addon remove <game-dir> <mod.addon64>
```

A setup dry-run stages extraction in a temporary directory, removed on exit; it never changes the game or publishes
the app cache. CLI `--yes-download` explicitly consents to the pinned official download; it does not bypass plan
refusals. Game changes are shown before apply. All operations share stale-plan and running-game guards. Neither
these host tests nor PE inspection qualify GPU behavior, game compatibility, or native Windows operation.

The legacy Bash/PowerShell uninstallers consume the normal v1 file/backup records, but do not replay the new
INI provenance. Use the app or CLI component/full uninstall for exact restoration of ReShade loader/add-on settings.

ReShade's default input mode (`[INPUT] InputProcessing=2`) gives its open overlay all mouse and keyboard input, and
its message hooks see input before OptiScaler's, so the Retoque menu cannot be used while both are open. Installing
the component sets `InputProcessing=1` in ReShade.ini (block only while the cursor is over ReShade's own windows),
with its own undo state; uninstall restores the previous mode unless the user changed it since. For a ReShade that
was already there, Doctor and the ReShade card offer the same reviewed edit. The legacy uninstallers leave that one
setting in place.

## Executable architecture and anti-cheat evidence

Installation refuses with exit **7** when at least one direct `.exe` has a readable PE header and every readable
PE executable is x86. Choose the folder with the 64-bit executable; a 32-bit-only game cannot load Retoque's x64
proxy. There is no override. x64 plus x86 is allowed with a note naming the x86 files. Missing/unreadable headers,
ARM64 and unknown machine types are never classified as x86. ARM64 is reported, not qualified or newly refused.
Status, settings and uninstall do not apply this refusal. The folder picker shows known bitness in words.
Core plans retain architecture evidence and recheck it at apply boundaries; a changed list needs a new review.

A bounded static scan under the game installation names anti-cheat products and their relative file/folder
indicators. It checks Easy Anti-Cheat, BattlEye, EA AntiCheat/Javelin, nProtect GameGuard, XIGNCODE3, PunkBuster
and Anti-Cheat Expert, using independently authored exact names, case-insensitively.
The scan examines at most 4096 entries through four directory levels below the root (entries at depth five),
resolves the selected root's ancestors (so a linked library mount works), skips links/reparse points at the
selected root or below it and never searches system folders or loads code. Limits and errors leave coverage
incomplete. Even a complete scan with no finding is not proof that anti-cheat is absent or that online play is safe.

The page shows one warning listing each product once, with paths under a closed Evidence fold. The review uses
the same compact shape; core/CLI/scripts print one note per product, retaining all its paths. A first reviewed installation with findings requires an explicit checkbox;
the controller also checks it, including Install and optimize. Confirming remembers the acknowledgment by game
identity and installation path in app preferences, with a serde default for old saved state. Canceling alone does
not save it. Later updates/settings do not ask again. A finding is not a ban verdict: proxy DLLs may trigger
anti-cheat and an account ban online; Retoque cannot determine this game's policy. No finding adds no warning.

CLI and both legacy scripts use the same exit 7 architecture refusal and anti-cheat plan notes, without an
acknowledgment flag or new dependency. Their folder-only interface scans only the supplied executable folder
and its descendants; the app knows the installation root and can also find evidence above a nested executable.
Script checks occur during planning; the core additionally rechecks architecture when applying the sealed plan.
The scripts' existing filesystem race limitations remain; these checks are not an OS transaction.

Public references behind the indicator vocabulary and risk wording include
[Epic's EAC integration documentation](https://dev.epicgames.com/docs/epic-online-services/trust-and-safety/anti-cheat-interfaces),
[BattlEye's FAQ](https://www.battleye.com/support/faq/),
[Even Balance's player FAQ](https://www.evenbalance.com/faq-players.html) and
[Wellbia's XIGNCODE FAQ](https://faq.wellbia.com/index_en.html).
These are filename heuristics, not signature verification or evidence that the product is currently running.
Synthetic tests do not qualify native Windows reparse races, game launch, anti-cheat policy, GPU behavior or bans.

## NR on any window (experimental, Windows only)

The Windows top bar opens **NR on any window** (**NR em qualquer janela**). The entry is absent from Linux builds.
Choose an open window or a countdown, a model from **Your models**, effect strength, processing scale, estimated
motion, interface protection, comparison and separate preview or overlay output. **Start…** reviews these choices
before preparing a private temporary session folder. The model is referenced by path, never copied into a game.
**Stop** works during startup too. Overlay output displays its **Ctrl+Alt+F10** disengage shortcut.

The capture component must be present with `OptiScaler.dll` and `nvngx.dll_dlssnr.dll` in the selected Retoque files
folder. A catalog query is read-only; a confirmed run copies those three files into a new session folder and edits
its own INI key by key. Settings are fixed for that session: stop and start again to change them. The app distinguishes
capture readiness from the host's NR-running event. Startup is bounded to 80 seconds (including the countdown);
Stop asks gracefully, then terminates the job after three seconds if needed. App management waits for the session
worker to finish before installing/updating files. Private run files are never updated in place while active.

`src/any_window/protocol.rs` is platform independent. Pipe lines, event queues and catalogs are bounded. Native
Windows uses `PROC_THREAD_ATTRIBUTE_JOB_LIST` at process creation with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`;
only the intended pipe handles are inherited. Refusals have English and pt-BR next steps, with raw details folded.
The screen is built on Linux only in the test harness, for synthetic `egui_kittest` states and offscreen renders.

Native Windows capture, child/job lifetime, keyboard/mouse pass-through, GPU/model execution, image quality and
latency remain **not qualified**. See [phase 4 implementation and Windows checklist](../../docs/dlssnr/design/nr-anything.md#implementation-phase-4).

## Explicit legacy API inspection

`retoque legacy-probe --exe <game executable>` (or `--pid <game PID>`) reads metadata for that single selection.
The default gives four answer lines and a hint; `--details` expands the evidence and route matrix, `--json` keeps
the complete bounded, redacted report, and `--lang en|pt-BR` selects explanations. Executable/process/launcher
bitness, imports, loaded modules and historical log callbacks stay separate. Without `--log`, only conventional
OptiScaler logs beside the selected executable are checked, newest first within fixed limits. Nothing is activated
or installed; partial evidence lowers confidence, with the full decision refusals retained in details/JSON.
See [usage, bounds and verification limits](LEGACY-PROBE.md). This diagnostic adds no main-view control or new
runtime route; native Windows inspection and memory cost still need qualification.
