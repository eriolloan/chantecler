# Drive the UI simulator headless, on the host, through its control fifo.
# No X server and no window: the simulator runs on SDL's offscreen driver
# and reads its keys from the fifo (--ctrl, firmware/target/hosted/sdl).
# Source it:  . tools/ipod6g/sim.sh
#   simr               (re)start the simulator
#   simq               quit it
#   k KEY...           press keys: Escape=MENU Return=SELECT space=PLAY
#                      Up/Down=wheel Left/Right=prev/next
#   hold KEY SECONDS   long press
#   shot NAME [GEOM]   screen dump to $SHOTS/NAME.png, cut to WxH+X+Y
#   burst NAME N SECS  N dumps SECS apart, one strip in $SHOTS/NAME.png
SIMDIR=${SIMDIR:-$HOME/rockbox-fork/build-sim}
# the simulator's disk; set SIMROOT to run it on another one (--root)
SIMDISK=${SIMROOT:-$SIMDIR/simdisk}
SHOTS=${SHOTS:-/tmp/shots}
# in the runtime directory, where no other user can lay a fifo first
SIMFIFO=${SIMFIFO:-${XDG_RUNTIME_DIR:-/tmp}/rockbox-sim.ctrl}
SIMLOG=${SIMLOG:-/tmp/sim.log}
mkdir -p "$SHOTS"

# commands reach the simulator in the order they are written, delays
# included, so a dump never races the keys before it
c() { printf '%s\n' "$@" > "$SIMFIFO"; }

# detached: closing this shell leaves the simulator running
simr() {
    simq
    rm -f "$SIMFIFO" "$SIMDISK"/dump*.bmp
    ( cd "$SIMDIR" && SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy \
        setsid nohup ./rockboxui --nobackground ${SIMROOT:+--root "$SIMROOT"} \
        --ctrl "$SIMFIFO" > "$SIMLOG" 2>&1 & )
    local i
    for i in $(seq 1 60); do
        grep -q "^Control fifo:" "$SIMLOG" 2>/dev/null && break
        sleep 0.25
    done
    sleep 5         # boot, database load
}

simq() {
    pkill -9 -x rockboxui 2>/dev/null || true     # none running: fine
    sleep 0.5
    rm -f "$SIMFIFO"
}

k() {
    local key
    for key in "$@"; do c "key $key" "delay 150"; done
}

hold() { c "down $1" "delay $(awk "BEGIN{printf \"%d\", $2 * 1000}")" "up $1"; }

# Keypad 0 dumps the screen as a bmp into simdisk; names hold spaces
sim_dump_wait() {
    local i
    for i in $(seq 1 40); do
        ls "$SIMDISK"/dump*.bmp >/dev/null 2>&1 && { sleep 0.3; return 0; }
        sleep 0.25
    done
    return 1
}

shot() {
    rm -f "$SIMDISK"/dump*.bmp
    c "key Keypad_0"
    sim_dump_wait || { echo "no dump"; return 1; }
    local f
    f=$(ls -t "$SIMDISK"/dump*.bmp | head -1)
    magick "$f" ${2:+-crop "$2" +repage} "$SHOTS/$1.png" \
        && rm -f "$SIMDISK"/dump*.bmp
}

# dumps taken in the same second share a name: each frame is moved out
# before the next one is asked for
burst() {
    local S="$SIMDISK" D="$SHOTS/.burst" i f fs=()
    rm -rf "$D"; mkdir -p "$D"
    rm -f "$S"/dump*.bmp
    for i in $(seq 1 "$2"); do
        c "key Keypad_0"
        sim_dump_wait || break
        f=$(ls -t "$S"/dump*.bmp | head -1)
        mv "$f" "$D/$(printf '%03d' "$i").bmp"
        sleep "$3"
    done
    for f in "$D"/*.bmp; do fs+=("$f"); done
    magick "${fs[@]}" +append "$SHOTS/$1.png"
    rm -rf "$D"
    echo "${#fs[@]} frames"
}
