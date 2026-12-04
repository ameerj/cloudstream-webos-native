#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Closing TLS sockets under a read in another thread, on a plugin runtime dist (docs/runtime/tls.md).
# Inside alpine:edge, with a dist for this machine's architecture:
#   docker run --rm -v <project>:/p alpine:edge sh /p/runtime-tests/tls-close/run.sh [<dist> [<rounds>]]
#       <dist> default /p/runtime/dist/runtime-x86_64 (runtime/make_dist.py <rootfs> x86_64 <dist>); <rounds> default 5
#       STRESS_ARGS: extra TlsCloseStress arguments, e.g. "8 10" (threads, connections each) or "--no-wrapper"
# Started as the app starts it (runtime_launcher.cpp), with the dist's boot image when it has one (AOT.json).
# Each round is one runtime process per mode: "socket" (16 threads x 40 TLS sockets, each closed by another
# thread 0-20 ms into a slow 64 MiB body), "okhttp" (CloudStream's OkHttp, 16 x 20 responses closed unread:
# OkHttp discards the body for 100 ms, then its watchdog thread closes the socket under the read) and "url"
# (the same through HttpsURLConnection and the runtime's default socket factory). A round passes when the
# process exits 0; the runtime used to die with SIGSEGV in wolfSSL_read.
set -eu
T=$(cd "$(dirname "$0")" && pwd)
D=$(cd "${1:-/p/runtime/dist/runtime-x86_64}" && pwd)
ROUNDS=${2:-5}
LOADER=$(cd "$D/lib" && ls ld-musl-*.so.1)
case $LOADER in ld-musl-aarch64.so.1) ARCH=aarch64;; ld-musl-x86_64.so.1) ARCH=x86_64;; *) ARCH=arm;; esac
if [ "$(uname -m)" != "$ARCH" ]; then
    # Tried: under qemu's user mode ART dies at start in most runs, with or without the change under test.
    echo "run.sh: a $ARCH dist runs on its own machine only (this is $(uname -m))" >&2
    exit 2
fi

apk add -q openjdk17-jdk python3 openssl curl >/dev/null 2>&1
R8=8.5.35
curl -sfL -o /tmp/r8.jar https://dl.google.com/android/maven2/com/android/tools/r8/$R8/r8-$R8.jar
echo "4733945987ee0a840fafc34080b135259e01678412e07212b23f706334290294  /tmp/r8.jar" | sha256sum -c - >/dev/null
mkdir -p /tmp/c /tmp/d /tmp/s
javac -nowarn --release 8 -d /tmp/c "$T/TlsCloseStress.java"
java -cp /tmp/r8.jar com.android.tools.r8.D8 --min-api 26 --lib /usr/lib/jvm/java-17-openjdk --output /tmp/d /tmp/c/*.class
openssl req -x509 -newkey rsa:2048 -nodes -subj /CN=localhost -addext subjectAltName=DNS:localhost,IP:127.0.0.1 \
    -days 2 -keyout /tmp/s/key.pem -out /tmp/s/cert.pem 2>/dev/null
# The runtime's trust store plus the test server's certificate, for the default socket factory ("url").
cp "$D/trust/cacerts" /tmp/s/trust
chmod u+w /tmp/s/trust
keytool -importcert -noprompt -keystore /tmp/s/trust -storepass changeit -alias tls-close -file /tmp/s/cert.pem \
    >/dev/null 2>&1
python3 "$T/slow_tls_server.py" 8443 /tmp/s/cert.pem /tmp/s/key.pem &
sleep 1

RT=$D
OPTS="-Xnoimage-dex2oat -Xcompiler-option --compiler-filter=verify"
if [ -f "$D/AOT.json" ]; then
    # The image only fits under the path it was compiled for: link it there, as the app does.
    RT=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["stable_path"])' "$D/AOT.json")
    mkdir -p "$(dirname "$RT")"
    ln -sfn "$D" "$RT"
    OPTS="$OPTS $(python3 -c 'import json,sys; a=json.load(open(sys.argv[1])); r=sys.argv[2]
print("-Ximage:%s/%s -Xbootclasspath:%s" % (r, a["image"], ":".join(r + "/" + j for j in a["bootclasspath"])))' \
        "$D/AOT.json" "$RT")"
fi
PRELOAD=
if [ -f "$D/lib/low4g.so" ]; then PRELOAD="--preload $RT/lib/low4g.so"; fi
LIBS=$RT/usr/lib:$RT/usr/lib/art:$RT/usr/lib/java/dex/art/natives:$RT/lib
mkdir -p /tmp/art /tmp/home
rt() {
    # shellcheck disable=SC2086
    env -i PATH="$RT/bin" ANDROID_DATA=/tmp/art HOME=/tmp/home ICU_DATA="$RT/usr/share/icu/$(cat "$D/ICU_VERSION")" \
        "$RT/lib/$LOADER" --library-path "$LIBS" $PRELOAD "$RT/usr/bin/dalvikvm" -Xmx256m $OPTS \
        -Djavax.net.ssl.trustStore=/tmp/s/trust -Djava.library.path="$RT/usr/lib/java/dex/art/natives" \
        -cp "/tmp/d/classes.dex:$RT/csweb/csweb-host.dex:$RT/csweb/cloudstream.jar" TlsCloseStress "$@"
}

IMAGE=
if [ -f "$D/AOT.json" ]; then IMAGE=" with its boot image"; fi
echo "tls-close: $D$IMAGE, $ROUNDS rounds"
pass=0 fail=0
for i in $(seq "$ROUNDS"); do
    for mode in socket okhttp url; do
        # shellcheck disable=SC2086
        if rt "$mode" 8443 ${STRESS_ARGS:-} > /tmp/out.txt 2> /tmp/err.txt; then
            pass=$((pass + 1))
            echo "round $i $mode: ok: $(tail -1 /tmp/out.txt)"
        else
            rc=$?
            fail=$((fail + 1))
            echo "round $i $mode: FAILED, exit status $rc"
            if grep -qE 'Fatal signal' /tmp/err.txt; then
                grep -E 'Fatal signal|Thread:|#0[0-3] pc|Abort message' /tmp/err.txt | head -8
            else
                tail -5 /tmp/err.txt
            fi
        fi
    done
done
echo "tls-close: $pass passed, $fail failed"
[ "$fail" = 0 ]
