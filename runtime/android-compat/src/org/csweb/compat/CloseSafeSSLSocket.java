// SPDX-License-Identifier: GPL-3.0-or-later
package org.csweb.compat;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.Socket;
import java.net.SocketAddress;
import java.net.SocketException;
import java.nio.channels.SocketChannel;

import javax.net.ssl.HandshakeCompletedListener;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSession;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * A TLS socket that is never closed under a thread still reading or writing it (docs/runtime/tls.md).
 *
 * wolfJSSE's SSLSocket.close() frees the native wolfSSL session at once, while its streams read and write
 * without the lock close() takes: a thread blocked in a read on another thread's closed socket then calls
 * wolfSSL_read on freed memory, and the runtime dies with SIGSEGV in libwolfssl. OkHttp closes sockets from
 * other threads as a matter of course: Okio's watchdog on a read timeout, and when a response is closed
 * unread (its body is discarded for 100 ms, then the socket closed under the read).
 *
 * This wrapper counts the reads, writes and handshakes in progress. close() marks the socket closed, shuts
 * down the input of the plain socket the TLS socket is layered over so that a blocked read returns, and
 * leaves the real close to the last operation that leaves; close() itself never waits. Operations started
 * after close() fail with SocketException("Socket closed") without reaching wolfJSSE; one that close() cut
 * short (it failed, or met the end of the stream) fails the same way. Everything else is the wrapped
 * socket's own.
 */
public final class CloseSafeSSLSocket extends SSLSocket {
    private final SSLSocket tls;
    /**
     * The plain socket tls is layered over and closes with it; null when there is none (a TLS socket that
     * connected itself: its blocked read ends with the next data or its SO_TIMEOUT, then it is closed).
     */
    private final Socket plain;
    private final Object lock = new Object();
    private int busy;
    private volatile boolean closed;
    private boolean tlsClosed;
    private InputStream in;
    private OutputStream out;

    CloseSafeSSLSocket(SSLSocket tls, Socket plain) {
        this.tls = tls;
        this.plain = plain;
    }

    /** Hands out the wrapped factory's TLS sockets wrapped. */
    public static final class Factory extends SSLSocketFactory {
        /** null: SSLSocketFactory.getDefault(), taken when first needed. */
        private final SSLSocketFactory base;

        public Factory(SSLSocketFactory base) {
            this.base = java.util.Objects.requireNonNull(base);
        }

        private Factory() {
            this.base = null;
        }

        /**
         * SSLSocketFactory.getDefault()'s sockets wrapped. That factory is made on first use, not here
         * (wolfJSSE's reads the trust store).
         */
        public static Factory ofDefault() {
            return new Factory();
        }

        private SSLSocketFactory base() {
            return base != null ? base : (SSLSocketFactory) SSLSocketFactory.getDefault();
        }

        private static Socket wrap(Socket s, Socket plain) {
            return s instanceof SSLSocket ? new CloseSafeSSLSocket((SSLSocket) s, plain) : s;
        }

        @Override
        public String[] getDefaultCipherSuites() {
            return base().getDefaultCipherSuites();
        }

        @Override
        public String[] getSupportedCipherSuites() {
            return base().getSupportedCipherSuites();
        }

        @Override
        public Socket createSocket(Socket s, String host, int port, boolean autoClose) throws IOException {
            return wrap(base().createSocket(s, host, port, autoClose), autoClose ? s : null);
        }

        @Override
        public Socket createSocket(Socket s, InputStream consumed, boolean autoClose) throws IOException {
            return wrap(base().createSocket(s, consumed, autoClose), autoClose ? s : null);
        }

        @Override
        public Socket createSocket() throws IOException {
            return wrap(base().createSocket(), null);
        }

        @Override
        public Socket createSocket(String host, int port) throws IOException {
            return wrap(base().createSocket(host, port), null);
        }

        @Override
        public Socket createSocket(String host, int port, InetAddress localHost, int localPort) throws IOException {
            return wrap(base().createSocket(host, port, localHost, localPort), null);
        }

        @Override
        public Socket createSocket(InetAddress host, int port) throws IOException {
            return wrap(base().createSocket(host, port), null);
        }

        @Override
        public Socket createSocket(InetAddress address, int port, InetAddress localAddress, int localPort)
                throws IOException {
            return wrap(base().createSocket(address, port, localAddress, localPort), null);
        }
    }

    private void enter() throws SocketException {
        synchronized (lock) {
            if (closed) throw new SocketException("Socket closed");
            busy++;
        }
    }

    private void exit() {
        boolean closeNow;
        synchronized (lock) {
            busy--;
            closeNow = closed && busy == 0 && !tlsClosed;
            if (closeNow) tlsClosed = true;
        }
        if (closeNow) {
            try {
                tls.close();
            } catch (IOException | RuntimeException ignored) {
                // close() already returned to its caller; the session is gone either way
            }
        }
    }

    /** What an operation that failed or met the end of the stream throws when close() ended it. */
    private static SocketException closedDuring(Throwable cause) {
        SocketException e = new SocketException("Socket closed");
        if (cause != null) e.initCause(cause);
        return e;
    }

    @Override
    public void close() throws IOException {
        boolean closeNow;
        synchronized (lock) {
            if (closed) return;
            closed = true;
            closeNow = busy == 0;
            if (closeNow) tlsClosed = true;
        }
        if (closeNow) {
            tls.close();
        } else if (plain != null) {
            try {
                plain.shutdownInput();
            } catch (IOException | RuntimeException ignored) {
                // not connected or already shut down: nothing is blocked on its input
            }
        }
    }

    @Override
    public boolean isClosed() {
        return closed || tls.isClosed();
    }

    @Override
    public void startHandshake() throws IOException {
        enter();
        try {
            tls.startHandshake();
        } catch (IOException | RuntimeException e) {
            if (closed) throw closedDuring(e);
            throw e;
        } finally {
            exit();
        }
    }

    @Override
    public InputStream getInputStream() throws IOException {
        synchronized (lock) {
            if (closed) throw new SocketException("Socket is closed");
            if (in == null) in = new In(tls.getInputStream());
            return in;
        }
    }

    @Override
    public OutputStream getOutputStream() throws IOException {
        synchronized (lock) {
            if (closed) throw new SocketException("Socket is closed");
            if (out == null) out = new Out(tls.getOutputStream());
            return out;
        }
    }

    private final class In extends InputStream {
        private final InputStream s;

        In(InputStream s) {
            this.s = s;
        }

        @Override
        public int read() throws IOException {
            int b;
            enter();
            try {
                b = s.read();
            } catch (IOException | RuntimeException e) {
                if (closed) throw closedDuring(e);
                throw e;
            } finally {
                exit();
            }
            if (b < 0 && closed) throw closedDuring(null);
            return b;
        }

        @Override
        public int read(byte[] b, int off, int len) throws IOException {
            int n;
            enter();
            try {
                n = s.read(b, off, len);
            } catch (IOException | RuntimeException e) {
                if (closed) throw closedDuring(e);
                throw e;
            } finally {
                exit();
            }
            if (n < 0 && closed) throw closedDuring(null);
            return n;
        }

        @Override
        public int available() throws IOException {
            return s.available();
        }

        @Override
        public void close() throws IOException {
            s.close();
        }
    }

    private final class Out extends OutputStream {
        private final OutputStream s;

        Out(OutputStream s) {
            this.s = s;
        }

        @Override
        public void write(int b) throws IOException {
            enter();
            try {
                s.write(b);
            } catch (IOException | RuntimeException e) {
                if (closed) throw closedDuring(e);
                throw e;
            } finally {
                exit();
            }
        }

        @Override
        public void write(byte[] b, int off, int len) throws IOException {
            enter();
            try {
                s.write(b, off, len);
            } catch (IOException | RuntimeException e) {
                if (closed) throw closedDuring(e);
                throw e;
            } finally {
                exit();
            }
        }

        @Override
        public void flush() throws IOException {
            s.flush();
        }

        @Override
        public void close() throws IOException {
            s.close();
        }
    }

    // Android's TLS socket extensions, looked up by name on the socket's class by OkHttp and libcore's
    // HttpsURLConnection (ALPN, session tickets); wolfJSSE has them. A no-op when the wrapped socket has not.

    public void setUseSessionTickets(boolean useTickets) {
        extension("setUseSessionTickets", new Class<?>[] {boolean.class}, useTickets);
    }

    public void setAlpnProtocols(byte[] protocols) {
        extension("setAlpnProtocols", new Class<?>[] {byte[].class}, (Object) protocols);
    }

    public byte[] getAlpnSelectedProtocol() {
        return (byte[]) extension("getAlpnSelectedProtocol", new Class<?>[0]);
    }

    private Object extension(String name, Class<?>[] types, Object... args) {
        Method m;
        try {
            m = tls.getClass().getMethod(name, types);
        } catch (NoSuchMethodException absent) {
            return null;
        }
        try {
            return m.invoke(tls, args);
        } catch (IllegalAccessException e) {
            return null;
        } catch (InvocationTargetException e) {
            Throwable t = e.getCause();
            if (t instanceof RuntimeException) throw (RuntimeException) t;
            if (t instanceof Error) throw (Error) t;
            throw new IllegalStateException(t);
        }
    }

    // Everything else: the wrapped socket's.

    @Override
    public String[] getSupportedCipherSuites() {
        return tls.getSupportedCipherSuites();
    }

    @Override
    public String[] getEnabledCipherSuites() {
        return tls.getEnabledCipherSuites();
    }

    @Override
    public void setEnabledCipherSuites(String[] suites) {
        tls.setEnabledCipherSuites(suites);
    }

    @Override
    public String[] getSupportedProtocols() {
        return tls.getSupportedProtocols();
    }

    @Override
    public String[] getEnabledProtocols() {
        return tls.getEnabledProtocols();
    }

    @Override
    public void setEnabledProtocols(String[] protocols) {
        tls.setEnabledProtocols(protocols);
    }

    @Override
    public SSLSession getSession() {
        return tls.getSession();
    }

    @Override
    public SSLSession getHandshakeSession() {
        return tls.getHandshakeSession();
    }

    @Override
    public void addHandshakeCompletedListener(HandshakeCompletedListener listener) {
        tls.addHandshakeCompletedListener(listener);
    }

    @Override
    public void removeHandshakeCompletedListener(HandshakeCompletedListener listener) {
        tls.removeHandshakeCompletedListener(listener);
    }

    @Override
    public void setUseClientMode(boolean mode) {
        tls.setUseClientMode(mode);
    }

    @Override
    public boolean getUseClientMode() {
        return tls.getUseClientMode();
    }

    @Override
    public void setNeedClientAuth(boolean need) {
        tls.setNeedClientAuth(need);
    }

    @Override
    public boolean getNeedClientAuth() {
        return tls.getNeedClientAuth();
    }

    @Override
    public void setWantClientAuth(boolean want) {
        tls.setWantClientAuth(want);
    }

    @Override
    public boolean getWantClientAuth() {
        return tls.getWantClientAuth();
    }

    @Override
    public void setEnableSessionCreation(boolean flag) {
        tls.setEnableSessionCreation(flag);
    }

    @Override
    public boolean getEnableSessionCreation() {
        return tls.getEnableSessionCreation();
    }

    @Override
    public SSLParameters getSSLParameters() {
        return tls.getSSLParameters();
    }

    @Override
    public void setSSLParameters(SSLParameters params) {
        tls.setSSLParameters(params);
    }

    @Override
    public void connect(SocketAddress endpoint) throws IOException {
        tls.connect(endpoint);
    }

    @Override
    public void connect(SocketAddress endpoint, int timeout) throws IOException {
        tls.connect(endpoint, timeout);
    }

    @Override
    public void bind(SocketAddress bindpoint) throws IOException {
        tls.bind(bindpoint);
    }

    @Override
    public InetAddress getInetAddress() {
        return tls.getInetAddress();
    }

    @Override
    public InetAddress getLocalAddress() {
        return tls.getLocalAddress();
    }

    @Override
    public int getPort() {
        return tls.getPort();
    }

    @Override
    public int getLocalPort() {
        return tls.getLocalPort();
    }

    @Override
    public SocketAddress getRemoteSocketAddress() {
        return tls.getRemoteSocketAddress();
    }

    @Override
    public SocketAddress getLocalSocketAddress() {
        return tls.getLocalSocketAddress();
    }

    @Override
    public SocketChannel getChannel() {
        return tls.getChannel();
    }

    @Override
    public void setTcpNoDelay(boolean on) throws SocketException {
        tls.setTcpNoDelay(on);
    }

    @Override
    public boolean getTcpNoDelay() throws SocketException {
        return tls.getTcpNoDelay();
    }

    @Override
    public void setSoLinger(boolean on, int linger) throws SocketException {
        tls.setSoLinger(on, linger);
    }

    @Override
    public int getSoLinger() throws SocketException {
        return tls.getSoLinger();
    }

    @Override
    public void sendUrgentData(int data) throws IOException {
        tls.sendUrgentData(data);
    }

    @Override
    public void setOOBInline(boolean on) throws SocketException {
        tls.setOOBInline(on);
    }

    @Override
    public boolean getOOBInline() throws SocketException {
        return tls.getOOBInline();
    }

    @Override
    public void setSoTimeout(int timeout) throws SocketException {
        tls.setSoTimeout(timeout);
    }

    @Override
    public int getSoTimeout() throws SocketException {
        return tls.getSoTimeout();
    }

    @Override
    public void setSendBufferSize(int size) throws SocketException {
        tls.setSendBufferSize(size);
    }

    @Override
    public int getSendBufferSize() throws SocketException {
        return tls.getSendBufferSize();
    }

    @Override
    public void setReceiveBufferSize(int size) throws SocketException {
        tls.setReceiveBufferSize(size);
    }

    @Override
    public int getReceiveBufferSize() throws SocketException {
        return tls.getReceiveBufferSize();
    }

    @Override
    public void setKeepAlive(boolean on) throws SocketException {
        tls.setKeepAlive(on);
    }

    @Override
    public boolean getKeepAlive() throws SocketException {
        return tls.getKeepAlive();
    }

    @Override
    public void setTrafficClass(int tc) throws SocketException {
        tls.setTrafficClass(tc);
    }

    @Override
    public int getTrafficClass() throws SocketException {
        return tls.getTrafficClass();
    }

    @Override
    public void setReuseAddress(boolean on) throws SocketException {
        tls.setReuseAddress(on);
    }

    @Override
    public boolean getReuseAddress() throws SocketException {
        return tls.getReuseAddress();
    }

    @Override
    public void shutdownInput() throws IOException {
        tls.shutdownInput();
    }

    @Override
    public void shutdownOutput() throws IOException {
        tls.shutdownOutput();
    }

    @Override
    public boolean isConnected() {
        return tls.isConnected();
    }

    @Override
    public boolean isBound() {
        return tls.isBound();
    }

    @Override
    public boolean isInputShutdown() {
        return tls.isInputShutdown();
    }

    @Override
    public boolean isOutputShutdown() {
        return tls.isOutputShutdown();
    }

    @Override
    public void setPerformancePreferences(int connectionTime, int latency, int bandwidth) {
        tls.setPerformancePreferences(connectionTime, latency, bandwidth);
    }

    @Override
    public String toString() {
        return tls.toString();
    }
}
