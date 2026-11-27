# Install each bundle on a separate copy and exercise target binaries under QEMU.
[[ $profile == light && -f /work/light.userspace.ready ]]
for bundle in image bench; do
    root=$(mktemp -d "/work/test-$bundle.XXXXXX")
    cp -a --reflink=auto /work/light.stage/. "$root/"
    before=$(du -sx -B1 "$root" | cut -f1)
    mount_devs
    install_locked "$bundle"
    if [[ $bundle == image ]]; then
        # 8x8 constant neutral grey exactly representable by the baseline JPEG codec.
        python3 -c 'import sys; sys.stdout.buffer.write(b"P6\n8 8\n255\n"+bytes([127])*192)' > "$root/tmp/fixed.ppm"
        chroot "$root" cjpeg -quality 100 -outfile /tmp/fixed.jpg /tmp/fixed.ppm
        chroot "$root" djpeg -rgb -outfile /tmp/result.ppm /tmp/fixed.jpg
        cmp "$root/tmp/fixed.ppm" "$root/tmp/result.ppm"
        (cd "$root/tmp" && sha256sum fixed.ppm fixed.jpg result.ppm)
        rm "$root/tmp/"{fixed.ppm,fixed.jpg,result.ppm}
    else
        install -m 755 /delivery/bench-tools/{cyclictest,uart-loop.py} "$root/usr/local/bin/"
        chroot "$root" /lib/ld-linux-aarch64.so.1 --list /usr/local/bin/cyclictest
        chroot "$root" /usr/local/bin/cyclictest --help > "$delivery/cyclictest.help.txt" || [[ $? == 1 ]]
        grep -q 'cyclictest V 2.3' "$delivery/cyclictest.help.txt"
        chroot "$root" iperf3 --version
        chroot "$root" i2cdetect -V
        chroot "$root" lsusb --version
        # devpts exists only in this disposable test namespace.
        mkdir "$root/dev/pts"
        mount -t devpts -o newinstance,ptmxmode=0666 devpts "$root/dev/pts"
        ln -s pts/ptmx "$root/dev/ptmx"
        cp /tool/pty-test.py "$root/tmp/pty-test.py"
        chroot "$root" python3 /tmp/pty-test.py
        rm "$root/tmp/pty-test.py"
        chroot "$root" ssh-keygen -A
        chroot "$root" sshd -T | grep -E '^(passwordauthentication|kbdinteractiveauthentication|permitrootlogin) '
        rm -f "$root/etc/ssh"/ssh_host_*
    fi
    chroot "$root" dnf --disablerepo='*' -q check
    find "$root/var/cache" -mindepth 1 -delete
    find "$root/var/log" -type f -delete
    unmount_devs
    after=$(du -sx -B1 "$root" | cut -f1)
    printf 'base_tree_bytes=%s\ninstalled_tree_bytes=%s\ndelta_tree_bytes=%s\n' "$before" "$after" "$((after-before))" > "$delivery/$bundle.increment"
done
