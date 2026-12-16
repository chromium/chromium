// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/input/input_router_impl.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/input/touch_action_filter.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/input/touch_emulator_impl.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/common/input/synthetic_smooth_drag_gesture.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/popup_test_utils.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "ipc/constants.mojom.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/switches.h"
#include "ui/latency/latency_info.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_MAC)
#include "third_party/blink/public/mojom/choosers/popup_menu.mojom.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-test-utils.h"
#endif

#if defined(USE_AURA)
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/base/owned_window_anchor.h"
#endif

namespace content {

namespace {

// Test observer which waits for a visual properties update from a
// `RenderWidgetHost`.
class TestRenderWidgetHostObserver : public RenderWidgetHostObserver {
 public:
  explicit TestRenderWidgetHostObserver(RenderWidgetHost* widget_host)
      : widget_host_(widget_host) {
    widget_host_->AddObserver(this);
  }

  ~TestRenderWidgetHostObserver() override {
    widget_host_->RemoveObserver(this);
  }

  // RenderWidgetHostObserver:
  void RenderWidgetHostDidUpdateVisualProperties(
      RenderWidgetHost* widget_host) override {
    run_loop_.Quit();
  }

  void Wait() { run_loop_.Run(); }

 private:
  raw_ptr<RenderWidgetHost> widget_host_ = nullptr;
  base::RunLoop run_loop_;
};

}  // namespace

// For tests that just need a browser opened/navigated to a simple web page.
class RenderWidgetHostBrowserTest : public ContentBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    EXPECT_TRUE(NavigateToURL(
        shell(), GURL("data:text/html,<!doctype html>"
                      "<body style='background-color: magenta;'></body>")));
    SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());
  }

  WebContents* web_contents() const { return shell()->web_contents(); }
  RenderWidgetHostViewBase* view() const {
    return static_cast<RenderWidgetHostViewBase*>(
        web_contents()->GetRenderWidgetHostView());
  }
  RenderWidgetHostImpl* host() const {
    return static_cast<RenderWidgetHostImpl*>(view()->GetRenderWidgetHost());
  }

  void WaitForVisualPropertiesAck() {
    while (host()->visual_properties_ack_pending_for_testing()) {
      TestRenderWidgetHostObserver(host()).Wait();
    }
  }
};

// This test enables --site-per-process flag.
class RenderWidgetHostSitePerProcessTest : public ContentBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolateAllSitesForTesting(command_line);
    // Slow bots are flaky due to slower loading interacting with
    // deferred commits.
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  WebContentsImpl* web_contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  input::TouchActionFilter* GetTouchActionFilterForWidget(
      RenderWidgetHostImpl* rwhi) {
    return &static_cast<input::InputRouterImpl*>(rwhi->input_router())
                ->touch_action_filter_;
  }

 private:
  // Keep the popup focus checks enabled even if the killswitch is turned off,
  // since the popup tests below rely on them.
  base::test::ScopedFeatureList feature_list_{
      features::kPopupWidgetRequiresFocusedCreator};
};

class TestInputEventObserver : public RenderWidgetHost::InputEventObserver {
 public:
  using EventTypeVector = std::vector<blink::WebInputEvent::Type>;

  ~TestInputEventObserver() override {}

  void OnInputEvent(const RenderWidgetHost& widget,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override {
    dispatched_events_.push_back(event.GetType());
  }

  void OnInputEventAck(const RenderWidgetHost& widget,
                       blink::mojom::InputEventResultSource source,
                       blink::mojom::InputEventResultState state,
                       const blink::WebInputEvent& event) override {
    if (blink::WebInputEvent::IsTouchEventType(event.GetType())) {
      acked_touch_event_type_ = event.GetType();
    }
  }

  EventTypeVector GetAndResetDispatchedEventTypes() {
    EventTypeVector new_event_types;
    std::swap(new_event_types, dispatched_events_);
    return new_event_types;
  }

  blink::WebInputEvent::Type acked_touch_event_type() const {
    return acked_touch_event_type_;
  }

 private:
  EventTypeVector dispatched_events_;
  blink::WebInputEvent::Type acked_touch_event_type_ =
      blink::WebInputEvent::Type::kUndefined;
};

class RenderWidgetHostTouchEmulatorBrowserTest : public ContentBrowserTest {
 public:
  RenderWidgetHostTouchEmulatorBrowserTest()
      : last_simulated_event_time_(ui::EventTimeForNow()),
        simulated_event_time_delta_(base::Milliseconds(100)) {}

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    EXPECT_TRUE(NavigateToURL(
        shell(), GURL("data:text/html,<!doctype html>"
                      "<body style='background-color: red;'></body>")));
    SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());
  }

  virtual base::TimeTicks GetNextSimulatedEventTime() {
    return last_simulated_event_time_ + simulated_event_time_delta_;
  }

  void SimulateRoutedMouseEvent(blink::WebInputEvent::Type type,
                                int x,
                                int y,
                                int modifiers,
                                bool pressed) {
    blink::WebMouseEvent event =
        blink::SyntheticWebMouseEventBuilder::Build(type, x, y, modifiers);
    if (pressed) {
      event.button = blink::WebMouseEvent::Button::kLeft;
    }
    base::TimeTicks event_time = GetNextSimulatedEventTime();
    event.SetTimeStamp(event_time);
    last_simulated_event_time_ = event_time;
    input::RenderWidgetHostInputEventRouter* router =
        static_cast<WebContentsImpl*>(shell()->web_contents())
            ->GetInputEventRouter();
    ASSERT_TRUE(router);
    router->RouteMouseEvent(view(), &event, ui::LatencyInfo());
  }

  void SimulateRoutedMouseDrag(TestInputEventObserver& observer, int x, int y) {
    // Override the reference timestamp for testing to avoid flakiness which
    // results in GSU and the corresponding touch scroll started event not being
    // sent.
    auto timestamp_override =
        ui::TouchDispositionGestureFilter::OverrideReferenceTimestampForTesting(
            GetNextSimulatedEventTime());

    SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, x, y, 0,
                             true);
    auto dispatched_events = observer.GetAndResetDispatchedEventTypes();
    ASSERT_THAT(
        dispatched_events,
        testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                             blink::WebInputEvent::Type::kGestureTapCancel,
                             blink::WebInputEvent::Type::kGestureScrollBegin,
                             blink::WebInputEvent::Type::kTouchScrollStarted,
                             blink::WebInputEvent::Type::kGestureScrollUpdate));
    EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
              observer.acked_touch_event_type());
    EXPECT_EQ(0u, observer.GetAndResetDispatchedEventTypes().size());
  }

  void WaitForAckWith(blink::WebInputEvent::Type type) {
    InputMsgWatcher watcher(host(), type);
    watcher.GetAckStateWaitIfNecessary();
  }

  RenderWidgetHostImpl* host() {
    return static_cast<RenderWidgetHostImpl*>(view()->GetRenderWidgetHost());
  }

  RenderWidgetHostViewBase* view() {
    return static_cast<RenderWidgetHostViewBase*>(
        shell()->web_contents()->GetRenderWidgetHostView());
  }

 private:
  base::TimeTicks last_simulated_event_time_;
  const base::TimeDelta simulated_event_time_delta_;
};

// Synthetic mouse events not allowed on Android.
#if !BUILDFLAG(IS_ANDROID)
// This test makes sure that TouchEmulator doesn't emit a GestureScrollEnd
// without a valid unique_touch_event_id when it sees a GestureFlingStart
// terminating the underlying mouse scroll sequence. If the GestureScrollEnd is
// given a unique_touch_event_id of 0, then a crash will occur.
// TODO(crbug.com/404887525): Test randomly times out due to not receiving the
// InputEventAckWaiter kGestureScrollEnd event.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostTouchEmulatorBrowserTest,
                       DISABLED_TouchEmulatorPinchWithGestureFling) {
  auto* touch_emulator = host()->GetTouchEmulator(/*create_if_necessary=*/true);
  touch_emulator->Enable(input::TouchEmulator::Mode::kEmulatingTouchFromMouse,
                         ui::GestureProviderConfigType::GENERIC_MOBILE);
  touch_emulator->SetPinchGestureModeForTesting(true);

  TestInputEventObserver observer;
  host()->AddInputEventObserver(&observer);

  SyntheticSmoothDragGestureParams params;
  params.start_point = gfx::PointF(10.f, 110.f);
  params.gesture_source_type = content::mojom::GestureSourceType::kMouseInput;
  params.distances.push_back(gfx::Vector2d(0, -10));
  params.distances.push_back(gfx::Vector2d(0, -10));
  params.distances.push_back(gfx::Vector2d(0, -10));
  params.distances.push_back(gfx::Vector2d(0, -10));
  params.speed_in_pixels_s = 1200;

  // On slow bots (e.g. ChromeOS DBG) the synthetic gesture sequence events may
  // be delivered slowly/erratically-timed so that the velocity_tracker in the
  // TouchEmulator's GestureDetector may either (i) drop some scroll updates
  // from the velocity estimate, or (ii) create an unexpectedly low velocity
  // estimate. In either case, the minimum fling start velocity may not be
  // achieved, meaning the condition we're trying to test never occurs. To
  // avoid that, we'll keep trying until it happens. The failure mode for the
  // test is that it times out.
  do {
    std::unique_ptr<SyntheticSmoothDragGesture> gesture(
        new SyntheticSmoothDragGesture(params));

    InputEventAckWaiter scroll_end_ack_waiter(
        host(), blink::WebInputEvent::Type::kGestureScrollEnd);
    base::RunLoop run_loop;
    host()->QueueSyntheticGesture(
        std::move(gesture),
        base::BindOnce(
            base::BindLambdaForTesting([&](SyntheticGesture::Result result) {
              EXPECT_EQ(SyntheticGesture::GESTURE_FINISHED, result);
              run_loop.Quit();
            })));
    run_loop.Run();
    scroll_end_ack_waiter.Wait();

    // Verify that a GestureFlingStart was suppressed by the TouchEmulator, and
    // that we generated a GestureScrollEnd and routed it without crashing.
    TestInputEventObserver::EventTypeVector dispatched_events =
        observer.GetAndResetDispatchedEventTypes();
    EXPECT_TRUE(std::ranges::contains(
        dispatched_events, blink::WebInputEvent::Type::kGestureScrollEnd));
  } while (!touch_emulator->suppress_next_fling_cancel_for_testing());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Todo(crbug.com/994353): The test is flaky(crash/timeout) on MSAN, TSAN, and
// DEBUG builds.
#if (!defined(NDEBUG) || defined(THREAD_SANITIZER) || defined(MEMORY_SANITIZER))
#define MAYBE_TouchEmulator DISABLED_TouchEmulator
#else
#define MAYBE_TouchEmulator TouchEmulator
#endif
IN_PROC_BROWSER_TEST_F(RenderWidgetHostTouchEmulatorBrowserTest,
                       MAYBE_TouchEmulator) {
  host()
      ->GetTouchEmulator(/*create_if_necessary=*/true)
      ->Enable(input::TouchEmulator::Mode::kEmulatingTouchFromMouse,
               ui::GestureProviderConfigType::GENERIC_MOBILE);

  TestInputEventObserver observer;
  host()->AddInputEventObserver(&observer);

  // Simulate a mouse move without any pressed buttons. This should not
  // generate any touch events.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 120, 0,
                           false);
  TestInputEventObserver::EventTypeVector dispatched_events =
      observer.GetAndResetDispatchedEventTypes();
  EXPECT_EQ(0u, dispatched_events.size());

  // Mouse press becomes touch start which in turn becomes tap.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseDown, 10, 120, 0,
                           true);
  WaitForAckWith(blink::WebInputEvent::Type::kTouchStart);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchStart,
                           blink::WebInputEvent::Type::kGestureTapDown));

  // Mouse drag generates touch move, cancels tap and starts scroll.
  SimulateRoutedMouseDrag(observer, 10, 100);

  // Mouse drag with shift becomes pinch.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 95,
                           blink::WebInputEvent::kShiftKey, true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());

  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGesturePinchBegin));

  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 80,
                           blink::WebInputEvent::kShiftKey, true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());

  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGesturePinchUpdate));

  // Mouse drag without shift becomes scroll again.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 70, 0,
                           true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());

  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  EXPECT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGesturePinchEnd,
                           blink::WebInputEvent::Type::kGestureScrollUpdate));

  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 60, 0,
                           true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGestureScrollUpdate));

  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseUp, 10, 60, 0,
                           true);
  if (observer.acked_touch_event_type() !=
      blink::WebInputEvent::Type::kTouchEnd) {
    WaitForAckWith(blink::WebInputEvent::Type::kTouchEnd);
  }
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchEnd,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchEnd,
                           blink::WebInputEvent::Type::kGestureScrollEnd));

  // Mouse move does nothing.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 50, 0,
                           false);
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  EXPECT_EQ(0u, dispatched_events.size());

  // Another mouse down continues scroll.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseDown, 10, 50, 0,
                           true);
  WaitForAckWith(blink::WebInputEvent::Type::kTouchStart);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchStart,
                           blink::WebInputEvent::Type::kGestureTapDown));

  SimulateRoutedMouseDrag(observer, 10, 30);

  // Another pinch.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 20,
                           blink::WebInputEvent::kShiftKey, true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGesturePinchBegin));
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 10,
                           blink::WebInputEvent::kShiftKey, true);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchMove,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchMove,
                           blink::WebInputEvent::Type::kGesturePinchUpdate));

  // Turn off emulation during a pinch.
  host()->GetTouchEmulator(/*create_if_necessary=*/true)->Disable();
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchCancel,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  EXPECT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchCancel,
                           blink::WebInputEvent::Type::kGesturePinchEnd,
                           blink::WebInputEvent::Type::kGestureScrollEnd));

  // Mouse event should pass untouched.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 120,
                           blink::WebInputEvent::kShiftKey, true);
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(dispatched_events,
              testing::ElementsAre(blink::WebInputEvent::Type::kMouseMove));

  // Turn on emulation.
  host()
      ->GetTouchEmulator(/*create_if_necessary=*/true)
      ->Enable(input::TouchEmulator::Mode::kEmulatingTouchFromMouse,
               ui::GestureProviderConfigType::GENERIC_MOBILE);

  // Another touch.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseDown, 10, 120, 0,
                           true);
  WaitForAckWith(blink::WebInputEvent::Type::kTouchStart);
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchStart,
            observer.acked_touch_event_type());
  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchStart,
                           blink::WebInputEvent::Type::kGestureTapDown));

  // Scroll.
  SimulateRoutedMouseDrag(observer, 10, 100);

  // Turn off emulation during a scroll.
  host()->GetTouchEmulator(/*create_if_necessary=*/true)->Disable();
  EXPECT_EQ(blink::WebInputEvent::Type::kTouchCancel,
            observer.acked_touch_event_type());

  dispatched_events = observer.GetAndResetDispatchedEventTypes();
  ASSERT_THAT(
      dispatched_events,
      testing::ElementsAre(blink::WebInputEvent::Type::kTouchCancel,
                           blink::WebInputEvent::Type::kGestureScrollEnd));

  host()->RemoveInputEventObserver(&observer);
}

// Observes the WebContents until a frame finishes loading the contents of a
// given GURL.
class DocumentLoadObserver : WebContentsObserver {
 public:
  DocumentLoadObserver(WebContents* contents, const GURL& url)
      : WebContentsObserver(contents), document_origin_(url) {}

  DocumentLoadObserver(const DocumentLoadObserver&) = delete;
  DocumentLoadObserver& operator=(const DocumentLoadObserver&) = delete;

  void Wait() {
    if (loaded_) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

 private:
  void DidFinishLoad(RenderFrameHost* rfh, const GURL& url) override {
    loaded_ |= (url == document_origin_);
    if (loaded_ && run_loop_) {
      run_loop_->Quit();
    }
  }

  bool loaded_ = false;
  const GURL document_origin_;
  std::unique_ptr<base::RunLoop> run_loop_;
};

// This test verifies that when a cross-process child frame loads, the initial
// updates for touch event handlers are sent from the renderer.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       OnHasTouchEventHandlers) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  GURL::Replacements replacement;
  replacement.SetHostStr("b.com");
  replacement.SetQueryStr("b()");
  GURL target_child_url = main_url.ReplaceComponents(replacement);
  DocumentLoadObserver child_frame_observer(shell()->web_contents(),
                                            target_child_url);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  child_frame_observer.Wait();
  auto* filter = GetTouchActionFilterForWidget(web_contents()
                                                   ->GetPrimaryFrameTree()
                                                   .root()
                                                   ->child_at(0)
                                                   ->current_frame_host()
                                                   ->GetRenderWidgetHost());
  EXPECT_TRUE(filter->allowed_touch_action().has_value());
}

// The plumbing that these tests verify is not utilized on Mac/Android/iOS,
// where popup menus don't create a popup RenderWidget, but rather they trigger
// a FrameHostMsg_ShowPopup to ask the browser to build and display the actual
// popup using native controls.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

namespace {

// Helper to use inside a loop instead of using RunLoop::RunUntilIdle() to avoid
// the loop being a busy loop that prevents renderer from doing its job. Use
// only when there is no better way to synchronize.
void GiveItSomeTime(base::TimeDelta delta) {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), delta);
  run_loop.Run();
}

}  // namespace

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserClosesSelectPopup) {
  // Navigate to a page with a <select> element.
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();
  RenderProcessHost* process = root_frame_host->GetProcess();

  // Open the <select> menu by focusing it and sending a space key
  // at the focused node. This creates a popup widget.
  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';

  for (int i = 0; i < 2; ++i) {
    bool browser_closes = i == 0;

    // This focuses and opens the select box, creating a popup RenderWidget. We
    // wait for the RenderWidgetHost to be shown.
    auto filter =
        std::make_unique<ShowPopupWidgetWaiter>(contents, root_frame_host);
    EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
    root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
    filter->Wait();

    // The popup RenderWidget will get its own routing id.
    int popup_routing_id = filter->last_routing_id();
    EXPECT_TRUE(popup_routing_id);
    // Grab a pointer to the popup RenderWidget.
    RenderWidgetHost* popup_widget_host =
        RenderWidgetHost::FromID(process->GetDeprecatedID(), popup_routing_id);
    ASSERT_TRUE(popup_widget_host);
    ASSERT_NE(popup_widget_host, root_frame_host->GetRenderWidgetHost());

    auto* popup_widget_host_impl =
        static_cast<RenderWidgetHostImpl*>(popup_widget_host);
    if (browser_closes) {
      // Close the popup RenderWidget from the browser side.
      popup_widget_host_impl->ShutdownAndDestroyWidget(true);
    } else {
      base::WeakPtr<RenderWidgetHostImpl> popup_weak_ptr =
          popup_widget_host_impl->GetWeakPtr();

      // Close the popup RenderWidget from the renderer side by removing focus.
      EXPECT_TRUE(ExecJs(root_frame_host, "document.activeElement.blur()"));

      // Ensure that the RenderWidgetHostImpl gets destroyed, which implies the
      // close step has also been sent to the renderer process.
      while (popup_weak_ptr) {
        GiveItSomeTime(TestTimeouts::tiny_timeout());
      }
    }
    // Ensure the renderer didn't explode :).
    {
      const auto title_when_done =
          std::to_array<std::u16string>({u"done 0", u"done 1"});
      TitleWatcher title_watcher(shell()->web_contents(), title_when_done[i]);
      EXPECT_TRUE(
          ExecJs(root_frame_host, JsReplace("document.title='done $1'", i)));
      EXPECT_EQ(title_watcher.WaitAndGetTitle(), title_when_done[i]);
    }
  }
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       VerifyPopupCreatorFrameIdPlumbing) {
  // Navigate to a page with a <select> element.
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();
  RenderProcessHost* process = root_frame_host->GetProcess();

  // Focus and open select box to create popup widget.
  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';

  auto filter =
      std::make_unique<ShowPopupWidgetWaiter>(contents, root_frame_host);
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
  filter->Wait();

  int popup_routing_id = filter->last_routing_id();
  EXPECT_NE(popup_routing_id, IPC::mojom::kRoutingIdNone);
  RenderWidgetHost* popup_widget_host =
      RenderWidgetHost::FromID(process->GetDeprecatedID(), popup_routing_id);
  ASSERT_TRUE(popup_widget_host);

  // Verify that GetPopupCreatorFrameId returns the correct Creator Frame ID.
  EXPECT_EQ(popup_widget_host->GetPopupCreatorFrameId(),
            root_frame_host->GetGlobalId());
}

namespace {

// Helper to test browser-side popup widget lifecycle cleanup when a creator
// RenderFrameHost becomes inactive or is deleted. Intercepts
// CreateNewPopupWidget and PopupWidgetHost IPCs to simulate compromised
// renderer behaviors:
// - Always suppresses RequestClosePopup() so the renderer does not close its
//   own popup during navigation or frame detachment, ensuring browser-side
//   cleanup is responsible for destroying the widget.
// - Optionally intercepts ShowPopup() (`defer_show_popup = true`) without
//   forwarding it to the browser, leaving the popup in the pending state so
//   tests can verify delayed ShowCreatedWidget() calls after frame changes.
class PopupLifecycleTestInterceptor
    : public blink::mojom::PopupWidgetHostInterceptorForTesting {
 public:
  PopupLifecycleTestInterceptor(RenderFrameHostImpl* frame_host,
                                bool defer_show_popup)
      : frame_host_(frame_host),
        create_new_popup_widget_interceptor_(
            std::in_place,
            frame_host,
            base::BindOnce(&PopupLifecycleTestInterceptor::DidCreatePopupWidget,
                           base::Unretained(this))),
        defer_show_popup_(defer_show_popup) {}

  PopupLifecycleTestInterceptor(const PopupLifecycleTestInterceptor&) = delete;
  PopupLifecycleTestInterceptor& operator=(
      const PopupLifecycleTestInterceptor&) = delete;

  ~PopupLifecycleTestInterceptor() override {
    if (popup_widget_) {
      std::ignore = popup_widget_->popup_widget_host_receiver_for_testing()
                        .SwapImplForTesting(popup_widget_.get());
    }
  }

  void OpenSelectPopupAndWait() {
    // Ensure that `frame_host_` (especially when it is an out-of-process
    // subframe) has received its non-empty viewport intersection from the
    // embedder and completed a lifecycle update; otherwise
    // MenuListSelectType::ShowPopup() sees an empty VisibleBoundsInLocalRoot()
    // and silently aborts opening the popup.
    ASSERT_EQ(true, EvalJs(frame_host_, R"(
      new Promise(resolve => {
        const select = document.querySelector('select');
        const observer = new IntersectionObserver(entries => {
          if (entries[0].isIntersecting &&
              entries[0].intersectionRect.width > 0) {
            observer.disconnect();
            resolve(true);
          }
        });
        observer.observe(select);
      })
    )"));

    input::NativeWebKeyboardEvent event(
        blink::WebInputEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    event.text[0] = ' ';

    EXPECT_TRUE(ExecJs(frame_host_, "focusSelectMenu();"));
    frame_host_->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
    ASSERT_TRUE(base::test::RunUntil([&]() { return show_popup_called_; }));
    create_new_popup_widget_interceptor_.reset();
    frame_host_ = nullptr;
  }

  // Opens a popup by running `script` in the frame (e.g. calling showPicker()
  // on a <select>), and waits until the renderer asks to show it.
  void OpenPopupWithScriptAndWait(const std::string& script) {
    EXPECT_TRUE(ExecJs(frame_host_, script));
    ASSERT_TRUE(base::test::RunUntil([&]() { return show_popup_called_; }));
    create_new_popup_widget_interceptor_.reset();
    frame_host_ = nullptr;
  }

  void SimulateDelayedShowPopup(WebContentsImpl* contents) {
    contents->ShowCreatedWidget(process_id_, routing_id_, initial_rect_,
                                initial_anchor_rect_);
  }

  // blink::mojom::PopupWidgetHostInterceptorForTesting:
  blink::mojom::PopupWidgetHost* GetForwardingInterface() override {
    return popup_widget_.get();
  }

  void ShowPopup(const gfx::Rect& initial_rect,
                 const gfx::Rect& initial_anchor_rect,
                 ShowPopupCallback callback) override {
    initial_rect_ = initial_rect;
    initial_anchor_rect_ = initial_anchor_rect;
    if (defer_show_popup_) {
      std::move(callback).Run();
    } else if (auto* forwarding = GetForwardingInterface()) {
      forwarding->ShowPopup(initial_rect, initial_anchor_rect,
                            std::move(callback));
    }
    show_popup_called_ = true;
  }

  void RequestClosePopup() override {
    // Suppress renderer-initiated close requests to simulate a compromised
    // renderer that keeps its popup open across navigation or frame deletion.
  }

  void DidCreatePopupWidget(RenderWidgetHost* render_widget_host) {
    process_id_ = render_widget_host->GetProcess()->GetID();
    routing_id_ = render_widget_host->GetRoutingID();
    auto* rwhi = static_cast<RenderWidgetHostImpl*>(render_widget_host);
    popup_widget_ = rwhi->GetWeakPtr();
    std::ignore =
        rwhi->popup_widget_host_receiver_for_testing().SwapImplForTesting(this);
  }

  RenderWidgetHostImpl* popup_widget() const { return popup_widget_.get(); }
  int32_t process_id() const { return process_id_.value(); }
  int32_t routing_id() const { return routing_id_; }

 private:
  raw_ptr<RenderFrameHostImpl> frame_host_;
  std::optional<CreateNewPopupWidgetInterceptor>
      create_new_popup_widget_interceptor_;
  const bool defer_show_popup_;
  bool show_popup_called_ = false;
  gfx::Rect initial_rect_;
  gfx::Rect initial_anchor_rect_;
  base::WeakPtr<RenderWidgetHostImpl> popup_widget_;
  int32_t routing_id_ = IPC::mojom::kRoutingIdNone;
  ChildProcessId process_id_;
};

}  // namespace

// Regression test for https://crbug.com/556899544:
// Verify that a popup widget created while a document is active is destroyed
// when the document leaves the active state (e.g. navigates away / enters
// BFCache), and cannot be shown over the successor document.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       DeferredShowPopupAfterCreatorFrameInactive) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  RenderFrameHostImpl* root_frame_host =
      contents->GetPrimaryFrameTree().root()->current_frame_host();

  PopupLifecycleTestInterceptor interceptor(root_frame_host,
                                            /*defer_show_popup=*/true);
  interceptor.OpenSelectPopupAndWait();

  ASSERT_TRUE(interceptor.popup_widget());
  EXPECT_EQ(1u, contents->GetPopupWidgets().size());
  EXPECT_FALSE(contents->GetPopupWidgets()[0]->IsShowing());

  // Navigate the tab cross-origin so the creator document leaves kActive.
  GURL next_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), next_url));

  // The pending popup widget should have been destroyed when the creator
  // RenderFrameHost left LifecycleState::kActive.
  EXPECT_FALSE(interceptor.popup_widget());
  EXPECT_FALSE(RenderWidgetHost::FromID(interceptor.process_id(),
                                        interceptor.routing_id()));
  EXPECT_TRUE(contents->GetPopupWidgets().empty());

  // Attempting to show the widget after its creator frame became inactive
  // should safely no-op.
  interceptor.SimulateDelayedShowPopup(contents);
  EXPECT_TRUE(contents->GetPopupWidgets().empty());
}

// Verify that an already-shown popup widget created by an out-of-process
// subframe is destroyed when the subframe is removed from the DOM, even if a
// compromised renderer suppresses RequestClosePopup().
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       ShownSubframePopupDestroyedWhenSubframeRemoved) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child_node = root->child_at(0);

  GURL subframe_select_url(embedded_test_server()->GetURL(
      "b.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(child_node, subframe_select_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  RenderFrameHostImpl* child_rfh = child_node->current_frame_host();
  PopupLifecycleTestInterceptor interceptor(child_rfh,
                                            /*defer_show_popup=*/false);
  interceptor.OpenSelectPopupAndWait();

  ASSERT_TRUE(interceptor.popup_widget());
  ASSERT_EQ(1u, contents->GetPopupWidgets().size());
  EXPECT_TRUE(contents->GetPopupWidgets()[0]->IsShowing());

  // Remove the iframe from the main document.
  EXPECT_TRUE(ExecJs(root->current_frame_host(),
                     "document.querySelector('iframe').remove();"));

  EXPECT_FALSE(interceptor.popup_widget());
  EXPECT_TRUE(contents->GetPopupWidgets().empty());
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       NotifyExclusionAreaChangedClosesIntersectingOpenPopup) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  RenderFrameHostImpl* root_frame_host =
      contents->GetPrimaryFrameTree().root()->current_frame_host();

  PopupLifecycleTestInterceptor interceptor(root_frame_host,
                                            /*defer_show_popup=*/false);
  interceptor.OpenSelectPopupAndWait();

  ASSERT_TRUE(interceptor.popup_widget());
  ASSERT_EQ(1u, contents->GetPopupWidgets().size());
  ASSERT_TRUE(contents->GetPopupWidgets()[0]->IsShowing());
  const gfx::Rect popup_bounds =
      contents->GetPopupWidgets()[0]->GetViewBounds();

  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());

  // An exclusion area outside the open popup and its anchor leaves the popup
  // open.
  permission_controller->set_exclusion_area_bounds_for_tests(gfx::Rect(
      popup_bounds.right() + 500, popup_bounds.bottom() + 500, 100, 100));
  permission_controller->NotifyExclusionAreaChanged(contents);
  ASSERT_TRUE(interceptor.popup_widget());
  ASSERT_EQ(1u, contents->GetPopupWidgets().size());
  EXPECT_TRUE(contents->GetPopupWidgets()[0]->IsShowing());

  // Updating the exclusion area to overlap the open popup closes and destroys
  // the popup widget.
  permission_controller->set_exclusion_area_bounds_for_tests(popup_bounds);
  permission_controller->NotifyExclusionAreaChanged(contents);
  EXPECT_FALSE(interceptor.popup_widget());
  EXPECT_TRUE(contents->GetPopupWidgets().empty());
}

// Regression test for https://crbug.com/573982579: verify that a shown popup
// widget created by an out-of-process subframe is destroyed when focus moves to
// another frame, even if the renderer doesn't close the popup itself.
// Otherwise, the popup would keep receiving keyboard input meant for the newly
// focused frame.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       ShownSubframePopupDestroyedWhenFocusMovesToMainFrame) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  WebContentsImpl* contents = web_contents();
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child_node = root->child_at(0);

  GURL subframe_select_url(embedded_test_server()->GetURL(
      "b.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(child_node, subframe_select_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(contents);

  PopupLifecycleTestInterceptor interceptor(child_node->current_frame_host(),
                                            /*defer_show_popup=*/false);
  interceptor.OpenSelectPopupAndWait();

  ASSERT_TRUE(interceptor.popup_widget());
  ASSERT_EQ(1u, contents->GetPopupWidgets().size());
  EXPECT_TRUE(contents->GetPopupWidgets()[0]->IsShowing());
  EXPECT_EQ(child_node, contents->GetPrimaryFrameTree().GetFocusedFrame());

  // Focus a text field in the main frame.
  EXPECT_TRUE(ExecJs(root->current_frame_host(), R"(
      const input = document.createElement('input');
      document.body.appendChild(input);
      input.focus();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contents->GetPrimaryFrameTree().GetFocusedFrame() == root;
  }));

  // The subframe's popup should have been destroyed when the main frame became
  // focused.
  EXPECT_FALSE(interceptor.popup_widget());
  EXPECT_TRUE(contents->GetPopupWidgets().empty());
}

// Regression test for https://crbug.com/573982579: verify that the browser
// doesn't show a popup widget created by a frame that isn't focused. Here, the
// main frame calls showPicker() on a <select> while focus is in a cross-site
// subframe.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       PopupFromUnfocusedFrameNotShown) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());

  WebContentsImpl* contents = web_contents();
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child_node = root->child_at(0);

  // Add a <select> to the main frame.
  EXPECT_TRUE(ExecJs(root->current_frame_host(), R"(
      const select = document.createElement('select');
      select.add(new Option('Apple'));
      select.add(new Option('Orange'));
      document.body.prepend(select);
  )"));

  // Focus a text field in the cross-site subframe.
  EXPECT_TRUE(ExecJs(child_node->current_frame_host(), R"(
      const input = document.createElement('input');
      document.body.appendChild(input);
      input.focus();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contents->GetPrimaryFrameTree().GetFocusedFrame() == child_node;
  }));

  // Open the main frame's <select> popup without focusing it.
  PopupLifecycleTestInterceptor interceptor(root->current_frame_host(),
                                            /*defer_show_popup=*/false);
  interceptor.OpenPopupWithScriptAndWait(
      "document.querySelector('select').showPicker();");

  // The browser should refuse to show the popup and destroy it, since its
  // creator isn't the focused frame.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !interceptor.popup_widget(); }));
  EXPECT_TRUE(contents->GetPopupWidgets().empty());
  EXPECT_EQ(child_node, contents->GetPrimaryFrameTree().GetFocusedFrame());
}

// Regression test for https://crbug.com/573982579: verify that the browser
// doesn't show a popup widget created by an inner WebContents (e.g. a <webview>
// guest) while the outer WebContents has focus. The inner WebContents' own
// frame tree has no focused frame, so its main frame would otherwise count as
// focused.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       PopupFromUnfocusedInnerWebContentsNotShown) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents());

  WebContentsImpl* contents = web_contents();
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());

  // Replace the subframe with an inner WebContents showing a <select>.
  auto* inner_contents = static_cast<WebContentsImpl*>(
      CreateAndAttachInnerContents(root->child_at(0)->current_frame_host()));
  EXPECT_TRUE(NavigateToURLFromRenderer(
      inner_contents, embedded_test_server()->GetURL(
                          "b.com", "/site_isolation/page-with-select.html")));

  // Focus a text field in the outer WebContents' main frame.
  EXPECT_TRUE(ExecJs(root->current_frame_host(), R"(
      const input = document.createElement('input');
      document.body.appendChild(input);
      input.focus();
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return contents->GetFocusedFrameTree() ==
               &contents->GetPrimaryFrameTree() &&
           contents->GetPrimaryFrameTree().GetFocusedFrame() == root;
  }));

  // Make sure the inner WebContents passes the visibility and active window
  // checks in ShowCreatedWidget(), so that only the focus check matters.
  inner_contents->WasShown();
  inner_contents->GetPrimaryMainFrame()->GetRenderWidgetHost()->SetActive(true);

  // Open the inner WebContents' <select> popup without focusing it.
  PopupLifecycleTestInterceptor interceptor(
      inner_contents->GetPrimaryMainFrame(), /*defer_show_popup=*/false);
  interceptor.OpenPopupWithScriptAndWait(
      "document.querySelector('select').showPicker();");

  // The browser should refuse to show the popup and destroy it, since the
  // inner WebContents doesn't have focus.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !interceptor.popup_widget(); }));
  EXPECT_TRUE(inner_contents->GetPopupWidgets().empty());
  EXPECT_EQ(&contents->GetPrimaryFrameTree(), contents->GetFocusedFrameTree());
}

#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

namespace {

// Intercept PopupWidgetHost::ShowPopup to override the initial bounds
class ShowPopupInterceptor
    : public blink::mojom::PopupWidgetHostInterceptorForTesting {
 public:
  ShowPopupInterceptor(
      WebContentsImpl* web_contents,
      RenderFrameHostImpl* frame_host,
      const gfx::Rect& overriden_bounds,
      const std::optional<gfx::Rect>& overriden_anchor_rect = std::nullopt)
      : create_new_popup_widget_interceptor_(
            frame_host,
            base::BindOnce(&ShowPopupInterceptor::DidCreatePopupWidget,
                           base::Unretained(this))),
        overriden_bounds_(overriden_bounds),
        overriden_anchor_rect_(overriden_anchor_rect) {}

  ShowPopupInterceptor(const ShowPopupInterceptor&) = delete;
  ShowPopupInterceptor& operator=(const ShowPopupInterceptor&) = delete;

  ~ShowPopupInterceptor() override {
    if (auto* rwhi = RenderWidgetHostImpl::FromID(process_id_, routing_id_)) {
      std::ignore =
          rwhi->popup_widget_host_receiver_for_testing().SwapImplForTesting(
              rwhi);
    }
  }

  void Wait() { run_loop_.Run(); }

  // blink::mojom::PopupWidgetHostInterceptorForTesting:
  blink::mojom::PopupWidgetHost* GetForwardingInterface() override {
    DCHECK_NE(IPC::mojom::kRoutingIdNone, routing_id_);
    return RenderWidgetHostImpl::FromID(process_id_, routing_id_);
  }

  void ShowPopup(const gfx::Rect& initial_rect,
                 const gfx::Rect& initial_anchor_rect,
                 ShowPopupCallback callback) override {
    GetForwardingInterface()->ShowPopup(
        overriden_bounds_, overriden_anchor_rect_.value_or(initial_anchor_rect),
        std::move(callback));
    run_loop_.Quit();
  }

  void DidCreatePopupWidget(RenderWidgetHost* render_widget_host) {
    process_id_ = render_widget_host->GetProcess()->GetDeprecatedID();
    routing_id_ = render_widget_host->GetRoutingID();
    std::ignore = static_cast<RenderWidgetHostImpl*>(render_widget_host)
                      ->popup_widget_host_receiver_for_testing()
                      .SwapImplForTesting(this);
  }

  int last_routing_id() const { return routing_id_; }

 private:
  CreateNewPopupWidgetInterceptor create_new_popup_widget_interceptor_;
  base::RunLoop run_loop_;
  gfx::Rect overriden_bounds_;
  std::optional<gfx::Rect> overriden_anchor_rect_;
  int32_t routing_id_ = IPC::mojom::kRoutingIdNone;
  int32_t process_id_ = 0;
};

#if defined(USE_AURA)
// Intercepts `blink::mojom::PopupWidgetHost::SetPopupBounds` for an existing
// popup widget and runs a `RunLoop` until either `stop_predicate` returns true
// (if provided) or the observed `RenderWidgetHost` is destroyed. Optionally
// overrides the forwarded bounds with `overridden_bounds`.
class SetPopupBoundsWaiter final
    : public blink::mojom::PopupWidgetHostInterceptorForTesting,
      public RenderWidgetHostObserver {
 public:
  explicit SetPopupBoundsWaiter(
      RenderWidgetHostImpl* popup_widget_host,
      base::RepeatingCallback<bool(const gfx::Rect&)> stop_predicate = {},
      std::optional<gfx::Rect> overridden_bounds = std::nullopt)
      : stop_predicate_(std::move(stop_predicate)),
        overridden_bounds_(overridden_bounds) {
    swapped_impl_.emplace(
        popup_widget_host->popup_widget_host_receiver_for_testing(), this);
    widget_observation_.Observe(popup_widget_host);
  }

  SetPopupBoundsWaiter(const SetPopupBoundsWaiter&) = delete;
  SetPopupBoundsWaiter& operator=(const SetPopupBoundsWaiter&) = delete;

  ~SetPopupBoundsWaiter() override = default;

  void Wait() { run_loop_.Run(); }

  // blink::mojom::PopupWidgetHostInterceptorForTesting:
  blink::mojom::PopupWidgetHost* GetForwardingInterface() override {
    CHECK(swapped_impl_);
    return swapped_impl_->old_impl();
  }

  void SetPopupBounds(const gfx::Rect& bounds,
                      SetPopupBoundsCallback callback) override {
    const gfx::Rect target_bounds = overridden_bounds_.value_or(bounds);
    const bool should_stop =
        stop_predicate_ && stop_predicate_.Run(target_bounds);
    base::OnceClosure quit_closure =
        should_stop ? run_loop_.QuitClosure() : base::OnceClosure();
    GetForwardingInterface()->SetPopupBounds(target_bounds,
                                             std::move(callback));
    if (quit_closure) {
      std::move(quit_closure).Run();
    }
  }

  // RenderWidgetHostObserver:
  void RenderWidgetHostDestroyed(RenderWidgetHost* widget_host) override {
    widget_observation_.Reset();
    swapped_impl_.reset();
    run_loop_.Quit();
  }

 private:
  std::optional<
      mojo::test::ScopedSwapImplForTesting<blink::mojom::PopupWidgetHost>>
      swapped_impl_;
  base::ScopedObservation<RenderWidgetHost, RenderWidgetHostObserver>
      widget_observation_{this};
  base::RepeatingCallback<bool(const gfx::Rect&)> stop_predicate_;
  std::optional<gfx::Rect> overridden_bounds_;
  base::RunLoop run_loop_;
};

// Ensures the initial `UpdateScreenRects` IPC sent during `Init()` has been
// processed and acknowledged by the renderer before dynamically resizing the
// popup.
void WaitForPopupScreenRectsAck(RenderWidgetHostImpl* popup_widget_host) {
  base::WeakPtr<RenderWidgetHostImpl> weak_popup =
      popup_widget_host->GetWeakPtr();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !weak_popup ||
           !weak_popup->is_waiting_for_screen_rects_ack_for_testing();
  }));
}

// Opens the focused `<select>` popup in `frame_host`, waits for it to be shown
// and for its initial screen rects ack, and returns its routing ID.
int OpenSelectPopup(WebContentsImpl* web_contents_impl,
                    RenderFrameHostImpl* frame_host) {
  ShowPopupWidgetWaiter show_waiter(web_contents_impl, frame_host);
  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
  show_waiter.Wait();
  const int popup_routing_id = show_waiter.last_routing_id();
  const int process_id = frame_host->GetProcess()->GetDeprecatedID();
  RenderWidgetHostImpl* popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  if (popup_widget_host) {
    WaitForPopupScreenRectsAck(popup_widget_host);
  }
  return popup_routing_id;
}
#endif  // defined(USE_AURA)

#if BUILDFLAG(IS_MAC)

// Intercepts calls to LocalFrameHost::ShowPopupMenu method(), to override
// initial bounds (and optionally font size) and hook the `PopupMenuClient`.
class ShowPopupMenuInterceptor
    : public blink::mojom::LocalFrameHostInterceptorForTesting,
      public blink::mojom::PopupMenuClient {
 public:
  explicit ShowPopupMenuInterceptor(
      RenderFrameHostImpl* render_frame_host,
      const gfx::Rect& overriden_bounds,
      std::optional<double> overriden_font_size = std::nullopt)
      : overridden_bounds_(overriden_bounds),
        overridden_font_size_(overriden_font_size),
        swapped_impl_(
            render_frame_host->local_frame_host_receiver_for_testing(),
            this) {}

  ~ShowPopupMenuInterceptor() override = default;

  LocalFrameHost* GetForwardingInterface() override {
    return swapped_impl_.old_impl();
  }

  void Wait() { run_loop_.Run(); }

  void ShowPopupMenu(
      mojo::PendingRemote<blink::mojom::PopupMenuClient> popup_client,
      const gfx::Rect& bounds,
      double font_size,
      int32_t selected_item,
      std::vector<blink::mojom::MenuItemPtr> menu_items,
      bool right_aligned,
      bool allow_multiple_selection) override {
    CHECK(GetForwardingInterface());
    GetForwardingInterface()->ShowPopupMenu(
        receiver_.BindNewPipeAndPassRemote(), overridden_bounds_,
        overridden_font_size_.value_or(font_size), selected_item,
        std::move(menu_items), right_aligned, allow_multiple_selection);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop_.QuitClosure());
  }

  void DidAcceptIndices(const std::vector<int32_t>& indices) override {}

  void DidCancel() override {
    // Keep `receiver_` bound so tests verify explicit browser-side dismissal
    // via `PopupMenuHelper::Hide()` rather than relying on the disconnect
    // handler when a renderer ignores `DidCancel()`.
    is_cancelled_ = true;
  }

  bool is_cancelled() const { return is_cancelled_; }

 private:
  base::RunLoop run_loop_;
  bool is_cancelled_{false};
  gfx::Rect overridden_bounds_;
  std::optional<double> overridden_font_size_;
  mojo::test::ScopedSwapImplForTesting<blink::mojom::LocalFrameHost>
      swapped_impl_;
  mojo::Receiver<blink::mojom::PopupMenuClient> receiver_{this};
};

// Observes whether the native WebMenuRunner is invoked (and cancelled) for a
// WebContents, replacing AppKit's focus-dependent NSMenu tracking loop with an
// optional callback (e.g., a nested RunLoop) so tests are deterministic even
// when parallel browser tests steal application focus on macOS.
class PopupMenuAttemptObserver : public RenderWidgetHostViewCocoaObserver {
 public:
  explicit PopupMenuAttemptObserver(
      WebContents* web_contents,
      base::OnceClosure on_did_attempt_to_show_popup = {},
      base::OnceClosure on_did_cancel_popup = {})
      : RenderWidgetHostViewCocoaObserver(web_contents),
        on_did_attempt_to_show_popup_(std::move(on_did_attempt_to_show_popup)),
        on_did_cancel_popup_(std::move(on_did_cancel_popup)) {}

  void DidAttemptToShowPopup(const gfx::Rect& bounds, int index) override {
    did_attempt_to_show_popup_ = true;
    if (on_did_attempt_to_show_popup_) {
      std::move(on_did_attempt_to_show_popup_).Run();
    }
  }

  void DidCancelPopup() override {
    did_cancel_popup_ = true;
    if (on_did_cancel_popup_) {
      std::move(on_did_cancel_popup_).Run();
    }
  }

  bool did_attempt_to_show_popup() const { return did_attempt_to_show_popup_; }
  bool did_cancel_popup() const { return did_cancel_popup_; }

 private:
  bool did_attempt_to_show_popup_ = false;
  bool did_cancel_popup_ = false;
  base::OnceClosure on_did_attempt_to_show_popup_;
  base::OnceClosure on_did_cancel_popup_;
};
#endif  // BUILDFLAG(IS_MAC)

class TestContextMenuClient : public blink::mojom::ContextMenuClient {
 public:
  mojo::PendingAssociatedRemote<blink::mojom::ContextMenuClient> Bind() {
    is_closed_ = false;
    receiver_.reset();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  // blink::mojom::ContextMenuClient:
  void CustomContextMenuAction(uint32_t action) override {}
  void ContextMenuClosed(const GURL& link_followed) override {
    is_closed_ = true;
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }
  bool is_closed() const { return is_closed_; }

 private:
  bool is_closed_ = false;
  mojo::AssociatedReceiver<blink::mojom::ContextMenuClient> receiver_{this};
};

class ContextMenuTrackingDelegate : public WebContentsDelegate {
 public:
  // WebContentsDelegate:
  bool HandleContextMenu(RenderFrameHost& render_frame_host,
                         const ContextMenuParams& params) override {
    handled_ = true;
    last_params_ = params;
    return true;
  }

  void Reset() { handled_ = false; }
  bool handled() const { return handled_; }
  const ContextMenuParams& last_params() const { return last_params_; }

 private:
  bool handled_ = false;
  ContextMenuParams last_params_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserClosesPopupIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  // TODO(crbug.com/40750695): Crash when we attempt to use a mock prompt here.
  // After the ticket is fixed, remove the shortcut of getting bounds and use
  // the `MockPermissionPromptFactory` instead.
  // Create a popup widget and wait for the RenderWidgetHost to be shown.
  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);
#if BUILDFLAG(IS_MAC)
  ShowPopupMenuInterceptor show_popup_menu_interceptor(
      root_frame_host, permission_exclusion_area_bounds -
                           contents->GetContainerBounds().OffsetFromOrigin());
#else
  ShowPopupInterceptor show_popup_interceptor(contents, root_frame_host,
                                              permission_exclusion_area_bounds);
#endif  // BUILDFLAG(IS_MAC)

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

#if BUILDFLAG(IS_MAC)
  show_popup_menu_interceptor.Wait();
  ASSERT_TRUE(show_popup_menu_interceptor.is_cancelled());
#else
  show_popup_interceptor.Wait();
  ASSERT_FALSE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
#endif  // BUILDFLAG(IS_MAC)
}

// `anchor_rect`-based popup positioning (and vertical flipping via
// `kOwnedWindowAnchor`) is only used by
// `RenderWidgetHostViewAura::InitAsPopup`. Non-Aura platforms (e.g. macOS)
// ignore `anchor_rect` and position popups solely using `initial_rect` (or
// native menus via `ShowPopupMenu` for
// `<select>`).
#if defined(USE_AURA)
IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserDoesNotShowPopup_AnchorIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Initial bounds are outside the exclusion area, but the anchor rect
  // intersects it.
  gfx::Rect safe_initial_bounds(900, 600, 200, 200);
  gfx::Rect intersecting_anchor_rect = permission_exclusion_area_bounds;
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      intersecting_anchor_rect);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  EXPECT_FALSE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserDoesNotShowPopup_EffectiveAnchorBoundsIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Initial bounds and anchor rect individually do not intersect the exclusion
  // area, but the effective popup rectangle positioned below the anchor rect
  // intersects it.
  gfx::Rect safe_initial_bounds(900, 600, 200, 200);
  gfx::Rect anchor_rect_above(100, 50, 100, 20);
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      anchor_rect_above);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  EXPECT_FALSE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserDoesNotShowPopup_FlippedAnchorBoundsIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Initial bounds and anchor rect individually do not intersect the exclusion
  // area, but the vertically flipped effective popup rectangle positioned
  // above the anchor rect intersects it.
  gfx::Rect safe_initial_bounds(900, 600, 200, 200);
  gfx::Rect anchor_rect_below(100, 250, 100, 20);
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      anchor_rect_below);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  RenderWidgetHost* popup_widget_host =
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id());
  ASSERT_TRUE(popup_widget_host);
  EXPECT_FALSE(popup_widget_host->GetView()->IsShowing());

  // Updating bounds on a popup widget that was left uninitialized must run the
  // callback safely without dereferencing a null native window or showing the
  // popup.
  bool callback_ran = false;
  static_cast<blink::mojom::PopupWidgetHost*>(
      static_cast<RenderWidgetHostImpl*>(popup_widget_host))
      ->SetPopupBounds(
          gfx::Rect(900, 600, 200, 250),
          base::BindLambdaForTesting([&]() { callback_ran = true; }));
  EXPECT_TRUE(callback_ran);
  EXPECT_FALSE(popup_widget_host->GetView()->IsShowing());
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserDoesNotShowPopup_EmptyAnchorIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Initial bounds are outside the exclusion area, but an empty (0x0) anchor
  // point is within the exclusion area.
  gfx::Rect safe_initial_bounds(900, 600, 200, 200);
  gfx::Rect empty_anchor_point(150, 150, 0, 0);
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      empty_anchor_point);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  EXPECT_FALSE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserAllowsPopupOutsidePermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Initial bounds and anchor bounds are both well outside the exclusion area.
  gfx::Rect safe_initial_bounds(900, 600, 200, 200);
  gfx::Rect safe_anchor_bounds(900, 550, 200, 20);
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      safe_anchor_bounds);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  EXPECT_TRUE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
}

// A zero-width anchor is sent to the compositor as 1x1, so the popup is placed
// right below the anchor's top rather than below its height.
IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserDoesNotShowPopup_ZeroWidthAnchorIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController())
      ->set_exclusion_area_bounds_for_tests(permission_exclusion_area_bounds);

  // Placed below a 0x10000 anchor rect, or above it, the popup would not
  // intersect the exclusion area. Placed below the 1x1 anchor rect that is
  // sent instead, it does.
  gfx::Rect safe_initial_bounds(900, 600, 200, 50);
  gfx::Rect zero_width_anchor(50, 90, 0, 10000);
  ShowPopupInterceptor show_popup_interceptor(
      web_contents_impl, root_frame_host, safe_initial_bounds,
      zero_width_anchor);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  EXPECT_FALSE(
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id()));
}

// The anchor rect that places a popup on some platforms (Wayland) is moved
// below the line of death, and the popup may not be flipped above it.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       PopupAnchorConstrainedToLineOfDeath) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  const gfx::Rect view_bounds =
      web_contents_impl->GetRenderWidgetHostView()->GetViewBounds();
  const int line_of_death = view_bounds.y();
  gfx::Rect initial_bounds(view_bounds.x() + 10, line_of_death + 100, 200, 100);
  gfx::Rect anchor_above_line_of_death(view_bounds.x() + 10, line_of_death - 50,
                                       20, 20);
  ShowPopupInterceptor show_popup_interceptor(web_contents_impl,
                                              root_frame_host, initial_bounds,
                                              anchor_above_line_of_death);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_interceptor.Wait();
  RenderWidgetHost* popup =
      RenderWidgetHost::FromID(root_frame_host->GetProcess()->GetDeprecatedID(),
                               show_popup_interceptor.last_routing_id());
  ASSERT_TRUE(popup);
  // A popup window that gets its own platform window hands the anchor to it.
  aura::Window* window = popup->GetView()->GetNativeView();
  const ui::OwnedWindowAnchor* anchor =
      window->GetProperty(aura::client::kOwnedWindowAnchor);
  if (!anchor && window->parent()) {
    anchor = window->parent()->GetProperty(aura::client::kOwnedWindowAnchor);
  }
  ASSERT_TRUE(anchor);
  EXPECT_EQ(line_of_death, anchor->anchor_rect.y());
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentNone,
            anchor->constraint_adjustment);
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserClosesPopupWhenResizedToIntersectPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  RenderFrameHostImpl* root_frame_host =
      web_contents_impl->GetPrimaryFrameTree().root()->current_frame_host();

  const gfx::Rect contents_bounds = web_contents_impl->GetViewBounds();
  ASSERT_GT(contents_bounds.height(), 250);
  gfx::Rect permission_exclusion_area_bounds(contents_bounds.x() + 5,
                                             contents_bounds.y() + 5, 200, 80);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);
  base::ScopedClosureRunner clear_exclusion_area(base::BindOnce(
      &PermissionControllerImpl::set_exclusion_area_bounds_for_tests,
      base::Unretained(permission_controller), std::nullopt));

  // Place a single-item <select> near the bottom of the viewport so its initial
  // bounds and anchor do not intersect the exclusion area near the top.
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    sel.replaceChildren(new Option('Item 1'));
    sel.style.left = '10px';
    sel.style.top = (window.innerHeight - 40) + 'px';
    sel.style.width = '180px';
    sel.style.fontSize = '24px';
    sel.focus();
  )"));

  const int popup_routing_id =
      OpenSelectPopup(web_contents_impl, root_frame_host);
  const int process_id = root_frame_host->GetProcess()->GetDeprecatedID();
  RenderWidgetHostImpl* popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);
  ASSERT_TRUE(popup_widget_host->GetView());
  ASSERT_TRUE(popup_widget_host->GetView()->IsShowing());
  EXPECT_FALSE(permission_exclusion_area_bounds.Intersects(
      popup_widget_host->GetView()->GetViewBounds()));

  SetPopupBoundsWaiter bounds_waiter(popup_widget_host);

  // Dynamically add enough options so the open popup flips upward to the top of
  // the viewport, intersecting the permission exclusion area.
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    for (let i = 2; i <= 35; ++i) {
      sel.add(new Option('Item ' + i));
    }
  )"));

  bounds_waiter.Wait();
  EXPECT_FALSE(RenderWidgetHost::FromID(process_id, popup_routing_id));
  EXPECT_TRUE(web_contents_impl->GetPopupWidgets().empty());
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserClosesResizedPopup_FlippedAnchorBoundsIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  RenderFrameHostImpl* root_frame_host =
      web_contents_impl->GetPrimaryFrameTree().root()->current_frame_host();

  const gfx::Rect contents_bounds = web_contents_impl->GetViewBounds();
  ASSERT_GT(contents_bounds.height(), 350);
  gfx::Rect permission_exclusion_area_bounds(contents_bounds.x() + 10,
                                             contents_bounds.y() + 10, 150, 90);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);
  base::ScopedClosureRunner clear_exclusion_area(base::BindOnce(
      &PermissionControllerImpl::set_exclusion_area_bounds_for_tests,
      base::Unretained(permission_controller), std::nullopt));

  // Position a single-item <select> below the exclusion area so neither its
  // initial 1-row bounds nor its flipped 1-row placement intersects the
  // exclusion area.
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    sel.replaceChildren(new Option('Item 1'));
    sel.style.left = '15px';
    sel.style.top = '150px';
    sel.style.width = '120px';
    sel.focus();
  )"));

  const int popup_routing_id =
      OpenSelectPopup(web_contents_impl, root_frame_host);
  const int process_id = root_frame_host->GetProcess()->GetDeprecatedID();
  RenderWidgetHostImpl* popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);
  ASSERT_TRUE(popup_widget_host->GetView());
  ASSERT_TRUE(popup_widget_host->GetView()->IsShowing());
  const int initial_height =
      popup_widget_host->GetView()->GetViewBounds().height();

  // Add options so the popup grows downward below the anchor (direct bounds do
  // not intersect the exclusion area), while the vertically flipped anchor
  // placement above y=150 intersects [10, 100).
  bool observed_non_intersecting_resize = false;
  SetPopupBoundsWaiter bounds_waiter(
      popup_widget_host,
      base::BindLambdaForTesting([&](const gfx::Rect& bounds) {
        if (bounds.height() > initial_height) {
          EXPECT_FALSE(permission_exclusion_area_bounds.Intersects(bounds));
          observed_non_intersecting_resize = true;
        }
        return false;
      }));
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    for (let i = 2; i <= 8; ++i) {
      sel.add(new Option('Item ' + i));
    }
  )"));

  bounds_waiter.Wait();
  EXPECT_TRUE(observed_non_intersecting_resize);
  EXPECT_FALSE(RenderWidgetHost::FromID(process_id, popup_routing_id));
  EXPECT_TRUE(web_contents_impl->GetPopupWidgets().empty());
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserClosesSubframePopupResizedToIntersectPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = web_contents_impl->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child_node = root->child_at(0);

  GURL subframe_select_url(embedded_test_server()->GetURL(
      "b.com", "/site_isolation/page-with-select.html"));
  ASSERT_TRUE(NavigateToURLFromRenderer(child_node, subframe_select_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  RenderFrameHostImpl* child_rfh = child_node->current_frame_host();
  ASSERT_EQ(true, EvalJs(child_rfh, R"(
    new Promise(resolve => {
      const select = document.querySelector('select');
      select.replaceChildren(new Option('Item 1'));
      const observer = new IntersectionObserver(entries => {
        if (entries[0].isIntersecting &&
            entries[0].intersectionRect.width > 0) {
          observer.disconnect();
          resolve(true);
        }
      });
      observer.observe(select);
    })
  )"));

  const gfx::Rect contents_bounds = web_contents_impl->GetViewBounds();
  gfx::Rect permission_exclusion_area_bounds(contents_bounds.x() + 10,
                                             contents_bounds.y() + 10, 100, 80);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      child_rfh->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);
  base::ScopedClosureRunner clear_exclusion_area(base::BindOnce(
      &PermissionControllerImpl::set_exclusion_area_bounds_for_tests,
      base::Unretained(permission_controller), std::nullopt));

  gfx::Rect safe_initial_bounds(contents_bounds.x() + 300,
                                contents_bounds.y() + 200, 150, 40);
  gfx::Rect safe_anchor_bounds(contents_bounds.x() + 300,
                               contents_bounds.y() + 180, 150, 20);
  int popup_routing_id = IPC::mojom::kRoutingIdNone;
  {
    ShowPopupInterceptor show_popup_interceptor(
        web_contents_impl, child_rfh, safe_initial_bounds, safe_anchor_bounds);
    input::NativeWebKeyboardEvent event(
        blink::WebKeyboardEvent::Type::kChar,
        blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    event.text[0] = ' ';
    ASSERT_TRUE(ExecJs(child_rfh, "focusSelectMenu();"));
    child_rfh->GetRenderWidgetHost()->ForwardKeyboardEvent(event);
    show_popup_interceptor.Wait();
    popup_routing_id = show_popup_interceptor.last_routing_id();
  }

  const int process_id = child_rfh->GetProcess()->GetDeprecatedID();
  RenderWidgetHostImpl* popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);
  ASSERT_TRUE(popup_widget_host->GetView());
  ASSERT_TRUE(popup_widget_host->GetView()->IsShowing());

  WaitForPopupScreenRectsAck(popup_widget_host);
  popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);

  SetPopupBoundsWaiter bounds_waiter(popup_widget_host, /*stop_predicate=*/{},
                                     permission_exclusion_area_bounds);
  ASSERT_TRUE(ExecJs(child_rfh,
                     "document.querySelector('select').add(new Option('D'));"));
  bounds_waiter.Wait();

  EXPECT_FALSE(RenderWidgetHost::FromID(process_id, popup_routing_id));
  EXPECT_TRUE(web_contents_impl->GetPopupWidgets().empty());
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserAllowsResizedPopupOutsidePermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  RenderFrameHostImpl* root_frame_host =
      web_contents_impl->GetPrimaryFrameTree().root()->current_frame_host();

  const gfx::Rect contents_bounds = web_contents_impl->GetViewBounds();
  ASSERT_GT(contents_bounds.width(), 400);
  gfx::Rect permission_exclusion_area_bounds(contents_bounds.x() + 10,
                                             contents_bounds.y() + 10, 150, 80);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);
  base::ScopedClosureRunner clear_exclusion_area(base::BindOnce(
      &PermissionControllerImpl::set_exclusion_area_bounds_for_tests,
      base::Unretained(permission_controller), std::nullopt));

  // Place a single-item <select> horizontally to the right of the exclusion
  // area so neither initial nor grown bounds intersect it.
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    sel.replaceChildren(new Option('Item 1'));
    sel.style.left = '220px';
    sel.style.top = '20px';
    sel.style.width = '120px';
    sel.focus();
  )"));

  const int popup_routing_id =
      OpenSelectPopup(web_contents_impl, root_frame_host);
  const int process_id = root_frame_host->GetProcess()->GetDeprecatedID();
  RenderWidgetHostImpl* popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);
  ASSERT_TRUE(popup_widget_host->GetView());
  ASSERT_TRUE(popup_widget_host->GetView()->IsShowing());
  const int initial_height =
      popup_widget_host->GetView()->GetViewBounds().height();

  SetPopupBoundsWaiter bounds_waiter(
      popup_widget_host,
      base::BindLambdaForTesting([&](const gfx::Rect& bounds) {
        return bounds.height() > initial_height;
      }));

  // Dynamically add options and verify the popup grows and remains open.
  ASSERT_TRUE(ExecJs(root_frame_host, R"(
    const sel = document.querySelector('select');
    for (let i = 2; i <= 6; ++i) {
      sel.add(new Option('Item ' + i));
    }
  )"));

  bounds_waiter.Wait();
  popup_widget_host =
      RenderWidgetHostImpl::FromID(process_id, popup_routing_id);
  ASSERT_TRUE(popup_widget_host);
  EXPECT_TRUE(popup_widget_host->GetView()->IsShowing());
  EXPECT_GT(popup_widget_host->GetView()->GetViewBounds().height(),
            initial_height);
}
#endif  // defined(USE_AURA)

#if BUILDFLAG(IS_MAC)
// Variant of the above where no permission prompt is showing when the popup
// opens, but one appears while the native menu's nested run loop is active.
// The browser should detect the new prompt and dismiss the open popup.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserClosesOpenPopupWhenPermissionPromptAppears) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  // Simulate a permission prompt being shown only after the popup has opened
  // and entered its nested run loop. Use a default (non-forcing) nested
  // RunLoop via PopupMenuAttemptObserver rather than AppKit's NSMenu tracking
  // loop, which aborts immediately if a parallel test process steals app focus.
  base::RunLoop nested_menu_run_loop;
  PopupMenuAttemptObserver popup_observer(
      contents, base::BindLambdaForTesting([&]() {
        // Verify DisplayPopupMenu() holds
        // ScopedAllowApplicationTasksInNativeNestedLoop so the occlusion timer
        // can run while a native menu tracking loop is active.
        ASSERT_TRUE(base::CurrentThread::Get()
                        ->ApplicationTasksAllowedInNativeNestedLoop());
        permission_controller->set_exclusion_area_bounds_for_tests(
            permission_exclusion_area_bounds);
        nested_menu_run_loop.Run();
      }),
      nested_menu_run_loop.QuitClosure());
  ShowPopupMenuInterceptor show_popup_menu_interceptor(
      root_frame_host, permission_exclusion_area_bounds -
                           contents->GetContainerBounds().OffsetFromOrigin());

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_menu_interceptor.Wait();
  EXPECT_TRUE(popup_observer.did_attempt_to_show_popup());
  EXPECT_TRUE(popup_observer.did_cancel_popup());
  EXPECT_TRUE(show_popup_menu_interceptor.is_cancelled());

  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}

// Regression test for https://crbug.com/513993394: on macOS, AppKit sizes and
// positions native NSMenu windows independently of the renderer-supplied anchor
// rect (e.g., via large font sizes), so the browser must suppress the popup
// whenever a permission prompt is showing even if the anchor rect is outside
// the prompt's exclusion area.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserSuppressesPopupOutsidePermissionPromptBounds) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);

  // Place a 1x1 anchor well outside the exclusion area with a large font size.
  gfx::Rect non_intersecting_bounds =
      gfx::Rect(300, 300, 1, 1) -
      contents->GetContainerBounds().OffsetFromOrigin();
  PopupMenuAttemptObserver popup_observer(contents);
  ShowPopupMenuInterceptor show_popup_menu_interceptor(
      root_frame_host, non_intersecting_bounds, /*overriden_font_size=*/500.0);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_menu_interceptor.Wait();
  EXPECT_TRUE(show_popup_menu_interceptor.is_cancelled());
  EXPECT_FALSE(popup_observer.did_attempt_to_show_popup());

  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}

// Variant of `BrowserClosesOpenPopupWhenPermissionPromptAppears` where the
// popup's anchor rect lies outside the permission prompt exclusion area.
IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserClosesOpenPopupOutsidePermissionPromptBoundsWhenPromptAppears) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/site_isolation/page-with-select.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());

  gfx::Rect permission_exclusion_area_bounds(100, 100, 100, 100);
  gfx::Rect non_intersecting_bounds =
      gfx::Rect(300, 300, 1, 1) -
      contents->GetContainerBounds().OffsetFromOrigin();
  base::RunLoop nested_menu_run_loop;
  PopupMenuAttemptObserver popup_observer(
      contents, base::BindLambdaForTesting([&]() {
        ASSERT_TRUE(base::CurrentThread::Get()
                        ->ApplicationTasksAllowedInNativeNestedLoop());
        permission_controller->set_exclusion_area_bounds_for_tests(
            permission_exclusion_area_bounds);
        nested_menu_run_loop.Run();
      }),
      nested_menu_run_loop.QuitClosure());
  ShowPopupMenuInterceptor show_popup_menu_interceptor(root_frame_host,
                                                       non_intersecting_bounds);

  input::NativeWebKeyboardEvent event(
      blink::WebKeyboardEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.text[0] = ' ';
  EXPECT_TRUE(ExecJs(root_frame_host, "focusSelectMenu();"));
  root_frame_host->GetRenderWidgetHost()->ForwardKeyboardEvent(event);

  show_popup_menu_interceptor.Wait();
  EXPECT_TRUE(popup_observer.did_attempt_to_show_popup());
  EXPECT_TRUE(popup_observer.did_cancel_popup());
  EXPECT_TRUE(show_popup_menu_interceptor.is_cancelled());

  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}
#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserClosesContextMenuIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect client_area = contents->GetContainerBounds();
  gfx::Rect permission_exclusion_area_bounds(client_area.x() + 50,
                                             client_area.y() + 50, 100, 100);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);

  ContextMenuTrackingDelegate delegate;
  contents->SetDelegate(&delegate);

  TestContextMenuClient context_menu_client;
  blink::UntrustworthyContextMenuParams params;
  params.x = 75;
  params.y = 75;
  root_frame_host->ShowContextMenu(context_menu_client.Bind(), params);
  context_menu_client.FlushForTesting();

  EXPECT_FALSE(delegate.handled());
  EXPECT_TRUE(context_menu_client.is_closed());

  blink::UntrustworthyContextMenuParams negative_params;
  negative_params.x = 15;
  negative_params.y = -40;
  root_frame_host->ShowContextMenu(context_menu_client.Bind(), negative_params);
  context_menu_client.FlushForTesting();

  EXPECT_FALSE(delegate.handled());
  EXPECT_TRUE(context_menu_client.is_closed());

  blink::UntrustworthyContextMenuParams far_oob_params;
  far_oob_params.x = client_area.width() + 500;
  far_oob_params.y = client_area.height() + 500;
  root_frame_host->ShowContextMenu(context_menu_client.Bind(), far_oob_params);
  context_menu_client.FlushForTesting();

  EXPECT_FALSE(delegate.handled());
  EXPECT_TRUE(context_menu_client.is_closed());

  contents->SetDelegate(nullptr);
  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostSitePerProcessTest,
                       BrowserAllowsContextMenuOutsidePermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* root_frame_host = root->current_frame_host();

  gfx::Rect client_area = contents->GetContainerBounds();
  gfx::Rect permission_exclusion_area_bounds(client_area.x() + 100,
                                             client_area.y() + 100, 100, 100);
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      root_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);

  ContextMenuTrackingDelegate delegate;
  contents->SetDelegate(&delegate);

  TestContextMenuClient context_menu_client;
  blink::UntrustworthyContextMenuParams params;
  params.x = 20;
  params.y = 20;
  root_frame_host->ShowContextMenu(context_menu_client.Bind(), params);
  context_menu_client.FlushForTesting();

  EXPECT_TRUE(delegate.handled());
  EXPECT_FALSE(context_menu_client.is_closed());
  EXPECT_EQ(delegate.last_params().x, 20);
  EXPECT_EQ(delegate.last_params().y, 20);

  // When no permission prompt is active, out-of-bounds coordinates are clamped
  // to the container bounds.
  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
  delegate.Reset();
  blink::UntrustworthyContextMenuParams oob_params;
  oob_params.x = -25;
  oob_params.y = client_area.height() + 100;
  root_frame_host->ShowContextMenu(context_menu_client.Bind(), oob_params);
  context_menu_client.FlushForTesting();

  EXPECT_TRUE(delegate.handled());
  EXPECT_FALSE(context_menu_client.is_closed());
  EXPECT_EQ(delegate.last_params().x, 0);
  EXPECT_EQ(delegate.last_params().y, client_area.height());

  contents->SetDelegate(nullptr);
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostSitePerProcessTest,
    BrowserClosesOopifContextMenuIntersectsPermissionPrompt) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());

  auto* contents = static_cast<WebContentsImpl*>(web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  RenderFrameHostImpl* child_frame_host =
      root->child_at(0)->current_frame_host();
  WaitForHitTestData(child_frame_host);

  RenderWidgetHostViewBase* child_view = child_frame_host->GetView();
  ASSERT_TRUE(child_view);
  RenderWidgetHostViewBase* root_view = child_view->GetRootView();
  ASSERT_TRUE(root_view);
  ASSERT_NE(child_view, root_view);

  gfx::PointF root_point_f;
  ASSERT_TRUE(child_view->TransformPointToCoordSpaceForView(
      gfx::PointF(10, 10), root_view, &root_point_f));
  const gfx::Point root_point = gfx::ToRoundedPoint(root_point_f);

  gfx::Rect client_area = contents->GetContainerBounds();
  gfx::Rect permission_exclusion_area_bounds(
      client_area.x() + root_point.x() - 10,
      client_area.y() + root_point.y() - 10, 40, 40);
  ASSERT_FALSE(permission_exclusion_area_bounds.Contains(client_area.x() + 10,
                                                         client_area.y() + 10));
  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      child_frame_host->GetBrowserContext()->GetPermissionController());
  permission_controller->set_exclusion_area_bounds_for_tests(
      permission_exclusion_area_bounds);

  ContextMenuTrackingDelegate delegate;
  contents->SetDelegate(&delegate);

  TestContextMenuClient context_menu_client;
  blink::UntrustworthyContextMenuParams params;
  params.x = 10;
  params.y = 10;
  child_frame_host->ShowContextMenu(context_menu_client.Bind(), params);
  context_menu_client.FlushForTesting();

  EXPECT_FALSE(delegate.handled());
  EXPECT_TRUE(context_menu_client.is_closed());

  contents->SetDelegate(nullptr);
  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Tests that `window.screen` dimensions match the display, not the viewport,
// while the frame is fullscreen. See crbug.com/1367416
IN_PROC_BROWSER_TEST_F(RenderWidgetHostBrowserTest, FullscreenSize) {
  // Check initial dimensions before entering fullscreen.
  ASSERT_FALSE(shell()->IsFullscreenForTabOrPending(web_contents()));
  ASSERT_FALSE(web_contents()->IsFullscreen());
  WaitForVisualPropertiesAck();
  EXPECT_EQ(host()->GetScreenInfo().rect.size().ToString(),
            EvalJs(web_contents(), "`${screen.width}x${screen.height}`"));

  // Enter fullscreen; Content Shell does not resize the viewport to fill the
  // screen in fullscreen on some platforms.
  constexpr char kEnterFullscreenScript[] = R"JS(
    document.documentElement.requestFullscreen().then(() => {
        return !!document.fullscreenElement;
    });
  )JS";
  ASSERT_TRUE(EvalJs(web_contents(), kEnterFullscreenScript).ExtractBool());

  // `window.screen` dimensions match the display size.
  EXPECT_EQ(host()->GetScreenInfo().rect.size().ToString(),
            EvalJs(web_contents(), "`${screen.width}x${screen.height}`"));

  // Check dimensions again after exiting fullscreen.
  constexpr char kExitFullscreenScript[] = R"JS(
    document.exitFullscreen().then(() => {
        return !document.fullscreenElement;
    });
  )JS";
  ASSERT_TRUE(EvalJs(web_contents(), kExitFullscreenScript).ExtractBool());
  ASSERT_FALSE(web_contents()->IsFullscreen());
  EXPECT_EQ(host()->GetScreenInfo().rect.size().ToString(),
            EvalJs(web_contents(), "`${screen.width}x${screen.height}`"));
}

class RenderWidgetHostFoldableCSSTest : public RenderWidgetHostBrowserTest {
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }
};

// Tests that when a video element goes fullscreen and uses the default
// fullscreen UA stylesheet (in blink/core/css/fullscreen.css) the viewport
// segments MQs and env variables are correctly working.
IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostFoldableCSSTest,
    ViewportSegmentsWorksInUAFullscreenCSSAfterEnteringFullscreen) {
  const char kTestPageURL[] =
      R"HTML(data:text/html,<!DOCTYPE html>
      <video id='video'></video>)HTML";
  EXPECT_TRUE(NavigateToURL(shell(), GURL(kTestPageURL)));
  // Check initial state before entering fullscreen.
  ASSERT_FALSE(shell()->IsFullscreenForTabOrPending(web_contents()));
  ASSERT_FALSE(web_contents()->IsFullscreen());
  constexpr char kEnterFullscreenScript[] = R"JS(
    document.querySelector('video').requestFullscreen().then(() => {
        return !!document.fullscreenElement;
    });
  )JS";
  // Initial state. This will ensure that no display feature/viewport segments
  // are coming from the platform.
  view()->OverrideDisplayFeatureForEmulation(nullptr);
  ASSERT_TRUE(EvalJs(web_contents(), kEnterFullscreenScript).ExtractBool());

  // Changing the display feature/viewport segments without leaving fullscreen
  // should update the video element.
  const gfx::Size root_view_size = view()->GetVisibleViewportSize();
  const int kDisplayFeatureLength = 10;
  int offset = root_view_size.width() / 2 - kDisplayFeatureLength / 2;
  DisplayFeature emulated_display_feature{
      DisplayFeature::Orientation::kVertical, offset,
      /* mask_length */ kDisplayFeatureLength};
  view()->OverrideDisplayFeatureForEmulation(&emulated_display_feature);
  WaitForVisualPropertiesAck();
  EXPECT_EQ(base::NumberToString(offset) + "px",
            EvalJs(shell(), "getComputedStyle(video).width").ExtractString());
  // Rounding of GetVisibleViewportSize in the presence of a non-integer
  // devicePixelRatio device can make this off by one vs the video height.
  EXPECT_NEAR(
      root_view_size.height(),
      EvalJs(shell(), "parseInt(getComputedStyle(video).height)").ExtractInt(),
      1);

  emulated_display_feature.orientation =
      DisplayFeature::Orientation::kHorizontal;
  offset = root_view_size.height() / 2 - kDisplayFeatureLength / 2;
  emulated_display_feature.offset = offset;
  view()->OverrideDisplayFeatureForEmulation(&emulated_display_feature);
  WaitForVisualPropertiesAck();
  EXPECT_EQ(base::NumberToString(offset) + "px",
            EvalJs(shell(), "getComputedStyle(video).height").ExtractString());
  EXPECT_NEAR(
      root_view_size.width(),
      EvalJs(shell(), "parseInt(getComputedStyle(video).width)").ExtractInt(),
      1);

  // No display feature/viewport segments are set, the video should go
  // fullscreen.
  view()->OverrideDisplayFeatureForEmulation(nullptr);
  WaitForVisualPropertiesAck();
  // Rounding of GetVisibleViewportSize in the presence of a non-integer
  // devicePixelRatio device can make this off by one vs the video height.
  EXPECT_NEAR(
      root_view_size.height(),
      EvalJs(shell(), "parseInt(getComputedStyle(video).height)").ExtractInt(),
      1);
  EXPECT_NEAR(
      root_view_size.width(),
      EvalJs(shell(), "parseInt(getComputedStyle(video).width)").ExtractInt(),
      1);

  constexpr char kExitFullscreenScript[] = R"JS(
    document.exitFullscreen().then(() => {
        return !document.fullscreenElement;
    });
  )JS";
  ASSERT_TRUE(EvalJs(web_contents(), kExitFullscreenScript).ExtractBool());
  ASSERT_FALSE(web_contents()->IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(
    RenderWidgetHostFoldableCSSTest,
    ViewportSegmentsWorksInUAFullscreenCSSBeforeEnteringFullscreen) {
  const char kTestPageURL[] =
      R"HTML(data:text/html,<!DOCTYPE html>
      <video id='video'></video>)HTML";
  EXPECT_TRUE(NavigateToURL(shell(), GURL(kTestPageURL)));
  // Check initial state before entering fullscreen.
  ASSERT_FALSE(shell()->IsFullscreenForTabOrPending(web_contents()));
  ASSERT_FALSE(web_contents()->IsFullscreen());
  constexpr char kEnterFullscreenScript[] = R"JS(
    document.querySelector('video').requestFullscreen().then(() => {
        return !!document.fullscreenElement;
    });
  )JS";

  const gfx::Size root_view_size = view()->GetVisibleViewportSize();
  const int kDisplayFeatureLength = 10;
  int offset = root_view_size.height() / 2 - kDisplayFeatureLength / 2;
  DisplayFeature emulated_display_feature{
      DisplayFeature::Orientation::kHorizontal, offset,
      /* mask_length */ kDisplayFeatureLength};
  view()->OverrideDisplayFeatureForEmulation(&emulated_display_feature);
  WaitForVisualPropertiesAck();
  ASSERT_TRUE(EvalJs(web_contents(), kEnterFullscreenScript).ExtractBool());
  EXPECT_EQ(base::NumberToString(offset) + "px",
            EvalJs(shell(), "getComputedStyle(video).height").ExtractString());
  EXPECT_NEAR(
      root_view_size.width(),
      EvalJs(shell(), "parseInt(getComputedStyle(video).width)").ExtractInt(),
      1);
}

// TODO(crbug.com/554213904): Re-enable this test
#if BUILDFLAG(IS_LINUX)
#define MAYBE_FoldablesCSSWithReload DISABLED_FoldablesCSSWithReload
#else
#define MAYBE_FoldablesCSSWithReload FoldablesCSSWithReload
#endif
IN_PROC_BROWSER_TEST_F(RenderWidgetHostFoldableCSSTest,
                       MAYBE_FoldablesCSSWithReload) {
  const char kTestPageURL[] =
      R"HTML(data:text/html,<!DOCTYPE html>
      <style>
        @media (horizontal-viewport-segments: 2) and
               (vertical-viewport-segments: 1) {
          div { margin-left: env(viewport-segment-right 0 0, 10px); }
        }
      </style>
      <div id='target'></div>)HTML";

  LoadStopObserver load_stop_observer(shell()->web_contents());
  EXPECT_TRUE(NavigateToURL(shell(), GURL(kTestPageURL)));
  load_stop_observer.Wait();

  const gfx::Size root_view_size = view()->GetVisibleViewportSize();
  const int kDisplayFeatureLength = 10;
  const int offset = root_view_size.width() / 2 - kDisplayFeatureLength / 2;
  DisplayFeature emulated_display_feature{
      DisplayFeature::Orientation::kVertical, offset,
      /* mask_length */ kDisplayFeatureLength};
  view()->OverrideDisplayFeatureForEmulation(&emulated_display_feature);

  EXPECT_EQ(
      base::NumberToString(emulated_display_feature.offset) + "px",
      EvalJs(shell(), "getComputedStyle(target).marginLeft").ExtractString());

  // Ensure that the environment variables have the correct values in the new
  // document that is created on reloading the page.
  LoadStopObserver load_stop_observer2(shell()->web_contents());
  TestNavigationManager navigation_manager(shell()->web_contents(),
                                           GURL(kTestPageURL));
  shell()->Reload();
  EXPECT_TRUE(navigation_manager.WaitForResponse());
  if (ShouldCreateNewHostForAllFrames()) {
    // When RenderDocument is enabled, a new RenderWidgetHost will be created
    // after the reload, so we need to call SynchronizeVisualProperties() again.
    RenderWidgetHostImpl* target_rwh = static_cast<RenderWidgetHostImpl*>(
        navigation_manager.GetNavigationHandle()
            ->GetRenderFrameHost()
            ->GetRenderWidgetHost());
    target_rwh->GetView()->OverrideDisplayFeatureForEmulation(
        &emulated_display_feature);
  }
  EXPECT_TRUE(navigation_manager.WaitForNavigationFinished());
  load_stop_observer2.Wait();

  EXPECT_EQ(
      base::NumberToString(emulated_display_feature.offset) + "px",
      EvalJs(shell(), "getComputedStyle(target).marginLeft").ExtractString());
}

class RenderWidgetHostDelegatedInkMetadataTest
    : public RenderWidgetHostTouchEmulatorBrowserTest {
 public:
  RenderWidgetHostDelegatedInkMetadataTest() = default;
  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    LoadStopObserver load_stop_observer(shell()->web_contents());
    EXPECT_TRUE(
        NavigateToURL(shell(), GURL(R"HTML(data:text/html,<!DOCTYPE html>
      <body> <canvas id="board" width="400" height="400"></canvas> </body>
    )HTML")));
    load_stop_observer.Wait();
    SimulateEndOfPaintHoldingOnPrimaryMainFrame(shell()->web_contents());
  }

  // Use real timestamps rather than the +100ms synthetic step from
  // RenderWidgetHostTouchEmulatorBrowserTest; otherwise fast test runs can
  // generate events with timestamps in the future relative to frame
  // presentation time, tripping a DCHECK in CompositorFrameReporter.
  base::TimeTicks GetNextSimulatedEventTime() override {
    return ui::EventTimeForNow();
  }

 protected:
  void WaitForDelegatedInkMetadata(
      RenderFrameSubmissionObserver& frame_observer) {
    // The mouse event is not necessarily routed in the first frame that is
    // generated. Generate frames until the mouse event and canvas paint is
    // routed to the compositor.
    do {
      frame_observer.WaitForMetadataChange();
    } while (!frame_observer.LastRenderFrameMetadata()
                  .delegated_ink_metadata.has_value() &&
             frame_observer.render_frame_count() <= kMaxFrames);
    frame_observer.ResetCounter();
  }

 private:
  static constexpr int kMaxFrames = 3;
};

// Confirm that using the |updateInkTrailStartPoint| JS API results in the
// |request_points_for_delegated_ink_| flag being set on the RWHVB.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostDelegatedInkMetadataTest,
                       FlagGetsSetFromRenderFrameMetadata) {
  ASSERT_TRUE(ExecJs(shell()->web_contents(), R"(
    let ctx = board.getContext('2d');
    let presenter = null;
    navigator.ink.requestPresenter().then(e => { presenter = e; });
    const pointSize = 15;
    const style = { color: 'rgb(255,0,0)', diameter: pointSize };

    board.addEventListener('pointermove', event => {
        // Paint on the canvas to force damage and new frames generation.
        ctx.fillstyle = 'rgb(0,255,0)';
        ctx.fillRect(event.clientX, event.clientY - board
                .getBoundingClientRect().top, pointSize, pointSize);
        presenter.updateInkTrailStartPoint(event, style);
    });
  )"));
  RenderFrameMetadataProviderImpl* metadata_provider =
      host()->render_frame_metadata_provider();
  RenderFrameSubmissionObserver frame_observer(metadata_provider);
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 10, 0,
                           false);
  WaitForDelegatedInkMetadata(frame_observer);

  EXPECT_TRUE(metadata_provider->LastRenderFrameMetadata()
                  .delegated_ink_metadata.value()
                  .delegated_ink_is_hovering);

  // Confirm that the state of hover changing on the next produced delegated ink
  // metadata results in a new RenderFrameMetadata being sent, with
  // |delegated_ink_hovering| false.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 20, 20,
                           blink::WebInputEvent::kLeftButtonDown, false);
  WaitForDelegatedInkMetadata(frame_observer);

  EXPECT_FALSE(metadata_provider->LastRenderFrameMetadata()
                   .delegated_ink_metadata.value()
                   .delegated_ink_is_hovering);

  // Confirm that the flag is set back to false when the JS API isn't called.
  RunUntilInputProcessed(host());
  const cc::RenderFrameMetadata& last_metadata =
      metadata_provider->LastRenderFrameMetadata();
  EXPECT_FALSE(last_metadata.delegated_ink_metadata.has_value());

  // Finally, confirm that a change in hovering state (pointerdown to pointerup
  // here) without a call to updateInkTrailStartPoint doesn't cause a new
  // RenderFrameMetadata to be sent.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 20, 20, 0,
                           false);
  RunUntilInputProcessed(host());
  EXPECT_EQ(last_metadata, metadata_provider->LastRenderFrameMetadata());
}

// If the DelegatedInkTrailPresenter creates a metadata that has the same
// timestamp as the previous one, it does not set the metadata.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostDelegatedInkMetadataTest,
                       DuplicateMetadata) {
  ASSERT_TRUE(ExecJs(shell()->web_contents(), R"(
    let ctx = board.getContext('2d');
    let presenter = null;
    navigator.ink.requestPresenter().then(e => { presenter = e; });
    const pointSize = 15;
    const style = { color: 'rgb(255,0,0)', diameter: pointSize };
    let first_move_event = null;

    board.addEventListener('pointermove', event => {
        // Paint on the canvas to force damage and new frames generation.
        ctx.fillstyle = 'rgb(0,255,0)';
        ctx.fillRect(event.clientX, event.clientY - board
                .getBoundingClientRect().top, pointSize, pointSize);
        if (first_move_event == null) {
          first_move_event = event;
        }
        presenter.updateInkTrailStartPoint(first_move_event, style);
    });
  )"));

  RenderFrameMetadataProviderImpl* metadata_provider =
      host()->render_frame_metadata_provider();
  RenderFrameSubmissionObserver frame_observer(metadata_provider);
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 10, 10, 0,
                           false);

  WaitForDelegatedInkMetadata(frame_observer);
  EXPECT_TRUE(metadata_provider->LastRenderFrameMetadata()
                  .delegated_ink_metadata.value()
                  .delegated_ink_is_hovering);

  // Confirm metadata has no value when updateInkTrailStartPoint is called
  // with the same event.
  SimulateRoutedMouseEvent(blink::WebInputEvent::Type::kMouseMove, 20, 20,
                           blink::WebInputEvent::kLeftButtonDown, false);
  RunUntilInputProcessed(host());
  EXPECT_FALSE(metadata_provider->LastRenderFrameMetadata()
                   .delegated_ink_metadata.has_value());
}

#if BUILDFLAG(IS_ANDROID)
namespace {

class LocalSurfaceIdChangedObserver
    : public RenderFrameMetadataProvider::Observer {
 public:
  explicit LocalSurfaceIdChangedObserver(
      bool expect_newer_id,
      const viz::LocalSurfaceId& local_surface_id,
      RenderFrameMetadataProviderImpl* provider)
      : expect_newer_id_(expect_newer_id),
        current_id_(local_surface_id),
        provider_(provider) {
    provider_->AddObserver(this);
  }
  ~LocalSurfaceIdChangedObserver() override { provider_->RemoveObserver(this); }

  // `RenderFrameMetadataProvider::Observer`:
  void OnRenderFrameMetadataChangedBeforeActivation(
      const cc::RenderFrameMetadata& metadata) override {
    if (!metadata.local_surface_id.has_value()) {
      return;
    }
    if (expect_newer_id_ &&
        !metadata.local_surface_id->IsNewerThan(current_id_)) {
      // Only record the first newer id.
      return;
    }
    if (!expect_newer_id_) {
      // Fail immediately instead of timing out.
      ASSERT_FALSE(metadata.local_surface_id->IsNewerThan(current_id_));
      if (metadata.local_surface_id != current_id_) {
        // Only record the first id that's the same.
        return;
      }
    }
    observed_id_ = metadata.local_surface_id.value();
    if (run_loop_) {
      run_loop_->Quit();
    }
  }
  void OnRenderFrameMetadataChangedAfterActivation(
      base::TimeTicks activation_time) override {}
  void OnRenderFrameSubmission() override {}
  void OnLocalSurfaceIdChanged(
      const cc::RenderFrameMetadata& metadata) override {}

  [[nodiscard]] bool WaitForExpectedLocalSurfaceIdUpdate(
      const viz::LocalSurfaceId& expected_id) {
    // If `OnRenderFrameMetadataChangedBeforeActivation()` is called before
    // `WaitForExpectedLocalSurfaceIdUpdate()`.
    if (observed_id_.is_valid()) {
      return observed_id_ == expected_id;
    }
    CHECK(!run_loop_);
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
    return observed_id_ == expected_id;
  }

  const viz::LocalSurfaceId& observed_id() const { return observed_id_; }

 private:
  const bool expect_newer_id_;
  const viz::LocalSurfaceId current_id_;
  const raw_ptr<RenderFrameMetadataProviderImpl> provider_;
  std::unique_ptr<base::RunLoop> run_loop_;
  viz::LocalSurfaceId observed_id_ = viz::LocalSurfaceId{};
};

}  // namespace

class RenderWidgetHostSameDocNavUpdatesLocalSurfaceIdTest
    : public RenderWidgetHostBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  RenderWidgetHostSameDocNavUpdatesLocalSurfaceIdTest() = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    auto preferences = web_contents()->GetOrCreateWebPreferences();
    preferences.should_screenshot_on_mainframe_same_doc_navigation = GetParam();
    web_contents()->SetWebPreferences(preferences);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    RenderWidgetHostBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kForcePrefersNoReducedMotion);
  }
};

// Assert that with `IncrementLocalSurfaceIdForMainframeSameDocNavigation`
// enabled, the `LocalSurfaceId` will be updated for same-doc navigations.
IN_PROC_BROWSER_TEST_P(RenderWidgetHostSameDocNavUpdatesLocalSurfaceIdTest,
                       SameDocNavigationUpdatesLocalSurfaceId) {
  bool increment_local_surface_id = GetParam();
  ASSERT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(
                                         "/session_history/fragment.html")));
  // Changes the background color when navigate to "fragment.html#a".
  ASSERT_TRUE(ExecJs(web_contents(), R"(
    window.addEventListener("hashchange", (event) => {
      document.body.style.background = 'red';
    })
  )"));
  // Get the current LocalSurfaceId of the mainframe.
  const viz::LocalSurfaceId& id_before_nav = view()->GetLocalSurfaceId();
  LocalSurfaceIdChangedObserver obs(
      increment_local_surface_id, id_before_nav,
      view()->host()->render_frame_metadata_provider());
  viz::LocalSurfaceId expected;
  if (increment_local_surface_id) {
    // Expect the child component of the LocalSurfaceId is incremented by one,
    // as the result of the same-doc navigation to #a.
    expected = viz::LocalSurfaceId(id_before_nav.parent_sequence_number(),
                                   id_before_nav.child_sequence_number() + 1,
                                   id_before_nav.embed_token());
  } else {
    expected = id_before_nav;
  }
  ASSERT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(
                                         "/session_history/fragment.html#a")));
  // Forces a frame submission from the renderer.
  WaitForCopyableViewInWebContents(shell()->web_contents());
  ASSERT_TRUE(obs.WaitForExpectedLocalSurfaceIdUpdate(expected))
      << "Expected " << expected << " but observed " << obs.observed_id();
}

INSTANTIATE_TEST_SUITE_P(All,
                         RenderWidgetHostSameDocNavUpdatesLocalSurfaceIdTest,
                         ::testing::Bool());

#endif  // BUILDFLAG(IS_ANDROID)

namespace {

enum class TestConfig { kSameDoc = 0, kBFCacheEnabled, kBFCacheDisabled };

static std::string DescribeTest(
    const ::testing::TestParamInfo<TestConfig>& info) {
  switch (info.param) {
    case TestConfig::kSameDoc:
      return "SameDoc";
    case TestConfig::kBFCacheEnabled:
      return "CrossDoc_BFCacheEnabled";
    case TestConfig::kBFCacheDisabled:
      return "CrossDoc_BFCacheDisabled";
  }
}

class ItemSequenceNumberObserver : public RenderFrameMetadataProvider::Observer,
                                   public WebContentsObserver {
 public:
  ItemSequenceNumberObserver(WebContents* web_contents,
                             int64_t expected_sequence_number)
      : WebContentsObserver(web_contents),
        expected_sequence_number_(expected_sequence_number) {}
  ~ItemSequenceNumberObserver() override {
    if (provider_) {
      provider_->RemoveObserver(this);
    }
  }

  // `RenderFrameMetadataProvider::Observer`:
  void OnRenderFrameMetadataChangedBeforeActivation(
      const cc::RenderFrameMetadata& metadata) override {}
  void OnRenderFrameMetadataChangedAfterActivation(
      base::TimeTicks activation_time) override {
    ASSERT_TRUE(provider_);
    if (expected_sequence_number_ ==
        provider_->LastRenderFrameMetadata()
            .primary_main_frame_item_sequence_number) {
      observed_expected_number_ = true;
    } else {
      return;
    }
    if (run_loop_) {
      run_loop_->Quit();
    }
  }
  void OnRenderFrameSubmission() override {}
  void OnLocalSurfaceIdChanged(
      const cc::RenderFrameMetadata& metadata) override {}

  // `WebContentsObserver`:
  void ReadyToCommitNavigation(NavigationHandle* navigation_handle) override {
    ASSERT_FALSE(navigation_handle->IsSameDocument());
    auto* request = static_cast<NavigationRequest*>(navigation_handle);
    RenderFrameHostImpl* rfhi = request->GetRenderFrameHost();
    ASSERT_TRUE(rfhi);
    provider_ = rfhi->GetView()->host()->render_frame_metadata_provider();
    provider_->AddObserver(this);
  }

  // For same-doc navigations, we don't get `WCO::ReadyToCommitNavigation`.
  // Since this is testing code, we just set the provider directly (instead of
  // registering a new `CommitDeferringCondition`).
  void SetProviderForSameDocNavigations(
      RenderFrameMetadataProviderImpl* provider) {
    ASSERT_FALSE(provider_);
    provider_ = provider;
    provider_->AddObserver(this);
  }

  [[nodiscard]] bool WaitForExpectedItemSequenceNumber() {
    if (!provider_) {
      return false;
    }
    // If `OnRenderFrameMetadataChangedAfterActivation()` is called before
    // `WaitForExpectedItemSequenceNumber()`.
    if (observed_expected_number_) {
      return true;
    }
    CHECK(!run_loop_);
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
    return observed_expected_number_;
  }

 private:
  const int64_t expected_sequence_number_;

  raw_ptr<RenderFrameMetadataProviderImpl> provider_;
  std::unique_ptr<base::RunLoop> run_loop_;
  bool observed_expected_number_ = false;
};

class ItemSequenceNumberTracker : public RenderFrameMetadataProvider::Observer {
 public:
  explicit ItemSequenceNumberTracker(RenderFrameMetadataProviderImpl* provider)
      : provider_(provider),
        last_sequence_number_(provider_->LastRenderFrameMetadata()
                                  .primary_main_frame_item_sequence_number) {
    provider_->AddObserver(this);
  }
  ~ItemSequenceNumberTracker() override { provider_->RemoveObserver(this); }

  // `RenderFrameMetadataProvider::Observer`:
  void OnRenderFrameMetadataChangedBeforeActivation(
      const cc::RenderFrameMetadata& metadata) override {}
  void OnRenderFrameMetadataChangedAfterActivation(
      base::TimeTicks activation_time) override {
    last_sequence_number_ = provider_->LastRenderFrameMetadata()
                                .primary_main_frame_item_sequence_number;
    if (run_loop_ && last_sequence_number_ == expected_sequence_number_) {
      run_loop_->Quit();
    }
  }
  void OnRenderFrameSubmission() override {}
  void OnLocalSurfaceIdChanged(
      const cc::RenderFrameMetadata& metadata) override {}

  void WaitForExpectedItemSequenceNumber(int64_t expected_sequence_number) {
    expected_sequence_number_ = expected_sequence_number;
    if (expected_sequence_number_ == last_sequence_number_) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

 private:
  raw_ptr<RenderFrameMetadataProviderImpl> provider_;

  int64_t expected_sequence_number_;
  int64_t last_sequence_number_;

  std::unique_ptr<base::RunLoop> run_loop_;
};

class RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest
    : public RenderWidgetHostBrowserTest,
      public ::testing::WithParamInterface<TestConfig> {
 public:
  RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest() = default;
  ~RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest() override =
      default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    auto test_config = GetParam();
    switch (test_config) {
      case TestConfig::kSameDoc: {
        first_url_ = "/changing_color.html#red";
        second_url_ = "/changing_color.html#green";
        break;
      }
      case TestConfig::kBFCacheEnabled: {
        first_url_ = "/empty.html";
        second_url_ = "/title1.html";
        scoped_feature_list_.InitWithFeaturesAndParameters(
            GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
            GetDefaultDisabledBackForwardCacheFeaturesForTesting());
        break;
      }
      case TestConfig::kBFCacheDisabled: {
        first_url_ = "/empty.html";
        second_url_ = "/title1.html";
        command_line->AppendSwitch(switches::kDisableBackForwardCache);
        break;
      }
    }
    RenderWidgetHostBrowserTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  GURL FirstURL() { return embedded_test_server()->GetURL(first_url_); }

  GURL SecondURL() { return embedded_test_server()->GetURL(second_url_); }

 private:
  std::string first_url_;
  std::string second_url_;
  std::vector<std::string> hosts_;

  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_P(
    RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest,
    ItemSequenceNumberExpected) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // TODO(crbug.com/572178665): Re-enable the same-document variant.
  if (GetParam() == TestConfig::kSameDoc) {
    GTEST_SKIP() << "Same-document variant is flaky on Mac and Linux.";
  }
#endif

  ASSERT_TRUE(NavigateToURL(shell(), FirstURL()));
  ASSERT_TRUE(NavigateToURL(shell(), SecondURL()));

  auto* controller = static_cast<NavigationControllerImpl*>(
      &(web_contents()->GetController()));
  ASSERT_EQ(controller->GetEntryCount(), 2);
  int64_t expected_sequence_number =
      controller->GetEntryAtIndex(0)
          ->GetFrameEntry(controller->frame_tree().root())
          ->item_sequence_number();

  ItemSequenceNumberObserver obs(web_contents(), expected_sequence_number);
  if (GetParam() == TestConfig::kSameDoc) {
    obs.SetProviderForSameDocNavigations(
        view()->host()->render_frame_metadata_provider());
  }

  TestNavigationObserver nav_observer(web_contents(), 1);
  ASSERT_TRUE(web_contents()->GetController().CanGoBack());
  web_contents()->GetController().GoBack();

  nav_observer.WaitForNavigationFinished();
  ASSERT_TRUE(obs.WaitForExpectedItemSequenceNumber());
}

IN_PROC_BROWSER_TEST_P(
    RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest,
    ItemSequenceNumberExpectedNoContentChange) {
  if (GetParam() != TestConfig::kSameDoc) {
    return;
  }

  ASSERT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(
                                         "/session_history/fragment.html")));

  auto* controller = static_cast<NavigationControllerImpl*>(
      &(web_contents()->GetController()));
  ItemSequenceNumberTracker tracker(
      view()->host()->render_frame_metadata_provider());

  tracker.WaitForExpectedItemSequenceNumber(
      controller->GetEntryAtIndex(0)
          ->GetFrameEntry(controller->frame_tree().root())
          ->item_sequence_number());

  ASSERT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(
                                         "/session_history/fragment.html#a")));
  tracker.WaitForExpectedItemSequenceNumber(
      controller->GetEntryAtIndex(1)
          ->GetFrameEntry(controller->frame_tree().root())
          ->item_sequence_number());

  ASSERT_TRUE(web_contents()->GetController().CanGoBack());
  web_contents()->GetController().GoBack();
  tracker.WaitForExpectedItemSequenceNumber(
      controller->GetEntryAtIndex(0)
          ->GetFrameEntry(controller->frame_tree().root())
          ->item_sequence_number());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    RenderWidgetHostItemSequenceNumberInRenderFrameMetadataTest,
#if BUILDFLAG(IS_FUCHSIA)
    // TODO(crbug/345304287): Temporary disable the same-doc variant while
    // investigate the cause for flakiness.
    ::testing::ValuesIn({TestConfig::kBFCacheEnabled,
                         TestConfig::kBFCacheDisabled}),
#else
    ::testing::ValuesIn({TestConfig::kSameDoc, TestConfig::kBFCacheEnabled,
                         TestConfig::kBFCacheDisabled}),
#endif
    &DescribeTest);

using VisualStateTest = ContentBrowserTest;

// Verifies that a visual state callback is delivered even when there are no
// pending updates or commits.
IN_PROC_BROWSER_TEST_F(VisualStateTest, CallbackDoesNotDeadlock) {
  EXPECT_TRUE(NavigateToURL(shell(), GURL(url::kAboutBlankURL)));

  // Drain the initial commit scheduled by the load so the second callback
  // below exercises the idle case with no pending updates or commits.
  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();
  base::test::TestFuture<bool> initial_future;
  main_frame->InsertVisualStateCallback(initial_future.GetCallback());
  EXPECT_TRUE(initial_future.Get());

  base::test::TestFuture<bool> idle_future;
  main_frame->InsertVisualStateCallback(idle_future.GetCallback());
  EXPECT_TRUE(idle_future.Get());
}

}  // namespace content
