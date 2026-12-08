#!/bin/bash
# Builds libetpan and ytnef (not packaged for UCRT64) into /ucrt64.
# Run from an MSYS2 UCRT64 shell:  bash windows/scripts/build-deps.sh
set -euo pipefail
DEPS=/c/dev/deps
JOBS=${JOBS:-4}

build_libetpan() {
  cd "$DEPS/libetpan-1.9.4"
  [ -x configure ] || NOCONFIGURE=1 ./autogen.sh
  CFLAGS="-O2 -Wno-error=int-conversion -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration" \
  ./configure --prefix=/ucrt64 --with-gnutls --without-openssl \
              --disable-static --enable-shared --disable-db
  # library only; the bundled test/sample programs don't build on Windows
  sed -i 's/^SUBDIRS = .*/SUBDIRS = include src/' Makefile || true
  make -j"$JOBS"
  make install
}

build_ytnef() {
  cd "$DEPS/ytnef-2.1.2"
  [ -x configure ] || autoreconf -fi
  ./configure --prefix=/ucrt64 --disable-static --enable-shared
  make -j"$JOBS" -C lib
  make -C lib install
}

case "${1:-all}" in
  libetpan) build_libetpan ;;
  ytnef)    build_ytnef ;;
  all)      build_libetpan; build_ytnef ;;
esac
echo "deps done"
