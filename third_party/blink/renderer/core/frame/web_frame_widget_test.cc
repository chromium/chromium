// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "cc/layers/solid_color_layer.h"
#include "cc/test/property_tree_test_utils.h"
#include "cc/trees/scroll_source_type.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/widget/device_emulation_params.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom-blink.h"
#include "third_party/blink/public/mojom/page/widget.mojom-shared.h"
#include "third_party/blink/public/web/web_plugin_params.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_show_unbounded_element_options.h"
#include "third_party/blink/renderer/core/context_features/context_feature_settings.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/events/add_event_listener_options_resolved.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/events/web_input_event_conversion.h"
#include "third_party/blink/renderer/core/events/wheel_event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/paint/object_paint_properties.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/scroll/scrollbar.h"
#include "third_party/blink/renderer/core/testing/fake_local_frame_host.h"
#include "third_party/blink/renderer/core/testing/fake_web_plugin.h"
#include "third_party/blink/renderer/core/testing/scoped_fake_plugin_registry.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/graphics/paint/transform_paint_property_node.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/widget/input/widget_input_handler_manager.h"
#include "third_party/blink/renderer/platform/widget/widget_base.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "ui/base/mojom/window_show_state.mojom-blink.h"
#include "ui/display/screen_info.h"
#include "ui/gfx/geometry/insets.h"

#if BUILDFLAG(IS_WIN)
#include "components/stylus_handwriting/win/features.h"
#endif  // BUILDFLAG(IS_WIN)

namespace blink {

using testing::_;
using testing::ContainerEq;

bool operator==(const InputHandlerProxy::DidOverscrollParams& lhs,
                const InputHandlerProxy::DidOverscrollParams& rhs) {
  return lhs.accumulated_overscroll == rhs.accumulated_overscroll &&
         lhs.latest_overscroll_delta == rhs.latest_overscroll_delta &&
         lhs.current_fling_velocity == rhs.current_fling_velocity &&
         lhs.causal_event_viewport_point == rhs.causal_event_viewport_point &&
         lhs.overscroll_behavior == rhs.overscroll_behavior;
}

namespace {

class TouchMoveEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { invoked_ = true; }

  bool GetInvokedStateAndReset() {
    bool invoked = invoked_;
    invoked_ = false;
    return invoked;
  }

 private:
  bool invoked_ = false;
};

class CountingEventListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event*) override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

// Records, when the event is dispatched, whether the window's document is
// active and its frame has transient user activation.
class ActivationStateListener final : public NativeEventListener {
 public:
  void Invoke(ExecutionContext* context, Event*) override {
    auto* window = To<LocalDOMWindow>(context);
    fired_ = true;
    document_active_ = window->document()->IsActive();
    has_transient_activation_ =
        LocalFrame::HasTransientUserActivation(window->GetFrame());
  }

  bool fired() const { return fired_; }
  bool document_active() const { return document_active_; }
  bool has_transient_activation() const { return has_transient_activation_; }

 private:
  bool fired_ = false;
  bool document_active_ = false;
  bool has_transient_activation_ = false;
};

// A LocalFrameHost that holds on to the EnterFullscreen() callback, so that
// tests can decide when, and whether, the browser grants the request.
class DeferredFullscreenLocalFrameHost : public FakeLocalFrameHost {
 public:
  void EnterFullscreen(mojom::blink::FullscreenOptionsPtr options,
                       EnterFullscreenCallback callback) override {
    CHECK(!enter_fullscreen_callback_);
    enter_fullscreen_callback_ = std::move(callback);
  }

  bool HasPendingEnterFullscreen() const {
    return !!enter_fullscreen_callback_;
  }

  void ResolveEnterFullscreen(bool granted) {
    CHECK(enter_fullscreen_callback_);
    std::move(enter_fullscreen_callback_).Run(granted);
  }

 private:
  EnterFullscreenCallback enter_fullscreen_callback_;
};

}  // namespace

class WebFrameWidgetSimTest : public SimTest {
 protected:
  bool IsFullscreenGranted() {
    return WebView().MainFrameViewWidget()->IsFullscreenGranted();
  }
};

// Tests that if a WebView is auto-resized, the associated
// WebFrameWidgetImpl requests a new viz::LocalSurfaceId to be allocated on the
// impl thread.
TEST_F(WebFrameWidgetSimTest, AutoResizeAllocatedLocalSurfaceId) {
  LoadURL("about:blank");
  // Resets CommitState::new_local_surface_id_request.
  Compositor().BeginFrame();

  viz::ParentLocalSurfaceIdAllocator allocator;

  // Enable auto-resize.
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.auto_resize_enabled = true;
  visual_properties.min_size_for_auto_resize = gfx::Size(100, 100);
  visual_properties.max_size_for_auto_resize = gfx::Size(200, 200);
  allocator.GenerateId();
  visual_properties.local_surface_id = allocator.GetCurrentLocalSurfaceId();
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  WebView().MainFrameViewWidget()->UpdateSurfaceAndScreenInfo(
      visual_properties.local_surface_id.value(),
      visual_properties.compositor_viewport_pixel_rect,
      visual_properties.screen_infos);

  EXPECT_EQ(allocator.GetCurrentLocalSurfaceId(),
            WebView().MainFrameViewWidget()->LocalSurfaceIdFromParent());
  EXPECT_FALSE(WebView()
                   .MainFrameViewWidget()
                   ->LayerTreeHostForTesting()
                   ->new_local_surface_id_request_for_testing());

  constexpr gfx::Size size(200, 200);
  WebView().MainFrameViewWidget()->DidAutoResize(size);
  EXPECT_EQ(allocator.GetCurrentLocalSurfaceId(),
            WebView().MainFrameViewWidget()->LocalSurfaceIdFromParent());
  EXPECT_TRUE(WebView()
                  .MainFrameViewWidget()
                  ->LayerTreeHostForTesting()
                  ->new_local_surface_id_request_for_testing());
}

TEST_F(WebFrameWidgetSimTest, ColorGamutChangeTriggersMediaQuery) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <script>
      window.__changed = false;
      const mq = window.matchMedia("(color-gamut: p3)");
      mq.addEventListener("change", () => { window.__changed = true; });
    </script>
  )HTML");

  viz::ParentLocalSurfaceIdAllocator allocator;
  allocator.GenerateId();

  VisualProperties visual_properties;
  visual_properties.local_surface_id = allocator.GetCurrentLocalSurfaceId();

  display::ScreenInfo screen_info;
  screen_info.display_color_spaces =
      gfx::DisplayColorSpaces(gfx::ColorSpace::CreateSRGB());
  visual_properties.screen_infos = display::ScreenInfos(screen_info);

  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  WebView().MainFrameViewWidget()->UpdateSurfaceAndScreenInfo(
      visual_properties.local_surface_id.value(),
      visual_properties.compositor_viewport_pixel_rect,
      visual_properties.screen_infos);

  Compositor().BeginFrame();
  test::RunPendingTasks();

  screen_info.display_color_spaces =
      gfx::DisplayColorSpaces(gfx::ColorSpace::CreateDisplayP3D65());
  visual_properties.screen_infos = display::ScreenInfos(screen_info);

  WebView().MainFrameViewWidget()->UpdateSurfaceAndScreenInfo(
      visual_properties.local_surface_id.value(),
      visual_properties.compositor_viewport_pixel_rect,
      visual_properties.screen_infos);

  Compositor().BeginFrame();
  test::RunPendingTasks();

  v8::HandleScope handle_scope(Window().GetIsolate());
  v8::Local<v8::Value> changed = MainFrame().ExecuteScriptAndReturnValue(
      WebScriptSource("window.__changed"));
  EXPECT_TRUE(changed->BooleanValue(Window().GetIsolate()));
}

TEST_F(WebFrameWidgetSimTest, CoalescedFullscreenEnterAndExitRejectsRequest) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete("<!DOCTYPE html><div id='target'></div>");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  auto* fullscreen_change_listener =
      MakeGarbageCollected<CountingEventListener>();
  document.addEventListener(event_type_names::kFullscreenchange,
                            fullscreen_change_listener, false);
  auto* fullscreen_error_listener =
      MakeGarbageCollected<CountingEventListener>();
  document.addEventListener(event_type_names::kFullscreenerror,
                            fullscreen_error_listener, false);

  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*target);
  EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(document));

  // Simulate a coalesced false -> true -> false transition arriving in a single
  // VisualProperties update (`is_fullscreen_granted = false`,
  // `fullscreen_grant_count` incremented by 1 for the intermediate entry).
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(800, 600);
  visual_properties.visible_viewport_size_device_px = gfx::Size(800, 600);
  visual_properties.is_fullscreen_granted = false;
  visual_properties.fullscreen_grant_count = 1;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  Compositor().BeginFrame();

  // The intermediate entry was not granted, so the pending request is rejected:
  // no `fullscreenchange` events fired, one `fullscreenerror` event fired,
  // and `FullscreenController` returned to `State::kInitial`.
  EXPECT_EQ(0, fullscreen_change_listener->count());
  EXPECT_EQ(1, fullscreen_error_listener->count());
  EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(document));

  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 2;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(document));
}

TEST_F(WebFrameWidgetSimTest,
       CoalescedFullscreenExitAndReenterStaysInFullscreen) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete("<!DOCTYPE html><div id='target'></div>");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*target);

  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(800, 600);
  visual_properties.visible_viewport_size_device_px = gfx::Size(800, 600);
  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 1;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  ASSERT_EQ(target, Fullscreen::FullscreenElementFrom(document));

  // Simulate a coalesced true -> false -> true transition
  // (`is_fullscreen_granted = true`, `fullscreen_grant_count` incremented by 1
  // for the new fullscreen entry). The document must remain in fullscreen
  // rather than getting exited to State::kInitial.
  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 2;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  EXPECT_EQ(target, Fullscreen::FullscreenElementFrom(document));
  EXPECT_TRUE(IsFullscreenGranted());
}

TEST_F(WebFrameWidgetSimTest,
       PreviousExitUpdateBeforeGrantedReentryCompletesPendingRequest) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete("<!DOCTYPE html><div id='target'></div>");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(800, 600);
  visual_properties.visible_viewport_size_device_px = gfx::Size(800, 600);

  // Enter browser-controlled fullscreen without a DOM fullscreen request.
  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 1;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  ASSERT_TRUE(IsFullscreenGranted());
  ASSERT_EQ(nullptr, Fullscreen::FullscreenElementFrom(document));

  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*target);

  // Deliver the previous fullscreen exit before the browser's grant callback
  // for the new request.
  visual_properties.is_fullscreen_granted = false;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  test::RunPendingTasks();

  // The post-ack update reports the granted re-entry through the incremented
  // count. The pending request should complete even though the delayed exit
  // reset the controller state before the grant callback arrived.
  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 2;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  EXPECT_EQ(target, Fullscreen::FullscreenElementFrom(document));
}

TEST_F(WebFrameWidgetSimTest,
       PreviousExitUpdateBeforeFailedReentryRejectsPendingRequest) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete("<!DOCTYPE html><div id='target'></div>");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  auto* fullscreen_error_listener =
      MakeGarbageCollected<CountingEventListener>();
  document.addEventListener(event_type_names::kFullscreenerror,
                            fullscreen_error_listener, false);

  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(800, 600);
  visual_properties.visible_viewport_size_device_px = gfx::Size(800, 600);

  // Enter browser-controlled fullscreen without a DOM fullscreen request.
  visual_properties.is_fullscreen_granted = true;
  visual_properties.fullscreen_grant_count = 1;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);

  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(*target);

  // Deliver the previous fullscreen exit before the browser's grant callback
  // for the new request.
  visual_properties.is_fullscreen_granted = false;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  test::RunPendingTasks();

  // Report that the granted entry was followed by another exit. The pending
  // request should be rejected even though the delayed exit reset the
  // controller state before the grant callback arrived.
  visual_properties.fullscreen_grant_count = 2;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  Compositor().BeginFrame();

  EXPECT_EQ(1, fullscreen_error_listener->count());
  EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(document));
}

// Tests that control when, and whether, the browser replies to
// EnterFullscreen(). Originally added for requesting fullscreen on a new
// element while the exit from a previous fullscreen element is still in flight
// to the browser. See crbug.com/556640930.
class WebFrameWidgetFullscreenReenterTest : public WebFrameWidgetSimTest {
 protected:
  void SetUp() override {
    WebFrameWidgetSimTest::SetUp();

    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete(
        "<!DOCTYPE html><div id='first'></div><div id='second'></div>");
    Compositor().BeginFrame();

    first_ = GetElementById("first");
    second_ = GetElementById("second");
    ASSERT_TRUE(first_);
    ASSERT_TRUE(second_);

    fullscreen_change_listener_ = MakeGarbageCollected<CountingEventListener>();
    GetDocument().addEventListener(event_type_names::kFullscreenchange,
                                   fullscreen_change_listener_, false);
    fullscreen_error_listener_ = MakeGarbageCollected<CountingEventListener>();
    GetDocument().addEventListener(event_type_names::kFullscreenerror,
                                   fullscreen_error_listener_, false);
  }

  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    auto client = WebFrameWidgetSimTest::CreateWebFrameClientForMainFrame();
    frame_host_.Init(client->GetRemoteNavigationAssociatedInterfaces());
    return client;
  }

  // Requests fullscreen on `element` and waits for the request to reach the
  // browser. The request stays pending until ResolveEnterFullscreen().
  void RequestFullscreen(Element& element) {
    LocalFrame::NotifyUserActivation(
        GetDocument().GetFrame(),
        mojom::blink::UserActivationNotificationType::kTest);
    Fullscreen::RequestFullscreen(element);
    test::RunPendingTasks();
    ASSERT_TRUE(frame_host_.HasPendingEnterFullscreen());
  }

  void ResolveEnterFullscreen(bool granted) {
    frame_host_.ResolveEnterFullscreen(granted);
    // Wait for the mojo response to reach FullscreenController.
    test::RunPendingTasks();
    // A denied request schedules a frame to dispatch `fullscreenerror`.
    if (Compositor().NeedsBeginFrame()) {
      Compositor().BeginFrame();
    }
  }

  // Simulates the browser sending a VisualProperties update with the given
  // fullscreen state.
  void ApplyFullscreenVisualProperties(bool is_fullscreen_granted,
                                       int fullscreen_grant_count) {
    VisualProperties visual_properties;
    visual_properties.screen_infos =
        display::ScreenInfos(display::ScreenInfo());
    visual_properties.new_size_device_px = gfx::Size(800, 600);
    visual_properties.visible_viewport_size_device_px = gfx::Size(800, 600);
    visual_properties.is_fullscreen_granted = is_fullscreen_granted;
    visual_properties.fullscreen_grant_count = fullscreen_grant_count;
    WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
    Compositor().BeginFrame();
  }

  // Enters fullscreen on `first_`, then removes it from the DOM. Blink
  // synchronously clears the fullscreen element and sends ExitFullscreen() to
  // the browser, so on return the exit is still in flight.
  void EnterFullscreenThenRemoveElement() {
    RequestFullscreen(*first_);
    ResolveEnterFullscreen(/*granted=*/true);
    ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/true,
                                    /*fullscreen_grant_count=*/1);
    ASSERT_EQ(first_, Fullscreen::FullscreenElementFrom(GetDocument()));
    EXPECT_EQ(1, fullscreen_change_listener_->count());

    first_->remove();
    EXPECT_EQ(nullptr, Fullscreen::FullscreenElementFrom(GetDocument()));
    Compositor().BeginFrame();
    EXPECT_EQ(2, fullscreen_change_listener_->count());
  }

  Element* FullscreenElement() {
    return Fullscreen::FullscreenElementFrom(GetDocument());
  }

  DeferredFullscreenLocalFrameHost frame_host_;
  Persistent<Element> first_;
  Persistent<Element> second_;
  Persistent<CountingEventListener> fullscreen_change_listener_;
  Persistent<CountingEventListener> fullscreen_error_listener_;
};

// The exit and the re-entry arrive from the browser as separate
// VisualProperties updates.
TEST_F(WebFrameWidgetFullscreenReenterTest, ReenterWhileExiting) {
  EnterFullscreenThenRemoveElement();

  // Blink must wait for the browser rather than synchronously entering
  // fullscreen and having the late exit unfullscreen `second_`.
  RequestFullscreen(*second_);
  EXPECT_EQ(nullptr, FullscreenElement());

  // The browser grants the request, and the in-flight exit arrives first.
  ResolveEnterFullscreen(/*granted=*/true);
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/false,
                                  /*fullscreen_grant_count=*/1);
  EXPECT_EQ(nullptr, FullscreenElement());
  EXPECT_EQ(2, fullscreen_change_listener_->count());
  EXPECT_EQ(0, fullscreen_error_listener_->count());

  // The re-entry arrives next.
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/true,
                                  /*fullscreen_grant_count=*/2);
  EXPECT_EQ(second_, FullscreenElement());
  EXPECT_TRUE(IsFullscreenGranted());
  EXPECT_EQ(3, fullscreen_change_listener_->count());
  EXPECT_EQ(0, fullscreen_error_listener_->count());
}

// The exit and the re-entry are coalesced into a single VisualProperties update
// (`is_fullscreen_granted` stays true and `fullscreen_grant_count` increments).
TEST_F(WebFrameWidgetFullscreenReenterTest, ReenterWhileExitingCoalesced) {
  EnterFullscreenThenRemoveElement();

  RequestFullscreen(*second_);
  EXPECT_EQ(nullptr, FullscreenElement());

  ResolveEnterFullscreen(/*granted=*/true);
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/true,
                                  /*fullscreen_grant_count=*/2);
  EXPECT_EQ(second_, FullscreenElement());
  EXPECT_TRUE(IsFullscreenGranted());
  EXPECT_EQ(3, fullscreen_change_listener_->count());
  EXPECT_EQ(0, fullscreen_error_listener_->count());
}

// The browser denies the re-entry request before the exit arrives. The request
// is rejected, the exit still completes, and fullscreen can be entered again.
TEST_F(WebFrameWidgetFullscreenReenterTest, ReenterWhileExitingDenied) {
  EnterFullscreenThenRemoveElement();

  RequestFullscreen(*second_);
  ResolveEnterFullscreen(/*granted=*/false);
  EXPECT_EQ(nullptr, FullscreenElement());
  EXPECT_EQ(2, fullscreen_change_listener_->count());
  EXPECT_EQ(1, fullscreen_error_listener_->count());

  // The in-flight exit arrives.
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/false,
                                  /*fullscreen_grant_count=*/1);
  EXPECT_EQ(nullptr, FullscreenElement());
  EXPECT_FALSE(IsFullscreenGranted());
  EXPECT_EQ(2, fullscreen_change_listener_->count());
  EXPECT_EQ(1, fullscreen_error_listener_->count());

  // A new request is handled normally.
  RequestFullscreen(*second_);
  ResolveEnterFullscreen(/*granted=*/true);
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/true,
                                  /*fullscreen_grant_count=*/2);
  EXPECT_EQ(second_, FullscreenElement());
  EXPECT_TRUE(IsFullscreenGranted());
  EXPECT_EQ(3, fullscreen_change_listener_->count());
  EXPECT_EQ(1, fullscreen_error_listener_->count());
}

// The exit, re-entry grant, and a subsequent exit all coalesce before a
// VisualProperties update is acknowledged. The re-entry request is rejected,
// both exits are settled, and the controller is left in State::kInitial so
// subsequent requests can proceed.
TEST_F(WebFrameWidgetFullscreenReenterTest,
       ReenterWhileExitingCoalescedWithSecondExit) {
  EnterFullscreenThenRemoveElement();

  RequestFullscreen(*second_);
  EXPECT_EQ(nullptr, FullscreenElement());

  // The browser grants the re-entry request and immediately exits again before
  // VisualProperties can be dispatched.
  ResolveEnterFullscreen(/*granted=*/true);
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/false,
                                  /*fullscreen_grant_count=*/2);
  EXPECT_EQ(nullptr, FullscreenElement());
  EXPECT_FALSE(IsFullscreenGranted());
  EXPECT_EQ(2, fullscreen_change_listener_->count());
  EXPECT_EQ(1, fullscreen_error_listener_->count());

  // A new request is handled normally and can successfully enter fullscreen.
  RequestFullscreen(*second_);
  ResolveEnterFullscreen(/*granted=*/true);
  ApplyFullscreenVisualProperties(/*is_fullscreen_granted=*/true,
                                  /*fullscreen_grant_count=*/3);
  EXPECT_EQ(second_, FullscreenElement());
  EXPECT_TRUE(IsFullscreenGranted());
  EXPECT_EQ(3, fullscreen_change_listener_->count());
  EXPECT_EQ(1, fullscreen_error_listener_->count());
}

// The browser can reply to EnterFullscreen() after the WebView, and its
// FullscreenController, are gone. The reply must be ignored.
// See crbug.com/590054354.
TEST_F(WebFrameWidgetFullscreenReenterTest, ReplyAfterWebViewClosed) {
  // Keep the frame, which owns the remote that receives the reply, alive.
  Persistent<LocalFrame> frame = GetDocument().GetFrame();
  RequestFullscreen(*first_);

  WebViewHelper().Reset();

  // Deny: only the denial path touches FullscreenController. Use `frame_host_`
  // directly, since ResolveEnterFullscreen() uses the closed WebView.
  frame_host_.ResolveEnterFullscreen(/*granted=*/false);
  test::RunPendingTasks();
}

// Script that runs while the WebView is closing (here a pagehide handler, run
// when the main frame is detached) must not send an EnterFullscreen() request
// to the browser.
TEST_F(WebFrameWidgetFullscreenReenterTest, RequestWhileWebViewClosing) {
  // Native listeners registered around the script handler, so that the test
  // can tell that the handler really ran and could request fullscreen.
  Persistent<ActivationStateListener> before =
      MakeGarbageCollected<ActivationStateListener>();
  Window().addEventListener(event_type_names::kPagehide, before, false);
  MainFrame().ExecuteScript(
      WebScriptSource("window.onpagehide = () => "
                      "document.getElementById('first').requestFullscreen();"));
  Persistent<ActivationStateListener> after =
      MakeGarbageCollected<ActivationStateListener>();
  Window().addEventListener(event_type_names::kPagehide, after, false);
  LocalFrame::NotifyUserActivation(
      GetDocument().GetFrame(),
      mojom::blink::UserActivationNotificationType::kTest);

  WebViewHelper().Reset();
  test::RunPendingTasks();

  // The handler ran with an active document and transient user activation...
  ASSERT_TRUE(before->fired());
  EXPECT_TRUE(before->document_active());
  EXPECT_TRUE(before->has_transient_activation());
  // ...and requestFullscreen() passed its checks, since it consumes the
  // activation only after asking the WebView to enter fullscreen.
  ASSERT_TRUE(after->fired());
  EXPECT_FALSE(after->has_transient_activation());

  EXPECT_FALSE(frame_host_.HasPendingEnterFullscreen());
  // If a request was sent anyway, resolve it so the test fails on the
  // expectation above rather than on the mojo DCHECK for a dropped reply
  // callback at teardown.
  if (frame_host_.HasPendingEnterFullscreen()) {
    frame_host_.ResolveEnterFullscreen(/*granted=*/false);
    test::RunPendingTasks();
  }
}

TEST_F(WebFrameWidgetSimTest, FrameSinkIdHitTestAPI) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <style>
      html, body {
        margin :0px;
        padding: 0px;
      }
      </style>

      <div style='background: green; padding: 100px; margin: 0px;'>
        <iframe style='width: 200px; height: 100px;'
          srcdoc='<body style="margin : 0px; height : 100px; width : 200px;">
          </body>'>
        </iframe>
      </div>

      )HTML");

  gfx::PointF point;
  viz::FrameSinkId main_frame_sink_id =
      WebView().MainFrameViewWidget()->GetFrameSinkIdAtPoint(
          gfx::PointF(10.43, 10.74), &point);
  EXPECT_EQ(WebView().MainFrameViewWidget()->GetFrameSinkId(),
            main_frame_sink_id);
  EXPECT_EQ(gfx::PointF(10.43, 10.74), point);

  // Targeting a child frame should also return the FrameSinkId for the main
  // widget.
  viz::FrameSinkId frame_sink_id =
      WebView().MainFrameViewWidget()->GetFrameSinkIdAtPoint(
          gfx::PointF(150.27, 150.25), &point);
  EXPECT_EQ(main_frame_sink_id, frame_sink_id);
  EXPECT_EQ(gfx::PointF(150.27, 150.25), point);
}

class FrameSinkIdTestPlugin : public FakeWebPlugin {
 public:
  FrameSinkIdTestPlugin(const WebPluginParams& params,
                        viz::FrameSinkId frame_sink_id)
      : FakeWebPlugin(params), frame_sink_id_(frame_sink_id) {}

  viz::FrameSinkId GetFrameSinkId() override { return frame_sink_id_; }

 private:
  viz::FrameSinkId frame_sink_id_;
};

class FrameSinkIdPluginWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit FrameSinkIdPluginWebFrameClient(viz::FrameSinkId frame_sink_id)
      : frame_sink_id_(frame_sink_id) {}

  WebPlugin* CreatePlugin(const WebPluginParams& params) override {
    return new FrameSinkIdTestPlugin(params, frame_sink_id_);
  }

 private:
  viz::FrameSinkId frame_sink_id_;
};

class WebFrameWidgetPluginHitTestTest : public SimTest {
 public:
  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    return std::make_unique<FrameSinkIdPluginWebFrameClient>(
        plugin_frame_sink_id_);
  }

 protected:
  viz::FrameSinkId plugin_frame_sink_id_{42, 42};
  ScopedFakePluginRegistry fake_plugins_;
};

TEST_F(WebFrameWidgetPluginHitTestTest, GetFrameSinkIdAtPointPlugin) {
  WebView().GetPage()->GetSettings().SetPluginsEnabled(true);

  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <style>
      html, body {
        margin: 0px;
        padding: 0px;
      }
      </style>
      <embed id='plugin' type='application/x-webkit-test-webplugin'
             style='width: 200px; height: 100px; margin: 0px; padding: 0px;'></embed>
      )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  gfx::PointF point;
  viz::FrameSinkId frame_sink_id =
      WebView().MainFrameViewWidget()->GetFrameSinkIdAtPoint(
          gfx::PointF(100.0f, 50.0f), &point);
  EXPECT_EQ(plugin_frame_sink_id_, frame_sink_id);
  EXPECT_EQ(gfx::PointF(100.0f, 50.0f), point);

  // Test a point outside of the plugin.
  viz::FrameSinkId frame_sink_id_outside =
      WebView().MainFrameViewWidget()->GetFrameSinkIdAtPoint(
          gfx::PointF(250.0f, 150.0f), &point);
  EXPECT_EQ(WebView().MainFrameViewWidget()->GetFrameSinkId(),
            frame_sink_id_outside);
  EXPECT_EQ(gfx::PointF(250.0f, 150.0f), point);
}

// Widget points arrive scaled by the device emulation scale; hit testing
// must remove that scale to find the frame sink under the point.
// crbug.com/358119252
TEST_F(WebFrameWidgetPluginHitTestTest,
       GetFrameSinkIdAtPointWithDeviceEmulationScale) {
  WebView().GetPage()->GetSettings().SetPluginsEnabled(true);

  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <style>
      html, body {
        margin: 0px;
        padding: 0px;
      }
      #plugin {
        position: absolute;
        left: 100px;
        top: 100px;
        width: 200px;
        height: 100px;
      }
      </style>
      <embed id='plugin' type='application/x-webkit-test-webplugin'></embed>
      )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  DeviceEmulationParams params;
  params.scale = 0.5f;
  WebView().EnableDeviceEmulation(params);

  // The widget point (60, 60) is (120, 120) in content coordinates, inside
  // the plugin.
  gfx::PointF point;
  viz::FrameSinkId frame_sink_id =
      WebView().MainFrameViewWidget()->GetFrameSinkIdAtPoint(
          gfx::PointF(60.0f, 60.0f), &point);
  EXPECT_EQ(plugin_frame_sink_id_, frame_sink_id);
  EXPECT_EQ(gfx::PointF(20.0f, 20.0f), point);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(WebFrameWidgetSimTest, ForceSendMetadataOnInput) {
  const cc::LayerTreeHost* layer_tree_host =
      WebView().MainFrameViewWidget()->LayerTreeHostForTesting();
  // We should not have any force send metadata requests at start.
  EXPECT_FALSE(
      layer_tree_host->pending_commit_state()->force_send_metadata_request);
  // ShowVirtualKeyboard will trigger a text input state update.
  WebView().MainFrameViewWidget()->ShowVirtualKeyboard();
  // We should now have a force send metadata request.
  EXPECT_TRUE(
      layer_tree_host->pending_commit_state()->force_send_metadata_request);
}
#endif  // BUILDFLAG(IS_ANDROID)

class WebFrameWidgetScrollContainerHitTest : public WebFrameWidgetSimTest {
 public:
  void SetUp() override {
    WebFrameWidgetSimTest::SetUp();

    WebView().Resize(gfx::Size(1000, 1000));
    WebView().MainFrameViewWidget()->SetPageScaleStateAndLimits(1.0f, true,
                                                                1.0f, 3.0f);
    GetVisualViewport().SetSize(gfx::Size(500, 500));

    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete(
        R"HTML(
      <style>
      html, body {
        margin :0px;
        padding: 0px;
      }
      .box {
        width: 100px;
        height: 100px;
        overflow: scroll;
      }
      .space {
        height: 200vh;
        width: 200vw;
      }
      </style>

      <div id='box1' class='box'>
        <div class='space'></div>
      </div>
      <div id='box2' class='box'>
        <div class='space'></div>
      </div>

      )HTML");
    WebView().MainFrameViewWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

  VisualViewport& GetVisualViewport() {
    return WebView().MainFrameViewWidget()->GetPage()->GetVisualViewport();
  }

  void TestScrollContainerHitTest(gfx::PointF box1_target_offset,
                                  gfx::PointF box2_target_offset) {
    Element* box1 = GetElementById("box1");
    Element* box2 = GetElementById("box2");

    const cc::ElementId box1_dom_node_id =
        box1->GetLayoutBox()->GetScrollableArea()->GetScrollElementId();
    const cc::ElementId box2_dom_node_id =
        box2->GetLayoutBox()->GetScrollableArea()->GetScrollElementId();

    WebFrameWidgetImpl& widget = *WebView().MainFrameViewWidget();
    VisualViewport& visual_viewport = GetVisualViewport();
    EXPECT_EQ(visual_viewport.GetScrollOffset(), ScrollOffset(0, 0));

    cc::ElementId scrollable_id =
        widget.GetScrollableContainerIdAt(box1_target_offset);
    EXPECT_EQ(scrollable_id, box1_dom_node_id);

    visual_viewport.SetScrollOffset(
        ScrollOffset(0, 50), mojom::blink::ScrollType::kProgrammatic,
        cc::ScrollSourceType::kNone, mojom::blink::ScrollBehavior::kInstant);
    EXPECT_EQ(visual_viewport.GetScrollOffset(), ScrollOffset(0, 50));
    scrollable_id = widget.GetScrollableContainerIdAt(box2_target_offset);
    EXPECT_EQ(scrollable_id, box2_dom_node_id);
  }
};

TEST_F(WebFrameWidgetScrollContainerHitTest, PageScaleOne) {
  GetVisualViewport().SetScale(1);

  // Here is a note about the selection of numbers for hitting box2:
  // The hit test offset should account for the visual viewport scroll
  // offset (50). The hit test offset should be the following:
  //   50 (scroll offset) + 1 (page scale) * 75 = 125 > 100
  // which should hit box2.
  // If the scroll offset is (incorrectly) not taken into account, we should hit
  // the wrong box: 75 < 100
  TestScrollContainerHitTest(gfx::PointF(50, 50), gfx::PointF(50, 75));
}

TEST_F(WebFrameWidgetScrollContainerHitTest, PageScaleHalf) {
  GetVisualViewport().SetScale(2.0f);

  // Here is a note about the selection of numbers for hitting box2:
  // The page scale should be applied only once to get the hit test offset. The
  // hit test offset should be the following:
  //   50 (scroll offset) + 0.5 (page scale) * 150 = 125 > 100
  // which should hit box2.
  // If the page scale is (incorrectly) applied more than once, e.g.:
  //   50 + 0.5 * 0.5 * 150 = 87.5 < 100
  // we'll hit the wrong box.
  TestScrollContainerHitTest(gfx::PointF(50, 50), gfx::PointF(50, 150));
}

class WebFrameWidgetImplRemoteFrameSimTest : public SimTest {
 public:
  void SetUp() override {
    SimTest::SetUp();
    InitializeRemote();
    CHECK(static_cast<WebFrameWidgetImpl*>(LocalFrameRoot().FrameWidget())
              ->ForSubframe());
  }

  WebFrameWidgetImpl* LocalFrameRootWidget() {
    return static_cast<WebFrameWidgetImpl*>(LocalFrameRoot().FrameWidget());
  }
};

// Tests that the value of VisualProperties::is_pinch_gesture_active is
// propagated to the LayerTreeHost when properties are synced for child local
// roots.
TEST_F(WebFrameWidgetImplRemoteFrameSimTest,
       ActivePinchGestureUpdatesLayerTreeHostSubFrame) {
  cc::LayerTreeHost* layer_tree_host =
      LocalFrameRootWidget()->LayerTreeHostForTesting();
  EXPECT_FALSE(layer_tree_host->is_external_pinch_gesture_active_for_testing());
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());

  // Sync visual properties on a child widget.
  visual_properties.is_pinch_gesture_active = true;
  LocalFrameRootWidget()->ApplyVisualProperties(visual_properties);
  // We expect the |is_pinch_gesture_active| value to propagate to the
  // LayerTreeHost for sub-frames. Since GesturePinch events are handled
  // directly in the main-frame's layer tree (and only there), information about
  // whether or not we're in a pinch gesture must be communicated separately to
  // sub-frame layer trees, via OnUpdateVisualProperties. This information
  // is required to allow sub-frame compositors to throttle rastering while
  // pinch gestures are active.
  EXPECT_TRUE(layer_tree_host->is_external_pinch_gesture_active_for_testing());
  visual_properties.is_pinch_gesture_active = false;
  LocalFrameRootWidget()->ApplyVisualProperties(visual_properties);
  EXPECT_FALSE(layer_tree_host->is_external_pinch_gesture_active_for_testing());
}

class WebFrameWidgetWheelPageScaleTest
    : public WebFrameWidgetImplRemoteFrameSimTest,
      public testing::WithParamInterface<bool> {};

TEST_P(WebFrameWidgetWheelPageScaleTest, PixelDeltasWithExternalPageScale) {
  ScopedWheelEventDeltaExternalPageScaleForTest feature(GetParam());
  LocalDOMWindow& window = *LocalFrameRoot().GetFrame()->DomWindow();
  for (float css_zoom : {1.0f, 1.5f}) {
    for (float page_scale : {1.2f, 2.0f}) {
      VisualProperties properties;
      properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
      properties.css_zoom_factor = css_zoom;
      properties.page_scale_factor = page_scale;
      LocalFrameRootWidget()->ApplyVisualProperties(properties);
      ASSERT_NEAR(css_zoom, window.devicePixelRatio(), 1.0e-6);

      for (int modifiers :
           {WebInputEvent::kNoModifiers, WebInputEvent::kFromDebugger}) {
        for (auto units : {ui::ScrollGranularity::kScrollByPixel,
                           ui::ScrollGranularity::kScrollByPrecisePixel}) {
          SCOPED_TRACE(testing::Message()
                       << "css zoom=" << css_zoom << " page scale="
                       << page_scale << " modifiers=" << modifiers
                       << " units=" << static_cast<int>(units));
          WebMouseWheelEvent native_event(
              WebInputEvent::Type::kMouseWheel, modifiers,
              WebInputEvent::GetStaticTimeStampForTests());
          native_event.delta_x = -55 * css_zoom * page_scale;
          native_event.delta_y = 70 * css_zoom * page_scale;
          native_event.delta_units = units;
          native_event.wheel_ticks_x = -1;
          native_event.wheel_ticks_y = 1;
          native_event.SetPositionInWidget(27, 33);
          WheelEvent* event = WheelEvent::Create(native_event, window);

          const float remaining_scale = GetParam() ? 1.0f : page_scale;
          EXPECT_NEAR(55 * remaining_scale, event->deltaX(), 1.0e-4);
          EXPECT_NEAR(-70 * remaining_scale, event->deltaY(), 1.0e-4);
          EXPECT_EQ(WheelEvent::kDomDeltaPixel, event->deltaMode());
          // DOM normalization must not change the event forwarded to plugins
          // or the browser-side event that generates gesture scrolling.
          EXPECT_FLOAT_EQ(native_event.delta_x, event->NativeEvent().delta_x);
          EXPECT_FLOAT_EQ(native_event.delta_y, event->NativeEvent().delta_y);
          EXPECT_FLOAT_EQ(native_event.wheel_ticks_x,
                          event->NativeEvent().wheel_ticks_x);
          EXPECT_FLOAT_EQ(native_event.wheel_ticks_y,
                          event->NativeEvent().wheel_ticks_y);
          EXPECT_EQ(native_event.PositionInWidget(),
                    event->NativeEvent().PositionInWidget());
          EXPECT_EQ(modifiers, event->NativeEvent().GetModifiers());
        }
      }
    }
  }
}

TEST_P(WebFrameWidgetWheelPageScaleTest, PageDeltasKeepExistingNormalization) {
  ScopedWheelEventDeltaExternalPageScaleForTest feature(GetParam());
  VisualProperties properties;
  properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  properties.css_zoom_factor = 1.5f;
  properties.page_scale_factor = 1.2f;
  LocalFrameRootWidget()->ApplyVisualProperties(properties);
  LocalDOMWindow& window = *LocalFrameRoot().GetFrame()->DomWindow();

  for (int modifiers :
       {WebInputEvent::kNoModifiers, WebInputEvent::kFromDebugger}) {
    WebMouseWheelEvent native_event(
        WebInputEvent::Type::kMouseWheel, modifiers,
        WebInputEvent::GetStaticTimeStampForTests());
    native_event.delta_x = -1;
    native_event.delta_y = 1;
    native_event.delta_units = ui::ScrollGranularity::kScrollByPage;
    WheelEvent* event = WheelEvent::Create(native_event, window);
    EXPECT_DOUBLE_EQ(1 / window.devicePixelRatio(), event->deltaX());
    EXPECT_DOUBLE_EQ(-1 / window.devicePixelRatio(), event->deltaY());
    EXPECT_EQ(WheelEvent::kDomDeltaPage, event->deltaMode());
    EXPECT_FLOAT_EQ(-1, event->NativeEvent().delta_x);
    EXPECT_FLOAT_EQ(1, event->NativeEvent().delta_y);
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebFrameWidgetWheelPageScaleTest,
                         testing::Bool());

TEST_F(WebFrameWidgetSimTest, WheelDeltasDoNotApplyTopLevelPageScaleTwice) {
  ScopedWheelEventDeltaExternalPageScaleForTest feature(true);
  WebView().SetPageScaleFactor(2.0f);
  for (int modifiers :
       {WebInputEvent::kNoModifiers, WebInputEvent::kFromDebugger}) {
    WebMouseWheelEvent native_event(
        WebInputEvent::Type::kMouseWheel, modifiers,
        WebInputEvent::GetStaticTimeStampForTests());
    native_event.delta_x = -110;
    native_event.delta_y = 140;
    native_event.delta_units = ui::ScrollGranularity::kScrollByPrecisePixel;
    WebMouseWheelEvent transformed = TransformWebMouseWheelEvent(
        MainFrame().GetFrame()->View(), native_event);
    ASSERT_FLOAT_EQ(2, transformed.FrameScale());
    WheelEvent* event = WheelEvent::Create(transformed, Window());
    EXPECT_DOUBLE_EQ(55, event->deltaX());
    EXPECT_DOUBLE_EQ(-70, event->deltaY());
    EXPECT_FLOAT_EQ(native_event.delta_x, event->NativeEvent().delta_x);
    EXPECT_FLOAT_EQ(native_event.delta_y, event->NativeEvent().delta_y);
    EXPECT_FLOAT_EQ(2, event->NativeEvent().FrameScale());
  }
}

// Since std::unique_ptr<InputHandlerProxy::DidOverscrollParams> isn't copyable
// we can't use the MockCallback template.
class MockHandledEventCallback {
 public:
  MockHandledEventCallback() = default;
  MockHandledEventCallback(const MockHandledEventCallback&) = delete;
  MockHandledEventCallback& operator=(const MockHandledEventCallback&) = delete;
  MOCK_METHOD4_T(Run,
                 void(mojom::InputEventResultState,
                      const ui::LatencyInfo&,
                      InputHandlerProxy::DidOverscrollParams*,
                      std::optional<cc::TouchAction>));

  WidgetBaseInputHandler::HandledEventCallback GetCallback() {
    return BindOnce(&MockHandledEventCallback::HandleCallback,
                    Unretained(this));
  }

 private:
  void HandleCallback(
      mojom::InputEventResultState ack_state,
      const ui::LatencyInfo& latency_info,
      std::unique_ptr<InputHandlerProxy::DidOverscrollParams> overscroll,
      std::optional<cc::TouchAction> touch_action) {
    Run(ack_state, latency_info, overscroll.get(), touch_action);
  }
};

class MockWebFrameWidgetImpl : public frame_test_helpers::TestWebFrameWidget {
 public:
  using frame_test_helpers::TestWebFrameWidget::TestWebFrameWidget;

  MOCK_METHOD1(HandleInputEvent,
               WebInputEventResult(const WebCoalescedInputEvent&));
  MOCK_METHOD0(DispatchBufferedTouchEvents, WebInputEventResult());

  MOCK_METHOD4(ObserveGestureEventAndResult,
               void(const WebGestureEvent& gesture_event,
                    const gfx::Vector2dF& unused_delta,
                    const cc::OverscrollBehavior& overscroll_behavior,
                    bool event_processed));

  MOCK_METHOD3(RequestDecode,
               void(const cc::DrawImage&,
                    base::OnceCallback<void(bool)>,
                    bool));
};

class WebFrameWidgetImplSimTest : public SimTest {
 public:
  frame_test_helpers::TestWebFrameWidget* CreateWebFrameWidget(
      base::PassKey<WebLocalFrame> pass_key,
      CrossVariantMojoAssociatedRemote<
          mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::FrameWidgetInterfaceBase>
          frame_widget,
      CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
          widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
          widget,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const viz::FrameSinkId& frame_sink_id,
      bool hidden,
      bool never_composited,
      bool is_for_child_local_root,
      bool is_for_nested_main_frame,
      bool is_for_scalable_page) override {
    return MakeGarbageCollected<MockWebFrameWidgetImpl>(
        pass_key, std::move(frame_widget_host), std::move(frame_widget),
        std::move(widget_host), std::move(widget), std::move(task_runner),
        frame_sink_id, hidden, never_composited, is_for_child_local_root,
        is_for_nested_main_frame, is_for_scalable_page);
  }

  MockWebFrameWidgetImpl* MockMainFrameWidget() {
    return static_cast<MockWebFrameWidgetImpl*>(MainFrame().FrameWidget());
  }

  EventHandler& GetEventHandler() {
    return GetDocument().GetFrame()->GetEventHandler();
  }

  void SendInputEvent(const WebInputEvent& event,
                      WidgetBaseInputHandler::HandledEventCallback callback) {
    MockMainFrameWidget()->ProcessInputEventSynchronouslyForTesting(
        WebCoalescedInputEvent(event.Clone(), {}, {}, ui::LatencyInfo()),
        std::move(callback));
  }

  void OnStartStylusWriting() {
    MockMainFrameWidget()->OnStartStylusWriting(
#if BUILDFLAG(IS_WIN)
        /*focus_widget_rect_in_dips=*/gfx::Rect(),
#endif  // BUILDFLAG(IS_WIN)
        base::DoNothing());
  }
};

TEST_F(WebFrameWidgetImplSimTest, CursorChange) {
  ui::Cursor cursor;

  frame_test_helpers::TestWebFrameWidgetHost& widget_host =
      MockMainFrameWidget()->WidgetHost();

  MockMainFrameWidget()->SetCursor(cursor);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(widget_host.CursorSetCount(), 1u);

  MockMainFrameWidget()->SetCursor(cursor);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(widget_host.CursorSetCount(), 1u);

  EXPECT_CALL(*MockMainFrameWidget(), HandleInputEvent(_))
      .WillOnce(::testing::Return(WebInputEventResult::kNotHandled));
  SendInputEvent(
      SyntheticWebMouseEventBuilder::Build(WebInputEvent::Type::kMouseLeave),
      base::DoNothing());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(widget_host.CursorSetCount(), 1u);

  MockMainFrameWidget()->SetCursor(cursor);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(widget_host.CursorSetCount(), 2u);
}

// Ensures that the compositor thread gets sent the gesture event & overscroll
// amount for an overscroll initiated by a touchpad.
TEST_F(WebFrameWidgetImplSimTest, SendElasticOverscrollForTouchpad) {
  WebGestureEvent scroll(WebInputEvent::Type::kGestureScrollUpdate,
                         WebInputEvent::kNoModifiers, base::TimeTicks::Now(),
                         WebGestureDevice::kTouchpad);
  scroll.SetPositionInWidget(gfx::PointF(-10, 0));
  scroll.data.scroll_update.delta_y = 10;

  // We only really care that ObserveGestureEventAndResult was called; we
  // therefore suppress the warning for the call to
  // HandleInputEvent().
  EXPECT_CALL(*MockMainFrameWidget(), ObserveGestureEventAndResult(_, _, _, _))
      .Times(1);
  EXPECT_CALL(*MockMainFrameWidget(), HandleInputEvent(_))
      .Times(testing::AnyNumber());

  SendInputEvent(scroll, base::DoNothing());
}

// Ensures that the compositor thread gets sent the gesture event & overscroll
// amount for an overscroll initiated by a touchscreen.
TEST_F(WebFrameWidgetImplSimTest, SendElasticOverscrollForTouchscreen) {
  WebGestureEvent scroll(WebInputEvent::Type::kGestureScrollUpdate,
                         WebInputEvent::kNoModifiers, base::TimeTicks::Now(),
                         WebGestureDevice::kTouchscreen);
  scroll.SetPositionInWidget(gfx::PointF(-10, 0));
  scroll.data.scroll_update.delta_y = 10;

  // We only really care that ObserveGestureEventAndResult was called; we
  // therefore suppress the warning for the call to
  // HandleInputEvent().
  EXPECT_CALL(*MockMainFrameWidget(), ObserveGestureEventAndResult(_, _, _, _))
      .Times(1);
  EXPECT_CALL(*MockMainFrameWidget(), HandleInputEvent(_))
      .Times(testing::AnyNumber());

  SendInputEvent(scroll, base::DoNothing());
}

TEST_F(WebFrameWidgetImplSimTest, TestStartStylusWritingForInputElement) {
  ScopedStylusHandwritingForTest enable_stylus_handwriting(true);
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <body style='padding: 0px; width: 400px; height: 400px;'>
      <input type='text' id='first' style='width: 100px; height: 100px;'>
      </body>
      )HTML");
  Compositor().BeginFrame();
  Element* first = DynamicTo<Element>(GetElementById("first"));
  WebPointerEvent event(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kPen,
                           WebPointerProperties::Button::kLeft,
                           gfx::PointF(100, 100), gfx::PointF(100, 100)),
      1, 1);
  GetEventHandler().HandlePointerEvent(event, Vector<WebPointerEvent>(),
                                       Vector<WebPointerEvent>());
  EXPECT_EQ(nullptr, GetDocument().FocusedElement());
  OnStartStylusWriting();
  EXPECT_EQ(first, GetDocument().FocusedElement());
}

TEST_F(WebFrameWidgetImplSimTest,
       TestStartStylusWritingForContentEditableElement) {
  ScopedStylusHandwritingForTest enable_stylus_handwriting(true);
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <body style='padding: 0px; width: 400px; height: 400px;'>
      <div contenteditable='true' id='first' style='width: 100px; height: 100px;'></div>
      </body>
      )HTML");
  Compositor().BeginFrame();
  Element* first = DynamicTo<Element>(GetElementById("first"));
  WebPointerEvent event(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kPen,
                           WebPointerProperties::Button::kLeft,
                           gfx::PointF(100, 100), gfx::PointF(100, 100)),
      1, 1);
  GetEventHandler().HandlePointerEvent(event, Vector<WebPointerEvent>(),
                                       Vector<WebPointerEvent>());
  EXPECT_EQ(nullptr, GetDocument().FocusedElement());
  OnStartStylusWriting();
  EXPECT_EQ(first, GetDocument().FocusedElement());
}

TEST_F(WebFrameWidgetImplSimTest,
       TestStartStylusWritingForContentEditableChildElement) {
  ScopedStylusHandwritingForTest enable_stylus_handwriting(true);
  WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <body style='padding: 0px; width: 400px; height: 400px;'>
      <div contenteditable='true' id='first'>
      <div id='second' style='width: 100px; height: 100px;'>Hello</div>
      </div>
      </body>
      )HTML");
  Compositor().BeginFrame();
  Element* first = DynamicTo<Element>(GetElementById("first"));
  Element* second = DynamicTo<Element>(GetElementById("second"));
  WebPointerEvent event(
      WebInputEvent::Type::kPointerDown,
      WebPointerProperties(1, WebPointerProperties::PointerType::kPen,
                           WebPointerProperties::Button::kLeft,
                           gfx::PointF(100, 100), gfx::PointF(100, 100)),
      1, 1);
  GetEventHandler().HandlePointerEvent(event, Vector<WebPointerEvent>(),
                                       Vector<WebPointerEvent>());
  EXPECT_EQ(second, GetEventHandler().CurrentTouchDownElement());
  EXPECT_EQ(nullptr, GetDocument().FocusedElement());
  OnStartStylusWriting();
  EXPECT_EQ(first, GetDocument().FocusedElement());
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeDecodeSimple) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("https://example.com/image.png"),
      test::CoreTestDataPath("background_image.png"));
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(1);
  doc_request.Complete(
      R"HTML(
<!DOCTYPE html>
<img id="img" width=400 height=300 src="image.png">
      )HTML");
  url_test_helpers::ServeAsynchronousRequests();
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeDecodeOutsideViewport) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("https://example.com/image.png"),
      test::CoreTestDataPath("background_image.png"));
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
  doc_request.Complete(
      R"HTML(
<!DOCTYPE html>
<div id="spacer" style="height:110vh"></div>
<img id="img" width=300 height=300 src="image.png">
      )HTML");
  url_test_helpers::ServeAsynchronousRequests();
  Compositor().BeginFrame();
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeDecodeBackgroundImage) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("https://example.com/image.png"),
      test::CoreTestDataPath("background_image.png"));
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
  doc_request.Complete(
      R"HTML(
<!DOCTYPE html>
<div style="background-image:url('image.png');height:300px;width:300px"></div>
      )HTML");
  url_test_helpers::ServeAsynchronousRequests();
}

// An img element may get a small layout size when layout runs prior to
// intrinsic sizing info being available. In that case, we skip the expensive
// visibility computation for performance reasons. When the image resource loads
// and it turns out to be above the speculative decode size threshold, we may
// still speculatively decode it, but not until a subsequent layout runs during
// which the img element's visibility will be computed.
TEST_F(WebFrameWidgetImplSimTest, SpeculativeDecodeSmallLayoutSizeBeforeLoad) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  SimRequest image_1_request("https://example.com/image1.png", "image/png");
  SimRequest image_2_request("https://example.com/image2.png", "image/png");
  auto* widget = WebView().MainFrameViewWidget();
  widget->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  {
    EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
    doc_request.Complete(
        R"HTML(<!DOCTYPE html>
        <img id="img1">
        <img id="img2" style="min-width:10px;min-height:10px">
      )HTML");
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  {
    // Set the src attribute and load the image without doing layout. Priority
    // has not been calculated, so speculative decode cannot start.
    EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
    HTMLImageElement* image1 = To<HTMLImageElement>(
        GetDocument().QuerySelector(AtomicString("#img1")));
    image1->setAttribute(html_names::kSrcAttr, AtomicString("image1.png"));
    HTMLImageElement* image2 = To<HTMLImageElement>(
        GetDocument().QuerySelector(AtomicString("#img2")));
    image2->setAttribute(html_names::kSrcAttr, AtomicString("image2.png"));
    // The fetch is initiated synchronously from a microtask after src is set.
    GetDocument().GetAgent().PerformMicrotaskCheckpoint();
    image_1_request.Complete(*test::ReadFromFile(
        test::CoreTestDataPath("notifications/120x120.png")));
    image_2_request.Complete(*test::ReadFromFile(
        test::CoreTestDataPath("notifications/500x500.png")));
    EXPECT_FALSE(To<LayoutImage>(image1->GetLayoutObject())
                     ->CachedResourcePriority()
                     .has_value());
    EXPECT_FALSE(To<LayoutImage>(image2->GetLayoutObject())
                     ->CachedResourcePriority()
                     .has_value());
  }

  {
    // Speculative decode should start after the next layout.
    EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(2);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  }
}

// A speculative decode of an image with extrinsic sizes does not need to wait
// for layout.
TEST_F(WebFrameWidgetImplSimTest, SpeculativeDecodeWithExtrinsicSize) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  SimRequest image_request("https://example.com/image.png", "image/png");
  auto* widget = WebView().MainFrameViewWidget();
  widget->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  {
    EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(1);
    doc_request.Complete(
        R"HTML(<!DOCTYPE html>
        <img style="width:240px;height:240px" src="image.png">
      )HTML");
    Compositor().BeginFrame();
    test::RunPendingTasks();
    image_request.Complete(*test::ReadFromFile(
        test::CoreTestDataPath("notifications/120x120.png")));
    test::RunPendingTasks();
  }
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeImageDecodeBeforeLayout) {
  // Check that a speculative decode can start as soon as an img element gets a
  // src based on prior layout information, without waiting for a subsequent
  // layout to happen.
  base::test::ScopedFeatureList feature_list(
      features::kSpeculativeImageDecodes);
  SimRequest request("https://example.com/test.html", "text/html");
  SimRequest image_request("https://example.com/image.png", "image/png");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
      <!DOCTYPE html>
      <html><body><img width=340 height=380/></body></html>
  )HTML");
  Compositor().BeginFrame();
  HTMLImageElement* image =
      To<HTMLImageElement>(GetDocument().QuerySelector(AtomicString("img")));
  LayoutImage* layout_image = To<LayoutImage>(image->GetLayoutObject());
  EXPECT_TRUE(layout_image->CachedResourcePriority().has_value());
  EXPECT_EQ(layout_image->CachedResourcePriority()
                .value_or(ResourcePriority())
                .visibility,
            ResourcePriority::kVisible);
  // Decode size should be based on layout size; note that this does not
  // actually match the intrinsic size of the data URL below.
  EXPECT_EQ(layout_image->CachedSpeculativeDecodeSize(), gfx::Size(340, 380));

  image->setAttribute(html_names::kSrcAttr, AtomicString("image.png"));
  // The fetch is initiated synchronously from a microtask after src is set.
  GetDocument().GetAgent().PerformMicrotaskCheckpoint();
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, true)).Times(1);
  image_request.Complete(*test::ReadFromFile(
      test::CoreTestDataPath("notifications/3000x2000.png")));
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeImageDecodeMinimumSize) {
  // Tests that an image with large layout size but small intrinsic image size
  // will not be speculatively decoded.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  url_test_helpers::RegisterMockedURLLoad(
      url_test_helpers::ToKURL("https://example.com/image.png"),
      test::CoreTestDataPath("notifications/48x48.png"));
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
  doc_request.Complete(
      R"HTML(
<!DOCTYPE html>
<img id="img" width=400 height=300 src="image.png">
      )HTML");
  url_test_helpers::ServeAsynchronousRequests();
}

TEST_F(WebFrameWidgetImplSimTest, SpeculativeImageDecodeMultiple) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kSpeculativeImageDecodes,
       ::features::kSendExplicitDecodeRequestsImmediately},
      /*disabled_features=*/{});
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest doc_request("https://example.com/test.html", "text/html");
  SimRequest image_a_request("https://example.com/a.png", "image/png");
  SimRequest image_b_request("https://example.com/b.png", "image/png");
  LoadURL("https://example.com/test.html");
  {
    EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, _)).Times(0);
    doc_request.Complete(
        R"HTML(
<!DOCTYPE html>
<img id="img_a" width=500 height=500 src="a.png">
<img id="img_b" width=3000 height=1000 src="b.png">
      )HTML");
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }
  EXPECT_CALL(*MockMainFrameWidget(), RequestDecode(_, _, true)).Times(2);
  image_a_request.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("notifications/500x500.png")));
  image_b_request.Complete(*test::ReadFromFile(
      test::CoreTestDataPath("notifications/3000x1000.png")));
}

#if BUILDFLAG(IS_WIN)
struct ProximateBoundsCollectionArgs final {
  base::RepeatingCallback<gfx::Rect(const Document&)>
      get_focus_widget_rect_in_dips;
  std::string expected_focus_id;
  bool expect_null_proximate_bounds;
  gfx::Range expected_range;
  std::vector<gfx::Rect> expected_bounds;
};

std::ostream& operator<<(std::ostream& os,
                         const ProximateBoundsCollectionArgs& args) {
  os << "\nexpected_focus_id: " << args.expected_focus_id;
  os << "\nexpect_null_proximate_bounds: " << args.expect_null_proximate_bounds;
  os << "\nexpected_range: " << args.expected_range;
  os << "\nexpected_bounds.size: [";
  for (const auto& bounds : args.expected_bounds) {
    os << "{" << bounds.ToString() << "}, ";
  }
  os << "]";
  return os;
}

struct WebFrameWidgetProximateBoundsCollectionSimTestParam {
  using TupleType = std::tuple</*enable_stylus_handwriting_win=*/bool,
                               /*html_document=*/std::string,
                               /*args=*/ProximateBoundsCollectionArgs>;
  explicit WebFrameWidgetProximateBoundsCollectionSimTestParam(TupleType tup)
      : enable_stylus_handwriting_win_(std::get<0>(tup)),
        html_document_(std::get<1>(tup)),
        proximate_bounds_collection_args_(std::get<2>(tup)) {}

  bool IsStylusHandwritingWinEnabled() const {
    return enable_stylus_handwriting_win_;
  }

  const std::string& GetHTMLDocument() const { return html_document_; }

  const std::string& GetExpectedFocusId() const {
    return proximate_bounds_collection_args_.expected_focus_id;
  }

  gfx::Rect GetFocusWidgetRectInDips(const Document& document) const {
    return proximate_bounds_collection_args_.get_focus_widget_rect_in_dips.Run(
        document);
  }

  bool ExpectNullProximateBounds() const {
    return proximate_bounds_collection_args_.expect_null_proximate_bounds;
  }

  const gfx::Range& GetExpectedRange() const {
    return proximate_bounds_collection_args_.expected_range;
  }

  const std::vector<gfx::Rect>& GetExpectedBounds() const {
    return proximate_bounds_collection_args_.expected_bounds;
  }

 private:
  friend std::ostream& operator<<(
      std::ostream& os,
      const WebFrameWidgetProximateBoundsCollectionSimTestParam& param);
  const bool enable_stylus_handwriting_win_;
  const std::string html_document_;
  const ProximateBoundsCollectionArgs proximate_bounds_collection_args_;
};

std::ostream& operator<<(
    std::ostream& os,
    const WebFrameWidgetProximateBoundsCollectionSimTestParam& param) {
  return os << "\nenable_stylus_handwriting_win: "
            << param.enable_stylus_handwriting_win_
            << "\nhtml_document: " << param.html_document_
            << "\nproximate_bounds_collection_args: {"
            << param.proximate_bounds_collection_args_ << "}";
}

class WebFrameWidgetProximateBoundsCollectionSimTestBase
    : public WebFrameWidgetImplSimTest {
 public:
  void LoadDocument(const String& html_document) {
    WebView().MainFrameViewWidget()->Resize(gfx::Size(400, 400));
    SimRequest request("https://example.com/test.html", "text/html");
    SimSubresourceRequest style_resource("https://example.com/styles.css",
                                         "text/css");
    SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                        "font/woff2");
    LoadURL("https://example.com/test.html");
    request.Complete(html_document);
    style_resource.Complete(R"CSS(
      @font-face {
        font-family: custom-font;
        src: url(https://example.com/Ahem.woff2) format("woff2");
      }
      body {
        margin: 0;
        padding: 0;
        border: 0;
        width: 400px;
        height: 400px;
      }
      #target_editable,
      #target_readonly,
      #second,
      #touch_fallback {
        font: 10px/1 custom-font, monospace;
        margin: 0;
        padding: 0;
        border: none;
        width: 260px;
      }
      #touch_fallback {
        position: absolute;
        left: 0px;
        top: 200px;
      }
    )CSS");
    Compositor().BeginFrame();
    // Finish font loading, and trigger invalidations.
    font_resource.Complete(
        *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
    Compositor().BeginFrame();
  }

  void HandlePointerDownEventOverTouchFallback() {
    const Element* touch_fallback = GetElementById("touch_fallback");
    const gfx::Point tap_point = touch_fallback->BoundsInWidget().CenterPoint();
    const WebPointerEvent event(
        WebInputEvent::Type::kPointerDown,
        WebPointerProperties(1, WebPointerProperties::PointerType::kPen,
                             WebPointerProperties::Button::kLeft,
                             gfx::PointF(tap_point), gfx::PointF(tap_point)),
        1, 1);
    GetEventHandler().HandlePointerEvent(event, Vector<WebPointerEvent>(),
                                         Vector<WebPointerEvent>());
    EXPECT_EQ(GetDocument().FocusedElement(), nullptr);
  }

  void OnStartStylusWriting(const gfx::Rect& focus_widget_rect_in_dips) {
    MockMainFrameWidget()->OnStartStylusWriting(
        focus_widget_rect_in_dips,
        blink::BindOnce(&WebFrameWidgetProximateBoundsCollectionSimTestBase::
                            OnStartStylusWritingComplete,
                        weak_factory_.GetWeakPtr()));
  }

  const mojom::blink::ProximateCharacterRangeBounds* GetLastProximateBounds()
      const {
    return last_proximate_bounds_.get();
  }

 protected:
  explicit WebFrameWidgetProximateBoundsCollectionSimTestBase(
      bool enable_stylus_handwriting_win) {
    if (enable_stylus_handwriting_win) {
      // Note: kProximateBoundsCollectionHalfLimit is negative here to exercise
      // the absolute value logic in `ProximateBoundsCollectionHalfLimit()`.
      // Logically positive and negative values are equivalent for this, so it
      // has no special meaning.
      scoped_feature_list_.InitWithFeaturesAndParameters(
          /*enabled_features=*/
          {{stylus_handwriting::win::kStylusHandwritingWin,
            base::FieldTrialParams()},
           {stylus_handwriting::win::kProximateBoundsCollection,
            base::FieldTrialParams(
                {{stylus_handwriting::win::kProximateBoundsCollectionHalfLimit
                      .name,
                  base::NumberToString(-2)}})}},
          /*disabled_features=*/{});
      enable_stylus_handwriting_.emplace(true);
    } else {
      scoped_feature_list_.InitWithFeaturesAndParameters(
          /*enabled_features=*/{},
          /*disabled_features=*/{
              stylus_handwriting::win::kStylusHandwritingWin});
    }
  }

 private:
  void OnStartStylusWritingComplete(
      mojom::blink::StylusWritingFocusResultPtr focus_result) {
    last_proximate_bounds_ =
        focus_result ? std::move(focus_result->proximate_bounds) : nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  // Needed in tests because StyleAdjuster::AdjustEffectiveTouchAction depends
  // on `RuntimeEnabledFeatures::StylusHandwritingEnabled()` to remove
  // TouchAction::kInternalNotWritable from TouchAction::kAuto.
  // In production this will be handled by web contents prefs propagation.
  std::optional<ScopedStylusHandwritingForTest> enable_stylus_handwriting_;
  mojom::blink::ProximateCharacterRangeBoundsPtr last_proximate_bounds_;
  base::WeakPtrFactory<WebFrameWidgetProximateBoundsCollectionSimTestBase>
      weak_factory_{this};
};

class WebFrameWidgetProximateBoundsCollectionSimTestF
    : public WebFrameWidgetProximateBoundsCollectionSimTestBase {
 public:
  WebFrameWidgetProximateBoundsCollectionSimTestF()
      : WebFrameWidgetProximateBoundsCollectionSimTestBase(
            /*enable_stylus_handwriting_win=*/true) {}

  void StartStylusWritingOnElementCenter(const Element& element) {
    gfx::Rect focus_widget_rect_in_dips(element.BoundsInWidget().CenterPoint(),
                                        gfx::Size());
    focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
    OnStartStylusWriting(focus_widget_rect_in_dips);
  }
};

class WebFrameWidgetProximateBoundsCollectionSimTestP
    : public WebFrameWidgetProximateBoundsCollectionSimTestBase,
      public testing::WithParamInterface<
          WebFrameWidgetProximateBoundsCollectionSimTestParam> {
 public:
  WebFrameWidgetProximateBoundsCollectionSimTestP()
      : WebFrameWidgetProximateBoundsCollectionSimTestBase(
            /*enable_stylus_handwriting_win=*/GetParam()
                .IsStylusHandwritingWinEnabled()) {}
};

TEST_F(WebFrameWidgetProximateBoundsCollectionSimTestF,
       ProximateBoundsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{stylus_handwriting::win::kProximateBoundsCollection,
        base::FieldTrialParams(
            {{stylus_handwriting::win::kProximateBoundsCollectionHalfLimit.name,
              base::NumberToString(0)}})}},
      /*disabled_features=*/{});
  LoadDocument(String(R"HTML(
    <!doctype html>
    <link rel="stylesheet" href="styles.css">
    <body>
      <div id='target_editable' contenteditable>ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
      <div id="touch_fallback" contenteditable>Fallback Text</div>
    </body>
  )HTML"));
  HandlePointerDownEventOverTouchFallback();
  const Element& target_editable = *GetElementById("target_editable");
  StartStylusWritingOnElementCenter(target_editable);
  EXPECT_EQ(GetDocument().FocusedElement(), target_editable);
  EXPECT_EQ(GetLastProximateBounds(), nullptr);
}

TEST_F(WebFrameWidgetProximateBoundsCollectionSimTestF, EmptyTextRange) {
  LoadDocument(String(R"HTML(
    <!doctype html>
    <link rel="stylesheet" href="styles.css">
    <body>
      <div id='target_editable' contenteditable></div>
      <div id="touch_fallback" contenteditable></div>
    </body>
  )HTML"));
  HandlePointerDownEventOverTouchFallback();
  const Element& target_editable = *GetElementById("target_editable");
  StartStylusWritingOnElementCenter(target_editable);
  EXPECT_EQ(GetDocument().FocusedElement(), target_editable);
  EXPECT_EQ(GetLastProximateBounds(), nullptr);
}

TEST_F(WebFrameWidgetProximateBoundsCollectionSimTestF, EmptyFocusRect) {
  LoadDocument(String(R"HTML(
    <!doctype html>
    <link rel="stylesheet" href="styles.css">
    <body>
      <div id='target_editable' contenteditable></div>
      <div id="touch_fallback" contenteditable>ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
    </body>
  )HTML"));
  HandlePointerDownEventOverTouchFallback();
  OnStartStylusWriting(gfx::Rect());
  EXPECT_EQ(GetDocument().FocusedElement(), GetElementById("touch_fallback"));
  EXPECT_EQ(GetLastProximateBounds(), nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebFrameWidgetProximateBoundsCollectionSimTestP,
    ::testing::ConvertGenerator<
        WebFrameWidgetProximateBoundsCollectionSimTestParam::TupleType>(
        testing::Combine(
            // std::get<0> enable_stylus_handwriting_win
            testing::Bool(),
            // std::get<1> document
            testing::Values(
                // input element test
                R"HTML(
                <!doctype html>
                <link rel="stylesheet" href="styles.css">
                <body>
                <input type='text' id='target_editable'
                       value='ABCDEFGHIJKLMNOPQRSTUVWXYZ'/>
                <div id="target_readonly">ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                <div id="touch_fallback" contenteditable>Fallback Text</div>
                </body>
                )HTML",
                // contenteditable element test
                R"HTML(
                <!doctype html>
                <link rel="stylesheet" href="styles.css">
                <body>
                <div id='target_editable' contenteditable>ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                <div id="target_readonly">ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                <div id="touch_fallback" contenteditable>Fallback Text</div>
                </body>
                )HTML",
                // contenteditable child element test
                R"HTML(
                <!doctype html>
                <link rel="stylesheet" href="styles.css">
                <body>
                <div id='target_editable' contenteditable><span id='second'>ABCDEFGHIJKLMNOPQRSTUVWXYZ</span></div>
                <div id="target_readonly">ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                <div id="touch_fallback" contenteditable>Fallback Text</div>
                </body>
                )HTML",
                // contenteditable inside <svg> <foreignObject> test
                R"HTML(
                <!doctype html>
                <link rel="stylesheet" href="styles.css">
                <svg viewBox="0 0 400 400" xmlns="http://www.w3.org/2000/svg">
                  <foreignObject x="0" y="0" width="400" height="400">
                    <div id='target_editable' contenteditable>ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                    <div id="target_readonly">ABCDEFGHIJKLMNOPQRSTUVWXYZ</div>
                    <div id="touch_fallback" contenteditable>Fallback Text</div>
                  </foreignObject>
                </svg>
                )HTML"),
            // std::get<2> proximate_bounds_collection_args
            testing::Values(
                // Test that bounds collection expands in both
                // directions relative to the pivot position up-to
                // the `ProximateBoundsCollectionHalfLimit()`.
                ProximateBoundsCollectionArgs{
                    /*get_focus_widget_rect_in_dips=*/base::BindRepeating(
                        [](const Document& document) -> gfx::Rect {
                          const Element* target = document.getElementById(
                              AtomicString("target_editable"));
                          gfx::Rect focus_widget_rect_in_dips(
                              target->BoundsInWidget().top_center(),
                              gfx::Size());
                          focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
                          return focus_widget_rect_in_dips;
                        }),
                    /*expected_focus_id=*/"target_editable",
                    /*expect_null_proximate_bounds=*/false,
                    /*expected_range=*/gfx::Range(11, 15),
                    /*expected_bounds=*/
                    {gfx::Rect(110, 0, 10, 10), gfx::Rect(120, 0, 10, 10),
                     gfx::Rect(130, 0, 10, 10), gfx::Rect(140, 0, 10, 10)}},
                // Test that bounds collection at the start of a text
                // range only expands in one direction up-to the
                // `ProximateBoundsCollectionHalfLimit()`.
                ProximateBoundsCollectionArgs{
                    /*get_focus_widget_rect_in_dips=*/base::BindRepeating(
                        [](const Document& document) -> gfx::Rect {
                          const Element* target = document.getElementById(
                              AtomicString("target_editable"));
                          gfx::Rect focus_widget_rect_in_dips(
                              target->BoundsInWidget().origin(), gfx::Size());
                          focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
                          return focus_widget_rect_in_dips;
                        }),
                    /*expected_focus_id=*/"target_editable",
                    /*expect_null_proximate_bounds=*/false,
                    /*expected_range=*/gfx::Range(0, 2),
                    /*expected_bounds=*/
                    {gfx::Rect(0, 0, 10, 10), gfx::Rect(10, 0, 10, 10)}},
                // Test that bounds collection at the end of a text
                // range only expands in one direction up-to the
                // `ProximateBoundsCollectionHalfLimit()`.
                ProximateBoundsCollectionArgs{
                    /*get_focus_widget_rect_in_dips=*/base::BindRepeating(
                        [](const Document& document) -> gfx::Rect {
                          const Element* target = document.getElementById(
                              AtomicString("target_editable"));
                          gfx::Rect focus_widget_rect_in_dips(
                              target->BoundsInWidget().top_right() -
                                  gfx::Vector2d(1, 0),
                              gfx::Size());
                          focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
                          return focus_widget_rect_in_dips;
                        }),
                    /*expected_focus_id=*/"target_editable",
                    /*expect_null_proximate_bounds=*/false,
                    /*expected_range=*/gfx::Range(24, 26),
                    /*expected_bounds=*/
                    {gfx::Rect(240, 0, 10, 10), gfx::Rect(250, 0, 9, 10)}},
                // Test that `touch_fallback` is focused when
                // `focus_widget_rect_in_dips` misses, but it shouldn't collect
                // bounds because the pivot offset cannot be determined.
                ProximateBoundsCollectionArgs{
                    /*get_focus_widget_rect_in_dips=*/base::BindRepeating(
                        [](const Document& document) -> gfx::Rect {
                          const Element* target = document.getElementById(
                              AtomicString("target_editable"));
                          gfx::Rect focus_widget_rect_in_dips(
                              target->BoundsInWidget().right_center() +
                                  gfx::Vector2d(100, 0),
                              gfx::Size());
                          focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
                          return focus_widget_rect_in_dips;
                        }),
                    /*expected_focus_id=*/"touch_fallback",
                    /*expect_null_proximate_bounds=*/true,
                    /*expected_range=*/gfx::Range(),
                    /*expected_bounds=*/{}},
                // Test that `touch_fallback` is focused when
                // `focus_widget_rect_in_dips` hits non-editable content, but it
                // shouldn't collect bounds because the pivot offset cannot be
                // determined.
                ProximateBoundsCollectionArgs{
                    /*get_focus_widget_rect_in_dips=*/base::BindRepeating(
                        [](const Document& document) -> gfx::Rect {
                          const Element* target = document.getElementById(
                              AtomicString("target_readonly"));
                          gfx::Rect focus_widget_rect_in_dips(
                              target->BoundsInWidget().CenterPoint(),
                              gfx::Size());
                          focus_widget_rect_in_dips.Outset(gfx::Outsets(25));
                          return focus_widget_rect_in_dips;
                        }),
                    /*expected_focus_id=*/"touch_fallback",
                    /*expect_null_proximate_bounds=*/true,
                    /*expected_range=*/gfx::Range(),
                    /*expected_bounds=*/{}}))));

TEST_P(WebFrameWidgetProximateBoundsCollectionSimTestP,
       TestProximateBoundsCollection) {
  LoadDocument(String(GetParam().GetHTMLDocument()));
  HandlePointerDownEventOverTouchFallback();
  OnStartStylusWriting(GetParam().GetFocusWidgetRectInDips(GetDocument()));
  if (!GetParam().IsStylusHandwritingWinEnabled()) {
    EXPECT_EQ(GetDocument().FocusedElement(), nullptr);
    EXPECT_EQ(GetLastProximateBounds(), nullptr);
    return;
  }

  // Focus expectations.
  const Element* expected_focus =
      GetElementById(GetParam().GetExpectedFocusId().c_str());
  const Element* actual_focus = GetDocument().FocusedElement();
  ASSERT_NE(actual_focus, nullptr);
  EXPECT_EQ(actual_focus, expected_focus);

  // `Proximate` bounds cache expectations.
  EXPECT_EQ(!GetLastProximateBounds(), GetParam().ExpectNullProximateBounds());
  if (!GetParam().ExpectNullProximateBounds()) {
    EXPECT_EQ(GetLastProximateBounds()->range, GetParam().GetExpectedRange());
    EXPECT_TRUE(
        std::equal(GetLastProximateBounds()->widget_bounds_in_dips.begin(),
                   GetLastProximateBounds()->widget_bounds_in_dips.end(),
                   GetParam().GetExpectedBounds().begin(),
                   GetParam().GetExpectedBounds().end()));
  }
}
#endif  // BUILDFLAG(IS_WIN)

class NotifySwapTimesWebFrameWidgetTest : public SimTest {
 public:
  void SetUp() override {
    SimTest::SetUp();

    WebView().StopDeferringMainFrameUpdate();
    FrameWidgetBase()->UpdateCompositorViewportRect(gfx::Rect(200, 100));
    Compositor().BeginFrame();

    auto* root_layer =
        FrameWidgetBase()->LayerTreeHostForTesting()->root_layer();
    auto color_layer = cc::SolidColorLayer::Create();
    color_layer->SetBounds(gfx::Size(100, 100));
    cc::CopyProperties(root_layer, color_layer.get());
    root_layer->SetChildLayerList(cc::LayerList({color_layer}));
    color_layer->SetBackgroundColor(SkColors::kRed);
  }

  WebFrameWidgetImpl* FrameWidgetBase() {
    return static_cast<WebFrameWidgetImpl*>(MainFrame().FrameWidget());
  }

  // |swap_to_presentation| determines how long after swap should presentation
  // happen. This can be negative, positive, or zero. If zero, an invalid (null)
  // presentation time is used.
  void CompositeAndWaitForPresentation(base::TimeDelta swap_to_presentation) {
    base::RunLoop swap_run_loop;
    base::RunLoop presentation_run_loop;

    // Register callbacks for swap and presentation times.
    base::TimeTicks swap_time;
    static_cast<WebFrameWidgetImpl*>(MainFrame().FrameWidget())
        ->NotifySwapAndPresentationTimeForTesting(
            {blink::BindOnce(
                 [](base::OnceClosure swap_quit_closure,
                    base::TimeTicks* swap_time, base::TimeTicks timestamp) {
                   CHECK(!timestamp.is_null());
                   *swap_time = timestamp;
                   std::move(swap_quit_closure).Run();
                 },
                 swap_run_loop.QuitClosure(), blink::Unretained(&swap_time)),
             blink::BindOnce(
                 [](base::OnceClosure presentation_quit_closure,
                    const viz::FrameTimingDetails& presentation_details) {
                   base::TimeTicks timestamp =
                       presentation_details.presentation_feedback.timestamp;
                   CHECK(!timestamp.is_null());
                   std::move(presentation_quit_closure).Run();
                 },
                 presentation_run_loop.QuitClosure())});

    // Composite and wait for the swap to complete.
    Compositor().BeginFrame(/*time_delta_in_seconds=*/0.016, /*raster=*/true);
    swap_run_loop.Run();

    // Present and wait for it to complete.
    viz::FrameTimingDetails timing_details;
    if (!swap_to_presentation.is_zero()) {
      timing_details.presentation_feedback = gfx::PresentationFeedback(
          swap_time + swap_to_presentation, base::Milliseconds(16), 0);
    }
    auto* last_frame_sink = GetWebFrameWidget().LastCreatedFrameSink();
    last_frame_sink->NotifyDidPresentCompositorFrame(1, timing_details);
    presentation_run_loop.Run();
  }
};

// Verifies that the presentation callback is called after the first successful
// presentation (skips failed presentations in between).
TEST_F(NotifySwapTimesWebFrameWidgetTest, NotifyOnSuccessfulPresentation) {
  base::HistogramTester histograms;

  constexpr base::TimeDelta swap_to_failed = base::Microseconds(2);
  constexpr base::TimeDelta failed_to_successful = base::Microseconds(3);

  base::RunLoop swap_run_loop;
  base::RunLoop presentation_run_loop;

  base::TimeTicks failed_presentation_time;
  base::TimeTicks successful_presentation_time;

  WebFrameWidgetImpl::PromiseCallbacks callbacks = {
      base::BindLambdaForTesting([&](base::TimeTicks timestamp) {
        DCHECK(!timestamp.is_null());

        // Now that the swap time is known, we can determine what
        // timestamps should we use for the failed and the subsequent
        // successful presentations.
        DCHECK(failed_presentation_time.is_null());
        failed_presentation_time = timestamp + swap_to_failed;
        DCHECK(successful_presentation_time.is_null());
        successful_presentation_time =
            failed_presentation_time + failed_to_successful;

        swap_run_loop.Quit();
      }),
      base::BindLambdaForTesting(
          [&](const viz::FrameTimingDetails& presentation_details) {
            base::TimeTicks timestamp =
                presentation_details.presentation_feedback.timestamp;
            CHECK(!timestamp.is_null());
            CHECK(!failed_presentation_time.is_null());
            CHECK(!successful_presentation_time.is_null());

            // Verify that this callback is run in response to the
            // successful presentation, not the failed one before that.
            EXPECT_NE(timestamp, failed_presentation_time);
            EXPECT_EQ(timestamp, successful_presentation_time);

            presentation_run_loop.Quit();
          })};

#if BUILDFLAG(IS_MAC)
  // Assign a ca_layer error code.
  constexpr gfx::CALayerResult ca_layer_error_code =
      gfx::kCALayerFailedTileNotCandidate;

  callbacks.core_animation_error_code_callback = base::BindLambdaForTesting(
      [&](gfx::CALayerResult core_animation_error_code) {
        // Verify that the error code received here is the same as the
        // one sent to DidPresentCompositorFrame.
        EXPECT_EQ(ca_layer_error_code, core_animation_error_code);

        presentation_run_loop.Quit();
      });
#endif

  // Register callbacks for swap and presentation times.
  static_cast<WebFrameWidgetImpl*>(MainFrame().FrameWidget())
      ->NotifySwapAndPresentationTimeForTesting(std::move(callbacks));

  // Composite and wait for the swap to complete.
  Compositor().BeginFrame(/*time_delta_in_seconds=*/0.016, /*raster=*/true);
  swap_run_loop.Run();

  // Respond with a failed presentation feedback.
  DCHECK(!failed_presentation_time.is_null());
  viz::FrameTimingDetails failed_timing_details;
  failed_timing_details.presentation_feedback = gfx::PresentationFeedback(
      failed_presentation_time, base::Milliseconds(16),
      gfx::PresentationFeedback::kFailure);
  GetWebFrameWidget().LastCreatedFrameSink()->NotifyDidPresentCompositorFrame(
      1, failed_timing_details);

  // Respond with a successful presentation feedback.
  DCHECK(!successful_presentation_time.is_null());
  viz::FrameTimingDetails successful_timing_details;
  successful_timing_details.presentation_feedback = gfx::PresentationFeedback(
      successful_presentation_time, base::Milliseconds(16), 0);
#if BUILDFLAG(IS_MAC)
  successful_timing_details.presentation_feedback.ca_layer_error_code =
      ca_layer_error_code;
#endif
  GetWebFrameWidget().LastCreatedFrameSink()->NotifyDidPresentCompositorFrame(
      2, successful_timing_details);

  // Wait for the presentation callback to be called. It should be called with
  // the timestamp of the successful presentation.
  presentation_run_loop.Run();
}

// Tests that the presentation callback is only triggered if there’s
// a successful commit to the compositor.
TEST_F(NotifySwapTimesWebFrameWidgetTest,
       ReportPresentationOnlyOnSuccessfulCommit) {
  base::HistogramTester histograms;
  constexpr base::TimeDelta delta = base::Milliseconds(16);
  constexpr base::TimeDelta delta_from_swap_time = base::Microseconds(2);

  base::RunLoop swap_run_loop;
  base::RunLoop presentation_run_loop;
  base::TimeTicks presentation_time;

  // Register callbacks for swap and presentation times.
  static_cast<WebFrameWidgetImpl*>(MainFrame().FrameWidget())
      ->NotifySwapAndPresentationTimeForTesting(
          {base::BindLambdaForTesting([&](base::TimeTicks timestamp) {
             DCHECK(!timestamp.is_null());
             DCHECK(presentation_time.is_null());

             // Set the expected presentation time after the swap takes place.
             presentation_time = timestamp + delta_from_swap_time;
             swap_run_loop.Quit();
           }),
           base::BindLambdaForTesting(
               [&](const viz::FrameTimingDetails& presentation_details) {
                 base::TimeTicks timestamp =
                     presentation_details.presentation_feedback.timestamp;
                 CHECK(!timestamp.is_null());
                 CHECK(!presentation_time.is_null());

                 // Verify that the presentation is only reported on the
                 // successful commit to the compositor.
                 EXPECT_EQ(timestamp, presentation_time);
                 presentation_run_loop.Quit();
               })});

  // Simulate a failed commit to the compositor, which should not trigger either
  // a swap or a presentation callback in response.
  auto* layer_tree_host = Compositor().LayerTreeHost();
  layer_tree_host->GetSwapPromiseManager()->BreakSwapPromises(
      cc::SwapPromise::DidNotSwapReason::COMMIT_FAILS);

  // Check that a swap callback wasn't triggered for the above failed commit.
  EXPECT_TRUE(presentation_time.is_null());

  // Composite and wait for the swap to complete successfully.
  Compositor().BeginFrame(delta.InSecondsF(), true);
  swap_run_loop.Run();

  // Make sure that the swap is completed successfully.
  EXPECT_FALSE(presentation_time.is_null());

  // Respond with a presentation feedback.
  viz::FrameTimingDetails frame_timing_details;
  frame_timing_details.presentation_feedback =
      gfx::PresentationFeedback(presentation_time, delta, 0);
  GetWebFrameWidget().LastCreatedFrameSink()->NotifyDidPresentCompositorFrame(
      1, frame_timing_details);

  // Wait for the presentation callback to be called.
  presentation_run_loop.Run();
}

// Tests that the value of VisualProperties::is_pinch_gesture_active is
// not propagated to the LayerTreeHost when properties are synced for main
// frame.
TEST_F(WebFrameWidgetSimTest, ActivePinchGestureUpdatesLayerTreeHost) {
  auto* layer_tree_host =
      WebView().MainFrameViewWidget()->LayerTreeHostForTesting();
  EXPECT_FALSE(layer_tree_host->is_external_pinch_gesture_active_for_testing());
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());

  // Sync visual properties on a mainframe RenderWidget.
  visual_properties.is_pinch_gesture_active = true;
  WebView().MainFrameViewWidget()->ApplyVisualProperties(visual_properties);
  // We do not expect the |is_pinch_gesture_active| value to propagate to the
  // LayerTreeHost for the main-frame. Since GesturePinch events are handled
  // directly by the layer tree for the main frame, it already knows whether or
  // not a pinch gesture is active, and so we shouldn't propagate this
  // information to the layer tree for a main-frame's widget.
  EXPECT_FALSE(layer_tree_host->is_external_pinch_gesture_active_for_testing());
}

class WebFrameWidgetInputEventsSimTest
    : public WebFrameWidgetSimTest,
      public testing::WithParamInterface<bool> {
 public:
  WebFrameWidgetInputEventsSimTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          features::kPausePagesPerBrowsingContextGroup);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kPausePagesPerBrowsingContextGroup);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebFrameWidgetInputEventsSimTest,
                         testing::Values(true, false));

// Tests that dispatch buffered touch events does not process events during
// drag and devtools handling.
TEST_P(WebFrameWidgetInputEventsSimTest, DispatchBufferedTouchEvents) {
  auto* widget = WebView().MainFrameViewWidget();

  auto* listener = MakeGarbageCollected<TouchMoveEventListener>();
  AddEventListenerOptionsResolved options;
  Window().addEventListener(event_type_names::kTouchmove, listener, options);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  // Send a start.
  SyntheticWebTouchEvent touch;
  touch.PressPoint(10, 10);
  touch.touch_start_or_first_touch_move = true;
  widget->ProcessInputEventSynchronouslyForTesting(
      WebCoalescedInputEvent(touch.Clone(), {}, {}, ui::LatencyInfo()),
      base::DoNothing());

  // Expect listener gets called.
  touch.MovePoint(0, 10, 10);
  widget->ProcessInputEventSynchronouslyForTesting(
      WebCoalescedInputEvent(touch.Clone(), {}, {}, ui::LatencyInfo()),
      base::DoNothing());
  EXPECT_TRUE(listener->GetInvokedStateAndReset());

  const base::UnguessableToken browsing_context_group_token =
      WebView().GetPage()->BrowsingContextGroupToken();

  // Expect listener does not get called, due to devtools flag.
  touch.MovePoint(0, 12, 12);
  WebFrameWidgetImpl::SetIgnoreInputEvents(browsing_context_group_token, true);
  widget->ProcessInputEventSynchronouslyForTesting(
      WebCoalescedInputEvent(touch.Clone(), {}, {}, ui::LatencyInfo()),
      base::DoNothing());
  EXPECT_TRUE(
      WebFrameWidgetImpl::IgnoreInputEvents(browsing_context_group_token));
  EXPECT_FALSE(listener->GetInvokedStateAndReset());
  WebFrameWidgetImpl::SetIgnoreInputEvents(browsing_context_group_token, false);

  // Expect listener does not get called, due to drag.
  touch.MovePoint(0, 14, 14);
  widget->StartDragging(MainFrame().GetFrame(), WebDragData(),
                        kDragOperationCopy, SkBitmap(), gfx::Vector2d(),
                        gfx::Rect());
  widget->ProcessInputEventSynchronouslyForTesting(
      WebCoalescedInputEvent(touch.Clone(), {}, {}, ui::LatencyInfo()),
      base::DoNothing());
  EXPECT_TRUE(widget->DoingDragAndDrop());
  EXPECT_FALSE(
      WebFrameWidgetImpl::IgnoreInputEvents(browsing_context_group_token));
  EXPECT_FALSE(listener->GetInvokedStateAndReset());
}

// Tests that page scale is propagated to all remote frames controlled
// by a widget.
TEST_F(WebFrameWidgetSimTest, PropagateScaleToRemoteFrames) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <iframe style='width: 200px; height: 100px;'
        srcdoc='<iframe srcdoc="plain text"></iframe>'>
        </iframe>

      )HTML");
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(WebView().MainFrame()->FirstChild());
  {
    WebFrame* grandchild = WebView().MainFrame()->FirstChild()->FirstChild();
    EXPECT_TRUE(grandchild);
    EXPECT_TRUE(grandchild->IsWebLocalFrame());
    frame_test_helpers::SwapRemoteFrame(grandchild,
                                        frame_test_helpers::CreateRemote());
  }
  auto* widget = WebView().MainFrameViewWidget();
  widget->SetPageScaleStateAndLimits(1.3f, true, 1.0f, 3.0f);
  EXPECT_EQ(
      To<WebRemoteFrameImpl>(WebView().MainFrame()->FirstChild()->FirstChild())
          ->GetFrame()
          ->GetPendingVisualPropertiesForTesting()
          .page_scale_factor,
      1.3f);
  WebView().MainFrame()->FirstChild()->FirstChild()->Detach();
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(WebFrameWidgetSimTest, TestCursorAnchorInfoIsEmptyBeforeFocus) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <input type='text' id='first' class='target' />
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  mojom::blink::InputCursorAnchorInfoPtr& actual =
      widget->GetLastCursorAnchorInfoForTesting();
  EXPECT_TRUE(actual.is_null());
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterFocusChange) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <input type='text' id='first' class='target' />
      <input type='text' id='second' class='target' />
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLInputElement* first =
      DynamicTo<HTMLInputElement>(GetElementById("first"));
  HTMLInputElement* second =
      DynamicTo<HTMLInputElement>(GetElementById("second"));
  // Focus the first element and check the line bounds.
  first->SetValue("ABCD");
  first->Focus();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  Vector<gfx::Rect> expected(Vector({gfx::Rect(0, 0, 40, 10)}));
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }

  // Focus the second element and check the line bounds have updated.
  second->SetValue("ABCD EFGH");
  second->Focus();
  gfx::Point origin =
      second->GetBoundingClientRect()->ToEnclosingRect().origin();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  expected = Vector({gfx::Rect(origin.x(), origin.y(), 90, 10)});
  actual = widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectForContenteditable) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <div contenteditable id='first' class='target'>ABCD</div>
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  Element* first = GetElementById("first");
  first->Focus();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  Vector<gfx::Rect> expected = {gfx::Rect(0, 0, 40, 10)};
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_THAT(expected, ContainerEq(actual));
}

TEST_F(WebFrameWidgetSimTest, DisplayStateMatchesWindowShowState) {
  base::test::ScopedFeatureList feature_list(
      ScopedDesktopPWAsAdditionalWindowingControlsForTest);

  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
        <!doctype html>
        <style>
        body {
          background-color: white;
        }
        @media (display-state: normal) {
          body {
            background-color: yellow;
          }
        }
        @media (display-state: minimized) {
          body {
            background-color: cyan;
          }
        }
        @media (display-state: maximized) {
          body {
            background-color: red;
          }
        }
        @media (display-state: fullscreen) {
          body {
            background-color: blue;
          }
        }
      </style>
      <body></body>
      )HTML");

  auto* widget = WebView().MainFrameViewWidget();
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());

  // display-state: normal
  // Default is set in /third_party/blink/renderer/core/frame/settings.json5.
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(Color::FromRGB(/*yellow*/ 255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));

  Vector<std::pair<ui::mojom::blink::WindowShowState, Color>> test_cases = {
      {ui::mojom::blink::WindowShowState::kMinimized,
       Color::FromRGB(/*cyan*/ 0, 255, 255)},
      {ui::mojom::blink::WindowShowState::kMaximized,
       Color::FromRGB(/*red*/ 255, 0, 0)},
      {ui::mojom::blink::WindowShowState::kFullscreen,
       Color::FromRGB(/*blue*/ 0, 0, 255)}};

  for (const auto& [show_state, color] : test_cases) {
    visual_properties.window_show_state = show_state;
    WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
    EXPECT_EQ(color,
              GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                  GetCSSPropertyBackgroundColor()));
  }
}

TEST_F(WebFrameWidgetSimTest, ResizableMatchesCanResize) {
  base::test::ScopedFeatureList feature_list(
      ScopedDesktopPWAsAdditionalWindowingControlsForTest);

  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
        <!doctype html>
        <style>
          body {
            /* This should never activate. */
            background-color: white;
          }
          @media (resizable: true) {
            body {
              background-color: yellow;
            }
          }
          @media (resizable: false) {
            body {
              background-color: cyan;
            }
          }
        </style>
        <body></body>
      )HTML");

  auto* widget = WebView().MainFrameViewWidget();
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());

  // resizable: true
  // Default is set in /third_party/blink/renderer/core/frame/settings.json5.
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(Color::FromRGB(/*yellow*/ 255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));

  // resizable: false
  visual_properties.resizable = false;
  WebView().MainFrameWidget()->ApplyVisualProperties(visual_properties);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(Color::FromRGB(/*cyan*/ 0, 255, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterLayoutChange) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <div id='d' style='height: 0;'></div>
      <input type='text' id='first' class='target' />
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLInputElement* first =
      DynamicTo<HTMLInputElement>(GetElementById("first"));
  // Focus the element and check the line bounds.
  first->Focus();
  first->SetValue("hello world");
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  Vector<gfx::Rect> expected =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  // Offset each line bound by 200 pixels downwards (for after layout shift).
  for (auto& i : expected) {
    i.Offset(0, 200);
  }

  GetElementById("d")->setAttribute(html_names::kStyleAttr,
                                    AtomicString("height: 200px"));
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterPageScroll) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
          height: 150vh;
          overflow: scrollY;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
          position: absolute;
          top: 100px;
        }
      </style>
      <textarea type='text' id='first' class='target' >
          The quick brown fox jumps over the lazy dog.
      </textarea>
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLTextAreaElement* first =
      DynamicTo<HTMLTextAreaElement>(GetElementById("first"));
  // Focus the element and check the line bounds.
  first->Focus();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  Vector<gfx::Rect> expected;
  for (auto& i :
       widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds) {
    gfx::Rect bound(i.origin(), i.size());
    bound.Offset(0, -50);
    expected.push_back(bound);
  }

  // Scroll by 50 pixels down.
  widget->FocusedLocalFrameInWidget()->View()->LayoutViewport()->ScrollBy(
      ScrollOffset(0, 50), mojom::blink::ScrollType::kUser);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  // As line bounds are calculated in document coordinates, a document scroll
  // should not have any effect. Assert that they are the same as before.
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i).ToString(), actual.at(i).ToString());
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterElementScroll) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
          height: 150vh;
          overflow: scrollY;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
          overflow-y: scroll;
          position: absolute;
          top: 150px;
        }
      </style>
      <textarea type='text' id='first' class='target' >
          The quick brown fox jumps over the lazy dog.
          The quick brown fox jumps over the lazy dog.
          The quick brown fox jumps over the lazy dog.
          The quick brown fox jumps over the lazy dog.
      </textarea>
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLTextAreaElement* first =
      DynamicTo<HTMLTextAreaElement>(GetElementById("first"));
  // Focus the element and check the line bounds.
  first->Focus();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  Vector<gfx::Rect> expected;

  // Offset each line bound by 50 pixels upwards (for after a scroll down).
  for (auto& i :
       widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds) {
    gfx::Rect bound(i.origin(), i.size());
    bound.Offset(0, -50);
    expected.push_back(bound);
  }

  // Scroll element by 50 pixels down.
  GetDocument().FocusedElement()->scrollByForTesting(0, 50);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterCommit) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
          height: 150vh;
          overflow: scrollY;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
          overflow-y: scroll;
        }
      </style>
      <textarea type='text' id='first' class='target' ></textarea>
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLTextAreaElement* first =
      DynamicTo<HTMLTextAreaElement>(GetElementById("first"));
  // Focus the element and check the line bounds.
  first->Focus();
  gfx::Point origin =
      first->GetBoundingClientRect()->ToEnclosingRect().origin();
  String text = "hello world";
  for (wtf_size_t i = 0; i < text.length(); ++i) {
    first->SetValue(first->Value() + text[i]);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
    EXPECT_EQ(1U, widget->GetLastCursorAnchorInfoForTesting()
                      ->visible_line_bounds.size());
    EXPECT_EQ(
        gfx::Rect(origin.x(), origin.y(), 10 * (i + 1), 10),
        widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.at(0));
  }
  first->SetValue(first->Value() + "\n");
  String new_text = "goodbye world";
  for (wtf_size_t i = 0; i < new_text.length(); ++i) {
    first->SetValue(first->Value() + new_text[i]);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
    EXPECT_EQ(2U, widget->GetLastCursorAnchorInfoForTesting()
                      ->visible_line_bounds.size());
    EXPECT_EQ(
        gfx::Rect(origin.x(), origin.y() + 10, 10 * (i + 1), 10),
        widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.at(1));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreCorrectAfterDelete) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  SimSubresourceRequest font_resource("https://example.com/Ahem.woff2",
                                      "font/woff2");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          border: 0;
          height: 150vh;
          overflow: scrollY;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
          overflow-y: scroll;
        }
      </style>
      <textarea type='text' id='first' class='target' ></textarea>
      )HTML");
  Compositor().BeginFrame();
  // Finish font loading, and trigger invalidations.
  font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();
  HTMLTextAreaElement* first =
      DynamicTo<HTMLTextAreaElement>(GetElementById("first"));

  first->Focus();
  first->SetValue("hello world\rgoodbye world");
  gfx::Point origin =
      first->GetBoundingClientRect()->ToEnclosingRect().origin();

  String last_line = "goodbye world";
  for (wtf_size_t i = last_line.length() - 1; i > 0; --i) {
    widget->FocusedWebLocalFrameInWidget()->DeleteSurroundingText(1, 0);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
    EXPECT_EQ(2U, widget->GetLastCursorAnchorInfoForTesting()
                      ->visible_line_bounds.size());
    EXPECT_EQ(
        gfx::Rect(origin.x(), origin.y() + 10, 10 * i, 10),
        widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.at(1));
  }

  // Remove the last character on the second line.
  // This is outside the for loop as after this happens, there should only be 1
  // line bound.
  widget->FocusedWebLocalFrameInWidget()->DeleteSurroundingText(1, 0);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(
      1U,
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.size());

  // Remove the new line character.
  widget->FocusedWebLocalFrameInWidget()->DeleteSurroundingText(1, 0);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(
      1U,
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.size());

  String first_line = "hello world";
  for (wtf_size_t i = first_line.length() - 1; i > 0; --i) {
    widget->FocusedWebLocalFrameInWidget()->DeleteSurroundingText(1, 0);
    widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
    EXPECT_EQ(1U, widget->GetLastCursorAnchorInfoForTesting()
                      ->visible_line_bounds.size());
    EXPECT_EQ(
        gfx::Rect(origin.x(), origin.y(), 10 * i, 10),
        widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.at(0));
  }

  // Remove last character
  widget->FocusedWebLocalFrameInWidget()->DeleteSurroundingText(1, 0);
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  EXPECT_EQ(
      0U,
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds.size());
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsInFrame) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest child_frame_resource("https://example.com/child_frame.html",
                                  "text/html");
  SimSubresourceRequest child_font_resource("https://example.com/Ahem.woff2",
                                            "font/woff2");

  LoadURL("https://example.com/test.html");
  main_resource.Complete(
      R"HTML(
        <!doctype html>
        <style>
          html, body, iframe {
            margin: 0;
            padding: 0;
            border: 0;
          }
        </style>
        <div style='height: 123px;'></div>
        <iframe src='https://example.com/child_frame.html'
                id='child_frame' width='300px' height='300px'></iframe>)HTML");
  Compositor().BeginFrame();

  child_frame_resource.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <div style='height: 42px;'></div>
      <input type='text' id='first' class='target' value='ABCD' />
      <script>
        first.focus();
      </script>
      )HTML");
  Compositor().BeginFrame();

  child_font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();

  Vector<gfx::Rect> expected(Vector({gfx::Rect(0, /* 123+42= */ 165, 40, 10)}));
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsWithDifferentZoom) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest child_frame_resource("https://example.com/child_frame.html",
                                  "text/html");
  SimSubresourceRequest child_font_resource("https://example.com/Ahem.woff2",
                                            "font/woff2");

  LoadURL("https://example.com/test.html");
  main_resource.Complete(
      R"HTML(
        <!doctype html>
        <style>
          html, body, iframe {
            margin: 0;
            padding: 0;
            border: 0;
          }
          html {
            zoom: 1.2;
          }
        </style>
        <div style='height: 70px;'></div>
        <iframe src='https://example.com/child_frame.html'
                id='child_frame' width='300px' height='300px'></iframe>)HTML");
  Compositor().BeginFrame();

  child_frame_resource.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        html {
          zoom: 1.5;
        }
        body {
          margin: 0;
          padding: 0;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <div style='height: 40px;'></div>
      <input type='text' id='first' class='target' value='ABCD' />
      <script>
        first.focus();
      </script>
      )HTML");
  Compositor().BeginFrame();

  child_font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();

  Vector<gfx::Rect> expected(
      Vector({gfx::Rect(0, /* 70*1.2+40*1.2*1.5= */ 156, /* 40*1.2*1.5= */ 72,
                        /* 10*1.2*1.5= */ 18)}));
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestLineBoundsAreClippedInSubframe) {
  WebView().ResizeVisualViewport(gfx::Size(200, 200));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest child_frame_resource("https://example.com/child_frame.html",
                                  "text/html");
  SimSubresourceRequest child_font_resource("https://example.com/Ahem.woff2",
                                            "font/woff2");

  LoadURL("https://example.com/test.html");
  main_resource.Complete(
      R"HTML(
        <!doctype html>
        <style>
          html, body, iframe {
            margin: 0;
            padding: 0;
            border: 0;
          }
        </style>
        <div style='height: 100px;'></div>
        <iframe src='https://example.com/child_frame.html'
                id='child_frame' width='200px' height='100px'></iframe>)HTML");
  Compositor().BeginFrame();

  child_frame_resource.Complete(
      R"HTML(
      <!doctype html>
      <style>
        @font-face {
          font-family: custom-font;
          src: url(https://example.com/Ahem.woff2) format("woff2");
        }
        body {
          margin: 0;
          padding: 0;
          zoom: 11;
        }
        .target {
          font: 10px/1 custom-font, monospace;
          margin: 0;
          padding: 0;
          border: none;
        }
      </style>
      <input type='text' id='first' class='target' value='ABCD' />
      <script>
        first.focus();
      </script>
      )HTML");
  Compositor().BeginFrame();

  child_font_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));
  Compositor().BeginFrame();

  // The expected top value is 100 because of the spacer div in the main frame.
  // The expected width is 40 * 11 = 440 but this should be clipped to the
  // screen width which is 200px.
  // The expected height is 10 * 11 = 110 but this should be clipped as to the
  // screen height of 200px - 100px for the top of the bound.
  Vector<gfx::Rect> expected(Vector({gfx::Rect(0, 100, 200, 100)}));
  Vector<gfx::Rect> actual =
      widget->GetLastCursorAnchorInfoForTesting()->visible_line_bounds;
  EXPECT_EQ(expected.size(), actual.size());
  for (wtf_size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected.at(i), actual.at(i));
  }
}

TEST_F(WebFrameWidgetSimTest, TestCursorAnchorInfoWithEditContext) {
  WebView().ResizeVisualViewport(gfx::Size(1000, 1000));
  auto* widget = WebView().MainFrameViewWidget();
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(
      R"HTML(
      <!doctype html>
      <div id="target" style='width:200px;height:200px'></div>
      <script>
        const editContext = new EditContext();
        const target = document.getElementById('target');
        target.editContext = editContext;
        target.focus();
        let controlBounds = new DOMRect(10, 20, 100, 50);
        editContext.updateControlBounds(controlBounds);
        let selectionBounds = new DOMRect(15, 25, 2, 10);
        editContext.updateSelectionBounds(selectionBounds);
      </script>
      )HTML");
  Compositor().BeginFrame();
  widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  // Directly verify CalculateCursorAnchorInfo using ForTesting helper
  mojom::blink::InputCursorAnchorInfoPtr info =
      widget->CalculateCursorAnchorInfoForTesting(/*update_requested=*/true);
  ASSERT_TRUE(info);
  EXPECT_EQ(gfx::RectF(10, 20, 100, 50),
            info->editor_bounds_info->editor_bounds);
  EXPECT_TRUE(info->insertion_marker.has_value());
  EXPECT_EQ(gfx::Rect(15, 25, 2, 10), info->insertion_marker.value());

  // Also verify UpdateCursorAnchorInfo properly populates
  // last_cursor_anchor_info_
  widget->UpdateCursorAnchorInfo(/*update_requested=*/true);
  mojom::blink::InputCursorAnchorInfoPtr& actual =
      widget->GetLastCursorAnchorInfoForTesting();
  ASSERT_TRUE(actual);
  EXPECT_EQ(gfx::RectF(10, 20, 100, 50),
            actual->editor_bounds_info->editor_bounds);
  EXPECT_TRUE(actual->insertion_marker.has_value());
  EXPECT_EQ(gfx::Rect(15, 25, 2, 10), actual->insertion_marker.value());
}
#endif  // BUILDFLAG(IS_ANDROID)

class WebFrameWidgetEditContextBoundsSimTest : public WebFrameWidgetSimTest {
 protected:
  // Loads a page with a focused element whose EditContext is active, and
  // flushes the initial frame and TextInputStateChanged IPCs.
  void LoadPageWithActiveEditContext() {
    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete(R"HTML(
        <!doctype html>
        <div id="target" style="width:200px;height:200px"></div>
        <script>
          target.editContext = new EditContext();
          target.focus();
        </script>
        )HTML");
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  // Runs JS outside of any frame, like a setTimeout/debounce callback would.
  void RunScript(const char* script) {
    MainFrame().ExecuteScript(WebScriptSource(WebString::FromUtf8(script)));
  }

  void BeginFrameAndFlushIpcs() {
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }

  frame_test_helpers::TestWebFrameWidgetHost& Host() {
    return GetWebFrameWidget().WidgetHost();
  }
};

// Regression test: EditContext.updateSelectionBounds() and
// updateControlBounds() called from an async task (which neither mutates the
// DOM nor dirties layout) must schedule a frame so that the new bounds are sent
// to the browser via TextInputStateChanged.
TEST_F(WebFrameWidgetEditContextBoundsSimTest,
       BoundsUpdateSchedulesFrameAndSendsTextInputState) {
  LoadPageWithActiveEditContext();
  ASSERT_FALSE(Compositor().NeedsBeginFrame());

  // Simulate a debounced caret update, as done by e.g. Google Docs.
  RunScript(
      "target.editContext.updateSelectionBounds(new DOMRect(15, 25, 2, 10));");
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  BeginFrameAndFlushIpcs();
  ASSERT_TRUE(Host().LastTextInputState());
  EXPECT_EQ(gfx::Rect(15, 25, 2, 10),
            Host().LastTextInputState()->edit_context_selection_bounds);

  // Setting identical bounds is a no-op and should not request a frame.
  RunScript(
      "target.editContext.updateSelectionBounds(new DOMRect(15, 25, 2, 10));");
  EXPECT_FALSE(Compositor().NeedsBeginFrame());

  // Control bounds changes are also propagated.
  RunScript(
      "target.editContext.updateControlBounds(new DOMRect(10, 20, 100, 50));");
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  BeginFrameAndFlushIpcs();
  ASSERT_TRUE(Host().LastTextInputState());
  EXPECT_EQ(gfx::Rect(10, 20, 100, 50),
            Host().LastTextInputState()->edit_context_control_bounds);
  EXPECT_EQ(gfx::Rect(15, 25, 2, 10),
            Host().LastTextInputState()->edit_context_selection_bounds);

  // Multiple updates before the next frame are coalesced into a single IPC
  // carrying the latest bounds.
  const size_t count_before = Host().TextInputStateChangedCount();
  RunScript(R"JS(
      target.editContext.updateSelectionBounds(new DOMRect(30, 40, 2, 10));
      target.editContext.updateSelectionBounds(new DOMRect(50, 60, 2, 10));
  )JS");
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  BeginFrameAndFlushIpcs();
  EXPECT_EQ(count_before + 1, Host().TextInputStateChangedCount());
  EXPECT_EQ(gfx::Rect(50, 60, 2, 10),
            Host().LastTextInputState()->edit_context_selection_bounds);
}

// Bounds updates on an EditContext that is not the active one should not
// request frames.
TEST_F(WebFrameWidgetEditContextBoundsSimTest,
       InactiveEditContextDoesNotScheduleFrame) {
  LoadPageWithActiveEditContext();
  ASSERT_FALSE(Compositor().NeedsBeginFrame());

  RunScript(R"JS(
      const inactive = new EditContext();
      inactive.updateSelectionBounds(new DOMRect(1, 2, 3, 4));
      inactive.updateControlBounds(new DOMRect(5, 6, 7, 8));
  )JS");
  EXPECT_FALSE(Compositor().NeedsBeginFrame());
}

// With the fix disabled, an async bounds update leaves the browser with stale
// bounds until some unrelated frame occurs. This documents the original bug.
TEST_F(WebFrameWidgetEditContextBoundsSimTest, KillSwitchRestoresOldBehavior) {
  ScopedEditContextBoundsUpdateSchedulesFrameForTest disable_fix(false);
  LoadPageWithActiveEditContext();
  ASSERT_FALSE(Compositor().NeedsBeginFrame());
  const size_t count_before = Host().TextInputStateChangedCount();

  RunScript(
      "target.editContext.updateSelectionBounds(new DOMRect(15, 25, 2, 10));");
  EXPECT_FALSE(Compositor().NeedsBeginFrame());
  test::RunPendingTasks();
  EXPECT_EQ(count_before, Host().TextInputStateChangedCount());
}

class EventHandlingWebFrameWidgetSimTest : public SimTest {
 public:
  void SetUp() override {
    SimTest::SetUp();

    WebView().StopDeferringMainFrameUpdate();
    GetWebFrameWidget().UpdateCompositorViewportRect(gfx::Rect(200, 100));
    Compositor().BeginFrame();
  }

  frame_test_helpers::TestWebFrameWidget* CreateWebFrameWidget(
      base::PassKey<WebLocalFrame> pass_key,
      CrossVariantMojoAssociatedRemote<
          mojom::blink::FrameWidgetHostInterfaceBase> frame_widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::FrameWidgetInterfaceBase>
          frame_widget,
      CrossVariantMojoAssociatedRemote<mojom::blink::WidgetHostInterfaceBase>
          widget_host,
      CrossVariantMojoAssociatedReceiver<mojom::blink::WidgetInterfaceBase>
          widget,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const viz::FrameSinkId& frame_sink_id,
      bool hidden,
      bool never_composited,
      bool is_for_child_local_root,
      bool is_for_nested_main_frame,
      bool is_for_scalable_page) override {
    return MakeGarbageCollected<TestWebFrameWidget>(
        pass_key, std::move(frame_widget_host), std::move(frame_widget),
        std::move(widget_host), std::move(widget), std::move(task_runner),
        frame_sink_id, hidden, never_composited, is_for_child_local_root,
        is_for_nested_main_frame, is_for_scalable_page);
  }

 protected:
  // A test `cc::SwapPromise` implementation that can be used to track the state
  // of the swap promise.
  class TestSwapPromise : public cc::SwapPromise {
   public:
    enum class State {
      kPending,
      kResolved,
      kBroken,
      kMaxValue = kBroken,
    };

    explicit TestSwapPromise(State* state) : state_(state) {
      DCHECK(state_);
      *state_ = State::kPending;
    }

    void DidActivate() override {}

    void WillSwap(viz::CompositorFrameMetadata* metadata) override {}

    void DidSwap() override {
      DCHECK_EQ(State::kPending, *state_);
      *state_ = State::kResolved;
    }

    DidNotSwapAction DidNotSwap(DidNotSwapReason reason,
                                base::TimeTicks) override {
      DCHECK_EQ(State::kPending, *state_);
      *state_ = State::kBroken;
      return DidNotSwapAction::BREAK_PROMISE;
    }

    int64_t GetTraceId() const override { return 0; }

   private:
    const raw_ptr<State, DanglingUntriaged> state_;
  };

  // A test `WebFrameWidget` implementation that fakes handling of an event.
  class TestWebFrameWidget : public frame_test_helpers::TestWebFrameWidget {
   public:
    using frame_test_helpers::TestWebFrameWidget::TestWebFrameWidget;

    WebInputEventResult HandleInputEvent(
        const WebCoalescedInputEvent& coalesced_event) override {
      if (event_causes_update_) {
        RequestUpdateIfNecessary();
      }
      return WebInputEventResult::kHandledApplication;
    }

    void set_event_causes_update(bool event_causes_update) {
      event_causes_update_ = event_causes_update;
    }

    void RequestUpdateIfNecessary() {
      if (update_requested_) {
        return;
      }

      LayerTreeHost()->SetNeedsCommit();
      update_requested_ = true;
    }

    void QueueSwapPromise(TestSwapPromise::State* state) {
      LayerTreeHost()->GetSwapPromiseManager()->QueueSwapPromise(
          std::make_unique<TestSwapPromise>(state));
    }

    void SendInputEventAndWaitForDispatch(
        std::unique_ptr<WebInputEvent> event) {
      MainThreadEventQueue* input_event_queue =
          GetWidgetInputHandlerManager()->input_event_queue();
      input_event_queue->HandleEvent(
          std::make_unique<WebCoalescedInputEvent>(std::move(event),
                                                   ui::LatencyInfo()),
          MainThreadEventQueue::DispatchType::kNonBlocking,
          mojom::blink::InputEventResultState::kSetNonBlocking,
          WebInputEventAttribution(), nullptr, base::DoNothing());
      FlushInputHandlerTasks();
    }

    void CompositeAndWaitForPresentation(SimCompositor& compositor) {
      base::RunLoop swap_run_loop;
      base::RunLoop presentation_run_loop;

      // Register callbacks for swap and presentation times.
      base::TimeTicks swap_time;
      NotifySwapAndPresentationTimeForTesting(
          {blink::BindOnce(
               [](base::OnceClosure swap_quit_closure,
                  base::TimeTicks* swap_time, base::TimeTicks timestamp) {
                 DCHECK(!timestamp.is_null());
                 *swap_time = timestamp;
                 std::move(swap_quit_closure).Run();
               },
               swap_run_loop.QuitClosure(), blink::Unretained(&swap_time)),
           blink::BindOnce(
               [](base::OnceClosure presentation_quit_closure,
                  const viz::FrameTimingDetails& presentation_details) {
                 base::TimeTicks timestamp =
                     presentation_details.presentation_feedback.timestamp;
                 CHECK(!timestamp.is_null());
                 std::move(presentation_quit_closure).Run();
               },
               presentation_run_loop.QuitClosure())});

      // Composite and wait for the swap to complete.
      compositor.BeginFrame(/*time_delta_in_seconds=*/0.016, /*raster=*/true);
      swap_run_loop.Run();

      // Present and wait for it to complete.
      viz::FrameTimingDetails timing_details;
      timing_details.presentation_feedback = gfx::PresentationFeedback(
          swap_time + base::Milliseconds(2), base::Milliseconds(16), 0);
      LastCreatedFrameSink()->NotifyDidPresentCompositorFrame(1,
                                                              timing_details);
      presentation_run_loop.Run();
    }

   private:
    // Whether an update is already requested. Used to avoid calling
    // `LayerTreeHost::SetNeedsCommit()` multiple times.
    bool update_requested_ = false;

    // Whether handling of the event should end up in an update or not.
    bool event_causes_update_ = false;
  };

  TestWebFrameWidget& GetTestWebFrameWidget() {
    return static_cast<TestWebFrameWidget&>(GetWebFrameWidget());
  }
};

// Verifies that when a non-rAF-aligned event is handled without causing an
// update, swap promises will be broken.
TEST_F(EventHandlingWebFrameWidgetSimTest, NonRafAlignedEventWithoutUpdate) {
  TestSwapPromise::State swap_promise_state;
  GetTestWebFrameWidget().QueueSwapPromise(&swap_promise_state);
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().set_event_causes_update(false);

  GetTestWebFrameWidget().SendInputEventAndWaitForDispatch(
      std::make_unique<WebKeyboardEvent>(
          WebInputEvent::Type::kRawKeyDown, WebInputEvent::kNoModifiers,
          WebInputEvent::GetStaticTimeStampForTests()));
  EXPECT_EQ(TestSwapPromise::State::kBroken, swap_promise_state);
}

// Verifies that when a non-rAF-aligned event is handled without causing an
// update while an update is already requested, swap promises won't be broken.
TEST_F(EventHandlingWebFrameWidgetSimTest,
       NonRafAlignedEventWithoutUpdateAfterUpdate) {
  GetTestWebFrameWidget().RequestUpdateIfNecessary();

  TestSwapPromise::State swap_promise_state;
  GetTestWebFrameWidget().QueueSwapPromise(&swap_promise_state);
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().set_event_causes_update(false);

  GetTestWebFrameWidget().SendInputEventAndWaitForDispatch(
      std::make_unique<WebKeyboardEvent>(
          WebInputEvent::Type::kRawKeyDown, WebInputEvent::kNoModifiers,
          WebInputEvent::GetStaticTimeStampForTests()));
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().CompositeAndWaitForPresentation(Compositor());
  EXPECT_EQ(TestSwapPromise::State::kResolved, swap_promise_state);
}

// Verifies that when a non-rAF-aligned event is handled and causes an update,
// swap promises won't be broken.
TEST_F(EventHandlingWebFrameWidgetSimTest, NonRafAlignedEventWithUpdate) {
  TestSwapPromise::State swap_promise_state;
  GetTestWebFrameWidget().QueueSwapPromise(&swap_promise_state);
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().set_event_causes_update(true);

  GetTestWebFrameWidget().SendInputEventAndWaitForDispatch(
      std::make_unique<WebKeyboardEvent>(
          WebInputEvent::Type::kRawKeyDown, WebInputEvent::kNoModifiers,
          WebInputEvent::GetStaticTimeStampForTests()));
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().CompositeAndWaitForPresentation(Compositor());
  EXPECT_EQ(TestSwapPromise::State::kResolved, swap_promise_state);
}

// Verifies that when a rAF-aligned event is handled without causing an update,
// swap promises won't be broken.
TEST_F(EventHandlingWebFrameWidgetSimTest, RafAlignedEventWithoutUpdate) {
  TestSwapPromise::State swap_promise_state;
  GetTestWebFrameWidget().QueueSwapPromise(&swap_promise_state);
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().set_event_causes_update(false);

  GetTestWebFrameWidget().SendInputEventAndWaitForDispatch(
      std::make_unique<WebMouseEvent>(WebInputEvent::Type::kMouseMove, 0,
                                      base::TimeTicks::Now()));
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().CompositeAndWaitForPresentation(Compositor());
  EXPECT_EQ(TestSwapPromise::State::kResolved, swap_promise_state);
}

// Verifies that when a rAF-aligned event is handled and causes an update, swap
// promises won't be broken.
TEST_F(EventHandlingWebFrameWidgetSimTest, RafAlignedEventWithUpdate) {
  TestSwapPromise::State swap_promise_state;
  GetTestWebFrameWidget().QueueSwapPromise(&swap_promise_state);
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().set_event_causes_update(true);

  GetTestWebFrameWidget().SendInputEventAndWaitForDispatch(
      std::make_unique<WebMouseEvent>(WebInputEvent::Type::kMouseMove, 0,
                                      base::TimeTicks::Now()));
  EXPECT_EQ(TestSwapPromise::State::kPending, swap_promise_state);

  GetTestWebFrameWidget().CompositeAndWaitForPresentation(Compositor());
  EXPECT_EQ(TestSwapPromise::State::kResolved, swap_promise_state);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

class WebFrameWidgetAdditionalWindowingControlsTest : public SimTest {
 public:
  WebFrameWidgetAdditionalWindowingControlsTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  void SetUp() override {
    feature_list_.InitAndEnableFeature(
        features::kDesktopPWAsAdditionalWindowingControls);
    SimTest::SetUp();
  }
  void FastForwardBy(base::TimeDelta delta) {
    task_environment().FastForwardBy(delta);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest, MaximizeCallbackCalled) {
  using ui::mojom::blink::WindowShowState;

  const std::vector<WindowShowState> start_states = {
      WindowShowState::kDefault, WindowShowState::kNormal,
      WindowShowState::kMinimized, WindowShowState::kFullscreen};

  for (const WindowShowState start_state : start_states) {
    SCOPED_TRACE(testing::Message() << "Testing transition from " << start_state
                                    << " to " << WindowShowState::kMaximized);
    base::MockOnceCallback<void(bool)> maximize_callback;
    EXPECT_CALL(maximize_callback, Run(true));

    WebView().MainFrameViewWidget()->MaximizeRequested(maximize_callback.Get());
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/start_state,
        /*new_state=*/WindowShowState::kMaximized);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest, MinimizeCallbackCalled) {
  using ui::mojom::blink::WindowShowState;

  const std::vector<WindowShowState> start_states = {
      WindowShowState::kDefault, WindowShowState::kNormal,
      WindowShowState::kMaximized, WindowShowState::kFullscreen};

  for (const WindowShowState start_state : start_states) {
    SCOPED_TRACE(testing::Message() << "Testing transition from " << start_state
                                    << " to " << WindowShowState::kMinimized);
    base::MockOnceCallback<void(bool)> minimize_callback;
    EXPECT_CALL(minimize_callback, Run(true));

    WebView().MainFrameViewWidget()->MinimizeRequested(minimize_callback.Get());
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/start_state,
        /*new_state=*/WindowShowState::kMinimized);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest,
       RestoreToNormalCallbackCalled) {
  using ui::mojom::blink::WindowShowState;

  const std::vector<WindowShowState> start_states = {
      WindowShowState::kMinimized, WindowShowState::kMaximized,
      WindowShowState::kFullscreen};

  for (const WindowShowState start_state : start_states) {
    SCOPED_TRACE(testing::Message() << "Testing transition from " << start_state
                                    << " to " << WindowShowState::kNormal);
    base::MockOnceCallback<void(bool)> restore_callback;
    EXPECT_CALL(restore_callback, Run(true));

    WebView().MainFrameViewWidget()->RestoreRequested(restore_callback.Get());
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/start_state,
        /*new_state=*/WindowShowState::kNormal);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest,
       RestoreToMaximizedCallbackCalled) {
  using ui::mojom::blink::WindowShowState;

  const std::vector<WindowShowState> start_states = {
      WindowShowState::kMinimized, WindowShowState::kFullscreen};

  for (const WindowShowState start_state : start_states) {
    SCOPED_TRACE(testing::Message() << "Testing transition from " << start_state
                                    << " to " << WindowShowState::kMaximized);
    base::MockOnceCallback<void(bool)> restore_callback;
    EXPECT_CALL(restore_callback, Run(true));

    WebView().MainFrameViewWidget()->RestoreRequested(restore_callback.Get());
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/start_state,
        /*new_state=*/WindowShowState::kMaximized);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest,
       SetResizableCallbackCalled) {
  const std::vector<bool> values_to_test = {true, false};
  for (const bool value_to_test : values_to_test) {
    base::MockOnceCallback<void(bool)> set_resizable_callback;
    EXPECT_CALL(set_resizable_callback, Run(true));

    WebView().MainFrameViewWidget()->SetResizableRequested(
        value_to_test, set_resizable_callback.Get());
    WebView().MainFrameViewWidget()->OnResizableChanged(
        /*new_resizable=*/value_to_test);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest,
       WindowShowStateChangeTimeout) {
  using ui::mojom::blink::WindowShowState;
  static constexpr base::TimeDelta kWindowShowStateChangeTimeout =
      base::Seconds(5);

  {
    base::MockOnceCallback<void(bool)> maximize_callback;
    EXPECT_CALL(maximize_callback, Run(false));
    WebView().MainFrameViewWidget()->MaximizeRequested(maximize_callback.Get());
    FastForwardBy(kWindowShowStateChangeTimeout + base::Seconds(1));
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/WindowShowState::kNormal,
        /*new_state=*/WindowShowState::kMaximized);
  }
  {
    base::MockOnceCallback<void(bool)> minimize_callback;
    EXPECT_CALL(minimize_callback, Run(false));
    WebView().MainFrameViewWidget()->MinimizeRequested(minimize_callback.Get());
    FastForwardBy(kWindowShowStateChangeTimeout + base::Seconds(1));
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/WindowShowState::kMaximized,
        /*new_state=*/WindowShowState::kMinimized);
  }
  {
    base::MockOnceCallback<void(bool)> restore_callback;
    EXPECT_CALL(restore_callback, Run(false));
    WebView().MainFrameViewWidget()->RestoreRequested(restore_callback.Get());
    FastForwardBy(kWindowShowStateChangeTimeout + base::Seconds(1));
    WebView().MainFrameViewWidget()->OnWindowShowStateChanged(
        /*old_state=*/WindowShowState::kMinimized,
        /*new_state=*/WindowShowState::kMaximized);
  }
}

TEST_F(WebFrameWidgetAdditionalWindowingControlsTest, SetResizableTimeout) {
  static constexpr base::TimeDelta kWindowShowStateChangeTimeout =
      base::Seconds(5);
  WebView().MainFrameViewWidget()->SetResizableRequested(/*resizable=*/false,
                                                         base::DoNothing());
  WebView().MainFrameViewWidget()->SetResizable(/*resizable=*/false);

  base::MockOnceCallback<void(bool)> set_resizable_callback;
  EXPECT_CALL(set_resizable_callback, Run(false));
  WebView().MainFrameViewWidget()->SetResizableRequested(
      /*resizable=*/true, set_resizable_callback.Get());
  FastForwardBy(kWindowShowStateChangeTimeout + base::Seconds(1));
  WebView().MainFrameViewWidget()->SetResizable(/*resizable=*/true);
}

class WebFrameWidgetUnboundedSimTest : public SimTest {
 public:
  void SetUp() override {
    SimTest::SetUp();
    ASSERT_TRUE(
        Compositor().LayerTreeHost()->GetSettings().enable_unbounded_element);
  }

 protected:
  // Enables unbounded elements with `privilege`, sets up a 400x300 viewport on
  // a 1000x800 screen, shows the element with id `id` (with a user activation
  // unless privileged) and runs a frame. Returns the element, or null.
  HTMLElement* ShowUnboundedElementWithId(
      const char* id,
      WebV8Features::UnboundedElementPrivilege privilege) {
    ContextFeatureSettings::From(
        MainFrame().GetFrame()->DomWindow(),
        ContextFeatureSettings::CreationMode::kCreateIfNotExists)
        ->EnableUnboundedElement(privilege);

    VisualProperties visual_properties;
    visual_properties.screen_infos =
        display::ScreenInfos(display::ScreenInfo());
    visual_properties.screen_infos.mutable_current().rect =
        gfx::Rect(0, 0, 1000, 800);
    visual_properties.screen_infos.mutable_current().available_rect =
        gfx::Rect(0, 0, 1000, 800);
    visual_properties.new_size_device_px = gfx::Size(400, 300);
    visual_properties.compositor_viewport_pixel_rect = gfx::Rect(400, 300);
    GetWebFrameWidget().ApplyVisualProperties(visual_properties);
    GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
        gfx::Rect(0, 0, 400, 300), gfx::Rect(0, 0, 400, 300),
        base::DoNothing());
    Compositor().BeginFrame();

    auto* element =
        To<HTMLElement>(GetDocument().getElementById(AtomicString(id)));
    if (!element) {
      return nullptr;
    }
    if (privilege != WebV8Features::UnboundedElementPrivilege::kPrivileged) {
      LocalFrame::NotifyUserActivation(
          MainFrame().GetFrame(),
          mojom::blink::UserActivationNotificationType::kTest);
    }
    ScriptState* script_state =
        ToScriptStateForMainWorld(MainFrame().GetFrame());
    ScriptState::Scope scope(script_state);
    element->showUnboundedElement(script_state,
                                  ShowUnboundedElementOptions::Create());
    // Sends the ink overflow insets.
    Compositor().BeginFrame();
    return element;
  }

  // Returns the last sent bounds of `element` inset by the last sent ink
  // overflow insets.
  gfx::Rect LastSentBoundsWithoutInkOverflow(const HTMLElement& element) {
    gfx::Rect bounds = element.LastSentUnboundedBounds();
    bounds.Inset(
        GetWebFrameWidget().LastSentUnboundedInkOverflowInsetsForTesting());
    return bounds;
  }

 private:
  ScopedUnboundedElementForTest scoped_unbounded_{true};
};

TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedAnchorPositioningUsesScreenBoundsAndSourceOption) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #anchor {
        position: fixed;
        left: 350px;
        top: 50px;
        width: 40px;
        height: 20px;
      }
      #menu {
        position: fixed;
        position-anchor: auto;
        left: anchor(left);
        top: anchor(bottom);
        width: 200px;
        height: 100px;
        position-try-fallbacks: flip-inline, flip-block, flip-inline flip-block;
      }
    </style>
    <button id="anchor"></button>
    <div id="menu" unbounded></div>
  )HTML");

  ContextFeatureSettings::From(
      GetDocument().GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.screen_infos.mutable_current().rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.new_size_device_px = gfx::Size(400, 300);
  visual_properties.compositor_viewport_pixel_rect = gfx::Rect(400, 300);
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
      gfx::Rect(100, 100, 400, 300), gfx::Rect(100, 100, 400, 300),
      base::DoNothing());
  Compositor().BeginFrame();

  auto* anchor =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("anchor")));
  auto* menu =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("menu")));
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(menu);

  auto* options = ShowUnboundedElementOptions::Create();
  options->setSource(anchor);
  ScriptState* script_state = ToScriptStateForMainWorld(MainFrame().GetFrame());
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state, options);

  EXPECT_TRUE(menu->IsUnboundedElementActive());
  EXPECT_EQ(menu->implicitAnchor(), anchor);
  // Although 350 + 200 = 550 overflows the 400px widget viewport, on screen
  // 100 + 350 + 200 = 650 <= 1000, so the menu must NOT flip inline.
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(350, 70, 200, 100));

  // Move the widget near the bottom-right corner of the monitor so that both
  // inline (550 + 350 + 200 = 1100 > 1000) and block (680 + 70 + 100 = 850 >
  // 800) overflow the screen work area.
  GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
      gfx::Rect(550, 680, 400, 300), gfx::Rect(550, 680, 400, 300),
      base::DoNothing());
  Compositor().BeginFrame();

  // Flipped inline (`right: anchor(right)` -> x = 350 + 40 - 200 = 190) and
  // block (`bottom: anchor(top)` -> y = 50 - 100 = -50).
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(190, -50, 200, 100));

  menu->hideUnboundedElement(script_state);
  EXPECT_FALSE(menu->IsUnboundedElementActive());
  EXPECT_EQ(menu->implicitAnchor(), nullptr);

  // Non-anchored `position: fixed` unbounded elements resolve viewport-relative
  // insets against the local viewport (`(0, 0, 400, 300)`), including with
  // `position-try-fallbacks`, `align-self/justify-self: anchor-center` alone,
  // `source` with default `position-anchor: normal`, or `anchor(..., fallback)`
  // when no default anchor resolves.
  menu->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position: fixed; left: 0px; top: 0px; width: 200px; "
                   "height: 100px; position-anchor: none; "
                   "position-try-fallbacks: flip-block;"));
  menu->showUnboundedElement(script_state,
                             ShowUnboundedElementOptions::Create());
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(0, 0, 200, 100));
  menu->hideUnboundedElement(script_state);

  menu->setAttribute(
      html_names::kStyleAttr,
      AtomicString(
          "position: fixed; inset: 0px; width: 200px; height: 100px; "
          "position-anchor: normal; align-self: anchor-center; "
          "justify-self: anchor-center; position-try-fallbacks: none;"));
  menu->showUnboundedElement(script_state,
                             ShowUnboundedElementOptions::Create());
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(100, 100, 200, 100));
  menu->hideUnboundedElement(script_state);

  menu->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position: fixed; left: 10px; top: 20px; width: 200px; "
                   "height: 100px; position-anchor: normal; "
                   "position-try-fallbacks: none;"));
  menu->showUnboundedElement(script_state, options);
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(10, 20, 200, 100));
  menu->hideUnboundedElement(script_state);

  menu->setAttribute(
      html_names::kStyleAttr,
      AtomicString("position: fixed; position-anchor: auto; "
                   "left: anchor(left, 15px); top: anchor(bottom, 25px); "
                   "width: 200px; height: 100px; "
                   "position-try-fallbacks: none;"));
  menu->showUnboundedElement(script_state,
                             ShowUnboundedElementOptions::Create());
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(15, 25, 200, 100));
  menu->hideUnboundedElement(script_state);
}

TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedAnchorPositioningWithBrowserZoomAndDSF) {
  SimRequest request("https://example.com/zoom.html", "text/html");
  LoadURL("https://example.com/zoom.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #anchor {
        position: fixed;
        left: 220px;
        top: 40px;
        width: 40px;
        height: 20px;
      }
      #menu {
        position: fixed;
        position-anchor: auto;
        left: anchor(left);
        top: anchor(bottom);
        width: 200px;
        height: 100px;
        position-try-fallbacks: flip-inline;
      }
    </style>
    <button id="anchor"></button>
    <div id="menu" unbounded></div>
  )HTML");

  ContextFeatureSettings::From(
      GetDocument().GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  // DSF = 2.0, browser zoom = 1.5 (LayoutZoomFactor = 3.0).
  // CSS anchor rect (220, 40, 40, 20) -> (330, 60, 60, 30) DIPs.
  // CSS menu size (200, 100) -> (300, 150) DIPs.
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.screen_infos.mutable_current().device_scale_factor = 2.0f;
  visual_properties.screen_infos.mutable_current().rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.css_zoom_factor = 1.5f;
  visual_properties.new_size_device_px = gfx::Size(800, 600);
  visual_properties.compositor_viewport_pixel_rect = gfx::Rect(800, 600);
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
      gfx::Rect(200, 100, 400, 300), gfx::Rect(200, 100, 400, 300),
      base::DoNothing());
  Compositor().BeginFrame();

  auto* anchor =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("anchor")));
  auto* menu =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("menu")));
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(menu);

  auto* options = ShowUnboundedElementOptions::Create();
  options->setSource(anchor);
  ScriptState* script_state = ToScriptStateForMainWorld(MainFrame().GetFrame());
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state, options);

  // Screen X right edge = 200 + 330 + 300 = 830 <= 1000 DIPs: no flip.
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(330, 90, 300, 150));

  // Shrink display available width to 800 DIPs so 830 > 800 triggers flip.
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 800, 800);
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  Compositor().BeginFrame();

  // Flipped inline in DIPs: 330 + 60 - 300 = 90.
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(90, 90, 300, 150));
}

TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedAnchorPositioningUpdatesOnSameFrameScroll) {
  SimRequest request("https://example.com/scroll.html", "text/html");
  LoadURL("https://example.com/scroll.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; height: 2000px; }
      #anchor {
        position: absolute;
        left: 20px;
        top: 600px;
        width: 30px;
        height: 20px;
      }
      #menu {
        position: fixed;
        position-anchor: auto;
        left: anchor(left);
        top: anchor(bottom);
        width: 80px;
        height: 120px;
        position-try-fallbacks: flip-block;
      }
    </style>
    <button id="anchor"></button>
    <div id="menu" unbounded></div>
  )HTML");

  ContextFeatureSettings::From(
      GetDocument().GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  // Screen work area is 1000x800; widget sits at (0, 100) with size 400x500.
  // Scroll to y = 250 first so #anchor is at y = 350 in the widget (450 on
  // screen): below #anchor is 470..590 <= 800 on screen, so no flip yet
  // (even though 370 + 120 = 490 <= 500 also fits, scrolling up to y = 50 will
  // move #anchor to y = 550 in the widget -> 650 on screen, where 670 + 120 =
  // 790 <= 800 still fits, and scrolling to y = 0 moves #anchor to 700 on
  // screen where 720 + 120 = 840 > 800 flips above #anchor!).
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.screen_infos.mutable_current().rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.new_size_device_px = gfx::Size(400, 500);
  visual_properties.compositor_viewport_pixel_rect = gfx::Rect(400, 500);
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
      gfx::Rect(0, 100, 400, 500), gfx::Rect(0, 100, 400, 500),
      base::DoNothing());
  Compositor().BeginFrame();

  GetDocument().domWindow()->scrollToForTesting(0, 250);
  Compositor().BeginFrame();

  auto* anchor =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("anchor")));
  auto* menu =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("menu")));
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(menu);

  auto* options = ShowUnboundedElementOptions::Create();
  options->setSource(anchor);
  ScriptState* script_state = ToScriptStateForMainWorld(MainFrame().GetFrame());
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state, options);

  // At scrollY = 250: #anchor is at y = 350 in widget; menu opens below at 370.
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(20, 370, 80, 120));

  // Scroll to y = 50: #anchor moves to y = 550 in widget (outside the 500px
  // widget viewport, at 650 on screen), and below #anchor is 670..790 <= 800 on
  // screen so it stays unflipped outside the widget!
  GetDocument().domWindow()->scrollToForTesting(0, 50);
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(20, 570, 80, 120));

  // Scroll to y = 0: #anchor moves to y = 600 in widget (700 on screen), so
  // below #anchor would be 720..840 > 800 on screen;
  // `NonOverflowingScrollRange` flips #menu above #anchor (y = 600 - 120 = 480
  // in widget).
  GetDocument().domWindow()->scrollToForTesting(0, 0);
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(20, 480, 80, 120));
}

TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedAnchorPositioningUpdatesOnParentFrameScroll) {
  SimRequest main_request("https://example.com/main.html", "text/html");
  SimRequest child_request("https://example.com/child.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; height: 2000px; }
      #child {
        position: absolute;
        left: 20px;
        top: 800px;
        width: 100px;
        height: 100px;
        border: 0;
      }
    </style>
    <iframe id="child" allow="unbounded-element"
            src="https://example.com/child.html"></iframe>
  )HTML");
  child_request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #anchor {
        position: fixed;
        left: 10px;
        top: 40px;
        width: 30px;
        height: 20px;
      }
      #menu {
        position: fixed;
        position-anchor: auto;
        left: anchor(left);
        top: anchor(bottom);
        width: 80px;
        height: 120px;
        position-try-fallbacks: flip-block;
      }
    </style>
    <button id="anchor"></button>
    <div id="menu" unbounded></div>
  )HTML");

  auto* child_frame =
      To<LocalFrame>(MainFrame().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  ContextFeatureSettings::From(
      GetDocument().GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);
  ContextFeatureSettings::From(
      child_frame->GetDocument()->GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  // Screen available work area is 1000x800; widget sits at (0, 100) with size
  // 400x600. Scroll parent to y = 400 first so #child is at y = 400 in the
  // widget (500 on screen): below #anchor is 560..680 <= 800 on screen, so
  // #menu opens below #anchor without flipping.
  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.screen_infos.mutable_current().rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.screen_infos.mutable_current().available_rect =
      gfx::Rect(0, 0, 1000, 800);
  visual_properties.new_size_device_px = gfx::Size(400, 600);
  visual_properties.compositor_viewport_pixel_rect = gfx::Rect(400, 600);
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  GetWebFrameWidget().widget_base_for_testing()->UpdateScreenRects(
      gfx::Rect(0, 100, 400, 600), gfx::Rect(0, 100, 400, 600),
      base::DoNothing());
  Compositor().BeginFrame();

  GetDocument().domWindow()->scrollToForTesting(0, 400);
  Compositor().BeginFrame();

  Document* child_doc = child_frame->GetDocument();
  auto* anchor =
      To<HTMLElement>(child_doc->getElementById(AtomicString("anchor")));
  auto* menu = To<HTMLElement>(child_doc->getElementById(AtomicString("menu")));
  ASSERT_TRUE(anchor);
  ASSERT_TRUE(menu);

  auto* options = ShowUnboundedElementOptions::Create();
  options->setSource(anchor);
  ScriptState* script_state = ToScriptStateForMainWorld(child_frame);
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state, options);

  // In widget DIPs: x = 20 + 10 = 30, y = 400 + 60 = 460 (560..680 on screen).
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 460, 80, 120));

  // Scroll parent up to y = 200 without touching child_doc. #child moves down
  // to y = 600 in the widget (700 on screen), so below #anchor would be
  // 760..880 > 800 on screen and must flip above #anchor (y = 600 - 80 = 520).
  GetDocument().domWindow()->scrollToForTesting(0, 200);
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 520, 80, 120));

  // Scroll parent down to y = 850 so #child moves up to y = -50 in the widget
  // (50 on screen): above #anchor would be -30..90 < 0 on screen (overflowing
  // the top of the monitor), so #menu must un-flip back below (-50 + 60 = 10).
  GetDocument().domWindow()->scrollToForTesting(0, 850);
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 10, 80, 120));
}

TEST_F(WebFrameWidgetUnboundedSimTest, UnboundedBoundsWithoutInkOverflow) {
  SimRequest request("https://example.com/shadow.html", "text/html");
  LoadURL("https://example.com/shadow.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 60px;
        width: 100px;
        height: 80px;
        box-shadow: 0 0 0 20px rgba(0, 0, 0, 0.2);
      }
      #child {
        position: relative;
        left: 70px;
        top: 20px;
        width: 50px;
        height: 30px;
        box-shadow: 0 0 0 15px rgba(0, 0, 0, 0.2);
      }
    </style>
    <div id="menu" unbounded></div>
  )HTML");

  HTMLElement* menu = ShowUnboundedElementWithId(
      "menu", WebV8Features::UnboundedElementPrivilege::kPrivileged);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu->IsUnboundedElementActive());

  // Visual bounds include the box-shadow; hit-test bounds don't.
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 40, 140, 120));
  EXPECT_EQ(LastSentBoundsWithoutInkOverflow(*menu),
            gfx::Rect(50, 60, 100, 80));

  // A child's border box counts, but not its box-shadow.
  auto* child = GetDocument().CreateRawElement(html_names::kDivTag);
  child->setAttribute(html_names::kIdAttr, AtomicString("child"));
  menu->AppendChild(child);
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 40, 155, 120));
  EXPECT_EQ(LastSentBoundsWithoutInkOverflow(*menu),
            gfx::Rect(50, 60, 120, 80));

  // Clipped overflow doesn't count.
  menu->SetInlineStyleProperty(CSSPropertyID::kOverflow, "hidden");
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(30, 40, 140, 120));
  EXPECT_EQ(LastSentBoundsWithoutInkOverflow(*menu),
            gfx::Rect(50, 60, 100, 80));

  // Nor does a drop-shadow filter.
  menu->SetInlineStyleProperty(CSSPropertyID::kBoxShadow, "none");
  menu->SetInlineStyleProperty(CSSPropertyID::kFilter,
                               "drop-shadow(10px 10px 0px black)");
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(50, 60, 110, 90));
  EXPECT_EQ(LastSentBoundsWithoutInkOverflow(*menu),
            gfx::Rect(50, 60, 100, 80));

  // clip-path clips both.
  menu->SetInlineStyleProperty(CSSPropertyID::kFilter, "none");
  menu->SetInlineStyleProperty(CSSPropertyID::kClipPath, "inset(10px)");
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(60, 70, 80, 60));
  EXPECT_EQ(LastSentBoundsWithoutInkOverflow(*menu), gfx::Rect(60, 70, 80, 60));
}

// Unprivileged documents send no ink overflow insets.
TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedInkOverflowInsetsEmptyWithoutPrivilege) {
  ScopedUnsafeUnboundedElementOnTheOpenWebForTest open_web(true);

  SimRequest request("https://example.com/shadow.html", "text/html");
  LoadURL("https://example.com/shadow.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 60px;
        width: 100px;
        height: 80px;
        box-shadow: 0 0 0 20px rgba(0, 0, 0, 0.2);
      }
    </style>
    <div id="menu" unbounded></div>
  )HTML");

  HTMLElement* menu = ShowUnboundedElementWithId(
      "menu", WebV8Features::UnboundedElementPrivilege::kNone);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu->IsUnboundedElementActive());

  // Force another bounds update.
  menu->SetInlineStyleProperty(CSSPropertyID::kBoxShadow,
                               "0 0 0 30px rgba(0, 0, 0, 0.2)");
  Compositor().BeginFrame();

  EXPECT_EQ(menu, GetWebFrameWidget().GetActiveUnboundedElement());
  const gfx::Rect bounds = menu->LastSentUnboundedBounds();
  EXPECT_GT(bounds.width(), 100);
  EXPECT_GT(bounds.height(), 80);
  EXPECT_EQ(gfx::Insets(),
            GetWebFrameWidget().LastSentUnboundedInkOverflowInsetsForTesting());
}

// Overflow into an `overflow-clip-margin` takes input; overflow beyond doesn't.
TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedBoundsWithoutInkOverflowIncludeOverflowClipMargin) {
  SimRequest request("https://example.com/clip.html", "text/html");
  LoadURL("https://example.com/clip.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 60px;
        width: 100px;
        height: 80px;
        overflow: clip;
        overflow-clip-margin: 20px;
      }
      #child {
        width: 140px;
        height: 30px;
      }
    </style>
    <div id="menu" unbounded><div id="child"></div></div>
  )HTML");

  HTMLElement* menu = ShowUnboundedElementWithId(
      "menu", WebV8Features::UnboundedElementPrivilege::kPrivileged);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu->IsUnboundedElementActive());

  // 40px of overflow, of which the 20px margin shows.
  EXPECT_EQ(gfx::Rect(50, 60, 120, 80),
            LastSentBoundsWithoutInkOverflow(*menu));
}

// The content of an `overflow: visible` `<svg>` outside of its box takes input.
TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedBoundsWithoutInkOverflowIncludeSvgOverflow) {
  SimRequest request("https://example.com/svg.html", "text/html");
  LoadURL("https://example.com/svg.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 60px;
        width: 100px;
        height: 80px;
      }
      svg {
        display: block;
        overflow: visible;
      }
    </style>
    <div id="menu" unbounded>
      <svg width="100" height="80"><rect width="140" height="30"/></svg>
    </div>
  )HTML");

  HTMLElement* menu = ShowUnboundedElementWithId(
      "menu", WebV8Features::UnboundedElementPrivilege::kPrivileged);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu->IsUnboundedElementActive());

  // The rect overflows the 100px wide box by 40px to the right.
  EXPECT_EQ(gfx::Rect(50, 60, 140, 80), menu->LastSentUnboundedBounds());
  EXPECT_EQ(gfx::Rect(50, 60, 140, 80),
            LastSentBoundsWithoutInkOverflow(*menu));
}

// What an `<svg>` clips of its content doesn't take input, also with an
// `overflow-clip-margin` or when it clips along one axis only. The box-shadow
// makes the window larger than what the `<svg>` shows.
TEST_F(WebFrameWidgetUnboundedSimTest,
       UnboundedBoundsWithoutInkOverflowExcludeClippedSvgOverflow) {
  SimRequest request("https://example.com/svg.html", "text/html");
  LoadURL("https://example.com/svg.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 60px;
        width: 100px;
        height: 80px;
        box-shadow: 0 0 0 50px rgba(0, 0, 0, 0.2);
      }
      svg {
        display: block;
        overflow: clip;
        overflow-clip-margin: 10px;
      }
    </style>
    <div id="menu" unbounded>
      <svg width="100" height="80"><rect width="140" height="120"/></svg>
    </div>
  )HTML");

  HTMLElement* menu = ShowUnboundedElementWithId(
      "menu", WebV8Features::UnboundedElementPrivilege::kPrivileged);
  ASSERT_TRUE(menu);
  ASSERT_TRUE(menu->IsUnboundedElementActive());

  // The rect overflows the 100x80 box by 40px on each axis, of which the 10px
  // margin shows.
  EXPECT_EQ(gfx::Rect(50, 60, 110, 90),
            LastSentBoundsWithoutInkOverflow(*menu));

  // Clipped along x only, all of the overflow along y shows.
  Element* svg = GetDocument().QuerySelector(AtomicString("svg"));
  ASSERT_TRUE(svg);
  svg->SetInlineStyleProperty(CSSPropertyID::kOverflowY, "visible");
  Compositor().BeginFrame();
  EXPECT_EQ(gfx::Rect(50, 60, 100, 120),
            LastSentBoundsWithoutInkOverflow(*menu));
}

TEST_F(WebFrameWidgetUnboundedSimTest,
       PinchZoomAndPanUpdatesUnboundedElementBounds) {
  SimRequest request("https://example.com/pinch.html", "text/html");
  LoadURL("https://example.com/pinch.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html { overflow: hidden; }
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 40px;
        width: 80px;
        height: 60px;
      }
    </style>
    <div id="menu" unbounded></div>
  )HTML");

  ContextFeatureSettings::From(
      GetDocument().GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  WebView().SetDefaultPageScaleLimits(1.0f, 4.0f);
  Compositor().BeginFrame();

  auto* menu =
      To<HTMLElement>(GetDocument().getElementById(AtomicString("menu")));
  ASSERT_TRUE(menu);

  ScriptState* script_state = ToScriptStateForMainWorld(MainFrame().GetFrame());
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state,
                             ShowUnboundedElementOptions::Create());
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(50, 40, 80, 60));

  // Pinch-zoom and pan the VisualViewport. Even though VisualViewport paint
  // property updates take the compositor fast path, PrePaint must still visit
  // the active unbounded element and send updated DIP bounds:
  // ((50 - 10) * 2, (40 - 15) * 2, 80 * 2, 60 * 2) = (80, 50, 160, 120).
  GetDocument().GetPage()->GetVisualViewport().SetScaleAndLocation(
      2.0f, /*is_pinch_gesture_active=*/false, gfx::PointF(10, 15));
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(80, 50, 160, 120));
  ASSERT_TRUE(menu->GetLayoutObject());
  const auto* paint_properties =
      menu->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_TRUE(paint_properties);
  const auto* wrapper_transform = paint_properties->UnboundedWrapperTransform();
  ASSERT_TRUE(wrapper_transform);
  EXPECT_FALSE(wrapper_transform->IsInSubtreeOfPageScale());

  // Pan and zoom again while already zoomed to verify updates do not rely on
  // root overlay scrollbar creation dirtying LayoutView's paint properties:
  // ((50 - 20) * 3, (40 - 10) * 3, 80 * 3, 60 * 3) = (90, 90, 240, 180).
  GetDocument().GetPage()->GetVisualViewport().SetScaleAndLocation(
      3.0f, /*is_pinch_gesture_active=*/false, gfx::PointF(20, 10));
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(90, 90, 240, 180));

  menu->hideUnboundedElement(script_state);
}

TEST_F(WebFrameWidgetUnboundedSimTest,
       OOPIFPageScaleChangeDoesNotInvalidateLayoutOrPaintProperties) {
  InitializeRemote();
  ASSERT_TRUE(GetWebFrameWidget().ForSubframe());
  ASSERT_FALSE(GetWebFrameWidget().ForTopMostMainFrame());

  SimRequest request("https://example.com/oopif_pinch.html", "text/html");
  LoadURL("https://example.com/oopif_pinch.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      html { overflow: hidden; }
      body { margin: 0; }
      #menu {
        position: fixed;
        left: 50px;
        top: 40px;
        width: 80px;
        height: 60px;
      }
    </style>
    <div id="menu" unbounded></div>
  )HTML");

  Document* doc = LocalFrameRoot().GetFrame()->GetDocument();
  ContextFeatureSettings::From(
      doc->GetExecutionContext(),
      ContextFeatureSettings::CreationMode::kCreateIfNotExists)
      ->EnableUnboundedElement(
          WebV8Features::UnboundedElementPrivilege::kPrivileged);

  VisualProperties visual_properties;
  visual_properties.screen_infos = display::ScreenInfos(display::ScreenInfo());
  visual_properties.new_size_device_px = gfx::Size(200, 200);
  visual_properties.visible_viewport_size_device_px = gfx::Size(200, 200);
  visual_properties.compositor_viewport_pixel_rect = gfx::Rect(200, 200);
  visual_properties.page_scale_factor = 1.0f;
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  Compositor().BeginFrame();

  auto* menu = To<HTMLElement>(doc->getElementById(AtomicString("menu")));
  ASSERT_TRUE(menu);

  ScriptState* script_state =
      ToScriptStateForMainWorld(LocalFrameRoot().GetFrame());
  ScriptState::Scope scope(script_state);
  menu->showUnboundedElement(script_state,
                             ShowUnboundedElementOptions::Create());
  Compositor().BeginFrame();
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(50, 40, 80, 60));
  const LayoutObject* layout_object = menu->GetLayoutObject();
  ASSERT_TRUE(layout_object);
  EXPECT_FALSE(layout_object->NeedsPaintPropertyUpdate());

  // Changing only `page_scale_factor` on an OOPIF widget updates
  // `external_page_scale_factor` (so cc rescales and allocates a child
  // LocalSurfaceId on redraw) without triggering Blink layout or paint
  // property invalidation.
  visual_properties.page_scale_factor = 2.0f;
  GetWebFrameWidget().ApplyVisualProperties(visual_properties);
  EXPECT_EQ(GetWebFrameWidget().GetExternalPageScaleFactor(), 2.0f);
  EXPECT_FALSE(layout_object->NeedsLayout());
  EXPECT_FALSE(layout_object->NeedsPaintPropertyUpdate());
  EXPECT_EQ(menu->LastSentUnboundedBounds(), gfx::Rect(50, 40, 80, 60));

  menu->hideUnboundedElement(script_state);
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

}  // namespace blink
