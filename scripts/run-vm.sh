#!/bin/sh
# Start the QEMU/KVM VM that runs Xen and Dom0.
#
#   run-vm.sh [shell|bench] [RESULTS_DIR]
#
# QEMU boots Xen as a multiboot kernel and hands it the Dom0 kernel and
# initramfs as modules. RESULTS_DIR shows up in Dom0 as /results (virtio-9p).
# Ctrl-A X quits QEMU.
. "$(dirname "$0")/common.sh"

mode=${1:-shell}
results=${2:-$TOP/results/manual}

for f in xen vmlinuz dom0.cpio.gz; do
    [ -f "$OUT/$f" ] || die "missing $OUT/$f, run 'make' first"
done
case $OUT in
    *,*) die "QEMU cannot pass module paths containing commas: $OUT" ;;
esac
mkdir -p "$results"

dom0_cmdline="console=hvc0 earlyprintk=xen labmode=$mode ${DOM0_EXTRA:-}"

# shellcheck disable=SC2086
exec $QEMU \
    -machine q35,accel=kvm -cpu host \
    -smp "$VM_CPUS" -m "$VM_MEM_MB" \
    -nographic -no-reboot -nic none \
    -kernel "$OUT/xen" -append "$XEN_CMDLINE" \
    -initrd "$OUT/vmlinuz $dom0_cmdline,$OUT/dom0.cpio.gz" \
    -fsdev "local,id=results,path=$results,security_model=none" \
    -device virtio-9p-pci,fsdev=results,mount_tag=results \
    $QEMU_EXTRA
