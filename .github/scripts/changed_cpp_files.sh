#!/usr/bin/env bash
# Prints the C++ source files clang-tidy should analyse.
#   usage: changed_cpp_files.sh <base-commit>
# Only .cpp files changed since <base-commit> are printed. All sources are
# printed instead when a header, a CMake file or .clang-tidy changed (headers
# have no compile command of their own), or when the base commit is unknown.
set -euo pipefail

base="${1:-}"
all_sources() { git ls-files '*.cpp'; }

if [[ -z "$base" || "$base" =~ ^0+$ ]] || ! git cat-file -e "${base}^{commit}" 2>/dev/null; then
    all_sources
    exit 0
fi

changed="$(git diff --name-only --diff-filter=ACMR "$base" HEAD -- \
    '*.cpp' '*.hpp' '*.h' '.clang-tidy' 'CMakeLists.txt' '**/CMakeLists.txt')"

if grep -qE '(\.hpp|\.h|\.clang-tidy|CMakeLists\.txt)$' <<<"$changed"; then
    all_sources
else
    grep -E '\.cpp$' <<<"$changed" || true
fi
