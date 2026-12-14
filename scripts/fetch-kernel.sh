#!/bin/sh
# Get a kernel and its modules for Dom0 and DomU.
#
# The stock Ubuntu kernel can already run as a Xen PV Dom0 or DomU, so we use
# that. /boot/vmlinuz-* is only readable by root, so the image comes out of
# the package instead. Modules are taken from /lib/modules if that version is
# installed, otherwise from the module packages.
. "$(dirname "$0")/common.sh"

need apt-get dpkg-deb

KDIR=$BUILD/kernel/$KVER
mkdir -p "$KDIR"

fetch_deb() {
    (cd "$KDIR" && apt-get download "$1" >/dev/null) ||
        die "cannot download $1; check 'apt-cache policy $1'"
    dpkg-deb -x "$KDIR"/"$1"_*.deb "$KDIR/root"
    rm -f "$KDIR"/"$1"_*.deb
}

if [ ! -f "$KDIR/vmlinuz" ]; then
    msg "extracting kernel $KVER"
    fetch_deb "linux-image-unsigned-$KVER"
    cp "$KDIR/root/boot/vmlinuz-$KVER" "$KDIR/vmlinuz"
    rm -rf "$KDIR/root/boot"
fi

if [ -d "/lib/modules/$KVER/kernel" ]; then
    ln -sfn "/lib/modules/$KVER" "$KDIR/modules"
else
    if [ ! -d "$KDIR/root/lib/modules/$KVER/kernel" ]; then
        msg "extracting modules for $KVER"
        fetch_deb "linux-modules-$KVER"
        fetch_deb "linux-modules-extra-$KVER"
    fi
    ln -sfn "$KDIR/root/lib/modules/$KVER" "$KDIR/modules"
fi

mkdir -p "$OUT"
cp "$KDIR/vmlinuz" "$OUT/vmlinuz"
msg "kernel: $OUT/vmlinuz"
