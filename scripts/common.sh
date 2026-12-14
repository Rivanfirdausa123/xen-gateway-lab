# Helpers shared by the scripts in this directory. Meant to be sourced.

set -eu

TOP=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$TOP/build
OUT=$BUILD/out

. "$TOP/config.sh"

XEN_SRC=$BUILD/src/xen-$XEN_VERSION
XEN_DIST=$XEN_SRC/dist/install

msg() {
    printf '==> %s\n' "$*"
}

die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

need() {
    for tool in "$@"; do
        command -v "$tool" >/dev/null 2>&1 || die "'$tool' not found, run scripts/setup-host.sh"
    done
}
