#!/vendor/bin/sh

ZRAM_DEV=/dev/block/zram0
ZRAM_SYS=/sys/block/zram0

fail() {
    echo "ZRAM: $*" > /dev/kmsg
    exit 1
}

# A repeated start must not tear down swap in use by Android.
[ "$(getprop vendor.zram.configured)" = 1 ] && exit 0
setprop vendor.zram.ready 0 || fail "Failed to clear readiness"
setprop vendor.zram.configured 0 || fail "Failed to clear configuration state"

ZRAM_SIZE=$(getprop vendor.zram.size)
ZRAM_ALGO=$(getprop vendor.zram.comp_algorithm)
[ -n "$ZRAM_ALGO" ] || ZRAM_ALGO=lz4

# Match configure_by_ram() when vendor_init did not publish a size.
if [ -z "$ZRAM_SIZE" ] || [ "$ZRAM_SIZE" = 0 ]; then
    RAM_MB=$(awk '/^MemTotal:/ {print int($2 / 1024)}' /proc/meminfo)
    if [ "$RAM_MB" -ge 5000 ]; then
        ZRAM_SIZE=2684354560
    elif [ "$RAM_MB" -ge 3400 ]; then
        ZRAM_SIZE=2147483648
    else
        ZRAM_SIZE=1610612736
    fi
fi

WAIT=0
while [ ! -e "$ZRAM_SYS/disksize" ] || [ ! -e "$ZRAM_DEV" ]; do
    [ "$WAIT" -lt 30 ] || fail "zram0 not found after 3s"
    sleep 0.1
    WAIT=$((WAIT + 1))
done

# The driver rejects reset on an active swap device. Select the compressor
# before disksize initializes the compression streams.
printf '1\n' > "$ZRAM_SYS/reset" || fail "Failed to reset zram0"
printf '%s\n' "$ZRAM_ALGO" > "$ZRAM_SYS/comp_algorithm" || fail "Failed to select $ZRAM_ALGO"
printf '%s\n' "$ZRAM_SIZE" > "$ZRAM_SYS/disksize" || fail "Failed to set zram size"
mkswap "$ZRAM_DEV" || fail "Failed to format zram0"
swapon -p 32767 "$ZRAM_DEV" || fail "Failed to activate zram0"
setprop vendor.zram.configured 1 || fail "Failed to publish swap activation"
echo "ZRAM: active, size=$ZRAM_SIZE bytes algo=$ZRAM_ALGO" > /dev/kmsg
