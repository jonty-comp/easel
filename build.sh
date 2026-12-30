#!/bin/sh
# Build dist/Easel.bin (MacBinary) and dist/Easel.img (a 1.44MB floppy).
#
#   ./build.sh                                       in Retro68's Docker image
#   RETRO68=.../Retro68-build/toolchain ./build.sh   with a toolchain of your own
set -e
cd "$(dirname "$0")"

if [ -z "$RETRO68" ]; then
	exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e RETRO68=/Retro68-build/toolchain -e BUILD=build/docker \
		-v "$PWD:/easel" -w /easel "${IMAGE:-ghcr.io/autc04/retro68}" ./build.sh
fi

build=${BUILD:-build/local}
PATH=$RETRO68/bin:$PATH
cmake -S . -B "$build" -DCMAKE_TOOLCHAIN_FILE="$RETRO68/m68k-apple-macos/cmake/retro68.toolchain.cmake" >/dev/null
cmake --build "$build"

mkdir -p dist
cp "$build/Easel.bin" dist/
# hfsutils keeps the name of the current disk in $HOME: leave the user's alone.
HOME=$(mktemp -d)
export HOME
dd if=/dev/zero of=dist/Easel.img bs=1024 count=1440 2>/dev/null
hformat -l Easel dist/Easel.img >/dev/null
hmount dist/Easel.img >/dev/null
hcopy -m dist/Easel.bin :Easel
hcopy -r "$build/easel.cfg" :easel.cfg
hattrib -t TEXT -c ttxt :easel.cfg
humount
rm -rf "$HOME"
ls -l dist
