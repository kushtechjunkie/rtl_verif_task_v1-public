#!/usr/bin/env bash
# Usage: ./tests/run.sh {visible|all} CANDIDATE_DIR
#
# Runs every CANDIDATE_DIR/cases/*.case on prebuilt simulators. tests/visible/bin/ref is the correct
# design. The broken versions are the names in tests/visible/mutants.txt, plus tests/hidden/mutants.txt
# for "all". Each simulator is tests/visible/tb.cpp built with Verilator 5.006 around one design.
#
# One PASS or FAIL line per check; exit 0 only if all pass.
#   clean       every case passes on the correct design, and the suite is within the limits: at most
#               150 case files, at most 4 MB each, a limit of at most 1,000,000 edges in each case,
#               and at most 4,000,000 edges in total (each case counted up to its last done handshake,
#               as the correct design reports it)
#   kill-NAME   at least one case fails on broken version NAME. Reported as FAIL when clean fails.
#
# Runs are deterministic: a case's timing depends only on its seed and settings. Each simulator run
# has a CASE_TIMEOUT (default 120 s); a run that hits it counts as a failure.
set -uo pipefail
export LC_ALL=C
unset CDPATH
if [[ $# != 2 || ( $1 != visible && $1 != all ) ]]; then
    printf 'Usage: %s {visible|all} CANDIDATE_DIR\n' "$0" >&2; exit 1
fi
tests_dir=$(cd -- "$(dirname -- "$0")" && pwd) || exit 1
cand=$(cd -- "$2" && pwd) || exit 1
suites=(visible); [[ $1 == all ]] && suites+=(hidden)
case_timeout=${CASE_TIMEOUT:-120}
jobs=$(nproc 2>/dev/null || echo 1)

mutants=()
for s in "${suites[@]}"; do
    mapfile -t names <"$tests_dir/$s/mutants.txt" || { echo "FAIL $s/suite (no mutants.txt)"; exit 1; }
    for n in "${names[@]}"; do
        [[ -x $tests_dir/$s/bin/$n ]] || { echo "FAIL $s/kill-$n (simulator missing)"; exit 1; }
        mutants+=("$s/$n")
    done
done

scratch=$(mktemp -d) || exit 1
trap 'rm -rf -- "$scratch"' EXIT
shopt -s nullglob
cases=("$cand"/cases/*.case)
shopt -u nullglob

# clean: check the limits, then run every case on the correct design
clean=1
why=""
if (( ${#cases[@]} == 0 )); then clean=0; why="no case files"
elif (( ${#cases[@]} > 150 )); then clean=0; why="${#cases[@]} case files, limit 150"
else
    for c in "${cases[@]}"; do
        sz=$(stat -c %s -- "$c")
        if (( sz > 4194304 )); then clean=0; why="$(basename "$c") is $sz bytes, limit 4 MB"; break; fi
        lim=$(awk '$1 == "limit" { v = $2 } END { print (v == "" ? 2000000 : v) }' "$c")
        if [[ ! $lim =~ ^[0-9]+$ ]] || (( lim > 1000000 )); then clean=0; why="$(basename "$c") has limit $lim, at most 1000000"; break; fi
    done
fi
run_case() {   # run_case SIM CASE -> prints "PASS cycles" or "FAIL ..."
    local out
    out=$(timeout "${case_timeout}s" "$1" "$2" 2>&1 | tail -n 1)
    if [[ $out == CASE_COMPLETE* ]]; then echo "PASS ${out##* }"; else echo "FAIL ${out:-timeout}"; fi
}
export -f run_case; export case_timeout
if (( clean )); then
    printf '%s\n' "${cases[@]}" | xargs -P "$jobs" -I{} bash -c 'printf "%s %s\n" "$(basename "$1")" "$(run_case "$0" "$1")"' \
        "$tests_dir/visible/bin/ref" {} >"$scratch/ref.txt"
    if grep -q ' FAIL' "$scratch/ref.txt"; then
        clean=0; why="fails on the correct design: $(grep -m1 ' FAIL' "$scratch/ref.txt")"
    else
        total=$(awk '{ t += $3 } END { print t + 0 }' "$scratch/ref.txt")
        if (( total > 4000000 )); then clean=0; why="$total edges in total, limit 4000000"; fi
    fi
fi
status=0
if (( clean )); then
    echo "PASS clean"
    echo "suite: ${#cases[@]} cases, $total edges on the correct design" >&2
else
    echo "FAIL clean"; echo "$why" >&2; status=1
fi

# kill checks: for each broken version, stop at the first case that fails
kill_one() {   # kill_one SUITE/NAME
    local sim=$tests_dir/${1%%/*}/bin/${1#*/} c r
    for c in "${cases[@]}"; do
        r=$(run_case "$sim" "$c")
        if [[ $r == FAIL* ]]; then echo "killed $(basename "$c")"; return; fi
    done
    echo "survived"
}
export -f kill_one; export tests_dir
if (( clean )); then
    export cases_list="$scratch/cases.txt"
    printf '%s\n' "${cases[@]}" >"$cases_list"
    printf '%s\n' "${mutants[@]}" | xargs -P "$jobs" -I{} bash -c \
        'mapfile -t cases <"$cases_list"; printf "%s %s\n" "$1" "$(kill_one "$1")"' _ {} >"$scratch/kill.txt"
fi
for m in "${mutants[@]}"; do
    if (( ! clean )); then echo "FAIL ${m%%/*}/kill-${m#*/} (gated: clean failed)"; status=1; continue; fi
    r=$(awk -v m="$m" '$1 == m { $1 = ""; print substr($0, 2) }' "$scratch/kill.txt")
    if [[ $r == killed* ]]; then echo "PASS ${m%%/*}/kill-${m#*/}"; echo "${m#*/}: $r" >&2
    else echo "FAIL ${m%%/*}/kill-${m#*/}"; status=1; fi
done
exit "$status"
