#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the FM-1 package in WSL (Ubuntu, x86-64), with the Python and packages CI pins (release.yml). No sudo.
#   wsl -- sh scripts/build_wsl.sh --release 8.1      -> build/coralflower-8.1.fwsc
# The first run installs JieLi's compiler (~/.jieli) and Python 3.11 (~/cf-uv, ~/cf-venv); later runs only build.
# An unmodified v8.1 built this way should match the released package: compare build/release-8.1/SHA256SUMS.
set -e
cd "$(dirname "$0")/.."
PATH="$HOME/cf-venv/bin:/usr/local/bin:/usr/bin:/bin"
export PATH
[ -x "$HOME/.jieli/toolchain/pi32v2/bin/clang" ] || sh tools/get_toolchain.sh "$HOME/.jieli"
if [ ! -x "$HOME/cf-venv/bin/python" ]; then
    python3 -m pip install -q --target "$HOME/cf-uv" --only-binary=:all: uv
    "$HOME/cf-uv/bin/uv" venv -q --python 3.11 "$HOME/cf-venv"
    "$HOME/cf-uv/bin/uv" pip install -q --python "$HOME/cf-venv/bin/python" --only-binary :all: \
        Pillow==11.1.0 fonttools==4.66.1 numpy==1.26.4
fi
PYTHON="$HOME/cf-venv/bin/python" exec sh ./build.sh "$@"
