#!/bin/bash
# Build Claws Mail for Windows (MSYS2 UCRT64).
#   bash build.sh <tree> [configure|make|install|all]
# tree: orig | par   -> source /c/dev/work/claws-mail-4.4.1-<tree>
# Objects go to the RAM disk (D:), install prefix to /c/dev/stage-<tree>.
set -euo pipefail
TREE=${1:-par}
STEP=${2:-all}
SRC=/c/dev/work/claws-mail-4.4.1-$TREE
BUILD=/d/claws-build-$TREE
PREFIX=/c/dev/stage-$TREE
JOBS=${JOBS:-4}
LOG=/d/claws-build-$TREE.log

export CCACHE_DIR=/c/dev/ccache
export CCACHE_CONFIGPATH=/c/dev/ccache/ccache.conf
export USERPROFILE=${USERPROFILE:-C:\\dev}
mkdir -p "$CCACHE_DIR"; touch "$CCACHE_CONFIGPATH"
export CC="ccache gcc" CXX="ccache g++"
export CFLAGS="-O2 -g0 -pipe -D_POSIX_THREAD_SAFE_FUNCTIONS -Wno-error=incompatible-pointer-types -Wno-error=int-conversion"
export CXXFLAGS="-O2 -g0 -pipe -D_POSIX_THREAD_SAFE_FUNCTIONS"

do_configure() {
  mkdir -p "$BUILD"
  cd "$BUILD"
  # MSYS2: libuuid etc. are static-only; without this libtool silently
  # builds every plugin as a static archive instead of a DLL
  lt_cv_deplibs_check_method=pass_all \
  "$SRC/configure" --prefix="$PREFIX" \
    --enable-pthread --enable-gnutls --enable-libetpan --enable-enchant \
    --enable-svg --enable-oauth2 --enable-ipv6 \
    --disable-dbus --disable-ldap --disable-jpilot --disable-networkmanager \
    --disable-startup-notification --disable-libsm --disable-manual \
    --disable-valgrind --disable-compface \
    --disable-acpi_notifier-plugin --disable-archive-plugin \
    --disable-bogofilter-plugin --disable-clamd-plugin --disable-dillo-plugin \
    --disable-fancy-plugin --disable-mailmbox-plugin --disable-newmail-plugin \
    --disable-perl-plugin --disable-python-plugin --disable-spamassassin-plugin \
    --disable-demo-plugin \
    --enable-address_keeper-plugin --enable-att_remover-plugin \
    --enable-attachwarner-plugin --enable-bsfilter-plugin \
    --enable-fetchinfo-plugin --enable-keyword_warner-plugin \
    --enable-libravatar-plugin --enable-litehtml_viewer-plugin \
    --enable-managesieve-plugin --enable-notification-plugin \
    --enable-pdf_viewer-plugin --enable-pgpcore-plugin --enable-pgpmime-plugin \
    --enable-pgpinline-plugin --enable-rssyl-plugin --enable-smime-plugin \
    --enable-spam_report-plugin --enable-tnef_parse-plugin \
    --enable-vcalendar-plugin
}

do_make()    { cd "$BUILD"; make -j"$JOBS" || make -j1; }
do_install() { cd "$BUILD"; rm -rf "$PREFIX"; make install-strip; }

{
  case "$STEP" in
    configure) do_configure ;;
    make)      do_make ;;
    install)   do_install ;;
    all)       [ -f "$BUILD/Makefile" ] || do_configure; do_make; do_install ;;
  esac
} 2>&1 | tee "$LOG"
exit "${PIPESTATUS[0]}"
