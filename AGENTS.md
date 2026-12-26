# CLAUDE.md

Guidance for coding agents working in this repository. `AGENTS.md` must stay byte-identical to `CLAUDE.md`: edit both together.

## Project

RK1 is a Rockchip **RK3588J** board. This repository builds and documents a real-time Linux for it: openEuler 22.03 LTS SP3 user space with a Linux 5.10 PREEMPT_RT kernel (openEuler rt62, ported onto the openEuler Rockchip BSP kernel), plus flashing packages, Windows and Linux cross-development kits, the MB_DDF communication library and the RTBench real-time test suite.

Current release: **irtos-1.2** (image `20261222-0355`; notes in `deliverables/irtos-1.2/RELEASE-NOTES.md`). Pre-release **irtos-1.2.1-beta** (image `20261225-2000`; notes in `deliverables/irtos-1.2.1-beta/RELEASE-NOTES.md`) is assembled but not published; it goes out with `gh release create … --prerelease` and does not replace irtos-1.2 as the current release. The GitHub repository `Augustusjk2008/RTopenEuler` is private.

The user writes in English; all project documents are in Chinese and open with **文档目的 / 适用读者 / 主要内容**. No 所属部门 line. Release notes describe only the release itself: no comparisons with earlier versions, no limitations or unfinished lists.

## Layout

Tracked:
- `deliverables/rk1-oe2203sp3-rt62/<BUILD_ID>/` (`YYYYMMDD-HHMM`, NZ time): `kernel/` (patches, `rt.fragment`, `rebuild.sh`, config, DTB records), `rootfs/` (package locks, can-utils source), `sbc-rk1.patch`, `validation/`, README. Suffixed folders are add-ons for that build: `-win1` (RKDevTool package), `-win2` (alternate Windows package), `-rtbenchN`, `-mbddfN`, `-sdkN`, `-modkitN` (module-build kits, one per kernel; `kits.json` maps each to its `uname -v` and batches), `-topicN` (topic library package).
- `deliverables/irtos-1.0/`: frozen rebuild baseline (`build/rebuild-all.sh`, Chinese build manual). `deliverables/irtos-1.1/`, `irtos-1.2/`, `irtos-1.2.1-beta/` (pre-release): GitHub releases; only the release notes and `SHA256SUMS` are tracked, the other files are hard links to source package assets.
- `deliverables/rk1-oe2203-k510-windows-v2/`: Windows sysroot package (MB_DDF 1.2.0) and app template. `deliverables/rk1-oe2203-k510-windows-fulltpl2/`: full application template for it (DDS publish/subscribe, callbacks, MB_DDF tools, CPU affinity and priorities, real-time loops). They replace `rk1-oe2203-k510-windows/` and `-fulltpl1/` (MB_DDF 1.1.0), which stay as published. `-windows-v3/` and `-fulltpl3/` (MB_DDF 1.2.1) remain candidate packages. `20261225-2000-win2` is the beta package assembled from v2 and fulltpl2 with corrected sysroot metadata. irtos-1.2.1-beta uses win2 so its distributed MB_DDF remains 1.2.0.
- `tools/`: builders (`build_rk1_batch.sh` for a whole batch, `build_rk1_modkit.py`, `build_rk1_release.py` for a release folder, `build_rk1_beta_win2.py` for the beta Windows package, other `build_rk1_*.py`), validators (`validate_*.py`, `evb7_excel_matrix.py`), `rk1-rtbench/`, `mb_ddf/` (MB_DDF 1.2.1 candidate source, released as `20261225-2000-mbddf1`; 1.2.0 is `20261222-0355-mbddf1`; files under `MB_DDF/` are CRLF except `DDS/DDSConfig.*`; `README.md` and `packaging/README.md` are identical; `build-rk1.sh SDK OUT` requires OUT outside the tree), and the Windows package sources `rk1-app-template/`, `rk1-sysroot-pkg/` (stored without BOM; the builder adds it). `rk1-app-template-full/` is an overlay on `rk1-app-template/` that may replace only `README.md`, `.gitignore`, `config/user-libraries.cmake` and `src/main.cpp`; `build_rk1_full_template.py` combines them.
- `tools/mbddf-topic/`: source library 1.0.1 (one header, `include/mbddf_topic.h`) that implements the topic framework of `docs/mbddf-topic-framework.md` on MB_DDF (state topics sent whole or in part, event topics), with examples and tests. Released as `20261222-0355-topic2` (`-topic1` is 1.0.0; `package.py NEW_DIR`, reproducible; the zip also holds the document); it is not part of the sysroot package or the SDK. A changed library needs a new version (`package.py` names the places). The three code blocks of that document must stay word for word in the header and in `examples/device_state.h` (`tests/check_doc.py`); the document itself never mentions the library.
- `board-input/` (vendor EVB7 device trees, factory loader, interface workbooks), `docs/`, `rt-patches/`.

Local only (git-ignored):
- `openEuler-RK3588-kernel/`: BSP kernel, branch `openEuler-22.03-LTS-RK3588`, base `2d3fca5f358ac25dcb6a951d551e0d7625ae76f8`.
- `openeuler-sbc-sig/`: SBC build scripts at `521f1ae` plus `sbc-rk1.patch`; cross compiler in `scripts/build/`.
- `tmp/` (work trees `tmp/rk1-<BUILD_ID>/` and scratch), `inputs/`.

The working copy also holds unrelated files. Never add anything outside this layout to git.

## Building a batch

One command from the repository root: `JOBS=12 bash tools/build_rk1_batch.sh --from BASE_ID [--id ID] [--tuning "o2 jump-label"] [STEP...]` (`--help` describes every step). `ID` defaults to the current NZ time. The batch starts from BASE's kernel inputs, package locks, RPM pool and can-utils source; with no STEP a new batch runs all steps, a prepared one all steps after `prepare`.

- **Steps:** `prepare`, `locks` (re-solve `configs/rk1/*.rpmlist` on the frozen SP3 index of 20261128-0245, fetch new signed RPMs), `kernel`, `rootfs` (can-utils, verify, userspace, finalize), `image`, `readback`, `windows` (`-win1`), `qemu` (`qemu-userspace`, `qemu-rt-push`, `qemu-rt-settings`, `qemu-data-partition`, `qemu-debug-port`, `qemu-root-fsck`; one VM at a time, `QEMU_JOBS=N` runs N), `compare` (rootfs and boot files against BASE), `modkit` (`-modkit1` unless a kit for the kernel exists; `RK1_MODKIT_EXTRA="KSRC KOUT ..."` adds kernels), `finish` (`sbc-rk1.patch`, `kernel/SHA256SUMS`, `validation/build-summary.json`). Logs in `tmp/rk1-$ID/logs/`.
- **Kernel changes:** run `prepare` alone, edit `kernel/` in the new batch folder, give `rebuild.sh` a new `KBUILD_BUILD_TIMESTAMP` (the kernel step stops if the kernel changed but `uname -v` did not), then run without steps. A new kernel also needs a new RTBench bundle (the kernel step says so).
- **By hand:** line 2 and the change log of `docs/rk1-rkdevtool-windows.txt` before `windows` (the step checks), and the batch README.
- **Older batches** (initrd before `20261218-1147`, readback `--initrd` up to `20261208-2102`): follow `deliverables/irtos-1.0/build/rebuild-all.sh`.

## Releasing

A release `irtos-X.Y` is a GitHub release with the tag `irtos-X.Y`; its files are the folder `deliverables/irtos-X.Y/`.

1. Add it to `RELEASES` in `tools/build_rk1_release.py` and run `python3 tools/build_rk1_release.py irtos-X.Y` (about 5 minutes, 3 GB below `tmp/`, 2.5 GB of memory). It links the published files after checking each against the checksum list of its folder, copies the documents, packs the kernel source of the image batch (`linux-…-<BUILD_ID>-src.tar.xz`: base commit plus the batch's patches, records in `RK1/`), rebuilds the device tree from that archive and compares it with the batch, and writes `SHA256SUMS`.
2. Write `RELEASE-NOTES.md` in the folder (it is also the release body), add the folder's `.gitignore` block, change "Current release" above.
3. Only when asked: commit (`release(irtos-X.Y): …`), annotated tag, push both, then `gh release create irtos-X.Y -R Augustusjk2008/RTopenEuler --verify-tag --title "RK1 智能实时操作系统 X.Y（BUILD_ID）" --notes-file RELEASE-NOTES.md` with every other file of the folder as assets. Afterwards compare the digests GitHub reports with `SHA256SUMS`.

## Rules

- **Partition geometry is fixed.** Boot at `0xA000`, 44 MiB (`BOOT_BYTES` in `rk1_pack.py`); rootfs at `0x20000`, 509 MiB (`ROOT_BYTES`; finalize builds the image at that size and stops when the files no longer leave the free-space budget); `uboot` after rootfs; first-boot `/data` right after `uboot`. Any change makes a reflash format the user's `/data`. Never relax the geometry checks in `rk1_pack.py` and `build_rk1_rkdevtool.py`.
- **Published outputs are immutable.** `rk1_pack.py` refuses to overwrite; changes need a new build ID. Only never-delivered outputs may be deleted and rebuilt.
- **Kernel identity is pinned.**
  - `rebuild.sh` fixes the build timestamp, user and host, so `uname -v` is reproducible. RTBench matches its module by `uname -r` + `uname -v`.
  - `CONFIG_MODVERSIONS` is off and vermagic is identical across builds, so a module for the wrong build loads and corrupts memory. After a new kernel, rebuild the RTBench bundle for every supported kernel (`tools/rk1-rtbench/board/build.sh SDK KSRC KOUT [KSRC KOUT ...]`) and make its module-build kit (`modkit` step or `tools/build_rk1_modkit.py OUT KSRC KOUT`); external drivers are built with the kit whose `uname -v` matches the board.
  - Tuning (from `20261218-2036`): `rebuild.sh` adds `kernel/tuning/<name>.cfg` for names in `kernel/TUNING` (empty = untuned; `20261225-2000` ships `o2 jump-label`) or `RK1_TUNING="o2 jump-label"`, and asserts every line of `rt.fragment` and those files against `.config`. Tuning names appear in `uname -v` (`#1+o2+jump-label ...`) and the RTBench module name. A tuned kernel changes struct layouts, so it needs a full image build and its own RTBench module; never swap only `Image`. Jump labels also switch on LSE atomics (`ARM64_USE_LSE_ATOMICS` depends on `JUMP_LABEL`), so QEMU tests use `-cpu cortex-a76` (`CPU` in `configs/rk1/qemu-userspace.py`, RTBench `tests/qemu_vm.py`).
  - The 1327 kernel's output trees are gone; its module-build kit (kernel `20261206-0954`) is in `20261222-0355-modkit1`.
- **Real-time features (from `20261218-1635`).** Timer softirqs run in per-CPU `ktimers` threads (SCHED_FIFO 1, patch 0010; `rebuild.sh` asserts it; RTBench ≥1.4.0 raises `ktimers`, not `ksoftirqd`). `rk1-cpuidle.service` applies `/etc/rk1/cpuidle.conf` (default: A76 cores never enter cpu-sleep); test it with `configs/rk1/cpuidle-test.py`, since QEMU stalls once idle states are used. From `20261225-2000`: `skew_tick=1` and `rodata=on` (patch 0012), and `/etc/sysctl.d/90-rk1-rt.conf` (`configs/rk1/rt-sysctl.conf`) sets `kernel.sched_rt_runtime_us = -1`: no RT throttling, no once-a-second bandwidth timer, and a real-time loop that never sleeps keeps its CPU; `qemu-rt-settings.py` checks all three.
- **Command line and root mount.**
  - The command line is the DTB's `/chosen/bootargs` (patch 0009); `rk1_pack.py` copies it into `extlinux.conf` and the factory U-Boot also merges it, so always change both.
  - No initrd: the kernel mounts root `ro`, `systemd-fsck-root` checks it, `systemd-remount-fs` makes it read-write. Keep `ro`, `cpufreq.default_governor=performance`, the fstab root entry with pass 1, `cgroup.memory=nokmem` (patch 0011; avoids an RT memcg lock-order deadlock, reproducer in `tmp/rk1-20261218-1928/memcg-check/`), and from `20261225-2000` `skew_tick=1` and `rodata=on`. `rk1_pack.py` asserts them and that `90-rk1-rt.conf` sets only `kernel.sched_rt_runtime_us = -1`.
- **Hard links into the baseline.** Some batch files are hard links to `deliverables/irtos-1.0/` files. Never edit them in place: write a new file and rename it over the old one, then check `sha256sum -c` in `deliverables/irtos-1.0/`.
- **Settings the user fixed.** CPU at RK3588J normal mode (no overdrive unless asked); DDR fixed (patch 0008); kernel debug options off (asserted); no `isolcpus=` in the image (tested by editing `extlinux.conf` on the board); no `NO_HZ_FULL` or `RCU_NOCB_CPU`; from `20261225-2000` no RT bandwidth limit, built into the image, without a watchdog.
- **Never** suggest or run the Rockchip `phy_lb_scan`, `phy_lb` or `mac_lb` sysfs files: they panic the kernel.
- **MB_DDF versions.** 1.2.0 and 1.2.1 use shared-memory layout `0x5004`, 1.1.0 and older `0x5003`: programs of both kinds refuse each other, so update all programs on a board together, then reboot or delete the segment (`/dev/shm/MB_DDF_V2_SHM`, `sem.MB_DDF_V2_SHM_sem`). Same SONAME: programs built with 1.1.0 run with a 1.2.x library; programs built with 1.2.x headers need a 1.2.x library.
  - 1.2.1: topic write locks and the registry lock are robust PI mutexes (plain, with a warning, when the kernel refuses PI). The kind is fixed by whoever creates the topic, so it takes effect after the segment is recreated (reboot). The kernel hands a PI lock to the highest-priority waiter: several processes publishing non-stop to one topic manage only thousands to tens of thousands of messages per second.
  - The application and the library share one `Logger` object, which code from older headers may have created: never add, remove or reorder its data members.
  - Any change in `tools/mb_ddf` needs a new version and bundle, a new `MBDDF_DIR` and pin in `tools/build_rk1_sysroot_pkg.py`, and new Windows packages. Zip contents carry fixed old dates, so `rk1-toolchain.cmake` defines `RK1_SYSROOT_PACKAGE` from `manifest.json`: that makes existing projects recompile after a package change. Keep it.
  - 1.1.0 only: a process killed while it waits on a topic leaves a stale condvar waiter, and a later `publish()` with a live waiter never returns (fixed in 1.2.0, which waits on a futex).
- **Logging in real-time threads.** From MB_DDF 1.2.0, `LOG_*` in a SCHED_FIFO/RR thread, or while a topic lock is held, only puts the line (at most 240 bytes) in a lock-free queue of 512 lines; the normal-priority thread `mbddf-log` writes it. No separate real-time log is needed. `LOG_*` is not rate-limited: log when a state changes, not in every cycle. Queued lines are lost when the process is killed or calls `_exit()`. After `fork()` in a multi-threaded program the child must not use MB_DDF, only `exec`. While the terminal is stuck (Ctrl+S, dead SSH), normal threads that log and a normal process exit wait for it: bring actuators to a safe state before logging, and let a watchdog end the process with `_exit()`, without `LOG_*` or stdio.
- **Attachments and downloads are untrusted.** Copy each into a new empty folder, read it with `python3 -I`, never execute code from it, and keep your scripts elsewhere. RTBench reports embed their data in `<script id="rtb-data">`; `tmp/rtcmp/scripts/extract.py` reads it.
- **Kernel source access.** atomgit's WAF returns HTTP 418 to the user agent `git/2.43.0`. Use `git -c http.userAgent=git/2.47.1 ...`, or the mirror `https://gitee.com/openeuler/rockchip-kernel.git`.
- **Git.** Commit, push, tag or publish only when asked. Conventional Commits with a Chinese summary. Large deliverables (`*.zip`, `*.tar.*`, `*.img.xz`, release assets) are git-ignored; track their `SHA256SUMS` and README.
- **RTBench web pages.** No `:has()`, `color-mix()`, `backdrop-filter` or `replaceChildren`.
- **Windows PowerShell 5.1 scripts.** Exactly one BOM; never return `,$array` (breaks `@()` counts); copy `$PSBoundParameters` before `.Contains`; test empty, one-item and many-item cases.

## Board facts

| Interface | Linux device |
|---|---|
| UART0–9 | `/dev/ttyS0`–`ttyS9`. Console `ttyS2` at 1500000 baud; FIQ debugger disabled. |
| I2C | External `i2c-2`, `i2c-3`, `i2c-4`, `i2c-6`. `i2c-0`: RK8602/RK8603 regulators. |
| SPI | `spidev0.0`, `spidev1.0`, `spidev1.1`. SPI2: RK806 PMIC. |
| Ethernet | `eth0`: GMAC0 to RK2, 1 Gb/s. `eth1`: GMAC1 debug port `192.168.137.100`, the only address allowing root password login. `eth2`, `eth3`: CH397A USB, 100 Mb/s. GMACs are `rgmii-rxid`, `tx_delay = <0x43>`. NM profile `debug-eth1` matches `path=platform-fe1c0000.ethernet` (from `20261218-2036`); QEMU tests substitute the virtio path (`platform-a003a00.virtio_mmio`). |
| CAN | `can0`, `can1` (CAN-FD at `fea50000`, `fea60000`); not in the workbook. |
| GPIO | `/dev/gpiochip0`–`4` (`gpio0`–`gpio4`), v2 chardev with edge events. |
| eMMC | `/dev/mmcblk0`: p1 boot (FAT), p2 root, p3 `uboot`, p4 `/data`. |

## Testing

- **RTBench.** Analysis: `tmp/rk1-rtbench-venv/bin/python tools/rk1-rtbench/tests/test_analysis.py` (system python skips the paramiko job tests). End-to-end: `tools/rk1-rtbench/tests/e2e_qemu.py OUT [IMAGE - ROOTFS]` and `e2e_isolcpus.py OUT`, with `/usr/sbin` on PATH, ~8 min each; default image is 1327 with initrd. `e2e_qemu.py` pulls `eth0` and `eth1` for 2 s each and checks the report flags exactly those cases.
- **Windows packages.** Rebuild with `python3 tools/build_rk1_sysroot_pkg.py NEW_DIR` (reproducible). Test on Linux with pwsh (`tmp/winsdk-inputs/pwsh`), Arm GNU 11.3 and Ninja; test the Windows binaries under Wine (`tmp/sp-test/wine-tpl.sh`). Minimum CMake 3.13.
- **MB_DDF.** Host: CMake builds of `tools/mb_ddf` (plain, `-fsanitize=thread` under `setarch -R`, `-fsanitize=address,undefined`) run `mbddf_selftest`. Board image: `vmval.sh`. These scripts, the stress programs and the 1.1.0 comparison are in `20261222-0355-mbddf1/validation/src/`, laid out for `tmp/mbddf-1.2.0/`; those of 1.2.1 (`board.sh` for the board image, `nopi.c`, lock stress and throughput) in `20261225-2000-mbddf1/validation/src/`, laid out for `tmp/mbddf-1.2.1/`. New tests must fail on the old or a deliberately broken library. Start a program that the test will kill directly (`VAR=... ./prog &`), not through a shell function, or `$!` is a subshell and the program survives.
- **Full app template.** `python3 tools/build_rk1_full_template.py NEW_DIR` (reproducible). Build tests as for the Windows packages; functional tests run the project's `debug.ps1` against the board image in QEMU. Scripts and records are in the deliverable's `validation/`; latency numbers from QEMU mean nothing.
- **Topic library.** `tools/mbddf-topic/tests/run_tests.sh OUT [--asan]` (cmake in PATH, OUT outside the tree) builds MB_DDF from `tools/mb_ddf` and runs every check; `faults.sh OUT` must notice every fault of `faults.py` (keep that list in step with the header). Board: `build-rk1.sh SDK BUNDLE OUT`, then `run_on_board.sh` there. The test program starts no process and at most one extra thread; the scripts run programs one after the other. In the unpacked release zip the PC scripts need `MB_DDF_SOURCE`; the checks of the released package are in `20261222-0355-topic2/validation/src/`.
- **Module-build kits.** `tools/build_rk1_modkit.py` tests every kit it makes: unpacked read-only, `rk1_hello` and `rk1_rtbench` built with it equal the full-tree builds (and the RTBench bundle's module). Kits are reproducible: two trees of one kernel give identical tarballs. Needs `CROSS_COMPILE` with the kernel's GCC (SDK or kernel toolchain).
- **Device tree reproducibility.** `tmp/dtb-repro/build-dtb.sh KERNEL_GIT BATCH_KERNEL_DIR WORKDIR` (host gcc only).
- **Resource hygiene.** Agent sessions on this PC share one systemd service with a memory limit (about 11 GB); on 2026-12-23 `systemd-oomd` killed it. Build with a fixed small `-j` (never a bare `-j`), run test programs and VMs one after the other, and never write a test that starts copies of itself.
- **QEMU hygiene.** Afterwards check `pgrep -a qemu-system` for leftover VMs; don't use `pkill -f` (it can match your own shell). Strip ANSI escapes from serial output (`grep` colours matches). With `init=/bin/bash` the root is read-only; mount a tmpfs before writing.
