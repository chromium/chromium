// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CRONET_ANDROID_TEST_TEST_SERVER_EMBEDDED_TEST_SERVER_ADAPTER_H_
#define COMPONENTS_CRONET_ANDROID_TEST_TEST_SERVER_EMBEDDED_TEST_SERVER_ADAPTER_H_

#include <memory>
#include <string>
#include <vector>

#include "components/cronet/android/cronet_test_apk_jni/NativeTestServer_shared_jni.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_connection.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
class FilePath;
}  // namespace base

namespace cronet {

class CallbackConnectionListener;
struct NativeTestServerServerCertificateConfig;
class NativeTestServerHandleRequestCallback;

class EmbeddedTestServerAdapter {
 public:
  EmbeddedTestServerAdapter(
      const base::FilePath& test_files_root,
      net::EmbeddedTestServer::Type server_type,
      net::test_server::HttpConnection::Protocol protocol);

  void SetSSLConfigWithServerCertificate(
      net::EmbeddedTestServer::ServerCertificate server_certificate);

  void SetSSLConfigWithServerCertificateConfig(
      const NativeTestServerServerCertificateConfig& server_certificate_config);

  ~EmbeddedTestServerAdapter();

  void Destroy();

  // Starts the server serving files from default test data directory.
  // Returns true if started, false if server is already running.
  bool Start();

  void EnableConnectProxy(const std::vector<std::string>& urls);

  // See NativeTestServer.java. Can be called after Start().
  void SetConnectionCallback(
      jni_zero::JavaRef<JNativeTestServer_ConnectionCallback> callback);

  // Returns port number of the server.
  int GetPort();
  // Returns host:port string of the server.
  std::string GetHostPort();

  // Returns URL which responds with the body "The quick brown fox jumps over
  // the lazy dog".
  std::string GetSimpleURL();
  // Returns URL which respond with echo of the method in response body.
  std::string GetEchoMethodURL();
  // Returns URL which respond with echo of header with |header_name| in
  // response body.
  std::string GetEchoHeaderURL(const std::string& header_name);
  // Returns URL which responds with "The quick brown fox jumps over the lazy
  // dog" in specified encoding.
  std::string GetUseEncodingURL(const std::string& encoding_name);
  // Returns URL which respond with setting cookie to |cookie_line| and echo it
  // in response body.
  std::string GetSetCookieURL(const std::string& cookie_line);
  // Returns URL which echoes all request headers.
  std::string GetEchoAllHeadersURL();
  // Returns URL which echoes data in a request body.
  std::string GetEchoBodyURL();
  // Returns URL which echoes the request body as it arrives. HTTP/2 only.
  std::string GetEchoStreamURL();
  // Same as `GetEchoStreamURL()`, and also echoes the request headers as
  // trailers.
  std::string GetEchoTrailersURL();
  // Returns URL which redirects to URL that echoes data in a request body.
  std::string GetRedirectToEchoBodyURL();
  // Returns a URL that the server will return an Exabyte of data.
  std::string GetExabyteResponseURL();

  // The following URLs will make EmbeddedTestServerAdapter serve a response
  // based on the contents of the corresponding file and its mock-http-headers
  // file.

  // Returns URL which responds with content of file at |file_path|.
  std::string GetFileURL(const std::string& file_path);

  // Returns URL which responds with plain/text success.
  std::string GetSuccessURL() { return GetFileURL("/success.txt"); }

  // Returns URL which redirects to plain/text success.
  std::string GetRedirectURL() { return GetFileURL("/redirect.html"); }

  // Returns URL which redirects to redirect to plain/text success.
  std::string GetMultiRedirectURL() {
    return GetFileURL("/multiredirect.html");
  }

  // Returns URL which responds with status code 404 - page not found..
  std::string GetNotFoundURL() { return GetFileURL("/notfound.html"); }

  // See net::test_server::EmbeddedTestServer::RegisterRequestHandler()
  void RegisterRequestHandler(
      std::unique_ptr<cronet::NativeTestServerHandleRequestCallback>&&
          callback);

 private:
  // Declared before `test_server` so that it outlives the server's IO thread.
  std::unique_ptr<CallbackConnectionListener> connection_listener_;
  net::test_server::EmbeddedTestServer test_server;
};

}  // namespace cronet

#endif  // COMPONENTS_CRONET_ANDROID_TEST_TEST_SERVER_EMBEDDED_TEST_SERVER_ADAPTER_H_
