# ci-selection

Which changed paths select which CI checks (`tools/ci_changes.py`), the function `nr-tests.yml` uses to
skip whole jobs on unrelated PRs. Pure Python; no CI execution.

Covered:

- `non_host_suites()` returns exactly the registry's `wine` and `wip` suite directories (looked up by
  `path`, not by suite name), so a tier edit or rename is seen here;
- every registered tier is one of `host`/`wine`/`wip`;
- edits under a wine/wip suite select nothing, host suites and the shared driver/support files select
  the host tier, and a wine edit next to a source change still selects the host tier;
- `.github/` and the classifier itself select everything; `tools/app/`, docs and the SVG generator keep
  their existing rules; source-tree edits request formatting;
- over a synthetic registry: the mapping follows `path` values, `wip` suites are exempt, and an
  unreadable registry falls back to the full host tier rather than skipping it.

Not covered: GitHub's own path-filter behavior, YAML parsing of the workflow, or that the printed
`host=/app=/format=` outputs actually drive jobs.