// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/safe_sprintf.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/thread_annotations.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/download/public/common/download_file_factory.h"
#include "components/download/public/common/download_file_impl.h"
#include "components/download/public/common/download_task_runner.h"
#include "content/browser/devtools/dedicated_worker_devtools_agent_host.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/devtools_io_context.h"
#include "content/browser/devtools/devtools_renderer_channel.h"
#include "content/browser/devtools/devtools_session.h"
#include "content/browser/devtools/devtools_stream_file.h"
#include "content/browser/devtools/protocol/browser_handler.h"
#include "content/browser/devtools/protocol/devtools_download_manager_delegate.h"
#include "content/browser/devtools/protocol/devtools_protocol_test_support.h"
#include "content/browser/devtools/protocol/system_info.h"
#include "content/browser/devtools/protocol/tracing_handler.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/devtools/shared_worker_devtools_agent_host.h"
#include "content/browser/download/download_manager_impl.h"
#include "content/browser/host_zoom_map_impl.h"
#include "content/browser/preloading/preloading_decider.h"
#include "content/browser/preloading/prerender/prerender_features.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_controller_impl.h"
#include "content/browser/renderer_host/navigator.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/screen_orientation/screen_orientation_provider.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/devtools_external_agent_proxy.h"
#include "content/public/browser/devtools_external_agent_proxy_delegate.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/tracing_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/result_codes.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/slow_download_http_response.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_transport_simple_test_server.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_browser_context.h"
#include "content/shell/browser/shell_content_browser_client.h"
#include "content/shell/browser/shell_download_manager_delegate.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "ipc/constants.mojom.h"
#include "media/media_buildflags.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/features.h"
#include "net/dns/dns_test_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/dns/public/secure_dns_mode.h"
#include "net/dns/public/util.h"
#include "net/http/http_request_headers.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "net/test/ssl_test_util.h"
#include "net/test/test_doh_server.h"
#include "services/network/public/cpp/features.h"
#include "services/tracing/public/cpp/perfetto/perfetto_config.h"
#include "services/tracing/public/cpp/perfetto/perfetto_data_source_names.h"
#include "services/tracing/public/cpp/perfetto/perfetto_traced_process.h"
#include "services/tracing/public/cpp/tracing_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/chrome_debug_urls.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/devtools/devtools_agent.mojom.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom.h"
#include "third_party/boringssl/src/include/openssl/nid.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"
#include "third_party/inspector_protocol/crdtp/cbor.h"
#include "third_party/inspector_protocol/crdtp/dispatch.h"
#include "third_party/inspector_protocol/crdtp/json.h"
#include "third_party/perfetto/include/perfetto/tracing/data_source.h"
#include "third_party/perfetto/protos/perfetto/trace/test_event.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/zlib/google/compression_utils.h"
#include "ui/compositor/compositor_switches.h"
#include "ui/display/screen.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/snapshot/snapshot.h"
#include "url/origin.h"

#if BUILDFLAG(IS_POSIX)
#include "base/task/deferred_sequenced_task_runner.h"
#include "base/tracing/perfetto_task_runner.h"
#include "services/tracing/perfetto/system_test_utils.h"
#endif

#if BUILDFLAG(ENABLE_LIBAOM) && !BUILDFLAG(IS_ANDROID)
#include "content/public/browser/service_process_host.h"
#endif

#define EXPECT_SIZE_EQ(expected, actual)               \
  do {                                                 \
    EXPECT_EQ((expected).width(), (actual).width());   \
    EXPECT_EQ((expected).height(), (actual).height()); \
  } while (false)

using testing::ElementsAre;
using testing::Eq;
using testing::Pointee;

namespace content {

namespace {

class TestJavaScriptDialogManager : public JavaScriptDialogManager,
                                    public WebContentsDelegate {
 public:
  TestJavaScriptDialogManager() {}

  TestJavaScriptDialogManager(const TestJavaScriptDialogManager&) = delete;
  TestJavaScriptDialogManager& operator=(const TestJavaScriptDialogManager&) =
      delete;

  ~TestJavaScriptDialogManager() override {}

  void Handle() {
    if (!callback_.is_null()) {
      std::move(callback_).Run(true, std::u16string());
    } else {
      handle_ = true;
    }
  }

  // WebContentsDelegate
  JavaScriptDialogManager* GetJavaScriptDialogManager(
      WebContents* source) override {
    return this;
  }

  // JavaScriptDialogManager
  void RunJavaScriptDialog(WebContents* web_contents,
                           RenderFrameHost* render_frame_host,
                           JavaScriptDialogType dialog_type,
                           const std::u16string& message_text,
                           const std::u16string& default_prompt_text,
                           DialogClosedCallback callback,
                           bool* did_suppress_message) override {
    if (handle_) {
      handle_ = false;
      std::move(callback).Run(true, std::u16string());
    } else {
      callback_ = std::move(callback);
    }
  }

  void RunBeforeUnloadDialog(WebContents* web_contents,
                             RenderFrameHost* render_frame_host,
                             bool is_reload,
                             DialogClosedCallback callback) override {}

  bool HandleJavaScriptDialog(WebContents* web_contents,
                              bool accept,
                              const std::u16string* prompt_override) override {
    is_handled_ = true;
    return true;
  }

  void CancelDialogs(WebContents* web_contents,
                     bool reset_state) override {}

  bool is_handled() { return is_handled_; }

 private:
  DialogClosedCallback callback_;
  bool handle_ = false;
  bool is_handled_ = false;
};

}  // namespace

class SitePerProcessDevToolsProtocolTest : public DevToolsProtocolTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsProtocolTest::SetUpCommandLine(command_line);
    IsolateAllSitesForTesting(command_line);
  }
};

class SyntheticKeyEventTest : public DevToolsProtocolTest {
 protected:
  void SendKeyEvent(const std::string& type,
                    int modifier,
                    int windowsKeyCode,
                    int nativeKeyCode,
                    const std::string& key,
                    bool wait) {
    base::DictValue params;
    params.Set("type", type);
    params.Set("modifiers", modifier);
    params.Set("windowsVirtualKeyCode", windowsKeyCode);
    params.Set("nativeVirtualKeyCode", nativeKeyCode);
    params.Set("key", key);
    SendCommand("Input.dispatchKeyEvent", std::move(params), wait);
  }
};

class SpeculationCandidatesUpdateWaiter
    : public PreloadingDeciderObserverForTesting {
 public:
  explicit SpeculationCandidatesUpdateWaiter(RenderFrameHost* rfh)
      : preloading_decider_(
            *PreloadingDecider::GetOrCreateForCurrentDocument(rfh)),
        old_observer_(preloading_decider_->SetObserverForTesting(this)) {}

  SpeculationCandidatesUpdateWaiter(const SpeculationCandidatesUpdateWaiter&) =
      delete;
  SpeculationCandidatesUpdateWaiter& operator=(
      const SpeculationCandidatesUpdateWaiter&) = delete;

  ~SpeculationCandidatesUpdateWaiter() override {
    EXPECT_EQ(this, preloading_decider_->SetObserverForTesting(old_observer_));
  }

  void UpdateSpeculationCandidates(
      const std::vector<blink::mojom::SpeculationCandidatePtr>& candidates)
      override {
    candidates_ = mojo::Clone(candidates);
    update_received_.SetValue();
  }

  void OnPointerDown(const GURL& url) override {}

  void OnPointerHover(
      const GURL& url,
      blink::mojom::SpeculationEagerness target_eagerness) override {}

  const std::vector<blink::mojom::SpeculationCandidatePtr>& Wait() {
    EXPECT_TRUE(update_received_.Wait());
    return candidates_;
  }

 private:
  raw_ref<PreloadingDecider> preloading_decider_;
  raw_ptr<PreloadingDeciderObserverForTesting> old_observer_;
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates_;
  base::test::TestFuture<void> update_received_;
};

class PrerenderDevToolsProtocolTest : public DevToolsProtocolTest {
 public:
  PrerenderDevToolsProtocolTest() {
    prerender_helper_ = std::make_unique<test::PrerenderTestHelper>(
        base::BindRepeating(&PrerenderDevToolsProtocolTest::web_contents,
                            base::Unretained(this)));
  }

  GURL GetUrl(const std::string& path) {
    return embedded_test_server()->GetURL("a.test", path);
  }

  bool HasHostForUrl(const GURL& url) {
    PrerenderHostId host_id = prerender_helper_->GetHostForUrl(url);
    return !!host_id;
  }

  PrerenderHostId AddPrerender(const GURL& prerendering_url) {
    return prerender_helper_->AddPrerender(prerendering_url);
  }

  void AddPrerenderAsync(const GURL& prerendering_url) {
    prerender_helper_->AddPrerenderAsync(prerendering_url);
  }

  void AddPrerenderUntilScriptAsync(const GURL& prerendering_url) {
    prerender_helper_->AddPrerenderUntilScriptAsync(prerendering_url);
  }

  RenderFrameHostImpl* GetPrerenderedMainFrameHost(PrerenderHostId host_id) {
    return static_cast<RenderFrameHostImpl*>(
        prerender_helper_->GetPrerenderedMainFrameHost(host_id));
  }

  void NavigatePrimaryPage(const GURL& url) {
    prerender_helper_->NavigatePrimaryPage(url);
  }

  // WebContentsDelegate overrides.
  PreloadingEligibility IsPrerender2Supported(
      WebContents& web_contents,
      PreloadingTriggerType trigger_type) override {
    return PreloadingEligibility::kEligible;
  }

  WebContents* web_contents() const { return shell()->web_contents(); }

  std::string AttachToTabTargetAndGetSessionId() {
    AttachToTabTarget(shell()->web_contents());
    shell()->web_contents()->SetDelegate(this);

    {
      base::DictValue params;
      params.Set("discover", true);
      SendCommandSync("Target.setDiscoverTargets", std::move(params));
    }

    std::string frame_target_id;
    for (int targetCount = 1; true; targetCount++) {
      base::DictValue result;
      result = WaitForNotification("Target.targetCreated", true);
      if (*result.FindStringByDottedPath("targetInfo.type") == "page") {
        frame_target_id =
            std::string(*result.FindStringByDottedPath("targetInfo.targetId"));
        break;
      }
      CHECK_LT(targetCount, 2);
    }

    {
      base::DictValue params;
      params.Set("targetId", frame_target_id);
      params.Set("flatten", true);
      const base::DictValue* result =
          SendCommandSync("Target.attachToTarget", std::move(params));
      CHECK(result);
      std::string session_id(*result->FindString("sessionId"));
      CHECK(session_id != "");
      return session_id;
    }
  }

 private:
  std::unique_ptr<test::PrerenderTestHelper> prerender_helper_;
};

class SyntheticMouseEventTest : public DevToolsProtocolTest {
 protected:
  void SendMouseEvent(const std::string& type,
                      int x,
                      int y,
                      const std::string& button,
                      bool wait) {
    base::DictValue params;
    params.Set("type", type);
    params.Set("x", x);
    params.Set("y", y);
    if (!button.empty()) {
      params.Set("button", button);
      params.Set("clickCount", 1);
    }
    SendCommand("Input.dispatchMouseEvent", std::move(params), wait);
  }

  const base::DictValue* SendWheelEvent(double delta_x, double delta_y) {
    base::DictValue params;
    params.Set("type", "mouseWheel");
    params.Set("x", 15);
    params.Set("y", 15);
    params.Set("deltaX", delta_x);
    params.Set("deltaY", delta_y);
    return SendCommandSync("Input.dispatchMouseEvent", std::move(params));
  }

  void InitMouseDownLog() {
    ASSERT_TRUE(
        content::ExecJs(shell()->web_contents(),
                        "logs = []; window.addEventListener('mousedown', e => "
                        "logs.push(`${e.type},${e.clientX},${e.clientY}`));"));
  }

  std::string GetMouseDownLog() {
    return content::EvalJs(shell()->web_contents(), "window.logs.join(';')")
        .ExtractString();
  }

  void InitScrollableWheelLog() {
    ASSERT_TRUE(content::ExecJs(
        shell()->web_contents(),
        "document.documentElement.style.overflow = 'hidden';"
        "document.body.style.margin = '0';"
        "document.body.innerHTML = '<div id=wheelScroller "
        "style=\"width:100px;height:100px;overflow:scroll\">' +"
        "'<div style=\"width:500px;height:500px\"></div></div>';"
        "wheelDeltas = [];"
        "wheelEventPromise = new Promise(resolve => "
        "window.addEventListener('wheel', e => {"
        "wheelDeltas = [e.deltaX, e.deltaY];"
        "resolve();"
        "}, {once: true, passive: false}));"
        "scrollEndPromise = new Promise(resolve => "
        "wheelScroller.addEventListener('scrollend', resolve, {once: true}));"
        "void 0;"));
    // Wait until the compositor knows that the wheel listener is blocking.
    MainThreadFrameObserver observer(shell()
                                         ->web_contents()
                                         ->GetRenderWidgetHostView()
                                         ->GetRenderWidgetHost());
    observer.Wait();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SyntheticKeyEventTest, KeyEventSynthesizeKey) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "function handleKeyEvent(event) {"
      "domAutomationController.send(event.key);"
      "}"
      "document.body.addEventListener('keydown', handleKeyEvent);"
      "document.body.addEventListener('keyup', handleKeyEvent);"));

  DOMMessageQueue dom_message_queue(shell()->web_contents());

  // Send enter (keycode 13).
  SendKeyEvent("rawKeyDown", 0, 13, 13, "Enter", true);
  SendKeyEvent("keyUp", 0, 13, 13, "Enter", true);

  std::string key;
  ASSERT_TRUE(dom_message_queue.WaitForMessage(&key));
  EXPECT_EQ("\"Enter\"", key);
  ASSERT_TRUE(dom_message_queue.WaitForMessage(&key));
  EXPECT_EQ("\"Enter\"", key);

  // Send escape (keycode 27).
  SendKeyEvent("rawKeyDown", 0, 27, 27, "Escape", true);
  SendKeyEvent("keyUp", 0, 27, 27, "Escape", true);

  ASSERT_TRUE(dom_message_queue.WaitForMessage(&key));
  EXPECT_EQ("\"Escape\"", key);
  ASSERT_TRUE(dom_message_queue.WaitForMessage(&key));
  EXPECT_EQ("\"Escape\"", key);
}

// Flaky: https://crbug.com/889878
IN_PROC_BROWSER_TEST_F(SyntheticKeyEventTest, DISABLED_KeyboardEventAck) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "document.body.addEventListener('keydown', () => {debugger;});"));

  auto filter = std::make_unique<InputMsgWatcher>(
      RenderWidgetHostImpl::From(shell()
                                     ->web_contents()
                                     ->GetPrimaryMainFrame()
                                     ->GetRenderViewHost()
                                     ->GetWidget()),
      blink::WebInputEvent::Type::kRawKeyDown);

  SendCommandSync("Debugger.enable");
  SendKeyEvent("rawKeyDown", 0, 13, 13, "Enter", false);

  // We expect that the debugger message event arrives *before* the input
  // event ack, and the subsequent command response for Input.dispatchKeyEvent.
  WaitForNotification("Debugger.paused");
  EXPECT_FALSE(filter->HasReceivedAck());
  EXPECT_EQ(1, received_responses_count());

  SendCommandSync("Debugger.resume");
  filter->WaitForAck();
  EXPECT_EQ(3, received_responses_count());
}

// Flaky: https://crbug.com/1263461
IN_PROC_BROWSER_TEST_F(SyntheticMouseEventTest, DISABLED_MouseEventAck) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "document.body.addEventListener('mousedown', () => {debugger;});"));

  auto filter = std::make_unique<InputMsgWatcher>(
      RenderWidgetHostImpl::From(shell()
                                     ->web_contents()
                                     ->GetPrimaryMainFrame()
                                     ->GetRenderViewHost()
                                     ->GetWidget()),
      blink::WebInputEvent::Type::kMouseDown);

  SendCommandSync("Debugger.enable");
  SendMouseEvent("mousePressed", 15, 15, "left", false);

  // We expect that the debugger message event arrives *before* the input
  // event ack, and the subsequent command response for
  // Input.dispatchMouseEvent.
  WaitForNotification("Debugger.paused");
  EXPECT_FALSE(filter->HasReceivedAck());
  EXPECT_EQ(1, received_responses_count());

  SendCommandSync("Debugger.resume");
  filter->WaitForAck();
  EXPECT_EQ(3, received_responses_count());
}

IN_PROC_BROWSER_TEST_F(SyntheticMouseEventTest, MouseEventCoordinates) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/zoom.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();
  InitMouseDownLog();
  // In about 1 out of 1000 runs, the event gets lost on the way to the
  // renderer. We repeat the event dispatch until it succeeds since we want to
  // test event coordinates.
  while (GetMouseDownLog() == "") {
    SendMouseEvent("mousePressed", 15, 15, "left", true);
  }
  ASSERT_EQ("mousedown,15,15", GetMouseDownLog());
}

// A drag started with Input.dispatchMouseEvent and never released must not
// leave the page ignoring the user's input (https://crbug.com/42323681).
IN_PROC_BROWSER_TEST_F(SyntheticMouseEventTest,
                       UserMouseDownCancelsUnreleasedDrag) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "document.body.style.margin = '0';"
      "document.body.innerHTML = '<div id=source draggable=true "
      "style=\"width:100px;height:100px\">drag</div>';"
      "dragStarted = new Promise(r => source.addEventListener('dragstart', "
      "r, {once: true}));"
      "dragEnded = new Promise(r => source.addEventListener('dragend', "
      "r, {once: true}));"
      "void 0;"));

  auto send_mouse_event = [&](const std::string& type, int x, int y,
                              int buttons) {
    base::DictValue params;
    params.Set("type", type);
    params.Set("x", x);
    params.Set("y", y);
    params.Set("button", "left");
    params.Set("buttons", buttons);
    params.Set("clickCount", 1);
    SendCommandSync("Input.dispatchMouseEvent", std::move(params));
  };
  send_mouse_event("mouseMoved", 50, 50, 0);
  send_mouse_event("mousePressed", 50, 50, 1);
  send_mouse_event("mouseMoved", 60, 60, 1);
  send_mouse_event("mouseMoved", 150, 150, 1);
  ASSERT_EQ(true, content::EvalJs(shell()->web_contents(),
                                  "dragStarted.then(() => true)"));

  // A user click (not from CDP) cancels the drag.
  content::SimulateMouseClickAt(shell()->web_contents(), 0,
                                blink::WebMouseEvent::Button::kLeft,
                                gfx::Point(150, 150));
  EXPECT_EQ(true, content::EvalJs(shell()->web_contents(),
                                  "dragEnded.then(() => true)"));

  // The page handles user input again.
  InitMouseDownLog();
  content::SimulateMouseClickAt(shell()->web_contents(), 0,
                                blink::WebMouseEvent::Button::kLeft,
                                gfx::Point(150, 150));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !GetMouseDownLog().empty(); }));
}

IN_PROC_BROWSER_TEST_F(SyntheticMouseEventTest, MouseEventCoordinatesWithZoom) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/zoom.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();
  SendCommandSync("Page.enable");
  InitMouseDownLog();

  HostZoomMap* host_zoom_map =
      HostZoomMap::GetForWebContents(shell()->web_contents());
  host_zoom_map->SetZoomLevelForHost(test_url.GetHost(),
                                     blink::ZoomFactorToZoomLevel(2.5));
  WaitForNotification("Page.frameResized", true);

  // In about 1 out of 1000 runs, the event gets lost on the way to the
  // renderer. We repeat the event dispatch until it succeeds since we want to
  // test event coordinates.
  while (GetMouseDownLog() == "") {
    SendMouseEvent("mousePressed", 15, 15, "left", true);
  }
  ASSERT_EQ("mousedown,15,15", GetMouseDownLog());
}

// Inspector Protocol zoom helpers only change renderer-side zoom. This test
// exercises the browser zoom read by InputHandler::ScaleFactor().
IN_PROC_BROWSER_TEST_F(SyntheticMouseEventTest,
                       WheelEventDeltasWithBrowserZoom) {
#if BUILDFLAG(IS_ANDROID)
  GTEST_SKIP() << "Browser zoom is not supported on Android.";
#endif
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/zoom.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();
  SendCommandSync("Page.enable");

  HostZoomMap* host_zoom_map =
      HostZoomMap::GetForWebContents(shell()->web_contents());
  host_zoom_map->SetZoomLevelForHost(test_url.GetHost(),
                                     blink::ZoomFactorToZoomLevel(2.5));
  WaitForNotification("Page.frameResized", true);
  InitScrollableWheelLog();

  ASSERT_TRUE(SendWheelEvent(6, 10));
  EvalJsResult result = content::EvalJs(
      shell()->web_contents(),
      "Promise.all([wheelEventPromise, scrollEndPromise]).then(() => "
      "[...wheelDeltas, wheelScroller.scrollLeft, wheelScroller.scrollTop])");
  const base::ListValue& values = result.ExtractList();
  ASSERT_EQ(4u, values.size());
  EXPECT_NEAR(6, values[0].GetDouble(), 1.0e-4);   // deltaX
  EXPECT_NEAR(10, values[1].GetDouble(), 1.0e-4);  // deltaY
  EXPECT_NEAR(6, values[2].GetDouble(), 0.5);      // scrollLeft
  EXPECT_NEAR(10, values[3].GetDouble(), 0.5);     // scrollTop
}

namespace {
SkBitmap DecodePNG(std::string_view base64_data) {
  std::optional<std::vector<uint8_t>> data = base::Base64Decode(base64_data);
  SkBitmap bitmap = gfx::PNGCodec::Decode(data.value());
  CHECK(!bitmap.isNull());
  return bitmap;
}

SkBitmap DecodeJPEG(std::string_view base64_data) {
  std::optional<std::vector<uint8_t>> data = base::Base64Decode(base64_data);
  SkBitmap bitmap = gfx::JPEGCodec::Decode(data.value());
  CHECK(!bitmap.isNull());
  return bitmap;
}

int ColorsSquareDiff(SkColor color1, SkColor color2) {
  auto a_diff = static_cast<int>(SkColorGetA(color1)) -
                static_cast<int>(SkColorGetA(color2));
  auto r_diff = static_cast<int>(SkColorGetR(color1)) -
                static_cast<int>(SkColorGetR(color2));
  auto g_diff = static_cast<int>(SkColorGetG(color1)) -
                static_cast<int>(SkColorGetG(color2));
  auto b_diff = static_cast<int>(SkColorGetB(color1)) -
                static_cast<int>(SkColorGetB(color2));
  return a_diff * a_diff + r_diff * r_diff + g_diff * g_diff +
             b_diff * b_diff;
}

bool ColorsMatchWithinLimit(SkColor color1,
                            SkColor color2,
                            int max_color_diff) {
  return ColorsSquareDiff(color1, color2) <= max_color_diff * max_color_diff;
}

// Adapted from cc::ExactPixelComparator.
bool MatchesBitmap(const SkBitmap& expected_bmp,
                   const SkBitmap& actual_bmp,
                   const gfx::Rect& matching_mask,
                   float device_scale_factor,
                   int max_color_diff) {
  // Number of pixels with an error
  int error_pixels_count = 0;

  gfx::Rect error_bounding_rect = gfx::Rect();

  // Scale expectations along with the mask.
  device_scale_factor = device_scale_factor ? device_scale_factor : 1;

  DCHECK(gfx::SkIRectToRect(actual_bmp.bounds()).Contains(matching_mask));

  for (int x = matching_mask.x(); x < matching_mask.right(); ++x) {
    for (int y = matching_mask.y(); y < matching_mask.bottom(); ++y) {
      if (x * device_scale_factor >= actual_bmp.width() ||
          y * device_scale_factor >= actual_bmp.height() ||
          x >= expected_bmp.width() || y >= expected_bmp.height()) {
        continue;
      }

      SkColor actual_color =
          actual_bmp.getColor(x * device_scale_factor, y * device_scale_factor);
      SkColor expected_color = expected_bmp.getColor(x, y);
      if (!ColorsMatchWithinLimit(actual_color, expected_color,
                                  max_color_diff)) {
        if (error_pixels_count < 10) {
          LOG(ERROR) << "Pixel (" << x << "," << y
                     << "). Expected: " << std::hex << expected_color
                     << ", actual: " << actual_color << std::dec
                     << ", square diff: " << ColorsSquareDiff(expected_color, actual_color);
        }
        error_pixels_count++;
        error_bounding_rect.Union(gfx::Rect(x, y, 1, 1));
      }
    }
  }

  if (error_pixels_count != 0) {
    LOG(ERROR) << "Number of pixel with an error: " << error_pixels_count;
    LOG(ERROR) << "Error Bounding Box : " << error_bounding_rect.ToString();
    return false;
  }

  return true;
}
}  // namespace

enum class ScreenshotEncoding { PNG, JPEG, WEBP };

std::string EncodingEnumToString(ScreenshotEncoding encoding) {
  switch (encoding) {
    case ScreenshotEncoding::PNG:
      return "png";
    case ScreenshotEncoding::JPEG:
      return "jpeg";
    case ScreenshotEncoding::WEBP:
      return "webp";
    default:
      return "";
  }
}

class CaptureScreenshotTest : public DevToolsProtocolTest {
 protected:
  SkBitmap CaptureScreenshot(ScreenshotEncoding encoding,
                             bool from_surface,
                             const gfx::RectF& clip = gfx::RectF(),
                             float clip_scale = 0,
                             bool capture_beyond_viewport = false,
                             bool expect_error = false) {
    base::DictValue params;
    params.Set("format", EncodingEnumToString(encoding));
    params.Set("quality", 100);
    params.Set("fromSurface", from_surface);
    if (capture_beyond_viewport) {
      params.Set("captureBeyondViewport", true);
    }
    if (clip_scale) {
      base::DictValue clip_value;
      clip_value.Set("x", clip.x());
      clip_value.Set("y", clip.y());
      clip_value.Set("width", clip.width());
      clip_value.Set("height", clip.height());
      clip_value.Set("scale", clip_scale);
      params.Set("clip", std::move(clip_value));
    }
    SendCommandSync("Page.captureScreenshot", std::move(params));

    if (expect_error && error()) {
      EXPECT_THAT(error()->FindInt("code"),
                  testing::Optional(
                      static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
    } else {
      const std::string* base64 = result()->FindString("data");
      if (encoding == ScreenshotEncoding::PNG) {
        return DecodePNG(*base64);
      } else if (encoding == ScreenshotEncoding::JPEG) {
        return DecodeJPEG(*base64);
      } else {
        // Decode not implemented.
      }
    }
    return SkBitmap();
  }

  void CaptureScreenshotAndCompareTo(const SkBitmap& expected_bitmap,
                                     ScreenshotEncoding encoding,
                                     bool from_surface,
                                     float device_scale_factor = 0,
                                     const gfx::RectF& clip = gfx::RectF(),
                                     float clip_scale = 0,
                                     bool capture_beyond_viewport = false) {
    SkBitmap result_bitmap = CaptureScreenshot(
        encoding, from_surface, clip, clip_scale, capture_beyond_viewport);

    gfx::Rect matching_mask(gfx::SkIRectToRect(expected_bitmap.bounds()));
#if BUILDFLAG(IS_MAC)
    // Mask out the corners, which may be drawn differently on Mac because of
    // rounded corners.
    matching_mask.Inset(4);
#endif

    // A color profile can be installed on the host that could affect
    // pixel colors. Also JPEG compression could further distort the color.
    // Allow some error between actual and expected pixel values.
    // That assumes there is no shift in pixel positions, so it only works
    // reliably if all pixels have equal values.
    int max_color_diff = 20;

    EXPECT_TRUE(MatchesBitmap(expected_bitmap, result_bitmap, matching_mask,
                              device_scale_factor, max_color_diff));
  }

  gfx::Size GetPageContentSize() {
    const base::DictValue* content_size =
        SendCommandSync("Page.getLayoutMetrics")->FindDict("cssContentSize");
    return gfx::Size(content_size->FindInt("width").value(),
                     content_size->FindInt("height").value());
  }

  // We compare against the actual physical backing size rather than the
  // view size, because the view size is stored adjusted for DPI and only in
  // integer precision.
  gfx::Size GetViewSize() {
    return static_cast<RenderWidgetHostViewBase*>(
               shell()->web_contents()->GetRenderWidgetHostView())
        ->GetCompositorViewportPixelSize();
  }

  // We compare the bitmap with the captured screenshot to verify the
  // size and color of the screenshot.
  SkBitmap GenerateBitmap(gfx::Size size, SkColor color) {
    SkBitmap expected_bitmap;
    expected_bitmap.allocN32Pixels(size.width(), size.height());
    expected_bitmap.eraseColor(color);
    return expected_bitmap;
  }

  void SetDefaultBackgroundColorOverride(int r, int g, int b, float a) {
    auto params = base::DictValue();
    base::DictValue color;
    color.Set("r", r);
    color.Set("g", g);
    color.Set("b", b);
    color.Set("a", a);
    params.Set("color", std::move(color));
    SendCommandSync("Emulation.setDefaultBackgroundColorOverride",
                    std::move(params));
  }

  void SetDeviceMetricsOverride(int width,
                                int height,
                                float device_scale_factor,
                                bool mobile,
                                std::optional<bool> fitWindow) {
    auto params = base::DictValue();
    params.Set("width", width);
    params.Set("height", height);
    params.Set("deviceScaleFactor", device_scale_factor);
    params.Set("mobile", mobile);
    if (fitWindow.has_value()) {
      params.Set("fitWindow", fitWindow.value());
    }
    SendCommandSync("Emulation.setDeviceMetricsOverride", std::move(params));
  }

  // Takes a screenshot of a colored box that is positioned inside the frame.
  void PlaceAndCaptureBox(const gfx::Size& frame_size,
                          const gfx::Size& box_size,
                          float screenshot_scale,
                          float device_scale_factor) {
    static const int kBoxOffsetHeight = 100;
    const gfx::Size scaled_box_size =
        ScaleToFlooredSize(box_size, screenshot_scale);
    base::DictValue params;

    VLOG(1) << "Testing screenshot of box with size " << box_size.width() << "x"
            << box_size.height() << "px at scale " << screenshot_scale
            << " ...";

    // Draw a blue box of provided size in the horizontal center of the page.
    EXPECT_TRUE(content::ExecJs(
        shell()->web_contents(),
        base::StringPrintf(
            "var style = document.body.style;                             "
            "style.overflow = 'hidden';                                   "
            "style.minHeight = '%dpx';                                    "
            "style.backgroundImage = 'linear-gradient(#0000ff, #0000ff)'; "
            "style.backgroundSize = '%dpx %dpx';                          "
            "style.backgroundPosition = '50%% %dpx';                      "
            "style.backgroundRepeat = 'no-repeat';                        ",
            box_size.height() + kBoxOffsetHeight, box_size.width(),
            box_size.height(), kBoxOffsetHeight)));

    // Force frame size: The offset of the blue box within the frame shouldn't
    // change during screenshotting. This verifies that the page doesn't observe
    // a change in frame size as a side effect of screenshotting.
    SetDeviceMetricsOverride(frame_size.width(), frame_size.height(),
                             device_scale_factor, false, std::nullopt);

    // Resize frame to scaled blue box size.
    gfx::RectF clip;
    clip.set_width(box_size.width());
    clip.set_height(box_size.height());
    clip.set_x((frame_size.width() - box_size.width()) / 2.);
    clip.set_y(kBoxOffsetHeight);

    // Capture screenshot and verify that it is indeed blue.
    SkBitmap expected_bitmap =
        GenerateBitmap(scaled_box_size, SkColorSetRGB(0x00, 0x00, 0xff));

    // If the device scale factor is 0,
    // get the original device scale factor to compare with
    if (!device_scale_factor) {
      device_scale_factor =
          display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();
    }

    CaptureScreenshotAndCompareTo(expected_bitmap, ScreenshotEncoding::PNG,
                                  /*from_surface=*/true, device_scale_factor,
                                  clip, screenshot_scale);

    // Reset for next screenshot.
    SendCommandSync("Emulation.clearDeviceMetricsOverride");
  }

#if BUILDFLAG(ENABLE_LIBAOM)
  protocol::TracingHandler* GetTracingHandler() {
    auto handlers = protocol::TracingHandler::ForAgentHost(
        static_cast<DevToolsAgentHostImpl*>(agent_host_.get()));
    return handlers.empty() ? nullptr : handlers[0];
  }

  void RepaintUntilVideoFrameSize(
      base::FunctionRef<bool(const gfx::Size&)> predicate) {
    protocol::TracingHandler* handler = GetTracingHandler();
    ASSERT_TRUE(handler);
    RenderFrameSubmissionObserver observer(shell()->web_contents());
    while (!predicate(handler->last_video_frame_size_for_testing())) {
      ++repaint_color_step_;
      observer.SetWaitForNextFrame();
      ASSERT_TRUE(content::ExecJs(
          shell()->web_contents(),
          base::StringPrintf(
              "document.body.style.backgroundColor = 'rgb(%d, %d, %d)';",
              (repaint_color_step_ * 37) % 256,
              (repaint_color_step_ * 73) % 256,
              (repaint_color_step_ * 109) % 256)));
      observer.WaitForNextFrameSubmission();
      ForceNewCompositorFrameFromBrowser(shell()->web_contents());
      WaitForBrowserCompositorFramePresented(shell()->web_contents());
      if (!predicate(handler->last_video_frame_size_for_testing())) {
        base::RunLoop loop;
        base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE, loop.QuitClosure(), base::Milliseconds(15));
        loop.Run();
      }
    }
  }

  void TriggerRepaintsForTracing() {
    constexpr auto kColors = std::to_array<std::string_view>(
        {"#654321", "#abcdef", "#fedcba", "#112233"});
    RenderFrameSubmissionObserver observer(shell()->web_contents());
    for (std::string_view color : kColors) {
      observer.SetWaitForNextFrame();
      ASSERT_TRUE(content::ExecJs(
          shell()->web_contents(),
          base::StringPrintf("document.body.style.backgroundColor = '%.*s';",
                             static_cast<int>(color.size()), color.data())));
      observer.WaitForNextFrameSubmission();
      ForceNewCompositorFrameFromBrowser(shell()->web_contents());
      WaitForBrowserCompositorFramePresented(shell()->web_contents());
    }
  }

  void VerifyVideoScreenshotEvents(
      const std::vector<base::DictValue>& screenshot_events,
      size_t min_key_frames = 1) {
    ASSERT_GE(screenshot_events.size(), 2u)
        << "Expected >= 2 video screenshot events, got "
        << screenshot_events.size();

    double last_display_time = 0.0;
    size_t key_frame_count = 0;
    for (size_t i = 0; i < screenshot_events.size(); ++i) {
      const base::DictValue* args = screenshot_events[i].FindDict("args");
      ASSERT_TRUE(args) << "Event " << i << " missing args";

      const std::string* av1_chunk = args->FindString("av1_chunk");
      ASSERT_TRUE(av1_chunk) << "Event " << i << " missing av1_chunk";
      std::string decoded_chunk;
      EXPECT_TRUE(base::Base64Decode(*av1_chunk, &decoded_chunk))
          << "Event " << i << " av1_chunk is not valid base64";
      EXPECT_FALSE(decoded_chunk.empty());

      std::optional<bool> key_frame = args->FindBool("key_frame");
      ASSERT_NE(key_frame, std::nullopt)
          << "Event " << i << " missing key_frame";
      if (i == 0) {
        EXPECT_TRUE(*key_frame);
      }
      if (*key_frame) {
        ++key_frame_count;
      }

      std::optional<double> display_time =
          args->FindDouble("expected_display_time");
      ASSERT_NE(display_time, std::nullopt)
          << "Event " << i << " missing expected_display_time";
      EXPECT_GT(*display_time, 0.0);
      EXPECT_GE(*display_time, last_display_time);
      last_display_time = *display_time;

      EXPECT_NE(args->FindDouble("frame_sequence"), std::nullopt);
      EXPECT_NE(args->FindDouble("source_id"), std::nullopt);
    }
    EXPECT_GE(key_frame_count, min_key_frames)
        << "Expected >= " << min_key_frames << " keyframes, got "
        << key_frame_count;
  }

  void CollectScreenshotEvents(
      std::vector<base::DictValue>* video_events,
      std::vector<base::DictValue>* bitmap_events = nullptr) {
    while (HasExistingNotification("Tracing.dataCollected")) {
      base::DictValue notification =
          WaitForNotification("Tracing.dataCollected", /*allow_existing=*/true);
      const base::ListValue* value_list = notification.FindList("value");
      if (!value_list) {
        continue;
      }
      for (const auto& item : *value_list) {
        const base::DictValue* dict = item.GetIfDict();
        if (!dict) {
          continue;
        }
        const std::string* name = dict->FindString("name");
        const std::string* cat = dict->FindString("cat");
        if (!name || !cat) {
          continue;
        }
        if (video_events && *name == "VideoScreenshot" &&
            *cat == "disabled-by-default-devtools.video_screenshot") {
          video_events->push_back(dict->Clone());
        } else if (bitmap_events && *name == "Screenshot" &&
                   *cat == "disabled-by-default-devtools.screenshot") {
          bitmap_events->push_back(dict->Clone());
        }
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_LIBAOM)

  bool IsTrusted() override { return is_trusted_; }

  bool is_trusted_ = true;
  int repaint_color_step_ = 0;

 private:
#if !BUILDFLAG(IS_ANDROID)
  void SetUp() override {
    EnablePixelOutput();
    DevToolsProtocolTest::SetUp();
  }
#endif
};

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       CaptureScreenshotBeyondViewport_OutOfView) {
  // TODO(crbug.com/40488022) This test fails consistently on low-end Android
  // devices.
  if (base::SysInfo::IsLowEndDevice())
    return;

  // Load dummy page before getting the view size.
  shell()->LoadURL(GURL("data:text/html,"));
  gfx::Size view_size = GetViewSize();

  // Make a page a bit bigger than the view to force scrollbars to be shown.
  shell()->LoadURL(
      GURL(base::StringPrintf("data:text/html,"
                              R"(<body style='background:%%23123456;height:%dpx;
                         width:%dpx'></body>)",
                              /*content_height*/ view_size.height() + 10,
                              /*content_width*/ view_size.width() + 10)));

  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  // Generate expected screenshot without any scrollbars.
  gfx::Size actual_page_size = GetPageContentSize();
  SkBitmap expected_bitmap =
      GenerateBitmap(actual_page_size, SkColorSetRGB(0x12, 0x34, 0x56));

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();

  // Verify there are no scrollbars on the screenshot.
  CaptureScreenshotAndCompareTo(
      expected_bitmap, ScreenshotEncoding::PNG, /*from_surface=*/true,
      device_scale_factor,
      /*clip=*/
      gfx::RectF(0, 0, actual_page_size.width(), actual_page_size.height()),
      /*clip_scale=*/1, /*capture_beyond_viewport=*/true);
  CaptureScreenshotAndCompareTo(expected_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);
}

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       CaptureScreenshotBeyondViewport_IFrame) {
  // TODO(crbug.com/40488022) This test fails consistently on low-end Android
  // devices.
  if (base::SysInfo::IsLowEndDevice())
    return;

  // Load dummy page before getting the view size.
  shell()->LoadURL(GURL("data:text/html,"));
  gfx::Size view_size = GetViewSize();

  // Make a page a bit bigger than the view to force scrollbars to be shown.
  int content_height = view_size.height() + 50;
  int content_width = view_size.width() + 50;
  int margin = 100;
  shell()->LoadURL(
      GURL(base::StringPrintf("data:text/html,"
                              R"(
            <body style=' height:%dpx;
                          width:%dpx;'>
            <iframe style=" height:%dpx;
                            width:%dpx;
                            background:%%23123456;
                            border:none;">
            </iframe></body>
          )",
                              content_height + margin, content_width + margin,
                              content_height, content_width)));

  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  // Generate expected screenshot without any scrollbars.
  SkBitmap expected_bitmap =
      GenerateBitmap(gfx::Size(content_width, content_height),
                     SkColorSetRGB(0x12, 0x34, 0x56));

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();

  // Verify there are no scrollbars on the screenshot.
  // Even if margin is 0 then the iframe appears 8px away from beginning of the
  // page
  CaptureScreenshotAndCompareTo(
      expected_bitmap, ScreenshotEncoding::PNG, /*from_surface=*/true,
      device_scale_factor,
      /*clip=*/gfx::RectF(8, 8, content_width, content_height),
      /*clip_scale=*/1, /*capture_beyond_viewport=*/true);
}

// ChromeOS and Android has fading out scrollbars, which makes the test flacky.
// TODO(crbug.com/40157725) Android has a problem with changing scale.
// TODO(crbug.com/40156819) Android Lollipop has a problem with capturing
// screenshot.
// TODO(crbug.com/40815512): Failing on MacOS.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
#define MAYBE_CaptureScreenshotBeyondViewport_InnerScrollbarsAreShown \
  DISABLED_CaptureScreenshotBeyondViewport_InnerScrollbarsAreShown
#else
#define MAYBE_CaptureScreenshotBeyondViewport_InnerScrollbarsAreShown \
  CaptureScreenshotBeyondViewport_InnerScrollbarsAreShown
#endif
IN_PROC_BROWSER_TEST_F(
    CaptureScreenshotTest,
    MAYBE_CaptureScreenshotBeyondViewport_InnerScrollbarsAreShown) {
  // TODO(crbug.com/40488022) This test fails consistently on low-end Android
  // devices.
  if (base::SysInfo::IsLowEndDevice())
    return;

  shell()->LoadURL(GURL(
      "data:text/html,<body><div style='width: 50px; height: 50px; overflow: "
      "scroll;'><h3>test</h3><h3>test</h3><h3>test</h3></div></body>"));

  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  gfx::Size view_size = GetViewSize();

  // Capture a screenshot not "from surface", meaning without emulation and
  // without changing preferences, as-is.
  SkBitmap expected_bitmap =
      CaptureScreenshot(ScreenshotEncoding::PNG, /*from_surface=*/false);

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();

  // Compare the captured screenshot with one made "from_surface", where actual
  // scrollbar magic happened, and verify it looks the same, meaning the
  // internal scrollbars are rendered.
  CaptureScreenshotAndCompareTo(
      expected_bitmap, ScreenshotEncoding::PNG, /*from_surface=*/true,
      device_scale_factor,
      /*clip=*/gfx::RectF(0, 0, view_size.width(), view_size.height()),
      /*clip_scale=*/1, /*capture_beyond_viewport=*/true);
}

// ChromeOS and Android don't support software compositing.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

class NoGPUCaptureScreenshotTest : public CaptureScreenshotTest {
  void SetUpCommandLine(base::CommandLine* command_line) override {
    CaptureScreenshotTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kDisableGpu);
  }
};

// Tests that large screenshots are composited fine with software compositor.
// Regression test for https://crbug.com/1137291.
// Flaky on Linux.  http://crbug.com/1301176
// TODO(crbug.com/396301195): Failing on Win 10 Tests x64 dbg bot.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_LargeScreenshot DISABLED_LargeScreenshot
#else
#define MAYBE_LargeScreenshot LargeScreenshot
#endif
IN_PROC_BROWSER_TEST_F(NoGPUCaptureScreenshotTest, MAYBE_LargeScreenshot) {
  // This test fails consistently on low-end Android devices.
  // See crbug.com/653637.
  // TODO(eseckler): Reenable with error limit if necessary.
  if (base::SysInfo::IsLowEndDevice())
    return;
  // If disabling software compositing is disabled by the test caller,
  // we're out of luck.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableSoftwareCompositingFallback)) {
    return;
  }
  shell()->LoadURL(
      GURL("data:text/html,"
           "<style>body,html { padding: 0; margin: 0; }</style>"
           "<div style='width: 1250px; height: 8440px; "
           "     background: linear-gradient(red, blue)'></div>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDeviceMetricsOverride(/*width=*/1280, /*height=*/8440,
                           /*device_scale_factor=*/1,
                           /*mobile=*/false,
                           /*fitWindow=*/std::nullopt);
  auto bitmap = CaptureScreenshot(ScreenshotEncoding::PNG, true,
                                  gfx::RectF(0, 0, 1280, 8440), 1);
  SendCommandSync("Emulation.clearDeviceMetricsOverride");

  EXPECT_EQ(1280, bitmap.width());
  EXPECT_EQ(8440, bitmap.height());

  // Top-left is red-ish.
  SkColor top_left = bitmap.getColor(0, 0);
  EXPECT_GT(static_cast<int>(SkColorGetR(top_left)), 128);
  EXPECT_LT(static_cast<int>(SkColorGetB(top_left)), 128);

  // Bottom-left is blue-ish.
  SkColor bottom_left = bitmap.getColor(0, 8339);
  EXPECT_LT(static_cast<int>(SkColorGetR(bottom_left)), 128);
  EXPECT_GT(static_cast<int>(SkColorGetB(bottom_left)), 128);
}

#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

class HiDpiCaptureScreenshotTest : public CaptureScreenshotTest {
 protected:
  void SetUp() override {
    EnablePixelOutput(/*force_device_scale_factor=*/2.0f);
    DevToolsProtocolTest::SetUp();
  }
};

IN_PROC_BROWSER_TEST_F(HiDpiCaptureScreenshotTest,
                       FractionalClipRoundsAfterScale) {
  shell()->LoadURL(
      GURL("data:text/html,"
           "<!doctype html><style>html,body{margin:0;width:400px;height:300px}"
           "body{background:%230000ff}.edge{position:absolute}"
           ".left{left:0;top:0;width:4px;height:100px;background:%23ff0000}"
           ".right{left:188px;top:0;width:20px;height:100px;"
           "background:%2300ff00}.top{left:0;top:0;width:220px;height:4px;"
           "background:%23ffff00}.bottom{left:0;top:18px;width:220px;"
           "height:20px;background:%2300ffff}</style>"
           "<div class='edge left'></div><div class='edge right'></div>"
           "<div class='edge top'></div><div class='edge bottom'></div>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  constexpr float kDeviceScaleFactor = 3;
  SetDeviceMetricsOverride(/*width=*/400, /*height=*/300, kDeviceScaleFactor,
                           /*mobile=*/false,
                           /*fitWindow=*/std::nullopt);
  ASSERT_FALSE(error());
  ASSERT_FLOAT_EQ(2.0f, shell()
                            ->web_contents()
                            ->GetPrimaryMainFrame()
                            ->GetRenderWidgetHost()
                            ->GetDeviceScaleFactor());

  auto capture_clip = [this](double width, double height) {
    base::DictValue params;
    params.Set("format", EncodingEnumToString(ScreenshotEncoding::PNG));
    params.Set("fromSurface", true);
    base::DictValue clip;
    clip.Set("x", 0);
    clip.Set("y", 0);
    clip.Set("width", width);
    clip.Set("height", height);
    clip.Set("scale", 1);
    params.Set("clip", std::move(clip));
    const base::DictValue* result =
        SendCommandSync("Page.captureScreenshot", std::move(params));
    if (error() || !result) {
      ADD_FAILURE() << "Page.captureScreenshot failed";
      return SkBitmap();
    }
    const std::string* encoded_screenshot = result->FindString("data");
    if (!encoded_screenshot) {
      ADD_FAILURE() << "Page.captureScreenshot returned no data";
      return SkBitmap();
    }
    return DecodePNG(*encoded_screenshot);
  };

  auto expect_edge_colors = [](const SkBitmap& screenshot) {
    EXPECT_TRUE(ColorsMatchWithinLimit(
        screenshot.getColor(0, screenshot.height() / 2),
        SkColorSetRGB(0xff, 0x00, 0x00), /*max_color_diff=*/20));
    EXPECT_TRUE(ColorsMatchWithinLimit(
        screenshot.getColor(screenshot.width() - 1, screenshot.height() / 2),
        SkColorSetRGB(0x00, 0xff, 0x00), /*max_color_diff=*/20));
    EXPECT_TRUE(ColorsMatchWithinLimit(
        screenshot.getColor(screenshot.width() / 2, 0),
        SkColorSetRGB(0xff, 0xff, 0x00), /*max_color_diff=*/20));
    EXPECT_TRUE(ColorsMatchWithinLimit(
        screenshot.getColor(screenshot.width() / 2, screenshot.height() - 1),
        SkColorSetRGB(0x00, 0xff, 0xff), /*max_color_diff=*/20));
    EXPECT_TRUE(ColorsMatchWithinLimit(
        screenshot.getColor(screenshot.width() / 2, screenshot.height() / 2),
        SkColorSetRGB(0x00, 0x00, 0xff), /*max_color_diff=*/20));
  };

  SkBitmap bitmap = capture_clip(/*width=*/192.65625,
                                 /*height=*/21.671875);
  ASSERT_FALSE(bitmap.empty());
  // The scaled dimensions are 577.96875 by 65.015625. This distinguishes
  // nearest rounding from truncating before scale, floor, and ceiling. The
  // asymmetric edges also catch wrapping if the captured source is too small.
  EXPECT_EQ(gfx::Size(578, 65), gfx::Size(bitmap.width(), bitmap.height()));
  expect_edge_colors(bitmap);

  // This width rounds to 579 directly but 580 after narrowing to float, so it
  // also protects the protocol's double precision through the conversion.
  SkBitmap precision_bitmap = capture_clip(/*width=*/193.166666,
                                           /*height=*/21.671875);
  ASSERT_FALSE(precision_bitmap.empty());
  EXPECT_EQ(gfx::Size(579, 65),
            gfx::Size(precision_bitmap.width(), precision_bitmap.height()));

  // An empty requested size is the no-crop sentinel, so a positive subpixel
  // clip must still produce the minimum 1x1 physical bitmap.
  SkBitmap subpixel_bitmap = capture_clip(/*width=*/0.1, /*height=*/0.1);
  ASSERT_FALSE(subpixel_bitmap.empty());
  EXPECT_EQ(gfx::Size(1, 1),
            gfx::Size(subpixel_bitmap.width(), subpixel_bitmap.height()));

  // Nearest rounding requests 579x65 physical pixels, while rounding the
  // temporary view before applying its 2x native scale would provide only
  // 578x64. Verify that the final column and row come from the right and
  // bottom edges instead of wrapping around to the left and top edges.
  SkBitmap containment_bitmap =
      capture_clip(/*width=*/192.83333333333334, /*height=*/21.5);
  ASSERT_FALSE(containment_bitmap.empty());
  EXPECT_EQ(gfx::Size(579, 65),
            gfx::Size(containment_bitmap.width(), containment_bitmap.height()));
  expect_edge_colors(containment_bitmap);
  SendCommandSync("Emulation.clearDeviceMetricsOverride");
}

// Setting frame size (through RWHV) is not supported on Android.
// This test seems to be very flaky on all platforms: https://crbug.com/801173
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest, DISABLED_CaptureScreenshotArea) {
  static const gfx::Size kFrameSize(800, 600);

  shell()->LoadURL(GURL("about:blank"));
  Attach();

  // Test capturing a subarea inside the emulated frame at different scales.
  PlaceAndCaptureBox(kFrameSize, gfx::Size(100, 200), 1.0, 1.);
  PlaceAndCaptureBox(kFrameSize, gfx::Size(100, 200), 2.0, 1.);
  PlaceAndCaptureBox(kFrameSize, gfx::Size(100, 200), 0.5, 1.);

  // Check non-1 device scale factor.
  PlaceAndCaptureBox(kFrameSize, gfx::Size(100, 200), 1.0, 2.);
  // Ensure not emulating device scale factor works.
  PlaceAndCaptureBox(kFrameSize, gfx::Size(100, 200), 1.0, 0.);
}

// Verifies that setDefaultBackgroundColorOverride changes the background color
// of a page that does not specify one.
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       SetDefaultBackgroundColorOverride) {
  if (base::SysInfo::IsLowEndDevice())
    return;

  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDefaultBackgroundColorOverride(/*r=*/0x00, /*g=*/0x00, /*b=*/0xff,
                                    /*a=*/1.0);

  gfx::Size view_size = GetViewSize();
  SkBitmap expected_bitmap =
      GenerateBitmap(view_size, SkColorSetRGB(0x00, 0x00, 0xff));
  CaptureScreenshotAndCompareTo(expected_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true);

  // Tests that resetting Emulation.setDefaultBackgroundColorOverride
  // clears the background color override.
  SendCommandSync("Emulation.setDefaultBackgroundColorOverride");
  expected_bitmap.eraseColor(SK_ColorWHITE);
  CaptureScreenshotAndCompareTo(expected_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true);
}

// Bellow tests verify that setDefaultBackgroundColor and captureScreenshot
// support a fully and semi-transparent background,
// and that setDeviceMetricsOverride doesn't affect it.
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
// TODO(crbug.com/40875549): Fix this failing test
#if BUILDFLAG(IS_ANDROID)
                       DISABLED_TransparentScreenshotsViewport) {
#else
                       TransparentScreenshotsViewport) {
#endif
  if (base::SysInfo::IsLowEndDevice())
    return;

  shell()->LoadURL(
      GURL("data:text/html,<body style='background:transparent'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDefaultBackgroundColorOverride(/*r=*/0, /*g=*/0, /*b=*/0, /*a=*/0);

  gfx::Size view_size = GetViewSize();
  SkBitmap expected_viewport_bitmap =
      GenerateBitmap(view_size, SK_ColorTRANSPARENT);

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true);

#if !BUILDFLAG(IS_ANDROID)

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();

  // Check that device emulation does not affect the transparency.
  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0,
                           /*mobile=*/false,
                           /*fitWindow=*/false);
  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
#endif  // !BUILDFLAG(IS_ANDROID)

  SetDefaultBackgroundColorOverride(/*r=*/255, /*g=*/0, /*b=*/0,
                                    /*a=*/1.0 / 255 * 16);

  expected_viewport_bitmap.eraseColor(SkColorSetARGB(16, 255, 0, 0));

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true);

#if !BUILDFLAG(IS_ANDROID)
  // Check that device emulation does not affect the transparency.

  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0, /*mobile=*/false,
                           /*fitWindow=*/false);

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
#endif  // !BUILDFLAG(IS_ANDROID)
}

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
// TODO(crbug.com/40875549): Fix this failing test
#if BUILDFLAG(IS_ANDROID)
                       DISABLED_TransparentScreenshotsBeyondViewport) {
#else
                       TransparentScreenshotsBeyondViewport) {
#endif
  if (base::SysInfo::IsLowEndDevice())
    return;

  shell()->LoadURL(
      GURL("data:text/html,<body style='background:transparent'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDefaultBackgroundColorOverride(/*r=*/0, /*g=*/0, /*b=*/0, /*a=*/0);

  gfx::Size view_size = GetViewSize();

  // When capturing full page screenshots, the page content size can differ
  // from the defined dimensions. Therefore, we need to check for the actual
  // layout metrics of the page and compare that with our result.
  SkBitmap expected_full_page_bitmap =
      GenerateBitmap(GetPageContentSize(), SK_ColorTRANSPARENT);
  SkBitmap expected_clip_bitmap =
      GenerateBitmap(view_size, SK_ColorTRANSPARENT);

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();
  gfx::RectF clip;
  clip.SetRect(0, 0, view_size.width(), view_size.height());

  // checks for beyond_viewport
  CaptureScreenshotAndCompareTo(expected_clip_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                clip, /*clip_scale=*/1,
                                /*capture_beyond_viewport=*/true);
  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

#if !BUILDFLAG(IS_ANDROID)

  // Check that device emulation does not affect the transparency.
  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0,
                           /*mobile=*/false,
                           /*fitWindow=*/false);

  // checks for beyond_viewport
  CaptureScreenshotAndCompareTo(expected_clip_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                clip,
                                /*clip_scale=*/1,
                                /*capture_beyond_viewport=*/true);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
#endif  // !BUILDFLAG(IS_ANDROID)

  SetDefaultBackgroundColorOverride(/*r=*/255, /*g=*/0, /*b=*/0,
                                    /*a=*/1.0 / 255 * 16);

  // When capturing full page screenshots, the page content size can differ
  // from the defined dimensions. Therefore, we need to check for the actual
  // layout metrics of the page and compare that with our result.
  expected_full_page_bitmap =
      GenerateBitmap(GetPageContentSize(), SkColorSetARGB(16, 255, 0, 0));

  expected_clip_bitmap =
      GenerateBitmap(view_size, SkColorSetARGB(16, 255, 0, 0));

  // Check for beyond-viewport
  CaptureScreenshotAndCompareTo(expected_clip_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                clip,
                                /*clip_scale=*/1,
                                /*capture_beyond_viewport=*/true);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

#if !BUILDFLAG(IS_ANDROID)
  // Check that device emulation does not affect the transparency.

  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0, /*mobile=*/false,
                           /*fitWindow=*/false);

  // Checks for beyond_viewport
  CaptureScreenshotAndCompareTo(expected_clip_bitmap, ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/clip,
                                /*clip_scale=*/1,
                                /*capture_beyond_viewport=*/true);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
#endif  // !BUILDFLAG(IS_ANDROID)
}

// TODO(crbug.com/40239673): Semi-transparent screenshots of viewport fail on
// android devices - a scrollbar is showing.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest, TransparentScreenshotsFull) {
  if (base::SysInfo::IsLowEndDevice())
    return;

  shell()->LoadURL(
      GURL("data:text/html,<body style='background:transparent'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDefaultBackgroundColorOverride(/*r=*/0, /*g=*/0, /*b=*/0, /*a=*/0);

  gfx::Size view_size = GetViewSize();
  SkBitmap expected_viewport_bitmap =
      GenerateBitmap(view_size, SK_ColorTRANSPARENT);

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true);  //.

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();
  gfx::RectF clip;
  clip.SetRect(0, 0, view_size.width(), view_size.height());

  // checks for beyond_viewport
  CaptureScreenshotAndCompareTo(
      expected_viewport_bitmap, ScreenshotEncoding::PNG,
      /*from_surface=*/true, device_scale_factor, clip, /*clip_scale=*/1,
      /*capture_beyond_viewport=*/true);

  // When capturing full page screenshots, the page content size can differ
  // from the defined dimensions. Therefore, we need to check for the actual
  // layout metrics of the page and compare that with our result.
  SkBitmap expected_full_page_bitmap =
      GenerateBitmap(GetPageContentSize(), SK_ColorTRANSPARENT);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  // Check that device emulation does not affect the transparency.
  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0,
                           /*mobile=*/false,
                           /*fitWindow=*/false);

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor);

  // checks for beyond_viewport
  CaptureScreenshotAndCompareTo(
      expected_viewport_bitmap, ScreenshotEncoding::PNG,
      /*from_surface=*/true, device_scale_factor, clip,
      /*clip_scale=*/1,
      /*capture_beyond_viewport=*/true);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");

  SetDefaultBackgroundColorOverride(/*r=*/255, /*g=*/0, /*b=*/0,
                                    /*a=*/1.0 / 255 * 16);

  expected_viewport_bitmap.eraseColor(SkColorSetARGB(16, 255, 0, 0));

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true);

  // Check for beyond-viewport
  CaptureScreenshotAndCompareTo(
      expected_viewport_bitmap, ScreenshotEncoding::PNG,
      /*from_surface=*/true, device_scale_factor, clip,
      /*clip_scale=*/1,
      /*capture_beyond_viewport=*/true);

  // When capturing full page screenshots, the page content size can differ
  // from the defined dimensions. Therefore, we need to check for the actual
  // layout metrics of the page and compare that with our result.
  expected_full_page_bitmap =
      GenerateBitmap(GetPageContentSize(), SkColorSetARGB(16, 255, 0, 0));

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  // Check that device emulation does not affect the transparency.

  SetDeviceMetricsOverride(view_size.width(), view_size.height(),
                           /*device_scale_factor=*/0, /*mobile=*/false,
                           /*fitWindow=*/false);

  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor);

  // Checks for beyond_viewport
  CaptureScreenshotAndCompareTo(expected_viewport_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/clip,
                                /*clip_scale=*/1,
                                /*capture_beyond_viewport=*/true);

  CaptureScreenshotAndCompareTo(expected_full_page_bitmap,
                                ScreenshotEncoding::PNG,
                                /*from_surface=*/true, device_scale_factor,
                                /*clip=*/gfx::RectF(), /*clip_scale=*/0,
                                /*capture_beyond_viewport=*/true);

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
// Verifies that CaptureScreenshotsBeyondViewport supports emulation with the
// use of setDeviceMetricsOverride and setDefaultBackgroundColorOverride
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       CaptureScreenshotBeyondViewport_Emulation) {
  // TODO(crbug.com/40488022) This test fails consistently on low-end Android
  // devices.
  if (base::SysInfo::IsLowEndDevice())
    return;

  // Load dummy page before getting the view size.
  shell()->LoadURL(GURL("data:text/html,"));

  gfx::Size view_size = GetViewSize();

  // Make a page a bigger than the view to have fullpage behaviour.
  int content_height = view_size.height() + 100;
  int content_width = view_size.width() + 100;

  shell()->LoadURL(
      GURL(base::StringPrintf("data:text/html,"
                              R"(<body style='background:%%23123456;height:%dpx;
                              width:%dpx'></body>)",
                              content_height, content_width)));

  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  SetDefaultBackgroundColorOverride(/*r=*/0x12, /*g=*/0x34, /*b=*/0x56,
                                    /*a=*/1.0);

  float device_scale_factor =
      display::Screen::Get()->GetPrimaryDisplay().device_scale_factor();

  // Check device emulation.
  // Additionally checks if emulation doesnt affect color change
  SetDeviceMetricsOverride(content_width, content_height,
                           /*device_scale_factor=*/0, /*mobile=*/false,
                           /*fitWindow=*/false);
  gfx::Size actual_page_size = GetPageContentSize();
  SkBitmap expected_bitmap =
      GenerateBitmap(actual_page_size, SkColorSetRGB(0x12, 0x34, 0x56));

  // Test for no Clip
  CaptureScreenshotAndCompareTo(
      expected_bitmap, ScreenshotEncoding::PNG,
      /*from_surface=*/true, device_scale_factor, /*clip=*/gfx::RectF(),
      /*clip_scale=*/0, /*capture_beyond_viewport=*/true);
  // Test for Clip
  CaptureScreenshotAndCompareTo(
      expected_bitmap, ScreenshotEncoding::PNG, /*from_surface=*/true,
      device_scale_factor,
      /*clip=*/
      gfx::RectF(0, 0, actual_page_size.width(), actual_page_size.height()),
      /*clip_scale=*/1, /*capture_beyond_viewport=*/true);
  SendCommandSync("Emulation.clearDeviceMetricsOverride");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       OnlyScreenshotsFromSurfaceWhenUnsafeNotAllowed) {
  is_trusted_ = false;
  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  CaptureScreenshot(ScreenshotEncoding::PNG, false, gfx::RectF(), 0, true,
                    true);
}

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest, ScreencastSendsLastRepaint) {
  shell()->LoadURL(
      GURL("data:text/html,<body style='background:%23ff0000'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();
  SendCommandSync("Page.enable");

  base::DictValue params;
  params.Set("format", "png");
  // Only allow a single frame in flight, so that the repaint below cannot be
  // sent before the first frame is acknowledged.
  params.Set("maxFramesInFlight", 1);
  params.Set("sendLastFrame", true);
  SendCommandSync("Page.startScreencast", std::move(params));
  ASSERT_FALSE(error());

  base::DictValue frame = WaitForNotification("Page.screencastFrame", true);
  std::optional<int> session_id = frame.FindInt("sessionId");
  const std::string* data = frame.FindString("data");
  ASSERT_TRUE(session_id && data) << "Did not receive a screencast frame";
  std::optional<double> timestamp =
      frame.FindDoubleByDottedPath("metadata.timestamp");
  ASSERT_TRUE(timestamp);
  EXPECT_NEAR(*timestamp, base::Time::Now().InSecondsFSinceUnixEpoch(),
              base::Minutes(1).InSecondsF());
  // Screencast frames go through video encoding, so the colors are not exact.
  constexpr int kMaxColorDiff = 20;
  SkBitmap bitmap = DecodePNG(*data);
  EXPECT_TRUE(ColorsMatchWithinLimit(
      SK_ColorRED, bitmap.getColor(bitmap.width() / 2, bitmap.height() / 2),
      kMaxColorDiff));

  // Repaint the page while the first frame is still in flight.
  RenderFrameSubmissionObserver observer(shell()->web_contents());
  ASSERT_TRUE(ExecJs(shell(), "document.body.style.background = '#00ff00'"));
  observer.WaitForAnyFrameSubmission();
  // Waiting for the renderer-side frame submission is not enough - make sure
  // the browser compositor has drawn it, so that the capturer has picked it
  // up and delivered it to the page handler.
  ForceNewCompositorFrameFromBrowser(shell()->web_contents());
  WaitForBrowserCompositorFramePresented(shell()->web_contents());

  // The capturer delivers frames to the page handler asynchronously. The frame
  // withheld by the page handler can still show the old content when the ack
  // arrives: the capturer can produce more than one frame of the red page, and
  // the frame with the repaint can arrive after the ack. Acknowledge frames
  // until the frame with the repaint arrives. The test times out if the page
  // handler does not deliver the repaint.
  while (true) {
    base::DictValue ack;
    ack.Set("sessionId", *session_id);
    SendCommandSync("Page.screencastFrameAck", std::move(ack));

    base::DictValue next = WaitForNotification("Page.screencastFrame", true);
    // Acknowledge each frame with the session id of that frame.
    session_id = next.FindInt("sessionId");
    const std::string* next_data = next.FindString("data");
    ASSERT_TRUE(session_id && next_data)
        << "Did not receive the withheld screencast frame";
    SkBitmap next_bitmap = DecodePNG(*next_data);
    if (ColorsMatchWithinLimit(SK_ColorGREEN,
                               next_bitmap.getColor(next_bitmap.width() / 2,
                                                    next_bitmap.height() / 2),
                               kMaxColorDiff)) {
      break;
    }
  }

  SendCommandSync("Page.stopScreencast");
}

#if BUILDFLAG(ENABLE_LIBAOM)
#if BUILDFLAG(ENABLE_SCREEN_CAPTURE)
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest, StartStopScreenRecording) {
  shell()->LoadURL(
      GURL("data:text/html,<body style='background:#123456;'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  const base::DictValue* start_result =
      SendCommandSync("Page.startScreenRecording");
  ASSERT_TRUE(start_result);
  const std::string* stream_handle_ptr = start_result->FindString("stream");
  ASSERT_TRUE(stream_handle_ptr);
  std::string stream_handle = *stream_handle_ptr;
  EXPECT_FALSE(stream_handle.empty());

  EXPECT_TRUE(
      content::ExecJs(shell()->web_contents(),
                      "document.body.style.backgroundColor = '#654321';"));

  const base::DictValue* stop_result =
      SendCommandSync("Page.stopScreenRecording");
  ASSERT_TRUE(stop_result);

  base::DictValue read_params;
  read_params.Set("handle", stream_handle);
  const base::DictValue* read_response =
      SendCommandSync("IO.read", std::move(read_params));
  ASSERT_TRUE(read_response);
  const std::string* data = read_response->FindString("data");
  ASSERT_TRUE(data);
}
#endif  // BUILDFLAG(ENABLE_SCREEN_CAPTURE)

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest, TracingVideoScreenshots) {
  shell()->LoadURL(
      GURL("data:text/html,<body style='background:#123456;'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  base::DictValue start_params;
  start_params.Set("categories",
                   "-*,disabled-by-default-devtools.video_screenshot");
  const base::DictValue* start_result =
      SendCommandSync("Tracing.start", std::move(start_params));
  ASSERT_TRUE(start_result);

  // Repaint until at least one pre-resize frame is accepted for encoding.
  RepaintUntilVideoFrameSize(
      [](const gfx::Size& size) { return !size.IsEmpty(); });
  const gfx::Size initial_size =
      GetTracingHandler()->last_video_frame_size_for_testing();

  // Resize viewport mid-trace and repaint until a frame at the new dimensions
  // is accepted for encoding, triggering encoder flush + recreate (keyframe).
  SetDeviceMetricsOverride(320, 240, 1.0f, false, std::nullopt);
  RepaintUntilVideoFrameSize([&](const gfx::Size& size) {
    return !size.IsEmpty() && size != initial_size;
  });

  // Stop tracing; verify that a second Tracing.end while the encoder flush is
  // pending is rejected with "Tracing is already being stopped".
  ASSERT_TRUE(SendCommandSync("Tracing.end"));
  SendCommandSync("Tracing.end");
  ASSERT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"),
            "Tracing is already being stopped");
  WaitForNotification("Tracing.tracingComplete", /*allow_existing=*/true);

  std::vector<base::DictValue> screenshot_events;
  CollectScreenshotEvents(&screenshot_events);

  VerifyVideoScreenshotEvents(screenshot_events, /*min_key_frames=*/2);
}

#if !BUILDFLAG(IS_ANDROID)
// Sandboxed utility services on Android run under isolated UIDs, so
// base::Process::Terminate() from the browser process fails with EPERM.
IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       TracingVideoScreenshotsServiceCrash) {
  class EncodingServiceLaunchObserver : public ServiceProcessHost::Observer {
   public:
    EncodingServiceLaunchObserver() { ServiceProcessHost::AddObserver(this); }
    ~EncodingServiceLaunchObserver() override {
      ServiceProcessHost::RemoveObserver(this);
    }

    void OnServiceProcessLaunched(const ServiceProcessInfo& info) override {
      if (info.IsService<devtools_media_encoding_service::mojom::
                             DevToolsMediaEncodingService>() &&
          !process_.IsReady()) {
        process_.SetValue(info.GetProcess().Duplicate());
      }
    }

    base::Process WaitForProcess() { return process_.Take(); }

   private:
    base::test::TestFuture<base::Process> process_;
  };

  shell()->LoadURL(
      GURL("data:text/html,<body style='background:#123456;'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  EncodingServiceLaunchObserver launch_observer;
  base::DictValue start_params;
  start_params.Set("categories",
                   "-*,disabled-by-default-devtools.video_screenshot");
  ASSERT_TRUE(SendCommandSync("Tracing.start", std::move(start_params)));
  base::Process service_process = launch_observer.WaitForProcess();
  ASSERT_TRUE(service_process.IsValid());
  RepaintUntilVideoFrameSize(
      [](const gfx::Size& size) { return !size.IsEmpty(); });

  ASSERT_TRUE(service_process.Terminate(/*exit_code=*/1, /*wait=*/false));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !GetTracingHandler()->is_video_encoding_active_for_testing();
  }));

  ASSERT_TRUE(SendCommandSync("Tracing.end"));
  WaitForNotification("Tracing.tracingComplete", /*allow_existing=*/true);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(CaptureScreenshotTest,
                       TracingVideoScreenshotsConcurrentWithBitmap) {
  shell()->LoadURL(
      GURL("data:text/html,<body style='background:#123456;'></body>"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Attach();

  base::DictValue start_params;
  start_params.Set("categories",
                   "-*,disabled-by-default-devtools.screenshot,"
                   "disabled-by-default-devtools.video_screenshot");
  const base::DictValue* start_result =
      SendCommandSync("Tracing.start", std::move(start_params));
  ASSERT_TRUE(start_result);

  TriggerRepaintsForTracing();

  SendCommandSync("Tracing.end");
  WaitForNotification("Tracing.tracingComplete", /*allow_existing=*/true);

  std::vector<base::DictValue> video_events;
  std::vector<base::DictValue> bitmap_events;
  CollectScreenshotEvents(&video_events, &bitmap_events);

  VerifyVideoScreenshotEvents(video_events);
  ASSERT_GE(bitmap_events.size(), 2u);
  for (size_t i = 0; i < bitmap_events.size(); ++i) {
    const base::DictValue* args = bitmap_events[i].FindDict("args");
    ASSERT_TRUE(args) << "Bitmap event " << i << " missing args";
    const std::string* snapshot = args->FindString("snapshot");
    ASSERT_TRUE(snapshot);
    EXPECT_FALSE(snapshot->empty());
  }
}
#endif  // BUILDFLAG(ENABLE_LIBAOM)

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       NoCrashDeviceMetricsOverrideAutoResize) {
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), GURL("data:text/html,<body></body>"), 1);

  // Enable auto resize.
  gfx::Size min_size(10, 10);
  gfx::Size max_size(100, 100);

  RenderWidgetHostImpl* rwh = static_cast<RenderWidgetHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost());
  rwh->GetView()->EnableAutoResize(min_size, max_size);

  Attach();

  // Send command.
  auto params = base::DictValue();
  params.Set("width", 50);
  params.Set("height", 50);
  params.Set("deviceScaleFactor", 1);
  params.Set("mobile", false);
  ASSERT_FALSE(
      SendCommandSync("Emulation.setDeviceMetricsOverride", std::move(params)));

  // Should not crash and should return an error.
  EXPECT_EQ(*error()->FindInt("code"),
            static_cast<int>(crdtp::DispatchCode::SERVER_ERROR));
  EXPECT_EQ(*error()->FindString("message"),
            "Target does not support metrics override");
}

#if BUILDFLAG(IS_ANDROID)
// Disabled, see http://crbug.com/469947.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DISABLED_SynthesizePinchGesture) {
  GURL test_url = GetTestUrl("devtools", "synthetic_gesture_tests.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  int old_width = EvalJs(shell(), "window.innerWidth").ExtractInt();

  int old_height = EvalJs(shell(), "window.innerHeight").ExtractInt();

  base::DictValue params;
  params.Set("x", old_width / 2);
  params.Set("y", old_height / 2);
  params.Set("scaleFactor", 2.0);
  SendCommandSync("Input.synthesizePinchGesture", std::move(params));

  int new_width = EvalJs(shell(), "window.innerWidth").ExtractInt();
  ASSERT_DOUBLE_EQ(2.0, static_cast<double>(old_width) / new_width);

  int new_height = EvalJs(shell(), "window.innerHeight").ExtractInt();
  ASSERT_DOUBLE_EQ(2.0, static_cast<double>(old_height) / new_height);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DISABLED_SynthesizeScrollGesture) {
  GURL test_url = GetTestUrl("devtools", "synthetic_gesture_tests.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  ASSERT_EQ(0, EvalJs(shell(), "document.body.scrollTop"));

  base::DictValue params;
  params.Set("x", 0);
  params.Set("y", 0);
  params.Set("xDistance", 0);
  params.Set("yDistance", -100);
  SendCommandSync("Input.synthesizeScrollGesture", std::move(params));

  ASSERT_EQ(100, EvalJs(shell(), "document.body.scrollTop"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DISABLED_SynthesizeTapGesture) {
  GURL test_url = GetTestUrl("devtools", "synthetic_gesture_tests.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  ASSERT_EQ(0, EvalJs(shell(), "document.body.scrollTop"));

  base::DictValue params;
  params.Set("x", 16);
  params.Set("y", 16);
  params.Set("gestureSourceType", "touch");
  SendCommandSync("Input.synthesizeTapGesture", std::move(params));

  // The link that we just tapped should take us to the bottom of the page. The
  // new value of |document.body.scrollTop| will depend on the screen dimensions
  // of the device that we're testing on, but in any case it should be greater
  // than 0.
  ASSERT_GT(EvalJs(shell(), "document.body.scrollTop").ExtractInt(), 0);
}
#endif  // BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/40825729): Flaky on multiple bots.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DISABLED_PageCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  base::DictValue command_params;
  command_params.Set("discover", true);
  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));

  base::DictValue params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));
  std::string target_id = *params.FindStringByDottedPath("targetInfo.targetId");

  ClearNotifications();
  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    SendCommandAsync("Page.crash");
    params = WaitForNotification("Target.targetCrashed", true);
  }
  EXPECT_EQ(*params.FindString("targetId"), target_id);

  ClearNotifications();
  shell()->LoadURL(test_url);
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_PageCrashInFrame DISABLED_PageCrashInFrame
#else
#define MAYBE_PageCrashInFrame PageCrashInFrame
#endif
IN_PROC_BROWSER_TEST_F(SitePerProcessDevToolsProtocolTest,
                       MAYBE_PageCrashInFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  base::DictValue command_params;
  command_params.Set("discover", true);
  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));

  base::DictValue params;
  std::string frame_target_id;
  for (int targetCount = 1; true; targetCount++) {
    params = WaitForNotification("Target.targetCreated", true);
    if (*params.FindStringByDottedPath("targetInfo.type") == "iframe") {
      frame_target_id = *params.FindStringByDottedPath("targetInfo.targetId");
      break;
    }
    ASSERT_LT(targetCount, 2);
  }

  command_params = base::DictValue();
  command_params.Set("targetId", frame_target_id);
  command_params.Set("flatten", true);
  const base::DictValue* result =
      SendCommandSync("Target.attachToTarget", std::move(command_params));
  ASSERT_TRUE(result);
  const std::string* session_id = result->FindString("sessionId");
  ASSERT_TRUE(session_id);

  ClearNotifications();
  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    SendSessionCommand("Page.crash", base::DictValue(), *session_id, false);
    params = WaitForNotification("Target.targetCrashed", true);
  }
  EXPECT_EQ(frame_target_id, *params.FindString("targetId"));
}

class SitePerProcessWaitForDebuggerCancelledNavigationTest
    : public SitePerProcessDevToolsProtocolTest {
 protected:
  // Auto-attaches with `waitForDebuggerOnStart` and starts a cross-site iframe
  // navigation that is paused for the debugger. A throttle that runs after the
  // DevTools throttle cancels the navigation synchronously once it is resumed,
  // which destroys the iframe target and its sessions. Returns the session id
  // of the iframe target.
  std::string StartPausedIframeNavigationThatIsCancelledOnResume(
      bool flatten = true) {
    EXPECT_TRUE(embedded_test_server()->Start());
    EXPECT_TRUE(NavigateToURL(
        shell(), embedded_test_server()->GetURL("a.test", "/title1.html")));
    Attach();

    base::DictValue auto_attach_params;
    auto_attach_params.Set("autoAttach", true);
    auto_attach_params.Set("waitForDebuggerOnStart", true);
    auto_attach_params.Set("flatten", flatten);
    SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

    throttle_inserter_ = std::make_unique<TestNavigationThrottleInserter>(
        shell()->web_contents(),
        base::BindRepeating([](NavigationThrottleRegistry& registry) {
          if (registry.GetNavigationHandle().IsInMainFrame()) {
            return;
          }
          auto throttle = std::make_unique<TestNavigationThrottle>(registry);
          throttle->SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                                TestNavigationThrottle::SYNCHRONOUS,
                                NavigationThrottle::CANCEL_AND_IGNORE);
          registry.AddThrottle(std::move(throttle));
        }));

    const GURL frame_url =
        embedded_test_server()->GetURL("b.test", "/title1.html");
    EXPECT_TRUE(ExecJs(shell(), JsReplace(R"(
      const iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
    )",
                                          frame_url)));

    base::DictValue attached =
        WaitForNotification("Target.attachedToTarget", true);
    EXPECT_THAT(attached.FindStrByDottedPath("targetInfo.type"),
                testing::Optional(std::string_view("iframe")));
    EXPECT_THAT(attached.FindBool("waitingForDebugger"),
                testing::Optional(true));
    EXPECT_TRUE(child()->navigation_request());
    return std::string(attached.FindStr("sessionId").value_or(""));
  }

  FrameTreeNode* child() {
    return static_cast<WebContentsImpl*>(shell()->web_contents())
        ->GetPrimaryFrameTree()
        .root()
        ->child_at(0);
  }

  void WaitForDetachedFromTarget(const std::string& session_id) {
    WaitForMatchingNotification(
        "Target.detachedFromTarget",
        base::BindRepeating(
            [](const std::string& session_id, const base::DictValue& params) {
              return params.FindStr("sessionId") == session_id;
            },
            session_id));
  }

 private:
  std::unique_ptr<TestNavigationThrottleInserter> throttle_inserter_;
};

// Regression test for https://crbug.com/590197238.
IN_PROC_BROWSER_TEST_F(SitePerProcessWaitForDebuggerCancelledNavigationTest,
                       DetachFromTarget) {
  const std::string session_id =
      StartPausedIframeNavigationThatIsCancelledOnResume();

  base::DictValue detach_params;
  detach_params.Set("sessionId", session_id);
  EXPECT_TRUE(
      SendCommandSync("Target.detachFromTarget", std::move(detach_params)));
  EXPECT_FALSE(child()->navigation_request());
  EXPECT_FALSE(child()->current_frame_host()->IsCrossProcessSubframe());
}

IN_PROC_BROWSER_TEST_F(SitePerProcessWaitForDebuggerCancelledNavigationTest,
                       RunIfWaitingForDebugger) {
  const std::string session_id =
      StartPausedIframeNavigationThatIsCancelledOnResume();

  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     session_id, /*wait=*/false);
  WaitForDetachedFromTarget(session_id);
  EXPECT_FALSE(child()->navigation_request());
  EXPECT_FALSE(child()->current_frame_host()->IsCrossProcessSubframe());
}

IN_PROC_BROWSER_TEST_F(SitePerProcessWaitForDebuggerCancelledNavigationTest,
                       RunIfWaitingForDebuggerNotFlattened) {
  const std::string session_id =
      StartPausedIframeNavigationThatIsCancelledOnResume(/*flatten=*/false);

  base::DictValue params;
  params.Set("sessionId", session_id);
  params.Set("message",
             R"({"id": 1, "method": "Runtime.runIfWaitingForDebugger"})");
  EXPECT_TRUE(SendCommandSync("Target.sendMessageToTarget", std::move(params)));
  WaitForDetachedFromTarget(session_id);
  EXPECT_FALSE(child()->navigation_request());
  EXPECT_FALSE(child()->current_frame_host()->IsCrossProcessSubframe());
}

class FlattenedDevToolsProtocolTest
    : public SitePerProcessDevToolsProtocolTest {
 public:
  void DispatchProtocolNotification(DevToolsAgentHostImpl* host,
                                    const std::string& session_id,
                                    const std::string& message_json,
                                    bool expect_crash,
                                    bool use_cbor = false) {
    DevToolsSession* session = host->GetSessionByIdForTesting(session_id);

    std::unique_ptr<RenderProcessHostWatcher> watcher;
    if (expect_crash) {
      watcher = std::make_unique<RenderProcessHostWatcher>(
          session->GetAgentHost()->GetProcessHost(),
          RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    }

    blink::mojom::DevToolsMessagePtr message =
        blink::mojom::DevToolsMessage::New();
    if (use_cbor) {
      std::vector<uint8_t> cbor;
      crdtp::Status status =
          crdtp::json::ConvertJSONToCBOR(crdtp::SpanFrom(message_json), &cbor);
      CHECK(status.ok()) << status.ToASCIIString();
      message->data = mojo_base::BigBuffer(cbor);
    } else {
      message->data = mojo_base::BigBuffer(base::as_byte_span(message_json));
    }

    session->DispatchProtocolNotification(std::move(message), nullptr);

    if (expect_crash) {
      watcher->Wait();
      EXPECT_FALSE(watcher->did_exit_normally());
    }
  }
};

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       SessionIdValidationSucceeds) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session of the client.
  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Enable auto-attach to attach OOPIF subframe.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  // Get session id of subframe.
  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  // Simulate a message from the renderer that HAS the correct sessionId.
  std::string message_json =
      "{\"method\":\"Page.loadEventFired\",\"params\":{},\"sessionId\":\"" +
      session_id + "\"}";

  ClearNotifications();
  DispatchProtocolNotification(host_impl, session_id, message_json, false);

  WaitForNotification("Page.loadEventFired", true);
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       SessionIdValidationFails) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session, auto-attach OOPIF.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Simulate a message from the renderer that MISSES the sessionId.
  std::string message_json =
      "{\"method\":\"Page.loadEventFired\",\"params\":{}}";

  DispatchProtocolNotification(host_impl, session_id, message_json, true);
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       SessionIdValidationFailsWrongId) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session, auto-attach OOPIF.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Simulate a message from the renderer that has a WRONG sessionId.
  std::string message_json =
      "{\"method\":\"Page.loadEventFired\",\"params\":{},\"sessionId\":"
      "\"wrong_id\"}";

  DispatchProtocolNotification(host_impl, session_id, message_json, true);
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       RootSessionValidationFails) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Root session message with a sessionId should fail.
  std::string message_json =
      "{\"method\":\"Page.loadEventFired\",\"params\":{},\"sessionId\":"
      "\"12345\"}";

  DispatchProtocolNotification(host_impl, "", message_json, true);
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       SessionIdValidationFailsCBOR) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session, auto-attach OOPIF.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Simulate a message from the renderer that has a WRONG sessionId in CBOR.
  std::string message_json =
      "{\"method\":\"Page.loadEventFired\",\"params\":{},\"sessionId\":"
      "\"wrong_id\"}";

  DispatchProtocolNotification(host_impl, session_id, message_json, true,
                               /*use_cbor=*/true);
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       BrowserOnlyDomainValidationFails) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session, auto-attach OOPIF.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Simulate a message from the renderer that has the correct sessionId but
  // belongs to a domain that only the browser implements.
  std::string message_json =
      "{\"method\":\"Target.attachedToTarget\",\"params\":{},\"sessionId\":\"" +
      session_id + "\"}";

  ClearNotifications();
  DispatchProtocolNotification(host_impl, session_id, message_json, true);
  EXPECT_FALSE(HasExistingNotification("Target.attachedToTarget"));
}

IN_PROC_BROWSER_TEST_F(FlattenedDevToolsProtocolTest,
                       FetchDomainValidationFails) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url =
      embedded_test_server()->GetURL("/devtools/page-with-oopif.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Root session, auto-attach OOPIF.
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  DevToolsAgentHostImpl* host_impl =
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get());

  // Simulate a forged Fetch.requestPaused notification from the renderer.
  std::string message_json =
      "{\"method\":\"Fetch.requestPaused\",\"params\":{},\"sessionId\":\"" +
      session_id + "\"}";

  ClearNotifications();
  DispatchProtocolNotification(host_impl, session_id, message_json, true);
  EXPECT_FALSE(HasExistingNotification("Fetch.requestPaused"));
}

// TODO(crbug.com/440535492): Flaky on Win dbg. Re-enable this test.
#if BUILDFLAG(IS_WIN) && !defined(NDEBUG)
#define MAYBE_PageCrashClearsPendingCommands \
  DISABLED_PageCrashClearsPendingCommands
#else
#define MAYBE_PageCrashClearsPendingCommands PageCrashClearsPendingCommands
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       MAYBE_PageCrashClearsPendingCommands) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  base::DictValue command_params;
  command_params.Set("discover", true);

  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));

  base::DictValue params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));

  SendCommandSync("Debugger.enable");

  command_params = base::DictValue();
  command_params.Set("expression", "console.log('first page'); debugger");
  SendCommandAsync("Runtime.evaluate", std::move(command_params));
  WaitForNotification("Debugger.paused");

  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    params = WaitForNotification("Target.targetCrashed", true);
  }
  ClearNotifications();
  SendCommandAsync("Page.reload");
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
  command_params = base::DictValue();
  command_params.Set("expression", "console.log('second page')");
  SendCommandSync("Runtime.evaluate", std::move(command_params));
  EXPECT_THAT(console_messages_, ElementsAre("first page", "second page"));
}

// TODO(crbug.com/40811521): Disabled due to flakiness. Flaky on mac and linux
// la-cros
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       DISABLED_NavigationPreservesMessages) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();
  SendCommandAsync("Page.enable");

  base::DictValue params;
  test_url = GetTestUrl("devtools", "navigation.html");
  params.Set("url", test_url.spec());
  TestNavigationObserver navigation_observer(shell()->web_contents());
  SendCommandSync("Page.navigate", std::move(params));
  navigation_observer.Wait();

  EXPECT_GE(received_responses_count(), 2);
  EXPECT_TRUE(HasExistingNotification("Page.frameStartedLoading"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       NavigationToFileUrlRequiresFileAccess) {
  Attach();

  base::DictValue params;
  GURL test_url = GetTestUrl("devtools", "navigation.html");
  params.Set("url", test_url.spec());
  ASSERT_TRUE(SendCommandSync("Page.navigate", params.Clone()));

  Detach();
  SetMayReadLocalFiles(false);

  Attach();

  ASSERT_FALSE(SendCommandSync("Page.navigate", params.Clone()));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       NavigationToViewSourceFileUrlRequiresFileAccess) {
  Attach();

  base::DictValue params;
  GURL test_url = GetTestUrl("devtools", "navigation.html");
  params.Set("url", "view-source:" + test_url.spec());
  ASSERT_TRUE(SendCommandSync("Page.navigate", params.Clone()));

  Detach();
  SetMayReadLocalFiles(false);

  Attach();

  ASSERT_FALSE(SendCommandSync("Page.navigate", params.Clone()));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       PageNavigateRejectsSubframeTransitionForMainFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  Attach();

  const GURL target_url = embedded_test_server()->GetURL("/title2.html");
  for (const char* transition_type : {"auto_subframe", "manual_subframe"}) {
    SCOPED_TRACE(transition_type);
    base::DictValue params;
    params.Set("url", target_url.spec());
    params.Set("transitionType", transition_type);
    EXPECT_FALSE(SendCommandSync("Page.navigate", std::move(params)));
    ASSERT_TRUE(error());
    EXPECT_THAT(error()->FindInt("code"),
                testing::Optional(
                    static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS)));
  }

  // A main frame transition type still navigates the main frame.
  base::DictValue params;
  params.Set("url", target_url.spec());
  params.Set("transitionType", "link");
  TestNavigationObserver navigation_observer(shell()->web_contents());
  EXPECT_TRUE(SendCommandSync("Page.navigate", std::move(params)));
  navigation_observer.Wait();
  EXPECT_EQ(target_url, shell()->web_contents()->GetLastCommittedURL());

  // Subframe transition types still succeed when navigating a child frame.
  ASSERT_TRUE(ExecJs(shell()->web_contents(),
                     "const iframe = document.createElement('iframe');"
                     "document.body.appendChild(iframe);"));
  FrameTreeNode* child = static_cast<RenderFrameHostImpl*>(
                             shell()->web_contents()->GetPrimaryMainFrame())
                             ->child_at(0);
  ASSERT_TRUE(child);
  const std::string child_frame_id =
      child->current_frame_host()->devtools_frame_token().ToString();

  for (const char* transition_type : {"auto_subframe", "manual_subframe"}) {
    SCOPED_TRACE(transition_type);
    const GURL subframe_url = embedded_test_server()->GetURL(
        std::string("/title1.html?") + transition_type);
    base::DictValue subframe_params;
    subframe_params.Set("url", subframe_url.spec());
    subframe_params.Set("frameId", child_frame_id);
    subframe_params.Set("transitionType", transition_type);
    TestNavigationObserver subframe_observer(shell()->web_contents());
    const base::DictValue* result =
        SendCommandSync("Page.navigate", std::move(subframe_params));
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->FindStr("errorText"));
    subframe_observer.Wait();
    EXPECT_EQ(subframe_url, child->current_frame_host()->GetLastCommittedURL());
  }
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       NavigationToExternalFileUrlRequiresFileAccess) {
  Attach();

  base::DictValue params;
  params.Set("url", "externalfile://path/to/file");

  Detach();
  SetMayReadLocalFiles(false);

  Attach();

  ASSERT_FALSE(SendCommandSync("Page.navigate", params.Clone()));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
}
#endif

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       GetNavigationHistoryRedactsFileUrlsWithoutFileAccess) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL file_url = GetTestUrl("devtools", "navigation.html");
  const GURL http_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), file_url, 1);
  NavigateToURLBlockUntilNavigationsComplete(shell(), http_url, 1);

  // With file access, the file:// entry is exposed.
  Attach();
  const base::ListValue* entries =
      SendCommandSync("Page.getNavigationHistory")->FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(2u, entries->size());
  EXPECT_EQ(file_url.spec(), *(*entries)[0].GetDict().FindString("url"));

  Detach();
  SetMayReadLocalFiles(false);
  Attach();

  // Without file access, the file:// entry is redacted, but it is still listed
  // so that the remaining entries and `currentIndex` stay meaningful.
  entries = SendCommandSync("Page.getNavigationHistory")->FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(2u, entries->size());
  const base::DictValue& file_entry = (*entries)[0].GetDict();
  EXPECT_EQ("", *file_entry.FindString("url"));
  EXPECT_EQ("", *file_entry.FindString("userTypedURL"));
  EXPECT_EQ("", *file_entry.FindString("title"));
  EXPECT_EQ(http_url.spec(), *(*entries)[1].GetDict().FindString("url"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       FrameStartedNavigatingRedactsInaccessibleUrls) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL file_url = GetTestUrl("devtools", "navigation.html");
  const GURL http_url = embedded_test_server()->GetURL("/title1.html");
  const GURL allowed_url = embedded_test_server()->GetURL("/title2.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), http_url, 1);

  set_agent_host_can_close();
  SetMayReadLocalFiles(false);
  SetNotAttachableHosts({"disallowed.test"});
  Attach();
  SendCommandSync("Page.enable");

  // Accessible URLs are disclosed in Page.frameStartedNavigating.
  NavigateToURLBlockUntilNavigationsComplete(shell(), allowed_url, 1);
  base::DictValue notification =
      WaitForNotification("Page.frameStartedNavigating", true);
  EXPECT_EQ(allowed_url.spec(), *notification.FindString("url"));

  // Navigating to a file:// URL without local file access still emits
  // Page.frameStartedNavigating, but redacts the URL.
  ClearNotifications();
  NavigateToURLBlockUntilNavigationsComplete(shell(), file_url, 1);
  notification = WaitForNotification("Page.frameStartedNavigating", true);
  EXPECT_EQ("", *notification.FindString("url"));
  EXPECT_FALSE(notification.FindString("loaderId")->empty());

  // Calling Page.enable while a navigation to an inaccessible URL is already
  // pending also redacts the URL in the catch-up FrameStartedNavigating event.
  Detach();
  NavigateToURLBlockUntilNavigationsComplete(shell(), http_url, 1);
  TestNavigationManager pending_file_nav(shell()->web_contents(), file_url);
  shell()->LoadURL(file_url);
  ASSERT_TRUE(pending_file_nav.WaitForRequestStart());

  Attach();
  SendCommandAsync("Page.enable");
  notification = WaitForNotification("Page.frameStartedNavigating", true);
  EXPECT_EQ("", *notification.FindString("url"));
  ASSERT_TRUE(pending_file_nav.WaitForNavigationFinished());

  // Navigating to a host that fails MayAttachToURL() fires DidStartNavigating()
  // before the session is force-detached; the URL must be redacted there too.
  ClearNotifications();
  shell()->LoadURL(disallowed_url);
  notification = WaitForNotification("Page.frameStartedNavigating", true);
  EXPECT_EQ("", *notification.FindString("url"));
}

// Records the request headers received by the embedded test server, keyed by
// relative URL, to verify which DevTools network overrides reach the network.
class DevToolsNetworkOverridesPolicyTest : public DevToolsProtocolTest {
 protected:
  void SetUpOnMainThread() override {
    DevToolsProtocolTest::SetUpOnMainThread();
    net::test_server::InstallDefaultWebSocketHandlers(embedded_test_server());
    embedded_test_server()->RegisterRequestMonitor(
        base::BindRepeating(&DevToolsNetworkOverridesPolicyTest::OnRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  // Returns the headers of the last request received for `relative_url`, or
  // std::nullopt if no such request was received.
  std::optional<net::test_server::HttpRequest::HeaderMap> GetRequestHeaders(
      const std::string& relative_url) {
    base::AutoLock lock(lock_);
    auto it = request_headers_.find(relative_url);
    if (it == request_headers_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  // Attaches a session that may not attach to disallowed.test and makes it
  // inject `X-Test: 1` and a `Referer` of `referrer` into requests.
  void AttachRestrictedSessionWithExtraHeaders(const GURL& referrer) {
    base::DictValue headers;
    headers.Set("X-Test", "1");
    headers.Set("Referer", referrer.spec());
    AttachRestrictedSessionWithExtraHeaders(std::move(headers));
  }

  // Attaches a session that may not attach to disallowed.test.
  void AttachRestrictedSession() {
    set_agent_host_can_close();
    SetNotAttachableHosts({"disallowed.test"});
    Attach();
  }

  // Attaches a session that may not attach to disallowed.test and makes it
  // inject `headers` into requests.
  void AttachRestrictedSessionWithExtraHeaders(base::DictValue headers) {
    AttachRestrictedSession();
    SendCommandSync("Network.enable");
    ASSERT_FALSE(error());
    base::DictValue params;
    params.Set("headers", std::move(headers));
    SendCommandSync("Network.setExtraHTTPHeaders", std::move(params));
    ASSERT_FALSE(error());
  }

 private:
  void OnRequest(const net::test_server::HttpRequest& request) {
    base::AutoLock lock(lock_);
    request_headers_[request.relative_url] = request.headers;
  }

  base::Lock lock_;
  std::map<std::string, net::test_server::HttpRequest::HeaderMap>
      request_headers_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersAppliedToNavigationToAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL allowed_url =
      embedded_test_server()->GetURL("a.test", "/echoall?navigation");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_TRUE(NavigateToURL(shell(), allowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?navigation");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("1", headers->at("X-Test"));
  ASSERT_TRUE(headers->contains("Referer"));
  EXPECT_EQ(injected_referrer.spec(), headers->at("Referer"));
}

namespace {

// A protocol client that attaches to an agent host of any type.
class AgentHostProtocolClient : public TestDevToolsProtocolClient {
 public:
  void AttachToAgentHost(scoped_refptr<DevToolsAgentHost> agent_host) {
    agent_host_ = std::move(agent_host);
    ASSERT_TRUE(agent_host_->AttachClient(this));
  }

  // Makes the session inject the header `name` into requests.
  void SetExtraHeader(const std::string& name) {
    SendCommandSync("Network.enable");
    ASSERT_FALSE(error());
    base::DictValue headers;
    headers.Set(name, "1");
    base::DictValue params;
    params.Set("headers", std::move(headers));
    SendCommandSync("Network.setExtraHTTPHeaders", std::move(params));
    ASSERT_FALSE(error());
  }
};

// Returns the first agent host of type `type`, or nullptr.
scoped_refptr<DevToolsAgentHost> FindAgentHostOfType(const std::string& type) {
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == type) {
      return host;
    }
  }
  return nullptr;
}

// Returns the names of the X-Frame, X-Dedicated and X-Shared headers that
// ApplyExtraHeadersForWebSocket() adds for the given arguments.
std::string GetAppliedWebSocketHeaders(
    const GlobalRenderFrameHostId& frame_id,
    const std::optional<base::UnguessableToken>& devtools_worker_token) {
  net::HttpRequestHeaders headers;
  devtools_instrumentation::ApplyExtraHeadersForWebSocket(
      frame_id, devtools_worker_token,
      GURL("ws://a.test/echo-with-no-extension"), &headers);
  std::vector<std::string> names;
  for (const char* name : {"X-Frame", "X-Dedicated", "X-Shared"}) {
    if (headers.HasHeader(name)) {
      names.push_back(name);
    }
  }
  return base::JoinString(names, ",");
}

}  // namespace

// The arguments of a WebSocket must select only the agent hosts of the frame
// or worker that makes the connection, also when the token is equal to the ID
// of a different agent host. This is a C++ test because a protocol client
// cannot set the worker token of a WebSocket.
IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersForWebSocketSelectTargetByWorkerType) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.test", "/title1.html")));
  constexpr char kStartWorkerJs[] = R"(
    new Promise(resolve => {
      window.dedicatedWorker = new Worker('/workers/worker_common.js');
      window.dedicatedWorker.onmessage = e => resolve(e.data);
      window.dedicatedWorker.postMessage('ping');
    })
  )";
  constexpr char kStartSharedWorkerJs[] = R"(
    new Promise(resolve => {
      window.sharedWorker = new SharedWorker('/workers/worker_common.js');
      window.sharedWorker.port.onmessage = e => resolve(e.data);
      window.sharedWorker.port.postMessage('ping');
    })
  )";
  ASSERT_EQ("pong", EvalJs(shell()->web_contents(), kStartWorkerJs));
  ASSERT_EQ("pong", EvalJs(shell()->web_contents(), kStartSharedWorkerJs));

  // Attach a session to the frame and to each worker. Each session injects a
  // different header.
  base::DictValue frame_extra_headers;
  frame_extra_headers.Set("X-Frame", "1");
  AttachRestrictedSessionWithExtraHeaders(std::move(frame_extra_headers));

  // The renderer connects the agent of a dedicated worker only after the
  // frame session enables auto-attach.
  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", false);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));
  ASSERT_FALSE(error());
  WaitForNotification("Target.attachedToTarget", true);

  scoped_refptr<DevToolsAgentHost> dedicated_worker_host =
      FindAgentHostOfType(DevToolsAgentHost::kTypeDedicatedWorker);
  ASSERT_TRUE(dedicated_worker_host);
  AgentHostProtocolClient dedicated_worker_client;
  dedicated_worker_client.AttachToAgentHost(dedicated_worker_host);
  base::ScopedClosureRunner detach_dedicated_worker_client(
      base::BindLambdaForTesting([&dedicated_worker_client] {
        dedicated_worker_client.DetachProtocolClient();
      }));
  dedicated_worker_client.SetExtraHeader("X-Dedicated");

  scoped_refptr<DevToolsAgentHost> shared_worker_host =
      FindAgentHostOfType(DevToolsAgentHost::kTypeSharedWorker);
  ASSERT_TRUE(shared_worker_host);
  AgentHostProtocolClient shared_worker_client;
  shared_worker_client.AttachToAgentHost(shared_worker_host);
  base::ScopedClosureRunner detach_shared_worker_client(
      base::BindLambdaForTesting([&shared_worker_client] {
        shared_worker_client.DetachProtocolClient();
      }));
  shared_worker_client.SetExtraHeader("X-Shared");

  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  const base::UnguessableToken frame_token =
      main_frame->GetDevToolsFrameToken();
  const base::UnguessableToken dedicated_worker_token =
      static_cast<DedicatedWorkerDevToolsAgentHost*>(
          dedicated_worker_host.get())
          ->devtools_worker_token();
  const base::UnguessableToken shared_worker_token =
      static_cast<SharedWorkerDevToolsAgentHost*>(shared_worker_host.get())
          ->devtools_worker_token();
  // WebSocketConnectorImpl uses the ID of the ancestor frame for a dedicated
  // worker, and no frame routing ID for a shared worker or a service worker.
  const GlobalRenderFrameHostId frame_id = main_frame->GetGlobalId();
  const GlobalRenderFrameHostId no_frame_id(main_frame->GetProcess()->GetID(),
                                            IPC::mojom::kRoutingIdNone);
  // A frame routing ID that identifies no frame, so that the frame adds no
  // header. The arguments still have the shape of a dedicated worker.
  const GlobalRenderFrameHostId unknown_frame_id(
      main_frame->GetProcess()->GetID(),
      main_frame->GetProcess()->GetNextRoutingID());
  ASSERT_FALSE(RenderFrameHostImpl::FromID(unknown_frame_id));

  // A frame, a dedicated worker and a shared worker get their own overrides.
  // A dedicated worker also gets the overrides of its ancestor frame.
  EXPECT_EQ("X-Frame", GetAppliedWebSocketHeaders(frame_id, std::nullopt));
  EXPECT_EQ("X-Frame,X-Dedicated",
            GetAppliedWebSocketHeaders(frame_id, dedicated_worker_token));
  EXPECT_EQ("X-Shared",
            GetAppliedWebSocketHeaders(no_frame_id, shared_worker_token));

  // A dedicated worker does not get the overrides of a shared worker or of a
  // frame that has an ID equal to the token of the dedicated worker.
  EXPECT_EQ("X-Frame",
            GetAppliedWebSocketHeaders(frame_id, shared_worker_token));
  EXPECT_EQ("X-Frame", GetAppliedWebSocketHeaders(frame_id, frame_token));
  EXPECT_EQ("X-Dedicated", GetAppliedWebSocketHeaders(unknown_frame_id,
                                                      dedicated_worker_token));
  EXPECT_EQ("",
            GetAppliedWebSocketHeaders(unknown_frame_id, shared_worker_token));
  EXPECT_EQ("", GetAppliedWebSocketHeaders(unknown_frame_id, frame_token));

  // A shared worker or a service worker does not get the overrides of a
  // dedicated worker or of a frame that has an ID equal to its token.
  EXPECT_EQ("",
            GetAppliedWebSocketHeaders(no_frame_id, dedicated_worker_token));
  EXPECT_EQ("", GetAppliedWebSocketHeaders(no_frame_id, frame_token));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersNotAppliedToNavigationToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?navigation");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_TRUE(NavigateToURL(shell(), disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?navigation");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    ExtraHeadersNotAppliedToFormPostNavigationToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?form-post");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  TestNavigationObserver observer(shell()->web_contents(), 1);
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
    const form = document.createElement('form');
    form.method = 'POST';
    form.action = $1;
    const input = document.createElement('input');
    input.name = 'field';
    input.value = 'value';
    form.appendChild(input);
    document.body.appendChild(form);
    form.submit();
  )",
                                                        disallowed_url)));
  observer.Wait();
  EXPECT_EQ(disallowed_url, observer.last_navigation_url());

  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?form-post");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersNotAppliedToWebSocketToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  constexpr char kOpenWebSocket[] = R"(
    new Promise(resolve => {
      const ws = new WebSocket($1);
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
    });
  )";

  const GURL allowed_ws_url = net::test_server::GetWebSocketURL(
      *embedded_test_server(), "a.test", "/echo-request-headers?allowed");
  EXPECT_EQ("open", EvalJs(shell()->web_contents(),
                           JsReplace(kOpenWebSocket, allowed_ws_url)));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echo-request-headers?allowed");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("1", headers->at("X-Test"));

  const GURL disallowed_ws_url = net::test_server::GetWebSocketURL(
      *embedded_test_server(), "disallowed.test",
      "/echo-request-headers?disallowed");
  EXPECT_EQ("open", EvalJs(shell()->web_contents(),
                           JsReplace(kOpenWebSocket, disallowed_ws_url)));
  headers = GetRequestHeaders("/echo-request-headers?disallowed");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
}

constexpr char kFetchScript[] = R"(
  fetch($1, {mode: $2, credentials: 'include'}).then(() => 'done',
                                                     () => 'error');
)";

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       UntrustedClientExtraHeadersAppliedToSameOriginFetch) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL fetch_url =
      embedded_test_server()->GetURL("a.test", "/echoall?same-origin");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchScript, fetch_url, "no-cors")));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?same-origin");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("1", headers->at("X-Test"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    UntrustedClientExtraHeadersNotAppliedToCrossOriginNoCorsFetch) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL fetch_url =
      embedded_test_server()->GetURL("b.test", "/echoall?no-cors");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchScript, fetch_url, "no-cors")));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?no-cors");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    UntrustedClientExtraHeadersOnCrossOriginCorsFetchRequirePreflight) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL fetch_url =
      embedded_test_server()->GetURL("b.test", "/echoall?cors");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_EQ("error", EvalJs(shell()->web_contents(),
                            JsReplace(kFetchScript, fetch_url, "cors")));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?cors");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
  ASSERT_TRUE(headers->contains("Access-Control-Request-Headers"));
  EXPECT_EQ("x-test", headers->at("Access-Control-Request-Headers"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    TrustedClientExtraHeadersAppliedToCrossOriginNoCorsFetch) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL fetch_url =
      embedded_test_server()->GetURL("b.test", "/echoall?no-cors");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchScript, fetch_url, "no-cors")));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?no-cors");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("1", headers->at("X-Test"));
  ASSERT_TRUE(headers->contains("Referer"));
  EXPECT_EQ(injected_referrer.spec(), headers->at("Referer"));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    UntrustedClientExtraHeadersStrippedOnCrossOriginRedirect) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("b.test", "/echoall");
  const GURL fetch_url = embedded_test_server()->GetURL(
      "a.test", "/server-redirect-307?" + cross_origin_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchScript, fetch_url, "no-cors")));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
  if (headers->contains("Referer")) {
    EXPECT_NE(injected_referrer.spec(), headers->at("Referer"));
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       UntrustedClientForbiddenExtraHeadersDoNotFailRedirect) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("b.test", "/echoall?forbidden");
  const GURL fetch_url = embedded_test_server()->GetURL(
      "a.test", "/server-redirect-307?" + cross_origin_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  base::DictValue extra_headers;
  extra_headers.Set("Origin", "https://evil.test");
  extra_headers.Set("Sec-Fetch-Mode", "navigate");
  AttachRestrictedSessionWithExtraHeaders(std::move(extra_headers));

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchScript, fetch_url, "no-cors")));
  EXPECT_EQ(2, EvalJs(shell()->web_contents(), "1 + 1"));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?forbidden");
  ASSERT_TRUE(headers);
  if (headers->contains("Origin")) {
    EXPECT_NE("https://evil.test", headers->at("Origin"));
  }
  if (headers->contains("Sec-Fetch-Mode")) {
    EXPECT_NE("navigate", headers->at("Sec-Fetch-Mode"));
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       UntrustedClientDoesNotStripPageHeadersOnRedirect) {
  constexpr char kFetchWithHeaderScript[] = R"(
    fetch($1, {mode: 'no-cors', credentials: 'include',
               headers: {'Content-Language': 'page'}})
        .then(() => 'done', () => 'error');
  )";
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL final_url =
      embedded_test_server()->GetURL("c.test", "/echoall?page-header");
  const GURL fetch_url = embedded_test_server()->GetURL(
      "b.test", "/server-redirect-307?" + final_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  SetIsTrusted(false);
  base::DictValue extra_headers;
  extra_headers.Set("Content-Language", "devtools");
  AttachRestrictedSessionWithExtraHeaders(std::move(extra_headers));

  EXPECT_EQ("done", EvalJs(shell()->web_contents(),
                           JsReplace(kFetchWithHeaderScript, fetch_url)));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?page-header");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Content-Language"));
  EXPECT_EQ("page", headers->at("Content-Language"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersRemovedOnRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?redirected");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  base::DictValue extra_headers;
  extra_headers.Set("X-Test", "1");
  AttachRestrictedSessionWithExtraHeaders(std::move(extra_headers));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  EXPECT_TRUE(headers->contains("X-Test"));
  headers = GetRequestHeaders("/echoall?redirected");
  ASSERT_TRUE(headers);
  EXPECT_FALSE(headers->contains("X-Test"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ReferrerOverrideBlocksRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?blocked");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_FALSE(NavigateToURL(shell(), redirect_url));
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, observer.last_net_error_code());
  EXPECT_TRUE(GetRequestHeaders(redirect_path));
  EXPECT_FALSE(GetRequestHeaders("/echoall?blocked"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       ExtraHeadersKeptOnRedirectToAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL injected_referrer =
      embedded_test_server()->GetURL("a.test", "/injected-referrer");
  const GURL allowed_url =
      embedded_test_server()->GetURL("b.test", "/echoall?redirected");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "a.test", "/server-redirect-307?" + allowed_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSessionWithExtraHeaders(injected_referrer);

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, allowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall?redirected");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("1", headers->at("X-Test"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       OverriddenHeaderRevertedOnRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?reverted");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  base::DictValue extra_headers;
  extra_headers.Set("Accept", "devtools/accept");
  extra_headers.Set("Upgrade-Insecure-Requests", "devtools");
  AttachRestrictedSessionWithExtraHeaders(std::move(extra_headers));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Upgrade-Insecure-Requests"));
  EXPECT_EQ("devtools", headers->at("Upgrade-Insecure-Requests"));
  headers = GetRequestHeaders("/echoall?reverted");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Upgrade-Insecure-Requests"));
  EXPECT_EQ("1", headers->at("Upgrade-Insecure-Requests"));
  ASSERT_TRUE(headers->contains("Accept"));
  EXPECT_NE("devtools/accept", headers->at("Accept"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       OtherSessionHeaderKeptOnRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?sessions");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  TestDevToolsProtocolClient allowed_client;
  allowed_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_allowed_client(base::BindLambdaForTesting(
      [&allowed_client] { allowed_client.DetachProtocolClient(); }));
  allowed_client.SendCommandSync("Network.enable");
  base::DictValue allowed_params;
  allowed_params.SetByDottedPath("headers.X-Test", "allowed");
  allowed_client.SendCommandSync("Network.setExtraHTTPHeaders",
                                 std::move(allowed_params));
  base::DictValue extra_headers;
  extra_headers.Set("X-Test", "restricted");
  AttachRestrictedSessionWithExtraHeaders(std::move(extra_headers));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("restricted", headers->at("X-Test"));
  headers = GetRequestHeaders("/echoall?sessions");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("X-Test"));
  EXPECT_EQ("allowed", headers->at("X-Test"));

  base::DictValue request_will_be_sent =
      allowed_client.WaitForMatchingNotification(
          "Network.requestWillBeSent",
          base::BindRepeating(
              [](const GURL& url, const base::DictValue& params) {
                const std::string* request_url =
                    params.FindStringByDottedPath("request.url");
                return request_url && *request_url == url.spec();
              },
              disallowed_url));
  const std::string* reported_header =
      request_will_be_sent.FindStringByDottedPath("request.headers.X-Test");
  ASSERT_TRUE(reported_header);
  EXPECT_EQ("allowed", *reported_header);
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       UntrustedClientEmulationOverridesKeptOnAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL allowed_url = embedded_test_server()->GetURL("b.test", "/echoall");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSession();

  base::DictValue params;
  params.Set("userAgent", "TestUA");
  params.Set("acceptLanguage", "xx");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), allowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_EQ("TestUA", headers->at("User-Agent"));
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_EQ("xx", headers->at("Accept-Language"));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    UntrustedClientEmulationOverridesRemovedOnNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall");
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSession();

  base::DictValue params;
  params.Set("userAgent", "TestUA");
  params.Set("acceptLanguage", "xx");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders("/echoall");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_NE("TestUA", headers->at("User-Agent"));
  if (headers->contains("Accept-Language")) {
    EXPECT_NE("xx", headers->at("Accept-Language"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    UntrustedClientEmulationOverridesRemovedOnRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url =
      embedded_test_server()->GetURL("disallowed.test", "/echoall?redirected");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  AttachRestrictedSession();

  base::DictValue params;
  params.Set("userAgent", "TestUA");
  params.Set("acceptLanguage", "xx");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_EQ("TestUA", headers->at("User-Agent"));
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_EQ("xx", headers->at("Accept-Language"));

  headers = GetRequestHeaders("/echoall?redirected");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_NE("TestUA", headers->at("User-Agent"));
  if (headers->contains("Accept-Language")) {
    EXPECT_NE("xx", headers->at("Accept-Language"));
  }
}

IN_PROC_BROWSER_TEST_F(
    DevToolsNetworkOverridesPolicyTest,
    OtherSessionEmulationOverridesKeptOnRedirectToNotAttachableHost) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url = embedded_test_server()->GetURL(
      "disallowed.test", "/echoall?emulation-sessions");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  TestDevToolsProtocolClient allowed_client;
  allowed_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_allowed_client(base::BindLambdaForTesting(
      [&allowed_client] { allowed_client.DetachProtocolClient(); }));
  base::DictValue allowed_params;
  allowed_params.Set("userAgent", "AllowedUA");
  allowed_client.SendCommandSync("Emulation.setUserAgentOverride",
                                 std::move(allowed_params));
  AttachRestrictedSession();
  base::DictValue params;
  params.Set("userAgent", "RestrictedUA");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_EQ("RestrictedUA", headers->at("User-Agent"));
  headers = GetRequestHeaders("/echoall?emulation-sessions");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_EQ("AllowedUA", headers->at("User-Agent"));
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       EmulationOverridesRevertedToOtherSessionHeaders) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url = embedded_test_server()->GetURL(
      "disallowed.test", "/echoall?emulation-reverted");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  TestDevToolsProtocolClient allowed_client;
  allowed_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_allowed_client(base::BindLambdaForTesting(
      [&allowed_client] { allowed_client.DetachProtocolClient(); }));
  allowed_client.SendCommandSync("Network.enable");
  base::DictValue allowed_params;
  allowed_params.SetByDottedPath("headers.Accept-Language", "fr");
  allowed_client.SendCommandSync("Network.setExtraHTTPHeaders",
                                 std::move(allowed_params));
  AttachRestrictedSession();
  base::DictValue params;
  params.Set("userAgent", "RestrictedUA");
  params.Set("acceptLanguage", "xx");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_EQ("xx", headers->at("Accept-Language"));
  headers = GetRequestHeaders("/echoall?emulation-reverted");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("User-Agent"));
  EXPECT_NE("RestrictedUA", headers->at("User-Agent"));
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_EQ("fr", headers->at("Accept-Language"));

  base::DictValue request_will_be_sent =
      allowed_client.WaitForMatchingNotification(
          "Network.requestWillBeSent",
          base::BindRepeating(
              [](const GURL& url, const base::DictValue& params) {
                const std::string* request_url =
                    params.FindStringByDottedPath("request.url");
                return request_url && *request_url == url.spec();
              },
              disallowed_url));
  const std::string* user_agent =
      request_will_be_sent.FindStringByDottedPath("request.headers.User-Agent");
  ASSERT_TRUE(user_agent);
  EXPECT_NE("RestrictedUA", *user_agent);
  const std::string* accept_language =
      request_will_be_sent.FindStringByDottedPath(
          "request.headers.Accept-Language");
  ASSERT_TRUE(accept_language);
  EXPECT_EQ("fr", *accept_language);
}

IN_PROC_BROWSER_TEST_F(DevToolsNetworkOverridesPolicyTest,
                       EmulationOverrideRemovedWithoutOriginalHeader) {
  const GURL start_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL disallowed_url = embedded_test_server()->GetURL(
      "disallowed.test", "/echoall?emulation-removed");
  const std::string redirect_path =
      "/server-redirect-307?" + disallowed_url.spec();
  const GURL redirect_url =
      embedded_test_server()->GetURL("a.test", redirect_path);
  ASSERT_TRUE(NavigateToURL(shell(), start_url));
  TestDevToolsProtocolClient allowed_client;
  allowed_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_allowed_client(base::BindLambdaForTesting(
      [&allowed_client] { allowed_client.DetachProtocolClient(); }));
  allowed_client.SendCommandSync("Network.enable");
  AttachRestrictedSession();
  base::DictValue params;
  params.Set("userAgent", "RestrictedUA");
  params.Set("acceptLanguage", "xx");
  SendCommandSync("Emulation.setUserAgentOverride", std::move(params));

  EXPECT_TRUE(NavigateToURL(shell(), redirect_url, disallowed_url));
  std::optional<net::test_server::HttpRequest::HeaderMap> headers =
      GetRequestHeaders(redirect_path);
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_EQ("xx", headers->at("Accept-Language"));
  headers = GetRequestHeaders("/echoall?emulation-removed");
  ASSERT_TRUE(headers);
  ASSERT_TRUE(headers->contains("Accept-Language"));
  EXPECT_NE("xx", headers->at("Accept-Language"));

  // The navigation had no Accept-Language before the override, so it is
  // removed and the network stack adds its default.
  base::DictValue request_will_be_sent =
      allowed_client.WaitForMatchingNotification(
          "Network.requestWillBeSent",
          base::BindRepeating(
              [](const GURL& url, const base::DictValue& params) {
                const std::string* request_url =
                    params.FindStringByDottedPath("request.url");
                return request_url && *request_url == url.spec();
              },
              disallowed_url));
  EXPECT_FALSE(request_will_be_sent.FindStringByDottedPath(
      "request.headers.Accept-Language"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       NavigateToHistoryEntryWithFileUrlRequiresFileAccess) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL file_url = GetTestUrl("devtools", "navigation.html");
  const GURL first_http_url = embedded_test_server()->GetURL("/title1.html");
  const GURL second_http_url = embedded_test_server()->GetURL("/title2.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), file_url, 1);
  NavigateToURLBlockUntilNavigationsComplete(shell(), first_http_url, 1);
  NavigateToURLBlockUntilNavigationsComplete(shell(), second_http_url, 1);

  Attach();
  const base::ListValue* entries =
      SendCommandSync("Page.getNavigationHistory")->FindList("entries");
  ASSERT_TRUE(entries);
  ASSERT_EQ(3u, entries->size());
  const std::optional<int> file_entry_id =
      (*entries)[0].GetDict().FindInt("id");
  ASSERT_TRUE(file_entry_id.has_value());
  const std::optional<int> http_entry_id =
      (*entries)[1].GetDict().FindInt("id");
  ASSERT_TRUE(http_entry_id.has_value());

  Detach();
  SetMayReadLocalFiles(false);
  Attach();

  // Traversing to the file:// entry is rejected, just like navigating to it
  // with Page.navigate would be.
  base::DictValue params;
  params.Set("entryId", *file_entry_id);
  ASSERT_FALSE(
      SendCommandSync("Page.navigateToHistoryEntry", std::move(params)));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
  EXPECT_EQ(*error()->FindString("message"),
            "Navigating to local URL is not allowed");
  EXPECT_EQ(second_http_url, shell()->web_contents()->GetLastCommittedURL());

  // Traversing to an entry the client is allowed to access still works.
  base::DictValue allowed_params;
  allowed_params.Set("entryId", *http_entry_id);
  TestNavigationObserver navigation_observer(shell()->web_contents());
  ASSERT_TRUE(SendCommandSync("Page.navigateToHistoryEntry",
                              std::move(allowed_params)));
  navigation_observer.Wait();
  EXPECT_EQ(first_http_url, shell()->web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       DOMGetFileInfoRequiresFileAccess) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  base::DictValue params;
  params.Set("objectId", "dummy-object-id");

  // Should succeed in browser-side check and fall through to renderer,
  // which will return an error about invalid objectId.
  ASSERT_FALSE(SendCommandSync("DOM.getFileInfo", params.Clone()));
  EXPECT_NE(*error()->FindString("message"), "Not allowed");

  Detach();
  SetMayReadLocalFiles(false);

  Attach();

  // It should fail now in the browser-side check.
  ASSERT_FALSE(SendCommandSync("DOM.getFileInfo", std::move(params)));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
  EXPECT_EQ(*error()->FindString("message"), "Not allowed");
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       DispatchDragEventWithFileUrlRequiresFileAccess) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  base::DictValue item;
  item.Set("mimeType", "text/uri-list");
  item.Set("data", "file:///etc/passwd");
  base::ListValue items;
  items.Append(std::move(item));
  base::DictValue data;
  data.Set("items", std::move(items));
  data.Set("dragOperationsMask", 1);

  base::DictValue params;
  params.Set("type", "dragEnter");
  params.Set("x", 20);
  params.Set("y", 20);
  params.Set("data", std::move(data));

  // It should succeed by default as MayReadLocalFiles() is true.
  ASSERT_TRUE(SendCommandSync("Input.dispatchDragEvent", params.Clone()));

  Detach();
  SetMayReadLocalFiles(false);

  Attach();

  // It should fail now.
  ASSERT_FALSE(SendCommandSync("Input.dispatchDragEvent", std::move(params)));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS)));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CrossSiteNoDetach) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url1 = embedded_test_server()->GetURL(
      "A.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);
  Attach();

  GURL test_url2 = embedded_test_server()->GetURL(
      "B.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url2, 1);

  EXPECT_FALSE(HasExistingNotification());
}

// TODO(crbug.com/40811670): Flaky on MacOS.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DISABLED_CrossSiteNavigation) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url1 =
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);
  Attach();
  SendCommandAsync("Page.enable");

  GURL test_url2 =
      embedded_test_server()->GetURL("B.com", "/devtools/navigation.html");
  base::DictValue params;
  params.Set("url", test_url2.spec());
  const base::DictValue* result =
      SendCommandSync("Page.navigate", std::move(params));
  const std::string* frame_id = result->FindString("frameId");

  base::DictValue frame_stopped =
      WaitForNotification("Page.frameStoppedLoading", true);
  EXPECT_EQ(*frame_stopped.FindString("frameId"), *frame_id);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CrossSiteCrash) {
  set_agent_host_can_close();
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url1 =
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);
  Attach();
  CrashTab(shell()->web_contents());

  GURL test_url2 =
      embedded_test_server()->GetURL("B.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url2, 1);

  // Should not crash at this point.
}

// TODO(crbug.com/440535492): Flaky on Win dbg. Re-enable this test.
#if BUILDFLAG(IS_WIN) && !defined(NDEBUG)
#define MAYBE_InspectorTargetCrashedNavigate \
  DISABLED_InspectorTargetCrashedNavigate
#else
#define MAYBE_InspectorTargetCrashedNavigate InspectorTargetCrashedNavigate
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       MAYBE_InspectorTargetCrashedNavigate) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a = embedded_test_server()->GetURL("a.com", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);
  Attach();
  SendCommandSync("Inspector.enable");

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    WaitForNotification("Inspector.targetCrashed");
  }

  ClearNotifications();
  shell()->LoadURL(url_a);
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
}

// TODO(crbug.com/440535492): Flaky on Win dbg. Re-enable this test.
#if BUILDFLAG(IS_WIN) && !defined(NDEBUG)
#define MAYBE_TargetGetTargetsAfterCrash DISABLED_TargetGetTargetsAfterCrash
#else
#define MAYBE_TargetGetTargetsAfterCrash TargetGetTargetsAfterCrash
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, MAYBE_TargetGetTargetsAfterCrash) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a = embedded_test_server()->GetURL("a.com", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);
  Attach();
  SendCommandSync("Inspector.enable");
  SendCommandSync("Target.getTargets");
  EXPECT_EQ(1u, result()->FindList("targetInfos")->size());

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    WaitForNotification("Inspector.targetCrashed");
  }

  SendCommandSync("Target.getTargets");
  EXPECT_EQ(1u, result()->FindList("targetInfos")->size());
}

// Same as in DevToolsProtocolTest.InspectorTargetCrashedNavigate, but with a
// cross-process navigation at the end.
// Regression test for https://crbug.com/990315
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       InspectorTargetCrashedNavigateCrossProcess) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a = embedded_test_server()->GetURL("a.com", "/title1.html");
  GURL url_b = embedded_test_server()->GetURL("b.com", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);
  Attach();
  SendCommandSync("Inspector.enable");

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    WaitForNotification("Inspector.targetCrashed");
  }

  ClearNotifications();
  shell()->LoadURL(url_b);
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_InspectorTargetCrashedReload DISABLED_InspectorTargetCrashedReload
#else
#define MAYBE_InspectorTargetCrashedReload InspectorTargetCrashedReload
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       MAYBE_InspectorTargetCrashedReload) {
  set_agent_host_can_close();
  GURL url = GURL("data:text/html,<body></body>");
  NavigateToURLBlockUntilNavigationsComplete(shell(), url, 1);
  Attach();
  SendCommandSync("Inspector.enable");

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    WaitForNotification("Inspector.targetCrashed");
  }

  ClearNotifications();
  SendCommandAsync("Page.reload");
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, ReconnectPreservesState) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  Shell* second = CreateBrowser();
  NavigateToURLBlockUntilNavigationsComplete(second, test_url, 1);

  Attach();
  SendCommandSync("Runtime.enable");

  agent_host_->DisconnectWebContents();
  agent_host_->ConnectWebContents(second->web_contents());
  WaitForNotification("Runtime.executionContextsCleared");
}

// Commands that need the storage partition of the target must fail cleanly
// on the browser target, which has no storage partition of its own.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       StorageDeleteStorageBucketOnBrowserTarget) {
  AttachToBrowserTarget();
  EXPECT_FALSE(SendCommandSync(
      "Storage.deleteStorageBucket",
      base::DictValue().Set(
          "bucket",
          base::DictValue().Set("storageKey", "x").Set("name", "y"))));
  EXPECT_TRUE(error());
}

// Commands that need the storage partition of the target must fail cleanly
// once the target has been disconnected from its WebContents.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, StorageOnDisconnectedTarget) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  const std::string origin = url::Origin::Create(test_url).Serialize();

  Attach();
  ASSERT_TRUE(SendCommandSync("Storage.trackIndexedDBForOrigin",
                              base::DictValue().Set("origin", origin)));

  agent_host_->DisconnectWebContents();

  EXPECT_FALSE(SendCommandSync(
      "Storage.deleteStorageBucket",
      base::DictValue().Set(
          "bucket",
          base::DictValue().Set("storageKey", origin + "/").Set("name", "y"))));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("Storage.trackIndexedDBForOrigin",
                               base::DictValue().Set("origin", origin)));
  EXPECT_TRUE(error());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       ServiceWorkerOnDisconnectedTarget) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  const std::string origin = url::Origin::Create(test_url).Serialize();

  Attach();
  ASSERT_TRUE(SendCommandSync("ServiceWorker.enable"));

  agent_host_->DisconnectWebContents();

  EXPECT_FALSE(SendCommandSync("ServiceWorker.dispatchSyncEvent",
                               base::DictValue()
                                   .Set("origin", origin)
                                   .Set("registrationId", "1")
                                   .Set("tag", "t")
                                   .Set("lastChance", false)));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("ServiceWorker.dispatchPeriodicSyncEvent",
                               base::DictValue()
                                   .Set("origin", origin)
                                   .Set("registrationId", "1")
                                   .Set("tag", "t")));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("ServiceWorker.deliverPushMessage",
                               base::DictValue()
                                   .Set("origin", origin)
                                   .Set("registrationId", "1")
                                   .Set("data", "d")));
  EXPECT_TRUE(error());
  EXPECT_TRUE(SendCommandSync("ServiceWorker.disable"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       BackgroundServiceOnDisconnectedTarget) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  Attach();
  agent_host_->DisconnectWebContents();

  EXPECT_FALSE(
      SendCommandSync("BackgroundService.clearEvents",
                      base::DictValue().Set("service", "backgroundFetch")));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("BackgroundService.setRecording",
                               base::DictValue()
                                   .Set("shouldRecord", true)
                                   .Set("service", "backgroundFetch")));
  EXPECT_TRUE(error());
  EXPECT_FALSE(
      SendCommandSync("BackgroundService.startObserving",
                      base::DictValue().Set("service", "backgroundFetch")));
  EXPECT_TRUE(error());
}

// Commands that need the frame of the target must fail cleanly once the target
// has been disconnected from its WebContents.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, FrameDomainsOnDisconnectedTarget) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  Attach();
  agent_host_->DisconnectWebContents();

  // Page.enable has nothing to report for a disconnected target, but must
  // not crash. Its response comes from the renderer, so do not wait for it.
  SendCommandAsync("Page.enable");

#if !BUILDFLAG(IS_ANDROID)
  // WebAuthnHandler is not registered on Android.
  EXPECT_FALSE(SendCommandSync(
      "WebAuthn.addVirtualAuthenticator",
      base::DictValue().Set(
          "options",
          base::DictValue().Set("protocol", "ctap2").Set("transport", "usb"))));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("WebAuthn.removeVirtualAuthenticator",
                               base::DictValue().Set("authenticatorId", "x")));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("WebAuthn.clearCredentials",
                               base::DictValue().Set("authenticatorId", "x")));
  EXPECT_TRUE(error());
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_FALSE(SendCommandSync("Emulation.setFocusEmulationEnabled",
                               base::DictValue().Set("enabled", true)));
  EXPECT_TRUE(error());
  EXPECT_FALSE(
      SendCommandSync("Emulation.setDevicePostureOverride",
                      base::DictValue().Set(
                          "posture", base::DictValue().Set("type", "folded"))));
  EXPECT_TRUE(error());
  EXPECT_FALSE(SendCommandSync("Emulation.clearDisplayFeaturesOverride"));
  EXPECT_TRUE(error());

  EXPECT_FALSE(SendCommandSync(
      "Input.dispatchMouseEvent",
      base::DictValue().Set("type", "mouseMoved").Set("x", 1).Set("y", 1)));
  EXPECT_TRUE(error());

  auto make_touch_points = [](int x, int y) {
    return base::ListValue().Append(base::DictValue().Set("x", x).Set("y", y));
  };
  EXPECT_FALSE(
      SendCommandSync("Input.dispatchTouchEvent",
                      base::DictValue()
                          .Set("type", "touchStart")
                          .Set("touchPoints", make_touch_points(1, 1))));
  EXPECT_EQ(error()->FindStr("message"), "Internal error");
  EXPECT_FALSE(
      SendCommandSync("Input.dispatchTouchEvent",
                      base::DictValue()
                          .Set("type", "touchMove")
                          .Set("touchPoints", make_touch_points(1, 1))));
  EXPECT_EQ(error()->FindStr("message"), "Internal error");

  const base::DictValue* result =
      SendCommandSync("Network.getSecurityIsolationStatus");
  ASSERT_TRUE(result);
  const base::DictValue* status = result->FindDict("status");
  ASSERT_TRUE(status);
  EXPECT_FALSE(status->contains("coep"));
  EXPECT_FALSE(status->contains("coop"));
  EXPECT_FALSE(status->contains("csp"));
}

// Worker targets have a storage partition, but no frame.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, NetworkSetCookiesOnWorkerTarget) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  Attach();

  SendCommandSync("Target.setAutoAttach",
                  base::DictValue()
                      .Set("autoAttach", true)
                      .Set("waitForDebuggerOnStart", false)
                      .Set("flatten", true));
  ASSERT_TRUE(ExecJs(shell(), R"(
    window.worker = new Worker(URL.createObjectURL(
        new Blob(['onmessage = () => {};'],
                 {type: 'application/javascript'})));
  )"));

  std::string worker_session_id;
  while (true) {
    base::DictValue notification =
        WaitForNotification("Target.attachedToTarget", true);
    if (notification.FindStrByDottedPath("targetInfo.type") == "worker") {
      worker_session_id = *notification.FindStr("sessionId");
      break;
    }
  }

  EXPECT_TRUE(SendSessionCommand(
      "Network.setCookies", base::DictValue().Set("cookies", base::ListValue()),
      worker_session_id,
      /*wait=*/true));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CrossSitePauseInBeforeUnload) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  NavigateToURLBlockUntilNavigationsComplete(shell(),
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html"), 1);
  Attach();
  SendCommandSync("Debugger.enable");

  ASSERT_TRUE(content::ExecJs(
      shell(),
      "window.onbeforeunload = function() { debugger; return null; }"));

  shell()->LoadURL(
      embedded_test_server()->GetURL("B.com", "/devtools/navigation.html"));
  WaitForNotification("Debugger.paused");
  TestNavigationObserver observer(shell()->web_contents(), 1);
  SendCommandSync("Debugger.resume");
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, InspectDuringFrameSwap) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url1 =
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);

  ShellAddedObserver new_shell_observer;
  EXPECT_TRUE(ExecJs(shell(), "window.open('about:blank','foo');"));
  Shell* new_shell = new_shell_observer.GetShell();
  EXPECT_TRUE(new_shell->web_contents()->HasOpener());

  agent_host_ = DevToolsAgentHost::GetOrCreateFor(new_shell->web_contents());
  agent_host_->AttachClient(this);

  GURL test_url2 =
      embedded_test_server()->GetURL("B.com", "/devtools/navigation.html");

  // After this navigation, if the bug exists, the process will crash.
  NavigateToURLBlockUntilNavigationsComplete(new_shell, test_url2, 1);

  // Ensure that the A.com process is still alive by executing a script in the
  // original tab.
  //
  // TODO(alexmos, nasko):  A better way to do this is to navigate the original
  // tab to another site, watch for process exit, and check whether there was a
  // crash. However, currently there's no way to wait for process exit
  // regardless of whether it's a crash or not.  RenderProcessHostWatcher
  // should be fixed to support waiting on both WATCH_FOR_PROCESS_EXIT and
  // WATCH_FOR_HOST_DESTRUCTION, and then used here.
  EXPECT_EQ(true, EvalJs(shell(), "!!window.open('', 'foo');"));

  GURL test_url3 =
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html");

  // After this navigation, if the bug exists, the process will crash.
  NavigateToURLBlockUntilNavigationsComplete(new_shell, test_url3, 1);

  // Ensure that the A.com process is still alive by executing a script in the
  // original tab.
  EXPECT_EQ(true, EvalJs(shell(), "!!window.open('', 'foo');"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DoubleCrash) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  SendCommandSync("ServiceWorker.enable");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  CrashTab(shell()->web_contents());
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  CrashTab(shell()->web_contents());
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  // Should not crash at this point.
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, ReloadBlankPage) {
  Shell* window =  Shell::CreateNewWindow(
      shell()->web_contents()->GetBrowserContext(),
      GURL("javascript:x=1"),
      nullptr,
      gfx::Size());
  WaitForLoadStop(window->web_contents());
  Attach();
  SendCommandAsync("Page.reload");
  // Should not crash at this point.
}

// Tests the form repost dialog for Page.reload with `checkForRepost`.
class PageReloadRepostTest : public DevToolsProtocolTest {
 protected:
  void SetUpOnMainThread() override {
    DevToolsProtocolTest::SetUpOnMainThread();
    // Browser tests disable the form repost dialog by default.
    show_repost_dialog_.emplace();
  }

  void TearDownOnMainThread() override {
    show_repost_dialog_.reset();
    DevToolsProtocolTest::TearDownOnMainThread();
  }

  // WebContentsDelegate:
  bool ShowRepostFormWarningDialog(WebContents* source) override {
    ++repost_form_warning_count_;
    return can_show_repost_form_warning_;
  }

  NavigationControllerImpl& controller() {
    return static_cast<NavigationControllerImpl&>(
        shell()->web_contents()->GetController());
  }

  ReloadType pending_reload() { return controller().pending_reload_; }

  // Navigates the page with a POST request.
  void SubmitPostForm() {
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
    TestNavigationObserver observer(shell()->web_contents());
    ASSERT_TRUE(ExecJs(
        shell(), JsReplace("const form = document.createElement('form');"
                           "form.method = 'POST';"
                           "form.action = $1;"
                           "document.body.appendChild(form);"
                           "form.submit();",
                           embedded_test_server()->GetURL("/title2.html"))));
    observer.Wait();
    ASSERT_TRUE(controller().GetLastCommittedEntry()->GetHasPostData());
  }

  // Attaches to the tab target and then to the frame target, as the DevTools
  // UI does. Returns the session id of the frame target.
  std::string AttachToTabTargetAndGetFrameSessionId() {
    AttachToTabTarget(shell()->web_contents());
    shell()->web_contents()->SetDelegate(this);

    base::DictValue discover_params;
    discover_params.Set("discover", true);
    SendCommandSync("Target.setDiscoverTargets", std::move(discover_params));
    std::string target_id;
    while (target_id.empty()) {
      base::DictValue created =
          WaitForNotification("Target.targetCreated", true);
      if (*created.FindStringByDottedPath("targetInfo.type") == "page") {
        target_id = *created.FindStringByDottedPath("targetInfo.targetId");
      }
    }

    base::DictValue attach_params;
    attach_params.Set("targetId", target_id);
    attach_params.Set("flatten", true);
    const base::DictValue* result =
        SendCommandSync("Target.attachToTarget", std::move(attach_params));
    CHECK(result);
    return *result->FindString("sessionId");
  }

  // Sends Page.reload with `checkForRepost` and with a script that sets
  // `window.injected`. Does not wait for the response. The renderer runs the
  // script only if the Page domain is enabled, thus this enables it first.
  void SendReloadWithRepostCheck(const std::string& session_id = "") {
    SendSessionCommand("Page.enable", base::DictValue(), session_id,
                       /*wait=*/true);
    responses_before_reload_ = received_responses_count();
    base::DictValue params;
    params.Set("checkForRepost", true);
    params.Set("scriptToEvaluateOnLoad", "window.injected = true;");
    SendSessionCommand("Page.reload", std::move(params), session_id,
                       /*wait=*/false);
  }

  // Accepts the form repost dialog and waits for the reload and for the
  // response to Page.reload.
  void AcceptDialogAndWaitForReload() {
    TestNavigationObserver observer(shell()->web_contents());
    controller().ContinuePendingReload();
    observer.Wait();
    EXPECT_TRUE(observer.last_navigation_succeeded());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return received_responses_count() == responses_before_reload_ + 1;
    }));
    EXPECT_TRUE(result());
    EXPECT_FALSE(error());
  }

  int repost_form_warning_count_ = 0;
  // False simulates an embedder that cannot show the dialog.
  bool can_show_repost_form_warning_ = true;
  // The number of responses before the last Page.reload command.
  int responses_before_reload_ = 0;

 private:
  std::optional<NavigationControllerImpl::ScopedShowRepostDialogForTesting>
      show_repost_dialog_;
};

// Without `checkForRepost`, Page.reload shows no dialog.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, NoDialogByDefault) {
  SubmitPostForm();
  Attach();

  TestNavigationObserver observer(shell()->web_contents());
  SendCommandSync("Page.reload");
  observer.Wait();
  EXPECT_EQ(0, repost_form_warning_count_);
  EXPECT_TRUE(observer.last_navigation_succeeded());
  EXPECT_TRUE(controller().GetLastCommittedEntry()->GetHasPostData());
}

// If the user accepts the dialog, the reload commits and the script runs.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, AcceptDialogRunsScript) {
  SubmitPostForm();
  Attach();

  SendReloadWithRepostCheck();
  EXPECT_EQ(1, repost_form_warning_count_);
  // The reload and the response wait for the user.
  EXPECT_FALSE(controller().GetPendingEntry());
  EXPECT_EQ(responses_before_reload_, received_responses_count());

  AcceptDialogAndWaitForReload();
  EXPECT_TRUE(controller().GetLastCommittedEntry()->GetHasPostData());
  EXPECT_EQ(true, EvalJs(shell(), "window.injected === true"));
}

// If the user cancels the dialog, Page.reload fails and a subsequent reload
// does not run the script.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, CancelDialogDropsScript) {
  SubmitPostForm();
  Attach();

  SendReloadWithRepostCheck();
  EXPECT_EQ(1, repost_form_warning_count_);
  EXPECT_EQ(responses_before_reload_, received_responses_count());

  controller().CancelPendingReload();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_reload_ + 1;
  }));
  EXPECT_TRUE(error());
  EXPECT_FALSE(controller().GetPendingEntry());

  TestNavigationObserver observer(shell()->web_contents());
  ExecuteScriptAsync(shell(), "location.reload();");
  observer.Wait();
  EXPECT_TRUE(observer.last_navigation_succeeded());
  EXPECT_EQ(false, EvalJs(shell(), "'injected' in window"));
}

// A reload without `checkForRepost` replaces a pending repost. The first
// Page.reload fails and the second Page.reload starts the reload.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, ReloadReplacesPendingRepost) {
  SubmitPostForm();
  Attach();

  SendReloadWithRepostCheck();
  EXPECT_EQ(1, repost_form_warning_count_);
  EXPECT_EQ(ReloadType::NORMAL, pending_reload());

  TestNavigationObserver observer(shell()->web_contents());
  SendCommandAsync("Page.reload");
  EXPECT_EQ(ReloadType::NONE, pending_reload());
  observer.Wait();
  EXPECT_TRUE(observer.last_navigation_succeeded());
  // One response for each Page.reload command.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_reload_ + 2;
  }));
  EXPECT_EQ(1, repost_form_warning_count_);

  // The dialog of the first command has no effect now.
  controller().ContinuePendingReload();
  EXPECT_FALSE(controller().GetPendingEntry());
}

// If the embedder cannot show the dialog, Page.reload fails and does not
// wait.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, DialogNotSupported) {
  SubmitPostForm();
  Attach();
  can_show_repost_form_warning_ = false;

  SendReloadWithRepostCheck();
  EXPECT_EQ(1, repost_form_warning_count_);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_reload_ + 1;
  }));
  EXPECT_TRUE(error());
  EXPECT_FALSE(controller().GetPendingEntry());
}

// The DevTools UI sends Page.reload through a child session of the tab target.
IN_PROC_BROWSER_TEST_F(PageReloadRepostTest, TabTargetChildSession) {
  SubmitPostForm();
  const std::string session_id = AttachToTabTargetAndGetFrameSessionId();

  SendReloadWithRepostCheck(session_id);
  EXPECT_EQ(1, repost_form_warning_count_);
  EXPECT_EQ(responses_before_reload_, received_responses_count());

  AcceptDialogAndWaitForReload();
  EXPECT_EQ(true, EvalJs(shell(), "window.injected === true"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, EvaluateInBlankPage) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  base::DictValue params;
  params.Set("expression", "window");
  SendCommandSync("Runtime.evaluate", std::move(params));
  EXPECT_FALSE(result()->Find("exceptionDetails"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
    EvaluateInBlankPageAfterNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  base::DictValue params;
  params.Set("expression", "window");
  SendCommandSync("Runtime.evaluate", std::move(params));
  EXPECT_FALSE(result()->Find("exceptionDetails"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, JavaScriptDialogNotifications) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  TestJavaScriptDialogManager dialog_manager;
  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  wc->SetDelegate(&dialog_manager);
  SendCommandSync("Page.enable");

  base::DictValue params;
  params.Set("expression", "prompt('hello?', 'default')");
  SendCommandAsync("Runtime.evaluate", std::move(params));

  base::DictValue notification =
      WaitForNotification("Page.javascriptDialogOpening");
  EXPECT_EQ(*notification.FindString("url"), "about:blank");
  EXPECT_EQ(*notification.FindString("message"), "hello?");
  EXPECT_EQ(*notification.FindString("type"), "prompt");
  EXPECT_EQ(*notification.FindString("defaultPrompt"), "default");

  params = base::DictValue();
  params.Set("accept", true);
  params.Set("promptText", "hi!");
  SendCommandAsync("Page.handleJavaScriptDialog", std::move(params));

  notification = WaitForNotification("Page.javascriptDialogClosed", true);
  EXPECT_THAT(notification.FindBool("result"), testing::Optional(true));

  EXPECT_TRUE(dialog_manager.is_handled());

  EXPECT_THAT(*notification.FindString("userInput"), Eq("hi!"));
  wc->SetDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, JavaScriptDialogInterop) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  TestJavaScriptDialogManager dialog_manager;
  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  wc->SetDelegate(&dialog_manager);
  SendCommandSync("Page.enable");
  SendCommandSync("Runtime.enable");

  base::DictValue params;
  params.Set("expression", "alert('42')");
  SendCommandAsync("Runtime.evaluate", std::move(params));
  WaitForNotification("Page.javascriptDialogOpening");

  dialog_manager.Handle();
  WaitForNotification("Page.javascriptDialogClosed", true);
  wc->SetDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, PageDisableWithOpenedDialog) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  TestJavaScriptDialogManager dialog_manager;
  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  wc->SetDelegate(&dialog_manager);

  SendCommandSync("Page.enable");
  SendCommandSync("Runtime.enable");

  base::DictValue params;
  params.Set("expression", "alert('42')");
  SendCommandAsync("Runtime.evaluate", std::move(params));
  WaitForNotification("Page.javascriptDialogOpening");
  EXPECT_TRUE(wc->IsJavaScriptDialogShowing());

  EXPECT_FALSE(dialog_manager.is_handled());
  SendCommandAsync("Page.disable");
  EXPECT_TRUE(wc->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog_manager.is_handled());
  dialog_manager.Handle();
  EXPECT_FALSE(wc->IsJavaScriptDialogShowing());

  params = base::DictValue();
  params.Set("expression", "42");
  SendCommandSync("Runtime.evaluate", std::move(params));

  wc->SetDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, PageDisableWithNoDialogManager) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  wc->SetDelegate(nullptr);

  SendCommandSync("Page.enable");
  SendCommandSync("Runtime.enable");

  base::DictValue params;
  params.Set("expression", "alert('42');");
  SendCommandAsync("Runtime.evaluate", std::move(params));
  WaitForNotification("Page.javascriptDialogOpening");
  EXPECT_TRUE(wc->IsJavaScriptDialogShowing());

  SendCommandSync("Page.disable");
  EXPECT_FALSE(wc->IsJavaScriptDialogShowing());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, BeforeUnloadDialog) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  TestJavaScriptDialogManager dialog_manager;

  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  wc->SetDelegate(&dialog_manager);
  SendCommandSync("Runtime.enable");

  base::DictValue params;

  params = base::DictValue();
  params.Set("expression", "window.onbeforeunload=()=>{return 'prompt';}");
  params.Set("userGesture", true);
  SendCommandSync("Runtime.evaluate", std::move(params));

  SendCommandSync("Page.enable");
  SendCommandAsync("Page.reload");

  base::DictValue notification =
      WaitForNotification("Page.javascriptDialogOpening", true);

  EXPECT_THAT(*notification.FindString("url"), Eq("about:blank"));
  EXPECT_THAT(*notification.FindString("type"), Eq("beforeunload"));

  params = base::DictValue();
  params.Set("accept", true);
  SendCommandAsync("Page.handleJavaScriptDialog", std::move(params));
  WaitForNotification("Page.javascriptDialogClosed", true);
  wc->SetDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, BrowserCreateAndCloseTarget) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  EXPECT_EQ(1u, shell()->windows().size());
  base::DictValue params;
  params.Set("url", "about:blank");
  SendCommandSync("Target.createTarget", std::move(params));
  const std::string* target_id = result()->FindString("targetId");
  ASSERT_TRUE(target_id);
  EXPECT_EQ(2u, shell()->windows().size());

  // TODO(eseckler): Since the `blink::WebView` is closed asynchronously, we
  // currently don't verify that the command actually closes the shell.
  params = base::DictValue();
  params.Set("targetId", *target_id);
  SendCommandSync("Target.closeTarget", std::move(params));

  EXPECT_THAT(result()->FindBool("success"), testing::Optional(true));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, BrowserGetTargets) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  SendCommandSync("Target.getTargets");
  const base::ListValue* target_infos = result()->FindList("targetInfos");
  ASSERT_TRUE(target_infos);
  EXPECT_EQ(1u, target_infos->size());
  const base::Value& target_info_value = target_infos->front();
  const base::DictValue* target_info = target_info_value.GetIfDict();
  ASSERT_TRUE(target_info);
  const std::string* target_id = target_info->FindString("targetId");
  const std::string* type = target_info->FindString("type");
  const std::string* title = target_info->FindString("title");
  const std::string* url = target_info->FindString("url");
  ASSERT_TRUE(target_id);
  ASSERT_TRUE(type);
  ASSERT_TRUE(title);
  ASSERT_TRUE(url);
  EXPECT_EQ("page", *type);
  EXPECT_EQ("about:blank", *title);
  EXPECT_EQ("about:blank", *url);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, GetBrowserContexts) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  AttachToBrowserTarget();
  SendCommandSync("Target.getBrowserContexts");
  const base::ListValue* contexts = result()->FindList("browserContextIds");
  EXPECT_TRUE(contexts);

  const std::string* default_context_id =
      result()->FindString("defaultBrowserContextId");
  EXPECT_TRUE(default_context_id);
  for (const auto& context : *contexts) {
    EXPECT_NE(context.GetString(), *default_context_id);
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, VirtualTimeTest) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  base::DictValue params;
  params.Set("policy", "pause");
  SendCommandSync("Emulation.setVirtualTimePolicy", std::move(params));

  params = base::DictValue();
  params.Set("expression",
             "setTimeout(function(){console.log('before')}, 999);"
             "setTimeout(function(){console.log('at')}, 1000);"
             "setTimeout(function(){console.log('after')}, 1001);");
  SendCommandSync("Runtime.evaluate", std::move(params));

  // Let virtual time advance for one second.
  params = base::DictValue();
  params.Set("policy", "advance");
  params.Set("budget", 1000);
  SendCommandSync("Emulation.setVirtualTimePolicy", std::move(params));

  WaitForNotification("Emulation.virtualTimeBudgetExpired");

  params = base::DictValue();
  params.Set("expression", "console.log('done')");
  SendCommandSync("Runtime.evaluate", std::move(params));

  // The third timer should not fire.
  EXPECT_THAT(console_messages_, ElementsAre("before", "at", "done"));

  // Let virtual time advance for another second, which should make the third
  // timer fire.
  params = base::DictValue();
  params.Set("policy", "advance");
  params.Set("budget", 1000);
  SendCommandSync("Emulation.setVirtualTimePolicy", std::move(params));

  WaitForNotification("Emulation.virtualTimeBudgetExpired");

  EXPECT_THAT(console_messages_, ElementsAre("before", "at", "done", "after"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CertificateError) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(https_server.Start());
  GURL test_url = https_server.GetURL("/devtools/navigation.html");
  base::DictValue command_params;

  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  Attach();
  SendCommandSync("Network.enable");
  SendCommandAsync("Security.enable");
  command_params = base::DictValue();
  command_params.Set("override", true);
  SendCommandSync("Security.setOverrideCertificateErrors",
                  std::move(command_params));

  // Test cancel.
  SendCommandSync("Network.clearBrowserCache");
  SendCommandSync("Network.clearBrowserCookies");
  TestNavigationObserver cancel_observer(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);
  base::DictValue params =
      WaitForNotification("Security.certificateError", false);
  EXPECT_TRUE(shell()->web_contents()->GetController().GetPendingEntry());
  EXPECT_EQ(
      test_url,
      shell()->web_contents()->GetController().GetPendingEntry()->GetURL());
  command_params = base::DictValue();
  command_params.Set("eventId", *params.FindInt("eventId"));
  command_params.Set("action", "cancel");
  SendCommandAsync("Security.handleCertificateError",
                   std::move(command_params));
  cancel_observer.Wait();
  EXPECT_FALSE(shell()->web_contents()->GetController().GetPendingEntry());
  EXPECT_EQ(GURL("about:blank"), shell()
                                     ->web_contents()
                                     ->GetController()
                                     .GetLastCommittedEntry()
                                     ->GetURL());

  // Test continue.
  SendCommandSync("Network.clearBrowserCache");
  SendCommandSync("Network.clearBrowserCookies");
  TestNavigationObserver continue_observer(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);
  params = WaitForNotification("Security.certificateError", false);
  command_params = base::DictValue();
  command_params.Set("eventId", *params.FindInt("eventId"));
  command_params.Set("action", "continue");
  SendCommandAsync("Security.handleCertificateError",
                   std::move(command_params));
  WaitForNotification("Network.loadingFinished", true);
  continue_observer.Wait();
  EXPECT_EQ(test_url, shell()
                          ->web_contents()
                          ->GetController()
                          .GetLastCommittedEntry()
                          ->GetURL());

  // Reset override.
  SendCommandSync("Security.disable");

  // Test ignoring all certificate errors.
  command_params = base::DictValue();
  command_params.Set("ignore", true);
  SendCommandSync("Security.setIgnoreCertificateErrors",
                  std::move(command_params));

  SendCommandSync("Network.clearBrowserCache");
  SendCommandSync("Network.clearBrowserCookies");
  TestNavigationObserver continue_observer2(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);
  WaitForNotification("Network.loadingFinished", true);
  continue_observer2.Wait();
  EXPECT_EQ(test_url, shell()
                          ->web_contents()
                          ->GetController()
                          .GetLastCommittedEntry()
                          ->GetURL());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       CertificateErrorRequestInterception) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(https_server.Start());
  GURL test_url = https_server.GetURL("/devtools/navigation.html");

  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  Attach();
  SendCommandSync("Network.enable");
  SendCommandAsync("Security.enable");
  SendCommandSync("Fetch.enable",
                  std::move(base::JSONReader::Read(
                                "{\"patterns\": [{\"urlPattern\": \"*\"}]}",
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                                ->GetDict()));

  SendCommandSync(
      "Security.setIgnoreCertificateErrors",
      std::move(base::JSONReader::Read("{\"ignore\": true}",
                                       base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                    ->GetDict()));

  SendCommandSync("Network.clearBrowserCache");
  SendCommandSync("Network.clearBrowserCookies");
  TestNavigationObserver continue_observer(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);
  base::DictValue params = WaitForNotification("Fetch.requestPaused", false);
  std::string requestId = *params.FindString("requestId");
  SendCommandAsync(
      "Fetch.continueRequest",
      std::move(base::JSONReader::Read("{\"requestId\": \"" + requestId + "\"}",
                                       base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                    ->GetDict()));
  continue_observer.Wait();
  EXPECT_EQ(test_url, shell()
                          ->web_contents()
                          ->GetController()
                          .GetLastCommittedEntry()
                          ->GetURL());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CertificateErrorBrowserTarget) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(https_server.Start());
  GURL test_url = https_server.GetURL("/devtools/navigation.html");
  base::DictValue params;
  base::DictValue command_params;

  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // Clear cookies and cache to avoid interference with cert error events.
  Attach();
  SendCommandSync("Network.enable");
  SendCommandSync("Network.clearBrowserCache");
  SendCommandSync("Network.clearBrowserCookies");
  Detach();

  // Test that browser target can ignore cert errors.
  AttachToBrowserTarget();
  command_params = base::DictValue();
  command_params.Set("ignore", true);
  SendCommandSync("Security.setIgnoreCertificateErrors",
                  std::move(command_params));

  TestNavigationObserver continue_observer(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);
  continue_observer.Wait();
  EXPECT_EQ(test_url, shell()
                          ->web_contents()
                          ->GetController()
                          .GetLastCommittedEntry()
                          ->GetURL());
}

class CertificateErrorIgnoredBrowserTargetTest : public DevToolsProtocolTest {
 public:
  CertificateErrorIgnoredBrowserTargetTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  void SetUpOnMainThread() override {
    DevToolsProtocolTest::SetUpOnMainThread();
    net::SSLServerConfig ssl_config;
    // ssl_config.client_cert_type =
    //     net::SSLServerConfig::ClientCertType::REQUIRE_CLIENT_CERT;
    // https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_OK, ssl_config);

    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
    https_server_.ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_server_.Start());
    GURL test_url = https_server_.GetURL("/devtools/navigation.html");

    shell()->LoadURL(GURL("about:blank"));
    EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

    // Create a second client to concurrently connect to browser target,
    // as the DevToolsProtocolTest class only has one client available to
    // connect.
    browser_client.AttachToBrowserTarget();
    base::DictValue command_params;
    command_params = base::DictValue();
    command_params.Set("ignore", true);
    browser_client.SendCommandSync("Security.setIgnoreCertificateErrors",
                                   std::move(command_params));

    // Connect the default client to the page.
    Attach();
    SendCommandSync("Debugger.enable");
    // Clear cookies and cache to avoid interference with cert error events.
    SendCommandSync("Network.enable");
    SendCommandSync("Network.clearBrowserCache");
    SendCommandSync("Network.clearBrowserCookies");

    TestNavigationObserver continue_observer(shell()->web_contents(), 1);
    shell()->LoadURL(test_url);
    continue_observer.Wait();

    EXPECT_EQ(test_url, shell()
                            ->web_contents()
                            ->GetController()
                            .GetLastCommittedEntry()
                            ->GetURL());
  }

  void TearDownOnMainThread() override {
    // Detach the additional client
    browser_client.DetachProtocolClient();
    DevToolsProtocolTest::TearDownOnMainThread();
  }

  ~CertificateErrorIgnoredBrowserTargetTest() override = default;

 protected:
  TestDevToolsProtocolClient browser_client;
  net::EmbeddedTestServer https_server_;
};

IN_PROC_BROWSER_TEST_F(CertificateErrorIgnoredBrowserTargetTest,
                       CertificateErrorBrowserTargetServiceWorkerFetch) {
  // Install a service worker over bad HTTPS cert and wait for the controller to
  // change.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "navigator.serviceWorker.register('/devtools/service_worker.js');"
      "navigator.serviceWorker.oncontrollerchange = () => {debugger;};"));
  WaitForNotification("Debugger.paused");
  SendCommandSync("Debugger.resume");
  // Reload the page so that request is intercepted by SW.
  SendCommandSync("Page.reload");
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  EXPECT_EQ("intercepted",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(
    CertificateErrorIgnoredBrowserTargetTest,
    CertificateErrorBrowserTargetServiceWorkerImportScripts) {
  // Install a service worker over bad HTTPS cert and wait for the controller to
  // change.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "navigator.serviceWorker.register('/devtools/"
      "service_worker_import_classic.js');"
      "navigator.serviceWorker.oncontrollerchange = () => {debugger;};"));
  WaitForNotification("Debugger.paused");

  SendCommandSync("Debugger.resume");

  // Reload the page so that request is intercepted by SW.
  SendCommandSync("Page.reload");
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  EXPECT_EQ("imported",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(CertificateErrorIgnoredBrowserTargetTest,
                       CertificateErrorBrowserTargetServiceWorkerModuleImport) {
  // Install a service worker over bad HTTPS cert and wait for the controller to
  // change.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "navigator.serviceWorker.register('/devtools/"
      "service_worker_import_module.js', {type: 'module'});"
      "navigator.serviceWorker.oncontrollerchange = () => {debugger;};"));
  WaitForNotification("Debugger.paused");

  SendCommandSync("Debugger.resume");

  // Reload the page so that request is intercepted by SW.
  SendCommandSync("Page.reload");
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  EXPECT_EQ("imported",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(CertificateErrorIgnoredBrowserTargetTest,
                       CertificateErrorBrowserTargetDedicatedWorker) {
  // Install a dedicated worker over bad HTTPS cert.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "const myWorker = new Worker('/devtools/dedicated_worker.js');"
      "myWorker.onmessage = (msg) => {document.body.textContent = msg.data; "
      "debugger;};"
      "myWorker.postMessage('test');"));

  WaitForNotification("Debugger.paused");
  SendCommandSync("Debugger.resume");

  EXPECT_EQ("reply test",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(
    CertificateErrorIgnoredBrowserTargetTest,
    CertificateErrorBrowserTargetDedicatedWorkerImportClassic) {
  // Install a dedicated worker over bad HTTPS cert.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "const myWorker = new "
      "Worker('/devtools/dedicated_worker_import_classic.js');"
      "myWorker.onmessage = (msg) => {document.body.textContent = msg.data; "
      "debugger;};"
      "myWorker.postMessage('test');"));

  WaitForNotification("Debugger.paused");
  SendCommandSync("Debugger.resume");

  EXPECT_EQ("reply imported test",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(
    CertificateErrorIgnoredBrowserTargetTest,
    CertificateErrorBrowserTargetDedicatedWorkerImportModule) {
  // Install a dedicated worker over bad HTTPS cert.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "const myWorker = new "
      "Worker('/devtools/dedicated_worker_import_module.js', {type: 'module'});"
      "myWorker.onmessage = (msg) => {document.body.textContent = msg.data; "
      "debugger;};"
      "myWorker.postMessage('test');"));

  WaitForNotification("Debugger.paused");
  SendCommandSync("Debugger.resume");

  EXPECT_EQ("reply imported test",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(CertificateErrorIgnoredBrowserTargetTest,
                       CertificateErrorBrowserTargetSharedWorker) {
  // Install a shared worker over bad HTTPS cert.
  base::DictValue params;
  ASSERT_TRUE(content::ExecJs(
      shell()->web_contents(),
      "const myWorker = new SharedWorker('/devtools/shared_worker.js');"
      "myWorker.port.start();"
      "myWorker.port.onmessage = (msg) => {document.body.textContent = "
      "msg.data; debugger;};"
      "myWorker.port.postMessage('test');"));
  WaitForNotification("Debugger.paused");
  SendCommandSync("Debugger.resume");

  EXPECT_EQ("reply test",
            EvalJs(shell()->web_contents(), "document.body.textContent"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, SubresourceWithCertificateError) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  https_server.ServeFilesFromSourceDirectory("content/test/data/devtools");
  ASSERT_TRUE(https_server.Start());
  GURL test_url = https_server.GetURL("/image.html");
  base::DictValue command_params;

  shell()->LoadURL(GURL("about:blank"));
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  Attach();
  SendCommandAsync("Security.enable");
  command_params = base::DictValue();
  command_params.Set("override", true);
  SendCommandSync("Security.setOverrideCertificateErrors",
                  std::move(command_params));

  TestNavigationObserver observer(shell()->web_contents(), 1);
  shell()->LoadURL(test_url);

  // Expect certificateError event for main frame.
  base::DictValue params =
      WaitForNotification("Security.certificateError", false);
  command_params = base::DictValue();
  command_params.Set("eventId", *params.FindInt("eventId"));
  command_params.Set("action", "continue");
  SendCommandAsync("Security.handleCertificateError",
                   std::move(command_params));

  // Expect certificateError event for image.
  params = WaitForNotification("Security.certificateError", false);
  command_params = base::DictValue();
  command_params.Set("eventId", *params.FindInt("eventId"));
  command_params.Set("action", "continue");
  SendCommandAsync("Security.handleCertificateError",
                   std::move(command_params));

  observer.Wait();
  EXPECT_EQ(test_url, shell()
                          ->web_contents()
                          ->GetController()
                          .GetLastCommittedEntry()
                          ->GetURL());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, TargetDiscovery) {
  std::set<std::string> ids;
  base::DictValue command_params;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL first_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), first_url, 1);

  GURL second_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  Shell* second = CreateBrowser();
  NavigateToURLBlockUntilNavigationsComplete(second, second_url, 1);

  Attach();
  int attached_count = 0;
  command_params = base::DictValue();
  command_params.Set("discover", true);
  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));
  base::DictValue params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));
  attached_count += *params.FindBoolByDottedPath("targetInfo.attached") ? 1 : 0;
  std::string target_id = *params.FindStringByDottedPath("targetInfo.targetId");
  EXPECT_THAT(ids.count(target_id), Eq(0u));
  ids.insert(target_id);
  params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));
  attached_count += *params.FindBoolByDottedPath("targetInfo.attached") ? 1 : 0;
  target_id = *params.FindStringByDottedPath("targetInfo.targetId");
  EXPECT_THAT(ids.count(target_id), Eq(0u));
  ids.insert(target_id);
  EXPECT_FALSE(HasExistingNotification());
  EXPECT_EQ(1, attached_count);

  GURL third_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  Shell* third = CreateBrowser();
  NavigateToURLBlockUntilNavigationsComplete(third, third_url, 1);

  params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));
  std::string attached_id =
      *params.FindStringByDottedPath("targetInfo.targetId");
  EXPECT_THAT(ids.count(attached_id), Eq(0u));
  ids.insert(attached_id);
  EXPECT_THAT(params.FindBoolByDottedPath("targetInfo.attached"),
              testing::Optional(false));

  params = WaitForNotification("Target.targetInfoChanged", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.url"),
              Eq("about:blank"));

  params = WaitForNotification("Target.targetInfoChanged", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.url"),
              Eq(third_url.spec()));
  EXPECT_FALSE(HasExistingNotification());

  second->Close();
  second = nullptr;
  params = WaitForNotification("Target.targetDestroyed", true);
  target_id = *params.FindString("targetId");
  EXPECT_THAT(ids.erase(target_id), Eq(1u));
  EXPECT_FALSE(HasExistingNotification());

  command_params = base::DictValue();
  command_params.Set("targetId", attached_id);
  SendCommandSync("Target.attachToTarget", std::move(command_params));
  params = WaitForNotification("Target.targetInfoChanged", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.targetId"),
              Eq(attached_id));
  EXPECT_THAT(params.FindBoolByDottedPath("targetInfo.attached"),
              testing::Optional(true));
  params = WaitForNotification("Target.attachedToTarget", true);
  std::string session_id = *params.FindString("sessionId");
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.targetId"),
              Eq(attached_id));
  EXPECT_FALSE(HasExistingNotification());

  WebContents::CreateParams create_params(
      ShellContentBrowserClient::Get()->browser_context());
  std::unique_ptr<content::WebContents> web_contents(
      content::WebContents::Create(create_params));
  EXPECT_FALSE(HasExistingNotification());

  NavigateToURLBlockUntilNavigationsComplete(web_contents.get(), first_url, 1);
  // The notification does not come when there's no delegate.
  EXPECT_FALSE(HasExistingNotification("Target.targetCreated"));

  web_contents->SetDelegate(this);
  // Attaching a delegate causes the notification to be sent.
  params = WaitForNotification("Target.targetCreated", true);
  EXPECT_THAT(*params.FindStringByDottedPath("targetInfo.type"), Eq("page"));
  EXPECT_FALSE(HasExistingNotification());

  command_params = base::DictValue();
  command_params.Set("discover", false);
  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));
  EXPECT_FALSE(HasExistingNotification());

  command_params = base::DictValue();
  command_params.Set("sessionId", session_id);
  SendCommandSync("Target.detachFromTarget", std::move(command_params));
  params = WaitForNotification("Target.detachedFromTarget", true);
  EXPECT_THAT(*params.FindString("sessionId"), Eq(session_id));
  EXPECT_THAT(*params.FindString("targetId"), Eq(attached_id));
  EXPECT_FALSE(HasExistingNotification());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, SetAndGetCookies) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  Attach();

  // Set two cookies, one of which matches the loaded URL and another that
  // doesn't.
  base::DictValue command_params;
  command_params = base::DictValue();
  command_params.Set("url", test_url.spec());
  command_params.Set("name", "cookie_for_this_url");
  command_params.Set("value", "mendacious");
  SendCommandAsync("Network.setCookie", std::move(command_params));

  command_params = base::DictValue();
  command_params.Set("url", "https://www.chromium.org");
  command_params.Set("name", "cookie_for_another_url");
  command_params.Set("value", "polyglottal");
  SendCommandAsync("Network.setCookie", std::move(command_params));

  // First get the cookies for just the loaded URL.
  SendCommandSync("Network.getCookies");

  const base::ListValue* cookies = result()->FindList("cookies");
  ASSERT_TRUE(cookies);
  EXPECT_EQ(1u, cookies->size());

  const std::string* name = nullptr;
  const std::string* value = nullptr;
  {
    ASSERT_TRUE(cookies->front().is_dict());
    const base::DictValue& cookie = cookies->front().GetDict();
    name = cookie.FindString("name");
    value = cookie.FindString("value");
    ASSERT_TRUE(name);
    ASSERT_TRUE(value);
    EXPECT_EQ("cookie_for_this_url", *name);
    EXPECT_EQ("mendacious", *value);

    // Then get all the cookies in the cookie jar.
    SendCommandSync("Network.getAllCookies");

    cookies = result()->FindList("cookies");
    ASSERT_TRUE(cookies);
    EXPECT_EQ(2u, cookies->size());
  }

  // Note: the cookies will be returned in unspecified order.
  size_t found = 0;
  for (const base::Value& cookie_value : *cookies) {
    ASSERT_TRUE(cookie_value.is_dict());
    const base::DictValue& cookie = cookie_value.GetDict();
    name = cookie.FindString("name");
    value = cookie.FindString("value");
    ASSERT_TRUE(name);
    ASSERT_TRUE(value);
    if (*name == "cookie_for_this_url") {
      EXPECT_EQ("mendacious", *value);
      found++;
    } else if (*name == "cookie_for_another_url") {
      EXPECT_EQ("polyglottal", *value);
      found++;
    } else {
      FAIL();
    }
  }
  EXPECT_EQ(2u, found);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       ClearBrowserCookies) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL main_page_url = embedded_test_server()->GetURL("a.test", "/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), main_page_url, 1);
  Attach();

  // Set cookies on two different hosts via the protocol.
  base::DictValue set_cookies_params;
  base::ListValue cookies_list;
  base::DictValue cookie_a;
  cookie_a.Set("name", "cookie_a");
  cookie_a.Set("value", "value_a");
  cookie_a.Set("url", embedded_test_server()->GetURL("a.test", "/").spec());
  cookies_list.Append(std::move(cookie_a));
  base::DictValue cookie_b;
  cookie_b.Set("name", "cookie_b");
  cookie_b.Set("value", "value_b");
  cookie_b.Set("url", embedded_test_server()->GetURL("b.test", "/").spec());
  cookies_list.Append(std::move(cookie_b));
  set_cookies_params.Set("cookies", std::move(cookies_list));
  SendCommandSync("Network.setCookies", std::move(set_cookies_params));
  EXPECT_FALSE(error());

  const base::ListValue* cookies =
      SendCommandSync("Network.getAllCookies")->FindList("cookies");
  ASSERT_TRUE(cookies);
  EXPECT_EQ(2u, cookies->size());

  SendCommandSync("Network.clearBrowserCookies");
  EXPECT_FALSE(error());

  cookies = SendCommandSync("Network.getAllCookies")->FindList("cookies");
  ASSERT_TRUE(cookies);
  EXPECT_TRUE(cookies->empty());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       StorageClearCookies) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL main_page_url = embedded_test_server()->GetURL("a.test", "/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), main_page_url, 1);
  Attach();

  // Set cookies on two different hosts via the protocol.
  base::DictValue set_cookies_params;
  base::ListValue cookies_list;
  base::DictValue cookie_a;
  cookie_a.Set("name", "cookie_a");
  cookie_a.Set("value", "value_a");
  cookie_a.Set("url", embedded_test_server()->GetURL("a.test", "/").spec());
  cookies_list.Append(std::move(cookie_a));
  base::DictValue cookie_b;
  cookie_b.Set("name", "cookie_b");
  cookie_b.Set("value", "value_b");
  cookie_b.Set("url", embedded_test_server()->GetURL("b.test", "/").spec());
  cookies_list.Append(std::move(cookie_b));
  set_cookies_params.Set("cookies", std::move(cookies_list));
  SendCommandSync("Network.setCookies", std::move(set_cookies_params));
  EXPECT_FALSE(error());

  const base::ListValue* cookies =
      SendCommandSync("Storage.getCookies")->FindList("cookies");
  ASSERT_TRUE(cookies);
  EXPECT_EQ(2u, cookies->size());

  SendCommandSync("Storage.clearCookies");
  EXPECT_FALSE(error());

  cookies = SendCommandSync("Storage.getCookies")->FindList("cookies");
  ASSERT_TRUE(cookies);
  EXPECT_TRUE(cookies->empty());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CookiePermissions) {
  SetNotAttachableHosts({"b.test"});
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  std::string cookies_to_set = "/set-cookie?foo=bar";
  GURL url = embedded_test_server()->GetURL("b.test", cookies_to_set);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  url = embedded_test_server()->GetURL("a.test", cookies_to_set);
  EXPECT_TRUE(NavigateToURL(shell(), url));

  Attach();

  // Try to set a cookie on b.test via protocol.
  base::DictValue set_params;
  set_params.Set("name", "proto_cookie");
  set_params.Set("value", "proto_val");
  set_params.Set("domain", "b.test");
  set_params.Set("path", "/");
  SendCommandSync("Network.setCookie", std::move(set_params));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
  EXPECT_EQ(*error()->FindString("message"), "Permission denied");

  // Try to set cookies on b.test via protocol.
  base::DictValue set_cookies_params;
  base::ListValue cookies_list;
  base::DictValue cookie;
  cookie.Set("name", "proto_cookie_2");
  cookie.Set("value", "val");
  cookie.Set("domain", "b.test");
  cookie.Set("path", "/");
  cookies_list.Append(std::move(cookie));
  set_cookies_params.Set("cookies", std::move(cookies_list));
  SendCommandSync("Network.setCookies", std::move(set_cookies_params));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS)));
  EXPECT_EQ(*error()->FindString("message"), "Invalid cookie fields");

  // Try to delete cookie on b.test via protocol.
  base::DictValue del_params;
  del_params.Set("name", "foo");
  del_params.Set("domain", "b.test");
  SendCommandSync("Network.deleteCookies", std::move(del_params));
  EXPECT_FALSE(error());

  Detach();

  // Verify b.test cookie is still there (deleteCookies respected permissions).
  GURL url_b_echo =
      embedded_test_server()->GetURL("b.test", "/echoheader?Cookie");
  EXPECT_TRUE(NavigateToURL(shell(), url_b_echo));
  std::string content =
      EvalJs(shell()->web_contents(), "document.body.innerText")
          .ExtractString();
  EXPECT_THAT(content, testing::HasSubstr("foo=bar"));

  // Clear browser cookies: partition-wide clearing clears all cookies
  // regardless of not_attachable_hosts_.
  Attach();
  SendCommandSync("Network.clearBrowserCookies");
  EXPECT_FALSE(error());
  Detach();

  // Verify b.test cookie is now deleted.
  EXPECT_TRUE(NavigateToURL(shell(), url_b_echo));
  content =
      EvalJs(shell()->web_contents(), "document.body.innerText")
          .ExtractString();
  EXPECT_THAT(content, testing::Not(testing::HasSubstr("foo=bar")));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       ReturnsCookiesOnlyForAttachableUrls) {
  SetNotAttachableHosts({"b.test"});
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());
  std::string cookies_to_set = "/set-cookie?foo=bar";

  GURL url = embedded_test_server()->GetURL("b.test", cookies_to_set);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  url = embedded_test_server()->GetURL("c.test", cookies_to_set);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  url = embedded_test_server()->GetURL(
      "a.test", "/cross_site_iframe_factory.html?a.test(b.test(),c.test())");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  Attach();
  const base::ListValue* storage_cookies =
      SendCommandSync("Storage.getCookies")->FindList("cookies");
  ASSERT_EQ(1ul, storage_cookies->size());
  EXPECT_EQ("foo", *storage_cookies->front().GetDict().FindString("name"));
  EXPECT_EQ("c.test", *storage_cookies->front().GetDict().FindString("domain"));

  const base::ListValue* network_all_cookies =
      SendCommandSync("Network.getAllCookies")->FindList("cookies");
  ASSERT_EQ(1ul, network_all_cookies->size());
  EXPECT_EQ("foo", *network_all_cookies->front().GetDict().FindString("name"));
  EXPECT_EQ("c.test",
            *network_all_cookies->front().GetDict().FindString("domain"));

  const base::ListValue* network_cookies_no_param =
      SendCommandSync("Network.getCookies")->FindList("cookies");
  ASSERT_EQ(1ul, network_cookies_no_param->size());
  EXPECT_EQ("foo",
            *network_cookies_no_param->front().GetDict().FindString("name"));
  EXPECT_EQ("c.test",
            *network_cookies_no_param->front().GetDict().FindString("domain"));

  base::ListValue urls;
  urls.Append(embedded_test_server()
                  ->GetURL("b.com", "/cross_site_iframe_factory.html?b.test()")
                  .spec());
  urls.Append(embedded_test_server()
                  ->GetURL("c.com", "/cross_site_iframe_factory.html?c.test()")
                  .spec());
  base::DictValue params;
  params.Set("urls", std::move(urls));
  const base::ListValue* network_cookies_with_param =
      SendCommandSync("Network.getAllCookies", std::move(params))
          ->FindList("cookies");
  ASSERT_EQ(1ul, network_cookies_with_param->size());
  EXPECT_EQ("foo",
            *network_cookies_with_param->front().GetDict().FindString("name"));
  EXPECT_EQ("c.test", *network_cookies_with_param->front().GetDict().FindString(
                          "domain"));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       AutoAttachToOOPIFAfterNavigationStarted) {
  ASSERT_TRUE(embedded_test_server()->Start());
  IsolateOriginsForTesting(embedded_test_server(), shell()->web_contents(),
                           {"b.com"});
  GURL a_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), a_url));
  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());

  // Create iframe and start navigation.
  GURL b_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  TestNavigationManager navigation_manager(shell()->web_contents(), b_url);
  EXPECT_TRUE(ExecJs(
      main_frame, JsReplace("const iframe = document.createElement('iframe');\n"
                            "iframe.src = $1;\n"
                            "document.body.appendChild(iframe);\n",
                            b_url)));
  // Pause subframe navigation.
  EXPECT_TRUE(navigation_manager.WaitForRequestStart());

  // Attach to DevTools after subframe starts navigating (but before it
  // finishes).
  Attach();

  DevToolsAgentHostImpl* main_frame_agent =
      RenderFrameDevToolsAgentHost::GetFor(main_frame);
  EXPECT_NE(main_frame_agent, nullptr);

  // Start auto-attach.
  base::DictValue command_params;
  command_params = base::DictValue();
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  // Child frame should be created at this point, but isn't an OOPIF yet, so
  // shouldn't have its own DevToolsAgentHost yet.
  FrameTreeNode* child = main_frame->child_at(0);
  EXPECT_NE(child, nullptr);
  EXPECT_EQ(RenderFrameDevToolsAgentHost::GetFor(child), main_frame_agent);

  // Resume navigation.
  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());

  // Target for OOPIF should get attached.
  auto notification = WaitForNotification("Target.attachedToTarget", true);
  EXPECT_NE(RenderFrameDevToolsAgentHost::GetFor(child), main_frame_agent);
  EXPECT_THAT(notification.FindBool("waitingForDebugger"),
              testing::Optional(false));
}

class DevToolsProtocolDeviceEmulationTest : public DevToolsProtocolTest {
 public:
  ~DevToolsProtocolDeviceEmulationTest() override {}

  void EmulateDeviceSize(gfx::Size size) {
    base::DictValue params;
    params.Set("width", size.width());
    params.Set("height", size.height());
    params.Set("deviceScaleFactor", 0);
    params.Set("mobile", false);
    SendCommandSync("Emulation.setDeviceMetricsOverride", std::move(params));
  }

  void EmulateDeviceScaleFactor(float device_scale_factor) {
    base::DictValue params;
    params.Set("width", 0);
    params.Set("height", 0);
    params.Set("deviceScaleFactor", device_scale_factor);
    params.Set("mobile", false);
    SendCommandSync("Emulation.setDeviceMetricsOverride", std::move(params));
  }

  gfx::Size GetViewSize() {
    return shell()
        ->web_contents()
        ->GetPrimaryMainFrame()
        ->GetView()
        ->GetViewBounds()
        .size();
  }

  gfx::Size GetLayoutViewportSize() {
    return gfx::Size(
        EvalJs(shell()->web_contents(), "window.innerWidth").ExtractInt(),
        EvalJs(shell()->web_contents(), "window.innerHeight").ExtractInt());
  }
};

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(DevToolsProtocolDeviceEmulationTest,
                       AndroidLayoutViewportUsesDeviceSize) {
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), GURL("data:text/html,<!doctype html><body></body>"), 1);
  Attach();

  const gfx::Size original_size = GetLayoutViewportSize();
  const gfx::Size first_size(250, 300);
  const gfx::Size second_size(320, 480);

  EmulateDeviceSize(first_size);
  EXPECT_EQ(first_size, GetLayoutViewportSize());

  EmulateDeviceScaleFactor(2.0f);
  EXPECT_NEAR(2.0,
              EvalJs(shell()->web_contents(), "window.devicePixelRatio")
                  .ExtractDouble(),
              0.000001);
  // With no explicit width or height, changing only the DPR must restore the
  // native Android layout viewport rather than retaining the previous size.
  EXPECT_EQ(original_size.width(), GetLayoutViewportSize().width());

  EmulateDeviceSize(second_size);
  EXPECT_EQ(second_size, GetLayoutViewportSize());

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
  // Android browser controls can change the available height while this test
  // runs. The layout viewport width is stable and verifies that the native
  // mobile viewport behavior was restored.
  EXPECT_EQ(original_size.width(), GetLayoutViewportSize().width());
}
#endif  // BUILDFLAG(IS_ANDROID)

// Setting frame size (through RWHV) is not supported on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DeviceSize DISABLED_DeviceSize
#else
#define MAYBE_DeviceSize DeviceSize
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolDeviceEmulationTest, MAYBE_DeviceSize) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url1 =
      embedded_test_server()->GetURL("A.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);
  Attach();

  const gfx::Size original_size = GetViewSize();
  const gfx::Size emulated_size_1 =
      gfx::Size(original_size.width() - 50, original_size.height() - 50);
  const gfx::Size emulated_size_2 =
      gfx::Size(original_size.width() - 100, original_size.height() - 100);

  EmulateDeviceSize(emulated_size_1);
  EXPECT_EQ(emulated_size_1, GetViewSize());

  EmulateDeviceSize(emulated_size_2);
  EXPECT_EQ(emulated_size_2, GetViewSize());

  GURL test_url2 =
      embedded_test_server()->GetURL("B.com", "/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url2, 1);
  EXPECT_EQ(emulated_size_2, GetViewSize());

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
  EXPECT_EQ(original_size, GetViewSize());
}

// Setting frame size (through RWHV) is not supported on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_RenderKillDoesNotCrashBrowser \
  DISABLED_RenderKillDoesNotCrashBrowser
#else
#define MAYBE_RenderKillDoesNotCrashBrowser RenderKillDoesNotCrashBrowser
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolDeviceEmulationTest,
                       MAYBE_RenderKillDoesNotCrashBrowser) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  EmulateDeviceSize(gfx::Size(200, 200));

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    NavigateToURLBlockUntilNavigationsComplete(
        shell(), GURL(blink::kChromeUICrashURL), 1);
  }

  SendCommandSync("Emulation.clearDeviceMetricsOverride");
  // Should not crash at this point.
}

class DevToolsProtocolDeviceEmulationPrerenderTest
    : public DevToolsProtocolDeviceEmulationTest {
 public:
  DevToolsProtocolDeviceEmulationPrerenderTest()
      : prerender_helper_(base::BindRepeating(
            &DevToolsProtocolDeviceEmulationPrerenderTest::GetWebContents,
            base::Unretained(this))) {}
  ~DevToolsProtocolDeviceEmulationPrerenderTest() override = default;

  void SetUpOnMainThread() override {
    DevToolsProtocolDeviceEmulationTest::SetUpOnMainThread();
    prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
  }

  // WebContentsDelegate overrides.
  PreloadingEligibility IsPrerender2Supported(
      WebContents& web_contents,
      PreloadingTriggerType trigger_type) override {
    return PreloadingEligibility::kEligible;
  }

  WebContents* GetWebContents() const { return shell()->web_contents(); }

  std::string AttachToTabTargetAndGetSessionId() {
    AttachToTabTarget(shell()->web_contents());
    shell()->web_contents()->SetDelegate(this);

    {
      base::DictValue params;
      params.Set("discover", true);
      SendCommandSync("Target.setDiscoverTargets", std::move(params));
    }

    std::string frame_target_id;
    for (int targetCount = 1; true; targetCount++) {
      base::DictValue result;
      result = WaitForNotification("Target.targetCreated", true);
      if (*result.FindStringByDottedPath("targetInfo.type") == "page") {
        frame_target_id =
            std::string(*result.FindStringByDottedPath("targetInfo.targetId"));
        break;
      }
      CHECK_LT(targetCount, 2);
    }

    {
      base::DictValue params;
      params.Set("targetId", frame_target_id);
      params.Set("flatten", true);
      const base::DictValue* result =
          SendCommandSync("Target.attachToTarget", std::move(params));
      CHECK(result);
      std::string session_id(*result->FindString("sessionId"));
      CHECK(session_id != "");
      return session_id;
    }
  }

 protected:
  test::PrerenderTestHelper prerender_helper_;
};

// Setting frame size (through RWHV) is not supported on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DeviceSize DISABLED_DeviceSize
#else
#define MAYBE_DeviceSize DeviceSize
#endif
IN_PROC_BROWSER_TEST_F(DevToolsProtocolDeviceEmulationPrerenderTest,
                       DevicePostureOverrideDuringPrerenderActivation) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  std::string session_id = AttachToTabTargetAndGetSessionId();

  // Set device posture override.
  {
    base::DictValue posture;
    posture.Set("type", "folded");
    base::DictValue params;
    params.Set("devicePosture", std::move(posture));
    SendSessionCommand("Emulation.setDevicePostureOverride", std::move(params),
                       session_id, true);
  }

  // Start a prerender.
  GURL prerender_url =
      embedded_test_server()->GetURL("/devtools/navigation.html?prerender");
  prerender_helper_.AddPrerender(prerender_url);

  // Activate the prerendered page. This should not crash when detaching the
  // previous session's handlers.
  prerender_helper_.NavigatePrimaryPage(prerender_url);

  SendSessionCommand("Emulation.clearDevicePostureOverride", base::DictValue(),
                     session_id, true);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolDeviceEmulationPrerenderTest,
                       MAYBE_DeviceSize) {
  SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  std::string session_id = AttachToTabTargetAndGetSessionId();

  const gfx::Size original_size = GetViewSize();
  const gfx::Size emulated_size =
      gfx::Size(original_size.width() - 50, original_size.height() - 50);

  {
    const gfx::Size size = emulated_size;
    base::DictValue params;
    params.Set("width", size.width());
    params.Set("height", size.height());
    params.Set("deviceScaleFactor", 0);
    params.Set("mobile", false);
    SendSessionCommand("Emulation.setDeviceMetricsOverride", std::move(params),
                       session_id, true);
  }
  EXPECT_EQ(emulated_size, GetViewSize());

  // Start a prerender and ensure frame size isn't changed.
  GURL prerender_url =
      embedded_test_server()->GetURL("/devtools/navigation.html?prerender");
  prerender_helper_.AddPrerender(prerender_url);
  EXPECT_EQ(emulated_size, GetViewSize());

  // Activate the prerendered page and ensure frame size isn't changed.
  prerender_helper_.NavigatePrimaryPage(prerender_url);
  EXPECT_EQ(emulated_size, GetViewSize());

  SendSessionCommand("Emulation.clearDeviceMetricsOverride", base::DictValue(),
                     session_id, true);
  EXPECT_EQ(original_size, GetViewSize());
}

class DevToolsProtocolTouchTest : public DevToolsProtocolTest {
 public:
  ~DevToolsProtocolTouchTest() override {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        switches::kTouchEventFeatureDetection,
        switches::kTouchEventFeatureDetectionDisabled);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTouchTest, EnableTouch) {
  base::DictValue params;

  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url1 =
      embedded_test_server()->GetURL("A.com", "/devtools/enable_touch.html");
  GURL test_url2 =
      embedded_test_server()->GetURL("B.com", "/devtools/enable_touch.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url1, 1);
  Attach();

  params = base::DictValue();
  SendCommandSync("Page.enable", std::move(params));

  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "checkProtos(false)"));

  params = base::DictValue();
  params.Set("enabled", true);
  SendCommandSync("Emulation.setTouchEmulationEnabled", std::move(params));
  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "checkProtos(false)"));

  params = base::DictValue();
  params.Set("url", test_url2.spec());
  SendCommandAsync("Page.navigate", std::move(params));
  WaitForNotification("Page.frameStoppedLoading");
  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "checkProtos(true)"));

  params = base::DictValue();
  params.Set("enabled", false);
  SendCommandSync("Emulation.setTouchEmulationEnabled", std::move(params));
  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "checkProtos(true)"));

  params = base::DictValue();
  SendCommandAsync("Page.reload", std::move(params));
  WaitForNotification("Page.frameStoppedLoading");
  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "checkProtos(false)"));
}

class DevToolsProtocolBackForwardCacheTest : public DevToolsProtocolTest {
 public:
  DevToolsProtocolBackForwardCacheTest() {
    feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            /*ignore_outstanding_network_request=*/false),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }
  ~DevToolsProtocolBackForwardCacheTest() override = default;

  // content::WebContentsDelegate:
  bool IsBackForwardCacheSupported(
      content::WebContents& web_contents) override {
    return true;
  }

  std::string Evaluate(const std::string& script,
                       const base::Location& location) {
    base::DictValue params;
    params.Set("expression", script);
    SendCommandSync("Runtime.evaluate", std::move(params));
    const std::string* result_value =
        result()->FindStringByDottedPath("result.value");
    DCHECK(result_value) << "Valued to evaluate " << script << " from "
                         << location.ToString();
    return *result_value;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// This test checks that the DevTools continue to work when the page is stored
// in and restored from back-forward cache. In particular:
// - that the session continues to be attached and the navigations are handled
// correctly.
// - when the old page is stored in the cache, the messages are still handled by
// the new page.
// - when the page is restored from the cache, it continues to handle protocol
// messages.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolBackForwardCacheTest, Basic) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a(embedded_test_server()->GetURL("a.com", "/title1.html"));
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));

  // 1) Navigate to A and inject some state.
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  EXPECT_TRUE(ExecJs(shell(), "var state = 'page1'"));

  // 2) Attach DevTools session.
  Attach();

  // 3) Extract the state via the DevTools protocol.
  EXPECT_EQ("page1", Evaluate("state", FROM_HERE));

  // 3) Navigate to B and inject some different state.
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  EXPECT_TRUE(ExecJs(shell(), "var state = 'page2'"));

  // 4) Ensure that the DevTools protocol commands are handled by the new page
  // (even though the old page is alive and is stored in the back-forward
  // cache).
  EXPECT_EQ("page2", Evaluate("state", FROM_HERE));

  // 5) Go back.
  shell()->web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // 6) Ensure that the page has been restored from the cache and responds to
  // the DevTools commands.
  EXPECT_EQ("page1", Evaluate("state", FROM_HERE));
}

// Download tests are flaky on Android: https://crbug.com/7546
#if !BUILDFLAG(IS_ANDROID)
namespace {

static DownloadManagerImpl* DownloadManagerForShell(Shell* shell) {
  // We're in a content_browsertest; we know that the DownloadManager
  // is a DownloadManagerImpl.
  return static_cast<DownloadManagerImpl*>(
      shell->web_contents()->GetBrowserContext()->GetDownloadManager());
}

static void RemoveShellDelegate(Shell* shell) {
  content::ShellDownloadManagerDelegate* shell_delegate =
      static_cast<content::ShellDownloadManagerDelegate*>(
          DownloadManagerForShell(shell)->GetDelegate());
  shell_delegate->SetDownloadManager(nullptr);
  DownloadManagerForShell(shell)->SetDelegate(nullptr);
}

class CountingDownloadFile : public download::DownloadFileImpl {
 public:
  CountingDownloadFile(
      std::unique_ptr<download::DownloadSaveInfo> save_info,
      const base::FilePath& default_downloads_directory,
      std::unique_ptr<download::InputStream> stream,
      uint32_t download_id,
      base::WeakPtr<download::DownloadDestinationObserver> observer)
      : download::DownloadFileImpl(std::move(save_info),
                                   default_downloads_directory,
                                   std::move(stream),
                                   download_id,
                                   observer) {}

  ~CountingDownloadFile() override {
    DCHECK(download::GetDownloadTaskRunner()->RunsTasksInCurrentSequence());
    active_files_--;
  }

  void Initialize(
      InitializeCallback callback,
      CancelRequestCallback cancel_request_callback,
      const download::DownloadItem::ReceivedSlices& received_slices) override {
    DCHECK(download::GetDownloadTaskRunner()->RunsTasksInCurrentSequence());
    active_files_++;
    download::DownloadFileImpl::Initialize(std::move(callback),
                                           std::move(cancel_request_callback),
                                           received_slices);
  }

  static void GetNumberActiveFiles(int* result) {
    DCHECK(download::GetDownloadTaskRunner()->RunsTasksInCurrentSequence());
    *result = active_files_;
  }

  // Can be called on any thread, and will block (running message loop)
  // until data is returned.
  static int GetNumberActiveFilesFromFileThread() {
    int result = -1;
    base::RunLoop run_loop;
    download::GetDownloadTaskRunner()->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(&CountingDownloadFile::GetNumberActiveFiles, &result),
        run_loop.QuitWhenIdleClosure());
    run_loop.Run();
    DCHECK_NE(-1, result);
    return result;
  }

 private:
  static int active_files_;
};

int CountingDownloadFile::active_files_ = 0;

class CountingDownloadFileFactory : public download::DownloadFileFactory {
 public:
  CountingDownloadFileFactory() {}
  ~CountingDownloadFileFactory() override {}

  // DownloadFileFactory interface.
  download::DownloadFile* CreateFile(
      std::unique_ptr<download::DownloadSaveInfo> save_info,
      const base::FilePath& default_downloads_directory,
      std::unique_ptr<download::InputStream> stream,
      uint32_t download_id,
      const base::FilePath& duplicate_download_file_path,
      base::WeakPtr<download::DownloadDestinationObserver> observer) override {
    return new CountingDownloadFile(std::move(save_info),
                                    default_downloads_directory,
                                    std::move(stream), download_id, observer);
  }
};

// Get the next created download.
class DownloadCreateObserver : DownloadManager::Observer {
 public:
  explicit DownloadCreateObserver(DownloadManager* manager)
      : manager_(manager), item_(nullptr), received_item_response_(false) {
    manager_->AddObserver(this);
  }

  ~DownloadCreateObserver() override {
    if (manager_)
      manager_->RemoveObserver(this);
    manager_ = nullptr;
  }

  void ManagerGoingDown(DownloadManager* manager) override {
    DCHECK_EQ(manager_, manager);
    manager_->RemoveObserver(this);
    manager_ = nullptr;
  }

  void OnDownloadCreated(DownloadManager* manager,
                         download::DownloadItem* download) override {
    received_item_response_ = true;

    if (!item_)
      item_ = download;

    if (completion_closure_)
      std::move(completion_closure_).Run();
  }

  void OnDownloadDropped(DownloadManager* manager) override {
    received_item_response_ = true;

    item_ = nullptr;
    if (completion_closure_)
      std::move(completion_closure_).Run();
  }

  download::DownloadItem* WaitForFinished() {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    if (!received_item_response_) {
      base::RunLoop run_loop;
      completion_closure_ = run_loop.QuitClosure();
      run_loop.Run();
    }
    return item_;
  }

 private:
  raw_ptr<DownloadManager> manager_;
  raw_ptr<download::DownloadItem> item_;
  bool received_item_response_;
  base::OnceClosure completion_closure_;
};

bool IsDownloadInState(download::DownloadItem::DownloadState state,
                       download::DownloadItem* item) {
  return item->GetState() == state;
}

class DevToolsDownloadContentTest : public DevToolsProtocolTest {
 protected:
  void SetUpOnMainThread() override {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(downloads_directory_.CreateUniqueTempDir());

    // Set shell default download manager to test proxy reset behavior.
    test_delegate_ = std::make_unique<ShellDownloadManagerDelegate>();
    test_delegate_->SetDownloadBehaviorForTesting(
        downloads_directory_.GetPath());
    DownloadManager* manager = DownloadManagerForShell(shell());
    manager->GetDelegate()->Shutdown();
    manager->SetDelegate(test_delegate_.get());
    test_delegate_->SetDownloadManager(manager);

    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &content::SlowDownloadHttpResponse::HandleSlowDownloadRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void SetDownloadBehavior(const std::string& behavior) {
    base::DictValue params;
    params.Set("behavior", behavior);
    SendCommandSync("Page.setDownloadBehavior", std::move(params));

    EXPECT_GE(received_responses_count(), 1);
  }

  void SetDownloadBehavior(const std::string& behavior,
                           const std::string& download_path) {
    base::DictValue params;
    params.Set("behavior", behavior);
    params.Set("downloadPath", download_path);
    SendCommandSync("Page.setDownloadBehavior", std::move(params));

    EXPECT_GE(received_responses_count(), 1);
  }

  // Create a DownloadTestObserverTerminal that will wait for the
  // specified number of downloads to finish.
  DownloadTestObserver* CreateWaiter(Shell* shell, int num_downloads) {
    DownloadManager* download_manager = DownloadManagerForShell(shell);
    return new DownloadTestObserverTerminal(
        download_manager, num_downloads,
        DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);
  }

  // Note: Cannot be used with other alternative DownloadFileFactorys
  void SetupEnsureNoPendingDownloads() {
    DownloadManagerForShell(shell())->SetDownloadFileFactoryForTesting(
        std::unique_ptr<download::DownloadFileFactory>(
            new CountingDownloadFileFactory()));
  }

  void WaitForCompletion(download::DownloadItem* download) {
    DownloadUpdatedObserver(
        download, base::BindRepeating(&IsDownloadInState,
                                      download::DownloadItem::COMPLETE))
        .WaitForEvent();
  }

  bool EnsureNoPendingDownloads() {
    return CountingDownloadFile::GetNumberActiveFilesFromFileThread() == 0;
  }

  // Checks that |path| is has |file_size| bytes, and matches the |value|
  // string.
  bool VerifyFile(const base::FilePath& path,
                  const std::string& value,
                  const int64_t file_size) {
    std::string file_contents;

    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      bool read = base::ReadFileToString(path, &file_contents);
      EXPECT_TRUE(read) << "Failed reading file: " << path.value() << std::endl;
      if (!read)
        return false;  // Couldn't read the file.
    }

    // Note: we don't handle really large files (more than size_t can hold)
    // so we will fail in that case.
    size_t expected_size = static_cast<size_t>(file_size);

    // Check the size.
    EXPECT_EQ(expected_size, file_contents.size());
    if (expected_size != file_contents.size())
      return false;

    // Check the contents.
    EXPECT_EQ(value, file_contents);
    if (UNSAFE_TODO(
            memcmp(file_contents.c_str(), value.c_str(), expected_size)) != 0) {
      return false;
    }

    return true;
  }

  // Start a download and return the item.
  download::DownloadItem* StartDownloadAndReturnItem(Shell* shell, GURL url) {
    std::unique_ptr<DownloadCreateObserver> observer(
        new DownloadCreateObserver(DownloadManagerForShell(shell)));
    shell->LoadURL(url);
    return observer->WaitForFinished();
  }

 private:
  // Location of the downloads directory for these tests
  base::ScopedTempDir downloads_directory_;
  std::unique_ptr<ShellDownloadManagerDelegate> test_delegate_;
};

}  // namespace

// Check that downloading a single file works.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, SingleDownload) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  std::string download_path =
      temp_dir.GetPath().AppendASCII("download").AsUTF8Unsafe();

  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  SetDownloadBehavior("allow", download_path);
  // Create a download, wait until it's started, and confirm
  // we're in the expected state.
  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL("/download/download-test.lib"));
  ASSERT_EQ(download::DownloadItem::IN_PROGRESS, download->GetState());
  WaitForCompletion(download);
  ASSERT_EQ(download::DownloadItem::COMPLETE, download->GetState());
}

// Check that downloads can be cancelled gracefully.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, DownloadCancelled) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  SetDownloadBehavior("allow", "download");
  // Create a download, wait until it's started, and confirm
  // we're in the expected state.
  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL(
                   content::SlowDownloadHttpResponse::kUnknownSizeUrl));
  ASSERT_EQ(download::DownloadItem::IN_PROGRESS, download->GetState());

  // Cancel the download and wait for download system quiesce.
  download->Cancel(true);
  DownloadTestFlushObserver flush_observer(DownloadManagerForShell(shell()));
  flush_observer.WaitForFlush();

  // Get the important info from other threads and check it.
  EXPECT_TRUE(EnsureNoPendingDownloads());
}

// Check that denying downloads works.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, DeniedDownload) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  SetDownloadBehavior("deny");
  // Create a download, wait and confirm it was cancelled.
  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL("/download/download-test.lib"));
  DownloadTestFlushObserver flush_observer(DownloadManagerForShell(shell()));
  flush_observer.WaitForFlush();
  EXPECT_TRUE(EnsureNoPendingDownloads());
  ASSERT_EQ(download::DownloadItem::CANCELLED, download->GetState());
}

// A stale DevTools session must not reset a newer session's download path when
// it detaches from the same browser context.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest,
                       OlderSessionDetachPreservesNewerAllowPath) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath older_download_path =
      temp_dir.GetPath().AppendASCII("older");
  const base::FilePath newer_download_path =
      temp_dir.GetPath().AppendASCII("newer");
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);

  TestDevToolsProtocolClient older_client;
  older_client.AttachToBrowserTarget();
  base::DictValue older_params;
  older_params.Set("behavior", "allow");
  older_params.Set("downloadPath", older_download_path.AsUTF8Unsafe());
  EXPECT_TRUE(older_client.SendCommandSync("Browser.setDownloadBehavior",
                                           std::move(older_params)));

  TestDevToolsProtocolClient newer_client;
  newer_client.AttachToBrowserTarget();
  base::DictValue newer_params;
  newer_params.Set("behavior", "allow");
  newer_params.Set("downloadPath", newer_download_path.AsUTF8Unsafe());
  EXPECT_TRUE(newer_client.SendCommandSync("Browser.setDownloadBehavior",
                                           std::move(newer_params)));

  older_client.DetachProtocolClient();

  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL("/download/download-test.lib"));
  WaitForCompletion(download);
  EXPECT_EQ(newer_download_path.AppendASCII("download-test.lib"),
            download->GetTargetFilePath());
  EXPECT_FALSE(
      base::PathExists(older_download_path.AppendASCII("download-test.lib")));
  EXPECT_TRUE(base::PathExists(download->GetTargetFilePath()));
  EXPECT_TRUE(EnsureNoPendingDownloads());

  newer_client.DetachProtocolClient();
}

// Detaching the current owner restores the default behavior instead of
// reviving an older session's override.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest,
                       CurrentSessionDetachRestoresDefaultBehavior) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);

  TestDevToolsProtocolClient older_client;
  older_client.AttachToBrowserTarget();
  base::DictValue params;
  params.Set("behavior", "deny");
  EXPECT_TRUE(older_client.SendCommandSync("Browser.setDownloadBehavior",
                                           params.Clone()));

  TestDevToolsProtocolClient newer_client;
  newer_client.AttachToBrowserTarget();
  EXPECT_TRUE(newer_client.SendCommandSync("Browser.setDownloadBehavior",
                                           std::move(params)));

  newer_client.DetachProtocolClient();

  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL(
                   content::SlowDownloadHttpResponse::kUnknownSizeUrl));
  EXPECT_EQ(download::DownloadItem::IN_PROGRESS, download->GetState());
  download->Cancel(true);
  DownloadTestFlushObserver flush_observer(DownloadManagerForShell(shell()));
  flush_observer.WaitForFlush();
  EXPECT_TRUE(EnsureNoPendingDownloads());

  older_client.DetachProtocolClient();
}

// Check that defaulting downloads works as expected.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, DefaultDownload) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  SetDownloadBehavior("default");
  // Create a download, wait until it's started, and confirm
  // we're in the expected state.
  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL(
                   content::SlowDownloadHttpResponse::kUnknownSizeUrl));
  ASSERT_EQ(download::DownloadItem::IN_PROGRESS, download->GetState());

  // Cancel the download and wait for download system quiesce.
  download->Cancel(true);
  DownloadTestFlushObserver flush_observer(DownloadManagerForShell(shell()));
  flush_observer.WaitForFlush();

  // Get the important info from other threads and check it.
  EXPECT_TRUE(EnsureNoPendingDownloads());
}

// Check that defaulting downloads cancels when there's no proxy
// download delegate.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, DefaultDownloadHeadless) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  RemoveShellDelegate(shell());

  SetDownloadBehavior("default");
  // Create a download, wait and confirm it was cancelled.
  download::DownloadItem* download = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL("/download/download-test.lib"));
  DownloadTestFlushObserver flush_observer(DownloadManagerForShell(shell()));
  flush_observer.WaitForFlush();
  EXPECT_TRUE(EnsureNoPendingDownloads());
  ASSERT_EQ(download::DownloadItem::CANCELLED, download->GetState());
}

// Check that defaulting downloads cancels when there's no proxy
// download delegate.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest,
                       SetDownloadBehaviorAccessChecks) {
  SetMayWriteLocalFiles(false);
  Attach();
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  base::DictValue params;
  params.Set("behavior", "allow");
  params.Set("downloadPath",
             temp_dir.GetPath().AppendASCII("download").AsUTF8Unsafe());

  SendCommandSync("Page.setDownloadBehavior", params.Clone());
  ASSERT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"), "Not allowed");
  Detach();
  SetMayWriteLocalFiles(true);
  Attach();
  SendCommandSync("Page.setDownloadBehavior", std::move(params));
  EXPECT_FALSE(error());
}

class DevToolsProtocolFileChooserTest : public DevToolsProtocolTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsProtocolTest::SetUpCommandLine(command_line);
    // `content_shell` has no `FileSystemAccessPermissionContext`, so write
    // grants for `showSaveFilePicker()` require this switch.
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }

 protected:
  class FileChooserTestClient : public TestDevToolsProtocolClient {
   public:
    using TestDevToolsProtocolClient::error;
    using TestDevToolsProtocolClient::WaitForNotification;
  };

  static const base::DictValue* SetInterceptFileChooserForClient(
      TestDevToolsProtocolClient& client,
      bool enabled,
      std::optional<std::string_view> mode = std::nullopt,
      std::optional<bool> cancel = std::nullopt) {
    base::DictValue params;
    params.Set("enabled", enabled);
    if (mode.has_value()) {
      params.Set("mode", *mode);
    }
    if (cancel.has_value()) {
      params.Set("cancel", *cancel);
    }
    return client.SendCommandSync("Page.setInterceptFileChooserDialog",
                                  std::move(params));
  }

  const base::DictValue* SetInterceptFileChooser(
      bool enabled,
      std::optional<std::string_view> mode = std::nullopt,
      std::optional<bool> cancel = std::nullopt) {
    return SetInterceptFileChooserForClient(*this, enabled, mode, cancel);
  }

  static void TriggerFileInput(Shell* shell, std::string_view result_var) {
    ExecuteScriptAsync(
        shell, base::StrCat({"window.", result_var, R"JS( = new Promise(r => {
          const input = document.createElement('input');
          input.type = 'file';
          input.addEventListener('change', () => {
            r('change:' + Array.from(input.files, f => f.name).join(','));
          });
          input.addEventListener('cancel', () => r('cancel'));
          document.body.appendChild(input);
          input.click();
        });)JS"}));
  }

  void AcceptNextFileChooser(const base::FilePath& path,
                             std::string_view expected_type) {
    base::DictValue notification =
        WaitForNotification("Page.fileChooserOpened");
    EXPECT_THAT(notification.FindStr("type"),
                testing::Optional(testing::Eq(expected_type)));
    const std::optional<std::string_view> request_id =
        notification.FindStr("requestId");
    ASSERT_TRUE(request_id);

    base::DictValue params;
    params.Set("requestId", *request_id);
    params.Set("action", "accept");
    base::ListValue paths;
    paths.Append(path.AsUTF8Unsafe());
    params.Set("paths", std::move(paths));
    ASSERT_TRUE(SendCommandSync("Page.handleFileChooser", std::move(params)));
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       SetInterceptFileChooserDialogInBrowserAccessChecks) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);

  for (const auto [may_read, may_write] :
       {std::pair{false, false}, std::pair{false, true}, std::pair{true, false},
        std::pair{true, true}}) {
    const bool expect_allowed = may_read && may_write;
    SetMayReadLocalFiles(may_read);
    SetMayWriteLocalFiles(may_write);
    Attach();

    SetInterceptFileChooser(/*enabled=*/true, "handle");
    if (expect_allowed) {
      EXPECT_FALSE(error());
    } else {
      ASSERT_TRUE(error());
      EXPECT_THAT(error()->FindStr("message"),
                  testing::Optional(testing::Eq("Not allowed")));
    }

    // `mode: "cancel"` never accesses local files and stays allowed regardless
    // of permissions so clients such as `chrome.debugger` can migrate off
    // deprecated `cancel`.
    EXPECT_TRUE(SetInterceptFileChooser(/*enabled=*/true, "cancel"));

    // Specifying both `cancel` and `mode`, or an unknown `mode`, is rejected.
    EXPECT_FALSE(
        SetInterceptFileChooser(/*enabled=*/true, "handle", /*cancel=*/true));
    ASSERT_TRUE(error());
    EXPECT_THAT(error()->FindStr("message"),
                testing::Optional(
                    testing::Eq("Cannot specify both 'cancel' and 'mode'")));
    EXPECT_FALSE(SetInterceptFileChooser(/*enabled=*/true, "bogus"));
    ASSERT_TRUE(error());
    EXPECT_THAT(error()->FindStr("message"),
                testing::Optional(
                    testing::Eq("Invalid mode: must be 'handle' or 'cancel'")));

    base::DictValue handle_params;
    handle_params.Set("requestId", "unknown");
    handle_params.Set("action", "cancel");
    SendCommandSync("Page.handleFileChooser", std::move(handle_params));
    ASSERT_TRUE(error());
    EXPECT_THAT(error()->FindStr("message"),
                testing::Optional(testing::Eq(
                    expect_allowed ? "No file chooser dialog is open"
                                   : "Not allowed")));

    // Legacy Blink-side interception remains allowed regardless of permissions.
    EXPECT_TRUE(SetInterceptFileChooser(/*enabled=*/true));
    Detach();
  }
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       HandleFileChooserAcceptsSaveFilePicker) {
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(
      temp_dir.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath save_path = temp_dir.GetPath().AppendASCII("saved.txt");
  ASSERT_TRUE(base::WriteFile(save_path, "Long initial content"));

  Attach();
  ASSERT_TRUE(SetInterceptFileChooser(/*enabled=*/true, "handle"));
  ExecuteScriptAsync(shell(),
                     "window.saveHandle = window.showSaveFilePicker();");
  AcceptNextFileChooser(save_path, "saveFile");

  EXPECT_EQ("saved.txt", EvalJs(shell(), R"JS(
    (async () => {
      const handle = await window.saveHandle;
      const writable = await handle.createWritable();
      await writable.write('saved');
      await writable.close();
      return handle.name;
    })()
  )JS"));
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(save_path, &contents));
  EXPECT_EQ("saved", contents);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       HandleFileChooserWebkitDirectoryRemovesSymlinks) {
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath outside_file =
      temp_dir.GetPath().AppendASCII("outside.txt");
  const base::FilePath upload_dir = temp_dir.GetPath().AppendASCII("upload");
  ASSERT_TRUE(base::WriteFile(outside_file, "secret"));
  ASSERT_TRUE(base::CreateDirectory(upload_dir));
  ASSERT_TRUE(base::WriteFile(upload_dir.AppendASCII("real.txt"), "real"));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_file,
                                       upload_dir.AppendASCII("link.txt")));

  Attach();
  ASSERT_TRUE(SetInterceptFileChooser(/*enabled=*/true, "handle"));
  ExecuteScriptAsync(shell(), R"JS(
    window.dirResult = new Promise(resolve => {
      const input = document.createElement('input');
      input.type = 'file';
      input.webkitdirectory = true;
      input.addEventListener('change', () => {
        resolve(Array.from(input.files, f => f.name).sort().join(','));
      });
      document.body.appendChild(input);
      input.click();
    });
  )JS");
  AcceptNextFileChooser(upload_dir, "directory");

  EXPECT_EQ("real.txt", EvalJs(shell(), "window.dirResult"));
}
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       SetInterceptFileChooserDialogMultiSessionModeConflict) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);

  FileChooserTestClient client1;
  FileChooserTestClient client2;
  client1.AttachToWebContents(shell()->web_contents());
  client2.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_clients(base::BindLambdaForTesting([&] {
    client1.DetachProtocolClient();
    client2.DetachProtocolClient();
  }));

  // Legacy + legacy across sessions remains allowed.
  EXPECT_TRUE(SetInterceptFileChooserForClient(client1, /*enabled=*/true));
  EXPECT_TRUE(SetInterceptFileChooserForClient(client2, /*enabled=*/true));

  // Switching client1 to mode="handle" fails while client2 is in legacy mode.
  EXPECT_FALSE(
      SetInterceptFileChooserForClient(client1, /*enabled=*/true, "handle"));
  ASSERT_TRUE(client1.error());

  // Once client2 disables legacy mode, client1 can switch in-place.
  EXPECT_TRUE(SetInterceptFileChooserForClient(client2, /*enabled=*/false));
  EXPECT_TRUE(
      SetInterceptFileChooserForClient(client1, /*enabled=*/true, "handle"));

  // Legacy mode on client2 fails while client1 has mode enabled.
  EXPECT_FALSE(SetInterceptFileChooserForClient(client2, /*enabled=*/true));
  ASSERT_TRUE(client2.error());

  // Browser mode across multiple sessions is allowed.
  EXPECT_TRUE(
      SetInterceptFileChooserForClient(client2, /*enabled=*/true, "handle"));

  // Once client1 disables, client2 can switch back to legacy mode in-place.
  EXPECT_TRUE(SetInterceptFileChooserForClient(client1, /*enabled=*/false));
  EXPECT_TRUE(SetInterceptFileChooserForClient(client2, /*enabled=*/true));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       HandleFileChooserBroadcastsAcrossSessions) {
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(
      temp_dir.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("hello.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "hello"));

  FileChooserTestClient client1;
  FileChooserTestClient client2;
  client1.AttachToWebContents(shell()->web_contents());
  client2.AttachToWebContents(shell()->web_contents());
  bool client1_attached = true;
  base::ScopedClosureRunner detach_clients(base::BindLambdaForTesting([&] {
    if (client1_attached) {
      client1.DetachProtocolClient();
    }
    client2.DetachProtocolClient();
  }));

  ASSERT_TRUE(
      SetInterceptFileChooserForClient(client1, /*enabled=*/true, "handle"));
  ASSERT_TRUE(
      SetInterceptFileChooserForClient(client2, /*enabled=*/true, "handle"));

  // 1. Both sessions receive the event; the first response wins.
  TriggerFileInput(shell(), "res1");
  base::DictValue notif1 =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  base::DictValue notif2 =
      client2.WaitForNotification("Page.fileChooserOpened", true);
  const std::optional<std::string_view> req1 = notif1.FindStr("requestId");
  const std::optional<std::string_view> req2 = notif2.FindStr("requestId");
  ASSERT_TRUE(req1 && req2);
  EXPECT_EQ(*req1, *req2);

  base::DictValue accept_params;
  accept_params.Set("requestId", *req1);
  accept_params.Set("action", "accept");
  base::ListValue paths;
  paths.Append(file_path.AsUTF8Unsafe());
  accept_params.Set("paths", std::move(paths));
  ASSERT_TRUE(
      client1.SendCommandSync("Page.handleFileChooser", accept_params.Clone()));
  EXPECT_EQ("change:hello.txt", EvalJs(shell(), "window.res1"));

  base::DictValue cancel_params;
  cancel_params.Set("requestId", *req2);
  cancel_params.Set("action", "cancel");
  EXPECT_FALSE(client2.SendCommandSync("Page.handleFileChooser",
                                       std::move(cancel_params)));
  ASSERT_TRUE(client2.error());
  EXPECT_THAT(client2.error()->FindStr("message"),
              testing::Optional(testing::Eq("No file chooser dialog is open")));

  // 2. Disconnecting one session leaves the chooser open for the remaining one.
  TriggerFileInput(shell(), "res2");
  base::DictValue notif1_b =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  base::DictValue notif2_b =
      client2.WaitForNotification("Page.fileChooserOpened", true);
  const std::optional<std::string_view> req2_b = notif2_b.FindStr("requestId");
  ASSERT_TRUE(req2_b);

  client1.DetachProtocolClient();
  client1_attached = false;

  accept_params.Set("requestId", *req2_b);
  ASSERT_TRUE(client2.SendCommandSync("Page.handleFileChooser",
                                      std::move(accept_params)));
  EXPECT_EQ("change:hello.txt", EvalJs(shell(), "window.res2"));

  // 3. If any session uses mode="cancel", the chooser is canceled immediately
  // and both sessions receive Page.fileChooserOpened without requestId.
  client1.AttachToWebContents(shell()->web_contents());
  client1_attached = true;
  ASSERT_TRUE(
      SetInterceptFileChooserForClient(client1, /*enabled=*/true, "cancel"));
  TriggerFileInput(shell(), "res3");
  base::DictValue notif1_c =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  base::DictValue notif2_c =
      client2.WaitForNotification("Page.fileChooserOpened", true);
  EXPECT_FALSE(notif1_c.FindStr("requestId"));
  EXPECT_FALSE(notif2_c.FindStr("requestId"));
  EXPECT_EQ("cancel", EvalJs(shell(), "window.res3"));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       HandleFileChooserSecondPickerCancelsEarlierPending) {
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(
      temp_dir.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("second.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "second"));

  FileChooserTestClient client1;
  FileChooserTestClient client2;
  client1.AttachToWebContents(shell()->web_contents());
  client2.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_clients(base::BindLambdaForTesting([&] {
    client1.DetachProtocolClient();
    client2.DetachProtocolClient();
  }));

  auto start_open_picker = [&](std::string_view result_var) {
    ExecuteScriptAsync(
        shell(), base::StrCat({"window.", result_var, R"JS( = (async () => {
          try {
            const [h] = await window.showOpenFilePicker();
            return 'ok:' + h.name;
          } catch (e) {
            return 'err:' + e.name;
          }
        })();)JS"}));
  };

  // 1. Opening an <input type="file"> chooser while an FSA picker is pending
  // cancels the earlier FSA picker and transfers control to the new chooser.
  ASSERT_TRUE(
      SetInterceptFileChooserForClient(client1, /*enabled=*/true, "handle"));
  start_open_picker("picker1");
  base::DictValue notif1 =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  const std::optional<std::string_view> req1 = notif1.FindStr("requestId");
  ASSERT_TRUE(req1);

  TriggerFileInput(shell(), "input1");
  base::DictValue notif2 =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  const std::optional<std::string_view> req2 = notif2.FindStr("requestId");
  ASSERT_TRUE(req2);
  EXPECT_NE(*req1, *req2);
  EXPECT_EQ("err:AbortError", EvalJs(shell(), "window.picker1"));

  base::DictValue accept_params;
  accept_params.Set("requestId", *req2);
  accept_params.Set("action", "accept");
  base::ListValue paths;
  paths.Append(file_path.AsUTF8Unsafe());
  accept_params.Set("paths", std::move(paths));
  ASSERT_TRUE(client1.SendCommandSync("Page.handleFileChooser",
                                      std::move(accept_params)));
  EXPECT_EQ("change:second.txt", EvalJs(shell(), "window.input1"));

  // 2. When a peer session has mode="cancel" and a second chooser opens, both
  // the earlier pending chooser on client1 and the new chooser are canceled,
  // and client1's pending chooser is cleared.
  start_open_picker("picker2");
  base::DictValue notif3 =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  const std::optional<std::string_view> req3 = notif3.FindStr("requestId");
  ASSERT_TRUE(req3);

  ASSERT_TRUE(
      SetInterceptFileChooserForClient(client2, /*enabled=*/true, "cancel"));
  TriggerFileInput(shell(), "input2");
  base::DictValue notif4_c1 =
      client1.WaitForNotification("Page.fileChooserOpened", true);
  base::DictValue notif4_c2 =
      client2.WaitForNotification("Page.fileChooserOpened", true);
  EXPECT_FALSE(notif4_c1.FindStr("requestId"));
  EXPECT_FALSE(notif4_c2.FindStr("requestId"));
  EXPECT_EQ("err:AbortError", EvalJs(shell(), "window.picker2"));
  EXPECT_EQ("cancel", EvalJs(shell(), "window.input2"));

  base::DictValue stale_params;
  stale_params.Set("requestId", *req3);
  stale_params.Set("action", "cancel");
  EXPECT_FALSE(client1.SendCommandSync("Page.handleFileChooser",
                                       std::move(stale_params)));
  ASSERT_TRUE(client1.error());
  EXPECT_THAT(client1.error()->FindStr("message"),
              testing::Optional(testing::Eq("No file chooser dialog is open")));
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(DevToolsProtocolFileChooserTest,
                       HandleFileChooserInHiddenWebContents) {
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(
      temp_dir.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
  const base::FilePath file_path = temp_dir.GetPath().AppendASCII("hidden.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "hidden content"));

  shell()->web_contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);

  Attach();
  ASSERT_TRUE(SetInterceptFileChooser(/*enabled=*/true, "handle"));

  TriggerFileInput(shell(), "hiddenInputResult");
  AcceptNextFileChooser(file_path, "openFile");
  EXPECT_EQ("change:hidden.txt", EvalJs(shell(), "window.hiddenInputResult"));

#if !BUILDFLAG(IS_ANDROID)
  ExecuteScriptAsync(shell(),
                     "window.hiddenFsaHandle = window.showOpenFilePicker();");
  AcceptNextFileChooser(file_path, "openFile");
  EXPECT_EQ("hidden.txt", EvalJs(shell(), R"JS(
    (async () => {
      const [handle] = await window.hiddenFsaHandle;
      return handle.name;
    })()
  )JS"));
#endif  // !BUILDFLAG(IS_ANDROID)
}

IN_PROC_BROWSER_TEST_F(
    DevToolsProtocolFileChooserTest,
    HandleFileChooserCancelsWhenSubframeEntersPendingDeletion) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL main_url = embedded_test_server()->GetURL("/title1.html");
  const GURL parent_url = embedded_test_server()->GetURL("/title2.html");
  const GURL child_url = embedded_test_server()->GetURL("/title3.html");
  const GURL next_url = embedded_test_server()->GetURL("/empty.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), main_url, 1);

  ASSERT_TRUE(ExecJs(shell(), JsReplace(R"JS(
    new Promise(resolve => {
      const parent = document.createElement('iframe');
      parent.id = 'parent';
      parent.src = $1;
      parent.onload = () => {
        const child = parent.contentDocument.createElement('iframe');
        child.src = $2;
        child.onload = () => resolve(true);
        parent.contentDocument.body.appendChild(child);
      };
      document.body.appendChild(parent);
    });
  )JS",
                                        parent_url, child_url)));

  RenderFrameHost* parent_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(parent_rfh);
  RenderFrameHostWrapper child_rfh(ChildFrameAt(parent_rfh, 0));
  ASSERT_TRUE(child_rfh.get());
  // Also leave `parent_rfh` in pending deletion so its unload timeout does not
  // tear down the subtree (including `child_rfh`) on slow bots.
  LeaveInPendingDeletionState(parent_rfh);
  LeaveInPendingDeletionState(child_rfh.get());

  Attach();
  ASSERT_TRUE(SetInterceptFileChooser(/*enabled=*/true, "handle"));

  ExecuteScriptAsync(child_rfh.get(), R"JS(
    const input = document.createElement('input');
    input.type = 'file';
    document.body.appendChild(input);
    input.click();
  )JS");

  base::DictValue notification = WaitForNotification("Page.fileChooserOpened");
  const std::optional<std::string_view> request_id =
      notification.FindStr("requestId");
  ASSERT_TRUE(request_id);

  // Navigating the ancestor iframe puts `child_rfh` into `kPendingDeletion`
  // without destroying it immediately (due to `LeaveInPendingDeletionState`).
  TestNavigationObserver nav_observer(shell()->web_contents());
  ASSERT_TRUE(ExecJs(
      shell(),
      JsReplace("document.getElementById('parent').src = $1;", next_url)));
  nav_observer.Wait();

  ASSERT_FALSE(child_rfh.IsDestroyed());
  EXPECT_EQ(child_rfh->GetLifecycleState(),
            RenderFrameHost::LifecycleState::kPendingDeletion);

  base::DictValue cancel_params;
  cancel_params.Set("requestId", *request_id);
  cancel_params.Set("action", "cancel");
  EXPECT_FALSE(
      SendCommandSync("Page.handleFileChooser", std::move(cancel_params)));
  ASSERT_TRUE(error());
  EXPECT_THAT(error()->FindStr("message"),
              testing::Optional(testing::Eq("No file chooser dialog is open")));
}

// Flaky on ChromeOS https://crbug.com/860312
// Also flaky on Wndows and other platforms: http://crbug.com/1070302
// Check that downloading multiple (in this case, 2) files does not result in
// corrupted files.
IN_PROC_BROWSER_TEST_F(DevToolsDownloadContentTest, DISABLED_MultiDownload) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  std::string download1_path =
      temp_dir.GetPath().AppendASCII("download1").AsUTF8Unsafe();
  std::string download2_path =
      temp_dir.GetPath().AppendASCII("download2").AsUTF8Unsafe();

  SetupEnsureNoPendingDownloads();
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  SetDownloadBehavior("allow", download1_path);
  // Create a download, wait until it's started, and confirm
  // we're in the expected state.
  download::DownloadItem* download1 = StartDownloadAndReturnItem(
      shell(), embedded_test_server()->GetURL(
                   content::SlowDownloadHttpResponse::kUnknownSizeUrl));
  ASSERT_EQ(download::DownloadItem::IN_PROGRESS, download1->GetState());

  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  SetDownloadBehavior("allow", download2_path);
  // Start the second download and wait until it's done.
  GURL url(embedded_test_server()->GetURL("/download/download-test.lib"));
  download::DownloadItem* download2 = StartDownloadAndReturnItem(shell(), url);
  WaitForCompletion(download2);

  ASSERT_EQ(download::DownloadItem::IN_PROGRESS, download1->GetState());
  ASSERT_EQ(download::DownloadItem::COMPLETE, download2->GetState());

  // Allow the first request to finish.
  std::unique_ptr<DownloadTestObserver> observer2(CreateWaiter(shell(), 1));
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   content::SlowDownloadHttpResponse::kFinishSlowResponseUrl)));
  observer2->WaitForFinished();  // Wait for the third request.
  EXPECT_EQ(
      1u, observer2->NumDownloadsSeenInState(download::DownloadItem::COMPLETE));

  // Get the important info from other threads and check it.
  EXPECT_TRUE(EnsureNoPendingDownloads());

  // The |DownloadItem|s should now be done and have the final file names.
  // Verify that the files have the expected data and size.
  // |file1| should be full of '*'s, and |file2| should be the same as the
  // source file.
  base::FilePath file1(download1->GetTargetFilePath());
  ASSERT_EQ(file1.DirName().MaybeAsASCII(), download1_path);
  size_t file_size1 =
      content::SlowDownloadHttpResponse::kFirstResponsePartSize +
      content::SlowDownloadHttpResponse::kSecondResponsePartSize;
  std::string expected_contents(file_size1, '*');
  ASSERT_TRUE(VerifyFile(file1, expected_contents, file_size1));

  base::FilePath file2(download2->GetTargetFilePath());
  ASSERT_EQ(file2.DirName().MaybeAsASCII(), download2_path);
  ASSERT_TRUE(base::ContentsEqual(
      file2, GetTestFilePath("download", "download-test.lib")));
}
#endif  // !defined(ANDROID)

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, UnsafeOperations) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  base::DictValue params;
  params.Set("url", "http://www.example.com/hello.js");
  params.Set("data", "Tm90aGluZyB0byBzZWUgaGVyZSE=");

  SendCommandSync("Page.addCompilationCache", params.Clone());
  EXPECT_TRUE(result());
  Detach();
  SetAllowUnsafeOperations(false);
  Attach();
  SendCommandSync("Page.addCompilationCache", params.Clone());
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, TracingWithPerfettoConfig) {
  base::trace_event::TraceConfig chrome_config;
  perfetto::TraceConfig perfetto_config;
  std::string perfetto_config_encoded;

  chrome_config = base::trace_event::TraceConfig();
  perfetto_config =
      tracing::GetDefaultPerfettoConfig(chrome_config,
                                        /*privacy_filtering_enabled=*/false,
                                        /*convert_to_legacy_json=*/false);
  perfetto_config_encoded =
      base::Base64Encode(perfetto_config.SerializeAsString());

  base::DictValue params;
  params.Set("perfettoConfig", perfetto_config_encoded);
  params.Set("transferMode", "ReturnAsStream");

  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  EXPECT_TRUE(SendCommandSync("Tracing.start", std::move(params)));
  EXPECT_TRUE(SendCommandSync("Tracing.end"));

  WaitForNotification("Tracing.tracingComplete", true);
}

namespace {

constexpr char kFlushTestDataSourceName[] = "org.chromium.devtools_flush_test";
constexpr char kFlushTestMarker[] = "devtools_flush_test_marker";

// A data source that only writes data when it is flushed, like the native heap
// profiler data source.
class FlushTestDataSource : public perfetto::DataSource<FlushTestDataSource> {
 public:
  struct State {
    base::Lock lock;
    int flush_count GUARDED_BY(lock) = 0;
    bool stopped GUARDED_BY(lock) = false;
    base::OnceClosure on_start GUARDED_BY(lock);
  };

  static State& state() {
    static base::NoDestructor<State> state;
    return *state;
  }

  void OnStart(const StartArgs&) override {
    base::OnceClosure on_start;
    {
      base::AutoLock lock(state().lock);
      on_start = std::move(state().on_start);
    }
    if (on_start) {
      std::move(on_start).Run();
    }
  }

  void OnFlush(const FlushArgs&) override {
    {
      base::AutoLock lock(state().lock);
      ++state().flush_count;
    }
    Trace([](TraceContext ctx) {
      ctx.NewTracePacket()->set_for_testing()->set_str(kFlushTestMarker);
      ctx.Flush();
    });
  }

  void OnStop(const StopArgs&) override {
    base::AutoLock lock(state().lock);
    state().stopped = true;
  }
};

}  // namespace

class DevToolsTracingFlushTest : public DevToolsProtocolTest {
 protected:
  void SetUpOnMainThread() override {
    DevToolsProtocolTest::SetUpOnMainThread();
    // Each browser test runs in its own process, so this registers the data
    // source exactly once per process.
    perfetto::DataSourceDescriptor dsd;
    dsd.set_name(kFlushTestDataSourceName);
    ASSERT_TRUE(FlushTestDataSource::Register(dsd));
  }

  // Returns a config that traces the flush test data source.
  static perfetto::TraceConfig GetTraceConfig() {
    perfetto::TraceConfig perfetto_config;
    perfetto_config.add_buffers()->set_size_kb(1024);
    perfetto_config.add_data_sources()->mutable_config()->set_name(
        kFlushTestDataSourceName);
    // Also enable track_event, which the tracing service uses to determine the
    // processes it waits for before acking the start of tracing.
    perfetto_config.add_data_sources()->mutable_config()->set_name(
        "track_event");
    return perfetto_config;
  }

  // Starts tracing over CDP and waits for the flush test data source to start.
  void StartTracing(
      const perfetto::TraceConfig& perfetto_config = GetTraceConfig()) {
    base::DictValue params;
    params.Set("perfettoConfig",
               base::Base64Encode(perfetto_config.SerializeAsString()));
    params.Set("transferMode", "ReturnAsStream");

    base::RunLoop wait_for_start;
    {
      base::AutoLock lock(FlushTestDataSource::state().lock);
      FlushTestDataSource::state().on_start = wait_for_start.QuitClosure();
    }
    ASSERT_TRUE(SendCommandSync("Tracing.start", std::move(params)));
    wait_for_start.Run();
  }

  // Ends tracing over CDP and returns the (proto) trace data.
  std::string EndTracingAndReadTrace() {
    EXPECT_TRUE(SendCommandSync("Tracing.end"));
    base::DictValue complete =
        WaitForNotification("Tracing.tracingComplete", true);
    std::optional<std::string_view> stream_handle = complete.FindStr("stream");
    if (!stream_handle) {
      ADD_FAILURE() << "Missing stream handle in Tracing.tracingComplete";
      return std::string();
    }
    return ReadStream(*stream_handle);
  }

  // Reads the IO stream with the given handle until EOF.
  std::string ReadStream(std::string_view stream_handle) {
    std::string trace;
    bool eof = false;
    while (!eof) {
      base::DictValue read_params;
      read_params.Set("handle", stream_handle);
      const base::DictValue* response =
          SendCommandSync("IO.read", std::move(read_params));
      if (!response) {
        ADD_FAILURE() << "IO.read failed";
        break;
      }
      if (std::optional<std::string_view> data = response->FindStr("data")) {
        if (response->FindBool("base64Encoded").value_or(false)) {
          std::string decoded;
          EXPECT_TRUE(base::Base64Decode(*data, &decoded));
          trace += decoded;
        } else {
          trace += *data;
        }
      }
      eof = response->FindBool("eof").value_or(false);
    }
    return trace;
  }

  static size_t CountFlushTestMarkers(std::string_view trace) {
    size_t count = 0;
    for (size_t pos = trace.find(kFlushTestMarker);
         pos != std::string_view::npos;
         pos = trace.find(kFlushTestMarker, pos + 1)) {
      ++count;
    }
    return count;
  }

  // Clones the active tracing session over CDP and returns the (proto) trace
  // data of the clone.
  std::string CloneAndReadTrace() {
    const base::DictValue* result = SendCommandSync("Tracing.clone");
    if (!result) {
      ADD_FAILURE() << "Tracing.clone failed";
      return std::string();
    }
    std::optional<std::string_view> stream_handle = result->FindStr("stream");
    if (!stream_handle) {
      ADD_FAILURE() << "Missing stream handle in Tracing.clone result";
      return std::string();
    }
    // Copy the handle, as reading the stream replaces |result|.
    return ReadStream(std::string(*stream_handle));
  }

  static int GetFlushCount() {
    base::AutoLock lock(FlushTestDataSource::state().lock);
    return FlushTestDataSource::state().flush_count;
  }

  static bool WasStopped() {
    base::AutoLock lock(FlushTestDataSource::state().lock);
    return FlushTestDataSource::state().stopped;
  }
};

// Tracing.clone returns a snapshot of the active session, which includes data
// emitted by data sources when they're flushed for the clone, without stopping
// the session.
IN_PROC_BROWSER_TEST_F(DevToolsTracingFlushTest,
                       TracingCloneSnapshotsWithoutStopping) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  StartTracing();

  std::string first_clone = CloneAndReadTrace();
  EXPECT_EQ(1, GetFlushCount());
  EXPECT_EQ(1u, CountFlushTestMarkers(first_clone));
  EXPECT_FALSE(WasStopped());

  // The data flushed for the first clone remains in the session's buffer.
  std::string second_clone = CloneAndReadTrace();
  EXPECT_EQ(2, GetFlushCount());
  EXPECT_EQ(2u, CountFlushTestMarkers(second_clone));
  EXPECT_FALSE(WasStopped());

  std::string trace = EndTracingAndReadTrace();
  EXPECT_EQ(2, GetFlushCount());
  EXPECT_EQ(2u, CountFlushTestMarkers(trace));
}

// Tracing.clone works when the config specifies an empty unique session name.
IN_PROC_BROWSER_TEST_F(DevToolsTracingFlushTest,
                       TracingCloneWithEmptyUniqueSessionName) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  perfetto::TraceConfig perfetto_config = GetTraceConfig();
  perfetto_config.set_unique_session_name("");
  StartTracing(perfetto_config);

  std::string clone = CloneAndReadTrace();
  EXPECT_EQ(1u, CountFlushTestMarkers(clone));

  EndTracingAndReadTrace();
}

// Tracing.flush flushes data sources into the active session's buffer, so that
// multiple snapshots end up in one trace.
IN_PROC_BROWSER_TEST_F(DevToolsTracingFlushTest,
                       TracingFlushIntoActiveSession) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  StartTracing();

  for (int i = 1; i <= 3; ++i) {
    const base::DictValue* result = SendCommandSync("Tracing.flush");
    ASSERT_TRUE(result);
    EXPECT_THAT(result->FindBool("success"), testing::Optional(true));
    EXPECT_EQ(i, GetFlushCount());
  }
  EXPECT_FALSE(WasStopped());

  std::string trace = EndTracingAndReadTrace();
  EXPECT_EQ(3, GetFlushCount());
  EXPECT_EQ(3u, CountFlushTestMarkers(trace));
}

IN_PROC_BROWSER_TEST_F(DevToolsTracingFlushTest,
                       TracingCloneAndFlushRequireActiveSession) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  EXPECT_FALSE(SendCommandSync("Tracing.clone"));
  EXPECT_THAT(error()->FindStr("message"),
              testing::Optional(std::string_view("Tracing is not started")));
  EXPECT_FALSE(SendCommandSync("Tracing.flush"));
  EXPECT_THAT(error()->FindStr("message"),
              testing::Optional(std::string_view("Tracing is not started")));

  StartTracing();
  EXPECT_TRUE(SendCommandSync("Tracing.end"));
  // Tracing is being stopped until Tracing.tracingComplete.
  EXPECT_FALSE(SendCommandSync("Tracing.flush"));
  EXPECT_FALSE(SendCommandSync("Tracing.clone"));
  EXPECT_FALSE(SendCommandSync("Tracing.end"));
  WaitForNotification("Tracing.tracingComplete", true);
  // Neither the rejected commands nor Tracing.end flushed.
  EXPECT_EQ(0, GetFlushCount());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       TracingMemoryDumpRequiresTrustedClient) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);

  SetIsTrusted(false);
  Attach();

  // Starting with a perfettoConfig containing only memory dump data sources
  // should fail for an untrusted client because the disallowed data sources
  // are stripped.
  perfetto::TraceConfig memory_only_perfetto_config;
  memory_only_perfetto_config.add_buffers()->set_size_kb(1024);
  memory_only_perfetto_config.add_data_sources()->mutable_config()->set_name(
      tracing::kMemoryInstrumentationDataSourceName);
  memory_only_perfetto_config.add_data_sources()->mutable_config()->set_name(
      tracing::kNativeHeapProfilerSourceName);
  base::DictValue perfetto_start_params;
  perfetto_start_params.Set(
      "perfettoConfig",
      base::Base64Encode(memory_only_perfetto_config.SerializeAsString()));
  perfetto_start_params.Set("transferMode", "ReturnAsStream");
  EXPECT_FALSE(
      SendCommandSync("Tracing.start", std::move(perfetto_start_params)));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS)));

  base::DictValue trace_config;
  base::ListValue categories;
  categories.Append("disabled-by-default-memory-infra");
  trace_config.Set("includedCategories", std::move(categories));
  base::DictValue start_params;
  start_params.Set("traceConfig", std::move(trace_config));
  start_params.Set("transferMode", "ReturnAsStream");
  EXPECT_TRUE(SendCommandSync("Tracing.start", start_params.Clone()));

  ASSERT_FALSE(SendCommandSync("Tracing.requestMemoryDump"));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
  EXPECT_EQ(*error()->FindString("message"), "Not allowed");

  EXPECT_TRUE(SendCommandSync("Tracing.end"));
  WaitForNotification("Tracing.tracingComplete", true);

  Detach();
  SetIsTrusted(true);
  Attach();

  EXPECT_TRUE(SendCommandSync("Tracing.start", std::move(start_params)));
  // Request a "background" dump rather than the default "detailed" dump,
  // because "detailed" dumps require OSMetrics::GetProcessMemoryMaps(), which
  // is not implemented on Fuchsia (https://crbug.com/40720107).
  base::DictValue dump_params;
  dump_params.Set("levelOfDetail", "background");
  const base::DictValue* dump_result =
      SendCommandSync("Tracing.requestMemoryDump", std::move(dump_params));
  ASSERT_TRUE(dump_result);
  EXPECT_THAT(dump_result->FindBool("success"), testing::Optional(true));
  EXPECT_TRUE(SendCommandSync("Tracing.end"));
  WaitForNotification("Tracing.tracingComplete", true);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       TracingBrowserProcessRequiresTrustedClient) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_a = embedded_test_server()->GetURL("a.com", "/title1.html");
  GURL url_b =
      embedded_test_server()->GetURL("b.com", "/title1.html?secret_tab_b");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);

  auto run_trace_and_read_json = [&](bool is_trusted, const GURL& url_b,
                                     Shell** out_shell_b) -> std::string {
    Detach();
    SetIsTrusted(is_trusted);
    Attach();

    base::trace_event::TraceConfig chrome_config(
        "navigation,blink.user_timing," TRACE_DISABLED_BY_DEFAULT(
            "devtools.timeline"),
        "");
    perfetto::TraceConfig perfetto_config =
        tracing::GetDefaultPerfettoConfig(chrome_config,
                                          /*privacy_filtering_enabled=*/false,
                                          /*convert_to_legacy_json=*/true);
    // Attempt to explicitly request the browser process PID in
    // producer_name_filter to verify that untrusted sessions cannot bypass
    // the process filter.
    std::string browser_producer =
        base::StrCat({tracing::kPerfettoProducerNamePrefix,
                      base::NumberToString(static_cast<uint32_t>(
                          base::Process::Current().Pid()))});
    for (auto& ds : *perfetto_config.mutable_data_sources()) {
      *ds.add_producer_name_filter() = browser_producer;
      ds.add_producer_name_regex_filter(".*");
    }

    base::DictValue params;
    params.Set("perfettoConfig",
               base::Base64Encode(perfetto_config.SerializeAsString()));
    params.Set("transferMode", "ReturnAsStream");

    EXPECT_TRUE(SendCommandSync("Tracing.start", std::move(params)));

    // Create a new renderer mid-session to trigger AddProcessToFilter
    Shell* shell_b = CreateBrowser();
    if (out_shell_b) {
      *out_shell_b = shell_b;
    }

    NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);
    NavigateToURLBlockUntilNavigationsComplete(shell_b, url_b, 1);
    EXPECT_TRUE(content::ExecJs(shell(), "performance.mark('mark_a');"));
    EXPECT_TRUE(content::ExecJs(shell_b, "performance.mark('mark_b');"));

    EXPECT_TRUE(SendCommandSync("Tracing.end"));

    base::DictValue complete_notification =
        WaitForNotification("Tracing.tracingComplete", true);
    const std::string* stream_handle_ptr =
        complete_notification.FindString("stream");
    EXPECT_TRUE(stream_handle_ptr);
    std::string stream_handle = stream_handle_ptr ? *stream_handle_ptr : "";

    std::string trace_json;
    bool eof = false;
    while (!eof) {
      base::DictValue read_params;
      read_params.Set("handle", stream_handle);
      const base::DictValue* response =
          SendCommandSync("IO.read", std::move(read_params));
      EXPECT_TRUE(response);
      if (!response) {
        break;
      }
      const std::string* data = response->FindString("data");
      EXPECT_TRUE(data);
      if (data) {
        if (response->FindBool("base64Encoded").value_or(false)) {
          std::string decoded;
          EXPECT_TRUE(base::Base64Decode(*data, &decoded));
          trace_json += decoded;
        } else {
          trace_json += *data;
        }
      }
      eof = response->FindBool("eof").value_or(false);
    }
    return trace_json;
  };

  Shell* shell_b_untrusted = nullptr;
  std::string untrusted_trace =
      run_trace_and_read_json(/*is_trusted=*/false, url_b, &shell_b_untrusted);
  EXPECT_THAT(untrusted_trace, testing::HasSubstr("mark_a"));
  EXPECT_THAT(untrusted_trace, testing::Not(testing::HasSubstr("mark_b")));
  EXPECT_THAT(untrusted_trace,
              testing::Not(testing::HasSubstr("secret_tab_b")));
  EXPECT_THAT(untrusted_trace,
              testing::Not(testing::HasSubstr("TracingStartedInBrowser")));
  EXPECT_THAT(untrusted_trace,
              testing::Not(testing::HasSubstr("FrameCommittedInBrowser")));
  if (shell_b_untrusted) {
    shell_b_untrusted->Close();
  }

  GURL url_b2 =
      embedded_test_server()->GetURL("b.com", "/title2.html?secret_tab_b2");
  Shell* shell_b_trusted = nullptr;
  std::string trusted_trace =
      run_trace_and_read_json(/*is_trusted=*/true, url_b2, &shell_b_trusted);
  EXPECT_THAT(trusted_trace, testing::HasSubstr("mark_a"));
  EXPECT_THAT(trusted_trace, testing::HasSubstr("secret_tab_b2"));
  EXPECT_THAT(trusted_trace, testing::HasSubstr("TracingStartedInBrowser"));
  EXPECT_THAT(trusted_trace, testing::HasSubstr("FrameCommittedInBrowser"));
  if (shell_b_trusted) {
    shell_b_trusted->Close();
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, TracingPerfettoSiteIsolation) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_a = embedded_test_server()->GetURL("a.com", "/title1.html");
  GURL url_b = embedded_test_server()->GetURL("b.com", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url_a, 1);
  Shell* shell_b = CreateBrowser();
  NavigateToURLBlockUntilNavigationsComplete(shell_b, url_b, 1);

  Attach();

  base::trace_event::TraceConfig chrome_config("blink.user_timing", "");
  perfetto::TraceConfig perfetto_config =
      tracing::GetDefaultPerfettoConfig(chrome_config,
                                        /*privacy_filtering_enabled=*/false,
                                        /*convert_to_legacy_json=*/true);

  std::optional<perfetto::DataSourceConfig> track_event_config;
  for (auto& ds : *perfetto_config.mutable_data_sources()) {
    if (ds.config().name() == "track_event") {
      ds.add_producer_name_regex_filter(".*");
      track_event_config = ds.config();
    }
  }

  if (track_event_config) {
    auto* ds2 = perfetto_config.add_data_sources();
    *ds2->mutable_config() = *track_event_config;
    ds2->add_producer_name_regex_filter(".*");
  }

  auto* ds3 = perfetto_config.add_data_sources();
  ds3->mutable_config()->set_name("org.chromium.sampler_profiler");

  std::string perfetto_config_encoded =
      base::Base64Encode(perfetto_config.SerializeAsString());

  base::DictValue params;
  params.Set("perfettoConfig", perfetto_config_encoded);
  params.Set("transferMode", "ReturnAsStream");

  EXPECT_TRUE(SendCommandSync("Tracing.start", std::move(params)));

  EXPECT_TRUE(content::ExecJs(shell(), "performance.mark('mark_a');"));
  EXPECT_TRUE(content::ExecJs(shell_b, "performance.mark('mark_b');"));

  EXPECT_TRUE(SendCommandSync("Tracing.end"));

  base::DictValue complete_notification =
      WaitForNotification("Tracing.tracingComplete", true);
  const std::string* stream_handle_ptr =
      complete_notification.FindString("stream");
  ASSERT_TRUE(stream_handle_ptr);
  std::string stream_handle = *stream_handle_ptr;

  std::string trace_json;
  bool eof = false;
  while (!eof) {
    base::DictValue read_params;
    read_params.Set("handle", stream_handle);
    const base::DictValue* response =
        SendCommandSync("IO.read", std::move(read_params));
    ASSERT_TRUE(response);
    const std::string* data = response->FindString("data");
    ASSERT_TRUE(data);
    std::optional<bool> base64_encoded = response->FindBool("base64Encoded");
    if (base64_encoded.value_or(false)) {
      std::string decoded;
      ASSERT_TRUE(base::Base64Decode(*data, &decoded));
      trace_json += decoded;
    } else {
      trace_json += *data;
    }
    eof = response->FindBool("eof").value_or(false);
  }

  EXPECT_THAT(trace_json, testing::HasSubstr("mark_a"));
  EXPECT_THAT(trace_json, testing::Not(testing::HasSubstr("mark_b")));
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, NavigateToAboutBlankLoaderId) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  base::DictValue params;
  params.Set("url", "about:blank");
  const base::DictValue* result =
      SendCommandSync("Page.navigate", std::move(params));
  EXPECT_THAT(result->FindString("loaderId"),
              testing::Pointee(testing::Not("")));
}

class SystemTracingDevToolsProtocolTest : public DevToolsProtocolTest {
 protected:
  const base::DictValue* StartSystemTrace() {
    perfetto::TraceConfig perfetto_config =
        tracing::GetDefaultPerfettoConfig(base::trace_event::TraceConfig(),
                                          /*privacy_filtering_enabled=*/false,
                                          /*convert_to_legacy_json=*/false);

    std::string perfetto_config_encoded =
        base::Base64Encode(perfetto_config.SerializeAsString());

    base::DictValue params;
    params.Set("perfettoConfig", perfetto_config_encoded);
    params.Set("transferMode", "ReturnAsStream");
    params.Set("tracingBackend", "system");

    NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
    Attach();

    return SendCommandSync("Tracing.start", std::move(params));
  }
};

IN_PROC_BROWSER_TEST_F(SystemTracingDevToolsProtocolTest,
                       StartSystemTracingFailsWhenSystemConsumerDisabled) {
  EXPECT_FALSE(StartSystemTrace());
}

IN_PROC_BROWSER_TEST_F(SystemTracingDevToolsProtocolTest,
                       StartSystemTracingRequiresTrustedClient) {
  SetIsTrusted(false);
  EXPECT_FALSE(StartSystemTrace());
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::SERVER_ERROR)));
  EXPECT_EQ(*error()->FindString("message"),
            "System backend is not allowed for the current client");
}

IN_PROC_BROWSER_TEST_F(
    DevToolsProtocolTest,
    TracingUntrustedClientCannotProvideNonAllowlistedDataSource) {
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  perfetto_config.add_data_sources()->mutable_config()->set_name(
      "linux.ftrace");
  std::string perfetto_config_encoded =
      base::Base64Encode(perfetto_config.SerializeAsString());

  base::DictValue params;
  params.Set("perfettoConfig", perfetto_config_encoded);
  params.Set("transferMode", "ReturnAsStream");
  params.Set("tracingBackend", "auto");

  SetIsTrusted(false);
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  EXPECT_FALSE(SendCommandSync("Tracing.start", std::move(params)));
  EXPECT_THAT(
      error()->FindInt("code"),
      testing::Optional(static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS)));
  EXPECT_EQ(*error()->FindString("message"),
            "Supplied perfettoConfig doesn't have any allowed data sources "
            "specified");
}

#if BUILDFLAG(IS_POSIX)
class PosixSystemTracingDevToolsProtocolTest
    : public SystemTracingDevToolsProtocolTest {
 public:
  PosixSystemTracingDevToolsProtocolTest() {
    feature_list_.InitAndEnableFeature(features::kEnablePerfettoSystemTracing);
    tracing::PerfettoTracedProcess::SetAllowSystemTracingConsumerForTesting(
        true);
    const char* producer_sock = getenv("PERFETTO_PRODUCER_SOCK_NAME");
    saved_producer_sock_name_ = producer_sock ? producer_sock : std::string();
    const char* consumer_sock = getenv("PERFETTO_CONSUMER_SOCK_NAME");
    saved_consumer_sock_name_ = consumer_sock ? consumer_sock : std::string();
  }

  ~PosixSystemTracingDevToolsProtocolTest() override {
    if (!saved_producer_sock_name_.empty()) {
      SetProducerSockEnvName(saved_producer_sock_name_);
    } else {
      EXPECT_EQ(0, unsetenv("PERFETTO_PRODUCER_SOCK_NAME"));
    }
    if (!saved_consumer_sock_name_.empty()) {
      SetConsumerSockEnvName(saved_consumer_sock_name_);
    } else {
      EXPECT_EQ(0, unsetenv("PERFETTO_CONSUMER_SOCK_NAME"));
    }
  }

 protected:
  void SetProducerSockEnvName(const std::string& value) {
    ASSERT_EQ(0, setenv("PERFETTO_PRODUCER_SOCK_NAME", value.c_str(),
                        /*overwrite=*/true));
  }
  void SetConsumerSockEnvName(const std::string& value) {
    ASSERT_EQ(0, setenv("PERFETTO_CONSUMER_SOCK_NAME", value.c_str(),
                        /*overwrite=*/true));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::string saved_producer_sock_name_;
  std::string saved_consumer_sock_name_;
};

class InvalidSystemTracingDevToolsProtocolTest
    : public PosixSystemTracingDevToolsProtocolTest {
 public:
  void SetUp() override {
    // Use a non-existing backend.
    SetProducerSockEnvName("non_existing");
    SetConsumerSockEnvName("non_existing");

    PosixSystemTracingDevToolsProtocolTest::SetUp();
  }
};

// TODO(https://crbug.com/328350104): Fails ASAN builds
#if defined(ADDRESS_SANITIZER)
#define MAYBE_StartTracingFailsWithInvalidSockets \
  DISABLED_StartTracingFailsWithInvalidSockets
#else
#define MAYBE_StartTracingFailsWithInvalidSockets \
  StartTracingFailsWithInvalidSockets
#endif
IN_PROC_BROWSER_TEST_F(InvalidSystemTracingDevToolsProtocolTest,
                       MAYBE_StartTracingFailsWithInvalidSockets) {
  EXPECT_FALSE(StartSystemTrace());
}

class FakeSystemTracingDevToolsProtocolTest
    : public PosixSystemTracingDevToolsProtocolTest {
 public:
  FakeSystemTracingDevToolsProtocolTest()
      : deferred_task_runner_(new base::DeferredSequencedTaskRunner()) {}

  void SetUp() override {
    SetupService();
    PosixSystemTracingDevToolsProtocolTest::SetUp();
  }

  void PreRunTestOnMainThread() override {
    deferred_task_runner_->StartWithTaskRunner(
        base::SequencedTaskRunner::GetCurrentDefault());

    PosixSystemTracingDevToolsProtocolTest::PreRunTestOnMainThread();
  }

 private:
  void SetupService() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    system_service_ = std::make_unique<tracing::MockSystemService>(
        temp_dir_, std::make_unique<base::tracing::PerfettoTaskRunner>(
                       deferred_task_runner_));

    SetProducerSockEnvName(system_service_->producer());
    SetConsumerSockEnvName(system_service_->consumer());
  }

  base::ScopedTempDir temp_dir_;
  scoped_refptr<base::DeferredSequencedTaskRunner> deferred_task_runner_;
  std::unique_ptr<tracing::MockSystemService> system_service_;
};

// No system consumer support on Android to reduce Chrome binary size.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_TracingWithFakeSystemBackend DISABLED_TracingWithFakeSystemBackend
#else
#define MAYBE_TracingWithFakeSystemBackend TracingWithFakeSystemBackend
#endif
IN_PROC_BROWSER_TEST_F(FakeSystemTracingDevToolsProtocolTest,
                       MAYBE_TracingWithFakeSystemBackend) {
  EXPECT_TRUE(StartSystemTrace());
  EXPECT_TRUE(SendCommandSync("Tracing.end"));
  WaitForNotification("Tracing.tracingComplete", true);
}

class FakeSystemTracingForbiddenDevToolsProtocolTest
    : public PosixSystemTracingDevToolsProtocolTest {
 public:
  void SetUp() override {
    tracing::PerfettoTracedProcess::SetAllowSystemTracingConsumerForTesting(
        false);
    PosixSystemTracingDevToolsProtocolTest::SetUp();
  }
};

// No system consumer support on Android to reduce Chrome binary size.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_SystemConsumerForbidden DISABLED_SystemConsumerForbidden
#else
#define MAYBE_SystemConsumerForbidden SystemConsumerForbidden
#endif
IN_PROC_BROWSER_TEST_F(FakeSystemTracingForbiddenDevToolsProtocolTest,
                       MAYBE_SystemConsumerForbidden) {
  EXPECT_FALSE(StartSystemTrace());
}
#endif  // BUILDFLAG(IS_POSIX)

class NetworkResponseProtocolTest : public DevToolsProtocolTest {
 protected:
  base::DictValue FetchAndWaitForResponse(const GURL& url) {
    WebContents* web_contents = shell()->web_contents();
    std::string script = JsReplace("fetch($1).then(r => r.status)", url.spec());
    EvalJsResult status = EvalJs(web_contents, script);
    CHECK_EQ(200, status);

    // Look for the requestId.
    auto matches_url = [](const GURL& url, const base::DictValue& params) {
      const std::string* got_url = params.FindStringByDottedPath("request.url");
      return got_url && *got_url == url.spec();
    };
    base::DictValue request = WaitForMatchingNotification(
        "Network.requestWillBeSent", base::BindRepeating(matches_url, url));
    const std::string* request_id = request.FindString("requestId");
    CHECK(request_id) << "Could not find request ID";

    // Look for the response.
    auto matches_id = [](const std::string& request_id,
                         const base::DictValue& params) {
      const std::string* id = params.FindString("requestId");
      return id && *id == request_id;
    };
    return WaitForMatchingNotification(
        "Network.responseReceived",
        base::BindRepeating(matches_id, *request_id));
  }
};

// Test that the SecurityDetails field of the resource response matches the
// server.
IN_PROC_BROWSER_TEST_F(NetworkResponseProtocolTest, SecurityDetails) {
  // Configure a specific TLS configuration to compare against.
  net::SSLServerConfig server_config;
  server_config.version_min = net::SSL_PROTOCOL_VERSION_TLS1_2;
  server_config.version_max = net::SSL_PROTOCOL_VERSION_TLS1_2;
  // TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256
  server_config.cipher_suite_for_testing = 0xc02b;
  server_config.curves_for_testing = {NID_X25519};
  net::EmbeddedTestServer::ServerCertificateConfig cert_config;
  cert_config.signature_algorithm_for_testing = SSL_SIGN_ECDSA_SECP384R1_SHA384;
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(cert_config, server_config);
  server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(server.Start());

  NavigateToURLBlockUntilNavigationsComplete(shell(),
                                             server.GetURL("/title1.html"), 1);

  Attach();
  SendCommandAsync("Network.enable");

  base::DictValue response =
      FetchAndWaitForResponse(server.GetURL("/empty.html"));

  const std::string* protocol =
      response.FindStringByDottedPath("response.securityDetails.protocol");
  ASSERT_TRUE(protocol);
  EXPECT_EQ("TLS 1.2", *protocol);

  const std::string* key_exchange =
      response.FindStringByDottedPath("response.securityDetails.keyExchange");
  ASSERT_TRUE(key_exchange);
  EXPECT_EQ("ECDHE_ECDSA", *key_exchange);

  const std::string* cipher =
      response.FindStringByDottedPath("response.securityDetails.cipher");
  ASSERT_TRUE(cipher);
  EXPECT_EQ("AES_128_GCM", *cipher);

  // AEAD ciphers should not report a MAC.
  EXPECT_FALSE(response.FindStringByDottedPath("response.securityDetails.mac"));

  const std::string* group = response.FindStringByDottedPath(
      "response.securityDetails.keyExchangeGroup");
  ASSERT_TRUE(group);
  EXPECT_EQ("X25519", *group);

  std::optional<int> sigalg = response.FindIntByDottedPath(
      "response.securityDetails.serverSignatureAlgorithm");
  EXPECT_EQ(SSL_SIGN_ECDSA_SECP384R1_SHA384, sigalg);

  std::optional<bool> ech = response.FindBoolByDottedPath(
      "response.securityDetails.encryptedClientHello");
  EXPECT_EQ(false, ech);

  const std::string* subject =
      response.FindStringByDottedPath("response.securityDetails.subjectName");
  ASSERT_TRUE(subject);
  EXPECT_EQ(server.GetCertificate()->subject().common_name, *subject);

  const std::string* issuer =
      response.FindStringByDottedPath("response.securityDetails.issuer");
  ASSERT_TRUE(issuer);
  EXPECT_EQ(server.GetCertificate()->issuer().common_name, *issuer);

  // The default certificate has a single SAN, 127.0.0.1.
  const base::Value* sans =
      response.FindByDottedPath("response.securityDetails.sanList");
  ASSERT_TRUE(sans);
  ASSERT_EQ(1u, sans->GetList().size());
  EXPECT_EQ(base::Value("127.0.0.1"), sans->GetList()[0]);

  std::optional<double> valid_from =
      response.FindDoubleByDottedPath("response.securityDetails.validFrom");
  EXPECT_EQ(server.GetCertificate()->valid_start().InSecondsFSinceUnixEpoch(),
            valid_from);

  std::optional<double> valid_to =
      response.FindDoubleByDottedPath("response.securityDetails.validTo");
  EXPECT_EQ(server.GetCertificate()->valid_expiry().InSecondsFSinceUnixEpoch(),
            valid_to);
}

// Test SecurityDetails, but with a TLS 1.3 cipher suite, which should not
// report a key exchange component.
IN_PROC_BROWSER_TEST_F(NetworkResponseProtocolTest, SecurityDetailsTLS13) {
  // Configure a specific TLS configuration to compare against.
  net::SSLServerConfig server_config;
  server_config.version_min = net::SSL_PROTOCOL_VERSION_TLS1_3;
  server_config.version_max = net::SSL_PROTOCOL_VERSION_TLS1_3;
  server_config.curves_for_testing = {NID_X25519};
  net::EmbeddedTestServer::ServerCertificateConfig cert_config;
  cert_config.signature_algorithm_for_testing = SSL_SIGN_ECDSA_SECP256R1_SHA256;
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(cert_config, server_config);
  server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(server.Start());

  NavigateToURLBlockUntilNavigationsComplete(shell(),
                                             server.GetURL("/title1.html"), 1);

  Attach();
  SendCommandAsync("Network.enable");

  base::DictValue response =
      FetchAndWaitForResponse(server.GetURL("/empty.html"));

  const std::string* protocol =
      response.FindStringByDottedPath("response.securityDetails.protocol");
  ASSERT_TRUE(protocol);
  EXPECT_EQ("TLS 1.3", *protocol);

  const std::string* key_exchange =
      response.FindStringByDottedPath("response.securityDetails.keyExchange");
  ASSERT_TRUE(key_exchange);
  EXPECT_EQ("", *key_exchange);

  const std::string* cipher =
      response.FindStringByDottedPath("response.securityDetails.cipher");
  ASSERT_TRUE(cipher);
  // Depending on whether the host machine has AES hardware, the server may
  // pick AES-GCM or ChaCha20-Poly1305.
  EXPECT_TRUE(*cipher == "AES_128_GCM" || *cipher == "CHACHA20_POLY1305");

  // AEAD ciphers should not report a MAC.
  EXPECT_FALSE(response.FindStringByDottedPath("response.securityDetails.mac"));

  const std::string* group = response.FindStringByDottedPath(
      "response.securityDetails.keyExchangeGroup");
  ASSERT_TRUE(group);
  EXPECT_EQ("X25519", *group);

  std::optional<int> sigalg = response.FindIntByDottedPath(
      "response.securityDetails.serverSignatureAlgorithm");
  EXPECT_EQ(SSL_SIGN_ECDSA_SECP256R1_SHA256, sigalg);

  std::optional<bool> ech = response.FindBoolByDottedPath(
      "response.securityDetails.encryptedClientHello");
  EXPECT_EQ(false, ech);
}

// Test SecurityDetails, but with a legacy cipher suite, which should report a
// separate MAC component and no group.
IN_PROC_BROWSER_TEST_F(NetworkResponseProtocolTest,
                       SecurityDetailsLegacyCipher) {
  // Configure a specific TLS configuration to compare against.
  net::SSLServerConfig server_config;
  server_config.version_min = net::SSL_PROTOCOL_VERSION_TLS1_2;
  server_config.version_max = net::SSL_PROTOCOL_VERSION_TLS1_2;
  // TLS_RSA_WITH_AES_128_CBC_SHA
  server_config.cipher_suite_for_testing = 0x002f;
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(net::EmbeddedTestServer::ServerCertificate::CERT_OK,
                      server_config);
  server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(server.Start());

  NavigateToURLBlockUntilNavigationsComplete(shell(),
                                             server.GetURL("/title1.html"), 1);

  Attach();
  SendCommandAsync("Network.enable");

  base::DictValue response =
      FetchAndWaitForResponse(server.GetURL("/empty.html"));

  const std::string* key_exchange =
      response.FindStringByDottedPath("response.securityDetails.keyExchange");
  ASSERT_TRUE(key_exchange);
  EXPECT_EQ("RSA", *key_exchange);

  const std::string* cipher =
      response.FindStringByDottedPath("response.securityDetails.cipher");
  ASSERT_TRUE(cipher);
  EXPECT_EQ("AES_128_CBC", *cipher);

  const std::string* mac =
      response.FindStringByDottedPath("response.securityDetails.mac");
  ASSERT_TRUE(mac);
  EXPECT_EQ("HMAC-SHA1", *mac);

  // RSA ciphers should not report a MAC.
  EXPECT_FALSE(response.FindStringByDottedPath(
      "response.securityDetails.keyExchangeGroup"));
}

// Test that complex certificate SAN lists are reported in SecurityDetails.
IN_PROC_BROWSER_TEST_F(NetworkResponseProtocolTest, SecurityDetailsSAN) {
  net::EmbeddedTestServer::ServerCertificateConfig cert_config;
  cert_config.dns_names = {"a.example", "b.example", "*.c.example"};
  cert_config.ip_addresses = {net::IPAddress::IPv4Localhost(),
                              net::IPAddress::IPv6Localhost(),
                              net::IPAddress(1, 2, 3, 4)};
  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(cert_config);
  server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(server.Start());

  NavigateToURLBlockUntilNavigationsComplete(shell(),
                                             server.GetURL("/title1.html"), 1);

  Attach();
  SendCommandAsync("Network.enable");

  base::DictValue response =
      FetchAndWaitForResponse(server.GetURL("/empty.html"));
  const base::Value* sans =
      response.FindByDottedPath("response.securityDetails.sanList");
  ASSERT_TRUE(sans);
  ASSERT_EQ(6u, sans->GetList().size());
  EXPECT_EQ(base::Value("a.example"), sans->GetList()[0]);
  EXPECT_EQ(base::Value("b.example"), sans->GetList()[1]);
  EXPECT_EQ(base::Value("*.c.example"), sans->GetList()[2]);
  EXPECT_EQ(base::Value("127.0.0.1"), sans->GetList()[3]);
  EXPECT_EQ(base::Value("::1"), sans->GetList()[4]);
  EXPECT_EQ(base::Value("1.2.3.4"), sans->GetList()[5]);
}

class NetworkResponseProtocolECHTest : public NetworkResponseProtocolTest {
 public:
  // a.test is covered by `CERT_TEST_NAMES`.
  static constexpr char kHostname[] = "a.test";
  static constexpr char kPublicName[] = "public-name.test";
  static constexpr char kDohServerHostname[] = "doh.test";

  NetworkResponseProtocolECHTest()
      : ech_server_{net::EmbeddedTestServer::TYPE_HTTPS} {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{net::features::kUseDnsHttpsSvcb,
          {{"UseDnsHttpsSvcbEnforceSecureResponse", "true"}}}},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    // Configure `ech_server_` to use ECH.
    net::SSLServerConfig server_config;
    std::vector<uint8_t> ech_config_list;
    server_config.ech_keys = net::MakeTestEchKeys(
        kPublicName, /*max_name_len=*/64, &ech_config_list);
    ASSERT_TRUE(server_config.ech_keys);
    ech_server_.ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ech_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES,
                             server_config);

    ASSERT_TRUE(ech_server_.Start());

    // Start a DoH server, which ensures we use a resolver with HTTPS RR
    // support. Configure it to serve records for `ech_server_`.
    doh_server_.SetHostname(kDohServerHostname);
    url::SchemeHostPort ech_host(GetURL("/"));
    doh_server_.AddAddressRecord(ech_host.host(),
                                 net::IPAddress::IPv4Localhost());
    doh_server_.AddRecord(net::BuildTestHttpsServiceRecord(
        net::dns_util::GetNameForHttpsQuery(ech_host),
        /*priority=*/1, /*service_name=*/ech_host.host(),
        {net::BuildTestHttpsServiceEchConfigParam(ech_config_list)}));
    ASSERT_TRUE(doh_server_.Start());

    // Add a single bootstrapping rule so we can resolve the DoH server.
    host_resolver()->AddRule(kDohServerHostname, "127.0.0.1");

    // Configure the network service to use the test DoH server.
    std::optional<net::DnsOverHttpsConfig> doh_config =
        net::DnsOverHttpsConfig::FromString(doh_server_.GetTemplate());
    ASSERT_TRUE(doh_config.has_value());
    SetTestDohConfig(net::SecureDnsMode::kSecure,
                     std::move(doh_config.value()));
    SetReplaceSystemDnsConfig();
  }

  GURL GetURL(std::string_view path) {
    return ech_server_.GetURL(kHostname, path);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  net::TestDohServer doh_server_;
  net::EmbeddedTestServer ech_server_;
};

// Test SecurityDetails reports when Encrypted ClientHello was negotiated.
// Flaky: https://crbug.com/1521189
IN_PROC_BROWSER_TEST_F(NetworkResponseProtocolECHTest,
                       DISABLED_SecurityDetailsECH) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GetURL("/title1.html"),
                                             1);

  Attach();
  SendCommandAsync("Network.enable");

  base::DictValue response = FetchAndWaitForResponse(GetURL("/empty.html"));
  std::optional<bool> ech = response.FindBoolByDottedPath(
      "response.securityDetails.encryptedClientHello");
  EXPECT_EQ(true, ech);
}

IN_PROC_BROWSER_TEST_F(
    PrerenderDevToolsProtocolTest,
    PrerenderStatusUpdatedReportsFailureWithDisallowedMojoInterface) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kInitialUrl = GetUrl("/empty.html");
  const GURL kPrerenderingUrl = GetUrl("/empty.html?prerender");

  // Navigate to an initial page.
  ASSERT_TRUE(NavigateToURL(shell(), kInitialUrl));

  // Make a prerendered page.
  PrerenderHostId host_id = AddPrerender(kPrerenderingUrl);
  auto* prerender_render_frame_host = GetPrerenderedMainFrameHost(host_id);
  Attach();
  SendCommandSync("Preload.enable");

  // Executing `navigator.getGamepads()` to start binding the GamepadMonitor
  // interface, and this is expected to cause prerender cancellation because
  // the API is disallowed.
  ExecuteScriptAsyncWithoutUserGesture(prerender_render_frame_host,
                                       "navigator.getGamepads()");

  base::DictValue result;
  while (true) {
    result = WaitForNotification("Preload.prerenderStatusUpdated", true);
    if (*result.FindString("status") == "Failure") {
      break;
    }
  }

  EXPECT_THAT(*result.FindString("disallowedMojoInterface"),
              Eq("device.mojom.GamepadMonitor"));
}

IN_PROC_BROWSER_TEST_F(
    PrerenderDevToolsProtocolTest,
    PrerenderStatusUpdatedReportsFailureWithPrerenderMismatchedHeaders) {
  const std::string user_agent_override = "foo";
  ASSERT_TRUE(embedded_test_server()->Start());
  // Navigate to an initial page.
  const GURL initial_url = GetUrl("/empty.html");
  ASSERT_TRUE(NavigateToURL(shell(), initial_url));

  // Enable user agent override for future navigations.
  UserAgentInjector injector(shell()->web_contents(), user_agent_override);

  const GURL prerendering_url = GetUrl("/empty.html?prerender");

  // Start prerendering.
  const PrerenderHostId host_id = AddPrerender(prerendering_url);

  Attach();
  SendCommandSync("Preload.enable");

  RenderFrameHostImpl* prerender_rfh =
      static_cast<RenderFrameHostImpl*>(GetPrerenderedMainFrameHost(host_id));
  EXPECT_EQ(user_agent_override, EvalJs(prerender_rfh, "navigator.userAgent"));

  // Stop overriding user agent from now on.
  injector.set_is_overriding_user_agent(false);

  // Activate the prerendered page.
  test::PrerenderHostObserver host_observer(*web_contents(), host_id);
  NavigatePrimaryPage(prerendering_url);
  host_observer.WaitForDestroyed();

  base::DictValue result;
  while (true) {
    result = WaitForNotification("Preload.prerenderStatusUpdated", true);
    if (*result.FindString("status") == "Failure") {
      break;
    }
  }
  EXPECT_TRUE(result.Find("mismatchedHeaders"));
}

class PrerenderUntilScriptUpgradeDevToolsProtocolTest
    : public PrerenderDevToolsProtocolTest {
 public:
  PrerenderUntilScriptUpgradeDevToolsProtocolTest() {
    feature_list_.InitWithFeatures({blink::features::kPrerenderUntilScript,
                                    features::kPrerenderUntilScriptUpgrade},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    PrerenderUntilScriptUpgradeDevToolsProtocolTest,
    PrerenderStatusUpdatedReportsAndReplaysPrerenderUntilScriptUpgrade) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL initial_url = GetUrl("/empty.html");
  const GURL prerendering_url = GetUrl("/empty.html?prerender");
  ASSERT_TRUE(NavigateToURL(shell(), initial_url));

  // Start a prerender-until-script attempt and remember its host so the test
  // can verify that the upgrade retains it.
  AddPrerenderUntilScriptAsync(prerendering_url);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return HasHostForUrl(prerendering_url); }));
  const PrerenderHostId host_id = test::PrerenderTestHelper::GetHostForUrl(
      *web_contents(), prerendering_url);
  ASSERT_TRUE(host_id);

  Attach();
  SendCommandSync("Preload.enable");

  // Adding a regular prerender candidate upgrades the existing attempt while
  // preserving its original prerender-until-script identity.
  AddPrerenderAsync(prerendering_url);
  base::DictValue result;
  while (true) {
    result = WaitForNotification("Preload.prerenderStatusUpdated", true);
    const std::string* action = result.FindStringByDottedPath("key.action");
    const std::string* effective_action = result.FindString("effectiveAction");
    if (action && effective_action && *action == "PrerenderUntilScript" &&
        *effective_action == "Prerender") {
      break;
    }
  }

  // Wait until the browser processes removal of the original candidate, then
  // verify that only the regular prerender candidate remains.
  {
    SpeculationCandidatesUpdateWaiter candidates_update_waiter(
        web_contents()->GetPrimaryMainFrame());
    ASSERT_TRUE(ExecJs(web_contents(),
                       "document.querySelector('script[type="
                       "\"speculationrules\"]').remove()"));
    const auto& candidates = candidates_update_waiter.Wait();
    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0]->url, prerendering_url);
    EXPECT_EQ(candidates[0]->action,
              blink::mojom::SpeculationAction::kPrerender);
  }

  // The matching candidate group should retain the upgraded runtime host.
  EXPECT_EQ(test::PrerenderTestHelper::GetHostForUrl(*web_contents(),
                                                     prerendering_url),
            host_id);

  // A fresh DevTools client must receive the upgraded attempt from storage,
  // rather than from notifications queued for the original client.
  Detach();
  TestDevToolsProtocolClient late_client;
  late_client.AttachToWebContents(web_contents());
  late_client.SendCommandSync("Preload.enable");
  result =
      late_client.WaitForNotification("Preload.prerenderStatusUpdated", true);
  EXPECT_THAT(result.FindStringByDottedPath("key.action"),
              Pointee(Eq("PrerenderUntilScript")));
  EXPECT_THAT(result.FindString("effectiveAction"), Pointee(Eq("Prerender")));
  late_client.DetachProtocolClient();
}

IN_PROC_BROWSER_TEST_F(PrerenderDevToolsProtocolTest,
                       RenderFrameDevToolsAgentHostCacheEvictionCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kInitialUrl = GetUrl("/empty.html");
  const GURL kPrerenderingUrl = GetUrl("/empty.html?prerender");
  WebContentsImpl* web_contents_impl =
      static_cast<WebContentsImpl*>(web_contents());

  ASSERT_TRUE(NavigateToURL(shell(), kInitialUrl));

  // Attaching a session via a "tab" target is required to opt-in into
  // FTN swapping mode during prerender activation.
  AttachToTabTarget(web_contents_impl);
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  // Stash current RFDTAH for WebContents that is about to be retained
  // by BFCache after prerender navigation and flushed later.
  auto old_host = DevToolsAgentHost::GetOrCreateFor(web_contents_impl);
  RenderFrameDeletedObserver delete_observer(
      web_contents_impl->GetPrimaryMainFrame());

  // Activating a prerender should cause FTN swapping on the RFH and put
  // the old one into the BFCache with frame_tree_node_ == nullptr.
  AddPrerender(kPrerenderingUrl);
  NavigatePrimaryPage(kPrerenderingUrl);

  EXPECT_FALSE(delete_observer.deleted());
  web_contents_impl->GetController().GetBackForwardCache().Flush();
  delete_observer.WaitUntilDeleted();

  // Assure methods on disconnected host are safe to call.
  EXPECT_THAT(old_host->GetTitle(), testing::Eq(""));
}

IN_PROC_BROWSER_TEST_F(PrerenderDevToolsProtocolTest,
                       RenderFrameDevToolsAgentHostPrerenderSwapSubframeCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kInitialUrl = GetUrl("/empty.html");
  const GURL kPrerenderingUrl = GetUrl("/empty.html?prerender");
  WebContentsImpl* web_contents_impl =
      static_cast<WebContentsImpl*>(web_contents());

  ASSERT_TRUE(NavigateToURL(shell(), kInitialUrl));

  // Attaching a session via a "tab" target is required to opt-in into
  // FTN swapping mode during prerender activation.
  AttachToTabTarget(web_contents_impl);
  base::DictValue command_params;
  command_params.Set("autoAttach", true);
  command_params.Set("waitForDebuggerOnStart", false);
  command_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(command_params));

  // Wait for the tab target to auto-attach to the page target.
  std::string page_session_id;
  while (true) {
    base::DictValue notification =
        WaitForNotification("Target.attachedToTarget", true);
    if (*notification.FindStringByDottedPath("targetInfo.type") == "page") {
      page_session_id = *notification.FindString("sessionId");
      break;
    }
  }
  ASSERT_FALSE(page_session_id.empty());

  // Enable auto-attach recursively on the page target to attach to child frame
  // OOPIFs.
  base::DictValue subframe_auto_attach_params;
  subframe_auto_attach_params.Set("autoAttach", true);
  subframe_auto_attach_params.Set("waitForDebuggerOnStart", false);
  subframe_auto_attach_params.Set("flatten", true);
  SendSessionCommand("Target.setAutoAttach",
                     std::move(subframe_auto_attach_params), page_session_id,
                     true);

  // Call setDiscoverTargets on the page target session. This registers it as
  // a DevToolsAgentHostObserver, so that when the subframe attaches or detaches
  // it triggers target info building (GetParentId()), reproducing the crash.
  base::DictValue discover_opts;
  discover_opts.Set("discover", true);
  SendSessionCommand("Target.setDiscoverTargets", std::move(discover_opts),
                     page_session_id, true);

  // Create a cross-site iframe to ensure a subframe DevToolsAgentHost
  // target is created and auto-attached.
  GURL iframe_url = embedded_test_server()->GetURL("b.test", "/empty.html");
  EXPECT_TRUE(content::ExecJs(
      web_contents_impl->GetPrimaryMainFrame(),
      JsReplace("const iframe = document.createElement('iframe');"
                "iframe.src = $1;"
                "document.body.appendChild(iframe);",
                iframe_url)));
  EXPECT_TRUE(content::WaitForLoadStop(web_contents_impl));

  // Activating a prerender should cause FTN swapping on the RFH,
  // which detaches the old page, auto-detaching the subframe inside it,
  // and trigger the bug/crash if parent recreation is attempted.
  AddPrerender(kPrerenderingUrl);
  NavigatePrimaryPage(kPrerenderingUrl);
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, ResponseAfterReload) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("a.test", "/title1.html");

  NavigateToURLBlockUntilNavigationsComplete(shell(), url, 1);

  Attach();

  SendCommandSync("Fetch.enable");
  SendCommandAsync("Page.reload");

  base::DictValue command_params;
  command_params.Set("discover", true);
  SendCommandSync("Target.setDiscoverTargets", std::move(command_params));

  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    WaitForNotification("Target.targetCrashed", true);
  }

  SetProtocolCommandId(42);
  SendCommandAsync("Network.enable");

  SetProtocolCommandId(42);
  SendCommandSync("Page.reload");

  SendCommandAsync("Fetch.disable");
  SendCommandSync("Network.enable");
}



IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, TestRawHeadersWithRedirects) {
  net::EmbeddedTestServer& https_test_server = embedded_https_test_server();
  https_test_server.AddDefaultHandlers();
  https_test_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_test_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(https_test_server.Start());
  ASSERT_TRUE(embedded_test_server()->Start());  // For first redirect.
  // Localhost does not support HSTS, so we must serve from "a.test" instead.
  GURL https_url = https_test_server.GetURL("a.test", "/hello.html");
  base::Time expiry = base::Time::Now() + base::Days(1000);
  bool include_subdomains = false;
  content::StoragePartition* partition = shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition();
  base::RunLoop run_loop;
  partition->GetNetworkContext()->AddHSTS(
      https_url.GetHost(), expiry, include_subdomains, run_loop.QuitClosure());
  run_loop.Run();

  GURL::Replacements replace_scheme;
  replace_scheme.SetSchemeStr("http");
  GURL http_url = https_url.ReplaceComponents(replace_scheme);
  GURL redirect_url =
      embedded_test_server()->GetURL("/server-redirect?" + http_url.spec());

  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();
  SendCommandSync("Network.enable");

  base::DictValue params;
  params.Set("url", redirect_url.spec());
  SendCommandAsync("Page.navigate", std::move(params));

  {
    const base::DictValue orig_request =
        WaitForNotification("Network.requestWillBeSent", true);
    EXPECT_THAT(orig_request.FindStringByDottedPath("request.url"),
                Pointee(redirect_url));
    EXPECT_THAT(orig_request.FindDict("redirectResponse"), testing::IsNull());
  }
  {
    // The first redirect is a real, server-issued redirect:
    // http://127.0.0.1:N/server-redirect?http://a.test:M/hello.html =>
    // http://a.test:M/hello.html

    const base::DictValue redirected_request =
        WaitForNotification("Network.requestWillBeSent", true);
    EXPECT_THAT(redirected_request.FindStringByDottedPath("request.url"),
                Pointee(http_url));
    EXPECT_THAT(redirected_request.FindBool("redirectHasExtraInfo"),
                testing::Optional(true));
    EXPECT_THAT(
        redirected_request.FindIntByDottedPath("redirectResponse.status"),
        testing::Optional(301));
    EXPECT_THAT(redirected_request.FindStringByDottedPath(
                    "redirectResponse.headers.Location"),
                Pointee(http_url.spec()));
  }
  {
    // The second redirect is an interan HSTS redirect:
    // http://a.test:M/hello.html => https://a.test:M/hello.html
    const base::DictValue redirected_request =
        WaitForNotification("Network.requestWillBeSent", true);
    EXPECT_THAT(redirected_request.FindStringByDottedPath("request.url"),
                Pointee(https_url));
    EXPECT_THAT(redirected_request.FindBool("redirectHasExtraInfo"),
                testing::Optional(false));
    EXPECT_THAT(
        redirected_request.FindIntByDottedPath("redirectResponse.status"),
        testing::Optional(307));
    EXPECT_THAT(redirected_request.FindStringByDottedPath(
                    "redirectResponse.headers.Location"),
                Pointee(https_url.spec()));
  }

  // Nothing of interest to check for the request headers, except that the event
  // is there.
  WaitForNotification("Network.requestWillBeSentExtraInfo", true);

  {
    const base::DictValue response_extra_info =
        WaitForNotification("Network.responseReceivedExtraInfo", true);
    EXPECT_THAT(response_extra_info.FindIntByDottedPath("statusCode"),
                testing::Optional(301));
    EXPECT_THAT(response_extra_info.FindStringByDottedPath("headers.Location"),
                Pointee(http_url.spec()));
  }

  // Nothing of interest to check for the request headers, except that the event
  // is there.
  WaitForNotification("Network.requestWillBeSentExtraInfo", true);

  {
    const base::DictValue response_extra_info =
        WaitForNotification("Network.responseReceivedExtraInfo", true);
    EXPECT_THAT(response_extra_info.FindIntByDottedPath("statusCode"),
                testing::Optional(200));
    EXPECT_THAT(response_extra_info.FindStringByDottedPath("headers.Location"),
                testing::IsNull());
  }
  {
    const base::DictValue response_received =
        WaitForNotification("Network.responseReceived", true);
    EXPECT_THAT(response_received.FindBool("hasExtraInfo"),
                testing::Optional(true));
    EXPECT_THAT(response_received.FindIntByDottedPath("response.status"),
                testing::Optional(200));
    EXPECT_THAT(response_received.FindStringByDottedPath("response.statusText"),
                Pointee(std::string("OK")));
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, OpenDevTools_FailWhenUnavailable) {
  AttachToBrowserTarget();

  SendCommandSync("Target.getTargets");
  const base::ListValue* list = result()->FindList("targetInfos");
  EXPECT_EQ(1u, list->size());
  const std::string targetId = *list->front().GetDict().FindString("targetId");

  base::DictValue params;
  params.Set("targetId", targetId);
  SendCommandSync("Target.openDevTools", std::move(params));

  EXPECT_EQ(*error()->FindString("message"),
            "Failed to create DevTools window");
}

// Test for crbug.com/356158096: Verify that compressed request bodies can be
// retrieved via Network.getRequestPostData. The DevTools frontend should be
// able to decompress the body based on the Content-Encoding header.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, CompressedRequestBodyRetrieval) {
  std::string received_body;
  std::string received_content_encoding;

  // Set up a handler that receives POST requests and captures the body.
  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/post" ||
            request.method != net::test_server::METHOD_POST) {
          return nullptr;
        }
        received_body = request.content;
        auto it = request.headers.find("Content-Encoding");
        if (it != request.headers.end()) {
          received_content_encoding = it->second;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/plain");
        response->set_content("OK");
        return response;
      }));
  ASSERT_TRUE(embedded_test_server()->Start());

  // Navigate to a page.
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  // Attach DevTools and enable Network domain.
  Attach();
  SendCommandAsync("Network.enable");

  // Execute JavaScript that sends a gzip-compressed POST request.
  // The payload is {"test":"data"} compressed with gzip.
  const char kScript[] = R"(
    (async () => {
      const payload = JSON.stringify({test: "data"});
      const stream = new Blob([payload]).stream()
          .pipeThrough(new CompressionStream('gzip'));
      const compressed = await new Response(stream).arrayBuffer();

      const response = await fetch('/post', {
        method: 'POST',
        headers: {
          'Content-Encoding': 'gzip',
          'Content-Type': 'application/json'
        },
        body: compressed
      });
      return response.status;
    })();
  )";
  EXPECT_EQ(200, EvalJs(shell()->web_contents(), kScript));

  // Verify the server received the request with Content-Encoding header.
  EXPECT_EQ("gzip", received_content_encoding);
  EXPECT_FALSE(received_body.empty());

  // Wait for Network.requestWillBeSent notification for the POST request.
  auto matches_post = [](const base::DictValue& params) {
    const std::string* url = params.FindStringByDottedPath("request.url");
    const std::string* method = params.FindStringByDottedPath("request.method");
    return url && url->find("/post") != std::string::npos && method &&
           *method == "POST";
  };
  base::DictValue notification = WaitForMatchingNotification(
      "Network.requestWillBeSent", base::BindRepeating(matches_post));

  const std::string* request_id = notification.FindString("requestId");
  ASSERT_TRUE(request_id);

  // Verify Content-Encoding header is present in the request.
  const std::string* content_encoding =
      notification.FindStringByDottedPath("request.headers.Content-Encoding");
  ASSERT_TRUE(content_encoding);

  // Get the post data via Network.getRequestPostData.
  base::DictValue params;
  params.Set("requestId", *request_id);
  const base::DictValue* result =
      SendCommandSync("Network.getRequestPostData", std::move(params));

  // Verify we can retrieve the post data.
  ASSERT_TRUE(result);
  const std::string* post_data = result->FindString("postData");
  ASSERT_TRUE(post_data);
  EXPECT_FALSE(post_data->empty());

  // Check if the data is base64 encoded (binary data like gzip).
  std::optional<bool> base64_encoded = result->FindBool("base64Encoded");
  ASSERT_TRUE(base64_encoded.has_value());

  std::string raw_data;
  if (*base64_encoded) {
    // Decode base64 to get the raw gzip bytes.
    ASSERT_TRUE(base::Base64Decode(*post_data, &raw_data))
        << "Failed to base64 decode post data";
  } else {
    raw_data = *post_data;
  }

  // Decompress the gzip data and verify it matches the original payload.
  // This verifies that:
  // 1. The CDP correctly returns the compressed request body (base64 encoded)
  // 2. The data can be successfully decompressed
  std::string decompressed;
  ASSERT_TRUE(compression::GzipUncompress(raw_data, &decompressed))
      << "Failed to decompress gzip request body - this is the bug that "
         "crbug.com/356158096 fixes";

  // Verify the decompressed content matches the original JSON payload.
  EXPECT_EQ(decompressed, R"({"test":"data"})");
}

class PrefetchActivationBeaconDevToolsProtocolTest
    : public DevToolsProtocolTest {
 public:
  PrefetchActivationBeaconDevToolsProtocolTest() {
    feature_list_.InitAndEnableFeature(features::kPrefetchActivationBeacon);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PrefetchActivationBeaconDevToolsProtocolTest,
                       ActivationBeaconNetworkPanel) {
  base::RunLoop beacon_run_loop;
  bool beacon_seen = false;

  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/prefetch.html") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->AddCustomHeader("on-prefetch-activation", "/beacon");
          response->set_content("<html><body>Prefetched Page</body></html>");
          return response;
        }
        if (request.relative_url == "/beacon") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_MOVED_PERMANENTLY);
          response->AddCustomHeader("Location", "/beacon-redirected");
          return response;
        }
        if (request.relative_url == "/beacon-redirected") {
          beacon_seen = true;
          beacon_run_loop.Quit();
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          return response;
        }
        return nullptr;
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), initial_url, 1);

  Attach();
  SendCommandSync("Network.enable");

  GURL prefetch_url = embedded_test_server()->GetURL("/prefetch.html");
  std::string speculation_rule_script = base::StringPrintf(
      "const script = document.createElement('script');"
      "script.type = 'speculationrules';"
      "script.textContent = JSON.stringify({"
      "  prefetch: [{"
      "    source: 'list',"
      "    urls: ['%s']"
      "  }]"
      "});"
      "document.head.appendChild(script);",
      prefetch_url.spec().c_str());

  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     speculation_rule_script));

  {
    bool prefetch_request_seen = false;
    std::string prefetch_request_id;
    while (!prefetch_request_seen) {
      base::DictValue notification =
          WaitForNotification("Network.requestWillBeSent", true);
      const std::string* url =
          notification.FindStringByDottedPath("request.url");
      if (url && *url == prefetch_url.spec()) {
        const std::string* type = notification.FindString("type");
        EXPECT_EQ(*type, "Prefetch");
        const std::string* req_id = notification.FindString("requestId");
        ASSERT_TRUE(req_id);
        prefetch_request_id = *req_id;
        prefetch_request_seen = true;
      }
    }

    bool prefetch_loading_finished = false;
    while (!prefetch_loading_finished) {
      base::DictValue notification =
          WaitForNotification("Network.loadingFinished", true);
      const std::string* req_id = notification.FindString("requestId");
      if (req_id && *req_id == prefetch_request_id) {
        prefetch_loading_finished = true;
      }
    }
  }

  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     base::StringPrintf("location.href = '%s';",
                                        prefetch_url.spec().c_str())));

  {
    bool beacon_request_seen = false;
    std::string beacon_request_id;
    while (!beacon_request_seen) {
      base::DictValue notification =
          WaitForNotification("Network.requestWillBeSent", true);
      const std::string* url =
          notification.FindStringByDottedPath("request.url");
      GURL expected_beacon_url = embedded_test_server()->GetURL("/beacon");
      if (url && *url == expected_beacon_url.spec()) {
        const std::string* type = notification.FindString("type");
        EXPECT_EQ(*type, "Ping");
        EXPECT_EQ(notification.FindDict("redirectResponse"), nullptr);
        const std::string* req_id = notification.FindString("requestId");
        ASSERT_TRUE(req_id);
        beacon_request_id = *req_id;
        beacon_request_seen = true;
      }
    }

    bool redirected_beacon_request_seen = false;
    while (!redirected_beacon_request_seen) {
      base::DictValue notification =
          WaitForNotification("Network.requestWillBeSent", true);
      const std::string* url =
          notification.FindStringByDottedPath("request.url");
      GURL expected_redirected_url =
          embedded_test_server()->GetURL("/beacon-redirected");
      if (url && *url == expected_redirected_url.spec()) {
        const std::string* type = notification.FindString("type");
        EXPECT_EQ(*type, "Ping");
        EXPECT_EQ(notification.FindIntByDottedPath("redirectResponse.status"),
                  301);
        const std::string* req_id = notification.FindString("requestId");
        ASSERT_TRUE(req_id);
        EXPECT_EQ(*req_id, beacon_request_id);
        redirected_beacon_request_seen = true;
      }
    }

    bool response_received_seen = false;
    while (!response_received_seen) {
      base::DictValue notification =
          WaitForNotification("Network.responseReceived", true);
      const std::string* req_id = notification.FindString("requestId");
      if (req_id && *req_id == beacon_request_id) {
        const std::string* type = notification.FindString("type");
        EXPECT_EQ(*type, "Ping");
        response_received_seen = true;
      }
    }

    bool loading_finished_seen = false;
    while (!loading_finished_seen) {
      base::DictValue notification =
          WaitForNotification("Network.loadingFinished", true);
      const std::string* req_id = notification.FindString("requestId");
      if (req_id && *req_id == beacon_request_id) {
        loading_finished_seen = true;
      }
    }
  }

  beacon_run_loop.Run();
  EXPECT_TRUE(beacon_seen);
}

// Regression test for crbug.com/466134219. This test
// For Browser targets or detached workers, storage_partition_ is null.
// Ensures that storage commands safely return an error instead of crashing.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       StorageBucketTrackingWithoutPartition) {
  AttachToBrowserTarget();

  base::DictValue params;
  params.Set("storageKey", "storageKey");
  params.Set("enable", true);
  const base::DictValue* result =
      SendCommandSync("Storage.setStorageBucketTracking", std::move(params));

  EXPECT_FALSE(result);
  EXPECT_TRUE(error());
  const std::string* error_message = error()->FindString("message");
  ASSERT_TRUE(error_message);
  EXPECT_EQ("Internal error", *error_message);
}

// Regression test for crbug.com/521620916: detaching the browser client when
// hidden targets with crashed renderers are attached should not cause
// reentrancy UAF when sessions are cleared.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, DetachWithCrashedHiddenTargets) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
  set_agent_host_can_close();
  AttachToBrowserTarget();

  base::DictValue create_page_params;
  create_page_params.Set("url", "about:blank");
  const base::DictValue* result =
      SendCommandSync("Target.createTarget", std::move(create_page_params));
  ASSERT_TRUE(result);
  const std::string* page_target_id_ptr = result->FindString("targetId");
  ASSERT_TRUE(page_target_id_ptr);
  std::string page_target_id = *page_target_id_ptr;

  scoped_refptr<DevToolsAgentHost> page_agent_host =
      DevToolsAgentHost::GetForId(page_target_id);
  ASSERT_TRUE(page_agent_host);
  EXPECT_TRUE(WaitForLoadStop(page_agent_host->GetWebContents()));

  base::DictValue attach_params;
  attach_params.Set("targetId", page_target_id);
  attach_params.Set("flatten", true);
  result = SendCommandSync("Target.attachToTarget", std::move(attach_params));
  ASSERT_TRUE(result);
  const std::string* page_session_id_ptr = result->FindString("sessionId");
  ASSERT_TRUE(page_session_id_ptr);
  std::string page_session_id = *page_session_id_ptr;

  // Use 12 targets to ensure sufficient depth and branching in libc++'s
  // std::map Red-Black tree so that reentrant erase() calls during clearance
  // reliably collide with post-order traversal regardless of key ordering.
  constexpr size_t kHiddenTargetCount = 12;
  std::vector<std::string> hidden_target_ids;
  for (size_t i = 0; i < kHiddenTargetCount; ++i) {
    base::DictValue params;
    params.Set("url", "about:blank");
    params.Set("hidden", true);
    const base::DictValue* create_result = SendSessionCommand(
        "Target.createTarget", std::move(params), page_session_id, true);
    ASSERT_TRUE(create_result);
    const std::string* target_id = create_result->FindString("targetId");
    ASSERT_TRUE(target_id);
    hidden_target_ids.push_back(*target_id);
  }

  for (const std::string& target_id : hidden_target_ids) {
    scoped_refptr<DevToolsAgentHost> agent_host =
        DevToolsAgentHost::GetForId(target_id);
    ASSERT_TRUE(agent_host);
    WebContents* web_contents = agent_host->GetWebContents();
    ASSERT_TRUE(web_contents);
    EXPECT_TRUE(WaitForLoadStop(web_contents));
  }

  for (const std::string& target_id : hidden_target_ids) {
    base::DictValue params;
    params.Set("targetId", target_id);
    params.Set("flatten", true);
    SendCommandSync("Target.attachToTarget", std::move(params));
  }

  // Terminate each hidden target's renderer so that closing the page on
  // detach takes the synchronous path. The browser session is then detached
  // during fixture tear down, which closes the hidden targets while the
  // owning child session is being released.
  std::set<RenderProcessHost*> rphs;
  for (const std::string& target_id : hidden_target_ids) {
    scoped_refptr<DevToolsAgentHost> agent_host =
        DevToolsAgentHost::GetForId(target_id);
    ASSERT_TRUE(agent_host);
    WebContents* web_contents = agent_host->GetWebContents();
    ASSERT_TRUE(web_contents);
    RenderProcessHost* rph = web_contents->GetPrimaryMainFrame()->GetProcess();
    if (rph) {
      rphs.insert(rph);
    }
  }

  for (RenderProcessHost* rph : rphs) {
    if (rph && rph->IsInitializedAndNotDead()) {
      RenderProcessHostWatcher watcher(
          rph, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
      rph->Shutdown(RESULT_CODE_KILLED);
      watcher.Wait();
    }
  }

  for (const std::string& target_id : hidden_target_ids) {
    scoped_refptr<DevToolsAgentHost> agent_host =
        DevToolsAgentHost::GetForId(target_id);
    ASSERT_TRUE(agent_host);
    WebContents* web_contents = agent_host->GetWebContents();
    ASSERT_TRUE(web_contents);
    ASSERT_FALSE(web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  }

  // Detaching the browser client closes the page session and hidden targets
  // synchronously; should not crash or trigger reentrancy UAF.
  Detach();
}

// Regression test for crbug.com/575201348: Target.exposeDevToolsProtocol must
// mark the target's RenderProcessHost as used so unrelated sites cannot be
// co-scheduled into the window.cdp process at the renderer process limit.
IN_PROC_BROWSER_TEST_F(SitePerProcessDevToolsProtocolTest,
                       ExposeDevToolsProtocolMarksProcessUsed) {
  ASSERT_TRUE(embedded_test_server()->Start());
  // Navigate the initial shell away from about:blank onto a dedicated site so
  // its process is locked to a.test and cdp_rph is the only unlocked candidate
  // when SetMaxRendererProcessCount(1) is active below.
  const GURL shell_url =
      embedded_test_server()->GetURL("a.test", "/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), shell_url));
  RenderProcessHost* shell_rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(shell_rph);
  EXPECT_FALSE(shell_rph->IsUnused());

  set_agent_host_can_close();
  AttachToBrowserTarget();

  base::DictValue create_params;
  create_params.Set("url", "about:blank");
  const base::DictValue* create_result =
      SendCommandSync("Target.createTarget", std::move(create_params));
  ASSERT_TRUE(create_result);
  const std::string* target_id_ptr = create_result->FindString("targetId");
  ASSERT_TRUE(target_id_ptr);
  std::string cdp_target_id = *target_id_ptr;

  scoped_refptr<DevToolsAgentHost> cdp_agent_host =
      DevToolsAgentHost::GetForId(cdp_target_id);
  ASSERT_TRUE(cdp_agent_host);
  WebContents* cdp_web_contents = cdp_agent_host->GetWebContents();
  ASSERT_TRUE(cdp_web_contents);
  EXPECT_TRUE(WaitForLoadStop(cdp_web_contents));

  RenderProcessHost* cdp_rph =
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(cdp_rph);
  EXPECT_NE(cdp_rph->GetID(), shell_rph->GetID());
  EXPECT_TRUE(cdp_rph->IsUnused());

  base::DictValue expose_params;
  expose_params.Set("targetId", cdp_target_id);
  expose_params.Set("bindingName", "cdp");
  ASSERT_TRUE(SendCommandSync("Target.exposeDevToolsProtocol",
                              std::move(expose_params)));

  EXPECT_FALSE(cdp_rph->IsUnused());

  RenderProcessHost::SetMaxRendererProcessCount(1);
  base::ScopedClosureRunner restore_process_limit(base::BindOnce(
      []() { RenderProcessHost::SetMaxRendererProcessCount(0); }));

  const GURL site_url =
      embedded_test_server()->GetURL("b.test", "/title1.html");
  base::DictValue other_params;
  other_params.Set("url", site_url.spec());
  const base::DictValue* other_result =
      SendCommandSync("Target.createTarget", std::move(other_params));
  ASSERT_TRUE(other_result);
  const std::string* other_target_id_ptr = other_result->FindString("targetId");
  ASSERT_TRUE(other_target_id_ptr);

  scoped_refptr<DevToolsAgentHost> other_agent_host =
      DevToolsAgentHost::GetForId(*other_target_id_ptr);
  ASSERT_TRUE(other_agent_host);
  WebContents* other_web_contents = other_agent_host->GetWebContents();
  ASSERT_TRUE(other_web_contents);
  EXPECT_TRUE(WaitForLoadStop(other_web_contents));

  RenderProcessHost* other_rph =
      other_web_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(other_rph);
  EXPECT_NE(cdp_rph->GetID(), other_rph->GetID());
  EXPECT_NE(shell_rph->GetID(), other_rph->GetID());

  Detach();
}

// Regression test for crbug.com/575201348: BrowserToPageConnector must keep
// marking the primary main frame's RenderProcessHost as used across process
// swaps into a new siteless about:blank process, and allow subsequent
// navigations to sites requiring a dedicated process.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       ExposeDevToolsProtocolMarksProcessUsedAfterProcessSwap) {
  ASSERT_TRUE(embedded_test_server()->Start());
  set_agent_host_can_close();
  AttachToBrowserTarget();

  base::DictValue create_params;
  create_params.Set("url", "about:blank");
  const base::DictValue* create_result =
      SendCommandSync("Target.createTarget", std::move(create_params));
  ASSERT_TRUE(create_result);
  const std::string* target_id_ptr = create_result->FindString("targetId");
  ASSERT_TRUE(target_id_ptr);
  std::string cdp_target_id = *target_id_ptr;

  scoped_refptr<DevToolsAgentHost> cdp_agent_host =
      DevToolsAgentHost::GetForId(cdp_target_id);
  ASSERT_TRUE(cdp_agent_host);
  WebContents* cdp_web_contents = cdp_agent_host->GetWebContents();
  ASSERT_TRUE(cdp_web_contents);
  EXPECT_TRUE(WaitForLoadStop(cdp_web_contents));

  base::DictValue expose_params;
  expose_params.Set("targetId", cdp_target_id);
  expose_params.Set("bindingName", "cdp");
  ASSERT_TRUE(SendCommandSync("Target.exposeDevToolsProtocol",
                              std::move(expose_params)));

  RenderProcessHost* original_rph =
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(original_rph);
  ChildProcessId original_process_id = original_rph->GetID();
  EXPECT_FALSE(original_rph->IsUnused());

  // Navigate to an error page so the frame swaps into an error-page process
  // that cannot host about:blank, then navigate back to siteless about:blank so
  // a brand-new RenderProcessHost is spawned while BrowserToPageConnector is
  // alive.
  const GURL error_url = embedded_test_server()->GetURL("/close-socket");
  EXPECT_FALSE(NavigateToURL(cdp_web_contents, error_url));
  ChildProcessId error_process_id =
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess()->GetID();
  EXPECT_NE(error_process_id, original_process_id);

  EXPECT_TRUE(NavigateToURL(cdp_web_contents, GURL("about:blank")));
  RenderProcessHost* new_rph =
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(new_rph);
  EXPECT_NE(new_rph->GetID(), original_process_id);
  EXPECT_NE(new_rph->GetID(), error_process_id);
  EXPECT_FALSE(new_rph->IsUnused());

  // Kill the renderer process and recover back to siteless about:blank; the
  // recovered process must also be marked used and retain the window.cdp
  // binding.
  base::ProcessId crashed_pid = new_rph->GetProcess().Pid();
  ASSERT_NE(crashed_pid, base::kNullProcessId);
  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(new_rph);
    RenderProcessHostWatcher watcher(
        new_rph, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    new_rph->Shutdown(RESULT_CODE_KILLED);
    watcher.Wait();
  }
  ASSERT_FALSE(cdp_web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());

  EXPECT_TRUE(NavigateToURL(cdp_web_contents, GURL("about:blank")));
  RenderProcessHost* recovered_rph =
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(recovered_rph);
  ASSERT_TRUE(cdp_web_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_NE(recovered_rph->GetProcess().Pid(), crashed_pid);
  EXPECT_FALSE(recovered_rph->IsUnused());
  EXPECT_EQ("object", EvalJs(cdp_web_contents, "typeof window.cdp"));

  // Navigating the exposed target to a site requiring a dedicated process must
  // swap cleanly into a dedicated process and preserve the window.cdp binding.
  const GURL site_url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_TRUE(NavigateToURL(cdp_web_contents, site_url));
  EXPECT_FALSE(
      cdp_web_contents->GetPrimaryMainFrame()->GetProcess()->IsUnused());
  EXPECT_EQ("object", EvalJs(cdp_web_contents, "typeof window.cdp"));

  Detach();
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, PageGetSubApps) {
  NavigateToURLBlockUntilNavigationsComplete(shell(), GURL("about:blank"), 1);
  Attach();

  const base::DictValue* sub_apps_result =
      SendCommandSync("Page.getSubApps", base::DictValue{});
  ASSERT_TRUE(sub_apps_result);
  const base::ListValue* sub_apps = sub_apps_result->FindList("subApps");
  ASSERT_TRUE(sub_apps);
  EXPECT_TRUE(sub_apps->empty());

  const base::DictValue* siblings_result =
      SendCommandSync("Page.getSiblingSubApps", base::DictValue{});
  ASSERT_TRUE(siblings_result);
  const base::ListValue* sibling_apps = siblings_result->FindList("subApps");
  ASSERT_TRUE(sibling_apps);
  EXPECT_TRUE(sibling_apps->empty());
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       SetDeviceMetricsOverrideWithoutView) {
  ASSERT_FALSE(shell()->web_contents()->GetPrimaryMainFrame()->GetView());
  Attach();
  base::DictValue params;
  params.Set("width", 400);
  params.Set("height", 300);
  params.Set("deviceScaleFactor", 1);
  params.Set("mobile", false);
  // Next two commands should not crash without a RenderWidgetHostView.
  SendCommandAsync("Emulation.setDeviceMetricsOverride", std::move(params));
  SendCommandAsync("Emulation.clearDeviceMetricsOverride");
  SendCommandSync("Target.getTargets");
}

// A WebContents that has never been navigated has no RenderFrame.
// Inspector.enable must not report that as a crash: the first navigation is
// going to create the RenderFrame.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       InspectorEnableBeforeFirstNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  // The initial shell has never been navigated.
  ASSERT_FALSE(
      shell()->web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive());
  ASSERT_TRUE(
      shell()->web_contents()->GetController().IsInitialBlankNavigation());

  Attach();
  SendCommandSync("Inspector.enable");
  EXPECT_FALSE(HasExistingNotification("Inspector.targetCrashed"));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_FALSE(HasExistingNotification("Inspector.targetCrashed"));
  base::DictValue params;
  params.Set("expression", "1 + 1");
  const base::DictValue* result =
      SendCommandSync("Runtime.evaluate", std::move(params));
  ASSERT_TRUE(result);
  EXPECT_EQ(2, result->FindIntByDottedPath("result.value"));
}

// A "discarded" WebContents will not have a RenderFrame until it is reloaded,
// so Inspector.enable reports Inspector.targetCrashed.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       InspectorEnableAfterDiscardByReplacement) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));

  Shell* new_shell =
      Shell::CreateNewWindow(shell()->web_contents()->GetBrowserContext(),
                             GURL(), nullptr, gfx::Size());
  WebContents* new_contents = new_shell->web_contents();
  new_contents->GetController().CopyStateFrom(
      &shell()->web_contents()->GetController(), /*needs_reload=*/false);
  ASSERT_FALSE(new_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  ASSERT_FALSE(new_contents->GetController().IsInitialBlankNavigation());

  AttachToWebContents(new_contents);
  SendCommandSync("Inspector.enable");
  EXPECT_TRUE(HasExistingNotification("Inspector.targetCrashed"));
}

// Inspector.enable on a tab whose renderer has crashed before the client
// attached reports Inspector.targetCrashed.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest, InspectorEnableAfterCrash) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(shell(), url));

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    RenderProcessHostWatcher watcher(
        shell()->web_contents()->GetPrimaryMainFrame()->GetProcess(),
        RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    shell()->LoadURL(GURL(blink::kChromeUICrashURL));
    watcher.Wait();
  }
  ASSERT_FALSE(
      shell()->web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive());

  Attach();
  SendCommandSync("Inspector.enable");
  EXPECT_TRUE(HasExistingNotification("Inspector.targetCrashed"));
}

// The renderer crashes while a cross-site navigation is in progress.
// Inspector.enable reports Inspector.targetCrashed, and once the navigation
// commits in a new RenderFrame, Inspector.targetReloadedAfterCrash follows.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       InspectorEnableAfterCrashDuringNavigation) {
  set_agent_host_can_close();
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));

  const GURL url = embedded_test_server()->GetURL("b.com", "/title2.html");
  TestNavigationManager manager(shell()->web_contents(), url);
  shell()->LoadURL(url);
  ASSERT_TRUE(manager.WaitForRequestStart());

  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
    RenderProcessHost* process =
        shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
    RenderProcessHostWatcher watcher(
        process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    process->Shutdown(RESULT_CODE_KILLED);
    watcher.Wait();
  }
  ASSERT_FALSE(
      shell()->web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive());

  Attach();
  SendCommandSync("Inspector.enable");
  EXPECT_TRUE(HasExistingNotification("Inspector.targetCrashed"));
  EXPECT_FALSE(HasExistingNotification("Inspector.targetReloadedAfterCrash"));

  ASSERT_TRUE(manager.WaitForNavigationFinished());
  WaitForNotification("Inspector.targetReloadedAfterCrash", true);
  base::DictValue params;
  params.Set("expression", "1 + 1");
  const base::DictValue* result =
      SendCommandSync("Runtime.evaluate", std::move(params));
  ASSERT_TRUE(result);
  EXPECT_EQ(2, result->FindIntByDottedPath("result.value"));
}

namespace {

class MockActivationDelegate : public WebContentsDelegate {
 public:
  MOCK_METHOD(void, ActivateContents, (WebContents*), (override));
};

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       BringToFrontInnerWebContentsActivatesOutermost) {
  testing::StrictMock<MockActivationDelegate> outer_delegate;
  testing::StrictMock<MockActivationDelegate> inner_delegate;
  std::unique_ptr<WebContents> outer_contents = WebContents::Create(
      WebContents::CreateParams(shell()->web_contents()->GetBrowserContext()));
  ASSERT_TRUE(NavigateToURL(outer_contents.get(),
                            GURL("data:text/html,<iframe></iframe>")));
  RenderFrameHost* child_frame =
      ChildFrameAt(outer_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);

  std::unique_ptr<WebContents> inner_contents = WebContents::Create(
      WebContents::CreateParams(shell()->web_contents()->GetBrowserContext()));
  WebContents* inner = inner_contents.get();
  outer_contents->AttachInnerWebContents(std::move(inner_contents), child_frame,
                                         /*is_full_page=*/false);
  outer_contents->SetDelegate(&outer_delegate);
  inner->SetDelegate(&inner_delegate);
  AttachToWebContents(inner);

  EXPECT_CALL(outer_delegate, ActivateContents(outer_contents.get()));
  EXPECT_CALL(inner_delegate, ActivateContents(testing::_)).Times(0);
  EXPECT_TRUE(SendCommandSync("Page.bringToFront"));

  Detach();
}

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       BringToFrontHandlesSynchronousWebContentsDestruction) {
  set_agent_host_can_close();
  testing::StrictMock<MockActivationDelegate> delegate;
  std::unique_ptr<WebContents> contents = WebContents::Create(
      WebContents::CreateParams(shell()->web_contents()->GetBrowserContext()));
  contents->SetDelegate(&delegate);
  AttachToWebContents(contents.get());

  EXPECT_CALL(delegate, ActivateContents(contents.get()))
      .WillOnce([&](WebContents*) { contents.reset(); });
  SendCommandAsync("Page.bringToFront");
  EXPECT_FALSE(contents);
  EXPECT_EQ(nullptr, agent_host_->GetWebContents());
}

namespace {

base::Value StopTracingAndReadJson(DevToolsProtocolTest* test) {
  EXPECT_TRUE(test->SendCommandSync("Tracing.end"));
  base::DictValue complete =
      test->WaitForNotification("Tracing.tracingComplete", true);
  const std::string* stream_handle_ptr = complete.FindString("stream");
  if (!stream_handle_ptr) {
    ADD_FAILURE() << "Missing stream handle in Tracing.tracingComplete";
    return base::Value();
  }
  std::string stream_handle = *stream_handle_ptr;
  std::string trace_json;
  bool eof = false;
  while (!eof) {
    base::DictValue read_params;
    read_params.Set("handle", stream_handle);
    const base::DictValue* response =
        test->SendCommandSync("IO.read", std::move(read_params));
    if (!response) {
      ADD_FAILURE() << "IO.read failed";
      break;
    }
    const std::string* data = response->FindString("data");
    if (data) {
      if (response->FindBool("base64Encoded").value_or(false)) {
        std::string decoded;
        EXPECT_TRUE(base::Base64Decode(*data, &decoded));
        trace_json += decoded;
      } else {
        trace_json += *data;
      }
    }
    eof = response->FindBool("eof").value_or(false);
  }
  base::DictValue close_params;
  close_params.Set("handle", stream_handle);
  test->SendCommandSync("IO.close", std::move(close_params));

  std::optional<base::Value> parsed =
      base::JSONReader::Read(trace_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(parsed.has_value());
  return std::move(parsed).value_or(base::Value());
}

const base::ListValue* GetTraceEventsList(const base::Value& root) {
  if (root.is_dict()) {
    return root.GetDict().FindList("traceEvents");
  }
  return root.GetIfList();
}

void StartTimelineTracing(DevToolsProtocolTest* test) {
  base::DictValue trace_config;
  base::ListValue categories;
  categories.Append(TRACE_DISABLED_BY_DEFAULT("devtools.timeline"));
  trace_config.Set("includedCategories", std::move(categories));
  base::DictValue start_params;
  start_params.Set("traceConfig", std::move(trace_config));
  start_params.Set("transferMode", "ReturnAsStream");
  ASSERT_TRUE(test->SendCommandSync("Tracing.start", std::move(start_params)));
}

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsProtocolBackForwardCacheTest,
                       TracingStartedInBrowserOmitsBackForwardCachedFrames) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL victim_url =
      embedded_test_server()->GetURL("victim.com", "/title1.html");
  GURL attacker_url =
      embedded_test_server()->GetURL("attacker.com", "/title2.html");

  ASSERT_TRUE(NavigateToURL(shell(), victim_url));
  RenderFrameHostWrapper rfh_victim(
      shell()->web_contents()->GetPrimaryMainFrame());

  // Attach before navigating away so `IsBackForwardCacheSupported` is active.
  Attach();

  ASSERT_TRUE(NavigateToURL(shell(), attacker_url));
  ASSERT_TRUE(rfh_victim->IsInLifecycleState(
      RenderFrameHost::LifecycleState::kInBackForwardCache));

  StartTimelineTracing(this);
  base::Value trace_root = StopTracingAndReadJson(this);
  const base::ListValue* events = GetTraceEventsList(trace_root);
  ASSERT_TRUE(events);

  const base::ListValue* started_frames = nullptr;
  for (const base::Value& event_val : *events) {
    const base::DictValue* event = event_val.GetIfDict();
    if (!event) {
      continue;
    }
    const std::string* name = event->FindString("name");
    if (name && *name == "TracingStartedInBrowser") {
      started_frames = event->FindListByDottedPath("args.data.frames");
      break;
    }
  }
  ASSERT_TRUE(started_frames);

  int primary_main_frame_count = 0;
  for (const base::Value& frame_val : *started_frames) {
    const base::DictValue* frame = frame_val.GetIfDict();
    ASSERT_TRUE(frame);
    const std::string* url = frame->FindString("url");
    ASSERT_TRUE(url);
    EXPECT_NE(victim_url.spec(), *url);
    if (frame->FindBool("isInPrimaryMainFrame").value_or(false) &&
        frame->FindBool("isOutermostMainFrame").value_or(false)) {
      ++primary_main_frame_count;
      EXPECT_EQ(attacker_url.spec(), *url);
      EXPECT_EQ(false, frame->FindBool("isOpaqueOrigin"));
    }
  }
  EXPECT_EQ(1, primary_main_frame_count);

  // Verify that restoring the cached page during an active trace still marks
  // its FrameCommittedInBrowser event as isInPrimaryMainFrame: true.
  StartTimelineTracing(this);
  shell()->web_contents()->GetController().GoBack();
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));
  base::Value restore_trace = StopTracingAndReadJson(this);
  const base::ListValue* restore_events = GetTraceEventsList(restore_trace);
  ASSERT_TRUE(restore_events);

  bool saw_restored_victim_commit = false;
  for (const base::Value& event_val : *restore_events) {
    const base::DictValue* event = event_val.GetIfDict();
    if (!event) {
      continue;
    }
    const std::string* name = event->FindString("name");
    if (!name || *name != "FrameCommittedInBrowser") {
      continue;
    }
    const base::DictValue* data = event->FindDictByDottedPath("args.data");
    ASSERT_TRUE(data);
    const std::string* url = data->FindString("url");
    if (url && *url == victim_url.spec()) {
      saw_restored_victim_commit = true;
      EXPECT_EQ(true, data->FindBool("isOutermostMainFrame"));
      EXPECT_EQ(true, data->FindBool("isInPrimaryMainFrame"));
      EXPECT_EQ(false, data->FindBool("isOpaqueOrigin"));
    }
  }
  EXPECT_TRUE(saw_restored_victim_commit);
}

class DevToolsProtocolPrerenderTracingTest : public DevToolsProtocolTest {
 public:
  DevToolsProtocolPrerenderTracingTest()
      : prerender_helper_(base::BindRepeating(
            &DevToolsProtocolPrerenderTracingTest::GetWebContents,
            base::Unretained(this))) {}

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
    DevToolsProtocolTest::SetUp();
  }

  PreloadingEligibility IsPrerender2Supported(
      WebContents& web_contents,
      PreloadingTriggerType trigger_type) override {
    return PreloadingEligibility::kEligible;
  }

 protected:
  WebContents* GetWebContents() { return shell()->web_contents(); }
  test::PrerenderTestHelper prerender_helper_;
};

IN_PROC_BROWSER_TEST_F(DevToolsProtocolPrerenderTracingTest,
                       TracingFrameCommittedPrimaryVsPrerenderAndOpaqueOrigin) {
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL initial_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  GURL prerender_url = embedded_test_server()->GetURL("a.com", "/title2.html");
  GURL cross_site_url = embedded_test_server()->GetURL("b.com", "/title1.html");
  GURL sandbox_url_1 = embedded_test_server()->GetURL(
      "c.com",
      "/set-header?Content-Security-Policy:%20sandbox%20allow-scripts");
  GURL sandbox_url_2 = embedded_test_server()->GetURL(
      "d.com",
      "/set-header?Content-Security-Policy:%20sandbox%20allow-scripts");

  ASSERT_TRUE(NavigateToURL(shell(), initial_url));
  AttachToTabTarget(shell()->web_contents());
  shell()->web_contents()->SetDelegate(this);

  StartTimelineTracing(this);
  prerender_helper_.AddPrerender(prerender_url);
  ASSERT_TRUE(NavigateToURL(shell(), cross_site_url));
  ASSERT_TRUE(NavigateToURL(shell(), sandbox_url_1));
  base::Value nav_trace = StopTracingAndReadJson(this);
  const base::ListValue* nav_events = GetTraceEventsList(nav_trace);
  ASSERT_TRUE(nav_events);

  bool saw_prerender_commit = false;
  bool saw_cross_site_primary_commit = false;
  bool saw_sandbox_commit = false;
  for (const base::Value& event_val : *nav_events) {
    const base::DictValue* event = event_val.GetIfDict();
    if (!event) {
      continue;
    }
    const std::string* name = event->FindString("name");
    if (!name || *name != "FrameCommittedInBrowser") {
      continue;
    }
    const base::DictValue* data = event->FindDictByDottedPath("args.data");
    ASSERT_TRUE(data);
    const std::string* url = data->FindString("url");
    if (!url) {
      continue;
    }
    if (*url == prerender_url.spec()) {
      saw_prerender_commit = true;
      EXPECT_EQ(true, data->FindBool("isOutermostMainFrame"));
      EXPECT_EQ(false, data->FindBool("isInPrimaryMainFrame"));
      EXPECT_EQ(false, data->FindBool("isOpaqueOrigin"));
    } else if (*url == cross_site_url.spec()) {
      saw_cross_site_primary_commit = true;
      EXPECT_EQ(true, data->FindBool("isOutermostMainFrame"));
      EXPECT_EQ(true, data->FindBool("isInPrimaryMainFrame"));
      EXPECT_EQ(false, data->FindBool("isOpaqueOrigin"));
    } else if (*url == sandbox_url_1.spec()) {
      saw_sandbox_commit = true;
      EXPECT_EQ(true, data->FindBool("isOutermostMainFrame"));
      EXPECT_EQ(true, data->FindBool("isInPrimaryMainFrame"));
      EXPECT_EQ(true, data->FindBool("isOpaqueOrigin"));
    }
  }
  EXPECT_TRUE(saw_prerender_commit);
  EXPECT_TRUE(saw_cross_site_primary_commit);
  EXPECT_TRUE(saw_sandbox_commit);

  // Also verify TracingStartedInBrowser on a committed CSP-sandboxed main
  // frame reports isOpaqueOrigin: true alongside its URL.
  ASSERT_TRUE(NavigateToURL(shell(), sandbox_url_2));
  ASSERT_TRUE(shell()
                  ->web_contents()
                  ->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());

  StartTimelineTracing(this);
  base::Value sandbox_trace = StopTracingAndReadJson(this);
  const base::ListValue* sandbox_events = GetTraceEventsList(sandbox_trace);
  ASSERT_TRUE(sandbox_events);

  const base::ListValue* sandbox_frames = nullptr;
  for (const base::Value& event_val : *sandbox_events) {
    const base::DictValue* event = event_val.GetIfDict();
    if (!event) {
      continue;
    }
    const std::string* name = event->FindString("name");
    if (name && *name == "TracingStartedInBrowser") {
      sandbox_frames = event->FindListByDottedPath("args.data.frames");
      break;
    }
  }
  ASSERT_TRUE(sandbox_frames);
  ASSERT_EQ(1u, sandbox_frames->size());
  const base::DictValue* main_frame = (*sandbox_frames)[0].GetIfDict();
  ASSERT_TRUE(main_frame);
  EXPECT_EQ(sandbox_url_2.spec(), *main_frame->FindString("url"));
  EXPECT_EQ(true, main_frame->FindBool("isOutermostMainFrame"));
  EXPECT_EQ(true, main_frame->FindBool("isInPrimaryMainFrame"));
  EXPECT_EQ(true, main_frame->FindBool("isOpaqueOrigin"));
}

class WebTransportDevToolsProtocolTest : public DevToolsProtocolTest {
 public:
  WebTransportDevToolsProtocolTest() { server_.Start(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsProtocolTest::SetUpCommandLine(command_line);
    server_.SetUpCommandLine(command_line);
  }

 protected:
  int port() const { return server_.server_address().port(); }

  void SetWebTransportOfflineRule(
      bool offline,
      const std::string& session_id = std::string()) {
    base::ListValue rules;
    if (offline) {
      base::DictValue rule;
      rule.Set("urlPattern", "https://localhost:*");
      rule.Set("latency", 0);
      rule.Set("downloadThroughput", -1);
      rule.Set("uploadThroughput", -1);
      rule.Set("offline", true);
      rules.Append(std::move(rule));
    }
    base::DictValue params;
    params.Set("matchedNetworkConditions", std::move(rules));
    if (session_id.empty()) {
      SendCommandSync("Network.emulateNetworkConditionsByRule",
                      std::move(params));
    } else {
      SendSessionCommand("Network.emulateNetworkConditionsByRule",
                         std::move(params), session_id, true);
    }
  }

 private:
  WebTransportSimpleTestServer server_;
};

IN_PROC_BROWSER_TEST_F(WebTransportDevToolsProtocolTest,
                       WebTransportOfflineByRuleWithoutNetworkEnable) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("localhost", "/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  Attach();

  SetWebTransportOfflineRule(/*offline=*/true);

  const std::string connect_script = JsReplace(
      R"(
        (async () => {
          try {
            const wt = new WebTransport('https://localhost:' + $1 + '/echo');
            await wt.ready;
            wt.close();
            return 'connected';
          } catch (e) {
            return e.name;
          }
        })()
      )",
      port());
  EXPECT_EQ("WebTransportError", EvalJs(shell(), connect_script));

  SetWebTransportOfflineRule(/*offline=*/false);
  EXPECT_EQ("connected", EvalJs(shell(), connect_script));
}

IN_PROC_BROWSER_TEST_F(WebTransportDevToolsProtocolTest,
                       WebTransportOfflineByRuleInWorkerWithoutNetworkEnable) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("localhost", "/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", true);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  ASSERT_TRUE(ExecJs(shell(), R"(
    const code = `
      self.onmessage = async (e) => {
        try {
          const wt = new WebTransport('https://localhost:' + e.data + '/echo');
          await wt.ready;
          wt.close();
          self.postMessage('connected');
        } catch (err) {
          self.postMessage(err.name);
        }
      };
    `;
    const blobUrl = URL.createObjectURL(
        new Blob([code], {type: 'application/javascript'}));
    window.worker = new Worker(blobUrl);
    window.connectInWorker = (port) => new Promise((resolve) => {
      window.worker.onmessage = (e) => resolve(e.data);
      window.worker.postMessage(port);
    });
  )"));

  std::string worker_session_id;
  while (true) {
    base::DictValue notification =
        WaitForNotification("Target.attachedToTarget", true);
    if (*notification.FindStringByDottedPath("targetInfo.type") == "worker") {
      worker_session_id = *notification.FindString("sessionId");
      break;
    }
  }

  SetWebTransportOfflineRule(/*offline=*/true, worker_session_id);
  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     worker_session_id, true);

  const std::string worker_connect_script =
      JsReplace("connectInWorker($1)", port());
  EXPECT_EQ("WebTransportError", EvalJs(shell(), worker_connect_script));

  SetWebTransportOfflineRule(/*offline=*/false, worker_session_id);
  EXPECT_EQ("connected", EvalJs(shell(), worker_connect_script));

  // A page-session rule must not affect the dedicated worker.
  SetWebTransportOfflineRule(/*offline=*/true);
  EXPECT_EQ("connected", EvalJs(shell(), worker_connect_script));
}

// C++ browsertests are used for the `StoragePartition` and
// `MayAttachToWorker` cases below because JavaScript `inspector-protocol` tests
// cannot construct isolated `StoragePartition`s or custom
// `DevToolsAgentHostClient` subclasses.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       ServiceWorkerAutoAttachScopedToStoragePartition) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", false);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  StoragePartitionConfig isolated_config = StoragePartitionConfig::Create(
      browser_context, "isolated_domain", "isolated_partition",
      /*in_memory=*/true);
  WebContents::CreateParams isolated_params(
      browser_context, SiteInstance::CreateForFixedStoragePartition(
                           browser_context, page_url, isolated_config));
  std::unique_ptr<WebContents> isolated_contents =
      WebContents::Create(isolated_params);
  ASSERT_TRUE(NavigateToURL(isolated_contents.get(), page_url));

  // Register a service worker for the same origin inside the isolated
  // `StoragePartition`. It must not auto-attach to `shell()`'s frame session.
  ASSERT_EQ("ok", EvalJs(isolated_contents.get(), R"(
    navigator.serviceWorker.register('/devtools/service_worker.js')
        .then(() => navigator.serviceWorker.ready)
        .then(() => 'ok')
  )"));

  scoped_refptr<DevToolsAgentHost> isolated_sw_host;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == DevToolsAgentHost::kTypeServiceWorker &&
        host->GetStoragePartition() != shell()
                                           ->web_contents()
                                           ->GetPrimaryMainFrame()
                                           ->GetStoragePartition()) {
      isolated_sw_host = host;
      break;
    }
  }
  ASSERT_TRUE(isolated_sw_host);
  EXPECT_FALSE(isolated_sw_host->IsAttached());

  // Now register the same service worker in `shell()`'s default
  // `StoragePartition` and verify that it is the first and only target
  // auto-attached to `shell()`'s session.
  ASSERT_TRUE(ExecJs(
      shell()->web_contents(),
      "navigator.serviceWorker.register('/devtools/service_worker.js');"));
  base::DictValue attached =
      WaitForNotification("Target.attachedToTarget", true);
  const std::string* attached_target_id =
      attached.FindStringByDottedPath("targetInfo.targetId");
  ASSERT_TRUE(attached_target_id);
  EXPECT_NE(isolated_sw_host->GetId(), *attached_target_id);
  EXPECT_FALSE(isolated_sw_host->IsAttached());
}

IN_PROC_BROWSER_TEST_F(
    DevToolsProtocolTest,
    SharedWorkerTerminatedHostReuseScopedToStoragePartition) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  StoragePartition* default_partition =
      shell()->web_contents()->GetPrimaryMainFrame()->GetStoragePartition();
  StoragePartitionConfig isolated_config = StoragePartitionConfig::Create(
      browser_context, "isolated_domain", "isolated_partition",
      /*in_memory=*/true);
  WebContents::CreateParams isolated_params(
      browser_context, SiteInstance::CreateForFixedStoragePartition(
                           browser_context, page_url, isolated_config));
  std::unique_ptr<WebContents> isolated_contents =
      WebContents::Create(isolated_params);
  ASSERT_TRUE(NavigateToURL(isolated_contents.get(), page_url));

  constexpr std::string_view kStartSharedWorkerJs = R"(
    new Promise(resolve => {
      const w = new SharedWorker('/workers/worker_common.js', 'shared');
      w.port.onmessage = e => resolve(e.data);
      w.port.postMessage('ping');
    })
  )";

  ASSERT_EQ("pong", EvalJs(shell()->web_contents(), kStartSharedWorkerJs));

  scoped_refptr<DevToolsAgentHost> default_sw_host;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == DevToolsAgentHost::kTypeSharedWorker &&
        host->GetStoragePartition() == default_partition) {
      default_sw_host = host;
      break;
    }
  }
  ASSERT_TRUE(default_sw_host);

  agent_host_ = default_sw_host;
  ASSERT_TRUE(agent_host_->AttachClient(this));
  ASSERT_TRUE(default_sw_host->IsAttached());
  // Wait for worker-thread `AttachDevToolsSessionImpl` to complete before
  // terminating the worker so `Close()` does not dispose the worker task runner
  // mid-attach.
  ASSERT_TRUE(SendCommandSync("Runtime.enable"));

  // Terminate the shared worker in the default `StoragePartition` while keeping
  // `this` attached so `default_sw_host` stays in `terminated_hosts_`.
  ASSERT_TRUE(default_sw_host->Close());
  EXPECT_EQ(nullptr, default_sw_host->GetProcessHost());

  // Starting an identical `SharedWorker` in `isolated_contents` must not reuse
  // `default_sw_host` across `StoragePartition` boundaries.
  ASSERT_EQ("pong", EvalJs(isolated_contents.get(), kStartSharedWorkerJs));

  scoped_refptr<DevToolsAgentHost> isolated_sw_host;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == DevToolsAgentHost::kTypeSharedWorker &&
        host->GetStoragePartition() != default_partition) {
      isolated_sw_host = host;
      break;
    }
  }
  ASSERT_TRUE(isolated_sw_host);
  EXPECT_NE(default_sw_host->GetId(), isolated_sw_host->GetId());
  EXPECT_FALSE(isolated_sw_host->IsAttached());
  EXPECT_EQ(nullptr, default_sw_host->GetProcessHost());

  DetachProtocolClient();
}

namespace {

class WorkerAccessControllingClient : public DevToolsAgentHostClient {
 public:
  void set_allow_attach(bool allow_attach) { allow_attach_ = allow_attach; }
  bool agent_host_closed() const { return agent_host_closed_; }

  void WaitUntilClosed() {
    if (!agent_host_closed_) {
      closed_loop_.Run();
    }
  }

  void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {}
  void AgentHostClosed(DevToolsAgentHost* agent_host) override {
    agent_host_closed_ = true;
    closed_loop_.Quit();
  }
  bool MayAttachToWorker(DevToolsAgentHost* agent_host) override {
    return allow_attach_;
  }

 private:
  bool allow_attach_ = false;
  bool agent_host_closed_ = false;
  base::RunLoop closed_loop_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       MayAttachToWorkerBlocksAttachAndEvictsSessionOnStart) {
  net::test_server::ControllableHttpResponse slow_sw_response(
      embedded_test_server(), "/slow_worker_start.js");
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/devtools/navigation.html");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  // Verify `MayAttachToWorker` blocks `SharedWorker` attachment when false.
  ASSERT_EQ("pong", EvalJs(shell()->web_contents(), R"(
    new Promise(resolve => {
      const w = new SharedWorker('/workers/worker_common.js', 'shared');
      w.port.onmessage = e => resolve(e.data);
      w.port.postMessage('ping');
    })
  )"));
  scoped_refptr<DevToolsAgentHost> shared_worker_host;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == DevToolsAgentHost::kTypeSharedWorker) {
      shared_worker_host = host;
      break;
    }
  }
  ASSERT_TRUE(shared_worker_host);

  WorkerAccessControllingClient denied_client;
  denied_client.set_allow_attach(false);
  EXPECT_FALSE(shared_worker_host->AttachClient(&denied_client));
  EXPECT_FALSE(shared_worker_host->IsAttached());

  // Pause a service worker during main-script fetch (`GetProcessHost() ==
  // nullptr`), reject when `MayAttachToWorker` is false, attach while true, and
  // verify `WorkerStarted` force-detaches the session once `MayAttachToWorker`
  // becomes false.
  ASSERT_TRUE(ExecJs(shell()->web_contents(),
                     "window.swDone = navigator.serviceWorker"
                     ".register('/slow_worker_start.js')"
                     ".then(() => navigator.serviceWorker.ready)"
                     ".then(() => 'ok');",
                     EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  slow_sw_response.WaitForRequest();

  scoped_refptr<DevToolsAgentHost> sw_host;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == DevToolsAgentHost::kTypeServiceWorker &&
        host->GetURL().spec().contains("slow_worker_start.js")) {
      sw_host = host;
      break;
    }
  }
  ASSERT_TRUE(sw_host);
  EXPECT_EQ(nullptr, sw_host->GetProcessHost());

  EXPECT_FALSE(sw_host->AttachClient(&denied_client));
  EXPECT_FALSE(sw_host->IsAttached());

  WorkerAccessControllingClient revocable_client;
  revocable_client.set_allow_attach(true);
  ASSERT_TRUE(sw_host->AttachClient(&revocable_client));
  EXPECT_TRUE(sw_host->IsAttached());

  revocable_client.set_allow_attach(false);
  slow_sw_response.Send(
      "HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\n\r\n// sw\n");
  slow_sw_response.Done();
  EXPECT_EQ("ok", EvalJs(shell()->web_contents(), "window.swDone"));

  revocable_client.WaitUntilClosed();
  EXPECT_TRUE(revocable_client.agent_host_closed());
  EXPECT_FALSE(sw_host->IsAttached());
}

namespace {

// Stands in for a remote "tab" target discovered by chrome://inspect, which
// is exposed locally as a ForwardingAgentHost.
class FakeRemoteTabDelegate : public DevToolsExternalAgentProxyDelegate {
 public:
  explicit FakeRemoteTabDelegate(int* attach_count)
      : attach_count_(attach_count) {}

  void Attach(DevToolsExternalAgentProxy* proxy) override { ++*attach_count_; }
  void Detach(DevToolsExternalAgentProxy* proxy) override {}
  std::string GetType() override { return DevToolsAgentHost::kTypeTab; }
  std::string GetTitle() override { return "remote"; }
  std::string GetDescription() override { return std::string(); }
  GURL GetURL() override { return GURL("data:text/html,remote"); }
  GURL GetFaviconURL() override { return GURL(); }
  std::string GetFrontendURL() override { return std::string(); }
  bool Activate() override { return false; }
  void Reload() override {}
  bool Close() override { return false; }
  base::TimeTicks GetLastActivityTime() override { return base::TimeTicks(); }
  void SendMessageToBackend(DevToolsExternalAgentProxy* proxy,
                            base::span<const uint8_t> message) override {}

 private:
  raw_ptr<int> attach_count_;
};

}  // namespace

// Regression test for crbug.com/585244202: flattened auto-attach must not
// attach forwarding (external proxy) hosts as child sessions.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       BrowserAutoAttachSkipsForwardingAgentHosts) {
  int remote_attach_count = 0;
  scoped_refptr<DevToolsAgentHost> remote_host = DevToolsAgentHost::Forward(
      base::Uuid::GenerateRandomV4().AsLowercaseString(),
      std::make_unique<FakeRemoteTabDelegate>(&remote_attach_count));
  ASSERT_EQ(DevToolsAgentHost::kTypeTab, remote_host->GetType());
  scoped_refptr<DevToolsAgentHost> local_tab_host =
      DevToolsAgentHost::GetOrCreateForTab(shell()->web_contents());

  AttachToBrowserTarget();
  base::DictValue params;
  params.Set("autoAttach", true);
  params.Set("waitForDebuggerOnStart", false);
  params.Set("flatten", true);
  // Same filter as the issue report: everything but "page" (pages are reached
  // through tabs).
  params.Set("filter",
             base::ListValue()
                 .Append(base::DictValue()
                             .Set("type", DevToolsAgentHost::kTypePage)
                             .Set("exclude", true))
                 .Append(base::DictValue()));
  SendCommandSync("Target.setAutoAttach", std::move(params));
  ASSERT_FALSE(error());

  // The local tab is still auto-attached.
  base::DictValue local_tab = WaitForMatchingNotification(
      "Target.attachedToTarget",
      base::BindRepeating([](const base::DictValue& notification_params) {
        std::optional<std::string_view> type =
            notification_params.FindStrByDottedPath("targetInfo.type");
        return type == DevToolsAgentHost::kTypeTab;
      }));
  EXPECT_EQ(local_tab_host->GetId(),
            local_tab.FindStrByDottedPath("targetInfo.targetId"));

  // The forwarding host is not.
  EXPECT_EQ(0, remote_attach_count);
  EXPECT_FALSE(
      HasExistingNotificationMatching([&](const base::DictValue& notification) {
        std::optional<std::string_view> id =
            notification.FindStrByDottedPath("params.targetInfo.targetId");
        return id == remote_host->GetId();
      }));
}

// Flattened sessions cannot be attached to forwarding hosts explicitly either,
// while the legacy non-flattened attach keeps working.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       AttachToTargetRejectsFlattenedForwardingAgentHosts) {
  int remote_attach_count = 0;
  scoped_refptr<DevToolsAgentHost> remote_host = DevToolsAgentHost::Forward(
      base::Uuid::GenerateRandomV4().AsLowercaseString(),
      std::make_unique<FakeRemoteTabDelegate>(&remote_attach_count));

  AttachToBrowserTarget();
  SendCommandSync("Target.attachToTarget",
                  base::DictValue()
                      .Set("targetId", remote_host->GetId())
                      .Set("flatten", true));
  EXPECT_TRUE(error());
  EXPECT_EQ(0, remote_attach_count);
  EXPECT_FALSE(remote_host->IsAttached());

  SendCommandSync("Target.attachToTarget",
                  base::DictValue()
                      .Set("targetId", remote_host->GetId())
                      .Set("flatten", false));
  EXPECT_FALSE(error());
  EXPECT_EQ(1, remote_attach_count);
}

// Regression test for crbug.com/592399673: TracingHandler::
// OnTraceToStreamComplete resets `session_` (which can drop the final
// reference to `DevToolsStreamFile` after IO.close and post deletion to
// ThreadPool) before reading `stream_handle` to emit Tracing.tracingComplete.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolTest,
                       TracingCompleteAfterStreamCloseNoUseAfterFree) {
  class StubFrontendChannel : public protocol::FrontendChannel {
   public:
    void SendProtocolResponse(
        int call_id,
        std::unique_ptr<protocol::Serializable> message) override {}
    void SendProtocolNotification(
        std::unique_ptr<protocol::Serializable> message) override {
      std::vector<uint8_t> cbor = message->Serialize();
      std::string json;
      ASSERT_TRUE(
          crdtp::json::ConvertCBORToJSON(crdtp::SpanFrom(cbor), &json).ok());
      std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
          json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
      ASSERT_TRUE(parsed);
      const std::string* method = parsed->FindString("method");
      if (method && *method == "Tracing.tracingComplete") {
        const std::string* stream =
            parsed->FindStringByDottedPath("params.stream");
        if (stream) {
          completed_stream_handle_ = *stream;
        }
      }
    }
    void FlushProtocolNotifications() override {}

    const std::string& completed_stream_handle() const {
      return completed_stream_handle_;
    }

   private:
    std::string completed_stream_handle_;
  };

  class FlushingStartCallback
      : public protocol::Tracing::Backend::StartCallback {
   public:
    explicit FlushingStartCallback(bool* flushed) : flushed_(flushed) {}
    ~FlushingStartCallback() override {
      // PerfettoTracingSession declares `start_callback_` before `endpoint_`,
      // so `~PerfettoTracingSession` drops `endpoint_` (posting
      // `DevToolsStreamFile` deletion to ThreadPool) before destroying this
      // callback. Flushing ThreadPool deterministically triggers the deletion
      // before `OnTraceToStreamComplete` reads `stream_handle`.
      base::ThreadPoolInstance::Get()->FlushForTesting();
      *flushed_ = true;
    }
    void sendSuccess() override {}
    void sendFailure(const protocol::DispatchResponse&) override {}
    void fallThrough() override {}

   private:
    raw_ptr<bool> flushed_;
  };

  DevToolsIOContext io_context;
  StubFrontendChannel channel;
  protocol::UberDispatcher dispatcher(&channel);
  protocol::TracingHandler handler(nullptr, &io_context, nullptr,
                                   /*is_trusted=*/true);
  protocol::DevToolsDomainHandler* domain_handler = &handler;
  protocol::Tracing::Backend* tracing_backend = &handler;
  domain_handler->Wire(&dispatcher);

  // Determine the next handle allocated by DevToolsIOContext::Stream::Register.
  auto probe = DevToolsStreamFile::Create(&io_context, /*binary=*/false);
  unsigned probe_id = 0;
  ASSERT_TRUE(base::StringToUint(probe->handle(), &probe_id));
  ASSERT_TRUE(io_context.Close(probe->handle()));
  probe.reset();
  const std::string expected_handle = base::NumberToString(probe_id + 1);

  bool flushed = false;
  tracing_backend->Start(
      /*categories=*/std::nullopt, /*options=*/std::nullopt,
      /*buffer_usage_reporting_interval=*/std::nullopt,
      protocol::Tracing::Start::TransferModeEnum::ReturnAsStream,
      /*transfer_format=*/std::nullopt, /*transfer_compression=*/std::nullopt,
      /*config=*/nullptr, /*perfetto_config=*/std::nullopt,
      /*tracing_backend=*/std::nullopt, /*screenshot_max_size=*/std::nullopt,
      /*screenshot_max_count=*/std::nullopt,
      std::make_unique<FlushingStartCallback>(&flushed));
  ASSERT_FALSE(flushed);

  // Do not spin the UI message loop yet so `start_callback_` stays owned by
  // `PerfettoTracingSession` when `OnTraceToStreamComplete` resets `session_`.
  ASSERT_TRUE(tracing_backend->End().IsSuccess());

  scoped_refptr<DevToolsIOContext::Stream> stream =
      io_context.GetByHandle(expected_handle);
  ASSERT_TRUE(stream);
  const std::string& handle_ref =
      static_cast<DevToolsStreamFile*>(stream.get())->handle();
  stream.reset();

  // Simulate `IO.close` removing `io_context`'s reference so `endpoint_` holds
  // the sole remaining reference to `DevToolsStreamFile`.
  ASSERT_TRUE(io_context.Close(expected_handle));

  // Mirror `DevToolsStreamEndpoint::ReceivedTraceFinalContents()`.
  handler.OnTraceToStreamComplete(handle_ref);
  EXPECT_TRUE(flushed);
  EXPECT_EQ(expected_handle, channel.completed_stream_handle());
}

// Fetch.requestPaused at Response: getResponseBody then continueResponse.
// Covers Collect UAF (POST+body), Resume-null, and continue after upstream
// OnComplete (must CompleteRequest or the renderer fetch hangs).
class DevToolsFetchGetResponseBodyTest : public DevToolsProtocolTest {
 public:
  void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    if (!auto_handle_paused_ || in_auto_handle_) {
      DevToolsProtocolTest::DispatchProtocolMessage(agent_host, message);
      return;
    }

    std::optional<base::Value> parsed = base::JSONReader::Read(
        base::as_string_view(message), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    if (parsed && parsed->is_dict()) {
      std::optional<std::string_view> method =
          parsed->GetDict().FindStr("method");
      if (method && *method == "Fetch.requestPaused") {
        const base::DictValue* params = parsed->GetDict().FindDict("params");
        std::optional<std::string_view> request_id =
            params ? params->FindStr("requestId") : std::nullopt;
        if (request_id) {
          in_auto_handle_ = true;
          if (get_body_) {
            base::DictValue body_params;
            body_params.Set("requestId", *request_id);
            SendCommandSync("Fetch.getResponseBody", std::move(body_params));
            got_body_++;
          }

          if (defer_continue_) {
            std::string id(*request_id);
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE, base::BindOnce(
                               [](DevToolsFetchGetResponseBodyTest* self,
                                  std::string request_id) {
                                 if (!self->auto_handle_paused_) {
                                   return;
                                 }
                                 base::DictValue cont;
                                 cont.Set("requestId", request_id);
                                 self->SendCommandSync("Fetch.continueResponse",
                                                       std::move(cont));
                                 self->continued_++;
                               },
                               base::Unretained(this), std::move(id)));
          } else {
            base::DictValue cont;
            cont.Set("requestId", *request_id);
            SendCommandSync("Fetch.continueResponse", std::move(cont));
            continued_++;
          }
          in_auto_handle_ = false;
        }
      }
    }

    DevToolsProtocolTest::DispatchProtocolMessage(agent_host, message);
  }

 protected:
  void EnableFetchResponseInterception() {
    base::DictValue enable_params;
    base::ListValue patterns;
    {
      base::DictValue p;
      p.Set("requestStage", "Response");
      p.Set("resourceType", "Fetch");
      patterns.Append(std::move(p));
    }
    {
      base::DictValue p;
      p.Set("requestStage", "Response");
      p.Set("resourceType", "XHR");
      patterns.Append(std::move(p));
    }
    enable_params.Set("patterns", std::move(patterns));
    SendCommandSync("Fetch.enable", std::move(enable_params));
    ASSERT_FALSE(error());
  }

  bool get_body_ = true;
  bool auto_handle_paused_ = false;
  bool defer_continue_ = false;
  bool in_auto_handle_ = false;
  int got_body_ = 0;
  int continued_ = 0;
};

IN_PROC_BROWSER_TEST_F(DevToolsFetchGetResponseBodyTest,
                       PostWithBodyGetResponseBodyThenContinue) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/title1.html");
  GURL echo_url = embedded_test_server()->GetURL("/echo");
  NavigateToURLBlockUntilNavigationsComplete(shell(), page_url, 1);

  Attach();
  EnableFetchResponseInterception();
  auto_handle_paused_ = true;

  std::string script = base::StringPrintf(
      R"((async () => {
        const r = await fetch('%s', {
          method: 'POST',
          credentials: 'omit',
          headers: {'content-type': 'application/json'},
          body: JSON.stringify({payload: 'x'.repeat(64)}),
        });
        return await r.text();
      })())",
      echo_url.spec().c_str());

  EXPECT_EQ("{\"payload\":\"" + std::string(64, 'x') + "\"}",
            EvalJs(shell(), script));
  auto_handle_paused_ = false;
  EXPECT_GE(got_body_, 1);
  EXPECT_GE(continued_, 1);
  SendCommandSync("Fetch.disable");
}

IN_PROC_BROWSER_TEST_F(DevToolsFetchGetResponseBodyTest,
                       GetWithoutBodyGetResponseBodyThenContinue) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/title1.html");
  GURL get_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), page_url, 1);

  Attach();
  EnableFetchResponseInterception();
  auto_handle_paused_ = true;

  std::string script = base::StringPrintf(
      R"((async () => {
        const r = await fetch('%s', {credentials: 'omit'});
        return await r.text();
      })())",
      get_url.spec().c_str());

  std::string expected_body;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::ReadFileToString(GetTestFilePath("", "title1.html"),
                                       &expected_body));
  }
  EXPECT_EQ(expected_body, EvalJs(shell(), script));
  auto_handle_paused_ = false;
  EXPECT_GE(got_body_, 1);
  EXPECT_GE(continued_, 1);
  SendCommandSync("Fetch.disable");
}

IN_PROC_BROWSER_TEST_F(DevToolsFetchGetResponseBodyTest,
                       DeferredContinueAfterGetResponseBodyCompletes) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/title1.html");
  GURL get_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), page_url, 1);

  Attach();
  EnableFetchResponseInterception();
  defer_continue_ = true;
  auto_handle_paused_ = true;

  std::string script = base::StringPrintf(
      R"((async () => {
        const r = await fetch('%s', {credentials: 'omit'});
        return await r.text();
      })())",
      get_url.spec().c_str());

  std::string expected_body;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::ReadFileToString(GetTestFilePath("", "title1.html"),
                                       &expected_body));
  }
  EXPECT_EQ(expected_body, EvalJs(shell(), script));
  auto_handle_paused_ = false;
  EXPECT_GE(got_body_, 1);
  EXPECT_GE(continued_, 1);
  SendCommandSync("Fetch.disable");
}

// Fetch.enable (Response) + failed POST with a body must not UAF
// InterceptionJob when continueResponse runs re-entrantly during Collect.
class DevToolsFetchFailedRequestsTest
    : public DevToolsFetchGetResponseBodyTest {};

IN_PROC_BROWSER_TEST_F(DevToolsFetchFailedRequestsTest,
                       ResponseStageFailedPostWithBodyDoesNotUseAfterFree) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/title1.html");
  GURL post_url = embedded_test_server()->GetURL("/rum-post");
  NavigateToURLBlockUntilNavigationsComplete(shell(), page_url, 1);
  ASSERT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());

  Attach();

  EnableFetchResponseInterception();
  get_body_ = false;
  auto_handle_paused_ = true;

  std::string script = base::StringPrintf(
      R"((async () => {
        try {
          await fetch('%s', {
            method: 'POST',
            credentials: 'omit',
            headers: {'content-type': 'application/json'},
            body: JSON.stringify({payload: 'x'.repeat(64)}),
          });
        } catch (e) {}
        return 'done';
      })())",
      post_url.spec().c_str());

  EXPECT_EQ("done", EvalJs(shell(), script));
  auto_handle_paused_ = false;
  EXPECT_GE(continued_, 1);
  SendCommandSync("Fetch.disable");
}

// Fetch.takeResponseBodyAsStream after Fetch.getResponseBody: the body reader
// already owns the body, so the stream request is rejected and the page still
// gets the full body after continueResponse.
IN_PROC_BROWSER_TEST_F(DevToolsFetchGetResponseBodyTest,
                       TakeResponseBodyAsStreamAfterGetResponseBodyIsRejected) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL page_url = embedded_test_server()->GetURL("/title1.html");
  NavigateToURLBlockUntilNavigationsComplete(shell(), page_url, 1);

  Attach();
  EnableFetchResponseInterception();
  ExecuteScriptAsync(shell(),
                     JsReplace("window.bodyPromise = fetch($1, {credentials: "
                               "'omit'}).then(r => r.text());",
                               page_url));

  base::DictValue paused = WaitForNotification("Fetch.requestPaused", true);
  std::optional<std::string_view> request_id_ptr = paused.FindStr("requestId");
  ASSERT_TRUE(request_id_ptr);
  const std::string request_id(*request_id_ptr);

  base::DictValue body_params;
  body_params.Set("requestId", request_id);
  SendCommandSync("Fetch.getResponseBody", std::move(body_params));
  ASSERT_FALSE(error());

  base::DictValue take_params;
  take_params.Set("requestId", request_id);
  SendCommandSync("Fetch.takeResponseBodyAsStream", std::move(take_params));
  ASSERT_TRUE(error());
  std::optional<std::string_view> message = error()->FindStr("message");
  ASSERT_TRUE(message);
  EXPECT_EQ("Response body is already being read by getResponseBody", *message);

  base::DictValue continue_params;
  continue_params.Set("requestId", request_id);
  SendCommandSync("Fetch.continueResponse", std::move(continue_params));
  EXPECT_FALSE(error());

  std::string expected_body;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::ReadFileToString(GetTestFilePath("", "title1.html"),
                                       &expected_body));
  }
  EXPECT_EQ(expected_body, EvalJs(shell(), "window.bodyPromise"));
  SendCommandSync("Fetch.disable");
}

// Fetch.continueResponse before the response body ends. The buffered response
// must be forwarded once both body EOF and upstream completion arrive.
IN_PROC_BROWSER_TEST_F(DevToolsFetchGetResponseBodyTest,
                       ContinueBeforeBodyEndDeliversFullBody) {
  net::test_server::ControllableHttpResponse response(embedded_test_server(),
                                                      "/slow-body");
  ASSERT_TRUE(embedded_test_server()->Start());
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL("/title1.html"), 1);

  Attach();
  EnableFetchResponseInterception();
  ExecuteScriptAsync(shell(),
                     "window.bodyPromise = fetch('/slow-body', {credentials: "
                     "'omit'}).then(r => r.text());");

  const std::string first_part(64, 'a');
  const std::string second_part(64, 'b');
  response.WaitForRequest();
  response.Send(
      base::StringPrintf("HTTP/1.1 200 OK\r\n"
                         "Content-Type: text/plain\r\n"
                         "X-Content-Type-Options: nosniff\r\n"
                         "Content-Length: %zu\r\n\r\n",
                         first_part.size() + second_part.size()));
  response.Send(first_part);

  base::DictValue paused = WaitForNotification("Fetch.requestPaused", true);
  std::optional<std::string_view> request_id_ptr = paused.FindStr("requestId");
  ASSERT_TRUE(request_id_ptr);
  const std::string request_id(*request_id_ptr);

  // Start reading the body, then continue before the body has ended.
  const int responses_before = received_responses_count();
  base::DictValue body_params;
  body_params.Set("requestId", request_id);
  SendCommandAsync("Fetch.getResponseBody", std::move(body_params));
  base::DictValue continue_params;
  continue_params.Set("requestId", request_id);
  SendCommandSync("Fetch.continueResponse", std::move(continue_params));
  EXPECT_FALSE(error());
  EXPECT_EQ(responses_before + 1, received_responses_count());

  response.Send(second_part);
  response.Done();

  EXPECT_EQ(first_part + second_part, EvalJs(shell(), "window.bodyPromise"));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return received_responses_count() == responses_before + 2; }));
  ASSERT_TRUE(result());
  std::optional<std::string_view> body = result()->FindStr("body");
  ASSERT_TRUE(body);
  EXPECT_EQ(base::Base64Encode(first_part + second_part), *body);
  SendCommandSync("Fetch.disable");
}

// Gives the tests access to the renderer channel of a DevToolsAgentHostImpl.
class DevToolsAgentHostImplTestPeer {
 public:
  static DevToolsRendererChannel& GetRendererChannel(
      DevToolsAgentHostImpl& host) {
    return *host.GetRendererChannel();
  }
};

namespace {

// Sends ChildTargetCreated() for a worklet to the browser side of a
// DevToolsAgentHost, as a renderer does. A protocol client cannot send this
// message, and a renderer that is not compromised sends only tokens that it
// created.
class WorkletReporter {
 public:
  // `parent` must be non-null.
  explicit WorkletReporter(DevToolsAgentHostImpl* parent) : parent_(parent) {
    CHECK(parent_);
  }

  // Returns the bad message that the browser reports, or an empty string.
  std::string Report(const base::UnguessableToken& devtools_worker_token) {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::FakeMessageDispatchContext fake_dispatch_context;
    WorkletEndpoints& endpoints = endpoints_.emplace_back();
    mojo::PendingRemote<blink::mojom::DevToolsAgent> agent;
    endpoints.agent_receiver = agent.InitWithNewPipeAndPassReceiver();
    mojo::PendingReceiver<blink::mojom::DevToolsAgentHost> agent_host_receiver =
        endpoints.agent_host.InitWithNewPipeAndPassReceiver();
    blink::mojom::DevToolsAgentHost& channel =
        DevToolsAgentHostImplTestPeer::GetRendererChannel(*parent_);
    channel.ChildTargetCreated(
        std::move(agent), std::move(agent_host_receiver),
        GURL("https://a.test/worklet.js"), "worklet",
        blink::DevToolsWorkerToken(devtools_worker_token),
        /*waiting_for_debugger=*/false,
        blink::mojom::DevToolsExecutionContextType::kWorklet);
    // The browser reports a bad message before ChildTargetCreated() returns.
    return bad_message_observer.got_bad_message()
               ? bad_message_observer.WaitForBadMessage()
               : std::string();
  }

 private:
  // The renderer ends of the connection of a reported worklet. The agent host
  // of a worklet is destroyed when its connection closes.
  struct WorkletEndpoints {
    mojo::PendingReceiver<blink::mojom::DevToolsAgent> agent_receiver;
    mojo::PendingRemote<blink::mojom::DevToolsAgentHost> agent_host;
  };

  const scoped_refptr<DevToolsAgentHostImpl> parent_;
  std::vector<WorkletEndpoints> endpoints_;
};

}  // namespace

// The renderer creates the DevTools token of a worklet, and the token is the
// ID of the DevTools agent host of the worklet. The browser must reject a
// token that it created for a frame, also when the frame has no DevTools
// agent host. If not, a compromised renderer can give a worklet the ID that
// the agent host of the frame gets later. This is a C++ test because a
// protocol client cannot send ChildTargetCreated().
//
// Regression test for crbug.com/574921026.
IN_PROC_BROWSER_TEST_F(SitePerProcessDevToolsProtocolTest,
                       WorkletTokenOfFrameIsRejected) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL(
          "a.test",
          "/cross_site_iframe_factory.html?a.test(b.test(),a.test())")));
  Attach();
  auto* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderFrameHostImpl* cross_process_frame =
      main_frame->child_at(0)->current_frame_host();
  RenderFrameHostImpl* same_process_frame =
      main_frame->child_at(1)->current_frame_host();
  ASSERT_NE(main_frame->GetProcess(), cross_process_frame->GetProcess());
  ASSERT_EQ(main_frame->GetProcess(), same_process_frame->GetProcess());
  // The renderer of the main frame reports the worklets.
  static constexpr char kDuplicateWorkletTokenMessage[] =
      "Workers should have unique tokens.";
  WorkletReporter reporter(
      static_cast<DevToolsAgentHostImpl*>(agent_host_.get()));

  // The token of a frame of a different process. The renderer of the main
  // frame has this token. The frame has no agent host.
  const base::UnguessableToken cross_process_frame_token =
      cross_process_frame->devtools_frame_token();
  ASSERT_FALSE(
      DevToolsAgentHost::GetForId(cross_process_frame_token.ToString()));
  EXPECT_EQ(kDuplicateWorkletTokenMessage,
            reporter.Report(cross_process_frame_token));
  EXPECT_FALSE(
      DevToolsAgentHost::GetForId(cross_process_frame_token.ToString()));

  // The agent host of that frame gets the ID.
  scoped_refptr<DevToolsAgentHost> frame_agent_host =
      RenderFrameDevToolsAgentHost::GetOrCreateFor(
          cross_process_frame->frame_tree_node());
  EXPECT_EQ(cross_process_frame_token.ToString(), frame_agent_host->GetId());
  EXPECT_EQ(DevToolsAgentHost::kTypeFrame, frame_agent_host->GetType());
  EXPECT_EQ(frame_agent_host,
            DevToolsAgentHost::GetForId(cross_process_frame_token.ToString()));

  // The token of a frame that never gets an agent host, because the frame is
  // not a local root.
  const base::UnguessableToken same_process_frame_token =
      same_process_frame->devtools_frame_token();
  ASSERT_FALSE(
      DevToolsAgentHost::GetForId(same_process_frame_token.ToString()));
  EXPECT_EQ(kDuplicateWorkletTokenMessage,
            reporter.Report(same_process_frame_token));
  EXPECT_FALSE(
      DevToolsAgentHost::GetForId(same_process_frame_token.ToString()));

  // The token of a frame that has an agent host.
  EXPECT_EQ(kDuplicateWorkletTokenMessage,
            reporter.Report(main_frame->devtools_frame_token()));
  EXPECT_EQ(agent_host_, DevToolsAgentHost::GetForId(
                             main_frame->devtools_frame_token().ToString()));

  // A token that the renderer created.
  const base::UnguessableToken worklet_token = base::UnguessableToken::Create();
  EXPECT_EQ("", reporter.Report(worklet_token));
  scoped_refptr<DevToolsAgentHost> worklet_agent_host =
      DevToolsAgentHost::GetForId(worklet_token.ToString());
  ASSERT_TRUE(worklet_agent_host);
  EXPECT_EQ(DevToolsAgentHost::kTypeWorklet, worklet_agent_host->GetType());
  EXPECT_EQ(agent_host_->GetId(), worklet_agent_host->GetParentId());

  // The same token again, while the first worklet exists.
  EXPECT_EQ(kDuplicateWorkletTokenMessage, reporter.Report(worklet_token));
  EXPECT_EQ(worklet_agent_host,
            DevToolsAgentHost::GetForId(worklet_token.ToString()));
}

class DevToolsProtocolNetworkEventsInBrowserTest : public DevToolsProtocolTest {
 public:
  DevToolsProtocolNetworkEventsInBrowserTest() {
    feature_list_.InitAndEnableFeature(
        network::features::kDevToolsNetworkEventsInBrowser);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies end-to-end that Fetch.continueRequest URL override in
// InterceptionJob::ApplyModificationsToRequest() records a URL alias so
// Network.responseReceived keeps connection metadata from the overridden load.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolNetworkEventsInBrowserTest,
                       FetchContinueRequestUrlOverridePreservesMetadata) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL page_url = embedded_test_server()->GetURL("/empty.html");
  const GURL original_url =
      embedded_test_server()->GetURL("/empty.html?override-original");
  const GURL overridden_url = embedded_test_server()->GetURL("/title1.html");

  EXPECT_TRUE(NavigateToURL(shell(), page_url));
  Attach();
  SendCommandSync("Network.enable");

  base::ListValue patterns;
  base::DictValue pattern;
  pattern.Set("urlPattern", "*override-original*");
  patterns.Append(std::move(pattern));
  base::DictValue fetch_enable_params;
  fetch_enable_params.Set("patterns", std::move(patterns));
  SendCommandSync("Fetch.enable", std::move(fetch_enable_params));

  ExecuteScriptAsync(shell()->web_contents(),
                     JsReplace("fetch($1);", original_url));

  base::DictValue paused = WaitForNotification("Fetch.requestPaused", true);
  const std::string* fetch_request_id = paused.FindString("requestId");
  const std::string* network_id = paused.FindString("networkId");
  ASSERT_TRUE(fetch_request_id);
  ASSERT_TRUE(network_id);

  base::DictValue continue_params;
  continue_params.Set("requestId", *fetch_request_id);
  continue_params.Set("url", overridden_url.spec());
  SendCommandAsync("Fetch.continueRequest", std::move(continue_params));

  base::DictValue response_event = WaitForMatchingNotification(
      "Network.responseReceived",
      base::BindRepeating(
          [](const std::string& expected_id, const base::DictValue& params) {
            const std::string* id = params.FindString("requestId");
            return id && *id == expected_id;
          },
          *network_id));
  const base::DictValue* response = response_event.FindDict("response");
  ASSERT_TRUE(response);
  EXPECT_THAT(response->FindString("url"), Pointee(original_url.spec()));
  EXPECT_THAT(response->FindString("remoteIPAddress"),
              Pointee(std::string("127.0.0.1")));
  EXPECT_EQ(embedded_test_server()->port(), response->FindInt("remotePort"));
  EXPECT_THAT(response->FindString("protocol"),
              Pointee(std::string("http/1.1")));
}

// Verifies end-to-end that when a root DevTools session is active without
// Network.enable on the creator page, WorkerScriptFetcher records trusted
// connection and security metadata (including redirects) so the worker target
// reports full metadata when it enables Network.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolNetworkEventsInBrowserTest,
                       HttpsWorkerMainScriptReportsMetadataWithoutPageNetwork) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/page.html") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->set_content("<!doctype html>");
          return response;
        }
        if (request.relative_url == "/worker-redirect.js") {
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader("Location", "/worker.js");
          return response;
        }
        if (request.relative_url == "/worker.js") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content("self.onmessage = () => {};");
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(https_server.Start());

  EXPECT_TRUE(NavigateToURL(shell(), https_server.GetURL("/page.html")));
  // Attach to the page target without enabling Network on the creator page.
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", true);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  ExecuteScriptAsync(shell()->web_contents(),
                     "new Worker('/worker-redirect.js');");

  base::DictValue attached =
      WaitForNotification("Target.attachedToTarget", true);
  const std::string* worker_session_id = attached.FindString("sessionId");
  ASSERT_TRUE(worker_session_id);

  SendSessionCommand("Network.enable", base::DictValue(), *worker_session_id,
                     /*wait=*/true);
  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     *worker_session_id, /*wait=*/false);

  base::DictValue response_event = WaitForMatchingNotification(
      "Network.responseReceived",
      base::BindRepeating([](const base::DictValue& params) {
        const std::string* url = params.FindStringByDottedPath("response.url");
        return url && url->ends_with("/worker.js");
      }));
  const base::DictValue* response = response_event.FindDict("response");
  ASSERT_TRUE(response);
  EXPECT_THAT(response->FindString("securityState"),
              Pointee(std::string("secure")));
  EXPECT_TRUE(response->FindDict("securityDetails"));
  EXPECT_THAT(response->FindString("remoteIPAddress"),
              Pointee(std::string("127.0.0.1")));
  EXPECT_EQ(https_server.port(), response->FindInt("remotePort"));
  EXPECT_THAT(response->FindString("protocol"),
              Pointee(std::string("http/1.1")));
  EXPECT_GT(response->FindDouble("connectionId").value_or(0.0), 0.0);
}

// Verifies end-to-end that when a root DevTools session is active without
// Network.enable on the page, ServiceWorkerNewScriptLoader records trusted
// connection and security metadata so the installing service worker target
// reports full metadata when it enables Network.
IN_PROC_BROWSER_TEST_F(
    DevToolsProtocolNetworkEventsInBrowserTest,
    HttpsServiceWorkerMainScriptReportsMetadataWithoutPageNetwork) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/page.html") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->set_content("<!doctype html>");
          return response;
        }
        if (request.relative_url == "/sw.js") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content("self.addEventListener('install', () => {});");
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(https_server.Start());

  EXPECT_TRUE(NavigateToURL(shell(), https_server.GetURL("/page.html")));
  // Attach to the page target without enabling Network on the page.
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", true);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  ExecuteScriptAsync(shell()->web_contents(),
                     "navigator.serviceWorker.register('/sw.js');");

  base::DictValue attached = WaitForMatchingNotification(
      "Target.attachedToTarget",
      base::BindRepeating([](const base::DictValue& params) {
        const std::string* type =
            params.FindStringByDottedPath("targetInfo.type");
        return type && *type == "service_worker";
      }));
  const std::string* sw_session_id = attached.FindString("sessionId");
  ASSERT_TRUE(sw_session_id);

  // Send Network.enable asynchronously before resuming the paused service
  // worker target so it runs before the main script response is delivered.
  SendSessionCommand("Network.enable", base::DictValue(), *sw_session_id,
                     /*wait=*/false);
  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     *sw_session_id, /*wait=*/false);

  base::DictValue response_event = WaitForMatchingNotification(
      "Network.responseReceived",
      base::BindRepeating([](const base::DictValue& params) {
        const std::string* url = params.FindStringByDottedPath("response.url");
        return url && url->ends_with("/sw.js");
      }));
  const base::DictValue* response = response_event.FindDict("response");
  ASSERT_TRUE(response);
  EXPECT_THAT(response->FindString("securityState"),
              Pointee(std::string("secure")));
  EXPECT_TRUE(response->FindDict("securityDetails"));
  EXPECT_THAT(response->FindString("remoteIPAddress"),
              Pointee(std::string("127.0.0.1")));
  EXPECT_EQ(https_server.port(), response->FindInt("remotePort"));
  EXPECT_THAT(response->FindString("protocol"),
              Pointee(std::string("http/1.1")));
  EXPECT_GT(response->FindDouble("connectionId").value_or(0.0), 0.0);
}

// Verifies that an updated HTTPS service worker main script fetched through
// ServiceWorkerSingleScriptUpdateChecker and ServiceWorkerUpdatedScriptLoader
// reports trusted connection and security metadata on Network.responseReceived
// even when Network is enabled only on the worker target.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolNetworkEventsInBrowserTest,
                       HttpsServiceWorkerUpdateMainScriptReportsMetadata) {
  std::atomic<int> sw_requests{0};
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* sw_requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/page.html") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->set_content("<!doctype html>");
          return response;
        }
        if (request.relative_url == "/sw.js") {
          // Serve different v1 and v2 bodies with Cache-Control: no-store so
          // registration.update() detects a byte difference and exercises
          // ServiceWorkerUpdatedScriptLoader.
          const int count = ++(*sw_requests);
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->AddCustomHeader("Cache-Control", "no-store");
          response->set_content(
              count == 1 ? "self.addEventListener('install', () => {}); // v1"
                         : "self.addEventListener('install', () => {}); // v2");
          return response;
        }
        return nullptr;
      },
      &sw_requests));
  ASSERT_TRUE(https_server.Start());

  // Install v1 before attaching DevTools so the subsequent update takes the
  // ServiceWorkerUpdatedScriptLoader path.
  EXPECT_TRUE(NavigateToURL(shell(), https_server.GetURL("/page.html")));
  ASSERT_EQ(true, EvalJs(shell()->web_contents(),
                         "navigator.serviceWorker.register('/sw.js')"
                         "  .then(() => navigator.serviceWorker.ready)"
                         "  .then(() => true);"));
  ASSERT_EQ(1, sw_requests.load());

  // Attach to the page target without enabling Network on the page, and
  // auto-attach to the updating worker paused on start.
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", true);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  ExecuteScriptAsync(
      shell()->web_contents(),
      "navigator.serviceWorker.getRegistration().then(r => r.update());");

  // Match waitingForDebugger so we pick the newly starting v2 worker instead
  // of the already-running v1 worker.
  base::DictValue attached = WaitForMatchingNotification(
      "Target.attachedToTarget",
      base::BindRepeating([](const base::DictValue& params) {
        return params.FindStrByDottedPath("targetInfo.type") ==
                   "service_worker" &&
               params.FindBool("waitingForDebugger").value_or(false);
      }));
  std::optional<std::string_view> sw_session_id = attached.FindStr("sessionId");
  ASSERT_TRUE(sw_session_id.has_value());

  // Send Network.enable before resuming so the per-process response store and
  // Blink's devtools_request_id are active before the v2 main script loads.
  SendSessionCommand("Network.enable", base::DictValue(),
                     std::string(*sw_session_id), /*wait=*/false);
  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     std::string(*sw_session_id), /*wait=*/false);

  base::DictValue response_event = WaitForMatchingNotification(
      "Network.responseReceived",
      base::BindRepeating([](const base::DictValue& params) {
        std::optional<std::string_view> url =
            params.FindStrByDottedPath("response.url");
        return url.has_value() && url->ends_with("/sw.js");
      }));
  EXPECT_GE(sw_requests.load(), 2);
  const base::DictValue* response = response_event.FindDict("response");
  ASSERT_TRUE(response);
  EXPECT_EQ("secure", response->FindStr("securityState"));
  EXPECT_TRUE(response->FindDict("securityDetails"));
  EXPECT_EQ("127.0.0.1", response->FindStr("remoteIPAddress"));
  EXPECT_EQ(https_server.port(), response->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", response->FindStr("protocol"));
  EXPECT_GT(response->FindDouble("connectionId").value_or(0.0), 0.0);
}

// Verifies that an updated HTTPS service worker imported script fetched through
// ServiceWorkerSingleScriptUpdateChecker and ServiceWorkerUpdatedScriptLoader
// reports trusted connection and security metadata on Network.responseReceived
// when only the imported script changes.
IN_PROC_BROWSER_TEST_F(DevToolsProtocolNetworkEventsInBrowserTest,
                       HttpsServiceWorkerUpdateImportedScriptReportsMetadata) {
  std::atomic<int> imported_requests{0};
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* imported_requests,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/page.html") {
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->set_content("<!doctype html>");
          return response;
        }
        if (request.relative_url == "/sw.js") {
          // Keep the main script identical across updates so the update checker
          // advances to /imported.js and routes it through
          // ServiceWorkerUpdatedScriptLoader.
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->AddCustomHeader("Cache-Control", "no-store");
          response->set_content("importScripts('/imported.js');");
          return response;
        }
        if (request.relative_url == "/imported.js") {
          // Serve different v1 and v2 bodies with Cache-Control: no-store so
          // registration.update() detects a byte difference in the imported
          // script.
          const int count = ++(*imported_requests);
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->AddCustomHeader("Cache-Control", "no-store");
          response->set_content(count == 1 ? "// imported v1"
                                           : "// imported v2");
          return response;
        }
        return nullptr;
      },
      &imported_requests));
  ASSERT_TRUE(https_server.Start());

  // Install v1 before attaching DevTools so the subsequent update takes the
  // ServiceWorkerUpdatedScriptLoader path for /imported.js.
  EXPECT_TRUE(NavigateToURL(shell(), https_server.GetURL("/page.html")));
  ASSERT_EQ(true, EvalJs(shell()->web_contents(),
                         "navigator.serviceWorker.register('/sw.js')"
                         "  .then(() => navigator.serviceWorker.ready)"
                         "  .then(() => true);"));
  ASSERT_EQ(1, imported_requests.load());

  // Attach to the page target without enabling Network on the page, and
  // auto-attach to the updating worker paused on start.
  Attach();

  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", true);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  ExecuteScriptAsync(
      shell()->web_contents(),
      "navigator.serviceWorker.getRegistration().then(r => r.update());");

  // Match waitingForDebugger so we pick the newly starting v2 worker instead
  // of the already-running v1 worker.
  base::DictValue attached = WaitForMatchingNotification(
      "Target.attachedToTarget",
      base::BindRepeating([](const base::DictValue& params) {
        return params.FindStrByDottedPath("targetInfo.type") ==
                   "service_worker" &&
               params.FindBool("waitingForDebugger").value_or(false);
      }));
  std::optional<std::string_view> sw_session_id = attached.FindStr("sessionId");
  ASSERT_TRUE(sw_session_id.has_value());

  // Send Network.enable before resuming so the per-process response store and
  // Blink's devtools_request_id are active before /imported.js loads.
  SendSessionCommand("Network.enable", base::DictValue(),
                     std::string(*sw_session_id), /*wait=*/false);
  SendSessionCommand("Runtime.runIfWaitingForDebugger", base::DictValue(),
                     std::string(*sw_session_id), /*wait=*/false);

  base::DictValue response_event = WaitForMatchingNotification(
      "Network.responseReceived",
      base::BindRepeating([](const base::DictValue& params) {
        std::optional<std::string_view> url =
            params.FindStrByDottedPath("response.url");
        return url.has_value() && url->ends_with("/imported.js");
      }));
  EXPECT_GE(imported_requests.load(), 2);
  const base::DictValue* response = response_event.FindDict("response");
  ASSERT_TRUE(response);
  EXPECT_EQ("secure", response->FindStr("securityState"));
  EXPECT_TRUE(response->FindDict("securityDetails"));
  EXPECT_EQ("127.0.0.1", response->FindStr("remoteIPAddress"));
  EXPECT_EQ(https_server.port(), response->FindInt("remotePort"));
  EXPECT_EQ("http/1.1", response->FindStr("protocol"));
  EXPECT_GT(response->FindDouble("connectionId").value_or(0.0), 0.0);
}

}  // namespace content
