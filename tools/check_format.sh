#!/usr/bin/env bash
# Run from the repository root. clang-format 22 reads generated paths from .clang-format-ignore.
set -euo pipefail
formatter=${CLANG_FORMAT:-clang-format}
version=$("$formatter" --version)
echo "$version"
[[ $version == *"version 22."* ]] || { echo "Expected clang-format 22" >&2; exit 1; }

git ls-files -z -- OptiScaler retoque |
    grep -zE '\.([cC](c|pp|xx|\+\+)?|[hH]h?(pp|xx|\+\+)?|ino|pde|proto|cu)$' |
    grep -zEv '^(OptiScaler|retoque)/include/|/external/' |
    xargs -0 -r "$formatter" --dry-run --Werror --style=file
