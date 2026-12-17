// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cronet/android/test/test_server/embedded_test_server_adapter.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/android/jni_string.h"
#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/lazy_instance.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/test_support_android.h"
#include "components/cronet/android/cronet_test_apk_jni/NativeTestServer_shared_jni.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "net/socket/socket_test_util.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/embedded_test_server_connection_listener.h"
#include "net/test/embedded_test_server/http_connection.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"

namespace cronet {

using NativeTestServerHeaderMap =
    std::map<std::string,
             std::string,
             net::test_server::HttpRequest::CaseInsensitiveStringComparator>;

struct NativeTestServerHttpRequest final {
  net::test_server::HttpRequest http_request;
};

struct NativeTestServerRawHttpResponse final {
  std::unique_ptr<net::test_server::RawHttpResponse> raw_http_response;
};

class NativeTestServerHandleRequestCallback final {
 public:
  explicit NativeTestServerHandleRequestCallback(
      const jni_zero::JavaRef<jobject>& java_callback)
      : java_callback_(java_callback) {}

  std::unique_ptr<net::test_server::HttpResponse> operator()(
      const net::test_server::HttpRequest& http_request) const;

 private:
  jni_zero::ScopedJavaGlobalRef<jobject> java_callback_;
};

struct NativeTestServerOCSPConfig final {
  net::test_server::EmbeddedTestServer::OCSPConfig ocsp_config;
};

struct NativeTestServerServerCertificateConfig final {
  net::test_server::EmbeddedTestServer::ServerCertificateConfig
      server_certificate_config;
};

// Asks the test's NativeTestServer.ConnectionCallback before each read and
// write. A read or write that the callback refuses never completes, so the
// client sees an open connection that never answers.
class CallbackStreamSocket final : public net::WrappedStreamSocket {
 public:
  CallbackStreamSocket(std::unique_ptr<net::StreamSocket> transport,
                       jni_zero::ScopedJavaGlobalRef<jobject> java_callback,
                       int connection_index)
      : WrappedStreamSocket(std::move(transport)),
        java_callback_(std::move(java_callback)),
        connection_index_(connection_index) {}

  int Read(net::IOBuffer* buf,
           int buf_len,
           net::CompletionOnceCallback callback) override;

  // Makes the SSL server socket use Read(), which asks the callback.
  int ReadIfReady(net::IOBuffer* buf,
                  int buf_len,
                  net::CompletionOnceCallback callback) override {
    return net::ERR_READ_IF_READY_NOT_IMPLEMENTED;
  }

  int Write(
      net::IOBuffer* buf,
      int buf_len,
      net::CompletionOnceCallback callback,
      const net::NetworkTrafficAnnotationTag& traffic_annotation) override;

 private:
  const jni_zero::ScopedJavaGlobalRef<jobject> java_callback_;
  const int connection_index_;
};

class CallbackConnectionListener final
    : public net::test_server::EmbeddedTestServerConnectionListener {
 public:
  // Called on the test thread while the server's IO thread may be accepting
  // connections.
  void SetCallback(const jni_zero::JavaRef<jobject>& java_callback) {
    base::AutoLock lock(lock_);
    java_callback_ = java_callback;
  }

  std::unique_ptr<net::StreamSocket> AcceptedSocket(
      std::unique_ptr<net::StreamSocket> socket) override {
    int connection_index = next_connection_index_++;
    jni_zero::ScopedJavaGlobalRef<jobject> java_callback;
    {
      base::AutoLock lock(lock_);
      java_callback = java_callback_;
    }
    if (!java_callback) {
      return socket;
    }
    return std::make_unique<CallbackStreamSocket>(
        std::move(socket), std::move(java_callback), connection_index);
  }

  void ReadFromSocket(const net::StreamSocket& socket, int rv) override {}

 private:
  base::Lock lock_;
  jni_zero::ScopedJavaGlobalRef<jobject> java_callback_ GUARDED_BY(lock_);
  // Only used on the server's IO thread.
  int next_connection_index_ = 0;
};

}  // namespace cronet

namespace jni_zero {

template <>
struct ToJniTrait<JNativeTestServer_HttpRequest,
                  cronet::NativeTestServerHttpRequest> {
  static ScopedJavaLocalRef<JNativeTestServer_HttpRequest> Convert(
      JNIEnv* env,
      const cronet::NativeTestServerHttpRequest& input);
};

template <>
struct FromJniTrait<cronet::NativeTestServerRawHttpResponse,
                    JNativeTestServer_RawHttpResponse> {
  static cronet::NativeTestServerRawHttpResponse Convert(
      JNIEnv* env,
      JavaRef<JNativeTestServer_RawHttpResponse> java_raw_http_response);
};

template <>
struct FromJniTrait<cronet::NativeTestServerOCSPConfig,
                    JNativeTestServer_OCSPConfig> {
  static cronet::NativeTestServerOCSPConfig Convert(
      JNIEnv* env,
      JavaRef<JNativeTestServer_OCSPConfig> java_ocsp_config);
};

}  // namespace jni_zero

// Uses the declarations above, so must come after them.
#include "components/cronet/android/cronet_test_apk_jni/NativeTestServer_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<JNativeTestServer_HttpRequest>
ToJniTrait<JNativeTestServer_HttpRequest, cronet::NativeTestServerHttpRequest>::
    Convert(JNIEnv* env,
            const cronet::NativeTestServerHttpRequest&
                native_test_server_http_request) {
  const auto& http_request = native_test_server_http_request.http_request;
  return cronet::Java_NativeTestServer_createHttpRequest(
      env, http_request.relative_url, http_request.headers,
      http_request.method_string, http_request.all_headers,
      http_request.content);
}

cronet::NativeTestServerRawHttpResponse
FromJniTrait<cronet::NativeTestServerRawHttpResponse,
             JNativeTestServer_RawHttpResponse>::
    Convert(JNIEnv* env,
            JavaRef<JNativeTestServer_RawHttpResponse> java_raw_http_response) {
  return {.raw_http_response =
              std::make_unique<net::test_server::RawHttpResponse>(
                  cronet::Java_NativeTestServer_getRawHttpResponseHeaders(
                      env, java_raw_http_response),
                  cronet::Java_NativeTestServer_getRawHttpResponseContents(
                      env, java_raw_http_response))};
}

template <>
struct FromJniTrait<
    std::unique_ptr<cronet::NativeTestServerHandleRequestCallback>,
    JNativeTestServer_HandleRequestCallback> {
  static std::unique_ptr<cronet::NativeTestServerHandleRequestCallback> Convert(
      JavaRef<JNativeTestServer_HandleRequestCallback>
          java_handle_request_callback) {
    return std::make_unique<cronet::NativeTestServerHandleRequestCallback>(
        java_handle_request_callback);
  }
};

cronet::NativeTestServerOCSPConfig
FromJniTrait<cronet::NativeTestServerOCSPConfig, JNativeTestServer_OCSPConfig>::
    Convert(JNIEnv* env,
            JavaRef<JNativeTestServer_OCSPConfig> java_ocsp_config) {
  const auto response_type =
      cronet::Java_NativeTestServer_getOCSPConfigResponseType(env,
                                                              java_ocsp_config);
  cronet::NativeTestServerOCSPConfig ocsp_config = {
      .ocsp_config =
          net::test_server::EmbeddedTestServer::OCSPConfig(response_type)};
  if (response_type == net::test_server::EmbeddedTestServer::OCSPConfig::
                           ResponseType::kSuccessful) {
    // See the documentation of OCSPConfig#responseType for why we do this.
    ocsp_config.ocsp_config.single_responses.push_back({});
  }
  return ocsp_config;
}

template <>
struct FromJniTrait<cronet::NativeTestServerServerCertificateConfig,
                    JNativeTestServer_ServerCertificateConfig> {
  static cronet::NativeTestServerServerCertificateConfig Convert(
      JNIEnv* env,
      JavaRef<JNativeTestServer_ServerCertificateConfig>
          java_server_certificate_config) {
    cronet::NativeTestServerServerCertificateConfig server_certificate_config;
    server_certificate_config.server_certificate_config.stapled_ocsp_config =
        cronet::
            Java_NativeTestServer_getServerCertificateConfigStapledOCSPConfig(
                env, java_server_certificate_config)
                .ocsp_config;
    return server_certificate_config;
  }
};

}  // namespace jni_zero

namespace cronet {

std::unique_ptr<net::test_server::HttpResponse>
NativeTestServerHandleRequestCallback::operator()(
    const net::test_server::HttpRequest& http_request) const {
  return cronet::Java_NativeTestServer_handleRequest(
             jni_zero::AttachCurrentThread(), java_callback_,
             {.http_request = http_request})
      .raw_http_response;
}

int CallbackStreamSocket::Read(net::IOBuffer* buf,
                               int buf_len,
                               net::CompletionOnceCallback callback) {
  if (!Java_NativeTestServer_shouldRead(jni_zero::AttachCurrentThread(),
                                        java_callback_, connection_index_)) {
    return net::ERR_IO_PENDING;
  }
  return transport_->Read(buf, buf_len, std::move(callback));
}

int CallbackStreamSocket::Write(
    net::IOBuffer* buf,
    int buf_len,
    net::CompletionOnceCallback callback,
    const net::NetworkTrafficAnnotationTag& traffic_annotation) {
  if (!Java_NativeTestServer_shouldWrite(jni_zero::AttachCurrentThread(),
                                         java_callback_, connection_index_)) {
    return net::ERR_IO_PENDING;
  }
  return transport_->Write(buf, buf_len, std::move(callback),
                           traffic_annotation);
}

}  // namespace cronet

namespace {

const char kSimplePath[] = "/simple";
const char kEchoHeaderPath[] = "/echo_header?";
const char kEchoMethodPath[] = "/echo_method";
const char kEchoAllHeadersPath[] = "/echo_all_headers";
const char kRedirectToEchoBodyPath[] = "/redirect_to_echo_body";
const char kSetCookiePath[] = "/set_cookie?";
const char kUseEncodingPath[] = "/use_encoding?";
const char kEchoBodyPath[] = "/echo_body";
constexpr char kEchoStreamPath[] = "/echo_stream";
constexpr char kEchoTrailersPath[] = "/echo_trailers";

const char kSimpleResponse[] = "The quick brown fox jumps over the lazy dog.";

std::unique_ptr<net::test_server::HttpResponse> SimpleRequest() {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  http_response->set_content(kSimpleResponse);
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse> UseEncodingInResponse(
    const net::test_server::HttpRequest& request) {
  DCHECK(base::StartsWith(request.relative_url, kUseEncodingPath,
                          base::CompareCase::INSENSITIVE_ASCII));

  // Each of these is a compression of the string "The quick brown fox jumps
  // over the lazy dog\n".
  std::string_view encoding =
      std::string_view(request.relative_url)
          .substr(UNSAFE_TODO(strlen(kUseEncodingPath)));
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  if (encoding == "brotli") {
    static const uint8_t kCompressed[] = {
        0x0b, 0x15, 0x80, 0x54, 0x68, 0x65, 0x20, 0x71, 0x75, 0x69, 0x63, 0x6b,
        0x20, 0x62, 0x72, 0x6f, 0x77, 0x6e, 0x20, 0x66, 0x6f, 0x78, 0x20, 0x6a,
        0x75, 0x6d, 0x70, 0x73, 0x20, 0x6f, 0x76, 0x65, 0x72, 0x20, 0x74, 0x68,
        0x65, 0x20, 0x6c, 0x61, 0x7a, 0x79, 0x20, 0x64, 0x6f, 0x67, 0x03};
    http_response->set_content(base::as_string_view(kCompressed));
    http_response->AddCustomHeader("content-encoding", "br");
  } else if (encoding == "dcb") {
    // Contents of a "Dictionary-Compressed Brotli" stream when:
    // * Dictionary = "A dictionary"
    // * Payload = "This is compressed test data using a test dictionary"
    //
    // Accordingly to draft-ietf-httpbis-compression-dictionary-08 the stream is
    // composed of: a header (magic number "ff:44:43:42" & SHA-256 of
    // Dictionary) and the compressed payload.
    //
    // The compressed payload can be obtained via //third-party/brotli:brotli by
    // passing: --dictionary=Dictionary --input=Payload (make sure to be
    // consistent with the presence of EOL).
    static const uint8_t kCompressed[] = {
        0xff, 0x44, 0x43, 0x42, 0x0a, 0xa3, 0x69, 0x01, 0x4f, 0x7f, 0xab,
        0x37, 0x0b, 0xe9, 0x40, 0x74, 0x69, 0x85, 0x45, 0xc7, 0xbb, 0x93,
        0x2e, 0xc4, 0x61, 0x25, 0x27, 0x8f, 0x37, 0xbf, 0x34, 0xab, 0x02,
        0xa3, 0x5a, 0xec, 0xa1, 0x98, 0x01, 0x80, 0x22, 0xe0, 0x26, 0x4b,
        0x95, 0x5c, 0x19, 0x18, 0x9d, 0xc1, 0xc3, 0x44, 0x0e, 0x5c, 0x6a,
        0x09, 0x9d, 0xf0, 0xb0, 0x01, 0x47, 0x14, 0x87, 0x14, 0x6d, 0xfb,
        0x60, 0x96, 0xdb, 0xae, 0x9e, 0x79, 0x54, 0xe3, 0x69, 0x03, 0x29};
    http_response->set_content(base::as_string_view(kCompressed));
    http_response->AddCustomHeader("content-encoding", "dcb");
  } else if (encoding == "zstd") {
    static const uint8_t kCompressed[] = {
        0x28, 0xb5, 0x2f, 0xfd, 0x24, 0x2c, 0x61, 0x01, 0x00, 0x54, 0x68, 0x65,
        0x20, 0x71, 0x75, 0x69, 0x63, 0x6b, 0x20, 0x62, 0x72, 0x6f, 0x77, 0x6e,
        0x20, 0x66, 0x6f, 0x78, 0x20, 0x6a, 0x75, 0x6d, 0x70, 0x73, 0x20, 0x6f,
        0x76, 0x65, 0x72, 0x20, 0x74, 0x68, 0x65, 0x20, 0x6c, 0x61, 0x7a, 0x79,
        0x20, 0x64, 0x6f, 0x67, 0x0a, 0xe4, 0xa7, 0xbc, 0x87};
    http_response->set_content(base::as_string_view(kCompressed));
    http_response->AddCustomHeader("content-encoding", "zstd");
  }
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse> SetAndEchoCookieInResponse(
    const net::test_server::HttpRequest& request) {
  std::string cookie_line;
  DCHECK(base::StartsWith(request.relative_url, kSetCookiePath,
                          base::CompareCase::INSENSITIVE_ASCII));
  cookie_line =
      request.relative_url.substr(UNSAFE_TODO(strlen(kSetCookiePath)));
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  http_response->set_content(cookie_line);
  http_response->AddCustomHeader("Set-Cookie", cookie_line);
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse> CronetTestRequestHandler(
    net::EmbeddedTestServer* test_server,
    const net::test_server::HttpRequest& request) {
  if (base::StartsWith(request.relative_url, kSimplePath,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return SimpleRequest();
  }
  if (base::StartsWith(request.relative_url, kSetCookiePath,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return SetAndEchoCookieInResponse(request);
  }
  if (base::StartsWith(request.relative_url, kUseEncodingPath,
                       base::CompareCase::INSENSITIVE_ASCII)) {
    return UseEncodingInResponse(request);
  }

  std::unique_ptr<net::test_server::BasicHttpResponse> response(
      new net::test_server::BasicHttpResponse());
  response->set_content_type("text/plain");

  if (request.relative_url == kEchoBodyPath) {
    if (request.has_content) {
      response->set_content(request.content);
    } else {
      response->set_content("Request has no body. :(");
    }
    return std::move(response);
  }

  if (base::StartsWith(request.relative_url, kEchoHeaderPath,
                       base::CompareCase::SENSITIVE)) {
    GURL url = test_server->GetURL(request.relative_url);
    auto it = request.headers.find(url.query());
    if (it != request.headers.end()) {
      response->set_content(it->second);
    } else {
      response->set_content("Header not found. :(");
    }
    return std::move(response);
  }

  if (request.relative_url == kEchoAllHeadersPath) {
    response->set_content(request.all_headers);
    return std::move(response);
  }

  if (request.relative_url == kEchoMethodPath) {
    response->set_content(request.method_string);
    return std::move(response);
  }

  if (request.relative_url == kRedirectToEchoBodyPath) {
    response->set_code(net::HTTP_TEMPORARY_REDIRECT);
    response->AddCustomHeader("Location", kEchoBodyPath);
    return std::move(response);
  }

  // Unhandled requests result in the Embedded test server sending a 404.
  return nullptr;
}

// Echoes each piece of the request body as soon as it arrives, so a test can
// read the echo before its next write. The request headers and method come
// back as "echo-<name>" and "echo-method" response headers. With
// `echo_headers_in_trailers`, they are repeated as trailers.
class EchoStreamResponse final
    : public net::test_server::StreamingRequestHttpResponse {
 public:
  EchoStreamResponse(base::StringPairs echo_headers,
                     bool echo_headers_in_trailers)
      : echo_headers_(std::move(echo_headers)),
        echo_headers_in_trailers_(echo_headers_in_trailers) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    delegate_ = std::move(delegate);
    delegate_->SendResponseHeaders(net::HTTP_OK, "OK", echo_headers_);
  }

  void OnRequestBodyData(std::string_view data) override {
    delegate_->SendContents(data);
  }

  void OnRequestBodyEnd() override {
    if (echo_headers_in_trailers_) {
      delegate_->SendTrailersAndFinish(echo_headers_);
      return;
    }
    delegate_->FinishResponse();
  }

 private:
  const base::StringPairs echo_headers_;
  const bool echo_headers_in_trailers_;
  // The delegate owns this response and outlives these calls.
  base::WeakPtr<net::test_server::HttpResponseDelegate> delegate_;
};

std::unique_ptr<net::test_server::StreamingRequestHttpResponse>
CronetTestStreamingRequestHandler(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != kEchoStreamPath &&
      request.relative_url != kEchoTrailersPath) {
    return nullptr;
  }
  base::StringPairs echo_headers;
  for (const auto& [name, value] : request.headers) {
    // Skip the HTTP/2 pseudo-headers, such as ":path".
    if (!name.starts_with(':')) {
      echo_headers.emplace_back(base::StrCat({"echo-", name}), value);
    }
  }
  echo_headers.emplace_back("echo-method", request.method_string);
  return std::make_unique<EchoStreamResponse>(
      std::move(echo_headers),
      /*echo_headers_in_trailers=*/request.relative_url == kEchoTrailersPath);
}

}  // namespace

namespace cronet {

static long JNI_NativeTestServer_Create(
    JNIEnv* env,
    const std::string& test_files_root,
    const std::string& test_data_dir,
    net::EmbeddedTestServer::Type type,
    net::test_server::HttpConnection::Protocol protocol) {
  base::InitAndroidTestPaths(base::FilePath(test_data_dir));
  return reinterpret_cast<long>(new EmbeddedTestServerAdapter(
      base::FilePath(test_files_root), type, protocol));
}

EmbeddedTestServerAdapter::EmbeddedTestServerAdapter(
    const base::FilePath& test_files_root,
    net::EmbeddedTestServer::Type server_type,
    net::test_server::HttpConnection::Protocol protocol)
    : connection_listener_(std::make_unique<CallbackConnectionListener>()),
      test_server(net::EmbeddedTestServer(server_type, protocol)) {
  test_server.SetConnectionListener(connection_listener_.get());
  test_server.RegisterRequestHandler(
      base::BindRepeating(&CronetTestRequestHandler, &test_server));
  if (protocol == net::test_server::HttpConnection::Protocol::kHttp2) {
    test_server.RegisterStreamingRequestHandler(
        base::BindRepeating(&CronetTestStreamingRequestHandler));
  }
  test_server.ServeFilesFromDirectory(test_files_root);
  net::test_server::RegisterDefaultHandlers(&test_server);
}

void EmbeddedTestServerAdapter::SetSSLConfigWithServerCertificate(
    JNIEnv* env,
    net::EmbeddedTestServer::ServerCertificate server_certificate) {
  test_server.SetSSLConfig(server_certificate);
}

void EmbeddedTestServerAdapter::SetSSLConfigWithServerCertificateConfig(
    JNIEnv* env,
    const NativeTestServerServerCertificateConfig& server_certificate_config) {
  test_server.SetSSLConfig(server_certificate_config.server_certificate_config);
}

EmbeddedTestServerAdapter::~EmbeddedTestServerAdapter() = default;

void EmbeddedTestServerAdapter::EnableConnectProxy(
    JNIEnv* env,
    const std::vector<std::string>& urls) {
  std::vector<net::HostPortPair> destinations;
  for (auto& url : urls) {
    destinations.push_back(net::HostPortPair::FromURL(GURL(url)));
  }
  test_server.EnableConnectProxy(destinations);
}

void EmbeddedTestServerAdapter::SetConnectionCallback(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& callback) {
  connection_listener_->SetCallback(callback);
}

void EmbeddedTestServerAdapter::Destroy(JNIEnv* env) {
  delete this;
}

bool EmbeddedTestServerAdapter::Start(JNIEnv* env) {
  return test_server.Start();
}

int EmbeddedTestServerAdapter::GetPort(JNIEnv* env) {
  return test_server.port();
}

std::string EmbeddedTestServerAdapter::GetHostPort(JNIEnv* env) {
  return net::HostPortPair::FromURL(test_server.base_url()).ToString();
}

std::string EmbeddedTestServerAdapter::GetSimpleURL(JNIEnv* env) {
  return GetFileURL(env, kSimplePath);
}

std::string EmbeddedTestServerAdapter::GetEchoMethodURL(JNIEnv* env) {
  return GetFileURL(env, kEchoMethodPath);
}

std::string EmbeddedTestServerAdapter::GetEchoHeaderURL(
    JNIEnv* env,
    const std::string& header_name) {
  return GetFileURL(env, kEchoHeaderPath + header_name);
}

std::string EmbeddedTestServerAdapter::GetUseEncodingURL(
    JNIEnv* env,
    const std::string& encoding_name) {
  return GetFileURL(env, kUseEncodingPath + encoding_name);
}

std::string EmbeddedTestServerAdapter::GetSetCookieURL(
    JNIEnv* env,
    const std::string& cookie_line) {
  return GetFileURL(env, kSetCookiePath + cookie_line);
}

std::string EmbeddedTestServerAdapter::GetEchoAllHeadersURL(JNIEnv* env) {
  return GetFileURL(env, kEchoAllHeadersPath);
}

std::string EmbeddedTestServerAdapter::GetEchoBodyURL(JNIEnv* env) {
  return GetFileURL(env, kEchoBodyPath);
}

std::string EmbeddedTestServerAdapter::GetEchoStreamURL(JNIEnv* env) {
  return GetFileURL(env, kEchoStreamPath);
}

std::string EmbeddedTestServerAdapter::GetEchoTrailersURL(JNIEnv* env) {
  return GetFileURL(env, kEchoTrailersPath);
}

std::string EmbeddedTestServerAdapter::GetRedirectToEchoBodyURL(JNIEnv* env) {
  return GetFileURL(env, kRedirectToEchoBodyPath);
}

std::string EmbeddedTestServerAdapter::GetExabyteResponseURL(JNIEnv* env) {
  return GetFileURL(env, "/exabyte_response");
}

std::string EmbeddedTestServerAdapter::GetFileURL(
    JNIEnv* env,
    const std::string& file_path) {
  return test_server.GetURL(file_path).spec();
}

void EmbeddedTestServerAdapter::RegisterRequestHandler(
    JNIEnv* env,
    std::unique_ptr<NativeTestServerHandleRequestCallback>&& callback) {
  test_server.RegisterRequestHandler(
      base::BindRepeating(&NativeTestServerHandleRequestCallback::operator(),
                          base::Owned(std::move(callback))));
}

}  // namespace cronet

DEFINE_JNI(NativeTestServer)
