#!/bin/bash
# Runs in a network-isolated SP3 container, in a private binfmt namespace.
set -Eeuo pipefail
export LC_ALL=C TZ=UTC SYSTEMD_OFFLINE=1
ulimit -c 0
umask 022
# The release kernel has no IMA appraisal policy. The builder user namespace
# cannot assign security.ima labels. Keep package payload signatures and RPMDB.
sed -i '/^%__transaction_digest_list[[:space:]]/d' /usr/lib/rpm/macros
phase=$1 profile=$2
[[ $profile == light || $profile == full ]]
delivery=/delivery
key=/etc/pki/rpm-gpg/RPM-GPG-KEY-openEuler
echo "006e79d37c10e74c24df6d07c4efc4176515cec009daa5ed493b06f5b6ef39c1  $key" | sha256sum -c -
rpm_args=(--forcearch=aarch64 --releasever=22.03 --disablerepo='*' --setopt=install_weak_deps=False --setopt=localpkg_gpgcheck=True -y)
root=/work/$profile.stage
mount_devs() {
    mkdir -p "$root"/{dev,proc,sys}
    mount -t tmpfs -o mode=0755,nodev tmpfs "$root/dev"
    for device in null zero random urandom; do
        touch "$root/dev/$device"
        mount --bind "/dev/$device" "$root/dev/$device"
    done
    ln -s /proc/self/fd "$root/dev/fd"
    mount --bind /proc "$root/proc"
    mount -o remount,bind,ro "$root/proc"
}
unmount_devs() {
    umount -R "$root/proc"
    umount -R "$root/dev"
}
archives() {
    local lock=$1 hash file bytes nevra url signature
    files=()
    while IFS=$'\t' read -r nevra hash bytes url; do
        [[ $nevra != NEVRA ]] || continue
        file="/delivery/rpms/${url##*/}"
        printf '%s  %s\n' "$hash" "$file" | sha256sum --status -c -
        signature=$(rpmkeys --dbpath /tmp/rk1-keydb -Kv "$file")
        if ! grep -Eq 'Signature, key ID [[:xdigit:]]+: OK' <<< "$signature"; then
            echo "Untrusted or unsigned archive: $file" >&2; return 1
        fi
        rpmkeys --dbpath /tmp/rk1-keydb --checksig "$file"
        files+=("$file")
    done < "/delivery/$lock.lock.tsv"
}
install_locked() {
    archives "$1"
    dnf "${rpm_args[@]}" --installroot="$root" install "${files[@]}" 2>&1 | tee "/work/$profile-$1.transaction.log"
    if grep -Eiq '(error in .* scriptlet|scriptlet (failed|failure)|failed to execute.*scriptlet|unpacking of archive failed)' "/work/$profile-$1.transaction.log"; then
        echo 'RPM transaction has scriptlet or unpacking errors' >&2; exit 1
    fi
}
fresh_stage() {
    if [[ -e $root ]]; then
        echo "Use a clean work directory or move the incomplete staging tree: $root" >&2
        exit 1
    fi
    install -d -m 755 "$root" "$root/etc/rpm"
    if [[ $profile == light ]]; then
        echo '%_install_langs C:en:en_US' | tee /etc/rpm/macros.rk1 > "$root/etc/rpm/macros.rk1"
    fi
    rpm --root "$root" --initdb
    rpm --root "$root" --import "$key"
}
mkdir -p /tmp/rk1-keydb
rpm --dbpath /tmp/rk1-keydb --initdb
rpm --dbpath /tmp/rk1-keydb --import "$key"
configure_target() {
    install -d "$root/etc/systemd/journald.conf.d" "$root/etc/systemd/system/serial-getty@ttyS0.service.d"
    cat > "$root/etc/systemd/journald.conf.d/20-rk1.conf" <<'EOF'
[Journal]
Storage=persistent
SystemMaxUse=32M
SystemMaxFileSize=4M
RuntimeMaxUse=8M
RuntimeMaxFileSize=2M
EOF
    cat > "$root/etc/fstab" <<'EOF'
/dev/mmcblk0p2 /     ext4 defaults,noatime 0 1
/dev/mmcblk0p1 /boot vfat defaults,noatime 0 2
EOF
    echo rk1 > "$root/etc/hostname"
    cat > "$root/etc/systemd/system/serial-getty@ttyS0.service.d/baud.conf" <<'EOF'
[Service]
ExecStart=
ExecStart=-/sbin/agetty --noclear -L - 1500000 vt100
EOF
    install -d "$root/etc/ssh/sshd_config.d"
    # SP3 includes may vary. OpenSSH uses the first value for each keyword.
    sed -i '1iPasswordAuthentication no\nKbdInteractiveAuthentication no\nPermitRootLogin prohibit-password' "$root/etc/ssh/sshd_config"
    cat > "$root/etc/systemd/system/rk1-enroll.service" <<'EOF'
[Unit]
Description=Set the initial RK1 administrator password on the physical serial console
After=local-fs.target
Before=serial-getty@ttyS0.service
ConditionPathExists=!/etc/rk1-enrolled
[Service]
Type=oneshot
StandardInput=tty-force
StandardOutput=tty
StandardError=tty
TTYPath=/dev/ttyS0
ExecStart=/usr/bin/passwd root
ExecStartPost=/usr/bin/touch /etc/rk1-enrolled
TimeoutStartSec=infinity
[Install]
WantedBy=multi-user.target
EOF
    # Hold getty until enrollment succeeds. Next boot skips the enrolled unit.
    printf '%s\n' '[Unit]' 'Requires=rk1-enroll.service' 'After=rk1-enroll.service' >> "$root/etc/systemd/system/serial-getty@ttyS0.service.d/baud.conf"
    chroot "$root" /usr/sbin/usermod -L root
    chroot "$root" systemctl enable rk1-enroll.service serial-getty@ttyS0.service NetworkManager.service sshd.service
    chroot "$root" systemctl set-default multi-user.target
    # Prevent target package presets for unrelated daemons from affecting the comparison.
    for unit in dnf-makecache.timer bluetooth.service wpa_supplicant.service haveged.service; do
        [[ ! -e $root/usr/lib/systemd/system/$unit ]] || chroot "$root" systemctl disable "$unit"
    done
    install -m 0644 /tool/sp3.repo "$root/etc/yum.repos.d/rk1-sp3.repo"
    find "$root/etc/yum.repos.d" -type f -name '*.repo' ! -name rk1-sp3.repo -exec sed -ri 's/^[[:space:]]*enabled[[:space:]]*=.*/enabled=0/' {} +
    rm -f "$root/etc/ssh"/ssh_host_* "$root/var/lib/systemd/random-seed"
    : > "$root/etc/machine-id"
    rm -f "$root/var/lib/dbus/machine-id"
    [[ ! -d $root/var/lib/dbus ]] || ln -s /etc/machine-id "$root/var/lib/dbus/machine-id"
    find "$root/var/log" -type f -delete
    find "$root/var/cache" -mindepth 1 -delete
    install -d -m 2755 "$root/var/log/journal"
    chroot "$root" chown root:systemd-journal /var/log/journal
    # No build system resolver or cloud credentials are copied into the target.
    rm -f "$root/etc/resolv.conf"
    ln -s /run/NetworkManager/resolv.conf "$root/etc/resolv.conf"
}
metrics() {
    local stem=$1
    chroot "$root" rpm -qa --qf '%{NAME}\t%{EPOCHNUM}\t%{VERSION}\t%{RELEASE}\t%{ARCH}\t%{SIZE}\t%{LICENSE}\n' | sort > "$delivery/$stem.rpm.tsv"
    python3 /tool/package-check.py "$delivery/$stem.rpm.tsv" "$delivery/$profile.lock.tsv"
    chroot "$root" dnf --disablerepo='*' -q check
    chroot "$root" /lib/ld-linux-aarch64.so.1 --list /sbin/init > "$delivery/$stem.init-ldd.txt"
    chroot "$root" systemctl list-unit-files --state=enabled --no-legend > "$delivery/$stem.enabled.txt"
    chroot "$root" /bin/bash -ec 'test "$(uname -m)" = aarch64; test -x /usr/sbin/agetty; test -x /usr/bin/passwd; test -x /usr/sbin/sshd; test -x /usr/sbin/e2fsck; test -d /usr/share/licenses; test -d /var/lib/rpm; test ! -s /etc/machine-id; ! compgen -G "/etc/ssh/ssh_host_*" >/dev/null; awk -F: '\''$1=="root"{exit($2 !~ /^!/ && $2 !~ /^\*/)}'\'' /etc/shadow'
    # dnf check may create caches even with repos disabled.
    find "$root/var/cache" -mindepth 1 -delete
    find "$root/var/log" -type f -delete
    du -x -B1 --exclude="$root/proc" --exclude="$root/dev" --max-depth=2 "$root" | sort -nr | sed -n '1,60p' > "$delivery/$stem.dirs.txt"
}
make_image() {
    local stem=$1 out=$2 mib=$((1024*1024))
    local tree inodes upgrade target_free size img used free blocks unused blk
    tree=$(du -sx -B1 "$root" | cut -f1)
    inodes=$(find "$root" -xdev -printf . | wc -c)
    upgrade=$((tree*15/100))
    (( upgrade >= 64*mib )) || upgrade=$((64*mib))
    target_free=$((32*mib + 16*mib + upgrade))
    size=$(((tree + inodes*512 + tree/25 + 32*mib + target_free + mib-1) / mib * mib))
    img="$out.new"
    for attempt in 1 2 3; do
        truncate -s 0 "$img"
        truncate -s "$size" "$img"
        mkfs.ext4 -q -F -b 4096 -m 0 -I 256 -L rootfs -E lazy_itable_init=0,lazy_journal_init=0 -d "$root" "$img"
        dumpe2fs -h "$img" > "$delivery/$stem.ext4.txt" 2>/dev/null
        blocks=$(awk '/^Block count:/{print $3}' "$delivery/$stem.ext4.txt")
        unused=$(awk '/^Free blocks:/{print $3}' "$delivery/$stem.ext4.txt")
        blk=$(awk '/^Block size:/{print $3}' "$delivery/$stem.ext4.txt")
        free=$((unused*blk)); used=$(((blocks-unused)*blk))
        (( free < target_free )) || break
        size=$((size + (target_free-free) + 8*mib))
    done
    (( free >= target_free ))
    e2fsck -fn "$img"
    mv -f "$img" "$out"
    xz -T2 -2 -c "$out" > "$delivery/$stem.img.xz.new"
    xz -t "$delivery/$stem.img.xz.new"
    mv "$delivery/$stem.img.xz.new" "$delivery/$stem.img.xz"
    printf 'tree_bytes=%s\nentries=%s\nlog_budget_bytes=%s\nruntime_budget_bytes=%s\nupgrade_budget_bytes=%s\next4_used_bytes=%s\next4_free_bytes=%s\nlogical_bytes=%s\nxz_bytes=%s\n' \
        "$tree" "$inodes" "$((32*mib))" "$((16*mib))" "$upgrade" "$used" "$free" "$(stat -c %s "$out")" "$(stat -c %s "$delivery/$stem.img.xz")" > "$delivery/$stem.metrics"
    sha256sum "$out" "$delivery/$stem.img.xz" > "$delivery/$stem.sha256"
}
case "$phase" in
userspace)
    fresh_stage
    mount_devs
    install_locked "$profile"
    configure_target
    metrics "$profile.userspace"
    unmount_devs
    make_image "$profile.userspace" "/work/$profile.userspace.img"
    touch "/work/$profile.userspace.ready"
    ;;
extensions)
    source /tool/options-test.sh
    ;;
initrd|finalize)
    source /tool/finalize.sh
    ;;
verify)
    for lock in light full bench image initrd bench-build debug; do archives "$lock"; done
    ;;
*) echo "unsupported phase: $phase" >&2; exit 2;;
esac
