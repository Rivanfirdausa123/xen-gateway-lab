#!/bin/sh
# Download and build Xen and its tools.
#
# A lot is switched off because the lab doesn't use it: stubdomains, the QEMU
# device model (the guest is PV), firmware and docs. Tools end up in
# $XEN_SRC/dist/install, the hypervisor in build/out/xen.
. "$(dirname "$0")/common.sh"

need curl tar make gcc iasl bison flex

mkdir -p "$BUILD/src" "$OUT"
tarball=$BUILD/src/xen-$XEN_VERSION.tar.gz

if [ ! -d "$XEN_SRC" ]; then
    [ -f "$tarball" ] || { msg "downloading Xen $XEN_VERSION"; curl -fL -o "$tarball" "$XEN_URL"; }
    tar -xzf "$tarball" -C "$BUILD/src"
fi

cd "$XEN_SRC"
if [ ! -f config/Tools.mk ]; then
    msg "configuring"
    ./configure --prefix=/usr \
        --disable-docs --disable-stubdom \
        --disable-ocamltools --disable-golang --disable-pygrub \
        --disable-seabios --disable-pvshim --disable-xsmpolicy \
        --disable-qemu-traditional \
        --with-system-qemu=/usr/bin/qemu-system-i386 \
        --with-xenstored=xenstored \
        ${XEN_CONFIGURE_EXTRA:-}
fi

msg "building hypervisor and tools"
make -j"$(nproc)" dist-xen dist-tools

# QEMU wants the uncompressed 32-bit multiboot image, not xen.gz.
cp xen/xen "$OUT/xen"
msg "hypervisor: $OUT/xen"
msg "tools:      $XEN_DIST"

if [ "${XEN_PRUNE:-0}" = 1 ]; then
    msg "removing intermediate objects"
    make -C xen clean >/dev/null
    make -C tools clean >/dev/null
fi
