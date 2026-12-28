#!/bin/bash
# The gate: everything this computer can judge, one verdict.
#
#   check.sh [STEP...]      default: every step, in this order
#
#   sim        the simulator builds: no error, no warning
#   device     the device firmware builds: the same
#   tests      the host tests (tests/run.sh)
#   deps       the module graph against its base (deps.py check)
#   docs       MODULES.md written again from the code, then every name
#              the documents point at exists (docsync.py)
#   diff       git diff --check, and no /* DIAG */ probe left in the shell
#   scenarios  every scenario, pixel for pixel (scenarios.sh run); minutes
#
# Exit 0 when every step asked for passed, 1 otherwise. A failed step
# does not stop the others, except the ones that would judge what it
# failed to build: tests and scenarios read the simulator, deps and docs
# the device's objects. Each step's full output is kept in $OUT/STEP.log.
#
# One step writes: docs rewrites MODULES.md when the code moved, and
# says so. That file goes in the commit with the code that moved it.
#
# What it cannot judge: timing and the disk. Those are the device's, with
# frames.txt and verdict.sh.
#
# A build only names the warnings of the files it compiles again: the
# gate holds because no commit goes in with one, not because it rebuilds.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/check}
ALL="sim device tests deps docs diff scenarios"
mkdir -p "$OUT"

# no error, no warning, and make itself content
build() {
    [ -d "$ROOT/$1" ] || { echo "no $1: tools/configure it first (ARCHITECTURE.md, Building)"; return 1; }
    ( cd "$ROOT/$1" && make -j"$(nproc)" 2>&1 ) > "$OUT/$1.out"
    local rc=$?
    grep -E "error:|warning:|\*\*\*" "$OUT/$1.out" && return 1
    [ $rc = 0 ] || tail -5 "$OUT/$1.out"
    return $rc
}

step_sim()       { build build-sim; }
step_device()    { PATH=$HOME/rbdev/bin:$PATH build build-ipod6g; }
step_tests()     { "$HERE/tests/run.sh"; }
step_deps()      { "$HERE/deps.py" check; }
step_docs()      { "$HERE/docsync.py"; }
step_scenarios() { "$HERE/scenarios.sh" run; }
step_diff() {
    local rc=0
    git -C "$ROOT" diff --check HEAD || rc=1
    if grep -rn '/\* DIAG \*/' "$ROOT/apps/shell"; then
        echo "a DIAG probe is still in the shell"
        rc=1
    fi
    return $rc
}

needs() {
    case $1 in
    tests|scenarios) echo sim ;;
    deps|docs)       echo device ;;
    esac
}

steps=${*:-$ALL}
for s in $steps; do
    case " $ALL " in *" $s "*) ;; *) echo "no such step: $s (steps: $ALL)"; exit 2 ;; esac
done

failed=" "
summary=
for s in $steps; do
    dep=$(needs "$s")
    if [ -n "$dep" ] && [ "${failed#* $dep }" != "$failed" ]; then
        summary="$summary$(printf '%-10s skipped: %s failed' "$s" "$dep")\n"
        failed="$failed$s "
        continue
    fi
    echo "== $s"
    t0=$SECONDS
    if "step_$s" 2>&1 | tee "$OUT/$s.log"; [ "${PIPESTATUS[0]}" = 0 ]; then
        summary="$summary$(printf '%-10s ok    %3d s' "$s" $((SECONDS - t0)))\n"
    else
        summary="$summary$(printf '%-10s FAIL  %3d s  %s' "$s" $((SECONDS - t0)) "$OUT/$s.log")\n"
        failed="$failed$s "
    fi
done

echo
printf '%b' "$summary"
[ "$failed" = " " ] && { echo "CHECK OK"; exit 0; }
echo "CHECK FAILED:$failed"
exit 1
