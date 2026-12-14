#!/bin/sh
# Install everything needed to build and run the lab. Run it once with sudo.
# The rest of the project runs as a normal user and doesn't touch the host's
# bootloader.
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root: sudo $0" >&2
    exit 1
fi

apt-get update
apt-get install -y --no-install-recommends \
    build-essential bison flex python3-dev pkg-config gettext \
    uuid-dev zlib1g-dev liblzma-dev libzstd-dev libbz2-dev liblzo2-dev \
    libyajl-dev libncurses-dev acpica-tools \
    busybox-static cpio zstd kmod curl ca-certificates \
    qemu-system-x86 \
    python3-matplotlib python3-numpy

user=${SUDO_USER:-}
if [ -n "$user" ] && ! id -nG "$user" | grep -qw kvm; then
    usermod -aG kvm "$user"
    echo "added $user to the kvm group; log out and back in for it to apply"
fi

if [ "$(cat /sys/module/kvm_intel/parameters/nested 2>/dev/null || \
        cat /sys/module/kvm_amd/parameters/nested 2>/dev/null || echo N)" = N ]; then
    echo "note: nested virtualization is disabled; PV guests still work," \
         "but Xen cannot use VT-x/AMD-V inside the VM" >&2
fi
