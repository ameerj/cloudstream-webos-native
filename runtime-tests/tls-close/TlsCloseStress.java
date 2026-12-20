// SPDX-License-Identifier: GPL-3.0-or-later
// Closes TLS sockets while another thread reads them, many at once, on the plugin runtime (ART + wolfJSSE),
// as OkHttp does on a read timeout or when a response is closed unread (docs/runtime/tls.md). The runtime
// used to die with SIGSEGV in wolfSSL_read. Talks to slow_tls_server.py only; contains no plugin code.
//   dalvikvm -cp <this dex>:csweb-host.dex:cloudstream.jar TlsCloseStress socket|okhttp|url <port> [threads [each]]
//       [--no-wrapper]   leave out the runtime's TLS provider (org.csweb.compat.TlsSessions): wolfJSSE alone
//   dalvikvm ... TlsCloseStress get <https URL>   one GET through OkHttp: status and protocol (ALPN check)
// Prints one summary line; exit status 0 when the process lived through all of it.
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.cert.X509Certificate;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Random;
import java.util.TreeMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

import javax.net.ssl.HostnameVerifier;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

public final class TlsCloseStress {
    static final X509TrustManager TRUST_ALL = new X509TrustManager() {
        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType) {}

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType) {}

        @Override
        public X509Certificate[] getAcceptedIssuers() {
            return new X509Certificate[0];
        }
    };

    /** One thread closes the sockets, as Okio's watchdog does for OkHttp. */
    static final ScheduledExecutorService CLOSER = Executors.newSingleThreadScheduledExecutor(r -> {
        Thread t = new Thread(r, "closer");
        t.setDaemon(true);
        return t;
    });

    static final Map<String, Integer> OUTCOMES = new TreeMap<>();

    public static void main(String[] args) throws Exception {
        int code = 1;
        try {
            code = run(args);
        } catch (Throwable t) {
            t.printStackTrace();
        }
        System.out.flush();
        System.err.flush();
        Runtime.getRuntime().halt(code);  // ART's shutdown thread aborts after main returns in this build
    }

    static int run(String[] args) throws Exception {
        List<String> a = new ArrayList<>();
        boolean wrapper = true;
        for (String s : args) {
            if (s.equals("--no-wrapper")) wrapper = false;
            else a.add(s);
        }
        if (wrapper) Class.forName("org.csweb.compat.TlsSessions").getMethod("install").invoke(null);
        SSLContext ctx = SSLContext.getInstance("TLS");
        ctx.init(null, new TrustManager[] {TRUST_ALL}, null);
        SSLSocketFactory factory = ctx.getSocketFactory();
        String mode = a.get(0);
        if (mode.equals("get")) {
            Object response = execute(okHttp(factory, 10_000), a.get(1));
            System.out.println("get " + a.get(1) + ": " + call(response, "code") + " " + call(response, "protocol")
                    + " (" + factory.getClass().getName() + ")");
            call(response, "close");
            return 0;
        }
        int port = Integer.parseInt(a.get(1));
        int threads = a.size() > 2 ? Integer.parseInt(a.get(2)) : 16;
        int each = a.size() > 3 ? Integer.parseInt(a.get(3)) : (mode.equals("socket") ? 40 : 20);
        Object client = mode.equals("okhttp") ? okHttp(factory, 2_000) : null;
        if (mode.equals("url")) factory = HttpsURLConnection.getDefaultSSLSocketFactory();
        SSLSocketFactory used = factory;
        long start = System.currentTimeMillis();
        ExecutorService pool = Executors.newFixedThreadPool(threads);
        List<Future<?>> done = new ArrayList<>();
        for (int t = 0; t < threads; t++) {
            final long seed = t;
            done.add(pool.submit(() -> {
                Random r = new Random(seed);
                for (int i = 0; i < each; i++) {
                    String outcome;
                    try {
                        if (mode.equals("socket")) outcome = socketOnce(used, port, r);
                        else if (mode.equals("okhttp")) outcome = okHttpOnce(client, port, r);
                        else outcome = urlOnce(port, r);
                    } catch (Exception e) {
                        outcome = "setup " + e.getClass().getSimpleName();
                    }
                    count(outcome);
                }
                return null;
            }));
        }
        for (Future<?> f : done) f.get();
        pool.shutdown();
        System.out.println("tls-close " + mode + ": " + threads * each + " connections in "
                + (System.currentTimeMillis() - start) + " ms, outcomes " + OUTCOMES + " (" + used.getClass().getName() + ")");
        return 0;
    }

    static synchronized void count(String outcome) {
        OUTCOMES.merge(outcome, 1, Integer::sum);
    }

    /** OkHttp's layering: a plain socket, then the TLS socket over it; closed 0-20 ms into the body. */
    static String socketOnce(SSLSocketFactory factory, int port, Random r) throws Exception {
        Socket plain = new Socket();
        plain.connect(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), port), 5_000);
        plain.setSoTimeout(3_000);
        SSLSocket s = (SSLSocket) factory.createSocket(plain, "localhost", port, true);
        try {
            s.startHandshake();
            OutputStream out = s.getOutputStream();
            out.write("GET /big HTTP/1.1\r\nHost: localhost\r\n\r\n".getBytes(StandardCharsets.US_ASCII));
            out.flush();
            InputStream in = s.getInputStream();
            byte[] buf = new byte[8192];
            if (in.read(buf) < 0) return "no response";
            CLOSER.schedule(() -> closeQuietly(s), r.nextInt(20), TimeUnit.MILLISECONDS);
            try {
                while (in.read(buf) >= 0) {
                    // the body is far longer than the time to the close
                }
                return "end of stream";
            } catch (SocketTimeoutException e) {
                return "timeout";
            } catch (IOException e) {
                return "closed: " + e.getClass().getSimpleName() + " " + e.getMessage();
            }
        } finally {
            closeQuietly(s);
        }
    }

    /** A CloudStream-style call whose response is closed after the first bytes of its body. */
    static String okHttpOnce(Object client, int port, Random r) throws Exception {
        Object response;
        try {
            response = execute(client, "https://127.0.0.1:" + port + "/big");
        } catch (Exception e) {
            return "call " + e.getClass().getSimpleName() + ": " + e.getMessage();
        }
        try {
            InputStream body = (InputStream) call(call(response, "body"), "byteStream");
            byte[] buf = new byte[1 + r.nextInt(64 * 1024)];
            int got = 0;
            while (got < buf.length) {
                int n = body.read(buf, got, buf.length - got);
                if (n < 0) break;
                got += n;
            }
        } catch (IOException e) {
            return "read " + e.getClass().getSimpleName();
        } finally {
            call(response, "close");  // unread: OkHttp discards for 100 ms, then its watchdog closes the socket
        }
        return "closed unread";
    }

    /**
     * The same through HttpsURLConnection (libcore's OkHttp) and its default socket factory, which trusts the
     * server through the trust store run.sh gives the runtime.
     */
    static String urlOnce(int port, Random r) throws Exception {
        HttpsURLConnection c = (HttpsURLConnection) new URL("https://127.0.0.1:" + port + "/big").openConnection();
        c.setConnectTimeout(5_000);
        c.setReadTimeout(2_000);
        InputStream body;
        try {
            body = c.getInputStream();
        } catch (IOException e) {
            return "connect " + e.getClass().getSimpleName() + ": " + e.getMessage();
        }
        try {
            byte[] buf = new byte[1 + r.nextInt(64 * 1024)];
            int got = 0;
            while (got < buf.length) {
                int n = body.read(buf, got, buf.length - got);
                if (n < 0) break;
                got += n;
            }
        } catch (IOException e) {
            return "read " + e.getClass().getSimpleName();
        } finally {
            try {
                body.close();  // unread: discarded for 100 ms, then the watchdog closes the socket
            } catch (IOException ignored) {
                // a body that could not be discarded
            }
        }
        return "closed unread";
    }

    static Object okHttp(SSLSocketFactory factory, long readTimeoutMs) throws Exception {
        Object b = Class.forName("okhttp3.OkHttpClient$Builder").getConstructor().newInstance();
        call(b, "sslSocketFactory", factory, TRUST_ALL);
        call(b, "hostnameVerifier", (HostnameVerifier) (host, session) -> true);
        call(b, "readTimeout", readTimeoutMs, TimeUnit.MILLISECONDS);
        return call(b, "build");
    }

    static Object execute(Object client, String url) throws Exception {
        Object rb = Class.forName("okhttp3.Request$Builder").getConstructor().newInstance();
        call(rb, "url", url);
        return call(call(client, "newCall", call(rb, "build")), "execute");
    }

    /** OkHttp is in CloudStream's classes, not on this test's compile path: call by name. */
    static Object call(Object target, String name, Object... args) throws Exception {
        for (Method m : target.getClass().getMethods()) {
            if (!m.getName().equals(name) || m.getParameterTypes().length != args.length) continue;
            Class<?>[] types = m.getParameterTypes();
            boolean fits = true;
            for (int i = 0; i < args.length && fits; i++) fits = box(types[i]).isInstance(args[i]);
            if (!fits) continue;
            m.setAccessible(true);
            try {
                return m.invoke(target, args);
            } catch (java.lang.reflect.InvocationTargetException e) {
                Throwable c = e.getCause();
                if (c instanceof Exception) throw (Exception) c;
                throw e;
            }
        }
        throw new NoSuchMethodException(target.getClass().getName() + "." + name);
    }

    static Class<?> box(Class<?> c) {
        if (c == long.class) return Long.class;
        if (c == int.class) return Integer.class;
        if (c == boolean.class) return Boolean.class;
        return c;
    }

    static void closeQuietly(Socket s) {
        try {
            s.close();
        } catch (IOException | RuntimeException ignored) {
            // the test is about the process surviving, not about close() succeeding
        }
    }
}
