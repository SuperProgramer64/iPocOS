#!/system/bin/sh
# Called by OrangeFox init when Slot B requests Android handoff. No request means a normal recovery boot.
set -eu

log=/sys/fs/pstore/console-ramoops-0
[ "$(getprop ro.boot.slot_suffix)" = _b ] || exit 0
[ -r "$log" ] || exit 0
request=$(grep -aE '^HAKIOS_(REQUEST_STOCK_ANDROID_V1 [0-9]+|CANCEL_STOCK_ANDROID_V1)$' "$log" | tail -n 1)
case "$request" in
    'HAKIOS_REQUEST_STOCK_ANDROID_V1 '*) ;;
    *) exit 0 ;;
esac
status=/tmp/hakios-android-handoff
echo 'Android requested' > "$status"
for attempt in 1 2 3 4 5 6 7 8 9 10; do
    if [ "$(bootctl get-active-boot-slot 2>/dev/null)" = 1 ]; then
        break
    fi
    sleep 1
done
[ "$(bootctl get-active-boot-slot)" = 1 ]
[ "$(bootctl is-slot-bootable 0)" = 1 ]
boot_a_sha=$(sha256sum /dev/block/by-name/boot_a | cut -d ' ' -f 1)
case "$boot_a_sha" in
    8a7f406b56e6db22a910eef5370e9f2cbcf08a3e7e5be8fff6fbbe19a42058b8|__IPOCOS_BOOT_A_SHA__) ;;
    *)
        echo 'Android boot image changed. Select its slot manually in Recovery.' >> "$status"
        exit 0
        ;;
esac
# Let OrangeFox clear any boot-recovery command before a normal restart.
for attempt in 1 2 3 4 5 6 7 8 9 10; do
    command=$(dd if=/dev/block/by-name/misc bs=32 count=1 2>/dev/null | tr -d '\000')
    [ -z "$command" ] && break
    sleep 1
done
[ -z "$command" ] || {
    echo 'Recovery left a boot command. Staying in OrangeFox.' >> "$status"
    exit 0
}
# Preserve the diagnostic during this recovery session and consume the request.
cp "$log" /tmp/hakios-previous-console.log
rm -- "$log"
[ ! -e "$log" ]
sync
bootctl set-active-boot-slot 0
[ "$(bootctl get-active-boot-slot)" = 0 ]
echo 'Slot A selected' >> "$status"
sync
setprop sys.powerctl reboot,
