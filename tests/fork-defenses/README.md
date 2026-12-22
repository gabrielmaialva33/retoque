# Small defenses from the forks

`python3 tests/fork-defenses/run.py`

Compiles the production code of three small rules over fakes, then breaks each rule and expects the cases to fail:

- `LowLatencyNotice.h` and its use: the overlay says why nothing lowers the latency only while OptiScaler's own frame
  generation runs and no output slept for 500 ms and 20 presents.
- `HookNvApiForOwnStreamline`: nvapi is hooked before each `slInit` of OptiScaler's own, on Nvidia, once.
- The menu input of a game that makes its window messages from polled keys (`PolledMenuInput`, Assetto Corsa): the mouse
  and the menu shortcut stay visible to it, everything else stays blocked, and polling cannot release a click the menu
  has not seen yet.

The hidden 1x1 swapchain rule is in `vulkan-menu-lifecycle`. Not covered: Assetto Corsa itself, a game that never loads
nvapi, and how the overlay's line looks in a game.
