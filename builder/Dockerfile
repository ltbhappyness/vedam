# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.

# Image name: vedam-build-container
# The image holds the build tools only. It does not copy a toolchain.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        cmake \
        ninja-build \
        python3 \
        pkg-config \
        build-essential \
        ccache \
        dpkg-dev \
    && rm -rf /var/lib/apt/lists/*
