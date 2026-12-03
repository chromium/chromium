// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net;

import android.content.Context;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.test.util.UrlUtils;
import org.chromium.net.test.Protocol;
import org.chromium.net.test.ResponseType;
import org.chromium.net.test.ServerCertificate;
import org.chromium.net.test.Type;

import java.util.List;
import java.util.Map;
import java.util.Objects;

/** Java wrapper for net::EmbeddedTestServer. */
@JNINamespace("cronet")
public final class NativeTestServer implements AutoCloseable {
    // This variable contains the response body of a request to getSuccessURL().
    public static final String SUCCESS_BODY = "this is a text file\n";

    private Long mEmbeddedTestServerAdapter;

    public NativeTestServer(Context context, @Type int type) {
        this(context, type, Protocol.HTTP1);
    }

    /** See native net::test_server::EmbeddedTestServer(Type, HttpConnection::Protocol). */
    public NativeTestServer(Context context, @Type int type, @Protocol int protocol) {
        TestFilesInstaller.installIfNeeded(context);
        mEmbeddedTestServerAdapter =
                NativeTestServerJni.get()
                        .create(
                                TestFilesInstaller.getInstalledPath(context),
                                UrlUtils.getIsolatedTestRoot(),
                                type,
                                protocol);
    }

    /**
     * @deprecated Call new NativeTestServer(context, Type.HTTP) instead.
     */
    @Deprecated
    public static NativeTestServer createNativeTestServer(Context context) {
        return new NativeTestServer(context, Type.HTTP);
    }

    /**
     * @deprecated Call new NativeTestServer(context, Type.HTTPS) followed by setSSLConfig()
     *     instead.
     */
    @Deprecated
    public static NativeTestServer createNativeTestServerWithHTTPS(
            Context context, @ServerCertificate int serverCertificate) {
        var nativeTestServer = new NativeTestServer(context, Type.HTTPS);
        nativeTestServer.setSSLConfig(serverCertificate);
        return nativeTestServer;
    }

    /**
     * See native net::test_server::EmbeddedTestServer::SetSSLConfig().
     *
     * <p>Must be called before {@link #start}.
     */
    public void setSSLConfig(@ServerCertificate int serverCertificate) {
        NativeTestServerJni.get()
                .setSSLConfigWithServerCertificate(mEmbeddedTestServerAdapter, serverCertificate);
    }

    /** See native net::test_server::EmbeddedTestServer::OCSPConfig. */
    public static final class OCSPConfig {
        /**
         * Note: if this is set to SUCCESSFUL, NativeTestServer will automatically add a default
         * SingleResponse for you. This is to avoid having to expose an API for the
         * `single_responses` field, which would involve quite a lot of JNI boilerplate. We don't
         * need the extra flexibility (for now).
         */
        public @ResponseType int responseType = ResponseType.OFF;
    }

    /** See native net::test_server::EmbeddedTestServer::ServerCertificateConfig. */
    public static final class ServerCertificateConfig {
        public OCSPConfig stapledOCSPConfig = new OCSPConfig();
    }

    /** Must be called before {@link #start}. */
    public void setSSLConfig(ServerCertificateConfig serverCertificateConfig) {
        NativeTestServerJni.get()
                .setSSLConfigWithServerCertificateConfig(
                        mEmbeddedTestServerAdapter, serverCertificateConfig);
    }

    public void start() {
        NativeTestServerJni.get().start(mEmbeddedTestServerAdapter);
    }

    @Override
    public void close() {
        if (mEmbeddedTestServerAdapter == null) {
            return;
        }
        NativeTestServerJni.get().destroy(mEmbeddedTestServerAdapter);
        mEmbeddedTestServerAdapter = null;
    }

    public void enableConnectProxy(List<String> urlsToBeProxied) {
        NativeTestServerJni.get()
                .enableConnectProxy(
                        mEmbeddedTestServerAdapter, urlsToBeProxied.toArray(new String[0]));
    }

    /**
     * Makes every connection that the server accepts after this call ask {@code callback} before
     * each read and write. Can be called after {@link #start}.
     */
    public void setConnectionCallback(ConnectionCallback callback) {
        NativeTestServerJni.get().setConnectionCallback(mEmbeddedTestServerAdapter, callback);
    }

    public String getEchoBodyURL() {
        return NativeTestServerJni.get().getEchoBodyURL(mEmbeddedTestServerAdapter);
    }

    /**
     * Returns a URL that echoes each piece of the request body as soon as it arrives. The request
     * headers and method come back as {@code echo-<name>} and {@code echo-method} response headers.
     * HTTP/2 only.
     */
    public String getEchoStreamURL() {
        return NativeTestServerJni.get().getEchoStreamURL(mEmbeddedTestServerAdapter);
    }

    /** Like {@link #getEchoStreamURL}, then repeats the echoed headers as trailers. */
    public String getEchoTrailersURL() {
        return NativeTestServerJni.get().getEchoTrailersURL(mEmbeddedTestServerAdapter);
    }

    public String getEchoHeaderURL(String header) {
        return NativeTestServerJni.get().getEchoHeaderURL(mEmbeddedTestServerAdapter, header);
    }

    public String getEchoAllHeadersURL() {
        return NativeTestServerJni.get().getEchoAllHeadersURL(mEmbeddedTestServerAdapter);
    }

    public String getEchoMethodURL() {
        return NativeTestServerJni.get().getEchoMethodURL(mEmbeddedTestServerAdapter);
    }

    public String getUseEncodingURL(String encoding) {
        return NativeTestServerJni.get().getUseEncodingURL(mEmbeddedTestServerAdapter, encoding);
    }

    public String getRedirectToEchoBody() {
        return NativeTestServerJni.get().getRedirectToEchoBodyURL(mEmbeddedTestServerAdapter);
    }

    public String getFileURL(String filePath) {
        return NativeTestServerJni.get().getFileURL(mEmbeddedTestServerAdapter, filePath);
    }

    // Returns a URL that the server will return an Exabyte of data
    public String getExabyteResponseURL() {
        return NativeTestServerJni.get().getExabyteResponseURL(mEmbeddedTestServerAdapter);
    }

    // The following URLs will make NativeTestServer serve a response based on
    // the contents of the corresponding file and its mock-http-headers file.

    public String getSuccessURL() {
        return getFileURL("/success.txt");
    }

    public String getRedirectURL() {
        return getFileURL("/redirect.html");
    }

    public String getMultiRedirectURL() {
        return getFileURL("/multiredirect.html");
    }

    public String getNotFoundURL() {
        return getFileURL("/notfound.html");
    }

    public String getServerErrorURL() {
        return getFileURL("/server_error.txt");
    }

    public int getPort() {
        return NativeTestServerJni.get().getPort(mEmbeddedTestServerAdapter);
    }

    public String getHostPort() {
        return NativeTestServerJni.get().getHostPort(mEmbeddedTestServerAdapter);
    }

    /** See net::test_server::EmbeddedTestServer::registerRequestHandler(). */
    public void registerRequestHandler(HandleRequestCallback callback) {
        NativeTestServerJni.get().registerRequestHandler(mEmbeddedTestServerAdapter, callback);
    }

    /** Java counterpart of native net::test_server::HttpRequest. */
    public static final class HttpRequest {
        private final String mRelativeUrl;
        private final Map<String, String> mHeaders;
        private final String mMethod;
        private final String mAllHeaders;
        private final String mContent;

        public HttpRequest(
                String relativeUrl,
                Map<String, String> headers,
                String method,
                String allHeaders,
                String content) {
            mRelativeUrl = relativeUrl;
            mHeaders = headers;
            mMethod = method;
            mAllHeaders = allHeaders;
            mContent = content;
        }

        public String getRelativeUrl() {
            return mRelativeUrl;
        }

        public Map<String, String> getHeaders() {
            return mHeaders;
        }

        public String getMethod() {
            return mMethod;
        }

        public String getAllHeaders() {
            return mAllHeaders;
        }

        public String getContent() {
            return mContent;
        }
    }

    /** Java counterpart of native net::test_server::RawHttpResponse. */
    public static final class RawHttpResponse {
        private final String mHeaders;
        private final String mContents;

        private RawHttpResponse(String headers, String contents) {
            mHeaders = Objects.requireNonNull(headers);
            mContents = Objects.requireNonNull(contents);
        }

        public static RawHttpResponse createFromHeaders(List<String> headers) {
            return create(headers, /* contents= */ "");
        }

        public static RawHttpResponse create(List<String> headers, String contents) {
            return new RawHttpResponse(
                    String.join("\r\n", Objects.requireNonNull(headers)), contents);
        }

        public String getHeaders() {
            return mHeaders;
        }

        public String getContents() {
            return mContents;
        }
    }

    /** Java counterpart of native net::test_server::EmbeddedTestServer::HandleRequestCallback. */
    public interface HandleRequestCallback {
        // Note currently we only support RawHttpResponse. We could add support for more flexible
        // response generation if need be.
        RawHttpResponse handleRequest(HttpRequest httpRequest);
    }

    /**
     * Decides whether each read and write on a connection goes through. A refused read or write
     * never completes, so the client sees an open connection that never answers. Called on the
     * server's IO thread.
     */
    public interface ConnectionCallback {
        /**
         * Called before the server reads from a connection.
         *
         * @param connectionIndex 0 for the first connection that the server accepted, 1 for the
         *     second, and so on.
         * @return false to make this read never complete.
         */
        boolean shouldRead(int connectionIndex);

        /** Like {@link #shouldRead}, but before the server writes to a connection. */
        boolean shouldWrite(int connectionIndex);
    }

    // The following indirecting methods are needed because jni_zero doesn't support @CalledByNative
    // on nested classes. See https://crbug.com/422988765.

    @CalledByNative
    private static @JniType("cronet::NativeTestServerRawHttpResponse") RawHttpResponse
            handleRequest(
                    HandleRequestCallback callback,
                    @JniType("cronet::NativeTestServerHttpRequest") HttpRequest httpRequest) {
        return callback.handleRequest(httpRequest);
    }

    @CalledByNative
    private static boolean shouldRead(ConnectionCallback callback, int connectionIndex) {
        return callback.shouldRead(connectionIndex);
    }

    @CalledByNative
    private static boolean shouldWrite(ConnectionCallback callback, int connectionIndex) {
        return callback.shouldWrite(connectionIndex);
    }

    @CalledByNative
    private static HttpRequest createHttpRequest(
            @JniType("std::string") String relativeUrl,
            // The type alias is to work around https://crbug.com/422972348.
            @JniType("cronet::NativeTestServerHeaderMap") Map<String, String> headers,
            @JniType("std::string") String method,
            @JniType("std::string") String allHeaders,
            @JniType("std::string") String content) {
        return new HttpRequest(relativeUrl, headers, method, allHeaders, content);
    }

    @CalledByNative
    private static @JniType("std::string") String getRawHttpResponseHeaders(
            RawHttpResponse rawHttpResponse) {
        return rawHttpResponse.getHeaders();
    }

    @CalledByNative
    private static @JniType("std::string") String getRawHttpResponseContents(
            RawHttpResponse rawHttpResponse) {
        return rawHttpResponse.getContents();
    }

    @CalledByNative
    private static @JniType("net::EmbeddedTestServer::OCSPConfig::ResponseType") @ResponseType int
            getOCSPConfigResponseType(OCSPConfig ocspConfig) {
        return ocspConfig.responseType;
    }

    @CalledByNative
    private static @JniType("cronet::NativeTestServerOCSPConfig") OCSPConfig
            getServerCertificateConfigStapledOCSPConfig(
                    ServerCertificateConfig serverCertificateConfig) {
        return serverCertificateConfig.stapledOCSPConfig;
    }

    @NativeMethods
    interface Natives {
        @JniType("long")
        long create(
                @JniType("std::string") String filePath,
                @JniType("std::string") String testDataDir,
                @JniType("net::EmbeddedTestServer::Type") int type,
                @JniType("net::test_server::HttpConnection::Protocol") int protocol);

        // Note: using different method names because jni_zero does not support overloading.
        void setSSLConfigWithServerCertificate(
                long nativeEmbeddedTestServerAdapter,
                @JniType("net::EmbeddedTestServer::ServerCertificate") @ServerCertificate
                        int certificate);

        void setSSLConfigWithServerCertificateConfig(
                long nativeEmbeddedTestServerAdapter,
                @JniType("cronet::NativeTestServerServerCertificateConfig")
                        ServerCertificateConfig serverCertificateConfig);

        void destroy(long nativeEmbeddedTestServerAdapter);

        void start(long nativeEmbeddedTestServerAdapter);

        void enableConnectProxy(
                long nativeEmbeddedTestServerAdapter,
                @JniType("std::vector<std::string>") String[] urls);

        void setConnectionCallback(
                long nativeEmbeddedTestServerAdapter, ConnectionCallback callback);

        @JniType("std::string")
        String getEchoBodyURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getEchoStreamURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getEchoTrailersURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getEchoHeaderURL(
                long nativeEmbeddedTestServerAdapter, @JniType("std::string") String header);

        @JniType("std::string")
        String getEchoAllHeadersURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getEchoMethodURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getUseEncodingURL(
                long nativeEmbeddedTestServerAdapter, @JniType("std::string") String encoding);

        @JniType("std::string")
        String getRedirectToEchoBodyURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getFileURL(
                long nativeEmbeddedTestServerAdapter, @JniType("std::string") String filePath);

        @JniType("std::string")
        String getExabyteResponseURL(long nativeEmbeddedTestServerAdapter);

        @JniType("std::string")
        String getHostPort(long nativeEmbeddedTestServerAdapter);

        @JniType("int")
        int getPort(long nativeEmbeddedTestServerAdapter);

        void registerRequestHandler(
                long nativeEmbeddedTestServerAdapter,
                @JniType("std::unique_ptr<cronet::NativeTestServerHandleRequestCallback>")
                        HandleRequestCallback callback);
    }
}
