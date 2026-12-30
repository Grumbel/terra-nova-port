#!/bin/sh
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
# Plays parts of the game without a window and compares pictures.
# Usage: tests/play.sh PROGRAM GAME-DIRECTORY
set -eu
program=$1 game=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failed=0

# play NAME: runs the script from standard input behind the logos
play() {
    mkdir -p "$work/$1"
    { printf '%s\n' '2000 key 1' '6000 key 1' '9000 key 1' '11000 key 1'; cat; } |
        sed "s|@|$work/$1-|" >"$work/$1.txt"
    timeout 100 "$program" --headless --config-dir "$work/$1" --state-dir "$work/${2:-$1}" --script "$work/$1.txt" "$game" \
        >"$work/$1.log" 2>&1 || { echo "FAIL: $1 ended with an error"; tail -5 "$work/$1.log"; }
}

mission='14000 move -640 -480
14500 move 460 375
15600 click 0
18000 move -140 82
18500 click 0
24000 move 0 -15
24500 click 0'

check() { # check NAME same|differ PICTURE PICTURE
    if [ ! -s "$work/$3" ] || [ ! -s "$work/$4" ]; then
        result=missing
    elif cmp -s "$work/$3" "$work/$4"; then
        result=same
    else
        result=differ
    fi
    if [ $result = "$2" ]; then echo "ok: $1"; else echo "FAIL: $1 ($result)"; failed=1; fi
}

{ echo "$mission"; echo '30000 save @a.png
31500 save @b.png
31600 quit'; } | play idle &
walk='28000 axis 1 -32768
30000 save @a.png
30100 quit'
{ echo "$mission"; echo "$walk"; } | play walk &
# The first of these runs has failing divisions.
{ echo "$mission"; echo '28000 axis 0 32767
31600 pad 7
32800 axis 0 0
33000 pad 6
33500 save @a.png
33900 save @b.png
34000 pad 6
35000 save @c.png
35100 quit'; } | play strafe &
# The overlay remains visible on the frozen frame.
{ echo "$mission"; echo '26000 shot @a.png
26100 view 1
28500 shot @enhanced.png
28500 pad 6
29500 shot @b.png
30500 shot @c.png
30520 pad 12
30560 pad 12
30600 pad 12
30800 pad 0
31000 shot @graphics.png
31100 pad 14
31300 shot @original.png
31400 pad 14
31600 shot @restored.png
31700 quit'; } | play opengl &
# A head that looks elsewhere must not change the game, also after new views.
{ echo "$mission"; echo '26100 view 1
26200 look 30 10
33000 key 0x22
34000 key 0x22
35000 key 0x30
37000 shot @a.png
37500 shot @b.png
37600 quit'; } | play head &
{ echo '13000 move -640 -480
13500 move 186 424
14000 click 0
18000 key 1
22500 move -640 -480
22600 move 90 90
23000 pad 0
26000 move -640 -480
26200 move 200 120
26500 click 0
28000 move -640 -480
28200 move 253 356
28500 click 0
30000 quit'; } | play save &
# Save in a mission, walk, and repeat the same input after loading.
# Both intervals begin when the closing button is released.
{ echo "$mission"; echo '28000 pad 6
28200 pad 12
28400 pad 0
28600 pad 0
29000 axis 1 -32768
30200 axis 1 0
30800 pad 6
31000 pad 12
31200 pad 0
31400 pad 0
32100 pad 6
32300 pad 12
32500 pad 12
32700 pad 0
32900 pad 12
33100 pad 0
33500 axis 1 -32768
34700 axis 1 0
35300 pad 6
35500 pad 12
35700 pad 0
35900 pad 0
36300 quit'; } | play states &
wait
# Skip the timestamped header (40 bytes, RGB preview and header CRC).
# Equal compressed payloads compare all RAM, video, registers and devices.
states="$work/states/savestates"
header=$((40+160*120*3+4))
if cmp -s -i "$header" "$states/state-002.sav" "$states/state-003.sav"; then
    echo 'ok: loading and walking again reproduces machine state'
else
    echo 'FAIL: machine state differs after loading'; failed=1
    tail -6 "$work/states.log"
fi
# Start a fresh process with the first state and make the same walk.
cat >"$work/restart.txt" <<EOF
280 axis 1 -32768
1480 axis 1 0
2080 pad 6
2280 pad 12
2480 pad 0
2680 pad 0
3080 quit
EOF
if timeout 30 "$program" --headless --config-dir "$work/states" --state-dir "$work/states" \
    --load-state "$states/state-001.sav" --script "$work/restart.txt" "$game" \
    >"$work/restart.log" 2>&1 &&
    cmp -s -i "$header" "$states/state-002.sav" "$states/state-004.sav"; then
    echo 'ok: starting with --load-state reproduces machine state'
else
    echo 'FAIL: machine state differs after restart'; failed=1
    tail -6 "$work/restart.log"
fi
check 'the left stick walks forward' differ idle-a.png walk-a.png

# Earlier versions kept the installation's disabled joystick in TN.CFG.
# Keep a blank line to catch accidental rewrites of unrelated settings.
mkdir -p "$work/legacy/TNOVA"
{ printf '\r\n'; cat "$work/idle/TNOVA/TN.CFG"; } > "$work/expected.cfg"
sed 's/^joystick 0/joystick 3/' "$work/expected.cfg" > "$work/legacy/TNOVA/TN.CFG"
{ echo "$mission"; echo "$walk"; } | play legacy
check 'only the old joystick setting changes' same expected.cfg legacy/TNOVA/TN.CFG
check 'the stick walks forward with an old save' same walk-a.png legacy-a.png
check 'the pause stops the mission' same strafe-a.png strafe-b.png
check 'the mission goes on after it' differ strafe-b.png strafe-c.png
check 'OpenGL draws the view' differ opengl-a.png opengl-enhanced.png
check 'Start shows the port menu' differ opengl-enhanced.png opengl-b.png
check 'the view stays in the port menu' same opengl-b.png opengl-c.png
check 'the original view can be selected' differ opengl-graphics.png opengl-original.png
check 'switching back restores the same view' same opengl-graphics.png opengl-restored.png
check 'the game goes on while the head looks elsewhere' differ head-a.png head-b.png
if grep -q -i '^no opengl\|^shader:' "$work/opengl.log"; then
    echo 'FAIL: OpenGL reports errors'; failed=1; fi
if [ -s "$work/save/TNOVA/SAVE02.RES" ]; then echo 'ok: a game is saved'; else
    echo 'FAIL: no saved game'; failed=1; fi
exit $failed
