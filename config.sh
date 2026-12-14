# Build and run settings. Anything here can be overridden from the
# environment, e.g. `VM_CPUS=6 make run`.

: "${XEN_VERSION:=4.20.5}"
: "${XEN_URL:=https://downloads.xenproject.org/release/xen/${XEN_VERSION}/xen-${XEN_VERSION}.tar.gz}"

# Kernel for both domains. Using the running kernel means the modules are
# already in /lib/modules and don't have to be downloaded.
: "${KVER:=$(uname -r)}"

# The QEMU/KVM VM that Xen runs in.
: "${VM_CPUS:=4}"
: "${VM_MEM_MB:=2048}"

# Xen command line. Dom0 gets a single vCPU, pinned to pCPU 0.
: "${DOM0_MEM_MB:=512}"
: "${XEN_SCHED:=credit2}"
: "${XEN_CMDLINE:=dom0_mem=${DOM0_MEM_MB}M,max:${DOM0_MEM_MB}M dom0_max_vcpus=1 dom0_vcpus_pin sched=${XEN_SCHED} console=com1 com1=115200,8n1 loglvl=info guest_loglvl=info}"

# QEMU binary, plus any extra arguments you want to pass.
: "${QEMU:=qemu-system-x86_64}"
: "${QEMU_EXTRA:=}"
