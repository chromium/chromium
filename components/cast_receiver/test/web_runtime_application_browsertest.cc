// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/web_runtime_application.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/cast/message_port/message_port.h"
#include "components/cast_receiver/browser/application_client.h"
#include "components/cast_receiver/browser/bindings_message_port_connector.h"
#include "components/cast_receiver/browser/public/application_config.h"
#include "components/cast_receiver/browser/public/content_window_controls.h"
#include "components/cast_receiver/browser/public/embedder_application.h"
#include "components/cast_receiver/browser/public/message_port_service.h"
#include "components/cast_receiver/browser/public/runtime_application.h"
#include "components/cast_receiver/common/public/status.h"
#include "components/on_load_script_injector/renderer/on_load_script_injector.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_shell_main_delegate.h"
#include "content/shell/browser/shell.h"
#include "content/shell/renderer/shell_content_renderer_client.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "url/gurl.h"

namespace cast_receiver {
namespace {

using ConnectTrigger = BindingsMessagePortConnector::ConnectTrigger;

constexpr char kReadyPortName[] = "cast.platform.ready";
constexpr char kCastTransportPortName[] = "cast.__platform__.cast_transport";
constexpr char kTriggerHistogram[] = "Cast.Receiver.BindingsConnectTrigger";

// Early-injected Cast binding script simulating the receiver bridge: exposes a
// helper that binds a named HTML5 MessagePort via
// `cast.__platform__.PortConnector` and counts bindings control handshakes
// delivered to the document.
constexpr char kTestCastBindingScript[] = R"(
(() => {
  window.__castPlatformBindingLoaded = true;
  window.__castMasterConnectCount = 0;
  window.addEventListener(
      'message',
      (event) => {
        if (typeof event.data === 'string') {
          try {
            const payload = JSON.parse(event.data);
            if (payload &&
                payload.action === 'cast.master.connect') {  // nocheck
              window.__castMasterConnectCount++;
            }
          } catch (e) {
          }
        }
      },
      true);
  window.__castNotifyAppReady = (pathname) => {
    const port = cast.__platform__.PortConnector.bind('cast.platform.ready');
    port.postMessage('APP_READY:' + pathname);
  };
})();
)";

void EnsureComponentsTestResourcesLoaded() {
  base::FilePath pak_dir;
#if BUILDFLAG(IS_ANDROID)
  CHECK(base::PathService::Get(base::DIR_ANDROID_APP_DATA, &pak_dir));
  pak_dir = pak_dir.Append(FILE_PATH_LITERAL("paks"));
#else
  CHECK(base::PathService::Get(base::DIR_ASSETS, &pak_dir));
#endif
  ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
      pak_dir.Append(FILE_PATH_LITERAL("components_tests_resources.pak")),
      ui::kScaleFactorNone);
}

class FakeContentWindowControls : public ContentWindowControls {
 public:
  void ShowWindow() override {}
  void HideWindow() override {}
  void EnableTouchInput() override {}
  void DisableTouchInput() override {}
};

// Captures named MessagePorts connected by Blink via
// `BindingsMessagePortConnector` and records messages posted from JS.
class FakeMessagePortService : public MessagePortService,
                               public cast_api_bindings::MessagePort::Receiver {
 public:
  using OnPortConnectedCallback =
      base::RepeatingCallback<void(std::string_view port_name,
                                   cast_api_bindings::MessagePort* port)>;

  FakeMessagePortService() = default;
  ~FakeMessagePortService() override { CloseAllPorts(); }

  void CloseAllPorts() {
    for (auto& port : connected_ports_) {
      port->Close();
    }
    connected_ports_.clear();
  }

  void SetOnPortConnectedCallback(OnPortConnectedCallback callback) {
    on_port_connected_callback_ = std::move(callback);
  }

  void ConnectToPortAsync(
      std::string_view port_name,
      std::unique_ptr<cast_api_bindings::MessagePort> port) override {
    connected_port_names_.emplace_back(port_name);
    port->SetReceiver(this);
    cast_api_bindings::MessagePort* raw_port = port.get();
    connected_ports_.push_back(std::move(port));
    if (on_port_connected_callback_) {
      on_port_connected_callback_.Run(port_name, raw_port);
    }
  }

  uint32_t RegisterOutgoingPort(
      std::unique_ptr<cast_api_bindings::MessagePort> port) override {
    connected_ports_.push_back(std::move(port));
    return next_channel_id_++;
  }

  void RegisterIncomingPort(
      uint32_t channel_id,
      std::unique_ptr<cast_api_bindings::MessagePort> port) override {
    connected_ports_.push_back(std::move(port));
  }

  void Remove(uint32_t channel_id) override {}

  std::string WaitForFirstPortMessage() {
    return first_port_message_future_.Get();
  }

  bool HasConnectedPort(std::string_view port_name) const {
    return std::ranges::contains(connected_port_names_, port_name);
  }

  const std::vector<std::string>& connected_port_names() const {
    return connected_port_names_;
  }

 private:
  // cast_api_bindings::MessagePort::Receiver implementation:
  bool OnMessage(std::string_view message,
                 std::vector<std::unique_ptr<cast_api_bindings::MessagePort>>
                     ports) override {
    if (!first_port_message_future_.IsReady()) {
      first_port_message_future_.SetValue(std::string(message));
    }
    return true;
  }

  void OnPipeError() override {}

  uint32_t next_channel_id_ = 1;
  std::vector<std::string> connected_port_names_;
  std::vector<std::unique_ptr<cast_api_bindings::MessagePort>> connected_ports_;
  OnPortConnectedCallback on_port_connected_callback_;
  base::test::TestFuture<std::string> first_port_message_future_;
};

class FakeEmbedderApplication : public EmbedderApplication {
 public:
  FakeEmbedderApplication(content::WebContents* web_contents,
                          MessagePortService* message_port_service,
                          ContentWindowControls* window_controls)
      : web_contents_(web_contents),
        message_port_service_(message_port_service),
        window_controls_(window_controls) {}

  ~FakeEmbedderApplication() override = default;

  void NotifyApplicationStarted() override {
    ++started_count_;
    if (expected_started_count_.has_value() &&
        started_count_ >= *expected_started_count_ && started_quit_closure_) {
      std::move(started_quit_closure_).Run();
    }
  }

  void NotifyApplicationStopped(ApplicationStopReason stop_reason,
                                int32_t net_error_code) override {
    ++stopped_count_;
    last_stop_reason_ = stop_reason;
    last_stop_error_code_ = net_error_code;
    if (stopped_quit_closure_) {
      std::move(stopped_quit_closure_).Run();
    }
  }

  void NotifyMediaPlaybackChanged(bool playing) override {}

  void GetAllBindings(GetAllBindingsCallback callback) override {
    std::move(callback).Run(OkStatus(), {std::string(kTestCastBindingScript)});
  }

  MessagePortService* GetMessagePortService() override {
    return message_port_service_;
  }

  content::WebContents* GetWebContents() override { return web_contents_; }

  ContentWindowControls* GetContentWindowControls() override {
    return window_controls_;
  }

  void WaitForStartedCount(int target_count) {
    if (started_count_ >= target_count) {
      return;
    }
    expected_started_count_ = target_count;
    base::RunLoop run_loop;
    started_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    expected_started_count_.reset();
    started_quit_closure_.Reset();
  }

  void WaitForStopped() {
    if (stopped_count_ > 0) {
      return;
    }
    base::RunLoop run_loop;
    stopped_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    stopped_quit_closure_.Reset();
  }

  int started_count() const { return started_count_; }
  int stopped_count() const { return stopped_count_; }
  std::optional<ApplicationStopReason> last_stop_reason() const {
    return last_stop_reason_;
  }
  int32_t last_stop_error_code() const { return last_stop_error_code_; }

 private:
  raw_ptr<content::WebContents> web_contents_;
  raw_ptr<MessagePortService> message_port_service_;
  raw_ptr<ContentWindowControls> window_controls_;

  int started_count_ = 0;
  int stopped_count_ = 0;
  std::optional<int> expected_started_count_;
  base::OnceClosure started_quit_closure_;
  base::OnceClosure stopped_quit_closure_;
  std::optional<ApplicationStopReason> last_stop_reason_;
  int32_t last_stop_error_code_ = net::OK;
};

// Observes `DidFinishLoad` for a specific primary main frame URL.
class MainFrameLoadFinishedWaiter : public content::WebContentsObserver {
 public:
  MainFrameLoadFinishedWaiter(content::WebContents* web_contents,
                              const GURL& target_url)
      : content::WebContentsObserver(web_contents), target_url_(target_url) {}

  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override {
    if (render_frame_host->IsInPrimaryMainFrame() &&
        validated_url == target_url_) {
      loaded_ = true;
      if (quit_closure_) {
        std::move(quit_closure_).Run();
      }
    }
  }

  void Wait() {
    if (loaded_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    quit_closure_.Reset();
  }

 private:
  const GURL target_url_;
  bool loaded_ = false;
  base::OnceClosure quit_closure_;
};

// Installs `OnLoadScriptInjector` on every created `RenderFrame` (matching
// `cast_receiver::ContentRendererClientMixinsImpl::RenderFrameCreated`) so
// `BindingsMessagePortConnector` early-injects Cast bindings in Content Shell.
class CastTestShellContentRendererClient
    : public content::ShellContentRendererClient {
 public:
  CastTestShellContentRendererClient()
      : content::ShellContentRendererClient(/*is_browsertest=*/true) {}

  void RenderFrameCreated(content::RenderFrame* render_frame) override {
    content::ShellContentRendererClient::RenderFrameCreated(render_frame);
    new on_load_script_injector::OnLoadScriptInjector(render_frame);
  }
};

class CastTestMainDelegate
    : public content::ContentBrowserTestShellMainDelegate {
 public:
  content::ContentRendererClient* CreateContentRendererClient() override {
    if (!cast_renderer_client_) {
      cast_renderer_client_ =
          std::make_unique<CastTestShellContentRendererClient>();
    }
    return cast_renderer_client_.get();
  }

 private:
  std::unique_ptr<CastTestShellContentRendererClient> cast_renderer_client_;
};

}  // namespace

class WebRuntimeApplicationBrowserTest : public content::ContentBrowserTest {
 protected:
  WebRuntimeApplicationBrowserTest()
      : app_client_(base::BindRepeating(
            []() -> network::mojom::NetworkContext* { return nullptr; })) {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    // Run the renderer in-process so `CastTestMainDelegate`'s
    // `CastTestShellContentRendererClient` attaches `OnLoadScriptInjector`.
    command_line->AppendSwitch(switches::kSingleProcess);
  }

  content::ContentMainDelegate* GetOptionalContentMainDelegateOverride()
      override {
    static base::NoDestructor<CastTestMainDelegate> main_delegate;
    return main_delegate.get();
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    EnsureComponentsTestResourcesLoaded();
    app_client_.OnWebContentsCreated(web_contents());
    embedder_app_ = std::make_unique<FakeEmbedderApplication>(
        web_contents(), &message_port_service_, &window_controls_);
  }

  void TearDownOnMainThread() override {
    message_port_service_.CloseAllPorts();
    embedder_app_.reset();
    ContentBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* web_contents() { return shell()->web_contents(); }

  std::unique_ptr<WebRuntimeApplication> LoadAndLaunchApp(
      const std::string& app_id,
      const GURL& url) {
    ApplicationConfig config;
    config.app_id = app_id;
    config.display_name = "Test Cast Receiver";
    config.url = url;

    auto app = std::make_unique<WebRuntimeApplication>(
        "session-" + app_id, std::move(config), app_client_);
    app->SetEmbedderApplication(*embedder_app_);

    base::test::TestFuture<Status> load_future;
    static_cast<RuntimeApplication&>(*app).Load(load_future.GetCallback());
    EXPECT_TRUE(load_future.Get().ok());

    base::test::TestFuture<Status> launch_future;
    static_cast<RuntimeApplication&>(*app).Launch(launch_future.GetCallback());
    EXPECT_TRUE(launch_future.Get().ok());

    return app;
  }

  void StopAppIfRunning(WebRuntimeApplication& app) {
    if (!app.IsApplicationRunning()) {
      return;
    }
    base::test::TestFuture<Status> stop_future;
    static_cast<RuntimeApplication&>(app).Stop(stop_future.GetCallback());
    EXPECT_TRUE(stop_future.Get().ok());
  }

  ApplicationClient app_client_;
  FakeMessagePortService message_port_service_;
  FakeContentWindowControls window_controls_;
  std::unique_ptr<FakeEmbedderApplication> embedder_app_;
};

class WebRuntimeApplicationCustomTimeoutBrowserTest
    : public WebRuntimeApplicationBrowserTest {
 protected:
  WebRuntimeApplicationCustomTimeoutBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kConnectBindingsAfterDocumentLoad,
        {{kConnectBindingsLoadTimeout.name, "500ms"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Regression test for client-side redirects during initial document load:
// When a Cast Web Receiver's entry page (/index.html) executes a client-side JS
// redirect (`window.location.replace('/app/start.html')`) while the
// initial document still has an active subresource load, the initial document's
// late `DidFinishLoad` fires after `DidStartNavigation` has already begun
// tracking the redirect navigation. `BindingsMessagePortConnector` must ignore
// the stale load completion while the redirect is in flight so the destination
// document receives the Cast `MessagePort` control channel and reports
// `AppReady`.
IN_PROC_BROWSER_TEST_F(
    WebRuntimeApplicationBrowserTest,
    ClientSideLocationReplaceDuringActiveInitialLoadConnectsBindingsOnDestination) {
  net::test_server::ControllableHttpResponse splash_asset_response(
      embedded_test_server(), "/hung-splash-asset.png");
  net::test_server::ControllableHttpResponse start_page_response(
      embedded_test_server(), "/app/start.html");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/index.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <body>
              <img src="/hung-splash-asset.png">
              <script>
                window.location.replace('/app/start.html');
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL index_url = embedded_test_server()->GetURL("/index.html");
  const GURL start_url = embedded_test_server()->GetURL("/app/start.html");
  MainFrameLoadFinishedWaiter index_load_waiter(web_contents(), index_url);

  auto app = LoadAndLaunchApp("TESTAPP0", index_url);

  // Wait until `/index.html` has committed (`started_count == 1`), requested
  // its slow subresource, AND initiated the client-side navigation to
  // `/app/start.html` (which is now an active uncommitted NavigationHandle
  // tracked by `PageStateObserver`).
  splash_asset_response.WaitForRequest();
  start_page_response.WaitForRequest();
  embedder_app_->WaitForStartedCount(1);
  EXPECT_EQ(embedder_app_->started_count(), 1);

  // Complete `/index.html`'s subresource while `/app/start.html` is still
  // uncommitted in-flight. This triggers `DidFinishLoad` for `/index.html`
  // while `BindingsMessagePortConnector` is tracking the uncommitted
  // `/app/start.html` navigation.
  splash_asset_response.Send(net::HTTP_OK, "image/png", "");
  splash_asset_response.Done();
  index_load_waiter.Wait();

  // Stale `DidFinishLoad` from `/index.html` must NOT post
  // `cast.master.connect` while `/app/start.html` is in flight.
  EXPECT_EQ(0,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  // Now allow `/app/start.html` to respond and commit.
  start_page_response.Send(net::HTTP_OK, "text/html", R"(
    <!doctype html>
    <html>
      <body>
        <script>
          window.__castNotifyAppReady(window.location.pathname);
        </script>
      </body>
    </html>
  )");
  start_page_response.Done();

  // Verify `BindingsMessagePortConnector` posts `cast.master.connect` to
  // `/app/start.html` so the Cast MessagePort delivers `APP_READY`.
  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(),
            "APP_READY:/app/start.html");
  ASSERT_FALSE(message_port_service_.connected_port_names().empty());
  EXPECT_EQ(message_port_service_.connected_port_names().back(),
            kReadyPortName);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), start_url);
  EXPECT_EQ(embedder_app_->stopped_count(), 0);
  EXPECT_TRUE(app->IsApplicationRunning());
  EXPECT_EQ(true,
            content::EvalJs(web_contents(),
                            "Boolean(window.__castPlatformBindingLoaded)"));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  StopAppIfRunning(*app);
}

// Verifies chained client-side JS redirects (`/splash.html` -> `/boot.html` ->
// `/app/start.html`) where intermediate documents abort in-flight
// subresources (`net::ERR_ABORTED`) still deliver Cast JS bindings and the
// `MessagePort` control channel to the final destination document.
IN_PROC_BROWSER_TEST_F(
    WebRuntimeApplicationBrowserTest,
    ChainedClientSideRedirectsWithAbortedSubresourcesDeliverBindingsToFinalPage) {
  net::test_server::ControllableHttpResponse hung_subresource_1(
      embedded_test_server(), "/never-finishes-1.png");
  net::test_server::ControllableHttpResponse hung_subresource_2(
      embedded_test_server(), "/never-finishes-2.png");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        if (request.relative_url == "/splash.html") {
          response->set_content(R"(
            <!doctype html>
            <html><body>
              <img src="/never-finishes-1.png">
              <script>window.location.href = '/boot.html';</script>
            </body></html>
          )");
          return response;
        }
        if (request.relative_url == "/boot.html") {
          response->set_content(R"(
            <!doctype html>
            <html><body>
              <img src="/never-finishes-2.png">
              <script>window.location.replace('/app/start.html');</script>
            </body></html>
          )");
          return response;
        }
        if (request.relative_url == "/app/start.html") {
          response->set_content(R"(
            <!doctype html>
            <html><body>
              <script>
                window.__castNotifyAppReady(window.location.pathname);
              </script>
            </body></html>
          )");
          return response;
        }
        return nullptr;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL splash_url = embedded_test_server()->GetURL("/splash.html");
  const GURL final_url = embedded_test_server()->GetURL("/app/start.html");

  auto app = LoadAndLaunchApp("TESTAPP4", splash_url);

  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(),
            "APP_READY:/app/start.html");
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), final_url);
  EXPECT_EQ(embedder_app_->stopped_count(), 0);
  EXPECT_TRUE(app->IsApplicationRunning());
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  StopAppIfRunning(*app);
}

// Verifies that an unrecoverable navigation failure (error page commit) still
// triggers `OnPageStopped(StopReason::kHttpError, ...)` and stops the
// `WebRuntimeApplication`.
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationBrowserTest,
                       NavigationNetworkFailureStopsApplicationWithHttpError) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Close the test server after capturing its URL to guarantee
  // `ERR_CONNECTION_REFUSED`.
  const GURL unreachable_url = embedded_test_server()->GetURL("/unreachable");
  ASSERT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());

  auto app = LoadAndLaunchApp("DEAD0001", unreachable_url);

  embedder_app_->WaitForStopped();
  EXPECT_FALSE(app->IsApplicationRunning());
  EXPECT_EQ(embedder_app_->stopped_count(), 1);
  EXPECT_EQ(embedder_app_->last_stop_reason(),
            EmbedderApplication::ApplicationStopReason::kHttpError);
  EXPECT_NE(embedder_app_->last_stop_error_code(), net::OK);
}

// Verifies that bindings connection waits for dynamically appended player
// script bundles before delivering a fast `LOAD` message. Without deferring
// `cast.master.connect` until `DocumentOnLoadCompletedInPrimaryMainFrame()`,
// `cast_transport` connects before `/player-bundle.js` loads and an immediate
// sender `LOAD` throws `TypeError` when accessing the uninitialized player.
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationBrowserTest,
                       DynamicPlayerBundleScriptCompletesBeforeLoadMessage) {
  net::test_server::ControllableHttpResponse player_script_response(
      embedded_test_server(), "/player-bundle.js");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/dynamic-bundle.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <head></head>
            <body>
              <script>
                const script = document.createElement('script');
                script.src = '/player-bundle.js';
                document.head.appendChild(script);

                const port = cast.__platform__.PortConnector.bind(
                    'cast.__platform__.cast_transport');
                port.onmessage = (event) => {
                  if (event.data !== 'LOAD') {
                    return;
                  }
                  try {
                    window.__playerInstance.addEventListenerCollection();
                    port.postMessage('LOAD_OK');
                  } catch (err) {
                    port.postMessage(
                        'TYPE_ERROR:' + err.name + ': ' + err.message);
                  }
                };
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  // Simulate an immediate sender LOAD dispatched right after AppReady / port
  // connection.
  message_port_service_.SetOnPortConnectedCallback(base::BindRepeating(
      [](std::string_view port_name, cast_api_bindings::MessagePort* port) {
        if (port_name == kCastTransportPortName) {
          EXPECT_TRUE(port->PostMessage("LOAD"));
        }
      }));

  base::HistogramTester histogram_tester;
  const GURL app_url = embedded_test_server()->GetURL("/dynamic-bundle.html");
  auto app = LoadAndLaunchApp("TESTAPP1", app_url);

  player_script_response.WaitForRequest();

  // While `/player-bundle.js` is held open, bindings must not connect yet.
  // Evaluating in the main frame drains the frame Mojo pipe so any premature
  // connect message posted at navigation commit would already be observed.
  EXPECT_EQ(0,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));
  histogram_tester.ExpectTotalCount(kTriggerHistogram, 0);
  EXPECT_FALSE(message_port_service_.HasConnectedPort(kCastTransportPortName));

  player_script_response.Send(
      net::HTTP_OK, "application/javascript",
      "window.__playerInstance = { addEventListenerCollection: () => {} };");
  player_script_response.Done();

  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(), "LOAD_OK");
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
  EXPECT_TRUE(message_port_service_.HasConnectedPort(kCastTransportPortName));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  StopAppIfRunning(*app);
}

// Verifies that dynamically appended player libraries finish loading before
// a latching on-LOAD patcher runs. Premature `cast.master.connect` delivers
// `LOAD` before the library defines `window.shaka`, causing a one-shot patcher
// that latches completion in `finally` to fail permanently.
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationBrowserTest,
                       DynamicLibraryScriptCompletesBeforePatcherOnLoad) {
  net::test_server::ControllableHttpResponse shaka_script_response(
      embedded_test_server(), "/shaka-player.compiled.js");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/dynamic-patcher.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <head></head>
            <body>
              <script>
                const script = document.createElement('script');
                script.src = '/shaka-player.compiled.js';
                document.head.appendChild(script);

                const LibraryPatcher = {
                  isPatchComplete: false,
                  patch(shakaObj) {
                    if (this.isPatchComplete) {
                      return;
                    }
                    try {
                      const origLoad = shakaObj.Player.prototype.load;
                      shakaObj.Player.prototype.load = function(u, t, m) {
                        return origLoad.call(
                            this, u, t, 'application/dash+xml');
                      };
                    } catch (err) {
                      // Mirrors a one-shot patcher that latches even on catch.
                    } finally {
                      this.isPatchComplete = true;
                    }
                  },
                };

                const port = cast.__platform__.PortConnector.bind(
                    'cast.__platform__.cast_transport');
                port.onmessage = (event) => {
                  if (event.data !== 'LOAD') {
                    return;
                  }
                  LibraryPatcher.patch(window.shaka);
                  if (window.shaka && window.shaka.Player) {
                    port.postMessage(
                        'SHAKA_OK:' +
                        window.shaka.Player.prototype.load('u', 0));
                  } else {
                    port.postMessage('SHAKA_LATCHED_FAIL');
                  }
                };
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  message_port_service_.SetOnPortConnectedCallback(base::BindRepeating(
      [](std::string_view port_name, cast_api_bindings::MessagePort* port) {
        if (port_name == kCastTransportPortName) {
          EXPECT_TRUE(port->PostMessage("LOAD"));
        }
      }));

  base::HistogramTester histogram_tester;
  const GURL app_url = embedded_test_server()->GetURL("/dynamic-patcher.html");
  auto app = LoadAndLaunchApp("TESTAPP2", app_url);

  shaka_script_response.WaitForRequest();

  EXPECT_EQ(0,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));
  histogram_tester.ExpectTotalCount(kTriggerHistogram, 0);
  EXPECT_FALSE(message_port_service_.HasConnectedPort(kCastTransportPortName));

  shaka_script_response.Send(
      net::HTTP_OK, "application/javascript",
      "window.shaka = { Player: { prototype: { load: function(u, t, m) { "
      "return m || 'MISSING_MIME'; } } } };");
  shaka_script_response.Done();

  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(),
            "SHAKA_OK:application/dash+xml");
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
  EXPECT_TRUE(message_port_service_.HasConnectedPort(kCastTransportPortName));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  StopAppIfRunning(*app);
}

// Verifies that dynamically appended scripts finish loading before a `READY`
// message listener executes and accesses globals defined by that script
// (avoiding `ReferenceError: shaka is not defined`).
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationBrowserTest,
                       DynamicLibraryScriptCompletesBeforeReadyListener) {
  net::test_server::ControllableHttpResponse shaka_script_response(
      embedded_test_server(), "/shaka.js");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/dynamic-ready.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <head></head>
            <body>
              <script>
                const script = document.createElement('script');
                script.src = '/shaka.js';
                document.head.appendChild(script);

                const port = cast.__platform__.PortConnector.bind(
                    'cast.__platform__.cast_transport');
                port.onmessage = (event) => {
                  if (event.data !== 'READY') {
                    return;
                  }
                  try {
                    port.postMessage(
                        'READY_OK:' +
                        shaka.util.LanguageUtils.normalize('eng'));
                  } catch (err) {
                    port.postMessage(
                        'REFERENCE_ERROR:' + err.name + ': ' + err.message);
                  }
                };
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  message_port_service_.SetOnPortConnectedCallback(base::BindRepeating(
      [](std::string_view port_name, cast_api_bindings::MessagePort* port) {
        if (port_name == kCastTransportPortName) {
          EXPECT_TRUE(port->PostMessage("READY"));
        }
      }));

  base::HistogramTester histogram_tester;
  const GURL app_url = embedded_test_server()->GetURL("/dynamic-ready.html");
  auto app = LoadAndLaunchApp("TESTAPP3", app_url);

  shaka_script_response.WaitForRequest();

  EXPECT_EQ(0,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));
  histogram_tester.ExpectTotalCount(kTriggerHistogram, 0);
  EXPECT_FALSE(message_port_service_.HasConnectedPort(kCastTransportPortName));

  shaka_script_response.Send(net::HTTP_OK, "application/javascript",
                             "window.shaka = { util: { LanguageUtils: { "
                             "normalize: (l) => l.slice(0, 2) } } };");
  shaka_script_response.Done();

  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(), "READY_OK:en");
  histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                      ConnectTrigger::kDocumentLoad, 1);
  EXPECT_TRUE(message_port_service_.HasConnectedPort(kCastTransportPortName));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  StopAppIfRunning(*app);
}

// Verifies that when a subresource (`<img src="/stall.png">`) stalls
// indefinitely and prevents `window.onload`, `BindingsMessagePortConnector`
// still connects via the bounded safety timeout (500ms) and
// delivers `APP_READY`, and releasing the stalled subresource afterwards does
// NOT trigger a duplicate `cast.master.connect`.
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationCustomTimeoutBrowserTest,
                       StalledSubresourceConnectsOnSafetyTimeout) {
  net::test_server::ControllableHttpResponse stall_img_response(
      embedded_test_server(), "/stall.png");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/stall.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <head></head>
            <body>
              <img src="/stall.png">
              <script>
                const port = cast.__platform__.PortConnector.bind(
                    'cast.__platform__.cast_transport');
                port.postMessage('APP_READY');
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  base::HistogramTester histogram_tester;
  const GURL stall_url = embedded_test_server()->GetURL("/stall.html");
  MainFrameLoadFinishedWaiter load_waiter(web_contents(), stall_url);

  auto app = LoadAndLaunchApp("STALL001", stall_url);

  stall_img_response.WaitForRequest();

  // While `/stall.png` remains held open indefinitely, `cast_transport` must
  // connect via the 500ms fallback timer and deliver `APP_READY`.
  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(), "APP_READY");
  if (base::FeatureList::IsEnabled(kConnectBindingsAfterDocumentLoad)) {
    EXPECT_EQ(kConnectBindingsLoadTimeout.Get(), base::Milliseconds(500));
    histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                        ConnectTrigger::kTimeout, 1);
  } else {
    histogram_tester.ExpectUniqueSample(kTriggerHistogram,
                                        ConnectTrigger::kFeatureDisabled, 1);
  }
  EXPECT_EQ(message_port_service_.connected_port_names(),
            std::vector<std::string>({kCastTransportPortName}));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  // Releasing `/stall.png` triggers `DocumentOnLoadCompletedInPrimaryMainFrame`
  // late; it must NOT post a duplicate connect message.
  stall_img_response.Send(net::HTTP_OK, "image/png", "");
  stall_img_response.Done();
  load_waiter.Wait();

  histogram_tester.ExpectTotalCount(kTriggerHistogram, 1);
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));
  EXPECT_EQ(message_port_service_.connected_port_names(),
            std::vector<std::string>({kCastTransportPortName}));

  StopAppIfRunning(*app);
}

// Verifies that a slow `<iframe>` dynamically inserted inside `window.onload`
// does NOT delay `DocumentOnLoadCompletedInPrimaryMainFrame()` or block
// `cast_transport` from connecting on document load (instead of falling back to
// the safety timeout).
IN_PROC_BROWSER_TEST_F(WebRuntimeApplicationBrowserTest,
                       PostOnloadSlowIframeDoesNotBlockBindings) {
  net::test_server::ControllableHttpResponse slow_ad_iframe_response(
      embedded_test_server(), "/slow-ad.html");

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/post-onload-iframe.html") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content(R"(
          <!doctype html>
          <html>
            <head></head>
            <body>
              <script>
                const port = cast.__platform__.PortConnector.bind(
                    'cast.__platform__.cast_transport');
                port.postMessage('APP_READY:post-onload-iframe');
                window.addEventListener('load', () => {
                  const iframe = document.createElement('iframe');
                  iframe.src = '/slow-ad.html';
                  document.body.appendChild(iframe);
                });
              </script>
            </body>
          </html>
        )");
        return response;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  base::HistogramTester histogram_tester;
  const GURL app_url =
      embedded_test_server()->GetURL("/post-onload-iframe.html");

  auto app = LoadAndLaunchApp("ADFRAME1", app_url);

  // Confirm `window.onload` executed and the slow ad iframe is actively hung on
  // the server.
  slow_ad_iframe_response.WaitForRequest();

  // Bindings must connect via document load without waiting for `/slow-ad.html`
  // or falling back to the safety timeout.
  EXPECT_EQ(message_port_service_.WaitForFirstPortMessage(),
            "APP_READY:post-onload-iframe");
  histogram_tester.ExpectUniqueSample(
      kTriggerHistogram,
      base::FeatureList::IsEnabled(kConnectBindingsAfterDocumentLoad)
          ? ConnectTrigger::kDocumentLoad
          : ConnectTrigger::kFeatureDisabled,
      1);
  EXPECT_TRUE(message_port_service_.HasConnectedPort(kCastTransportPortName));
  EXPECT_EQ(1,
            content::EvalJs(web_contents(), "window.__castMasterConnectCount"));

  slow_ad_iframe_response.Done();
  StopAppIfRunning(*app);
}

}  // namespace cast_receiver
