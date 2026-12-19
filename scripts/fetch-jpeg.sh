#!/bin/sh
# Refresh the vendored libjpeg-turbo C-only decoder sources (pinned SHA-256).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
CACHE="$ROOT/.toolchain/libjpeg-turbo-3.2.2.tar.gz"
DEST="$ROOT/third_party/libjpeg-turbo"
URL="https://github.com/libjpeg-turbo/libjpeg-turbo/archive/refs/tags/3.2.2.tar.gz"
SHA256="4472c52069c5e42ceb073ecf56cfb88c832227c7e04a6d2b53fe32cd47c7e4d9"

mkdir -p "$ROOT/.toolchain"
if [ ! -f "$CACHE" ]; then
    echo "downloading libjpeg-turbo 3.2.2"
    curl -fL --retry 3 -o "$CACHE" "$URL"
fi
echo "$SHA256  $CACHE" | sha256sum -c -

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
tar -xzf "$CACHE" -C "$TMP"
SRC="$TMP/libjpeg-turbo-3.2.2"
rm -rf "$DEST/src"
mkdir -p "$DEST/src/wrapper"
cp "$SRC/LICENSE.md" "$SRC/README.ijg" "$SRC/README.md" "$DEST/"
cp "$SRC"/src/*.h "$DEST/src/"
for f in jaricom.c jcomapi.c jdapimin.c jdapistd.c jdarith.c jdatasrc.c \
         jdcoefct.c jdcol565.c jdcolext.c jdcolor.c jddctmgr.c jddiffct.c \
         jdhuff.c jdicc.c jdinput.c jdlhuff.c jdlossls.c jdmainct.c jdmarker.c \
         jdmaster.c jdmerge.c jdmrg565.c jdmrgext.c jdphuff.c jdpostct.c \
         jdsample.c jdtrans.c jerror.c jidctflt.c jidctfst.c jidctint.c \
         jidctred.c jmemmgr.c jpeg_nbits.c jquant1.c jquant2.c jstdhuff.c \
         jutils.c; do
    cp "$SRC/src/$f" "$DEST/src/"
done
for prefix in jdapistd jdcoefct jdcolor jddctmgr jddiffct jdlossls \
              jdmainct jdmerge jdpostct jdsample jidctflt jidctfst \
              jidctint jidctred jquant1 jquant2 jutils; do
    for f in "$SRC/src/wrapper/$prefix-"*.c; do
        [ -f "$f" ] && cp "$f" "$DEST/src/wrapper/"
    done
done

cat > "$DEST/src/jconfig.h" <<'EOF_HDR'
/* Generated from libjpeg-turbo 3.2.2 jconfig.h.in for NaviNet. */
#define JPEG_LIB_VERSION  62

#define LIBJPEG_TURBO_VERSION  "3.2.2"
#define LIBJPEG_TURBO_VERSION_NUMBER  3002002

#define C_ARITH_CODING_SUPPORTED 1
#define D_ARITH_CODING_SUPPORTED 1
#define MEM_SRCDST_SUPPORTED 1

#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE  8
#endif
EOF_HDR

cat > "$DEST/src/jconfigint.h" <<'EOF_HDR'
/* Generated from libjpeg-turbo 3.2.2 jconfigint.h.in for NaviNet. */
#define BUILD  "1"

#define HIDDEN
#undef inline
#define INLINE  __inline__ __attribute__((always_inline))
#define THREAD_LOCAL  __thread
#define PACKAGE_NAME  "libjpeg-turbo"
#define VERSION  "3.2.2"

#if defined(__SIZEOF_SIZE_T__) && __SIZEOF_SIZE_T__ == 8
#define SIZEOF_SIZE_T  8
#else
#define SIZEOF_SIZE_T  4
#endif

#define HAVE_BUILTIN_CTZL 1
#define FALLTHROUGH  __attribute__((fallthrough));
#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE  8
#endif
#define D_ARITH_CODING_SUPPORTED 1
#undef WITH_SIMD
#undef WITH_SIMDE
#undef WITH_PROFILE
EOF_HDR

cat > "$DEST/src/jversion.h" <<'EOF_HDR'
/* Generated from libjpeg-turbo 3.2.2 jversion.h.in for NaviNet. */
#if JPEG_LIB_VERSION >= 80
#define JVERSION  "8d  15-Jan-2012"
#elif JPEG_LIB_VERSION >= 70
#define JVERSION  "7  27-Jun-2009"
#else
#define JVERSION  "6b  27-Mar-1998"
#endif
#define JCOPYRIGHT  "Copyright (C) 2026 The libjpeg-turbo Project and many others"
EOF_HDR

echo "updated $DEST"
