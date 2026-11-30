# syntax=docker/dockerfile:1
#
# CueCut CLI image (v0.1 housekeeping; published to ghcr.io by CI on a v* tag).
#
#   docker build -t cuecut .
#   docker run --rm cuecut --help                # the entrypoint is `cuecut`
#   docker run --rm cuecut validate /fixtures/sample.json /fixtures/sample-schedule.json
#   docker run --rm cuecut show /fixtures/sample-schedule.json --instance /fixtures/sample.json
#
# Stage 1 builds the CLI with the `release` CMake preset, with the dependencies pinned in
# vcpkg.json. Stage 2 is `scratch`: the final image holds the one binary and tests/fixtures
# (at /fixtures), nothing else (no shell, no package manager).
#
# Apple-silicon / arm64 hosts: vcpkg's bootstrap needs a different setup there, so build for
# amd64:   docker build --platform linux/amd64 -t cuecut .

# ---- Stage 1: build ----------------------------------------------------------------------
# Ubuntu 24.04 is what CI builds on (ubuntu-24.04), so the compiler and CMake match.
FROM ubuntu:24.04 AS build

ENV DEBIAN_FRONTEND=noninteractive \
    VCPKG_ROOT=/opt/vcpkg \
    VCPKG_DISABLE_METRICS=1

# vcpkg needs git, curl, zip, unzip, tar and pkg-config; the build needs a C++20 compiler,
# CMake >= 3.25 (24.04 ships 3.28) and make.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential ca-certificates cmake curl git pkg-config tar unzip zip \
    && rm -rf /var/lib/apt/lists/*

# vcpkg at the exact baseline commit named in vcpkg.json, so there is one place to change it.
COPY vcpkg.json /src/vcpkg.json
RUN baseline="$(sed -n 's/.*"builtin-baseline"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{40\}\)".*/\1/p' /src/vcpkg.json)" \
    && test -n "$baseline" \
    && git clone https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT" \
    && git -C "$VCPKG_ROOT" checkout "$baseline" \
    && "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics

# Dependencies in their own layer: it is rebuilt only when vcpkg.json changes, not on every
# source edit. The default binary cache (~/.cache/vcpkg) lets the CMake configure below reuse
# these packages instead of compiling them again.
WORKDIR /src
RUN "$VCPKG_ROOT/vcpkg" install --triplet x64-linux

COPY CMakeLists.txt CMakePresets.json ./
COPY engine engine
COPY importer importer
COPY api api
COPY cli cli
COPY tests tests

# `-static` (linker flag only, so nothing in CMakeLists.txt changes) makes the binary
# self-contained, which is what lets the final image be `scratch`. Only the CLI is built: the
# target is `cuecut_cli`, the file it writes is `cuecut` (cli/CMakeLists.txt, OUTPUT_NAME).
RUN cmake --preset release -DCMAKE_EXE_LINKER_FLAGS=-static \
    && cmake --build --preset release --target cuecut_cli \
    && strip -o /cuecut build/release/cli/cuecut

# ---- Stage 2: runtime --------------------------------------------------------------------
FROM scratch AS runtime

COPY --from=build /cuecut /usr/local/bin/cuecut
COPY tests/fixtures /fixtures

# Numeric id: `scratch` has no /etc/passwd, so a user name would not resolve.
USER 65534:65534
ENTRYPOINT ["/usr/local/bin/cuecut"]
