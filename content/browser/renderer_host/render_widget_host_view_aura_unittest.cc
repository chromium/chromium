// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_widget_host_view_aura.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/sanitizer_buildflags.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/null_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/token.h"
#include "build/build_config.h"
#include "cc/trees/render_frame_metadata.h"
#include "components/input/event_with_latency_info.h"
#include "components/input/features.h"
#include "components/input/input_router.h"
#include "components/input/mouse_wheel_event_queue.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/input/render_widget_host_view_input.h"
#include "components/input/render_widget_host_view_input_observer.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/child_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "components/viz/test/begin_frame_args_test.h"
#include "components/viz/test/fake_external_begin_frame_source.h"
#include "components/viz/test/fake_surface_observer.h"
#include "components/viz/test/test_frame_sink_manager.h"
#include "components/viz/test/test_latest_local_surface_id_lookup_delegate.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/gpu/compositor_util.h"
#include "content/browser/renderer_host/delegated_frame_host.h"
#include "content/browser/renderer_host/delegated_frame_host_client_aura.h"
#include "content/browser/renderer_host/frame_token_message_queue.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/input/touch_selection_controller_client_aura.h"
#include "content/browser/renderer_host/overscroll_controller.h"
#include "content/browser/renderer_host/overscroll_controller_delegate.h"
#include "content/browser/renderer_host/render_frame_metadata_provider_impl.h"
#include "content/browser/renderer_host/render_view_host_factory.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_event_handler.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/browser/renderer_host/unbounded_surface_window.h"
#include "content/browser/site_instance_group.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_contents/web_contents_view_aura.h"
#include "content/common/features.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/test/fake_frame_widget.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_image_transport_factory.h"
#include "content/test/mock_render_input_router.h"
#include "content/test/mock_render_widget_host_delegate.h"
#include "content/test/mock_widget.h"
#include "content/test/mock_widget_input_handler.h"
#include "content/test/recording_cursor_client.h"
#include "content/test/stub_render_widget_host_owner_delegate.h"
#include "content/test/test_overscroll_delegate.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/mojom/input/touch_event.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/screen_position_client.h"
#include "ui/aura/client/window_parenting_client.h"
#include "ui/aura/env.h"
#include "ui/aura/layout_manager.h"
#include "ui/aura/scoped_keyboard_hook.h"
#include "ui/aura/test/aura_test_helper.h"
#include "ui/aura/test/aura_test_utils.h"
#include "ui/aura/test/test_cursor_client.h"
#include "ui/aura/test/test_screen.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/test/test_window_parenting_client.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_tracker.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/ime/init/input_method_factory.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/input_method_observer.h"
#include "ui/base/ime/mock_input_method.h"
#include "ui/base/ime/mojom/text_input_state.mojom.h"
#include "ui/base/ime/virtual_keyboard_controller.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/owned_window_anchor.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/compositor/layer_surface.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/compositor/test/draw_waiter_for_test.h"
#include "ui/display/display.h"
#include "ui/display/display_list.h"
#include "ui/display/screen.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/events/blink/blink_features.h"
#include "ui/events/blink/web_input_event_traits.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/events/gestures/gesture_recognizer.h"
#include "ui/events/gestures/motion_event_aura.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/selection_bound.h"
#include "ui/touch_selection/touch_editing_controller.h"
#include "ui/touch_selection/touch_selection_controller.h"
#include "ui/touch_selection/touch_selection_menu_runner.h"
#include "ui/wm/core/coordinate_conversion.h"
#include "ui/wm/core/default_screen_position_client.h"
#include "ui/wm/core/shadow_types.h"
#include "ui/wm/core/window_util.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#include "components/stylus_handwriting/win/features.h"
#include "content/browser/renderer_host/input/mock_tfhandwriting.h"
#include "content/browser/renderer_host/input/stylus_handwriting_callback_sink_win.h"
#include "content/browser/renderer_host/input/stylus_handwriting_controller_win.h"
#include "content/browser/renderer_host/input/stylus_handwriting_win_test_helper.h"
#include "content/browser/renderer_host/legacy_render_widget_host_win.h"
#include "third_party/blink/public/mojom/page/widget.mojom.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/view_prop.h"
#include "ui/base/win/internal_constants.h"
#include "ui/base/win/window_event_target.h"
#include "ui/display/win/display_info.h"
#include "ui/display/win/screen_win.h"
#include "ui/display/win/test/screen_util_win.h"
#include "ui/events/keycodes/keyboard_codes_win.h"
#include "ui/events/test/keyboard_layout.h"
#include "ui/gfx/win/window_impl.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using testing::_;
using testing::Return;

using blink::WebGestureEvent;
using blink::WebInputEvent;
using blink::WebMouseEvent;
using blink::WebMouseWheelEvent;
using blink::WebTouchEvent;
using blink::WebTouchPoint;
using ui::WebInputEventTraits;
using viz::FrameEvictionManager;

#define EXPECT_EVICTED(view)                         \
  {                                                  \
    EXPECT_FALSE((view)->HasPrimarySurface());       \
    EXPECT_FALSE((view)->HasSavedCompositorFrame()); \
  }

#define EXPECT_HAS_FRAME(view)                      \
  {                                                 \
    EXPECT_TRUE((view)->HasPrimarySurface());       \
    EXPECT_TRUE((view)->HasSavedCompositorFrame()); \
  }

namespace content {

#if BUILDFLAG(IS_WIN)
namespace {
blink::mojom::StylusWritingFocusResultPtr
CreateStylusWritingFocusResultForTesting() {
  blink::mojom::StylusWritingFocusResultPtr result =
      blink::mojom::StylusWritingFocusResult::New();
  result->focused_edit_bounds = gfx::Rect(0, 0, 100, 10);
  result->caret_bounds = gfx::Rect(0, 0, 0, 10);
  // Intentionally skipping [0] because this simulates the "proximate" behavior,
  // where the range provided may not include the entire text.
  result->proximate_bounds = blink::mojom::ProximateCharacterRangeBounds::New(
      gfx::Range(1, 3), std::vector<gfx::Rect>{gfx::Rect(10, 0, 10, 10),
                                               gfx::Rect(20, 0, 10, 10)});
  return result;
}
}  // namespace
#endif  // BUILDFLAG(IS_WIN)

namespace {

// `wm::DefaultScreenPositionClient` derives the root window's screen origin
// from `WindowTreeHost::GetBoundsInPixels()`, which on Windows
// (`ui::WinWindow`) queries `GetClientRect()` and always returns (0, 0).
// Override `GetRootWindowOriginInScreen()` to place the test root at a known
// non-zero screen origin across all platforms.
class OffsetScreenPositionClient : public wm::DefaultScreenPositionClient {
 public:
  OffsetScreenPositionClient(aura::Window* root_window,
                             const gfx::Point& origin_in_screen)
      : wm::DefaultScreenPositionClient(root_window),
        origin_in_screen_(origin_in_screen) {}

 protected:
  gfx::Point GetRootWindowOriginInScreen(
      const aura::Window* root_window) override {
    return origin_in_screen_;
  }

 private:
  const gfx::Point origin_in_screen_;
};

}  // namespace

void ParentHostView(RenderWidgetHostView* host_view,
                    RenderWidgetHostView* parent_host_view,
                    const gfx::Rect& bounds = gfx::Rect()) {
  aura::client::ParentWindowWithContext(
      host_view->GetNativeView(),
      parent_host_view->GetNativeView()->GetRootWindow(), bounds,
      display::kInvalidDisplayId);
}

void InstallDelegatedFrameHostClient(
    RenderWidgetHostViewAura* render_widget_host_view);

const viz::LocalSurfaceId kArbitraryLocalSurfaceId(
    1,
    base::UnguessableToken::CreateForTesting(2, 3));

std::string GetMessageNames(
    const MockWidgetInputHandler::MessageVector& events) {
  std::vector<std::string> result;
  for (auto& event : events)
    result.push_back(event->name());
  return base::JoinString(result, " ");
}

// Simple observer that keeps track of changes to a window for tests.
class TestWindowObserver : public aura::WindowObserver {
 public:
  explicit TestWindowObserver(aura::Window* window_to_observe)
      : window_(window_to_observe) {
    window_->AddObserver(this);
  }

  TestWindowObserver(const TestWindowObserver&) = delete;
  TestWindowObserver& operator=(const TestWindowObserver&) = delete;

  ~TestWindowObserver() override {
    if (window_)
      window_->RemoveObserver(this);
  }

  bool destroyed() const { return destroyed_; }

  // aura::WindowObserver overrides:
  void OnWindowDestroyed(aura::Window* window) override {
    CHECK_EQ(window, window_);
    destroyed_ = true;
    window_ = nullptr;
  }

 private:
  // Window that we're observing, or nullptr if it's been destroyed.
  raw_ptr<aura::Window> window_;

  // Was |window_| destroyed?
  bool destroyed_ = false;
};

// WindowObserver that runs a callback when the observed window is destroying.
class WindowDestroyingObserver : public aura::WindowObserver {
 public:
  WindowDestroyingObserver(aura::Window* window,
                           base::OnceClosure on_destroying)
      : window_(window), on_destroying_(std::move(on_destroying)) {
    window_->AddObserver(this);
  }

  WindowDestroyingObserver(const WindowDestroyingObserver&) = delete;
  WindowDestroyingObserver& operator=(const WindowDestroyingObserver&) = delete;

  ~WindowDestroyingObserver() override {
    if (window_) {
      window_->RemoveObserver(this);
    }
  }

  void OnWindowDestroying(aura::Window* window) override {
    CHECK_EQ(window, window_);
    window_->RemoveObserver(this);
    window_ = nullptr;
    if (on_destroying_) {
      std::move(on_destroying_).Run();
    }
  }

 private:
  raw_ptr<aura::Window> window_;
  base::OnceClosure on_destroying_;
};

class FakeWindowEventDispatcher : public aura::WindowEventDispatcher {
 public:
  FakeWindowEventDispatcher(aura::WindowTreeHost* host)
      : WindowEventDispatcher(host), processed_touch_event_count_(0) {}

  void ProcessedTouchEvent(uint32_t unique_event_id,
                           aura::Window* window,
                           ui::EventResult result,
                           bool is_source_touch_event_set_blocking) override {
    WindowEventDispatcher::ProcessedTouchEvent(
        unique_event_id, window, result, is_source_touch_event_set_blocking);
    processed_touch_event_count_++;
  }

  size_t GetAndResetProcessedTouchEventCount() {
    size_t count = processed_touch_event_count_;
    processed_touch_event_count_ = 0;
    return count;
  }

 private:
  size_t processed_touch_event_count_;
};

class FakeRenderWidgetHostViewAura : public RenderWidgetHostViewAura {
 public:
  FakeRenderWidgetHostViewAura(RenderWidgetHost* widget)
      : RenderWidgetHostViewAura(widget) {
    InstallDelegatedFrameHostClient(this);
  }

  FakeRenderWidgetHostViewAura(const FakeRenderWidgetHostViewAura&) = delete;
  FakeRenderWidgetHostViewAura& operator=(const FakeRenderWidgetHostViewAura&) =
      delete;

  ~FakeRenderWidgetHostViewAura() override = default;

  void UseFakeDispatcher() {
    aura::WindowTreeHost* host = window()->GetHost();
    DCHECK(host);
    auto dispatcher = std::make_unique<FakeWindowEventDispatcher>(host);
    dispatcher_ = dispatcher.get();
    aura::test::SetHostDispatcher(host, std::move(dispatcher));
  }

  void RunOnCompositingDidCommit() {
    GetDelegatedFrameHost()->OnCompositingDidCommitForTesting(
        window()->GetHost()->compositor());
  }

  DelegatedFrameHost* delegated_frame_host() { return GetDelegatedFrameHost(); }

  viz::SurfaceId surface_id() const {
    return GetDelegatedFrameHost()->GetCurrentSurfaceId();
  }

  bool HasPrimarySurface() const {
    return GetDelegatedFrameHost()->HasPrimarySurface();
  }

  bool HasFallbackSurface() const override {
    return GetDelegatedFrameHost()->HasFallbackSurface();
  }

  bool HasSavedCompositorFrame() const override {
    return GetDelegatedFrameHost()->HasSavedFrame();
  }

  const ui::MotionEventAura& pointer_state() {
    return event_handler()->pointer_state();
  }

  void SetRenderFrameMetadata(cc::RenderFrameMetadata metadata) {
    host()->render_frame_metadata_provider()->SetLastRenderFrameMetadataForTest(
        metadata);
  }

  void set_use_real_should_skip_cursor_update(bool use_real) {
    use_real_should_skip_cursor_update_ = use_real;
  }

  bool ShouldSkipCursorUpdate() const override {
    return use_real_should_skip_cursor_update_
               ? RenderWidgetHostViewAura::ShouldSkipCursorUpdate()
               : false;
  }

  bool CanSynchronizeVisualProperties() override {
    ++can_synchronize_visual_properties_count_;
    return RenderWidgetHostViewAura::CanSynchronizeVisualProperties();
  }

  void SetBounds(const gfx::Rect& rect) override {
    RenderWidgetHostViewAura::SetBounds(rect);
    if (set_bounds_callback_) {
      std::move(set_bounds_callback_).Run();
    }
  }

#if BUILDFLAG(IS_WIN)
  void SetPendingStylusHandwritingProperties(
      uint32_t touch_start_event_id,
      const ui::StylusHandwritingPropertiesWin& properties) {
    pending_stylus_handwriting_properties_.insert_or_assign(
        touch_start_event_id, properties);
  }
#endif

  bool use_real_should_skip_cursor_update_ = false;
  size_t can_synchronize_visual_properties_count_ = 0;
  // If set, runs synchronously at the end of the next SetBounds() to simulate
  // re-entrant native window or focus notifications.
  base::OnceClosure set_bounds_callback_;
  gfx::Size last_frame_size_;
  raw_ptr<FakeWindowEventDispatcher> dispatcher_;
};

// A layout manager that always resizes a child to the root window size.
class FullscreenLayoutManager : public aura::LayoutManager {
 public:
  explicit FullscreenLayoutManager(aura::Window* owner) : owner_(owner) {}

  FullscreenLayoutManager(const FullscreenLayoutManager&) = delete;
  FullscreenLayoutManager& operator=(const FullscreenLayoutManager&) = delete;

  ~FullscreenLayoutManager() override {}

  // Overridden from aura::LayoutManager:
  void OnWindowResized() override {
    aura::Window::Windows::const_iterator i;
    for (i = owner_->children().begin(); i != owner_->children().end(); ++i) {
      (*i)->SetBounds(gfx::Rect());
    }
  }
  void OnWindowAddedToLayout(aura::Window* child) override {
    child->SetBounds(gfx::Rect());
  }
  void OnWillRemoveWindowFromLayout(aura::Window* child) override {}
  void OnWindowRemovedFromLayout(aura::Window* child) override {}
  void OnChildWindowVisibilityChanged(aura::Window* child,
                                      bool visible) override {}
  void SetChildBounds(aura::Window* child,
                      const gfx::Rect& requested_bounds) override {
    SetChildBoundsDirect(child, gfx::Rect(owner_->bounds().size()));
  }

 private:
  raw_ptr<aura::Window> owner_;
};

class MockRenderWidgetHostImpl : public RenderWidgetHostImpl {
 public:
  using RenderWidgetHostImpl::render_input_router_;

  ~MockRenderWidgetHostImpl() override = default;

  // Extracts |latency_info| for wheel event, and stores it in
  // |last_wheel_or_touch_event_latency_info_|.
  void ForwardWheelEventWithLatencyInfo(
      const blink::WebMouseWheelEvent& wheel_event,
      const ui::LatencyInfo& ui_latency) override {
    RenderWidgetHostImpl::ForwardWheelEventWithLatencyInfo(wheel_event,
                                                           ui_latency);
    GetMockRenderInputRouter()->SetLastWheelOrTouchEventLatencyInfo(
        ui::LatencyInfo(ui_latency));
  }

  void ClearVisualProperties() {
    base::RunLoop().RunUntilIdle();
    widget_.ClearVisualProperties();
  }

  void ClearScreenRects() {
    base::RunLoop().RunUntilIdle();
    widget_.ClearScreenRects();
  }

  const std::vector<blink::VisualProperties>& visual_properties() {
    return widget_.ReceivedVisualProperties();
  }

  const std::vector<std::pair<gfx::Rect, gfx::Rect>>& screen_rects() {
    return widget_.ReceivedScreenRects();
  }

  // Instance self-delete when its |site_instance_group|'s process will
  // exit.
  static MockRenderWidgetHostImpl* Create(
      FrameTree& frame_tree,
      RenderWidgetHostDelegate* delegate,
      base::SafeRef<SiteInstanceGroup> site_instance_group,
      int32_t routing_id,
      bool hidden) {
    return new MockRenderWidgetHostImpl(&frame_tree, delegate,
                                        std::move(site_instance_group),
                                        routing_id, hidden);
  }

  MockWidgetInputHandler* input_handler() {
    return GetMockRenderInputRouter()->mock_widget_input_handler_.get();
  }

  MockRenderInputRouter* GetMockRenderInputRouter() {
    return static_cast<MockRenderInputRouter*>(render_input_router_.get());
  }

  input::RenderInputRouter* GetRenderInputRouter() override {
    return render_input_router_.get();
  }

  void reset_new_content_rendering_timeout_fired() {
    new_content_rendering_timeout_fired_ = false;
  }

  bool new_content_rendering_timeout_fired() const {
    return new_content_rendering_timeout_fired_;
  }

  void SetTouchActionFromMain(cc::TouchAction touch_action) {
    widget_.SetTouchActionFromMain(touch_action);
  }

 private:
  MockRenderWidgetHostImpl(FrameTree* frame_tree,
                           RenderWidgetHostDelegate* delegate,
                           base::SafeRef<SiteInstanceGroup> site_instance_group,
                           int32_t routing_id,
                           bool hidden)
      : RenderWidgetHostImpl(
            frame_tree,
            /*self_owned=*/true,
            DefaultFrameSinkId(*site_instance_group, routing_id),
            delegate,
            site_instance_group,
            routing_id,
            hidden,
            /*renderer_initiated_creation=*/false) {
    SetupMockRenderInputRouter();
    BindWidgetInterfaces(mojo::AssociatedRemote<blink::mojom::WidgetHost>()
                             .BindNewEndpointAndPassDedicatedReceiver(),
                         widget_.GetNewRemote());
  }

  void NotifyNewContentRenderingTimeoutForTesting() override {
    new_content_rendering_timeout_fired_ = true;
  }

  void SetupMockRenderInputRouter() {
    render_input_router_.reset();
    render_input_router_ = std::make_unique<MockRenderInputRouter>(
        this, MakeFlingScheduler(), this,
        base::SingleThreadTaskRunner::GetCurrentDefault());
    SetupInputRouter();
  }

  bool new_content_rendering_timeout_fired_ = false;
  MockWidget widget_;
};

class RenderWidgetHostViewAuraTest : public testing::Test {
 public:
  RenderWidgetHostViewAuraTest() {
    ui::GestureConfiguration::GetInstance()->set_scroll_debounce_interval_in_ms(
        0);
  }

  RenderWidgetHostViewAuraTest(const RenderWidgetHostViewAuraTest&) = delete;
  RenderWidgetHostViewAuraTest& operator=(const RenderWidgetHostViewAuraTest&) =
      delete;

  static void InstallDelegatedFrameHostClient(RenderWidgetHostViewAura* view) {
    // Follow RWHVAura code that does not create DelegateFrameHost when there is
    // no valid frame sink id.
    if (!view->frame_sink_id_.is_valid())
      return;
    view->delegated_frame_host_ = nullptr;
    view->delegated_frame_host_ = std::make_unique<DelegatedFrameHost>(
        view->frame_sink_id_, view->delegated_frame_host_client_.get(),
        false /* should_register_frame_sink_id */);
  }

  FakeRenderWidgetHostViewAura* CreateView(bool hidden = false) {
    int32_t routing_id = process_host_->GetNextRoutingID();
    delegates_.push_back(std::make_unique<MockRenderWidgetHostDelegate>());
    auto* widget_host = MockRenderWidgetHostImpl::Create(
        GetFrameTree(), delegates_.back().get(),
        site_instance_group_->GetSafeRef(), routing_id, hidden);
    delegates_.back()->set_widget_host(widget_host);

    return new FakeRenderWidgetHostViewAura(widget_host);
  }

  FrameTree& GetFrameTree() {
    DCHECK(web_contents_);
    return static_cast<WebContentsImpl*>(web_contents_.get())
        ->GetPrimaryFrameTree();
  }

  void DestroyView(FakeRenderWidgetHostViewAura* view) {
    // For guest-views, |view_| is not the view used by |widget_host_|.
    RenderWidgetHostImpl* host = view->host();
    EXPECT_EQ(view, host->GetView());
    // Workaround for test artifact: FakeWindowEventDispatcher is installed
    // after the view window is initialized, so it doesn't observe it and
    // fails to clean up its gesture state when the window is hidden/removed.
    // Clean it up manually here to avoid CHECK failure in ~Window().
    aura::Window* window = view->GetNativeView();
    aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouches(window);
    aura::Env::GetInstance()->gesture_recognizer()->CleanupStateForConsumer(
        window);
    view->DestroyOrDefer();
    EXPECT_EQ(nullptr, host->GetView());
  }

  virtual std::unique_ptr<ImageTransportFactory> CreateImageTransportFactory() {
    return std::make_unique<TestImageTransportFactory>();
  }

  void SetUpEnvironment() {
    ImageTransportFactory::SetFactory(CreateImageTransportFactory());
    aura_test_helper_ = std::make_unique<aura::test::AuraTestHelper>(
        ImageTransportFactory::GetInstance()->GetContextFactory());
    aura_test_helper_->SetUp();

    browser_context_ = std::make_unique<TestBrowserContext>();
    process_host_ =
        std::make_unique<MockRenderProcessHost>(browser_context_.get());
    process_host_->Init();
    auto site_instance = SiteInstance::Create(browser_context_.get());
    static_cast<SiteInstanceImpl*>(site_instance.get())
        ->SetProcessForTesting(process_host_.get());
    site_instance_group_ =
        static_cast<SiteInstanceImpl*>(site_instance.get())->group();

    web_contents_ = WebContents::Create(
        WebContents::CreateParams(browser_context_.get(), site_instance));

    int32_t routing_id = process_host_->GetNextRoutingID();
    delegates_.push_back(std::make_unique<MockRenderWidgetHostDelegate>());
    parent_host_ = MockRenderWidgetHostImpl::Create(
        GetFrameTree(), delegates_.back().get(),
        site_instance_group_->GetSafeRef(), routing_id, /*hidden = */ false);
    delegates_.back()->set_widget_host(parent_host_);

    // This is an owning pointer. Released manually in TearDownEnvironment().
    parent_view_ = new RenderWidgetHostViewAura(parent_host_);
    parent_view_->InitAsChild(nullptr);
    aura::client::ParentWindowWithContext(
        parent_view_->GetNativeView(), aura_test_helper_->GetContext(),
        gfx::Rect(), display::kInvalidDisplayId);

    parent_host_->BindFrameWidgetInterfaces(
        mojo::AssociatedRemote<blink::mojom::FrameWidgetHost>()
            .BindNewEndpointAndPassDedicatedReceiver(),
        TestRenderWidgetHost::CreateStubFrameWidgetRemote());
    parent_host_->RendererWidgetCreated(/*for_frame_widget=*/true);
    // The RenderWidgetHostImpl sets up additional connections over mojo to the
    // renderer widget, which we need to complete before the test runs.
    base::RunLoop().RunUntilIdle();

    view_ = CreateView();
    widget_host_ = static_cast<MockRenderWidgetHostImpl*>(view_->host());
    // This `view_` is left uninitialzed, and the `widget_host_` does not have
    // its renderer connections set up. These are done by the InitViewForPopup()
    // or InitViewForFrame() helpers.

    // Set the mouse_wheel_phase_handler_ timer timeout to 100ms.
    view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
        base::Milliseconds(100));
  }

  void InitViewForPopup(RenderWidgetHostViewAura* parent_view,
                        const gfx::Rect& bounds_in_screen) {
    view_->SetWidgetType(WidgetType::kPopup);
    auto* creator_rwh = static_cast<RenderWidgetHostImpl*>(
        web_contents_->GetPrimaryMainFrame()->GetRenderWidgetHost());
    if (!creator_rwh->GetView()) {
      popup_creator_view_ =
          std::make_unique<TestRenderWidgetHostView>(creator_rwh);
      creator_rwh->SetView(popup_creator_view_.get());
    }
    widget_host_->set_popup_creator_frame_id_for_testing(
        web_contents_->GetPrimaryMainFrame()->GetGlobalId());
    // Let anchor have same origin as bounds, but its width and height should be
    // 1,1 as RenderWidgetHostViewAura sets OwnedWindowAnchorPosition as
    // kBottomLeft.
    gfx::Rect anchor = bounds_in_screen;
    anchor.set_size({1, 1});
    view_->InitAsPopup(parent_view, bounds_in_screen, anchor);

    widget_host_->RendererWidgetCreated(/*for_frame_widget=*/false);
    // The RenderWidgetHostImpl sets up additional connections over mojo to the
    // renderer widget, which we need to complete before the test runs.
    base::RunLoop().RunUntilIdle();
  }

  void InitViewForFrame(gfx::NativeView parent_native_view) {
    view_->InitAsChild(parent_native_view);

    // The blink::mojom::Widget interfaces are bound during
    // MockRenderWidgetHostImpl construction.
    widget_host_->BindFrameWidgetInterfaces(
        mojo::PendingAssociatedRemote<blink::mojom::FrameWidgetHost>()
            .InitWithNewEndpointAndPassReceiver(),
        TestRenderWidgetHost::CreateStubFrameWidgetRemote());

    widget_host_->RendererWidgetCreated(/*for_frame_widget=*/true);
    // The RenderWidgetHostImpl sets up additional connections over mojo to the
    // renderer widget, which we need to complete before the test runs.
    base::RunLoop().RunUntilIdle();
  }

  void TearDownEnvironment() {
    parent_host_ = nullptr;  // Owned indirectly by `view_`, destroyed below.

    widget_host_ = nullptr;  // Owned by `view_` destroyed below:
    if (view_) {
      DestroyView(view_.ExtractAsDangling());
    }
    if (parent_view_) {
      parent_view_.ExtractAsDangling()->DestroyOrDefer();
    }

    process_host_->Cleanup();
    site_instance_group_.reset();
    if (popup_creator_view_) {
      static_cast<RenderWidgetHostImpl*>(
          web_contents_->GetPrimaryMainFrame()->GetRenderWidgetHost())
          ->SetView(nullptr);
      popup_creator_view_.reset();
    }
    web_contents_ = nullptr;
    process_host_ = nullptr;
    browser_context_ = nullptr;
    aura_test_helper_->TearDown();

    base::RunLoop().RunUntilIdle();
    ImageTransportFactory::Terminate();
  }

  void SetUp() override {
    SetUpEnvironment();
  }

  void TearDown() override { TearDownEnvironment(); }

  MockWidgetInputHandler::MessageVector GetAndResetDispatchedMessages() {
    return widget_host_->input_handler()->GetAndResetDispatchedMessages();
  }

  void SendNotConsumedAcks(MockWidgetInputHandler::MessageVector& events) {
    events.clear();
  }

  const ui::MotionEventAura& pointer_state() { return view_->pointer_state(); }

  bool HasTouchEventHandlers(bool has_handlers) { return has_handlers; }
  bool HasHitTestableScrollbar(bool has_scrollbar) { return has_scrollbar; }

  ui::InputMethod* GetInputMethod() const {
    return parent_view_->GetInputMethod();
  }

 protected:
  BrowserContext* browser_context() { return browser_context_.get(); }

  MockRenderWidgetHostDelegate* render_widget_host_delegate() const {
    return delegates_.back().get();
  }

  MouseWheelPhaseHandler* GetMouseWheelPhaseHandler() const {
    return view_->GetMouseWheelPhaseHandler();
  }

  TextInputManager* GetTextInputManager(RenderWidgetHostViewBase* view) const {
    return static_cast<RenderWidgetHostImpl*>(view->GetRenderWidgetHost())
        ->delegate()
        ->GetTextInputManager();
  }

  RenderWidgetHostViewAura* popup_child_host_view(
      const RenderWidgetHostViewAura* view) const {
    return view->popup_child_host_view_;
  }

  RenderWidgetHostViewAura* popup_parent_host_view(
      const RenderWidgetHostViewAura* view) const {
    return view->popup_parent_host_view_;
  }

  void ShutdownView(RenderWidgetHostViewAura* view) { view->Shutdown(); }

#if BUILDFLAG(IS_WIN)
  LegacyRenderWidgetHostHWND* legacy_render_widget_host_HWND() const {
    return view_->legacy_render_widget_host_HWND_;
  }
#endif  // BUILDFLAG(IS_WIN)

  // Sets the |view| active in TextInputManager with the given |type|. |type|
  // cannot be ui::TEXT_INPUT_TYPE_NONE.
  // Must not be called in the destruction path of |view|.
  void ActivateViewForTextInputManager(RenderWidgetHostViewBase* view,
                                       ui::TextInputType type) {
    DCHECK_NE(ui::TEXT_INPUT_TYPE_NONE, type);
    // First mock-focus the widget if not already.
    render_widget_host_delegate()->set_focused_widget(view ? view->host()
                                                           : nullptr);

    TextInputManager* manager = GetTextInputManager(view);
    if (manager->GetActiveWidget()) {
      manager->active_view_for_testing()->TextInputStateChanged(
          ui::mojom::TextInputState());
    }

    if (!view)
      return;

    ui::mojom::TextInputState state_with_type_text;
    state_with_type_text.type = type;
    state_with_type_text.show_ime_if_needed = true;
    view->TextInputStateChanged(state_with_type_text);
  }

  BrowserTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<aura::test::AuraTestHelper> aura_test_helper_;
  std::unique_ptr<BrowserContext> browser_context_;
  std::unique_ptr<WebContents> web_contents_;
  std::unique_ptr<TestRenderWidgetHostView> popup_creator_view_;
  std::vector<std::unique_ptr<MockRenderWidgetHostDelegate>> delegates_;
  std::unique_ptr<MockRenderProcessHost> process_host_;
  scoped_refptr<SiteInstanceGroup> site_instance_group_;

  // Tests should set these to nullptr if they've already triggered their
  // destruction.
  raw_ptr<MockRenderWidgetHostImpl> parent_host_ = nullptr;
  // The `parent_view_` owns the object.
  // Note: It would be great turning this into a std::unique_ptr<>.
  raw_ptr<RenderWidgetHostViewAura> parent_view_ = nullptr;

  // Tests should set `view` to nullptr if they've already triggered their
  // destruction.
  raw_ptr<FakeRenderWidgetHostViewAura> view_;
  raw_ptr<MockRenderWidgetHostImpl> widget_host_ = nullptr;  // Owned by `view_`

  base::test::ScopedFeatureList mojo_feature_list_;
  base::test::ScopedFeatureList feature_list_;

  viz::ParentLocalSurfaceIdAllocator parent_local_surface_id_allocator_;
};

void InstallDelegatedFrameHostClient(
    RenderWidgetHostViewAura* render_widget_host_view) {
  RenderWidgetHostViewAuraTest::InstallDelegatedFrameHostClient(
      render_widget_host_view);
}

// TODO(mohsen): Consider moving these tests to OverscrollControllerTest if
// appropriate.
class RenderWidgetHostViewAuraOverscrollTest
    : public RenderWidgetHostViewAuraTest {
 public:
  RenderWidgetHostViewAuraOverscrollTest() : RenderWidgetHostViewAuraTest() {}

  RenderWidgetHostViewAuraOverscrollTest(
      const RenderWidgetHostViewAuraOverscrollTest&) = delete;
  RenderWidgetHostViewAuraOverscrollTest& operator=(
      const RenderWidgetHostViewAuraOverscrollTest&) = delete;

  // We explicitly invoke SetUp to allow gesture debounce customization.
  void SetUp() override {}

  void SendScrollUpdateAck(MockWidgetInputHandler::MessageVector& messages,
                           blink::mojom::InputEventResultState ack_result) {
    for (size_t i = 0; i < messages.size(); ++i) {
      MockWidgetInputHandler::DispatchedEventMessage* event =
          messages[i]->ToEvent();
      if (event &&
          event->Event()->Event().GetType() ==
              WebInputEvent::Type::kGestureScrollUpdate &&
          event->HasCallback()) {
        event->CallCallback(ack_result);
        return;
      }
    }
    EXPECT_TRUE(false);
  }

  void SendScrollBeginAckIfNeeded(
      MockWidgetInputHandler::MessageVector& messages,
      blink::mojom::InputEventResultState ack_result) {
    for (size_t i = 0; i < messages.size(); ++i) {
      MockWidgetInputHandler::DispatchedEventMessage* event =
          messages[i]->ToEvent();
      // GSB events are blocking, send the ack.
      if (event && event->Event()->Event().GetType() ==
                       WebInputEvent::Type::kGestureScrollBegin) {
        event->CallCallback(ack_result);
        return;
      }
    }
  }

  void SendScrollBeginAckIfNeeded(
      blink::mojom::InputEventResultState ack_result) {
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    SendScrollBeginAckIfNeeded(events, ack_result);
  }

 protected:
  void SetUpOverscrollEnvironmentWithDebounce(int debounce_interval_in_ms) {
    SetUpOverscrollEnvironmentImpl(debounce_interval_in_ms);
  }

  void SetUpOverscrollEnvironment() { SetUpOverscrollEnvironmentImpl(0); }

  void SetUpOverscrollEnvironmentImpl(int debounce_interval_in_ms) {
    scoped_feature_list_.InitAndEnableFeature(
        features::kTouchpadOverscrollHistoryNavigation);

    ui::GestureConfiguration::GetInstance()->set_scroll_debounce_interval_in_ms(
        debounce_interval_in_ms);

    RenderWidgetHostViewAuraTest::SetUpEnvironment();

    view_->SetOverscrollControllerEnabled(true);
    gfx::Size display_size = display::Screen::Get()
                                 ->GetDisplayNearestView(view_->GetNativeView())
                                 .size();
    overscroll_delegate_ =
        std::make_unique<TestOverscrollDelegate>(display_size);
    view_->overscroll_controller()->set_delegate(
        overscroll_delegate_->GetWeakPtr());

    InitViewForFrame(nullptr);
    view_->SetBounds(gfx::Rect(0, 0, 400, 200));
    view_->ShowWithVisibility(PageVisibilityState::kVisible);
  }

  // TODO(jdduke): Simulate ui::Events, injecting through the view.
  void SimulateMouseEvent(WebInputEvent::Type type) {
    widget_host_->ForwardMouseEvent(
        blink::SyntheticWebMouseEventBuilder::Build(type));
    base::RunLoop().RunUntilIdle();
  }

  void SimulateMouseEventWithLatencyInfo(WebInputEvent::Type type,
                                         const ui::LatencyInfo& ui_latency) {
    widget_host_->ForwardMouseEventWithLatencyInfo(
        blink::SyntheticWebMouseEventBuilder::Build(type), ui_latency);
    base::RunLoop().RunUntilIdle();
  }

  void SimulateWheelEvent(float dX,
                          float dY,
                          int modifiers,
                          bool precise,
                          WebMouseWheelEvent::Phase phase) {
    WebMouseWheelEvent wheel_event =
        blink::SyntheticWebMouseWheelEventBuilder::Build(
            0, 0, dX, dY, modifiers,
            precise ? ui::ScrollGranularity::kScrollByPrecisePixel
                    : ui::ScrollGranularity::kScrollByPixel);
    wheel_event.phase = phase;
    widget_host_->ForwardWheelEvent(wheel_event);
    base::RunLoop().RunUntilIdle();
  }

  void SimulateMouseMove(int x, int y, int modifiers) {
    SimulateMouseEvent(WebInputEvent::Type::kMouseMove, x, y, modifiers, false);
  }

  void SimulateMouseEvent(WebInputEvent::Type type,
                          int x,
                          int y,
                          int modifiers,
                          bool pressed) {
    WebMouseEvent event =
        blink::SyntheticWebMouseEventBuilder::Build(type, x, y, modifiers);
    if (pressed)
      event.button = WebMouseEvent::Button::kLeft;
    widget_host_->ForwardMouseEvent(event);
    base::RunLoop().RunUntilIdle();
  }

  // Inject provided synthetic WebGestureEvent instance.
  void SimulateGestureEventCore(const WebGestureEvent& gesture_event) {
    widget_host_->ForwardGestureEvent(gesture_event);
    base::RunLoop().RunUntilIdle();
  }

  void SimulateGestureEventCoreWithLatencyInfo(
      const WebGestureEvent& gesture_event,
      const ui::LatencyInfo& ui_latency) {
    widget_host_->GetRenderInputRouter()->ForwardGestureEventWithLatencyInfo(
        gesture_event, ui_latency);
    base::RunLoop().RunUntilIdle();
  }

  // Inject simple synthetic WebGestureEvent instances.
  void SimulateGestureEvent(WebInputEvent::Type type,
                            blink::WebGestureDevice sourceDevice) {
    SimulateGestureEventCore(
        blink::SyntheticWebGestureEventBuilder::Build(type, sourceDevice));
  }

  void SimulateGestureEventWithLatencyInfo(WebInputEvent::Type type,
                                           blink::WebGestureDevice sourceDevice,
                                           const ui::LatencyInfo& ui_latency) {
    SimulateGestureEventCoreWithLatencyInfo(
        blink::SyntheticWebGestureEventBuilder::Build(type, sourceDevice),
        ui_latency);
  }

  void SimulateGestureScrollUpdateEvent(float dX, float dY, int modifiers) {
    SimulateGestureEventCore(
        blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
            dX, dY, modifiers, blink::WebGestureDevice::kTouchscreen));
  }

  void SimulateGesturePinchUpdateEvent(float scale,
                                       float anchorX,
                                       float anchorY,
                                       int modifiers) {
    SimulateGestureEventCore(
        blink::SyntheticWebGestureEventBuilder::BuildPinchUpdate(
            scale, anchorX, anchorY, modifiers,
            blink::WebGestureDevice::kTouchscreen));
  }

  // Inject synthetic GestureFlingStart events.
  void SimulateGestureFlingStartEvent(float velocityX,
                                      float velocityY,
                                      blink::WebGestureDevice sourceDevice) {
    SimulateGestureEventCore(blink::SyntheticWebGestureEventBuilder::BuildFling(
        velocityX, velocityY, sourceDevice));
  }

  bool ScrollStateIsContentConsuming() const {
    return scroll_state() ==
           OverscrollController::ScrollState::CONTENT_CONSUMING;
  }

  bool ScrollStateIsOverscrolling() const {
    return scroll_state() == OverscrollController::ScrollState::OVERSCROLLING;
  }

  bool ScrollStateIsUnknown() const {
    return scroll_state() == OverscrollController::ScrollState::NONE;
  }

  OverscrollController::ScrollState scroll_state() const {
    return view_->overscroll_controller()->scroll_state_;
  }

  OverscrollMode overscroll_mode() const {
    return view_->overscroll_controller()->overscroll_mode_;
  }

  OverscrollSource overscroll_source() const {
    return view_->overscroll_controller()->overscroll_source_;
  }

  float overscroll_delta_x() const {
    return view_->overscroll_controller()->overscroll_delta_x_;
  }

  float overscroll_delta_y() const {
    return view_->overscroll_controller()->overscroll_delta_y_;
  }

  TestOverscrollDelegate* overscroll_delegate() {
    return overscroll_delegate_.get();
  }

  uint32_t SendTouchEvent() {
    uint32_t touch_event_id = touch_event_.unique_touch_event_id;
    widget_host_->GetMockRenderInputRouter()->ForwardTouchEventWithLatencyInfo(
        touch_event_, ui::LatencyInfo());
    touch_event_.ResetPoints();
    base::RunLoop().RunUntilIdle();
    return touch_event_id;
  }

  void PressTouchPoint(int x, int y) {
    touch_event_.PressPoint(x, y);
  }

  void MoveTouchPoint(int index, int x, int y) {
    touch_event_.MovePoint(index, x, y);
  }

  void ReleaseTouchPoint(int index) {
    touch_event_.ReleasePoint(index);
  }

  void PressAndSetTouchActionAuto() {
    PressTouchPoint(0, 1);
    SendTouchEvent();
    widget_host_->SetTouchActionFromMain(cc::TouchAction::kAuto);
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    EXPECT_EQ("TouchStart", GetMessageNames(events));
  }

  void ReleaseAndResetDispatchedMessages() {
    ReleaseTouchPoint(0);
    SendTouchEvent();
    GetAndResetDispatchedMessages();
  }

  MockWidgetInputHandler::MessageVector ExpectGestureScrollEndForWheelScrolling(
      bool is_last) {
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    if (is_last) {
      // Scroll latching will have one GestureScrollEnd at the end.
      EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
      return events;
    }
    // No GestureScrollEnd during the scroll.
    EXPECT_EQ(0U, events.size());
    return events;
  }

  MockWidgetInputHandler::MessageVector
  ExpectGestureScrollEventsAfterMouseWheelACK(
      bool is_first_ack,
      size_t enqueued_wheel_event_count) {
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    std::string expected_events;
      // If the ack for the first sent event is not consumed,
      // MouseWheelEventQueue(MWEQ) sends the rest of the wheel events in the
      // current scrolling sequence as non-blocking events. Since MWEQ
      // receives the ack for non-blocking events asynchronously, it sends the
      // next queued wheel event immediately and this continues till the queue
      // is empty.
      // Expecting a GSB+GSU for ACKing the first MouseWheel, plus an additional
      // MouseWheel+GSU per enqueued wheel event. Note that GestureEventQueue
      // allows multiple in-flight events.
      if (is_first_ack)
        expected_events += "GestureScrollBegin GestureScrollUpdate ";
      for (size_t i = 0; i < enqueued_wheel_event_count; ++i)
        expected_events += "MouseWheel GestureScrollUpdate ";

    EXPECT_EQ(base::TrimWhitespaceASCII(expected_events, base::TRIM_TRAILING),
              GetMessageNames(events));
    return events;
  }

  MockWidgetInputHandler::MessageVector
  ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(
      bool wheel_was_queued) {
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    size_t gesture_scroll_update_index;
    if (wheel_was_queued) {
      // The queued wheel event is already sent.
      gesture_scroll_update_index = 0;
    } else {
      // The first sent must be the wheel event and the second one must be
      // GestureScrollUpdate since the ack for the wheel event is non-blocking.
      EXPECT_TRUE(events[0]->ToEvent());
      EXPECT_EQ(WebInputEvent::Type::kMouseWheel,
                events[0]->ToEvent()->Event()->Event().GetType());
      gesture_scroll_update_index = 1;
    }
    EXPECT_EQ(gesture_scroll_update_index + 1, events.size());
    EXPECT_TRUE(events[gesture_scroll_update_index]->ToEvent());
    EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
              events[gesture_scroll_update_index]
                  ->ToEvent()
                  ->Event()
                  ->Event()
                  .GetType());
    return events;
  }

  blink::SyntheticWebTouchEvent touch_event_;

  std::unique_ptr<TestOverscrollDelegate> overscroll_delegate_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class RenderWidgetHostViewAuraShutdownTest
    : public RenderWidgetHostViewAuraTest {
 public:
  RenderWidgetHostViewAuraShutdownTest() {}

  RenderWidgetHostViewAuraShutdownTest(
      const RenderWidgetHostViewAuraShutdownTest&) = delete;
  RenderWidgetHostViewAuraShutdownTest& operator=(
      const RenderWidgetHostViewAuraShutdownTest&) = delete;

  void TearDown() override {
    // No TearDownEnvironment here, we do this explicitly during the test.
  }
};

// Checks that a popup is positioned correctly relative to its parent using
// screen coordinates.
TEST_F(RenderWidgetHostViewAuraTest, GutterColorFollowsPreferredColorScheme) {
  InitViewForFrame(nullptr);
  ASSERT_FALSE(view_->GetBackgroundColor().has_value());

  DelegatedFrameHostClientAura aura_client(view_);
  DelegatedFrameHostClient* client = &aura_client;

  // Dark view color mode must not flash white before the first paint.
  render_widget_host_delegate()->set_color_mode(
      ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_EQ(SK_ColorBLACK, client->DelegatedFrameHostGetGutterColor());

  // Light view color mode keeps the historical white fallback.
  render_widget_host_delegate()->set_color_mode(
      ui::ColorProviderKey::ColorMode::kLight);
  EXPECT_EQ(SK_ColorWHITE, client->DelegatedFrameHostGetGutterColor());

  // Fallback must stay opaque so a pop-up window never shows the frame
  // behind it (crbug.com/40581308).
  EXPECT_EQ(SK_AlphaOPAQUE,
            SkColorGetA(client->DelegatedFrameHostGetGutterColor()));

  // An opaque per-tab base background color set by the embedder (e.g. the
  // Chrome theme) wins over the color-mode fallback.
  constexpr SkColor kTabBase = SkColorSetRGB(0x33, 0x66, 0x99);
  render_widget_host_delegate()->set_base_background_color(kTabBase);
  EXPECT_EQ(kTabBase, client->DelegatedFrameHostGetGutterColor());

  // A transparent base background color (e.g. a WebUI overlay) must not
  // leak through the gutter; the opaque color-mode fallback is used.
  render_widget_host_delegate()->set_base_background_color(SK_ColorTRANSPARENT);
  EXPECT_EQ(SK_ColorWHITE, client->DelegatedFrameHostGetGutterColor());
  EXPECT_EQ(SK_AlphaOPAQUE,
            SkColorGetA(client->DelegatedFrameHostGetGutterColor()));

  render_widget_host_delegate()->set_base_background_color(std::nullopt);
}

TEST_F(RenderWidgetHostViewAuraTest, PositionChildPopup) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 800, 600));
  gfx::Rect bounds_in_screen = parent_view_->GetViewBounds();
  int horiz = bounds_in_screen.width() / 4;
  int vert = bounds_in_screen.height() / 4;
  bounds_in_screen.Inset(gfx::Insets::VH(vert, horiz));

  // Verify that when the popup is initialized for the first time, it correctly
  // treats the input bounds as screen coordinates.
  InitViewForPopup(parent_view_, bounds_in_screen);

  gfx::Rect final_bounds_in_screen = view_->GetViewBounds();
  EXPECT_EQ(final_bounds_in_screen.ToString(), bounds_in_screen.ToString());

  // Verify that directly setting the bounds via SetBounds() treats the input
  // as screen coordinates.
  bounds_in_screen = gfx::Rect(60, 60, 100, 100);
  view_->SetBounds(bounds_in_screen);
  final_bounds_in_screen = view_->GetViewBounds();
  EXPECT_EQ(final_bounds_in_screen.ToString(), bounds_in_screen.ToString());

  // Verify that setting the size does not alter the origin.
  aura::Window* window = parent_view_->GetNativeView();
  gfx::Point original_origin = window->bounds().origin();
  view_->SetSize(gfx::Size(120, 120));
  gfx::Point new_origin = window->bounds().origin();
  EXPECT_EQ(original_origin.ToString(), new_origin.ToString());
}

#if BUILDFLAG(IS_WIN)
// Tests StylusHandwritingControllerWin controller initialization.
TEST_F(RenderWidgetHostViewAuraTest, InitController) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      stylus_handwriting::win::kStylusHandwritingWin);

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  EXPECT_FALSE(
      StylusHandwritingControllerWin::BindInterfacesCalledForTesting());
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0,
                             ui::PointerDetails(ui::EventPointerType::kPen, 0));
  view_->OnMouseEvent(&mouse_event);
  EXPECT_EQ(StylusHandwritingControllerWin::StylusHandwritingSupportedOnBuild(),
            StylusHandwritingControllerWin::BindInterfacesCalledForTesting());
}

class RenderWidgetHostViewAuraHandwritingPropertiesTest
    : public RenderWidgetHostViewAuraTest {
 protected:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(
        stylus_handwriting::win::kStylusHandwritingWin);
    RenderWidgetHostViewAuraTest::SetUp();
    InitViewForFrame(nullptr);
    ParentHostView(view_, parent_view_);
    view_->ShowWithVisibility(PageVisibilityState::kVisible);
    widget_host_->input_router()->OnHasTouchEventConsumers(
        blink::mojom::TouchEventConsumers::New(HasTouchEventHandlers(true),
                                               HasHitTestableScrollbar(false)));
  }

  ui::TouchEvent PenPress() {
    return ui::TouchEvent(ui::EventType::kTouchPressed, gfx::Point(),
                          ui::EventTimeForNow(),
                          ui::PointerDetails(ui::EventPointerType::kPen, 0));
  }
};

TEST_F(RenderWidgetHostViewAuraTest, TakesPropertiesForMatchingTouchStart) {
  InitViewForFrame(nullptr);
  const ui::StylusHandwritingPropertiesWin first_properties(
      1, 101, gfx::Vector2dF(192.f, 288.f));
  const ui::StylusHandwritingPropertiesWin second_properties(
      2, 202, gfx::Vector2dF(240.f, 360.f));
  view_->SetPendingStylusHandwritingProperties(1, first_properties);
  view_->SetPendingStylusHandwritingProperties(2, second_properties);

  EXPECT_FALSE(view_->TakeStylusHandwritingProperties(3));
  auto first = view_->TakeStylusHandwritingProperties(1);
  ASSERT_TRUE(first);
  EXPECT_EQ(first_properties.handwriting_pointer_id,
            first->handwriting_pointer_id);
  EXPECT_EQ(first_properties.handwriting_stroke_id,
            first->handwriting_stroke_id);
  EXPECT_EQ(first_properties.pixels_per_inch, first->pixels_per_inch);
  EXPECT_FALSE(view_->TakeStylusHandwritingProperties(1));

  auto second = view_->TakeStylusHandwritingProperties(2);
  ASSERT_TRUE(second);
  EXPECT_EQ(second_properties.handwriting_pointer_id,
            second->handwriting_pointer_id);
  EXPECT_EQ(second_properties.handwriting_stroke_id,
            second->handwriting_stroke_id);
  EXPECT_EQ(second_properties.pixels_per_inch, second->pixels_per_inch);
  EXPECT_FALSE(view_->TakeStylusHandwritingProperties(2));
}

TEST_F(RenderWidgetHostViewAuraTest, DiscardsUnclaimedPropertiesOnTouchAck) {
  InitViewForFrame(nullptr);
  blink::SyntheticWebTouchEvent touch;
  touch.PressPoint(0, 0);
  view_->SetPendingStylusHandwritingProperties(
      touch.unique_touch_event_id, ui::StylusHandwritingPropertiesWin(1, 0));
  const uint32_t other_id = touch.unique_touch_event_id + 1;
  view_->SetPendingStylusHandwritingProperties(
      other_id, ui::StylusHandwritingPropertiesWin(2, 0));

  view_->ProcessAckedTouchEvent(input::TouchEventWithLatencyInfo(touch),
                                blink::mojom::InputEventResultState::kConsumed);

  EXPECT_FALSE(
      view_->TakeStylusHandwritingProperties(touch.unique_touch_event_id));
  auto remaining = view_->TakeStylusHandwritingProperties(other_id);
  ASSERT_TRUE(remaining);
  EXPECT_EQ(2u, remaining->handwriting_pointer_id);
}

TEST_F(RenderWidgetHostViewAuraHandwritingPropertiesTest,
       StagesPropertiesForTouchStart) {
  const ui::StylusHandwritingPropertiesWin properties(
      1, 101, gfx::Vector2dF(192.f, 288.f));
  ui::TouchEvent press = PenPress();
  ui::SetStylusHandwritingProperties(press, properties);
  view_->OnTouchEvent(&press);

  ASSERT_TRUE(press.synchronous_handling_disabled());
  auto taken = view_->TakeStylusHandwritingProperties(press.unique_event_id());
  ASSERT_TRUE(taken);
  EXPECT_EQ(properties.handwriting_pointer_id, taken->handwriting_pointer_id);
  EXPECT_EQ(properties.handwriting_stroke_id, taken->handwriting_stroke_id);
  EXPECT_EQ(properties.pixels_per_inch, taken->pixels_per_inch);
}

TEST_F(RenderWidgetHostViewAuraHandwritingPropertiesTest,
       DiscardsPropertiesForRejectedTouchStart) {
  ui::TouchEvent press = PenPress();
  ui::SetStylusHandwritingProperties(press,
                                     ui::StylusHandwritingPropertiesWin(1, 0));
  view_->OnTouchEvent(&press);

  ui::TouchEvent duplicate_press = PenPress();
  ui::SetStylusHandwritingProperties(duplicate_press,
                                     ui::StylusHandwritingPropertiesWin(2, 0));
  view_->OnTouchEvent(&duplicate_press);

  EXPECT_TRUE(duplicate_press.stopped_propagation());
  EXPECT_FALSE(duplicate_press.synchronous_handling_disabled());
  EXPECT_FALSE(view_->TakeStylusHandwritingProperties(
      duplicate_press.unique_event_id()));
}

TEST_F(RenderWidgetHostViewAuraTest, StartsWritingWithPassedProperties) {
  feature_list_.InitAndEnableFeature(
      stylus_handwriting::win::kStylusHandwritingWin);
  StylusHandwritingWinTestHelper handwriting_helper;
  handwriting_helper.SetUpDefaultMockInfrastructure();
  handwriting_helper.DefaultMockRequestHandwritingForPointerMethod();
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  const ui::StylusHandwritingPropertiesWin properties(1, 101);
  EXPECT_CALL(*handwriting_helper.mock_tf_impl(),
              RequestHandwritingForPointer(1, 101, _, _))
      .Times(3);

  ASSERT_FALSE(view_->last_stylus_handwriting_properties());
  view_->OnStartStylusWriting(properties);

  // Populate the legacy cache with different properties to verify that the
  // explicitly passed properties take precedence over the latest contact.
  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kPen, 0));
  ui::SetStylusHandwritingProperties(
      press, ui::StylusHandwritingPropertiesWin(2, 202));
  EXPECT_CALL(*handwriting_helper.mock_tf_impl(),
              GetHandwritingDistanceThreshold(_))
      .WillOnce(SetValueParamAndReturnResult<0>(SIZE{10, 10}, S_OK));
  view_->OnTouchEvent(&press);
  ASSERT_TRUE(view_->last_stylus_handwriting_properties());
  EXPECT_EQ(
      2u, view_->last_stylus_handwriting_properties()->handwriting_pointer_id);
  EXPECT_EQ(202u,
            view_->last_stylus_handwriting_properties()->handwriting_stroke_id);

  // Both start writing with explicit properties entry points must leave the
  // legacy cache intact.
  view_->OnStartStylusWriting(properties);
  ASSERT_TRUE(view_->last_stylus_handwriting_properties());
  EXPECT_EQ(
      2u, view_->last_stylus_handwriting_properties()->handwriting_pointer_id);
  EXPECT_EQ(202u,
            view_->last_stylus_handwriting_properties()->handwriting_stroke_id);

  view_->StartStylusWritingFromChildHostView(view_, base::DoNothing(),
                                             properties);
  ASSERT_TRUE(view_->last_stylus_handwriting_properties());
  EXPECT_EQ(
      2u, view_->last_stylus_handwriting_properties()->handwriting_pointer_id);
  EXPECT_EQ(202u,
            view_->last_stylus_handwriting_properties()->handwriting_stroke_id);

  // Absent properties preserve the legacy behavior: use and clear the cache.
  EXPECT_CALL(*handwriting_helper.mock_tf_impl(),
              RequestHandwritingForPointer(2, 202, _, _));
  view_->OnStartStylusWriting(std::nullopt);
  EXPECT_FALSE(view_->last_stylus_handwriting_properties());
}

TEST_F(RenderWidgetHostViewAuraTest,
       HandwritingPropertiesNotStagedWithoutSmallGestures) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      stylus_handwriting::win::kStylusHandwritingWin,
      {{stylus_handwriting::win::kStylusHandwritingWinSmallGestures.name,
        "false"}});
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  widget_host_->input_router()->OnHasTouchEventConsumers(
      blink::mojom::TouchEventConsumers::New(HasTouchEventHandlers(true),
                                             HasHitTestableScrollbar(false)));
  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kPen, 0));
  ui::SetStylusHandwritingProperties(press,
                                     ui::StylusHandwritingPropertiesWin(1, 0));
  view_->OnTouchEvent(&press);

  EXPECT_FALSE(view_->TakeStylusHandwritingProperties(press.unique_event_id()));
  ASSERT_TRUE(view_->last_stylus_handwriting_properties());
  EXPECT_EQ(
      1u, view_->last_stylus_handwriting_properties()->handwriting_pointer_id);
}
#endif  // BUILDFLAG(IS_WIN)

// Checks that moving parent sends new screen bounds.
TEST_F(RenderWidgetHostViewAuraTest, ParentMovementUpdatesScreenRect) {
  InitViewForFrame(nullptr);

  aura::Window* root = parent_view_->GetNativeView()->GetRootWindow();

  aura::test::TestWindowDelegate delegate1, delegate2;
  std::unique_ptr<aura::Window> parent1(new aura::Window(&delegate1));
  parent1->Init(ui::LAYER_TEXTURED);
  parent1->Show();
  std::unique_ptr<aura::Window> parent2(new aura::Window(&delegate2));
  parent2->Init(ui::LAYER_TEXTURED);
  parent2->Show();

  root->AddChild(parent1.get());
  parent1->AddChild(parent2.get());
  parent2->AddChild(view_->GetNativeView());

  root->SetBounds(gfx::Rect(0, 0, 800, 600));
  // NOTE: Window::SetBounds() takes parent coordinates but
  // RenderWidgetHostView::SetBounds() takes screen coordinates.  So |view_| is
  // positioned at |parent2|'s origin.
  parent1->SetBounds(gfx::Rect(1, 1, 300, 300));
  parent2->SetBounds(gfx::Rect(2, 2, 200, 200));
  view_->SetBounds(gfx::Rect(3, 3, 100, 100));
  // view_ will be destroyed when parent is destroyed.
  view_ = nullptr;

  // Flush the state after initial setup is done.
  widget_host_->ClearScreenRects();

  // Move parents.
  parent2->SetBounds(gfx::Rect(20, 20, 200, 200));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1U, widget_host_->screen_rects().size());
  EXPECT_EQ(gfx::Rect(21, 21, 100, 100),
            widget_host_->screen_rects().at(0).first);
  EXPECT_EQ(gfx::Rect(1, 1, 300, 300),
            widget_host_->screen_rects().at(0).second);
  widget_host_->ClearScreenRects();

  parent1->SetBounds(gfx::Rect(10, 10, 300, 300));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1U, widget_host_->screen_rects().size());
  EXPECT_EQ(gfx::Rect(30, 30, 100, 100),
            widget_host_->screen_rects().at(0).first);
  EXPECT_EQ(gfx::Rect(10, 10, 300, 300),
            widget_host_->screen_rects().at(0).second);
}

TEST_F(RenderWidgetHostViewAuraTest, GetViewBoundsWithoutTransform) {
  parent_view_->SetBounds(gfx::Rect(0, 0, 800, 600));
  InitViewForPopup(parent_view_, gfx::Rect(50, 50, 100, 100));

  gfx::Rect initial_bounds = view_->GetViewBounds();
  EXPECT_EQ(gfx::Rect(50, 50, 100, 100), initial_bounds);
  EXPECT_EQ(initial_bounds, view_->GetViewBoundsWithoutTransform());

  gfx::Transform transform;
  transform.Translate(100, 100);
  view_->GetNativeView()->SetTransform(transform);

  // The transformed bounds should be different after translation.
  EXPECT_NE(initial_bounds, view_->GetViewBounds());

  // The bounds without transform should not be changed.
  EXPECT_EQ(initial_bounds, view_->GetViewBoundsWithoutTransform());
}

#if BUILDFLAG(IS_CHROMEOS)
// Checks that a popup view is destroyed when a user clicks outside of the popup
// view and focus does not change. This is the case when the user clicks on the
// desktop background on Chrome OS.
TEST_F(RenderWidgetHostViewAuraTest, DestroyPopupClickOutsidePopup) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  aura::Window* window = view_->GetNativeView();
  ASSERT_TRUE(window != nullptr);

  gfx::Point click_point(0, 0);
  EXPECT_FALSE(window->GetBoundsInRootWindow().Contains(click_point));
  aura::Window* parent_window = parent_view_->GetNativeView();
  EXPECT_FALSE(parent_window->GetBoundsInRootWindow().Contains(click_point));

  TestWindowObserver observer(window);
  ui::test::EventGenerator generator(window->GetRootWindow(), click_point);
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `ClickLeftButton`.
  generator.ClickLeftButton();
  ASSERT_TRUE(parent_view_->HasFocus());
  ASSERT_TRUE(observer.destroyed());
}

// Checks that a popup view is destroyed when a user taps outside of the popup
// view and focus does not change. This is the case when the user taps the
// desktop background on Chrome OS.
TEST_F(RenderWidgetHostViewAuraTest, DestroyPopupTapOutsidePopup) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  aura::Window* window = view_->GetNativeView();
  ASSERT_TRUE(window != nullptr);

  gfx::Point tap_point(0, 0);
  EXPECT_FALSE(window->GetBoundsInRootWindow().Contains(tap_point));
  aura::Window* parent_window = parent_view_->GetNativeView();
  EXPECT_FALSE(parent_window->GetBoundsInRootWindow().Contains(tap_point));

  TestWindowObserver observer(window);
  ui::test::EventGenerator generator(window->GetRootWindow(), tap_point);
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `GestureTapAt`.
  generator.GestureTapAt(tap_point);
  ASSERT_TRUE(parent_view_->HasFocus());
  ASSERT_TRUE(observer.destroyed());
}
#endif

#if BUILDFLAG(IS_LINUX)
// On Desktop Linux, select boxes need mouse capture in order to work. Test that
// when a select box is opened via a mouse press that it retains mouse capture
// after the mouse is released.
TEST_F(RenderWidgetHostViewAuraTest, PopupRetainsCaptureAfterMouseRelease) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  ui::test::EventGenerator generator(
      parent_view_->GetNativeView()->GetRootWindow(), gfx::Point(300, 300));
  generator.PressLeftButton();

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  ASSERT_TRUE(view_->NeedsMouseCapture());
  aura::Window* window = view_->GetNativeView();
  EXPECT_TRUE(window->HasCapture());

  generator.ReleaseLeftButton();
  EXPECT_TRUE(window->HasCapture());
}

// The popup takes capture while the mouse press that opened it is still held.
// Drags and the release must still reach the parent so that the page sees
// mousemoves and a mouseup, even if another button is pressed and released in
// between (crbug.com/40245423).
TEST_F(RenderWidgetHostViewAuraTest, PopupForwardsOpeningDragToParent) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->ShowWithVisibility(PageVisibilityState::kVisible);
  parent_view_->Focus();

  ui::test::EventGenerator generator(
      parent_view_->GetNativeView()->GetRootWindow(), gfx::Point(300, 300));
  generator.PressLeftButton();
  ASSERT_TRUE(parent_view_->GetNativeView()->HasCapture());
  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  parent_host_->input_handler()->GetAndResetDispatchedMessages();

  generator.MoveMouseTo(gfx::Point(50, 50));
  generator.PressRightButton();
  generator.MoveMouseTo(gfx::Point(55, 55));
  generator.ReleaseRightButton();
  generator.MoveMouseTo(gfx::Point(60, 60));
  generator.ReleaseLeftButton();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return parent_host_->input_handler()->dispatched_messages().size() >= 4;
  }));
  auto messages =
      parent_host_->input_handler()->GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove MouseMove MouseMove MouseUp", GetMessageNames(messages));
  // The right button was pressed after the popup opened, so the parent doesn't
  // see it held.
  const int modifiers = messages[1]->ToEvent()->Event()->Event().GetModifiers();
  EXPECT_TRUE(modifiers & blink::WebInputEvent::kLeftButtonDown);
  EXPECT_FALSE(modifiers & blink::WebInputEvent::kRightButtonDown);
  EXPECT_TRUE(view_->GetNativeView()->HasCapture());
}

// While a popup holds mouse capture, every press is dispatched to the popup
// window, wherever it happens. Check that a press outside the popup still
// destroys it.
TEST_F(RenderWidgetHostViewAuraTest, DestroyPopupWithCaptureClickOutsidePopup) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  ASSERT_TRUE(view_->NeedsMouseCapture());
  aura::Window* window = view_->GetNativeView();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->HasCapture());

  // Inside the parent view, outside the popup.
  gfx::Point click_point(200, 200);
  EXPECT_FALSE(window->GetBoundsInScreen().Contains(click_point));
  EXPECT_TRUE(
      parent_view_->GetNativeView()->GetBoundsInScreen().Contains(click_point));

  TestWindowObserver observer(window);
  ui::test::EventGenerator generator(window->GetRootWindow(), click_point);
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `ClickLeftButton()`.
  generator.ClickLeftButton();
  EXPECT_TRUE(parent_view_->HasFocus());
  EXPECT_TRUE(observer.destroyed());
}

// Same as above, for a tap outside the popup.
TEST_F(RenderWidgetHostViewAuraTest, DestroyPopupWithCaptureTapOutsidePopup) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  aura::Window* window = view_->GetNativeView();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->HasCapture());

  gfx::Point tap_point(200, 200);
  EXPECT_FALSE(window->GetBoundsInScreen().Contains(tap_point));

  TestWindowObserver observer(window);
  ui::test::EventGenerator generator(window->GetRootWindow(), tap_point);
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `GestureTapAt()`.
  generator.GestureTapAt(tap_point);
  EXPECT_TRUE(parent_view_->HasFocus());
  EXPECT_TRUE(observer.destroyed());
}

// A press inside a popup that holds capture keeps it open and keeps capture,
// with the root window at a non-zero screen origin.
TEST_F(RenderWidgetHostViewAuraTest, PopupWithCaptureClickInsideStaysOpen) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  aura::Window* window = view_->GetNativeView();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->HasCapture());

  aura::Window* root_window = window->GetRootWindow();
  aura::client::ScreenPositionClient* original_screen_position_client =
      aura::client::GetScreenPositionClient(root_window);
  {
    OffsetScreenPositionClient screen_position_client(root_window,
                                                      gfx::Point(300, 200));
    ASSERT_EQ(gfx::Rect(310, 210, 100, 100), window->GetBoundsInScreen());

    gfx::Point click_point(360, 260);
    TestWindowObserver observer(window);
    ui::test::EventGenerator generator(root_window);
    generator.MoveMouseTo(click_point);
    generator.ClickLeftButton();
    EXPECT_FALSE(observer.destroyed());
    EXPECT_TRUE(window->HasCapture());
  }
  aura::client::SetScreenPositionClient(root_window,
                                        original_screen_position_client);
}
#endif

// Test that select boxes close when their parent window loses focus (e.g. due
// to an alert or system modal dialog).
TEST_F(RenderWidgetHostViewAuraTest, PopupClosesWhenParentLosesFocus) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  aura::test::TestWindowDelegate delegate;
  std::unique_ptr<aura::Window> dialog_window(new aura::Window(&delegate));
  dialog_window->Init(ui::LAYER_TEXTURED);
  aura::client::ParentWindowWithContext(dialog_window.get(), popup_window,
                                        gfx::Rect(),
                                        display::kInvalidDisplayId);
  dialog_window->Show();
  wm::ActivateWindow(dialog_window.get());
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `Focus` below:
  dialog_window->Focus();

  ASSERT_TRUE(wm::IsActiveWindow(dialog_window.get()));
  EXPECT_TRUE(observer.destroyed());
}

#if !BUILDFLAG(IS_FUCHSIA)
// Test that select boxes close when their parent window position changes.
// This test is not relevant for Fuchsia, as the window bounds on Fuchsia does
// not contain an offset.
TEST_F(RenderWidgetHostViewAuraTest, PopupClosesWhenParentMoves) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);
  widget_host_ = nullptr;  // Owned by `view_`.
  view_ = nullptr;         // Self destroying during `SetBounds` below:

  aura::WindowTreeHost* host = parent_view_->GetNativeView()->GetHost();
  gfx::Rect bounds = host->GetBoundsInPixels();
  bounds.Offset(10, 10);
  host->SetBoundsInPixels(bounds);

  EXPECT_TRUE(observer.destroyed());
}
#endif

// A popup may be closed synchronously while InitAsPopup() sets its bounds, e.g.
// because its parent loses focus. It must not be deleted until InitAsPopup()
// returns, or be initialized any further, e.g. shown.
TEST_F(RenderWidgetHostViewAuraTest, PopupClosedWhileSettingBounds) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  FakeRenderWidgetHostViewAura* popup = view_;
  widget_host_ = nullptr;  // Deleted when the popup is closed.
  view_ = nullptr;         // Deleted when InitAsPopup() returns.
  std::optional<TestWindowObserver> observer;
  popup->set_bounds_callback_ = base::BindLambdaForTesting([&]() {
    observer.emplace(popup->GetNativeView());
    parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                  parent_view_->GetNativeView());
    EXPECT_TRUE(popup->destroy_pending());
  });

  popup->SetWidgetType(WidgetType::kPopup);
  popup->InitAsPopup(parent_view_, gfx::Rect(10, 10, 100, 100),
                     gfx::Rect(10, 10, 1, 1));
  EXPECT_TRUE(observer->destroyed());
}

// Verify that a popup view created before InitAsPopup() reports
// IsHTMLFormPopup() based on its widget type and handles a null `window_`
// safely in bounds accessors and mutators.
TEST_F(RenderWidgetHostViewAuraTest, PopupBeforeInitAsPopupHandlesNullWindow) {
  view_->SetWidgetType(WidgetType::kPopup);
  EXPECT_EQ(nullptr, view_->GetNativeView());
  EXPECT_TRUE(view_->IsHTMLFormPopup());
  EXPECT_EQ(gfx::Rect(), view_->GetViewBounds());
  EXPECT_EQ(gfx::Rect(), view_->GetViewBoundsWithoutTransform());
  view_->SetBounds(gfx::Rect(20, 20, 80, 60));
  view_->SetSize(gfx::Size(80, 60));

  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  InitViewForPopup(parent_view_, gfx::Rect(50, 60, 120, 80));
  EXPECT_TRUE(view_->IsHTMLFormPopup());
  EXPECT_EQ(gfx::Rect(50, 60, 120, 80), view_->GetViewBounds());
}

// On platforms that place popups relative to their anchor rect (Wayland), a
// popup below its anchor may be flipped above it. The flip is only allowed
// while the flipped popup stays at or below the line of death, including after
// the popup is resized.
TEST_F(RenderWidgetHostViewAuraTest, PopupAnchorFlipStaysBelowLineOfDeath) {
  parent_view_->SetBounds(gfx::Rect(0, 0, 800, 600));
  render_widget_host_delegate()->set_popup_line_of_death(100);
  view_->SetWidgetType(WidgetType::kPopup);
  const gfx::Rect anchor_rect(50, 300, 200, 20);
  view_->InitAsPopup(parent_view_, gfx::Rect(50, 320, 200, 150), anchor_rect);
  widget_host_->RendererWidgetCreated(/*for_frame_widget=*/false);

  auto adjustment =
      [&]() -> std::optional<ui::OwnedWindowConstraintAdjustment> {
    const ui::OwnedWindowAnchor* anchor =
        view_->GetNativeView()->GetProperty(aura::client::kOwnedWindowAnchor);
    if (!anchor) {
      return std::nullopt;
    }
    EXPECT_EQ(anchor_rect, anchor->anchor_rect);
    return anchor->constraint_adjustment;
  };

  // Flipped above the anchor rect, the popup's top is at 150.
  EXPECT_EQ(gfx::Rect(50, 320, 200, 150), view_->GetViewBounds());
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipY,
            adjustment());

  // Flipped above the anchor rect, the popup's top would be at 50.
  view_->SetBounds(gfx::Rect(50, 320, 200, 250));
  EXPECT_EQ(gfx::Rect(50, 320, 200, 250), view_->GetViewBounds());
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentNone, adjustment());

  view_->SetBounds(gfx::Rect(50, 320, 200, 200));
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentFlipY,
            adjustment());

  view_->SetSize(gfx::Size(200, 250));
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentNone, adjustment());
}

// A popup whose top is above its anchor rect's top but whose bottom extends
// past the anchor (e.g. a color picker placed beside its anchor when space is
// tight) keeps its requested bounds and disables the upward flip.
TEST_F(RenderWidgetHostViewAuraTest, PopupOverlappingAnchorKeepsBounds) {
  parent_view_->SetBounds(gfx::Rect(0, 0, 800, 600));
  render_widget_host_delegate()->set_popup_line_of_death(67);
  view_->SetWidgetType(WidgetType::kPopup);
  const gfx::Rect anchor_rect(15, 75, 50, 27);
  const gfx::Rect popup_bounds(65, 67, 234, 252);
  view_->InitAsPopup(parent_view_, popup_bounds, anchor_rect);
  widget_host_->RendererWidgetCreated(/*for_frame_widget=*/false);

  EXPECT_EQ(popup_bounds, view_->GetViewBounds());
  const ui::OwnedWindowAnchor* anchor =
      view_->GetNativeView()->GetProperty(aura::client::kOwnedWindowAnchor);
  ASSERT_TRUE(anchor);
  EXPECT_EQ(anchor_rect, anchor->anchor_rect);
  EXPECT_EQ(ui::OwnedWindowConstraintAdjustment::kAdjustmentNone,
            anchor->constraint_adjustment);
}

// Verify that Shutdown() on a view whose destruction is already deferred is a
// safe no-op.
TEST_F(RenderWidgetHostViewAuraTest, ShutdownIsNoOpWhenDestroyPending) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  std::optional<input::ScopedInputDispatchPin> pin;
  pin.emplace(view_);

  FakeRenderWidgetHostViewAura* popup = view_;
  TestWindowObserver popup_observer(popup->GetNativeView());
  widget_host_ = nullptr;
  view_ = nullptr;

  popup->DestroyOrDefer();
  ASSERT_TRUE(popup->destroy_pending());
  ASSERT_FALSE(popup_observer.destroyed());

  ShutdownView(popup);
  EXPECT_TRUE(popup->destroy_pending());
  EXPECT_FALSE(popup_observer.destroyed());

  pin.reset();
  EXPECT_TRUE(popup_observer.destroyed());
}

// Verify that DestroyOrDefer() on a pinned popup immediately unlinks it from
// its parent so a new popup can attach before the deferred popup finishes
// teardown.
TEST_F(RenderWidgetHostViewAuraTest, OnDestroyOrDeferUnlinksPinnedPopupChild) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  ASSERT_EQ(view_, popup_child_host_view(parent_view_));
  ASSERT_EQ(parent_view_, popup_parent_host_view(view_));

  std::optional<input::ScopedInputDispatchPin> pin;
  pin.emplace(view_);

  FakeRenderWidgetHostViewAura* popup1 = view_;
  TestWindowObserver popup1_observer(popup1->GetNativeView());
  widget_host_ = nullptr;
  view_ = nullptr;

  popup1->DestroyOrDefer();
  EXPECT_TRUE(popup1->destroy_pending());
  EXPECT_FALSE(popup1_observer.destroyed());
  EXPECT_EQ(nullptr, popup_child_host_view(parent_view_));
  EXPECT_EQ(nullptr, popup_parent_host_view(popup1));

  // A new popup can initialize cleanly on `parent_view_` while `popup1` is
  // still pinned.
  view_ = CreateView();
  widget_host_ = static_cast<MockRenderWidgetHostImpl*>(view_->host());
  InitViewForPopup(parent_view_, gfx::Rect(20, 20, 120, 80));
  EXPECT_EQ(view_, popup_child_host_view(parent_view_));
  EXPECT_EQ(parent_view_, popup_parent_host_view(view_));
  EXPECT_TRUE(view_->IsShowing());

  // Unpinning completes `popup1` teardown without affecting the new popup.
  pin.reset();
  EXPECT_TRUE(popup1_observer.destroyed());
  EXPECT_EQ(view_, popup_child_host_view(parent_view_));
  EXPECT_TRUE(view_->IsShowing());
}

// Verify that DestroyOrDefer() on a pinned parent immediately unlinks its child
// popup so the popup no longer references a dying parent before the pin
// unwinds.
TEST_F(RenderWidgetHostViewAuraTest,
       OnDestroyOrDeferUnlinksPopupFromPinnedParent) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  ASSERT_EQ(view_, popup_child_host_view(parent_view_));
  ASSERT_EQ(parent_view_, popup_parent_host_view(view_));

  std::optional<input::ScopedInputDispatchPin> parent_pin;
  parent_pin.emplace(parent_view_);

  RenderWidgetHostViewAura* parent = parent_view_.ExtractAsDangling();
  TestWindowObserver parent_observer(parent->GetNativeView());
  TestWindowObserver popup_observer(view_->GetNativeView());

  parent->DestroyOrDefer();
  EXPECT_TRUE(parent->destroy_pending());
  EXPECT_FALSE(parent_observer.destroyed());
  EXPECT_EQ(nullptr, popup_child_host_view(parent));
  EXPECT_EQ(nullptr, popup_parent_host_view(view_));

  // Unpinning destroys `parent`'s native window, which also destroys its
  // transient child popup window.
  widget_host_ = nullptr;
  view_ = nullptr;
  parent_pin.reset();
  EXPECT_TRUE(parent_observer.destroyed());
  EXPECT_TRUE(popup_observer.destroyed());
}

// Regression test for crbug.com/575312381: initializing a second popup on the
// same parent shuts down the previous popup child instead of leaving it
// orphaned.
TEST_F(RenderWidgetHostViewAuraTest, InitAsPopupClosesPreviousPopupChild) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  EXPECT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  EXPECT_TRUE(view_->IsHTMLFormPopup());
  EXPECT_TRUE(view_->IsShowing());
  EXPECT_EQ(view_, popup_child_host_view(parent_view_));
  EXPECT_EQ(parent_view_, popup_parent_host_view(view_));

  TestWindowObserver popup1_observer(view_->GetNativeView());
  base::WeakPtr<RenderWidgetHostViewBase> popup1_weak = view_->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> popup1_host_weak =
      widget_host_->GetWeakPtr();

  // Clear fixture pointers to popup 1 before popup 2's InitAsPopup() shuts it
  // down.
  widget_host_ = nullptr;
  view_ = nullptr;

  view_ = CreateView();
  widget_host_ = static_cast<MockRenderWidgetHostImpl*>(view_->host());
  InitViewForPopup(parent_view_, gfx::Rect(50, 60, 120, 80));

  EXPECT_TRUE(popup1_observer.destroyed());
  EXPECT_FALSE(popup1_weak);
  EXPECT_FALSE(popup1_host_weak);
  EXPECT_TRUE(view_->IsHTMLFormPopup());
  EXPECT_TRUE(view_->IsShowing());
  EXPECT_EQ(view_, popup_child_host_view(parent_view_));
  EXPECT_EQ(parent_view_, popup_parent_host_view(view_));
  EXPECT_EQ(gfx::Rect(50, 60, 120, 80), view_->GetViewBounds());
}

// Regression test for crbug.com/575312381: if shutting down the previous popup
// child during InitAsPopup() synchronously destroys the parent view, the new
// popup must bail out and shut itself down cleanly.
TEST_F(RenderWidgetHostViewAuraTest,
       InitAsPopupBailsOutWhenOldChildShutdownDestroysParent) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  aura::Window* popup1_window = view_->GetNativeView();
  ASSERT_TRUE(popup1_window);

  bool destroyed_parent = false;
  WindowDestroyingObserver observer(
      popup1_window, base::BindLambdaForTesting([&]() {
        destroyed_parent = true;
        parent_view_.ExtractAsDangling()->DestroyOrDefer();
      }));

  // Clear fixture pointers to popup 1 before popup 2's InitAsPopup() shuts it
  // down.
  widget_host_ = nullptr;
  view_ = nullptr;

  FakeRenderWidgetHostViewAura* popup2 = CreateView();
  base::WeakPtr<RenderWidgetHostViewBase> popup2_weak = popup2->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> popup2_host_weak =
      popup2->host()->GetWeakPtr();
  popup2->SetWidgetType(WidgetType::kPopup);
  popup2->InitAsPopup(parent_view_, gfx::Rect(20, 20, 100, 100),
                      gfx::Rect(20, 20, 1, 1));

  EXPECT_TRUE(destroyed_parent);
  EXPECT_EQ(nullptr, parent_view_);
  EXPECT_FALSE(popup2_weak);
  EXPECT_FALSE(popup2_host_weak);
}

// Verify that InitAsPopup() bails out and shuts down the new popup cleanly if
// the parent view already has destruction pending.
TEST_F(RenderWidgetHostViewAuraTest,
       InitAsPopupWithDestroyPendingParentBailsOut) {
  std::optional<input::ScopedInputDispatchPin> parent_pin;
  parent_pin.emplace(parent_view_);

  RenderWidgetHostViewAura* parent = parent_view_.ExtractAsDangling();
  parent->DestroyOrDefer();
  ASSERT_TRUE(parent->destroy_pending());

  FakeRenderWidgetHostViewAura* popup = view_;
  base::WeakPtr<RenderWidgetHostViewBase> popup_weak = popup->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> popup_host_weak =
      widget_host_->GetWeakPtr();
  widget_host_ = nullptr;
  view_ = nullptr;

  popup->SetWidgetType(WidgetType::kPopup);
  popup->InitAsPopup(parent, gfx::Rect(10, 10, 100, 100),
                     gfx::Rect(10, 10, 1, 1));

  EXPECT_FALSE(popup_weak);
  EXPECT_FALSE(popup_host_weak);
  EXPECT_EQ(nullptr, popup_child_host_view(parent));

  parent_pin.reset();
}

// Verify that destroying a popup's native aura::Window externally (e.g. when
// the OS or compositor closes the hosting window) shuts down the popup's
// RenderWidgetHostImpl and disconnects its PopupWidgetHost pipe so the
// renderer does not keep the popup open.
TEST_F(RenderWidgetHostViewAuraTest,
       PopupWindowDestroyedShutsDownHostAndDisconnectsPipe) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  mojo::AssociatedRemote<blink::mojom::PopupWidgetHost> popup_host_remote;
  widget_host_->BindPopupWidgetInterface(
      popup_host_remote.BindNewEndpointAndPassDedicatedReceiver());
  bool disconnected = false;
  base::RunLoop disconnect_loop;
  popup_host_remote.set_disconnect_handler(base::BindLambdaForTesting([&]() {
    disconnected = true;
    disconnect_loop.Quit();
  }));

  base::WeakPtr<RenderWidgetHostViewBase> popup_weak = view_->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> popup_host_weak =
      widget_host_->GetWeakPtr();
  aura::Window* popup_window = view_->GetNativeView();
  ASSERT_TRUE(popup_window);

  // Clear fixture pointers before deleting the popup window, which tears down
  // both the view and its host.
  widget_host_ = nullptr;
  view_ = nullptr;
  aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouches(
      popup_window);
  aura::Env::GetInstance()->gesture_recognizer()->CleanupStateForConsumer(
      popup_window);
  delete popup_window;

  disconnect_loop.Run();
  EXPECT_TRUE(disconnected);
  EXPECT_FALSE(popup_weak);
  EXPECT_FALSE(popup_host_weak);
  EXPECT_EQ(nullptr, popup_child_host_view(parent_view_));
}

// Checks that IME-composition-event state is maintained correctly.
TEST_F(RenderWidgetHostViewAuraTest, SetCompositionText) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ActivateViewForTextInputManager(view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::CompositionText composition_text;
  composition_text.text = u"|a|b";

  // Focused segment
  composition_text.ime_text_spans.push_back(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 0, 3,
                      ui::ImeTextSpan::Thickness::kThick,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0x78563412));

  // Non-focused segment, with different background color.
  composition_text.ime_text_spans.push_back(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 3, 4,
                      ui::ImeTextSpan::Thickness::kThin,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0xefcdab90));

  const ui::ImeTextSpans& ime_text_spans = composition_text.ime_text_spans;

  // Caret is at the end. (This emulates Japanese MSIME 2007 and later)
  composition_text.selection = gfx::Range(4);

  view_->SetCompositionText(composition_text);
  EXPECT_TRUE(view_->has_composition_text_);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("SetComposition", GetMessageNames(events));

  MockWidgetInputHandler::DispatchedIMEMessage* ime_message =
      events[0]->ToIME();
  EXPECT_TRUE(ime_message);
  EXPECT_TRUE(ime_message->Matches(
      composition_text.text, ime_text_spans, gfx::Range::InvalidRange(), 4, 4,
      blink::mojom::ImeState::kNone, blink::DOMNodeIdType()));

  view_->ImeCancelComposition();
  EXPECT_FALSE(view_->has_composition_text_);
}

// Checks that we reset has_composition_text_ to false upon when the focused
// node is changed.
TEST_F(RenderWidgetHostViewAuraTest, FocusedNodeChanged) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ActivateViewForTextInputManager(view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::CompositionText composition_text;
  composition_text.text = u"hello";
  view_->SetCompositionText(composition_text);
  EXPECT_TRUE(view_->has_composition_text_);

  view_->FocusedNodeChanged(true, gfx::Rect());
  EXPECT_FALSE(view_->has_composition_text_);
}

// Checks that sequence of IME-composition-event and mouse-event when mouse
// clicking to cancel the composition.
TEST_F(RenderWidgetHostViewAuraTest, FinishCompositionByMouse) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ActivateViewForTextInputManager(view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::CompositionText composition_text;
  composition_text.text = u"|a|b";

  // Focused segment
  composition_text.ime_text_spans.push_back(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 0, 3,
                      ui::ImeTextSpan::Thickness::kThick,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0x78563412));

  // Non-focused segment, with different background color.
  composition_text.ime_text_spans.push_back(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kComposition, 3, 4,
                      ui::ImeTextSpan::Thickness::kThin,
                      ui::ImeTextSpan::UnderlineStyle::kSolid, 0xefcdab90));

  // Caret is at the end. (This emulates Japanese MSIME 2007 and later)
  composition_text.selection = gfx::Range(4);

  view_->SetCompositionText(composition_text);
  EXPECT_TRUE(view_->has_composition_text_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("SetComposition", GetMessageNames(GetAndResetDispatchedMessages()));

  // Simulates the mouse press.
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  view_->OnMouseEvent(&mouse_event);
  base::RunLoop().RunUntilIdle();

  auto events = GetAndResetDispatchedMessages();
  EXPECT_FALSE(view_->has_composition_text_);
  EXPECT_EQ("FinishComposingText MouseDown", GetMessageNames(events));

  MockWidgetInputHandler::DispatchedFinishComposingMessage* ime_message =
      events[0]->ToFinishComposing();
  EXPECT_TRUE(ime_message);
  EXPECT_TRUE(ime_message->keep_selection());
}

// Checks that WasOcculded/Show notifies RenderWidgetHostImpl.
TEST_F(RenderWidgetHostViewAuraTest, WasOccluded) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_FALSE(widget_host_->IsHidden());

  // Verifies WasOccluded sets RenderWidgetHostImpl as hidden and Show resets
  // the state.
  view_->WasOccluded();
  EXPECT_TRUE(widget_host_->IsHidden());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_FALSE(widget_host_->IsHidden());

  // WasOccluded and Show are not in pairs. The last one dictates
  // the final state.
  for (int i = 0; i < 2; ++i) {
    view_->WasOccluded();
    EXPECT_TRUE(widget_host_->IsHidden());
  }
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_FALSE(widget_host_->IsHidden());

  for (int i = 0; i < 4; ++i) {
    view_->ShowWithVisibility(PageVisibilityState::kVisible);
    EXPECT_FALSE(widget_host_->IsHidden());
  }
  view_->WasOccluded();
  EXPECT_TRUE(widget_host_->IsHidden());
}

// Checks that touch-event state is maintained correctly.
TEST_F(RenderWidgetHostViewAuraTest, TouchEventState) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Start with no touch-event handler in the renderer.
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(false), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ui::TouchEvent move(ui::EventType::kTouchMoved, gfx::Point(20, 20),
                      ui::EventTimeForNow(),
                      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ui::TouchEvent release(ui::EventType::kTouchReleased, gfx::Point(20, 20),
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  // The touch events should get forwarded from the view but only the discrete
  // events should make it all the way to the renderer.
  view_->OnTouchEvent(&press);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ(1U, events.size());
  EXPECT_EQ("TouchStart", GetMessageNames(events));
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());

  view_->OnTouchEvent(&move);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());

  view_->OnTouchEvent(&release);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(1U, events.size());
  EXPECT_EQ("TouchEnd", GetMessageNames(events));
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(0U, pointer_state().GetPointerCount());

  // Now install some touch-event handlers and do the same steps. The touch
  // events should now be consumed. However, the touch-event state should be
  // updated as before.
  touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  view_->OnTouchEvent(&press);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(1U, events.size());
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  widget_host_->SetTouchActionFromMain(cc::TouchAction::kAuto);

  view_->OnTouchEvent(&move);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(move.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  view_->OnTouchEvent(&release);
  EXPECT_TRUE(release.synchronous_handling_disabled());
  EXPECT_EQ(0U, pointer_state().GetPointerCount());

  // Now start a touch event, and remove the event-handlers before the release.
  view_->OnTouchEvent(&press);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(3U, events.size());

  touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(false), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  // All outstanding events should have already been sent but no new events
  // should get sent.
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  ui::TouchEvent move2(ui::EventType::kTouchMoved, gfx::Point(20, 20),
                       base::TimeTicks::Now(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  view_->OnTouchEvent(&move2);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());

  ui::TouchEvent release2(ui::EventType::kTouchReleased, gfx::Point(20, 20),
                          base::TimeTicks::Now(),
                          ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  view_->OnTouchEvent(&release2);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(0U, pointer_state().GetPointerCount());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(1U, events.size());
  EXPECT_EQ("TouchEnd", GetMessageNames(events));
}

TEST_F(RenderWidgetHostViewAuraTest,
       KeyEventRoutingWithKeyboardLockActiveForOneKey) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  InitViewForFrame(parent_view_->GetNativeView());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ASSERT_TRUE(
      view_->LockKeyboard(base::flat_set<ui::DomCode>{ui::DomCode::US_A}));

  // This locked key will skip the prehandler and be sent to the input handler.
  ui::KeyEvent key_event1(ui::EventType::kKeyPressed,
                          ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::US_A),
                          ui::DomCode::US_A, ui::EF_NONE);
  view_->OnKeyEvent(&key_event1);
  const input::NativeWebKeyboardEvent* event1 =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_FALSE(event1);
  // Run the runloop to ensure input messages are dispatched.  Otherwise the
  // result of GetAndResetDispatchedMessages() will not be valid.
  base::RunLoop().RunUntilIdle();
  auto events = GetAndResetDispatchedMessages();
  ASSERT_FALSE(events.empty());
  const blink::WebKeyboardEvent* blink_key_event1 =
      static_cast<const blink::WebKeyboardEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  ASSERT_TRUE(blink_key_event1);
  ASSERT_EQ(key_event1.key_code(), blink_key_event1->windows_key_code);
  ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event1.code()),
            blink_key_event1->native_key_code);

  // These keys will pass through the prehandler since they aren't locked.
  std::vector<ui::DomCode> dom_codes = {
      ui::DomCode::US_B,     ui::DomCode::US_Z,  ui::DomCode::TAB,
      ui::DomCode::ALT_LEFT, ui::DomCode::ENTER, ui::DomCode::ESCAPE};
  for (ui::DomCode dom_code : dom_codes) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed,
                           ui::DomCodeToUsLayoutKeyboardCode(dom_code),
                           dom_code, ui::EF_NONE);
    view_->OnKeyEvent(&key_event);
    const input::NativeWebKeyboardEvent* event =
        render_widget_host_delegate()->last_keyboard_event();
    ASSERT_TRUE(event) << "Failed for DomCode: "
                       << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    ASSERT_EQ(key_event.key_code(), event->windows_key_code);
    ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event.code()),
              event->native_key_code);
  }
}

TEST_F(RenderWidgetHostViewAuraTest,
       KeyEventRoutingWithKeyboardLockActiveForEscKey) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  InitViewForFrame(parent_view_->GetNativeView());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ASSERT_TRUE(
      view_->LockKeyboard(base::flat_set<ui::DomCode>{ui::DomCode::ESCAPE}));

  // Although this key was locked, it will still pass through the prehandler as
  // we do not want to prevent ESC from being used to exit fullscreen.
  ui::KeyEvent key_event1(
      ui::EventType::kKeyPressed,
      ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::ESCAPE),
      ui::DomCode::ESCAPE, ui::EF_NONE);
  view_->OnKeyEvent(&key_event1);
  const input::NativeWebKeyboardEvent* event1 =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_TRUE(event1);
  ASSERT_EQ(key_event1.key_code(), event1->windows_key_code);
  ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event1.code()),
            event1->native_key_code);

  // This event will pass through the prehandler since it isn't locked.
  ui::KeyEvent key_event2(ui::EventType::kKeyPressed,
                          ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::US_B),
                          ui::DomCode::US_B, ui::EF_NONE);
  view_->OnKeyEvent(&key_event2);
  const input::NativeWebKeyboardEvent* event2 =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_TRUE(event2);
  ASSERT_EQ(key_event2.key_code(), event2->windows_key_code);
  ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event2.code()),
            event2->native_key_code);
}

TEST_F(RenderWidgetHostViewAuraTest,
       KeyEventRoutingWithKeyboardLockActiveForAllKeys) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  InitViewForFrame(parent_view_->GetNativeView());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ASSERT_TRUE(view_->LockKeyboard(std::nullopt));

  // These keys will skip the prehandler and be sent to the input handler.
  std::vector<ui::DomCode> dom_codes = {ui::DomCode::US_A, ui::DomCode::US_B,
                                        ui::DomCode::TAB, ui::DomCode::ALT_LEFT,
                                        ui::DomCode::ENTER};
  for (ui::DomCode dom_code : dom_codes) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed,
                           ui::DomCodeToUsLayoutKeyboardCode(dom_code),
                           dom_code, ui::EF_NONE);
    view_->OnKeyEvent(&key_event);
    const input::NativeWebKeyboardEvent* event =
        render_widget_host_delegate()->last_keyboard_event();
    ASSERT_FALSE(event) << "Failed for DomCode: "
                        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    // Run the runloop to ensure input messages are dispatched.  Otherwise the
    // result of GetAndResetDispatchedMessages() will not be valid.
    base::RunLoop().RunUntilIdle();
    auto events = GetAndResetDispatchedMessages();
    ASSERT_FALSE(events.empty())
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    const blink::WebKeyboardEvent* blink_key_event =
        static_cast<const blink::WebKeyboardEvent*>(
            &events[0]->ToEvent()->Event()->Event());
    ASSERT_TRUE(blink_key_event)
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    ASSERT_EQ(key_event.key_code(), blink_key_event->windows_key_code);
    ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event.code()),
              blink_key_event->native_key_code);
  }

  // Although this key was locked, it will still pass through the prehandler as
  // we do not want to prevent ESC from being used to exit fullscreen.
  ui::KeyEvent esc_key_event(
      ui::EventType::kKeyPressed,
      ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::ESCAPE),
      ui::DomCode::ESCAPE, ui::EF_NONE);
  view_->OnKeyEvent(&esc_key_event);
  const input::NativeWebKeyboardEvent* esc_event =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_TRUE(esc_event);
  ASSERT_EQ(esc_key_event.key_code(), esc_event->windows_key_code);
  ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(esc_key_event.code()),
            esc_event->native_key_code);
}

TEST_F(RenderWidgetHostViewAuraTest,
       KeyEventRoutingKeyboardLockAndChildPopupWithInputGrab) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));
  ASSERT_NE(nullptr, view_->GetNativeView());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  MockRenderWidgetHostImpl* parent_host =
      static_cast<MockRenderWidgetHostImpl*>(parent_host_);
  // Run the runloop to ensure input messages are dispatched.  Otherwise the
  // result of GetAndResetDispatchedMessages() will not be valid.
  base::RunLoop().RunUntilIdle();
  // A MouseCapture lost message is posted when the child gains focus, clear
  // that message out so we can reliably test the number of messages
  // dispatched later on in the test.
  parent_host->input_handler()->GetAndResetDispatchedMessages();

  // The parent view owns the KeyboardLock for this test.
  ASSERT_TRUE(parent_view_->LockKeyboard(std::nullopt));

  // These keys will not be processed by the parent view but will be handled in
  // the child (popup) view.
  std::vector<ui::DomCode> dom_codes = {
      ui::DomCode::US_A,     ui::DomCode::ENTER, ui::DomCode::TAB,
      ui::DomCode::ALT_LEFT, ui::DomCode::US_Z,  ui::DomCode::ESCAPE};
  for (ui::DomCode dom_code : dom_codes) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed,
                           ui::DomCodeToUsLayoutKeyboardCode(dom_code),
                           dom_code, ui::EF_NONE);
    parent_view_->OnKeyEvent(&key_event);
    const input::NativeWebKeyboardEvent* parent_event =
        delegates_.front()->last_keyboard_event();
    ASSERT_FALSE(parent_event)
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);

    const input::NativeWebKeyboardEvent* child_event =
        render_widget_host_delegate()->last_keyboard_event();
    ASSERT_TRUE(child_event)
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    ASSERT_EQ(key_event.key_code(), child_event->windows_key_code);
    ASSERT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event.code()),
              child_event->native_key_code);
    // Run the runloop to ensure input messages are dispatched.  Otherwise the
    // result of GetAndResetDispatchedMessages() will not be valid.
    base::RunLoop().RunUntilIdle();
    auto parent_events =
        parent_host->input_handler()->GetAndResetDispatchedMessages();
    ASSERT_TRUE(parent_events.empty())
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
    auto child_events = GetAndResetDispatchedMessages();
    ASSERT_FALSE(child_events.empty())
        << "Failed for DomCode: "
        << ui::KeycodeConverter::DomCodeToCodeString(dom_code);
  }
}

TEST_F(RenderWidgetHostViewAuraTest, KeyEventRoutingWithLockKeyboard) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  InitViewForFrame(parent_view_->GetNativeView());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::WindowTreeHost* host = view_->GetNativeView()->GetHost();
  ASSERT_TRUE(host);
  EXPECT_FALSE(view_->IsKeyboardLocked());
  EXPECT_FALSE(host->IsKeyLocked(ui::DomCode::US_A));

  ASSERT_TRUE(
      view_->LockKeyboard(base::flat_set<ui::DomCode>{ui::DomCode::US_A}));
  EXPECT_TRUE(view_->IsKeyboardLocked());
  EXPECT_TRUE(host->IsKeyLocked(ui::DomCode::US_A));
  EXPECT_FALSE(host->IsKeyLocked(ui::DomCode::US_B));

  // Locked key skips the prehandler and is sent to the input handler.
  ui::KeyEvent locked_key_event(
      ui::EventType::kKeyPressed,
      ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::US_A), ui::DomCode::US_A,
      ui::EF_NONE);
  view_->OnKeyEvent(&locked_key_event);
  ASSERT_FALSE(render_widget_host_delegate()->last_keyboard_event());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !widget_host_->input_handler()->dispatched_messages().empty();
  }));
  auto events = GetAndResetDispatchedMessages();
  ASSERT_FALSE(events.empty());
  ASSERT_TRUE(events[0]->ToEvent());
  const blink::WebKeyboardEvent* blink_key_event =
      static_cast<const blink::WebKeyboardEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(locked_key_event.key_code(), blink_key_event->windows_key_code);
  EXPECT_EQ(
      ui::KeycodeConverter::DomCodeToNativeKeycode(locked_key_event.code()),
      blink_key_event->native_key_code);

  // Unlocked key passes through the prehandler.
  ui::KeyEvent unlocked_key_event(
      ui::EventType::kKeyPressed,
      ui::DomCodeToUsLayoutKeyboardCode(ui::DomCode::US_B), ui::DomCode::US_B,
      ui::EF_NONE);
  view_->OnKeyEvent(&unlocked_key_event);
  const input::NativeWebKeyboardEvent* prehandled_event =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_TRUE(prehandled_event);
  EXPECT_EQ(unlocked_key_event.key_code(), prehandled_event->windows_key_code);

  // Unlocking clears both RenderWidgetHostViewEventHandler and WindowTreeHost
  // lock state.
  view_->UnlockKeyboard();
  EXPECT_FALSE(view_->IsKeyboardLocked());
  EXPECT_FALSE(host->IsKeyLocked(ui::DomCode::US_A));
}

TEST_F(RenderWidgetHostViewAuraTest, TimerBasedWheelEventPhaseInfo) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::MouseWheelEvent event(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  EXPECT_TRUE(events[0]->ToEvent());
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  const WebGestureEvent* gesture_event = static_cast<const WebGestureEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollBegin, gesture_event->GetType());
  EXPECT_TRUE(gesture_event->data.scroll_begin.synthetic);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            gesture_event->GetType());
  EXPECT_EQ(0U, gesture_event->data.scroll_update.delta_x);
  EXPECT_EQ(gesture_event->data.scroll_update.delta_y, 5U);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Send a ui::ScrollEvent instead of ui::MouseWheel event, the timer based
  // phase info doesn't differentiate between the two types of events.
  ui::ScrollEvent scroll1(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 2, 0, 2, 2);
  view_->OnScrollEvent(&scroll1);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  base::TimeTicks wheel_event_timestamp = wheel_event->TimeStamp();
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            gesture_event->GetType());
  EXPECT_EQ(0U, gesture_event->data.scroll_update.delta_x);
  EXPECT_EQ(2U, gesture_event->data.scroll_update.delta_y);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Let the MouseWheelPhaseHandler::mouse_wheel_end_dispatch_timer_ fire. A
  // synthetic wheel event with zero deltas and kPhaseEnded will be sent.
  task_environment_.FastForwardBy(base::Milliseconds(100));

  events = GetAndResetDispatchedMessages();
  const WebMouseWheelEvent* wheel_end_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_end_event->phase);
  EXPECT_EQ(0U, wheel_end_event->delta_x);
  EXPECT_EQ(0U, wheel_end_event->delta_y);
  EXPECT_EQ(0U, wheel_end_event->wheel_ticks_x);
  EXPECT_EQ(0U, wheel_end_event->wheel_ticks_y);
  EXPECT_GT(wheel_end_event->TimeStamp(), wheel_event_timestamp);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollEnd, gesture_event->GetType());
  EXPECT_TRUE(gesture_event->data.scroll_end.synthetic);
}

// Tests that latching breaks when the difference between location of the first
// wheel event in the sequence and the location of the current wheel event is
// larger than some maximum threshold.
TEST_F(RenderWidgetHostViewAuraTest, TimerBasedLatchingBreaksWithMouseMove) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the wheel event with different
  // location is sent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::MouseWheelEvent event(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  EXPECT_TRUE(events[0]->ToEvent());
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events = GetAndResetDispatchedMessages();

  // Send the second wheel event with a location within the slop region. The
  // second wheel event will still be part of the current scrolling sequence
  // since the location difference is less than the allowed threshold.
  ui::MouseWheelEvent event2(gfx::Vector2d(0, 5),
                             gfx::Point(2 + kWheelLatchingSlopRegion / 2, 2),
                             gfx::Point(2 + kWheelLatchingSlopRegion / 2, 2),
                             ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
  events = GetAndResetDispatchedMessages();

  // Send the third wheel event with a location outside of the slop region. The
  // third wheel event will break the latching since the location difference is
  // larger than the allowed threshold.
  ui::MouseWheelEvent event3(
      gfx::Vector2d(0, 5), gfx::Point(2 + kWheelLatchingSlopRegion, 2),
      gfx::Point(2 + kWheelLatchingSlopRegion, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event3);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that latching breaks when the current wheel event has different
// modifiers.
TEST_F(RenderWidgetHostViewAuraTest,
       TimerBasedLatchingBreaksWithModifiersChange) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the wheel event with different
  // modifiers is sent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::MouseWheelEvent event(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  EXPECT_TRUE(events[0]->ToEvent());
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events = GetAndResetDispatchedMessages();

  // Send the second wheel event with the same modifiers. The second wheel event
  // will still be part of the current scrolling sequence.
  ui::MouseWheelEvent event2(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                             gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
  events = GetAndResetDispatchedMessages();

  // Send the third wheel event with a ctrl key down. The third wheel event will
  // break the latching since the event modifiers have changed.
  ui::MouseWheelEvent event3(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                             gfx::Point(2, 2), ui::EventTimeForNow(),
                             ui::EF_CONTROL_DOWN, 0);
  view_->OnMouseEvent(&event3);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that latching breaks when the new wheel event goes a different
// direction from previous wheel events and the previous GSU events are not
// consumed.
TEST_F(RenderWidgetHostViewAuraTest,
       TimerBasedLatchingBreaksWithDirectionChange) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the wheel event with different
  // modifiers is sent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::MouseWheelEvent event(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  EXPECT_TRUE(events[0]->ToEvent());
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // ACK the GSU as NOT_CONSUMED.
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  EXPECT_TRUE(events[0]->ToEvent());
  EXPECT_TRUE(events[1]->ToEvent());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // Send the second wheel event with different directions. This wheel event
  // will break the latching since the last GSU was NOT_CONSUMED and the
  // scrolling direction has changed.
  ui::MouseWheelEvent event2(gfx::Vector2d(-5, 0), gfx::Point(2, 2),
                             gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that touchpad scroll latching (a scroll sequence that started with a
// GFC, e.g. on Wayland) breaks when the scroll direction changes and the first
// GSU of the sequence was not consumed.
TEST_F(RenderWidgetHostViewAuraTest,
       TouchpadScrollLatchingBreaksWithDirectionChange) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // The user puts their fingers down.
  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);
  GetAndResetDispatchedMessages();

  // The user scrolls in a direction that nothing can scroll in.
  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // ACK the GSU as NOT_CONSUMED.
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_IN_PROGRESS,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());

  // Continuing in the same direction keeps the latching.
  ui::ScrollEvent scroll1(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll1);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // Reversing the direction without lifting the fingers ends the current
  // sequence and starts a new one.
  ui::ScrollEvent scroll2(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, -5, 0, -5, 2);
  view_->OnScrollEvent(&scroll2);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_IN_PROGRESS,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());
}

// Tests that touchpad scroll latching does not break on a direction change
// when the first GSU of the sequence was consumed.
TEST_F(RenderWidgetHostViewAuraTest,
       TouchpadScrollLatchingKeptWithDirectionChangeAfterConsumedGSU) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);
  GetAndResetDispatchedMessages();

  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // ACK the GSU as CONSUMED.
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  ui::ScrollEvent scroll1(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, -5, 0, -5, 2);
  view_->OnScrollEvent(&scroll1);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
}

// Tests that small secondary-axis scroll deltas (e.g. vertical jitter during a
// large horizontal scroll) do not count as a direction change and do not break
// touchpad scroll latching when the main axis of movement stays the same.
TEST_F(RenderWidgetHostViewAuraTest,
       TouchpadScrollLatchingKeptWithSecondaryAxisJitter) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);
  GetAndResetDispatchedMessages();

  // Start with a horizontal scroll whose first GSU is not consumed.
  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 50, 1, 50, 1, 2);
  view_->OnScrollEvent(&scroll0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // Continue scrolling in the same horizontal direction with opposite vertical
  // jitter. Since the main axis of movement is still +x, latching is kept.
  ui::ScrollEvent scroll1(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 50, -2, 50, -2, 2);
  view_->OnScrollEvent(&scroll1);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // Reversing the main axis (-x) breaks latching even if the secondary axis
  // has the same sign as the initial event.
  ui::ScrollEvent scroll2(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, -50, 1, -50, 1, 2);
  view_->OnScrollEvent(&scroll2);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that when a touchpad scroll initiates a history-swipe overscroll in one
// direction and then reverses direction without lifting the fingers, the
// direction reversal cancels the overscroll rather than initiating a history
// navigation in the other direction.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       TouchpadScrollDirectionChangeCancelsOverscroll) {
  SetUpOverscrollEnvironment();

  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);
  GetAndResetDispatchedMessages();

  // Scroll right past the overscroll start threshold (60 DIPs) to initiate an
  // east history-swipe overscroll.
  ui::ScrollEvent scroll_east(ui::EventType::kScroll, gfx::Point(2, 2),
                              ui::EventTimeForNow(), 0, 70, 0, 70, 0, 2);
  view_->OnScrollEvent(&scroll_east);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  // Reverse direction enough to abort the east overscroll.
  ui::ScrollEvent scroll_west1(ui::EventType::kScroll, gfx::Point(2, 2),
                               ui::EventTimeForNow(), 0, -20, 0, -20, 0, 2);
  view_->OnScrollEvent(&scroll_west1);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  events[2]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("GestureScrollBegin", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Continue scrolling in the reverse direction well past the overscroll
  // threshold. Overscroll in the west direction must not be initiated.
  ui::ScrollEvent scroll_west2(ui::EventType::kScroll, gfx::Point(2, 2),
                               ui::EventTimeForNow(), 0, -100, 0, -100, 0, 2);
  view_->OnScrollEvent(&scroll_west2);
  events = GetAndResetDispatchedMessages();
  ASSERT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());

  // Lifting the fingers ends the sequence without completing any navigation.
  ui::ScrollEvent fling_start(ui::EventType::kScrollFlingStart,
                              gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                              0, 0, 2);
  view_->OnScrollEvent(&fling_start);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());
}

TEST_F(RenderWidgetHostViewAuraTest,
       TimerBasedLatchingBreaksWithAutoscrollStart) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the Autoscroll starts.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::MouseWheelEvent event(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_TRUE(events[0]->ToEvent());
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_TRUE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());
  events = GetAndResetDispatchedMessages();

  // Autoscroll start breaks wheel scroll latching sequence by sending the
  // pending wheel end event, the non-blocking wheel end event will be acked
  // immediately and a GSE will be sent. The next wheel event will start a new
  // scrolling sequence.
  view_->OnAutoscrollStart();
  EXPECT_FALSE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());
  ui::MouseWheelEvent event2(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                             gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&event2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  EXPECT_TRUE(events[0]->ToEvent());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  EXPECT_TRUE(events[2]->ToEvent());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that a gesture fling start with touchpad source resets wheel phase
// state.
TEST_F(RenderWidgetHostViewAuraTest, TouchpadFlingStartResetsWheelPhaseState) {
  // Calling InitAsChild so it will create aura::Window. This will be queried by
  // fling controller to get the root viewport size when it receives GFS.
  InitViewForFrame(nullptr);
  view_->SetSize(gfx::Size(100, 100));
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the touchpad fling start is sent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  // When the user puts their fingers down a GFC is receieved.
  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);

  // Scrolling starts.
  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll0);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  const WebGestureEvent* gesture_event = static_cast<const WebGestureEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollBegin, gesture_event->GetType());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            gesture_event->GetType());
  EXPECT_EQ(0U, gesture_event->data.scroll_update.delta_x);
  EXPECT_EQ(5U, gesture_event->data.scroll_update.delta_y);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Wait for some time and resume scrolling. The second scroll will latch since
  // the user hasn't lifted their fingers, yet.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(200));
  run_loop.Run();
  ui::ScrollEvent scroll1(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 15, 0, 15, 2);
  view_->OnScrollEvent(&scroll1);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(2U, events.size());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseChanged, wheel_event->phase);
  EXPECT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));
  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            gesture_event->GetType());
  EXPECT_EQ(0U, gesture_event->data.scroll_update.delta_x);
  EXPECT_EQ(15U, gesture_event->data.scroll_update.delta_y);

  // A GFS is received showing that the user has lifted their fingers. This will
  // reset the scroll state of the wheel phase handler. The velocity should be
  // big enough to make sure that fling is still active while sending the scroll
  // event.
  ui::ScrollEvent fling_start(ui::EventType::kScrollFlingStart,
                              gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0,
                              1000, 0, 1000, 2);
  view_->OnScrollEvent(&fling_start);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  // A GFS with touchpad source won't get dispatched to the renderer. However,
  // since progressFling is called right away after processing the GFS, it is
  // possible that a progress event is sent if the time delta between GFS
  // timestamp and the time that it gets processed is large enough.
  bool progress_event_sent = events.size();
  if (progress_event_sent)
    EXPECT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));

  // Handling the next ui::EventType::kScroll event will generate a GFC which
  // resets the phase state. The fling controller processes GFC and generates a
  // wheel event with momentum_phase == kPhaseEnded. The mouse wheel created
  // from scroll2 will have phase == kPhaseBegan.
  ui::ScrollEvent scroll2(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 15, 0, 15, 2);
  view_->OnScrollEvent(&scroll2);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->momentum_phase);
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
}

// Tests that the touchpad scroll state in mouse wheel phase handler gets reset
// when a mouse wheel event from an external mouse arrives.
TEST_F(RenderWidgetHostViewAuraTest, MouseWheelScrollingAfterGFCWithoutGFS) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when we are checking for the pending
  // wheel end event after sending ui::MouseWheelEvent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // When the user puts their fingers down a GFC is received. This will change
  // the touchpad scroll state in mouse wheel phase handler to may_begin.
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_STATE_UNKNOWN,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());
  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);
  GetAndResetDispatchedMessages();
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_MAY_BEGIN,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());
  EXPECT_FALSE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());

  // The user lifts their fingers without doing any touchpad scroll
  // (ui::ScrollEevent), the touchpad scroll state must still be may_begin since
  // without touchpad scrolling no GFS is recieved to reset the state.
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_MAY_BEGIN,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());

  // The user starts scrolling by external mouse device.
  ui::MouseWheelEvent wheel(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&wheel);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);

  // After arrival of the mouse wheel event, the touchpad scroll state must get
  // reset and the timer based wheel scroll latching must be active.
  EXPECT_EQ(
      content::TOUCHPAD_SCROLL_STATE_UNKNOWN,
      GetMouseWheelPhaseHandler()->touchpad_scroll_phase_state_for_test());
  EXPECT_TRUE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());
}

TEST_F(RenderWidgetHostViewAuraTest,
       ScrollingWithExternalMouseBreaksTouchpadScrollLatching) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when we are checking for the pending
  // wheel end event after sending ui::MouseWheelEvent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // When the user puts their fingers down a GFC is receieved.
  ui::ScrollEvent fling_cancel(ui::EventType::kScrollFlingCancel,
                               gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
                               0, 0, 2);
  view_->OnScrollEvent(&fling_cancel);

  // Start touchpad scrolling by sending a ui::EventType::kScroll event.
  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll0);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();

  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // The mouse_wheel_phase_handler's timer won't be running during touchpad
  // scroll.
  EXPECT_FALSE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());

  // ACK the GSB and GSU events generated from the first touchpad wheel event.
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  const WebGestureEvent* gesture_event = static_cast<const WebGestureEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollBegin, gesture_event->GetType());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            gesture_event->GetType());
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Start mouse wheel scrolling by sending a ui::EventType::kMousewheel event.
  // This should end the touchpad scrolling sequence and start a new timer-based
  // wheel scrolling sequence.
  ui::MouseWheelEvent wheel(gfx::Vector2d(0, 5), gfx::Point(2, 2),
                            gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&wheel);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd MouseWheel", GetMessageNames(events));
  EXPECT_TRUE(events[0]->ToEvent());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  EXPECT_TRUE(events[2]->ToEvent());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);

  // The mouse_wheel_phase_handler's timer will be running during mouse wheel
  // scroll.
  EXPECT_TRUE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());
}

TEST_F(RenderWidgetHostViewAuraTest,
       GSBWithTouchSourceStopsWheelScrollSequence) {
  // Set the mouse_wheel_phase_handler_ timer timeout to a large value to make
  // sure that the timer is still running when the GSB event with touch source
  // is sent.
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  ui::ScrollEvent scroll0(ui::EventType::kScroll, gfx::Point(2, 2),
                          ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);
  view_->OnScrollEvent(&scroll0);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseBegan, wheel_event->phase);
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin GestureScrollUpdate", GetMessageNames(events));
  const WebGestureEvent* gesture_event = static_cast<const WebGestureEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(0U, gesture_event->data.scroll_update.delta_x);
  EXPECT_EQ(5U, gesture_event->data.scroll_update.delta_y);
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  ui::GestureEventDetails gesture_tap_down_details(
      ui::EventType::kGestureTapDown);
  gesture_tap_down_details.set_is_source_touch_event_set_blocking(true);
  gesture_tap_down_details.set_device_type(
      ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent gesture_tap_down(2, 2, 0, ui::EventTimeForNow(),
                                    gesture_tap_down_details);
  view_->OnGestureEvent(&gesture_tap_down);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();

  ui::GestureEventDetails event_details(ui::EventType::kGestureScrollBegin);
  event_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent scroll_begin(2, 2, 0, ui::EventTimeForNow(), event_details);
  view_->OnGestureEvent(&scroll_begin);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd GestureScrollBegin",
            GetMessageNames(events));
  EXPECT_EQ(3U, events.size());

  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  EXPECT_EQ(0U, wheel_event->delta_x);
  EXPECT_EQ(0U, wheel_event->delta_y);

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollEnd, gesture_event->GetType());
  EXPECT_EQ(blink::WebGestureDevice::kTouchpad, gesture_event->SourceDevice());

  gesture_event = static_cast<const WebGestureEvent*>(
      &events[2]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollBegin, gesture_event->GetType());
  EXPECT_EQ(blink::WebGestureDevice::kTouchscreen,
            gesture_event->SourceDevice());
}

TEST_F(RenderWidgetHostViewAuraTest,
       SyntheticFlingCancelAtTouchpadScrollBegin) {
  ui::ScrollEvent scroll_event(ui::EventType::kScroll, gfx::Point(2, 2),
                               ui::EventTimeForNow(), 0, 0, 5, 0, 5, 2);

  // Send the beginning scroll event. This should generate a synthetic fling
  // cancel to cancel any ongoing flings before the start of this scroll.
  view_->OnScrollEvent(&scroll_event);
  base::RunLoop().RunUntilIdle();
  std::optional<WebGestureEvent> last_gesture =
      widget_host_->GetMockRenderInputRouter()
          ->GetAndResetLastForwardedGestureEvent();
  ASSERT_TRUE(last_gesture);
  EXPECT_EQ(WebInputEvent::Type::kGestureFlingCancel, last_gesture->GetType());

  // Consume the wheel to prevent gesture scrolls from interfering with the
  // rest of the test.
  MockWidgetInputHandler::MessageVector dispatched_events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(dispatched_events));
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  dispatched_events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, dispatched_events.size());

  // Send a scroll update. A synthetic fling cancel has already been sent for
  // this sequence, so we should not generate another.
  view_->OnScrollEvent(&scroll_event);
  base::RunLoop().RunUntilIdle();
  last_gesture = widget_host_->GetMockRenderInputRouter()
                     ->GetAndResetLastForwardedGestureEvent();
  EXPECT_FALSE(last_gesture);

  dispatched_events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(dispatched_events));
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  dispatched_events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, dispatched_events.size());
}

// Checks that touch-event state is maintained correctly for multiple touch
// points.
TEST_F(RenderWidgetHostViewAuraTest, MultiTouchPointsStates) {
  InitViewForFrame(parent_view_->GetNativeView());
  view_->Focus();
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->UseFakeDispatcher();

  ui::TouchEvent press0(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  view_->OnTouchEvent(&press0);
  static_cast<input::InputRouterImpl*>(
      view_->GetFocusedWidget()->input_router())
      ->SetTouchActionFromMain(cc::TouchAction::kAuto);
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("SetFocus TouchStart", GetMessageNames(events));
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  ui::TouchEvent move0(ui::EventType::kTouchMoved, gfx::Point(20, 20),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  view_->OnTouchEvent(&move0);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchMove", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  // For the second touchstart, only the state of the second touch point is
  // StatePressed, the state of the first touch point is StateStationary.
  ui::TouchEvent press1(ui::EventType::kTouchPressed, gfx::Point(10, 10),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 1));

  view_->OnTouchEvent(&press1);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchStart", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(ui::MotionEvent::Action::POINTER_DOWN, pointer_state().GetAction());
  EXPECT_EQ(1, pointer_state().GetActionIndex());
  EXPECT_EQ(2U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  // For the touchmove of second point, the state of the second touch point is
  // StateMoved, the state of the first touch point is StateStationary.
  ui::TouchEvent move1(ui::EventType::kTouchMoved, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 1));

  view_->OnTouchEvent(&move1);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchMove", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(2U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  // For the touchmove of first point, the state of the first touch point is
  // StateMoved, the state of the second touch point is StateStationary.
  ui::TouchEvent move2(ui::EventType::kTouchMoved, gfx::Point(10, 10),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  view_->OnTouchEvent(&move2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchMove", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(2U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  ui::TouchEvent cancel0(ui::EventType::kTouchCancelled, gfx::Point(10, 10),
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  // For the touchcancel, only the state of the current touch point is
  // StateCancelled, the state of the other touch point is StateStationary.
  view_->OnTouchEvent(&cancel0);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchCancel", GetMessageNames(events));
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());

  ui::TouchEvent cancel1(ui::EventType::kTouchCancelled, gfx::Point(30, 30),
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 1));

  view_->OnTouchEvent(&cancel1);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchCancel", GetMessageNames(events));
  EXPECT_EQ(1U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());
  EXPECT_EQ(0U, pointer_state().GetPointerCount());
}

// Checks that touch-events are queued properly when there is a touch-event
// handler on the page.
TEST_F(RenderWidgetHostViewAuraTest, TouchEventSyncAsync) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ui::TouchEvent move(ui::EventType::kTouchMoved, gfx::Point(20, 20),
                      ui::EventTimeForNow(),
                      ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  ui::TouchEvent release(ui::EventType::kTouchReleased, gfx::Point(20, 20),
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  view_->OnTouchEvent(&press);
  EXPECT_TRUE(press.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());

  view_->OnTouchEvent(&move);
  EXPECT_TRUE(move.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());

  // Send the same move event. Since the point hasn't moved, it won't affect the
  // queue. However, the view should consume the event.
  view_->OnTouchEvent(&move);
  EXPECT_TRUE(move.synchronous_handling_disabled());
  EXPECT_EQ(ui::MotionEvent::Action::MOVE, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());

  view_->OnTouchEvent(&release);
  EXPECT_TRUE(release.synchronous_handling_disabled());
  EXPECT_EQ(0U, pointer_state().GetPointerCount());
}

TEST_F(RenderWidgetHostViewAuraTest, CompositorViewportPixelSizeWithScale) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  widget_host_->ClearVisualProperties();

  view_->SetSize(gfx::Size(100, 100));

  // Device pixel size.
  EXPECT_EQ(gfx::Size(100, 100), view_->GetCompositorViewportPixelSize());
  // Update to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Device pixel size.
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.new_size_device_px);
    // Device pixel size.
    EXPECT_EQ(gfx::Size(100, 100),
              visual_properties.compositor_viewport_pixel_rect.size());
  }

  // Get back the UpdateVisualProperties ack.
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(100, 100);
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }
  widget_host_->ClearVisualProperties();

  // Device scale factor changes to 2, so the device pixel sizes should
  // change, while the DIP sizes do not.

  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(2.0f);
  // Device pixel size.
  EXPECT_EQ(gfx::Size(200, 200), view_->GetCompositorViewportPixelSize());
  // Update to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Device pixel size.
    EXPECT_EQ(gfx::Size(200, 200), visual_properties.new_size_device_px);
    // Device pixel size.
    EXPECT_EQ(gfx::Size(200, 200),
              visual_properties.compositor_viewport_pixel_rect.size());
  }

  // Get back the UpdateVisualProperties ack.
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(200, 200);
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }
  widget_host_->ClearVisualProperties();

  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(1.0f);

  // Device pixel size.
  EXPECT_EQ(gfx::Size(100, 100), view_->GetCompositorViewportPixelSize());
  // Update to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // DIP size.
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.new_size_device_px);
    // Device pixel size.
    EXPECT_EQ(gfx::Size(100, 100),
              visual_properties.compositor_viewport_pixel_rect.size());
  }
}

// This test verifies that in AutoResize mode a new
// blink::mojom::Widget::UpdateVisualProperties message is sent when ScreenInfo
// changes and that message contains the latest ScreenInfo.
TEST_F(RenderWidgetHostViewAuraTest, AutoResizeWithScale) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  viz::LocalSurfaceId host_local_surface_id = view_->GetLocalSurfaceId();
  EXPECT_TRUE(host_local_surface_id.is_valid());

  widget_host_->ClearVisualProperties();

  view_->EnableAutoResize(gfx::Size(50, 50), gfx::Size(100, 100));

  // Update to the renderer. It includes the current LocalSurfaceId.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Auto resize parameters that we set above.
    EXPECT_EQ(gfx::Size(50, 50), visual_properties.min_size_for_auto_resize);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.max_size_for_auto_resize);
    // Default DSF is 1.
    EXPECT_EQ(1, visual_properties.screen_infos.current().device_scale_factor);
    // Passed the original LocalSurfaceId.
    EXPECT_TRUE(visual_properties.local_surface_id.has_value());
    EXPECT_EQ(host_local_surface_id,
              visual_properties.local_surface_id.value());
  }

  // Receive a changed LocalSurfaceId from the renderer with a size.
  viz::LocalSurfaceId renderer_local_surface_id(
      host_local_surface_id.parent_sequence_number(),
      host_local_surface_id.child_sequence_number() + 1,
      host_local_surface_id.embed_token());
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(75, 75);
    metadata.local_surface_id = renderer_local_surface_id;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }

  // Changing the device scale factor updates the renderer.
  widget_host_->ClearVisualProperties();
  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(2.0f);

  // Update to the renderer.
  // TODO(samans): There should be only one message in the sink, but some
  // testers are seeing two (crrev.com/c/839580). Investigate why.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Auto resize parameters did not change as they DIP values.
    EXPECT_EQ(gfx::Size(50, 50), visual_properties.min_size_for_auto_resize);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.max_size_for_auto_resize);
    // Updated DSF for the renderer.
    EXPECT_EQ(2, visual_properties.screen_infos.current().device_scale_factor);
    // The LocalSurfaceId has changed to the one from the renderer.
    EXPECT_TRUE(visual_properties.local_surface_id.has_value());
    EXPECT_NE(host_local_surface_id,
              visual_properties.local_surface_id.value());
    EXPECT_NE(renderer_local_surface_id,
              visual_properties.local_surface_id.value());
  }
}

// Verifies that when synchronizing the visual properties after disabling the
// auto resize mode, both the view size and the auto resize state get updated at
// the same time (https://crbug.com/1200601).
TEST_F(RenderWidgetHostViewAuraTest,
       VerifyVisualPropertiesWhenDisablingAutoResize) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  // Enable the auto resize.
  widget_host_->ClearVisualProperties();
  view_->EnableAutoResize(gfx::Size(50, 50), gfx::Size(100, 100));
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());

  widget_host_->ClearVisualProperties();

  // Disable the auto resize and verify the received visual properties.
  const gfx::Size size_after_disabling(200, 200);
  view_->DisableAutoResize(size_after_disabling);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_host_->visual_properties().size());
  const auto& received_property = widget_host_->visual_properties()[0];
  EXPECT_EQ(false, received_property.auto_resize_enabled);
  EXPECT_EQ(size_after_disabling, received_property.new_size_device_px);
}

// This test verifies that in AutoResize mode a new
// blink::mojom::Widget::UpdateVisualProperties message is sent when size
// changes.
TEST_F(RenderWidgetHostViewAuraTest, AutoResizeWithBrowserInitiatedResize) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  viz::LocalSurfaceId host_local_surface_id(view_->GetLocalSurfaceId());
  EXPECT_TRUE(host_local_surface_id.is_valid());

  widget_host_->ClearVisualProperties();
  view_->EnableAutoResize(gfx::Size(50, 50), gfx::Size(100, 100));

  // blink::mojom::Widget::UpdateVisualProperties is sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Auto-resizve limits sent to the renderer.
    EXPECT_EQ(gfx::Size(50, 50), visual_properties.min_size_for_auto_resize);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.max_size_for_auto_resize);
    // The original LocalSurfaceId is sent.
    EXPECT_TRUE(visual_properties.local_surface_id.has_value());
    EXPECT_EQ(host_local_surface_id,
              visual_properties.local_surface_id.value());
  }

  // A size arrives from the renderer with a changed LocalSurfaceId.
  viz::LocalSurfaceId renderer_local_surface_id(
      host_local_surface_id.parent_sequence_number(),
      host_local_surface_id.child_sequence_number() + 1,
      host_local_surface_id.embed_token());
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(75, 75);
    metadata.local_surface_id = renderer_local_surface_id;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }

  // Do a resize in the browser. It does not apply, but VisualProperties are
  // sent. (Why?)
  widget_host_->ClearVisualProperties();
  view_->SetSize(gfx::Size(120, 120));

  // blink::mojom::Widget::UpdateVisualProperties is sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Auto-resizve limits sent to the renderer.
    EXPECT_EQ(gfx::Size(50, 50), visual_properties.min_size_for_auto_resize);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.max_size_for_auto_resize);
    EXPECT_EQ(gfx::Size(120, 120), visual_properties.new_size_device_px);
    EXPECT_EQ(1, visual_properties.screen_infos.current().device_scale_factor);
    // A newly generated LocalSurfaceId is sent.
    EXPECT_TRUE(visual_properties.local_surface_id.has_value());
    EXPECT_NE(host_local_surface_id,
              visual_properties.local_surface_id.value());
    EXPECT_NE(renderer_local_surface_id,
              visual_properties.local_surface_id.value());
  }
}

// This test verifies that in AutoResize mode a child-allocated
// viz::LocalSurfaceId will be properly routed and stored in the parent.
TEST_F(RenderWidgetHostViewAuraTest, ChildAllocationAcceptedInParent) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  viz::LocalSurfaceId local_surface_id1(view_->GetLocalSurfaceId());
  EXPECT_TRUE(local_surface_id1.is_valid());

  widget_host_->SetAutoResize(true, gfx::Size(50, 50), gfx::Size(100, 100));
  viz::ChildLocalSurfaceIdAllocator child_allocator;
  child_allocator.UpdateFromParent(local_surface_id1);
  child_allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id2 =
      child_allocator.GetCurrentLocalSurfaceId();

  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(75, 75);
    metadata.local_surface_id = local_surface_id2;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }

  viz::LocalSurfaceId local_surface_id3(view_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, local_surface_id3);
  EXPECT_EQ(local_surface_id2, local_surface_id3);
}

// This test verifies that if the parent is hidden when the child sends a
// child-allocated viz::LocalSurfaceId, the parent will store it and it will
// not send a blink::mojom::Widget::UpdateVisualProperties back to the child.
TEST_F(RenderWidgetHostViewAuraTest,
       ChildAllocationAcceptedInParentWhileHidden) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  widget_host_->ClearVisualProperties();
  viz::LocalSurfaceId local_surface_id1(view_->GetLocalSurfaceId());
  EXPECT_TRUE(local_surface_id1.is_valid());

  widget_host_->SetAutoResize(true, gfx::Size(50, 50), gfx::Size(100, 100));
  viz::ChildLocalSurfaceIdAllocator child_allocator;
  child_allocator.UpdateFromParent(local_surface_id1);
  child_allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id2 =
      child_allocator.GetCurrentLocalSurfaceId();

  view_->WasOccluded();
  EXPECT_TRUE(widget_host_->IsHidden());

  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(75, 75);
    metadata.local_surface_id = local_surface_id2;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }

  viz::LocalSurfaceId local_surface_id3(view_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, local_surface_id3);
  EXPECT_EQ(local_surface_id2, local_surface_id3);

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_host_->visual_properties().size());
}

// This test verifies that when the child and parent both allocate their own
// viz::LocalSurfaceId the resulting conflict is resolved.
TEST_F(RenderWidgetHostViewAuraTest, ConflictingAllocationsResolve) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  viz::LocalSurfaceId local_surface_id1(view_->GetLocalSurfaceId());
  EXPECT_TRUE(local_surface_id1.is_valid());

  widget_host_->SetAutoResize(true, gfx::Size(50, 50), gfx::Size(100, 100));
  viz::ChildLocalSurfaceIdAllocator child_allocator;
  child_allocator.UpdateFromParent(local_surface_id1);
  child_allocator.GenerateId();
  viz::LocalSurfaceId local_surface_id2 =
      child_allocator.GetCurrentLocalSurfaceId();

  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(75, 75);
    metadata.local_surface_id = local_surface_id2;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }

  // Cause a conflicting viz::LocalSurfaceId allocation
  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(2.0f);
  viz::LocalSurfaceId merged_local_surface_id(view_->GetLocalSurfaceId());
  EXPECT_NE(local_surface_id1, merged_local_surface_id);
  EXPECT_NE(local_surface_id2, merged_local_surface_id);
  EXPECT_GT(merged_local_surface_id.parent_sequence_number(),
            local_surface_id2.parent_sequence_number());
  EXPECT_EQ(merged_local_surface_id.child_sequence_number(),
            local_surface_id2.child_sequence_number());
}

// Checks that WidgetInputHandler::CursorVisibilityChange IPC messages are
// dispatched to the renderer at the correct times.
TEST_F(RenderWidgetHostViewAuraTest, CursorVisibilityChange) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));

  aura::test::TestCursorClient cursor_client(
      parent_view_->GetNativeView()->GetRootWindow());

  cursor_client.AddObserver(view_);

  // Expect a message the first time the cursor is shown.
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  base::RunLoop().RunUntilIdle();
  GetAndResetDispatchedMessages();
  cursor_client.ShowCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("CursorVisibilityChanged",
            GetMessageNames(GetAndResetDispatchedMessages()));

  // No message expected if the renderer already knows the cursor is visible.
  cursor_client.ShowCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // Hiding the cursor should send a message.
  cursor_client.HideCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("CursorVisibilityChanged",
            GetMessageNames(GetAndResetDispatchedMessages()));

  // No message expected if the renderer already knows the cursor is invisible.
  cursor_client.HideCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // No messages should be sent while the view is invisible.
  view_->Hide();
  base::RunLoop().RunUntilIdle();
  GetAndResetDispatchedMessages();
  cursor_client.ShowCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());
  cursor_client.HideCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // Show the view. Since the cursor was invisible when the view was hidden,
  // no message should be sent.
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // No message expected if the renderer already knows the cursor is invisible.
  cursor_client.HideCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // Showing the cursor should send a message.
  cursor_client.ShowCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ("CursorVisibilityChanged",
            GetMessageNames(GetAndResetDispatchedMessages()));

  // No messages should be sent while the view is invisible.
  view_->Hide();
  cursor_client.HideCursor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, GetAndResetDispatchedMessages().size());

  // Show the view. Since the cursor was visible when the view was hidden,
  // a message is expected to be sent.
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  base::RunLoop().RunUntilIdle();
  auto events = GetAndResetDispatchedMessages();
#if BUILDFLAG(IS_CHROMEOS)
  // TODO(crbug.com/40163541): Investigate occasional extra mousemoves in CrOS.
  EXPECT_GE(1u, events.size());
#else
  EXPECT_EQ(1u, events.size());
#endif
  EXPECT_EQ("CursorVisibilityChanged", events[0]->name());

  cursor_client.RemoveObserver(view_);
}

TEST_F(RenderWidgetHostViewAuraTest, UpdateCursorIfOverSelf) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // Note that all coordinates in this test are screen coordinates.
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::test::TestCursorClient cursor_client(
      parent_view_->GetNativeView()->GetRootWindow());

  // Cursor is in the middle of the window.
  cursor_client.reset_calls_to_set_cursor();
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(110, 110));
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());

  // Cursor is near the top of the window.
  cursor_client.reset_calls_to_set_cursor();
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(80, 65));
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());

  // Cursor is near the bottom of the window.
  cursor_client.reset_calls_to_set_cursor();
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(159, 159));
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());

  // Cursor is above the window.
  cursor_client.reset_calls_to_set_cursor();
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(67, 59));
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());

  // Cursor is below the window.
  cursor_client.reset_calls_to_set_cursor();
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(161, 161));
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());
}

TEST_F(RenderWidgetHostViewAuraTest, UpdateCursorWhenCapturedOutsideWindow) {
  base::test::ScopedFeatureList scoped_feature_list(
      input::features::kCustomCursorViewportContainment);
  class ScopedTestDragDropClient : public aura::client::DragDropClient {
   public:
    explicit ScopedTestDragDropClient(aura::Window* root_window)
        : root_window_(root_window) {
      aura::client::SetDragDropClient(root_window_, this);
    }
    ~ScopedTestDragDropClient() override {
      aura::client::SetDragDropClient(root_window_, nullptr);
    }

    ui::mojom::DragOperation StartDragAndDrop(
        std::unique_ptr<ui::OSExchangeData> data,
        aura::Window* root_window,
        aura::Window* source_window,
        const gfx::Point& screen_location,
        int allowed_operations,
        ui::mojom::DragEventSource source) override {
      return ui::mojom::DragOperation::kNone;
    }
#if BUILDFLAG(IS_LINUX)
    void UpdateDragImage(const gfx::ImageSkia& image,
                         const gfx::Vector2d& offset) override {}
#endif
    void DragCancel() override {}
    bool IsDragDropInProgress() override { return in_progress_; }
    void AddObserver(aura::client::DragDropClientObserver* observer) override {}
    void RemoveObserver(
        aura::client::DragDropClientObserver* observer) override {}

    void set_in_progress(bool in_progress) { in_progress_ = in_progress; }

   private:
    raw_ptr<aura::Window> root_window_;
    bool in_progress_ = false;
  };

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->set_use_real_should_skip_cursor_update(true);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  aura::test::TestCursorClient cursor_client(root_window);
  ScopedTestDragDropClient drag_drop_client(root_window);

  // Move pointer outside both `view_` and `root_window` while `view_` holds
  // mouse capture: cursor updates must still apply so custom cursors can be
  // replaced with the default pointer during a drag.
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(-50, -50));
  view_->GetNativeView()->SetCapture();
  ASSERT_TRUE(view_->GetNativeView()->HasCapture());

  cursor_client.reset_calls_to_set_cursor();
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());

  // During an active HTML5 drag-and-drop session, `DragDropClient` owns the
  // cursor, so `UpdateCursorIfOverSelf()` must not overwrite it outside
  // `view_`.
  drag_drop_client.set_in_progress(true);
  cursor_client.reset_calls_to_set_cursor();
  view_->UpdateCursorIfOverSelf();
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());

  view_->GetNativeView()->ReleaseCapture();
}

TEST_F(RenderWidgetHostViewAuraTest,
       CustomCursorSizeChangeRefreshesContainment) {
  base::test::ScopedFeatureList scoped_feature_list(
      input::features::kCustomCursorViewportContainment);
  class CustomSizeCursorClient : public RecordingCursorClient {
   public:
    explicit CustomSizeCursorClient(aura::Window* root_window)
        : RecordingCursorClient(root_window) {}

    void SetCustomCursorSize(std::optional<int> custom_cursor_size) override {
      custom_cursor_size_ = custom_cursor_size;
      for (auto& observer : size_observers_) {
        observer.OnCustomCursorSizeChanged(custom_cursor_size_);
      }
    }

    std::optional<int> GetCustomCursorSize() const override {
      return custom_cursor_size_;
    }

    void AddObserver(aura::client::CursorClientObserver* observer) override {
      RecordingCursorClient::AddObserver(observer);
      size_observers_.AddObserver(observer);
    }

    void RemoveObserver(aura::client::CursorClientObserver* observer) override {
      size_observers_.RemoveObserver(observer);
      RecordingCursorClient::RemoveObserver(observer);
    }

   private:
    std::optional<int> custom_cursor_size_;
    base::ObserverList<aura::client::CursorClientObserver>::Unchecked
        size_observers_;
  };

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  CustomSizeCursorClient cursor_client(root_window);
  cursor_client.AddObserver(view_);
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(40, 40));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(40, 40);
  bitmap.eraseColor(SK_ColorRED);
  const ui::Cursor custom_cursor =
      ui::Cursor::NewCustom(std::move(bitmap), gfx::Point(20, 20), 1.0f);

  // At (40, 40) with default cursor size, the 40x40 cursor covers [20, 60]^2
  // and fits inside the 200x200 viewport.
  view_->GetCursorManager()->UpdateCursorPosition(gfx::PointF(40, 40));
  view_->UpdateCursor(custom_cursor);
  EXPECT_EQ(ui::mojom::CursorType::kCustom,
            view_->GetCursorManager()->GetLastSetCursorTypeForTesting());
  EXPECT_EQ(ui::mojom::CursorType::kCustom, cursor_client.GetCursor().type());

  // Scaling custom cursor height to 100 DIPs makes it 100x100 with hotspot
  // (50, 50), so at (40, 40) it extends past (0, 0) and falls back to kPointer.
  cursor_client.SetCustomCursorSize(100);
  EXPECT_EQ(ui::mojom::CursorType::kPointer,
            view_->GetCursorManager()->GetLastSetCursorTypeForTesting());
  EXPECT_EQ(ui::mojom::CursorType::kPointer, cursor_client.GetCursor().type());

  // Restoring default cursor size restores the custom cursor.
  cursor_client.SetCustomCursorSize(std::nullopt);
  EXPECT_EQ(ui::mojom::CursorType::kCustom,
            view_->GetCursorManager()->GetLastSetCursorTypeForTesting());
  EXPECT_EQ(ui::mojom::CursorType::kCustom, cursor_client.GetCursor().type());

  cursor_client.RemoveObserver(view_);
}

// A cursor update from the renderer is displayed while the pointer is over the
// unbounded surface spawned by the view, even though the surface lies outside
// the view's bounds, and the surface window hands out the view's cursor.
TEST_F(RenderWidgetHostViewAuraTest, UpdateCursorOverUnboundedSurface) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(blink::features::kUnboundedElement);

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // Note that all coordinates in this test are screen coordinates.
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  RecordingCursorClient cursor_client(root_window);

  // Place the surface entirely outside the view.
  constexpr gfx::Rect kSurfaceBounds(200, 200, 50, 50);
  constexpr gfx::Point kPointOverSurface(220, 220);
  view_->unbounded_surface_controller().Create(kSurfaceBounds, nullptr);
  UnboundedSurfaceWindow* surface =
      view_->unbounded_surface_controller().GetWindow();
  ASSERT_TRUE(surface);
  aura::Window* surface_window = surface->GetNativeWindow();
  ASSERT_TRUE(surface_window);
  ASSERT_EQ(root_window, surface_window->GetRootWindow());
  ASSERT_EQ(kSurfaceBounds, surface_window->GetBoundsInScreen());

  // Pointer over the view itself still works while the surface is open.
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(110, 110));
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kIBeam));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kIBeam, cursor_client.GetCursor().type());

  // Pointer over the surface: the cursor is displayed.
  aura::Env::GetInstance()->SetLastMouseLocation(kPointOverSurface);
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kHand, cursor_client.GetCursor().type());

  // The surface window reports the view's cursor, which is what
  // wm::CompoundEventFilter shows when the pointer enters or moves over it.
  EXPECT_EQ(ui::mojom::CursorType::kHand,
            surface_window->delegate()->GetCursor(gfx::Point()).type());

  // A loading page shows the pointer instead, as over the view itself, and
  // restores the renderer cursor once loading completes.
  cursor_client.reset_calls_to_set_cursor();
  view_->SetIsLoading(true);
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kPointer, cursor_client.GetCursor().type());
  cursor_client.reset_calls_to_set_cursor();
  view_->SetIsLoading(false);
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kHand, cursor_client.GetCursor().type());

  // When the cursor is hidden (kNone), loading does not replace it with the
  // pointer cursor over the surface.
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kNone));
  EXPECT_EQ(ui::mojom::CursorType::kNone, cursor_client.GetCursor().type());
  view_->SetIsLoading(true);
  EXPECT_EQ(ui::mojom::CursorType::kNone, cursor_client.GetCursor().type());
  view_->SetIsLoading(false);

  // Pointer outside both the view and the surface: no update.
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(300, 300));
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kIBeam));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());

  // The surface hides the cursor while the pointer is locked.
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  ASSERT_TRUE(view_->IsPointerLocked());
  EXPECT_EQ(ui::mojom::CursorType::kNone,
            surface_window->delegate()->GetCursor(gfx::Point()).type());
  view_->UnlockPointer();
  EXPECT_EQ(ui::mojom::CursorType::kIBeam,
            surface_window->delegate()->GetCursor(gfx::Point()).type());

  // Dismissing the surface stops cursor updates over its former bounds.
  // Destruction of the surface is deferred to a posted task, and the surface
  // keeps showing the cursor until then.
  surface->Dismiss();
  aura::Env::GetInstance()->SetLastMouseLocation(kPointOverSurface);
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !view_->unbounded_surface_controller().HasActiveSurface();
  }));
  ASSERT_FALSE(view_->unbounded_surface_controller().GetWindow());
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());
}

// Same as above with the surface in its own root window, as on desktop Aura
// where the surface is a top-level window: the pointer is hit-tested in the
// surface's root, and the view's root cursor client still shows the cursor.
TEST_F(RenderWidgetHostViewAuraTest,
       UpdateCursorOverUnboundedSurfaceInSeparateRoot) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(blink::features::kUnboundedElement);

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // Note that all coordinates in this test are screen coordinates.
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  RecordingCursorClient cursor_client(root_window);

  // A second host, standing in for the top-level window that desktop Aura
  // creates for the surface, placed at a non-zero screen origin so screen-to-
  // root coordinate conversion is exercised.
  constexpr gfx::Point kSurfaceRootOrigin(400, 20);
  std::unique_ptr<aura::TestScreen> surface_screen =
      base::WrapUnique(aura::TestScreen::Create(gfx::Size(800, 600)));
  aura::WindowTreeHost* surface_host =
      surface_screen->CreateHostForPrimaryDisplay();
  surface_host->SetBoundsInPixels(gfx::Rect(kSurfaceRootOrigin, {200, 200}));
  aura::Window* surface_root = surface_host->window();
  OffsetScreenPositionClient surface_screen_position_client(surface_root,
                                                            kSurfaceRootOrigin);

  // Parent the surface into the second host. The surface is created with the
  // view's root as context, so swap that root's parenting client temporarily.
  aura::client::WindowParentingClient* original_parenting_client =
      aura::client::GetWindowParentingClient(root_window);
  constexpr gfx::Rect kSurfaceBounds(450, 50, 50, 50);
  {
    aura::test::TestWindowParentingClient parenting_client(root_window);
    parenting_client.set_default_parent(surface_root);
    view_->unbounded_surface_controller().Create(kSurfaceBounds, nullptr);
  }
  aura::client::SetWindowParentingClient(root_window,
                                         original_parenting_client);

  UnboundedSurfaceWindow* surface =
      view_->unbounded_surface_controller().GetWindow();
  ASSERT_TRUE(surface);
  aura::Window* surface_window = surface->GetNativeWindow();
  ASSERT_TRUE(surface_window);
  ASSERT_EQ(surface_root, surface_window->GetRootWindow());
  ASSERT_NE(root_window, surface_root);
  const gfx::Rect surface_bounds = surface_window->GetBoundsInScreen();
  const gfx::Rect surface_root_bounds = surface_root->GetBoundsInScreen();
  ASSERT_EQ(kSurfaceRootOrigin, surface_root_bounds.origin());
  ASSERT_EQ(kSurfaceBounds, surface_bounds);
  ASSERT_TRUE(surface_root_bounds.Contains(surface_bounds));
  const gfx::Point point_over_surface = surface_bounds.CenterPoint();
  const gfx::Point point_beside_surface =
      surface_root_bounds.origin() + gfx::Vector2d(10, 10);
  ASSERT_FALSE(surface_bounds.Contains(point_beside_surface));

  // Pointer over the surface in the other root: the cursor is displayed
  // through the view's root cursor client.
  aura::Env::GetInstance()->SetLastMouseLocation(point_over_surface);
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kHand, cursor_client.GetCursor().type());

  // Pointer in the other root but outside the surface: no update.
  aura::Env::GetInstance()->SetLastMouseLocation(point_beside_surface);
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kIBeam));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());

  // Pointer over the view itself still works.
  aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point(110, 110));
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kIBeam));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());

  // The host tearing down the surface's window, before the surface has been
  // removed from the view, leaves a surface without a native window. Cursor
  // updates over its former bounds are dropped rather than crashing.
  aura::Env::GetInstance()->SetLastMouseLocation(point_over_surface);
  delete surface_window;
  ASSERT_TRUE(view_->unbounded_surface_controller().HasActiveSurface());
  ASSERT_FALSE(surface->GetNativeWindow());
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !view_->unbounded_surface_controller().HasActiveSurface();
  }));
}

namespace {

// Delegating display::Screen that lets tests control which Aura window the OS
// reports as being under the cursor for ShouldSkipCursorUpdate().
class ScopedCursorTestScreen : public display::Screen {
 public:
  ScopedCursorTestScreen() : original_screen_(display::Screen::Get()) {
    set_shutdown(true);
    display::Screen::SetScreenInstance(this);
  }
  ScopedCursorTestScreen(const ScopedCursorTestScreen&) = delete;
  ScopedCursorTestScreen& operator=(const ScopedCursorTestScreen&) = delete;
  ~ScopedCursorTestScreen() override {
    display::Screen::SetScreenInstance(nullptr);
    display::Screen::SetScreenInstance(original_screen_);
  }

  void set_window_under_cursor(aura::Window* window) {
    window_under_cursor_ = window;
  }

  // display::Screen:
  gfx::Point GetCursorScreenPoint() override {
    return original_screen_->GetCursorScreenPoint();
  }
  bool IsWindowUnderCursor(gfx::NativeWindow window) override {
    return window_under_cursor_ && window &&
           window_under_cursor_->GetRootWindow() == window->GetRootWindow();
  }
  gfx::NativeWindow GetWindowAtScreenPoint(const gfx::Point&) override {
    return window_under_cursor_;
  }
  gfx::NativeWindow GetLocalProcessWindowAtPoint(
      const gfx::Point& point,
      const std::set<gfx::NativeWindow>& ignore) override {
    return original_screen_->GetLocalProcessWindowAtPoint(point, ignore);
  }
  int GetNumDisplays() const override {
    return original_screen_->GetNumDisplays();
  }
  const std::vector<display::Display>& GetAllDisplays() const override {
    return original_screen_->GetAllDisplays();
  }
  display::Display GetDisplayNearestWindow(
      gfx::NativeWindow window) const override {
    return original_screen_->GetDisplayNearestWindow(window);
  }
  display::Display GetDisplayNearestPoint(
      const gfx::Point& point) const override {
    return original_screen_->GetDisplayNearestPoint(point);
  }
  display::Display GetDisplayMatching(
      const gfx::Rect& match_rect) const override {
    return original_screen_->GetDisplayMatching(match_rect);
  }
  display::Display GetPrimaryDisplay() const override {
    return original_screen_->GetPrimaryDisplay();
  }
  void AddObserver(display::DisplayObserver* observer) override {
    original_screen_->AddObserver(observer);
  }
  void RemoveObserver(display::DisplayObserver* observer) override {
    original_screen_->RemoveObserver(observer);
  }

 private:
  raw_ptr<display::Screen> original_screen_;
  raw_ptr<aura::Window> window_under_cursor_ = nullptr;
};

}  // namespace

// RenderWidgetHostViewAura::ShouldSkipCursorUpdate() permits cursor updates
// when the OS window under the cursor is either the view's root window or its
// unbounded surface's root window, and skips updates when the cursor is over
// no window or an unrelated root window.
TEST_F(RenderWidgetHostViewAuraTest,
       ShouldSkipCursorUpdateWithUnboundedSurface) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(blink::features::kUnboundedElement);

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->set_use_real_should_skip_cursor_update(true);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  RecordingCursorClient cursor_client(root_window);

  std::unique_ptr<aura::TestScreen> surface_screen =
      base::WrapUnique(aura::TestScreen::Create(gfx::Size(800, 600)));
  aura::WindowTreeHost* surface_host =
      surface_screen->CreateHostForPrimaryDisplay();
  aura::Window* surface_root = surface_host->window();
  wm::DefaultScreenPositionClient surface_screen_position_client(surface_root);

  std::unique_ptr<aura::TestScreen> unrelated_screen =
      base::WrapUnique(aura::TestScreen::Create(gfx::Size(800, 600)));
  aura::WindowTreeHost* unrelated_host =
      unrelated_screen->CreateHostForPrimaryDisplay();
  aura::Window* unrelated_root = unrelated_host->window();

  aura::client::WindowParentingClient* original_parenting_client =
      aura::client::GetWindowParentingClient(root_window);
  constexpr gfx::Rect kSurfaceBounds(200, 200, 50, 50);
  {
    aura::test::TestWindowParentingClient parenting_client(root_window);
    parenting_client.set_default_parent(surface_root);
    view_->unbounded_surface_controller().Create(kSurfaceBounds, nullptr);
  }
  aura::client::SetWindowParentingClient(root_window,
                                         original_parenting_client);

  UnboundedSurfaceWindow* surface =
      view_->unbounded_surface_controller().GetWindow();
  ASSERT_TRUE(surface);
  aura::Window* surface_window = surface->GetNativeWindow();
  ASSERT_TRUE(surface_window);
  const gfx::Point point_over_surface =
      surface_window->GetBoundsInScreen().CenterPoint();

  ScopedCursorTestScreen test_screen;

  // When no window or an unrelated root window is under the OS cursor, cursor
  // updates are skipped on desktop Aura.
  aura::Env::GetInstance()->SetLastMouseLocation(point_over_surface);
  test_screen.set_window_under_cursor(nullptr);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(view_->ShouldSkipCursorUpdate());
#else
  EXPECT_TRUE(view_->ShouldSkipCursorUpdate());
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());
#endif

  test_screen.set_window_under_cursor(unrelated_root);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(view_->ShouldSkipCursorUpdate());
#else
  EXPECT_TRUE(view_->ShouldSkipCursorUpdate());
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(0, cursor_client.calls_to_set_cursor());
#endif

  // When the view's own root window is under the OS cursor, updates proceed.
  test_screen.set_window_under_cursor(view_->GetNativeView());
  EXPECT_FALSE(view_->ShouldSkipCursorUpdate());

  // When the surface's root window is under the OS cursor, updates proceed and
  // reach the cursor client.
  test_screen.set_window_under_cursor(surface_window);
  EXPECT_FALSE(view_->ShouldSkipCursorUpdate());
  cursor_client.reset_calls_to_set_cursor();
  view_->DisplayCursor(ui::Cursor(ui::mojom::CursorType::kHand));
  EXPECT_EQ(1, cursor_client.calls_to_set_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kHand, cursor_client.GetCursor().type());

  // Once the surface window is destroyed, `surface_root` is no longer accepted.
  test_screen.set_window_under_cursor(surface_root);
  delete surface_window;
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(view_->ShouldSkipCursorUpdate());
#else
  EXPECT_TRUE(view_->ShouldSkipCursorUpdate());
#endif
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !view_->unbounded_surface_controller().HasActiveSurface();
  }));
}

TEST_F(RenderWidgetHostViewAuraTest,
       UnboundedSurfaceShadowElevationFollowsFeatureFlag) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetBounds(gfx::Rect(60, 60, 100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  constexpr gfx::Rect kSurfaceBounds(200, 200, 50, 50);
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {blink::features::kUnboundedElement},
        {features::kOmitNativeFrameOnShadowlessMenus});
    view_->unbounded_surface_controller().Create(kSurfaceBounds, nullptr);
    UnboundedSurfaceWindow* surface =
        view_->unbounded_surface_controller().GetWindow();
    ASSERT_TRUE(surface);
    EXPECT_TRUE(surface->GetNativeWindow()->GetProperty(
        aura::client::kAnimationsDisabledKey));
    EXPECT_EQ(wm::kShadowElevationDefault,
              surface->GetNativeWindow()->GetProperty(wm::kShadowElevationKey));
    surface->Dismiss();
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !view_->unbounded_surface_controller().HasActiveSurface();
    }));
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {blink::features::kUnboundedElement,
         features::kOmitNativeFrameOnShadowlessMenus},
        {});
    view_->unbounded_surface_controller().Create(kSurfaceBounds, nullptr);
    UnboundedSurfaceWindow* surface =
        view_->unbounded_surface_controller().GetWindow();
    ASSERT_TRUE(surface);
    EXPECT_EQ(wm::kShadowElevationNone,
              surface->GetNativeWindow()->GetProperty(wm::kShadowElevationKey));
  }
}

TEST_F(RenderWidgetHostViewAuraTest, ZeroSizeStillGetsLocalSurfaceId) {
  parent_local_surface_id_allocator_.GenerateId();

  InitViewForFrame(nullptr);
  ASSERT_EQ(1u, widget_host_->visual_properties().size());

  // Set an empty size.
  ParentHostView(view_, parent_view_);
  // It's set on the layer.
  ui::Layer* parent_layer = view_->GetNativeView()->layer();
  EXPECT_EQ(gfx::Rect(), parent_layer->bounds());

  // Update to the renderer.
  base::RunLoop().RunUntilIdle();

  // The renderer received the update with a new surface LocalSurfaceId.
  ASSERT_EQ(2u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    // Empty size is sent.
    EXPECT_EQ(gfx::Size(), visual_properties.new_size_device_px);
    // A LocalSurfaceId is sent too.
    ASSERT_TRUE(visual_properties.local_surface_id.has_value());
    EXPECT_TRUE(visual_properties.local_surface_id->is_valid());
  }
}

TEST_F(RenderWidgetHostViewAuraTest, BackgroundColorMatchesCompositorFrame) {
  gfx::Size frame_size(100, 100);
  parent_local_surface_id_allocator_.GenerateId();

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(frame_size);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  cc::RenderFrameMetadata metadata;
  metadata.root_background_color = SkColors::kRed;
  view_->SetRenderFrameMetadata(metadata);
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  auto* parent_layer = view_->GetNativeView()->layer()->AsSurface();

  EXPECT_EQ(gfx::Rect(0, 0, 100, 100), parent_layer->bounds());
  EXPECT_EQ(SkColors::kRed, parent_layer->GetFallbackBackgroundColor());
}

// Tests background setting priority.
TEST_F(RenderWidgetHostViewAuraTest, BackgroundColorOrder) {
  // If the default background color is not available, then use the theme
  // background color.
  InitViewForFrame(nullptr);
  view_->SetBackgroundColor(SK_ColorBLUE);
  ASSERT_TRUE(view_->GetBackgroundColor());
  EXPECT_EQ(static_cast<unsigned>(SK_ColorBLUE), *view_->GetBackgroundColor());

  // If the content background color is available, ignore the default background
  // color setting.
  cc::RenderFrameMetadata metadata;
  metadata.root_background_color = SkColors::kWhite;
  view_->SetRenderFrameMetadata(metadata);
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  ASSERT_TRUE(view_->GetBackgroundColor());
  EXPECT_EQ(static_cast<unsigned>(SK_ColorWHITE), *view_->GetBackgroundColor());

  view_->SetBackgroundColor(SK_ColorRED);
  ASSERT_TRUE(view_->GetBackgroundColor());
  EXPECT_EQ(static_cast<unsigned>(SK_ColorWHITE), *view_->GetBackgroundColor());
}

TEST_F(RenderWidgetHostViewAuraTest, Resize) {
  constexpr gfx::Size size1(100, 100);
  constexpr gfx::Size size2(200, 200);

  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(view_->GetNativeView(), root_window,
                                        gfx::Rect(size1),
                                        display::kInvalidDisplayId);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->SetSize(size1);
  EXPECT_EQ(size1.ToString(), view_->GetRequestedRendererSize().ToString());
  EXPECT_TRUE(widget_host_->visual_properties_ack_pending_for_testing());

  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = size1;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
    EXPECT_FALSE(widget_host_->visual_properties_ack_pending_for_testing());
  }
  widget_host_->ClearVisualProperties();

  // Resize the renderer. This should produce an UpdateVisualProperties IPC.
  view_->SetSize(size2);
  EXPECT_EQ(size2.ToString(), view_->GetRequestedRendererSize().ToString());
  EXPECT_TRUE(widget_host_->visual_properties_ack_pending_for_testing());
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  EXPECT_EQ(size2, widget_host_->visual_properties().at(0).new_size_device_px);
  // Render should send back RenderFrameMetadata with new size.
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = size2;
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
    EXPECT_FALSE(widget_host_->visual_properties_ack_pending_for_testing());
  }
  widget_host_->ClearVisualProperties();

  // Calling SetSize() with the current size should be a no-op.
  view_->SetSize(size2);
  EXPECT_FALSE(widget_host_->visual_properties_ack_pending_for_testing());
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(0u, widget_host_->visual_properties().size());
}

// This test verifies that the primary SurfaceId is populated on resize.
TEST_F(RenderWidgetHostViewAuraTest, SurfaceChanges) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  ASSERT_TRUE(view_->delegated_frame_host_);

  view_->SetSize(gfx::Size(300, 300));
  ASSERT_TRUE(view_->HasPrimarySurface());
  EXPECT_EQ(gfx::Size(300, 300), view_->window_->layer()->size());
  EXPECT_EQ(gfx::Size(300, 300),
            view_->delegated_frame_host_->CurrentFrameSizeInDipForTesting());
}

// This test verifies that the primary SurfaceId is updated on device scale
// factor changes.
TEST_F(RenderWidgetHostViewAuraTest, DeviceScaleFactorChanges) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(300, 300));
  ASSERT_TRUE(view_->HasPrimarySurface());
  EXPECT_EQ(gfx::Size(300, 300), view_->window_->layer()->size());
  viz::SurfaceId initial_surface_id =
      *view_->window_->layer()->AsSurface()->GetSurfaceId();
  EXPECT_EQ(
      nullptr,
      view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback());

  // Resizing should update the primary SurfaceId.
  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(2.0f);
  viz::SurfaceId new_surface_id =
      *view_->window_->layer()->AsSurface()->GetSurfaceId();
  EXPECT_NE(new_surface_id, initial_surface_id);
  EXPECT_EQ(gfx::Size(300, 300), view_->window_->layer()->bounds().size());
}

// This test verifies that frame eviction plays well with surface
// synchronization.
TEST_F(RenderWidgetHostViewAuraTest, DiscardDelegatedFrames) {
  // Make sure |parent_view_| is evicted to avoid interfering with the code
  // below.
  parent_view_->Hide();
  auto* dfh = parent_view_->delegated_frame_host_.get();
  static_cast<viz::FrameEvictorClient*>(dfh)->EvictDelegatedFrame(
      dfh->GetFrameEvictorForTesting()->CollectSurfaceIdsForEviction());

  size_t max_renderer_frames =
      FrameEvictionManager::GetInstance()->GetMaxNumberOfSavedFrames();
  ASSERT_LE(2u, max_renderer_frames);
  size_t renderer_count = max_renderer_frames + 1;
  gfx::Rect view_rect(100, 100);

  std::vector<RenderWidgetHostImpl*> hosts(renderer_count);
  std::vector<FakeRenderWidgetHostViewAura*> views(renderer_count);

  // Create a bunch of renderers.
  for (size_t i = 0; i < renderer_count; ++i) {
    int32_t routing_id = process_host_->GetNextRoutingID();
    delegates_.push_back(base::WrapUnique(new MockRenderWidgetHostDelegate));
    hosts[i] = MockRenderWidgetHostImpl::Create(
        GetFrameTree(), delegates_.back().get(),
        site_instance_group_->GetSafeRef(), routing_id, /*hidden = */ false);
    delegates_.back()->set_widget_host(hosts[i]);

    views[i] = new FakeRenderWidgetHostViewAura(hosts[i]);
    // Prevent frames from being skipped due to resize, this test does not
    // run a UI compositor so the DelegatedFrameHost doesn't get the chance
    // to release its resize lock once it receives a frame of the expected
    // size.
    views[i]->InitAsChild(nullptr);
    ParentHostView(views[i], parent_view_);

    // The blink::mojom::Widget interfaces are bound during
    // MockRenderWidgetHostImpl construction.
    hosts[i]->BindFrameWidgetInterfaces(
        mojo::PendingAssociatedRemote<blink::mojom::FrameWidgetHost>()
            .InitWithNewEndpointAndPassReceiver(),
        TestRenderWidgetHost::CreateStubFrameWidgetRemote());
    hosts[i]->RendererWidgetCreated(/*for_frame_widget=*/true);

    views[i]->SetSize(view_rect.size());
    EXPECT_HAS_FRAME(views[i]);
  }

  // Make each renderer visible, and swap a frame on it, then make it invisible.
  for (size_t i = 0; i < renderer_count; ++i) {
    views[i]->ShowWithVisibility(PageVisibilityState::kVisible);
    EXPECT_HAS_FRAME(views[i]);
    views[i]->Hide();
  }

  // There should be max_renderer_frames with a frame in it, and one without it.
  // Since the logic is LRU eviction, the first one should be without.
  EXPECT_EVICTED(views[0]);
  for (size_t i = 1; i < renderer_count; ++i)
    EXPECT_HAS_FRAME(views[i]);

  // LRU renderer is [0], make it visible, it should evict the next LRU [1].
  views[0]->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_HAS_FRAME(views[0]);
  EXPECT_EVICTED(views[1]);
  views[0]->Hide();

  // LRU renderer is [1], which is still hidden. Showing it and submitting a
  // CompositorFrame to it should evict the next LRU [2].
  views[1]->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_HAS_FRAME(views[0]);
  EXPECT_HAS_FRAME(views[1]);
  EXPECT_EVICTED(views[2]);
  for (size_t i = 3; i < renderer_count; ++i)
    EXPECT_HAS_FRAME(views[i]);

  // Make all renderers but [0] visible and swap a frame on them, keep [0]
  // hidden, it becomes the LRU.
  for (size_t i = 1; i < renderer_count; ++i) {
    views[i]->ShowWithVisibility(PageVisibilityState::kVisible);
    EXPECT_HAS_FRAME(views[i]);
  }
  EXPECT_EVICTED(views[0]);

  // Make [0] visible, and swap a frame on it. Nothing should be evicted
  // although we're above the limit.
  views[0]->ShowWithVisibility(PageVisibilityState::kVisible);
  for (size_t i = 0; i < renderer_count; ++i)
    EXPECT_HAS_FRAME(views[i]);

  // Make [0] hidden, it should evict its frame.
  views[0]->Hide();
  EXPECT_EVICTED(views[0]);

  // Make [0] visible, don't give it a frame, it should be waiting.
  views[0]->ShowWithVisibility(PageVisibilityState::kVisible);
  // Make [0] hidden, it should stop waiting.
  views[0]->Hide();

  // Make [1] hidden, resize it. It should advance its fallback.
  views[1]->Hide();
  gfx::Size size2(200, 200);
  views[1]->SetSize(size2);
  // Show it, it should block until we give it a frame.
  views[1]->ShowWithVisibility(PageVisibilityState::kVisible);
  ASSERT_TRUE(
      views[1]->window_->layer()->AsSurface()->GetOldestAcceptableFallback());
  EXPECT_EQ(
      *views[1]->window_->layer()->AsSurface()->GetOldestAcceptableFallback(),
      *views[1]->window_->layer()->AsSurface()->GetSurfaceId());

  for (size_t i = 0; i < renderer_count; ++i)
    views[i]->DestroyOrDefer();
}

TEST_F(RenderWidgetHostViewAuraTest, VisibleViewportTest) {
  gfx::Rect view_rect(100, 100);

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  widget_host_->ClearVisualProperties();
  view_->SetSize(view_rect.size());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Defaults to full height of the view.
  EXPECT_EQ(100, view_->GetVisibleViewportSize().height());

  // Update to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.new_size_device_px);
    EXPECT_EQ(gfx::Size(100, 100),
              visual_properties.visible_viewport_size_device_px);
  }

  // Get back the UpdateVisualProperties ack.
  {
    cc::RenderFrameMetadata metadata;
    metadata.viewport_size_in_pixels = gfx::Size(100, 100);
    static_cast<RenderFrameMetadataProvider::Observer*>(widget_host_)
        ->OnLocalSurfaceIdChanged(metadata);
  }
  widget_host_->ClearVisualProperties();

  view_->SetInsets(gfx::Insets::TLBR(0, 0, 40, 0));
  EXPECT_EQ(60, view_->GetVisibleViewportSize().height());

  // Update to the renderer has the inset size.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  {
    blink::VisualProperties visual_properties =
        widget_host_->visual_properties().at(0);
    EXPECT_EQ(gfx::Size(100, 100), visual_properties.new_size_device_px);
    EXPECT_EQ(gfx::Size(100, 60),
              visual_properties.visible_viewport_size_device_px);
  }
}

#if BUILDFLAG(IS_OZONE)
// Regression test for crbug.com/360147125.
// Tests that when per-window scaling is used, the window scale is not compared
// to display scale when display metrics changes.
TEST_F(RenderWidgetHostViewAuraTest,
       SkipDisplayScaleCheckOnDisplayMetricsChangeWithPerWindowScaleEnabled) {
  if (ui::OzonePlatform::GetPlatformNameForTest() != "wayland") {
    GTEST_SKIP() << "test only applicable on wayland";
  }
  using SupportsForTest =
      ui::OzonePlatform::PlatformRuntimeProperties::SupportsForTest;
  base::AutoReset<SupportsForTest> auto_reset(
      &ui::OzonePlatform::PlatformRuntimeProperties::
          override_supports_per_window_scaling_for_test,
      SupportsForTest::kYes);
  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  EXPECT_TRUE(view_->CanSynchronizeVisualProperties());

  // Set different values for window and display scales.
  aura_test_helper_->GetTestScreen()->SetPreferredScaleFactorForWindow(
      root_window, 1.75f);
  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(1.74623f);

  view_->OnDisplayMetricsChanged(
      display::Screen::Get()->GetDisplayNearestView(view_->GetNativeView()), 0);

  // Synchronization of visual properties should be allowed in spite of the
  // mismatch in preferred window scale and display scale.
  EXPECT_TRUE(view_->CanSynchronizeVisualProperties());
}
#endif

// Ensures that touch event positions are never truncated to integers.
TEST_F(RenderWidgetHostViewAuraTest, TouchEventPositionsArentRounded) {
  const float kX = 30.58f;
  const float kY = 50.23f;

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  press.set_location_f(gfx::PointF(kX, kY));
  press.set_root_location_f(gfx::PointF(kX, kY));

  view_->OnTouchEvent(&press);
  EXPECT_EQ(ui::MotionEvent::Action::DOWN, pointer_state().GetAction());
  EXPECT_EQ(1U, pointer_state().GetPointerCount());
  EXPECT_EQ(kX, pointer_state().GetX(0));
  EXPECT_EQ(kY, pointer_state().GetY(0));
}

// Tests that non-precise mouse-wheel events do not initiate overscroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, WheelNotPreciseScrollEvent) {
  SetUpOverscrollEnvironment();

  // Simulate wheel event. Does not cross start threshold.
  SimulateWheelEvent(-5, 0, 0, false,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  // Simulate wheel event. Crosses start threshold.
  SimulateWheelEvent(-70, 1, 0, false,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // Receive ACK the first wheel event as not processed.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 1);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  SimulateWheelEvent(0, 0, 0, true, WebMouseWheelEvent::kPhaseEnded);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd", GetMessageNames(events));

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
}
// Tests that precise mouse-wheel events initiate overscroll and a mouse move
// will cancel it.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, WheelScrollEventOverscrolls) {
  SetUpOverscrollEnvironment();

  // Simulate wheel events. Do not cross start threshold.
  SimulateWheelEvent(-5, 0, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  SimulateWheelEvent(-10, 1, 0, true,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  SimulateWheelEvent(
      -10, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -15, -1, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  // Simulate wheel events. Cross start threshold.
  SimulateWheelEvent(
      -30, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -20, 6, 1, true,
      WebMouseWheelEvent::kPhaseChanged);  // enqueued, different modifiers
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // Receive ACK the first wheel event as not processed.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 2);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  ExpectGestureScrollEndForWheelScrolling(false);
  SendNotConsumedAcks(events);

  EXPECT_EQ(OVERSCROLL_WEST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_WEST, overscroll_delegate()->current_mode());
  EXPECT_EQ(-90.f, overscroll_delta_x());
  EXPECT_EQ(-30.f, overscroll_delegate()->delta_x());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  // Send a mouse-move event. This should cancel the overscroll navigation.
  SimulateMouseMove(5, 10, 0);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove", GetMessageNames(events));
}

// Tests that if some scroll events are consumed towards the start, then
// subsequent scrolls do not overscroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       WheelScrollConsumedDoNotOverscroll) {
  SetUpOverscrollEnvironment();

  // Simulate wheel events. Do not cross start threshold.
  SimulateWheelEvent(-5, 0, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  SimulateWheelEvent(-10, -1, 0, true,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  SimulateWheelEvent(
      -10, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -15, -1, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  // Simulate wheel events. Cross start threshold.
  SimulateWheelEvent(
      -30, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -20, 6, 1, true,
      WebMouseWheelEvent::kPhaseChanged);  // enqueued, different modifiers

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // Receive ACK the first wheel event as processed.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 2);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

    // The GSU events are coalesced. This is the ack for the coalesced event.
    // Since it is the first GSU, the ack should be consumed.
  SendScrollUpdateAck(events, blink::mojom::InputEventResultState::kConsumed);

  SimulateWheelEvent(0, 0, 0, true, WebMouseWheelEvent::kPhaseEnded);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
}

// Tests that wheel-scrolling correctly turns overscroll on and off.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, WheelScrollOverscrollToggle) {
  SetUpOverscrollEnvironment();

  // Send a wheel event. ACK the event as not processed. This should not
  // initiate an overscroll gesture since it doesn't cross the threshold yet.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  SendNotConsumedAcks(events);

  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 0);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendNotConsumedAcks(events);

  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more so as to not overscroll.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  events = ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more to initiate an overscroll.
  SimulateWheelEvent(50, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);

  events = ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);

  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(70.f, overscroll_delta_x());
  EXPECT_EQ(10.f, overscroll_delegate()->delta_x());

  // Scroll in the reverse direction enough to abort the overscroll.
  SimulateWheelEvent(-20, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Continue to scroll in the reverse direction.
  SimulateWheelEvent(-20, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Continue to scroll in the reverse direction enough to initiate overscroll
  // in that direction. However, overscroll should not be initiated as the
  // overscroll mode is locked to east mode.
  SimulateWheelEvent(-65, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  SimulateWheelEvent(0, 0, 0, true, WebMouseWheelEvent::kPhaseEnded);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollEnd", GetMessageNames(events));

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(-105.f, overscroll_delta_x());
  EXPECT_EQ(0.f, overscroll_delegate()->delta_x());
}

// Tests that a small fling after overscroll is initiated aborts the overscroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       ScrollEventsOverscrollWithFling) {
  SetUpOverscrollEnvironment();

  // Send a wheel event. ACK the event as not processed. This should not
  // initiate an overscroll gesture since it doesn't cross the threshold yet.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 0);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  SendNotConsumedAcks(events);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more so as to not overscroll.
  SimulateWheelEvent(20, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);

  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more to initiate an overscroll.
  SimulateWheelEvent(40, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);

  SendNotConsumedAcks(events);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  EXPECT_EQ(70.f, overscroll_delta_x());
  EXPECT_EQ(10.f, overscroll_delegate()->delta_x());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  // Send a fling start, but with a small velocity, the fling controller handles
  // GFS with touchpad source and the event doesn't get queued in gesture event
  // queue. The overscroll state doesn't get reset till the fling progress sends
  // the fling end event.
  SimulateGestureFlingStartEvent(0.f, 0.1f, blink::WebGestureDevice::kTouchpad);
  events = GetAndResetDispatchedMessages();
  bool fling_end_event_sent_ = events.size();
  if (fling_end_event_sent_) {
    EXPECT_EQ("MouseWheel GestureScrollEnd", GetMessageNames(events));
    EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
    EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  } else {
    EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
    EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  }

  base::TimeTicks progress_time =
      base::TimeTicks::Now() + base::Milliseconds(17);
  // Overscroll mode will get reset at the end of the fling progress.
  while (overscroll_mode() != OVERSCROLL_NONE) {
    widget_host_->ProgressFlingIfNeeded(progress_time);
    progress_time += base::Milliseconds(17);
  }
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
}

// Same as ScrollEventsOverscrollWithFling, but with zero velocity. Checks that
// the zero-velocity fling does not reach the renderer.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       ScrollEventsOverscrollWithZeroFling) {
  SetUpOverscrollEnvironment();

  // Send a wheel event. ACK the event as not processed. This should not
  // initiate an overscroll gesture since it doesn't cross the threshold yet.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 0);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendNotConsumedAcks(events);

  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more so as to not overscroll.
  SimulateWheelEvent(20, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);

  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll some more to initiate an overscroll.
  SimulateWheelEvent(40, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  ExpectGestureScrollUpdateAfterNonBlockingMouseWheelACK(false);

  SendNotConsumedAcks(events);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  EXPECT_EQ(70.f, overscroll_delta_x());
  EXPECT_EQ(10.f, overscroll_delegate()->delta_x());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  // Send a fling start, but with a zero velocity, the fling should not proceed
  // to the renderer.
  SimulateGestureFlingStartEvent(0.f, 0.f, blink::WebGestureDevice::kTouchpad);
  events = GetAndResetDispatchedMessages();
  for (const auto& event : events) {
    EXPECT_NE(WebInputEvent::Type::kGestureFlingStart,
              event->ToEvent()->Event()->Event().GetType());
  }

  // Fling controller handles the GFS with touchpad source and zero velocity and
  // sends a nonblocking wheel end event. The GSE generated from wheel end event
  // resets scroll state.
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollEnd,
            events[events.size() - 1]->ToEvent()->Event()->Event().GetType());

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
}

// Tests that a fling in the opposite direction of the overscroll cancels the
// overscroll instead of completing it.
// Flaky on Fuchsia:  http://crbug.com/810690.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
#define MAYBE_ReverseFlingCancelsOverscroll \
  DISABLED_ReverseFlingCancelsOverscroll
#else
#define MAYBE_ReverseFlingCancelsOverscroll ReverseFlingCancelsOverscroll
#endif
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       MAYBE_ReverseFlingCancelsOverscroll) {
  SetUpOverscrollEnvironment();

  {
    PressAndSetTouchActionAuto();
    // Start and end a gesture in the same direction without processing the
    // gesture events in the renderer. This should initiate and complete an
    // overscroll.
    SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                         blink::WebGestureDevice::kTouchscreen);
    SimulateGestureScrollUpdateEvent(300, -5, 0);
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
              GetMessageNames(events));
    SendScrollBeginAckIfNeeded(events,
                               blink::mojom::InputEventResultState::kConsumed);
    SendNotConsumedAcks(events);
    EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
    EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
    EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

    SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                         blink::WebGestureDevice::kTouchscreen);
    events = GetAndResetDispatchedMessages();
    EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
    EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
    EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
    ReleaseAndResetDispatchedMessages();
  }

  {
    PressAndSetTouchActionAuto();
    // Start over, except instead of ending the gesture with ScrollEnd, end it
    // with a FlingStart, with velocity in the reverse direction. This should
    // initiate an overscroll, the overscroll mode should get reset after the
    // first GSU event generated by the fling controller.
    overscroll_delegate()->Reset();
    SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                         blink::WebGestureDevice::kTouchscreen);
    SimulateGestureScrollUpdateEvent(-300, -5, 0);
    MockWidgetInputHandler::MessageVector events =
        GetAndResetDispatchedMessages();
    EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
              GetMessageNames(events));
    SendScrollBeginAckIfNeeded(events,
                               blink::mojom::InputEventResultState::kConsumed);
    SendNotConsumedAcks(events);
    EXPECT_EQ(OVERSCROLL_WEST, overscroll_mode());
    EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
    EXPECT_EQ(OVERSCROLL_WEST, overscroll_delegate()->current_mode());

    SimulateGestureFlingStartEvent(100, 0,
                                   blink::WebGestureDevice::kTouchscreen);
    events = GetAndResetDispatchedMessages();
    // The fling start event is not sent to the renderer.
    EXPECT_EQ(0U, events.size());
    EXPECT_EQ(OVERSCROLL_WEST, overscroll_mode());
    EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
    EXPECT_EQ(OVERSCROLL_WEST, overscroll_delegate()->current_mode());

    // The overscrolling mode will reset after the first GSU from fling
    // progress.
    base::TimeTicks progress_time =
        base::TimeTicks::Now() + base::Milliseconds(17);
    widget_host_->ProgressFlingIfNeeded(progress_time);
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
    ReleaseAndResetDispatchedMessages();
  }
}

// Tests that touch-scroll events are handled correctly by the overscroll
// controller. This also tests that the overscroll controller and the
// gesture-event filter play nice with each other.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, GestureScrollOverscrolls) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Send another gesture event and ACK as not being processed. This should
  // initiate the overscroll.
  SimulateGestureScrollUpdateEvent(55, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(-5.f, overscroll_delta_y());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  // Send another gesture update event. This event should be consumed by the
  // controller, and not be forwarded to the renderer. The gesture-event filter
  // should not also receive this event.
  SimulateGestureScrollUpdateEvent(10, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(65.f, overscroll_delta_x());
  EXPECT_EQ(-10.f, overscroll_delta_y());
  EXPECT_EQ(15.f, overscroll_delegate()->delta_x());

  // Now send a scroll end. This should cancel the overscroll gesture, and send
  // the event to the renderer. The gesture-event filter should receive this
  // event.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  ReleaseAndResetDispatchedMessages();
}

// Tests that when a cap is set for overscroll delta, extra overscroll delta is
// ignored.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, OverscrollDeltaCap) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  // Set overscroll cap and start scrolling.
  overscroll_delegate()->set_delta_cap(50);
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Scroll enough to initiate the overscrolling.
  SimulateGestureScrollUpdateEvent(55, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(-5.f, overscroll_delta_y());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  // Scroll beyond overscroll cap. Overscroll delta should not surpass the cap.
  SimulateGestureScrollUpdateEvent(75, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(100.f, overscroll_delta_x());
  EXPECT_EQ(-10.f, overscroll_delta_y());
  EXPECT_EQ(50.f, overscroll_delegate()->delta_x());

  // Scroll back a bit. Since the extra scroll after cap in previous step is
  // ignored, scrolling back should immediately reduce overscroll delta.
  SimulateGestureScrollUpdateEvent(-10, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(90.f, overscroll_delta_x());
  EXPECT_EQ(-15.f, overscroll_delta_y());
  EXPECT_EQ(40.f, overscroll_delegate()->delta_x());

  // End overscrolling.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  ReleaseAndResetDispatchedMessages();
}

// Tests that if the page is scrolled because of a scroll-gesture, then that
// particular scroll sequence never generates overscroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, GestureScrollConsumed) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SimulateGestureScrollUpdateEvent(10, 0, 0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
            GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  // Start scrolling on content. ACK both events as being processed.
  SendScrollUpdateAck(events, blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Send another gesture event and ACK as not being processed. This should
  // not initiate overscroll because the beginning of the scroll event did
  // scroll some content on the page. Since there was no overscroll, the event
  // should reach the renderer.
  SimulateGestureScrollUpdateEvent(55, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollUpdate", GetMessageNames(events));
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  ReleaseAndResetDispatchedMessages();
}

// Tests that the overscroll controller plays nice with touch-scrolls and the
// gesture event filter with debounce filtering turned on.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       GestureScrollDebounceOverscrolls) {
  SetUpOverscrollEnvironmentWithDebounce(100);

  PressAndSetTouchActionAuto();
  // Start scrolling. Receive ACK as it being processed.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));

  // Send update events.
  SimulateGestureScrollUpdateEvent(25, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));

  // Quickly end and restart the scroll gesture. These two events should get
  // discarded.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector second_scroll_update_events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, second_scroll_update_events.size());
  ReleaseAndResetDispatchedMessages();

  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  second_scroll_update_events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, second_scroll_update_events.size());

  // Send another update event. This should be sent right away.
  SimulateGestureScrollUpdateEvent(30, 0, 0);
  second_scroll_update_events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate",
            GetMessageNames(second_scroll_update_events));

  // Receive an ACK for the first scroll-update event as not being processed.
  // This will contribute to the overscroll gesture, but not enough for the
  // overscroll controller to start consuming gesture events.
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  // The second GSU was already sent.
  MockWidgetInputHandler::MessageVector third_scroll_update_events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, third_scroll_update_events.size());

  // Send another update event. This should be forwarded immediately since
  // GestureEventQueue allows multiple in-flight events.
  SimulateGestureScrollUpdateEvent(10, 0, 0);
  third_scroll_update_events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollUpdate", GetMessageNames(third_scroll_update_events));

  // Receive an ACK for the second scroll-update event as not being processed.
  // This will now initiate an overscroll.
  SendNotConsumedAcks(second_scroll_update_events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  // Receive an ACK for the last scroll-update event as not being processed.
  // This will be consumed by the overscroll controller.
  SendNotConsumedAcks(third_scroll_update_events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(65.f, overscroll_delta_x());
  EXPECT_EQ(15.f, overscroll_delegate()->delta_x());
  ReleaseAndResetDispatchedMessages();
}

// Tests that the gesture debounce timer plays nice with the overscroll
// controller.
// TODO(crbug.com/40545668): Disabled due to flakiness on Linux tsan.
#if BUILDFLAG(USING_SANITIZER)
#define MAYBE_GestureScrollDebounceTimerOverscroll \
  DISABLED_GestureScrollDebounceTimerOverscroll
#else
#define MAYBE_GestureScrollDebounceTimerOverscroll \
  GestureScrollDebounceTimerOverscroll
#endif
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       MAYBE_GestureScrollDebounceTimerOverscroll) {
  SetUpOverscrollEnvironmentWithDebounce(10);

  PressAndSetTouchActionAuto();
  // Start scrolling. Receive ACK as it being processed.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  // Send update events.
  SimulateGestureScrollUpdateEvent(55, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));

  // Send an end event. This should get in the debounce queue.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_EQ(0U, GetAndResetDispatchedMessages().size());
  ReleaseAndResetDispatchedMessages();

  // Receive ACK for the scroll-update event.
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  // Let the timer for the debounce queue fire. That should release the queued
  // scroll-end event. Since overscroll has started, but there hasn't been
  // enough overscroll to complete the gesture, the overscroll controller
  // will reset the state. The scroll-end should therefore be dispatched to the
  // renderer, and the gesture-event-filter should await an ACK for it.
  task_environment_.FastForwardBy(base::Milliseconds(10));
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
}

// Tests that when touch-events are dispatched to the renderer, the overscroll
// gesture deals with them correctly.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, OverscrollWithTouchEvents) {
  SetUpOverscrollEnvironmentWithDebounce(10);
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  // The test sends an intermingled sequence of touch and gesture events.
  PressTouchPoint(0, 1);
  SendTouchEvent();
  widget_host_->SetTouchActionFromMain(cc::TouchAction::kAuto);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchStart", GetMessageNames(events));
  SendNotConsumedAcks(events);

  MoveTouchPoint(0, 20, 5);
  SendTouchEvent();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchMove", GetMessageNames(events));
  SendNotConsumedAcks(events);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SimulateGestureScrollUpdateEvent(20, 0, 0);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Another touch move event should reach the renderer since overscroll hasn't
  // started yet.  Note that touch events sent during the scroll period may
  // not require an ack (having been marked uncancelable).
  MoveTouchPoint(0, 65, 10);
  SendTouchEvent();
  events = GetAndResetDispatchedMessages();
  // When `SendEmptyGestureScrollUpdate` is enabled, `TouchMove` events are
  // queued and not dispatched immediately. Otherwise, the `TouchMove` is
  // dispatched right away.
  if (base::FeatureList::IsEnabled(features::kSendEmptyGestureScrollUpdate)) {
    EXPECT_EQ(0U, GetAndResetDispatchedMessages().size());
  } else {
    EXPECT_EQ("TouchMove", GetMessageNames(events));
  }
  SendNotConsumedAcks(events);

  SimulateGestureScrollUpdateEvent(45, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollUpdate", GetMessageNames(events));
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(65.f, overscroll_delta_x());
  EXPECT_EQ(15.f, overscroll_delegate()->delta_x());

  // Send another touch event. The page should get the touch-move event, even
  // though overscroll has started.
  MoveTouchPoint(0, 55, 5);
  SendTouchEvent();
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(65.f, overscroll_delta_x());
  EXPECT_EQ(15.f, overscroll_delegate()->delta_x());
  events = GetAndResetDispatchedMessages();

  // When `SendEmptyGestureScrollUpdate` is enabled, `TouchMove` events are
  // queued and not dispatched immediately. Otherwise, the `TouchMove` is
  // dispatched right away.
  if (base::FeatureList::IsEnabled(features::kSendEmptyGestureScrollUpdate)) {
    EXPECT_EQ(0U, GetAndResetDispatchedMessages().size());
  } else {
    EXPECT_EQ("TouchMove", GetMessageNames(events));
  }
  SendNotConsumedAcks(events);

  SimulateGestureScrollUpdateEvent(-10, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  PressTouchPoint(255, 5);
  SendTouchEvent();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchStart", GetMessageNames(events));
  SendNotConsumedAcks(events);

  SimulateGestureScrollUpdateEvent(200, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(255.f, overscroll_delta_x());
  EXPECT_EQ(205.f, overscroll_delegate()->delta_x());

  // The touch-end/cancel event should always reach the renderer if the page has
  // touch handlers.
  ReleaseTouchPoint(1);
  SendTouchEvent();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchEnd", GetMessageNames(events));
  SendNotConsumedAcks(events);
  ReleaseTouchPoint(0);
  SendTouchEvent();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchEnd", GetMessageNames(events));
  SendNotConsumedAcks(events);

  SimulateGestureEvent(blink::WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  task_environment_.FastForwardBy(base::Milliseconds(10));
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
}

// Tests that touch-gesture end is dispatched to the renderer at the end of a
// touch-gesture initiated overscroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       TouchGestureEndDispatchedAfterOverscrollComplete) {
  SetUpOverscrollEnvironmentWithDebounce(10);
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  PressAndSetTouchActionAuto();
  // Start scrolling. Receive ACK as it being processed.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  // The scroll begin event will have received a synthetic ack from the input
  // router.
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Send update events.
  SimulateGestureScrollUpdateEvent(55, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(55.f, overscroll_delta_x());
  EXPECT_EQ(5.f, overscroll_delegate()->delta_x());

  // Send end event.
  SimulateGestureEvent(blink::WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  task_environment_.FastForwardBy(base::Milliseconds(10));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  ReleaseAndResetDispatchedMessages();

  PressAndSetTouchActionAuto();
  // Start scrolling. Receive ACK as it being processed.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  // Send update events.
  SimulateGestureScrollUpdateEvent(235, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(235.f, overscroll_delta_x());
  EXPECT_EQ(185.f, overscroll_delegate()->delta_x());

  // Send end event.
  SimulateGestureEvent(blink::WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  task_environment_.FastForwardBy(base::Milliseconds(10));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  ReleaseAndResetDispatchedMessages();
}

// Tests that after touchscreen overscroll is initiated, scrolling in the
// opposite direction ends the overscroll in the original direction without
// initiating overscroll in the opposite direction. The scroll-update events
// should still be consumed to prevent content scroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, OverscrollDirectionChange) {
  SetUpOverscrollEnvironmentWithDebounce(100);

  PressAndSetTouchActionAuto();
  // Start scrolling. Receive ACK as it being processed.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  // Send update events and receive ack as not consumed.
  SimulateGestureScrollUpdateEvent(125, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  // Send another update event, but in the reverse direction. Although the
  // overscroll controller is not triggering overscroll, it will consume the
  // ScrollUpdate event to prevent content scroll.
  SimulateGestureScrollUpdateEvent(-260, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());

  // Although the overscroll mode has been reset, the next scroll update events
  // should be consumed by the overscroll controller to prevent content scroll.
  SimulateGestureScrollUpdateEvent(-20, 0, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  ReleaseAndResetDispatchedMessages();
}

TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       CompleteOverscrollOnGestureScrollEndAck) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());
  EXPECT_EQ("GestureScrollBegin", GetMessageNames(events));

  // Send GSU to trigger overscroll.
  SimulateGestureScrollUpdateEvent(300, -5, 0);
  // Send GSE immediately before ACKing GSU.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);

  // Now ACK the GSU. Should see a completed overscroll.
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate GestureScrollEnd",
            GetMessageNames(events));
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
  ReleaseAndResetDispatchedMessages();
}

TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       InterleavedScrollUpdateAckAndScrollEnd) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SimulateGestureScrollUpdateEvent(30, -5, 0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
            GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  // Send the first GSU which shouldn't trigger overscroll.
  SendNotConsumedAcks(events);

  EXPECT_EQ(0U, overscroll_delegate()->historical_modes().size());

  // Send the second GSU which should be able to trigger overscroll if combined.
  SimulateGestureScrollUpdateEvent(30, -5, 0);

  // Send GSE immediately before ACKing GSU.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollUpdate GestureScrollEnd", GetMessageNames(events));

  // Now ACK the second GSU, should see overscroll being triggered and cleared.
  SendNotConsumedAcks(events);

  EXPECT_EQ(2U, overscroll_delegate()->historical_modes().size());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->historical_modes().at(0));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->historical_modes().at(1));
  ReleaseAndResetDispatchedMessages();
}

// Tests that after touchpad overscroll is initiated, scrolling in the opposite
// direction ends the overscroll in the original direction without initiating
// overscroll in the opposite direction. The scroll-update events should still
// be consumed to prevent content scroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       OverscrollDirectionChangeMouseWheel) {
  SetUpOverscrollEnvironment();

  // Send wheel event and receive ack as not consumed.
  SimulateWheelEvent(125, -5, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // Receive ACK the first wheel event as not processed.
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  if (events.size() > 1)
    events[1]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kConsumed);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 0);
  SendNotConsumedAcks(events);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  // Send another wheel event, but in the reverse direction. Although the
  // overscroll controller is not triggering overscroll, it will consume the
  // ScrollUpdate event to prevent content scroll.
  SimulateWheelEvent(-260, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());

  // Although the overscroll controller consumes ScrollUpdate, it will not
  // initiate west overscroll as it is now locked in east mode.
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SimulateWheelEvent(-20, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
}

// Tests that mouse-move completes overscoll if it has passed activation
// threshold and aborts it otherwise.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, OverscrollMouseMoveCompletion) {
  SetUpOverscrollEnvironment();

  SimulateWheelEvent(-5, 0, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  SimulateWheelEvent(-10, 0, 0, true,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  SimulateWheelEvent(
      -10, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -15, -1, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      -30, -3, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());

  // Receive ACK the first wheel event as not processed.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 1);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kNotConsumed);

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SendNotConsumedAcks(events);
  ExpectGestureScrollEndForWheelScrolling(false);

  EXPECT_EQ(OVERSCROLL_WEST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_EQ(OVERSCROLL_WEST, overscroll_delegate()->current_mode());

  // Send a mouse-move event. This should cancel the overscroll gesture (since
  // the amount overscrolled is not above the threshold), and so the mouse-move
  // should reach the renderer.
  SimulateMouseMove(5, 10, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());

  SendNotConsumedAcks(events);

  // Moving the mouse more should continue to send the events to the renderer.
  SimulateMouseMove(5, 10, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove", GetMessageNames(events));
  SendNotConsumedAcks(events);

  // Now try with gestures.
  PressAndSetTouchActionAuto();
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SendScrollBeginAckIfNeeded(blink::mojom::InputEventResultState::kConsumed);
  SimulateGestureScrollUpdateEvent(300, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("TouchScrollStarted GestureScrollUpdate", GetMessageNames(events));
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  // Overscroll gesture is in progress. Send a mouse-move now. This should
  // complete the gesture (because the amount overscrolled is above the
  // threshold).
  SimulateMouseMove(5, 10, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove", GetMessageNames(events));
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  SendNotConsumedAcks(events);

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  ReleaseAndResetDispatchedMessages();

  // Move mouse some more. The mouse-move events should reach the renderer.
  SimulateMouseMove(5, 10, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseMove", GetMessageNames(events));
}

// Tests that if a page scrolled, then the overscroll controller's states are
// reset after the end of the scroll.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       OverscrollStateResetsAfterScroll) {
  SetUpOverscrollEnvironment();

  SimulateWheelEvent(0, 5, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  SimulateWheelEvent(0, 30, 0, true,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  SimulateWheelEvent(
      0, 40, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  SimulateWheelEvent(
      0, 10, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // The first wheel event is not consumed. Dispatches the queued wheel event.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 1);
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendScrollUpdateAck(events, blink::mojom::InputEventResultState::kConsumed);
  EXPECT_TRUE(ScrollStateIsContentConsuming());

  SendScrollUpdateAck(events, blink::mojom::InputEventResultState::kConsumed);
  EXPECT_TRUE(ScrollStateIsContentConsuming());

  // Touchpad scroll can end with a zero-velocity fling which is not dispatched.
  SimulateGestureFlingStartEvent(0.f, 0.f, blink::WebGestureDevice::kTouchpad);
  events = GetAndResetDispatchedMessages();
  for (const auto& event : events) {
    EXPECT_NE(WebInputEvent::Type::kGestureFlingStart,
              event->ToEvent()->Event()->Event().GetType());
  }

  // Fling controller handles a GFS with touchpad source and zero velocity and
  // sends a nonblocking wheel end event. The GSE generated from wheel end event
  // resets scroll state.
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollEnd,
            events[events.size() - 1]->ToEvent()->Event()->Event().GetType());
  EXPECT_TRUE(ScrollStateIsUnknown());

  // Dropped flings should neither propagate *nor* indicate that they were
  // consumed and have triggered a fling animation (as tracked by the router).
  EXPECT_FALSE(parent_host_->input_router()->HasPendingEvents());

  SimulateWheelEvent(-5, 0, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  SimulateWheelEvent(-60, 0, 0, true,
                     WebMouseWheelEvent::kPhaseChanged);  // enqueued
  SimulateWheelEvent(
      -100, 0, 0, true,
      WebMouseWheelEvent::kPhaseChanged);  // coalesced into previous event

  EXPECT_TRUE(ScrollStateIsUnknown());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // The first wheel scroll did not scroll content. Overscroll should not start
  // yet, since enough hasn't been scrolled.
  SendNotConsumedAcks(events);
  events = ExpectGestureScrollEventsAfterMouseWheelACK(true, 1);
  SendScrollBeginAckIfNeeded(blink::mojom::InputEventResultState::kConsumed);

  EXPECT_TRUE(ScrollStateIsUnknown());

  SendNotConsumedAcks(events);

  EXPECT_EQ(OVERSCROLL_WEST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHPAD, overscroll_source());
  EXPECT_TRUE(ScrollStateIsOverscrolling());

  // Touchpad scroll can end with a zero-velocity fling which is not dispatched.
  SimulateGestureFlingStartEvent(0.f, 0.f, blink::WebGestureDevice::kTouchpad);
  events = GetAndResetDispatchedMessages();

  for (const auto& event : events) {
    EXPECT_NE(WebInputEvent::Type::kGestureFlingStart,
              event->ToEvent()->Event()->Event().GetType());
  }

  // Fling controller handles a GFS with touchpad source and zero velocity and
  // sends a nonblocking wheel end event. The GSE generated from wheel end event
  // resets scroll state.
  EXPECT_EQ(WebInputEvent::Type::kGestureScrollEnd,
            events[events.size() - 1]->ToEvent()->Event()->Event().GetType());

  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_TRUE(ScrollStateIsUnknown());
  EXPECT_FALSE(parent_host_->input_router()->HasPendingEvents());
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, events.size());
}

// Tests that overscroll is reset when window loses focus. It should not affect
// subsequent overscrolls.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, OverscrollResetsOnBlur) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  // Start an overscroll with gesture scroll. In the middle of the scroll, blur
  // the host.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SimulateGestureScrollUpdateEvent(300, -5, 0);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
            GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());

  view_->OnWindowFocused(nullptr, view_->GetNativeView());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());
  EXPECT_EQ(0.f, overscroll_delegate()->delta_x());

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("SetFocus GestureScrollEnd", GetMessageNames(events));
  ReleaseAndResetDispatchedMessages();

  PressAndSetTouchActionAuto();
  // Start a scroll gesture again. This should correctly start the overscroll
  // after the threshold.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SimulateGestureScrollUpdateEvent(300, -5, 0);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("GestureScrollBegin TouchScrollStarted GestureScrollUpdate",
            GetMessageNames(events));
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);

  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_mode());
  EXPECT_EQ(OverscrollSource::TOUCHSCREEN, overscroll_source());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->completed_mode());

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_delegate()->current_mode());
  EXPECT_EQ(OVERSCROLL_EAST, overscroll_delegate()->completed_mode());
  EXPECT_EQ("GestureScrollEnd", GetMessageNames(events));
  ReleaseAndResetDispatchedMessages();
}

#if BUILDFLAG(IS_CHROMEOS)
// Check that when accessibility virtual keyboard is enabled, windows are
// shifted up when focused and restored when focus is lost.
TEST_F(RenderWidgetHostViewAuraTest, VirtualKeyboardFocusEnsureCaretInRect) {
  // TODO (oshima): Test that overscroll occurs.

  InitViewForFrame(nullptr);
  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  aura::client::ParentWindowWithContext(view_->GetNativeView(), root_window,
                                        gfx::Rect(),
                                        display::kInvalidDisplayId);

  const gfx::Rect orig_view_bounds = gfx::Rect(0, 300, 400, 200);
  const gfx::Rect shifted_view_bounds = gfx::Rect(0, 200, 400, 200);
  const gfx::Rect root_bounds = root_window->bounds();
  const int keyboard_height = 200;
  const gfx::Rect keyboard_view_bounds =
      gfx::Rect(0, root_bounds.height() - keyboard_height, root_bounds.width(),
                keyboard_height);

  ui::InputMethod* input_method = root_window->GetHost()->GetInputMethod();

  // Focus the window.
  view_->SetBounds(orig_view_bounds);
  input_method->SetFocusedTextInputClient(view_);
  EXPECT_EQ(view_->GetNativeView()->bounds(), orig_view_bounds);

  // Simulate virtual keyboard.
  input_method->SetVirtualKeyboardBounds(keyboard_view_bounds);

  // Window should be shifted.
  EXPECT_EQ(view_->GetNativeView()->bounds(), shifted_view_bounds);

  // Detach the RenderWidgetHostViewAura from the IME.
  view_->DetachFromInputMethod(false);

  // Window should be restored.
  EXPECT_EQ(view_->GetNativeView()->bounds(), orig_view_bounds);
}

// Check that the window insets is updated with the bounds changed when the
// virtual keyboard is shown.
TEST_F(RenderWidgetHostViewAuraTest, UpdateInsetsWithVirtualKeyboardEnabled) {
  InitViewForFrame(nullptr);
  aura::Window* root_window = parent_view_->GetNativeView()->GetRootWindow();
  aura::client::ParentWindowWithContext(view_->GetNativeView(), root_window,
                                        gfx::Rect(),
                                        display::kInvalidDisplayId);

  const gfx::Rect orig_view_bounds = gfx::Rect(0, 300, 400, 200);
  const gfx::Rect shifted_view_bounds = gfx::Rect(0, 200, 400, 200);
  const gfx::Rect moved_view_bounds = gfx::Rect(100, 250, 400, 200);
  const gfx::Rect resized_view_bounds = gfx::Rect(100, 250, 300, 175);

  const auto origin_view_insets = gfx::Insets::TLBR(0, 0, 100, 0);
  const auto shifted_view_insets = gfx::Insets();
  const auto moved_view_insets = gfx::Insets::TLBR(0, 0, 50, 0);
  const auto resized_view_insets = gfx::Insets::TLBR(0, 0, 25, 0);

  const gfx::Rect root_bounds = root_window->bounds();
  const int keyboard_height = 200;
  const gfx::Rect keyboard_view_bounds =
      gfx::Rect(0, root_bounds.height() - keyboard_height, root_bounds.width(),
                keyboard_height);

  ui::InputMethod* input_method = root_window->GetHost()->GetInputMethod();

  // Focus the window.
  view_->SetBounds(orig_view_bounds);
  input_method->SetFocusedTextInputClient(view_);
  EXPECT_EQ(view_->GetNativeView()->bounds(), orig_view_bounds);

  // Simulate virtual keyboard. For chrome browser window, the window insets
  // will be changed.
  view_->SetInsets(gfx::Insets::TLBR(
      0, 0,
      gfx::IntersectRects(orig_view_bounds, keyboard_view_bounds).height(), 0));
  EXPECT_EQ(view_->insets_, origin_view_insets);
  input_method->SetVirtualKeyboardBounds(keyboard_view_bounds);

  // Window should be shifted. The insets will be updated.
  EXPECT_EQ(view_->GetNativeView()->bounds(), shifted_view_bounds);
  EXPECT_EQ(view_->insets_, shifted_view_insets);

  // Move the view and the insets will be updated.
  view_->SetBounds(moved_view_bounds);
  EXPECT_EQ(view_->insets_, moved_view_insets);

  // Resize the view and the insets will be updated.
  view_->SetBounds(resized_view_bounds);
  EXPECT_EQ(view_->insets_, resized_view_insets);
}

#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that invalid touch events are consumed and handled
// synchronously.
TEST_F(RenderWidgetHostViewAuraTest,
       InvalidEventsHaveSyncHandlingDisabled) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  widget_host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  // Construct a move with a touch id which doesn't exist.
  ui::TouchEvent invalid_move(
      ui::EventType::kTouchMoved, gfx::Point(30, 30), ui::EventTimeForNow(),
      ui::PointerDetails(ui::EventPointerType::kTouch, 1));

  // Valid press is handled asynchronously.
  view_->OnTouchEvent(&press);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(press.synchronous_handling_disabled());
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ(1U, events.size());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Invalid move is handled synchronously, but is consumed. It should not
  // be forwarded to the renderer.
  view_->OnTouchEvent(&invalid_move);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());
  EXPECT_FALSE(invalid_move.synchronous_handling_disabled());
  EXPECT_TRUE(invalid_move.stopped_propagation());
}

// Checks key event codes.
TEST_F(RenderWidgetHostViewAuraTest, KeyEvent) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::KeyEvent key_event(ui::EventType::kKeyPressed, ui::VKEY_A,
                         ui::DomCode::US_A, ui::EF_NONE);
  view_->OnKeyEvent(&key_event);

  const input::NativeWebKeyboardEvent* event =
      render_widget_host_delegate()->last_keyboard_event();
  ASSERT_TRUE(event);
  EXPECT_EQ(key_event.key_code(), event->windows_key_code);
  EXPECT_EQ(ui::KeycodeConverter::DomCodeToNativeKeycode(key_event.code()),
            event->native_key_code);
}

// Key events synthesized around a keyless IME commit skip the browser's
// shortcut handling (including on InsertChar) and go to the renderer only.
TEST_F(RenderWidgetHostViewAuraTest, SynthesizedKeyEventSkipsPreHandler) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::KeyEvent key_down(ui::EventType::kKeyPressed, ui::VKEY_A,
                        ui::DomCode::US_A, ui::EF_NONE);
  view_->DispatchSynthesizedKeyEvent(&key_down);
  ui::KeyEvent ch_event(key_down);
  ch_event.set_character(u'a');
  view_->InsertChar(ch_event);
  ui::KeyEvent key_up(ui::EventType::kKeyReleased, ui::VKEY_A,
                      ui::DomCode::US_A, ui::EF_NONE);
  view_->DispatchSynthesizedKeyEvent(&key_up);

  EXPECT_FALSE(render_widget_host_delegate()->last_keyboard_event());
  auto events = GetAndResetDispatchedMessages();
  ASSERT_EQ(3u, events.size());
  EXPECT_EQ(blink::WebInputEvent::Type::kRawKeyDown,
            events[0]->ToEvent()->Event()->Event().GetType());
  EXPECT_EQ(blink::WebInputEvent::Type::kChar,
            events[1]->ToEvent()->Event()->Event().GetType());
  EXPECT_EQ(blink::WebInputEvent::Type::kKeyUp,
            events[2]->ToEvent()->Event()->Event().GetType());
}

TEST_F(RenderWidgetHostViewAuraTest, KeyEventsHandled) {
  ui::KeyEvent key_event1(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  view_->OnKeyEvent(&key_event1);
  // Normally event should be handled.
  EXPECT_TRUE(key_event1.handled());

  // Make the delegate mark the event as not-handled.
  render_widget_host_delegate()->set_pre_handle_keyboard_event_result(
      KeyboardEventProcessingResult::HANDLED_DONT_UPDATE_EVENT);
  ui::KeyEvent key_event2(ui::EventType::kKeyPressed, ui::VKEY_A, ui::EF_NONE);
  view_->OnKeyEvent(&key_event2);
  EXPECT_FALSE(key_event2.handled());
}

#if BUILDFLAG(IS_WIN)
// Arabic keyboard layouts on Windows do not natively support Arabic-Indic
// digit input. This is worked around for web page input scenarios by
// forwarding NativeWebKeyboardEvents with Arabic-Indic digits in OnKeyEvent
// upon receipt of a top-row digit KeyEvent while AltGr is held.
// This test verifies that behavior.
TEST_F(RenderWidgetHostViewAuraTest, ArabicIndicDigitInputRightAlt) {
  ResetArabicIndicDigitInputStateForTesting();

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kArabicIndicDigitInput);
  ui::ScopedKeyboardLayout keyboard_layout(ui::KEYBOARD_LAYOUT_ARABIC);

  // Calling ActivateKeyboardLayout does not trigger
  // TSFTextStore::OnLanguageChanged nor does it generate a WM_INPUTLANGCHANGE
  // message. So for testing purposes call OnInputMethodChanged directly.
  view_->OnInputMethodChanged();

  constexpr BYTE kKeyDown = 0x80;
  constexpr BYTE kKeyUp = 0x00;
  constexpr int kKeyboardStateArraySize = 256;
  BYTE keyboard_state[kKeyboardStateArraySize] = {};
  ASSERT_TRUE(GetKeyboardState(keyboard_state));
  keyboard_state[VK_RMENU] = kKeyDown;
  ASSERT_TRUE(SetKeyboardState(keyboard_state));
  for (int i = 0; i < 10; ++i) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed,
                           static_cast<ui::KeyboardCode>(ui::VKEY_0 + i),
                           ui::DomCode::NONE, ui::EF_ALT_DOWN);
    view_->OnKeyEvent(&key_event);
    const input::NativeWebKeyboardEvent* event =
        render_widget_host_delegate()->last_keyboard_event();
    ASSERT_TRUE(event);

    // InsertChar should no-op for right alt + digit key. On Windows versions
    // where Arabic 101 does not implement AltGr, this generates WM_SYSCHAR
    // which invokes InsertChar.
    view_->InsertChar(key_event);
    EXPECT_EQ(event, render_widget_host_delegate()->last_keyboard_event())
        << "Digit index: " << i;

    char16_t expected = static_cast<char16_t>(i + kArabicIndicZero);
    EXPECT_EQ(expected, event->windows_key_code) << "Digit index: " << i;
    EXPECT_EQ(expected, event->text[0]) << "Digit index: " << i;
    EXPECT_EQ(expected, event->unmodified_text[0]) << "Digit index: " << i;
  }
  keyboard_state[VK_RMENU] = kKeyUp;
  ASSERT_TRUE(SetKeyboardState(keyboard_state));
}

TEST_F(RenderWidgetHostViewAuraTest, ArabicIndicDigitInputCtrlAndAlt) {
  ResetArabicIndicDigitInputStateForTesting();

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kArabicIndicDigitInput);
  ui::ScopedKeyboardLayout keyboard_layout(ui::KEYBOARD_LAYOUT_ARABIC);

  // Calling ActivateKeyboardLayout does not trigger
  // TSFTextStore::OnLanguageChanged nor does it generate a WM_INPUTLANGCHANGE
  // message. So for testing purposes call OnInputMethodChanged directly.
  view_->OnInputMethodChanged();

  for (int i = 0; i < 10; ++i) {
    ui::KeyEvent key_event(ui::EventType::kKeyPressed,
                           static_cast<ui::KeyboardCode>(ui::VKEY_0 + i),
                           ui::DomCode::NONE,
                           (ui::EF_ALT_DOWN | ui::EF_CONTROL_DOWN));
    view_->OnKeyEvent(&key_event);
    const input::NativeWebKeyboardEvent* event =
        render_widget_host_delegate()->last_keyboard_event();
    ASSERT_TRUE(event);

    char16_t expected = static_cast<char16_t>(i + kArabicIndicZero);
    EXPECT_EQ(expected, event->windows_key_code) << "Digit index: " << i;
    EXPECT_EQ(expected, event->text[0]) << "Digit index: " << i;
    EXPECT_EQ(expected, event->unmodified_text[0]) << "Digit index: " << i;
  }
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(RenderWidgetHostViewAuraTest, SetCanScrollForWebMouseWheelEvent) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Simulates the mouse wheel event with ctrl modifier applied.
  ui::MouseWheelEvent event(gfx::Vector2d(1, 1), gfx::Point(), gfx::Point(),
                            ui::EventTimeForNow(), ui::EF_CONTROL_DOWN, 0);
  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[0]->ToEvent()->Event()->Event());
  // Check if scroll is caused when ctrl-scroll is generated from
  // mouse wheel event.
  EXPECT_EQ(blink::WebMouseWheelEvent::EventAction::kPageZoom,
            wheel_event->event_action);

  // Ack'ing the outstanding event should flush the pending event queue.
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Simulates the mouse wheel event with no modifier applied.
  event = ui::MouseWheelEvent(gfx::Vector2d(1, 1), gfx::Point(), gfx::Point(),
                              ui::EventTimeForNow(), ui::EF_NONE, 0);

  view_->OnMouseEvent(&event);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  // Since the modifiers has changed a wheel end event will be sent before
  // dispatching the wheel event.
  EXPECT_EQ(2u, events.size());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);

  // Check if scroll is caused when no modifier is applied to the
  // mouse wheel event.
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_NE(blink::WebMouseWheelEvent::EventAction::kPageZoom,
            wheel_event->event_action);

  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Simulates the scroll event with ctrl modifier applied.
  ui::ScrollEvent scroll(ui::EventType::kScroll, gfx::Point(2, 2),
                         ui::EventTimeForNow(), ui::EF_CONTROL_DOWN, 0, 5, 0, 5,
                         2);
  view_->OnScrollEvent(&scroll);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  // Since the modifiers has changed a wheel end event will be sent before
  // dispatching the wheel event.
  EXPECT_EQ(2u, events.size());
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[0]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebMouseWheelEvent::kPhaseEnded, wheel_event->phase);
  // Check if scroll is caused when ctrl-touchpad-scroll is generated
  // from scroll event.
  wheel_event = static_cast<const WebMouseWheelEvent*>(
      &events[1]->ToEvent()->Event()->Event());
  EXPECT_NE(blink::WebMouseWheelEvent::EventAction::kPageZoom,
            wheel_event->event_action);
}

// Ensures that the mapping from ui::TouchEvent to blink::WebTouchEvent doesn't
// lose track of the number of acks required.
TEST_F(RenderWidgetHostViewAuraTest, CorrectNumberOfAcksAreDispatched) {
  InitViewForFrame(parent_view_->GetNativeView());
  view_->Focus();
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->UseFakeDispatcher();

  ui::TouchEvent press1(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 0));

  view_->OnTouchEvent(&press1);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("SetFocus TouchStart", GetMessageNames(events));
  events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  ui::TouchEvent press2(ui::EventType::kTouchPressed, gfx::Point(20, 20),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 1));
  view_->OnTouchEvent(&press2);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(1u, events.size());
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  EXPECT_EQ(2U, view_->dispatcher_->GetAndResetProcessedTouchEventCount());
}

// Tests that the scroll deltas stored within the overscroll controller get
// reset at the end of the overscroll gesture even if the overscroll threshold
// isn't surpassed and the overscroll mode stays OVERSCROLL_NONE.
TEST_F(RenderWidgetHostViewAuraOverscrollTest, ScrollDeltasResetOnEnd) {
  SetUpOverscrollEnvironment();

  PressAndSetTouchActionAuto();
  // Wheel event scroll ending with mouse move.
  SimulateWheelEvent(-30, -10, 0, true,
                     WebMouseWheelEvent::kPhaseBegan);  // sent directly
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  SendNotConsumedAcks(events);
  events = GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(-30.f, overscroll_delta_x());
  EXPECT_EQ(-10.f, overscroll_delta_y());
  SimulateMouseMove(5, 10, 0);
  EXPECT_EQ(0.f, overscroll_delta_x());
  EXPECT_EQ(0.f, overscroll_delta_y());

  // A wheel event with phase ended is sent before a GSB with touchscreen
  // device.
  SimulateWheelEvent(0, 0, 0, true, WebMouseWheelEvent::kPhaseEnded);
  events = GetAndResetDispatchedMessages();
  SendNotConsumedAcks(events);

  // Scroll gesture.
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  SimulateGestureScrollUpdateEvent(-30, -5, 0);
  events = GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(-30.f, overscroll_delta_x());
  EXPECT_EQ(-5.f, overscroll_delta_y());
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollEnd,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_EQ(0.f, overscroll_delta_x());
  EXPECT_EQ(0.f, overscroll_delta_y());
  events = GetAndResetDispatchedMessages();
  SendNotConsumedAcks(events);
  ReleaseAndResetDispatchedMessages();

  // Wheel event scroll ending with a fling. This is the first wheel event after
  // touchscreen scrolling ends so it will have phase = kPhaseBegan.
  SimulateWheelEvent(5, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  // ACK the MouseWheel event
  events = GetAndResetDispatchedMessages();
  SendNotConsumedAcks(events);

  events = GetAndResetDispatchedMessages();
  SendScrollBeginAckIfNeeded(events,
                             blink::mojom::InputEventResultState::kConsumed);
  SendScrollUpdateAck(events,
                      blink::mojom::InputEventResultState::kNotConsumed);

  SimulateWheelEvent(10, -5, 0, true, WebMouseWheelEvent::kPhaseChanged);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollUpdate", GetMessageNames(events));

  SendNotConsumedAcks(events);
  EXPECT_EQ(OVERSCROLL_NONE, overscroll_mode());
  EXPECT_EQ(OverscrollSource::NONE, overscroll_source());
  EXPECT_EQ(15.f, overscroll_delta_x());
  EXPECT_EQ(-5.f, overscroll_delta_y());
  SimulateGestureFlingStartEvent(0.f, 0.1f, blink::WebGestureDevice::kTouchpad);
  // Fling controller handles GFS with touchpad source and the event doesn't get
  // queued in gesture event queue.
  EXPECT_EQ(0U, events.size());

  base::TimeTicks progress_time =
      base::TimeTicks::Now() + base::Milliseconds(17);
  // Overscroll delta will get reset at the end of the fling progress.
  while (overscroll_delta_y() != 0.f) {
    widget_host_->ProgressFlingIfNeeded(progress_time);
    progress_time += base::Milliseconds(17);
  }
}

// Verifies that `GestureEventAck()` pins the view while invoking the
// overscroll controller so a synchronous `DestroyOrDefer()` during
// `OnOverscrollModeChange()` defers teardown until `GestureEventAck()` unwinds
// and suppresses trailing `OnOverscrollUpdate()` notifications.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       GestureEventAckDefersViewDestructionDuringOverscrollModeChange) {
  SetUpOverscrollEnvironment();

  aura::Window* window = view_->GetNativeView();
  aura::WindowTracker tracker({window});
  bool callback_ran = false;
  bool window_survived_callback = false;
  bool destroy_pending_in_callback = false;

  blink::WebGestureEvent gsb = blink::SyntheticWebGestureEventBuilder::Build(
      WebInputEvent::Type::kGestureScrollBegin,
      blink::WebGestureDevice::kTouchscreen);
  view_->GestureEventAck(
      gsb, blink::mojom::InputEventResultSource::kBrowser,
      blink::mojom::InputEventResultState::kNoConsumerExists);

  FakeRenderWidgetHostViewAura* raw_view = view_.ExtractAsDangling();
  overscroll_delegate()->set_on_mode_change_callback(
      base::BindLambdaForTesting([&]() {
        callback_ran = true;
        raw_view->DestroyOrDefer();
        window_survived_callback = tracker.Contains(window);
        if (window_survived_callback) {
          destroy_pending_in_callback = raw_view->destroy_pending();
        }
      }));

  blink::WebGestureEvent gsu =
      blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
          300.0f, 0.0f, 0, blink::WebGestureDevice::kTouchscreen);
  raw_view->GestureEventAck(
      gsu, blink::mojom::InputEventResultSource::kBrowser,
      blink::mojom::InputEventResultState::kNoConsumerExists);

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(window_survived_callback);
  EXPECT_TRUE(destroy_pending_in_callback);
  EXPECT_EQ(0.0f, overscroll_delegate()->delta_x());
  EXPECT_FALSE(tracker.Contains(window));
  EXPECT_EQ(nullptr, widget_host_->GetView());
}

// Verifies that disabling the overscroll controller synchronously inside
// `OnOverscrollModeChange()` during a momentum `GestureEventAck()` does not
// dereference a null `overscroll_controller_`.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       GestureEventAckSurvivesOverscrollControllerDisable) {
  SetUpOverscrollEnvironment();

  blink::WebGestureEvent gsb = blink::SyntheticWebGestureEventBuilder::Build(
      WebInputEvent::Type::kGestureScrollBegin,
      blink::WebGestureDevice::kTouchscreen);
  view_->GestureEventAck(
      gsb, blink::mojom::InputEventResultSource::kBrowser,
      blink::mojom::InputEventResultState::kNoConsumerExists);

  blink::WebGestureEvent gsu =
      blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
          100.0f, 0.0f, 0, blink::WebGestureDevice::kTouchscreen);
  view_->GestureEventAck(
      gsu, blink::mojom::InputEventResultSource::kBrowser,
      blink::mojom::InputEventResultState::kNoConsumerExists);
  ASSERT_EQ(OVERSCROLL_EAST, overscroll_mode());

  bool disabled_in_callback = false;
  overscroll_delegate()->set_on_mode_change_callback(
      base::BindLambdaForTesting([&]() {
        disabled_in_callback = true;
        view_->SetOverscrollControllerEnabled(false);
      }));

  blink::WebGestureEvent momentum_gsu =
      blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
          -200.0f, 0.0f, 0, blink::WebGestureDevice::kTouchscreen);
  momentum_gsu.data.scroll_update.inertial_phase =
      blink::WebGestureEvent::InertialPhaseState::kMomentum;
  view_->GestureEventAck(
      momentum_gsu, blink::mojom::InputEventResultSource::kBrowser,
      blink::mojom::InputEventResultState::kNoConsumerExists);

  EXPECT_TRUE(disabled_in_callback);
  EXPECT_EQ(nullptr, view_->overscroll_controller());
}

// Verifies that `FilterInputEvent()` defers view destruction triggered
// synchronously during an overscroll mode change, and returns
// `kNotConsumed` once the view is pending destruction.
TEST_F(RenderWidgetHostViewAuraOverscrollTest,
       FilterInputEventDefersViewDestructionDuringOverscrollModeChange) {
  SetUpOverscrollEnvironment();

  aura::Window* window = view_->GetNativeView();
  aura::WindowTracker tracker({window});

  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::Build(
          WebInputEvent::Type::kGestureScrollBegin,
          blink::WebGestureDevice::kTouchpad);
  view_->GestureEventAck(scroll_begin,
                         blink::mojom::InputEventResultSource::kBrowser,
                         blink::mojom::InputEventResultState::kNotConsumed);

  blink::WebGestureEvent scroll_update =
      blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
          100.0f, 0.0f, 0, blink::WebGestureDevice::kTouchpad);
  view_->GestureEventAck(scroll_update,
                         blink::mojom::InputEventResultSource::kBrowser,
                         blink::mojom::InputEventResultState::kNotConsumed);
  ASSERT_EQ(OVERSCROLL_EAST, overscroll_mode());

  FakeRenderWidgetHostViewAura* raw_view = view_.ExtractAsDangling();
  bool callback_ran = false;
  bool window_survived_callback = false;
  bool destroy_pending_in_callback = false;
  overscroll_delegate()->set_on_mode_change_callback(
      base::BindLambdaForTesting([&]() {
        callback_ran = true;
        raw_view->DestroyOrDefer();
        window_survived_callback = tracker.Contains(window);
        if (window_survived_callback) {
          destroy_pending_in_callback = raw_view->destroy_pending();
        }
      }));

  blink::WebGestureEvent reverse_gsu =
      blink::SyntheticWebGestureEventBuilder::BuildScrollUpdate(
          -80.0f, 0.0f, 0, blink::WebGestureDevice::kTouchpad);
  // This sub-threshold reverse scroll ends the overscroll and
  // `WillHandleEvent()` consumes it, so only the `destroy_pending()` check in
  // `FilterInputEvent()` makes the result `kNotConsumed`.
  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            raw_view->FilterInputEvent(reverse_gsu));

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(window_survived_callback);
  EXPECT_TRUE(destroy_pending_in_callback);
  EXPECT_FALSE(tracker.Contains(window));
  EXPECT_EQ(nullptr, widget_host_->GetView());
}

TEST_F(RenderWidgetHostViewAuraTest, ForwardMouseEvent) {
  aura::Window* root = parent_view_->GetNativeView()->GetRootWindow();

  // Set up test delegate and window hierarchy.
  aura::test::EventCountDelegate delegate;
  std::unique_ptr<aura::Window> parent(new aura::Window(&delegate));
  parent->Init(ui::LAYER_TEXTURED);
  root->AddChild(parent.get());
  InitViewForFrame(parent.get());

  // Simulate mouse events, ensure they are forwarded to delegate.
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  view_->OnMouseEvent(&mouse_event);
  EXPECT_EQ("1 0", delegate.GetMouseButtonCountsAndReset());

  // Simulate mouse events, ensure they are forwarded to delegate.
  mouse_event = ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(1, 1),
                               gfx::Point(), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&mouse_event);
  EXPECT_EQ("0 1 0", delegate.GetMouseMotionCountsAndReset());

  // Lock the mouse, simulate, and ensure they are forwarded.
  view_->LockPointer(false /* request_unadjusted_movement */);

  mouse_event =
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0);
  view_->OnMouseEvent(&mouse_event);
  EXPECT_EQ("1 0", delegate.GetMouseButtonCountsAndReset());

  mouse_event = ui::MouseEvent(ui::EventType::kMouseMoved, gfx::Point(),
                               gfx::Point(), ui::EventTimeForNow(), 0, 0);
  view_->OnMouseEvent(&mouse_event);
  EXPECT_EQ("0 1 0", delegate.GetMouseMotionCountsAndReset());

  view_->UnlockPointer();

  // view_ will be destroyed when parent is destroyed.
  view_ = nullptr;
}

#if BUILDFLAG(IS_WIN)
namespace {

// Supplies native monitor data for ScreenWin's real DIP-to-pixel conversion.
// Cursor capture continues to use Aura's TestScreen, not the native cursor.
class PointerLockTestScreenWin : public display::win::ScreenWin {
 public:
  PointerLockTestScreenWin(const gfx::Size& display_size_in_pixels,
                           float primary_scale)
      : ScreenWin(/*initialize_from_system=*/false) {
    std::vector<display::win::internal::DisplayInfo> display_infos;
    // The primary monitor hosts the browser at the test's device scale factor.
    {
      const gfx::Rect bounds(display_size_in_pixels);
      display_infos.emplace_back(
          /*hmonitor=*/std::nullopt,
          display::win::test::CreateMonitorInfo(bounds, bounds, L"primary"),
          /*config_path=*/std::nullopt, primary_scale,
          /*text_scale_multiplier=*/1.0f,
          display::Display::kDefaultBitsPerPixel,
          /*sdr_white_level=*/1.0f, display::Display::ROTATE_0,
          /*display_frequency=*/60.0f, /*pixels_per_inch=*/gfx::Vector2dF(),
          DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER,
          /*label=*/std::string());
    }
    // The secondary monitor is to the left at a different scale to exercise
    // restoration across displays with a nonzero native origin.
    {
      const float secondary_scale = primary_scale == 2.0f ? 1.0f : 2.0f;
      const gfx::Rect bounds(gfx::Point(-display_size_in_pixels.width(), 0),
                             display_size_in_pixels);
      display_infos.emplace_back(
          /*hmonitor=*/std::nullopt,
          display::win::test::CreateMonitorInfo(bounds, bounds, L"secondary"),
          /*config_path=*/std::nullopt, secondary_scale,
          /*text_scale_multiplier=*/1.0f,
          display::Display::kDefaultBitsPerPixel,
          /*sdr_white_level=*/1.0f, display::Display::ROTATE_0,
          /*display_frequency=*/60.0f, /*pixels_per_inch=*/gfx::Vector2dF(),
          DISPLAYCONFIG_OUTPUT_TECHNOLOGY_OTHER,
          /*label=*/std::string());
    }
    UpdateFromDisplayInfos(display_infos);
  }

  using ScreenWin::GetAllDisplays;
};

}  // namespace
#endif  // BUILDFLAG(IS_WIN)

class RenderWidgetHostViewAuraPointerLockTest
    : public RenderWidgetHostViewAuraTest,
      public testing::WithParamInterface<std::tuple<bool, float>> {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatureState(
        features::kPointerLockRestoreScreenPosition,
        ShouldRestoreScreenPosition());
    RenderWidgetHostViewAuraTest::SetUp();
    aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(
        DeviceScaleFactor());
#if BUILDFLAG(IS_WIN)
    screen_win_ = std::make_unique<PointerLockTestScreenWin>(
        aura_test_helper_->GetTestScreen()
            ->GetPrimaryDisplay()
            .GetSizeInPixel(),
        DeviceScaleFactor());
#endif  // BUILDFLAG(IS_WIN)
    parent_view_->SetBounds(gfx::Rect(0, 0, 400, 300));
    InitViewForFrame(parent_view_->GetNativeView());
    view_->SetBounds(kViewBounds);
  }

  void TearDown() override {
    view_->UnlockPointer();
    RenderWidgetHostViewAuraTest::TearDown();
#if BUILDFLAG(IS_WIN)
    screen_win_.reset();
#endif  // BUILDFLAG(IS_WIN)
  }

 protected:
  static constexpr gfx::Rect kViewBounds{40, 40, 200, 160};
  static constexpr gfx::Point kPositionInWidget{80, 60};

  bool ShouldRestoreScreenPosition() const { return std::get<0>(GetParam()); }
  float DeviceScaleFactor() const { return std::get<1>(GetParam()); }

  gfx::Point ScreenPosition(const gfx::Point& position_in_widget) const {
    gfx::Point position_in_screen = position_in_widget;
    wm::ConvertPointToScreen(view_->GetNativeView(), &position_in_screen);
    return position_in_screen;
  }

  void SendMouseMove(const gfx::Point& position_in_widget) {
    const gfx::Point position_in_screen = ScreenPosition(position_in_widget);
    aura::Env::GetInstance()->SetLastMouseLocation(position_in_screen);
    gfx::Point position_in_root = position_in_screen;
    wm::ConvertPointFromScreen(view_->GetNativeView()->GetRootWindow(),
                               &position_in_root);
    ui::MouseEvent event(ui::EventType::kMouseMoved, position_in_widget,
                         position_in_root, ui::EventTimeForNow(), 0, 0);
    view_->OnMouseEvent(&event);
  }

  void ExpectRestorationAt(const gfx::Point& position_in_screen) {
    // Inspect the requested host position, not the shared native OS cursor.
    EXPECT_EQ(gfx::ScaleToFlooredPoint(position_in_screen, DeviceScaleFactor()),
              aura::test::QueryLatestMousePositionRequestInHost(
                  view_->GetNativeView()->GetHost()));
  }

#if BUILDFLAG(IS_WIN)
  std::unique_ptr<PointerLockTestScreenWin> screen_win_;
#endif  // BUILDFLAG(IS_WIN)

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RenderWidgetHostViewAuraPointerLockTest,
                         testing::Combine(testing::Bool(),
                                          testing::Values(1.0f, 1.25f, 2.0f)));

TEST_P(RenderWidgetHostViewAuraPointerLockTest, RestoreWithoutWindowMovement) {
  SendMouseMove(kPositionInWidget);
  const gfx::Point original_position = ScreenPosition(kPositionInWidget);

  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();

  ExpectRestorationAt(original_position);
}

TEST_P(RenderWidgetHostViewAuraPointerLockTest,
       RestoreOnDisplayWithDifferentScale) {
  auto* screen = aura_test_helper_->GetTestScreen();
  const display::Display primary_display = screen->GetPrimaryDisplay();
  const gfx::Point secondary_origin(-primary_display.GetSizeInPixel().width(),
                                    0);
#if BUILDFLAG(IS_WIN)
  ASSERT_EQ(2u, screen_win_->GetAllDisplays().size());
  const display::Display cursor_display = screen_win_->GetAllDisplays()[1];
#else
  const float secondary_scale = DeviceScaleFactor() == 2.0f ? 1.0f : 2.0f;
  display::Display cursor_display(primary_display.id() + 1);
  cursor_display.SetScaleAndBounds(
      secondary_scale,
      gfx::Rect(secondary_origin, primary_display.GetSizeInPixel()));
  cursor_display.set_native_origin(secondary_origin);
#endif  // BUILDFLAG(IS_WIN)
  ASSERT_NE(DeviceScaleFactor(), cursor_display.device_scale_factor());
  ASSERT_LT(cursor_display.bounds().x(), 0);
  screen->display_list().AddDisplay(cursor_display,
                                    display::DisplayList::Type::NOT_PRIMARY);

  auto* window_host = view_->GetNativeView()->GetHost();
  gfx::Rect host_bounds = window_host->GetBoundsInPixels();
  host_bounds.Offset(40, 40);
  window_host->SetBoundsInPixels(host_bounds);
  // The Windows Aura test host reports client-relative bounds with origin
  // (0, 0), so use the reported bounds rather than the requested bounds.
  host_bounds = window_host->GetBoundsInPixels();
  SendMouseMove(kPositionInWidget);

  // These offsets expose rounding if restoration passes through host DIPs.
  const gfx::Point kOffsetInCursorDisplay(81, 61);
  const gfx::Point cursor_in_screen_dips =
      cursor_display.bounds().origin() +
      kOffsetInCursorDisplay.OffsetFromOrigin();
  aura::Env::GetInstance()->SetLastMouseLocation(cursor_in_screen_dips);
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();

  // Scale only the offset within the destination display, not its origin.
  const gfx::Point cursor_in_screen_pixels =
      secondary_origin +
      gfx::ScaleToFlooredPoint(kOffsetInCursorDisplay,
                               cursor_display.device_scale_factor())
          .OffsetFromOrigin();
  const gfx::Point expected_position_in_host =
      ShouldRestoreScreenPosition()
          ? cursor_in_screen_pixels - host_bounds.origin().OffsetFromOrigin()
          : gfx::ScaleToFlooredPoint(
                kViewBounds.origin() + kPositionInWidget.OffsetFromOrigin(),
                DeviceScaleFactor());
  EXPECT_EQ(expected_position_in_host,
            aura::test::QueryLatestMousePositionRequestInHost(window_host));
}

TEST_P(RenderWidgetHostViewAuraPointerLockTest, RestoreAfterWindowMovement) {
  SendMouseMove(kPositionInWidget);
  const gfx::Point original_position = ScreenPosition(kPositionInWidget);
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));

  gfx::Rect moved_bounds = kViewBounds;
  moved_bounds.Offset(60, 40);
  view_->SetBounds(moved_bounds);
  view_->UnlockPointer();

  ExpectRestorationAt(ShouldRestoreScreenPosition()
                          ? original_position
                          : ScreenPosition(kPositionInWidget));
}

// A keyboard request can acquire lock with the cursor outside the view and the
// last mouse event in the view reporting an outdated position.
TEST_P(RenderWidgetHostViewAuraPointerLockTest,
       RestoreOutsideViewWithStaleMouseEvent) {
  SendMouseMove(kPositionInWidget);
  const gfx::Point previous_position = ScreenPosition(kPositionInWidget);
  const gfx::Point outside_position =
      kViewBounds.bottom_right() + gfx::Vector2d(40, 40);
  aura::Env::GetInstance()->SetLastMouseLocation(outside_position);

  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();

  ExpectRestorationAt(ShouldRestoreScreenPosition() ? outside_position
                                                    : previous_position);
}

TEST_P(RenderWidgetHostViewAuraPointerLockTest, RestoreWithoutPriorMouseEvent) {
  const gfx::Point outside_position =
      kViewBounds.bottom_right() + gfx::Vector2d(40, 40);
  aura::Env::GetInstance()->SetLastMouseLocation(outside_position);

  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();

  ExpectRestorationAt(ShouldRestoreScreenPosition() ? outside_position
                                                    : kViewBounds.origin());
}

TEST_P(RenderWidgetHostViewAuraPointerLockTest, RestoreOutsideResizedView) {
  const gfx::Point position_in_widget =
      kPositionInWidget + gfx::Vector2d(80, 60);
  SendMouseMove(position_in_widget);
  const gfx::Point original_position = ScreenPosition(position_in_widget);
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));

  gfx::Rect resized_bounds = kViewBounds;
  resized_bounds.Offset(60, 40);
  resized_bounds.set_size(gfx::Size(40, 40));
  view_->SetBounds(resized_bounds);
  ASSERT_FALSE(view_->GetViewBounds().Contains(original_position));
  view_->UnlockPointer();

  ExpectRestorationAt(ShouldRestoreScreenPosition()
                          ? original_position
                          : ScreenPosition(position_in_widget));
}

TEST_P(RenderWidgetHostViewAuraPointerLockTest,
       RepeatedLockPreservesOriginalPosition) {
  SendMouseMove(kPositionInWidget);
  const gfx::Point last_event_position = ScreenPosition(kPositionInWidget);
  const gfx::Point original_position =
      last_event_position + gfx::Vector2d(40, 40);
  aura::Env::GetInstance()->SetLastMouseLocation(original_position);
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));

  aura::Env::GetInstance()->SetLastMouseLocation(original_position +
                                                 gfx::Vector2d(20, 20));
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();
  ExpectRestorationAt(ShouldRestoreScreenPosition() ? original_position
                                                    : last_event_position);

  // A new lock session must capture a new position.
  const gfx::Point next_position = kPositionInWidget + gfx::Vector2d(20, 20);
  SendMouseMove(next_position);
  const gfx::Point next_event_position = ScreenPosition(next_position);
  const gfx::Point next_restore_position =
      next_event_position + gfx::Vector2d(60, 40);
  aura::Env::GetInstance()->SetLastMouseLocation(next_restore_position);
  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            view_->LockPointer(/*request_unadjusted_movement=*/false));
  view_->UnlockPointer();
  ExpectRestorationAt(ShouldRestoreScreenPosition() ? next_restore_position
                                                    : next_event_position);
}

TEST_F(RenderWidgetHostViewAuraTest, MouseEventsHandled) {
  InitViewForFrame(nullptr);

  // Simulate mouse event, ensure it is dispatched.
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  view_->OnMouseEvent(&mouse_event);
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_FALSE(events.empty());  // No point continuing test if this is broken
  EXPECT_EQ("MouseDown", GetMessageNames(events));

  // Now simulate again but pre-handle the event.
  render_widget_host_delegate()->set_pre_handle_mouse_event_result(true);
  mouse_event =
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0);
  view_->OnMouseEvent(&mouse_event);

  // view_ will be destroyed when parent is destroyed. Reset now in case assert
  // below fails.
  view_ = nullptr;

  // The pre-handle phase should have seen the event.
  const blink::WebMouseEvent* pre_handled_event =
      render_widget_host_delegate()->last_mouse_event();
  ASSERT_TRUE(pre_handled_event);
  EXPECT_EQ(1, pre_handled_event->ClickCount());

  // The event should not have actually been dispatched.
  events = GetAndResetDispatchedMessages();
  EXPECT_TRUE(events.empty());
}

TEST_F(RenderWidgetHostViewAuraTest, GestureEventsHandled) {
  InitViewForFrame(nullptr);

  // Simulate gesture event, ensure it is dispatched.
  ui::GestureEventDetails gesture_tap_down_details(
      ui::EventType::kGestureTapDown);
  gesture_tap_down_details.set_is_source_touch_event_set_blocking(true);
  gesture_tap_down_details.set_device_type(
      ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  ui::GestureEvent gesture_tap_down(2, 2, 0, ui::EventTimeForNow(),
                                    gesture_tap_down_details);
  view_->OnGestureEvent(&gesture_tap_down);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  ASSERT_FALSE(events.empty());  // No point continuing test if this is broken.
  EXPECT_EQ("GestureTapDown", GetMessageNames(events));

  // Now simulate again but pre-handle the event.
  render_widget_host_delegate()->set_pre_handle_gesture_event_result(true);
  gesture_tap_down = ui::GestureEvent(2, 2, 0, ui::EventTimeForNow(),
                                      gesture_tap_down_details);
  view_->OnGestureEvent(&gesture_tap_down);
  base::RunLoop().RunUntilIdle();

  // view_ will be destroyed when parent is destroyed. Reset now in case assert
  // below fails.
  view_ = nullptr;

  // The pre-handle phase should have seen the event.
  const blink::WebGestureEvent* pre_handled_event =
      render_widget_host_delegate()->last_gesture_event();
  ASSERT_TRUE(pre_handled_event);
  EXPECT_EQ(WebInputEvent::Type::kGestureTapDown, pre_handled_event->GetType());

  // The event should not have actually been dispatched.
  events = GetAndResetDispatchedMessages();
  EXPECT_TRUE(events.empty());
}

#if BUILDFLAG(IS_WIN)
class MockWindowEventTarget : public ui::WindowEventTarget {
 public:
  MockWindowEventTarget() = default;

  MockWindowEventTarget(const MockWindowEventTarget&) = delete;
  MockWindowEventTarget& operator=(const MockWindowEventTarget&) = delete;

  LRESULT HandleMouseMessage(unsigned int message,
                             WPARAM w_param,
                             LPARAM l_param,
                             bool* handled) override {
    return S_OK;
  }

  bool ShouldPreventMouseActivate(unsigned int mouse_msg) const override {
    last_mouse_activate_msg_ = mouse_msg;
    return prevent_mouse_activate_;
  }

  LRESULT HandlePointerMessage(unsigned int message,
                               WPARAM w_param,
                               LPARAM l_param,
                               bool* handled) override {
    handle_pointer_count_++;
    if (on_handle_pointer_) {
      on_handle_pointer_.Run(message);
    }
    return S_OK;
  }

  LRESULT HandleKeyboardMessage(unsigned int message,
                                WPARAM w_param,
                                LPARAM l_param,
                                bool* handled) override {
    return S_OK;
  }

  LRESULT HandleTouchMessage(unsigned int message,
                             WPARAM w_param,
                             LPARAM l_param,
                             bool* handled) override {
    return S_OK;
  }

  LRESULT HandleInputMessage(unsigned int message,
                             WPARAM w_param,
                             LPARAM l_param,
                             bool* handled) override {
    return S_OK;
  }

  LRESULT HandleScrollMessage(unsigned int message,
                              WPARAM w_param,
                              LPARAM l_param,
                              bool* handled) override {
    return S_OK;
  }

  LRESULT HandleNcHitTestMessage(unsigned int message,
                                 WPARAM w_param,
                                 LPARAM l_param,
                                 bool* handled) override {
    return S_OK;
  }

  void ApplyPinchZoomScale(float scale) override {}
  void ApplyPinchZoomBegin() override {}
  void ApplyPinchZoomEnd() override {}
  void ApplyPanGestureScroll(int scroll_x, int scroll_y) override {}
  void ApplyPanGestureFling(int scroll_x, int scroll_y) override {}
  void ApplyPanGestureScrollBegin(int scroll_x, int scroll_y) override {}
  void ApplyPanGestureFlingBegin() override {}
  void ApplyPanGestureFlingEnd() override {}
  void ApplyPanGestureScrollEnd(bool tranisitioning_to_pinch) override {}

  uint32_t handle_pointer_count_ = 0;
  bool prevent_mouse_activate_ = false;
  mutable unsigned int last_mouse_activate_msg_ = 0;
  base::RepeatingCallback<void(unsigned int message)> on_handle_pointer_;
};

// On Windows, a native HWND (Chrome_RenderWidgetHostHWND) forwards mouse events
// to the browser window so that they can reach the tooltip controller. Since we
// reparent this HWND when the view is occluded, some mouse exits might not be
// forwarded, resulting in stuck tooltips. Test that tooltips are cleared.
TEST_F(RenderWidgetHostViewAuraTest, OcclusionHidesTooltip) {
  // Give the host window an event target, which allows the view to create the
  // LegacyRenderWidgetHostHWND Chrome_RenderWidgetHostHWND window.
  MockWindowEventTarget event_target;
  auto prop_window_target = std::make_unique<ui::ViewProp>(
      parent_view_->GetHostWindowHWND(),
      ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&event_target));

  // Initialize the view.
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  EXPECT_TRUE(legacy_render_widget_host_HWND());

  // Simulate a tooltip.
  std::u16string tooltip_text(u"The tooltip!");
  view_->UpdateTooltipUnderCursor(tooltip_text);
  EXPECT_FALSE(widget_host_->IsHidden());
  EXPECT_EQ(tooltip_text, view_->tooltip_);

  // Simulate occlusion, which should clear the tooltip.
  view_->WasOccluded();
  EXPECT_TRUE(widget_host_->IsHidden());
  EXPECT_EQ(std::u16string(), view_->tooltip_);
}

TEST_F(RenderWidgetHostViewAuraTest, LegacyRenderWidgetHostHWNDAuraLookup) {
  // Give the host window an event target, which allows the view to create the
  // LegacyRenderWidgetHostHWND Chrome_RenderWidgetHostHWND window.
  MockWindowEventTarget event_target;
  auto prop_window_target = std::make_unique<ui::ViewProp>(
      parent_view_->GetHostWindowHWND(),
      ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&event_target));

  // Initialize the view.
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ASSERT_TRUE(legacy_render_widget_host_HWND());
  HWND hwnd = legacy_render_widget_host_HWND()->hwnd();
  EXPECT_TRUE(hwnd);
  auto* window_tree_host = aura::WindowTreeHost::GetForAcceleratedWidget(hwnd);
  EXPECT_TRUE(window_tree_host);
  EXPECT_EQ(view_->GetNativeView()->GetHost(), window_tree_host);
}

// This test ensures that if the RWHVA is hidden because of occlusion during
// an ongoing touch sequence, all WM_POINTER* messages are handled by the
// WindowEventTarget that handled WM_POINTERDOWN. Similar issue as
// OcclusionHidesTooltip.
TEST_F(RenderWidgetHostViewAuraTest,
       LegacyRenderWidgetHostHWNDPointerEventsWhileHidden) {
  // Give the host window an event target, which allows the view to create the
  // LegacyRenderWidgetHostHWND Chrome_RenderWidgetHostHWND window.
  MockWindowEventTarget event_target;
  auto prop_window_target = std::make_unique<ui::ViewProp>(
      parent_view_->GetHostWindowHWND(),
      ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&event_target));

  // Initialize the view.
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Test scenario: 2 touch points, hide the view after down, show the view
  // after the 1st touch point up, hide the view again, then show after 2nd
  // touch point up. All events should be handled by the same target.
  const uint32_t pointer_id_a = 1;
  const uint32_t pointer_id_b = 2;
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERDOWN, pointer_id_a, 0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERDOWN, pointer_id_b, 0);
  view_->Hide();
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id_a,
                                              0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id_b,
                                              0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUP, pointer_id_a, 0);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id_b,
                                              0);
  view_->Hide();
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id_b,
                                              0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUP, pointer_id_b, 0);
  EXPECT_EQ(8, event_target.handle_pointer_count_);

  // Check that on reparent pointer events are handled by new parent ie. verify
  // pointer re-route behavior is not persistent.
  class TestParentWindow : public gfx::WindowImpl {
   public:
    TestParentWindow() = default;
    TestParentWindow(const TestParentWindow&) = delete;
    TestParentWindow& operator=(const TestParentWindow&) = delete;
    ~TestParentWindow() override = default;
    BOOL ProcessWindowMessage(HWND window,
                              UINT message,
                              WPARAM w_param,
                              LPARAM l_param,
                              LRESULT& result,
                              DWORD msg_map_id = 0) override {
      // Keep default processing minimal; no special handling needed.
      return FALSE;  // Not handled.
    }
  };

  TestParentWindow new_parent_window;
  new_parent_window.Init(nullptr, gfx::Rect());
  ASSERT_TRUE(new_parent_window.hwnd());

  MockWindowEventTarget new_event_target;
  auto new_prop_window_target = std::make_unique<ui::ViewProp>(
      new_parent_window.hwnd(), ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&new_event_target));

  legacy_render_widget_host_HWND()->UpdateParent(new_parent_window.hwnd());

  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERDOWN, pointer_id_a, 0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id_a,
                                              0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUP, pointer_id_a, 0);
  EXPECT_EQ(3, new_event_target.handle_pointer_count_);
}

// Ensures that if the view is hidden synchronously while handling
// WM_POINTERDOWN, the rest of the pointer sequence is still routed to the
// pre-hide WindowEventTarget and cleaned up on WM_POINTERUP.
TEST_F(RenderWidgetHostViewAuraTest,
       LegacyRenderWidgetHostHWNDHiddenDuringPointerDown) {
  MockWindowEventTarget event_target;
  auto prop_window_target = std::make_unique<ui::ViewProp>(
      parent_view_->GetHostWindowHWND(),
      ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&event_target));

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  event_target.on_handle_pointer_ =
      base::BindLambdaForTesting([&](unsigned int message) {
        if (message == WM_POINTERDOWN) {
          view_->Hide();
        }
      });

  const uint32_t pointer_id = 1;
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERDOWN, pointer_id, 0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUP, pointer_id, 0);
  EXPECT_EQ(2u, event_target.handle_pointer_count_);

  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERDOWN, pointer_id, 0);
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUP, pointer_id, 0);
  EXPECT_EQ(4u, event_target.handle_pointer_count_);

  // Once all pointers are up, hiding the view should not reroute subsequent
  // pointer events to the pre-hide parent.
  event_target.on_handle_pointer_.Reset();
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->Hide();
  legacy_render_widget_host_HWND()->OnPointer(WM_POINTERUPDATE, pointer_id, 0);
  EXPECT_EQ(4u, event_target.handle_pointer_count_);
}

TEST_F(RenderWidgetHostViewAuraTest,
       LegacyRenderWidgetHostHWNDMouseActivateConsultsEventTarget) {
  MockWindowEventTarget event_target;
  auto prop_window_target = std::make_unique<ui::ViewProp>(
      parent_view_->GetHostWindowHWND(),
      ui::WindowEventTarget::kWin32InputEventTarget,
      static_cast<ui::WindowEventTarget*>(&event_target));

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ASSERT_TRUE(legacy_render_widget_host_HWND());

  HWND hwnd = legacy_render_widget_host_HWND()->hwnd();
  EXPECT_EQ(MA_ACTIVATE, ::SendMessage(hwnd, WM_MOUSEACTIVATE, 0,
                                       MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)));
  EXPECT_EQ(static_cast<unsigned int>(WM_LBUTTONDOWN),
            event_target.last_mouse_activate_msg_);

  // When `WindowEventTarget::ShouldPreventMouseActivate()` requests preventing
  // activation, return `MA_NOACTIVATE` without prematurely removing
  // `kIgnoreTouchMouseActivateForWindow` (the window property that prevents a
  // single touch-triggered activation).
  event_target.prevent_mouse_activate_ = true;
  ASSERT_TRUE(::SetProp(hwnd, ui::kIgnoreTouchMouseActivateForWindow,
                        reinterpret_cast<HANDLE>(true)));
  EXPECT_EQ(MA_NOACTIVATE, ::SendMessage(hwnd, WM_MOUSEACTIVATE, 0,
                                         MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)));
  EXPECT_EQ(static_cast<unsigned int>(WM_LBUTTONDOWN),
            event_target.last_mouse_activate_msg_);
  EXPECT_NE(nullptr, ::GetProp(hwnd, ui::kIgnoreTouchMouseActivateForWindow));

  // Once `WindowEventTarget::ShouldPreventMouseActivate()` stops preventing
  // activation, `kIgnoreTouchMouseActivateForWindow` still prevents one
  // activation and is then removed so normal activation resumes.
  event_target.prevent_mouse_activate_ = false;
  EXPECT_EQ(MA_NOACTIVATE, ::SendMessage(hwnd, WM_MOUSEACTIVATE, 0,
                                         MAKELPARAM(HTCLIENT, WM_RBUTTONDOWN)));
  EXPECT_EQ(static_cast<unsigned int>(WM_RBUTTONDOWN),
            event_target.last_mouse_activate_msg_);
  EXPECT_EQ(nullptr, ::GetProp(hwnd, ui::kIgnoreTouchMouseActivateForWindow));
  EXPECT_EQ(MA_ACTIVATE, ::SendMessage(hwnd, WM_MOUSEACTIVATE, 0,
                                       MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)));
}
#endif

// Verify that SetBounds/SetSize does not re-entrantly invoke InternalSetBounds
// a second time via OnBoundsChanged when kPreventReentrantInternalSetBounds is
// enabled, while still syncing direct window()->SetBounds() calls.
TEST_F(RenderWidgetHostViewAuraTest, SetBoundsDoesNotReenterInternalSetBounds) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Force CanSynchronizeVisualProperties() to return false so
  // visual_properties_ack_pending_ does not short-circuit a second call.
  view_->needs_to_update_display_metrics_ = true;

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kPreventReentrantInternalSetBounds);
    view_->can_synchronize_visual_properties_count_ = 0;

    view_->SetBounds(gfx::Rect(0, 0, 150, 150));
    EXPECT_EQ(2u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(150, 150), view_->GetViewBounds().size());

    view_->SetSize(gfx::Size(250, 250));
    EXPECT_EQ(4u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(250, 250), view_->GetViewBounds().size());

    view_->window()->SetBounds(gfx::Rect(0, 0, 350, 350));
    EXPECT_EQ(5u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(350, 350), view_->GetViewBounds().size());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kPreventReentrantInternalSetBounds);
    view_->can_synchronize_visual_properties_count_ = 0;

    view_->SetBounds(gfx::Rect(0, 0, 200, 200));
    EXPECT_EQ(1u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(200, 200), view_->GetViewBounds().size());

    view_->SetSize(gfx::Size(300, 300));
    EXPECT_EQ(2u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(300, 300), view_->GetViewBounds().size());

    // Direct window()->SetBounds() must still sync visual properties once.
    view_->window()->SetBounds(gfx::Rect(0, 0, 400, 400));
    EXPECT_EQ(3u, view_->can_synchronize_visual_properties_count_);
    EXPECT_EQ(gfx::Size(400, 400), view_->GetViewBounds().size());
  }
}

// Test that we elide touchpad pinch gesture steams consisting of only begin
// and end events.
TEST_F(RenderWidgetHostViewAuraTest, ElideEmptyTouchpadPinchSequence) {
  ui::GestureEventDetails begin_details(ui::EventType::kGesturePinchBegin);
  begin_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHPAD);
  ui::GestureEvent begin_event(0, 0, 0, ui::EventTimeForNow(), begin_details);

  ui::GestureEventDetails update_details(ui::EventType::kGesturePinchUpdate);
  update_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHPAD);
  update_details.set_scale(1.23);
  ui::GestureEvent update_event(0, 0, 0, ui::EventTimeForNow(), update_details);

  ui::GestureEventDetails end_details(ui::EventType::kGesturePinchEnd);
  end_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHPAD);
  ui::GestureEvent end_event(0, 0, 0, ui::EventTimeForNow(), end_details);

  view_->OnGestureEvent(&begin_event);
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  // Since we don't know if we'll have GesturePinchUpdates at this point, the
  // GesturePinchBegin should not be sent yet.
  EXPECT_EQ(0U, events.size());

  view_->OnGestureEvent(&update_event);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));

  // If the page consumes the update, then no GesturePinchUpdate is sent and
  // we continue to postpone sending the GesturePinchBegin.
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(0U, events.size());

  view_->OnGestureEvent(&end_event);
  base::RunLoop().RunUntilIdle();
  events = GetAndResetDispatchedMessages();
  // Since we have not sent any GesturePinchUpdates by the time we get to the
  // end of the pinch, the GesturePinchBegin and GesturePinchEnd events should
  // be elided.
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
}

TEST_F(RenderWidgetHostViewAuraTest,
       TouchpadScrollThenPinchFiresImmediateScrollEnd) {
  // Set the max_time_between_phase_ended_and_momentum_phase_began timer
  // timeout to a large value to make sure that the timer is still running
  // when the wheel event with phase == end is sent.
  view_->event_handler()
      ->set_max_time_between_phase_ended_and_momentum_phase_began(
          TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  ui::ScrollEvent begin_scroll(
      ui::EventType::kScroll, gfx::Point(2, 2), ui::EventTimeForNow(), 0, 2, 2,
      2, 2, 2, ui::EventMomentumPhase::NONE, ui::ScrollEventPhase::kBegan);
  view_->OnScrollEvent(&begin_scroll);
  base::RunLoop().RunUntilIdle();

  // If a pinch is coming next, then a ScrollEvent is created with
  // momentum_phase == BLOCKED so that the end phase event can be dispatched
  // immediately, rather than scheduling for later dispatch.
  ui::ScrollEvent end_scroll_with_pinch_next(
      ui::EventType::kScroll, gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
      0, 0, 2, ui::EventMomentumPhase::BLOCKED, ui::ScrollEventPhase::kEnd);
  view_->OnScrollEvent(&end_scroll_with_pinch_next);
  base::RunLoop().RunUntilIdle();

  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(5U, events.size());
  EXPECT_EQ(
      "GestureScrollBegin GestureScrollUpdate MouseWheel GestureScrollEnd "
      "MouseWheel",
      GetMessageNames(events));
  EXPECT_FALSE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());

  const WebMouseWheelEvent* wheel_event =
      static_cast<const WebMouseWheelEvent*>(
          &events[4]->ToEvent()->Event()->Event());
  EXPECT_EQ(blink::WebMouseWheelEvent::kPhaseBlocked,
            wheel_event->momentum_phase);

  // Now, try the same thing as above, but without knowing if pinch is next.
  ui::ScrollEvent begin_scroll2(
      ui::EventType::kScroll, gfx::Point(2, 2), ui::EventTimeForNow(), 0, 2, 2,
      2, 2, 2, ui::EventMomentumPhase::NONE, ui::ScrollEventPhase::kBegan);
  view_->OnScrollEvent(&begin_scroll2);
  base::RunLoop().RunUntilIdle();

  // If its unknown what is coming next, set the event momentum_phase to NONE.
  // This results in the phase end event being scheduled for dispatch, but not
  // ultimately dispatched in this test.
  ui::ScrollEvent end_scroll_with_momentum_next_maybe(
      ui::EventType::kScroll, gfx::Point(2, 2), ui::EventTimeForNow(), 0, 0, 0,
      0, 0, 2, ui::EventMomentumPhase::NONE, ui::ScrollEventPhase::kEnd);
  view_->OnScrollEvent(&end_scroll_with_momentum_next_maybe);
  base::RunLoop().RunUntilIdle();

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel", GetMessageNames(events));
  events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(4U, events.size());
  EXPECT_EQ(
      "GestureScrollBegin GestureScrollUpdate MouseWheel GestureScrollEnd",
      GetMessageNames(events));
  EXPECT_TRUE(GetMouseWheelPhaseHandler()->HasPendingWheelEndEvent());
}

TEST_F(RenderWidgetHostViewAuraTest, GestureTapFromStylusHasPointerType) {
  // TODO(flackr): This test fails as the gesture events are not generated
  // unless the `view_` is parented directly to the root window.
  InitViewForFrame(parent_view_->GetNativeView()->GetRootWindow());
  view_->Focus();
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  aura::Window* root = view_->GetNativeView()->GetRootWindow();
  root->SetTargetHandler(view_);

  ui::test::EventGenerator generator(root, root->bounds().CenterPoint());

  // Simulate touch press and release to generate a GestureTap.
  generator.EnterPenPointerMode();
  generator.PressTouch();
  widget_host_->SetTouchActionFromMain(cc::TouchAction::kAuto);
  generator.ReleaseTouch();
  base::RunLoop().RunUntilIdle();
  MockWidgetInputHandler::MessageVector events =
      GetAndResetDispatchedMessages();
  EXPECT_EQ("SetFocus TouchStart TouchEnd", GetMessageNames(events));
  SendNotConsumedAcks(events);

  // GestureTap event should have correct pointer type.
  events = GetAndResetDispatchedMessages();
  EXPECT_EQ(
      "GestureBegin GestureTapDown GestureShowPress GestureTap GestureEnd",
      GetMessageNames(events));
  const WebGestureEvent* gesture_event = static_cast<const WebGestureEvent*>(
      &events[3]->ToEvent()->Event()->Event());
  EXPECT_EQ(WebInputEvent::Type::kGestureTap, gesture_event->GetType());
  EXPECT_EQ(blink::WebPointerProperties::PointerType::kPen,
            gesture_event->primary_pointer_type);
}

TEST_F(RenderWidgetHostViewAuraTest, TouchpadResendsFilteredGSB) {
  view_->event_handler()->set_mouse_wheel_wheel_phase_handler_timeout(
      TestTimeouts::action_max_timeout());

  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Simulate the browser paint-holding stage. This is a bit hacky since the
  // mock RWHI is self_owned, so it has already called InputRouter::MakeActive
  // during test setup (RWHI::SetView).
  widget_host_->input_router()->MakeInactiveForTesting();

  // Try to scroll the page.
  auto wheel_event = blink::SyntheticWebMouseWheelEventBuilder::Build(
      0, 0, 0, 100, 0, ui::ScrollGranularity::kScrollByPrecisePixel);
  wheel_event.phase = WebMouseWheelEvent::kPhaseBegan;
  widget_host_->ForwardWheelEvent(wheel_event);
  base::RunLoop().RunUntilIdle();

  // Events are filtered by paint holding.
  EXPECT_EQ(0, GetAndResetDispatchedMessages().size());
  auto* render_input_router = widget_host_->GetRenderInputRouter();
  EXPECT_FALSE(render_input_router->IsWheelScrollInProgress());

  // Simulate the end of browser paint-holding that makes InputRouter active.
  widget_host_->input_router()->MakeActive();

  // The wheel is PhaseChanged but it should synthesize a GestureScrollBegin.
  wheel_event.phase = WebMouseWheelEvent::kPhaseChanged;
  widget_host_->ForwardWheelEvent(wheel_event);
  base::RunLoop().RunUntilIdle();

  // Now we are scrolling.
  EXPECT_TRUE(render_input_router->IsWheelScrollInProgress());
  auto events = GetAndResetDispatchedMessages();
  EXPECT_EQ("MouseWheel GestureScrollBegin GestureScrollUpdate",
            GetMessageNames(events));
  SendNotConsumedAcks(events);
}

// Test that the rendering timeout for newly loaded content fires when enough
// time passes without receiving a new compositor frame.
// TODO(crbug.com/40775652): This test is flaky on "Linux ASan LSan Tests
// (1)"
#if BUILDFLAG(IS_LINUX)
#define MAYBE_NewContentRenderingTimeout DISABLED_NewContentRenderingTimeout
#else
#define MAYBE_NewContentRenderingTimeout NewContentRenderingTimeout
#endif
TEST_F(RenderWidgetHostViewAuraTest, MAYBE_NewContentRenderingTimeout) {
  constexpr base::TimeDelta kTimeout = base::Microseconds(10);

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  widget_host_->SetNewContentRenderingTimeoutForTesting(kTimeout);

  viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id0.is_valid());

  // No LocalSurfaceId will be allocated if the view is hidden during
  // naviagtion.
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  // No new LocalSurfaceId should be allocated for the first navigation and the
  // timer should not fire.
  view_->OnOldViewDidNavigatePreCommit();
  widget_host_->DidNavigate();
  widget_host_->InitializePaintHolding(true);
  viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  EXPECT_EQ(id0, id1);
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), 2 * kTimeout);
    run_loop.Run();
  }

  EXPECT_TRUE(widget_host_->new_content_rendering_timeout_fired());
  widget_host_->reset_new_content_rendering_timeout_fired();

  // Start the timer. Verify that a new LocalSurfaceId is allocated.
  view_->OnOldViewDidNavigatePreCommit();
  widget_host_->DidNavigate();
  widget_host_->InitializePaintHolding(true);
  viz::LocalSurfaceId id2 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id2.is_valid());
  EXPECT_LT(id1.parent_sequence_number(), id2.parent_sequence_number());

  // The renderer submits a frame to the old LocalSurfaceId. The timer should
  // still fire.
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), 2 * kTimeout);
    run_loop.Run();
  }
  EXPECT_TRUE(widget_host_->new_content_rendering_timeout_fired());
  widget_host_->reset_new_content_rendering_timeout_fired();
}

// Runs the steps of a navigation commit that reuses `view`, in production
// order: WebContentsImpl::DidNavigateMainFramePreCommit(),
// WebContentsImpl::PrimaryMainFrameCommitted(), then
// RenderWidgetHostImpl::DidNavigate().
void CommitNavigation(FakeRenderWidgetHostViewAura* view,
                      RenderWidgetHostImpl* widget_host) {
  view->OnOldViewDidNavigatePreCommit();
  view->ShowWithVisibility(PageVisibilityState::kVisible);
  widget_host->DidNavigate();
}

// A view that has shown no content keeps the LocalSurfaceId it already embeds
// across its first navigation, so the browser does not depend on a surface the
// renderer never submits to.
TEST_F(RenderWidgetHostViewAuraTest,
       FirstNavigationKeepsLocalSurfaceIdWithoutContent) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  ASSERT_TRUE(id0.is_valid());
  const viz::SurfaceId primary0 =
      *view_->GetNativeView()->layer()->AsSurface()->GetSurfaceId();
  EXPECT_EQ(id0, primary0.local_surface_id());

  CommitNavigation(view_, widget_host_);

  EXPECT_EQ(id0, view_->GetLocalSurfaceId());
  EXPECT_EQ(primary0,
            *view_->GetNativeView()->layer()->AsSurface()->GetSurfaceId());

  // The re-embed of `id0` completes the navigation in the
  // DelegatedFrameHost, which then falls back to `id0` without evicting it.
  DelegatedFrameHost* dfh = view_->delegated_frame_host();
  EXPECT_FALSE(dfh->GetPreNavigationSurfaceIdForTesting().is_valid());
  EXPECT_EQ(
      id0,
      dfh->GetFirstSurfaceIdAfterNavigationForTesting().local_surface_id());
  dfh->ResetFallbackToFirstNavigationSurface();
  EXPECT_EQ(id0, dfh->GetFallbackSurfaceIdForTesting().local_surface_id());
  // Eviction would invalidate the view's id.
  EXPECT_EQ(id0, view_->GetLocalSurfaceId());
  EXPECT_TRUE(dfh->HasPrimarySurface());
}

// A first navigation while hidden still drops the LocalSurfaceId, and the
// next show allocates a new one, as for any hidden navigation.
TEST_F(RenderWidgetHostViewAuraTest,
       HiddenFirstNavigationInvalidatesLocalSurfaceId) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  ASSERT_TRUE(id0.is_valid());
  view_->Hide();

  view_->OnOldViewDidNavigatePreCommit();
  widget_host_->DidNavigate();
  EXPECT_FALSE(view_->GetLocalSurfaceId().is_valid());

  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id1.is_valid());
  EXPECT_LT(id0.parent_sequence_number(), id1.parent_sequence_number());
}

// Once a renderer frame has activated, the first navigation gets a new
// LocalSurfaceId, so the old content is not reused across documents.
TEST_F(RenderWidgetHostViewAuraTest,
       FirstNavigationAllocatesLocalSurfaceIdAfterContent) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  ASSERT_TRUE(id0.is_valid());
  cc::RenderFrameMetadata metadata;
  metadata.local_surface_id = id0;
  view_->SetRenderFrameMetadata(metadata);
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());

  CommitNavigation(view_, widget_host_);

  const viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id1.is_valid());
  EXPECT_LT(id0.parent_sequence_number(), id1.parent_sequence_number());
}

// A navigation after the first one gets a new LocalSurfaceId.
TEST_F(RenderWidgetHostViewAuraTest, SecondNavigationAllocatesLocalSurfaceId) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  CommitNavigation(view_, widget_host_);
  const viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  EXPECT_EQ(id0, id1);

  CommitNavigation(view_, widget_host_);

  const viz::LocalSurfaceId id2 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id2.is_valid());
  EXPECT_LT(id1.parent_sequence_number(), id2.parent_sequence_number());
}

// With the kill switch off, the first navigation gets a new LocalSurfaceId even
// without content.
TEST_F(RenderWidgetHostViewAuraTest,
       FirstNavigationAllocatesLocalSurfaceIdWithKillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kKeepLocalSurfaceIdOnFirstNavigation);
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(100, 100));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  const viz::LocalSurfaceId id0 = view_->GetLocalSurfaceId();
  ASSERT_TRUE(id0.is_valid());

  CommitNavigation(view_, widget_host_);

  const viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  EXPECT_TRUE(id1.is_valid());
  EXPECT_LT(id0.parent_sequence_number(), id1.parent_sequence_number());
}

// If a tab is evicted, allocate a new LocalSurfaceId next time it's shown.
TEST_F(RenderWidgetHostViewAuraTest, AllocateLocalSurfaceIdOnEviction) {
  InitViewForFrame(nullptr);
  // View has to not be empty in order for frame eviction to be invoked.
  view_->SetSize(gfx::Size(54, 32));
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  viz::LocalSurfaceId id1 = view_->GetLocalSurfaceId();
  view_->Hide();
  auto* dfh = view_->delegated_frame_host_.get();
  static_cast<viz::FrameEvictorClient*>(dfh)->EvictDelegatedFrame(
      dfh->GetFrameEvictorForTesting()->CollectSurfaceIdsForEviction());
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  viz::LocalSurfaceId id2 = view_->GetLocalSurfaceId();
  EXPECT_NE(id1, id2);
}

// If a tab was resized while it's hidden, drop the fallback so next time it's
// visible we show blank.
TEST_F(RenderWidgetHostViewAuraTest, DropFallbackIfResizedWhileHidden) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->SetSize(gfx::Size(50, 30));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  view_->Hide();
  view_->SetSize(gfx::Size(54, 32));
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ASSERT_TRUE(
      view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback());
  EXPECT_EQ(
      *view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback(),
      *view_->window_->layer()->AsSurface()->GetSurfaceId());
}

// If a tab is hidden and shown without being resized in the meantime, the
// fallback SurfaceId has to be preserved.
TEST_F(RenderWidgetHostViewAuraTest, DontDropFallbackIfNotResizedWhileHidden) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  // Force fallback being set.
  view_->DidNavigate();
  view_->ResetFallbackToFirstNavigationSurface();
  ASSERT_TRUE(
      view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback());
  viz::SurfaceId fallback =
      *view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback();
  view_->Hide();
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  ASSERT_TRUE(
      view_->window_->layer()->AsSurface()->GetOldestAcceptableFallback());
  EXPECT_EQ(fallback, *view_->window_->layer()->AsSurface()->GetSurfaceId());
}

// Check that TakeFallbackContentFrom() copies the fallback SurfaceId and
// background color from the previous view to the new view.
TEST_F(RenderWidgetHostViewAuraTest, TakeFallbackContent) {
  // Initialize the first view.
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);

  // Create and initialize the second view.
  FakeRenderWidgetHostViewAura* view2 = CreateView();
  view2->InitAsChild(nullptr);
  ParentHostView(view2, parent_view_);

  // Call TakeFallbackContentFrom(). The second view should obtain a fallback
  // from the first view.
  view2->TakeFallbackContentFrom(view_);
  EXPECT_EQ(
      view_->window_->layer()->AsSurface()->GetSurfaceId()->ToSmallestId(),
      *view2->window_->layer()->AsSurface()->GetOldestAcceptableFallback());

  DestroyView(view2);
}

// Check that TakeFallbackContentFrom() copies the fallback SurfaceId and
// background color from the previous view to the new view if the new view is
// for a pre-rendered page which is loaded as hidden.
TEST_F(RenderWidgetHostViewAuraTest, TakeFallbackContentForPrerender) {
  FakeRenderWidgetHostViewAura* old_view = CreateView(/*hidden = */ false);
  old_view->InitAsChild(nullptr);
  ParentHostView(old_view, parent_view_);
  old_view->ShowWithVisibility(PageVisibilityState::kVisible);
  ASSERT_TRUE(old_view->IsShowing());
  ASSERT_TRUE(
      old_view->delegated_frame_host_client_->DelegatedFrameHostIsVisible());
  old_view->SetSize(gfx::Size(50, 50));

  // Initialize the view as hidden.
  FakeRenderWidgetHostViewAura* prerender_view = CreateView(/*hidden = */ true);
  prerender_view->InitAsChild(nullptr);
  ParentHostView(prerender_view, parent_view_);

  ASSERT_FALSE(prerender_view->IsShowing());
  ASSERT_FALSE(prerender_view->delegated_frame_host_client_
                   ->DelegatedFrameHostIsVisible());
  prerender_view->SetSize(gfx::Size(50, 50));
  ASSERT_FALSE(prerender_view->window_->layer()
                   ->AsSurface()
                   ->GetOldestAcceptableFallback());

  prerender_view->TakeFallbackContentFrom(old_view);
  ASSERT_TRUE(prerender_view->window_->layer()
                  ->AsSurface()
                  ->GetOldestAcceptableFallback());
  EXPECT_EQ(
      old_view->window_->layer()->AsSurface()->GetSurfaceId()->ToSmallestId(),
      *(prerender_view->window_->layer()
            ->AsSurface()
            ->GetOldestAcceptableFallback()));

  DestroyView(prerender_view);
  DestroyView(old_view);
}

// This class provides functionality to test a RenderWidgetHostViewAura
// instance which has been hooked up to a test RenderViewHost instance and
// a WebContents instance.
class RenderWidgetHostViewAuraWithViewHarnessTest
    : public RenderViewHostImplTestHarness {
 public:
   RenderWidgetHostViewAuraWithViewHarnessTest()
      : view_(nullptr) {}

   RenderWidgetHostViewAuraWithViewHarnessTest(
       const RenderWidgetHostViewAuraWithViewHarnessTest&) = delete;
   RenderWidgetHostViewAuraWithViewHarnessTest& operator=(
       const RenderWidgetHostViewAuraWithViewHarnessTest&) = delete;

   ~RenderWidgetHostViewAuraWithViewHarnessTest() override {}

 protected:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    // Delete the current RenderWidgetHostView instance before setting
    // the RWHVA as the view.
    contents()->GetRenderViewHost()->GetWidget()->GetView()->DestroyOrDefer();
    // This instance is destroyed in the TearDown method below.
    view_ = new RenderWidgetHostViewAura(
        contents()->GetRenderViewHost()->GetWidget());
  }

  void TearDown() override {
    view_.ExtractAsDangling()->DestroyOrDefer();
    RenderViewHostImplTestHarness::TearDown();
  }

  RenderWidgetHostViewAura* view() { return view_; }

 private:
  // The `view_` pointer owns the object.
  // Note: It would be great turning this into a std::unique_ptr<>.
  raw_ptr<RenderWidgetHostViewAura> view_;
};

// Provides a mock implementation of the WebContentsViewDelegate class.
// Currently provides functionality to validate the ShowContextMenu
// callback.
class MockWebContentsViewDelegate : public WebContentsViewDelegate {
 public:
  MockWebContentsViewDelegate()
      : context_menu_request_received_(false) {}

  MockWebContentsViewDelegate(const MockWebContentsViewDelegate&) = delete;
  MockWebContentsViewDelegate& operator=(const MockWebContentsViewDelegate&) =
      delete;

  ~MockWebContentsViewDelegate() override {}

  bool context_menu_request_received() const {
    return context_menu_request_received_;
  }

  ui::mojom::MenuSourceType context_menu_source_type() const {
    return context_menu_params_.source_type;
  }

  // WebContentsViewDelegate overrides.
  void ShowContextMenu(RenderFrameHost& render_frame_host,
                       const ContextMenuParams& params) override {
    context_menu_request_received_ = true;
    context_menu_params_ = params;
  }

  void ClearState() {
    context_menu_request_received_ = false;
    context_menu_params_.source_type = ui::mojom::MenuSourceType::kNone;
  }

 private:
  bool context_menu_request_received_;
  ContextMenuParams context_menu_params_;
};

// On Windows we don't want the context menu to be displayed in the context of
// a long press gesture. It should be displayed when the touch is released.
// On other platforms we should display the context menu in the long press
// gesture.
// This test validates this behavior.
TEST_F(RenderWidgetHostViewAuraWithViewHarnessTest,
       ContextMenuTest) {
  auto delegate = std::make_unique<MockWebContentsViewDelegate>();
  MockWebContentsViewDelegate* delegate_ptr = delegate.get();
  static_cast<WebContentsViewAura*>(contents()->GetView())
      ->SetDelegateForTesting(std::move(delegate));

  RenderViewHostFactory::set_is_real_render_view_host(true);

  // A context menu request with the `MenuSourceType::kMouse` source type should
  // result in the MockWebContentsViewDelegate::ShowContextMenu method
  // getting called. This means that the request worked correctly.
  ContextMenuParams context_menu_params;
  context_menu_params.source_type = ui::mojom::MenuSourceType::kMouse;
  contents()->ShowContextMenu(
      *contents()->GetRenderViewHost()->GetMainRenderFrameHost(),
      mojo::NullAssociatedRemote(), context_menu_params,
      /*coords_transformed_to_root=*/true);
  EXPECT_TRUE(delegate_ptr->context_menu_request_received());
  EXPECT_EQ(delegate_ptr->context_menu_source_type(),
            ui::mojom::MenuSourceType::kMouse);

  // A context menu request with the `MenuSourceType::kTouch` source type should
  // result in the MockWebContentsViewDelegate::ShowContextMenu method
  // getting called on all platforms. This means that the request worked
  // correctly.
  delegate_ptr->ClearState();
  context_menu_params.source_type = ui::mojom::MenuSourceType::kTouch;
  contents()->ShowContextMenu(
      *contents()->GetRenderViewHost()->GetMainRenderFrameHost(),
      mojo::NullAssociatedRemote(), context_menu_params,
      /*coords_transformed_to_root=*/true);
  EXPECT_TRUE(delegate_ptr->context_menu_request_received());

  // A context menu request with the `MenuSourceType::kLongTap` source type
  // should result in the MockWebContentsViewDelegate::ShowContextMenu method
  // getting called on all platforms. This means that the request worked
  // correctly.
  delegate_ptr->ClearState();
  context_menu_params.source_type = ui::mojom::MenuSourceType::kLongTap;
  contents()->ShowContextMenu(
      *contents()->GetRenderViewHost()->GetMainRenderFrameHost(),
      mojo::NullAssociatedRemote(), context_menu_params,
      /*coords_transformed_to_root=*/true);
  EXPECT_TRUE(delegate_ptr->context_menu_request_received());

  // A context menu request with the `MenuSourceType::kLongPress` source type
  // should result in the MockWebContentsViewDelegate::ShowContextMenu method
  // getting called on non Windows platforms. This means that the request
  //  worked correctly.
  delegate_ptr->ClearState();
  context_menu_params.source_type = ui::mojom::MenuSourceType::kLongPress;
  contents()->ShowContextMenu(
      *contents()->GetRenderViewHost()->GetMainRenderFrameHost(),
      mojo::NullAssociatedRemote(), context_menu_params,
      /*coords_transformed_to_root=*/true);
  EXPECT_TRUE(delegate_ptr->context_menu_request_received());

  RenderViewHostFactory::set_is_real_render_view_host(false);
}

// ----------------------------------------------------------------------------
// TextInputManager and IME-Related Tests

// The test class for OOPIF IME related unit tests in RenderWidgetHostViewAura.
// In each test, 3 views are created where one is in process with main frame and
// the other two are in distinct processes (this makes a total of 4 RWHVs).
class InputMethodAuraTestBase : public RenderWidgetHostViewAuraTest {
 public:
  InputMethodAuraTestBase() = default;

  InputMethodAuraTestBase(const InputMethodAuraTestBase&) = delete;
  InputMethodAuraTestBase& operator=(const InputMethodAuraTestBase&) = delete;

  ~InputMethodAuraTestBase() override = default;

  void SetUp() override {
    RenderWidgetHostViewAuraTest::SetUp();
    InitializeAura();

    MockRenderWidgetHostImpl* widget_host_for_process_1 =
        CreateRenderWidgetHostForSiteInstanceGroup(tab_site_instance_group());
    widget_hosts_to_cleanup_.push_back(widget_host_for_process_1);

    view_for_first_process_ = CreateViewForProcess(widget_host_for_process_1);

    second_process_host_ = CreateNewProcessHost();
    second_site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            tab_site_instance_group(), second_process_host_.get()));
    MockRenderWidgetHostImpl* widget_host_for_process_2 =
        CreateRenderWidgetHostForSiteInstanceGroup(
            second_site_instance_group_.get());
    widget_hosts_to_cleanup_.push_back(widget_host_for_process_2);
    view_for_second_process_ = CreateViewForProcess(widget_host_for_process_2);

    third_process_host_ = CreateNewProcessHost();
    third_site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            tab_site_instance_group(), third_process_host_.get()));
    MockRenderWidgetHostImpl* widget_host_for_process_3 =
        CreateRenderWidgetHostForSiteInstanceGroup(
            third_site_instance_group_.get());
    widget_hosts_to_cleanup_.push_back(widget_host_for_process_3);
    view_for_third_process_ = CreateViewForProcess(widget_host_for_process_3);

    views_.insert(views_.begin(), {
                                      tab_view(),
                                      view_for_first_process_.get(),
                                      view_for_second_process_.get(),
                                      view_for_third_process_.get(),
                                  });
    widget_hosts_.insert(widget_hosts_.begin(), {
                                                    tab_widget_host(),
                                                    widget_host_for_process_1,
                                                    widget_host_for_process_2,
                                                    widget_host_for_process_3,
                                                });
    active_view_sequence_.insert(active_view_sequence_.begin(),
                                 {0, 1, 2, 1, 1, 3, 0, 3, 1});
  }

  void TearDown() override {
    view_for_first_process_.ExtractAsDangling()->DestroyOrDefer();
    view_for_second_process_.ExtractAsDangling()->DestroyOrDefer();
    view_for_third_process_.ExtractAsDangling()->DestroyOrDefer();

    for (content::MockRenderWidgetHostImpl* host : widget_hosts_to_cleanup_) {
      host->ShutdownAndDestroyWidget(true);
    }

    second_process_host_->Cleanup();
    third_process_host_->Cleanup();

    second_site_instance_group_.reset();
    third_site_instance_group_.reset();

    second_process_host_.reset();
    third_process_host_.reset();

    RenderWidgetHostViewAuraTest::TearDown();
  }

 protected:
  ui::TextInputClient* text_input_client() const { return view_; }

  bool has_composition_text() const {
    return tab_view()->has_composition_text_;
  }

  std::unique_ptr<MockRenderProcessHost> CreateNewProcessHost() {
    return std::make_unique<MockRenderProcessHost>(browser_context());
  }

  MockRenderWidgetHostImpl* CreateRenderWidgetHostForSiteInstanceGroup(
      SiteInstanceGroup* site_instance_group) {
    return MockRenderWidgetHostImpl::Create(
        GetFrameTree(), render_widget_host_delegate(),
        site_instance_group->GetSafeRef(),
        site_instance_group->process()->GetNextRoutingID(),
        /*hidden = */ false);
  }

  TestRenderWidgetHostView* CreateViewForProcess(
      MockRenderWidgetHostImpl* host) {
    TestRenderWidgetHostView* view = new TestRenderWidgetHostView(host);
    host->SetView(view);
    return view;
  }

  void SetHasCompositionTextToTrue() {
    ui::CompositionText composition_text;
    composition_text.text = u"text";
    tab_view()->SetCompositionText(composition_text);
    EXPECT_TRUE(has_composition_text());
  }

  MockRenderProcessHost* tab_process() const { return process_host_.get(); }

  SiteInstanceGroup* tab_site_instance_group() const {
    return site_instance_group_.get();
  }

  RenderWidgetHostViewAura* tab_view() const { return view_; }

  MockRenderWidgetHostImpl* tab_widget_host() const { return widget_host_; }

  std::vector<raw_ptr<RenderWidgetHostViewBase, DanglingUntriaged>> views_;
  std::vector<raw_ptr<MockRenderWidgetHostImpl, DanglingUntriaged>>
      widget_hosts_;
  std::vector<raw_ptr<MockRenderWidgetHostImpl, DanglingUntriaged>>
      widget_hosts_to_cleanup_;
  // A sequence of indices in [0, 3] which determines the index of a RWHV in
  // |views_|. This sequence is used in the tests to sequentially make a RWHV
  // active for a subsequent IME result method call.
  std::vector<size_t> active_view_sequence_;

 private:
  // This will initialize |window_| in RenderWidgetHostViewAura. It is needed
  // for RenderWidgetHostViewAura::GetInputMethod() to work.
  void InitializeAura() {
    InitViewForFrame(nullptr);
    view_->ShowWithVisibility(PageVisibilityState::kVisible);
  }
  std::unique_ptr<MockRenderProcessHost> second_process_host_;
  std::unique_ptr<MockRenderProcessHost> third_process_host_;

  raw_ptr<TestRenderWidgetHostView> view_for_first_process_;
  raw_ptr<TestRenderWidgetHostView> view_for_second_process_;
  raw_ptr<TestRenderWidgetHostView> view_for_third_process_;

  scoped_refptr<SiteInstanceGroup> second_site_instance_group_;
  scoped_refptr<SiteInstanceGroup> third_site_instance_group_;
};

// A group of tests which verify that the IME method results are routed to the
// right RenderWidget when there are multiple RenderWidgetHostViews on tab. Each
// test will verify the correctness of routing for one of the IME result
// methods. The method is called on ui::TextInputClient (i.e., RWHV for the tab
// in aura) and then the test verifies that the IPC is routed to the
// RenderWidget corresponding to the active view (i.e., the RenderWidget
// with focused <input>).
class InputMethodResultAuraTest : public InputMethodAuraTestBase {
 public:
  InputMethodResultAuraTest() {}

  InputMethodResultAuraTest(const InputMethodResultAuraTest&) = delete;
  InputMethodResultAuraTest& operator=(const InputMethodResultAuraTest&) =
      delete;

  ~InputMethodResultAuraTest() override {}
};

// This test verifies ui::TextInputClient::SetCompositionText.
TEST_F(InputMethodResultAuraTest, SetCompositionText) {
  base::RepeatingClosure ime_call = base::BindRepeating(
      &ui::TextInputClient::SetCompositionText,
      base::Unretained(text_input_client()), ui::CompositionText());
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("SetComposition",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

// This test is for ui::TextInputClient::ConfirmCompositionText.
TEST_F(InputMethodResultAuraTest, ConfirmCompositionText) {
  base::RepeatingCallback<size_t()> ime_call = base::BindRepeating(
      &ui::TextInputClient::ConfirmCompositionText,
      base::Unretained(text_input_client()), /** keep_selection */ true);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    SetHasCompositionTextToTrue();
    // Due to a webkit bug. See: https://bugs.webkit.org/show_bug.cgi?id=37788
    // RenderWidgetHostViewAura::SetCompositionText() will ignore the
    // selection range passed into it. Hence, RWHVA::SetCompositionText()
    // cannot be used to set the selection range.

    // RenderWidgetHostViewAura::GetFocusedFrame() does not return a focused
    // frame due to (crbug.com/689777). Hence,
    // RWHVA::SetEditableSelectionRange(gfx::Range(0, 2)) also cannot be used
    // to set the selection range.

    // Hence, there exists no easy way to set the selection range to a specific
    //  value and test the behaviour of keep_selection.
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("SetComposition FinishComposingText",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
    // TODO(keithlee) - If either of the previous bugs get fixed, amend
    // this unittest to check if the TIC::SelectionRange is updated to the
    // gfx::Range(0,2) value after the IME call.
  }
}

// This test is for ui::TextInputClient::ClearCompositionText.
TEST_F(InputMethodResultAuraTest, ClearCompositionText) {
  base::RepeatingClosure ime_call =
      base::BindRepeating(&ui::TextInputClient::ClearCompositionText,
                          base::Unretained(text_input_client()));
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    SetHasCompositionTextToTrue();
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("SetComposition SetComposition",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

// This test is for ui::TextInputClient::InsertText with empty text.
TEST_F(InputMethodResultAuraTest, InsertEmptyText) {
  base::RepeatingClosure ime_call = base::BindRepeating(
      &ui::TextInputClient::InsertText, base::Unretained(text_input_client()),
      std::u16string(),
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    SetHasCompositionTextToTrue();
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("SetComposition CommitText",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

// This test is for ui::TextInputClient::InsertText with non-empty text.
TEST_F(InputMethodResultAuraTest, CommitText) {
  base::RepeatingClosure ime_call = base::BindRepeating(
      &ui::TextInputClient::InsertText, base::Unretained(text_input_client()),
      u"hello",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("CommitText",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

TEST_F(InputMethodResultAuraTest, CommitTextWithEmptyText) {
  base::RepeatingClosure ime_call = base::BindRepeating(
      &ui::TextInputClient::InsertText, base::Unretained(text_input_client()),
      u"", ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ime_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("CommitText",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

TEST_F(InputMethodResultAuraTest, CommitTextBeforeCursor) {
  base::RepeatingClosure ime_call = base::BindRepeating(
      &ui::TextInputClient::InsertText, base::Unretained(text_input_client()),
      u"hello",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorBeforeText);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ime_call.Run();
    base::RunLoop().RunUntilIdle();

    MockWidgetInputHandler::MessageVector events =
        widget_hosts_[index]->input_handler()->GetAndResetDispatchedMessages();
    EXPECT_EQ("CommitText", GetMessageNames(events));

    MockWidgetInputHandler::DispatchedIMEMessage* ime_message =
        events[0]->ToIME();
    EXPECT_TRUE(ime_message);
    EXPECT_TRUE(ime_message->Matches(u"hello", {}, gfx::Range::InvalidRange(),
                                     -5, -5, blink::mojom::ImeState::kNone,
                                     blink::DOMNodeIdType()));
  }
}

// This test is for RenderWidgetHostViewAura::FinishImeCompositionSession which
// is in response to a mouse click during an ongoing composition.
TEST_F(InputMethodResultAuraTest, FinishImeCompositionSession) {
  base::RepeatingClosure ime_finish_session_call = base::BindRepeating(
      &RenderWidgetHostViewEventHandler::FinishImeCompositionSession,
      base::Unretained(tab_view()->event_handler()));
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    SetHasCompositionTextToTrue();
    ime_finish_session_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ("SetComposition FinishComposingText",
              GetMessageNames(widget_hosts_[index]
                                  ->input_handler()
                                  ->GetAndResetDispatchedMessages()));
  }
}

// This test is for ui::TextInputClient::ChangeTextDirectionAndLayoutAlignment.
TEST_F(InputMethodResultAuraTest, ChangeTextDirectionAndLayoutAlignment) {
  base::RepeatingClosure ime_finish_session_call = base::BindRepeating(
      base::IgnoreResult(
          &RenderWidgetHostViewAura::ChangeTextDirectionAndLayoutAlignment),
      base::Unretained(tab_view()), base::i18n::LEFT_TO_RIGHT);
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);

    mojo::AssociatedRemote<blink::mojom::FrameWidget> frame_widget_remote;
    mojo::PendingAssociatedReceiver<blink::mojom::FrameWidget>
        frame_widget_receiver =
            frame_widget_remote.BindNewEndpointAndPassDedicatedReceiver();
    static_cast<RenderWidgetHostImpl*>(views_[index]->GetRenderWidgetHost())
        ->BindFrameWidgetInterfaces(
            mojo::AssociatedRemote<blink::mojom::FrameWidgetHost>()
                .BindNewEndpointAndPassDedicatedReceiver(),
            frame_widget_remote.Unbind());

    FakeFrameWidget fake_frame_widget(std::move(frame_widget_receiver));

    ime_finish_session_call.Run();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(fake_frame_widget.GetTextDirection(), base::i18n::LEFT_TO_RIGHT);
  }
}

// Test that an unfocused view cannot become active in TextInputManager.
TEST_F(InputMethodResultAuraTest, UnfocusedViewCannotBecomeActive) {
  TextInputManager* manager = GetTextInputManager(tab_view());
  EXPECT_TRUE(manager);

  ActivateViewForTextInputManager(views_[0], ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(views_[0], manager->active_view_for_testing());
  EXPECT_EQ(widget_hosts_[0], manager->GetActiveWidget());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_TEXT, tab_view()->GetTextInputType());

  // Attempt to activate an unfocused view without granting focus.
  ui::mojom::TextInputState child_state;
  child_state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  views_[1]->TextInputStateChanged(child_state);

  // The active view, active widget, and text input type must remain unchanged.
  EXPECT_EQ(views_[0], manager->active_view_for_testing());
  EXPECT_EQ(widget_hosts_[0], manager->GetActiveWidget());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_TEXT, tab_view()->GetTextInputType());

  // Inserting text should route to the focused widget (index 0), not widget 1.
  text_input_client()->InsertText(
      u"sample_text",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  std::string dispatched_messages;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    dispatched_messages = GetMessageNames(
        widget_hosts_[0]->input_handler()->GetAndResetDispatchedMessages());
    return !dispatched_messages.empty();
  }));
  EXPECT_EQ("CommitText", dispatched_messages);
  EXPECT_EQ(
      "",
      GetMessageNames(
          widget_hosts_[1]->input_handler()->GetAndResetDispatchedMessages()));
}

// A class of tests which verify the correctness of some tracked IME related
// state at the browser side. Each test verifies the correctness tracking for
// one specific state. To do so, the views are activated in a predetermined
// sequence and each time, the IPC call for the corresponding state is simulated
// through calling the method on the view. Then the test verifies that the value
// returned by the view or ui::TextInputClient is the expected value from IPC.
class InputMethodStateAuraTest : public InputMethodAuraTestBase {
 public:
  InputMethodStateAuraTest() {}

  InputMethodStateAuraTest(const InputMethodStateAuraTest&) = delete;
  InputMethodStateAuraTest& operator=(const InputMethodStateAuraTest&) = delete;

  ~InputMethodStateAuraTest() override {}

 protected:
  gfx::SelectionBound GetSelectionBoundFromRect(const gfx::Rect& rect) {
    gfx::SelectionBound bound;
    bound.SetEdge(gfx::PointF(rect.origin()), gfx::PointF(rect.bottom_left()));
    return bound;
  }

  gfx::Rect TransformRectToViewsRootCoordSpace(const gfx::Rect rect,
                                               RenderWidgetHostView* view) {
    return gfx::Rect(view->TransformPointToRootCoordSpace(rect.origin()),
                     rect.size());
  }
};

// This test is for caret bounds which are calculated based on the tracked value
// for selection bounds.
TEST_F(InputMethodStateAuraTest, GetCaretBounds) {
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    // Set a non-empty bounds for the view to prevent selection bounds from
    // being clamped to an empty viewport in TextInputManager.
    views_[index]->SetBounds(gfx::Rect(0, 0, 800, 600));
    gfx::Rect anchor_rect = gfx::Rect(0, 0, 10, 10);
    gfx::Rect focus_rect = gfx::Rect(10 + index, 10 + index, 10, 10);
    views_[index]->SelectionBoundsChanged(
        anchor_rect, base::i18n::LEFT_TO_RIGHT, focus_rect,
        base::i18n::LEFT_TO_RIGHT, /*bounding_box=*/gfx::Rect(), true);

    // Calculate the bounds.
    gfx::SelectionBound anchor_bound = GetSelectionBoundFromRect(
        TransformRectToViewsRootCoordSpace(anchor_rect, views_[index]));
    gfx::SelectionBound focus_bound = GetSelectionBoundFromRect(
        TransformRectToViewsRootCoordSpace(focus_rect, views_[index]));
    anchor_bound.set_type(gfx::SelectionBound::LEFT);
    focus_bound.set_type(gfx::SelectionBound::RIGHT);
    gfx::Rect measured_rect =
        gfx::RectBetweenSelectionBounds(anchor_bound, focus_bound);

    EXPECT_EQ(measured_rect, text_input_client()->GetCaretBounds());
  }
}
TEST_F(InputMethodStateAuraTest, EditContextBoundsClamped) {
  RenderWidgetHostViewAura* view = tab_view();
  view->SetBounds(gfx::Rect(0, 0, 800, 600));
  ActivateViewForTextInputManager(view, ui::TEXT_INPUT_TYPE_TEXT);
  TextInputManager* manager = GetTextInputManager(view);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.edit_context_control_bounds = gfx::Rect(-50, -50, 100, 100);
  state.edit_context_selection_bounds = gfx::Rect(-50, -50, 100, 100);

  manager->UpdateTextInputState(view, state);

  std::optional<gfx::Rect> control_bounds = manager->GetTextControlBounds();
  std::optional<gfx::Rect> selection_bounds = manager->GetTextSelectionBounds();

  EXPECT_TRUE(control_bounds.has_value());
  EXPECT_TRUE(selection_bounds.has_value());

  // Expected adjusted bounds in view local space is (0, 0, 100, 100).
  gfx::Rect expected_local_bounds = gfx::Rect(0, 0, 100, 100);

  gfx::Rect expected_bounds = gfx::Rect(
      view->TransformPointToRootCoordSpace(expected_local_bounds.origin()),
      expected_local_bounds.size());

  EXPECT_EQ(control_bounds.value(), expected_bounds);
  EXPECT_EQ(selection_bounds.value(), expected_bounds);
  EXPECT_EQ(text_input_client()->GetCaretBounds(),
            view->ConvertRectToScreen({100, 100}));

  // Out-of-bounds composition character bounds should also be clamped.
  view->ImeCompositionRangeChanged(gfx::Range(0, 1), {{{-50, -50, 40, 20}}});
  gfx::Rect composition_bound;
  EXPECT_TRUE(text_input_client()->GetCompositionCharacterBounds(
      0, &composition_bound));
  EXPECT_EQ(composition_bound, view->ConvertRectToScreen({40, 20}));

  // Out-of-bounds SelectionBoundsChanged caret bounds should also be clamped.
  state.edit_context_selection_bounds.reset();
  manager->UpdateTextInputState(view, state);
  view->SelectionBoundsChanged({-50, -50, 0, 20}, base::i18n::LEFT_TO_RIGHT,
                               {-50, -50, 0, 20}, base::i18n::LEFT_TO_RIGHT,
                               gfx::Rect(), true);
  EXPECT_EQ(text_input_client()->GetCaretBounds(),
            view->ConvertRectToScreen({0, 20}));

#if BUILDFLAG(IS_CHROMEOS)
  auto span_info = ui::mojom::ImeTextSpanInfo::New(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kAutocorrect, 0, 3),
      gfx::Rect{-50, -50, 40, 20});
  state.ime_text_spans_info.push_back(std::move(span_info));
  manager->UpdateTextInputState(view, state);
  EXPECT_EQ(text_input_client()->GetAutocorrectCharacterBounds(),
            view->ConvertRectToScreen({40, 20}));
#endif
}

// This test is for composition character bounds.
TEST_F(InputMethodStateAuraTest, GetCompositionCharacterBounds) {
  gfx::Rect bound;
  // Initially, there should be no bounds.
  EXPECT_FALSE(text_input_client()->GetCompositionCharacterBounds(0, &bound));
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    views_[index]->SetBounds(gfx::Rect(0, 0, 800, 600));
    // Simulate an IPC to set character bounds for the view.
    views_[index]->ImeCompositionRangeChanged(
        gfx::Range(), {{gfx::Rect(1, 2, 3, 4 + index)}});

    // No bounds at index 1.
    EXPECT_FALSE(text_input_client()->GetCompositionCharacterBounds(1, &bound));

    // Valid bound at index 0.
    EXPECT_TRUE(text_input_client()->GetCompositionCharacterBounds(0, &bound));
    EXPECT_EQ(4 + (int)index, bound.height());
  }
}

// This test is for selected text.
TEST_F(InputMethodStateAuraTest, GetSelectedText) {
  std::u16string text = u"some text of length 22";
  size_t offset = 0U;
  gfx::Range selection_range(20, 21);

  for (auto index : active_view_sequence_) {
    render_widget_host_delegate()->set_focused_widget(
        RenderWidgetHostImpl::From(views_[index]->GetRenderWidgetHost()));
    views_[index]->SelectionChanged(text, offset, selection_range,
                                    /*set_by_script=*/false);
    std::u16string expected_text = text.substr(
        selection_range.GetMin() - offset, selection_range.length());

    EXPECT_EQ(expected_text, views_[index]->GetSelectedText());

    // Changing offset to make sure that the next view has a different text
    // selection.
    offset++;
  }
}

// This test is for text range.
TEST_F(InputMethodStateAuraTest, GetTextRange) {
  const std::u16string text = u"some text of length 22";

  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ui::mojom::TextInputState state;
    state.type = ui::TEXT_INPUT_TYPE_TEXT;
    state.value = text;
    gfx::Range expected_range(0, 22);
    views_[index]->TextInputStateChanged(state);
    gfx::Range range_from_client;

    // For aura this always returns true.
    EXPECT_TRUE(text_input_client()->GetTextRange(&range_from_client));
    EXPECT_EQ(expected_range, range_from_client);
  }
}

TEST_F(InputMethodStateAuraTest, GetCompositionTextRange) {
  // Initially, there should be no range.
  gfx::Range range_from_client;
  EXPECT_FALSE(
      text_input_client()->GetCompositionTextRange(&range_from_client));

  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    gfx::Range expected_range(1, 2 + index);
    ui::mojom::TextInputState state;
    state.type = ui::TEXT_INPUT_TYPE_TEXT;
    state.composition = expected_range;
    views_[index]->TextInputStateChanged(state);

    EXPECT_TRUE(
        text_input_client()->GetCompositionTextRange(&range_from_client));
    EXPECT_EQ(expected_range, range_from_client);
  }
}

// This test is for selection range.
TEST_F(InputMethodStateAuraTest, GetEditableSelectionRange) {
  gfx::Range expected_range(0U, 1U);

  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ui::mojom::TextInputState state_with_selection;
    state_with_selection.type = ui::TEXT_INPUT_TYPE_TEXT;
    state_with_selection.selection = expected_range;
    views_[index]->TextInputStateChanged(state_with_selection);
    gfx::Range range_from_client;

    // This method always returns true.
    EXPECT_TRUE(
        text_input_client()->GetEditableSelectionRange(&range_from_client));
    EXPECT_EQ(expected_range, range_from_client);

    // Changing range to make sure that the next view has a different text
    // selection.
    expected_range.set_end(expected_range.end() + 1U);
  }
}

TEST_F(InputMethodStateAuraTest, GetTextFromRange) {
  const std::u16string text = u"some text of length 22";

  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);
    ui::mojom::TextInputState state;
    state.type = ui::TEXT_INPUT_TYPE_TEXT;
    state.value = text;
    views_[index]->TextInputStateChanged(state);

    gfx::Range request_range(std::min(index, text.length() - 1),
                             std::min(index + 3, text.length() - 1));
    std::u16string result;
    EXPECT_TRUE(text_input_client()->GetTextFromRange(request_range, &result));
    EXPECT_EQ(text.substr(request_range.start(), request_range.length()),
              result);
  }
}

// This test verifies that the autocorrect range is taken from the active view
// only and that stale spans from other registered views are ignored.
TEST_F(InputMethodStateAuraTest, GetAutocorrectRangeFromActiveView) {
  TextInputManager* manager = GetTextInputManager(tab_view());
  ASSERT_TRUE(manager);

  // Send an autocorrect span from a child view, making it the active view.
  ActivateViewForTextInputManager(views_[1], ui::TEXT_INPUT_TYPE_TEXT);
  ui::mojom::TextInputState child_state;
  child_state.type = ui::TEXT_INPUT_TYPE_TEXT;
  child_state.ime_text_spans_info.push_back(ui::mojom::ImeTextSpanInfo::New(
      ui::ImeTextSpan(ui::ImeTextSpan::Type::kAutocorrect, 0, 1000),
      gfx::Rect()));
  views_[1]->TextInputStateChanged(child_state);
  EXPECT_EQ(views_[1], manager->active_view_for_testing());
  EXPECT_EQ(gfx::Range(0, 1000), manager->GetAutocorrectRange());

  // Activate the tab view with no autocorrect span. The child view's span is
  // still stored in the manager, but it must not be returned for the now
  // active tab view.
  ActivateViewForTextInputManager(views_[0], ui::TEXT_INPUT_TYPE_TEXT);
  ui::mojom::TextInputState tab_state;
  tab_state.type = ui::TEXT_INPUT_TYPE_TEXT;
  views_[0]->TextInputStateChanged(tab_state);
  EXPECT_EQ(views_[0], manager->active_view_for_testing());
  EXPECT_EQ(gfx::Range(), manager->GetAutocorrectRange());

  // Activate the tab view with its own autocorrect span and verify that the
  // returned range comes from the tab view.
  ui::mojom::TextInputState tab_state_with_span;
  tab_state_with_span.type = ui::TEXT_INPUT_TYPE_TEXT;
  tab_state_with_span.ime_text_spans_info.push_back(
      ui::mojom::ImeTextSpanInfo::New(
          ui::ImeTextSpan(ui::ImeTextSpan::Type::kAutocorrect, 3, 6),
          gfx::Rect()));
  views_[0]->TextInputStateChanged(tab_state_with_span);
  ASSERT_EQ(views_[0], manager->active_view_for_testing());
  EXPECT_EQ(gfx::Range(3, 6), manager->GetAutocorrectRange());
}

// This test will verify that after selection, the selected text is written to
// the clipboard from the focused widget.
TEST_F(InputMethodStateAuraTest, SelectedTextCopiedToClipboard) {
  // Skip test for platforms that do not support selection clipboard.
  if (!ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  EXPECT_TRUE(!!clipboard);
  std::vector<std::string> texts = {"text0", "text1", "text2", "text3"};
  for (auto index : active_view_sequence_) {
    clipboard->Clear(ui::ClipboardBuffer::kSelection);

    // Focus the corresponding widget.
    render_widget_host_delegate()->set_focused_widget(
        RenderWidgetHostImpl::From(views_[index]->GetRenderWidgetHost()));

    // Change the selection of the currently focused widget. It suffices to just
    // call the method on the view.
    std::u16string expected_text = base::ASCIIToUTF16(texts[index]);
    views_[index]->SelectionChanged(expected_text, 0U, gfx::Range(0, 5),
                                    /*set_by_script=*/false);

    // Retrieve the selected text from clipboard and verify it is as expected.
    std::u16string result_text = ui::clipboard_test_util::ReadText(
        clipboard, ui::ClipboardBuffer::kSelection, /* data_dst = */ nullptr);
    EXPECT_EQ(expected_text, result_text);
  }
}

// Verifies that a password-like selection is not written to the selection
// clipboard.
TEST_F(InputMethodStateAuraTest, PasswordSelectionNotCopiedToClipboard) {
  if (!ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  // Avoid the X11 selection, which is shared with concurrent test processes.
  ui::Clipboard* clipboard = ui::TestClipboard::CreateForCurrentThread();
  absl::Cleanup destroy_clipboard = [] {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  };
  render_widget_host_delegate()->set_focused_widget(
      RenderWidgetHostImpl::From(views_[0]->GetRenderWidgetHost()));

  ui::mojom::TextInputState password_state;
  password_state.type = ui::TEXT_INPUT_TYPE_PASSWORD;
  views_[0]->TextInputStateChanged(password_state);
  views_[0]->SelectionChanged(u"secret", 0U, gfx::Range(0, 6),
                              /*set_by_script=*/false);
  EXPECT_TRUE(ui::clipboard_test_util::ReadText(clipboard,
                                                ui::ClipboardBuffer::kSelection,
                                                /*data_dst=*/nullptr)
                  .empty());
}

// Verifies that a selection made during a mouse drag captured by the view is
// only written to the selection clipboard on mouse release or capture loss.
TEST_F(InputMethodStateAuraTest, SelectedTextCopiedToClipboardOnMouseRelease) {
  if (!ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  // Avoid the X11 selection, which is shared with concurrent test processes.
  ui::Clipboard* clipboard = ui::TestClipboard::CreateForCurrentThread();
  absl::Cleanup destroy_clipboard = [] {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  };
  auto read_selection = [clipboard]() {
    return ui::clipboard_test_util::ReadText(
        clipboard, ui::ClipboardBuffer::kSelection, /*data_dst=*/nullptr);
  };
  render_widget_host_delegate()->set_focused_widget(
      RenderWidgetHostImpl::From(views_[0]->GetRenderWidgetHost()));
  aura::Env::GetInstance()->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);

  // Without capture, the selection is written immediately.
  views_[0]->SelectionChanged(u"t", 0U, gfx::Range(0, 1),
                              /*set_by_script=*/false);
  EXPECT_EQ(u"t", read_selection());

  clipboard->Clear(ui::ClipboardBuffer::kSelection);
  aura::client::ParentWindowWithContext(
      tab_view()->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);
  tab_view()->GetNativeView()->SetCapture();
  views_[0]->SelectionChanged(u"te", 0U, gfx::Range(0, 2),
                              /*set_by_script=*/false);
  views_[0]->SelectionChanged(u"text", 0U, gfx::Range(0, 4),
                              /*set_by_script=*/false);
  EXPECT_TRUE(read_selection().empty());

  ui::MouseEvent release(ui::EventType::kMouseReleased, gfx::Point(),
                         gfx::Point(), ui::EventTimeForNow(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  tab_view()->OnMouseEvent(&release);
  EXPECT_EQ(u"text", read_selection());

  // Losing capture mid-drag also flushes the deferred selection.
  tab_view()->GetNativeView()->SetCapture();
  views_[0]->SelectionChanged(u"tex", 0U, gfx::Range(0, 3),
                              /*set_by_script=*/false);
  EXPECT_EQ(u"text", read_selection());
  tab_view()->GetNativeView()->ReleaseCapture();
  EXPECT_EQ(u"tex", read_selection());

  // A selection change in an unfocused frame is not written.
  views_[1]->SelectionChanged(u"stale", 0U, gfx::Range(0, 5),
                              /*set_by_script=*/false);
  EXPECT_EQ(u"tex", read_selection());

  // The deferred selection is dropped if focus moves to another frame
  // mid-drag, and the newly focused frame's stale selection is not written.
  clipboard->Clear(ui::ClipboardBuffer::kSelection);
  tab_view()->GetNativeView()->SetCapture();
  views_[0]->SelectionChanged(u"next", 0U, gfx::Range(0, 4),
                              /*set_by_script=*/false);
  render_widget_host_delegate()->set_focused_widget(
      RenderWidgetHostImpl::From(views_[1]->GetRenderWidgetHost()));
  views_[0]->SelectionChanged(u"nexts", 0U, gfx::Range(0, 5),
                              /*set_by_script=*/false);
  tab_view()->OnMouseEvent(&release);
  EXPECT_TRUE(read_selection().empty());
  tab_view()->GetNativeView()->ReleaseCapture();
  aura::Env::GetInstance()->set_mouse_button_flags(0);
}

// Verifies that selections made by script are not written to the selection
// clipboard, including after a mouse drag, unless the kill switch is disabled.
TEST_F(InputMethodStateAuraTest, ScriptSelectionNotCopiedToClipboard) {
  if (!ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  ui::Clipboard* clipboard = ui::TestClipboard::CreateForCurrentThread();
  absl::Cleanup destroy_clipboard = [] {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  };
  auto read_selection = [clipboard]() {
    return ui::clipboard_test_util::ReadText(
        clipboard, ui::ClipboardBuffer::kSelection, /*data_dst=*/nullptr);
  };
  for (auto index : active_view_sequence_) {
    render_widget_host_delegate()->set_focused_widget(
        RenderWidgetHostImpl::From(views_[index]->GetRenderWidgetHost()));
    views_[index]->SelectionChanged(u"script", 0U, gfx::Range(0, 6),
                                    /*set_by_script=*/true);
    EXPECT_EQ(u"script", views_[index]->GetSelectedText());
    EXPECT_TRUE(read_selection().empty());
  }

  render_widget_host_delegate()->set_focused_widget(
      RenderWidgetHostImpl::From(views_[0]->GetRenderWidgetHost()));
  aura::Env::GetInstance()->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
  aura::client::ParentWindowWithContext(
      tab_view()->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);
  tab_view()->GetNativeView()->SetCapture();
  views_[0]->SelectionChanged(u"drag", 0U, gfx::Range(0, 4),
                              /*set_by_script=*/true);
  tab_view()->GetNativeView()->ReleaseCapture();
  EXPECT_TRUE(read_selection().empty());
  aura::Env::GetInstance()->set_mouse_button_flags(0);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kPrimarySelectionIgnoresScript);
  views_[0]->SelectionChanged(u"script", 0U, gfx::Range(0, 6),
                              /*set_by_script=*/true);
  EXPECT_EQ(u"script", read_selection());
}

// This test verifies that when any view on the page cancels an ongoing
// composition, the RenderWidgetHostViewAura will receive the notification and
// the current composition is canceled.
TEST_F(InputMethodStateAuraTest, ImeCancelCompositionForAllViews) {
  for (content::RenderWidgetHostViewBase* view : views_) {
    ActivateViewForTextInputManager(view, ui::TEXT_INPUT_TYPE_TEXT);
    // There is no composition in the beginning.
    EXPECT_FALSE(has_composition_text());
    SetHasCompositionTextToTrue();
    view->ImeCancelComposition();
    // The composition must have been canceled.
    EXPECT_FALSE(has_composition_text());
  }
}

// This test verifies that when the focused node is changed,
// RenderWidgetHostViewAura will tell InputMethodAuraLinux to cancel the current
// composition.
TEST_F(InputMethodStateAuraTest, ImeFocusedNodeChanged) {
  ActivateViewForTextInputManager(tab_view(), ui::TEXT_INPUT_TYPE_TEXT);
  // There is no composition in the beginning.
  EXPECT_FALSE(has_composition_text());
  SetHasCompositionTextToTrue();
  tab_view()->FocusedNodeChanged(true, gfx::Rect());
  // The composition must have been canceled.
  EXPECT_FALSE(has_composition_text());
}

TEST_F(RenderWidgetHostViewAuraTest, FocusReasonNotFocused) {
  EXPECT_EQ(ui::TextInputClient::FOCUS_REASON_NONE,
            parent_view_->GetFocusReason());
}

TEST_F(RenderWidgetHostViewAuraTest, FocusReasonMouse) {
  parent_view_->Focus();
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  parent_view_->OnMouseEvent(&mouse_event);
  parent_view_->FocusedNodeChanged(true, gfx::Rect());

  EXPECT_EQ(ui::TextInputClient::FOCUS_REASON_MOUSE,
            parent_view_->GetFocusReason());
}

TEST_F(RenderWidgetHostViewAuraTest, FocusReasonTouch) {
  parent_view_->Focus();
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::GestureEventDetails tap_details(ui::EventType::kGestureTapDown);
  tap_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  tap_details.set_primary_pointer_type(ui::EventPointerType::kTouch);
  ui::GestureEvent touch_event(0, 0, 0, base::TimeTicks(), tap_details);

  parent_view_->OnGestureEvent(&touch_event);
  parent_view_->FocusedNodeChanged(true, gfx::Rect());

  EXPECT_EQ(ui::TextInputClient::FOCUS_REASON_TOUCH,
            parent_view_->GetFocusReason());
}

TEST_F(RenderWidgetHostViewAuraTest, FocusReasonPen) {
  parent_view_->Focus();
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::GestureEventDetails tap_details(ui::EventType::kGestureTapDown);
  tap_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  tap_details.set_primary_pointer_type(ui::EventPointerType::kPen);
  ui::GestureEvent pen_event(0, 0, 0, base::TimeTicks(), tap_details);

  parent_view_->OnGestureEvent(&pen_event);
  parent_view_->FocusedNodeChanged(true, gfx::Rect());

  EXPECT_EQ(ui::TextInputClient::FOCUS_REASON_PEN,
            parent_view_->GetFocusReason());
}

TEST_F(RenderWidgetHostViewAuraTest, FocusReasonMultipleEventsOnSameNode) {
  parent_view_->Focus();
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);

  // Touch then pen.
  {
    ui::GestureEventDetails tap_details(ui::EventType::kGestureTapDown);
    tap_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
    tap_details.set_primary_pointer_type(ui::EventPointerType::kTouch);
    ui::GestureEvent touch_event(0, 0, 0, base::TimeTicks(), tap_details);

    parent_view_->OnGestureEvent(&touch_event);
    parent_view_->FocusedNodeChanged(true, gfx::Rect());
  }

  {
    ui::GestureEventDetails tap_details(ui::EventType::kGestureTapDown);
    tap_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
    tap_details.set_primary_pointer_type(ui::EventPointerType::kPen);
    ui::GestureEvent pen_event(0, 0, 0, base::TimeTicks(), tap_details);

    parent_view_->OnGestureEvent(&pen_event);
  }

  EXPECT_EQ(ui::TextInputClient::FOCUS_REASON_TOUCH,
            parent_view_->GetFocusReason());
}

// Pen input on Aura can be delivered as MouseEvents with pointer type kPen.
// kMouseEventPreservePointerType feature ensures that the
// RenderWidgetHostViewAura's LastPointerType is correctly set to kPen for these
// scenarios as opposed to unconditionally reporting kMouse.
// This is particularly important for virtual keyboard on Windows which
// references the last pointer type in its Show/Hide logic.
// http://crbug.com/525093257
TEST_F(RenderWidgetHostViewAuraTest, PenMouseEventsSetPointerType) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kMouseEventPreservePointerType);

  for (ui::EventPointerType pointer_type :
       {ui::EventPointerType::kPen, ui::EventPointerType::kMouse}) {
    for (ui::EventType type :
         {ui::EventType::kMouseMoved, ui::EventType::kMousePressed,
          ui::EventType::kMouseDragged, ui::EventType::kMouseReleased,
          ui::EventType::kMouseEntered, ui::EventType::kMouseExited}) {
      SCOPED_TRACE(testing::Message()
                   << "pointer type " << static_cast<int>(pointer_type)
                   << ", event type " << static_cast<int>(type));
      ui::MouseEvent mouse_event(
          type, gfx::Point(10, 10), gfx::Point(10, 10), ui::EventTimeForNow(),
          ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON,
          ui::PointerDetails(pointer_type, 0));
      parent_view_->OnMouseEvent(&mouse_event);
      EXPECT_EQ(parent_view_->GetLastPointerType(), pointer_type);
    }
  }
}

// Touch and pen down triggers
// WindowEventDispatcher::SynthesizeMouseMoveEvent. These mouse moves are
// synthesized at the ui::Event level and have no OS analog. They exist to
// update hover state and cursor visibility after mouse events are re-enabled.
// Therefore they should not overwrite |last_pointer_type_|.
TEST_F(RenderWidgetHostViewAuraTest,
       SynthesizedMouseDoesNotClobberPenPointerType) {
  // Simulate a pen gesture setting last_pointer_type_ to kPen.
  ui::GestureEventDetails tap_details(ui::EventType::kGestureTapDown);
  tap_details.set_device_type(ui::GestureDeviceType::DEVICE_TOUCHSCREEN);
  tap_details.set_primary_pointer_type(ui::EventPointerType::kPen);
  ui::GestureEvent pen_gesture(0, 0, 0, base::TimeTicks(), tap_details);
  parent_view_->OnGestureEvent(&pen_gesture);
  EXPECT_EQ(parent_view_->GetLastPointerType(), ui::EventPointerType::kPen);

  // A synthesized mouse-move arrives (as aura does when re-enabling mouse
  // events after a touch/pen interaction). It must not clobber kPen.
  ui::MouseEvent synth_mouse(ui::EventType::kMouseMoved, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_IS_SYNTHESIZED, 0);
  parent_view_->OnMouseEvent(&synth_mouse);
  EXPECT_EQ(parent_view_->GetLastPointerType(), ui::EventPointerType::kPen);
}

class RenderWidgetHostViewAuraInputMethodTest
    : public RenderWidgetHostViewAuraTest,
      public ui::InputMethodObserver {
 public:
  RenderWidgetHostViewAuraInputMethodTest() = default;

  RenderWidgetHostViewAuraInputMethodTest(
      const RenderWidgetHostViewAuraInputMethodTest&) = delete;
  RenderWidgetHostViewAuraInputMethodTest& operator=(
      const RenderWidgetHostViewAuraInputMethodTest&) = delete;

  ~RenderWidgetHostViewAuraInputMethodTest() override {}
  void SetUp() override {
    // TODO(crbug.com/40275284) Pass as unique_ptr<>.
    ui::SetUpInputMethodForTesting(new ui::MockInputMethod(nullptr));
    SetUpEnvironment();
    text_input_client_ = nullptr;
  }

  void TearDown() override {
    // text_input_client_ may point at |parent_view_| or something else owned by
    // RenderWidgetHostViewAuraTest and will get destroyed in TearDown().
    text_input_client_ = nullptr;
    RenderWidgetHostViewAuraTest::TearDown();
  }

  // Override from ui::InputMethodObserver.
  void OnFocus() override {}
  void OnBlur() override {}
  void OnCaretBoundsChanged(const ui::TextInputClient* client) override {
    text_input_client_ = client;
  }
  void OnTextInputStateChanged(const ui::TextInputClient* client) override {}
  void OnInputMethodDestroyed(const ui::InputMethod* input_method) override {}

 protected:
  raw_ptr<const ui::TextInputClient> text_input_client_;
};

// This test is for notifying InputMethod for surrounding text changes.
TEST_F(RenderWidgetHostViewAuraInputMethodTest, OnCaretBoundsChanged) {
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  GetInputMethod()->SetFocusedTextInputClient(parent_view_);
  GetInputMethod()->AddObserver(this);

  parent_view_->SelectionChanged(std::u16string(), 0, gfx::Range(),
                                 /*set_by_script=*/false);
  EXPECT_EQ(parent_view_, text_input_client_);

  text_input_client_ = nullptr;

  parent_view_->SelectionBoundsChanged(
      gfx::Rect(0, 0, 10, 10), base::i18n::LEFT_TO_RIGHT,
      gfx::Rect(10, 10, 10, 10), base::i18n::LEFT_TO_RIGHT,
      /*bounding_box=*/gfx::Rect(), true);
  EXPECT_EQ(parent_view_, text_input_client_);

  GetInputMethod()->RemoveObserver(this);
}

// The input method should still receive caret bounds changes even if inputmode
// is NONE. See crbug.com/1114559.
TEST_F(RenderWidgetHostViewAuraInputMethodTest,
       OnCaretBoundsChangedInputModeNone) {
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  GetInputMethod()->SetFocusedTextInputClient(parent_view_);
  GetInputMethod()->AddObserver(this);

  text_input_client_ = nullptr;

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.mode = ui::TEXT_INPUT_MODE_NONE;
  state.value = u"a";
  state.selection = gfx::Range(1, 1);

  GetTextInputManager(parent_view_)->UpdateTextInputState(parent_view_, state);

  EXPECT_EQ(parent_view_, text_input_client_);

  GetInputMethod()->RemoveObserver(this);
}

// Mock InputMethod that runs a closure when IME methods are invoked.
// Simulates a platform IME whose handler pumps the thread message queue,
// allowing a queued task to synchronously destroy the RenderWidgetHostViewAura.
class DestroyingMockInputMethod : public ui::MockInputMethod {
 public:
  DestroyingMockInputMethod() : ui::MockInputMethod(nullptr) {}

  void OnTextInputTypeChanged(ui::TextInputClient* client) override {
    ui::MockInputMethod::OnTextInputTypeChanged(client);
    if (on_text_input_type_changed_) {
      std::move(on_text_input_type_changed_).Run();
    }
  }

  void SetVirtualKeyboardVisibilityIfEnabled(bool should_show) override {
    ui::MockInputMethod::SetVirtualKeyboardVisibilityIfEnabled(should_show);
    if (on_set_virtual_keyboard_visibility_if_enabled_) {
      std::move(on_set_virtual_keyboard_visibility_if_enabled_).Run();
    }
  }

  void DetachTextInputClient(ui::TextInputClient* client) override {
    ui::MockInputMethod::DetachTextInputClient(client);
    if (on_detach_text_input_client_) {
      std::move(on_detach_text_input_client_).Run();
    }
  }

  void CancelComposition(const ui::TextInputClient* client) override {
    ui::MockInputMethod::CancelComposition(client);
    if (on_cancel_composition_) {
      std::move(on_cancel_composition_).Run();
    }
  }

  void set_on_text_input_type_changed(base::OnceClosure closure) {
    on_text_input_type_changed_ = std::move(closure);
  }

  void set_on_set_virtual_keyboard_visibility_if_enabled(
      base::OnceClosure closure) {
    on_set_virtual_keyboard_visibility_if_enabled_ = std::move(closure);
  }

  void set_on_detach_text_input_client(base::OnceClosure closure) {
    on_detach_text_input_client_ = std::move(closure);
  }

  void set_on_cancel_composition(base::OnceClosure closure) {
    on_cancel_composition_ = std::move(closure);
  }

 private:
  base::OnceClosure on_text_input_type_changed_;
  base::OnceClosure on_set_virtual_keyboard_visibility_if_enabled_;
  base::OnceClosure on_detach_text_input_client_;
  base::OnceClosure on_cancel_composition_;
};

class RenderWidgetHostViewAuraReentrantDestructionIME
    : public RenderWidgetHostViewAuraTest {
 public:
  void SetUp() override {
    input_method_ = new DestroyingMockInputMethod();
    // Ownership is transferred to the WindowTreeHost via the InputMethod
    // factory; see SetUpInputMethodForTesting().
    ui::SetUpInputMethodForTesting(input_method_);
    SetUpEnvironment();
  }

  void TearDown() override {
    input_method_ = nullptr;
    RenderWidgetHostViewAuraTest::TearDown();
  }

 protected:
  raw_ptr<DestroyingMockInputMethod> input_method_ = nullptr;
};

// RWHVA::OnUpdateTextInputStateCalled() calls
// GetInputMethod()->OnTextInputTypeChanged(this), which on Windows reaches
// TSFBridge::OnTextInputTypeChanged() -> ITfThreadMgr::SetFocus(). If the
// active TIP pumps the message queue and the view is destroyed re-entrantly,
// on unwind the function continues to dereference the freed `this` and
// `updated_view`.
TEST_F(RenderWidgetHostViewAuraReentrantDestructionIME,
       DestroyDuringOnTextInputTypeChanged) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // `view_` shares the root window (and thus the InputMethod) with
  // `parent_view_`.
  ASSERT_EQ(static_cast<ui::InputMethod*>(input_method_.get()),
            GetInputMethod());

  // Arrange for the view to be synchronously destroyed inside
  // OnTextInputTypeChanged, simulating re-entrant destruction triggered by a
  // TSF callout that pumps a queued window.close() / renderer-gone task.
  input_method_->set_on_text_input_type_changed(
      base::BindLambdaForTesting([&]() {
        widget_host_ = nullptr;
        view_.ExtractAsDangling()->DestroyOrDefer();
      }));

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  // Dispatching this state notifies `view_` (a TextInputManager observer) via
  // OnUpdateTextInputStateCalled(), which calls into the input method above.
  GetTextInputManager(view_)->UpdateTextInputState(view_, state);
}

// RWHVA::OnUpdateTextInputStateCalled() calls
// GetInputMethod()->SetVirtualKeyboardVisibilityIfEnabled(true) when the state
// indicates that the virtual keyboard should be shown. If an observer or
// virtual keyboard controller pumps messages and the view is destroyed
// re-entrantly (e.g. on ChromeOS where KeyboardUIController runs the keyboard
// show/hide cascade), on unwind the function must not dereference freed view
// pointers or stale text input state.
TEST_F(RenderWidgetHostViewAuraReentrantDestructionIME,
       DestroyDuringSetVirtualKeyboardVisibilityIfEnabled) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // `view_` shares the root window (and thus the InputMethod) with
  // `parent_view_`.
  ASSERT_EQ(static_cast<ui::InputMethod*>(input_method_.get()),
            GetInputMethod());

  // The virtual-keyboard branch requires the view to be the InputMethod's
  // focused text input client.
  input_method_->SetFocusedTextInputClient(view_.get());

  // Arrange for the view to be synchronously destroyed inside
  // SetVirtualKeyboardVisibilityIfEnabled.
  input_method_->set_on_set_virtual_keyboard_visibility_if_enabled(
      base::BindLambdaForTesting([&]() {
        widget_host_ = nullptr;
        view_.ExtractAsDangling()->DestroyOrDefer();
      }));

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.mode = ui::TEXT_INPUT_MODE_TEXT;
  state.show_ime_if_needed = true;
  GetTextInputManager(view_.get())->UpdateTextInputState(view_.get(), state);
}

// RWHVA::OnWindowFocused()'s lost-focus branch calls
// DetachFromInputMethod(false). On Windows this reaches
// TSFBridge::RemoveFocusedClient() -> ITfThreadMgr::AssociateFocus(), a
// synchronous COM call into the platform text-services framework that can run
// arbitrary code registered by a third-party Text Input Processor (e.g. an
// IME). DetachFromInputMethod() already guards its own remaining statements
// with a weak_ptr check in case that callout destroys the view re-entrantly,
// but OnWindowFocused()'s lost-focus branch does not: it unconditionally
// continues on to
// `selection_controller_->HideAndDisallowShowingAutomatically()` afterward,
// touching the now-freed `this`.
TEST_F(RenderWidgetHostViewAuraReentrantDestructionIME,
       DestroyDuringDetachTextInputClientOnLostFocus) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  // `view_` shares the root window (and thus the InputMethod) with
  // `parent_view_`.
  ASSERT_EQ(static_cast<ui::InputMethod*>(input_method_.get()),
            GetInputMethod());

  // Focus `view_` so that DetachTextInputClient(view_) below is not a no-op.
  input_method_->SetFocusedTextInputClient(view_.get());

  // Arrange for the view to be synchronously destroyed inside
  // DetachTextInputClient, simulating re-entrant destruction triggered by a
  // TSF/IME callout that pumps a queued window.close() task
  // while the view is losing focus.
  FakeRenderWidgetHostViewAura* raw_view = view_.get();
  input_method_->set_on_detach_text_input_client(
      base::BindLambdaForTesting([&]() {
        widget_host_ = nullptr;
        view_.ExtractAsDangling()->DestroyOrDefer();
      }));

  // If the weak_ptr check wasn't in place, OnWindowFocused()'s lost-focus
  // branch resumes after DetachFromInputMethod() returns and dereferences
  // `this->selection_controller_` on the freed view.
  raw_view->OnWindowFocused(nullptr, raw_view->GetNativeView());
}

// When a mouse press occurs during active composition,
// RenderWidgetHostViewEventHandler::OnMouseEvent calls
// FinishImeCompositionSession(), which triggers
// GetInputMethod()->CancelComposition(this). If the IME callout re-entrantly
// destroys the view (e.g. by pumping a message loop on Windows TSF),
// OnMouseEvent must not touch freed memory or cleared pointers.
TEST_F(RenderWidgetHostViewAuraReentrantDestructionIME,
       DestroyDuringFinishImeCompositionSessionOnMousePressed) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  ASSERT_EQ(static_cast<ui::InputMethod*>(input_method_.get()),
            GetInputMethod());

  input_method_->set_on_cancel_composition(base::BindLambdaForTesting([&]() {
    widget_host_ = nullptr;
    view_.ExtractAsDangling()->DestroyOrDefer();
  }));

  FakeRenderWidgetHostViewAura* target_view = view_.get();
  ui::MouseEvent mouse_press(ui::EventType::kMousePressed, gfx::Point(10, 10),
                             gfx::Point(10, 10), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  target_view->OnMouseEvent(&mouse_press);
}

// When a gesture tap occurs during active composition,
// RenderWidgetHostViewEventHandler::OnGestureEvent calls
// FinishImeCompositionSession(), which triggers
// GetInputMethod()->CancelComposition(this). If the IME callout re-entrantly
// destroys the view, OnGestureEvent must not touch freed memory or cleared
// pointers.
TEST_F(RenderWidgetHostViewAuraReentrantDestructionIME,
       DestroyDuringFinishImeCompositionSessionOnGestureTap) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);
  ASSERT_EQ(static_cast<ui::InputMethod*>(input_method_.get()),
            GetInputMethod());

  input_method_->set_on_cancel_composition(base::BindLambdaForTesting([&]() {
    widget_host_ = nullptr;
    view_.ExtractAsDangling()->DestroyOrDefer();
  }));

  FakeRenderWidgetHostViewAura* target_view = view_.get();
  ui::GestureEventDetails tap_details(ui::EventType::kGestureTap);
  ui::GestureEvent gesture_tap(10, 10, 0, ui::EventTimeForNow(), tap_details);
  target_view->OnGestureEvent(&gesture_tap);
}

using RenderWidgetHostViewAuraIMETest =
    RenderWidgetHostViewAuraReentrantDestructionIME;

// Regression test for crbug.com/574410501: during a cross-RenderFrameHost
// navigation, CommitPending() swaps the primary main frame to the incoming
// RenderWidgetHostViewAura and focuses it before UnloadOldFrame() clears
// TextInputManager::active_view_ for the outgoing view. Verify that when the
// outgoing (now non-primary) view subsequently deactivates, the focused
// incoming view dispatches OnTextInputTypeChanged(TEXT_INPUT_TYPE_NONE) to the
// InputMethod so any open virtual keyboard is dismissed.
TEST_F(RenderWidgetHostViewAuraIMETest, DeactivatingOldPrimaryNotifiesIME) {
  class RecordingInputMethodObserver : public ui::InputMethodObserver {
   public:
    void OnFocus() override {}
    void OnBlur() override {}
    void OnCaretBoundsChanged(const ui::TextInputClient* client) override {}
    void OnTextInputStateChanged(const ui::TextInputClient* client) override {
      notifications.emplace_back(client, client ? client->GetTextInputType()
                                                : ui::TEXT_INPUT_TYPE_NONE);
    }
    void OnInputMethodDestroyed(const ui::InputMethod* input_method) override {}

    std::vector<std::pair<const ui::TextInputClient*, ui::TextInputType>>
        notifications;
  };

  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  MockRenderWidgetHostDelegate* delegate = render_widget_host_delegate();
  TextInputManager* manager = GetTextInputManager(view_);

  // 1) `view_` is the focused primary main frame widget with an active search
  // input (e.g. chrome://os-settings/ search box).
  delegate->set_primary_main_frame_widget(widget_host_);
  delegate->set_focused_widget(widget_host_);
  view_->OnWindowFocused(view_->GetNativeView(), nullptr);
  ASSERT_EQ(view_.get(), input_method_->GetTextInputClient());

  ui::mojom::TextInputState search_state;
  search_state.type = ui::TEXT_INPUT_TYPE_SEARCH;
  manager->UpdateTextInputState(view_, search_state);
  ASSERT_EQ(view_.get(), manager->active_view_for_testing());
  ASSERT_EQ(ui::TEXT_INPUT_TYPE_SEARCH, view_->GetTextInputType());

  // 2) Create speculative `new_view` after `view_` is already active, then
  // simulate CommitPending(): `new_host` becomes the primary main frame and
  // `new_view` gains Aura focus while `active_view_` still points to `view_`.
  auto* new_host = MockRenderWidgetHostImpl::Create(
      GetFrameTree(), delegate, site_instance_group_->GetSafeRef(),
      process_host_->GetNextRoutingID(), /*hidden=*/false);
  auto* new_view = new FakeRenderWidgetHostViewAura(new_host);
  new_view->InitAsChild(nullptr);
  ParentHostView(new_view, parent_view_);
  ASSERT_EQ(manager, GetTextInputManager(new_view));

  delegate->set_primary_main_frame_widget(new_host);
  delegate->set_focused_widget(new_host);
  view_->OnWindowFocused(new_view->GetNativeView(), view_->GetNativeView());
  new_view->OnWindowFocused(new_view->GetNativeView(), view_->GetNativeView());
  ASSERT_EQ(new_view, input_method_->GetTextInputClient());
  ASSERT_EQ(ui::TEXT_INPUT_TYPE_SEARCH, new_view->GetTextInputType());
  ASSERT_FALSE(manager->IsViewFocused(view_));

  // 3) Simulate UnloadOldFrame() -> DidEnterBackForwardCache(`view_`) clearing
  // `active_view_`. `new_view` must notify the InputMethod that its
  // TextInputType transitioned from SEARCH to NONE.
  RecordingInputMethodObserver observer;
  input_method_->AddObserver(&observer);
  manager->DidEnterBackForwardCache(view_);
  input_method_->RemoveObserver(&observer);

  EXPECT_EQ(nullptr, manager->active_view_for_testing());
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_NONE, new_view->GetTextInputType());
  ASSERT_EQ(1u, observer.notifications.size());
  EXPECT_EQ(new_view, observer.notifications[0].first);
  EXPECT_EQ(ui::TEXT_INPUT_TYPE_NONE, observer.notifications[0].second);

  delegate->set_primary_main_frame_widget(std::nullopt);
  DestroyView(new_view);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
class MockVirtualKeyboardController final
    : public ui::VirtualKeyboardController {
 public:
  MockVirtualKeyboardController() = default;

  MockVirtualKeyboardController(const MockVirtualKeyboardController&) = delete;
  MockVirtualKeyboardController& operator=(
      const MockVirtualKeyboardController&) = delete;

  bool DisplayVirtualKeyboard() override {
    virtual_keyboard_requested_ = true;
    return virtual_keyboard_requested_;
  }

  void DismissVirtualKeyboard() override {
    virtual_keyboard_requested_ = false;
  }

  void AddObserver(ui::VirtualKeyboardControllerObserver* observer) override {
    observer_count_++;
  }

  void RemoveObserver(
      ui::VirtualKeyboardControllerObserver* observer) override {
    observer_count_--;
  }

  bool IsKeyboardVisible() override { return virtual_keyboard_requested_; }

  size_t observer_count() const { return observer_count_; }

 private:
  size_t observer_count_ = 0;
  bool virtual_keyboard_requested_ = false;
};

class RenderWidgetHostViewAuraKeyboardMockInputMethod
    : public ui::MockInputMethod {
 public:
  RenderWidgetHostViewAuraKeyboardMockInputMethod()
      : MockInputMethod(nullptr) {}

  RenderWidgetHostViewAuraKeyboardMockInputMethod(
      const RenderWidgetHostViewAuraKeyboardMockInputMethod&) = delete;
  RenderWidgetHostViewAuraKeyboardMockInputMethod& operator=(
      const RenderWidgetHostViewAuraKeyboardMockInputMethod&) = delete;

  ui::VirtualKeyboardController* GetVirtualKeyboardController() override {
    return &keyboard_controller_;
  }
  size_t keyboard_controller_observer_count() const {
    return keyboard_controller_.observer_count();
  }
  void SetVirtualKeyboardVisibilityIfEnabled(bool should_show) override {
    if (should_show) {
      keyboard_controller_.DisplayVirtualKeyboard();
    } else {
      keyboard_controller_.DismissVirtualKeyboard();
    }
  }
  bool IsKeyboardVisible() { return keyboard_controller_.IsKeyboardVisible(); }

 private:
  MockVirtualKeyboardController keyboard_controller_;
};

class RenderWidgetHostViewAuraKeyboardTest
    : public RenderWidgetHostViewAuraTest {
 public:
  RenderWidgetHostViewAuraKeyboardTest() = default;

  RenderWidgetHostViewAuraKeyboardTest(
      const RenderWidgetHostViewAuraKeyboardTest&) = delete;
  RenderWidgetHostViewAuraKeyboardTest& operator=(
      const RenderWidgetHostViewAuraKeyboardTest&) = delete;

  ~RenderWidgetHostViewAuraKeyboardTest() override {}
  void SetUp() override {
    // TODO(crbug.com/40275284) Pass as unique_ptr<>.
    ui::SetUpInputMethodForTesting(
        new RenderWidgetHostViewAuraKeyboardMockInputMethod());
    SetUpEnvironment();
  }

  RenderWidgetHostViewAuraKeyboardMockInputMethod* GetMockInputMethod() const {
    return static_cast<RenderWidgetHostViewAuraKeyboardMockInputMethod*>(
        GetInputMethod());
  }

  size_t keyboard_controller_observer_count() const {
    return GetMockInputMethod()->keyboard_controller_observer_count();
  }
  bool IsKeyboardVisible() const {
    return GetMockInputMethod()->IsKeyboardVisible();
  }
};
#endif

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(RenderWidgetHostViewAuraKeyboardTest,
       UpdateTextInputStateUpdatesVirtualKeyboardState) {
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.mode = ui::TEXT_INPUT_MODE_NONE;
  state.last_vk_visibility_request =
      ui::mojom::VirtualKeyboardVisibilityRequest::SHOW;

  EXPECT_EQ(IsKeyboardVisible(), false);

  GetTextInputManager(parent_view_)->UpdateTextInputState(parent_view_, state);

  EXPECT_EQ(IsKeyboardVisible(), true);

  state.last_vk_visibility_request =
      ui::mojom::VirtualKeyboardVisibilityRequest::HIDE;
  GetTextInputManager(parent_view_)->UpdateTextInputState(parent_view_, state);

  EXPECT_EQ(IsKeyboardVisible(), false);
}
#endif

#if BUILDFLAG(IS_WIN)
TEST_F(RenderWidgetHostViewAuraKeyboardTest, KeyboardObserverDestroyed) {
  parent_view_->SetLastPointerType(ui::EventPointerType::kTouch);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
  EXPECT_EQ(IsKeyboardVisible(), true);
  // Detach the RenderWidgetHostViewAura from the IME.
  parent_view_->DetachFromInputMethod(true);
  EXPECT_EQ(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 0u);
}

TEST_F(RenderWidgetHostViewAuraKeyboardTest, NoKeyboardObserverForMouseInput) {
  // Not checking for both touch and mouse inputs here as the user could use
  // mouse and touch input on a touch device. The keyboard observer shouldn't be
  // removed after it has been registered with a touch input and we received a
  // mouse event.
  // Do not show virtual keyboard for mouse inputs.
  parent_view_->SetLastPointerType(ui::EventPointerType::kMouse);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(keyboard_controller_observer_count(), 0u);
  EXPECT_EQ(IsKeyboardVisible(), false);
}

TEST_F(RenderWidgetHostViewAuraKeyboardTest,
       KeyboardObserverForOnlyTouchInput) {
  // Show virtual keyboard for touch inputs.
  parent_view_->SetLastPointerType(ui::EventPointerType::kTouch);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
  EXPECT_EQ(IsKeyboardVisible(), true);
}

TEST_F(RenderWidgetHostViewAuraKeyboardTest,
       KeyboardObserverForFocusedNodeChanged) {
  // Show virtual keyboard for touch inputs.
  parent_view_->SetLastPointerType(ui::EventPointerType::kTouch);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_EQ(IsKeyboardVisible(), true);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);

  // Change the focused node to a read-only node so the keyboard is dismissed,
  // but the keyboard observer should still be valid.
  parent_view_->FocusedNodeChanged(false, gfx::Rect());
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
  EXPECT_EQ(IsKeyboardVisible(), false);
  // Detaching the input method should destroy the keyboard observer.
  parent_view_->DetachFromInputMethod(true);
  EXPECT_EQ(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 0u);
}

TEST_F(RenderWidgetHostViewAuraKeyboardTest, KeyboardObserverForPenInput) {
  // Show virtual keyboard for pen inputs.
  parent_view_->SetLastPointerType(ui::EventPointerType::kPen);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
}

TEST_F(RenderWidgetHostViewAuraKeyboardTest,
       KeyboardObserverDetachDuringWindowDestroy) {
  parent_view_->SetLastPointerType(ui::EventPointerType::kTouch);
  ActivateViewForTextInputManager(parent_view_, ui::TEXT_INPUT_TYPE_TEXT);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
  EXPECT_EQ(IsKeyboardVisible(), true);
  // Detach the RenderWidgetHostViewAura from the IME, but don't destroy the
  // Vk controller as it might need to notify about VK hide so the sites can
  // reflow their content.
  parent_view_->DetachFromInputMethod(false);
  EXPECT_EQ(IsKeyboardVisible(), false);
  EXPECT_NE(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 1u);
  // Detach the keyboard observer as the window is getting destroyed.
  parent_view_->DetachFromInputMethod(true);
  EXPECT_EQ(parent_view_->virtual_keyboard_controller_win_.get(), nullptr);
  EXPECT_EQ(keyboard_controller_observer_count(), 0u);
}

class InputMethodStateAuraHandwritingTest : public InputMethodStateAuraTest {
 public:
  InputMethodStateAuraHandwritingTest() = default;

  InputMethodStateAuraHandwritingTest(
      const InputMethodStateAuraHandwritingTest&) = delete;
  InputMethodStateAuraHandwritingTest& operator=(
      const InputMethodStateAuraHandwritingTest&) = delete;

  ~InputMethodStateAuraHandwritingTest() override = default;

  void SetUp() override {
    InputMethodStateAuraTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        stylus_handwriting::win::kStylusHandwritingWin);
    stylus_handwriting_win_test_helper_.SetUpDefaultMockInfrastructure();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  StylusHandwritingWinTestHelper stylus_handwriting_win_test_helper_;
};

// This test checks the histograms logged by Stylus Handwriting.
TEST_F(InputMethodStateAuraHandwritingTest, CheckHistograms) {
  base::HistogramTester histogram_tester;

  ui::StylusHandwritingPropertiesWin last_stylus_handwriting_properties;
  StylusHandwritingControllerWin::OnFocusHandwritingTargetCallback
      handwriting_callback;
  StylusHandwritingControllerWin* instance =
      StylusHandwritingControllerWin::GetInstance();
  instance->OnStartStylusWriting(tab_view(), handwriting_callback,
                                 last_stylus_handwriting_properties);
  histogram_tester.ExpectBucketCount(
      "Stylus.Handwriting.RequestHandwritingForPointer", 0, 1);

  tab_view()->OnEditElementFocusedForStylusWriting(nullptr);
  histogram_tester.ExpectBucketCount("Stylus.Handwriting.TSFFocus", 0, 1);

  tab_view()->OnEditElementFocusedForStylusWriting(
      CreateStylusWritingFocusResultForTesting());
  histogram_tester.ExpectBucketCount("Stylus.Handwriting.TSFFocus", 1, 1);
}

// This test is for "proximate" character bounds GetTextExt behavior.
TEST_F(InputMethodStateAuraHandwritingTest, GetProximateCharacterBounds) {
  std::optional<gfx::Rect> bound;
  // If there isn't an active view, there should be no bounds.
  bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 2));
  EXPECT_FALSE(bound.has_value());
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);

    // If the cache hasn't been populated, there should be no bounds.
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 2));
    EXPECT_FALSE(bound.has_value());

    // Simulate an IPC to set character bounds for the view.
    views_[index]->OnEditElementFocusedForStylusWriting(
        CreateStylusWritingFocusResultForTesting());
    const bool cache_available_for_view = views_[index] == tab_view();

    // No bounds for empty range.
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 1));
    EXPECT_FALSE(bound);

    // No bounds for reversed range.
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(2, 1));
    EXPECT_FALSE(bound);

    // No bounds at [0].
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(0, 1));
    EXPECT_FALSE(bound);

    // Valid bounds at [1].
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 2));
    EXPECT_EQ(bound.has_value(), cache_available_for_view);
    if (cache_available_for_view) {
      EXPECT_EQ(bound.value(), gfx::Rect(10, 0, 10, 10));
    }

    // Valid bounds at [2].
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(2, 3));
    EXPECT_EQ(bound.has_value(), cache_available_for_view);
    if (cache_available_for_view) {
      EXPECT_EQ(bound.value(), gfx::Rect(20, 0, 10, 10));
    }

    // Valid bounds for the range [1, 3), joins both [1] and [2].
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 3));
    EXPECT_EQ(bound.has_value(), cache_available_for_view);
    if (cache_available_for_view) {
      EXPECT_EQ(bound.value(), gfx::Rect(10, 0, 20, 10));
    }

    // No bounds when range extends beyond "proximate" cache.
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(0, 3));
    EXPECT_FALSE(bound);
    bound = text_input_client()->GetProximateCharacterBounds(gfx::Range(1, 4));
    EXPECT_FALSE(bound);

    // Simulate an IPC to clear character bounds for the view.
    views_[index]->OnEditElementFocusedForStylusWriting(nullptr);
  }
}

// This test is for "proximate" character bounds GetACPFromPoint behavior.
TEST_F(InputMethodStateAuraHandwritingTest,
       GetProximateCharacterIndexFromPoint) {
  constexpr gfx::Point kMissLeft(0, 0);
  constexpr gfx::Point kMissRight(100, 0);
  constexpr gfx::Point kHit1(15, 5);
  constexpr gfx::Point kHit2(25, 5);
  constexpr gfx::Point kHit1Right(18, 5);
  constexpr gfx::Point kHit2Left(21, 5);
  constexpr ui::IndexFromPointFlags kNoFlags = ui::IndexFromPointFlags::kNone;
  constexpr ui::IndexFromPointFlags kNearestToContainedPoint =
      ui::IndexFromPointFlags::kNearestToContainedPoint;
  constexpr ui::IndexFromPointFlags kNearestToUncontainedPoint =
      ui::IndexFromPointFlags::kNearestToUncontainedPoint;
  constexpr ui::IndexFromPointFlags kNearestToPoint =
      ui::IndexFromPointFlags::kNearestToPoint;
  std::optional<size_t> acp_index;
  // If there isn't an active view, there should be no bounds.
  acp_index = text_input_client()->GetProximateCharacterIndexFromPoint(
      kHit1, ui::IndexFromPointFlags::kNone);
  EXPECT_FALSE(acp_index.has_value());
  for (auto index : active_view_sequence_) {
    ActivateViewForTextInputManager(views_[index], ui::TEXT_INPUT_TYPE_TEXT);

    // If the cache hasn't been populated, there should be no bounds.
    acp_index = text_input_client()->GetProximateCharacterIndexFromPoint(
        kHit1, ui::IndexFromPointFlags::kNone);
    EXPECT_FALSE(acp_index.has_value());

    // Simulate an IPC to set character bounds for the view.
    views_[index]->OnEditElementFocusedForStylusWriting(
        CreateStylusWritingFocusResultForTesting());
    const bool cache_available_for_view = views_[index] == tab_view();

    constexpr struct {
      gfx::Point point;
      const ui::IndexFromPointFlags flags;
      const std::optional<size_t> expect_index;
    } kTestCases[] = {
        // [kNone] cases
        {kMissLeft, kNoFlags, std::nullopt},
        {kHit1, kNoFlags, {1}},
        {kHit2, kNoFlags, {2}},
        {kHit1Right, kNoFlags, {1}},
        {kHit2Left, kNoFlags, {2}},
        // [kNearestToContainedPoint] cases
        {kMissLeft, kNearestToContainedPoint, std::nullopt},
        {kHit1, kNearestToContainedPoint, {1}},
        {kHit2, kNearestToContainedPoint, {2}},
        {kHit1Right, kNearestToContainedPoint, {2}},  // Rounds to [2].
        {kHit2Left, kNearestToContainedPoint, {2}},   // Closer to [2].
        // [kNearestToUncontainedPoint] cases
        {kMissLeft, kNearestToUncontainedPoint, {1}},
        {kMissRight, kNearestToUncontainedPoint, {2}},
        {kHit1, kNearestToUncontainedPoint, {1}},
        {kHit2, kNearestToUncontainedPoint, {2}},
        {kHit1Right, kNearestToUncontainedPoint, {1}},
        {kHit2Left, kNearestToUncontainedPoint, {2}},
        // [kNearestToPoint] cases
        {kMissLeft, kNearestToPoint, {1}},
        {kMissRight, kNearestToPoint, {2}},
        {kHit1, kNearestToPoint, {1}},
        {kHit2, kNearestToPoint, {2}},
        {kHit1Right, kNearestToPoint, {2}},  // Rounds to [2].
        {kHit2Left, kNearestToPoint, {2}},   // Closer to [2].
    };

    size_t iteration = 0;
    for (const auto& test : kTestCases) {
      acp_index = text_input_client()->GetProximateCharacterIndexFromPoint(
          test.point, test.flags);
      EXPECT_EQ(acp_index.has_value(),
                cache_available_for_view && test.expect_index.has_value())
          << "[" << index << ":" << iteration << "]";
      if (cache_available_for_view) {
        EXPECT_EQ(acp_index, test.expect_index)
            << "[" << index << ":" << iteration << "]"
            << " point: " << test.point.ToString() << ", flags: " << test.flags;
      }
      ++iteration;
    }

    // Simulate an IPC to clear character bounds for the view.
    views_[index]->OnEditElementFocusedForStylusWriting(nullptr);
  }
}

TEST(IndexFromPointFlagsTest, OStreamOperator) {
  std::stringstream none;
  none << ui::IndexFromPointFlags::kNone;
  std::stringstream nearest_to_contained_point;
  nearest_to_contained_point
      << ui::IndexFromPointFlags::kNearestToContainedPoint;
  std::stringstream nearest_to_uncontained_point;
  nearest_to_uncontained_point
      << ui::IndexFromPointFlags::kNearestToUncontainedPoint;
  std::stringstream nearest_to_point;
  nearest_to_point << ui::IndexFromPointFlags::kNearestToPoint;
  std::stringstream oob_bit;
  oob_bit << static_cast<ui::IndexFromPointFlags>(0x04);
  std::stringstream all_bits;
  all_bits << static_cast<ui::IndexFromPointFlags>(~static_cast<size_t>(0));
  EXPECT_STREQ(none.str().c_str(), "None");
  EXPECT_STREQ(nearest_to_contained_point.str().c_str(),
               "NearestToContainedPoint");
  EXPECT_STREQ(nearest_to_uncontained_point.str().c_str(),
               "NearestToUncontainedPoint");
  EXPECT_STREQ(nearest_to_point.str().c_str(), "NearestToPoint");
  EXPECT_STREQ(oob_bit.str().c_str(), "Unknown(0x04)");
  EXPECT_STREQ(all_bits.str().c_str(), "Unknown(0xff)");
}

// Test fixture for verifying OnFocusFailed behavior in stylus handwriting.
// Sets up the StylusHandwritingControllerWin with mock infrastructure that
// supports putting the controller into "waiting for focus result" state.
class StylusHandwritingOnFocusFailedAuraTest
    : public RenderWidgetHostViewAuraTest {
 public:
  StylusHandwritingOnFocusFailedAuraTest() = default;
  ~StylusHandwritingOnFocusFailedAuraTest() override = default;

  void SetUp() override {
    RenderWidgetHostViewAuraTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        stylus_handwriting::win::kStylusHandwritingWin);
    stylus_handwriting_win_test_helper_.SetUpDefaultMockInfrastructure();
    stylus_handwriting_win_test_helper_
        .DefaultMockRequestHandwritingForPointerMethod();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  StylusHandwritingWinTestHelper stylus_handwriting_win_test_helper_;
  Microsoft::WRL::ComPtr<MockTfFocusHandwritingTargetArgsImpl> mock_focus_args_;
};

// Verify that OnEditElementFocusedForStylusWriting with a null focus_result
// calls OnFocusFailed, which signals TF_NO_HANDWRITING_TARGET to the Shell
// Handwriting API.
TEST_F(StylusHandwritingOnFocusFailedAuraTest, NullFocusResult) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  mock_focus_args_ =
      stylus_handwriting_win_test_helper_.SetUpWaitingForFocusResult(
          view_->GetWeakPtr());

  EXPECT_CALL(*mock_focus_args_.Get(), SetResponse(::TF_NO_HANDWRITING_TARGET))
      .Times(1);

  view_->OnEditElementFocusedForStylusWriting(nullptr);

  EXPECT_FALSE(
      StylusHandwritingControllerWin::GetInstance()->IsWaitingForFocusResult());
}

// Verify that destroying the view that initiated an in-flight handwriting
// session calls OnFocusFailed, signaling cancellation to the Shell Handwriting
// API.
TEST_F(StylusHandwritingOnFocusFailedAuraTest,
       InitiatingViewDestructionFailsFocus) {
  FakeRenderWidgetHostViewAura* initiating_view = CreateView();
  initiating_view->InitAsChild(nullptr);
  aura::client::ParentWindowWithContext(
      initiating_view->GetNativeView(), aura_test_helper_->GetContext(),
      gfx::Rect(), display::kInvalidDisplayId);

  mock_focus_args_ =
      stylus_handwriting_win_test_helper_.SetUpWaitingForFocusResult(
          initiating_view->GetWeakPtr());

  EXPECT_CALL(*mock_focus_args_.Get(), SetResponse(::TF_NO_HANDWRITING_TARGET))
      .Times(1);

  DestroyView(initiating_view);

  EXPECT_FALSE(
      StylusHandwritingControllerWin::GetInstance()->IsWaitingForFocusResult());
}

// Verify that destroying a view that did NOT initiate the in-flight handwriting
// session leaves the session untouched (does not call OnFocusFailed). This is
// the regression test for a non-initiating ~RWHVA ending an unrelated session.
TEST_F(StylusHandwritingOnFocusFailedAuraTest,
       NonInitiatingViewDestructionPreservesFocus) {
  InitViewForFrame(nullptr);
  view_->ShowWithVisibility(PageVisibilityState::kVisible);
  mock_focus_args_ =
      stylus_handwriting_win_test_helper_.SetUpWaitingForFocusResult(
          view_->GetWeakPtr());

  EXPECT_CALL(*mock_focus_args_.Get(), SetResponse(_)).Times(0);

  // Create and destroy an unrelated view that never started handwriting.
  FakeRenderWidgetHostViewAura* unrelated_view = CreateView();
  unrelated_view->InitAsChild(nullptr);
  aura::client::ParentWindowWithContext(
      unrelated_view->GetNativeView(), aura_test_helper_->GetContext(),
      gfx::Rect(), display::kInvalidDisplayId);
  DestroyView(unrelated_view);

  EXPECT_TRUE(
      StylusHandwritingControllerWin::GetInstance()->IsWaitingForFocusResult());

  // Verify expectations now otherwise `view_` destruction on fixture teardown
  // will trigger the Times(0) expectation above.
  testing::Mock::VerifyAndClearExpectations(mock_focus_args_.Get());
}

// Verify that if the view that initiated an in-flight session is destroyed
// after the session started but before TSF delivers FocusHandwritingTarget, the
// subsequent FocusHandwritingTarget is declined immediately (responding
// TF_NO_HANDWRITING_TARGET) rather than forwarded, so the Shell Handwriting API
// is not left awaiting a response that can never arrive.
TEST_F(StylusHandwritingOnFocusFailedAuraTest,
       InitiatingViewDestroyedBeforeTargetDeclinesFocus) {
  FakeRenderWidgetHostViewAura* initiating_view = CreateView();
  initiating_view->InitAsChild(nullptr);
  aura::client::ParentWindowWithContext(
      initiating_view->GetNativeView(), aura_test_helper_->GetContext(),
      gfx::Rect(), display::kInvalidDisplayId);

  // Start the session without delivering FocusHandwritingTarget.
  mock_focus_args_ =
      stylus_handwriting_win_test_helper_.SetUpStartedStylusWriting(
          initiating_view->GetWeakPtr());
  auto* controller = StylusHandwritingControllerWin::GetInstance();
  ASSERT_FALSE(controller->IsWaitingForFocusResult());

  EXPECT_CALL(*mock_focus_args_.Get(), SetResponse(::TF_NO_HANDWRITING_TARGET))
      .Times(1);

  // Destroying the initiating view before the target arrives should arm the
  // decline.
  DestroyView(initiating_view);

  // When TSF delivers the target, it is declined synchronously and no focus
  // result remains pending.
  auto sink = controller->GetCallbackSinkForTesting();
  ASSERT_TRUE(sink);
  EXPECT_EQ(S_OK, sink->FocusHandwritingTarget(mock_focus_args_.Get()));
  EXPECT_FALSE(controller->IsWaitingForFocusResult());
}

#endif  // BUILDFLAG(IS_WIN)

TEST_F(RenderWidgetHostViewAuraTest, ForceSpecifiedDeadline) {
  EXPECT_EQ(std::nullopt, parent_view_->GetForceSpecifiedDeadlineForTesting());
  parent_view_->SetForceSpecifiedDeadline(5);
  EXPECT_EQ(5u, parent_view_->GetForceSpecifiedDeadlineForTesting());
  parent_view_->SetForceSpecifiedDeadline(std::nullopt);
  EXPECT_EQ(std::nullopt, parent_view_->GetForceSpecifiedDeadlineForTesting());
}

TEST_F(RenderWidgetHostViewAuraTest, DeferredDestructionWindowTeardown) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  // Pin the view to simulate an active input event dispatch.
  std::optional<input::ScopedInputDispatchPin> pin;
  pin.emplace(view_);

  // Request destruction. Because the view is pinned, actual deletion is
  // deferred.
  view_->DestroyOrDefer();
  EXPECT_TRUE(view_->destroy_pending());
  EXPECT_NE(nullptr, view_->GetNativeView());

  // Destroy the native Aura window while destruction is deferred.
  // In OnWindowDestroyed(), window_ is cleared and the destroy_pending()
  // check prevents re-entering DestroyOrDefer().
  aura::Window* window = view_->GetNativeView();
  aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouches(window);
  aura::Env::GetInstance()->gesture_recognizer()->CleanupStateForConsumer(
      window);
  delete window;
  EXPECT_EQ(nullptr, view_->GetNativeView());
  EXPECT_TRUE(view_->destroy_pending());

  // Any subsequent call to DestroyOrDefer() while pinned should be an
  // idempotent no-op.
  view_->DestroyOrDefer();
  EXPECT_TRUE(view_->destroy_pending());

  // Subsequent input events arriving while destruction is pending should be
  // safely handled and dropped without crashing or dereferencing host().
  ui::TouchEvent touch(ui::EventType::kTouchPressed, gfx::Point(10, 10),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  view_->OnTouchEvent(&touch);
  EXPECT_TRUE(touch.handled());

  ui::GestureEventDetails gesture_details(ui::EventType::kGestureTap);
  ui::GestureEvent gesture(10, 10, 0, ui::EventTimeForNow(), gesture_details);
  view_->OnGestureEvent(&gesture);
  EXPECT_TRUE(gesture.handled());

  ui::ScrollEvent scroll(ui::EventType::kScroll, gfx::PointF(10, 10),
                         gfx::PointF(10, 10), ui::EventTimeForNow(), 0, 0, 10,
                         0, 10, 1);
  view_->OnScrollEvent(&scroll);
  EXPECT_TRUE(scroll.handled());

  // Unpin the view. DestroyImpl() is now invoked, which must see that window_
  // is null and cleanly delete the view without attempting to delete the
  // already-destroyed window.
  view_ = nullptr;
  pin.reset();
}

TEST_F(RenderWidgetHostViewAuraTest, WindowDestroyedFirstWhilePinned) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  // Pin the view to simulate an in-flight input event.
  std::optional<input::ScopedInputDispatchPin> pin;
  pin.emplace(view_);

  // Destroy the native Aura window directly while pinned.
  // OnWindowDestroyed() should run, clear window_, see destroy_pending() is
  // false, and invoke DestroyOrDefer(). Because the view is pinned,
  // DestroyOrDefer() sets destroy_pending_ = true and defers DestroyImpl().
  aura::Window* window = view_->GetNativeView();
  aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouches(window);
  aura::Env::GetInstance()->gesture_recognizer()->CleanupStateForConsumer(
      window);
  delete window;

  EXPECT_EQ(nullptr, view_->GetNativeView());
  EXPECT_TRUE(view_->destroy_pending());

  // A subsequent DestroyOrDefer() (e.g. from RenderWidgetHostImpl::Destroy())
  // should safely early-out idempotently without crashing.
  view_->DestroyOrDefer();
  EXPECT_TRUE(view_->destroy_pending());

  // Unpin the view to complete destruction cleanly.
  view_ = nullptr;
  pin.reset();
}

TEST_F(RenderWidgetHostViewAuraTest, TouchDispatchSurvivesSynchronousDestroy) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  class ViewDestroyingInputObserver
      : public RenderWidgetHost::InputEventObserver {
   public:
    explicit ViewDestroyingInputObserver(RenderWidgetHostViewAura* view)
        : view_(view) {}
    void OnInputEvent(const RenderWidgetHost& host,
                      const blink::WebInputEvent& event,
                      InputEventSource source) override {
      if (view_) {
        fired_ = true;
        view_.ExtractAsDangling()->DestroyOrDefer();
      }
    }
    bool fired() const { return fired_; }

   private:
    raw_ptr<RenderWidgetHostViewAura> view_ = nullptr;
    bool fired_ = false;
  };

  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();
  ViewDestroyingInputObserver observer(target_view);
  widget_host_->AddInputEventObserver(&observer);

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  target_view->OnTouchEvent(&press);

  EXPECT_TRUE(observer.fired());
  widget_host_->RemoveInputEventObserver(&observer);
}

TEST_F(RenderWidgetHostViewAuraTest,
       MouseDispatchSurvivesSynchronousDestroyInForwardMouseEventToParent) {
  InitViewForFrame(nullptr);

  // A parent window delegate that destroys the child window during
  // OnMouseEvent. This simulates the behavior of
  // WebContentsViewAura::OnMouseEvent on Windows, where
  // ForwardMouseEventToParent() calls ActivateContents() on the delegate, which
  // can synchronously destroy the WebContents (and therefore the Aura window).
  class DestroyingParentWindowDelegate : public aura::test::TestWindowDelegate {
   public:
    explicit DestroyingParentWindowDelegate(
        RenderWidgetHostViewAura* child_view)
        : child_view_(child_view) {}

    void OnMouseEvent(ui::MouseEvent* event) override {
      if (child_view_) {
        fired_ = true;
        aura::Window* window = child_view_->GetNativeView();
        aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouches(
            window);
        aura::Env::GetInstance()->gesture_recognizer()->CleanupStateForConsumer(
            window);
        delete window;
        child_view_ = nullptr;
      }
    }

    bool fired() const { return fired_; }

   private:
    raw_ptr<RenderWidgetHostViewAura> child_view_ = nullptr;
    bool fired_ = false;
  };

  aura::Window* root = parent_view_->GetNativeView()->GetRootWindow();
  DestroyingParentWindowDelegate parent_delegate(view_.get());
  std::unique_ptr<aura::Window> parent = std::make_unique<aura::Window>(&parent_delegate);
  parent->Init(ui::LAYER_NOT_DRAWN);
  parent->Show();
  root->AddChild(parent.get());
  parent->AddChild(view_->GetNativeView());

  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();

  ui::MouseEvent mouse_press(ui::EventType::kMousePressed, gfx::Point(10, 10),
                             gfx::Point(10, 10), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  target_view->OnMouseEvent(&mouse_press);

  EXPECT_TRUE(parent_delegate.fired());
}

// Regression test for crbug.com/567673405. An observer notified during
// DestroyOrDefer() may synchronously dispatch input to the view, taking and
// releasing a ScopedInputDispatchPin. Releasing that pin must not delete the
// view while DestroyOrDefer() is still on the stack; otherwise the remainder
// of teardown would use a freed object, and DestroyImpl() would run twice.
TEST_F(RenderWidgetHostViewAuraTest,
       PinReleasedDuringDestroyNotificationDoesNotDestroyEarly) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  class PinningObserver : public input::RenderWidgetHostViewInputObserver {
   public:
    explicit PinningObserver(aura::WindowTracker* tracker)
        : tracker_(tracker) {}

    void OnRenderWidgetHostViewInputDestroyed(
        input::RenderWidgetHostViewInput* view) override {
      view->RemoveObserver(this);
      aura::Window* window =
          static_cast<RenderWidgetHostViewAura*>(view)->GetNativeView();
      // Simulate a synchronous input dispatch to |view| during teardown.
      {
        input::ScopedInputDispatchPin pin(view);
      }
      // DestroyImpl() deletes the native window; it must not have run yet.
      notified_ = true;
      window_survived_unpin_ = tracker_->Contains(window);
    }

    bool notified() const { return notified_; }
    bool window_survived_unpin() const { return window_survived_unpin_; }

   private:
    raw_ptr<aura::WindowTracker> tracker_;
    bool notified_ = false;
    bool window_survived_unpin_ = false;
  };

  aura::Window* window = view_->GetNativeView();
  aura::WindowTracker tracker({window});
  PinningObserver observer(&tracker);
  view_->AddObserver(&observer);

  view_.ExtractAsDangling()->DestroyOrDefer();

  EXPECT_TRUE(observer.notified());
  EXPECT_TRUE(observer.window_survived_unpin());
  // DestroyImpl() ran once DestroyOrDefer() finished, deleting the window.
  EXPECT_FALSE(tracker.Contains(window));
}

TEST_F(RenderWidgetHostViewAuraTest,
       InitAsChildWithoutRootWindowPopulatesScreenInfo) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kPopulateUnattachedAuraScreenInfo);

  // When a RenderWidgetHostViewAura is initialized without a parent view (or
  // with an unattached parent view), it has no root window. Verify that
  // InitAsChild() populates screen_infos_ from the display for new windows
  // without triggering SynchronizeVisualProperties() while detached/hidden.
  FakeRenderWidgetHostViewAura* hidden_view = CreateView(/*hidden=*/true);
  hidden_view->InitAsChild(nullptr);
  EXPECT_FALSE(hidden_view->GetScreenInfo().rect.IsEmpty());
  EXPECT_EQ(hidden_view->GetScreenInfo().rect,
            display::Screen::Get()->GetDisplayForNewWindows().bounds());
  EXPECT_EQ(
      hidden_view->GetDeviceScaleFactor(),
      display::Screen::Get()->GetDisplayForNewWindows().device_scale_factor());
  EXPECT_TRUE(static_cast<MockRenderWidgetHostImpl*>(hidden_view->host())
                  ->visual_properties()
                  .empty());
  DestroyView(hidden_view);

  // Also verify when initialized with an unattached parent window.
  aura::Window unattached_parent(nullptr);
  unattached_parent.Init(ui::LAYER_NOT_DRAWN);
  FakeRenderWidgetHostViewAura* child_view = CreateView(/*hidden=*/true);
  child_view->InitAsChild(&unattached_parent);
  EXPECT_FALSE(child_view->GetScreenInfo().rect.IsEmpty());
  EXPECT_EQ(child_view->GetScreenInfo().rect,
            display::Screen::Get()->GetDisplayForNewWindows().bounds());
  EXPECT_EQ(
      child_view->GetDeviceScaleFactor(),
      display::Screen::Get()->GetDisplayForNewWindows().device_scale_factor());
  EXPECT_TRUE(static_cast<MockRenderWidgetHostImpl*>(child_view->host())
                  ->visual_properties()
                  .empty());
  DestroyView(child_view);

  // Also verify that if a designated display for new windows is set (e.g.
  // on ChromeOS or in multi-display configurations), InitAsChild() uses that
  // display.
  display::Display secondary_display(1001, gfx::Rect(800, 0, 1920, 1080));
  secondary_display.set_device_scale_factor(2.0f);
  aura_test_helper_->GetTestScreen()->display_list().AddDisplay(
      secondary_display, display::DisplayList::Type::NOT_PRIMARY);
  display::Screen::Get()->SetDisplayForNewWindows(secondary_display.id());

  FakeRenderWidgetHostViewAura* secondary_view = CreateView(/*hidden=*/true);
  secondary_view->InitAsChild(nullptr);
  EXPECT_EQ(secondary_view->GetScreenInfo().rect, secondary_display.bounds());
  EXPECT_EQ(secondary_view->GetDeviceScaleFactor(),
            secondary_display.device_scale_factor());
  DestroyView(secondary_view);

  display::Screen::Get()->SetDisplayForNewWindows(display::kInvalidDisplayId);

  // Verify that when a visible unattached view is later parented to a root
  // window, AddedToRootWindow() -> UpdateScreenInfo() still triggers its first
  // display property synchronization even though screen_infos_ already matched
  // the display for new windows.
  parent_local_surface_id_allocator_.GenerateId();
  InitViewForFrame(nullptr);
  ASSERT_EQ(1u, widget_host_->visual_properties().size());
  ParentHostView(view_, parent_view_);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return widget_host_->visual_properties().size() == 2u; }));
}

namespace {

class CallbackTouchSelectionMenuRunner : public ui::TouchSelectionMenuRunner {
 public:
  explicit CallbackTouchSelectionMenuRunner(base::RepeatingClosure on_close)
      : on_close_(std::move(on_close)) {}
  ~CallbackTouchSelectionMenuRunner() override = default;

  bool IsMenuAvailable(const ui::TouchSelectionMenuClient* client,
                       bool can_paste) const override {
    return is_menu_available_;
  }

  void OpenMenu(base::WeakPtr<ui::TouchSelectionMenuClient> client,
                const gfx::Rect& anchor_rect,
                const gfx::Size& handle_image_size,
                aura::Window* context,
                bool can_paste) override {
    is_running_ = true;
    ++open_count_;
  }

  void CloseMenu() override {
    is_running_ = false;
    ++close_count_;
    if (on_close_) {
      on_close_.Run();
    }
  }

  bool IsRunning() const override { return is_running_; }

  void set_is_running(bool is_running) { is_running_ = is_running; }
  void set_is_menu_available(bool is_menu_available) {
    is_menu_available_ = is_menu_available;
  }
  int close_count() const { return close_count_; }
  int open_count() const { return open_count_; }

 private:
  base::RepeatingClosure on_close_;
  bool is_running_ = false;
  bool is_menu_available_ = true;
  int close_count_ = 0;
  int open_count_ = 0;
};

void SendTouchPressAndRelease(RenderWidgetHostViewAura* view,
                              const gfx::Point& location) {
  ui::TouchEvent press(ui::EventType::kTouchPressed, location,
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  view->OnTouchEvent(&press);
  ui::TouchEvent release(ui::EventType::kTouchReleased, location,
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  view->OnTouchEvent(&release);
}

cc::RenderFrameMetadata MakeCenterSelectionMetadata() {
  cc::RenderFrameMetadata metadata;
  metadata.selection.start.set_type(gfx::SelectionBound::CENTER);
  metadata.selection.start.SetEdge(gfx::PointF(20, 10), gfx::PointF(20, 30));
  metadata.selection.start.SetVisibleEdge(gfx::PointF(20, 10),
                                          gfx::PointF(20, 30));
  metadata.selection.start.set_visible(true);
  metadata.selection.end = metadata.selection.start;
  return metadata;
}

// Stands in for the client of a child frame. Like that client, it reports its
// selection bounds to the manager again when a scroll completes.
class ScrollReportingSelectionClient
    : public ui::TouchSelectionControllerClient {
 public:
  ScrollReportingSelectionClient(TouchSelectionControllerClientManager* manager,
                                 ui::TouchSelectionMenuClient* menu_client)
      : manager_(manager), menu_client_(menu_client) {}
  ~ScrollReportingSelectionClient() override = default;

  // Reports an insertion handle at `x` to the manager, which makes this the
  // active client.
  void ReportInsertionAt(float x) {
    gfx::SelectionBound bound;
    bound.set_type(gfx::SelectionBound::CENTER);
    bound.SetEdge(gfx::PointF(x, 10), gfx::PointF(x, 30));
    bound.SetVisibleEdge(gfx::PointF(x, 10), gfx::PointF(x, 30));
    bound.set_visible(true);
    manager_->UpdateClientSelectionBounds(bound, bound, this, menu_client_);
  }

  // Drops the pointers to the manager, before the manager can be destroyed.
  void ClearManager() {
    manager_ = nullptr;
    menu_client_ = nullptr;
  }

  // ui::TouchSelectionControllerClient:
  bool SupportsAnimation() const override { return false; }
  bool IsClientFocused() override { return true; }
  void SetNeedsAnimate() override {}
  void MoveCaret(const gfx::PointF& position) override {}
  void MoveRangeSelectionExtent(const gfx::PointF& extent) override {}
  void SelectBetweenCoordinates(const gfx::PointF& base,
                                const gfx::PointF& extent) override {}
  void OnSelectionEvent(ui::SelectionEventType event) override {}
  void OnDragUpdate(const ui::TouchSelectionDraggable::Type type,
                    const gfx::PointF& position) override {}
  std::unique_ptr<ui::TouchHandleDrawable> CreateDrawable() override {
    return nullptr;
  }
  void DidScroll() override {
    // The manager can be destroyed during this call, so drop the pointers to
    // it first.
    TouchSelectionControllerClientManager* manager =
        std::exchange(manager_, nullptr);
    ui::TouchSelectionMenuClient* menu_client =
        std::exchange(menu_client_, nullptr);
    gfx::SelectionBound bound;
    bound.set_type(gfx::SelectionBound::CENTER);
    bound.SetEdge(gfx::PointF(40, 10), gfx::PointF(40, 30));
    bound.SetVisibleEdge(gfx::PointF(40, 10), gfx::PointF(40, 30));
    bound.set_visible(true);
    manager->UpdateClientSelectionBounds(bound, bound, this, menu_client);
  }

 private:
  raw_ptr<TouchSelectionControllerClientManager> manager_;
  raw_ptr<ui::TouchSelectionMenuClient> menu_client_;
};

}  // namespace

TEST_F(RenderWidgetHostViewAuraTest,
       PopupSelectionUpdateSurvivesCloseMenuDestroy) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  // Send a touch press and tap so TouchSelectionController enables touch
  // handles on the next selection bounds update from frame metadata.
  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() {
        // Closing the active quick menu triggers parent focus loss, which
        // synchronously shuts down and destroys the popup view.
        parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                      parent_view_->GetNativeView());
      }));
  menu_runner.set_is_running(true);

  view_->SetRenderFrameMetadata(MakeCenterSelectionMetadata());

  FakeRenderWidgetHostViewAura* popup_view = view_.ExtractAsDangling();
  widget_host_ = nullptr;  // Owned by `popup_view`.

  popup_view->OnRenderFrameMetadataChangedAfterActivation(
      base::TimeTicks::Now());

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// Same as above, but for INSERTION_HANDLE_MOVED: the insertion handle is
// already shown, and a later frame moves the caret while a quick menu is
// running.
TEST_F(RenderWidgetHostViewAuraTest,
       PopupInsertionHandleMovedSurvivesCloseMenuDestroy) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() {
        parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                      parent_view_->GetNativeView());
      }));

  // Show the insertion handle. No menu is running yet, so nothing is closed
  // and the popup stays alive.
  view_->SetRenderFrameMetadata(MakeCenterSelectionMetadata());
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            view_->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  // Move the caret while a quick menu is running.
  menu_runner.set_is_running(true);
  cc::RenderFrameMetadata moved_metadata = MakeCenterSelectionMetadata();
  moved_metadata.selection.start.SetEdge(gfx::PointF(40, 10),
                                         gfx::PointF(40, 30));
  moved_metadata.selection.start.SetVisibleEdge(gfx::PointF(40, 10),
                                                gfx::PointF(40, 30));
  moved_metadata.selection.end = moved_metadata.selection.start;
  view_->SetRenderFrameMetadata(moved_metadata);

  FakeRenderWidgetHostViewAura* popup_view = view_.ExtractAsDangling();
  widget_host_ = nullptr;  // Owned by `popup_view`.

  popup_view->OnRenderFrameMetadataChangedAfterActivation(
      base::TimeTicks::Now());

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// Same as above, but for INSERTION_HANDLE_DRAG_STOPPED, sent when the ack for
// the end of a swipe-to-move-cursor gesture arrives while a quick menu is
// running. The acks go through GestureEventAck(), as they do in production.
TEST_F(RenderWidgetHostViewAuraTest,
       PopupSwipeToMoveCursorEndSurvivesCloseMenuDestroy) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() {
        parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                      parent_view_->GetNativeView());
      }));

  view_->SetRenderFrameMetadata(MakeCenterSelectionMetadata());
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            view_->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  // Start the swipe-to-move-cursor gesture. No menu is running yet, so nothing
  // is closed and the popup stays alive.
  blink::WebGestureEvent scroll_begin =
      blink::SyntheticWebGestureEventBuilder::Build(
          blink::WebInputEvent::Type::kGestureScrollBegin,
          blink::WebGestureDevice::kTouchscreen);
  scroll_begin.data.scroll_begin.cursor_control = true;
  view_->GestureEventAck(
      scroll_begin, blink::mojom::InputEventResultSource::kCompositorThread,
      blink::mojom::InputEventResultState::kConsumed);
  ASSERT_EQ(0, menu_runner.close_count());

  // End the gesture while a quick menu is running.
  menu_runner.set_is_running(true);

  FakeRenderWidgetHostViewAura* popup_view = view_.ExtractAsDangling();
  widget_host_ = nullptr;  // Owned by `popup_view`.

  blink::WebGestureEvent scroll_end =
      blink::SyntheticWebGestureEventBuilder::Build(
          blink::WebInputEvent::Type::kGestureScrollEnd,
          blink::WebGestureDevice::kTouchscreen);
  popup_view->GestureEventAck(
      scroll_end, blink::mojom::InputEventResultSource::kCompositorThread,
      blink::mojom::InputEventResultState::kConsumed);

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// A touch press closes a running quick menu. The view is torn down while the
// menu closes, and the rest of the touch dispatch must stop.
TEST_F(RenderWidgetHostViewAuraTest, TouchPressSurvivesCloseMenuDestroy) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  TestWindowObserver observer(view_->GetNativeView());
  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() { target_view->DestroyOrDefer(); }));
  menu_runner.set_is_running(true);

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  target_view->OnTouchEvent(&press);

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// Same as above, but the quick menu starts running after the press, so the
// touch release closes it.
TEST_F(RenderWidgetHostViewAuraTest, TouchReleaseSurvivesCloseMenuDestroy) {
  InitViewForFrame(nullptr);
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(), gfx::Rect(),
      display::kInvalidDisplayId);

  TestWindowObserver observer(view_->GetNativeView());
  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() { target_view->DestroyOrDefer(); }));

  ui::TouchEvent press(ui::EventType::kTouchPressed, gfx::Point(30, 30),
                       ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  target_view->OnTouchEvent(&press);
  ASSERT_EQ(0, menu_runner.close_count());
  ASSERT_FALSE(observer.destroyed());

  menu_runner.set_is_running(true);

  ui::TouchEvent release(ui::EventType::kTouchReleased, gfx::Point(30, 30),
                         ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  target_view->OnTouchEvent(&release);

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// A quick menu command hides the touch handles, which closes the running quick
// menu. The popup view is torn down while the menu closes, and the command
// must stop.
TEST_F(RenderWidgetHostViewAuraTest,
       PopupExecuteCommandSurvivesCloseMenuDestroy) {
  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() {
        parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                      parent_view_->GetNativeView());
      }));

  // Show the insertion handle while no menu is running, so nothing is closed
  // and the popup stays alive.
  view_->SetRenderFrameMetadata(MakeCenterSelectionMetadata());
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            view_->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  menu_runner.set_is_running(true);

  FakeRenderWidgetHostViewAura* popup_view = view_.ExtractAsDangling();
  widget_host_ = nullptr;  // Owned by `popup_view`.

  // ExecuteCommand() is private in the client. The menu reaches it through
  // this interface.
  ui::TouchSelectionMenuClient* menu_client =
      popup_view->selection_controller_client();
  menu_client->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*event_flags=*/0);

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// A touch context menu request hides the touch handles when the quick menu is
// not available, which closes the running quick menu. The popup view is torn
// down while the menu closes, and the request must stop.
TEST_F(RenderWidgetHostViewAuraTest,
       PopupHandleContextMenuSurvivesCloseMenuDestroy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      ::features::kTouchTextEditingRedesign);

  parent_view_->SetBounds(gfx::Rect(10, 10, 400, 400));
  parent_view_->Focus();
  ASSERT_TRUE(parent_view_->HasFocus());

  InitViewForPopup(parent_view_, gfx::Rect(10, 10, 100, 100));

  aura::Window* popup_window = view_->GetNativeView();
  TestWindowObserver observer(popup_window);

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() {
        parent_view_->OnWindowFocused(/*gained_focus=*/nullptr,
                                      parent_view_->GetNativeView());
      }));

  view_->SetRenderFrameMetadata(MakeCenterSelectionMetadata());
  view_->OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks::Now());
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            view_->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  // Without an available quick menu, the request takes the branch that hides
  // the handles.
  menu_runner.set_is_running(true);
  menu_runner.set_is_menu_available(false);

  FakeRenderWidgetHostViewAura* popup_view = view_.ExtractAsDangling();
  widget_host_ = nullptr;  // Owned by `popup_view`.

  ContextMenuParams params;
  params.is_editable = true;
  params.source_type = ui::mojom::MenuSourceType::kTouch;
  EXPECT_TRUE(popup_view->selection_controller_client()->HandleContextMenu(
      params, /*can_paste=*/false));

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// When a scroll completes, the active client can report moved selection
// bounds, which closes the running quick menu. The view is torn down while the
// menu closes, and the rest of the scroll handling must stop.
TEST_F(RenderWidgetHostViewAuraTest, ScrollCompletedSurvivesCloseMenuDestroy) {
  InitViewForFrame(nullptr);
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(),
      gfx::Rect(0, 0, 200, 200), display::kInvalidDisplayId);

  TestWindowObserver observer(view_->GetNativeView());

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();
  TouchSelectionControllerClientAura* client =
      target_view->selection_controller_client();

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() { target_view->DestroyOrDefer(); }));

  // Make the other client active while no menu is running, so nothing is
  // closed and the view stays alive.
  ScrollReportingSelectionClient scroll_client(client, client);
  scroll_client.ReportInsertionAt(20);
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            target_view->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  menu_runner.set_is_running(true);

  client->OnScrollCompleted();

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// Invalidating the active client hides the touch handles, which closes the
// running quick menu. The view is torn down while the menu closes, and the
// invalidation must stop.
TEST_F(RenderWidgetHostViewAuraTest, InvalidateClientSurvivesCloseMenuDestroy) {
  InitViewForFrame(nullptr);
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));
  aura::client::ParentWindowWithContext(
      view_->GetNativeView(), aura_test_helper_->GetContext(),
      gfx::Rect(0, 0, 200, 200), display::kInvalidDisplayId);

  TestWindowObserver observer(view_->GetNativeView());

  SendTouchPressAndRelease(view_, gfx::Point(20, 20));
  view_->selection_controller()->HandleTapEvent(gfx::PointF(20, 20), 1);

  FakeRenderWidgetHostViewAura* target_view = view_.ExtractAsDangling();
  TouchSelectionControllerClientAura* client =
      target_view->selection_controller_client();

  CallbackTouchSelectionMenuRunner menu_runner(
      base::BindLambdaForTesting([&]() { target_view->DestroyOrDefer(); }));

  ScrollReportingSelectionClient other_client(client, client);
  other_client.ReportInsertionAt(20);
  ASSERT_EQ(ui::TouchSelectionController::ActiveStatus::kInsertionActive,
            target_view->selection_controller()->active_status());
  ASSERT_EQ(0, menu_runner.close_count());

  menu_runner.set_is_running(true);

  // `client` can be destroyed during the call below, so `other_client` must
  // not keep pointers to it.
  other_client.ClearManager();
  client->InvalidateClient(&other_client);

  EXPECT_EQ(1, menu_runner.close_count());
  EXPECT_TRUE(observer.destroyed());
}

// Verifies that if host()->GotFocus() re-entrantly destroys the view during
// OnWindowFocused(), the gained-focus branch returns without touching `this`.
TEST_F(RenderWidgetHostViewAuraTest, DestroyDuringGotFocusOnWindowFocused) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  class DestroyingOwnerDelegate : public StubRenderWidgetHostOwnerDelegate {
   public:
    explicit DestroyingOwnerDelegate(base::OnceClosure on_got_focus)
        : on_got_focus_(std::move(on_got_focus)) {}
    void RenderWidgetGotFocus() override {
      if (on_got_focus_) {
        std::move(on_got_focus_).Run();
      }
    }

   private:
    base::OnceClosure on_got_focus_;
  };

  bool destroyed = false;
  FakeRenderWidgetHostViewAura* raw_view = view_.get();
  base::WeakPtr<RenderWidgetHostViewBase> weak_view = raw_view->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> weak_host = widget_host_->GetWeakPtr();
  DestroyingOwnerDelegate owner_delegate(base::BindLambdaForTesting([&]() {
    render_widget_host_delegate()->set_widget_host(nullptr);
    widget_host_->set_owner_delegate(nullptr);
    view_ = nullptr;
    widget_host_.ExtractAsDangling()->ShutdownAndDestroyWidget(true);
    destroyed = true;
  }));
  widget_host_->set_owner_delegate(&owner_delegate);

  raw_view->OnWindowFocused(raw_view->GetNativeView(), nullptr);
  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(weak_host);
  EXPECT_FALSE(weak_view);
}

// Verifies that if host()->LostFocus() re-entrantly destroys the view during
// OnWindowFocused(), the lost-focus branch returns without touching `this`.
TEST_F(RenderWidgetHostViewAuraTest, DestroyDuringLostFocusOnWindowFocused) {
  InitViewForFrame(nullptr);
  ParentHostView(view_, parent_view_);

  class DestroyingOwnerDelegate : public StubRenderWidgetHostOwnerDelegate {
   public:
    explicit DestroyingOwnerDelegate(base::OnceClosure on_lost_focus)
        : on_lost_focus_(std::move(on_lost_focus)) {}
    void RenderWidgetLostFocus() override {
      if (on_lost_focus_) {
        std::move(on_lost_focus_).Run();
      }
    }

   private:
    base::OnceClosure on_lost_focus_;
  };

  bool destroyed = false;
  FakeRenderWidgetHostViewAura* raw_view = view_.get();
  base::WeakPtr<RenderWidgetHostViewBase> weak_view = raw_view->GetWeakPtr();
  base::WeakPtr<RenderWidgetHostImpl> weak_host = widget_host_->GetWeakPtr();
  DestroyingOwnerDelegate owner_delegate(base::BindLambdaForTesting([&]() {
    render_widget_host_delegate()->set_widget_host(nullptr);
    widget_host_->set_owner_delegate(nullptr);
    view_ = nullptr;
    widget_host_.ExtractAsDangling()->ShutdownAndDestroyWidget(true);
    destroyed = true;
  }));
  widget_host_->set_owner_delegate(&owner_delegate);

  raw_view->OnWindowFocused(nullptr, raw_view->GetNativeView());
  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(weak_host);
  EXPECT_FALSE(weak_view);
}

namespace {

class CopyOutputFakeFrameSinkManager : public viz::TestFrameSinkManagerImpl {
 public:
  void SetCopyOutputResult(const viz::FrameSinkId& frame_sink_id,
                           SkBitmap bitmap,
                           viz::TrackedElementRects tracked_element_rects) {
    results_[frame_sink_id] = {std::move(bitmap),
                               std::move(tracked_element_rects)};
  }

  const std::vector<viz::FrameSinkId>& requested_frame_sinks() const {
    return requested_frame_sinks_;
  }

 private:
  struct FakeResultData {
    SkBitmap bitmap;
    viz::TrackedElementRects tracked_element_rects;
  };

  void RequestCopyOfOutput(const viz::SurfaceId& surface_id,
                           std::unique_ptr<viz::CopyOutputRequest> request,
                           bool capture_exact_surface_id,
                           base::TimeDelta timeout) override {
    requested_frame_sinks_.push_back(surface_id.frame_sink_id());
    auto it = results_.find(surface_id.frame_sink_id());
    if (it == results_.end()) {
      return;
    }
    SkBitmap bitmap = std::move(it->second.bitmap);
    viz::TrackedElementRects tracked_rects =
        std::move(it->second.tracked_element_rects);
    results_.erase(it);
    const gfx::Rect rect(bitmap.width(), bitmap.height());
    auto result = std::make_unique<viz::CopyOutputSkBitmapResult>(
        rect, std::move(bitmap));
    result->SetTrackedElementRects(std::move(tracked_rects));
    request->SendResult(std::move(result));
  }

  base::flat_map<viz::FrameSinkId, FakeResultData> results_;
  std::vector<viz::FrameSinkId> requested_frame_sinks_;
};

class CopyOutputImageTransportFactory : public TestImageTransportFactory {
 public:
  CopyOutputImageTransportFactory() {
    host_frame_sink_manager_.SetLocalManager(&frame_sink_manager_);
  }

  viz::HostFrameSinkManager* GetHostFrameSinkManager() override {
    return &host_frame_sink_manager_;
  }

  CopyOutputFakeFrameSinkManager& frame_sink_manager() {
    return frame_sink_manager_;
  }

 private:
  CopyOutputFakeFrameSinkManager frame_sink_manager_;
  viz::HostFrameSinkManager host_frame_sink_manager_;
};

}  // namespace

class RenderWidgetHostViewAuraCopyFromSurfaceTest
    : public RenderWidgetHostViewAuraTest {
 public:
  std::unique_ptr<ImageTransportFactory> CreateImageTransportFactory()
      override {
    auto factory = std::make_unique<CopyOutputImageTransportFactory>();
    image_transport_factory_ = factory.get();
    return factory;
  }

  void TearDown() override {
    image_transport_factory_ = nullptr;
    RenderWidgetHostViewAuraTest::TearDown();
  }

 protected:
  CopyOutputFakeFrameSinkManager& fake_frame_sink_manager() {
    return image_transport_factory_->frame_sink_manager();
  }

 private:
  raw_ptr<CopyOutputImageTransportFactory> image_transport_factory_ = nullptr;
};

// Regression test for crbug.com/593918462: CopyFromSurface with an active popup
// must merge the popup's tracked_element_rects (translated by the popup's
// physical offset) into the combined result so password redaction covers
// elements rendered through the popup surface.
TEST_F(RenderWidgetHostViewAuraCopyFromSurfaceTest,
       CopyFromSurfaceWithPopupMergesTrackedElementRects) {
  aura_test_helper_->GetTestScreen()->SetDeviceScaleFactor(2.0f);

  parent_view_->SetBounds(gfx::Rect(10, 20, 100, 80));
  ASSERT_TRUE(parent_view_->IsSurfaceAvailableForCopy());

  // Popup at (25, 40) in screen DIPs -> offset_dips = (15, 20),
  // offset_physical = (30, 40) at DSF 2.0.
  InitViewForPopup(parent_view_, gfx::Rect(25, 40, 30, 20));
  ASSERT_TRUE(view_->IsSurfaceAvailableForCopy());

  SkBitmap main_bitmap;
  main_bitmap.allocPixels(
      SkImageInfo::MakeN32Premul(200, 160, SkColorSpace::MakeSRGB()));
  main_bitmap.eraseColor(SK_ColorBLUE);
  const base::Token shared_password_id(1, 1);
  const viz::TrackedElementRect main_password_rect(shared_password_id,
                                                   gfx::Rect(10, 10, 20, 15));
  viz::TrackedElementRects main_rects;
  main_rects[viz::TrackedElementFeature::kPasswordTracking].push_back(
      main_password_rect);
  fake_frame_sink_manager().SetCopyOutputResult(parent_view_->GetFrameSinkId(),
                                                std::move(main_bitmap),
                                                std::move(main_rects));

  SkBitmap popup_bitmap;
  popup_bitmap.allocPixels(
      SkImageInfo::MakeN32Premul(60, 40, SkColorSpace::MakeSRGB()));
  popup_bitmap.eraseColor(SK_ColorGREEN);
  // Reuse `shared_password_id` to cover the same embedded surface drawn in both
  // the main tab and the popup, plus a second popup-only rect.
  const viz::TrackedElementRect popup_shared_rect(shared_password_id,
                                                  gfx::Rect(4, 6, 20, 12));
  const viz::TrackedElementRect popup_only_rect(base::Token(2, 2),
                                                gfx::Rect(0, 20, 15, 10));
  viz::TrackedElementRects popup_rects;
  popup_rects[viz::TrackedElementFeature::kPasswordTracking].push_back(
      popup_shared_rect);
  popup_rects[viz::TrackedElementFeature::kPasswordTracking].push_back(
      popup_only_rect);
  fake_frame_sink_manager().SetCopyOutputResult(
      view_->GetFrameSinkId(), std::move(popup_bitmap), std::move(popup_rects));

  base::test::TestFuture<const CopyFromSurfaceResult&> future;
  parent_view_->CopyFromSurface(gfx::Rect(), gfx::Size(), base::TimeDelta(),
                                future.GetCallback());
  const CopyFromSurfaceResult& result = future.Get();

  EXPECT_THAT(fake_frame_sink_manager().requested_frame_sinks(),
              testing::ElementsAre(parent_view_->GetFrameSinkId(),
                                   view_->GetFrameSinkId()));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->bitmap.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(result->bitmap.getColor(30, 40), SK_ColorGREEN);
  EXPECT_EQ(result->bitmap.getColor(89, 79), SK_ColorGREEN);
  EXPECT_EQ(result->bitmap.getColor(90, 80), SK_ColorBLUE);

  viz::TrackedElementRect expected_popup_shared_rect = popup_shared_rect;
  expected_popup_shared_rect.visible_bounds = gfx::Rect(34, 46, 20, 12);
  viz::TrackedElementRect expected_popup_only_rect = popup_only_rect;
  expected_popup_only_rect.visible_bounds = gfx::Rect(30, 60, 15, 10);
  ASSERT_TRUE(result->tracked_element_rects.contains(
      viz::TrackedElementFeature::kPasswordTracking));
  EXPECT_THAT(
      result->tracked_element_rects.at(
          viz::TrackedElementFeature::kPasswordTracking),
      testing::ElementsAre(main_password_rect, expected_popup_shared_rect,
                           expected_popup_only_rect));
}

TEST_F(RenderWidgetHostViewAuraCopyFromSurfaceTest,
       CopyFromSurfaceWithPopupClipsTrackedElementRects) {
  parent_view_->SetBounds(gfx::Rect(10, 20, 100, 80));
  ASSERT_TRUE(parent_view_->IsSurfaceAvailableForCopy());

  // Popup at (95, 85) in screen DIPs -> offset = (85, 65), extending past the
  // right and bottom edges of the 100x80 main bitmap.
  InitViewForPopup(parent_view_, gfx::Rect(95, 85, 40, 30));
  ASSERT_TRUE(view_->IsSurfaceAvailableForCopy());

  SkBitmap main_bitmap;
  main_bitmap.allocPixels(
      SkImageInfo::MakeN32Premul(100, 80, SkColorSpace::MakeSRGB()));
  main_bitmap.eraseColor(SK_ColorBLUE);
  fake_frame_sink_manager().SetCopyOutputResult(parent_view_->GetFrameSinkId(),
                                                std::move(main_bitmap), {});

  SkBitmap popup_bitmap;
  popup_bitmap.allocPixels(
      SkImageInfo::MakeN32Premul(40, 30, SkColorSpace::MakeSRGB()));
  popup_bitmap.eraseColor(SK_ColorGREEN);
  viz::TrackedElementRects popup_rects;
  // Partially inside main bitmap after (85, 65) offset -> (95, 75, 5, 5).
  popup_rects[viz::TrackedElementFeature::kPasswordTracking].emplace_back(
      base::Token(1, 1), gfx::Rect(10, 10, 20, 20));
  // Completely outside main bitmap after offset -> dropped.
  popup_rects[viz::TrackedElementFeature::kPasswordTracking].emplace_back(
      base::Token(1, 2), gfx::Rect(20, 10, 15, 20));
  // Extends past popup bounds -> clipped to popup bounds before offset, then
  // clipped to main bounds -> (85, 65, 15, 15).
  popup_rects[viz::TrackedElementFeature::kPasswordTracking].emplace_back(
      base::Token(1, 3), gfx::Rect(-5, 0, 50, 40));
  fake_frame_sink_manager().SetCopyOutputResult(
      view_->GetFrameSinkId(), std::move(popup_bitmap), std::move(popup_rects));

  base::test::TestFuture<const CopyFromSurfaceResult&> future;
  parent_view_->CopyFromSurface(gfx::Rect(), gfx::Size(), base::TimeDelta(),
                                future.GetCallback());
  const CopyFromSurfaceResult& result = future.Get();

  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->tracked_element_rects.contains(
      viz::TrackedElementFeature::kPasswordTracking));
  EXPECT_THAT(
      result->tracked_element_rects.at(
          viz::TrackedElementFeature::kPasswordTracking),
      testing::ElementsAre(
          viz::TrackedElementRect(base::Token(1, 1), gfx::Rect(95, 75, 5, 5)),
          viz::TrackedElementRect(base::Token(1, 3),
                                  gfx::Rect(85, 65, 15, 15))));
}

}  // namespace content
