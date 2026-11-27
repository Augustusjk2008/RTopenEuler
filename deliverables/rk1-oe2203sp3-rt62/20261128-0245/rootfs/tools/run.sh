#!/bin/bash
set -Eeuo pipefail
: "${RK1_WORK:?Set RK1_WORK to the build-specific workspace (parent of rootfs/)}"
: "${RK1_DELIVERY:?Set RK1_DELIVERY to the build-specific delivery directory}"
phase=${RK1_PHASE:-userspace}
profile=$1
[[ $profile == light || $profile == full ]]
tools=$(cd "$(dirname "$0")" && pwd)
work=$(realpath -m "$RK1_WORK/rootfs")
delivery=$(realpath -m "$RK1_DELIVERY/rootfs")
mkdir -p "$work" "$delivery"
image=${RK1_BUILDER_IMAGE:-sha256:6d547165c1a6dab57fd84ce7e55ed161d91212d8b9ce743db263999051aab3f2}
binfmt=${RK1_BINFMT_IMAGE:-sha256:400a4873b838d1b89194d982c45e5fb3cda4593fbfd7e08a02e76b03b21166f0}
if [[ ! -x $work/qemu-aarch64 && $(uname -m) != aarch64 ]]; then
    container=$(docker create "$binfmt")
    trap 'docker rm "$container" >/dev/null' EXIT
    docker cp "$container:/usr/bin/qemu-aarch64" "$work/qemu-aarch64"
    docker rm "$container" >/dev/null
    trap - EXIT
fi
volumes=(-v "$work:/work" -v "$tools:/tool:ro" -v "$delivery:/delivery")
if [[ $phase == initrd ]]; then
    "$RK1_WORK/kernel-out/usr/gen_init_cpio" -t 0 "$tools/devices.cpio-list" > "$work/initrd-devices.cpio"
    checker=${RK1_ELF_CHECK:-$tools/../../../../tools/rk1_userspace.py}
    [[ -f $checker ]] || checker="$delivery/tools/rk1_userspace.py"
    [[ -f $checker ]]
    volumes+=(-v "$(realpath "$checker"):/validation/rk1_userspace.py:ro" -e PYTHONPATH=/validation)
fi
if [[ $phase == finalize || $phase == initrd ]]; then
    volumes+=(-v "$(realpath "$RK1_WORK/kernel-modules"):/modules:ro"
              -v "$(realpath "$RK1_WORK/kernel-out"):/kernel-out:ro"
              -v "$(realpath "$RK1_DELIVERY/kernel/KERNELRELEASE"):/KERNELRELEASE:ro")
fi
# Binfmt is registered in a fresh user namespace and disappears with this container.
docker run --rm --network none --privileged --hostname rk1-builder \
    "${volumes[@]}" --entrypoint /usr/bin/python3 "$image" \
    /tool/private-binfmt.py /bin/bash /tool/inside.sh "$phase" "$profile"
