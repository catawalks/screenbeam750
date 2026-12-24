# The stock application (`DvdPlayer`) — the Realtek media-center inside the ScreenBeam

> **UPDATE 2026-12-19 (later): the NAND image is now an encrypted squashfs 3.0** (20 MB, blocks 256–415) — the live image is at block 256 (`mcstart.sh` reads `MC_BLK=${MC_BLK:-256}`). **There is no second copy at 1040–1199**: that region is now inside the YAFFS2 /opt filesystem (data partition, blocks 448–1823). Do NOT flash the image there — note `src/mc/mc_sqsh_flash.sh` still defaults to block 1040, which would overwrite /opt. The image is a squashfs now, not the 84 MB ext2 image; `mcstart.sh` takes `MC_BLK` / `MC_FS`. Clean-boot launch on #120: 30 threads, home menu, File Browser, stick plug, H.264 playback at 1x (timecode 6.3 s → 15.8 s across grabs 9.5 s apart; audio not checked). Helper `src/mc/reboot_launch_nand.sh`. Where the text below says ext2 / blocks 256–927 / `reboot_launch_108.sh`, read this.
>
> **STATUS 2026-12-19 (doc cleanup).** **Current state:** the media center runs from NAND with no USB stick, on kernel **#119** with /opt on YAFFS2 (the media center was last verified on **#119/#120**, 2026-12-19; the NAND kernel is now **#122** — not yet re-verified on it). Launch `MC_NAND=1 MC_ROOTAPP=1 /opt/mc/mcstart.sh start` (helper `dump/fw/reboot_launch_108.sh`); a healthy launch settles at **31–32 threads**. Verified 2026-12-19: home menu, navigation, File Browser, stick plug (`src/mc/tools-plug.sh`, NAND-aware), H.264 playback at 1x (captures `dump/mc119_*.jpg`). **Hazards:** Enter on "WiFi Display" freezes the UI; `reboot` during playback hung the box; plus the older ones (one launch per boot, no second RPC client, no My Shortcuts, no plug on the home menu). **This file is a chronological working log**: sections dated before 2026-12-15 describe the stick / `/tmp/mc` flows on kernels #105–#106 and contain statements later reversed ("home menu does not paint", "tmpfs copy of /usr/local", "23 threads", "MP3 has no sound", "stock rootfs on NAND is untouched"). **The old prep step "delete /opt in RAM" must never be run now — /opt is the NAND filesystem.** The helpers of those flows are in `git:5c07264:src/_archive/mc/`.


Started 2026-12-13. Status: **runs from NAND with no USB stick (encrypted squashfs, blocks 256–415); home menu, navigation, File Browser and H.264/AAC/MP3 playback all work — see the STATUS and UPDATE blocks above.**
Source of everything here: the decrypted stock rootfs (FW 2.15.46) at WSL `/root/liverootfs`, the GPL tree at WSL `/root/gpl_full`, and our kernel tree.

## What it is
- `/usr/local/bin/DvdPlayer` (22MB, static MIPS ELF, stripped) is **the** stock ScreenBeam application, not a dormant extra: stock `rcS2` ends with `cd /usr/local/bin; ./RootApp DvdPlayer &` (`RootApp` = 115KB supervisor). The mirroring "ready to connect" screen is this program.
- It is Realtek's standard RTD1x85 media-player application (the same family that shipped on Xtreamer / AC Ryan style boxes) with Actiontec's WFD receiver built in. Strings dump: WSL `/root/dvdplayer.strings` (64k lines).
- The UI is **script driven**: `.rss` files (Realtek's menu script language) + `.fsp` image assets, loaded relative to the working directory:
  - `home_menu/skin4{,a}/scripts/HomeMenu*.rss`, `Switch.rss`, `PreInit.rss`, `MirrorOPClientList.rss`
  - `guide_menu/skin4/scripts/GuideMenu*.rss`
  - `setup_menu/skin4{,a}/scripts/` ~100 scripts: audio, video, network (wired, wireless, PPPoE, soft-AP, WPS), DLNA (DMR/DMS), CEC, time/NTP, parental control, screensaver, photo album, online/USB upgrade, even satellite (DVB-S) setup
  - `menubar/`, `popup/`
  - `scripts/`: `menu.rss`, YouTube (`youtube_menu/login/personal/Region`), `menu_for_netflix/vudu/pandora/bbciplayer.rss`, `VideoFeeds.rss`, Picasa, Flickr, stock ticker, "myfavorites", face recognition widgets
  - `IMS_Modules/` (11MB, "Internet Media Service"): AceTrax, BesTV, Flickr, Mediafly, Sina, Thunder, Voole, gtalk, vTuner, ims3d slideshow ...
  - `IpodCGI/` (web remote/CGI + sounds), `Facebook/` (html gallery)
  - Most online services are long dead; the local parts (file browser/playback, setup, DLNA, photo/music) are the interesting ones.
- Input it understands: `/dev/venus_irrp` (IR remote; receiver not populated on this board), **`/dev/input/event*` and `/tmp/hid/keyboard` (USB keyboard)**, `/tmp/dfbKbdFifo`, and control files/pipes in `/tmp` (`aeicmdpipe`, `aeiStacmdpipe`, `MediaPlayRequest`, `CGI_request`, ...).
- Devices it opens: `/dev/rpc/0-7,100` (A/V CPUs), **`/dev/auth/0`** (contiguous memory), `/dev/se0` (2D engine), `/dev/mcp/*`, `/dev/cec/0`, `/dev/i2c/%d`, `/dev/misc/venus_gpio`, `/dev/rtc`, `/dev/mem`, `/dev/fusion*` (DirectFB), `/dev/mtd/0` + `/dev/mtdblock/0` (factory/settings area!), `/dev/sd*`, `/dev/cdrom*`, VFD nodes.

## What stands between it and our OS
1. **Memory allocator (`/dev/auth/0`, kernel `mm/auth.c` + `mm/pageremap.c`)** — the hard one. A large allocation calls `start_remap()`, which loops `while (remap_DVR_zone()) retry` until *every* in-use page has been migrated out of ZONE_DVR. Stock root = squashfs (page cache can be dropped/moved, anonymous pages go to a swap file from `Test.fat`); our root = initramfs/ramfs whose pages cannot be migrated, so the loop never ends (seen earlier as "map_done is 0 ... retry remapping"; without swap it BUG()s in `get_swap_page`). Needs a kernel change (tolerate unmovable pages / bounded retries, or keep ramfs pages out of ZONE_DVR) or a different allocator behind `/dev/auth/0`. `sbplay` avoids all this with `vpool.ko`, but DvdPlayer is static and hard-wired to `/dev/auth`.
2. **NAND safety** — it opens `/dev/mtd/0` and `/dev/mtdblock/0` for factory/settings data. On our layout the NAND holds our kernel (blocks 128-203) and the YAFFS2 /opt filesystem (data partition, blocks 448–1823). It must NOT be given writable MTD nodes until we know exactly where it writes.
3. **Files** — it expects its ~50MB tree in the working directory (binary 22MB, menus ~7MB, IMS 11MB, IpodCGI 5MB, solib 4MB). Our root is RAM; only ~85MB is free. A trimmed copy in tmpfs or USB storage is needed.
4. **Coexistence** — it will take over the video-out (it calls the same VideoCreate/VO setup we do), the framebuffer/OSD and probably the network (P2P/WFD scripts, wpa_supplicant handling). Expect it to fight the dashboard and possibly drop SSH; use the serial console (COM3) when trying it.
5. Device nodes and `/tmp` scaffolding from the stock init scripts (`rcS1`, `rcS2`, `/usr/local/etc/dvdplayer/*`).

## Ideas for where this can go
- Get it to start at all (kernel allocator fix first), drive it with a USB keyboard, and see which menus still work.
- Or skip the binary and reuse its assets/ideas: the `.rss` scripts document the stock UI flows, and `sbplay` already gives us the decode path under our own control.

## 2026-12-13 — kernel work for the allocator (in progress)
The kernel actually built for us has `CONFIG_REALTEK_ADVANCED_RECLAIM` off, so `/dev/auth` block allocations go through `start_remap(order)` in `mm/pageremap.c`: take a block from the DVR block pool (`mm/dvrblueprint.c`, the "DVR FREE AREA" list in the boot log) and call `remap_DVR_region()` on it until every in-use page inside has been migrated - forever.
- **Kernel #104** (`src/patch_kernel_104.py`, parts 1+2; NAND blocks `own-system/nand-hdmi104/`, kernel sha1 11938d76...): (1) `start_remap`: after 4 failed passes set the block aside, try the next pool block, return NULL when none is usable; (2) `get_swap_page(urgent)`: no remap swap area -> fail instead of BUG(). **Flashed and boots fine** (all services up), **but** the 16MB `/dev/auth` test then hung in a *third* loop: `remap_onepage()` does `while (!add_to_swap(page, 1)) { swapoff; swapon; }` for anonymous pages ("remap: reinitialize swap area..." flooding the console). The shell was starved; a serial `reboot` did not get through -> **power-cycle needed**. Nothing on NAND is affected; #104 only misbehaves when a whole-block `/dev/auth` allocation is made.
- **Kernel #105** (same script, part 3 added; blocks `own-system/nand-hdmi105/`, kernel sha1 b0bfd03d..., diff in `src/kernel-105-auth-remap.patch`): that loop becomes "fail the page" (`goto radixfail`). BUILT AND PACKAGED, **NOT YET FLASHED OR TESTED**. Flash with scratchpad `krn/flash_push105.sh` (push, write blocks 128 + 129x52, read-back sha1 verify, no reboot).
- HAZARD: never run the `/dev/auth` large-allocation test (`vrpc_test alloc 16777216`) on kernels <= #104.

## 2026-12-13 (later) — kernel #105 works; DvdPlayer runs in a sandbox and gets deep into init
**Kernel #105 is flashed, reboot-tested, and is the current kernel** (blocks `own-system/nand-hdmi105/`, kernel sha1 b0bfd03d...). `vrpc_test alloc 16777216` now succeeds ("remap: block 8c000000 has unmovable pages, trying another" -> next block). `sbplay` re-tested OK on #105. (The "B / hello_world!" bootloader loop seen after the power-cycle was the known CH341A-attached-at-power-up issue, not the kernel.)

### How it is run (all in `src/mc/`)
- `stage_mc.sh` (WSL) builds the sandbox tree `/root/mc_stage.tar` (42MB): DvdPlayer + home/setup/guide/menubar/scripts, `/usr/local/Resource` = **decrypted `squashfs3.img.aes`** from the firmware package's `install.img` (same gKIMG + AES-128-ECB as the rootfs; extracted to WSL `/root/liveresource`: language `.str` tables, fonts, images, keytone), default `/usr/local/etc` from `fw750/extracted/etc2`, minimal `/etc`. Two big CJK fonts are trimmed.
- `mcrun.c` = static launcher: `chroot` + `chdir` + `execve`. **The sandbox has NO shell**, so every `system()` helper the app tries (ifconfig, tar-to-NAND, `dd if=/dev/mtdblock/disc`, mkdir ...) fails harmlessly; and `mc_setup_dev.sh` creates only safe device nodes (rpc, auth, se0, fb, mem, i2c, cec, gpio, rtc, mcp, input, fusion) - **no MTD/NAND nodes, no watchdog**.
- `build_fusion.sh` builds **`fusion.ko`** (linux-fusion 8.2.1 from the GPL tree, with a 3-line 2.6.12 compat header) natively for our kernel. DvdPlayer's DirectFB is the multi-application build; without `/dev/fusion0` `DirectFBCreate()` fails with a bare "Initialization error!" and the app parks in `ASSERT(0)` (DirectGraphicsOnBoard2.cpp:737, a `b .` busy loop at 0x817338). Major 247 is taken by CEC, so it registers dynamically (246 here) - mknod from /proc/devices.
- `tools-mc_prep2.sh` = the experiment prep: reboot; **disable sbstore and delete /opt IN RAM ONLY** (frees 41MB; a reboot restores it - never save in that state); `insmod vpool nblocks=8` to hold the clean 16MB blocks while the tree is copied into tmpfs, then `rmmod`; load fusion; make nodes. Result ~180MB free with six clean order-12 blocks.
- `tools-mc_console.ps1` launches with stdout on `/dev/console` and logs COM3 (the app's stdout is fully buffered when redirected to a file - nothing appears before a hang).
- `dvdxref.py "<string>"` finds the code after a log line in the stripped binary; stock `strace` (static) works for attach to one thread, `-f` does not work on this kernel.

### What happens now (sample: `src/mc/sample-console-run5.txt`)
pli init -> SE (2D engine) open -> sqlite settings DB created in `/tmp/ramfs/Setup` -> audio RPC up -> **DirectFB 1.4.2 init OK** (two 16MB graphic zones via `/dev/auth`) -> theme/font load (`./Resource/font/uEGB.mbf`) -> TV-system setup -> `VideoCreate`-class allocations (16MB + 4MB + ...) -> **audio CPU firmware fully initialised** (`AO: Actiontec 1.4.34`, codec capability list) -> `AbstractAP::Init` ... then SIGSEGV at `fopen("/var/lock/.DvdPlayer")` because the sandbox lacked `/var/lock` (now created by `mc_setup_dev.sh`; not yet re-run from a fresh boot).

### Problems seen
- **It decides "No HDMI" and switches HDMI video off** (`[HDMI]: Hotplug Change -1 -> 0 => No HDMI`, `getHDMIPlugged()=0`, falls back to "CVBS only", video standard 1). The monitor goes dark until reboot. How it reads hot-plug is not known yet - this is the next thing to solve, otherwise nothing it draws is visible.
- **Memory**: it needs many contiguous 16MB blocks (2 graphics + 3 video + audio 8MB + ...). On our RAM-rooted OS that only fits after freeing /opt as above. A second launch in the same boot fails (the first instance's VCPU memory stays claimed) -> one attempt per boot. Long term the files (and /opt) need to live on flash or USB, as on stock.
- `/dev/auth` allocations are slow when it has to step over blocks with unmovable pages (3 retry passes each).
- `./Resource/image/AEI_BACKGROUND_DEFAULT.png`: "bitmap header read fail".

**CORRECTION 2026-12-13:** the "No HDMI" result above was NOT a detection problem - the user confirmed the HDMI cable was unplugged during those runs. The app's hot-plug check (libHDMIControl: `HDMI_Controller::Chk_HotPlug`, `Setup_HPD_GPIO`) worked correctly and it fell back to CVBS-only as designed. Re-test with the cable connected before drawing any conclusion about its display output.

## 2026-12-13 (run 7, HDMI connected) — the app completes init and is running
Fresh boot + `tools-mc_prep2.sh`, `/var/lock` present, HDMI cable in (log: `src/mc/sample-console-run7-hdmi.txt`):
- `HDMI Cable plugged in`, EDID read, `HDMI_Device=1`, `Turn On VIDEO, both HDMI and CVBS`, `HDMI PHY ON`; it then switches to video_system=5 / standard 30 (1080p59).
- Loads `rss_file://./home_menu/skin4/scripts/HomeMenu_noDB.rss`, runs its network setup (`goto_WFD_mode`; its ifconfig/wpa_cli/brctl commands cannot run in the shell-less sandbox), resumes DirectFB, opens `/tmp/dfbKbdFifo` for key input, activates `WfdDisplayAP` (expects the separate `wfd_dfb` helper from IMS_Modules/Wfdisplay, which is not staged) and starts the DLNA renderer.
- It stays running (31 threads). **What is actually on the HDMI screen has NOT been checked yet.** Missing files it complains about: `/usr/local/etc/aei/user/sbemib_user`, private key / device certificate template.
- Device state after this run: `/opt` is EMPTY IN RAM and sbstore is disabled for this boot, the dashboard is stopped, DvdPlayer is running. **Reboot to restore everything.** Do not run any save before rebooting.
- Next: look at the screen; feed keys through `/tmp/mc/tmp/dfbKbdFifo` or a USB keyboard; stage IMS_Modules/Wfdisplay; decide where the tree lives long term (flash/USB) so /opt does not have to be sacrificed.

## 2026-12-13 (after run 7) — why nothing appeared on screen, and what the UI really is
User report with HDMI connected: the old dashboard stayed on screen, frozen. Investigation on the still-running app:
- **`/dev/fb0` still held the dashboard** (frozen at the moment sbfb was killed). The app never draws to fb0: its DirectFB uses `system=devmem` with its own 16MB graphic zone. VO_MIX1 read 0x82 (was 0x482 with our dashboard).
- **This product build boots straight into `WfdDisplayAP` (screen-mirroring mode).** DvdPlayer loads `home_menu/skin4/scripts/HomeMenu_noDB.rss`, then activates WfdDisplayAP, which fork/execs `./IMS_Modules/Wfdisplay/env.sh` -> **`wfd_dfb`** (dynamic, DirectFB slave, 11MB dir with its own `sys_lib`). `wfd_dfb` draws the stock "ready to connect" screen. It was not staged, so DvdPlayer loops printing `/tmp/aei_wfd_dfb_rtc NOT existed: NOT READY TO CONNECT` and draws nothing.
- **Do not just stage and run `wfd_dfb` on the bench**: it drives wlan0/wlan1/wlan2, hostapd, p2p and udhcpc itself and would take down our only network link (serial remains).
- **A real media-center home menu exists underneath**: `HomeMenu_noDB.rss` has items Netflix / VUDU / YouTube / Pandora / BBC iPlayer / BestTV / Voole / Wasu / Apps / **File Manager** / AirFun / WiDi / WiFi Display / **Setup**, gated by `serviceEnabled("...")`; images under `home_menu/skin4/image` (Home_Movie/Music/Photo/FileManager/Internet/Setup `.fsp`). `skin4a/scripts/Switch.rss` switches between APs by name ("WfdDisplayAP", "WidiAP").
- **Key input paths (none working yet):**
  - `USBKBD_MONITOR` thread reads `/dev/vc/0` (sets the console to K_MEDIUMRAW, so bytes are Linux keycodes, release = code|0x80) but only after a keyboard hot-plug notification; in the sandbox it just sleeps in a 100ms loop (straced). On hot-plug the app symlinks `/dev/input/event<N>` -> `/dev/kbd` and touches `/tmp/hid/keyboard`; creating those by hand did not wake it.
  - `src/mc/vtkey.c` injects bytes into a VT with TIOCSTI (`vtkey <tty> mode|send <hex>`); `tools-keys.sh` / `tools-keylog.ps1` drive it with a serial log. Injected Enter/Esc: no reaction (thread not reading).
  - IR remote: `/dev/venus_irrp` (replacing the sandbox node with a FIFO would allow injecting remote codes; needs a relaunch = fresh boot).
  - Control sockets the app creates: `/tmp/CGI_request` (WEBCGI thread, used by `IpodCGI/*.cgi`), `/tmp/MediaPlayRequest`; `/tmp/dfbKbdFifo` is the app -> DirectFB-child key pipe, not an input.
  - Note: inittab `tty1::respawn:/bin/sh` competes for the same VT; remove it for key tests.
- Stock `strace` (static, `/usr/local/bin/strace` in the stock rootfs) attaches to a single thread fine on our kernel.
- Device was rebooted afterwards: normal system restored (all /opt packages, dashboard, sbstore) and verified.

**Options from here** (not started): (a) make DvdPlayer stay on the home menu instead of auto-activating WfdDisplayAP (find the activation in BootUP/AbstractAP and patch or satisfy its condition), (b) get a key path working (IR FIFO or the keyboard hot-plug message) and back out of WFD mode with RETURN/HOME, (c) run `wfd_dfb` only with networking commands neutralised. All need the app's OSD to actually reach the screen, which is also still unproven.

## 2026-12-13 (runs 8-14) — home menu active, keyboard input working, kernel #106
**Result:** the stock app now starts on its **home menu (MenuBarAP + HomeMenu_noDB.rss)** instead of mirroring mode, stays up (27 threads), and **takes keyboard input** (`[Script] ====== process key: down / right`). What is physically on the HDMI screen is still unconfirmed; the app's own graphics memory shows a rendered "ScreenBeam - System Loading" splash and a solid-green surface (`dump/mc/mc-splash-system-loading.png`).

### Binary patches (`src/mc/patch_dvdplayer.py`, applied to the staged copy by `stage_mc.sh`)
- **P2 (the one that matters):** the boot function (0x5b5350) prints `###### - script pParam: <home rss>` and then calls a vendor routine `0x5b45d0` = "activate WfdDisplayAP". The standby-warning path (0x5b9e68) shows the original idiom `SwitchAP(this, GetAP("MenuBarAP"), param)`. A 25-instruction helper placed at 0x5abc50 does that; the boot call at 0x5b5dc4 is retargeted to it.
- P1: `AbstractAP::SwitchToHome()` (0x5abc48, also hard-wired to WfdDisplayAP) returns immediately. Not on the boot path.
- P3/P4: vendor code calls `GetCurrentAP()` (0x437b70) and a virtual method with no NULL check (crashes at epc 0x5bb96c, 0x5bbd88); 9 such sites made NULL-safe by pattern.
- P5: RETURN on the top-level menu switches to a NULL AP; the AP-name getter 0x4672ac made NULL-safe (crash was epc 0x4672c0).
- Helpers: `dvdxref.py` (now: `OCC=k`, `ALLREFS=1`, `@addr` mode, GOT call targets resolved; gp = 0x1798a30), `dvdcallers.py` (jal / GOT / vtable callers of a function).
- Useful addresses: GetAP(name) 0x434620, SwitchAP 0x437b04 (-> manager got -5460), AP manager singleton 0x5c34b4, manager activate-by-name 0x5c32bc -> 0x5c2a70.

### Memory: why it failed and kernel #106
- `src/mc/blkmap.c` (`/proc/blkmap`) shows what occupies each 16MB block. The contiguous allocator only uses DVR-zone blocks (0x81..0x8c on #105). On our OS only **6** were ever clean (0x86-0x8b): 0x82-0x85 and 0x8c hold LRU pages (tmpfs/ramfs/process pages, unmovable without the stock remap swap file `/mnt/rd/swap.img`), while 0x8e/0x8f sat empty in the Normal zone. The menu path needs a 7th block (mirroring mode got by with 6 - run 7).
- **Kernel #106** (`src/patch_kernel_106.py`, `src/kernel-106-dvr-zone.patch`, blocks in `own-system/nand-hdmi106/`, kernel sha1 12bc96d8...): `MARS_ZONE_LIMIT` 208 -> 240 for Jupiter in `arch/mips/mm/init.c`. DVR zone is now 16..240MB, Normal zone 16MB (0x8f000000). Result: **8 clean blocks** (0x86-0x8d). Flashed, readback-verified, boots, services up. **#106 is the current kernel.**
- Prep (`tools-mc_prep2.sh`): vpool now has `dvronly=1` / up to 12 blocks, and the held blocks are released as the last step. `tools-mcgo.ps1` = restage + fresh-boot prep + launch + filtered console.
- The app maps its allocations at VA = phys + 0x40000000; graphics zones are phys 0x09000000 / 0x0a000000 (1280x720 ARGB surfaces inside). `tools-shot.sh` dumps and renders them.

### Keyboard
- `USBKBD_MONITOR` (thread fn 0x43eb44) waits while the byte at 0x17b3dd1 is set (keyboard handed to a DirectFB child, as in mirroring mode). With MenuBarAP active it runs: opens `/dev/vc/0`, sets K_XLATE + raw termios, and parses characters/escape sequences (`ESC [ A/B/C/D` = arrows; a lone ESC = RETURN).
- A USB keyboard plugged into the device therefore drives the menu directly.
- Remote injection: `vtkey <sandbox>/dev/input/event0 key <linux keycode>` writes real key events into the attached keyboard's evdev node (sequences arrive whole). `tools-keys.sh up|down|left|right|enter|esc|...`, `tools-keylog.ps1` adds a serial log. TIOCSTI injection works too but splits escape sequences.

### Open
- Confirm what the HDMI output shows; the menu view may be blank because the script disables nearly every item unless `serviceEnabled("...")` (see onEnter in HomeMenu_noDB.rss) and several images are reported missing (`image/IMAGE_NEWRSS_MENU_*.bmp`, `Error! no function named StopAwind`).
- Enable items by editing the staged `.rss` (plain text), then File Manager / playback.
- Still one launch per boot, /opt sacrificed in RAM for the run.

## Ghidra project (2026-12-13)
- Ghidra 12.1.4 is on Windows: `C:\Tools\ghidra_12.1.4_PUBLIC_20260921\ghidra_12.1.4_PUBLIC`.
- Project: `<repo>\ghidra\proj\ScreenBeamMC` (open `ScreenBeamMC.gpr`), program `DvdPlayer` = the **stock, unpatched** binary (`ghidra\bin\DvdPlayer`, sha1 964dea56...). Addresses are identical in the patched copy.
- Created headless: `support\analyzeHeadless.bat <repo>\ghidra\proj ScreenBeamMC -import ...\bin\DvdPlayer -scriptPath ...\ghidra\scripts -postScript SeedLabels.java` with `GHIDRA_HEADLESS_MAXMEM=6G`. Logs: `ghidra\import.log`, `script.log`, `headless-console.txt`.
- `ghidra\scripts\SeedLabels.java` names the functions identified by hand (GetAPByName, SwitchAP, GetCurrentAP, AP manager, SwitchToHome, the vendor WfdDisplayAP activation, thread_usbkbd...). Add new findings there so they survive a re-import.
- To run a script against the existing project without re-analysing: `analyzeHeadless.bat <proj dir> ScreenBeamMC -process DvdPlayer -noanalysis -scriptPath <scripts> -postScript <Script.java>`. The GUI and headless cannot have the project open at the same time.
- Result: analysis succeeded in ~8 min (37,875 functions, project 406MB). GOT-indirect calls resolve to named targets (`PTR_GetAPManager_...`), strings resolve inline.
- **Command-line decompile:** `ghidra\decomp.ps1 <hex addr | function name>...` (uses `scripts\Decomp.java`, read-only, ~1 min per call). Example output: `Vendor_ActivateWfdDisplayAP` decompiles to `mgr = GetAPManager(); APManager_ActivateByName(mgr, "WfdDisplayAP", 0);`.

**UPDATE 2026-12-13 pm:** Ghidra is now 12.2 at `D:\Ghidra\ghidra_12.2_PUBLIC` with GhidraMCP 7.1.0 (HTTP API on 127.0.0.1:8089 while the GUI runs - see CLAUDE.md "RE / bench tooling"); `ghidra\decomp.ps1` points at the new path. HDMI output can be captured from the PC: `src\tools\hdmi-grab.ps1`.

**USB storage (2026-12-13 pm):** the staged tree now also lives on the stick at `/mnt/data/mc` (+ `/mnt/data/mcrun`), mounted at boot. NOT yet used by a launch: next is to run the app from there (no 43MB push into tmpfs, `/opt` no longer has to be deleted, files stop occupying DVR blocks) and to try the stock remap swap (`swapon /dev/sda3`; stock uses `/mnt/rd/swap.img`, see `mm/swapfile.c` remap_swap_area) so stray pages can be migrated out of blocks. Refresh the tree with `src/restore/usb_fill.sh` after `stage_mc.sh`.

## 2026-12-13 (evening) — home menu VISIBLE on HDMI and navigable; launch from the USB stick
**Confirmed by HDMI capture** (`dump/mc/hdmi-splash-2026-12-13.jpg`, `dump/mc/hdmi-home-menu-2026-12-13.jpg`): the stock "ScreenBeam - System Loading" splash, then the **home menu icon row** (apps, **File Browser**, AirFun, Wi-Fi, Setup) with the focused item's label; injected Right/Down/Enter moved focus and opened the File Browser.

### New launch flow (replaces the /tmp/mc push flow)
- App tree lives on the USB stick: `/mnt/data/mc` (+ `/mnt/data/mcrun`, `/mnt/data/tools/{fusion.ko,blkmap.ko,vtkey,vrpc_test,strace}`, launcher `/mnt/data/mcstart.sh`). Source of the launcher: `src/mc/mcstart.sh`; push with `src/mc/mcusb_push.sh [--tree]` (after `stage_mc.sh`).
- **`src/mc/mc.ps1`** is the bench driver: `mc.ps1 -Reboot -Tag x` (reboot, start, serial log, HDMI grab, filtered console) and `mc.ps1 -NoStart -Keys "right enter" -Tag y`. Logs in `dump/mc/logs`, frames in `dump/hdmi`.
- `/opt` is NOT deleted any more, nothing is pushed into RAM, no vpool hold: a fresh boot on #106 has 8 clean 16MB blocks and the app starts with the normal system otherwise intact (dashboard is stopped; `mcstart.sh stop` or a reboot restores it).
- **Still one launch per boot**: after the app dies only 2 clean blocks remain (its contiguous allocations stay claimed) -> `[PLI] allocation failure`. Always `-Reboot` between launches (~3 min cycle instead of ~10).

### Why the screen never changed before
The kernel framebuffer's own graphics window (venusfb, phys 0x01000000) stays on top of the OSD plane. The app does issue its display calls (`DGDFB_DisplayAreaBatch` / `DGDFB_ShowGraphicPlane`, RPC stubs 3180-3190 at 0xa0a810.., callers FUN_00892698 = DGDFB_ShowGraphicPlane and FUN_00891d44). **Fix: `vrpc_test osd hide 0x01000000` BEFORE starting the app** (done by `mcstart.sh`; `MC_KEEPFB=1` skips it).
- **Never run `vrpc_test` (or any second RPC client) while the app is running**: the reply is delivered to the wrong process; my call timed out and the app died.
- Graphics-layer tracing: getter 0x8874bc returns the debug int at 0x17c1acc; patch P6 (`MC_DGTRACE=1 bash stage_mc.sh`) makes it return 1 -> `+DGDFB_xxx:` / `-DGDFB_xxx:` lines on the console. Currently staged WITH tracing.

### Keys without a USB keyboard
The stick now occupies the USB port, so evdev injection is gone. `thread_usbkbd` maps single characters (0x0d Enter -> cmd 0x17, 0x1b -> 0x18 Return, 0x09 Tab, digits, letters - full table in the Ghidra decompile) and 3-byte arrow sequences. `src/mc/tools-keys.sh` SIGSTOPs the `USBKBD_MONITOR` thread, queues the bytes with TIOCSTI, then SIGCONTs it, so sequences are read whole. Verified: right, down, enter.

### File Browser crash = missing vendor-stripped artwork
- Enter on File Browser -> `MKPopupMenuSimple` ... `./Resource/image/IMAGE_BW_THUMB_UNFOCUS_FRAME.png not exist`, `IMAGE_BW_THUMB_FOCUS_FRAME.png`, `IMAGE_0DUMMY.png` -> SIGSEGV in MAIN, epc 0x720a80 (FUN_00720a14: draws `*(this+0xc)` image without a NULL check, reads +0x2c).
- The Resource partition holds only **42** images (AEI_* and a few IMAGE_*); the Realtek browser/setup artwork was removed by the vendor. Also missing at menu start: `image/IMAGE_NEWRSS_MENU_BT{HALFFOC,FOC,UFOC}.bmp`.
- Ways forward: (a) supply our own PNGs under the requested names (the log names each one as it is needed), (b) make the draw routine NULL-safe (patch at 0x720a14), probably both.
- Cosmetic: the menu is drawn over the stale splash ("System Loading" text shows through) - the menu background image is among the missing ones.

### Ghidra workflow
`ghidra/g.py` = compact client for the GhidraMCP HTTP API (`callers`, `dec`, `xrefs`, `str`, `ren`, `raw`). Decompiles in < 1 s. Callers through GOT-indirect calls are sometimes missing from its caller lists; `src/mc/dvdcallers.py` still covers those.

## 2026-12-13 (night) — File Browser and Setup open; placeholder artwork
Captures: `dump/mc/hdmi-file-browser-2026-12-13.jpg`, `hdmi-upnp-browser-2026-12-13.jpg`, `hdmi-setup-menu-2026-12-13.jpg`.
- **Placeholder artwork**: the binary references 453 image names (`image/IMAGE_*.png|bmp`, `./Resource/IMAGE_*.bmp`), the firmware has 42. `src/mc/mkimages.py` (run by `stage_mc.sh`; `MC_NOIMAGES=1` skips) writes our own PNG/BMP placeholders for every missing name into the staged `Resource/` and `Resource/image/` (860 files, list in `image/PLACEHOLDERS.txt`); style by name (focus = cyan frame, unfocus = grey, `*_BG` panels, five full-screen backdrops, `DUMMY` transparent). Real replacements go in `src/mc/images/` (copied last).
- **File Browser now opens** (no crash): `GBrowserGridViewAP` shows "Devices(All Media) 1/2" with **Network** and **Media Server** tiles; Enter on Media Server -> "UPNP(All Media) 0/0" (no servers: the app's own network bring-up cannot run in the sandbox). USB/card devices were not listed (the stick is mounted by us, not via the app's hot-plug path).
- The browser screen is visually messy: regions nobody draws show stale buffer contents. The first run used small backdrop placeholders; the full-screen opaque versions (IMAGE_COMMON_BG, _PURE_BG, _EDIT_BG, IMAGE_MINIB_BG, IMAGE_BW_L3BG) are staged and on the stick but **not yet seen in a run**.
- **Setup opens with its ORIGINAL artwork intact** (setup_menu has its own images): tabs System / Audio / Video / Network / MISC. From the home menu: Right x4, Enter. Sub-pages not explored yet.
- Home menu order (focus starts on the first icon): apps, File Browser, AirFun, Wi-Fi, Setup.
- Keys: Esc = "return" did not leave the browser's top level; plain letters produced no visible action there. Which character is HOME/MENU is still unknown (table is in `thread_usbkbd`).
- No crash guard was added to the draw routine 0x720a14 (no spare instruction slots for a clean patch); with all names present it is not reached.
- `src/tools/serlog.ps1` now retries/quietly gives up if COM3 is busy (back-to-back `mc.ps1` calls collided once).
- `mcusb_push.sh --tree` refuses while the app runs: push before `mc.ps1 -Reboot`... but after the previous app instance is gone (i.e. right after a reboot).

## 2026-12-13 (late) — Setup explored
Captures: `dump/mc/hdmi-setup-tabs-2026-12-13.jpg` (all five tabs), `hdmi-setup-info-2026-12-13.jpg`, `hdmi-setup-keytone-2026-12-13.jpg`. Tools: `src/mc/walk.ps1 -Prefix p -Steps "keys|keys|..."` (inject, grab after each step), `src/tools/sheet.sh <prefix> <n> <cols> <out>` (contact sheet, run in WSL).
- Navigation: Enter on the Setup tab row opens the list; Left/Right change category (wraps); Up/Down move; Enter opens a value popup or info page; Esc closes popups. All rendered with the vendor's original Setup artwork.
- **System**: Language (English), Text Encoding (Unicode UTF8), [one row hidden, see below], Time, Daylight Saving, Screensaver, Soft Keyboard Language, Resume Playback, Auto Standby in 3 hrs, CEC (On) ...
- **Audio**: Night Mode, HDMI Output (HDMI Auto), [hidden row], Surround Sound, Lip Sync (HDMI A/V Sync).
- **Video**: Aspect Ratio (16:9), TV System (HDMI Auto), [hidden row], 1080P 24Hz, Deep Color.
- **Network**: Wired LAN Setup (Off), Wireless LAN Setup (On), [hidden row], Virtual AP Bridge, PPPoE Setup, Device Name ("Realtek Smart Display 421").
- **MISC**: Version Info, Network Info, [hidden row], USB Upgrade, Key Tone Volume, Factory Default. (USB Upgrade and Factory Default were NOT activated.)
- **Version Info** popup: System 431867, Kernel 428251, Bootcode 0000.0311.ProBS, Audio 580479, RootApp 0, rootfs 2.15.46.0-ubunt, Wireless 428251. **Network Info** popup: wired N/A; wireless shows our live interface (MAC, mask 255.255.255.0, gateway GATEWAY_IP; IP shown N/A).
- **Changing a setting works**: Key Tone Volume 3 -> 4 via the popup list; the list updated. Settings live in a database file `/tmp/ramfs/Setup` (+ `Setup-journal`) inside the sandbox tmpfs, with a copy at `/usr/local/etc/dvdplayer/Setup` on the stick; whether a change survives a relaunch is untested.
- **Cosmetic defect**: a horizontal band (about y=550..590 of 1080) always shows stale splash content and hides the third list row on every Setup tab - it is the home menu's label strip area that is never repainted. Some multi-key bursts also moved the focus by fewer rows than keys sent (use `-Gap 2` or more, verify with a capture).

## 2026-12-13 (late) — stale band fixed (patch P7)
Capture: `dump/mc/hdmi-band-fixed-2026-12-13.jpg`.
- Cause: the band was the boot loading UI's activity-bar window (`RtkBootUP`, images `AEI_ACTIVITYBAR_01..26`). Stock destroys it only from the mirroring AP's handler (FUN_00593394) once `/tmp/aei_wfd_dfb_rtc` exists: `if (FUN_00593728() /* byte 0x17baf19 == 1 */) RtkBootUP::DestroyInstance() /* 0x596358 -> Instance(1) 0x5961bc */`. Our menu path never ran it.
- Fix **P7**: the P2 helper (0x5abc50) now does the same check and calls 0x596358 right after switching to MenuBarAP. Log shows `@@@WT: Instance:433: del RtkBootUP @@@`; thread count 27 -> 26 (loading thread gone). Setup lists are clean; the previously hidden third row on System is **Time**.
- Still cosmetic: the home menu has no backdrop of its own, so the static splash picture (with the words "System Loading") stays behind the icon row; the icons only appear after the first key press. Candidate fix: give `HomeMenu_noDB.rss` a background image (plain-text edit), or supply the missing `image/IMAGE_NEWRSS_MENU_BT*.bmp` art.

## 2026-12-13 (night) — home-screen cleanup: NOT solved (three attempts, findings)
Goal: give the home menu its own backdrop instead of the leftover "System Loading" splash, and have the icons appear without a key press. Result: no visible change; the staged build is back to the known-good set (P1-P7 + placeholder images). What was established:
- The home backdrop exists and is fine: `home_menu/skin4/image/HomeMenu_BG.fsp` is an ordinary opaque 1280x720 PNG (blue, with a picture of the device) - render in `dump/mc/homebg-on-magenta.jpg`. It is simply never painted on our boot-to-menu path; neither is the icon row until the first key. After a key, only the icons and the label strip are drawn (label on black boxes = `useBackgroundSurface` with an empty background surface).
- **R1** (HomeMenu_noDB.rss `<BackgroundDark>` -> "no" when no AP is current): applied, no effect.
- **There is currently no way back to the home menu from Setup or File Browser.** Esc ("return") goes list -> tab row in Setup but is swallowed at a top level; plain letters do nothing.
- **R2** (setup.rss: Return on the tab row -> `menuCmd("MenuBarAP","TopMenu",<home rss>,"")`): applied, never triggered - Return at top level does not reach the script's `onUserInput`.
- **P8** (SwitchToHome -> new `GoHome()` at 0x5b45d0 = SwitchAP(0, GetAP("MenuBarAP"), &{0x22,4,home rss})) and **P9** (MenuBarAP::ProcessKey 0x4696d0, case key 3 -> GoHome): applied, no effect. Tab (which `thread_usbkbd` maps to command 3) is logged as received but nothing is dispatched (no key-name line, no AP activity), so command 3 never reaches ProcessKey; Return at top level evidently does not call SwitchToHome either.
- P8/P9/R1/R2 are kept in `patch_dvdplayer.py` / `patch_rss.py` but **opt-in (`MC_EXPERIMENTAL=1`)**.
- Useful facts found on the way: MenuBarAP vtable 0x170dbd8 (ProcessKey = slot 3 = 0x4696d0, Activate 0x46a968); WfdDisplayAP vtable 0x1710878 (ProcessKey 0x593394); boot menu request = `new(0xc){0x22, 4, strdup(path)}`; `menuCommand` script function = FUN_0044aa8c ("NoBitBlt" sets a flag on the OSD manager at DAT_0182b8dc via vtable+0x128); MISC's previously hidden row is **Online Upgrade** (do not activate).
- **Operational rule learned:** push the tree to the stick BEFORE the reboot that precedes a launch. Pushing after the reboot leaves 47MB of file cache in the video blocks and the launch fails with `Error in remote malloc` (this kernel has no drop_caches).
- Settings do not persist across launches in practice because `mcusb_push.sh --tree` re-extracts the tree (Key Tone Volume was back to 3).

Suggested next approach (not started): stop guessing and trace. Enable the graphics trace (P6) plus the script engine's own prints and compare a first entry with a key-triggered redraw; or find where the view's first full blit is requested (the `BltRows` / `EntryTimes` logic in the RSS and its C++ counterpart) with Ghidra; for HOME, decompile `thread_usbkbd`'s dispatch (FUN_006dd164 = post command) to see why command 3 is dropped and which command the remote's HOME key really sends.

## 2026-12-14 — home screen FIXED by tracing (patch P11 + launcher Home press)
Capture: `dump/mc/hdmi-home-clean-2026-12-14.jpg` (startup home, File Browser focus, Setup, Home from Setup, File Browser, browser option menu).
**What the trace showed** (trace hook P10, `MC_KEYTRACE=1`, prints every command MenuBarAP::ProcessKey receives; viewer `src/mc/keytrace.ps1`):
- `thread_usbkbd` runs in **text mode** (`DAT_01725790 != 0`). In that mode only these are translated: Enter -> 0x17, Esc -> 0x18, arrows -> 0x13 up / 0x14 down / 0x15 left / 0x16 right, and 8-byte remote codes `ESC [ R M` + 4 hex chars (table extracted; e.g. `0124`/`0143` -> 0x11, `01fa` -> 0x18, `01f3`/`0110` -> 0x17, `019c` -> 0x13, `019d` -> 0x14, `01e9` -> 0x37 vol+, `01ea` -> 0x38 vol-, `00ff`/`00fd` -> 0x01, `0195`/`01f7` -> 0x02). Every other single character (Tab, letters) is sent as raw text, command -56 (0xC8). The "Tab = 3" table belongs to the non-text mode and is never used.
- MenuBarAP::ProcessKey also sees timer commands continuously (-20, -61) and -99 after each key.
- All of MenuBarAP's own go-home logic (commands 3, 0x11, 0x12) compares `m_startPage` (this+0x68) with page-table entries; on our boot path it is NULL, so they all fall through and nothing happens.
- AbstractAP::ProcessKey (0x5b9888) **case 3 is the SETUP key**, not Home: it builds `{4, strdup(page[5])}` and SwitchAP(MenuBarAP). Page table (FUN_00467450(skin, i)): 1 HomeMenu.rss, **2 HomeMenu_noDB.rss**, 3-4 GuideMenu, 5 setup.rss, 6 init.rss (first-run wizard), then videoSetting, spdif, wireless...
**Fix P11** (default on): trampoline at 0x5b45d0 hooked from MenuBarAP::ProcessKey entry - if the command is 0x11 it is rewritten to 3 and tail-called into AbstractAP::ProcessKey; the `li a1,5` at 0x5baad0 in that case is changed to `li a1,2`. So remote code `ESC[RM0124` (`tools-keys.sh home`) = **HOME** whenever a MenuBarAP page (home, Setup) is active.
**Backdrop**: a home page entered through that path paints correctly - blue `HomeMenu_BG`, icon row immediately, arrows, label. Only the very first entry at boot is bare. `mcstart.sh` therefore injects one HOME ~45 s after start (`MC_NOHOME=1` to skip). Result: clean home screen at startup.
**Still open**
- HOME does not work inside File Browser (GBrowserGridViewAP has its own handler): there command 0x11 opens the browser's **option menu** (Thumbnails / List / Preview; All Media / Movies / Photos / Music). No way back to home from the browser yet.
- File Browser has no backdrop of its own: it is drawn over whatever was there (the home menu shows through) and leaves a garbage strip at the bottom.
- The icon row label says "Apps" for the first icon; items are still mostly disabled by `serviceEnabled()`.
- P8/P9/R1/R2 remain opt-in and unneeded.

## 2026-12-14 — File Browser fixed (Home key everywhere, backdrop)
Capture: `dump/mc/hdmi-file-browser-fixed-2026-12-14.jpg` (device list, focus move, option menu, option menu closed, inside Network, Home).
- **HOME is now a real command (P12)**: the text-mode keyboard table's block at 0x43f608 (reached only for remote code `ESC[RM0143`) yields command **3** instead of 0x11. With P11's page-index change (case 3 -> page 2 = HomeMenu_noDB) command 3 means HOME. GBrowserGridViewAP passes it down to AbstractAP::ProcessKey by itself (log: `GiveUpFocus()` then `MenuBarAP Activate`); MenuBarAP gets it through the P11 trampoline (now keyed on cmd 3, not 0x11). `tools-keys.sh home` = `ESC[RM0143`; new `tools-keys.sh menu` = `ESC[RM0124` (cmd 0x11) which in the browser opens the option menu (Thumbnails / List / Preview; All Media / Movies / Photos / Music; Esc closes it). The stock SETUP key no longer exists (Setup is on the home menu).
- **Backdrop**: the browser loads `./Resource/image/IMAGE_COMMON_BG.png` (seen with `src/mc/tools-opens.sh <secs> <keys>` = strace of file opens on the MAIN thread while keys are injected). `mkimages.py` had a bug - names were tested with their extension, so every `*_BG` image became a 96x64 tile (the small box in the top-left corner). Fixed; the five real backdrops are 1280x720 opaque, small bars/lists/captions get small panels. The browser now has a clean dark backdrop, no home menu showing through, no garbage strip.
- Browser contents seen: Devices -> **Network** (contains "My Shortcuts", label clipped to "ortcuts") and **Media Server** (UPnP list, empty). Still no USB/card/HDD device in the list.
- Tree on the stick is now 69MB (the corrected backdrops are larger).

## 2026-12-14 — local USB storage in File Browser; playback starts but shows NO PICTURE yet
Captures: `dump/mc/hdmi-usb-browse-2026-12-14.jpg` (Devices -> USB -> SBRECOV (C:) -> media -> Video), `hdmi-usb-video-folder-2026-12-14.jpg`, `hdmi-player-resume-dialog-2026-12-14.jpg`.

### How storage reaches the app (all confirmed by logs)
- Stock `/sbin/hotplug` (kernel hot-plug helper; imported into the Ghidra project as program `hotplug`, use `GPROG=hotplug python g.py ...`) does the work: for `ACTION=add DEVPATH=/block/sda/sda1` it mounts the partition (tries ufsd, ntfs, vfat via `system("mount ...")`) under `/var/lock/hotplug/mount_tmp/.sda1`, `mount --move`s it to `/tmp/usbmounts/sda1`, creates `/tmp/ramfs/volumes/C:` -> mount point and `/tmp/ramfs/labels/C:`, then notifies the app.
- Notification = **SysV message queue**, key `ftok("/", 0x3b)` (evaluated inside the chroot!), message `{long type; char text[]}`: type 4 `"sda1 UP /tmp/usbmounts/sda1 /tmp/ramfs/volumes/C:"`. Other types: 3 disc, 6 USB port, 8 signature. It also signals the pid in `/var/lock/.DvdPlayer` (signals 46 / 49).
- The app's side: `System2ApDaemon` thread -> `Sys2ApBridge CallBack_block_event` (FUN_00633d4c). **The browser only lists the USB device after a type-4 `"<part> READY host0 USB <port>"` message** (`Find 0 dev_id 1, link C:, mnt /tmp/usbmounts/sda1`, `STORAGE TYPE 6 BLOCK : UPDATE`). On the stock kernel READY comes from a Realtek uevent variable (`RT_SIGNATURE`) that our kernel does not provide, so `mcstart.sh plug` sends it itself with `src/mc/mcmsg.c` (`mcmsg <root> <type> "<text>"`).
- The device list is an in-memory table: `/tmp/ramfs/volumes` is not read when the list is drawn (straced), so creating the link by hand is not enough.
- Sandbox additions (staged by `stage_mc.sh`, `MC_NOSHELL=1` omits): `/sbin/hotplug` + its stock libs (`ld-uClibc.so.0`, `libc.so.0`, `libgcc_s.so.1`), `/bin/busybox` + applet links, and **`/bin/sh` = `src/mc/mcsh.c`, a restricted shell**: logs every command to `/tmp/sh.log`, runs only mount/umount/mkdir/rm/cp/echo/... and refuses everything else (seen and refused: `ifconfig eth0 0.0.0.0`, `dd if=/dev/mtdblock/disc ...`, `tar` of NAND params, `/etc/dvdplayer/script/run_tail`), refuses any non-mount command naming `/sys/`, `/proc/` or `/dev/`, **forces device mounts read-only** and refuses `remount,rw`. `/var/lock` is now a link to `/tmp/lock` as on stock. Disk nodes `/dev/sda*` and `/dev/scsi/host0/bus0/target0/lun0/{disc,part1..3}` are created by `mcstart.sh`. `mcrun` passes the caller's environment when `MCRUN_KEEPENV=1`.
- `mcstart.sh plug [sda1]` = run the helper for a partition, then send READY. **Do it while File Browser is the active screen.** On the home menu the notification crashes the app: P13 fixed the first unsafe spot (epc 0x46a524, NULL "AP under the menu"), a second one remains (not yet located).
- Media: test clips are generated by `src/mc/mkmedia.sh` (our own synthetic test pattern + tone) and copied to the stick's FAT partition by `mkmedia_fat.sh` (`sda1:/media/{Video,Music,Photo}`); sda1 is what the helper mounts (volume label SBRECOV). Path to a clip: Devices -> USB -> SBRECOV (C:) -> media -> Video. The Photo folder shows a real JPEG thumbnail (JPEG decode works).
- **Do not open Network -> My Shortcuts**: it crashes the app (Samba shortcut list).

### Playback results (VideoPlaybackAP)
| Clip | Result |
|---|---|
| MPEG-2 or H.264 in **.ts** | app aborts: `CMPEG2InputPin.cpp:218 PrivateInfo(): Assertion length == (sizeof(long)*2) failed` |
| H.264 + **AC3** in .mkv | audio CPU: `New Format AC3 ... Receive Unsupported Type` -> `FE_Playback_FatalError [10000003]` |
| H.264 + AAC in .mp4 with moov at the end | rejected before playback: `[FmtParser] type = 0 (unknown)` (probe reads the first 32KB) |
| **H.264 + AAC in .mkv** | **plays through**: `New Format RAW AAC`, audio sync starts, `frameRate = 30.01`, runs 20 s to `FE_Playback_AudioEOS`; on replay the app shows its resume dialog ("OK: Start from last play / Cancel: Start from beginning"). **Screen stays black.** |
Untested: MP4 with faststart, MKV with MP3 / PCM, AVI (all on the stick now: `a_`..`e_` files).

### Why black: the firmware's picture gate (same as VIDEO_DECODE.md "REFCLOCK magic byte")
During playback `VO_MIX1` (0x18005008) = 0x02: no video-plane bit (0x20). The video firmware's `vo_receive` drops every picture unless `REFCLOCK[116]` is 0xAE/0xAF (check at 0x81d96210..0x81d96238); the vendor's mirroring player sets it through `CReferenceClock::SetReservedField()`, the generic player does not.
- Attempted live fix: change the `bnez v0` at 0x81d96234 (phys 0x01d96234) to an unconditional branch. **I got the byte order wrong first** (`vrpc_test peek/poke` show and take the host little-endian view of big-endian firmware memory: bytes `14 40 fd 68` read as 0x68fd4014; to write `10 00 fd 68` you must poke 0x68fd0010). The first poke wrote a garbage instruction, one replay ran against it, then it was corrected. No picture appeared afterwards (MIX1 0x82), but the coprocessor may already have been upset, so **this experiment is inconclusive and must be repeated cleanly from a fresh boot**. The device was rebooted (firmware RAM restored).
- Cleaner alternatives: make the app set `REFCLOCK[116] = 0xAF` when it creates the reference clock (find `CReferenceClock::SetReservedField` and the refclock creation in Ghidra), or set the firmware global that bypasses the gate (bit 0x200 of `*(0x900008d4)`).
- `vrpc_test peek`/`poke` (plain /dev/mem) are safe while the app runs; anything that sends an RPC is not.

## 2026-12-14 — VIDEO PLAYS in the stock player (patch P14)
Capture: `dump/mc/hdmi-video-playing-2026-12-14.jpg` - five HDMI frames of `b_h264_aac.mkv` (our testsrc2 pattern) played from the File Browser; the burned-in timecodes read 00:00:00.700, 07.733, 14.767 and 19.833 (last frame held) in captures taken about 7 s apart, i.e. normal speed. `VO_MIX1` = 0x22 during playback (video plane on, OSD off).
- **P14**: both `CReferenceClock` constructors (0x684f78 - the one actually used - and 0x6852e8) initialise the shared 128-byte REFCLOCK and end with `WriteULONG_BE(core + 0x74, 0)`. The `move a1,zero` before that call (0x68523c / 0x6855ac) is now `lui a1,0xaf00`, so byte 116 = 0xAF (one picture per display refresh; `MC_MAGIC=ae` selects 0xAE, `MC_NOP14=1` skips). This satisfies the firmware's `vo_receive` gate without touching the firmware. Class facts: vtable 0x1712720, core pointer at this+4, core allocated by FUN_00676998(name, 0x80, ...).
- The earlier in-RAM firmware poke is therefore unnecessary (and was never cleanly tested).
- Working recipe, end to end: `stage_mc.sh` -> `mcusb_push.sh --tree` -> `mc.ps1 -Reboot -Tag x` -> `tools-nav-video.sh [extra keys]` (opens the browser, runs `tools-plug.sh`, walks Devices -> USB -> C: -> media -> Video) -> Enter on a clip. `tools-mix.sh` reads VO_MIX1 and the thread count.
- Format status so far: **H.264 + AAC in MKV plays** (picture confirmed; audio accepted by the audio CPU but not verified by ear/capture). MP4 (even with faststart) is refused - the browser shows a "forbidden" icon and stays in the list. `.ts` asserts, AC3 is unsupported. MKV with MP3 or PCM audio and the AVI are still untested (a blind key batch drifted into the Music and Photo folders instead).
- Seen in passing: Music folder lists `test_tone.mp3`, Photo folder shows the JPEG with a real thumbnail.

## 2026-12-14 — audio check through the capture dongle: NOT confirmed (inconclusive)
Tools: `src/tools/hdmi-audio.ps1 [-Seconds n] [-WithVideo] -Out x.wav` records the dongle's audio input ("Digital Audio Interface (USB3.0 Audio)", 48 kHz stereo 16-bit) with the Windows capture API and reports/fixes the input's mute and level; `src/tools/wavtone.py x.wav 440` prints per-second RMS, peak, zero-crossing frequency and the level at an expected tone. `src/mc/tools-replay.sh` replays the current clip from the beginning; `tools-mix.sh` reads VO_MIX1.
- Three recordings (7-9 s each) taken while `b_h264_aac.mkv` (440 Hz sine, about -18 dBFS) was visibly playing: **every sample is exactly zero** (-240 dBFS), with audio-only capture, with video+audio capture, and with the input confirmed unmuted at 100%. Windows microphone privacy = Allow. The idle dashboard gives the same exact zeros.
- Device side during playback looks right: audio CPU `New Format RAW AAC`, `AACDEC FILE INFO`, DAC change point at 0xbb80 (48000), `AUDIO_CONFIG_CMD_MUTE 0`, channel status written for I2S/SPDIF/HDMI. HDMI transmitter registers: `HDMI_CR` (0x1800d034) = 0x15 (enablehdmi, enablehdcp, tmds_encen), `HDMI_ICR` (0x1800d0bc) = 0x08000000 (enaudio), `HDMI_ASPCR1` (0x1800d054) = 0x2003 (2 channels), `HDMI_ACRPCR` (0x1800d06c) = 0x1800 (N = 6144, CRP not disabled), `HDMI_ACRPCTSR` = 0x24414, `HDMI_GCPCR` = 0x0c (GCP on, clear-AVMUTE), `HDMI_AUDIO_ST` (0x1800d004) = 0x4 (owctshw flag).
- **What this does and does not show:** there is no positive control - no HDMI source known to carry sound has been recorded through this dongle with this script - so "silence" could be the PC capture path rather than the device. It could equally be real: e.g. audio samples not reaching the HDMI transmitter on our kernel (audio clock / I2S routing done by something in the stock boot we do not run), or the link's HDCP state.
- **CORRECTION 2026-12-13 (later the same day; the "12-14" heading date is wrong): positive control done - the capture path WORKS.** The user plugged a known HDMI source with sound into the dongle; the same `hdmi-audio.ps1 -Seconds 8 -WithVideo` + `wavtone.py` gave real audio (RMS -43 to -51 dBFS, peaks about -26 dBFS, `dump/mc/audio-control.wav`). So the exact-zero recordings from the ScreenBeam are **real silence: the device sends no audio samples over HDMI** during stock-player playback on our system, even though the audio CPU decodes and the transmitter's audio-enable registers look right. Not yet known: where the samples stop (audio-CPU output routing / I2S-to-HDMI path / audio clock / a Setup > Audio > HDMI Output setting / HDCP state). Next step is on the device, not the PC.
- (Superseded) To settle it: (a) plug any HDMI source with sound into the dongle and run `hdmi-audio.ps1` + `wavtone.py` as a control, or (b) connect the ScreenBeam to a TV/monitor with speakers and listen while a clip plays, or (c) compare the audio-related SoC registers against a stock-firmware boot.

## 2026-12-13 (evening) — why there is no sound: video runs unsynchronised at 2x, audio stalls on the clock
(The two sections above carry a wrong "12-14" date; they are from 2026-12-13.)

**CORRECTION to "VIDEO PLAYS ... normal speed" above: playback is NOT at normal speed.** Measured with the shared
REFCLOCK: the 20 s clip `b_h264_aac.mkv` (30 fps) finishes in about 10.7 s, `videoSystemPTS` advances 2.0 s per second.
That is the documented behaviour of `REFCLOCK[116] = 0xAF` (one picture per 60 Hz refresh, VIDEO_DECODE.md); the earlier
"captures about 7 s apart" estimate was too coarse.

Findings (all from HDMI audio capture + serial log + live REFCLOCK reads):
- **HDMI audio path works.** Real 440 Hz tone at about -24 dBFS was captured from the ScreenBeam (0.5 - 1.5 s bursts).
  Control: a known HDMI source through the same dongle/script gives audio, so earlier exact-zero recordings were real silence.
- **Why mostly silent:** mastership is {system 0, video 2 AUTO_SLAVE, audio 3 AUTO_MASTER}, but the video-out behaves as
  master: it rewrites `RCD` on every picture (`RCD = videoPTS - GPTS`), so the reference clock runs at 2x. The audio-out
  logs `AO: starting the init sync`, its position jumps to 15-18 s within the first 2 s (the earlier audio is discarded),
  then `AO: hold2 <pts> <ticks>` counts down until the clock reaches that PTS, then `AO: drop ... -5000` (about 60 ms
  late) and only the last second or so of the clip is heard. With a resume bookmark the same thing happens from the
  bookmark position.
- **Volume is not the cause**: `AUDIO_CONFIG_CMD_VOLUME 0` is sent at start and after VOL+ (remote code `ESC[RC01e9`,
  VOL- = `ESC[RC01ea`, handled by VolumeCtrlAP, no crash); the tone bursts are at full level. EDID is read
  (`HDMI_Device=1`), output = PCM 2ch 48 kHz.
- **Firmware experiments (RAM pokes, undone by reboot):**
  1. `beqz v0` at 0x81d957d0 -> nop (skips the magic gate; bytes verified `10 40 02 8f` at phys 0x01d957d0) plus
     `REFCLOCK[116] = 0` right after the clock is created: pictures are still shown, but at about 3.7x (as fast as decoded,
     like 0xAE). So the low-delay behaviour is not caused by the magic byte; the firmware build presents without waiting
     for the clock.
  2. Forcing all seven tests of bit 0x200 of the firmware flag word `*(0x900008d4)` to the "set" side (0x81d86a84,
     0x81d8ad58, 0x81d92730, 0x81d9291c, 0x81d957d0, 0x81da60b4, 0x81da6568): **breaks the video firmware** (solid pink
     screen, app prints `RefClock: needs reboot`). Do not repeat. The flag word is in a region we cannot read from Linux
     (0x9000xxxx); it is modified at 0x81d84588 (clear 0x800), 0x81dfc168 (clear 0x200 when the debug-print flag is off).
- **60 fps clip** (`f_h264_aac_60fps.mkv`, added to `mkmedia.sh` to get 1x video in 0xAF mode): pressing Enter on it does
  nothing (no `loadMedia`), and afterwards no other file starts either on that boot (one more stuck thread per Enter).
  Suspected: the loader hangs on that file. **Do not select it**; it is still on the stick (sda1 `/media/Video`).
- Resume: the player saves a bookmark (`/tmp/ramfs/bookmark.sdb`, copied to `usr/local/etc/dvdplayer/` on the stick) and
  on the next play resumes under a broken "Start from last play?" dialog (Cancel does not restart). **Setup > System >
  Resume Playback is now Off** (stored in the stick's `Setup` file; a `--tree` push resets it) and the stick's
  `bookmark.sdb` was deleted. With it off, Esc + Enter replays the clip from zero without a reboot.
- Setup navigation: Enter on the tab opens its list; HOME does not work inside a list or popup (Esc out first).

Tools added: `src/mc/rcscan.c` (+ `build_rcscan.sh`, copies it to the device's `/tmp/rcscan` and must be re-run after
each reboot): `scan [from]`, `auto` (waits for a live REFCLOCK in 0x0f400000-0x10000000 and prints its fields; env
`RC_N`, `RC_MS`, `RC_SET116`), `watch`, `hex`, `set8`. Wrappers `tools-rc.sh`, `tools-rcdump.sh`, `tools-dev.sh <file>`
(run a local command file on the device). REFCLOCK layout confirmed live (big-endian): RCD 0, videoSystemPTS 24,
audioSystemPTS 32, videoRPTS 40, audioRPTS 48, mastership 64-67, masterGPTS 80, magic 116. The MIS 90 kHz counter read
from Linux is about 67 s ahead of the GPTS the video firmware uses.

**Where this leaves audio:** sound needs the video-out to present pictures against the clock at 1x (or the video to be
paced from the input side, as `sbplay` does) so that audio and video agree. Options not tried yet: pace the demuxer's
video delivery inside the app; make audio the real master and find the firmware's synchronised presentation path
(the byte-116 users at 0x81d91a14, 0x81e28ab4.., 0x81e716f8, 0x81ea62bc); play audio-only files (Music folder) where no
video clock interferes - untested and the quickest next check.

## 2026-12-13 (night) — the stock A/V bringup we bypass is RootApp (not init, not just the monitor)
Investigating whether booting genuine stock would behave differently (decrypted stock rootfs at WSL `/root/liverootfs`):
- **Stock init does NO A/V bringup.** `etc/inittab` -> `rcS` -> `rcS1` -> `rcS2`. The only module loads are wifi
  (8192du/8821au for our btype 100B), sata_mars, mmc, rtk_sd, rtl8152. No venus/vcpu/acpu/i2s. rcS2 launches the app
  from `/usr/local/bin` with `cd /usr/local/bin; ./RootApp DvdPlayer&` (falls back to `./DvdPlayer&` only if RootApp is
  missing). So the environment difference between stock and our chroot is **RootApp + cwd=/usr/local/bin + stock
  /usr/local/etc**, not an init step.
- **RootApp (115KB MIPS ELF, `usr/local/bin/RootApp`) is the A/V loader.** Its strings: `Loading audio firmware...`,
  `Loading video firmware...`, `bluecore.audio`, `video_firmware.{bin,32m.bin,64m.bin}`, reads `/dev/mtd/0`,
  `/dev/mtdblock/0`, `/dev/mem`; `pli_resetRPC` / `reset rpc:` / `/dev/rpc/100`; opens `/dev/venus_irrp`, `/dev/mcp/*`,
  `/dev/auth/0`, `/dev/watch`; writes `/usr/local/etc/dvdplayer/isRTC` and `aei/counter.txt`; then `execv`s DvdPlayer
  (`root execute %s...`) and watchdogs it (`WatchDog does not receive signal for 2 seconds`).
- **DvdPlayer itself does NOT load the firmware** — it only `wait audio fw ready...`, reads `AUDIO firmware version`,
  and sends the sink's audio EDID: `ENUM_AUDIO_EDID_ENABLE(Really send ADB to AUDIO FW)`, `Pass ADB data to audio
  firmware`. So launched bare (our `./DvdPlayer&`) it runs against whatever A/V firmware the **monitor** loaded at boot,
  with **no RPC reset and no ADB/audio-EDID handshake**. (In our runs the ACPU still decodes AAC and briefly outputs,
  so a firmware is present; what is skipped is RootApp's reset + ADB + a possibly-different firmware image + priorities.)
- **Consequence for the plan:** a full stock boot is largely equivalent to "launch via RootApp", because stock init
  adds nothing else for A/V. RootApp is testable in our EXISTING chroot (add RootApp + the fw images + the /dev nodes it
  needs) — but it needs `/dev/mtd/0` + `/dev/mem`, which our sandbox deliberately omits. That is the one trade-off.
- Still true that the measured sync fault is video-driven (video-out presents ASAP -> 2x -> AO drops), which RootApp
  would not obviously change; but RootApp's RPC-reset + audio-EDID path is the most likely reason stock audio behaves
  differently, and is the cheapest thing left to try before (or instead of) a stock boot.
- Stock boot route if we do it (no NAND write, RAM-only, reverts on reset): pristine stock NAND is saved
  (**CORRECTION 2026-12-22:** `dump/nand_data.bin` (deleted 2026-12-23, see `CLAUDE.md`) is a DIFFERENT unit's chip-off dump — NOT this unit's stock NAND; this unit's stock rootfs (blocks 1463+) and the vendor rescue image are no longer on its NAND, so this stock-boot route is moot. This unit's own reference dump is `dump/nand_live_backup_20261211.bin`, and the media center now runs from NAND anyway); stock rootfs (mtdblock1 squashfs) on NAND is untouched; stock
  kernel is recoverable from that dump (or `dump/kdec.bin`, a raw MIPS kernel image — provenance unverified). Monitor
  `load asc://tty0` a decompressed stock kernel to 0x80100000 then `go 0x80100000 mtdparts=rtk_nand:187264k,29056k
  root=31:01 init=/bin/sh` (TRACK B, hwmap.md) — but init=/bin/sh skips rcS, so to get RootApp's bringup we'd run it by
  hand, or let stock init run and get root another way. #106 stays on NAND throughout.

## 2026-12-13 (late) — RootApp in the chroot WORKS but does NOT fix audio; the sync fault is firmware-inherent
Tested the user's hypothesis: launch the app the stock way (`RootApp DvdPlayer`) so the stock A/V bringup runs,
instead of our bare `./DvdPlayer&`. Done inside our existing chroot (no stock boot), gated behind `MC_ROOTAPP=1` in
`mcstart.sh`.
- **RootApp runs in our chroot.** Staged `RootApp` + its dynamic libs (libpthread/libdl/libstdc++/libm; DvdPlayer
  itself is static) into the on-stick tree. Extra nodes it needs (all gated by MC_ROOTAPP): `/dev/mtd/0` c90,0 (it
  reads+AES-decrypts the A/V firmware; READ-only — disassembly shows MEMGETINFO + MCP_AES_Decryption + pli/md_write, no
  MEMERASE/flash write), and two faked-to-/dev/null nodes: `/dev/watch` (so its watchdog child can never arm the real
  hw watchdog c235 and reboot us) and `/dev/venus_irrp` (real c234 returns ENXIO — sensor absent — and RootApp bails on
  it). Serial confirms the full stock bringup: `pli initialization`, `reg_cold_rst(0x1)` -> `warm boot(0x3)` (coprocessor
  reset), `root execute DvdPlayer...`, then DvdPlayer boots to the home menu. `Audio Version = 580479`, `AO: Actiontec
  1.4.34`.
- **It does NOT fix file-playback audio.** Playing `b_h264_aac.mkv` via RootApp: still only a ~2.5 s burst of real
  440 Hz tone (-24 dBFS) then silence (vs ~1 s before). The reference clock still shows the video-out driving `RCD`
  and racing to the clip's end PTS in ~1.5 s wall (now ~13x, even faster than the 2x seen with P14 alone — RootApp's
  coprocessor reset changed the presentation mode). Audio still `starting the init sync` -> jump ahead -> hold -> drop.
- **Decisive isolation — P14 is required and not the cause.** Rebuilt DvdPlayer with `MC_NOP14=1` (keep menu patches
  P1-P13, drop the REFCLOCK magic byte) and launched via RootApp: screen is **BLACK** (the firmware's `vo_receive`
  gate drops every picture without the magic byte) and audio drops **everything** immediately (`AO: drop -15121882`
  repeatedly, no hold, straight to EOS). So P14 is needed just to get any picture, and the A/V-sync fault exists with
  or without it.
- **Root cause (now firm):** this firmware build does not do synchronized file playback. Mastership is
  {system 0, video 2 AUTO_SLAVE, audio 3 AUTO_MASTER}, i.e. audio is *configured* as master — but the video-out ignores
  the clock (low-delay mirroring build), presents pictures as fast as decoded, and rewrites `RCD` from the video PTS, so
  the audio-out can never hold sync and drops almost everything. The one path that works on stock (mirroring) is
  real-time and self-pacing, so it never needs this sync.
- **Implication for a full stock boot:** stock init (`rcS1/rcS2`) adds nothing else for A/V, and RootApp is now proven
  in our chroot, so a genuine stock boot would almost certainly show the same file-playback behaviour. Not worth the
  risk unless we specifically want to rule out the full stock `/usr/local/etc/dvdplayer` config.
- **The real fix direction** (not done): pace the app's demuxer video output like `sbplay` paces its input, so the
  always-present-ASAP video-out runs at 1x and audio can hold sync. That is a bigger app-side change (throttle the
  file->ring feed to frame rate). Alternatively accept file playback as video-only here; audio works in mirroring.
- Kept: `MC_ROOTAPP=1` support in `src/mc/mcstart.sh` (gated; default launch unchanged). Stick tree restored to the
  P14 build. Device rebooted to normal (#106).

## 2026-12-13 — AUDIO OUT OF HDMI NOW WORKS: autoPTS (the app's own sync mode), enabled by one file
After the firmware RE showed the video-out can't be rate-gated on the present side (VIDEO_DECODE.md), switched to the
app side. Found DvdPlayer's built-in **autoPTS** mode, gated by a debug file **`/tmp/autopts_on.txt`** (checked in
`CNavigationFilter::ThreadProc`, FUN_00a573ec @0xa573ec; reader FUN_00a54514 @0xa54514 does `fscanf("%d")` -> the file's
integer is a lip-sync delay in ms, stored *90 as 90kHz ticks). Default OFF in stock. When ON it sets a mode bit
(`FUN_00a452dc(1, 0x1000001)`) and takes an RCD-delivery path (`"Deliver RCD to f/w"`), i.e. the APP drives A/V timing
instead of leaving it to the firmware.
**Result (RootApp launch, b_h264_aac.mkv):** creating `/tmp/autopts_on.txt` = "2" raised captured HDMI audio from
~1-2s (108/36 windows) to **~6-7s (313-369 windows) of clean 440Hz tone** - confirmed on a clean boot with it baked in.
So **audio DOES come out of HDMI during file playback** - the earlier "no audio" was the audio-out dropping everything
while trying to sync to the video-mastered racing clock; autoPTS fixes enough of that for audio to play.
**Baked in:** `src/mc/mcstart.sh` now writes `${MC_AUTOPTS:-2}` to `$M/tmp/autopts_on.txt` on launch (MC_NOAUTOPTS=1
disables). Pushed to the stick.
**Still not 1x:** video still presents at ~2-2.5x (firmware 0xAF one-per-refresh + decode runs ahead), so it EOSs at
~7-8s wall and cuts the audio off there; audio output itself is realtime (played ~7s of tone in ~8s). The remaining
piece for FULL-length synced playback is throttling the app's demuxer->ring FEED to realtime (true input pacing, like
sbplay) so video runs 1x and never EOSs early - an injection into `CNavigationFilter::ThreadProc`'s ES-write loop.
Combining autoPTS with NOP'ing the firmware re-master (0x81d9326c/70) did NOT hang this time (autoPTS supplies a clock)
but did not slow video either. Device rebooted to normal; firmware pokes reverted (RAM-only).

## 2026-12-13 — feed-throttle injection point located (CMPEG2InputPin::PrivateInfo)
Toward full-length 1x playback: the 60fps clip (f_h264_aac_60fps.mkv) with autoPTS+RootApp gave the most audio yet -
**504 windows (~10s continuous, span 9.4-19.4s)** vs ~7s for 30fps - but still not the full 20s, because the decoder
runs ahead (~2x) regardless of content framerate (the 0xAF one-per-refresh does NOT cap decode). So a real feed throttle
is still needed.
**Injection point found:** the per-video-chunk DECODE command (with its 64-bit PTS) is built in
**`CMPEG2InputPin::PrivateInfo` = FUN_009e5e54 @0x9e5e54** (DvdPlayer; the `[..]INBAND_CMD_TYPE_DECODE.pts=%lld` log is
at 0x9e6710, string 0x01492c48). param_2 selects the inband cmd type (1 = PTS carrying a 64-bit value in param_3[1:0];
0x45 etc. others); the DECODE path commits the ES chunk to the video ring. This is the clean place to throttle video:
on the first DECODE record (startPTS, startClock=FUN_00675024()); on each subsequent one, if now < startClock +
(pts-startPTS), usleep the difference -> decoder starved to 1x -> video never EOSs early -> audio plays full length.
**Build plan (not yet done):** hand-assemble a MIPS throttle (read clock, 64-bit PTS compare, usleep) into a DvdPlayer
code cave + 2 static words (startPTS/startClock), hook FUN_009e5e54 (or just the DECODE branch), as a new patch in
`src/mc/patch_dvdplayer.py` (P15); re-stage the 22MB binary and iterate. This is an app-side binary injection of similar
nature to P1-P14 but with a timing loop; expect a few test iterations. Decompile saved: dump/mc/privinfo.c, navpace.c,
deliver.c. Device rebooted to normal.

## 2026-12-14 — P15 video feed-throttle: BUILT and works mechanically, but does NOT fix audio (audio is AO-limited)
Built the feed throttle as planned (overnight, autonomous). The injection mechanics all work; the audio does not improve.
**P15 (opt-in MC_P15=1 in `src/mc/patch_dvdplayer.py`):** a hand-assembled MIPS pacer in a `.data` code cave at
`0x01725490` (anchor/counter words at 0x017259a0/a4), hooked into DvdPlayer. It calls the app's own `usleep` wrapper
`FUN_0067a744(ms)` and 90kHz clock `FUN_00675024` (reads MIS 0x1801b540). Confirmed: `.data` is executable on this
kernel, the hook fires, and sleeping measurably changes timing.
**Hook lessons (important for any future attempt):**
- The INBAND **DECODE** command `CMPEG2InputPin::PrivateInfo` param_2==0x17 (hook 0x9e670c, clock already at sp+16) is
  **safe to sleep in** (no watchdog) but fires **many times per frame** (per NAL/packet), so per-hit sleep over-throttles
  (50ms -> permanent black / pipeline starve, app still alive).
- The INBAND **PTS** command param_2==1 (hook 0x9e6080, real frame pts at param_3[0]) is **per-frame** but the handler
  **holds a lock** — sleeping there (or calling FUN_00675024, which also locks) **hangs the app** (RootApp watchdog:
  "WatchDog does not receive signal for 2 seconds"). So you cannot sleep at the per-frame hook.
- A frame-counter pacer at the DECODE hook (count hits, pace to clock0+counter*TPF, sleep deficit; reset only when
  |drift|>~16s) slows video from ~2.5x toward ~1.17x but **plateaus ~1.17x** regardless of TPF (3000/3900/6000 all ~1.17x)
  because the decoder/VO buffer and run ahead of the feed — the feed rate does not cleanly gate the display rate.
**THE DECISIVE FINDING:** captured HDMI audio length is **~6s at EVERY video rate** (2.5x, 1.3x, 1.17x, and <1x attempts).
So the audio cutoff is **NOT** video EOS / racing — it is the **audio-out dropping sync** after ~6-7s, independent of the
feed. The feed throttle is therefore the **wrong lever for audio**. (autoPTS already extends the AO from ~1s to ~6-7s; the
60fps clip reached ~10s; but the AO still gives up because the shared clock is video-mastered and drifts.)
**Net state / deliverable:** the working media-center build is **P1-P14 + autoPTS** (NO P15) — audio DOES come out of
HDMI for ~6-7s of clean tone, video plays (fast, ~2x). P15 stays in the patcher as an opt-in experiment (MC_P15=1,
MC_P15_TPF=<ticks/frame>) that smooths video toward ~1.2x but does not help audio. Stick restored to the clean build;
device rebooted to normal.
**What full-length synced audio actually needs (unsolved):** make the AUDIO master the shared reference clock (so it runs
at audio-realtime and the AO never drifts), i.e. stop the VCPU video path re-mastering RCD (0x81d9326c/70) WITHOUT hanging
— which needs the per-slot VO clock to advance from GPTS on its own (the firmware code-injection in VIDEO_DECODE.md that
we did not complete). The app-side autoPTS "Deliver RCD to f/w" path (FUN_00a93188) never fired in tests; making it deliver
a realtime RCD is the other candidate. Both are deep; the feed throttle is confirmed a dead end for audio.

## 2026-12-14 — final state of the media-center audio/video effort (summary)
Exhausted the external levers for full-length SYNCED playback. Confirmed walls:
1. autoPTS (`/tmp/autopts_on.txt`, baked into mcstart.sh): **WORKS** — audio comes out of HDMI, ~6-7s of clean tone
   (vs ~1s before); the single biggest win. Default-on.
2. Feed throttle P15 (opt-in): built and mechanically works, but audio length is AO-limited (~6s at every video rate),
   so it does not help audio. The per-frame hook is lock-protected (can't sleep); the per-NAL hook over-throttles.
3. autoPTS "Deliver RCD to f/w": its source FUN_00a93188 returns a stored global (discrete RCD corrections), not a
   continuous realtime clock, so it can't feed the AO a realtime reference either.
4. Firmware: video masters the shared clock; disabling the re-master (0x81d9326c/70) hangs (the per-slot VO clock then
   never advances); the free-run and present-pacer patches don't control the rate.
**Root cause of the residual audio cutoff:** the audio-out drops sync after ~6-7s because the shared reference clock is
driven by the video path (racing), not by audio/realtime. Fixing it for real needs a FIRMWARE code injection that makes
the VO per-slot clock advance from GPTS at realtime so the video path stops racing the clock and audio can master it
(scoped in VIDEO_DECODE.md; deep + crash-prone; not completed). The app/feed side cannot fix it.
**Current deliverable:** boot via RootApp (MC_ROOTAPP=1) -> autoPTS on -> the stock player PLAYS H.264+AAC MKV from USB
with **audio out of HDMI** (~6-7s) and full-screen video (fast, ~2x). Clean P1-P14+autoPTS build is on the stick; P15 is
an opt-in experiment. Device on the normal dashboard; nothing persistent beyond the stick's app tree + the (already
documented) mcstart autoPTS line.

## 2026-12-14 (later) — FILE PLAYBACK FIXED: 1x video, full-length audio, A/V in sync (`mcsync`)
**CORRECTION of the two sections above** ("final state ..." and the P15 conclusions): full-length synchronised
playback does NOT need a deep firmware code injection, and the "audio-out gives up after ~6 s" reading was wrong.
The synchronised paths are intact in both coprocessor firmwares; Actiontec only left them switched to their
screen-mirroring behaviour. Three small things turn them back on, all done by a new helper daemon,
**`src/mc/mcsync.c`** (stick: `/mnt/data/tools/mcsync`, started/stopped by `mcstart.sh`; `MC_NOSYNC=1` disables,
`MC_SYNCV=1` = verbose log; log `/tmp/mcsync.log`). Nothing is written to NAND; a reboot removes everything.

**Result (b_h264_aac.mkv, 20 s, launched the normal way with RootApp + autoPTS):** HDMI capture shows the timecode
advancing exactly 1x (11.9 s of content in 11.9 s), **all 20.0 s of audio** come out (998-1000 of 1000 20-ms windows),
and video and audio both sit within ~50 ms of the same realtime clock from the first frame to the last
(`v-clk` -2000..-5900 ticks, `a-clk` -100..-6100 ticks at 90 kHz; relative A/V offset about +-45 ms worst case).
Replaying in the same session works (each playback gets a new clock, found automatically). PCM audio
(d_h264_pcm.mkv) works the same. **Pause/resume works**: resumed after a 69 s pause with continuous audio and the
same sync. MPEG-4 ASP video in AVI plays at 1x.

### What was actually wrong (three independent things)
1. **Video-out in "master" mode.** `vo_sync_sm` decides `master = (refclock[65]==1) || (refclock[65]==2 &&
   refclock[67]==0)` (0x81d91f90..0x81d91fbc). The app sets video = AUTO_SLAVE(2) and nobody ever sets the
   master-state byte 67, so video is master. In master mode the firmware shows **one new picture per refresh by
   design** (mirroring), keeps pulling its clock forward to the newest decoded picture ("jitter ctrl", threshold
   `*(*(0x90000800)+0xc1e8)`, branch 0x81d92fd4) and writes `RCD` itself. In **slave** mode (byte 65 = 0) it runs
   the real sync path: clock = 90 kHz counter + RCD (averaged), pictures chosen by PTS.
2. **Magic byte 0xAF selects the mirroring picture-advance routine.** `FUN_81d918dc` (0x81d91a10): `refclock[116]
   == 0xAF` -> `FUN_81d86000` (one picture per refresh); anything else that passes the `vo_receive` gate, i.e.
   **0xAE**, -> `FUN_81d863fc`, the normal "pick the due picture by PTS" routine. P14 writes 0xAF; mcsync switches
   the byte to 0xAE when it anchors a playback (P14 is still needed so that pictures are accepted before that).
3. **Nobody supplies the clock, and the audio firmware throws audio away.**
   - The audio-out (`AO: Actiontec 1.4.34`, sync function `FUN_81b26dcc`) does not use `RCD` at all. With
     `refclock[0x71] bit0 = 1` ("global RCD", set by autoPTS) its clock is `PCR90k + aeiRCD`, where **aeiRCD =
     refclock[0x78..0x7f]** must be written by the application ("Deliver RCD to f/w") - which the stock app never
     does for files. With bit0 = 0 ("local RCD") it follows the video-out's instantaneous `picturePTS - now`
     that the video-out publishes at refclock[0x50] (the field we had labelled masterGPTS).
   - `FUN_81b25fd8` = WFD "mute at beginning": for the first second(s) after start it **flushes all incoming audio**
     (`DAT_81beecd0` armed, `DAT_81beecd4 & 4`, window `MuteBegin` s). With the decoder running at ~7.7x that is the
     11-13 s of audio that "went missing" at every start (= everything that had been pre-buffered).
   - `[WFD][DEC] in ring buffer almost full, flush it` (0x81b776f0): the audio decoder flushes its input ring when
     it is nearly full - normal for a file player whose demuxer prebuffers, fatal here (a ~14 s hole 2 s in).
   The earlier "audio is ~6-7 s at every video rate" was the sum of these, not a sync timeout.

### What mcsync does
- **Audio firmware, two RAM words** (checked against the expected originals and the "1.4.34" string, re-checked
  every second so a firmware reload is re-patched): `0x81b26030: 14400011 -> 00000000` (never take the
  mute-at-beginning branch), `0x81b776f0: 1040ffc6 -> 1000ffc6` (never flush the input ring).
- **Finds the REFCLOCK** of a playback by scanning the app's shared pool (0x0f400000-0x10000000, structs are
  0x20-aligned; cheap scan every 0.7 s while nothing plays), watches up to 8 candidates every ~4-10 ms.
- **Anchors at start**: as soon as the first picture (or first audio block) is presented it writes
  `RCD = aeiRCD = PTS - now`, `refclock[65] = 0` (video slave), `refclock[116] = 0xAE`, `refclock[0x71] |= 1`, and
  keeps those asserted (the app rewrites mastership on resume). "now" = the **PCR 90 kHz counter**
  (MIS 0xb801b590 because 0xb801b570 = 1; equal for SCPU/ACPU/VCPU: b578/b584/b590) - this, not the free-running
  0xb801b558, is what both firmwares use; it is ~65 s behind the free-running one, which explains the old "67 s"
  puzzle.
- **Discontinuities** (seek, trick play): a presented PTS more than 0.5 s ahead / 0.3 s behind the clock re-anchors.
- **Pause / starvation / end of stream**: nothing presented for 150 ms -> the clock is *held* at the point where
  the next picture is due (rewriting RCD every tick), and released the moment something is presented again.

### Player keys found on the way (remote codes, `tools-keys.sh play|pause|ff|fr|next|prev|stop`)
`ESC[RC01b0` PLAY, `b1` PAUSE, `b3` FF, `b4` FR, `b5` NEXT, `b6` PREV, `b7` STOP (table in `thread_usbkbd`, the
0x43f608 function). In the mode the app runs in, plain letter keys and space are NOT mapped (only Enter, Esc, the
arrows and the `ESC[RM..`/`ESC[RC..` codes). PAUSE twice is not "resume" (it leaves the pipeline half paused);
resume with PLAY. Backing out with Esc after the end of a clip returns to the file list; the app then plays on
into the next file by itself after an AVI ended (seen once).

### Still not working / not done
- **MP3 audio** (MP3 in MKV or AVI): video plays in sync, **no sound** - the decoder reports the stream
  (`mpg info ... layer 3`) but the audio-out never starts. Same without mcsync, so it is not caused by this work.
  AC3 is still refused by the audio firmware.
- Seeking / FF / FR with mcsync: not tested yet. 1080p and 24/25 fps: see the next section when tested.
- The test tools used: `dump/fw/cycle.ps1` (boot, play, capture audio + serial + frames, timeline of keys),
  `rcscan` additions (`reg`, `regw`, `mon`, `avsync`), decompiles under `dump/fw/`.

### 2026-12-14 — HAZARD: a large copy to the USB stick wedges the device
While adding bigger test clips (`git:5c07264:src/_archive/mc/mkmedia2.sh`, 169 MB into sda1:/media/Sync) the device locked up solid:
one `tar xf` over ssh filled the page cache with dirty pages, USB writeback then failed its own allocations
(`page allocation failure. order:0, mode:0x20`) and every process sat in the vendor kernel's
`#@# writeback in progress, <proc> try again N...` retry loop (`mm/vmscan.c`, try_to_free_pages). Network gone, no
shell on the serial port, no SysRq in this kernel (`CONFIG_MAGIC_SYSRQ` off), hardware watchdog not armed -> only a
power cycle recovers it. The earlier ~45 MB media copies were small enough to get away with it.
**Rule:** never stream more than a few MB at a time to the stick. `mkmedia2.sh` now sends one file at a time in
4 MB pieces with `sync` after each and `vm.dirty_ratio`/`dirty_background_ratio` set to 2/1 for the duration.
After that lock-up sda1 (FAT32, also holds the recovery files) was left with a half-written `/media/Sync`:
check the filesystem from a PC (`chkdsk`) and delete/re-create that folder.

### 2026-12-14 — where testing stopped (device wedged by the copy above, waiting for a power cycle)
Verified on the device before that: 1x video + full audio + sync (AAC and PCM in MKV), replay in one session,
pause -> play, MPEG-4 AVI video at 1x, back to the file list with Esc. **Not yet tested with mcsync:** FF / FR /
seek, the new clips (1080p24, 720p25, 1080p30, MP4 - they also carry a white flash + 1 kHz beep every second for a
lip-sync check by eye), a clip longer than 20 s, launch without RootApp. To resume: power cycle, `chkdsk` the
stick's FAT partition from a PC (or just delete `/media/Sync`), re-run `git:5c07264:src/_archive/mc/mkmedia2.sh` (now safe), then
`dump\fw\cycle.ps1 -Tag x -Env "MC_ROOTAPP=1 MC_SYNCV=1"` (results in `dump\fw\x-*`; `sum2.py x-rc.log` prints
the sync log, `aseg.py x-audio.wav` the audio continuity).

### 2026-12-14 (evening) — CORRECTION: the wedge is about writing to the FAT partition, small pieces do NOT prevent it
After the power cycle the rewritten `mkmedia2.sh` (4 MB pieces, `sync` after each, dirty ratios 2/1) wedged the
device again, at about 124 MB written to sda1 (s1+s2+s3 complete, s4 at its second piece; the `sync` never
returned, same `#@# writeback in progress` loop; ping still answered, ssh did not). So the amount of dirty data
is not the trigger. Large writes to the ext2 partition (sda2, e.g. the app-tree push) have always worked, and
~45 MB to FAT worked, so the working assumption is: **cumulative writes of ~100 MB+ to vfat on this kernel stall
USB writeback**. Do NOT run `mkmedia2.sh` as it is. Plan: put big clips on ext2 (`/mnt/data/...`) and bind-mount
that directory into the app's view of the stick, and watch /proc/meminfo while doing it.

## 2026-12-14 (night) — remaining playback tests done; fast-forward fixed (third audio-firmware word, clock follows audio)
After the second power cycle no more FAT writes were made; three of the new clips were already complete on the stick
(`/media/Sync`: s1 1080p24 120 s, s2 720p25 60 s, s3 720p30 MP4; s4 is a truncated 4 MB stub). Navigation helper:
`dump/fw/boot_sync.sh` (after `mc.ps1 -Reboot`: browser, plug, walk to media/Sync).
- **1080p 23.976 fps, 6 Mbps, 120 s**: all 119.9 s of audio, `v-clk` -3900..-5900, `a-clk` about -5800 from start to
  end (no drift); timecode 1:46.4 at 111 s after Enter. **720p 25 fps, 60 s**: 60.0 s of audio, same sync. So the
  slave path handles 24 and 25 fps on the 60 Hz output and 1080p decode keeps up. Memory stayed fine while reading
  the 74 MB file (about 40 MB free with the app running).
- **MP4 is still refused** (container, unrelated to sync): the app loads it, gives up and plays the next file.
- **Fast-forward used to kill the audio CPU**: at any speed other than 1x the post-processor hits
  `[AUDIO FATAL] [PP] ASSERT!!! pass-through speed=0x180` and executes a `break` (0x81b574f4) -> "Audio ROS
  Unexpected interrupt", audio dead, app starved (RootApp "WatchDog" lines). The code after the `break` is the normal
  continuation, so mcsync now also patches **0x81b574f4: 0000000d -> 00000000**. With that the audio-out
  speed-scales (1.5x measured) but no longer syncs to the clock, so mcsync measures the audio rate over 0.5 s windows
  and, when it is clearly not 1x, makes the clock follow the audio (log: `trick play: audio runs at 151% - clock
  follows the audio`), then lets it run free again at 1x. Result on s2: FF = audio and video together at 1.5x
  (`v-clk` -6000..-11000), back to normal sync after PLAY with about a second of broken-up audio at the transition.
  A second FF press returned to 1x in that test; higher speeds were not seen.
- **Rewind**: no crash any more (the assert message is printed, playback goes on). The picture stepped back one GOP
  (11.9 s -> 9.6 s) and then sat there until PLAY, which resumed in sync from where FR had been pressed. So FR is
  harmless but not a working rewind; whether the clock hold in mcsync or the app is what stops further steps was not
  investigated.
- Loading the 1080p clip takes several seconds during which keys are queued; pressing transport keys before the
  picture is up confuses the player (first FF/FR attempt).
- Not tested: seek-to-time / chapter keys, launch without RootApp, speeds above 1.5x, long (>2 min) files.

## 2026-12-15 — what this box can decode (from the firmware itself), and where MP3 stands
**Audio** (live audio firmware AO 1.4.34; "New Format" handler `FUN_81b768f8` + the BONDING table it prints when a
music file is opened). Only three decoder families are wired up; everything else ends in
`[DEC]New Format!! Receive Unsupported Type`:
| type id | format | decoder | status on our OS |
|---|---|---|---|
| 1 | MPEG audio (MP1/MP2/MP3) | internal id 4 | **works** (MP3 tested; MP2 untested — see "2026-12-15 — MP3 FIXED" below) |
| 3, 0x18, 0x19 | LPCM, A-law, u-law | 0x21 | works |
| 6, 0x10, 0xd, 0xf | AAC (ADTS/LATM, raw, MP4 LC, MP4 HE) | 7 | works (LC tested) |
| 2 AC3, 4 DTS, 0xa DD+, 0xb DTS-HD | - | none | bonding says pass-through only (bitstream to an AVR; `raw config: HDMI(0)` = off here), no decode |
| 5 WMA, 9 MLP/TrueHD, 0xc WMA Pro, 0x23 WMA lossless, RealAudio 0x11/0x12/0x14/0x15 | - | none | disabled by bonding |
Vorbis, FLAC, ALAC, ADPCM etc. appear only in a name table; there is no case for them.
**Video** (VCPU firmware, by decoder modules present; only the first three are tested by us): MPEG-1/2, H.264,
MPEG-4 ASP (DivX/Xvid), and untested VC-1, RealVideo, AVS, VP6, VP8, MJPEG; stills JPEG/PNG/BMP/GIF/TIFF.
**Containers** are the application's job: MKV and AVI work, MP4 is refused, .ts asserts.

**MP3 is not a dead end on paper, but it is not fixed.** Findings (2026-12-15):
- The MPEG decoder (`mpg_decode_frame` 0x81b08a40) parses the stream (`mpg info ns 0x480 br 0x80 layer 3`) and
  then runs through the whole 20 s in about 2 s (refclock audioRPTS reaches the end almost at once) - so its
  output is not back-pressured: whatever takes its PCM throws it away.
- The seven PCM rings between post-processor and audio-out (64 KB each, headers in the app pool; new tool
  `rcscan rings`) advance with AAC and **never move with MP3**; the audio-out never starts (`aSys` stays -1, no
  "change point" lines). Same for MP3 in MKV, MP3 in AVI and a bare .mp3 in the music player (which then sits at
  0:00), with or without mcsync and its firmware patches.
- So the loss is in the decoder -> post-processor ("ppout", pass-through build) hand-over for decoder id 4. Not
  found yet. Licence/bonding is not the reason (MPEG is not in the restricted list). Next things to try: an MP2
  file (is it layer 3 or the whole MPEG path), and comparing the format messages the MPEG decoder sends (cmd 0 /
  9 / 0x1d / 0x20) with what the AAC decoder sends.

## 2026-12-15 — MP3 FIXED (it was switched off on purpose in the audio firmware)
**CORRECTION to the section above** ("decoder runs, no sound ... loss in the decoder -> post-processor hand-over"):
the audio never left the decoder. `mpg_decode_frame` (0x81b08a40) treats layer 3 specially in two places:
- **0x81b08ae4** `beq v1,3 -> 0x81b08c90`: at the top of every loop pass, if the stream is layer 3, flush the
  input ring (`FUN_81b18bf0`) and return "no data" - the stream is consumed without being decoded (that is why the
  decoder "raced" through a 20 s file in 2 s). Only the very first frame is decoded, to learn the layer.
- **0x81b08b38** `beq v0,3 -> 0x81b08b4c`: after a frame has been decoded, layer 3 skips the block that commits the
  PCM and sends the frame info downstream.
Layers 1/2 take the normal path, so this is a deliberate MP3 lock-out, not a missing decoder: with both branches
NOP'ed the layer-3 decoder works. **mcsync now patches both words** (`1062006a -> 0`, `10430004 -> 0`).
One more thing was needed: the decoder announces its output format downstream only when it differs from the copy it
caches (object +0x60: channels, 32, rate), the player decodes a few frames and THEN flushes before starting, the
flush wipes the announcement and the MPEG decoder (unlike the AAC one) never repeats it -> post-processor and
audio-out never start and the decoder blocks on its full output ring. mcsync therefore finds the decoder object in
the audio heap (phys 0x0d000000.., first 256 KB; checked via the frame duration at +0x224) while a playback has
audio pending, and keeps clearing the cached channel count until the audio-out reports a position
(log: `MPEG audio decoder @0x0d003750 ... forcing format re-announce`, `output started after 1 re-announces`).
**Results (HDMI capture):** c_h264_mp3.mkv 19.3 s+ of clean tone (capture ended first), `a-clk` -2970, `v-clk`
-2700..-4700; e_mpeg4_mp3.avi 19.9 s; bare `Music/test_tone.mp3` (44.1 kHz mono) in the music player 20.0 s with the
progress bar running. AAC re-checked afterwards. So the audio table above now reads: MPEG audio **works** (MP3
tested; MP2 untested).
Also seen in passing: `f_h264_aac_60fps.mkv` (the clip noted as "hangs the loader") played normally with audio in
this session - CORRECTION, that warning no longer holds with the current setup.
How it was found (for next time): setting the firmware's print-gate pointer to NULL (`rcscan setw 0x01be3ed0 0`,
restore = reboot) makes the audio firmware much more talkative; `rcscan rings` shows which ring buffers move;
`rcscan mon` on the decoder object showed the frame counter stopping at 1, then at 13.
mcsync's audio-firmware patch list is now five words: 0x81b26030, 0x81b776f0, 0x81b574f4, 0x81b08ae4, 0x81b08b38.

## 2026-12-15 — containers: MP4 cannot work (no demuxer in this build of the app)
The player's input plugins, from the source-file names left in the `DvdPlayer` binary: `InputAVI`, `InputMKV`,
`InputMPEG` (program streams: .mpg/.vob), `InputDTV` (transport streams), `InputFLV`, `InputRM`, `InputVCD`,
`InputBD`, `InputPlaylist`, `InputRTP`/`InputSocket`, and for audio `InputAudioES` (raw MP3/AAC...), `InputWAVE`,
`InputAIFF`, `InputAPE`, `InputLPCM`; plus `InputVideoES`. **There is no MP4/MOV plugin.** For an .mp4 the app
falls back to asking the audio firmware's format parser to identify the first 32 KB as a raw audio stream
(`[FmtParser] type = 0(unknown)`, four tries), gives up and moves on to the next file. So MP4 is not "refused", it
is simply not implemented here; nothing short of writing a demuxer changes that. Workaround: remux on a PC
(`ffmpeg -i in.mp4 -c copy out.mkv`, lossless). RealMedia has a plugin but its audio codecs are disabled by the
bonding table; .ts still hits the `CMPEG2InputPin::PrivateInfo` assertion (not looked at yet).

## 2026-12-15 (later) — .mpg and .ts FIXED (app patches P16-P18); long/VBR MP3, MP2, FLV verified
New clips live on the stick's **ext2** partition (`/mnt/data/media2`, made and copied by `src/mc/mkmedia3.sh` - one
file at a time with a free-memory check) and are shown to the app by bind-mounting that directory over
`<stick>/media/Sync` after the stick is plugged (`src/mc/tools-bind2.sh`; `dump/fw/boot_m2.sh` does browser + plug +
bind + walk). No FAT writes involved. (Note: MemFree drops by about the size of every file written; a reboot before
launching the app keeps things comfortable.)

| clip | result (HDMI capture) |
|---|---|
| t1 5 min 720p30 H.264 + **VBR MP3** (MKV) | 299.9 s of audio, `a-clk` +319 / `v-clk` -2471 at the end: no drift |
| t2 H.264 + **MP2** (MKV) | 29.9 s, in sync |
| t3 **MPEG-2 + MP2 program stream (.mpg)** | 29.6 s, in sync - after P16 + P17 |
| t4 **H.264 + AAC transport stream (.ts)** | 29.1 s, in sync - after P17 + P18 |
| t5 H.264 + AAC 44.1 kHz (**FLV**) | 30.0 s, in sync |
| t6 H.264 + MP3 44.1 kHz (MKV) | 30.0 s, in sync |

Why .mpg / .ts used to kill the app, and the patches (`src/mc/patch_dvdplayer.py`, default on, `MC_NOP16/17/18=1` skip):
- **P16** `0xb0fac0` bne -> nop: `mpeg_plugin_propertySetGet` (InputMPEG.c:1765) asserted
  `outDataSize == sizeof(NAVAUDIOSTATUS)` (0x288); the video player asks with another size. NULL check kept.
- **P17** `0x9e6420` beq -> b: `CMPEG2InputPin::PrivateInfo` case 0x22 (SET_ERROR_LEVEL) asserted
  `length == (sizeof(long)*2)` (CMPEG2InputPin.cpp:218) - the assertion earlier notes blamed for ".ts asserts"; the
  PS and TS demuxers both send a different length. Only the first two longs are used.
- **P18** `0xbe47c0` -> `b 0xbe4d60` (+ nop): `CDemuxMPEGTransport::Parse` passed every 188-byte-packet buffer to a
  helper object at this+0x475c that this build never creates (NULL dereference at 0xbe47c8). Found with the new
  `src/mc/segvwatch.c` (ptrace: attaches to every DvdPlayer thread, follows clones, prints epc/ra/args + stack on
  SIGSEGV/SIGABRT). Note RootApp silently restarts DvdPlayer after a crash (green screen, `DvdPlayer -s`).
Behaviour to know: at the end of a clip the player moves on to the next file in the folder by itself.
**Container/codec status now:** MKV, AVI, FLV, MPEG-PS, MPEG-TS; H.264 (to 1080p), MPEG-2, MPEG-4 ASP; AAC, MP3,
MP2, LPCM. Not possible: MP4/MOV (no demuxer), AC3/DTS decode (firmware has none). Untested: M2TS (192-byte
packets), VC-1, WMV/ASF, RealMedia, seek-to-time, speeds above 1.5x; rewind still only steps one GOP.

## 2026-12-15 — Media center FROM NAND (no USB stick), kernel #108

**Goal:** run the media center with the stick slot free. **Done:** the app launches from NAND; the
tree no longer needs the stick. **Open:** the home menu does not paint yet (green screen).

**How it runs from NAND**
- The media-center tree (`/mnt/data/{mc,tools,mcrun}`, ~72 MB) is packed into an **ext2 image** (~84 MB)
  and flashed to **NAND block 256** (byte 0x02000000), inside the free gap (clear of kernel 129-180,
  AV fw, and sbstore at 1280+ — **CORRECTION 2026-12-22:** under partition table v5 there is no sbstore blob (sbstore is now a sync-only stub) and /opt is a YAFFS2 filesystem on blocks 448–1823). Build from the live stick tree on-device: `dump/fw/mc_rebuild_ondev.sh`
  (mke2fs + loop-copy; sha-verifies each binary == stick), flash+verify `dump/fw/mc_flash_new.sh`.
- `src/mc/mcstart.sh` with **`MC_NAND=1`**: `nand_mount()` creates `/dev/nand0` (b 31 0) + `/dev/loop0`,
  `losetup -o 33554432 -r /dev/loop0 /dev/nand0`, `mount -t ext2 -o ro /dev/loop0 /mnt/mcro`, then builds
  a writable overlay at `/mnt/mcn`: ro bind-mounts of each top dir, tmpfs for `dev`/`var`, and a **tmpfs
  copy of `/usr/local`** (so the app can write its own tree — read-only tree is the suspected UI blocker).
  Launch: `MC_NAND=1 MC_ROOTAPP=1 /opt/mc/mcstart.sh start`. `/opt/mc/mcstart.sh` is persisted.
- **RAM:** the ext2 is loop-mounted and demand-paged — page cache is reclaimable, so running the app
  costs ~0 pinned RAM (idle 88 MB used → running 89 MB, ~160 MB free). Not an 84 MB RAM copy.

**Required the kernel #108 NAND read fix** (`KERNEL_108_NAND_READ_FIX.md`). On ≤#106, loop-mounting
from NAND reads back **corrupt** file data (binaries DIFFER + SIGBUS) because the vendor NAND mtdblock
returns garbage for non-page-aligned reads. #108 fixes the read path; after it, loop reads from NAND are
clean (binaries read SAME + execute). Verified by HDMI + `free`: app up with 23 threads, firmware loaded.

**RESOLVED 2026-12-15 — the home menu WORKS from NAND (HDMI-verified).** A clean fresh-boot launch (read-only
tree, app fully initialized to ~32 threads) renders the full home menu — captured the Apps row (Apps / File
Browser / AirFun / WiFi DISPLAY / Setup), and a RIGHT-arrow moved the selection Apps→AirFun, so it is
interactive. The earlier "green screen" was a **test artifact**: frames grabbed before the app finished
initializing, and launches during the degraded device states caused by the sbstore detour. **Crash hypothesis
ruled out** with `src/mc/segvwatch.c` (built static mipsel via `build_segvwatch.sh`; attached to the NAND
launch): no SIGSEGV/SIGABRT/SIGBUS, and the thread count climbed to 32 and held steady (not a crash-restart
cycle). The read-only-tree overlay is correct; the writable-`/usr/local` experiment was a dead end (reverted).
**So the media center runs fully from NAND, no USB stick, UI and all.** The investigation notes below are kept
as record.

**AirFun menu item = DLNA renderer — ABANDONED (2026-12-15).** Opening AirFun (home → RIGHT×2 → Enter) starts the
DLNA DMR (`{DLNA_DMR} DvdPlayer -s power`, SSDP on 0.0.0.0:1900, HTTP on a high port) and renders the "Ready for
Connection / Realtek Smart Display 531" screen, but the address shows the placeholder `http://xxx.xxx.xxx.xxx/remote`:
sh.log floods with `DENIED ifconfig br0 | grep "inet addr"` — the mcrun sandbox blocks `ifconfig`, AND our OS has no
`br0` bridge (stock bridges wifi+eth to br0; we use `wlan0` directly, IP UNIT_IP). A fix was built + VALIDATED
(mcsh special-case: allow ONLY the read-only `ifconfig <iface>|grep inet addr` query and rewrite the iface to `wlan0`,
other ifconfig stays denied — confirmed it reads UNIT_IP and still blocks `ifconfig wlan0 down`). But the **owner
says AirFun's service is defunct upstream (dead ~a decade), so this was dropped** — the experimental mcstart/mcsh
changes were reverted. The mcsh "read the box IP over wlan0" technique is kept here for reuse (AirPlay may need it).
NOTE for future chroot iteration: file bind-mounts over the ro NAND ext2 fail EINVAL on 2.6.12; to drop in an updated
binary, tmpfs-copy that whole dir in nand_mount (as dev/var/etc do) instead of binding the single file.

**NEXT GOAL (owner, 2026-12-15): the "WiFi Display" menu option (Miracast and/or AirPlay)** — the device's core
original function (it is a Miracast wireless-display *receiver*). Known: the stock build auto-enters `WfdDisplayAP`
(mirroring) and waits for the helper `IMS_Modules/Wfdisplay/wfd_dfb` (not staged; **it takes over the wifi, so don't
run it blindly — it could drop our SSH/dashboard; keep the serial console as a fallback**). Miracast uses WiFi Direct
(P2P): the receiver becomes a P2P group owner the phone connects to directly — which conflicts with our wlan0-as-LAN-
client setup, but there is a second radio **wlan1** (no IP) that might host P2P/AP while wlan0 stays our management
link. **RECON 2026-12-16 (read-only, stock rootfs /root/liverootfs):**
- **AirPlay = NON-VIABLE for modern Apple devices.** `airPlayEnable=1` in `sbemib_factory` and `FEATURE_AIRPLAY`
  in the IpodCGI web UI, and DvdPlayer has `NAV: Airplay control` — BUT it's an **old AirPlay-1 / RTSP** path
  (DvdPlayer's airplay strings sit amid a huge RTSP block; `DTLSSupport=0`), and there is **NO mDNS/Bonjour
  responder and no `_airplay._tcp`/`_raop._tcp` advertisement anywhere in the firmware** (grep -a over all
  binaries/libs = nothing; the only mdns/5353 hits are false positives: strace, fonts, a wifi .ko). Modern iOS
  discovers AirPlay via Bonjour and needs AirPlay-2 pairing/encryption, which this device cannot do. So an iPhone
  can't even see it — same "dead a decade ago" fate as AirFun. (IpodCGI = the web config UI, not an AirPlay server.)
- **Miracast (`wfd_dfb`) IS fully implemented** (P2P/RTSP, `hostapd -iwlan1`). But `wlan0` (10:9F:…) and `wlan1`
  (12:9F:…) differ only in the locally-administered bit = **two vifs on ONE physical radio**, so P2P on wlan1 shares
  the radio with our wlan0 STA and disrupts management (matches the owner's note about the external dongle).
- **Miracast-over-infrastructure ("infracast") is the one promising path:** `macinfracastEnable=1`, `infracastIPEnable=1`,
  and `scripts/sta_connect/{staconnect,runstaconnect}.sh` run `radius_wpa_supplicant`/`udhcpc` to join an existing AP
  as a **station** — i.e. Miracast over the normal LAN, no P2P takeover. This is a **Windows/Android** cast source
  (Miracast), not iOS. Menu `Switch.rss`: WiFi-Display item → mode `WFDAP` (`WfdDisplayAP`) or `WIDI` (`WidiAP`,
  Intel WiDi); the default/other is `IMSAP` (= the AirFun/DLNA path).
- **Bottom line:** native casting from a modern iPhone to this box is a dead end (no working AirPlay). The realistic
  option is Miracast-infracast from a Windows PC or Android phone over our LAN; even that needs a live test with the
  serial console attached (wfd_dfb may still poke the radio). Building a modern AirPlay-2 receiver on 2.6.12/uClibc
  (uxplay/RPiPlay-class) is almost certainly infeasible on this platform.

~~OPEN — home menu does not paint (green screen).~~ App launches (all threads: RPC_A/V, HDMI_MONITOR,
fusion_loop, USBKBD_MONITOR) but the screen stays the dark-green DirectFB background; HOME presses
(`vtkey /mnt/mcn/dev/vc/0 send 1b 5b 52 4d 30 31 34 33`) didn't paint it. No EROFS in dmesg; the sh.log
`DENIED` lines (dd of `/dev/mtdblock/disc` for video_rpc params) also happen on the stick, so not the
cause. **Leads for next session:** ~~(1) writable `/usr/local` overlay~~ **TRIED 2026-12-15, DEAD END** —
tmpfs copy of all of `/usr/local` fills the tmpfs (`/usr/local` > 48 MB; the 22 MB DvdPlayer binary doesn't
need to be writable anyway), the ~25 MB copy from NAND is slow, and the launch aborted on a transient
"already running" check before it even rendered. Reverted mcstart to the read-only tree (the version that
reliably gets 23 threads). So read-only tree is NOT the proven cause of the green screen. **(2) PRIMARY LEAD —
Green screen = RootApp silently restarting DvdPlayer after a crash** (see the P16-18 section above:
`DvdPlayer -s`). The app may be **crashing on the NAND path**, not just failing to render — build+push
`src/mc/segvwatch.c` and attach it to the NAND launch to catch the SIGSEGV/SIGABRT + epc. Candidate triggers
to check: a path the overlay doesn't provide (e.g. the `DENIED` reads of `/dev/mtdblock/disc` for video_rpc
params — present on the stick too, but maybe tolerated differently), or a difference in the chroot env vs the
stick path. Note the stick path (`M=/mnt/data/mc`, writable ext2, no overlay) renders fine, so compare the two.

**CORRECTION 2026-12-19:** squashfs IS usable — the EINVAL was the vendor driver AES-decrypting every
block with gKIMG; a squashfs 3.0 image encrypted with that key (ECB) mounts and reads correctly, and
the MC tree comes to 19.4 MB. Not migrated yet (plan in `HOME_TODO.md`). Old text:
**squashfs (20 MB) is NOT usable** here: it won't mount over loop on this kernel (EINVAL, independent of
the read fix), and cramfs can't hold the 22 MB DvdPlayer (16 MB/file limit). So ext2 (~84 MB NAND) it is.
