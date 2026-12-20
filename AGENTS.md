# AGENTS.md — zaurus-sl7500c-linux

Guidance for AI agents working on this repo.

## Project

Linux 7.3.1 (sl13) + BusyBox RAM rootfs for Sharp Zaurus
SL-7500C (PXA255 Corgi, 640x480 W100 fb, 64 MB RAM). Boots from
NAND by default via the companion zaurus-sl7500c-kexecboot
chainloader; SD entries are the rescue/test path. Credits: jejer
(initiator, hardware testing), Muse (main developer).

## Structure

- `kernel/patches/` — numbered patches vs vanilla linux-7.3.1.
  Apply in order with `patch -p1`. Verified to reproduce the
  working tree exactly.
- `kernel/build-kernel.sh` — fetch + patch + build zImage.
- `rootfs/overlay/` — text scripts/config only; binaries are built
  separately (see `rootfs/README.md` for versions).
- `rootfs/build-initramfs.sh` — packs initramfs, with sanity checks
  (/init is a script, bin/busybox is a real binary, bin/sh symlink,
  dev/console node). Never skip these checks: a past build put the
  init script into bin/busybox and panicked with ELOOP.
- `boot/` — SD boot.cfg (single sl13 entry) and wifi.conf.example.

## Hardware constraints / known pitfalls

- NAND kernel partition: updater allows 1264 KiB but the Sharp
  loader only loads the 960 KiB (983,040 B) normal-kernel window;
  main zImage ~4.6 MB lives in the NAND `root` JFFS2 `/boot/`,
  chainloaded by zaurus-sl7500c-kexecboot. SD boot is rescue/test.
- **Only NAND `home` is writable.** smf/root/Boot PROM are masked
  read-only in-kernel (patch 0011) and cmdlinepart/ofpart are
  removed so mtdparts= cannot bypass the masks. Never write NAND
  from Linux outside `home`; kernel/root updates go through the
  Sharp maintenance updater (FAT16 card, OK+Power). JFFS2 needs
  CONFIG_JFFS2_FS_WRITEBUFFER to mount NAND at all.
- corgi-lcd: do not initialise lcdcon by default — default
  comadj/phadadj calibration overwrites bootloader panel setup and
  causes brightness flicker. Backlight sysfs still works.
- WM8731: clear codec sysclk on shutdown or the sample-rate
  constraint table blocks the other rate family next playback.
  Music must be 44100 Hz (22050 has no coefficient entry).
- SPI: spi-pxa2xx-platform must return the claimed SSP from
  init_pdata or the controller never registers.
- orinoco: every iwconfig commit forces reassociation — set
  power/frag/rts/rate before ESSID. Symbol card: download firmware
  before CMD_INIT. No WPA, WEP/open only.
- yaft must open /dev/tty1 read-write explicitly; background jobs
  under BusyBox sh get stdin redirected to /dev/null.
- tmux needs a UTF-8 locale (C.utf8 shipped in overlay).
- No RTC: NTP sync after DHCP, with retry loop.
- USB is not a goal (no normal USB port). Suspend/resume not done;
  panel will not re-initialise on resume with lcdcon skipped.
- Battery must be present and charged to boot, even on AC.

## Do not

- Do not commit Symbol firmware binaries (proprietary, no
  redistribution license), SSH keys (public or private; none are
  baked into the initramfs — build checks enforce this), real
  ESSIDs, LAN IPs, or absolute home paths. Root has a blank
  password and dropbear runs with `-B` as a LAN-only fallback;
  never port-forward 22.
- Do not commit built binaries or tarballs; .gitignore covers them.
- Do not suggest dd for SD cards; install is file copying.

## Versioning

Kernel localversion bumps per release: 7.3.1-slN (defconfig +
.config + initramfs banner together). Report artifact sizes and
sha256 with every build so testers can tell builds apart.
Distinguish verified-on-hardware from merely built.
