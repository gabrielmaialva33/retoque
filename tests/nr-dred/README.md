# nr-dred

The device-removal reporter (`retoque/dlssnr/DlssNr_Dred.cpp`, `[DlssNr] Dred`) runs exactly when the D3D12
device dies — the worst moment for a secondary bug. This suite holds its pure logic to host cases:

- the op, allocation-type and device-state tables, including the gaps (ops past the table print as their
  number, op 52 has a name);
- `Narrow`: hostile names (control characters, non-ASCII) become `?`, never leak raw, are cut at 96
  characters, and missing names read as `(unnamed)`;
- `ContextAt`: found by breadcrumb index, null strings never reported, reads bounded by the given count;
- the `ReportBreadcrumbNodes` walker: finished lists skipped, the stop marked (`>>`) with the operations
  around it, the walk and the shown lists bounded (4096 walked, 8 shown), lists without command history
  counted but not shown, the last context at or before the stop named;
- `ReportAllocations`: empty lists, the shown cap and the remaining count.

The functions are sliced out of the live source and compiled as they are under ASan/UBSan against
DRED-shaped fakes with the log captured into a string; a drift in the production file changes the slice,
not this runner. Four mutants (a finished list reported, an unbounded walk, an unsanitized name, a
null-string context used) must each break a case, and a mutant that stops the build is a drift failure,
not a pass.

Not covered: the COM entry points (`Enable`, `Report`, `Name`, the settings application and the D3d12Proxy
loading), the Win32 calls in `Report`, or any real driver's DRED output. No D3D12 runtime or GPU.