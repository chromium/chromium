// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices;

import android.util.Base64;
import android.util.Pair;

import org.chromium.base.FileUtils;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.EOFException;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.security.KeyFactory;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.security.spec.PKCS8EncodedKeySpec;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.TimeUnit;

import javax.net.ssl.KeyManagerFactory;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLServerSocketFactory;

/**
 * Multi-threaded local HTTPS server used instead of {@code EmbeddedTestServer} and {@code
 * TestWebServer}.
 *
 * <p>Chrome frequently opens speculative or preconnected TLS sockets without immediately sending an
 * HTTP request, and Digital Asset Links plus page or share fetches require concurrent HTTPS
 * handling with {@code Host:}-aware routing and captured POST bodies:
 *
 * <ul>
 *   <li>{@code EmbeddedTestServer} runs out-of-process ({@code org.chromium.net.test.support}),
 *       lacks Java route-registration AIDL for runtime-computed {@code
 *       /.well-known/assetlinks.json} payloads, ignores HTTP {@code Host:} headers when serving
 *       static files, and omits request bodies in {@code MonitorResourceRequest}.
 *   <li>{@code TestWebServer} ({@code WebServer.java}) parses sockets sequentially on its accept
 *       thread with no {@code SO_TIMEOUT} (enforcing {@code Thread.currentThread() ==
 *       mServerThread}), passes {@code contentLength} instead of {@code contentLength - offset} to
 *       {@code InputStream.read} on multi-read POST bodies, lacks {@code Host:}-scoped routing, and
 *       uses an expired 2008 1024-bit RSA/SHA1 BKS certificate instead of {@code ok_cert.pem}.
 * </ul>
 *
 * <p>This server handles each accepted socket on a daemon worker pool with a bounded socket read
 * timeout, serves {@code ok_cert.pem}, enforces {@code Host:} matching on {@code
 * /.well-known/assetlinks.json}, and captures raw request bodies for assertions.
 */
@NullMarked
public final class ConcurrentHttpsTestServer {
    private static final int SOCKET_TIMEOUT_MS = (int) ScalableTimeout.scaleTimeout(5000);

    private static final class ResponseSpec {
        private final int mStatusCode;
        private final byte[] mData;
        private final List<Pair<String, String>> mHeaders;

        ResponseSpec(int statusCode, byte[] data, @Nullable List<Pair<String, String>> headers) {
            mStatusCode = statusCode;
            mData = data;
            mHeaders = headers != null ? new ArrayList<>(headers) : Collections.emptyList();
        }
    }

    private final Object mLock = new Object();
    private final Map<String, ResponseSpec> mResponses = new HashMap<>();
    private final Map<String, byte[]> mLastRequestBodies = new HashMap<>();
    private final Set<Socket> mOpenSockets = new HashSet<>();
    private final ServerSocket mServerSocket;
    private final ExecutorService mExecutor =
            Executors.newCachedThreadPool(
                    runnable -> {
                        Thread thread = new Thread(runnable, "TwaConcurrentHttpsWorker");
                        thread.setDaemon(true);
                        return thread;
                    });
    private final Thread mAcceptThread;
    private final int mPort;
    private final String mServerHost;
    private volatile boolean mRunning = true;

    public static ConcurrentHttpsTestServer startSsl(String serverHost) throws Exception {
        return new ConcurrentHttpsTestServer(serverHost);
    }

    private ConcurrentHttpsTestServer(String serverHost) throws Exception {
        mServerHost = serverHost;
        Pair<KeyStore, char[]> keyStoreAndPassword = loadServerKeyStore();
        KeyManagerFactory kmf =
                KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm());
        kmf.init(keyStoreAndPassword.first, keyStoreAndPassword.second);
        SSLContext sslContext = SSLContext.getInstance("TLS");
        sslContext.init(kmf.getKeyManagers(), null, null);
        SSLServerSocketFactory factory = sslContext.getServerSocketFactory();
        // Bind explicitly to IPv4 127.0.0.1 (matching HOST_RESOLVER_RULES "MAP * 127.0.0.1");
        // on Android libcore, InetAddress.getLoopbackAddress() returns IPv6 ::1, which refuses
        // IPv4 127.0.0.1 sockets.
        mServerSocket =
                factory.createServerSocket(
                        0, 50, InetAddress.getByAddress(new byte[] {127, 0, 0, 1}));
        mPort = mServerSocket.getLocalPort();
        mAcceptThread = new Thread(this::acceptLoop, "TwaConcurrentHttpsAccept");
        mAcceptThread.setDaemon(true);
        mAcceptThread.start();
    }

    private static Pair<KeyStore, char[]> loadServerKeyStore() throws Exception {
        File certFile =
                new File(UrlUtils.getIsolatedTestFilePath("net/data/ssl/certificates/ok_cert.pem"));
        byte[] fileBytes;
        try (FileInputStream fis = new FileInputStream(certFile)) {
            fileBytes = FileUtils.readStream(fis);
        }
        String pem = new String(fileBytes, StandardCharsets.US_ASCII);
        byte[] keyBytes =
                extractPemBlock(pem, "-----BEGIN PRIVATE KEY-----", "-----END PRIVATE KEY-----");
        byte[] certBytes =
                extractPemBlock(pem, "-----BEGIN CERTIFICATE-----", "-----END CERTIFICATE-----");

        PrivateKey privateKey =
                KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(keyBytes));
        Certificate cert =
                CertificateFactory.getInstance("X.509")
                        .generateCertificate(new ByteArrayInputStream(certBytes));

        KeyStore ks = KeyStore.getInstance(KeyStore.getDefaultType());
        ks.load(null, null);
        char[] emptyPassword = new char[0];
        ks.setKeyEntry("server", privateKey, emptyPassword, new Certificate[] {cert});
        return Pair.create(ks, emptyPassword);
    }

    private static byte[] extractPemBlock(String pem, String beginMarker, String endMarker) {
        int beginIndex = pem.indexOf(beginMarker);
        if (beginIndex < 0) {
            throw new IllegalStateException("Missing PEM marker: " + beginMarker);
        }
        int contentStart = beginIndex + beginMarker.length();
        int endIndex = pem.indexOf(endMarker, contentStart);
        if (endIndex < 0) {
            throw new IllegalStateException("Missing PEM end marker: " + endMarker);
        }
        String base64Body = pem.substring(contentStart, endIndex).replaceAll("\\s+", "");
        return Base64.decode(base64Body, Base64.DEFAULT);
    }

    public String getResponseUrl(String requestPath) {
        return "https://" + mServerHost + ":" + mPort + requestPath;
    }

    public String setHtmlResponse(String path, String html) {
        return setResponse(
                path, html, Collections.singletonList(Pair.create("Content-Type", "text/html")));
    }

    public String setResponse(
            String requestPath,
            String responseString,
            @Nullable List<Pair<String, String>> responseHeaders) {
        if (responseHeaders != null) {
            for (Pair<String, String> header : responseHeaders) {
                if ("content-length".equalsIgnoreCase(header.first)
                        || "connection".equalsIgnoreCase(header.first)) {
                    throw new IllegalArgumentException(
                            "Managed header cannot be overridden: " + header.first);
                }
            }
        }
        byte[] data = responseString.getBytes(StandardCharsets.UTF_8);
        synchronized (mLock) {
            mResponses.put(requestPath, new ResponseSpec(200, data, responseHeaders));
            mLastRequestBodies.remove(requestPath);
        }
        return getResponseUrl(requestPath);
    }

    public String setRedirect(String requestPath, String locationUrl) {
        List<Pair<String, String>> headers =
                Collections.singletonList(Pair.create("Location", locationUrl));
        synchronized (mLock) {
            mResponses.put(requestPath, new ResponseSpec(302, new byte[0], headers));
            mLastRequestBodies.remove(requestPath);
        }
        return getResponseUrl(requestPath);
    }

    public byte @Nullable [] getLastRequestBody(String path) {
        synchronized (mLock) {
            return mLastRequestBodies.get(path);
        }
    }

    public void shutdown() {
        mRunning = false;
        closeQuietly(mServerSocket);
        List<Socket> toClose;
        synchronized (mLock) {
            toClose = new ArrayList<>(mOpenSockets);
            mOpenSockets.clear();
        }
        for (Socket socket : toClose) {
            closeQuietly(socket);
        }
        mExecutor.shutdownNow();
        try {
            mExecutor.awaitTermination(2, TimeUnit.SECONDS);
            mAcceptThread.join(1000);
        } catch (InterruptedException ignored) {
            Thread.currentThread().interrupt();
        }
    }

    private static void closeQuietly(@Nullable Closeable closeable) {
        if (closeable == null) {
            return;
        }
        try {
            closeable.close();
        } catch (IOException ignored) {
        }
    }

    private void acceptLoop() {
        while (mRunning) {
            @Nullable Socket client = null;
            try {
                client = mServerSocket.accept();
                client.setSoTimeout(SOCKET_TIMEOUT_MS);
                synchronized (mLock) {
                    if (!mRunning) {
                        closeQuietly(client);
                        return;
                    }
                    mOpenSockets.add(client);
                }
                final Socket accepted = client;
                mExecutor.execute(() -> handleConnection(accepted));
            } catch (IOException | RejectedExecutionException e) {
                if (client != null) {
                    synchronized (mLock) {
                        mOpenSockets.remove(client);
                    }
                    closeQuietly(client);
                }
                if (!mRunning) {
                    return;
                }
            }
        }
    }

    private void handleConnection(Socket socket) {
        try (Socket closeable = socket) {
            BufferedInputStream in = new BufferedInputStream(closeable.getInputStream());
            String requestLine = readHttpLine(in);
            if (requestLine == null || requestLine.isEmpty()) {
                return;
            }
            String[] parts = requestLine.split(" ", 3);
            if (parts.length < 2) {
                return;
            }
            String uri = parts[1];

            int contentLength = 0;
            boolean chunked = false;
            @Nullable String requestHost = null;
            while (true) {
                String headerLine = readHttpLine(in);
                if (headerLine == null) {
                    return;
                }
                if (headerLine.isEmpty()) {
                    break;
                }
                int colon = headerLine.indexOf(':');
                if (colon <= 0) {
                    continue;
                }
                String name = headerLine.substring(0, colon).trim().toLowerCase(Locale.US);
                String value = headerLine.substring(colon + 1).trim();
                if ("content-length".equals(name)) {
                    try {
                        contentLength = Math.max(0, Integer.parseInt(value));
                    } catch (NumberFormatException ignored) {
                    }
                } else if ("transfer-encoding".equals(name)
                        && value.toLowerCase(Locale.US).contains("chunked")) {
                    chunked = true;
                } else if ("host".equals(name)) {
                    int bracket = value.lastIndexOf(']');
                    int portColon = value.lastIndexOf(':');
                    requestHost = portColon > bracket ? value.substring(0, portColon) : value;
                }
            }

            if (chunked) {
                BufferedOutputStream out = new BufferedOutputStream(closeable.getOutputStream());
                writeErrorResponse(
                        out, 400, "Bad Request", "Chunked request bodies are not supported");
                return;
            }

            byte[] requestBody =
                    contentLength > 0 ? readExactBytes(in, contentLength) : new byte[0];
            ResponseSpec spec;
            synchronized (mLock) {
                boolean wrongAssetLinksHost =
                        uri.startsWith("/.well-known/assetlinks.json")
                                && (requestHost == null
                                        || !mServerHost.equalsIgnoreCase(requestHost));
                spec = wrongAssetLinksHost ? null : mResponses.get(uri);
                if (spec != null && "POST".equalsIgnoreCase(parts[0])) {
                    mLastRequestBodies.put(uri, requestBody);
                }
            }

            BufferedOutputStream out = new BufferedOutputStream(closeable.getOutputStream());
            writeResponse(out, spec);
        } catch (IOException ignored) {
            // Speculative/preconnect TLS sockets or aborted connections may time out or EOF.
        } finally {
            synchronized (mLock) {
                mOpenSockets.remove(socket);
            }
        }
    }

    private static byte[] readExactBytes(BufferedInputStream in, int length) throws IOException {
        byte[] data = new byte[length];
        int offset = 0;
        while (offset < length) {
            int read = in.read(data, offset, length - offset);
            if (read == -1) {
                throw new EOFException(
                        "Unexpected EOF after reading " + offset + " of " + length + " bytes");
            }
            offset += read;
        }
        return data;
    }

    private static @Nullable String readHttpLine(BufferedInputStream in) throws IOException {
        ByteArrayOutputStream lineBytes = new ByteArrayOutputStream();
        while (true) {
            int ch = in.read();
            if (ch == -1) {
                break;
            }
            if (ch == '\n') {
                byte[] raw = lineBytes.toByteArray();
                int len = raw.length;
                if (len > 0 && raw[len - 1] == '\r') {
                    len--;
                }
                return new String(raw, 0, len, StandardCharsets.US_ASCII);
            }
            lineBytes.write(ch);
        }
        if (lineBytes.size() == 0) {
            return null;
        }
        return new String(lineBytes.toByteArray(), StandardCharsets.US_ASCII);
    }

    private static void writeErrorResponse(
            BufferedOutputStream out, int statusCode, String statusText, String message)
            throws IOException {
        byte[] body = message.getBytes(StandardCharsets.UTF_8);
        String headers =
                "HTTP/1.1 "
                        + statusCode
                        + " "
                        + statusText
                        + "\r\nContent-Type: text/plain\r\nConnection: close\r\nContent-Length: "
                        + body.length
                        + "\r\n\r\n";
        out.write(headers.getBytes(StandardCharsets.US_ASCII));
        out.write(body);
        out.flush();
    }

    private static void writeResponse(BufferedOutputStream out, @Nullable ResponseSpec spec)
            throws IOException {
        StringBuilder headers = new StringBuilder();
        byte[] body;
        if (spec == null) {
            body = "Not Found".getBytes(StandardCharsets.UTF_8);
            headers.append("HTTP/1.1 404 Not Found\r\n");
            headers.append("Content-Type: text/plain\r\n");
        } else {
            body = spec.mData;
            if (spec.mStatusCode == 302) {
                headers.append("HTTP/1.1 302 Found\r\n");
            } else {
                headers.append("HTTP/1.1 200 OK\r\n");
            }
            for (Pair<String, String> header : spec.mHeaders) {
                headers.append(header.first).append(": ").append(header.second).append("\r\n");
            }
        }
        headers.append("Connection: close\r\n");
        headers.append("Content-Length: ").append(body.length).append("\r\n\r\n");
        out.write(headers.toString().getBytes(StandardCharsets.US_ASCII));
        out.write(body);
        out.flush();
    }
}
