#!/bin/bash
# Creates patch files (no git needed) and mirrors the working trees into the
# project directory.
#   0001-win32-build-fixes.patch : pristine 4.4.1 tarball -> "orig" tree
#   0002-parallel-inc.patch      : "orig" tree -> "par" tree (our changes)
set -uo pipefail
PROJ=${PROJ:-$(cd "$(dirname "$0")/../.." && pwd)}
WORK=/c/dev/work
PRISTINE=/c/dev/work/pristine

if [ ! -d "$PRISTINE/claws-mail-4.4.1" ]; then
  mkdir -p "$PRISTINE"
  tar -C "$PRISTINE" -xf "$PROJ/src/claws-mail-4.4.1.tar.xz"
fi

mkdir -p "$PROJ/patches"
cd "$WORK"
diff -ruN -x '*.orig' -x '*.rej' "$PRISTINE/claws-mail-4.4.1/src" claws-mail-4.4.1-orig/src \
  | sed "s|$PRISTINE/claws-mail-4.4.1/|a/|; s|claws-mail-4.4.1-orig/|b/|" \
  > "$PROJ/patches/0001-win32-build-fixes.patch"
diff -ruN -x '*.orig' -x '*.rej' claws-mail-4.4.1-orig/src claws-mail-4.4.1-par/src \
  | sed "s|claws-mail-4.4.1-orig/|a/|; s|claws-mail-4.4.1-par/|b/|" \
  > "$PROJ/patches/0002-parallel-inc.patch"
wc -l "$PROJ"/patches/*.patch

# mirror modified source tree (sources only, no build output)
mkdir -p "$PROJ/src/claws-mail-4.4.1-par"
cp -ru claws-mail-4.4.1-par/. "$PROJ/src/claws-mail-4.4.1-par/"
echo "mirrored to $PROJ/src/claws-mail-4.4.1-par"
