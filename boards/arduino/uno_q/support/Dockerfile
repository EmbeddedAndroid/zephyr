# SPDX-License-Identifier: Apache-2.0
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends make gcc g++ git perl python3 file bc patch xz-utils libncurses6 libtinfo6 && apt-get clean
WORKDIR /w
RUN ln -s libncurses.so.6 /usr/lib/x86_64-linux-gnu/libncurses.so.5 \
    && ln -s libtinfo.so.6 /usr/lib/x86_64-linux-gnu/libtinfo.so.5
