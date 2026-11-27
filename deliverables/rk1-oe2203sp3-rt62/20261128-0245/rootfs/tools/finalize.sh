# Sourced by inside.sh, in the same isolated builder and target execution environment.
release=$(cat /KERNELRELEASE)
[[ $release =~ ^[A-Za-z0-9_.+-]+$ ]]
[[ $release == "$(cat /kernel-out/include/config/kernel.release)" ]]
[[ -s /kernel-out/arch/arm64/boot/Image ]]
staged=/modules/lib/modules/$release
[[ -f $staged/modules.dep && -s $staged/modules.builtin ]]
[[ -f /work/$profile.userspace.ready ]]
sha256sum /kernel-out/arch/arm64/boot/Image /kernel-out/.config /kernel-out/modules.order "$staged/modules.dep" > "$delivery/$profile.$phase.kernel-inputs.sha256"
(cd "$staged" && find . -type f -name '*.ko*' -print0 | sort -z | xargs -0r sha256sum) > "$delivery/$profile.$phase.module-inputs.sha256"

for feature in BLK_DEV_INITRD RD_GZIP EFI_PARTITION EXT4_FS MMC MMC_BLOCK MMC_SDHCI MMC_SDHCI_OF_DWCMSHC PINCTRL_ROCKCHIP SPI_ROCKCHIP MFD_RK806_SPI REGULATOR_RK806; do
    grep -qx "CONFIG_$feature=y" /kernel-out/.config
done
root=$(mktemp -d "/work/$phase-$profile.XXXXXX")
cp -a --reflink=auto "/work/$profile.stage/." "$root/"
modules="$root/usr/lib/modules/$release"
mkdir -p "$modules"
cp -a "$staged/." "$modules/"
chown -Rh 0:0 "$modules"
# Remove development links emitted by modules_install to the private output tree.
for link in build source; do
    [[ ! -L $modules/$link ]] || rm "$modules/$link"
done
install -d "$root/etc/rk1"
printf '%s\n' "$release" > "$root/etc/rk1/kernelrelease"
mapfile -d '' module_files < <(find "$modules" -type f \( -name '*.ko' -o -name '*.ko.xz' -o -name '*.ko.gz' -o -name '*.ko.zst' \) -print0)
if [[ -s /kernel-out/modules.order && ${#module_files[@]} == 0 ]]; then
    echo 'modules.order lists modules but installed tree contains none' >&2; exit 1
fi
for mod in "${module_files[@]}"; do
    vermagic=$(modinfo -F vermagic "$mod")
    [[ ${vermagic%% *} == "$release" ]]
done
depmod -b "$root" "$release"
mount_devs
if [[ $phase == finalize ]]; then
    metrics "$profile.final"
    unmount_devs
    out="/work/$profile.final.img"
    [[ $profile != light ]] || out=/work/rootfs.img
    make_image "$profile.final" "$out"
    du -sb "$modules" > "$delivery/$profile.final.module-bytes"
    printf '%s\n' "$release" > "$delivery/$profile.final.kernelrelease"
else
    [[ $profile == light ]]
    install_locked initrd
    # Storage path and ext4 are built in. Add only ext4 to the driver selection
    # to suppress unrelated generic drivers, with the explicit verified ABI tree.
    # The SP3 cloud preset requests virtio-gpu; override that preset for RK1.
    mkdir -p "$root/etc/dracut.conf.d"
    ln -sf /dev/null "$root/etc/dracut.conf.d/99-initramfs.conf"
    chroot "$root" env DRACUT_NO_MKNOD=1 DRACUT_ARCH=aarch64 dracut --force --gzip --no-early-microcode \
        --no-hostonly --no-hostonly-cmdline --no-hostonly-default-device \
        --modules 'bash systemd systemd-initrd systemd-udevd dracut-systemd udev-rules rootfs-block kernel-modules base fs-lib' \
        --drivers ext4 --kver "$release" --kmoddir "/usr/lib/modules/$release" \
        --include /etc/rk1/kernelrelease /etc/rk1/kernelrelease /tmp/rk1-initrd.img 2>&1 | tee /work/target-dracut.log
    if grep -Eiq '(FAILED:|dracut-install: Failed|Operation not permitted)' /work/target-dracut.log; then
        exit 1
    fi
    chroot "$root" lsinitrd /tmp/rk1-initrd.img > "$delivery/initrd.contents.txt"
    # gen_init_cpio emits only the five device nodes, without host permissions.
    # Linux accepts concatenated newc archives in a single gzip payload.
    cpio -itv < /work/initrd-devices.cpio > "$delivery/initrd.devices.txt"
    { cat /work/initrd-devices.cpio; gzip -dc "$root/tmp/rk1-initrd.img"; } | gzip -n -6 > /work/initrd.img.new
    chmod 0644 /work/initrd.img.new
    gzip -t /work/initrd.img.new
    unmount_devs
    python3 /tool/archive-check.py /work/initrd.img.new "$release" > "$delivery/initrd.arch.json"
    mv /work/initrd.img.new /work/initrd.img
    cp /work/initrd.img "$delivery/initrd.img"
    sha256sum /work/initrd.img > "$delivery/initrd.sha256"
fi
