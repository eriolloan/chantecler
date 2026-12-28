#!/bin/sh
# Builds and runs the fork's host tests: the shell's pure logic, compiled
# natively against the real headers, with the core's functions it calls
# defined by fake.c under it.
#
# Usage: tests/run.sh [name ...]       (default: every t_*.c here)
# Exit 0 all passed, 1 a failure, 2 the harness could not build.
#
# The compiler flags are not written down twice: they are read from the
# simulator build, so a flag that changes there changes here too. That
# build must exist (../../build-sim), as it must for scenarios.sh.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
sim="$root/build-sim"
out="${TMPDIR:-/tmp}/rbtests"

[ -d "$sim" ] || { echo "no $sim: ../tools/configure && make it first"; exit 2; }

# the real compile line for one shell file, minus its -o and -c
probe="$out/cc.txt"
mkdir -p "$out"
touch "$root/apps/shell/playlists.c"
(cd "$sim" && make VERBOSE=1 V=1 SILENT= 2>&1) | grep -m1 -- '-c .*playlists\.c' \
    | sed 's/ -o [^ ]*//; s/ -c / /; s#[^ ]*/apps/shell/playlists\.c##' > "$probe"
[ -s "$probe" ] || { echo "could not read the simulator's compile line"; exit 2; }
CC=$(cut -d' ' -f1 "$probe")
FLAGS=$(cut -d' ' -f2- "$probe")

FLAGS="$FLAGS -I$here -g"

tests=${*:-$(cd "$here" && ls t_*.c | sed 's/^t_//; s/\.c$//')}
fail=0
for t in $tests; do
    src="$here/t_$t.c"
    [ -f "$src" ] || { echo "no such test: $t"; exit 2; }
    uses=$(sed -n "s/^ *\* *uses: *//p" "$src" | tr ' ' '\n' \
           | sed "s#^#$root/apps/shell/#" | tr '\n' ' ')
    # eval: the line carries the core's quoted -D values as the shell gave them
    eval "$CC $FLAGS -o '$out/$t' '$src' '$here/fake.c' '$here/hostfs.c' $uses" \
        || { echo "$t: did not build"; exit 2; }
    if "$out/$t"; then :; else fail=1; fi
done
exit $fail
