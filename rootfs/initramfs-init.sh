#!/bin/sh
# SL-7500C initramfs init: Fn keymap + banner, then BusyBox init.
# Boot log no longer written to SD (stable boot/wifi); log2sd remains
# available as a manual command.
PATH=/bin:/sbin:/usr/bin:/usr/sbin
export PATH
export TZ=Asia/Hong_Kong

mount -t proc proc /proc 2>/dev/null
mount -t sysfs sysfs /sys 2>/dev/null
mount -t devtmpfs devtmpfs /dev 2>/dev/null
mkdir -p /dev/pts /mnt /mnt/sd /tmp
mount -t devpts devpts /dev/pts 2>/dev/null
mount -t tmpfs tmpfs /tmp 2>/dev/null
hostname sl7500c 2>/dev/null

# Fn key: corgi.c reports it as KEY_F3; the keymap turns it into
# AltGr and defines the printed Fn symbol layer (Fn+7=- etc).
if [ -f /etc/corgi.bmap ]; then
    if loadkmap < /etc/corgi.bmap 2>/tmp/loadkmap.err; then
        KEYMAP_OK=1
    else
        KEYMAP_OK=0
    fi
else
    KEYMAP_OK=0
fi

banner() {
    for tty in /dev/tty1 /dev/console /dev/ttyS0; do
        if [ -e "$tty" ]; then
            {
                echo ""
                echo "========================================"
                echo "  SL-7500C Linux 7.3.1 initramfs ALIVE"
                echo "  $1"
                echo "========================================"
                echo ""
            } > "$tty" 2>/dev/null
        fi
    done
}

if [ "$KEYMAP_OK" = 1 ]; then
    banner "Fn keymap loaded."
else
    banner "WARNING: Fn keymap FAILED."
    cat /tmp/loadkmap.err 2>/dev/null
fi


echo "Fn layer (printed): Fn+7=- Fn+8=_ Fn+9=+ Fn+0== Fn+Q=\` Fn+W=~"
echo "          Fn+I={ Fn+O=} Fn+P=| Fn+J=[ Fn+K=] Fn+L=\\ Fn+BS=Del Fn+Tab=Caps"
echo "--- uname (must show 7.3.1-sl13) ---"
uname -a
echo "--- dmesg dma/pxad/mmc/mci ---"
dmesg 2>/dev/null | grep -iE "dma|pxad|mmc|mci|pxa2xx" | tail -n 30
echo "--- /proc/partitions ---"
cat /proc/partitions 2>/dev/null
echo "--- /proc/mtd (NAND read-only) ---"
cat /proc/mtd 2>/dev/null
echo "--- input/spi/asound ---"
grep -i "Name=" /proc/bus/input/devices 2>/dev/null
ls /sys/bus/spi/devices/ 2>/dev/null
echo "--- dmesg spi/ads/max1111 ---"
dmesg 2>/dev/null | grep -iE "spi|ads7846|max1111|corgi-lcd" | tail -n 20
cat /proc/asound/cards 2>/dev/null
echo "Fn+1 zoom- Fn+2 zoom+ Fn+3 bright- Fn+4 bright+ Fn+5 vol- Fn+6 vol+"
echo "Cancel=Esc Fn+Cancel=F4 Fn+;=Ctrl Fn+'=Alt"
echo "Tests: touchtest audiotest wifiscan wifiup keytest log2sd"
echo "Save boot log to SD manually any time by typing: log2sd"
echo "Starting BusyBox init (tty1 shell + ttyS0 getty)..."
# Fn+1..6 special keys (zoom/brightness/volume) daemon.
/bin/fnkeys >> /tmp/fnkeys.log 2>&1 &
# Auto WiFi+sshd in background if wifi.conf is on the SD card.
/bin/wifiup auto > /tmp/wifiup.log 2>&1 &
exec /sbin/init
