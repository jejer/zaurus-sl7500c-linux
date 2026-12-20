#!/bin/sh
# Build initramfs.cpio.gz from sl7500c-rootfs/rootfs + initramfs-init.sh.
# Safety: /init must be the script, bin/busybox the real binary.
# (sl3 first build wrote the script over bin/busybox -> ELOOP panic.)
set -eu
BASE=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ROOTFS="$BASE/rootfs/overlay"
INIT_SCRIPT="$BASE/rootfs/initramfs-init.sh"
STAGE="$BASE/rootfs/.stage"
OUT=${1:-"$BASE/initramfs.cpio.gz"}

rm -rf "$STAGE"
mkdir -p "$STAGE"
cp -a "$ROOTFS/." "$STAGE/"
# Replace /init symlink with the initramfs init script.
# rm first: cp onto a symlink would follow it and overwrite the target.
rm -f "$STAGE/init"
cp "$INIT_SCRIPT" "$STAGE/init"
chmod 755 "$STAGE/init"
# Device nodes for early console (devtmpfs mounts later).
mkdir -p "$STAGE/dev"
fakeroot -- sh -c '
    cd "$1"
    mknod -m 600 dev/console c 5 1
    mknod -m 666 dev/null c 1 3
    mknod -m 620 dev/tty1 c 4 1
    mknod -m 620 dev/ttyS0 c 4 64
    find . | cpio -o -H newc --quiet | gzip -9 > "$2"
' sh "$STAGE" "$OUT.tmp"
mv "$OUT.tmp" "$OUT"

# Verify: init is script, busybox is big binary, sh symlink, console node.
LIST=$(zcat "$OUT" | cpio -tv 2>/dev/null)
echo "$LIST" | grep -E ' init$' | grep -q '^-rwx' || { echo "FAIL: /init not regular executable"; exit 1; }
BB_SIZE=$(echo "$LIST" | awk '$NF=="bin/busybox" && $1 ~ /^-/ {print $5}')
[ "$BB_SIZE" -gt 2000000 ] || { echo "FAIL: bin/busybox too small: $BB_SIZE"; exit 1; }
echo "$LIST" | grep -q 'bin/sh -> busybox' || { echo "FAIL: bin/sh symlink"; exit 1; }
echo "$LIST" | grep -q 'dev/console' || { echo "FAIL: dev/console missing"; exit 1; }
gzip -t "$OUT" || { echo "FAIL: gzip integrity"; exit 1; }
for f in usr/share/music/zaurus-loop.wav bin/music bin/audiotest bin/wifiup usr/share/udhcpc/default.script usr/sbin/dropbearmulti; do
    echo "$LIST" | awk -v f="$f" '$NF==f && $1 ~ /^-/ {found=1} END{exit !found}' || { echo "FAIL: $f missing/not regular"; exit 1; }
done
WAV_SIZE=$(echo "$LIST" | awk '$NF=="usr/share/music/zaurus-loop.wav" {print $5}')
[ "$WAV_SIZE" -gt 1000000 ] || { echo "FAIL: wav too small: $WAV_SIZE"; exit 1; }
for f in usr/bin/tail usr/bin/head usr/bin/which usr/bin/md5sum; do
    echo "$LIST" | grep -q "$f -> ../../bin/busybox" || { echo "FAIL: $f symlink missing"; exit 1; }
done
echo "$LIST" | grep -q "root/.ssh/authorized_keys" && { echo "FAIL: builtin authorized_keys must not ship"; exit 1; }
echo "initramfs contents OK: wav $WAV_SIZE bytes, tail/head/dropbearmulti present"
ls -l "$OUT"
sha256sum "$OUT"
echo "initramfs OK: busybox $BB_SIZE bytes"
