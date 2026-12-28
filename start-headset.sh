#!/usr/bin/env bash
# Copyright 2026, Patrick Carey
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs the glasses' or the headset's service for as long as one game runs. The module starts it with systemd-run --user
# (src/runtime.c), so it is a program of the desktop session: outside the container and the cut-off network the game is in.
#
#   start-headset.sh glasses|wivrn|sound GAME_PID
#
# What it says is in: journalctl --user -u 'pengvin-vr-*'
set -u
here=$(cd "$(dirname "$0")" && pwd)
run=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
game=$2
trap : TERM INT # a stop ends the service; what must come after it still does

case $1 in
glasses)
    mkdir -p "$run/pengvin-vr"
    rm -f "$run/pengvin-vr/comp_ipc" # the module asks for a service only when nothing listens there
    # The service ends with its input, which ends with the game.
    PENGUIN_RAYNEO_ENABLE=1 PENGUIN_RAYNEO_STATUS="$run/pengvin-vr/glasses" \
        "$here/glasses/bin/monado-service" < <(exec tail --pid="$game" -f /dev/null)
    echo "the glasses' service ended with $?"
    # A service that crashed leaves them in 3D. This does nothing when they are in 2D or unplugged.
    "$here/glasses/bin/penguinlens-2d"
    ;;
wivrn)
    tail --pid="$game" -f /dev/null &
    watch=$!
    # WiVRn quits when it may not announce itself on the network, as on SteamOS. Then once more without: the headset
    # connects by this machine's address. The system's own OpenXR setting is left alone; the module does not need it.
    for announce in "" --no-publish-service; do
        flatpak run --command=wivrn-server io.github.wivrn.wivrn --no-manage-active-runtime $announce < /dev/null &
        service=$!
        wait -n "$service" "$watch"
        kill -0 "$watch" 2>/dev/null || break
    done
    kill "$watch" 2>/dev/null
    kill -0 "$service" 2>/dev/null && flatpak run --command=wivrnctl io.github.wivrn.wivrn stop-server
    wait "$service"
    echo "WiVRn's server ended with $?"
    ;;
sound)
    # WiVRn makes a speaker for the headset, and nothing plays there unless it is sent there. The game's sound is, and
    # no other's. When the headset goes, so does its speaker, and the sound is by itself where it was before.
    command -v pw-cli > /dev/null && command -v pw-metadata > /dev/null || {
        echo "the game's sound stays where it is: pw-cli or pw-metadata is missing"
        exit 1
    }
    # The headset's speaker as "speaker", and the number of each stream of PengVIn's: by its own name, or by its
    # program's where it plays through PulseAudio.
    look() {
        pw-cli ls Node 2> /dev/null | awk '
            function done() { if (speaker) print "speaker"; if (plays && ours) print id "/" serial }
            /^[ \t]*id [0-9]+,/ { done(); id = $2 + 0; serial = speaker = plays = ours = 0; next }
            /object.serial = /  { gsub(/"/, "", $3); serial = $3 }
            /node.name = "wivrn.sink"/ { speaker = 1 }
            /media.class = "Stream\/Output\/Audio"/ { plays = 1 }
            /node.name = "pengvin-audio"/ || /application.name = "PengVIn"/ { ours = 1 }
            END { done() }'
    }
    sent=" "
    stop=
    trap 'stop=1' TERM INT
    while [[ ! $stop ]] && kill -0 "$game" 2> /dev/null; do
        seen=$(look)
        if [[ $seen == *speaker* ]]; then
            for stream in $seen; do
                [[ $stream == speaker || $sent == *" $stream "* ]] && continue
                pw-metadata "${stream%/*}" target.object wivrn.sink Spa:String > /dev/null || continue
                sent+="$stream "
                echo "the game's sound goes to the headset (stream $stream)"
            done
        fi
        sleep 2 &
        wait $! # so that a stop does not wait for it
    done
    if [[ $stop ]]; then # switched off: where the system has it
        for stream in $(look); do
            [[ $sent == *" $stream "* ]] && pw-metadata -d "${stream%/*}" target.object > /dev/null
        done
        echo "the game's sound is where the system has it"
    fi
    ;;
*)
    echo "usage: start-headset.sh glasses|wivrn|sound GAME_PID" >&2
    exit 2
    ;;
esac
