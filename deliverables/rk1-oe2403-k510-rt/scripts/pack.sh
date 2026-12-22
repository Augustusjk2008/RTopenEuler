#!/usr/bin/env bash
# Only regular files in a new output directory. Never write a block device.
if [[ ${1:-} == --v5 || ${1:-} == --v5.1 ]]; then
    source "$(dirname "$0")/v5/env.sh"
    profile=${1#--}
    layout=rk1-base-v5
    boot_flags="ro cgroup.memory=nokmem net.ifnames=0"
    lockfile=$work/build.lock
else
    source "$(dirname "$0")/common.sh"
    profile=v3
    layout=rk1-base-v3-ssh
    boot_flags=rw
    lockfile=$build/rk1.lock
fi
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
exec 9>"$lockfile"
flock -n 9 || fail "Build is busy"
kernel=$target/linux-openeuler-rt/5.10-r0/build
tools=$native
mkboot=$build/tmp/work-shared/rk3588-fc/kernel-source/scripts/mkbootimg
wic=$src/yocto-poky/scripts/wic
for f in "$mkboot" "$wic" "$tools"/{afptool,rkImageMaker,boot_merger} \
         "$deploy"/{loader.bin,idblock.img,uboot.img,Image,boot.img,rk3588-rk2603-rk1-linux.dtb} \
         "$deploy"/openeuler-image-rk3588-fc.{ext4,tar.gz,manifest} "$kernel/resource.img"; do
    [[ -f $f && -s $f ]] || fail "Missing input from build.sh all: $f"
done
mkdir -p "$work/output"
dest=$(mktemp -d "$work/output/rk1-$profile.XXXXXXXX")
echo "Bundle $dest"
input=$dest/input
mkdir "$input"
cp -L "$deploy"/{Image,boot.img,rk3588-rk2603-rk1-linux.dtb} "$kernel/resource.img" "$input/"
for suffix in ext4 tar.gz manifest; do
    cp -L --reflink=auto "$deploy/openeuler-image-rk3588-fc.$suffix" "$input/rootfs.$suffix"
done
media=$dest/rockdev
images=$dest/images
meta=$dest/metadata
mkdir "$media" "$images" "$meta" "$dest/base"
tmp=$(mktemp -d "$(dirname "$dest")/rk1-wic.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
for f in idblock.img loader.bin uboot.img; do
    cp --reflink=never --sparse=never "$deploy/$f" "$media/$f"
    cmp "$deploy/$f" "$media/$f"
done
for f in Image rk3588-rk2603-rk1-linux.dtb resource.img; do ln "$input/$f" "$dest/base/$f"; done
ln "$input/boot.img" "$dest/base/original-boot.img"
# Expand only the staging copy. Do not mutate the original Yocto ext4.
test "$(stat -c %s "$input/rootfs.ext4")" -lt 536870912
e2fsck -fn "$input/rootfs.ext4"
cp --reflink=never --sparse=never "$input/rootfs.ext4" "$media/rootfs.img"
e2fsck -fy "$media/rootfs.img"
resize2fs "$media/rootfs.img" 512M
if [[ $profile == v5 || $profile == v5.1 ]]; then
    # The two profiles share a deploy directory. Check the actual image before packing.
    policy=/etc/systemd/system/user@0.service.d/90-rk1-delegate.conf
    if [[ $profile == v5.1 ]]; then
        debugfs -R "cat $policy" "$media/rootfs.img" |
            cmp - <(printf '[Service]\nDelegate=\nDelegate=pids memory\n') ||
            fail 'Expected the V5.1 CPU policy. Run scripts/v5/build.sh rootfs-v5.1'
    elif debugfs -R "stat $policy" "$media/rootfs.img" 2>/dev/null | grep -q '^Inode:'; then
        fail 'Found a V5.1 rootfs. Use --v5.1 or rebuild the V5 rootfs'
    fi
    # Even a privileged application must not write to the bare mountpoint.
    flags=$(debugfs -R 'stat /data' "$media/rootfs.img" | awk '/Flags:/ {print $NF}')
    [[ $flags =~ ^0x[[:xdigit:]]+$ ]] || fail 'Missing /data mountpoint'
    debugfs -w -R "set_inode_field /data flags $((flags | 16))" "$media/rootfs.img"
fi
e2fsck -fn "$media/rootfs.img"
dumpe2fs -h "$media/rootfs.img" > "$meta/ext4.txt"
awk '/^Block count:/ {n=$3} /^Block size:/ {s=$3} /^Free blocks:/ {f=$3}
     END {if (n*s != 536870912 || f*s < 134217728) exit 1}' "$meta/ext4.txt"
uuid=$(awk '$2=="/" {print $NF}' "$board/boot/$layout.wks")
[[ $uuid =~ ^[[:xdigit:]-]{36}$ ]]
args="console=ttyS2,1500000n8 root=PARTUUID=$uuid rootfstype=ext4 rootwait $boot_flags"
printf '%s\n' "$args" > "$meta/bootargs.txt"
python3 -B "$mkboot" --kernel "$input/Image" --second "$input/resource.img" \
    --cmdline "$args" -o "$media/boot.img"
cat > "$tmp/rk1.env" <<EOF
BBLAYERS=""
DEPLOY_DIR_IMAGE="$media"
IMAGE_ROOTFS="$media"
STAGING_DATADIR="$media"
HOSTTOOLS_DIR="/usr/bin"
TARGET_SYS="aarch64-openeuler-linux"
RECIPE_SYSROOT_NATIVE="/"
EOF
BUILDDIR="$tmp" python3 -B "$wic" create "$board/boot/$layout.wks" -e rk1 -v "$tmp" -n / \
    -o "$tmp" -w "$tmp/work" --no-fstab-update
mv "$tmp"/"$layout"*.direct "$images/rk1-base.wic"
sgdisk -v "$images/rk1-base.wic"
sgdisk -p "$images/rk1-base.wic"
cd "$media"
cp "$board/boot/package-file" .
cat > parameter <<EOF
FIRMWARE_VER: 1.0
TYPE: GPT
CMDLINE: mtdparts=rk29xxnand:0x00004000@0x00004000(uboot),0x00020000@0x00008000(boot),0x00100000@0x00028000(rootfs)
uuid: rootfs=$uuid
EOF
test "$(dd if=loader.bin bs=1 skip=21 count=4 status=none | rev)" = 3588
"$tools/afptool" -pack ./ ../images/update.raw.img
"$tools/rkImageMaker" -RK3588 loader.bin ../images/update.raw.img ../images/update.img -os_type:androidos
mv ../images/update.raw.img "$tmp/"
if [[ $profile == v5 || $profile == v5.1 ]]; then
    "$scripts/verify.sh" "$dest"
    python3 "$scripts/bundle.py" "$dest" "$kernel"
    (cd "$dest" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum >SHA256SUMS)
    echo "Verified ${profile^^} bundle $dest"
else
    "$here/verify.sh" "$dest"
fi
