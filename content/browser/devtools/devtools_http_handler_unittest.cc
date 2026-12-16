// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_http_handler.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/devtools_manager.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/devtools_socket_factory.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_devtools_agent_host.h"
#include "content/public/test/test_utils.h"
#include "net/base/address_list.h"
#include "net/base/completion_once_callback.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/base/test_completion_callback.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/server/http_server_request_info.h"
#include "net/socket/server_socket.h"
#include "net/socket/tcp_client_socket.h"
#include "net/socket/tcp_server_socket.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Return;

const uint16_t kDummyPort = 4321;

class DummyServerSocket : public net::ServerSocket {
 public:
  // net::ServerSocket "implementation"
  int Listen(const net::IPEndPoint& address,
             int backlog,
             std::optional<bool> ipv6_only) override {
    return net::OK;
  }

  int GetLocalAddress(net::IPEndPoint* address) const override {
    *address = net::IPEndPoint(net::IPAddress::IPv4Localhost(), kDummyPort);
    return net::OK;
  }

  int Accept(std::unique_ptr<net::StreamSocket>* socket,
             net::CompletionOnceCallback callback) override {
    return net::ERR_IO_PENDING;
  }
};

class DummyServerSocketFactory : public DevToolsSocketFactory {
 public:
  DummyServerSocketFactory(base::OnceClosure create_socket_callback,
                           base::OnceClosure shutdown_callback)
      : create_socket_callback_(std::move(create_socket_callback)),
        shutdown_callback_(std::move(shutdown_callback)) {}

  ~DummyServerSocketFactory() override {
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                        std::move(shutdown_callback_));
  }

 protected:
  std::unique_ptr<net::ServerSocket> CreateForHttpServer() override {
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                        std::move(create_socket_callback_));
    return std::make_unique<DummyServerSocket>();
  }

  std::unique_ptr<net::ServerSocket> CreateForTethering(
      std::string* out_name) override {
    return nullptr;
  }

  base::OnceClosure create_socket_callback_;
  base::OnceClosure shutdown_callback_;
};

class FailingServerSocketFactory : public DummyServerSocketFactory {
 public:
  FailingServerSocketFactory(base::OnceClosure create_socket_callback,
                             base::OnceClosure shutdown_callback)
      : DummyServerSocketFactory(std::move(create_socket_callback),
                                 std::move(shutdown_callback)) {}

 private:
  std::unique_ptr<net::ServerSocket> CreateForHttpServer() override {
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                        std::move(create_socket_callback_));
    return nullptr;
  }
};

class TCPServerSocketFactory : public DummyServerSocketFactory {
 public:
  TCPServerSocketFactory(base::OnceClosure create_socket_callback,
                         base::OnceClosure shutdown_callback)
      : DummyServerSocketFactory(std::move(create_socket_callback),
                                 std::move(shutdown_callback)) {}

  int port() { return port_; }

 private:
  std::unique_ptr<net::ServerSocket> CreateForHttpServer() override {
    std::unique_ptr<net::ServerSocket> socket(
        new net::TCPServerSocket(nullptr, net::NetLogSource()));
    while (socket->ListenWithAddressAndPort("127.0.0.1", port_, 10) !=
           net::OK) {
      if (++port_ > kDummyPort + 100)
        return nullptr;
    }
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                        std::move(create_socket_callback_));
    return socket;
  }

  int port_ = kDummyPort;
};

class MockDevToolsManagerDelegate : public DevToolsManagerDelegate {
 public:
  static MockDevToolsManagerDelegate* last_instance;
  MockDevToolsManagerDelegate() {
    last_instance = this;
    EXPECT_CALL(*this, SetActiveWebSocketConnections(testing::_))
        .Times(testing::AtLeast(0));
    EXPECT_CALL(*this, ClientAttached(testing::_)).Times(testing::AtLeast(0));
    ON_CALL(*this, AllowInspectingTarget(testing::_))
        .WillByDefault(testing::Return(true));
    ON_CALL(*this, ShouldIssueDebuggingAuthTokens())
        .WillByDefault(testing::Return(true));
  }
  MOCK_METHOD(scoped_refptr<DevToolsAgentHost>,
              CreateNewTarget,
              (const GURL& url, TargetType target_type, bool new_window),
              (override));
  MOCK_METHOD(void,
              TargetCreatedFromHttpRequest,
              (DevToolsAgentHost*, const net::IPEndPoint&),
              (override));
  MOCK_METHOD(DevToolsAgentHost::List,
              RemoteDebuggingTargets,
              (TargetType target_type),
              (override));
  MOCK_METHOD(void,
              AcceptDebugging,
              (base::OnceCallback<void(AcceptConnectionResult)> callback),
              (override));
  MOCK_METHOD(bool, ShouldIssueDebuggingAuthTokens, (), (const, override));
  MOCK_METHOD(void,
              SetActiveWebSocketConnections,
              (size_t count),
              (override));
  MOCK_METHOD(bool,
              AllowInspectingTarget,
              (DevToolsAgentHost*),
              (override));
  MOCK_METHOD(void,
              ClientAttached,
              (DevToolsAgentHostClientChannel*),
              (override));
};

MockDevToolsManagerDelegate* MockDevToolsManagerDelegate::last_instance =
    nullptr;

class MockDevToolsAgentHostWithType : public MockDevToolsAgentHost {
 public:
  explicit MockDevToolsAgentHostWithType(const std::string& type)
      : type_(type) {}

  std::string GetType() override { return type_; }

 private:
  ~MockDevToolsAgentHostWithType() override = default;

  std::string type_;
};

class BrowserClient : public ContentBrowserClient {
 public:
  BrowserClient() {}
  ~BrowserClient() override {}
  std::unique_ptr<content::DevToolsManagerDelegate>
  CreateDevToolsManagerDelegate() override {
    return std::make_unique<MockDevToolsManagerDelegate>();
  }
};

}

class DevToolsHttpHandlerTest : public testing::Test {
 public:
  DevToolsHttpHandlerTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP) {}

  void SetUp() override {
    content_client_ = std::make_unique<ContentClient>();
    browser_content_client_ = std::make_unique<BrowserClient>();
    original_client_ =
        SetBrowserClientForTesting(browser_content_client_.get());
    DevToolsManager::ShutdownForTests();
  }

  void TearDown() override {
    SetBrowserClientForTesting(original_client_);
    DevToolsManager::ShutdownForTests();
  }

 private:
  std::unique_ptr<ContentClient> content_client_;
  std::unique_ptr<ContentBrowserClient> browser_content_client_;
  raw_ptr<ContentBrowserClient> original_client_ = nullptr;
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(DevToolsHttpHandlerTest, TestStartStop) {
  base::RunLoop run_loop, run_loop_2;
  auto factory = std::make_unique<DummyServerSocketFactory>(
      run_loop.QuitClosure(), run_loop_2.QuitClosure());
  DevToolsAgentHost::StartRemoteDebuggingServer(
      std::move(factory), base::FilePath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();
}

TEST_F(DevToolsHttpHandlerTest, TestServerSocketFailed) {
  base::RunLoop run_loop, run_loop_2;
  auto factory = std::make_unique<FailingServerSocketFactory>(
      run_loop.QuitClosure(), run_loop_2.QuitClosure());
  LOG(INFO) << "Following error message is expected:";
  DevToolsAgentHost::StartRemoteDebuggingServer(
      std::move(factory), base::FilePath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  for (int i = 0; i < 5; i++)
    RunAllPendingInMessageLoop(BrowserThread::UI);
  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();
}

TEST_F(DevToolsHttpHandlerTest, TestDevToolsActivePort) {
  base::RunLoop run_loop, run_loop_2;
  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
  auto factory = std::make_unique<DummyServerSocketFactory>(
      run_loop.QuitClosure(), run_loop_2.QuitClosure());

  DevToolsAgentHost::StartRemoteDebuggingServer(
      std::move(factory), temp_dir.GetPath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();

  // Now make sure the DevToolsActivePort was written into the
  // temporary directory and its contents are as expected.
  base::FilePath active_port_file =
      temp_dir.GetPath().Append(kDevToolsActivePortFileName);
  EXPECT_TRUE(base::PathExists(active_port_file));
  std::string file_contents;
  EXPECT_TRUE(base::ReadFileToString(active_port_file, &file_contents));
  std::vector<std::string> tokens = base::SplitString(
      file_contents, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  int port = 0;
  EXPECT_TRUE(base::StringToInt(tokens[0], &port));
  EXPECT_EQ(static_cast<int>(kDummyPort), port);
}

TEST_F(DevToolsHttpHandlerTest, MutatingActionsiRequireSafeVerb) {
  base::RunLoop run_loop, run_loop_2;
  auto* factory = new TCPServerSocketFactory(run_loop.QuitClosure(),
                                             run_loop_2.QuitClosure());
  DevToolsAgentHost::StartRemoteDebuggingServer(
      base::WrapUnique(factory), base::FilePath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  int port = factory->port();

  net::TestDelegate delegate;
  GURL url(base::StringPrintf("http://127.0.0.1:%d/json/new", port));
  auto request_context = net::CreateTestURLRequestContextBuilder()->Build();
  auto request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);
  EXPECT_EQ(405, request->response_info().headers->response_code());

  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("POST");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);
  EXPECT_EQ(405, request->response_info().headers->response_code());

  scoped_refptr<DevToolsAgentHost> created_host =
      base::MakeRefCounted<MockDevToolsAgentHost>();
  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      CreateNewTarget(GURL("about:blank"), DevToolsManagerDelegate::kFrame,
                      /*new_window=*/false))
      .WillOnce(Return(created_host));
  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      TargetCreatedFromHttpRequest(
          created_host.get(),
          testing::AllOf(
              testing::Property(
                  &net::IPEndPoint::address,
                  testing::Property(&net::IPAddress::IsLoopback, true)),
              testing::Property(&net::IPEndPoint::port, testing::Ne(0)))));

  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);
  EXPECT_EQ(200, request->response_info().headers->response_code());

  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();
}

TEST_F(DevToolsHttpHandlerTest, TestJsonNew) {
  base::RunLoop run_loop, run_loop_2;
  auto* factory = new TCPServerSocketFactory(run_loop.QuitClosure(),
                                             run_loop_2.QuitClosure());
  DevToolsAgentHost::StartRemoteDebuggingServer(
      base::WrapUnique(factory), base::FilePath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  int port = factory->port();
  net::TestDelegate delegate;

  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      CreateNewTarget(GURL("about:blank"), DevToolsManagerDelegate::kFrame,
                      /*new_window=*/false));
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              TargetCreatedFromHttpRequest(testing::_, testing::_))
      .Times(0);
  GURL url(base::StringPrintf("http://127.0.0.1:%d/json/new", port));
  auto request_context = net::CreateTestURLRequestContextBuilder()->Build();
  auto request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);

  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      CreateNewTarget(GURL("http://example.com"),
                      DevToolsManagerDelegate::kFrame, /*new_window=*/false));
  url = GURL(base::StringPrintf(
      "http://127.0.0.1:%d/json/new?%s", port,
      base::EscapeQueryParamValue("http://example.com", true).c_str()));
  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);

  scoped_refptr<DevToolsAgentHost> tab_host =
      base::MakeRefCounted<MockDevToolsAgentHost>();
  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      CreateNewTarget(GURL("http://example.com"), DevToolsManagerDelegate::kTab,
                      /*new_window=*/false))
      .WillOnce(Return(tab_host));
  EXPECT_CALL(
      *MockDevToolsManagerDelegate::last_instance,
      TargetCreatedFromHttpRequest(
          tab_host.get(),
          testing::AllOf(
              testing::Property(
                  &net::IPEndPoint::address,
                  testing::Property(&net::IPAddress::IsLoopback, true)),
              testing::Property(&net::IPEndPoint::port, testing::Ne(0)))));
  url = GURL(base::StringPrintf(
      "http://127.0.0.1:%d/json/new?%s&for_tab", port,
      base::EscapeQueryParamValue("http://example.com", true).c_str()));
  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);

  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();
}

TEST_F(DevToolsHttpHandlerTest, TestJsonList) {
  base::RunLoop run_loop, run_loop_2;
  auto* factory = new TCPServerSocketFactory(run_loop.QuitClosure(),
                                             run_loop_2.QuitClosure());
  DevToolsAgentHost::StartRemoteDebuggingServer(
      base::WrapUnique(factory), base::FilePath(), base::FilePath());
  // Our dummy socket factory will post a quit message once the server will
  // become ready.
  run_loop.Run();
  int port = factory->port();
  net::TestDelegate delegate;

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              RemoteDebuggingTargets(DevToolsManagerDelegate::kFrame));
  GURL url(base::StringPrintf("http://127.0.0.1:%d/json", port));
  auto request_context = net::CreateTestURLRequestContextBuilder()->Build();
  auto request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              RemoteDebuggingTargets(DevToolsManagerDelegate::kFrame))
      .WillOnce(Return(std::vector<scoped_refptr<DevToolsAgentHost>>{
          base::MakeRefCounted<MockDevToolsAgentHostWithType>("service_worker"),
          base::MakeRefCounted<MockDevToolsAgentHostWithType>("tab")}));
  url = GURL(base::StringPrintf("http://127.0.0.1:%d/json/list", port));
  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.data_received(),
              HasSubstr(R"("type": "service_worker")"));
  EXPECT_THAT(delegate.data_received(), Not(HasSubstr(R"("type": "tab")")));

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              RemoteDebuggingTargets(DevToolsManagerDelegate::kTab))
      .WillOnce(Return(std::vector<scoped_refptr<DevToolsAgentHost>>{
          base::MakeRefCounted<MockDevToolsAgentHostWithType>("service_worker"),
          base::MakeRefCounted<MockDevToolsAgentHostWithType>("tab")}));
  url = GURL(base::StringPrintf("http://127.0.0.1:%d/json/list?for_tab", port));
  request = request_context->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->set_method("PUT");
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.data_received(),
              HasSubstr(R"("type": "service_worker")"));
  EXPECT_THAT(delegate.data_received(), HasSubstr(R"("type": "tab")"));

  DevToolsAgentHost::StopRemoteDebuggingServer();
  // Make sure the handler actually stops.
  run_loop_2.Run();
}

class DevToolsHttpHandlerWithServerTest : public DevToolsHttpHandlerTest {
 public:
  DevToolsHttpHandlerWithServerTest() = default;

  int StartServer(DevToolsAgentHost::RemoteDebuggingServerMode mode =
                      DevToolsAgentHost::RemoteDebuggingServerMode::kDefault,
                  const base::FilePath& debug_frontend_dir = base::FilePath()) {
    std::unique_ptr<TCPServerSocketFactory> factory =
        std::make_unique<TCPServerSocketFactory>(run_loop_.QuitClosure(),
                                                 run_loop_2_.QuitClosure());
    TCPServerSocketFactory* factory_raw = factory.get();

    DevToolsAgentHost::StartRemoteDebuggingServer(
        std::move(factory), base::FilePath(), debug_frontend_dir, mode);
    // Our dummy socket factory will post a quit message once the server will
    // become ready.
    run_loop_.Run();
    return factory_raw->port();
  }

  void StopServer() {
    DevToolsAgentHost::StopRemoteDebuggingServer();
    run_loop_2_.Run();
  }

  std::unique_ptr<net::URLRequest> RunRequestUntilCompletion(
      std::string url,
      std::map<std::string, std::string> headers = {},
      std::string* response_body = nullptr) {
    net::TestDelegate delegate;
    auto request = request_context_->CreateRequest(
        GURL(url), net::DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    for (auto const& [key, value] : headers) {
      request->SetExtraRequestHeaderByName(key, value, true);
    }

    request->Start();
    delegate.RunUntilComplete();
    EXPECT_GE(delegate.request_status(), 0);
    if (response_body) {
      *response_body = delegate.data_received();
    }
    return request;
  }

 protected:
  std::unique_ptr<net::URLRequestContext> request_context_ =
      net::CreateTestURLRequestContextBuilder()->Build();
  base::RunLoop run_loop_;
  base::RunLoop run_loop_2_;
};

TEST_F(DevToolsHttpHandlerWithServerTest, JsonVersionIncludesFilePathStyle) {
  int port = StartServer();

  GURL url(base::StringPrintf("http://127.0.0.1:%d/json/version", port));
  net::TestDelegate delegate;
  auto request = request_context_->CreateRequest(
      url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_GE(delegate.request_status(), 0);
  std::string response_body = delegate.data_received();

  StopServer();

  std::optional<base::Value> response = base::JSONReader::Read(
      response_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(response.has_value());
  const base::DictValue* dict = response->GetIfDict();
  ASSERT_NE(dict, nullptr);
  const std::string* file_path_style = dict->FindString("File-Path-Style");
  ASSERT_NE(file_path_style, nullptr);
#if BUILDFLAG(IS_WIN)
  EXPECT_EQ("windows", *file_path_style);
#elif BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
  EXPECT_EQ("posix", *file_path_style);
#else
#error Unsupported native file path style
#endif
}

class DevToolsWebSocketHandlerTest : public DevToolsHttpHandlerWithServerTest {
 public:
  DevToolsWebSocketHandlerTest() = default;

  std::string GetWebSocketDebuggingURL(int port) {
    GURL url(base::StringPrintf("http://127.0.0.1:%d/json/version", port));
    net::TestDelegate delegate;
    auto request = request_context_->CreateRequest(
        url, net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_GE(delegate.request_status(), 0);
    std::optional<base::Value> response = base::JSONReader::Read(
        delegate.data_received(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    base::DictValue* dict = response->GetIfDict();
    // Compute HTTP upgrade request URL.
    std::string debugging_url = *dict->FindString("webSocketDebuggerUrl");
    std::string prefix = "ws://";
    return "http://" + debugging_url.substr(prefix.length());
  }
};

TEST_F(DevToolsWebSocketHandlerTest,
       TestRejectsWebSocketConnectionsWithOrigin) {
  int port = StartServer();

  std::string debugging_url = GetWebSocketDebuggingURL(port);

  // Accepts an upgrade request without an Origin header.
  auto request =
      RunRequestUntilCompletion(debugging_url, {
                                                   {"connection", "upgrade"},
                                                   {"upgrade", "websocket"},
                                               });
  // This error is expected because it's not a well-formed WS request.
  // It means that the request is accepted by the server though.
  EXPECT_EQ(request->GetResponseCode(), 500);

  // Accepts an upgrade request with an Origin matching the server's origin.
  request = RunRequestUntilCompletion(
      debugging_url,
      {{"connection", "upgrade"},
       {"upgrade", "websocket"},
       {"origin", base::StringPrintf("http://127.0.0.1:%d", port)}});
  EXPECT_EQ(request->GetResponseCode(), 500);

  // Denies an upgrade request with an Origin header.
  request = RunRequestUntilCompletion(debugging_url,
                                      {{"connection", "upgrade"},
                                       {"upgrade", "websocket"},
                                       {"origin", "http://localhost"}});
  EXPECT_EQ(request->GetResponseCode(), 403);

  StopServer();
}

TEST_F(DevToolsWebSocketHandlerTest, TestAllowsCLIOverrideAllowsOriginsStar) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kRemoteAllowOrigins, "*");
  int port = StartServer();

  std::string debugging_url = GetWebSocketDebuggingURL(port);

  auto request = RunRequestUntilCompletion(debugging_url,
                                           {
                                               {"connection", "upgrade"},
                                               {"upgrade", "websocket"},
                                               {"origin", "http://localhost"},
                                           });
  // This error is expected because it's not a well-formed WS request.
  // It means that the request is accepted by the server though.
  EXPECT_EQ(request->GetResponseCode(), 500);

  StopServer();
}

TEST_F(DevToolsWebSocketHandlerTest, TestRejectsForbiddenHostHeader) {
  int port = StartServer();

  std::string debugging_url = GetWebSocketDebuggingURL(port);

  auto request =
      RunRequestUntilCompletion(debugging_url, {
                                                   {"connection", "upgrade"},
                                                   {"upgrade", "websocket"},
                                                   {"host", "attacker.com"},
                                               });
  EXPECT_EQ(request->GetResponseCode(), 500);

  StopServer();
}

TEST_F(DevToolsWebSocketHandlerTest, TestAllowsCLIOverrideAllowsOrigins) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kRemoteAllowOrigins, "http://localhost");
  int port = StartServer();

  std::string debugging_url = GetWebSocketDebuggingURL(port);

  auto request = RunRequestUntilCompletion(debugging_url,
                                           {
                                               {"connection", "upgrade"},
                                               {"upgrade", "websocket"},
                                               {"origin", "http://localhost"},
                                           });
  // This error is expected because it's not a well-formed WS request.
  // It means that the request is accepted by the server though.
  EXPECT_EQ(request->GetResponseCode(), 500);

  // Same origin as the server is still allowed even when --remote-allow-origins
  // specifies a different origin.
  request = RunRequestUntilCompletion(
      debugging_url,
      {
          {"connection", "upgrade"},
          {"upgrade", "websocket"},
          {"origin", base::StringPrintf("http://127.0.0.1:%d", port)},
      });
  EXPECT_EQ(request->GetResponseCode(), 500);

  request = RunRequestUntilCompletion(debugging_url,
                                      {
                                          {"connection", "upgrade"},
                                          {"upgrade", "websocket"},
                                          {"origin", "http://127.0.0.1"},
                                      });
  EXPECT_EQ(request->GetResponseCode(), 403);

  StopServer();
}

class DevToolsHttpHandlerWithApprovalTest
    : public DevToolsHttpHandlerWithServerTest {
 public:
  int StartServer() {
    return DevToolsHttpHandlerWithServerTest::StartServer(
        DevToolsAgentHost::RemoteDebuggingServerMode::kWithApprovalOnly);
  }

  // Performs a WebSocket handshake and returns the response headers. Closes
  // the connection on return, unless `socket_out` is set. In that case, the
  // caller owns the open connection.
  scoped_refptr<net::HttpResponseHeaders> PerformWebSocketHandshake(
      int port,
      std::string_view path,
      const base::StringPairs& extra_headers = {},
      std::unique_ptr<net::TCPClientSocket>* socket_out = nullptr) {
    net::AddressList addresses(
        net::IPEndPoint(net::IPAddress::IPv4Localhost(), port));
    auto owned_socket = std::make_unique<net::TCPClientSocket>(
        addresses, nullptr, nullptr, nullptr, net::NetLogSource(),
        net::handles::kInvalidNetworkHandle);
    net::TCPClientSocket& socket = *owned_socket;
    net::TestCompletionCallback connect_callback;
    int rv =
        connect_callback.GetResult(socket.Connect(connect_callback.callback()));
    EXPECT_EQ(net::OK, rv);
    if (rv != net::OK) {
      return nullptr;
    }

    std::string request = base::StringPrintf(
        "GET %s HTTP/1.1\r\n"
        "Host: 127.0.0.1:%d\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n",
        std::string(path).c_str(), port);
    for (const auto& [name, value] : extra_headers) {
      base::StringAppendF(&request, "%s: %s\r\n", name.c_str(), value.c_str());
    }
    request.append("\r\n");

    auto write_buf = base::MakeRefCounted<net::DrainableIOBuffer>(
        base::MakeRefCounted<net::StringIOBuffer>(request), request.size());
    while (write_buf->BytesRemaining() > 0) {
      net::TestCompletionCallback write_callback;
      int written = write_callback.GetResult(socket.Write(
          write_buf.get(), write_buf->BytesRemaining(),
          write_callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));
      EXPECT_GT(written, 0);
      if (written <= 0) {
        return nullptr;
      }
      write_buf->DidConsume(written);
    }

    std::string response;
    auto read_buf = base::MakeRefCounted<net::IOBufferWithSize>(2048);
    while (net::HttpUtil::LocateEndOfHeaders(base::as_byte_span(response)) ==
           std::string::npos) {
      net::TestCompletionCallback read_callback;
      int bytes_read = read_callback.GetResult(socket.Read(
          read_buf.get(), read_buf->size(), read_callback.callback()));
      EXPECT_GT(bytes_read, 0);
      if (bytes_read <= 0) {
        return nullptr;
      }
      response.append(read_buf->data(), bytes_read);
    }

    size_t end_of_headers =
        net::HttpUtil::LocateEndOfHeaders(base::as_byte_span(response));
    if (socket_out) {
      *socket_out = std::move(owned_socket);
    }
    return base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(
            std::string_view(response.data(), end_of_headers)));
  }

  // Waits until the handler reports `count` open WebSocket connections. At
  // that time, the handler already posted the task of an elapsed expiry timer
  // to the UI thread. That task runs before the handler gets a later request.
  void WaitForActiveWebSocketConnections(size_t count) {
    base::RunLoop run_loop;
    base::RepeatingClosure quit = run_loop.QuitClosure();
    EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
                SetActiveWebSocketConnections(count))
        .WillRepeatedly([quit](size_t) { quit.Run(); });
    run_loop.Run();
  }

  static void AllowDebugging(
      base::OnceCallback<void(DevToolsManagerDelegate::AcceptConnectionResult)>
          callback) {
    std::move(callback).Run(
        DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
  }
};

TEST_F(DevToolsHttpHandlerWithApprovalTest, JsonRequestsReturn404) {
  int port = StartServer();

  auto request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json", port));
  EXPECT_EQ(404, request->response_info().headers->response_code());

  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/list", port));
  EXPECT_EQ(404, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       DiscoveryAndFrontendPagesReturn404) {
  int port = StartServer();

  auto request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/", port));
  EXPECT_EQ(404, request->response_info().headers->response_code());

  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/devtools/inspector.html", port));
  EXPECT_EQ(404, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketConnectionRequiresApprovalAllow) {
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .WillOnce(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
          });
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              SetActiveWebSocketConnections(1));

  std::string url =
      base::StringPrintf("http://127.0.0.1:%d/devtools/browser", port);
  auto request = RunRequestUntilCompletion(
      url, {{"connection", "upgrade"}, {"upgrade", "websocket"}});

  // This error is expected because it's not a well-formed WS request.
  // It means that the request is accepted by the server though.
  EXPECT_EQ(500, request->response_info().headers->response_code());

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              SetActiveWebSocketConnections(0));
  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketConnectionRequiresApprovalDeny) {
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .WillOnce(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kDeny);
          });

  std::string url =
      base::StringPrintf("http://127.0.0.1:%d/devtools/browser", port);
  auto request = RunRequestUntilCompletion(
      url, {{"connection", "upgrade"}, {"upgrade", "websocket"}});
  EXPECT_EQ(403, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       NonBrowserWebSocketConnectionIsRejected) {
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .Times(0);
  std::string url =
      base::StringPrintf("http://127.0.0.1:%d/devtools/page/test", port);
  auto request = RunRequestUntilCompletion(
      url, {{"connection", "upgrade"}, {"upgrade", "websocket"}});

  EXPECT_EQ(403, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketApprovalIssuesAuthTokenAndAcceptsSubsequentRequest) {
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .WillOnce(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
          });
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              SetActiveWebSocketConnections(testing::_))
      .Times(testing::AtLeast(1));

  scoped_refptr<net::HttpResponseHeaders> headers1 =
      PerformWebSocketHandshake(port, "/devtools/browser");
  ASSERT_NE(headers1, nullptr);
  EXPECT_EQ(101, headers1->response_code());
  std::optional<std::string> token =
      headers1->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(token.has_value());
  EXPECT_FALSE(token->empty());

  // Second request with valid token does not invoke AcceptDebugging (the
  // WillOnce expectation above enforces a total cardinality of 1).
  scoped_refptr<net::HttpResponseHeaders> headers2 = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", *token}});
  ASSERT_NE(headers2, nullptr);
  EXPECT_EQ(101, headers2->response_code());

  // Non-browser WebSocket request with valid token is still rejected with 403.
  scoped_refptr<net::HttpResponseHeaders> page_headers =
      PerformWebSocketHandshake(port, "/devtools/page/test",
                                {{"X-DevTools-Auth-Token", *token}});
  ASSERT_NE(page_headers, nullptr);
  EXPECT_EQ(403, page_headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketInvalidAuthTokenFallsBackToApproval) {
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .WillOnce(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
          });

  scoped_refptr<net::HttpResponseHeaders> headers = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", "invalid-token"}});
  ASSERT_NE(headers, nullptr);
  EXPECT_EQ(101, headers->response_code());
  std::optional<std::string> new_token =
      headers->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(new_token.has_value());
  EXPECT_FALSE(new_token->empty());
  EXPECT_NE("invalid-token", *new_token);

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketApprovalDoesNotIssueAuthTokenWhenDelegateDisallows) {
  int port = StartServer();
  ON_CALL(*MockDevToolsManagerDelegate::last_instance,
          ShouldIssueDebuggingAuthTokens())
      .WillByDefault(testing::Return(false));
  // Each connection shows the approval dialog.
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .Times(2)
      .WillRepeatedly(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
          });

  for (int i = 0; i < 2; ++i) {
    scoped_refptr<net::HttpResponseHeaders> headers =
        PerformWebSocketHandshake(port, "/devtools/browser");
    ASSERT_NE(headers, nullptr);
    EXPECT_EQ(101, headers->response_code());
    EXPECT_FALSE(headers->HasHeader("X-DevTools-Auth-Token"));
  }

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       WebSocketIssuedAuthTokenIsIgnoredWhenDelegateDisallows) {
  int port = StartServer();
  // The second connection sends a valid token, but shows the approval dialog.
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .Times(2)
      .WillRepeatedly(
          [](base::OnceCallback<void(
                 DevToolsManagerDelegate::AcceptConnectionResult)> callback) {
            std::move(callback).Run(
                DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
          });

  scoped_refptr<net::HttpResponseHeaders> headers1 =
      PerformWebSocketHandshake(port, "/devtools/browser");
  ASSERT_NE(headers1, nullptr);
  EXPECT_EQ(101, headers1->response_code());
  std::optional<std::string> token =
      headers1->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(token.has_value());

  ON_CALL(*MockDevToolsManagerDelegate::last_instance,
          ShouldIssueDebuggingAuthTokens())
      .WillByDefault(testing::Return(false));

  scoped_refptr<net::HttpResponseHeaders> headers2 = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", *token}});
  ASSERT_NE(headers2, nullptr);
  EXPECT_EQ(101, headers2->response_code());
  EXPECT_FALSE(headers2->HasHeader("X-DevTools-Auth-Token"));

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       AuthTokenExpiresAfterLastConnectionCloses) {
  auto ttl = DevToolsHttpHandler::SetAuthTokenTtlForTesting(base::TimeDelta());
  int port = StartServer();
  // The expired token causes a second approval dialog.
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .Times(2)
      .WillRepeatedly(&AllowDebugging);

  scoped_refptr<net::HttpResponseHeaders> headers1 =
      PerformWebSocketHandshake(port, "/devtools/browser");
  ASSERT_NE(headers1, nullptr);
  EXPECT_EQ(101, headers1->response_code());
  std::optional<std::string> token1 =
      headers1->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(token1.has_value());

  // The handshake helper closed the only connection.
  WaitForActiveWebSocketConnections(0);

  scoped_refptr<net::HttpResponseHeaders> headers2 = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", *token1}});
  ASSERT_NE(headers2, nullptr);
  EXPECT_EQ(101, headers2->response_code());
  std::optional<std::string> token2 =
      headers2->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(token2.has_value());
  EXPECT_NE(*token1, *token2);

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithApprovalTest,
       AuthTokenStaysValidWhileConnectionIsOpen) {
  auto ttl = DevToolsHttpHandler::SetAuthTokenTtlForTesting(base::TimeDelta());
  int port = StartServer();
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AcceptDebugging)
      .WillOnce(&AllowDebugging);

  std::unique_ptr<net::TCPClientSocket> open_socket;
  scoped_refptr<net::HttpResponseHeaders> headers1 =
      PerformWebSocketHandshake(port, "/devtools/browser", {}, &open_socket);
  ASSERT_NE(headers1, nullptr);
  EXPECT_EQ(101, headers1->response_code());
  std::optional<std::string> token =
      headers1->GetNormalizedHeader("X-DevTools-Auth-Token");
  ASSERT_TRUE(token.has_value());

  // Open and close a second connection. The first connection stays open, so
  // the expiry timer does not start.
  scoped_refptr<net::HttpResponseHeaders> headers2 = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", *token}});
  ASSERT_NE(headers2, nullptr);
  EXPECT_EQ(101, headers2->response_code());
  WaitForActiveWebSocketConnections(1);

  scoped_refptr<net::HttpResponseHeaders> headers3 = PerformWebSocketHandshake(
      port, "/devtools/browser", {{"X-DevTools-Auth-Token", *token}});
  ASSERT_NE(headers3, nullptr);
  EXPECT_EQ(101, headers3->response_code());

  open_socket.reset();
  StopServer();
}

TEST_F(DevToolsHttpHandlerTest,
       ClientDisconnectDuringApprovalDoesNotBlockTokenExpiry) {
  base::RunLoop start_loop;
  base::RunLoop stop_loop;
  testing::NiceMock<MockDevToolsManagerDelegate> delegate;
  std::optional<DevToolsHttpHandler> handler;
  handler.emplace(
      &delegate,
      std::make_unique<DummyServerSocketFactory>(start_loop.QuitClosure(),
                                                 stop_loop.QuitClosure()),
      base::FilePath(), base::FilePath(),
      DevToolsAgentHost::RemoteDebuggingServerMode::kWithApprovalOnly);
  start_loop.Run();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return handler->thread_ != nullptr; }));

  DevToolsManagerDelegate::AcceptCallback pending_callback;
  EXPECT_CALL(delegate, AcceptDebugging)
      .WillOnce([&](DevToolsManagerDelegate::AcceptCallback callback) {
        pending_callback = std::move(callback);
      });

  constexpr int kConnectionId = 1;
  net::HttpServerRequestInfo request;
  request.path = "/devtools/browser";
  handler->OnWebSocketRequest(kConnectionId, request);
  ASSERT_TRUE(pending_callback);
  EXPECT_TRUE(handler->pending_approval_connections_.contains(kConnectionId));

  // Client disconnects before the user responds to the approval dialog.
  handler->OnClose(kConnectionId);
  EXPECT_FALSE(handler->pending_approval_connections_.contains(kConnectionId));

  // Late approval for the closed connection must be ignored so it neither
  // leaks a connection_to_client_ entry nor issues a token.
  std::move(pending_callback)
      .Run(DevToolsManagerDelegate::AcceptConnectionResult::kAllow);
  EXPECT_TRUE(handler->connection_to_client_.empty());
  EXPECT_TRUE(handler->approved_tokens_.empty());

  handler.reset();
  stop_loop.Run();
}

TEST_F(DevToolsHttpHandlerWithServerTest, JsonActivateCloseRespectsAllowlist) {
  scoped_refptr<DevToolsAgentHost> host = DevToolsAgentHost::CreateForDiscovery();
  int port = StartServer();

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AllowInspectingTarget(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/activate/%s", port, host->GetId().c_str()));
  EXPECT_EQ(403, request->response_info().headers->response_code());

  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/close/%s", port, host->GetId().c_str()));
  EXPECT_EQ(403, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsHttpHandlerWithServerTest, WebSocketRespectsAllowlist) {
  scoped_refptr<DevToolsAgentHost> host = DevToolsAgentHost::CreateForDiscovery();
  int port = StartServer();

  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance, AllowInspectingTarget(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/devtools/page/%s", port, host->GetId().c_str()),
      {{"connection", "upgrade"}, {"upgrade", "websocket"}});

  // Expect HTTP 403 Forbidden because AllowInspectingTarget returned false
  EXPECT_EQ(403, request->response_info().headers->response_code());

  StopServer();
}

TEST_F(DevToolsWebSocketHandlerTest, WebSocketClientExposesTransportMetadata) {
  int port = StartServer();
  std::string debugging_url = GetWebSocketDebuggingURL(port);

  std::optional<net::IPEndPoint> peer_address;
  EXPECT_CALL(*MockDevToolsManagerDelegate::last_instance,
              ClientAttached(testing::_))
      .WillOnce([&](DevToolsAgentHostClientChannel* channel) {
        DevToolsAgentHostClient* client = channel->GetClient();
        ASSERT_NE(client, nullptr);
        EXPECT_EQ(client->GetTypeForMetrics(), "RemoteDebugger");
        DevToolsAgentHostClient::PeerMetadata metadata =
            client->GetPeerMetadata();
        EXPECT_EQ(
            metadata.transport_type,
            DevToolsAgentHostClient::PeerMetadata::TransportType::kWebSocket);
        peer_address = metadata.peer_address;
        ASSERT_TRUE(peer_address.has_value());
        EXPECT_TRUE(peer_address->address().IsLoopback());
        EXPECT_GT(peer_address->port(), 0);
      });

  auto request =
      RunRequestUntilCompletion(debugging_url, {
                                                   {"connection", "upgrade"},
                                                   {"upgrade", "websocket"},
                                               });
  EXPECT_EQ(request->GetResponseCode(), 500);
  EXPECT_TRUE(peer_address.has_value());

  StopServer();
}

TEST_F(DevToolsWebSocketHandlerTest, SecurityResponseHeaders) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().AppendASCII("test.html"),
                              "<html>devtools</html>"));

  int port = StartServer(DevToolsAgentHost::RemoteDebuggingServerMode::kDefault,
                         temp_dir.GetPath());

  auto expect_security_headers = [](const net::HttpResponseHeaders* headers) {
    ASSERT_NE(headers, nullptr);
    EXPECT_EQ(headers->GetNormalizedHeader("Cross-Origin-Opener-Policy"),
              "same-origin");
    EXPECT_EQ(headers->GetNormalizedHeader("Cross-Origin-Embedder-Policy"),
              "require-corp");
    EXPECT_EQ(headers->GetNormalizedHeader("Cross-Origin-Resource-Policy"),
              "same-origin");
    EXPECT_EQ(headers->GetNormalizedHeader("X-Frame-Options"), "DENY");
    EXPECT_EQ(headers->GetNormalizedHeader("Content-Security-Policy"),
              "frame-ancestors 'none'");
    EXPECT_FALSE(headers->HasHeader("Origin-Agent-Cluster"));
  };

  // Discovery page (SendResponse, 200).
  auto request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/", port));
  EXPECT_EQ(200, request->response_info().headers->response_code());
  expect_security_headers(request->response_info().headers.get());

  // JSON endpoint (SendJson -> SendResponse, 200).
  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/version", port));
  EXPECT_EQ(200, request->response_info().headers->response_code());
  expect_security_headers(request->response_info().headers.get());

  // Frontend resource (Send200, 200).
  {
    net::TestDelegate delegate;
    auto frontend_request = request_context_->CreateRequest(
        GURL(
            base::StringPrintf("http://127.0.0.1:%d/devtools/test.html", port)),
        net::DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle);
    frontend_request->Start();
    delegate.RunUntilComplete();
    EXPECT_GE(delegate.request_status(), 0);
    EXPECT_EQ(200, frontend_request->response_info().headers->response_code());
    EXPECT_EQ("<html>devtools</html>", delegate.data_received());
    expect_security_headers(frontend_request->response_info().headers.get());
  }

  // Missing resource (Send404, 404).
  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/unknown", port));
  EXPECT_EQ(404, request->response_info().headers->response_code());
  expect_security_headers(request->response_info().headers.get());

  // Rejected WebSocket origin (Send403 -> SendResponse, 403).
  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/devtools/browser", port),
      {{"connection", "upgrade"},
       {"upgrade", "websocket"},
       {"origin", "http://evil.example"}});
  EXPECT_EQ(403, request->response_info().headers->response_code());
  expect_security_headers(request->response_info().headers.get());

  // Rejected Host header (Send500, 500).
  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/version", port),
      {{"host", "attacker.com"}});
  EXPECT_EQ(500, request->response_info().headers->response_code());
  expect_security_headers(request->response_info().headers.get());

  // Malformed WebSocket upgrade (error reported directly by net::WebSocket,
  // 500).
  std::string body;
  request = RunRequestUntilCompletion(
      GetWebSocketDebuggingURL(port),
      {{"connection", "upgrade"}, {"upgrade", "websocket"}}, &body);
  EXPECT_EQ(500, request->response_info().headers->response_code());
  EXPECT_EQ("Invalid request format. The version is not valid.", body);
  expect_security_headers(request->response_info().headers.get());

  // Oversized Content-Length (error reported directly by net::HttpServer, 500).
  request = RunRequestUntilCompletion(
      base::StringPrintf("http://127.0.0.1:%d/json/version", port),
      {{"content-length", "1073741824"}}, &body);
  EXPECT_EQ(500, request->response_info().headers->response_code());
  EXPECT_EQ("request content-length too big or unknown.", body);
  expect_security_headers(request->response_info().headers.get());

  StopServer();
}

}  // namespace content
