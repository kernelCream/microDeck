#!/bin/bash
# Runs the checks side by side, each on a system of its own. SAN=address,undefined (or thread) for the careful builds.
#   ./tests.sh [group...]
cd "$(dirname "$0")" || exit 1
B=build${SAN:+-${SAN//,/-}}
mkdir -p "$B"
make -j8 ${SAN:+SAN=-fsanitize=$SAN} B="$B" "$B/tests" > "$B/make.log" 2>&1 || { grep -E "error|undefined|multiple" "$B/make.log" | head -30; echo "build failed"; exit 1; }
[ $# = 0 ] && set -- unit card wire shell desk nav edges editor python ssh maps academy microai rally rallyapp level xray monkey
RUN=; [ "$SAN" = thread ] && RUN="setarch -R"   # its memory map and address randomisation do not get along
one() {
    local t0=$SECONDS
    local d=$B/t/$1
    rm -rf "$d"; mkdir -p "$d/fs" "$d/sd"
    # a city for Maps: MAPS=folder of packs (one made with tools/mkmap.py has trails too), or the Maps app's own Atlanta
    case $1 in maps|monkey) mkdir -p "$d/sd/maps"; cp -r "${MAPS:-../../../../apps/tinydeck-maps/release/sdcard/maps}"/*/ "$d/sd/maps/" 2>/dev/null; export GPS_AT=33.7857,-84.3733 ;; esac
    # the Academy's sample courses: ACADEMY=another pack's folder
    case $1 in academy|desk|monkey) cp -r "${ACADEMY:-../../../../data/academy/pack-sample/academy}" "$d/sd/academy" 2>/dev/null ;; esac
    # Python's scripts, and what CPython says to them
    if [ "$1" = python ]; then
        mkdir -p "$d/sd/py" "$d/cp"
        cp snakebyte_check.py "$d/sd/"
        for p in python/*.py; do
            local n=${p##*/}
            cp "$p" "$d/sd/py/"
            mkdir -p "$d/cp/$n"
            (cd "$d/cp/$n" && PYTHONHASHSEED=0 python3 "$OLDPWD/$p" one 'two 2' > out 2> err; echo "[$?]" >> out; cp out "$OLDPWD/$d/sd/py/$n.want") &
        done
        wait
    fi
    # ssh: real OpenSSH servers of our own, for this computer only (127.0.0.1), on ports nobody else has, with keys and a home folder
    # made for them: nothing touches ~/.ssh. PARAMIKO=folder with that module for the servers that ask for a password
    local kill=()
    if [ "$1" = ssh ]; then
        [ -x /usr/sbin/sshd ] || { echo "ssh: skipped, there's no /usr/sbin/sshd here"; return; }
        local k=$PWD/$d/sd/ssh p=$((20000 + $$ % 20000))
        mkdir -p "$k/files/deep/er" "$k/home"; chmod 700 "$k" "$k/home"
        for t in ed25519 ecdsa rsa; do
            ssh-keygen -q -t $t -N '' -C "pc $t" -f "$k/$t"; ssh-keygen -q -t $t -N 'secret 1' -f "$k/${t}_p"; ssh-keygen -q -t $t -N '' -f "$k/host_$t"; ssh-keygen -q -t $t -N '' -f "$k/other_$t"
        done
        ssh-keygen -q -t rsa -m PEM -N '' -f "$k/pem"; cat "$k"/{ed25519,ecdsa,rsa,pem}.pub "$k"/*_p.pub > "$k/auth"
        ssh-keygen -q -t ed25519 -N '' -f "$k/stranger"
        head -c 3000000 /dev/urandom > "$k/files/big"; : > "$k/files/empty"; echo deep > "$k/files/deep/er/it"; echo 'a b' > "$k/files/two words.txt"; ln -s /etc/hostname "$k/files/deep/link"
        serve() { printf 'Port %s\nListenAddress 127.0.0.1\nAuthorizedKeysFile %s\nPidFile %s\nSetEnv HOME=%s\nUsePAM no\nStrictModes no\nPasswordAuthentication no\nKbdInteractiveAuthentication no\nSubsystem sftp internal-sftp\n%b' "$2" "$k/auth" "$k/pid$1" "$k/home" "$3" > "$k/conf$1"; /usr/sbin/sshd -f "$k/conf$1" -E "$k/log$1"; }
        serve 1 $p "HostKey $k/host_ed25519\nHostKey $k/host_ecdsa\nHostKey $k/host_rsa\n"
        serve 2 $((p + 1)) "HostKey $k/other_ed25519\nHostKey $k/other_ecdsa\nRekeyLimit 300K\n"              # changes its keys all the time
        serve 3 $((p + 2)) "HostKey $k/host_rsa\nCiphers chacha20-poly1305@openssh.com\nKexAlgorithms ecdh-sha2-nistp256\n"
        serve 4 $((p + 3)) "HostKey $k/host_ecdsa\nCiphers aes256-ctr\nMACs hmac-sha2-512\nKexAlgorithms diffie-hellman-group14-sha256\nBanner $k/auth\n"
        serve 5 $((p + 4)) "HostKey $k/host_ed25519\nCiphers aes256-gcm@openssh.com\n"
        serve 6 $((p + 5)) "HostKey $k/host_ed25519\nCiphers aes128-ctr\nMACs hmac-sha2-256-etm@openssh.com\n"
        export SSH_PORT=$p SSH_ME=$(id -un) SSH_DIR=$k
        if [ -n "$PARAMIKO" ]; then
            local py=../../../../esp32/tools/venv/bin/python
            PYTHONPATH=$PARAMIKO $py -W ignore ssh_server.py $((p + 6)) "$k/host_rsa" password 2> "$k/log7" & kill+=($!)
            PYTHONPATH=$PARAMIKO $py -W ignore ssh_server.py $((p + 7)) "$k/host_rsa" ask 2> "$k/log8" & kill+=($!)
            export SSH_ASKS=1
        fi
        sleep 1
        kill+=($(cat "$k"/pid?))
    fi
    # MicroAI: a pretend Gemini of our own, at 127.0.0.1
    if [ "$1" = microai ] || [ "$1" = monkey ]; then
        [ "$1" = monkey ] && { mkdir -p "$d/sd/microai"; echo "gemini_key = monkeys-type-letters" > "$d/sd/microai/config.txt"; }
        local g=$((40000 + $$ % 20000))
        python3 gemini_fake.py $g "$d/sd/asked" 2> /dev/null & kill+=($!)
        export GEMINI=http://127.0.0.1:$g
        sleep .5
    fi
    # new memory is full of rubbish, as it is on the board
    MALLOC_PERTURB_=165 TANDEM_ROOT=$d/fs GROOVE_WAV=$d/groove.wav GROOVE_SEED=3 timeout 150 $RUN "$B/tests" "$1" > "$d/log" 2>&1 || echo "$1: FAILED ($?)" >> "$d/log"
    echo "$1: $((SECONDS - t0)) s" >> "$d/log"
    [ ${#kill[@]} = 0 ] || kill "${kill[@]}" 2> /dev/null   # the servers started above, and nothing else
    grep -a -E "^$1: |FAILED|checks passed|seed|damaged|at the end|ERROR: |runtime error|WARNING: Thread|SUMMARY" "$d/log" | sort -u | head -40
}
for n; do one "$n" & done
wait
