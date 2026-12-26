# Vulkan GPU timer query readiness (host)

```bash
python3 tests/vulkan-query-readiness/run.py
python3 tests/run_all.py --only vulkan-query-readiness -v
```

The runner compiles the actual `GpuTime_Vk.h` classes (`GpuTime_Vk`, `ScopedGpuTime_Vk`) and every
method in `GpuTime_Vk.cpp`, removing only their platform includes and `#pragma once`. The Vulkan API,
`State`, logging and timeline-counter lookup are local fakes. It builds with `g++`, C++20, `-Wall -Wextra -Werror`, ASan and
UBSan in a temporary directory, and runs each case in a fresh process.

## Subject, and why it moved

Until the 2026-10-12 merge of `optiscaler/master`, this suite held `upscaler_time/UpscalerTime_Vk` to
our fix `05e0adb8`: publish a Vulkan upscaler time only when `vkGetQueryPoolResults` returns
`VK_SUCCESS`, because a `VK_NOT_READY` read hands back plausible garbage. Upstream `e199fac4` deleted
that class and replaced it with `gpu_time/GpuTime_Vk`, which every `Shader_Vk` now owns — the upscaler
features, RCAS, Output Scaling, the menu blur, and Neural Rendering's `DlssNr_Vk` and its
supersample legs. `GpuTime_Vk::ReadGpuTime` carries the same status guard, so the suite now holds that
class to it.

## Contract exercised

- No device, or a failed `vkCreateQueryPool`: nothing recorded, nothing polled, nothing destroyed.
  `ScopedGpuTime_Vk` with no timer or no command buffer does nothing.
- Start without End never arms a read.
- Eight start/end pairs in one pool. Start advances the ring and records a reset of its pair and a
  top-of-pipe timestamp; End records the bottom-of-pipe timestamp and arms the pair. A read goes from the
  newest pair to the oldest and leaves the last two alone, which may not be submitted yet, so a recording is
  read two recordings later. Pairs older than a published one are dropped.
- The published time is returned again until the next one finishes, and for at most 30 reads after the last
  Start (upstream `d2fd6af9`).
- Start on a pair used before queries it once and keeps its old start: a read that still returns that value
  belongs to the previous use and is not published.
- `VK_NOT_READY`, with plausible, partial or no writes: no publication, and the same pair is polled
  again until it succeeds; a published pair is not polled again.
- Query errors: no publication. The pair stays armed and is read again until it succeeds or the ring
  records over it (upstream's behaviour; the deleted class consumed an error once).
- A completed pair whose end precedes its start publishes nothing and is consumed.
- Success applies `timestampPeriod`. Poll flags are exactly `VK_QUERY_RESULT_64_BIT`: no WAIT or
  PARTIAL.
- The pool is destroyed with its timer, once, and abandoned at process shutdown.

Not filtered here, unlike the deleted class: a zero duration, and implausibly long ones. The caller
filters (`hkvkQueuePresentKHR` drops upscaler times of 100 ms and more).

## Vulkan w/Dx12 interop timing (2026-10-19)

The suite also compiles the upstream interop API and exercises missing counter lookup, overlapping
Evaluate rejection, ring exhaustion, timeline completion before timestamp polling, both availability
words, NOT_READY/error retries, the sample kept until the next one, and quarantine after aborted or markerless submits.
The fake API scripts only query/counter results; slot selection, reuse and publication execute the
production methods. These are host state-machine checks, not evidence of real GPU completion.

## RED / GREEN evidence

With the `result != VK_SUCCESS` return removed from `ReadGpuTime` (a scratch copy, 2026-10-12),
`not-ready-retry` and `errors` fail on their first publication check; with it, all seven cases pass.

## Limits

This proves the host readiness and consumption logic only. It does not establish submission, GPU
completion, synchronization or frame identity: a pair is reused every eight recordings, and
telling a previous use apart relies on its start timestamp having changed (the
[Vulkan query-results specification](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetQueryPoolResults.html)
describes the stale-availability hazard). It does not validate a real driver, timestamp valid bits or
wrap, multiple threads, or in-game statistics.
