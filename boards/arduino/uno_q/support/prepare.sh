#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
out=$(realpath "${1:?Zephyr build directory}")
fp=$(sed -n 's/^CONFIG_QRB2210_ADSP_BUILD_ID="\([A-Za-z0-9_-]*\)"/\1/p' "$out/zephyr/.config")
[[ $fp =~ ^[A-Za-z0-9_][A-Za-z0-9_-]{0,62}$ && $fp != unversioned ]]
test -f "$out/zephyr/zephyr.elf"
test ! -e "$out/loadlinux.elf"
tools=$PWD/tools-8.6.05/Tools/bin
export HEXAGON_TOOLCHAIN_PATH=$PWD/tools-8.6.05/Tools
guest=$out/h2
test ! -e "$guest"
cp -R h2 "$guest"
test -z "$(git -C "$guest" status --porcelain)"
git -C "$guest" checkout --detach dd2179cf55f92063e3a808377870b64d66c8d58c
patch -s -d "$guest" -p1 <demo/patches/h2-agatti-linear-breadcrumbs.patch
ln -s "$(find "$tools" -name '*objcopy*' -print -quit)" "$guest/hexagon-elfcopy"
export PATH="$tools:$guest:$PATH"

# This compiler diagnoses warnings in the pinned H2 tree as errors.
find "$guest" \( -name Makefile -o -name makefile -o -name Makefile.inc.tools \) \
    -exec sed -i 's/ -Werror\b//g' {} +
opts=(USE_PKW=0 ARCHV=65 NULL_ANGEL_TRAP=1 H2K_LOAD_ADDR=0x51a00000)
make -C "$guest" "${opts[@]}" TARGET=opt -j"$(nproc)"
install=$guest/artifacts/v65/opt
INSTALLPATH=$install/install KERNELPATH=$install/build/kernel \
    make -C "$guest/linux" "${opts[@]}" NO_LOAD=1 NO_PRINT=1 LINUX_LINK_ADDR=0x52000000 \
        EXTRA_CFLAGS="-DZHEX_BC=0x53580000 -DZHEX_FP='\"$fp\"' -DZHEX_LINEAR" loadlinux
cp "$guest/linux/loadlinux" "$out/loadlinux.elf"
grep -aFq "$fp" "$out/loadlinux.elf"
