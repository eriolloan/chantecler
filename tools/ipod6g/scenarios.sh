#!/bin/bash
# Scenarios: drive the simulator over a fixed, invented library
# (fixture.py) and compare every capture with its blessed reference,
# pixel for pixel. A scenario is a directory under tools/ipod6g/scenarios/:
# `steps`, a shell fragment run with sim.sh's helpers (c, k, hold, shot)
# and `journal` below, and `ref/`, the blessed captures. One that needs
# settings other than a fresh install's carries them in `config.cfg`,
# files besides the fixture's in `disk/`, laid over it before the boot;
# one whose files change the library indexes it anew (dbwait).
#
#   scenarios.sh run [NAME...]    play and compare; exit 1 on any mismatch
#   scenarios.sh bless [NAME...]  adopt the last run's captures as references
#   scenarios.sh list
#
# Every run starts from a pristine disk: fixture content, a fresh install,
# the clock pinned to 10:08 and the battery to 80% through the control
# fifo, and the library database kept from the template's first indexing.
# The simulator does not see performance (no priorities, no disk waits):
# a scenario judges pixels, never durations — frames.txt budgets belong
# to device logs (verdict.sh). What it may judge besides pixels is a
# count the interface keeps (journal): which path the code took, where
# two paths draw the same screen.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SIMDIR=${SIMDIR:-$(cd "$HERE/../.." && pwd)/build-sim}
SCEN=$HERE/scenarios
WORK=${WORK:-/tmp/scenarios}
TMPL=$SIMDIR/fixture
FIX=$SIMDIR/fixdisk

# a pristine disk: fixture content, fresh install, the template's database
prepare() {
    [ -d "$TMPL/Music" ] || python3 "$HERE/fixture.py" "$TMPL" || exit 1
    rm -rf "$FIX"
    mkdir -p "$FIX"
    cp -r "$TMPL/Music" "$TMPL/Podcasts" "$TMPL/Playlists" "$FIX/"
    ( cd "$SIMDIR" && make install PREFIX="$FIX" ) >/dev/null || exit 1
    cp "$HERE/fonts"/*.fnt "$FIX/.rockbox/fonts/"
    [ -d "$TMPL/.db" ] && cp "$TMPL/.db"/* "$FIX/.rockbox/"
}

# the screen is at rest when two dumps a second apart agree on the left
# column — the home's cover mosaic on the right never stops turning
settle() {
    local prev= cur i
    for i in $(seq 1 60); do
        sleep 1
        shot .settle >/dev/null 2>&1 || continue
        cur=$(magick "$SHOTS/.settle.png" -crop 160x240+0+0 rgba:- | md5sum)
        [ "$cur" = "$prev" ] && { rm -f "$SHOTS/.settle.png"; return 0; }
        prev=$cur
    done
    echo "  settle: the screen never came to rest"
    return 1
}

boot() {
    export SIMROOT=$FIX SHOTS=$out
    . "$HERE/sim.sh"
    simr
    c "clock 10:08" "batt 80"
    settle
}

# the library indexed: the database's files there, and still for two
# seconds
dbwait() {
    local a= b i
    for i in $(seq 1 90); do
        sleep 2
        b=$(ls -l "$FIX/.rockbox"/database_* 2>/dev/null | md5sum)
        [ "$a" = "$b" ] && [ -e "$FIX/.rockbox/database_idx.tcd" ] && return 0
        a=$b
    done
    echo "no database after indexing; is Update Library needed?"
    return 1
}

# the template's database: made by the first run's first boot, kept so
# every later run starts committed
dbsnap() {
    [ -d "$TMPL/.db" ] && return 0
    dbwait || return 1
    mkdir -p "$TMPL/.db"
    cp "$FIX/.rockbox"/database_* "$TMPL/.db/"
    echo "  database kept for the template"
}

# journal PREFIX PATTERN...: the host takes the disk, the interface
# writes its frame log, and for every pair the line that starts with
# PREFIX must match PATTERN (both grep -E). The simulator is left on the
# USB screen: a scenario's last step, or its last before a restart.
journal() {
    local f=$FIX/.rockbox/frames.txt i rc=0
    rm -f "$f"
    c "key u"
    for i in $(seq 1 40); do
        grep -q '^budget v2:' "$f" 2>/dev/null && break     # its last line
        sleep 0.25
    done
    while [ $# -ge 2 ]; do
        grep -E "^$1" "$f" 2>/dev/null | grep -Eq -- "$2" || {
            echo "  journal: no \"$1\" line matches \"$2\"; the log says:"
            grep -E "^$1" "$f" 2>/dev/null | sed 's/^/    /'
            rc=1
        }
        shift 2
    done
    return $rc
}

# pixel equality; a visual diff is left next to a differing capture
same() {
    local ae
    ae=$(magick compare -metric AE "$1" "$2" "${2%.png}-diff.png" 2>&1)
    ae=${ae%% *}    # IM7 prints `0 (0)`
    [ "$ae" = "0" ] && { rm -f "${2%.png}-diff.png"; return 0; }
    return 1
}

run_one() {
    local name=$1 rc=0 f b ref
    echo "$name:"
    out=$WORK/$name
    rm -rf "$out"
    mkdir -p "$out"
    prepare
    [ -f "$SCEN/$name/config.cfg" ] && cp "$SCEN/$name/config.cfg" "$FIX/.rockbox/config.cfg"
    [ -d "$SCEN/$name/disk" ] && cp -r "$SCEN/$name/disk/." "$FIX/"
    boot || return 1
    dbsnap || return 1
    # not `( ... ) || rc=1`, and run_one's caller likewise: left of a
    # `||`, bash drops `set -e` all the way down, and a check that fails
    # in the middle of the steps is lost
    ( set -e; . "$SCEN/$name/steps" )
    [ $? -eq 0 ] || rc=1
    simq
    for f in "$out"/*.png; do
        [ -e "$f" ] || continue     # judged by its log alone
        b=$(basename "$f")
        ref=$SCEN/$name/ref/$b
        if [ ! -f "$ref" ]; then
            echo "  new   $b (no reference; bless to adopt)"
            rc=1
        elif same "$ref" "$f"; then
            echo "  ok    $b"
        else
            echo "  DIFF  $b -> ${f%.png}-diff.png"
            rc=1
        fi
    done
    return $rc
}

names() {
    [ $# -gt 0 ] && { printf '%s\n' "$@"; return; }
    ls "$SCEN" 2>/dev/null
}

cmd=${1:-run}
shift 2>/dev/null || true
case $cmd in
run)
    bad=0
    for n in $(names "$@"); do
        [ -f "$SCEN/$n/steps" ] || { echo "$n: no steps"; bad=1; continue; }
        run_one "$n"
        [ $? -eq 0 ] || bad=1
    done
    exit $bad
    ;;
bless)
    for n in $(names "$@"); do
        [ -d "$WORK/$n" ] || { echo "$n: no run to bless"; exit 1; }
        mkdir -p "$SCEN/$n/ref"
        for f in "$WORK/$n"/*.png; do
            [ -e "$f" ] || continue
            case $f in *-diff.png) continue ;; esac
            # a capture its reference already equals stays as committed:
            # the same pixels encode to different bytes from run to run
            ref=$SCEN/$n/ref/$(basename "$f")
            [ -f "$ref" ] && same "$ref" "$f" && continue
            cp "$f" "$SCEN/$n/ref/"
        done
        echo "$n: blessed"
    done
    ;;
list)
    names
    ;;
*)
    echo "usage: scenarios.sh run|bless|list [NAME...]"
    exit 2
    ;;
esac
