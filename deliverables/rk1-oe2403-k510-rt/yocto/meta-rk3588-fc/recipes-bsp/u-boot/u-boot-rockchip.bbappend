# The openEuler recipe looks for FlashHead, while the RK3588 NEWIDB
# boot_merger writes FlashHead.bin. Its fallback records a zero-length SPL.
# Use the same header, DDR and SPL as the USB loader, only on RK2603 RK1.
do_compile:append:rk3588-fc() {
    cd ${B}
    for part in FlashHead.bin FlashData.bin FlashBoot.bin; do
        test -s "$part" || bbfatal "RK1 loader lacks $part"
    done
    test "$(head -c 4 FlashHead.bin)" = RKNS || bbfatal "RK1 expected an RKNS loader"
    cat FlashHead.bin FlashData.bin FlashBoot.bin > "${RK_IDBLOCK_IMG}"
}
