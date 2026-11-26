#!/system/bin/sh
set -eu
if [ "${1:-}" = --publish ]; then
    for attempt in $(seq 1 60); do
        if /system/bin/sh "$0" >/dev/null 2>&1 &&
           /system/bin/twrp set tw_hakios_detected 1 2>/dev/null >/dev/null; then
            exit 0
        fi
        sleep 1
    done
    exit 0
fi

magic() { od -An -tx1 -j "$2" -N "$3" "$1" | tr -d ' \n'; }

if [ -r /hakios-protected-volumes ]; then
    node=/dev/block/by-name/hakios16
    [ -b "$node" ]
    read -r capacity boot system data marker < /hakios-protected-volumes
    [ "$(blockdev --getsize64 "$node")" = "$capacity" ]
    [ "$(magic "$node" "$((boot + 56))" 4)" = 41524d64 ]
    [ "$(magic "$node" "$((system + 32))" 4)" = 4e585342 ]
    case "$(magic "$node" "$((data + 1024))" 2)" in 482b|4858) ;; *) exit 1 ;; esac
    [ "$(magic "$node" "$marker" 16)" = 48414b494f532d5641522d3030303100 ]
    echo 'iPocOS detected'
    exit 0
fi

boot=/data/xnu/boot16-selector-v1.bin
system=/data/xnu/system-full.apfs
data=/data/xnu/var.hfs

for file in "$boot" "$system" "$data"; do
    [ -f "$file" ] && [ ! -L "$file" ]
done
[ "$(stat -c %s "$boot")" = 91205632 ]
[ "$(stat -c %s "$system")" = 6067331072 ]
[ "$(stat -c %s "$data")" = 137438953472 ]
[ "$(magic "$boot" 56 4)" = 41524d64 ]
[ "$(magic "$system" 32 4)" = 4e585342 ]
case "$(magic "$data" 1024 2)" in 482b|4858) ;; *) exit 1 ;; esac
echo 'iPocOS detected'
