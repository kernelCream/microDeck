#!/bin/bash
# Plays scripts/NAME.txt for each NAME given (all of them with none), side by side, each on a fresh system of its own,
# and leaves the pictures in out/. The card has a few files on it; the maps scripts also get the city packs in $MAPS
# (the Maps app's own Atlanta by default), and the pretend GPS module walks about there.
cd "$(dirname "$0")" || exit 1
[ $# = 0 ] && set -- $(cd scripts && ls *.txt | sed 's/.txt//')
one() {
    local d=build/shots/$1
    rm -rf "$d"; mkdir -p "$d/fs" "$d/sd/Music" "$d/sd/Trips" "$d/sd/Pictures"
    printf '# Trip notes\n\nLeave at 9, train from platform 2.\nBring the charger.\n' > "$d/sd/Trips/Saturday.md"
    printf '#!/bin/bash\n# say hello to everybody\nname="microDeck"\nfor i in 1 2 3; do\n    echo "Hello $i from $name"\ndone\n' > "$d/sd/hello.sh"
    case $1 in academy*) cp -r "${ACADEMY:-../../../../data/academy/pack-sample/academy}" "$d/sd/academy" ;; esac
    case $1 in maps*|looks*)
        mkdir -p "$d/sd/maps"; cp -r "${MAPS:-../../../../apps/tinydeck-maps/release/sdcard/maps}"/*/ "$d/sd/maps/" 2>/dev/null
        export GPS_AT=${GPS_AT-33.7857,-84.3733} ;;
    esac
    # MicroAI: a pretend Gemini, unless GEMINI is another address, and an older chat or two. KEY: a file with a real key
    case $1 in microai*)
        export GEMINI=${GEMINI:-http://127.0.0.1:$((20000 + ($$ + ${#1} * 7) % 20000))}
        case $GEMINI in http://127.*) python3 gemini_fake.py "${GEMINI##*:}" & local fake=$! ;; esac
        mkdir -p "$d/sd/microai/chats"
        printf 'gemini_key = %s\n' "$([ -n "$KEY" ] && cat "$KEY" || echo test-key-test-key-test-key)" > "$d/sd/microai/config.txt"
        [ "$1" = microai-key ] && rm "$d/sd/microai/config.txt"
        printf '# MicroAI chat\n\n### You\n\nHow do I sharpen a kitchen knife?\n\n### Gemini 3.6 Flash\n\nOn a **whetstone**, at about 15 degrees.\n' > "$d/sd/microai/chats/2026-12-20_101500.md"
        printf '# Plan a day in Porto\n\n### You\n\nPlan a day in Porto\n\n### Gemini 3.8 Flash\n\n1. Ribeira\n2. The bridge\n' > "$d/sd/microai/chats/2026-12-27_081500.md"
        touch -d 2026-12-20T10:15 "$d/sd/microai/chats/2026-12-20_101500.md"; touch -d 2026-12-27T08:15 "$d/sd/microai/chats/2026-12-27_081500.md" ;;
    esac
    [ -n "$LOOK" ] && { mkdir -p "$d/fs/home/deck/.config"; printf '%b' "$LOOK" > "$d/fs/home/deck/.config/tandem.conf"; }   # settings to begin with
    TANDEM_ROOT=$d/fs timeout 100 ./build/sim "scripts/$1.txt" || echo "$1: failed ($?)"
    [ -n "$fake" ] && kill $fake
    case $1 in microai*) rm -f "$d/sd/microai/config.txt" ;; esac   # it may have been a real key
}
for n; do one "$n" & done
wait
