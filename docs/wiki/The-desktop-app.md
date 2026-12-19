# The desktop app

One installer and manager, in a window, for Linux and Windows. It finds your games (Steam, Heroic, Lutris, Epic, GOG
and folders you add), installs, updates and removes Retoque in each, changes a game's settings, chooses its NR model
and reads its logs. Review game changes before applying them: the app blocks installs, uninstalls and settings
changes while the game is running. It is built from this repository and has shipped for Windows and Linux since
`retoque-v0.3.0`; to run it from a checkout, use `cd tools/app && cargo run -p retoque-app`.

The pictures are the real app (`retoque-app` 0.3.5) on Linux, in English, with the games on the maintainer's machine.

## The library

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-library.png" width="100%" alt="The library: a grid of game covers under 'With Retoque 12', with a search box and the 'Needs attention', 'Installed only', 'Add folder…' and 'Your folders' controls.">

The header names the graphics card the app found. **Needs attention** shows updates, incomplete or unregistered
installs, and games with health-check warnings or errors; **Add folder…** takes a game the launchers do not know about.

## A game's page

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-game.png" width="100%" alt="Cyberpunk 2077's page: Optimize…, Play and More actions; tiles for the graphics card, Retoque, Neural Rendering, frame generation and DLSS; the Overview tab with the Steam launch option to paste.">

The tiles say what the game has: the graphics card, Retoque (up to date or not), Neural Rendering and its model, frame
generation and the game's DLSS files. **Optimize…** reviews the settings this card and game need in one plan. On
Proton the Overview shows the launch instructions; it also holds ReShade.

**Overview** includes launch instructions and ReShade. **Settings** explains selected options and lets you undo the
last change. **Components** covers NR models, DLSS, sm86 and LSFG. **Before / after** compares capture pairs;
**Capture now** writes a temporary request file while the game runs. **Logs** shows current and previous sessions.

## Settings

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-settings.png" width="100%" alt="The Settings tab: a filter box, 'Only changed', 'Undo last change…', and the Neural Rendering section with Automatic / On / Off and the NR stage.">

Selected options, grouped, with what **Automatic** means for each. Changes are saved for the next launch and are
blocked while the game runs; **Undo last change…** goes back one step.

## Components

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-components.png" width="100%" alt="The Components tab: the NR model this game uses, 310.9.16.0, from your models, marked compatible with the graphics card.">

The NR model for the game, the game's DLSS files, sm86 and LSFG. In **Your models**, import a file, choose **Use in
this game…** and confirm: the app keeps the file in its data folder and sets `[DlssNr] ModelFile` for the next
launch. The compatibility check does not prove the game loaded the model. The packages include no Lossless Scaling
shaders: the app can prepare a licensed local copy or, with confirmation, download a separate LSFG package subject
to Lossless Scaling's terms.

The build, the rules the app keeps and what its tests do not prove are in
[`tools/app/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md).
