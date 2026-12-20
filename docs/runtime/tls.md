# TLS in the plugin runtime

Status 2026-12-04.

## How plugins reach HTTPS

CloudStream's HTTP client (OkHttp inside `cloudstream.jar`) runs on ART's libcore, whose JSSE provider in
this runtime is wolfSSL JNI (`wolfssljni-hostdex.jar` + `libwolfssljni.so` → `libwolfssl.so.46`, Alpine
packages). Trust anchors: `trust/cacerts`, from Alpine's `ca-certificates` (Mozilla). Certificate,
date and host name checks are on; the runtime never disables verification.

## The archive.org failure and the fix

archive.org (and the LibriVox and InternetArchive plugins that use it) failed every handshake with
`SSLHandshakeException: ASN parsing error, invalid input (-140)`. Cause, reproduced with a plain C
wolfSSL client (`evidence/runtime-host/tls/20261019-wolfssl-allow-0-serial.txt`): archive.org sends,
after a chain that verifies through "Go Daddy Root Certificate Authority - G2" (in the trust store), the
2004 self-signed "Go Daddy Class 2 Certification Authority" root, whose serial number is 0. RFC 5280
requires positive serials and wolfSSL's strict ASN.1 code rejects a zero serial in a peer's chain as a
parse error, which ends the handshake before an alternative path is considered. OpenSSL and Android's
Conscrypt accept the chain.

`runtime/native/build-wolfssl.sh` rebuilds the same wolfSSL version with Alpine's configuration for the
JNI variant plus one define, `WOLFSSL_ASN_ALLOW_0_SERIAL` ("allow a length=1, but zero value serial
number", wolfcrypt/src/asn.c). It changes parsing only: signatures, validity dates, host names and the
trust anchors are checked as before (expired, self-signed and wrong-host test sites are still refused,
on x86_64 and on aarch64 under qemu). The library exports the same 3194 symbols as Alpine's and needs
only libc. `runtime/make_dist.py` puts it in place of Alpine's `libwolfssl.so.46` (as it does for the
EGL stub) and refuses to build a dist without it.

Build order: `runtime/make-rootfs.sh` → `runtime/native/build-native.sh` → `runtime/native/build-wolfssl.sh`
→ `runtime/make_dist.py` → `runtime/make-aot.sh` → `make_dist.py --manifest`.

Licence: wolfSSL is GPL-3.0-or-later (or commercial); the app is GPL-3.0-or-later. The source is the
upstream release tarball, fetched by URL and checked against Alpine's SHA-512.

## Evidence

Host: InternetArchive search through the runtime service now returns 26 results in 1.3 s
(evidence file above). TV: not yet run with this library.

## Concurrent handshakes and the client session cache (2026-11-09)

Seen on the TV: CineVood's home page failed with `SSLPeerUnverifiedException: Hostname cinevood.net not
verified (no certificates)` while the site answered normally from a PC. Reproduced on the host runtime
(x86_64) with a probe of our own, no plugin code: N threads open TLS connections to one host at once through
one SSLContext (as OkHttp's fast fallback and plugins' parallel requests do).

| wolfJSSE client session cache | concurrent handshakes with peer certificates |
|---|---|
| default (size 10), cinevood.net / github.com | 12 / 36 and 10 / 36; the rest had none, some failed "Object has been freed" |
| size 0 | 36 / 36 (cinevood.net, github.com; twice each) |

Sequential reconnects resume sessions correctly (peer certificates present). wolfJSSE has no property for
the cache, and OkHttp creates an SSLContext per client, so `org.csweb.compat.TlsSessions` (installed first
thing by `Main.initApp`) places a provider before wolfJSSE that hands out wolfJSSE's own SSLContexts with
the client session cache size set to 0. Each handshake is then a full one (one more round trip per new
connection; OkHttp's connection pool still reuses connections). Protocols, cipher suites and certificate
checks are wolfJSSE's: with the wrapper, expired.badssl.com and self-signed.badssl.com are still refused.
Through CloudStream's `app.baseClient`, 12 parallel requests to cinevood.net all completed TLS.

## Closing a socket another thread reads: SIGSEGV in wolfSSL_read (fixed 2026-12-04)

Seen on the TV (LG OLED48B6GUA): with CineStream, loading the links of an episode (dozens of extractors in
parallel, several timing out) killed the runtime about 11 s in, every time: `Fatal signal 11 (SIGSEGV)` on an
OkHttp thread, in `libwolfssl.so.46` under `Java_com_wolfssl_WolfSSLSession_read`, with wolfSSL's
"SSL error occurred, error = -323" (WANT_READ) still in the registers. The app then had 2 links and "plugin
runtime stopped". The note that stood here before (`GET https://thedaddy.li/` closed unread, SIGSEGV in
`wolfSSL_read` on the host) was the same bug.

Cause: wolfJSSE (art_standalone's copy of wolfssljni) shuts down and frees the native session in
`SSLSocket.close()` at once (`freeSSL`, which frees the session's mutex too), while its input and output streams
call `WolfSSLSession.read`/`write` without the lock `close()` takes, and the native read loop lets go of the
session mutex around its `select()`. A thread reading a socket that another thread closes then goes on in
`wolfSSL_read` on freed memory. OkHttp closes sockets from other threads as a matter of course: Okio's watchdog
thread closes a socket whose read timed out, and closing a response whose body was not read discards the rest
for 100 ms, then the watchdog closes the socket under the discarding read. HttpsURLConnection (libcore's OkHttp)
does the same.

Reproduced on the host (x86_64 dist from the pinned inputs) with `runtime-tests/tls-close/run.sh`: a local TLS
server sends a 64 MiB body slowly; 16 threads; plain TLS sockets closed by another thread 0-20 ms into the body,
CloudStream's OkHttp and HttpsURLConnection with responses closed unread. 18 of 18 runtime processes (without and
with the boot image) died with SIGSEGV in libwolfssl (`wolfSSL_read`, `wolfSSL_negotiate`, ...); so did a single
OkHttp GET of www.cloudflare.com closed unread.

Fix, in the compat layer: `org.csweb.compat.CloseSafeSSLSocket`. The contexts `TlsSessions` gives out (every
SSLContext of the runtime) hand out socket factories that wrap each TLS socket. HttpsURLConnection's default
factory is wrapped too: wolfJSSE names it in the security property `ssl.SocketFactory.provider` instead of
taking it from an SSLContext. The wrapper counts the reads, writes and handshakes in progress. `close()` marks
the socket closed, shuts down the input of the plain socket the TLS socket is layered over (OkHttp and
HttpsURLConnection always layer), so a blocked read returns at once, and leaves the real close (close_notify,
free, socket close) to the last operation that leaves. `close()` itself never waits, as Okio has one watchdog
thread for every timeout. Reads and writes after `close()` fail with `SocketException: Socket closed` without
reaching wolfJSSE. Everything else is wolfJSSE's: protocols, cipher suites, certificate checks (expired and
self-signed sites still refused), ALPN (`setAlpnProtocols` is passed on; OkHttp talks HTTP/1.1 through
wolfJSSE, before and after).

After the fix, the same test on x86_64 passes every round, without and with the boot image (and a 20-round soak);
evidence/runtime-host/tls/20261204-close-under-read.txt. The TV's aarch64 dist (built with the change by
`tools/build-runtime.sh`) cannot be checked under qemu: ART dies there at start in most runs, with or without
the change. Still to check on the TV: CineStream's loadLinks for an episode runs to its end without "Fatal
signal 11" in runtime.log.

Not done: moving to a newer wolfssljni. Upstream reworked `close()` since (deferred free, an interrupt pipe for
blocked reads), but the runtime's copy is art_standalone's fork with its own changes, part of the boot class
path and the boot image; replacing it means building art_standalone's wolfssljni and the boot image ourselves.

Limit: a TLS socket that connected itself (`createSocket(host, port)`, not layered over a plain socket) has
nothing to shut down: `close()` still never frees it under a read, but that read ends only with the next data
or its SO_TIMEOUT.

## Known issue: concurrent handshakes to one host (open)

Found while testing the above, and not caused by it (the same with the runtime before): 16 threads x 60
sequential OkHttp requests with `Connection: close` to one local TLS 1.3 server, about 960 handshakes per
process. In 3 of 18 processes the runtime died with SIGILL in libwolfssl (the `ud2` of a memcpy bounds check in
certificate code, called from wolfJSSE's JNI), and a few handshakes failed with "received alert fatal error
(-313)", the server reporting `BINDER_DOES_NOT_VERIFY`: the client offered a TLS 1.3 resumption (PSK) with the
wrong key. A likely cause: with its client session cache at size 0, wolfJSSE still puts every closed session in
its unsynchronised session store before evicting it, so a concurrent handshake to the same host and port can
find another connection's session for a moment and resume it. Not seen on the TV so far. To investigate: keep
wolfJSSE from storing client sessions at all.
