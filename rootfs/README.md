# Rootfs

BusyBox initramfs. `overlay/` holds the text scripts and config;
static ARM (armv5te, soft-float) binaries are built separately and
dropped into the overlay tree before packing with
`build-initramfs.sh` (which sanity-checks /init, busybox, sh link
and dev/console).

Tool versions used in the reference build:

| Tool | Version | Notes |
|---|---|---|
| BusyBox | 1.38.0 | config in `busybox.config` |
| dropbear | 2024.86 | multicall: server, dbclient, dropbearkey; password auth disabled |
| tmux | 3.5a | static, libevent 2.1.13 + ncursesw 6.5 |
| yaft | git | 5 font variants 8x16..16x32, DA2 reply patched |
| bash | 5.2.37 | static |
| nano | 8.4 | static |
| iproute2 ss | 6.15.0 | static, libmnl 1.0.5 |
| wireless-tools | 30 | iwconfig/iwlist multicall |

Own tools in `tools-src/`: fnkeys (Fn brightness/volume/zoom
daemon), wavplay, toneplay, gen_music.py (original demo tune,
44100 Hz WAV).

Before building, add to the overlay:

- your SSH public key in `overlay/root/.ssh/authorized_keys`
- Symbol firmware `symbol_sp24t_prim_fw` / `symbol_sp24t_sec_fw`
  in `overlay/lib/firmware/` (proprietary, extract yourself;
  see top-level README)
- regulatory.db{,.p7s} from linux-firmware in `overlay/lib/firmware/`
