#!/bin/sh
# Builds the program for the deck in the SDK container (glibc 2.27; the deck has 2.29). X11's headers are in third_party/ (from Homebrew);
# its library is the deck's own, named at link time by a stub.
# OUT=path (inside this folder) builds somewhere else than assets/nextscreen.
set -e
cd "$(dirname "$0")"
# A dedicated test build only. Keep both binaries out of the release assets.
if [ "${TEST_DAY:-0}" = 1 ]; then OUT=${OUT:-out/test-day/nextscreen}; fi
if [ "${FILM:-0}" = 1 ]; then OUT=${OUT:-out/film/deck/nextscreen}; fi
if [ "${STUTTER_TEST:-0}" = 1 ]; then OUT=out/stutter-test/nextscreen; fi
OUT=${OUT:-assets/nextscreen}
# WAVE_PHRASES=0 excludes the locally trained weights and inference. The public copy has no weights: there 0 is the default.
if [ -f prog/astra_weights.h ] && [ -f prog/phrases_wave_weights.h ]; then : "${WAVE_PHRASES:=1}"; else : "${WAVE_PHRASES:=0}"; fi
case $WAVE_PHRASES in 0|1) ;; *) echo "WAVE_PHRASES must be 0 or 1" >&2; exit 2 ;; esac
export WAVE_PHRASES
mkdir -p "$(dirname "$OUT")"
docker run --rm --network=none --pull=never -e TEST_DAY="${TEST_DAY:-0}" -e WAVE_PHRASES -e STUTTER_TEST="${STUTTER_TEST:-0}" -e OUT="$OUT" -e FILM="${FILM:-0}" ${SOURCE_DATE_EPOCH:+-e SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH"} --platform=linux/arm64 -v "$PWD:/w" -v "$PWD/deps/az-mods-sdk/include:/sdk/include:ro" -w /w az-mods-sdk:1 sh -ec '
  mkdir -p /tmp/s && cd /tmp/s
  for f in XInitThreads XOpenDisplay XSetErrorHandler XCreateWindow XInternAtom XChangeProperty XStoreName XMapWindow XSync XVisualIDFromVisual XPending XNextEvent XCreateGC XCreateImage XPutImage XFlush XMoveWindow XMoveResizeWindow XConfigureWindow XMapRaised XLowerWindow XUnmapWindow XCreatePixmap XSetWindowBackgroundPixmap XFreeGC XFreePixmap XClearWindow XClearArea XCopyArea XSetForeground XFillRectangle XFree XGrabServer XUngrabServer XQueryTree XGetGeometry XGetWindowAttributes XSelectInput XDestroyWindow XResizeWindow; do echo "void $f(void){}"; done > x.c
  gcc -shared -fPIC -Wl,-soname,libX11.so.6 -o libX11.so x.c
  cd /w
  extra=""
  if [ "$FILM" != 1 ] && [ "$STUTTER_TEST" != 1 ] && [ "$TEST_DAY" != 1 ]; then extra="-DNS_RELEASE"; fi
  if [ "$FILM" = 1 ]; then
    extra="-DNS_FILM prog/film.c prog/film_input.c"
    make FILM=1 OUT="$(dirname "$OUT")" AZ_SDK_INCLUDE=/sdk/include all
    strip "$(dirname "$OUT")/next-screen.so"
    gcc -std=gnu11 -O2 -Wall -Wextra -DNS_FILM -Iprog -I. -I/sdk/include -o "$(dirname "$OUT")/film-send" tools/film/send.c
    strip "$(dirname "$OUT")/film-send"
  fi
  if [ "$STUTTER_TEST" = 1 ]; then extra="$extra -DNS_STUTTER_TEST"; fi
  gcc -std=gnu11 -DNS_DECK_FONT -DNS_WAVE_PHRASES="$WAVE_PHRASES" -O2 -Wall -Wextra -Wno-missing-field-initializers -Ithird_party -Iprog -I. -I/sdk/include -o "$OUT" prog/main.c prog/deck_font.c $extra prog/view.c prog/scene.c prog/ptrack.c prog/phrase.c prog/ringmodel.c prog/anlz.c prog/anlz_index.c prog/fx_decode.c prog/cards.c prog/pdb.c prog/usbport.c prog/phase.c prog/browse.c prog/brmodel.c prog/brrun.c prog/press.c prog/info.c prog/inrun.c prog/msgrun.c prog/top.c prog/toprun.c prog/stage.c prog/stagerun.c prog/jpeg.c erp.c -L/tmp/s -lX11 -ldl -lm -lpthread
  strip "$OUT"
  if [ "$extra" = "-DNS_RELEASE" ]; then
    if LC_ALL=C grep -aEq "next-screen[.](next|ask|opt|stem-)|NS_NEXT_RUNS|NS_NO_SHM" "$OUT"; then
      echo "Release contains test controls" >&2
      exit 1
    fi
  fi
  objdump -T "$OUT" | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1; objdump -p "$OUT" | grep NEEDED'
chmod 755 "$OUT"
