# Window host self-test contracts

`python3 tests/run_all.py --only nr-window-self-test --strict` compiles the shipping portable headers with
ASan/UBSan. Synthetic outcomes exercise the independent duration cutoff, command isolation, own-source exception,
removed-fence sentinel, model vs output failure, overlay visibility, counters and whole-run nearest ranks. Python
parses the emitted JSON, including null samples and escaped diagnostics. It does not start the runner, a Windows
process, WGC or a model. See the [native procedure](../../retoque/window_host/README.md).
