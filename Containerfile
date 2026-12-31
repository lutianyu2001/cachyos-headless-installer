# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds cachyos-headless-installer as one static program, which runs on any x86_64 Linux system:
#   podman build --output <DIR> .
# leaves it in <DIR> (with Docker: `docker build -f Containerfile --output <DIR> .`). Its tests:
#   podman build --target test .
FROM docker.io/library/alpine:edge AS build
RUN apk add --no-cache build-base cmake ninja git linux-headers pkgconf openssl-dev openssl-libs-static cargo
COPY . /src
RUN git config --global --add safe.directory /src \
 && cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS='-O2 -DNDEBUG' \
      -DCOS_BUILD_STATIC=ON -DENABLE_DEVENV=OFF \
 && cmake --build /build --target cachyos-installer \
 && strip /build/cachyos-headless-installer

# The program as built above, with its tests. Some of them call tools by their path in /usr/bin and read the time
# zones, which Alpine keeps in /bin and in a package of their own.
FROM build AS test
RUN apk add --no-cache tzdata \
 && for tool in /bin/*; do [ -e "/usr/bin/${tool##*/}" ] || ln -s "$tool" /usr/bin/; done \
 && cmake -S /src -B /build -DCOS_INSTALLER_BUILD_TESTS=ON \
 && cmake --build /build \
 && ctest --test-dir /build --output-on-failure

FROM scratch
COPY --from=build /build/cachyos-headless-installer /
