# xen-gateway-lab

A small Xen setup for experimenting with an automotive gateway. Xen 4.20.5 runs
inside a QEMU/KVM VM on an Ubuntu 22.04 host, with one Dom0 and one DomU. The
DomU plays an ECU that sends CAN frames on a vcan bus; Dom0 runs the gateway
that forwards those frames onto its own bus, with ID filtering and rate
limiting.

Nothing is installed into the host's boot setup. Xen is booted by QEMU as a
multiboot kernel, and both domains run from BusyBox initramfs images built from
the Ubuntu kernel. Root is only needed once to install packages.

```
host (Ubuntu 22.04)
  qemu-system-x86_64 -kernel xen   4 vCPUs, 2 GiB
    Xen 4.20.5, credit2
      Dom0  pCPU 0, 512 MiB   xenbr0 10.10.0.1, vcan0, cangw
      DomU  pCPU 1, 128 MiB   eth0 10.10.0.2, vcan0, cangw, ecusim
```

## Requirements

- Ubuntu 22.04 on x86_64 with nested virtualization enabled
  (`/sys/module/kvm_intel/parameters/nested` should read `Y`)
- access to `/dev/kvm`
- around 600 MB of free disk

## Building from scratch

### 1. Check nested virtualization

```sh
cat /sys/module/kvm_intel/parameters/nested    # kvm_amd on AMD
```

It should print `Y` (or `1`). If it doesn't, enable it:

```sh
echo "options kvm_intel nested=1" | sudo tee /etc/modprobe.d/kvm-nested.conf
sudo modprobe -r kvm_intel && sudo modprobe kvm_intel
```

### 2. Install packages

```sh
git clone https://github.com/Rivanfirdausa123/xen-gateway-lab.git
cd xen-gateway-lab
sudo scripts/setup-host.sh
```

This installs the Xen build dependencies, QEMU, BusyBox and Matplotlib, and
adds you to the `kvm` group. If it says it added you to the group, log out
and back in before going on.

### 3. Build

```sh
make
```

This needs network access and runs these steps in order:

| step | target | output |
|---|---|---|
| download and build Xen 4.20.5 (1-2 minutes) | `make xen` | `build/out/xen`, `build/src/xen-*/dist/install` |
| extract the kernel from `linux-image-unsigned-$(uname -r)` | `make kernel` | `build/out/vmlinuz` |
| compile the programs in `src/` | `make apps` | `build/bin/` |
| pack the DomU image, then the Dom0 image | `make rootfs` | `build/out/domu.cpio.gz`, `build/out/dom0.cpio.gz` |

The kernel is taken from the package because the files in `/boot` are only
readable by root. Modules come from `/lib/modules`. The DomU image ends up
inside the Dom0 image.

### 4. Run

```sh
make run
```

Xen boots, then Dom0, which starts the gateway and the guest. When the
`dom0:/#` prompt appears, everything is up:

```sh
lab status          # Domain-0 and ecu should both be listed
canmon -n 3         # signals coming from the ECU in the guest
lab exec uname -a   # runs inside the guest
```

Quit with `poweroff`, or `Ctrl-A X` to kill QEMU. Pressing `Ctrl-A` three
times switches the serial input between Dom0 and the Xen console.

The Xen serial console has a small input buffer, so long pasted lines can lose
characters. Type commands one at a time.

### Rebuilding

After changing anything in `src/` or `rootfs/`, run `make` and `make run`
again. Xen is not rebuilt. `make clean` removes the programs and images;
`make distclean` removes all of `build/`, including Xen.

### When something goes wrong

- `'iasl' not found` or another missing tool: step 2 wasn't run.
- `Could not access KVM kernel module: Permission denied`: you're not in the
  `kvm` group yet. Log out and back in.
- `cannot download linux-image-unsigned-...`: run `sudo apt update`. If the
  running kernel is no longer in the archive, pick one that is, for example
  `KVER=6.8.0-149-generic make`.
- `guest did not report ready`: look at `xl dmesg` and `lab console` in Dom0.

## How it works

The guest is created paused. Dom0 writes the guest's IP address and ports to
`/local/domain/<id>/lab` in xenstore and then unpauses it. The guest reads its
configuration from there at boot and writes `lab/state=ready` once its services
are up.

CAN frames travel like this: `ecusim` writes to `vcan0` in the guest, the guest's
`cangw` wraps each frame in a UDP datagram and sends it over the vif to Dom0, and
the Dom0 `cangw` checks the ID against an allow-list and a token bucket before
writing it to Dom0's `vcan0`. Diagnostic requests (0x7DF) go the other way and
the ECU answers them with 0x7E8. `canlat` uses this exchange to measure the
round trip.

Dom0 and the guest also talk over a vchan (shared memory ring plus an event
channel). `vchanlat` uses it to measure latency without the network stack.

## Dom0 commands

```
lab status              domains, vCPU placement, gateway counters
lab up [KEY=VALUE...]   create the guest, e.g. lab up memory=256
lab down / restart
lab exec CMD            run a command in the guest
lab console             guest console, leave with Ctrl-]
canmon                  decoded vehicle signals on Dom0's vcan0
canlat                  CAN round trip through both gateways
netlat -c 10.10.0.2:7100
vchanlat -d DOMID -p /local/domain/DOMID/data/vchan
domstat -i 500          CPU and memory per domain as CSV
lab-bench /results      run the test suite by hand
```

The usual Xen tools (`xl`, `xentop`, `xenstore-*`) are there as well.

Example session:

```
dom0:/# canmon -n 2
    1.0s  rpm=3561  throttle= 60%  speed= 40.40 km/h  coolant= 90 C  | rx/s engine=100 speed=50 coolant=10 other=0
    2.0s  rpm=3327  throttle= 52%  speed= 36.45 km/h  coolant= 90 C  | rx/s engine=100 speed=50 coolant=10 other=0
dom0:/# lab exec uname -r
6.8.0-149-generic
```

## Programs

All of them print their options with `-h`.

| program | runs in | what it does |
|---|---|---|
| `cangw` | both | forwards CAN frames over UDP; in Dom0 it also filters IDs (`--to-can`), rate limits (`--rate`) and logs when the peer goes silent (`--timeout`) |
| `ecusim` | DomU | sends engine (10 ms), speed (20 ms) and coolant (100 ms) frames, answers 0x7DF with 0x7E8; `--flood` and `--id` turn it into a faulty node |
| `canmon` | Dom0 | prints decoded signals and frame rates once a second |
| `canlat` | Dom0 | CAN round trip through both gateways |
| `netlat` | both | UDP echo server (`-s`) and client (`-c`) |
| `vchanlat` | both | the same over a Xen vchan, server in the guest |
| `schedlat` | both | timer wake-up latency, optional SCHED_FIFO with `-p` |
| `loadgen` | both | CPU threads (`-c`) and memory pressure (`-m`), reports Mops/s |
| `domstat` | Dom0 | per-domain CPU % and memory from libxenstat, as CSV |
| `labagent` | both | runs a shell command in the guest and streams the output back |

The latency tools print one summary line
(`n= lost= min= mean= p50= p90= p99= p999= max=`, all in microseconds) and
write every sample to a CSV file with `-o`.

CAN messages used by the lab:

| ID | sender | payload |
|---|---|---|
| 0x100 | ECU | rpm (u16), throttle % (u8) |
| 0x101 | ECU | speed in km/h x100 (u16) |
| 0x102 | ECU | coolant temperature + 40 (u8) |
| 0x7DF | Dom0 | diagnostic request, sequence number (u32) |
| 0x7E8 | ECU | diagnostic reply, echoes the request |

Between the two gateways each frame travels as a 20-byte UDP datagram: magic
`LABC`, CAN ID, length, 3 reserved bytes and 8 data bytes, all big endian.

## Tests

`make bench` boots the VM with `labmode=bench`. Dom0 runs `lab-bench`, writes CSV
files to `results/<timestamp>/` over a virtio-9p share and powers off.
`bench/report.py` then draws the plots and writes `summary.md`. The whole run
takes about four minutes with the defaults.

```sh
python3 bench/run_bench.py --duration 10 --count 5000
python3 bench/report.py results/<timestamp>
```

The suite covers:

- CPU scheduling: timer wake-up latency (`schedlat`, 1 ms period) in Dom0, in
  the pinned guest, and in the guest with no pinning.
- CPU contention: the same measurement while Dom0 spins on its own pCPU, on the
  guest's pCPU, and on the guest's pCPU with the guest's credit2 weight raised
  to 1024. Both domains also run `loadgen` over the same window to show how the
  CPU was split.
- Network latency: round trip over UDP, over CAN through both gateways, and
  over vchan.
- Memory overhead: how much memory Xen hands out for guests of
  96/128/192/256 MiB compared with what the guest sees as `MemTotal`, a
  ballooning run between 64 and 256 MiB, and the RSS of the Dom0 daemons.
- Fault isolation: CPU hog, memory hog until OOM, CAN flood, frames with IDs
  outside the allow-list, and a kernel panic in the guest. Meanwhile Dom0
  measures its own latency, its memory and the gateway counters. After a panic
  the time until the gateway notices and the time to bring the guest back are
  recorded too.

`domstat` samples per-domain CPU usage every 250 ms for the whole run
(`cpu.csv`), and `phases.csv` marks when each test started and ended.

In `schedlat` output, `lost` counts timer periods that were missed entirely. In
the latency tools it counts probes with no reply within 100 ms.

The numbers include the KVM layer under Xen: every Xen pCPU is a QEMU thread on
the host, so other load on the host shows up in the results.

## Layout

```
config.sh       Xen version, VM size, Xen command line
scripts/        host setup, Xen build, kernel fetch, rootfs build, QEMU launcher
src/gateway/    cangw
src/ecu/        ecusim, canmon
src/bench/      schedlat, loadgen, netlat, canlat, vchanlat
src/monitor/    domstat (libxenstat)
src/agent/      labagent
rootfs/         files copied into the Dom0 and DomU images
bench/          run_bench.py, report.py
```

## Configuration

Values in `config.sh` can be overridden from the environment:

```sh
VM_CPUS=6 VM_MEM_MB=4096 make run
DOM0_MEM_MB=768 make run
```

Addresses, ports and the gateway policy are in `rootfs/dom0/etc/lab.conf`. The
guest config is `rootfs/dom0/etc/xen/ecu.cfg`. Run `make` again after editing
anything under `rootfs/`.

## Disk usage

The Xen source tree with build objects is about 460 MB. Building with
`XEN_PRUNE=1 scripts/build-xen.sh` removes the objects after install and brings
it down to about 130 MB, at the cost of a full rebuild next time. Kernel and
images take about 90 MB, and the QEMU packages on the host about 120 MB.
`make size` prints the current numbers.

## Notes

The guest is PV, so Dom0 needs no QEMU device model. The `qemu-xen is
unavailable` message from `xl create` can be ignored.

`labagent` runs whatever command it receives. It only listens on the internal
bridge (10.10.0.0/24), which has no connection to the host network.

QEMU separates multiboot modules with commas, so the path to `build/out` must
not contain one.

Without nested virtualization Xen still runs PV guests, but HVM and PVH guests
are not available.

## License

MIT, see [LICENSE](LICENSE). Xen and the Linux kernel are downloaded during the
build and keep their own licenses (GPLv2).
