#!/bin/sh
# Fetch vanilla linux-7.3.1, apply patches, build zImage for SL-7500C.
# Needs an ARM cross compiler: CROSS_COMPILE=arm-linux-gnueabi- (default)
set -e
cd "$(dirname "$0")"
VER=7.3.1
CROSS_COMPILE=${CROSS_COMPILE:-arm-linux-gnueabi-}
if [ ! -d linux-$VER ]; then
    [ -f linux-$VER.tar.xz ] || \
        wget https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-$VER.tar.xz
    tar -xf linux-$VER.tar.xz
    cd linux-$VER
    for p in ../patches/*.patch; do patch -p1 < "$p"; done
    cd ..
fi
cd linux-$VER
make ARCH=arm CROSS_COMPILE=$CROSS_COMPILE sl7500c_defconfig
make ARCH=arm CROSS_COMPILE=$CROSS_COMPILE -j"$(nproc)" zImage
cp arch/arm/boot/zImage ../zImage
echo "zImage: $(wc -c < ../zImage) bytes"
sha256sum ../zImage
