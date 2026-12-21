#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -eu

: "${H2_SRC:?set H2_SRC to the Qualcomm H2 checkout}"
: "${H2_TOOLS:?set H2_TOOLS to the Hexagon Tools directory}"
support=$(dirname "$(realpath "$0")")
out=$(realpath -e "${1:?Zephyr build directory}")
src=$(realpath -e "$H2_SRC")
tools=$(realpath -e "$H2_TOOLS")

docker build --platform linux/amd64 --build-arg http_proxy --build-arg https_proxy \
    -t uno-q-h2 "$support/../doc"
docker run --rm --platform linux/amd64 \
    -v "$src:/src:ro" -v "$tools:/tools:ro" -v "$support:/support:ro" -v "$out:/out" \
    -e H2_SRC=/src -e H2_TOOLS=/tools -e H2_JOBS \
    -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e GIT_CONFIG_VALUE_0=/src \
    uno-q-h2 bash /support/prepare.sh /out
