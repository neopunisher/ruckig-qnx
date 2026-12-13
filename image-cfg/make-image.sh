#!/usr/bin/env bash
# make-image.sh - build the QNX 8.0 x86_64 QEMU target image for ruckig-qnx with
# the SDP's mkqnximage (stock QNX 8.0 image: procnto-smp, sshd, /data partition).
# The ruckig binaries are not baked in: scripts/deploy.sh copies them over ssh,
# so the same image serves every rebuild.
#
# usage: image-cfg/make-image.sh [IMAGE_DIR] [SDP_DIR]
#   IMAGE_DIR default ./image (gitignored); boot it with docker/run-qemu.sh IMAGE_DIR/output
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMG=$(mkdir -p "${1:-$ROOT/image}" && cd "${1:-$ROOT/image}" && pwd)
SDP=${2:-$HOME/qnx800}
# shellcheck disable=SC1091
source "$SDP/qnxsdp-env.sh"
# --ssh-ident takes the PUBLIC key (copied verbatim to root's authorized_keys).
SSH_KEY=${SSH_KEY:-$HOME/.ssh/id_ed25519.pub}
case "$SSH_KEY" in *.pub) ;; *) echo "SSH_KEY must be a .pub file" >&2; exit 1;; esac
cd "$IMG"
mkqnximage --type=qemu --arch=x86_64 --hostname=ruckig-qnx --ssh-ident="$SSH_KEY" --noprompt --build ${MKQNXIMAGE_OPTS:-}
grep -E "^OPT_(MACADDR|HOSTNAME)=" output/options
echo "image built in $IMG/output; boot: HEADLESS=1 docker/run-qemu.sh $IMG/output"
