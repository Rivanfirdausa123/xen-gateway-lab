#!/bin/sh
# Build the initramfs images for Dom0 and DomU.
#
#   build-rootfs.sh domu   -> build/out/domu.cpio.gz
#   build-rootfs.sh dom0   -> build/out/dom0.cpio.gz (embeds the DomU image)
#
# Both are plain BusyBox systems. Every binary is copied along with the
# shared libraries it needs, so the images use the host's glibc.
. "$(dirname "$0")/common.sh"

need busybox cpio gzip ldd depmod

BIN=$BUILD/bin
MODDIR=$BUILD/kernel/$KVER/modules
XEN_LIB=$XEN_DIST/usr/lib

DOM0_MODULES="xenfs xen-evtchn xen-gntdev xen-gntalloc xen-privcmd xen-netback
              bridge can can-raw vcan 9p 9pnet_virtio"
DOMU_MODULES="xen-evtchn xen-gntdev xen-gntalloc can can-raw vcan"

XEN_TOOLS="usr/sbin/xl usr/sbin/xenstored usr/sbin/xenconsoled usr/sbin/xentop
           usr/bin/xenstore usr/lib/xen/bin/xen-init-dom0
           usr/lib/xen/bin/xenconsole"
XENSTORE_LINKS="read write rm ls list exists chmod watch"

DOM0_PROGS="cangw canmon canlat netlat vchanlat schedlat loadgen domstat labagent"
DOMU_PROGS="cangw ecusim netlat vchanlat schedlat loadgen labagent"

# Copy a binary and the libraries it links against into the rootfs.
install_elf() {
    src=$1 dest=$2 root=$3

    install -D -m 0755 "$src" "$root$dest"
    LD_LIBRARY_PATH=$XEN_LIB ldd "$src" | awk '/=>/ { print $3 } /^\t\// { print $1 }' |
    while read -r lib; do
        [ -n "$lib" ] || continue
        case $lib in
            "$XEN_LIB"/*) target=/usr/lib/${lib##*/} ;;
            *) target=$lib ;;
        esac
        [ -e "$root$target" ] || install -D -m 0755 "$lib" "$root$target"
    done
}

install_busybox() {
    root=$1

    install -D -m 0755 "$(command -v busybox)" "$root/bin/busybox"
    busybox --list-full | while read -r applet; do
        [ -e "$root/$applet" ] && continue
        mkdir -p "$root/$(dirname "$applet")"
        ln -s /bin/busybox "$root/$applet"
    done
}

# Copy the given kernel modules and whatever they depend on, then run depmod.
install_modules() {
    root=$1
    shift
    [ -f "$MODDIR/modules.dep" ] || die "no modules for $KVER, run scripts/fetch-kernel.sh"

    for name in "$@"; do
        awk -v want="$name" -F': *' '
            {
                base = $1
                sub(/.*\//, "", base)
                sub(/\.ko(\.[a-z]+)?$/, "", base)
                gsub(/_/, "-", base)
                w = want
                gsub(/_/, "-", w)
                if (base == w) { print $1; if ($2 != "") print $2; found = 1 }
            }
            END { if (!found) exit 1 }' "$MODDIR/modules.dep" ||
            die "module $name not found for $KVER"
    done | tr ' ' '\n' | sort -u | while read -r rel; do
        [ -n "$rel" ] || continue
        dest=$root/lib/modules/$KVER/$rel
        mkdir -p "$(dirname "$dest")"
        case $rel in
            *.zst) zstd -qdc "$MODDIR/$rel" > "${dest%.zst}" ;;
            *.xz)  xz -dc "$MODDIR/$rel" > "${dest%.xz}" ;;
            *)     cp "$MODDIR/$rel" "$dest" ;;
        esac
    done

    for f in modules.builtin modules.builtin.modinfo modules.order; do
        [ -f "$MODDIR/$f" ] && cp "$MODDIR/$f" "$root/lib/modules/$KVER/"
    done
    depmod -b "$root" "$KVER"
    printf '%s\n' "$@" > "$root/etc/modules"
}

base_layout() {
    root=$1

    mkdir -p "$root"/dev "$root"/proc "$root"/sys "$root"/run "$root"/tmp \
             "$root"/root "$root"/var/log "$root"/var/lib "$root"/etc "$root"/sbin
    ln -sfn /run "$root/var/run"
    install_busybox "$root"
    # glibc dlopens libgcc_s for pthread_cancel, so ldd doesn't list it.
    install -D -m 0755 "$(gcc -print-file-name=libgcc_s.so.1)" \
        "$root/lib/x86_64-linux-gnu/libgcc_s.so.1"
    cp -R "$TOP/rootfs/common/." "$root/"
    install -m 0755 "$TOP/rootfs/common/init" "$root/init"
}

pack() {
    root=$1 image=$2

    (cd "$root" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) |
        gzip -9 > "$image"
    msg "$image ($(du -h "$image" | cut -f1))"
}

build_domu() {
    root=$BUILD/rootfs/domu
    rm -rf "$root"
    base_layout "$root"
    cp -R "$TOP/rootfs/domu/." "$root/"

    install_elf "$XEN_DIST/usr/bin/xenstore" /usr/bin/xenstore "$root"
    for l in $XENSTORE_LINKS; do
        ln -sf xenstore "$root/usr/bin/xenstore-$l"
    done
    for p in $DOMU_PROGS; do
        install_elf "$BIN/$p" "/usr/local/bin/$p" "$root"
    done
    # shellcheck disable=SC2086
    install_modules "$root" $DOMU_MODULES
    pack "$root" "$OUT/domu.cpio.gz"
}

build_dom0() {
    root=$BUILD/rootfs/dom0
    [ -f "$OUT/domu.cpio.gz" ] || die "build the DomU image first"
    [ -f "$OUT/vmlinuz" ] || die "run scripts/fetch-kernel.sh first"

    rm -rf "$root"
    base_layout "$root"
    cp -R "$TOP/rootfs/dom0/." "$root/"

    for t in $XEN_TOOLS; do
        install_elf "$XEN_DIST/$t" "/$t" "$root"
    done
    for l in $XENSTORE_LINKS; do
        ln -sf xenstore "$root/usr/bin/xenstore-$l"
    done
    for p in $DOM0_PROGS; do
        install_elf "$BIN/$p" "/usr/local/bin/$p" "$root"
    done
    # shellcheck disable=SC2086
    install_modules "$root" $DOM0_MODULES

    mkdir -p "$root/var/lib/xen/dump" "$root/var/log/xen" "$root/var/lib/lab" \
             "$root/results"
    cp "$OUT/vmlinuz" "$OUT/domu.cpio.gz" "$root/var/lib/lab/"
    pack "$root" "$OUT/dom0.cpio.gz"
}

case ${1:-} in
    domu) build_domu ;;
    dom0) build_dom0 ;;
    *) die "usage: $0 dom0|domu" ;;
esac
