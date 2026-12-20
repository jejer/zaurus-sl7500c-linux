# zaurus-sl7500c-linux

Linux **7.3.1** (current build **sl13**, hardware-verified
2026-12-20) on the Sharp Zaurus **SL-7500C** (PXA255 "Corgi",
640x480, 64 MB RAM) with a BusyBox RAM rootfs. It boots from NAND
by default via the companion chainloader
[zaurus-sl7500c-kexecboot](https://github.com/jejer/zaurus-sl7500c-kexecboot)
(kernel + initramfs stored in the read-only NAND `root` JFFS2
partition, persistent config in the writable NAND `home`
partition — no SD card needed), or from an SD card as
rescue/test path by plain file copying to a FAT card.

![yaft + tmux terminal on the SL-7500C](docs/screenshot.png)

## Status

| Feature | State |
|---|---|
| Display (ATI W100 fb, 640x480) | Working, flicker-free |
| Keyboard (matrix, Fn symbol layer) | Working, full programmer symbols |
| Touchscreen (ADS7846) | Working (raw, uncalibrated) |
| SD card (SDHC) | Working |
| NAND partitions | smf/root/Boot PROM **read-only** (masked in kernel); `home` (32 MiB JFFS2) writable for persistent config |
| Audio (WM8731) | Playback working, `music` demo included |
| Battery (MAX1111 + APM) | Working |
| LEDs (charge amber, mail green) | Working: charge LED via sharpsl-charge (AC detected by MAX1111 ACIN voltage polling; the AC_IN GPIO never asserts on this unit), mail LED blinks on all I/O activity (SD, NAND, CF storage + WiFi) |
| Reboot | Working: PXA watchdog hardware reset, green LED signals bootloader |
| Backlight / volume Fn keys | Working |
| WiFi (Symbol LA-4137 CF, orinoco) | Working, open/WEP only, **no WPA** |
| Terminal (yaft + tmux + bash) | Working, 5 font sizes 80x30..40x15 |
| SSH server + client (dropbear) | Working; keys from NAND home/SD `authorized_keys` (none baked in), plus blank-password root fallback (`-B`) — **LAN only, never port-forward 22** |
| NTP (time.cloudflare.com) | Working, retries until synced |
| Suspend/resume | Not done |
| USB | Not a goal (no normal USB port) |
| RTC | None on this board; NTP on every boot |

## Layout

- `kernel/patches/` — patch series against vanilla linux-7.3.1
  (board restore, SPI SSP-claim fix, ASoC Corgi, NAND, orinoco
  backport from 5.10, w100fb + fb_mmap, corgi-lcd flicker
  workaround, defconfig, LEDs + hardware reboot, AC voltage
  fallback, NAND home writable + LED on all I/O)
- `kernel/build-kernel.sh` — fetch tarball, apply patches, build zImage
- `rootfs/overlay/` — initramfs overlay source (scripts and config only)
- `rootfs/build-initramfs.sh`, `rootfs/initramfs-init.sh`
- `rootfs/tools-src/` — fnkeys, wavplay, toneplay, music generator
- `boot/` — kexecboot `boot.cfg` and `wifi.conf.example`

## Build

Kernel (needs an ARM cross compiler, e.g. `arm-linux-gnueabi-gcc`):

```sh
cd kernel && ./build-kernel.sh   # produces zImage
```

Rootfs: see `rootfs/README.md` for the static tool versions
(BusyBox, dropbear, tmux, yaft, bash, nano, iproute2 ss,
wireless-tools) and how the initramfs is assembled.

## Install

NAND boot (default): flash the chainloader and a `root` JFFS2
image containing `/boot/zImage` + `/boot/initramfs.cpio.gz` via
the Sharp maintenance updater — see the
[zaurus-sl7500c-kexecboot](https://github.com/jejer/zaurus-sl7500c-kexecboot)
flashing guide (D+M .DBK backup first, FAT16 card, OK+Power).
Persistent config lives on the NAND `home` partition
(`/mnt/nandhome/wifi.conf`, `authorized_keys`, `dropbear/` host
keys); the machine boots and joins WiFi with no SD card inserted.

SD rescue/test boot (file copy, no dd):

1. Format an SD card FAT.
2. Copy `zImage`, `initramfs.cpio.gz`, `boot/boot.cfg` into a
   `boot/` directory on the card.
3. Copy `wifi.conf.example` to `wifi.conf` on NAND home or the
   card root and edit ESSID (open network or WEP; the LA-4137
   has no WPA). Optional SSH public keys go in `authorized_keys`
   next to it — no keys are baked into the initramfs; without
   them, root logs in with a blank password (LAN only).

## WiFi firmware

The Symbol LA-4137 needs `symbol_sp24t_prim_fw` /
`symbol_sp24t_sec_fw` in `/lib/firmware`. These are proprietary
Symbol binaries with no redistribution license, so they are **not**
in this repo. Extract them from the Symbol Windows driver package
(F3.91-71) or an old OpenEmbedded image and drop them into the
overlay before building.

## Keys

- Fn+1/Fn+2 font smaller/bigger, Fn+3/Fn+4 brightness,
  Fn+5/Fn+6 volume
- Fn+7 `-`, Fn+8 `_`, Fn+9 `+`, Fn+0 `=`, Shift+8 `*`
- Calendar/Address previous/next tmux window, Mail new window,
  OK paste, Menu tmux prefix, Cancel Esc

Run `term` for yaft+tmux (status bar shows APM battery percent
and clock, refreshed every 30s), `music` for the demo tune,
`wifiup` to (re)connect WiFi and start sshd.

## Credits

- **jejer** — project initiator, hardware testing
- **Muse** — main developer

Kernel patches are GPL-2.0 (see `kernel/patches/`); scripts and
docs are MIT (see `LICENSE`). Third-party tools keep their own
licenses and are fetched at build time, not vendored.
