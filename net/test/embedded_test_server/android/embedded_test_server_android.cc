// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/test/embedded_test_server/android/embedded_test_server_android.h"

#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/test_support_android.h"
#include "base/trace_event/trace_event.h"
#include "net/test/embedded_test_server/http_connection.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/android/net_test_support_provider_jni/EmbeddedTestServerImpl_jni.h"

using jni_zero::JavaRef;

namespace net::test_server {

EmbeddedTestServerAndroid::ConnectionListener::ConnectionListener(
    EmbeddedTestServerAndroid* test_server_android)
    : test_server_android_(test_server_android) {}

EmbeddedTestServerAndroid::ConnectionListener::~ConnectionListener() = default;

std::unique_ptr<StreamSocket>
EmbeddedTestServerAndroid::ConnectionListener::AcceptedSocket(
    std::unique_ptr<StreamSocket> socket) {
  test_server_android_->AcceptedSocket(static_cast<const void*>(socket.get()));
  return socket;
}

void EmbeddedTestServerAndroid::ConnectionListener::ReadFromSocket(
    const StreamSocket& socket,
    int rv) {
  test_server_android_->ReadFromSocket(static_cast<const void*>(&socket));
}

EmbeddedTestServerAndroid::EmbeddedTestServerAndroid(
    JNIEnv* env,
    JavaRef<JEmbeddedTestServerImpl> jobj,
    ServerProtocol protocol)
    : java_server_(jobj),
      test_server_(protocol == ServerProtocol::kHttp
                       ? EmbeddedTestServer::TYPE_HTTP
                       : EmbeddedTestServer::TYPE_HTTPS,
                   protocol == ServerProtocol::kHttpsWithHttp2
                       ? HttpConnection::Protocol::kHttp2
                       : HttpConnection::Protocol::kHttp1),
      connection_listener_(this) {
  test_server_.SetConnectionListener(&connection_listener_);
  java_server_->setNativePtr(env, reinterpret_cast<intptr_t>(this));

  // Register the request monitor to capture request headers.
  test_server_.RegisterRequestMonitor(
      base::BindRepeating(&EmbeddedTestServerAndroid::MonitorResourceRequest,
                          base::Unretained(this)));
}

EmbeddedTestServerAndroid::~EmbeddedTestServerAndroid() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_server_->clearNativePtr(env);
}

bool EmbeddedTestServerAndroid::Start(int32_t port) {
  return test_server_.Start(static_cast<int>(port));
}

std::string EmbeddedTestServerAndroid::GetRootCertPemPath() const {
  return test_server_.GetRootCertPemPath().value();
}

bool EmbeddedTestServerAndroid::ShutdownAndWaitUntilComplete() {
  return test_server_.ShutdownAndWaitUntilComplete();
}

std::string EmbeddedTestServerAndroid::GetURL(
    const std::string& relative_url) const {
  return test_server_.GetURL(relative_url).spec();
}

std::string EmbeddedTestServerAndroid::GetURLWithHostName(
    const std::string& hostname,
    const std::string& relative_url) const {
  return test_server_.GetURL(hostname, relative_url).spec();
}

std::vector<std::string> EmbeddedTestServerAndroid::GetRequestHeadersForUrl(
    const std::string& relative_url) {
  base::AutoLock auto_lock(lock_);
  CHECK(requests_by_path_.contains(relative_url)) << relative_url;

  // Copy headers from HttpRequest::HeaderMap to std::vector for passing them to
  // Java. For the required SDK version in Cronet, std::map is not available
  // (see the comment in IEmbeddedTestServerImpl.aidl for details). The vector
  // alternates between header names (even indices) and their corresponding
  // values (odd indices).
  std::vector<std::string> headers;
  for (auto [key, value] : requests_by_path_[relative_url].headers) {
    headers.push_back(key);
    headers.push_back(value);
  }
  return headers;
}

int EmbeddedTestServerAndroid::GetRequestCountForUrl(
    const std::string& relative_url) {
  base::AutoLock auto_lock(lock_);
  auto it = requests_by_path_.find(relative_url);
  if (it == requests_by_path_.end()) {
    return 0;
  }
  return it->second.count;
}

void EmbeddedTestServerAndroid::AddDefaultHandlers(
    const std::string& directory_path) {
  test_server_.AddDefaultHandlers(base::FilePath(directory_path));
}

void EmbeddedTestServerAndroid::SetSSLConfig(int32_t jserver_certificate) {
  test_server_.SetSSLConfig(
      static_cast<EmbeddedTestServer::ServerCertificate>(jserver_certificate));
}

typedef std::unique_ptr<HttpResponse> (*HandleRequestPtr)(
    const HttpRequest& request);

void EmbeddedTestServerAndroid::RegisterRequestHandler(int64_t handler) {
  HandleRequestPtr handler_ptr = reinterpret_cast<HandleRequestPtr>(handler);
  test_server_.RegisterRequestHandler(base::BindRepeating(handler_ptr));
}

void EmbeddedTestServerAndroid::ServeFilesFromDirectory(
    const std::string& directory_path) {
  test_server_.ServeFilesFromDirectory(base::FilePath(directory_path));
}

void EmbeddedTestServerAndroid::AcceptedSocket(const void* socket_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_server_->acceptedSocket(env, reinterpret_cast<intptr_t>(socket_id));
}

void EmbeddedTestServerAndroid::ReadFromSocket(const void* socket_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_server_->readFromSocket(env, reinterpret_cast<intptr_t>(socket_id));
}

void EmbeddedTestServerAndroid::Destroy() {
  delete this;
}

static void JNI_EmbeddedTestServerImpl_Init(
    JNIEnv* env,
    JavaRef<JEmbeddedTestServerImpl> jobj,
    const std::string& test_data_dir,
    EmbeddedTestServerAndroid::ServerProtocol protocol) {
  TRACE_EVENT0("native", "EmbeddedTestServerAndroid::Init");
  base::InitAndroidTestPaths(base::FilePath(test_data_dir));

  // Bare new does not leak here because the instance deletes itself when it
  // receives a Destroy() call its Java counterpart. The Java counterpart owns
  // the instance created here.
  new EmbeddedTestServerAndroid(env, jobj, protocol);
}

void EmbeddedTestServerAndroid::MonitorResourceRequest(
    const net::test_server::HttpRequest& request) {
  base::AutoLock auto_lock(lock_);

  // Currently, when multiple requests are sent to the same URL, only the first
  // request can record the headers.
  std::string path = request.GetURL().PathForRequest();
  auto it = requests_by_path_.find(path);
  if (it != requests_by_path_.end()) {
    it->second.count++;
    return;
  }

  RequestInfoByPath info;
  info.headers = request.headers;
  info.count++;
  requests_by_path_.emplace(path, std::move(info));
}

EmbeddedTestServerAndroid::RequestInfoByPath::RequestInfoByPath() = default;
EmbeddedTestServerAndroid::RequestInfoByPath::~RequestInfoByPath() = default;

EmbeddedTestServerAndroid::RequestInfoByPath::RequestInfoByPath(
    EmbeddedTestServerAndroid::RequestInfoByPath&& other) = default;
EmbeddedTestServerAndroid::RequestInfoByPath&
EmbeddedTestServerAndroid::RequestInfoByPath::operator=(
    EmbeddedTestServerAndroid::RequestInfoByPath&& other) = default;
EmbeddedTestServerAndroid::RequestInfoByPath::RequestInfoByPath(
    const EmbeddedTestServerAndroid::RequestInfoByPath& other) = default;
EmbeddedTestServerAndroid::RequestInfoByPath&
EmbeddedTestServerAndroid::RequestInfoByPath::operator=(
    const EmbeddedTestServerAndroid::RequestInfoByPath& other) = default;

}  // namespace net::test_server

DEFINE_JNI(EmbeddedTestServerImpl)
