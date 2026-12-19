# How it works

Like OptiScaler, Retoque is one DLL that the game loads under a system DLL's name. It forwards
everything to the real system DLL, except the calls it is interested in: the game's upscaler calls and
its presents. That is where the Neural Rendering pass runs.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-routes.svg" width="100%" alt="What your game has, and where Retoque runs DLSS 5 Neural Rendering on it: after the upscaler on D3D12 and Vulkan, through the D3D11-to-D3D12 bridge, at present for games without an upscaler, before frame generation; then the default path through the forwarder and NVIDIA NGX to the model, which is not included." />
</div>

> [!NOTE]
> **Why a forwarder?** The model only answers callers whose module path contains `nvngx.dll`, so its
> calls go through `nvngx.dll_dlssnr.dll`, a small DLL built by this project. It contains no NVIDIA
> code. On D3D12, `[DlssNr] ModelLoader=direct` makes the same calls from `OptiScaler.dll` instead.

## Where the pass runs

Retoque runs the pass at one of two alternative placements: right after the upscaler, while the picture is still
linear and the HUD is not drawn yet, or at present time, on the finished picture before optional frame generation.

```mermaid
flowchart LR
    game([Game]) --> render["Render scene"]
    render --> up["DLSS / FSR / XeSS"]
    up --> nr1{{"NR after upscale<br/>HookMethod=1"}}
    nr1 --> hud["Draw HUD"]
    hud --> fg["Optional frame generation"]
    render --> finished["Finish frame and HUD<br/>with or without upscaling"]
    finished --> nr2{{"NR at present<br/>HookMethod=2"}}
    nr2 --> fg
    fg --> screen([Screen])

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class nr1,nr2 nr
```

These are alternative placements. On D3D12, `HookMethod=auto` defaults to `1` (after upscale), which leaves the HUD
untouched; `0` selects the route automatically and `2` requests presentation, which covers games with no upscaler
and sees the finished picture, HUD included. Native Vulkan uses `VulkanPresentHost` instead for presentation. An
experimental `Stage=1` can run NR before upscaling. The default loader uses the bundled forwarder; D3D12 also offers
`ModelLoader=direct`.

The picture above answers **which route your game takes**; the menu and `OptiScaler.log` say which one it did.

> [!TIP]
> A D3D11 game with no upscaler runs the pass on the bridge's own swapchain with `HookMethod=2`; that is
> decided when the swapchain is created, so changing it needs a restart. A D3D11 game that has an
> upscaler gets the pass when OptiScaler runs that upscaler through the bridge (one of the "w/Dx12"
> upscalers in its menu).

## Inside the pass

The model never sees the game's frame directly. Retoque prepares an input for it, runs it, and composes
the answer back into the game's own picture, keeping the game's colours and highlights.

```mermaid
flowchart LR
    frame["Game frame<br/>+ depth, motion vectors,<br/>exposure"] --> prep["Prepare the input<br/>white point, working scale,<br/>peripheral compression"]
    prep --> model["DLSS 5 NR model<br/>NGX feature 18"]
    model --> comp["Compose<br/>luminance ratio + OkLab hue<br/>(RenoDX's design)"]
    frame -.->|"the game's frame, kept"| comp
    comp --> mix["Transfer strength<br/>0 = the game's frame, bit for bit"]
    mix --> out["Back into the frame"]

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class model nr
```

Optional stages, all off or neutral by default:

- **Model cadence** runs the model on one frame in N and carries its result along the motion vectors in
  between. An FPS option; it costs some stability in motion.
- **Output stabilizer** holds still pixels steady, gated by the model's input, so moving pixels always
  show the current answer.
- **Highlight recovery** (from RTX Remix) keeps bright highlights closer to the game's frame.
