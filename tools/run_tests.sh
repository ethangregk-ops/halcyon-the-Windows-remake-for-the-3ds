#!/bin/sh
# Builds Halcyon's host-side test drivers and runs every automated test.
# The TUN tests need root (they create the htun0 interface).
cd "$(dirname "$0")/.." || exit 1
make -s build/font_data.c build/webjs_page.c build/sim/qjs_quickjs.o build/sim/qjs_dtoa.o build/sim/qjs_cutils.o build/sim/qjs_libregexp.o build/sim/qjs_libunicode.o >/dev/null
C="gcc -O2 -funsigned-char -Wno-misleading-indentation -fno-builtin -Isrc/common"
G="src/common/crypto.c src/common/gfx.c src/common/text.c build/font_data.c"
PK="src/common/x509.c src/common/pk.c src/common/roots.c src/common/inflate.c"
mkdir -p build/sim
$C -o build/sim/cryptotest sim/cryptotest.c $G || exit 1
$C -o build/sim/texttest sim/texttest.c $G || exit 1
$C -o build/sim/pktest sim/pktest.c src/common/pk.c $G || exit 1
$C -o build/sim/x509test sim/x509test.c $PK $G || exit 1
$C -Wno-format-overflow -o build/sim/htmltest sim/htmltest.c src/common/html.c $G || exit 1
$C -o build/sim/inflatetest sim/inflatetest.c src/common/inflate.c $G || exit 1
$C -o build/sim/imagetest sim/imagetest.c src/common/image.c src/common/svg.c src/common/html.c src/common/webp.c src/common/inflate.c $G || exit 1
$C -o build/sim/fattest sim/fattest.c src/common/fat.c $G || exit 1
$C -o build/sim/aactest sim/aactest.c src/common/aac.c $G || exit 1
$C -o build/sim/chesstest sim/chesstest.c $G || exit 1
$C -o build/sim/wpatest sim/wpatest.c src/common/wpa.c $G || exit 1
$C -o build/sim/nettest sim/nettest.c src/common/net.c src/common/tls.c $PK $G || exit 1
$C -o build/sim/sparktest sim/sparktest.c src/common/spark.c src/common/flv.c src/common/mp3.c $G || exit 1
$C -o build/sim/jstest sim/jstest.c src/common/js.c $G || exit 1
$C -o build/sim/webjstest sim/webjstest.c src/common/webjs.c build/webjs_page.c build/sim/qjs_*.o src/common/html.c $G -lm || exit 1
$C -o build/sim/domtest sim/domtest.c src/common/dom.c src/common/css.c src/common/html.c $G || exit 1
$C -o build/sim/mp4test sim/mp4test.c src/common/mp4.c src/common/h264.c $G || exit 1
$C -no-pie -Wl,--unresolved-symbols=ignore-all -o build/sim/youtubetest sim/youtubetest.c $G || exit 1
$C -o build/sim/abacustest sim/abacustest.c src/common/abacus.c $G || exit 1
$C -o build/sim/tuntest sim/tuntest.c src/common/net.c src/common/tls.c src/common/mail.c $PK $G || exit 1
fails=0
t() { name=$1; shift; out=$("$@" 2>&1); rc=$?; last=$(printf '%s\n' "$out" | grep -v -i warn | tail -1)
      if [ $rc -eq 0 ] && ! printf '%s\n' "$out" | grep -q -E "FAIL"; then echo "ok    $name: $last"; else echo "FAIL  $name"; printf '%s\n' "$out" | grep FAIL | head -5; fails=$((fails+1)); fi; }
t crypto     ./build/sim/cryptotest
t html       ./build/sim/htmltest
t text       ./build/sim/texttest
t pk         python3 tools/test_pk.py build/sim/pktest
t x509       python3 tools/test_x509.py
t inflate    python3 tools/test_inflate.py build/sim/inflatetest
t image      python3 tools/test_image.py build/sim/imagetest
t fat        python3 tools/test_fat.py build/sim/fattest
t aac        python3 tools/test_aac.py build/sim/aactest
t chess      ./build/sim/chesstest
t wpa        python3 tools/test_wpa_ap.py build/sim/wpatest
t net        python3 tools/test_net_router.py build/sim/nettest
t abacus     ./build/sim/abacustest
t js         ./build/sim/jstest tools/js_tests.txt
t webjs      ./build/sim/webjstest
t dom        ./build/sim/domtest
t video      python3 tools/test_video.py build/sim/sparktest
t mp4        python3 tools/test_mp4.py build/sim/mp4test
t youtube    ./build/sim/youtubetest
t tcp        python3 tools/test_tcp_tun.py build/sim/tuntest
t tls        python3 tools/test_tls_tun.py build/sim/tuntest
t pop        python3 tools/test_pop_tun.py build/sim/tuntest
echo "$fails suite(s) failed"; [ $fails -eq 0 ]
