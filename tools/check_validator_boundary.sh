#!/usr/bin/env bash
# Keeps the independent validator independent (ticket M4-22).
#   usage: check_validator_boundary.sh [repo-root]
#
# Scans engine/validator/ and fails (exit 1) when
#   1. a source or header includes an entry of the deny-list, tools/validator_deny_list.txt (the
#      one file to edit when the search gets a new directory; the entry is named in the message),
#      or anything that is not on the allow list below: the C++ standard library, the
#      validator's own headers, and the engine's MODEL headers. Any other header fails as "not on
#      the allow list", so a future search header cannot slip in under an innocent name;
#   2. code names a namespace that starts with a single-word deny-list entry, without an include;
#   3. its CMake files contain a deny-list entry (comments are skipped), or compile a file from
#      outside the directory (that would be shared code by the back door).
# Exit 2 when the directory is missing or holds no sources: a guard that scans nothing would
# pass for the wrong reason.
#
# To let the validator use one more model header, add it to ALLOWED_ENGINE_HEADERS in the same
# pull request that needs it, and say why in the review: the list is the boundary.
set -euo pipefail

root="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
dir="$root/engine/validator"

# Data types the validator reads. None of them contains search or evaluator logic.
ALLOWED_ENGINE_HEADERS=(
    actor constraint ids location problem_instance production_calendar result scene schedule
    status
)
# The deny-list lives in one file, tools/validator_deny_list.txt (how to extend it is written there).
# CUECUT_VALIDATOR_DENY_LIST points the check at another file; the tests use it.
deny_file="${CUECUT_VALIDATOR_DENY_LIST:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/validator_deny_list.txt}"
if [[ ! -f "$deny_file" ]]; then
    echo "check_validator_boundary: deny-list $deny_file does not exist" >&2
    exit 2
fi
deny=()      # every entry
deny_words=()  # entries that are a single word (no slash): also checked as namespaces
while IFS= read -r entry || [[ -n "$entry" ]]; do
    entry="${entry%%#*}"
    entry="${entry#"${entry%%[![:space:]]*}"}"
    entry="${entry%"${entry##*[![:space:]]}"}"
    [[ -z "$entry" ]] && continue
    deny+=("$entry")
    [[ "$entry" == */* ]] || deny_words+=("$entry")
done <"$deny_file"
if [[ ${#deny[@]} -eq 0 ]]; then
    echo "check_validator_boundary: deny-list $deny_file has no entries" >&2
    exit 2
fi
deny_regex="$(IFS='|'; echo "${deny_words[*]}")"

# The first deny-list entry that `text` contains, or nothing.
denied_entry() {
    local text="$1" entry
    for entry in "${deny[@]}"; do
        if [[ "$text" == *"$entry"* ]]; then
            printf '%s' "$entry"
            return 0
        fi
    done
    return 1
}

if [[ ! -d "$dir" ]]; then
    echo "check_validator_boundary: $dir does not exist" >&2
    exit 2
fi

mapfile -t sources < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' \
    -o -name '*.cc' -o -name '*.inl' \) | LC_ALL=C sort)
if [[ ${#sources[@]} -eq 0 ]]; then
    echo "check_validator_boundary: no sources under $dir" >&2
    exit 2
fi

failures=0
report() {  # file line reason text
    printf '%s:%s: %s\n    %s\n' "${1#"$root"/}" "$2" "$3" "$4"
    failures=$((failures + 1))
}

is_allowed_engine_header() {
    local name="$1" allowed
    for allowed in "${ALLOWED_ENGINE_HEADERS[@]}"; do
        [[ "$name" == "$allowed" ]] && return 0
    done
    return 1
}

for file in "${sources[@]}"; do
    # 1. includes
    while IFS= read -r hit; do
        [[ -z "$hit" ]] && continue
        line="${hit%%:*}"
        text="${hit#*:}"
        # <path> or "path"; anything else (a macro) cannot be checked, so it fails.
        if [[ "$text" =~ ^[[:space:]]*#[[:space:]]*include[[:space:]]*([\<\"])([^\>\"]*)[\>\"] ]]; then
            open="${BASH_REMATCH[1]}"
            path="${BASH_REMATCH[2]}"
        else
            report "$file" "$line" "include cannot be checked" "$text"
            continue
        fi
        if hit_entry="$(denied_entry "$path")"; then
            report "$file" "$line" "include is on the deny-list (entry \"$hit_entry\")" "$text"
        elif [[ "$open" == "<" && "$path" =~ ^[a-z_0-9]+(\.h)?$ ]]; then
            :  # standard library
        elif [[ "$path" =~ ^cuecut/validator/[A-Za-z_0-9/]+\.hpp$ ]]; then
            :  # the validator's own interface
        elif [[ "$path" =~ ^cuecut/engine/([a-z_0-9]+)\.hpp$ ]] &&
            is_allowed_engine_header "${BASH_REMATCH[1]}"; then
            :  # engine model header on the allow list
        elif [[ "$open" == '"' && "$path" =~ ^[A-Za-z_0-9.]+$ ]] &&
            [[ -n "$(find "$dir" -name "$path" -print -quit)" ]]; then
            :  # a private header inside engine/validator
        else
            report "$file" "$line" "header is not on the allow list" "$text"
        fi
    done < <(grep -nE '^[[:space:]]*#[[:space:]]*include' "$file" || true)

    # 2. a search or optimizer namespace named in code (comment lines are skipped)
    while IFS= read -r hit; do
        [[ -z "$hit" ]] && continue
        report "$file" "${hit%%:*}" "names a search or optimizer namespace" "${hit#*:}"
    done < <(grep -nE "(::|namespace[[:space:]]+)($deny_regex)" "$file" |
        grep -vE '^[0-9]+:[[:space:]]*(//|\*|/\*)' || true)
done

# 3. CMake files of the validator: no deny-list entry (comment lines are skipped) and no path
#    that leaves the directory.
while IFS= read -r cmake; do
    mapfile -t code_lines < <(grep -nvE '^[[:space:]]*#' "$cmake" || true)
    for hit in "${code_lines[@]}"; do
        text="${hit#*:}"
        if [[ "$text" == *"../"* ]] || entry="$(denied_entry "${text,,}")" ||
            entry="$(denied_entry "$text")"; then
            report "$cmake" "${hit%%:*}" "CMake links a search target or reaches outside the directory" \
                "$text"
        fi
    done
done < <(find "$dir" -type f \( -name CMakeLists.txt -o -name '*.cmake' \) | LC_ALL=C sort)

if [[ $failures -gt 0 ]]; then
    echo "check_validator_boundary: $failures violation(s): the validator must stay independent" \
        "of the search (docs/specs/validator.md)" >&2
    exit 1
fi
echo "check_validator_boundary: OK (${#sources[@]} files)"
