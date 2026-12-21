#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
fail() {
    echo "prepare.sh: $*" >&2
    exit 1
}

: "${H2_SRC:?set H2_SRC to the Qualcomm H2 checkout}"
: "${H2_TOOLS:?set H2_TOOLS to the Hexagon Tools directory}"
rev=23d5bde4313c1e63ba64dd5d7f542b1055188ef8
git -C "$H2_SRC" cat-file -e "$rev^{commit}" || fail "missing $rev in $H2_SRC"
[[ -x $H2_TOOLS/bin/hexagon-clang ]] || fail "missing hexagon-clang under $H2_TOOLS/bin"
export HEXAGON_TOOLCHAIN_PATH
HEXAGON_TOOLCHAIN_PATH=$(realpath "$H2_TOOLS")
tools=$HEXAGON_TOOLCHAIN_PATH/bin
objcopy=$tools/hexagon-llvm-objcopy
[[ -x $objcopy ]] || fail "missing objcopy in $tools"

out=$(realpath "${1:?Zephyr build directory}")
fp=$(sed -n 's/^CONFIG_QRB2210_ADSP_BUILD_ID="\([A-Za-z0-9_-]*\)"/\1/p' "$out/zephyr/.config")
[[ $fp =~ ^[A-Za-z0-9_][A-Za-z0-9_-]{0,62}$ && $fp != unversioned ]] ||
    fail "set a unique CONFIG_QRB2210_ADSP_BUILD_ID"
[[ -f $out/zephyr/zephyr.elf ]] || fail "build Zephyr in $out first"
guest=$out/h2
[[ ! -e $guest && ! -e $out/loadlinux.elf ]] || fail "use a fresh build directory"
mkdir "$guest"
git -C "$H2_SRC" archive "$rev" | tar -x -C "$guest"
export PATH="$tools:$PATH"
opts=(USE_PKW=0 H2K_EXTRA_CFLAGS=-Wno-unused-but-set-variable ARCHV=65 TARGET=opt
      "OMIT_OPT=dosched resched check_sanity"
      NULL_ANGEL_TRAP=1 H2K_LOAD_ADDR=0x51a00000
      H2K_GIT_COMMIT="0x${rev:0:8}" H2K_GIT_COMMIT_LONG="0x$rev" ELFCOPY="$objcopy")
make -C "$guest" "${opts[@]}" JFLAG="-j${H2_JOBS:-3}" all
install=$guest/artifacts/v65/opt
# The H2 linker script discards .note.gnu.build-id. Keep the packer's ID in rodata.
printf '.section .rodata,"a"\n.asciz "%s"\n' "$fp" >"$out/id.S"
hexagon-clang -mv65 -c "$out/id.S" -o "$out/id.o"
INSTALLPATH=$install/install KERNELPATH=$install/build/kernel \
    make -C "$guest/linux" "${opts[@]}" NO_LOAD=1 NO_PRINT=1 LINUX_LINK_ADDR=0x52000000 \
        LDFLAGS="-L$install/install/lib -moslib=h2 $out/id.o" loadlinux
cp "$guest/linux/loadlinux" "$out/loadlinux.elf"
grep -aFq "$fp" "$out/loadlinux.elf" || fail "missing build identifier in loadlinux"
