# XeFG foreign-present policy

`python3 tests/xefg-foreign-present/run.py` compiles the production policy in
`retoque/hooks/FgForeignPresentPolicy.h` under ASan/UBSan and checks the real `FGHooks::FGPresent` wiring.

The cases cover shutdown and non-XeFG pass-through rules, identical pointers, another interface pointer of the
registered COM object, a foreign object, failed identity queries, cached aliases and a newly registered object.
Source checks require the decision before frame counting, the FG mutex and dispatch, synthesized-FG/NR work,
V-Sync, Reflex notifications, borderless work and the FPS limiter. Foreign presents retain the caller's interval
and flags; XeFG's internal-present skips remain intact.

This is a CPU policy and source-placement check, not a COM/driver/GPU run. Lost Soul Aside still needs a native
Windows XeMFG run proving that the alias is recognized and generated frames resume. A swapchain-recreation case
must prove that an old XeFG swapchain presents without another dispatch or limiter sleep. DLSS-G and FSR-FG are
outside this policy.
