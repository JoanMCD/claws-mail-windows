#!/bin/bash
# Creates a portable Claws Mail folder (layout like the official Windows installer):
#   bash dist.sh <tree> [outdir]
# Binaries/DLLs come from the UCRT64 build; data-only files (GTK settings,
# themes, hunspell dictionaries, CA bundle) are taken from the official 4.4.0
# install (set OFFICIAL=...) so look & feel stay identical.
set -euo pipefail
TREE=${1:-par}
OUT=${2:-/c/dev/dist-$TREE}
PREFIX=/c/dev/stage-$TREE
OFFICIAL=${OFFICIAL:-"/c/Program Files/Claws Mail"}
U=/ucrt64

rm -rf "$OUT"
mkdir -p "$OUT/lib/claws-mail" "$OUT/share/locale" "$OUT/share/glib-2.0/schemas" "$OUT/share/icons"

cp "$PREFIX/bin/claws-mail.exe" "$OUT/"
cp -r "$PREFIX/lib/claws-mail/plugins" "$OUT/lib/claws-mail/"
find "$OUT/lib/claws-mail/plugins" -name '*.la' -delete
[ -d "$PREFIX/share/claws-mail" ] && cp -r "$PREFIX/share/claws-mail" "$OUT/share/"

# helpers glib/gtk need at runtime
for e in gspawn-win64-helper.exe gspawn-win64-helper-console.exe gdbus.exe \
         gdk-pixbuf-query-loaders.exe gtk-update-icon-cache.exe glib-compile-schemas.exe \
         gpgme-w32spawn.exe; do
  [ -f "$U/bin/$e" ] && cp "$U/bin/$e" "$OUT/"
done

# enchant / sasl / gdk-pixbuf modules
cp -r "$U/lib/enchant-2" "$OUT/lib/" 2>/dev/null || true
cp -r "$U/lib/sasl2" "$OUT/lib/" 2>/dev/null || true
if [ -d "$U/lib/gdk-pixbuf-2.0" ]; then
  cp -r "$U/lib/gdk-pixbuf-2.0" "$OUT/lib/"
  find "$OUT/lib" \( -name '*.a' -o -name '*.la' \) -delete
fi

# collect DLL dependencies recursively (only those from /ucrt64)
collect() {
  ldd "$1" 2>/dev/null | awk '/\/ucrt64\//{print $3}' | sort -u
}
todo=$(ls "$OUT"/*.exe; find "$OUT/lib" -name '*.dll')
seen=""
while [ -n "$todo" ]; do
  next=""
  for f in $todo; do
    for d in $(collect "$f"); do
      b=$(basename "$d")
      case " $seen " in *" $b "*) continue ;; esac
      seen="$seen $b"
      cp -u "$d" "$OUT/"
      next="$next $OUT/$b"
    done
  done
  todo=$next
done

# schemas, icons, locale (de + en only to keep it small)
cp "$U/share/glib-2.0/schemas/"*.xml "$OUT/share/glib-2.0/schemas/" 2>/dev/null || true
"$U/bin/glib-compile-schemas.exe" "$OUT/share/glib-2.0/schemas"
cp -r "$U/share/icons/Adwaita" "$U/share/icons/hicolor" "$OUT/share/icons/"
for l in de en_GB; do
  mkdir -p "$OUT/share/locale/$l/LC_MESSAGES"
  cp "$PREFIX/share/locale/$l/LC_MESSAGES/"*.mo "$OUT/share/locale/$l/LC_MESSAGES/" 2>/dev/null || true
  for m in gtk30 gtk30-properties glib20 gdk-pixbuf; do
    [ -f "$U/share/locale/$l/LC_MESSAGES/$m.mo" ] && cp "$U/share/locale/$l/LC_MESSAGES/$m.mo" "$OUT/share/locale/$l/LC_MESSAGES/"
  done
done

# German translation compiled fresh from our po file (out-of-tree builds
# do not regenerate the .gmo when de.po changes)
SRCTREE=/c/dev/work/claws-mail-4.4.1-$TREE
if [ -f "$SRCTREE/po/de.po" ]; then
  msgfmt -o "$OUT/share/locale/de/LC_MESSAGES/claws-mail.mo" "$SRCTREE/po/de.po"
fi

# data-only files from the official install
if [ -d "$OFFICIAL" ]; then
  cp -r "$OFFICIAL/etc" "$OUT/"
  cp -r "$OFFICIAL/share/themes" "$OFFICIAL/share/hunspell" "$OUT/share/" 2>/dev/null || true
  mkdir -p "$OUT/share/claws-mail" "$OUT/share/enchant-2"
  cp "$OFFICIAL/share/claws-mail/ca-certificates.crt" "$OUT/share/claws-mail/" 2>/dev/null || true
  cp "$OFFICIAL/share/enchant-2/enchant.ordering" "$OUT/share/enchant-2/" 2>/dev/null || true
fi

if [ -f "$OUT/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache" ]; then
  (cd "$OUT" && GDK_PIXBUF_MODULEDIR=lib/gdk-pixbuf-2.0/2.10.0/loaders \
     ./gdk-pixbuf-query-loaders.exe > lib/gdk-pixbuf-2.0/2.10.0/loaders.cache) || true
fi

printf 'claws-mail\n4.4.1-%s\n' "$TREE" > "$OUT/VERSION"
du -sh "$OUT"
ls "$OUT"/*.dll | wc -l
