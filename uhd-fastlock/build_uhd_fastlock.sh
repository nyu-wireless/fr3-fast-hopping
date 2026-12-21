#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Download UHD v4.11.0.0, apply the fast-lock patch, build it and install it in its own prefix.
# Your normal UHD is not touched. No root is needed when PREFIX is a folder that you own.
#
#   ./build_uhd_fastlock.sh                      install in $HOME/uhd-fastlock
#   PREFIX=/opt/uhd-fastlock ./build_uhd_fastlock.sh
#
# Settings (environment variables):
#   PREFIX      install folder           default $HOME/uhd-fastlock
#   WORKDIR     source and build folder  default ./uhd-build (can be deleted afterwards)
#   JOBS        parallel compile jobs    default: number of CPU cores
#   UHD_REPO    where to clone UHD from  default: the official GitHub repository
#   PYTHON_API  1: also build UHD's Python API (needs python3-dev and python3-numpy)   default 0
#
# Only the B200 family is built (B200, B210, B200mini, B205mini).
set -euo pipefail

TAG=v4.11.0.0
COMMIT=0d7ed3b1a4e301032b0c6b04799d7631c5098528
UHD_REPO="${UHD_REPO:-https://github.com/EttusResearch/uhd.git}"
PREFIX="${PREFIX:-$HOME/uhd-fastlock}"
WORKDIR="${WORKDIR:-$PWD/uhd-build}"
JOBS="${JOBS:-$(nproc)}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH="$HERE/0001-ad9361-rx-fastlock-profiles.patch"

# Make both folders now, and use absolute paths from here on.
mkdir -p "$PREFIX" "$WORKDIR"
PREFIX="$(cd "$PREFIX" && pwd)"
WORKDIR="$(cd "$WORKDIR" && pwd)"
SRC="$WORKDIR/uhd"
BUILD="$WORKDIR/build"

if [ ! -d "$SRC/.git" ]; then
  git -c advice.detachedHead=false clone --depth 1 --branch "$TAG" "$UHD_REPO" "$SRC"
fi
if [ "$(git -C "$SRC" rev-parse HEAD)" != "$COMMIT" ]; then
  echo "error: $SRC is not at UHD $TAG ($COMMIT)" >&2
  exit 1
fi
# UHD reads the branch name for its version string. A name that starts with "UHD-" gives a plain 4.11.0.0.
git -C "$SRC" checkout -q -B UHD-4.11-fastlock

if git -C "$SRC" apply --check "$PATCH" 2>/dev/null; then
  git -C "$SRC" apply "$PATCH"
  echo "patch applied"
elif git -C "$SRC" apply --reverse --check "$PATCH" 2>/dev/null; then
  echo "patch already applied"
else
  echo "error: the patch does not apply to $SRC. Delete $WORKDIR and run this script again." >&2
  exit 1
fi

PYTHON_OPTIONS=(-DENABLE_PYTHON_API=OFF)
if [ "${PYTHON_API:-0}" = 1 ]; then
  # In a B200-only build, UHD 4.11 leaves this include folder out of its Python module, so add it here.
  PYTHON_OPTIONS=(-DENABLE_PYTHON_API=ON "-DCMAKE_CXX_FLAGS=-I$SRC/host/lib/include")
fi

# UHD_GIT_HASH only changes the version string that UHD prints, so you can see which build you run.
# The install RPATH lets the UHD tools in PREFIX/bin find the patched library without LD_LIBRARY_PATH.
cmake -S "$SRC/host" -B "$BUILD" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DCMAKE_INSTALL_RPATH="$PREFIX/lib" -DUHD_GIT_HASH=fastlock \
  -DENABLE_B200=ON -DENABLE_USB=ON -DENABLE_B100=OFF -DENABLE_USRP1=OFF -DENABLE_USRP2=OFF \
  -DENABLE_X300=OFF -DENABLE_MPMD=OFF -DENABLE_OCTOCLOCK=OFF -DENABLE_DPDK=OFF \
  -DENABLE_PYMOD_UTILS=OFF -DENABLE_TESTS=OFF -DENABLE_MANUAL=OFF -DENABLE_DOXYGEN=OFF -DENABLE_MAN_PAGES=OFF \
  "${PYTHON_OPTIONS[@]}"
cmake --build "$BUILD" -j "$JOBS"
cmake --install "$BUILD"

echo
echo "Installed in $PREFIX"
echo "Next: download the stock FPGA image and firmware for the B210 (no patch needed there):"
echo "  $PREFIX/bin/uhd_images_downloader -t b2xx"
