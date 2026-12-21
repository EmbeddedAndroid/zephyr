#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu
out=${1:?Zephyr build directory}
fp=$(sed -n 's/^CONFIG_QRB2210_ADSP_BUILD_ID="\([A-Za-z0-9_-]*\)"/\1/p' "$out/zephyr/.config")
[[ $fp =~ ^[A-Za-z0-9_][A-Za-z0-9_-]{0,62}$ && $fp != unversioned ]]
tc=${HEXAGON_TOOLCHAIN_PATH:?}/bin

# The PAS image must cover the shared memory window.
printf '.section .fp,"a"\n.asciz "%s"\n' "$fp" >"$out/span.S"
"$tc/clang" --target=hexagon -mv66 -c "$out/span.S" -o "$out/span.o"
cat >"$out/span.ld" <<'LDS'
SECTIONS {
    .fp 0x53400000 : { *(.fp) }
    .span 0x53400100 (NOLOAD) : { . = . + 0x1fdf00; }
}
LDS
"$tc/ld.lld" -e 0 -T "$out/span.ld" "$out/span.o" -o "$out/span.elf"
