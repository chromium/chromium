// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "cc/mojom/render_frame_metadata.mojom.h"
#include "cc/trees/render_frame_metadata.h"
#include "components/input/input_constants.h"
#include "components/input/switches.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/test/begin_frame_args_test.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/gpu/compositor_util.h"
#include "content/browser/renderer_host/data_transfer_util.h"
#include "content/browser/renderer_host/display_feature.h"
#include "content/browser/renderer_host/frame_token_message_queue.h"
#include "content/browser/renderer_host/input/touch_emulator_impl.h"
#include "content/browser/renderer_host/mock_render_widget_host.h"
#include "content/browser/renderer_host/render_view_host_delegate.h"
#include "content/browser/renderer_host/render_view_host_delegate_view.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/browser/renderer_host/visible_time_request_trigger.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_instance_group.h"
#include "content/browser/storage_partition_impl.h"
#include "content/common/content_constants_internal.h"
#include "content/common/features.h"
#include "content/public/browser/global_dom_node_id.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/page_visibility_state.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/fake_frame_widget.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/mock_render_input_router.h"
#include "content/test/mock_widget.h"
#include "content/test/mock_widget_input_handler.h"
#include "content/test/stub_render_widget_host_owner_delegate.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_render_widget_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "skia/ext/skia_utils_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/content_to_visible_time_request.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/widget/constants.h"
#include "third_party/blink/public/common/widget/visual_properties.h"
#include "third_party/blink/public/mojom/drag/drag.mojom.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom-shared.h"
#include "third_party/blink/public/mojom/input/touch_event.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/display_util.h"
#include "ui/display/screen.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/blink/blink_features.h"
#include "ui/events/blink/web_input_event_traits.h"
#include "ui/events/gesture_detection/gesture_provider_config_helper.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/mojom/image.mojom.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "ui/android/screen_android.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "content/browser/renderer_host/test_render_widget_host_view_mac_factory.h"
#endif

#if BUILDFLAG(IS_APPLE)
#include "ui/display/test/test_screen.h"
#endif

#if BUILDFLAG(IS_IOS)
#include "content/browser/renderer_host/test_render_widget_host_view_ios_factory.h"
#endif

#if defined(USE_AURA) || BUILDFLAG(IS_APPLE)
#include "content/public/test/test_image_transport_factory.h"
#endif

#if defined(USE_AURA)
#include "components/input/events_helper.h"
#include "content/browser/renderer_host/render_widget_host_view_aura.h"
#include "ui/aura/test/test_screen.h"
#include "ui/events/event.h"
#endif

using blink::WebGestureDevice;
using blink::WebGestureEvent;
using blink::WebInputEvent;
using blink::WebKeyboardEvent;
using blink::WebMouseEvent;
using blink::WebMouseWheelEvent;
using blink::WebTouchEvent;

using testing::_;
using testing::Return;

namespace content {
namespace  {

// RenderWidgetHostProcess -----------------------------------------------------

class RenderWidgetHostProcess : public MockRenderProcessHost {
 public:
  explicit RenderWidgetHostProcess(BrowserContext* browser_context)
      : MockRenderProcessHost(browser_context) {
  }

  RenderWidgetHostProcess(const RenderWidgetHostProcess&) = delete;
  RenderWidgetHostProcess& operator=(const RenderWidgetHostProcess&) = delete;

  ~RenderWidgetHostProcess() override {}

  bool IsInitializedAndNotDead() override { return true; }
};

// TestView --------------------------------------------------------------------

// This test view allows us to specify the size, and keep track of acked
// touch-events.
class TestView : public TestRenderWidgetHostView {
 public:
  explicit TestView(RenderWidgetHostImpl* rwh)
      : TestRenderWidgetHostView(rwh),
        unhandled_wheel_event_count_(0),
        acked_event_count_(0),
        gesture_event_type_(WebInputEvent::Type::kUndefined),
        use_fake_compositor_viewport_pixel_size_(false),
        ack_result_(blink::mojom::InputEventResultState::kUnknown) {
    local_surface_id_allocator_.GenerateId();
  }

  TestView(const TestView&) = delete;
  TestView& operator=(const TestView&) = delete;

  // Sets the bounds returned by GetViewBounds.
  void SetBounds(const gfx::Rect& bounds) override {
    if (bounds_ == bounds)
      return;
    bounds_ = bounds;
    local_surface_id_allocator_.GenerateId();
  }

  void SetScreenInfo(const display::ScreenInfo& screen_info) {
    if (screen_info_ == screen_info)
      return;
    screen_info_ = screen_info;
    local_surface_id_allocator_.GenerateId();
  }

  void InvalidateLocalSurfaceId() { local_surface_id_allocator_.Invalidate(); }

  display::ScreenInfo GetScreenInfo() const override { return screen_info_; }
  display::ScreenInfos GetScreenInfos() const override {
    return display::ScreenInfos(screen_info_);
  }

  const WebTouchEvent& acked_event() const { return acked_event_; }
  int acked_event_count() const { return acked_event_count_; }
  void ClearAckedEvent() {
    acked_event_.SetType(blink::WebInputEvent::Type::kUndefined);
    acked_event_count_ = 0;
  }

  const WebMouseWheelEvent& unhandled_wheel_event() const {
    return unhandled_wheel_event_;
  }
  int unhandled_wheel_event_count() const {
    return unhandled_wheel_event_count_;
  }
  WebInputEvent::Type gesture_event_type() const { return gesture_event_type_; }
  blink::mojom::InputEventResultState ack_result() const { return ack_result_; }

  void SetMockCompositorViewportPixelSize(
      const gfx::Size& mock_compositor_viewport_pixel_size) {
    if (use_fake_compositor_viewport_pixel_size_ &&
        mock_compositor_viewport_pixel_size_ ==
            mock_compositor_viewport_pixel_size) {
      return;
    }
    use_fake_compositor_viewport_pixel_size_ = true;
    mock_compositor_viewport_pixel_size_ = mock_compositor_viewport_pixel_size;
    local_surface_id_allocator_.GenerateId();
  }
  void ClearMockCompositorViewportPixelSize() {
    if (!use_fake_compositor_viewport_pixel_size_)
      return;
    use_fake_compositor_viewport_pixel_size_ = false;
    local_surface_id_allocator_.GenerateId();
  }

  // RenderWidgetHostView override.
  gfx::Rect GetViewBounds() override { return bounds_; }
  const viz::LocalSurfaceId& GetLocalSurfaceId() const override {
    return local_surface_id_allocator_.GetCurrentLocalSurfaceId();
  }

  void SetInsets(const gfx::Insets& insets) override { insets_ = insets; }
  gfx::Size GetVisibleViewportSize() override {
    gfx::Rect requested_rect(GetRequestedRendererSize());
    requested_rect.Inset(insets_);
    return requested_rect.size();
  }
  gfx::Size GetVisibleViewportSizeDevicePx() override {
    gfx::Rect requested_rect(GetRequestedRendererSizeDevicePx());
    requested_rect.Inset(insets_);
    return requested_rect.size();
  }

  void ProcessAckedTouchEvent(
      const input::TouchEventWithLatencyInfo& touch,
      blink::mojom::InputEventResultState ack_result) override {
    acked_event_ = touch.event;
    ++acked_event_count_;
  }
  void WheelEventAck(const WebMouseWheelEvent& event,
                     blink::mojom::InputEventResultState ack_result) override {
    if (ack_result == blink::mojom::InputEventResultState::kConsumed)
      return;
    unhandled_wheel_event_count_++;
    unhandled_wheel_event_ = event;
  }
  void GestureEventAck(
      const WebGestureEvent& event,
      blink::mojom::InputEventResultSource ack_source,
      blink::mojom::InputEventResultState ack_result) override {
    gesture_event_type_ = event.GetType();
    ack_result_ = ack_result;
  }
  gfx::Size GetCompositorViewportPixelSize() override {
    if (use_fake_compositor_viewport_pixel_size_)
      return mock_compositor_viewport_pixel_size_;
    return TestRenderWidgetHostView::GetCompositorViewportPixelSize();
  }

  // Holds copy requests so tests control when and how they complete.
  void CopyFromSurfaceImpl(
      const gfx::Rect& src_rect,
      const gfx::Size& output_size,
      bool is_copy_request_secure,
      base::TimeDelta timeout,
      base::OnceCallback<void(const CopyFromSurfaceResult&)> callback)
      override {
    copy_from_surface_callbacks_.push_back(std::move(callback));
  }
  std::vector<base::OnceCallback<void(const CopyFromSurfaceResult&)>>
  TakeCopyFromSurfaceCallbacks() {
    return std::move(copy_from_surface_callbacks_);
  }

  void UpdateTooltipFromKeyboard(const std::u16string& tooltip_text,
                                 const gfx::Rect& bounds) override {
    ++keyboard_tooltip_update_count_;
    last_keyboard_tooltip_text_ = tooltip_text;
    last_keyboard_tooltip_bounds_ = bounds;
  }
  void ClearKeyboardTriggeredTooltip() override {
    ++keyboard_tooltip_clear_count_;
  }
  int keyboard_tooltip_update_count() const {
    return keyboard_tooltip_update_count_;
  }
  int keyboard_tooltip_clear_count() const {
    return keyboard_tooltip_clear_count_;
  }
  const std::u16string& last_keyboard_tooltip_text() const {
    return last_keyboard_tooltip_text_;
  }
  const gfx::Rect& last_keyboard_tooltip_bounds() const {
    return last_keyboard_tooltip_bounds_;
  }
 protected:
  WebMouseWheelEvent unhandled_wheel_event_;
  int unhandled_wheel_event_count_;
  WebTouchEvent acked_event_;
  int acked_event_count_;
  WebInputEvent::Type gesture_event_type_;
  gfx::Rect bounds_;
  bool use_fake_compositor_viewport_pixel_size_;
  gfx::Size mock_compositor_viewport_pixel_size_;
  blink::mojom::InputEventResultState ack_result_;
  viz::ParentLocalSurfaceIdAllocator local_surface_id_allocator_;
  display::ScreenInfo screen_info_;
  gfx::Insets insets_;
  std::vector<base::OnceCallback<void(const CopyFromSurfaceResult&)>>
      copy_from_surface_callbacks_;
  int keyboard_tooltip_update_count_ = 0;
  int keyboard_tooltip_clear_count_ = 0;
  std::u16string last_keyboard_tooltip_text_;
  gfx::Rect last_keyboard_tooltip_bounds_;
};

// MockRenderViewHostDelegateView ------------------------------------------
class MockRenderViewHostDelegateView : public RenderViewHostDelegateView {
 public:
  MockRenderViewHostDelegateView() = default;

  MockRenderViewHostDelegateView(const MockRenderViewHostDelegateView&) =
      delete;
  MockRenderViewHostDelegateView& operator=(
      const MockRenderViewHostDelegateView&) = delete;

  ~MockRenderViewHostDelegateView() override = default;

  int start_dragging_count() const { return start_dragging_count_; }
  const DropData& drop_data() const { return drop_data_; }
  const gfx::ImageSkia& image() const { return image_; }
  const gfx::Vector2d& cursor_offset() const { return cursor_offset_; }

  // RenderViewHostDelegateView:
  void StartDragging(
      RenderFrameHost& source_rfh,
      const DropData& drop_data,
      blink::DragOperationsMask allowed_ops,
      const gfx::ImageSkia& image,
      const gfx::Vector2d& cursor_offset,
      const gfx::Rect& drag_obj_rect,
      const blink::mojom::DragEventSourceInfo& event_info) override {
    ++start_dragging_count_;
    drop_data_ = drop_data;
    image_ = image;
    cursor_offset_ = cursor_offset;
  }

 private:
  int start_dragging_count_ = 0;
  DropData drop_data_;
  gfx::ImageSkia image_;
  gfx::Vector2d cursor_offset_;
};

// FakeRenderFrameMetadataObserver -----------------------------------------

// Fake out the renderer side of mojom::RenderFrameMetadataObserver, allowing
// for RenderWidgetHostImpl to be created.
//
// All methods are no-opts, the provided mojo receiver and remote are held, but
// never bound.
class FakeRenderFrameMetadataObserver
    : public cc::mojom::RenderFrameMetadataObserver {
 public:
  FakeRenderFrameMetadataObserver(
      mojo::PendingReceiver<cc::mojom::RenderFrameMetadataObserver> receiver,
      mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserverClient>
          client_remote);

  FakeRenderFrameMetadataObserver(const FakeRenderFrameMetadataObserver&) =
      delete;
  FakeRenderFrameMetadataObserver& operator=(
      const FakeRenderFrameMetadataObserver&) = delete;

  ~FakeRenderFrameMetadataObserver() override {}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  void UpdateRootScrollOffsetUpdateFrequency(
      cc::mojom::RootScrollOffsetUpdateFrequency frequency) override {}
#endif
  void ReportAllFrameSubmissionsForTesting(bool enabled) override {}

 private:
  mojo::PendingReceiver<cc::mojom::RenderFrameMetadataObserver> receiver_;
  mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserverClient>
      client_remote_;
};

FakeRenderFrameMetadataObserver::FakeRenderFrameMetadataObserver(
    mojo::PendingReceiver<cc::mojom::RenderFrameMetadataObserver> receiver,
    mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserverClient>
        client_remote)
    : receiver_(std::move(receiver)),
      client_remote_(std::move(client_remote)) {}

// MockInputEventObserver -------------------------------------------------
class MockInputEventObserver : public RenderWidgetHost::InputEventObserver {
 public:
  MOCK_METHOD(void,
              OnInputEvent,
              (const RenderWidgetHost& widget,
               const blink::WebInputEvent&,
               InputEventSource),
              (override));
#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD1(OnImeTextCommittedEvent, void(const std::u16string& text_str));
  MOCK_METHOD1(OnImeSetComposingTextEvent,
               void(const std::u16string& text_str));
  MOCK_METHOD0(OnImeFinishComposingTextEvent, void());
#endif
};

// MockRenderWidgetHostDelegate --------------------------------------------

class MockRenderWidgetHostDelegate : public RenderWidgetHostDelegate {
 public:
  MockRenderWidgetHostDelegate()
      : prehandle_keyboard_event_(false),
        prehandle_keyboard_event_is_shortcut_(false),
        prehandle_keyboard_event_called_(false),
        prehandle_keyboard_event_type_(WebInputEvent::Type::kUndefined),
        unhandled_keyboard_event_called_(false),
        unhandled_keyboard_event_type_(WebInputEvent::Type::kUndefined),
        handle_wheel_event_(false),
        handle_wheel_event_called_(false),
        unresponsive_timer_fired_(false),
        ignore_input_events_(false),
        render_view_host_delegate_view_(new MockRenderViewHostDelegateView()) {}
  ~MockRenderWidgetHostDelegate() override {}

  // Tests that make sure we ignore keyboard event acknowledgments to events we
  // didn't send work by making sure we didn't call UnhandledKeyboardEvent().
  bool unhandled_keyboard_event_called() const {
    return unhandled_keyboard_event_called_;
  }

  void reset_unhandled_keyboard_event_called() {
    unhandled_keyboard_event_called_ = false;
  }

  void set_page_visibility_state(PageVisibilityState state) {
    page_visibility_state_ = state;
  }

  WebInputEvent::Type unhandled_keyboard_event_type() const {
    return unhandled_keyboard_event_type_;
  }

  bool prehandle_keyboard_event_called() const {
    return prehandle_keyboard_event_called_;
  }

  void reset_prehandle_keyboard_event_called() {
    prehandle_keyboard_event_called_ = false;
  }

  WebInputEvent::Type prehandle_keyboard_event_type() const {
    return prehandle_keyboard_event_type_;
  }

  void set_prehandle_keyboard_event(bool handle) {
    prehandle_keyboard_event_ = handle;
  }

  void set_prehandle_keyboard_event_result(
      std::optional<KeyboardEventProcessingResult> result) {
    prehandle_keyboard_event_result_ = result;
  }

  void set_prehandle_keyboard_event_closure(base::OnceClosure closure) {
    prehandle_keyboard_event_closure_ = std::move(closure);
  }

  void set_handle_keyboard_event_result(bool handle) {
    handle_keyboard_event_result_ = handle;
  }

  void set_handle_wheel_event(bool handle) {
    handle_wheel_event_ = handle;
  }

  void set_handle_wheel_event_closure(base::OnceClosure closure) {
    handle_wheel_event_closure_ = std::move(closure);
  }

  void set_prehandle_keyboard_event_is_shortcut(bool is_shortcut) {
    prehandle_keyboard_event_is_shortcut_ = is_shortcut;
  }

  bool handle_wheel_event_called() const { return handle_wheel_event_called_; }

  bool unresponsive_timer_fired() const { return unresponsive_timer_fired_; }
  void reset_unresponsive_timer_fired() { unresponsive_timer_fired_ = false; }
  int renderer_responsive_count() const { return renderer_responsive_count_; }
  void set_renderer_responsive_closure(base::OnceClosure closure) {
    renderer_responsive_closure_ = std::move(closure);
  }

  MockRenderViewHostDelegateView* mock_delegate_view() {
    return render_view_host_delegate_view_.get();
  }

  void SetZoomLevel(double zoom_level) { zoom_level_ = zoom_level; }

  double GetPendingZoomLevel(RenderWidgetHostImpl* rwh) override {
    return zoom_level_;
  }

  void FocusOwningWebContents(
      RenderWidgetHostImpl* render_widget_host) override {
    focus_owning_web_contents_call_count++;
  }

  int GetFocusOwningWebContentsCallCount() const {
    return focus_owning_web_contents_call_count;
  }

  void OnVerticalScrollDirectionChanged(
      viz::VerticalScrollDirection scroll_direction) override {
    ++on_vertical_scroll_direction_changed_call_count_;
    last_vertical_scroll_direction_ = scroll_direction;
  }

  int GetOnVerticalScrollDirectionChangedCallCount() const {
    return on_vertical_scroll_direction_changed_call_count_;
  }

  viz::VerticalScrollDirection GetLastVerticalScrollDirection() const {
    return last_vertical_scroll_direction_;
  }

  RenderViewHostDelegateView* GetDelegateView() override {
    return mock_delegate_view();
  }

  void SetIgnoreInputEvents(bool ignore_input_events) {
    ignore_input_events_ = ignore_input_events;
  }

  bool IsFullscreen() override { return is_fullscreen_; }

  void set_is_fullscreen(bool enabled) { is_fullscreen_ = enabled; }

  TextInputManager* GetTextInputManager() override {
    return &text_input_manager_;
  }

  gfx::Rect ConstrainPopupBounds(const gfx::Rect& bounds) override {
    if (constrain_popup_bounds_callback_) {
      return constrain_popup_bounds_callback_.Run(bounds);
    }
    return RenderWidgetHostDelegate::ConstrainPopupBounds(bounds);
  }

  void set_constrain_popup_bounds_callback(
      base::RepeatingCallback<gfx::Rect(const gfx::Rect&)> callback) {
    constrain_popup_bounds_callback_ = std::move(callback);
  }

  MOCK_METHOD(void,
              ShowCreatedWidget,
              (ChildProcessId process_id,
               int widget_route_id,
               const gfx::Rect& initial_rect_in_dips,
               const gfx::Rect& initial_anchor_rect_in_dips),
              (override));

  MOCK_METHOD(bool,
              IsWaitingForPointerLockPrompt,
              (RenderWidgetHostImpl * host),
              (override));

 protected:
  KeyboardEventProcessingResult PreHandleKeyboardEvent(
      const input::NativeWebKeyboardEvent& event) override {
    prehandle_keyboard_event_type_ = event.GetType();
    prehandle_keyboard_event_called_ = true;
    if (prehandle_keyboard_event_closure_) {
      std::move(prehandle_keyboard_event_closure_).Run();
    }
    if (prehandle_keyboard_event_result_) {
      return *prehandle_keyboard_event_result_;
    }
    if (prehandle_keyboard_event_)
      return KeyboardEventProcessingResult::HANDLED;
    return prehandle_keyboard_event_is_shortcut_
               ? KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT
               : KeyboardEventProcessingResult::NOT_HANDLED;
  }

  bool HandleKeyboardEvent(
      const input::NativeWebKeyboardEvent& event) override {
    unhandled_keyboard_event_type_ = event.GetType();
    unhandled_keyboard_event_called_ = true;
    return handle_keyboard_event_result_;
  }

  bool HandleWheelEvent(const blink::WebMouseWheelEvent& event) override {
    handle_wheel_event_called_ = true;
    if (handle_wheel_event_closure_) {
      std::move(handle_wheel_event_closure_).Run();
    }
    return handle_wheel_event_;
  }

  void RendererUnresponsive(
      RenderWidgetHostImpl* render_widget_host,
      base::RepeatingClosure hang_monitor_restarter) override {
    unresponsive_timer_fired_ = true;
  }

  void RendererResponsive(RenderWidgetHostImpl* render_widget_host) override {
    ++renderer_responsive_count_;
    if (renderer_responsive_closure_) {
      std::move(renderer_responsive_closure_).Run();
    }
  }

  bool ShouldIgnoreInputEvents() override { return ignore_input_events_; }
  bool ShouldIgnoreWebInputEvents(const blink::WebInputEvent& event) override {
    return ignore_input_events_;
  }

  void ExecuteEditCommand(const std::string& command,
                          const std::optional<std::u16string>& value) override {
  }

  void Undo() override {}
  void Redo() override {}
  void Cut() override {}
  void Copy() override {}
  void Paste() override {}
  void PasteAndMatchStyle() override {}
  void SelectAll() override {}

  VisibleTimeRequestTrigger& GetVisibleTimeRequestTrigger() override {
    return visible_time_request_trigger_;
  }

  bool IsWidgetForPrimaryMainFrame(RenderWidgetHostImpl*) override {
    return true;
  }

  PageVisibilityState GetPageVisibilityState() const override {
    return page_visibility_state_;
  }

 private:
  bool prehandle_keyboard_event_;
  bool prehandle_keyboard_event_is_shortcut_;
  bool prehandle_keyboard_event_called_;
  WebInputEvent::Type prehandle_keyboard_event_type_;
  std::optional<KeyboardEventProcessingResult> prehandle_keyboard_event_result_;
  base::OnceClosure prehandle_keyboard_event_closure_;

  bool unhandled_keyboard_event_called_;
  WebInputEvent::Type unhandled_keyboard_event_type_;
  bool handle_keyboard_event_result_ = true;
  PageVisibilityState page_visibility_state_ = PageVisibilityState::kVisible;

  bool handle_wheel_event_;
  bool handle_wheel_event_called_;
  base::OnceClosure handle_wheel_event_closure_;

  bool unresponsive_timer_fired_;
  int renderer_responsive_count_ = 0;
  base::OnceClosure renderer_responsive_closure_;

  bool ignore_input_events_;

  std::unique_ptr<MockRenderViewHostDelegateView>
      render_view_host_delegate_view_;

  double zoom_level_ = 0;

  int focus_owning_web_contents_call_count = 0;

  int on_vertical_scroll_direction_changed_call_count_ = 0;
  viz::VerticalScrollDirection last_vertical_scroll_direction_ =
      viz::VerticalScrollDirection::kNull;

  bool is_fullscreen_ = false;

  TextInputManager text_input_manager_;

  base::RepeatingCallback<gfx::Rect(const gfx::Rect&)>
      constrain_popup_bounds_callback_;

  VisibleTimeRequestTrigger visible_time_request_trigger_;
};

class MockRenderWidgetHostOwnerDelegate
    : public StubRenderWidgetHostOwnerDelegate {
 public:
  MOCK_METHOD1(SetBackgroundOpaque, void(bool opaque));
  MOCK_METHOD0(IsMainFrameActive, bool());
  MOCK_METHOD1(ZoomToFindInPageRect, void(const gfx::Rect&));
  MOCK_METHOD2(AnimateDoubleTapZoom, void(const gfx::Point&, const gfx::Rect&));
};

// RenderWidgetHostTest --------------------------------------------------------

class RenderWidgetHostTest : public testing::Test {
 public:
  RenderWidgetHostTest() : last_simulated_event_time_(ui::EventTimeForNow()) {}

  RenderWidgetHostTest(const RenderWidgetHostTest&) = delete;
  RenderWidgetHostTest& operator=(const RenderWidgetHostTest&) = delete;

  ~RenderWidgetHostTest() override = default;

  bool KeyPressEventCallback(const input::NativeWebKeyboardEvent& /* event */) {
    return handle_key_press_event_;
  }
  bool MouseEventCallback(const blink::WebMouseEvent& /* event */) {
    return handle_mouse_event_;
  }

  void ClearVisualProperties() {
    base::RunLoop().RunUntilIdle();
    widget_.ClearVisualProperties();
  }

  void ClearScreenRects() {
    base::RunLoop().RunUntilIdle();
    widget_.ClearScreenRects();
  }

  bool HasTouchEventHandlers(bool has_handlers) { return has_handlers; }
  bool HasHitTestableScrollbar(bool has_scrollbar) { return has_scrollbar; }

 protected:
  // testing::Test
  void SetUp() override {
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitch(input::switches::kValidateInputEventStream);
    browser_context_ = std::make_unique<TestBrowserContext>();
    delegate_ = std::make_unique<MockRenderWidgetHostDelegate>();
    process_ =
        std::make_unique<RenderWidgetHostProcess>(browser_context_.get());
    site_instance_group_ =
        base::WrapRefCounted(SiteInstanceGroup::CreateForTesting(
            browser_context_.get(), process_.get()));
#if defined(USE_AURA) || BUILDFLAG(IS_APPLE)
    ImageTransportFactory::SetFactory(
        std::make_unique<TestImageTransportFactory>());
#endif
#if BUILDFLAG(IS_ANDROID)
    // calls display::Screen::SetScreenInstance().
    ui::SetScreenAndroid(false /* use_display_wide_color_gamut */);
#endif
#if BUILDFLAG(IS_APPLE)
    screen_ = std::make_unique<display::test::TestScreen>();
    display::Screen::SetScreenInstance(screen_.get());
#endif
#if defined(USE_AURA)
    screen_.reset(aura::TestScreen::Create(gfx::Size()));
    display::Screen::SetScreenInstance(screen_.get());
#endif
    host_ = MockRenderWidgetHost::Create(
        /* frame_tree= */ nullptr, delegate_.get(),
        site_instance_group_->GetSafeRef(), process_->GetNextRoutingID(),
        widget_.GetNewRemote(), /*hidden=*/false,
        /*renderer_initiated_creation=*/false);
    // Set up the RenderWidgetHost as being for a main frame.
    host_->set_owner_delegate(&mock_owner_delegate_);
    // Act like there is no RenderWidget present in the renderer yet.
    EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
        .WillRepeatedly(Return(false));

    view_ = std::make_unique<TestView>(host_.get());
    ConfigureView(view_.get());
    host_->SetView(view_.get());
    // Act like we've created a RenderWidget.
    host_->GetInitialVisualProperties();
    EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
        .WillRepeatedly(Return(true));

    mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserver>
        renderer_render_frame_metadata_observer_remote;
    mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserverClient>
        render_frame_metadata_observer_remote;
    mojo::PendingReceiver<cc::mojom::RenderFrameMetadataObserverClient>
        render_frame_metadata_observer_client_receiver =
            render_frame_metadata_observer_remote
                .InitWithNewPipeAndPassReceiver();
    renderer_render_frame_metadata_observer_ =
        std::make_unique<FakeRenderFrameMetadataObserver>(
            renderer_render_frame_metadata_observer_remote
                .InitWithNewPipeAndPassReceiver(),
            std::move(render_frame_metadata_observer_remote));

    host_->RegisterRenderFrameMetadataObserver(
        std::move(render_frame_metadata_observer_client_receiver),
        std::move(renderer_render_frame_metadata_observer_remote));

    // The blink::mojom::Widget is already set during MockRenderWidgetHost
    // construction.
    host_->BindFrameWidgetInterfaces(
        mojo::PendingAssociatedRemote<blink::mojom::FrameWidgetHost>()
            .InitWithNewEndpointAndPassReceiver(),
        TestRenderWidgetHost::CreateStubFrameWidgetRemote());

    host_->RendererWidgetCreated(/*for_frame_widget=*/true);
    host_->input_router()->MakeActive();
  }

  void TearDown() override {
    view_.reset();
    host_.reset();
    delegate_.reset();
    process_->Cleanup();
    site_instance_group_.reset();
    process_.reset();
    browser_context_.reset();
#if defined(USE_AURA) || BUILDFLAG(IS_APPLE)
    ImageTransportFactory::Terminate();
#endif
#if defined(USE_AURA) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_ANDROID)
    display::Screen::SetScreenInstance(nullptr);
    screen_.reset();
#endif

    // Process all pending tasks to avoid leaks.
    base::RunLoop().RunUntilIdle();
  }

  virtual void ConfigureView(TestView* view) {}

  void ReinitializeHost() {
    host_->BindWidgetInterfaces(
        mojo::AssociatedRemote<blink::mojom::WidgetHost>()
            .BindNewEndpointAndPassDedicatedReceiver(),
        widget_.GetNewRemote());
    host_->BindFrameWidgetInterfaces(
        mojo::AssociatedRemote<blink::mojom::FrameWidgetHost>()
            .BindNewEndpointAndPassDedicatedReceiver(),
        TestRenderWidgetHost::CreateStubFrameWidgetRemote());

    host_->RendererWidgetCreated(/*for_frame_widget=*/true);
  }

  base::TimeTicks GetNextSimulatedEventTime() {
    last_simulated_event_time_ += simulated_event_time_delta_;
    return last_simulated_event_time_;
  }

  input::NativeWebKeyboardEvent CreateNativeWebKeyboardEvent(
      WebInputEvent::Type type,
      ui::KeyboardCode windows_key_code = ui::VKEY_UNKNOWN) {
    input::NativeWebKeyboardEvent event(type, /*modifiers=*/0,
                                        GetNextSimulatedEventTime());
    event.windows_key_code = windows_key_code;
    event.dom_code =
        static_cast<int>(ui::UsLayoutKeyboardCodeToDomCode(windows_key_code));
    return event;
  }

  void SimulateKeyboardEvent(
      WebInputEvent::Type type,
      ui::KeyboardCode windows_key_code = ui::VKEY_UNKNOWN) {
    host_->ForwardKeyboardEvent(
        CreateNativeWebKeyboardEvent(type, windows_key_code));
  }

  void SimulateKeyboardEventWithCommands(
      WebInputEvent::Type type,
      ui::KeyboardCode windows_key_code = ui::VKEY_UNKNOWN) {
    std::vector<blink::mojom::EditCommandPtr> edit_commands;
    edit_commands.push_back(blink::mojom::EditCommand::New("name", "value"));
    auto event = CreateNativeWebKeyboardEvent(type, windows_key_code);
    host_->ForwardKeyboardEventWithCommands(event, ui::LatencyInfo(),
                                            std::move(edit_commands), nullptr);
  }

  void SimulateMouseEvent(WebInputEvent::Type type) {
    host_->ForwardMouseEvent(blink::SyntheticWebMouseEventBuilder::Build(type));
  }

  void SimulateMouseEventWithLatencyInfo(WebInputEvent::Type type,
                                         const ui::LatencyInfo& ui_latency) {
    host_->ForwardMouseEventWithLatencyInfo(
        blink::SyntheticWebMouseEventBuilder::Build(type), ui_latency);
  }

  void SimulateWheelEvent(float dX, float dY, int modifiers, bool precise) {
    host_->ForwardWheelEvent(blink::SyntheticWebMouseWheelEventBuilder::Build(
        0, 0, dX, dY, modifiers,
        precise ? ui::ScrollGranularity::kScrollByPrecisePixel
                : ui::ScrollGranularity::kScrollByPixel));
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
    host_->ForwardWheelEvent(wheel_event);
  }

  void SimulateWheelEventWithLatencyInfo(float dX,
                                         float dY,
                                         int modifiers,
                                         bool precise,
                                         const ui::LatencyInfo& ui_latency) {
    host_->ForwardWheelEventWithLatencyInfo(
        blink::SyntheticWebMouseWheelEventBuilder::Build(
            0, 0, dX, dY, modifiers,
            precise ? ui::ScrollGranularity::kScrollByPrecisePixel
                    : ui::ScrollGranularity::kScrollByPixel),
        ui_latency);
  }

  void SimulateWheelEventWithLatencyInfo(float dX,
                                         float dY,
                                         int modifiers,
                                         bool precise,
                                         const ui::LatencyInfo& ui_latency,
                                         WebMouseWheelEvent::Phase phase) {
    WebMouseWheelEvent wheel_event =
        blink::SyntheticWebMouseWheelEventBuilder::Build(
            0, 0, dX, dY, modifiers,
            precise ? ui::ScrollGranularity::kScrollByPrecisePixel
                    : ui::ScrollGranularity::kScrollByPixel);
    wheel_event.phase = phase;
    host_->ForwardWheelEventWithLatencyInfo(wheel_event, ui_latency);
  }

  void SimulateMouseMove(int x, int y, int modifiers) {
    SimulateMouseEvent(WebInputEvent::Type::kMouseMove, x, y, modifiers, false);
  }

  void SimulateMouseEvent(
      WebInputEvent::Type type, int x, int y, int modifiers, bool pressed) {
    WebMouseEvent event =
        blink::SyntheticWebMouseEventBuilder::Build(type, x, y, modifiers);
    if (pressed)
      event.button = WebMouseEvent::Button::kLeft;
    event.SetTimeStamp(GetNextSimulatedEventTime());
    host_->ForwardMouseEvent(event);
  }

  // Inject simple synthetic WebGestureEvent instances.
  void SimulateGestureEvent(WebInputEvent::Type type,
                            WebGestureDevice sourceDevice) {
    host_->ForwardGestureEvent(
        blink::SyntheticWebGestureEventBuilder::Build(type, sourceDevice));
  }

  void SimulateGestureEventWithLatencyInfo(WebInputEvent::Type type,
                                           WebGestureDevice sourceDevice,
                                           const ui::LatencyInfo& ui_latency) {
    host_->GetRenderInputRouter()->ForwardGestureEventWithLatencyInfo(
        blink::SyntheticWebGestureEventBuilder::Build(type, sourceDevice),
        ui_latency);
  }

  // Set the timestamp for the touch-event.
  void SetTouchTimestamp(base::TimeTicks timestamp) {
    touch_event_.SetTimestamp(timestamp);
  }

  // Sends a touch event (irrespective of whether the page has a touch-event
  // handler or not).
  uint32_t SendTouchEvent() {
    uint32_t touch_event_id = touch_event_.unique_touch_event_id;
    host_->GetRenderInputRouter()->ForwardTouchEventWithLatencyInfo(
        touch_event_, ui::LatencyInfo());

    touch_event_.ResetPoints();
    return touch_event_id;
  }

  int PressTouchPoint(int x, int y) {
    return touch_event_.PressPoint(x, y);
  }

  void MoveTouchPoint(int index, int x, int y) {
    touch_event_.MovePoint(index, x, y);
  }

  void ReleaseTouchPoint(int index) {
    touch_event_.ReleasePoint(index);
  }

  void WaitForHang() {
    task_environment_.FastForwardBy(input::kHungRendererDelay +
                                    input::kHungRendererPingTimeout +
                                    base::Milliseconds(10));
  }

  BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestBrowserContext> browser_context_;
  std::unique_ptr<RenderWidgetHostProcess> process_;
  scoped_refptr<SiteInstanceGroup> site_instance_group_;
  std::unique_ptr<MockRenderWidgetHostDelegate> delegate_;
  testing::NiceMock<MockRenderWidgetHostOwnerDelegate> mock_owner_delegate_;
  std::unique_ptr<MockRenderWidgetHost> host_;
  std::unique_ptr<TestView> view_;
  std::unique_ptr<display::Screen> screen_;
  bool handle_key_press_event_ = false;
  bool handle_mouse_event_ = false;
  base::TimeTicks last_simulated_event_time_;
  base::TimeDelta simulated_event_time_delta_;
  std::unique_ptr<FakeRenderFrameMetadataObserver>
      renderer_render_frame_metadata_observer_;
  MockWidget widget_;

 private:
  blink::SyntheticWebTouchEvent touch_event_;
};

// RenderWidgetHostWithSourceTest ----------------------------------------------

// This is for tests that are to be run for all source devices.
class RenderWidgetHostWithSourceTest
    : public RenderWidgetHostTest,
      public testing::WithParamInterface<WebGestureDevice> {};

}  // namespace

// -----------------------------------------------------------------------------

// Tests that renderer doesn't change bounds while browser has its
// bounds changed (and until bounds are acked), which might be a result
// of a system's display compositor/server changing bounds of an
// application.
TEST_F(RenderWidgetHostTest, DoNotAcceptPopupBoundsUntilScreenRectsAcked) {
  // The host should wait for the screen rects ack now as SendScreenRects were
  // called during the initialization step.
  EXPECT_TRUE(host_->waiting_for_screen_rects_ack_);

  // Execute pending callbacks and clear screen rects.
  ClearScreenRects();

  // Lets mojo to pass the message from the renderer to the browser (from widget
  // to host).
  base::RunLoop().RunUntilIdle();

  // The host shouldn't wait for ack now as it has received it.
  EXPECT_FALSE(host_->waiting_for_screen_rects_ack_);

  // Change the bounds of the view and send screen rects.
  view_->SetBounds({10, 20, 300, 200});
  // Pass updated bounds from the browser to the renderer.
  host_->SendScreenRects();

  // The host should wait for the screen rects ack now.
  EXPECT_TRUE(host_->waiting_for_screen_rects_ack_);

  // Store the current view's bounds and pretend popup bounds are
  // being changed. However, they mustn't be changed as the host is still
  // waiting for the screen rects ack. This ensures that the renderer
  // doesn't clobber browser's bounds.
  auto old_view_bounds = view_->GetViewBounds();
  auto new_popup_view_bounds = gfx::Rect(5, 5, 20, 20);
  // Act like a renderer sending new bounds to the browser.
  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(new_popup_view_bounds, base::DoNothing());
  // The view still has the old bounds...
  EXPECT_EQ(old_view_bounds, view_->GetViewBounds());
  // which are not the same as the new bounds that were tried to be
  // set.
  EXPECT_NE(view_->GetViewBounds(), new_popup_view_bounds);

  // Clear the screen rects and send the ack callback back to the host.
  ClearScreenRects();

  // Allows mojo to pass the message from the renderer to the browser
  // (ClearScreenRects executed a callback via mojo that notifies the browser
  // that the renderer completed processing the new rects).
  base::RunLoop().RunUntilIdle();

  // The change must have been acked by now.
  EXPECT_FALSE(host_->waiting_for_screen_rects_ack_);

  // Pretend that the renderer changes the popup bounds again...
  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(new_popup_view_bounds, base::DoNothing());
  // And the host must accept them now as the screen rects have been
  // acked.
  EXPECT_EQ(new_popup_view_bounds, view_->GetViewBounds());
}

TEST_F(RenderWidgetHostTest, SetPopupBoundsConstrainedByDelegate) {
  ClearScreenRects();
  base::RunLoop().RunUntilIdle();

  // Default delegate implementation does not constrain bounds.
  gfx::Rect unconstrained_bounds(5, 5, 20, 20);
  EXPECT_EQ(delegate_->ConstrainPopupBounds(unconstrained_bounds),
            unconstrained_bounds);

  // Set a custom constraint on the delegate.
  delegate_->set_constrain_popup_bounds_callback(
      base::BindRepeating([](const gfx::Rect& bounds) {
        gfx::Rect constrained = bounds;
        if (constrained.y() < 100) {
          constrained.set_y(100);
        }
        return constrained;
      }));

  // When SetPopupBounds is called, bounds are constrained by the delegate.
  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(unconstrained_bounds, base::DoNothing());
  EXPECT_EQ(gfx::Rect(5, 100, 20, 20), view_->GetViewBounds());
}

// Tests that oversized popup bounds from the renderer are clamped to a fixed
// maximum, since their area would otherwise overflow int browser side.
TEST_F(RenderWidgetHostTest, PopupBoundsAreClamped) {
  base::test::ScopedFeatureList feature_list{features::kClampPopupBounds};

  // Mirrors kMaxPopupWidthOrHeight in render_widget_host_impl.cc.
  constexpr int kMaxPopupWidthOrHeight = 16384;
  constexpr gfx::Rect kHugeBounds(10, 20, 100000, 100000);
  ASSERT_FALSE(kHugeBounds.size().GetCheckedArea().IsValid());
  constexpr gfx::Rect kClampedBounds(10, 20, kMaxPopupWidthOrHeight,
                                     kMaxPopupWidthOrHeight);
  auto* popup_widget_host =
      static_cast<blink::mojom::PopupWidgetHost*>(host_.get());
  const gfx::Rect anchor(0, 0, 100, 20);

  EXPECT_CALL(*delegate_, ShowCreatedWidget(_, _, kClampedBounds, _));
  popup_widget_host->ShowPopup(kHugeBounds, anchor, base::DoNothing());

  // Bounds at the maximum are left alone.
  EXPECT_CALL(*delegate_, ShowCreatedWidget(_, _, kClampedBounds, _));
  popup_widget_host->ShowPopup(kClampedBounds, anchor, base::DoNothing());

  // Let the initial screen rects settle, otherwise the popup bounds below are
  // dropped rather than clamped.
  ClearScreenRects();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !host_->waiting_for_screen_rects_ack_; }));

  popup_widget_host->SetPopupBounds(kHugeBounds, base::DoNothing());
  EXPECT_EQ(kClampedBounds, view_->GetViewBounds());
}

TEST_F(RenderWidgetHostTest, DoNotAcceptPopupBoundsWhileWaitingForInit) {
  ClearScreenRects();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !host_->waiting_for_screen_rects_ack_; }));

  const gfx::Rect initial_bounds(10, 20, 100, 100);
  view_->SetBounds(initial_bounds);

  // Simulate a renderer-created popup widget that has not completed `Init()`.
  host_->waiting_for_init_ = true;

  const gfx::Rect updated_bounds(30, 40, 200, 150);
  bool uninitialized_callback_ran = false;
  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(updated_bounds, base::BindLambdaForTesting([&]() {
                         uninitialized_callback_ran = true;
                       }));
  EXPECT_TRUE(uninitialized_callback_ran);
  EXPECT_EQ(initial_bounds, view_->GetViewBounds());

  host_->Init();
  ClearScreenRects();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !host_->waiting_for_screen_rects_ack_; }));

  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(updated_bounds, base::DoNothing());
  EXPECT_EQ(updated_bounds, view_->GetViewBounds());

  // Once the delegate is detached, subsequent bounds updates are ignored.
  host_->DetachDelegate();
  const gfx::Rect post_detach_bounds(60, 70, 220, 180);
  bool post_detach_callback_ran = false;
  static_cast<blink::mojom::PopupWidgetHost*>(host_.get())
      ->SetPopupBounds(post_detach_bounds, base::BindLambdaForTesting([&]() {
                         post_detach_callback_ran = true;
                       }));
  EXPECT_TRUE(post_detach_callback_ran);
  EXPECT_EQ(updated_bounds, view_->GetViewBounds());
}

TEST_F(RenderWidgetHostTest, SynchronizeVisualProperties) {
  ClearVisualProperties();

  // The initial zoom is 0 so host should not send a sync message
  delegate_->SetZoomLevel(0);
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // The zoom has changed so host should send out a sync message.
  double new_zoom_level = blink::ZoomFactorToZoomLevel(0.25);
  delegate_->SetZoomLevel(new_zoom_level);
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_NEAR(new_zoom_level, host_->old_visual_properties_->zoom_level, 0.01);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // The initial bounds is the empty rect, so setting it to the same thing
  // shouldn't send the resize message.
  view_->SetBounds(gfx::Rect());
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // No visual properties ACK if the physical backing gets set, but the view
  // bounds are zero.
  view_->SetMockCompositorViewportPixelSize(gfx::Size(200, 200));
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Setting the view bounds to nonzero should send out the notification.
  // but should not expect ack for empty physical backing size.
  gfx::Rect original_size(0, 0, 100, 100);
  view_->SetBounds(original_size);
  view_->SetMockCompositorViewportPixelSize(gfx::Size());
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(original_size.size(),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Setting the bounds and physical backing size to nonzero should send out
  // the notification and expect an ack.
  view_->ClearMockCompositorViewportPixelSize();
  host_->SynchronizeVisualProperties();
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(original_size.size(),
            host_->old_visual_properties_->new_size_device_px);
  cc::RenderFrameMetadata metadata;
  metadata.viewport_size_in_pixels = original_size.size();
  metadata.local_surface_id = std::nullopt;
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  gfx::Rect second_size(0, 0, 110, 110);
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  view_->SetBounds(second_size);
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  EXPECT_TRUE(host_->visual_properties_ack_pending_);

  ClearVisualProperties();

  // Sending out a new notification should NOT send out a new IPC message since
  // a visual properties ACK is pending.
  gfx::Rect third_size(0, 0, 120, 120);
  view_->SetBounds(third_size);
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Send a update that's a visual properties ACK, but for the original_size we
  // sent. Since this isn't the second_size, the message handler should
  // immediately send a new resize message for the new size to the renderer.
  metadata.viewport_size_in_pixels = original_size.size();
  metadata.local_surface_id = std::nullopt;
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(third_size.size(),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Send the visual properties ACK for the latest size.
  metadata.viewport_size_in_pixels = third_size.size();
  metadata.local_surface_id = std::nullopt;
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(third_size.size(),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Now clearing the bounds should send out a notification but we shouldn't
  // expect a visual properties ACK (since the renderer won't ack empty sizes).
  // The message should contain the new size (0x0) and not the previous one that
  // we skipped.
  view_->SetBounds(gfx::Rect());
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(gfx::Size(), host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Send a rect that has no area but has either width or height set.
  view_->SetBounds(gfx::Rect(0, 0, 0, 30));
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(gfx::Size(0, 30),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // Set the same size again. It should not be sent again.
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(gfx::Size(0, 30),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // A different size should be sent again, however.
  view_->SetBounds(gfx::Rect(0, 0, 0, 31));
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(gfx::Size(0, 31),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());

  ClearVisualProperties();

  // An invalid LocalSurfaceId should result in no change to the
  // |visual_properties_ack_pending_| bit.
  view_->SetBounds(gfx::Rect(25, 25));
  view_->InvalidateLocalSurfaceId();
  host_->SynchronizeVisualProperties();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
  EXPECT_EQ(gfx::Size(25, 25),
            host_->old_visual_properties_->new_size_device_px);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
}

// Verify that fullscreen transitions occurring while an ack is pending advance
// `fullscreen_grant_count`, so a rapid enter/exit pair that reverts
// `is_fullscreen_granted` before the ack arrives still triggers a
// `VisualProperties` update with the incremented grant count once the ack is
// received (https://crbug.com/561969557).
TEST_F(RenderWidgetHostTest,
       FullscreenChangeAndRevertWhileAckPendingSendsUpdatedGrantCountOnAck) {
  // Put the host into a state where an ack is outstanding, so that any further
  // update is subject to throttling.
  ClearVisualProperties();
  view_->SetBounds(gfx::Rect(0, 0, 100, 100));
  ASSERT_TRUE(host_->SynchronizeVisualProperties());
  ASSERT_TRUE(host_->visual_properties_ack_pending_);
  ASSERT_FALSE(host_->old_visual_properties_->is_fullscreen_granted);
  const uint64_t initial_grant_count =
      host_->old_visual_properties_->fullscreen_grant_count;

  ClearVisualProperties();

  // Entering and immediately exiting fullscreen while
  // `visual_properties_ack_pending_` is true is throttled, leaving
  // `is_fullscreen_granted` back at `false`.
  delegate_->set_is_fullscreen(true);
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  delegate_->set_is_fullscreen(false);
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  EXPECT_TRUE(widget_.ReceivedVisualProperties().empty());

  // When the pending ack arrives, `StoredVisualPropertiesNeedsUpdate` detects
  // that `fullscreen_grant_count` advanced and sends the update despite
  // `is_fullscreen_granted` still being `false` and the size being unchanged.
  cc::RenderFrameMetadata metadata;
  metadata.viewport_size_in_pixels = gfx::Size(100, 100);
  metadata.local_surface_id = std::nullopt;
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !widget_.ReceivedVisualProperties().empty(); }));
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  EXPECT_FALSE(widget_.ReceivedVisualProperties()[0].is_fullscreen_granted);
  EXPECT_EQ(initial_grant_count + 1,
            widget_.ReceivedVisualProperties()[0].fullscreen_grant_count);
}

// Test that a resize event is sent if SynchronizeVisualProperties() is called
// after a ScreenInfo change.
TEST_F(RenderWidgetHostTest, ResizeScreenInfo) {
  display::ScreenInfo screen_info;
  screen_info.rect = gfx::Rect(0, 0, 800, 600);
  screen_info.available_rect = gfx::Rect(0, 0, 800, 600);
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kPortraitPrimary;

  ClearVisualProperties();
  view_->SetScreenInfo(screen_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);

  screen_info.orientation_angle = 180;
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kLandscapePrimary;

  ClearVisualProperties();
  view_->SetScreenInfo(screen_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);

  screen_info.device_scale_factor = 2.f;

  ClearVisualProperties();
  view_->SetScreenInfo(screen_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);

  // No screen change.
  ClearVisualProperties();
  view_->SetScreenInfo(screen_info);
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
}

// Test that the reported new_size includes the scale factor.
TEST_F(RenderWidgetHostTest, NewSizeIncludesScaleFactor) {
  display::ScreenInfo screen_info;
  screen_info.rect = gfx::Rect(0, 0, 800, 600);
  screen_info.available_rect = gfx::Rect(0, 0, 800, 600);
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kPortraitPrimary;
  screen_info.device_scale_factor = 2.f;

  ClearVisualProperties();
  view_->SetScreenInfo(screen_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  gfx::Rect original_size(0, 0, 101, 100);
  view_->SetBounds(original_size);
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto new_size = widget_.ReceivedVisualProperties()[0].new_size_device_px;
  EXPECT_EQ(202, new_size.width());
  EXPECT_EQ(200, new_size.height());
  auto visible_viewport_size =
      widget_.ReceivedVisualProperties()[0].visible_viewport_size_device_px;
  EXPECT_EQ(202, visible_viewport_size.width());
  EXPECT_EQ(200, visible_viewport_size.height());
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
}

// Tests that SynchronizeVisualProperties which occurs while hidden, before an
// Eviction, becomes unthrottled when becoming visible again. So that we do not
// wait for an ack that will never arrive.
//
// This ensures the Widget can begin frame production on the newly embedded
// Surface after the initial eviction.
TEST_F(RenderWidgetHostTest, EvictUnthrottlesSynchronizeVisualProperties) {
  display::ScreenInfo screen_info;
  screen_info.rect = gfx::Rect(0, 0, 800, 600);
  screen_info.available_rect = gfx::Rect(0, 0, 800, 600);
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kPortraitPrimary;
  screen_info.device_scale_factor = 2.f;

  ClearVisualProperties();
  // While hidden we will still synchronize to the Renderer. Though we will
  // throttle future updates on `visual_properties_ack_pending_`.
  host_->WasHidden();
  view_->SetScreenInfo(screen_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
  gfx::Rect original_size(0, 0, 101, 100);
  view_->SetBounds(original_size);
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto new_size = widget_.ReceivedVisualProperties()[0].new_size_device_px;
  EXPECT_EQ(202, new_size.width());
  EXPECT_EQ(200, new_size.height());
  auto visible_viewport_size =
      widget_.ReceivedVisualProperties()[0].visible_viewport_size_device_px;
  EXPECT_EQ(202, visible_viewport_size.width());
  EXPECT_EQ(200, visible_viewport_size.height());
  EXPECT_TRUE(host_->visual_properties_ack_pending_);

  widget_.ClearVisualProperties();
  // `MockRenderWidgetHostOwnerDelegate` doesn't extend `RenderViewHostImpl` so
  // the legacy `static_cast` in `RenderViewHostImpl::From` crash here. So we
  // cannot use `host_->CollectSurfaceIdsForEviction` in tests. Mark the view as
  // evicted directly.
  view_->set_is_evicted();

  // Set a new size so we have difference in property to synchronize.
  gfx::Rect restore_size(0, 0, 1337, 42);
  view_->SetBounds(restore_size);
  host_->WasShown({} /* record_tab_switch_time_request */);
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(1u, widget_.ReceivedVisualProperties().size());
}

// Ensure VisualProperties continues reporting the size of the current screen,
// not the viewport, when the frame is fullscreen. See crbug.com/1367416.
TEST_F(RenderWidgetHostTest, ScreenSizeInFullscreen) {
  const gfx::Rect kScreenBounds(0, 0, 800, 600);
  const gfx::Rect kViewBounds(55, 66, 600, 500);

  display::ScreenInfo screen_info;
  screen_info.rect = kScreenBounds;
  screen_info.available_rect = kScreenBounds;
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kPortraitPrimary;
  view_->SetScreenInfo(screen_info);

  ClearVisualProperties();

  // Do initial VisualProperties sync while not fullscreened.
  view_->SetBounds(kViewBounds);
  ASSERT_FALSE(delegate_->IsFullscreen());
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  blink::VisualProperties props = widget_.ReceivedVisualProperties().at(0);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().rect);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().available_rect);
  EXPECT_EQ(kViewBounds.size(), props.new_size_device_px);

  // Enter fullscreen and do another VisualProperties sync.
  delegate_->set_is_fullscreen(true);
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2u, widget_.ReceivedVisualProperties().size());
  props = widget_.ReceivedVisualProperties().at(1);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().rect);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().available_rect);
  EXPECT_EQ(kViewBounds.size(), props.new_size_device_px);

  // Exit fullscreen and do another VisualProperties sync.
  delegate_->set_is_fullscreen(false);
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(3u, widget_.ReceivedVisualProperties().size());
  props = widget_.ReceivedVisualProperties().at(2);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().rect);
  EXPECT_EQ(kScreenBounds, props.screen_infos.current().available_rect);
  EXPECT_EQ(kViewBounds.size(), props.new_size_device_px);
}

TEST_F(RenderWidgetHostTest, RootViewportSegments) {
  gfx::Rect screen_rect(0, 0, 800, 600);
  display::ScreenInfo screen_info;
  screen_info.rect = screen_rect;
  screen_info.available_rect = screen_rect;
  screen_info.orientation_type =
      display::mojom::ScreenOrientation::kPortraitPrimary;
  view_->SetScreenInfo(screen_info);

  // Set a vertical display feature which must result in two viewport segments,
  // side-by-side.
  const int kDisplayFeatureLength = 20;
  DisplayFeature emulated_display_feature{
      DisplayFeature::Orientation::kVertical,
      /* offset */ screen_rect.width() / 2 - kDisplayFeatureLength / 2,
      /* mask_length */ kDisplayFeatureLength};
  RenderWidgetHostViewBase* render_widget_host_view = view_.get();
  render_widget_host_view->OverrideDisplayFeatureForEmulation(
      &emulated_display_feature);

  ClearScreenRects();

  view_->SetBounds(screen_rect);
  host_->SendScreenRects();

  ClearVisualProperties();

  // Run SynchronizeVisualProperties and validate the viewport segments sent to
  // the renderer are correct.
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto viewport_segments =
      widget_.ReceivedVisualProperties().at(0).root_widget_viewport_segments;
  EXPECT_EQ(viewport_segments.size(), 2u);
  gfx::Rect expected_first_rect(0, 0, 390, 600);
  EXPECT_EQ(viewport_segments[0], expected_first_rect);
  gfx::Rect expected_second_rect(410, 0, 390, 600);
  EXPECT_EQ(viewport_segments[1], expected_second_rect);
  ClearVisualProperties();

  // Setting a bottom inset (simulating virtual keyboard displaying on Aura)
  // should result in 'shorter' segments.
  auto insets = gfx::Insets::TLBR(0, 0, 100, 0);
  view_->SetInsets(insets);
  expected_first_rect.Inset(insets);
  expected_second_rect.Inset(insets);
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto inset_viewport_segments =
      widget_.ReceivedVisualProperties().at(0).root_widget_viewport_segments;
  EXPECT_EQ(inset_viewport_segments.size(), 2u);
  EXPECT_EQ(inset_viewport_segments[0], expected_first_rect);
  EXPECT_EQ(inset_viewport_segments[1], expected_second_rect);
  ClearVisualProperties();

  view_->SetInsets(gfx::Insets(0));

  // Setting back to empty should result in a single rect. The previous call
  // resized the widget and causes a pending ack. This is unrelated to what
  // we're testing here so ignore the pending ack by using
  // |SynchronizeVisualPropertiesIgnoringPendingAck()|.
  render_widget_host_view->OverrideDisplayFeatureForEmulation(nullptr);
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto single_viewport_segments =
      widget_.ReceivedVisualProperties().at(0).root_widget_viewport_segments;
  EXPECT_EQ(single_viewport_segments.size(), 1u);
  EXPECT_EQ(single_viewport_segments[0], gfx::Rect(0, 0, 800, 600));
  ClearVisualProperties();

  // Set a horizontal display feature which results in two viewport segments
  // stacked on top of each other.
  emulated_display_feature = {
      DisplayFeature::Orientation::kHorizontal,
      /* offset */ screen_rect.height() / 2 - kDisplayFeatureLength / 2,
      /* mask_length */ kDisplayFeatureLength};
  render_widget_host_view->OverrideDisplayFeatureForEmulation(
      &emulated_display_feature);
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  auto vertical_viewport_segments =
      widget_.ReceivedVisualProperties().at(0).root_widget_viewport_segments;
  EXPECT_EQ(vertical_viewport_segments.size(), 2u);
  expected_first_rect = gfx::Rect(0, 0, 800, 290);
  EXPECT_EQ(vertical_viewport_segments[0], expected_first_rect);
  expected_second_rect = gfx::Rect(0, 310, 800, 290);
  EXPECT_EQ(vertical_viewport_segments[1], expected_second_rect);
  ClearVisualProperties();

  // If the segments don't change, there should be no IPC message sent.
  host_->SynchronizeVisualPropertiesIgnoringPendingAck();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedVisualProperties().size());
}

TEST_F(RenderWidgetHostTest, ReceiveFrameTokenFromCrashedRenderer) {
  // The Renderer sends a monotonically increasing frame token.
  host_->DidProcessFrame(2, base::TimeTicks::Now());

  // Simulate a renderer crash.
  host_->SetView(nullptr);
  host_->RendererExited();

  // Receive an in-flight frame token (it needs to monotonically increase)
  // while the RenderWidget is gone.
  host_->DidProcessFrame(3, base::TimeTicks::Now());

  // The renderer is recreated.
  host_->SetView(view_.get());
  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  ReinitializeHost();

  // The new RenderWidget sends a frame token, which is lower than what the
  // previous RenderWidget sent. This should be okay, as the expected token has
  // been reset.
  host_->DidProcessFrame(1, base::TimeTicks::Now());
}

// A surface copy that fails after the renderer exited must not be retried
// through the view, which is gone at that point.
TEST_F(RenderWidgetHostTest, SurfaceSnapshotCopyFailsAfterRendererExited) {
  // Issues the surface copy without waiting for a ForceRedraw() response,
  // which MockWidget never sends.
  base::test::ScopedFeatureList feature_list(
      features::kCDPScreenshotNewSurface);
  std::optional<gfx::Image> snapshot;
  host_->GetSnapshotFromBrowser(
      base::BindLambdaForTesting(
          [&](const gfx::Image& image) { snapshot = image; }),
      /*from_surface=*/true);
  auto copy_callbacks = view_->TakeCopyFromSurfaceCallbacks();
  ASSERT_EQ(1u, copy_callbacks.size());

  // Simulate a renderer crash while the copy is in flight.
  host_->SetView(nullptr);
  host_->RendererExited();

  std::move(copy_callbacks[0])
      .Run(base::unexpected(CopyFromSurfaceError::kFrameGone));

  ASSERT_TRUE(snapshot.has_value());
  EXPECT_TRUE(snapshot->IsEmpty());
}

// Snapshots still waiting on the renderer when it exits are failed instead of
// staying pending forever.
TEST_F(RenderWidgetHostTest, PendingSnapshotsFailWhenRendererExits) {
  std::optional<gfx::Image> surface_snapshot;
  std::optional<gfx::Image> window_snapshot;
  // MockWidget never answers ForceRedraw(), so both requests stay pending.
  host_->GetSnapshotFromBrowser(
      base::BindLambdaForTesting(
          [&](const gfx::Image& image) { surface_snapshot = image; }),
      /*from_surface=*/true);
  host_->GetSnapshotFromBrowser(
      base::BindLambdaForTesting(
          [&](const gfx::Image& image) { window_snapshot = image; }),
      /*from_surface=*/false);
  EXPECT_FALSE(surface_snapshot.has_value());
  EXPECT_FALSE(window_snapshot.has_value());

  // Simulate a renderer crash.
  host_->SetView(nullptr);
  host_->RendererExited();

  ASSERT_TRUE(surface_snapshot.has_value());
  EXPECT_TRUE(surface_snapshot->IsEmpty());
  ASSERT_TRUE(window_snapshot.has_value());
  EXPECT_TRUE(window_snapshot->IsEmpty());
}

TEST_F(RenderWidgetHostTest, ReceiveFrameTokenFromDeletedRenderWidget) {
  // The RenderWidget sends a monotonically increasing frame token.
  host_->DidProcessFrame(2, base::TimeTicks::Now());

  // The RenderWidget is destroyed in the renderer process as the main frame
  // is removed from this RenderWidgetHost's RenderWidgetView, but the
  // RenderWidgetView is still kept around for another RenderFrame.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(false));

  // Receive an in-flight frame token (it needs to monotonically increase)
  // while the RenderWidget is gone.
  host_->DidProcessFrame(3, base::TimeTicks::Now());

  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(true));

  // The new RenderWidget sends a frame token, which is lower than what the
  // previous RenderWidget sent. This should be okay, as the expected token has
  // been reset.
  host_->DidProcessFrame(1, base::TimeTicks::Now());
}

// Tests setting background transparency.
TEST_F(RenderWidgetHostTest, Background) {
  RenderWidgetHostViewBase* view;
#if defined(USE_AURA)
  view = new RenderWidgetHostViewAura(host_.get());
#elif BUILDFLAG(IS_ANDROID)
  view = new RenderWidgetHostViewAndroid(host_.get(),
                                         /*parent_native_view=*/nullptr,
                                         /*parent_layer=*/nullptr);
#elif BUILDFLAG(IS_MAC)
  view = CreateRenderWidgetHostViewMacForTesting(host_.get());
#elif BUILDFLAG(IS_IOS)
  view = CreateRenderWidgetHostViewIOSForTesting(host_.get());
#endif

#if !BUILDFLAG(IS_ANDROID)
  // TODO(derat): Call this on all platforms: http://crbug.com/102450.
  view->InitAsChild(gfx::NativeView());
#endif
  host_->SetView(view);

  ASSERT_FALSE(view->GetBackgroundColor());

  {
    // The background is assumed opaque by default, so choosing opaque won't
    // do anything if it's not set to transparent first.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(_)).Times(0);
    view->SetBackgroundColor(SK_ColorRED);
    EXPECT_EQ(unsigned{SK_ColorRED}, *view->GetBackgroundColor());
  }
  {
    // Another opaque color doesn't inform the view of any change.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(_)).Times(0);
    view->SetBackgroundColor(SK_ColorBLUE);
    EXPECT_EQ(unsigned{SK_ColorBLUE}, *view->GetBackgroundColor());
  }
  {
    // The owner delegate will be called to pass it over IPC to the
    // `blink::WebView`.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(false));
    view->SetBackgroundColor(SK_ColorTRANSPARENT);
#if BUILDFLAG(IS_MAC)
    // Mac replaces transparent background colors with white. See the comment in
    // RenderWidgetHostViewMac::GetBackgroundColor. (https://crbug.com/735407)
    EXPECT_EQ(unsigned{SK_ColorWHITE}, *view->GetBackgroundColor());
#else
    // The browser side will represent the background color as transparent
    // immediately.
    EXPECT_EQ(unsigned{SK_ColorTRANSPARENT}, *view->GetBackgroundColor());
#endif
  }
  {
    // Setting back an opaque color informs the view.
    EXPECT_CALL(mock_owner_delegate_, SetBackgroundOpaque(true));
    view->SetBackgroundColor(SK_ColorBLUE);
    EXPECT_EQ(unsigned{SK_ColorBLUE}, *view->GetBackgroundColor());
  }

#if BUILDFLAG(IS_ANDROID)
  // Surface Eviction attempts to crawl the FrameTree. This makes use of
  // RenderViewHostImpl::From which performs a static_cast on the
  // RenderWidgetHostOwnerDelegate. Our MockRenderWidgetHostOwnerDelegate is not
  // a RenderViewHostImpl, so it crashes. Clear this here as it is not needed
  // for TearDown.
  host_->set_owner_delegate(nullptr);
#endif  // BUILDFLAG(IS_ANDROID)
  host_->SetView(nullptr);
  view->DestroyOrDefer();
}

// Test that the RenderWidgetHost tells the renderer when it is hidden and
// shown, and can accept a racey update from the renderer after hiding.
TEST_F(RenderWidgetHostTest, HideShowMessages) {
  // Hide the widget, it should have sent out a message to the renderer.
  EXPECT_FALSE(host_->is_hidden_);
  {
    base::RunLoop run_loop;
    widget_.SetShownHiddenCallback(run_loop.QuitClosure());
    host_->WasHidden();
    run_loop.Run();
  }
  EXPECT_TRUE(host_->is_hidden_);
  ASSERT_TRUE(widget_.IsHidden().has_value());
  EXPECT_TRUE(widget_.IsHidden().value());

  // Send it an update as from the renderer.
  cc::RenderFrameMetadata metadata;
  metadata.viewport_size_in_pixels = gfx::Size(100, 100);
  metadata.local_surface_id = std::nullopt;
  static_cast<RenderFrameMetadataProvider::Observer&>(*host_)
      .OnLocalSurfaceIdChanged(metadata);

  // Now unhide.
  widget_.ClearHidden();
  ASSERT_FALSE(widget_.IsHidden().has_value());
  {
    base::RunLoop run_loop;
    widget_.SetShownHiddenCallback(run_loop.QuitClosure());

    host_->WasShown({} /* record_tab_switch_time_request */);
    run_loop.Run();
  }
  EXPECT_FALSE(host_->is_hidden_);

  // It should have sent out a mojo message.
  ASSERT_TRUE(widget_.IsHidden().has_value());
  EXPECT_FALSE(widget_.IsHidden().value());
}

// Test that the RecordContentToVisibleTimeRequest sent with the WasShown and
// RequestSuccessfulPresentationTimeForNextFrame IPCs has a
// `browser_dispatch_time` equal to the time when RenderWidgetHostImpl sends
// the IPC.
TEST_F(RenderWidgetHostTest, VisibleTimeRequestHasBrowserDispatchTime) {
  const blink::RecordContentToVisibleTimeRequest request{
      .events = {blink::VisibleTimeEvent{
          .event_start_time = base::TimeTicks::Now(),
          .reason = blink::VisibleTimeEvent::TabSwitchReason{
              .destination_is_loaded = true}}}};
  {
    base::RunLoop run_loop;
    widget_.SetShownHiddenCallback(run_loop.QuitClosure());
    host_->WasHidden();
    run_loop.Run();
  }

  // WasShown().
  task_environment_.FastForwardBy(base::Milliseconds(10));
  base::TimeTicks dispatch_time = base::TimeTicks::Now();
  {
    base::RunLoop run_loop;
    widget_.SetShownHiddenCallback(run_loop.QuitClosure());
    host_->WasShown(request);
    run_loop.Run();
  }
  ASSERT_TRUE(widget_.last_visible_time_request());
  EXPECT_EQ(widget_.last_visible_time_request()->events, request.events);
  EXPECT_EQ(widget_.last_visible_time_request()->browser_dispatch_time,
            dispatch_time);

  // RequestSuccessfulPresentationTimeForNextFrame().
  task_environment_.FastForwardBy(base::Milliseconds(10));
  dispatch_time = base::TimeTicks::Now();
  host_->RequestSuccessfulPresentationTimeForNextFrame(request);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return widget_.last_visible_time_request()->browser_dispatch_time ==
           dispatch_time;
  }));
  EXPECT_EQ(widget_.last_visible_time_request()->events, request.events);
}

// Test that when RenderWidgetHostImpl::WasShown() is called before Init(),
// the RecordContentToVisibleTimeRequest sent with the WasShown IPC has a
// `browser_dispatch_time` equal to the time of Init(), which sends the
// deferred IPC, rather than the time of WasShown().
TEST_F(RenderWidgetHostTest, VisibleTimeRequestHasBrowserDispatchTimeOfInit) {
  // With `renderer_initiated_creation`, RenderWidgetHostImpl::WasShown() saves
  // the request in `pending_show_params_` until Init() sends the WasShown IPC.
  // With `hidden`, WasShown() does not return early.
  MockWidget widget;
  std::unique_ptr<MockRenderWidgetHost> host = MockRenderWidgetHost::Create(
      /*frame_tree=*/nullptr, delegate_.get(),
      site_instance_group_->GetSafeRef(), process_->GetNextRoutingID(),
      widget.GetNewRemote(), /*hidden=*/true,
      /*renderer_initiated_creation=*/true);
  auto view = std::make_unique<TestView>(host.get());
  host->SetView(view.get());
  host->BindFrameWidgetInterfaces(
      mojo::PendingAssociatedRemote<blink::mojom::FrameWidgetHost>()
          .InitWithNewEndpointAndPassReceiver(),
      TestRenderWidgetHost::CreateStubFrameWidgetRemote());
  host->RendererWidgetCreated(/*for_frame_widget=*/true);

  const blink::RecordContentToVisibleTimeRequest request{
      .events = {blink::VisibleTimeEvent{
          .event_start_time = base::TimeTicks::Now(),
          .reason = blink::VisibleTimeEvent::TabSwitchReason{
              .destination_is_loaded = true}}}};
  host->WasShown(request);

  task_environment_.FastForwardBy(base::Milliseconds(10));
  const base::TimeTicks init_time = base::TimeTicks::Now();
  {
    base::RunLoop run_loop;
    widget.SetShownHiddenCallback(run_loop.QuitClosure());
    host->Init();
    run_loop.Run();
  }
  ASSERT_TRUE(widget.last_visible_time_request());
  EXPECT_EQ(widget.last_visible_time_request()->events, request.events);
  EXPECT_EQ(widget.last_visible_time_request()->browser_dispatch_time,
            init_time);

  view.reset();
  host.reset();
}

TEST_F(RenderWidgetHostTest, IgnoreKeyEventsHandledByRenderer) {
  // Simulate a keyboard event.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);

  // Make sure we sent the input event to the renderer.
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());
}

TEST_F(RenderWidgetHostTest, SendEditCommandsBeforeKeyEvent) {
  // Simulate a keyboard event.
  SimulateKeyboardEventWithCommands(WebInputEvent::Type::kRawKeyDown);

  // Make sure we sent commands and key event to the renderer.
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(2u, dispatched_events.size());

  ASSERT_TRUE(dispatched_events[0]->ToEditCommand());
  ASSERT_TRUE(dispatched_events[1]->ToEvent());
  // Send the simulated response from the renderer back.
  dispatched_events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
}

class RenderWidgetHostKeyboardSuppressionTest
    : public RenderWidgetHostTest,
      public testing::WithParamInterface<bool> {
 protected:
  bool ForwardKeyEvent(WebInputEvent::Type type, ui::KeyboardCode key_code) {
    host_->mock_input_router()->sent_keyboard_event_ = false;
    SimulateKeyboardEvent(type, key_code);
    return host_->mock_input_router()->sent_keyboard_event_;
  }
};

// Regression coverage for crbug.com/577459425: handling Esc to exit Pointer
// Lock must not suppress releases of other held keys, before or after Esc is
// released. Verifies both delegate and keypress-listener handling, suppression
// of Esc's Char/KeyUp events, and normal event delivery after the next keydown.
TEST_P(RenderWidgetHostKeyboardSuppressionTest,
       DoesNotSuppressKeyUpForOtherHeldKeys) {
  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_B));

  // Exercise suppression by either a keypress listener or the delegate.
  handle_key_press_event_ = GetParam();
  delegate_->set_prehandle_keyboard_event(!GetParam());
  EXPECT_FALSE(
      ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE));
  handle_key_press_event_ = false;
  delegate_->set_prehandle_keyboard_event(false);

  // Releasing other held keys must work both before and after releasing Esc.
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_A));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kChar, ui::VKEY_ESCAPE));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_ESCAPE));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_B));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_C));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kChar, ui::VKEY_C));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_C));
}

// Handled keys remain suppressed until released, even when other handled or
// unhandled keydowns intervene. Character suppression follows the last keydown.
TEST_P(RenderWidgetHostKeyboardSuppressionTest,
       SuppressesOverlappingHandledKeys) {
  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A));
  handle_key_press_event_ = GetParam();
  delegate_->set_prehandle_keyboard_event(!GetParam());
  EXPECT_FALSE(
      ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_B));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_B));
  handle_key_press_event_ = false;
  delegate_->set_prehandle_keyboard_event(false);

  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kChar, ui::VKEY_B));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_C));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kChar, ui::VKEY_C));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_B));
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_ESCAPE));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_A));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_C));

  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_B));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_B));
}

// Match releases by physical key, even if a layout change alters the VKEY.
TEST_P(RenderWidgetHostKeyboardSuppressionTest,
       SuppressesKeyUpAfterLayoutChange) {
  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));
  EXPECT_TRUE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_Q));
  handle_key_press_event_ = GetParam();
  delegate_->set_prehandle_keyboard_event(!GetParam());
  EXPECT_FALSE(ForwardKeyEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A));
  handle_key_press_event_ = false;
  delegate_->set_prehandle_keyboard_event(false);

  auto other_key =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_A);
  other_key.dom_code = static_cast<int>(ui::DomCode::US_Q);
  host_->ForwardKeyboardEvent(other_key);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
  host_->mock_input_router()->sent_keyboard_event_ = false;

  auto event =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_Q);
  event.dom_code = static_cast<int>(ui::DomCode::US_A);
  host_->ForwardKeyboardEvent(event);
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_Q);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

INSTANTIATE_TEST_SUITE_P(All,
                         RenderWidgetHostKeyboardSuppressionTest,
                         testing::Bool());

TEST_F(RenderWidgetHostTest, PreHandleRawKeyDownEvent) {
  // Simulate the situation that the browser handled the key down event during
  // pre-handle phrase.
  delegate_->set_prehandle_keyboard_event(true);

  // Simulate a keyboard event.
  SimulateKeyboardEventWithCommands(WebInputEvent::Type::kRawKeyDown,
                                    ui::VKEY_ESCAPE);

  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            delegate_->prehandle_keyboard_event_type());

  // Make sure the commands and key event are not sent to the renderer.
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, dispatched_events.size());

  // The browser won't pre-handle a Char event.
  delegate_->set_prehandle_keyboard_event(false);

  // Forward the Char event.
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);

  // Make sure the Char event is suppressed.
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, dispatched_events.size());

  // Forward the Esc KeyUp event with edit commands.
  std::vector<blink::mojom::EditCommandPtr> edit_commands;
  edit_commands.push_back(blink::mojom::EditCommand::New("name", "value"));
  auto event = CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyUp,
                                            ui::VKEY_ESCAPE);
  host_->ForwardKeyboardEventWithCommands(event, ui::LatencyInfo(),
                                          std::move(edit_commands), nullptr);

  // The event should be prehandled by the browser but will never be sent to the
  // renderer, no matter the event is handled or not.
  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kKeyUp,
            delegate_->prehandle_keyboard_event_type());

  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, dispatched_events.size());

  // Simulate a new RawKeyDown event.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  EXPECT_TRUE(delegate_->unhandled_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            delegate_->unhandled_keyboard_event_type());
}

TEST_F(RenderWidgetHostTest, UnhandledKeyboardEventIgnoredWhenPageNotVisible) {
  auto forward_and_get_dispatched = [this]() {
    delegate_->reset_unhandled_keyboard_event_called();
    SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
    return host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  };

  // A delayed ack arriving after the page enters kHiddenButPainting (where
  // RenderWidgetHostImpl::IsHidden() stays false) must not bubble up to the
  // delegate.
  {
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());

    delegate_->set_page_visibility_state(
        PageVisibilityState::kHiddenButPainting);
    ASSERT_FALSE(host_->IsHidden());

    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());
  }

  // Same when the page reports kHidden while the widget is still unhidden.
  {
    delegate_->set_page_visibility_state(PageVisibilityState::kVisible);
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());

    delegate_->set_page_visibility_state(PageVisibilityState::kHidden);
    ASSERT_FALSE(host_->IsHidden());

    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());
  }

  // When the page is kVisible again, unhandled acks reach the delegate.
  {
    delegate_->set_page_visibility_state(PageVisibilityState::kVisible);
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());

    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    EXPECT_TRUE(delegate_->unhandled_keyboard_event_called());
    EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
              delegate_->unhandled_keyboard_event_type());
  }
}

TEST_F(RenderWidgetHostTest,
       DismissUnboundedSurfaceOnHandledKeyboardShortcuts) {
  view_->unbounded_surface_controller().SetHasActiveSurfaceForTesting(true);

  // Pre-handled kRawKeyDown and kKeyDown dismiss; kKeyUp does not.
  delegate_->set_prehandle_keyboard_event(true);
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  SimulateKeyboardEvent(WebInputEvent::Type::kKeyDown);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

#if defined(USE_AURA)
  // Pre-handled HANDLED_DONT_UPDATE_EVENT also dismisses on key-down only.
  delegate_->set_prehandle_keyboard_event_result(
      KeyboardEventProcessingResult::HANDLED_DONT_UPDATE_EVENT);
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  delegate_->set_prehandle_keyboard_event_result(std::nullopt);
#endif

  // Post-ack: unconsumed keyboard events handled by the browser delegate
  // must not dismiss the surface (dismissal is restricted to
  // PreHandleKeyboardEvent).
  delegate_->set_prehandle_keyboard_event(false);
  delegate_->set_handle_keyboard_event_result(false);
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  delegate_->set_handle_keyboard_event_result(true);
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(2u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  dispatched_events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Non-reserved browser shortcuts (e.g. Ctrl+S, Ctrl+P) marked
  // NOT_HANDLED_IS_SHORTCUT in PreHandleKeyboardEvent set
  // `is_browser_shortcut`. When not consumed by the renderer and handled by
  // the browser delegate post-ack, key-down must dismiss the surface; key-up
  // or consumed events must not.
  delegate_->set_prehandle_keyboard_event_result(
      KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT);
  delegate_->set_handle_keyboard_event_result(true);

  // KeyUp with is_browser_shortcut must not dismiss.
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Consumed kRawKeyDown must not dismiss.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Unconsumed kRawKeyDown handled by delegate must dismiss.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Unconsumed kKeyDown handled by delegate must dismiss.
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyDown);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Handled browser zoom shortcuts (Cmd/Ctrl + -, +, 0) must not dismiss,
  // while adding Alt/Option still dismisses.
  delegate_->set_prehandle_keyboard_event_result(
      KeyboardEventProcessingResult::HANDLED);
#if BUILDFLAG(IS_MAC)
  constexpr int kPrimaryModifier = WebInputEvent::kMetaKey;
#else
  constexpr int kPrimaryModifier = WebInputEvent::kControlKey;
#endif
  for (ui::KeyboardCode key_code :
       {ui::VKEY_OEM_MINUS, ui::VKEY_SUBTRACT, ui::VKEY_OEM_PLUS, ui::VKEY_ADD,
        ui::VKEY_0, ui::VKEY_NUMPAD0}) {
    auto zoom_event = CreateNativeWebKeyboardEvent(
        WebInputEvent::Type::kRawKeyDown, key_code);
    zoom_event.SetModifiers(kPrimaryModifier);
    host_->ForwardKeyboardEvent(zoom_event);
    EXPECT_FALSE(
        view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  }
  {
    auto shift_plus_event = CreateNativeWebKeyboardEvent(
        WebInputEvent::Type::kRawKeyDown, ui::VKEY_OEM_PLUS);
    shift_plus_event.SetModifiers(kPrimaryModifier | WebInputEvent::kShiftKey);
    host_->ForwardKeyboardEvent(shift_plus_event);
    EXPECT_FALSE(
        view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  }
  {
    auto alt_minus_event = CreateNativeWebKeyboardEvent(
        WebInputEvent::Type::kRawKeyDown, ui::VKEY_OEM_MINUS);
    alt_minus_event.SetModifiers(kPrimaryModifier | WebInputEvent::kAltKey);
    host_->ForwardKeyboardEvent(alt_minus_event);
    EXPECT_TRUE(
        view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  }

  delegate_->set_prehandle_keyboard_event_result(std::nullopt);

  // Synchronous destruction of the host/view during PreHandleKeyboardEvent
  // (e.g. Ctrl+W) must be guarded by WeakPtr without UAF.
  delegate_->set_prehandle_keyboard_event(true);
  delegate_->set_prehandle_keyboard_event_closure(
      base::BindLambdaForTesting([this]() {
        view_.reset();
        host_.reset();
      }));
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
}

// An Escape keydown goes to the renderer first, and dismisses the active
// unbounded surface only if the renderer doesn't consume it, like a popover's
// light dismiss. The dismissal replaces the delegate's handling of the key.
TEST_F(RenderWidgetHostTest, DismissUnboundedSurfaceOnUnconsumedEscapeKeyDown) {
  // Forwards a key event, checks that it reaches the renderer without
  // dismissing the surface, and acks it with `ack_result`.
  auto forward_and_ack =
      [this](WebInputEvent::Type type, ui::KeyboardCode key_code,
             blink::mojom::InputEventResultState ack_result) {
        delegate_->reset_unhandled_keyboard_event_called();
        SimulateKeyboardEvent(type, key_code);
        EXPECT_FALSE(view_->unbounded_surface_controller()
                         .TakeDismissCalledForTesting());
        MockWidgetInputHandler::MessageVector dispatched_events =
            host_->mock_render_input_router()->GetAndResetDispatchedMessages();
        ASSERT_EQ(1u, dispatched_events.size());
        ASSERT_TRUE(dispatched_events[0]->ToEvent());
        dispatched_events[0]->ToEvent()->CallCallback(ack_result);
      };
  constexpr auto kNotConsumed =
      blink::mojom::InputEventResultState::kNotConsumed;
  constexpr auto kConsumed = blink::mojom::InputEventResultState::kConsumed;

  view_->unbounded_surface_controller().SetHasActiveSurfaceForTesting(true);

  // An unconsumed Escape kRawKeyDown or kKeyDown dismisses the surface without
  // reaching the delegate.
  forward_and_ack(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE,
                  kNotConsumed);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());

  forward_and_ack(WebInputEvent::Type::kKeyDown, ui::VKEY_ESCAPE, kNotConsumed);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());

  // A consumed Escape keydown doesn't dismiss.
  forward_and_ack(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE, kConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());

  // An unconsumed Escape kKeyUp doesn't dismiss, and reaches the delegate.
  forward_and_ack(WebInputEvent::Type::kKeyUp, ui::VKEY_ESCAPE, kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(delegate_->unhandled_keyboard_event_called());

  // Neither does an unconsumed keydown of another key.
  forward_and_ack(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A, kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(delegate_->unhandled_keyboard_event_called());

  // Without an active surface, an unconsumed Escape keydown reaches the
  // delegate as usual.
  view_->unbounded_surface_controller().SetHasActiveSurfaceForTesting(false);
  forward_and_ack(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE,
                  kNotConsumed);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(delegate_->unhandled_keyboard_event_called());
}

// An Escape keydown that isn't forwarded to the renderer, e.g. because its
// process is blocked by a dialog in another frame, can't be consumed by the
// page, so it dismisses the active unbounded surface right away.
TEST_F(RenderWidgetHostTest,
       DismissUnboundedSurfaceOnUnforwardedEscapeKeyDown) {
  view_->unbounded_surface_controller().SetHasActiveSurfaceForTesting(true);
  base::ScopedClosureRunner blocked_handle = process_->CreateBlockedHandle();

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE);
  EXPECT_TRUE(host_->mock_render_input_router()
                  ->GetAndResetDispatchedMessages()
                  .empty());
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Other keys and Escape keyups don't.
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp, ui::VKEY_ESCAPE);
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A);
  EXPECT_TRUE(host_->mock_render_input_router()
                  ->GetAndResetDispatchedMessages()
                  .empty());
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
}

// If the renderer becomes unresponsive before it acks an Escape keydown sent
// with an active unbounded surface, the surface is dismissed then.
TEST_F(RenderWidgetHostTest, DismissUnboundedSurfaceOnHangWithPendingEscape) {
  view_->unbounded_surface_controller().SetHasActiveSurfaceForTesting(true);

  // A pending keydown of another key doesn't dismiss on a hang.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  delegate_->reset_unresponsive_timer_fired();

  // A pending Escape keydown does, before its ack arrives.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE);
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // While the renderer is unresponsive, another Escape keydown dismisses right
  // away, without waiting for another hang monitor cycle.
  ASSERT_TRUE(host_->IsCurrentlyUnresponsive());
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_ESCAPE);
  EXPECT_TRUE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());

  // Late acks for them still don't reach the delegate.
  delegate_->reset_unhandled_keyboard_event_called();
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(2u, dispatched_events.size());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  dispatched_events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_FALSE(delegate_->unhandled_keyboard_event_called());

  // Once acked, the hang monitor doesn't dismiss again.
  delegate_->reset_unresponsive_timer_fired();
  view_->unbounded_surface_controller().TakeDismissCalledForTesting();
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown, ui::VKEY_A);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  EXPECT_FALSE(
      view_->unbounded_surface_controller().TakeDismissCalledForTesting());
}

TEST_F(RenderWidgetHostTest, RawKeyDownShortcutEvent) {
  // Simulate the situation that the browser marks the key down as a keyboard
  // shortcut, but doesn't consume it in the pre-handle phase.
  delegate_->set_prehandle_keyboard_event_is_shortcut(true);

  // Simulate a keyboard event.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);

  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            delegate_->prehandle_keyboard_event_type());

  // Make sure the RawKeyDown event is sent to the renderer.
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            delegate_->unhandled_keyboard_event_type());

  // The browser won't pre-handle a Char event.
  delegate_->set_prehandle_keyboard_event_is_shortcut(false);

  // Forward the Char event.
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);

  // The Char event is not suppressed; the renderer will ignore it
  // if the preceding RawKeyDown shortcut goes unhandled.
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kChar,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(WebInputEvent::Type::kChar,
            delegate_->unhandled_keyboard_event_type());

  // Forward the KeyUp event.
  SimulateKeyboardEvent(WebInputEvent::Type::kKeyUp);

  // Make sure only KeyUp was sent to the renderer.
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kKeyUp,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);
  EXPECT_EQ(WebInputEvent::Type::kKeyUp,
            delegate_->unhandled_keyboard_event_type());
}

TEST_F(RenderWidgetHostTest, UnhandledWheelEvent) {
  SimulateWheelEvent(-5, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kMouseWheel,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  EXPECT_TRUE(delegate_->handle_wheel_event_called());
  EXPECT_EQ(1, view_->unhandled_wheel_event_count());
  EXPECT_EQ(-5, view_->unhandled_wheel_event().delta_x);
}

TEST_F(RenderWidgetHostTest, HandleWheelEvent) {
  // Indicate that we're going to handle this wheel event
  delegate_->set_handle_wheel_event(true);

  SimulateWheelEvent(-5, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kMouseWheel,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // ensure the wheel event handler was invoked
  EXPECT_TRUE(delegate_->handle_wheel_event_called());

  // and that it suppressed the unhandled wheel event handler.
  EXPECT_EQ(0, view_->unhandled_wheel_event_count());
}

// Regression test for b/590106538: HandleWheelEvent() can delete the host
// (e.g. a popup closed by browser UI); the ack must not touch it afterwards.
TEST_F(RenderWidgetHostTest, DestroyingHostDuringHandleWheelEvent) {
  delegate_->set_handle_wheel_event(true);
  delegate_->set_handle_wheel_event_closure(
      base::BindLambdaForTesting([this]() {
        view_.reset();
        host_.reset();
      }));

  SimulateWheelEvent(-5, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());

  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  EXPECT_TRUE(delegate_->handle_wheel_event_called());
  EXPECT_FALSE(host_);
}

TEST_F(RenderWidgetHostTest, EventsCausingFocus) {
  SimulateMouseEvent(WebInputEvent::Type::kMouseDown);
  EXPECT_EQ(1, delegate_->GetFocusOwningWebContentsCallCount());

  PressTouchPoint(0, 1);
  SendTouchEvent();
  EXPECT_EQ(2, delegate_->GetFocusOwningWebContentsCallCount());

  ReleaseTouchPoint(0);
  SendTouchEvent();
  EXPECT_EQ(2, delegate_->GetFocusOwningWebContentsCallCount());

  SimulateGestureEvent(WebInputEvent::Type::kGestureTapDown,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_EQ(2, delegate_->GetFocusOwningWebContentsCallCount());

  SimulateGestureEvent(WebInputEvent::Type::kGestureTap,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_EQ(3, delegate_->GetFocusOwningWebContentsCallCount());
}

TEST_F(RenderWidgetHostTest, UnhandledGestureEvent) {
  SimulateGestureEvent(WebInputEvent::Type::kGestureTwoFingerTap,
                       blink::WebGestureDevice::kTouchscreen);

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kGestureTwoFingerTap,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  EXPECT_EQ(WebInputEvent::Type::kGestureTwoFingerTap,
            view_->gesture_event_type());
  EXPECT_EQ(blink::mojom::InputEventResultState::kNotConsumed,
            view_->ack_result());
}

// Test that the hang monitor timer expires properly if a new timer is started
// while one is in progress (see crbug.com/11007).
TEST_F(RenderWidgetHostTest, DontPostponeInputEventAckTimeout) {
  base::TimeDelta delay =
      input::kHungRendererDelay + input::kHungRendererPingTimeout;

  // Start a timeout.
  host_->GetRenderInputRouter()->StartInputEventAckTimeoutForTesting();

  task_environment_.FastForwardBy(delay / 2);

  // Add another timeout.
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());
  host_->GetRenderInputRouter()->StartInputEventAckTimeoutForTesting();

  // Wait long enough for first timeout and see if it fired.
  task_environment_.FastForwardBy(delay);
  EXPECT_TRUE(delegate_->unresponsive_timer_fired());
}

// Test that the hang monitor timer expires properly if it is started, stopped,
// and then started again.
TEST_F(RenderWidgetHostTest, StopAndStartInputEventAckTimeout) {
  // Start a timeout, then stop it.
  host_->GetRenderInputRouter()->StartInputEventAckTimeoutForTesting();
  host_->GetRenderInputRouter()->StopInputEventAckTimeout();

  // Start it again to ensure it still works.
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());
  host_->GetRenderInputRouter()->StartInputEventAckTimeoutForTesting();

  // Wait long enough for first timeout and see if it fired.
  WaitForHang();
  EXPECT_TRUE(delegate_->unresponsive_timer_fired());
}

// Test that the hang monitor timer is effectively disabled when the widget is
// hidden.
TEST_F(RenderWidgetHostTest, InputEventAckTimeoutDisabledForInputWhenHidden) {
  SimulateMouseEvent(WebInputEvent::Type::kMouseMove, 10, 10, 0, false);

  // Hiding the widget should deactivate the timeout.
  host_->WasHidden();

  // The timeout should not fire.
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());
  WaitForHang();
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());

  // The timeout should never reactivate while hidden.
  SimulateMouseEvent(WebInputEvent::Type::kMouseMove, 10, 10, 0, false);
  WaitForHang();
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());

  // Showing the widget should restore the timeout, as the events have
  // not yet been ack'ed.
  host_->WasShown({} /* record_tab_switch_time_request */);
  WaitForHang();
  EXPECT_TRUE(delegate_->unresponsive_timer_fired());
}

// Hiding a widget whose renderer is unresponsive must not report the renderer
// as responsive; only an ack for the pending input does that.
TEST_F(RenderWidgetHostTest, HidingUnresponsiveWidgetDoesNotReportResponsive) {
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  ASSERT_TRUE(host_->IsCurrentlyUnresponsive());

  host_->WasHidden();
  EXPECT_EQ(0, delegate_->renderer_responsive_count());
  EXPECT_TRUE(host_->IsCurrentlyUnresponsive());

  // The ack for the pending event arrives while hidden: that is a real
  // recovery and is reported.
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
  EXPECT_EQ(1, delegate_->renderer_responsive_count());
  EXPECT_FALSE(host_->IsCurrentlyUnresponsive());
}

// Synchronous destruction of RenderWidgetHostImpl during RendererResponsive
// triggered by a gesture event ack must unwind without accessing the destroyed
// input router.
TEST_F(RenderWidgetHostTest,
       DestroyingHostDuringRendererResponsiveOnGestureAck) {
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kSyntheticAutoscroll);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  ASSERT_TRUE(host_->IsCurrentlyUnresponsive());

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());

  delegate_->set_renderer_responsive_closure(
      base::BindLambdaForTesting([this]() {
        view_.reset();
        host_.reset();
      }));

  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultSource::kCompositorThread,
      ui::LatencyInfo(), blink::mojom::InputEventResultState::kNotConsumed,
      nullptr, nullptr);

  EXPECT_EQ(1, delegate_->renderer_responsive_count());
  EXPECT_EQ(nullptr, host_);
  EXPECT_EQ(nullptr, view_);
}

// Synchronous destruction of RenderWidgetHostImpl during RendererResponsive
// triggered by SetupInputRouter must unwind safely.
TEST_F(RenderWidgetHostTest,
       DestroyingHostDuringRendererResponsiveOnSetupInputRouter) {
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());
  ASSERT_TRUE(host_->IsCurrentlyUnresponsive());

  delegate_->set_renderer_responsive_closure(
      base::BindLambdaForTesting([this]() {
        view_.reset();
        host_.reset();
      }));

  host_->GetInitialVisualProperties();

  EXPECT_EQ(1, delegate_->renderer_responsive_count());
  EXPECT_EQ(nullptr, host_);
  EXPECT_EQ(nullptr, view_);
}

// An unresponsive widget that is hidden and shown again with input still in
// flight re-arms the hang monitor and reports unresponsive again, without an
// intervening responsive notification.
TEST_F(RenderWidgetHostTest, ShowingUnresponsiveWidgetRestartsAckTimeout) {
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  WaitForHang();
  ASSERT_TRUE(delegate_->unresponsive_timer_fired());

  host_->WasHidden();
  delegate_->reset_unresponsive_timer_fired();
  WaitForHang();
  EXPECT_FALSE(delegate_->unresponsive_timer_fired());

  host_->WasShown({} /* record_tab_switch_time_request */);
  EXPECT_EQ(0, delegate_->renderer_responsive_count());
  // RenderWidgetHostImpl ignores ack timeouts within the hung renderer delay of
  // being shown, so it takes two timeout cycles to report again.
  WaitForHang();
  WaitForHang();
  EXPECT_TRUE(delegate_->unresponsive_timer_fired());
  EXPECT_EQ(0, delegate_->renderer_responsive_count());
}

// Test that the hang monitor catches two input events but only one ack.
// This can happen if the second input event causes the renderer to hang.
// This test will catch a regression of crbug.com/111185.
TEST_F(RenderWidgetHostTest, MultipleInputEvents) {
  // Send two events but only one ack.
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  task_environment_.FastForwardBy(input::kHungRendererDelay / 2);
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);

  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(2u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());

  // Send the simulated response from the renderer back.
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Wait long enough for second timeout and see if it fired.
  WaitForHang();
  EXPECT_TRUE(delegate_->unresponsive_timer_fired());
}

TEST_F(RenderWidgetHostTest, IgnoreInputEvent) {
  host_->SetupForInputRouterTest();

  delegate_->SetIgnoreInputEvents(true);

  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  SimulateMouseEvent(WebInputEvent::Type::kMouseMove);
  EXPECT_FALSE(host_->mock_input_router()->sent_mouse_event_);

  SimulateWheelEvent(0, 100, 0, true);
  EXPECT_FALSE(host_->mock_input_router()->sent_wheel_event_);

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchpad);
  EXPECT_FALSE(host_->mock_input_router()->sent_gesture_event_);

  PressTouchPoint(100, 100);
  SendTouchEvent();
  EXPECT_FALSE(host_->mock_input_router()->send_touch_event_not_cancelled_);
}

TEST_F(RenderWidgetHostTest,
       BlockedProcessPreHandlesEscWithoutForwardingToRenderer) {
  host_->SetupForInputRouterTest();

  // Mirror RenderViewHostImpl::MayRenderWidgetForwardKeyboardEvent, which
  // blocks forwarding whenever IsIgnoringWebInputEvents() is true.
  class BlockingOwnerDelegate : public StubRenderWidgetHostOwnerDelegate {
   public:
    explicit BlockingOwnerDelegate(RenderWidgetHostImpl* host) : host_(host) {}
    bool MayRenderWidgetForwardKeyboardEvent(
        const input::NativeWebKeyboardEvent& key_event) override {
      ++may_forward_calls_;
      return !host_->IsIgnoringWebInputEvents(key_event);
    }
    int may_forward_calls() const { return may_forward_calls_; }
    void reset_may_forward_calls() { may_forward_calls_ = 0; }

   private:
    raw_ptr<RenderWidgetHostImpl> host_;
    int may_forward_calls_ = 0;
  };

  BlockingOwnerDelegate blocking_owner_delegate(host_.get());
  host_->set_owner_delegate(&blocking_owner_delegate);
  base::ScopedClosureRunner blocked_handle = process_->CreateBlockedHandle();

  bool key_press_listener_called = false;
  auto listener =
      base::BindLambdaForTesting([&](const input::NativeWebKeyboardEvent&) {
        key_press_listener_called = true;
        return true;
      });
  host_->AddKeyPressEventCallback(listener);

  auto send_esc = [&](WebInputEvent::Type type) {
    input::NativeWebKeyboardEvent esc(type, WebInputEvent::kNoModifiers,
                                      ui::EventTimeForNow());
    esc.windows_key_code = ui::VKEY_ESCAPE;
    host_->ForwardKeyboardEvent(esc);
  };

  // Unhandled Esc RawKeyDown and KeyUp (e.g. Keyboard Lock hold-Esc path) must
  // still reach PreHandleKeyboardEvent while never forwarding to the blocked
  // renderer or invoking page keypress listeners.
  delegate_->set_prehandle_keyboard_event(false);
  send_esc(WebInputEvent::Type::kRawKeyDown);
  EXPECT_FALSE(key_press_listener_called);
  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kRawKeyDown,
            delegate_->prehandle_keyboard_event_type());
  EXPECT_EQ(1, blocking_owner_delegate.may_forward_calls());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  delegate_->reset_prehandle_keyboard_event_called();
  blocking_owner_delegate.reset_may_forward_calls();
  send_esc(WebInputEvent::Type::kKeyUp);
  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kKeyUp,
            delegate_->prehandle_keyboard_event_type());
  EXPECT_EQ(1, blocking_owner_delegate.may_forward_calls());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  // Handled Esc RawKeyDown (e.g. fullscreen/pointer-lock exit) must return
  // without treating the event as ignored, and a subsequent Esc KeyUp must
  // still be pre-handled while suppressed.
  delegate_->set_prehandle_keyboard_event(true);
  delegate_->reset_prehandle_keyboard_event_called();
  blocking_owner_delegate.reset_may_forward_calls();
  send_esc(WebInputEvent::Type::kRawKeyDown);
  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(0, blocking_owner_delegate.may_forward_calls());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  delegate_->reset_prehandle_keyboard_event_called();
  send_esc(WebInputEvent::Type::kKeyUp);
  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(WebInputEvent::Type::kKeyUp,
            delegate_->prehandle_keyboard_event_type());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  host_->RemoveKeyPressEventCallback(listener);
  host_->set_owner_delegate(&mock_owner_delegate_);
}

TEST_F(RenderWidgetHostTest, BlockedProcessChildFramePreHandlesKeyboardEvent) {
  host_->SetupForInputRouterTest();
  host_->set_owner_delegate(nullptr);
  base::ScopedClosureRunner blocked_handle = process_->CreateBlockedHandle();

  input::NativeWebKeyboardEvent esc(WebInputEvent::Type::kRawKeyDown,
                                    WebInputEvent::kNoModifiers,
                                    ui::EventTimeForNow());
  esc.windows_key_code = ui::VKEY_ESCAPE;
  host_->ForwardKeyboardEvent(esc);

  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest, DelegateIgnoreInputSkipsPreHandleKeyboardEvent) {
  host_->SetupForInputRouterTest();

  class CountingOwnerDelegate : public StubRenderWidgetHostOwnerDelegate {
   public:
    bool MayRenderWidgetForwardKeyboardEvent(
        const input::NativeWebKeyboardEvent&) override {
      ++calls_;
      return false;
    }
    int calls() const { return calls_; }

   private:
    int calls_ = 0;
  };

  CountingOwnerDelegate counting_owner_delegate;
  host_->set_owner_delegate(&counting_owner_delegate);
  delegate_->SetIgnoreInputEvents(true);

  input::NativeWebKeyboardEvent esc(WebInputEvent::Type::kRawKeyDown,
                                    WebInputEvent::kNoModifiers,
                                    ui::EventTimeForNow());
  esc.windows_key_code = ui::VKEY_ESCAPE;
  host_->ForwardKeyboardEvent(esc);

  EXPECT_FALSE(delegate_->prehandle_keyboard_event_called());
  EXPECT_EQ(1, counting_owner_delegate.calls());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  host_->set_owner_delegate(&mock_owner_delegate_);
}

TEST_F(RenderWidgetHostTest,
       BlockedProcessDestructionDuringPreHandleKeyboardEvent) {
  host_->SetupForInputRouterTest();
  base::ScopedClosureRunner blocked_handle = process_->CreateBlockedHandle();
  delegate_->set_prehandle_keyboard_event(false);
  delegate_->set_prehandle_keyboard_event_closure(
      base::BindLambdaForTesting([this]() {
        view_.reset();
        host_.reset();
      }));

  input::NativeWebKeyboardEvent esc(WebInputEvent::Type::kRawKeyDown,
                                    WebInputEvent::kNoModifiers,
                                    ui::EventTimeForNow());
  esc.windows_key_code = ui::VKEY_ESCAPE;
  host_->ForwardKeyboardEvent(esc);
}

TEST_F(RenderWidgetHostTest,
       BlockedProcessReentrantUnblockDoesNotForwardKeyboardEvent) {
  host_->SetupForInputRouterTest();
  base::ScopedClosureRunner blocked_handle = process_->CreateBlockedHandle();
  delegate_->set_prehandle_keyboard_event(false);
  delegate_->set_prehandle_keyboard_event_closure(
      base::BindLambdaForTesting([&]() { blocked_handle.RunAndReset(); }));

  input::NativeWebKeyboardEvent esc(WebInputEvent::Type::kRawKeyDown,
                                    WebInputEvent::kNoModifiers,
                                    ui::EventTimeForNow());
  esc.windows_key_code = ui::VKEY_ESCAPE;
  host_->ForwardKeyboardEvent(esc);

  EXPECT_TRUE(delegate_->prehandle_keyboard_event_called());
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest, KeyboardListenerIgnoresEvent) {
  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));
  handle_key_press_event_ = false;
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);

  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest, KeyboardListenerSuppressFollowingEvents) {
  host_->SetupForInputRouterTest();

  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  // The callback handles the first event
  handle_key_press_event_ = true;
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);

  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  // Following Char events should be suppressed
  handle_key_press_event_ = false;
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);

  // Sending RawKeyDown event should stop suppression
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);

  host_->mock_input_router()->sent_keyboard_event_ = false;
  SimulateKeyboardEvent(WebInputEvent::Type::kChar);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(RenderWidgetHostTest, KeyboardListenerKeyDownFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAllowKeyDownInKeyPressListeners);

  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  handle_key_press_event_ = true;
  input::NativeWebKeyboardEvent key_down_event =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyDown);
  key_down_event.is_confirmed_physical_keyboard_input = true;
  host_->ForwardKeyboardEvent(key_down_event);

  // KeyDown events should not be processed by key press listeners when the
  // feature is disabled.
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest, KeyboardListenerKeyDownFeatureEnabledNonPhysical) {
  base::test::ScopedFeatureList feature_list{
      features::kAllowKeyDownInKeyPressListeners};

  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  handle_key_press_event_ = true;

  // Non-physical KeyDown event should not be processed by listeners.
  input::NativeWebKeyboardEvent non_physical_key_down =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyDown);
  non_physical_key_down.is_confirmed_physical_keyboard_input = false;
  host_->ForwardKeyboardEvent(non_physical_key_down);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest,
       KeyboardListenerKeyDownFeatureEnabledSkipIfUnhandled) {
  base::test::ScopedFeatureList feature_list{
      features::kAllowKeyDownInKeyPressListeners};

  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  handle_key_press_event_ = true;

  // Physical KeyDown event with skip_if_unhandled should not be processed.
  input::NativeWebKeyboardEvent skip_key_down =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyDown);
  skip_key_down.is_confirmed_physical_keyboard_input = true;
  skip_key_down.skip_if_unhandled = true;
  host_->ForwardKeyboardEvent(skip_key_down);
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}

TEST_F(RenderWidgetHostTest, KeyboardListenerKeyDownFeatureEnabledPhysical) {
  base::test::ScopedFeatureList feature_list{
      features::kAllowKeyDownInKeyPressListeners};

  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  handle_key_press_event_ = true;

  // Physical KeyDown event.
  input::NativeWebKeyboardEvent physical_key_down =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyDown);
  physical_key_down.is_confirmed_physical_keyboard_input = true;
  host_->ForwardKeyboardEvent(physical_key_down);

  // On Android, the physical KeyDown event is handled.
  EXPECT_FALSE(host_->mock_input_router()->sent_keyboard_event_);
}
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(RenderWidgetHostTest, KeyboardListenerKeyDownIgnoredOnNonAndroid) {
  base::test::ScopedFeatureList feature_list{
      features::kAllowKeyDownInKeyPressListeners};

  host_->SetupForInputRouterTest();
  host_->AddKeyPressEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::KeyPressEventCallback, base::Unretained(this)));

  handle_key_press_event_ = true;

  input::NativeWebKeyboardEvent key_down_event =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kKeyDown);
  host_->ForwardKeyboardEvent(key_down_event);

  // On other platforms, KeyDown is never processed by key press listeners.
  EXPECT_TRUE(host_->mock_input_router()->sent_keyboard_event_);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(RenderWidgetHostTest, MouseEventCallbackCanHandleEvent) {
  host_->SetupForInputRouterTest();

  host_->AddMouseEventCallback(base::BindRepeating(
      &RenderWidgetHostTest::MouseEventCallback, base::Unretained(this)));

  handle_mouse_event_ = true;
  SimulateMouseEvent(WebInputEvent::Type::kMouseDown);

  EXPECT_FALSE(host_->mock_input_router()->sent_mouse_event_);

  handle_mouse_event_ = false;
  SimulateMouseEvent(WebInputEvent::Type::kMouseDown);

  EXPECT_TRUE(host_->mock_input_router()->sent_mouse_event_);
}

TEST_F(RenderWidgetHostTest, InputRouterReceivesHasTouchEventHandlers) {
  host_->SetupForInputRouterTest();

  ASSERT_FALSE(host_->mock_input_router()->has_handlers_);

  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));
  EXPECT_TRUE(host_->mock_input_router()->has_handlers_);
}

void CheckLatencyInfoComponentInMessage(
    MockWidgetInputHandler::MessageVector& dispatched_events,
    WebInputEvent::Type expected_type) {
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());

  EXPECT_TRUE(dispatched_events[0]->ToEvent()->Event()->Event().GetType() ==
              expected_type);
  EXPECT_TRUE(
      dispatched_events[0]->ToEvent()->Event()->latency_info().FindLatency(
          ui::INPUT_EVENT_LATENCY_BEGIN_RWH_COMPONENT, nullptr));
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
}

void CheckLatencyInfoComponentInGestureScrollUpdate(
    MockWidgetInputHandler::MessageVector& dispatched_events) {
  ASSERT_EQ(2u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  ASSERT_TRUE(dispatched_events[1]->ToEvent());
  EXPECT_EQ(WebInputEvent::Type::kTouchScrollStarted,
            dispatched_events[0]->ToEvent()->Event()->Event().GetType());

  EXPECT_EQ(WebInputEvent::Type::kGestureScrollUpdate,
            dispatched_events[1]->ToEvent()->Event()->Event().GetType());
  EXPECT_TRUE(
      dispatched_events[1]->ToEvent()->Event()->latency_info().FindLatency(
          ui::INPUT_EVENT_LATENCY_BEGIN_RWH_COMPONENT, nullptr));
  dispatched_events[1]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);
}

// Tests that after input event passes through RWHI through ForwardXXXEvent()
// or ForwardXXXEventWithLatencyInfo(), LatencyInfo component
// ui::INPUT_EVENT_LATENCY_BEGIN_RWH_COMPONENT will always present in the
// event's LatencyInfo.
TEST_F(RenderWidgetHostTest, InputEventRWHLatencyComponent) {
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));

  // Tests RWHI::ForwardWheelEvent().
  SimulateWheelEvent(-5, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kMouseWheel);

  // Tests RWHI::ForwardWheelEventWithLatencyInfo().
  SimulateWheelEventWithLatencyInfo(-5, 0, 0, true, ui::LatencyInfo(),
                                    WebMouseWheelEvent::kPhaseChanged);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kMouseWheel);

  // Tests RWHI::ForwardMouseEvent().
  SimulateMouseEvent(WebInputEvent::Type::kMouseMove);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kMouseMove);

  // Tests RWHI::ForwardMouseEventWithLatencyInfo().
  SimulateMouseEventWithLatencyInfo(WebInputEvent::Type::kMouseMove,
                                    ui::LatencyInfo());
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kMouseMove);

  // Tests RWHI::ForwardGestureEvent().
  PressTouchPoint(0, 1);
  SendTouchEvent();
  widget_.SetTouchActionFromMain(cc::TouchAction::kAuto);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kTouchStart);

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kGestureScrollBegin);

  // Tests RIR::ForwardGestureEventWithLatencyInfo().
  SimulateGestureEventWithLatencyInfo(WebInputEvent::Type::kGestureScrollUpdate,
                                      blink::WebGestureDevice::kTouchscreen,
                                      ui::LatencyInfo());
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInGestureScrollUpdate(dispatched_events);

  ReleaseTouchPoint(0);
  SendTouchEvent();
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();

  // Tests RWHI::ForwardTouchEventWithLatencyInfo().
  PressTouchPoint(0, 1);
  SendTouchEvent();
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  CheckLatencyInfoComponentInMessage(dispatched_events,
                                     WebInputEvent::Type::kTouchStart);
}

TEST_F(RenderWidgetHostTest, RendererExitedResetsInputRouter) {
  EXPECT_EQ(0u, host_->GetRenderInputRouter()->in_flight_event_count());
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(1u, host_->GetRenderInputRouter()->in_flight_event_count());

  EXPECT_FALSE(host_->input_router()->HasPendingEvents());
  blink::WebMouseWheelEvent event;
  event.phase = blink::WebMouseWheelEvent::kPhaseBegan;
  {
    input::ScopedDispatchToRendererCallback dispatch_callback(
        host_->GetRenderInputRouter()->GetDispatchToRendererCallback());
    host_->input_router()->SendWheelEvent(
        input::MouseWheelEventWithLatencyInfo(event),
        dispatch_callback.callback);
  }
  EXPECT_TRUE(host_->input_router()->HasPendingEvents());

  // RendererExited will delete the view.
  host_->SetView(new TestView(host_.get()));
  host_->RendererExited();

  // The renderer is recreated.
  host_->SetView(view_.get());
  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  ReinitializeHost();

  // Make sure the input router is in a fresh state.
  ASSERT_FALSE(host_->input_router()->HasPendingEvents());
  // There should be no in flight events. https://crbug.com/615090#152.
  EXPECT_EQ(0u, host_->GetRenderInputRouter()->in_flight_event_count());
}

TEST_F(RenderWidgetHostTest, DestroyingRenderWidgetResetsInputRouter) {
  EXPECT_EQ(0u, host_->GetRenderInputRouter()->in_flight_event_count());
  SimulateKeyboardEvent(WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(1u, host_->GetRenderInputRouter()->in_flight_event_count());

  EXPECT_FALSE(host_->input_router()->HasPendingEvents());
  blink::WebMouseWheelEvent event;
  event.phase = blink::WebMouseWheelEvent::kPhaseBegan;
  {
    input::ScopedDispatchToRendererCallback dispatch_callback(
        host_->GetRenderInputRouter()->GetDispatchToRendererCallback());
    host_->input_router()->SendWheelEvent(
        input::MouseWheelEventWithLatencyInfo(event),
        dispatch_callback.callback);
  }
  EXPECT_TRUE(host_->input_router()->HasPendingEvents());

  // The RenderWidget is destroyed in the renderer process as the main frame
  // is removed from this RenderWidgetHost's RenderWidgetView, but the
  // RenderWidgetView is still kept around for another RenderFrame.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(false));

  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(true));

  // Make sure the input router is in a fresh state.
  EXPECT_FALSE(host_->input_router()->HasPendingEvents());
  // There should be no in flight events. https://crbug.com/615090#152.
  EXPECT_EQ(0u, host_->GetRenderInputRouter()->in_flight_event_count());
}

TEST_F(RenderWidgetHostTest, RendererExitedResetsGestureScrollState) {
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_TRUE(host_->GetRenderInputRouter()->IsAnyScrollGestureInProgress());
  EXPECT_TRUE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
  host_->GetRenderInputRouter()->DidStartScrollingViewport();
  EXPECT_TRUE(host_->GetRenderInputRouter()->is_currently_scrolling_viewport());

  // RendererExited will delete the view.
  host_->SetView(new TestView(host_.get()));
  host_->RendererExited();

  // The renderer is recreated.
  host_->SetView(view_.get());
  host_->GetInitialVisualProperties();
  ReinitializeHost();
  host_->input_router()->MakeActive();

  EXPECT_FALSE(host_->GetRenderInputRouter()->IsAnyScrollGestureInProgress());
  EXPECT_FALSE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
  EXPECT_FALSE(
      host_->GetRenderInputRouter()->is_currently_scrolling_viewport());

  // A subsequent GestureScrollBegin on the recreated widget should not hit
  // DCHECK(!is_in_gesture_scroll_).
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_TRUE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
}

TEST_F(RenderWidgetHostTest,
       RendererExitedDuringFlingResetsGestureScrollState) {
  view_->SetBounds(gfx::Rect(0, 0, 100, 100));

  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  host_->GetRenderInputRouter()->DidStartScrollingViewport();
  host_->ForwardGestureEvent(blink::SyntheticWebGestureEventBuilder::BuildFling(
      0.f, -1000.f, blink::WebGestureDevice::kTouchscreen));
  EXPECT_TRUE(host_->GetRenderInputRouter()->IsAnyScrollGestureInProgress());
  EXPECT_TRUE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
  EXPECT_TRUE(host_->GetRenderInputRouter()->is_currently_scrolling_viewport());
  EXPECT_TRUE(static_cast<input::InputRouterImpl*>(host_->input_router())
                  ->IsFlingActiveForTest());

  // RendererExited will delete the view.
  host_->SetView(new TestView(host_.get()));
  host_->RendererExited();

  // The renderer is recreated.
  host_->SetView(view_.get());
  host_->GetInitialVisualProperties();
  ReinitializeHost();
  host_->input_router()->MakeActive();

  EXPECT_FALSE(host_->GetRenderInputRouter()->IsAnyScrollGestureInProgress());
  EXPECT_FALSE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
  EXPECT_FALSE(
      host_->GetRenderInputRouter()->is_currently_scrolling_viewport());
  EXPECT_FALSE(static_cast<input::InputRouterImpl*>(host_->input_router())
                   ->IsFlingActiveForTest());

  // A subsequent GestureScrollBegin on the recreated widget should not hit
  // DCHECK(!is_in_gesture_scroll_).
  SimulateGestureEvent(WebInputEvent::Type::kGestureScrollBegin,
                       blink::WebGestureDevice::kTouchscreen);
  EXPECT_TRUE(
      host_->GetRenderInputRouter()->is_in_touchscreen_gesture_scroll());
}

TEST_F(RenderWidgetHostTest, RendererExitedResetsScreenRectsAck) {
  // Screen rects are sent during initialization, but we are waiting for an ack.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());
  // Waiting for the ack prevents further sending.
  host_->SendScreenRects();
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());

  // RendererExited will delete the view.
  host_->SetView(new TestView(host_.get()));
  host_->RendererExited();

  // Still can't send until the RenderWidget is replaced.
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());

  // The renderer is recreated.
  host_->SetView(view_.get());
  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  ReinitializeHost();

  // The RenderWidget is shown when navigation completes. This sends screen
  // rects again. The IPC is sent as it's not waiting for an ack.
  host_->WasShown({});
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2u, widget_.ReceivedScreenRects().size());
}

TEST_F(RenderWidgetHostTest, DestroyingRenderWidgetResetsScreenRectsAck) {
  // Screen rects are sent during initialization, but we are waiting for an ack.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());
  // Waiting for the ack prevents further sending.
  host_->SendScreenRects();
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());

  // If screen rects haven't changed, don't send them to the widget.
  ClearScreenRects();
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedScreenRects().size());

  // The RenderWidget has been destroyed in the renderer.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(false));

  // Still can't send until the RenderWidget is replaced.
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0u, widget_.ReceivedScreenRects().size());

  // Make a new RenderWidget when the renderer is recreated and inform that a
  // RenderWidget is being created.
  blink::VisualProperties props = host_->GetInitialVisualProperties();
  // The RenderWidget is recreated with the initial VisualProperties.
  EXPECT_CALL(mock_owner_delegate_, IsMainFrameActive())
      .WillRepeatedly(Return(true));

  // We are able to send screen rects again. The IPC is sent as it's not waiting
  // for an ack.
  host_->SendScreenRects();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedScreenRects().size());
}

// Regression test for http://crbug.com/401859 and http://crbug.com/522795.
TEST_F(RenderWidgetHostTest, RendererExitedResetsIsHidden) {
  // RendererExited will delete the view.
  host_->SetView(new TestView(host_.get()));
  host_->WasShown({} /* record_tab_switch_time_request */);

  ASSERT_FALSE(host_->IsHidden());
  host_->RendererExited();
  ASSERT_TRUE(host_->IsHidden());

  // Make sure the input router is in a fresh state.
  ASSERT_FALSE(host_->input_router()->HasPendingEvents());
}

TEST_F(RenderWidgetHostTest, VisualProperties) {
  gfx::Rect bounds(0, 0, 100, 100);
  gfx::Rect compositor_viewport_pixel_rect(40, 50);
  view_->SetBounds(bounds);
  view_->SetMockCompositorViewportPixelSize(
      compositor_viewport_pixel_rect.size());

  blink::VisualProperties visual_properties = host_->GetVisualProperties();
  EXPECT_EQ(bounds.size(), visual_properties.new_size_device_px);
  EXPECT_EQ(compositor_viewport_pixel_rect,
            visual_properties.compositor_viewport_pixel_rect);
}

class DragTestContentBrowserClient : public ContentBrowserClient {
 public:
  // The default implementation returns `false`, but this means that
  // `CanRequestURL()` for a URL with a file scheme ends up returning true,
  // since `ChildProcessSecurityPolicy` assumes that unhandled schemes are
  // external protocols.
  bool IsHandledURL(const GURL& url) override {
    return url.SchemeIs(url::kFileScheme);
  }

#if BUILDFLAG(IS_CHROMEOS)
  bool CanUseFileSystemCustomData(const url::Origin& origin) const override {
    return origin == url::Origin::Create(GURL("chrome://file-manager/"));
  }
#endif
};

class DragCaptureFrameWidget : public FakeFrameWidget {
 public:
  explicit DragCaptureFrameWidget(
      mojo::PendingAssociatedReceiver<blink::mojom::FrameWidget> receiver)
      : FakeFrameWidget(std::move(receiver)) {}

  void DragTargetDragEnter(blink::mojom::DragDataPtr drag_data,
                           const gfx::PointF& point_in_viewport,
                           const gfx::PointF& screen_point,
                           blink::DragOperationsMask operations_allowed,
                           uint32_t key_modifiers,
                           DragTargetDragEnterCallback callback) override {
    drag_data_ = std::move(drag_data);
    std::move(callback).Run(ui::mojom::DragOperation::kCopy, true);
  }

  const blink::mojom::DragDataPtr& drag_data() const { return drag_data_; }

 private:
  blink::mojom::DragDataPtr drag_data_;
};

class RenderWidgetHostDragTest : public RenderViewHostImplTestHarness {
 public:
  RenderWidgetHostDragTest() {
    old_browser_client_ = SetBrowserClientForTesting(&drag_browser_client_);
  }

  ~RenderWidgetHostDragTest() override {
    SetBrowserClientForTesting(old_browser_client_);
  }

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    contents()->set_delegate_view(&mock_delegate_view_);
    main_test_rfh()->InitializeRenderFrameIfNeeded();
  }

  void StartDragWithDropData(const DropData& drop_data) {
    StartDragWithDragData(
        DropDataToDragData(drop_data, GetFileSystemAccessManager(),
                           main_test_rfh()->GetProcess()->GetDeprecatedID(),
                           GetChromeBlobStorageContext()));
  }

  void StartDragWithDragData(blink::mojom::DragDataPtr drag_data) {
    GetRenderWidgetHost()->StartDragging(
        *main_test_rfh(), std::move(drag_data), blink::kDragOperationEvery,
        SkBitmap(), gfx::Vector2d(), gfx::Rect(),
        blink::mojom::DragEventSourceInfo::New());
  }

  void StartDragWithImage(const SkBitmap& bitmap,
                          const gfx::Vector2d& cursor_offset) {
    GetRenderWidgetHost()->StartDragging(
        *main_test_rfh(), blink::mojom::DragData::New(),
        blink::kDragOperationEvery, bitmap, cursor_offset, gfx::Rect(),
        blink::mojom::DragEventSourceInfo::New());
  }

  RenderWidgetHostImpl* GetRenderWidgetHost() {
    return static_cast<RenderWidgetHostImpl*>(
        main_test_rfh()->GetRenderWidgetHost());
  }

  FileSystemAccessManagerImpl* GetFileSystemAccessManager() {
    return static_cast<StoragePartitionImpl*>(
               contents()->GetBrowserContext()->GetDefaultStoragePartition())
        ->GetFileSystemAccessManager();
  }

  scoped_refptr<ChromeBlobStorageContext> GetChromeBlobStorageContext() {
    return ChromeBlobStorageContext::GetFor(contents()->GetBrowserContext());
  }

  int start_dragging_count() const {
    return mock_delegate_view_.start_dragging_count();
  }

  const DropData& drop_data() const { return mock_delegate_view_.drop_data(); }

  const gfx::ImageSkia& drag_image() const {
    return mock_delegate_view_.image();
  }

  const gfx::Vector2d& drag_image_cursor_offset() const {
    return mock_delegate_view_.cursor_offset();
  }

 private:
  DragTestContentBrowserClient drag_browser_client_;
  raw_ptr<ContentBrowserClient> old_browser_client_;
  MockRenderViewHostDelegateView mock_delegate_view_;
};

// Make sure no dragging occurs after renderer exited. See crbug.com/704832.
TEST_F(RenderWidgetHostDragTest, RendererExitedNoDrag) {
  EXPECT_EQ(start_dragging_count(), 0);

  GURL http_url = GURL("http://www.domain.com/index.html");
  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{http_url, u""}};
  drop_data.html_base_url = http_url;

  StartDragWithDropData(drop_data);
  EXPECT_EQ(start_dragging_count(), 1);

  // Simulate that renderer exited due navigation to the next page.
  GetRenderWidgetHost()->RendererExited();
  EXPECT_FALSE(GetRenderWidgetHost()->GetView());

  StartDragWithDropData(drop_data);
  EXPECT_EQ(start_dragging_count(), 1);
}

TEST_F(RenderWidgetHostDragTest, NonFileUrlSpecifiesDownloadUrlWithFileUrl) {
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_EQ(start_dragging_count(), 0);

  // This test uses `blink::mojom::DragData` directly; the
  // `DropDataToDragData()` helper is primarily intended for drags into Blink,
  // and `download_metadata` is not handled since it is not currently consumed
  // in Blink.
  auto drag_data = blink::mojom::DragData::New();
  blink::mojom::DragItemStringPtr item = blink::mojom::DragItemString::New();
  item->string_type = ui::kMimeTypeDownloadUrl;
  item->string_data = u"text/plain:test.txt:file:///test.txt";
  drag_data->items.push_back(
      blink::mojom::DragItem::NewString(std::move(item)));

  // A regular HTTP page cannot request file:// URLs so this should be filtered
  // out.
  StartDragWithDragData(std::move(drag_data));

  EXPECT_EQ(start_dragging_count(), 1);
  EXPECT_FALSE(drop_data().download_metadata.has_value());
}

// TODO(crbug.com/497882858): Add more tests that other fields in
// `content::DropData` are filtered.

TEST_F(RenderWidgetHostDragTest, FileUrlSpecifiesDownloadUrlWithFileUrl) {
  NavigateAndCommit(GURL("file:///test.html"));
  EXPECT_EQ(start_dragging_count(), 0);

  // This test uses `blink::mojom::DragData` directly; the
  // `DropDataToDragData()` helper is primarily intended for drags into Blink,
  // and `download_metadata` is not handled since it is not currently consumed
  // in Blink.
  auto drag_data = blink::mojom::DragData::New();
  blink::mojom::DragItemStringPtr item = blink::mojom::DragItemString::New();
  item->string_type = ui::kMimeTypeDownloadUrl;
  item->string_data = u"text/plain:test.txt:file:///test.txt";
  drag_data->items.push_back(
      blink::mojom::DragItem::NewString(std::move(item)));

  // A file:// page should be able to set a DownloadURL pointing to a file://
  // though.
  StartDragWithDragData(std::move(drag_data));

  EXPECT_EQ(start_dragging_count(), 1);
  EXPECT_TRUE(drop_data().download_metadata.has_value());
}

TEST_F(RenderWidgetHostDragTest, SanitizeFilenameExtensionOnDrag) {
  NavigateAndCommit(GURL("https://example.com"));
  EXPECT_EQ(start_dragging_count(), 0);

  auto drag_data = blink::mojom::DragData::New();
  blink::mojom::DragItemBinaryPtr item = blink::mojom::DragItemBinary::New();
  item->data = mojo_base::BigBuffer(std::vector<uint8_t>{1, 2, 3});
  item->is_image_accessible = true;
  item->source_url = GURL("http://example.com/image.png");
  item->filename_extension =
      base::FilePath(FILE_PATH_LITERAL("png/../../payload.so"));
  drag_data->items.push_back(
      blink::mojom::DragItem::NewBinary(std::move(item)));

  StartDragWithDragData(std::move(drag_data));

  EXPECT_EQ(start_dragging_count(), 1);
  // BaseName() should strip the path traversal components.
  EXPECT_EQ(drop_data().file_contents_filename_extension,
            FILE_PATH_LITERAL("payload.so"));
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(RenderWidgetHostDragTest, StartDragging_StripsFsCustomDataByOrigin) {
  auto make_fs_drop_data = []() {
    DropData data;
    data.custom_data[u"fs/tag"] = u"filemanager-data";
    data.custom_data[u"fs/sources"] =
        u"filesystem:chrome://file-manager/external/Downloads-hash/a.txt";
    data.custom_data[u"FS/Upper"] = u"upper";
    data.custom_data[u"text/custom"] = u"other";
    return data;
  };

  auto start_drag_from = [&](RenderFrameHost* source_rfh,
                             const DropData& data) {
    auto* rwh =
        static_cast<RenderWidgetHostImpl*>(source_rfh->GetRenderWidgetHost());
    rwh->StartDragging(
        *source_rfh,
        DropDataToDragData(data, GetFileSystemAccessManager(),
                           source_rfh->GetProcess()->GetDeprecatedID(),
                           GetChromeBlobStorageContext()),
        blink::kDragOperationEvery, SkBitmap(), gfx::Vector2d(), gfx::Rect(),
        blink::mojom::DragEventSourceInfo::New());
  };

  // A chrome:// main frame retains fs/* custom types.
  NavigateAndCommit(GURL("chrome://file-manager/main.html"));
  start_drag_from(main_test_rfh(), make_fs_drop_data());
  ASSERT_EQ(start_dragging_count(), 1);
  EXPECT_TRUE(drop_data().custom_data.contains(u"fs/tag"));
  EXPECT_TRUE(drop_data().custom_data.contains(u"fs/sources"));
  EXPECT_TRUE(drop_data().custom_data.contains(u"text/custom"));

  // A cross-origin subframe inside a chrome:// main frame has fs/* custom types
  // stripped.
  // Like FileManagerUI, let the parent navigate to chrome-untrusted:// URLs.
  ChildProcessSecurityPolicyImpl::GetInstance()->GrantRequestScheme(
      main_test_rfh()->GetProcess()->GetDeprecatedID(),
      kChromeUIUntrustedScheme);
  RenderFrameHost* child_subframe =
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("chrome-untrusted://test/"),
          RenderFrameHostTester::For(main_test_rfh())->AppendChild("child"));
  ASSERT_EQ(url::Origin::Create(GURL("chrome-untrusted://test/")),
            child_subframe->GetLastCommittedOrigin());
  EXPECT_TRUE(child_subframe->IsCrossProcessSubframe());
  start_drag_from(child_subframe, make_fs_drop_data());
  ASSERT_EQ(start_dragging_count(), 2);
  EXPECT_FALSE(drop_data().custom_data.contains(u"fs/tag"));
  EXPECT_FALSE(drop_data().custom_data.contains(u"fs/sources"));
  EXPECT_FALSE(drop_data().custom_data.contains(u"FS/Upper"));
  ASSERT_TRUE(drop_data().custom_data.contains(u"text/custom"));
  EXPECT_EQ(u"other", drop_data().custom_data.at(u"text/custom"));

  // Regular web origins also have fs/* custom types stripped.
  NavigateAndCommit(GURL("https://example.com/"));
  start_drag_from(main_test_rfh(), make_fs_drop_data());
  ASSERT_EQ(start_dragging_count(), 3);
  EXPECT_FALSE(drop_data().custom_data.contains(u"fs/tag"));
  EXPECT_FALSE(drop_data().custom_data.contains(u"fs/sources"));
  EXPECT_FALSE(drop_data().custom_data.contains(u"FS/Upper"));
  ASSERT_TRUE(drop_data().custom_data.contains(u"text/custom"));
  EXPECT_EQ(u"other", drop_data().custom_data.at(u"text/custom"));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Internal drag_id in DropData must never be exposed to untrusted
// drop target renderers in outgoing DragData.
TEST_F(RenderWidgetHostDragTest, DragIdNotExposedInOutgoingDragData) {
  DropData drop_data;
  drop_data.drag_id = base::UnguessableToken::Create();
  drop_data.custom_data[u"application/x-custom-key"] = u"custom-value";

  blink::mojom::DragDataPtr drag_data =
      DropDataToDragData(drop_data, GetFileSystemAccessManager(),
                         main_test_rfh()->GetProcess()->GetDeprecatedID(),
                         GetChromeBlobStorageContext());

  ASSERT_TRUE(drag_data);
  ASSERT_EQ(drag_data->items.size(), 1u);
  ASSERT_TRUE(drag_data->items[0]->is_string());
  EXPECT_EQ(drag_data->items[0]->get_string()->string_type,
            "application/x-custom-key");
  EXPECT_EQ(drag_data->items[0]->get_string()->string_data, u"custom-value");
}

// Internal drag_id in DropData must never be exposed to renderers in
// dragenter metadata.
TEST_F(RenderWidgetHostDragTest, DragIdNotExposedInDragEnterMetaData) {
  mojo::PendingAssociatedReceiver<blink::mojom::FrameWidget> receiver =
      BindFakeFrameWidgetInterfaces(main_test_rfh());
  DragCaptureFrameWidget mock_frame_widget(std::move(receiver));

  DropData drop_data;
  drop_data.drag_id = base::UnguessableToken::Create();
  drop_data.custom_data[u"application/x-custom-key"] = u"custom-value";

  base::RunLoop run_loop;
  GetRenderWidgetHost()->DragTargetDragEnter(
      drop_data, gfx::PointF(), gfx::PointF(),
      blink::DragOperationsMask::kDragOperationEvery, 0,
      base::BindOnce(
          [](base::OnceClosure quit_closure, ui::mojom::DragOperation operation,
             bool document_is_handling_drag) { std::move(quit_closure).Run(); },
          run_loop.QuitClosure()));
  run_loop.Run();

  const auto& captured_drag_data = mock_frame_widget.drag_data();
  ASSERT_TRUE(captured_drag_data);
  ASSERT_EQ(captured_drag_data->items.size(), 1u);
  ASSERT_TRUE(captured_drag_data->items[0]->is_string());
  EXPECT_EQ(captured_drag_data->items[0]->get_string()->string_type,
            "application/x-custom-key");
}

TEST_F(RenderWidgetHostDragTest, DragEnterDoesNotLeakPaths) {
  // Bind our mock frame widget.
  mojo::PendingAssociatedReceiver<blink::mojom::FrameWidget> receiver =
      BindFakeFrameWidgetInterfaces(main_test_rfh());
  DragCaptureFrameWidget mock_frame_widget(std::move(receiver));

  // Prepare drag data with files: one with display_name and one without.
  DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("/absolute/path/to/file1.txt")),
      base::FilePath(FILE_PATH_LITERAL("display_name.txt")));
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("/another/absolute/path/to/file2.txt")),
      base::FilePath());

  // Regression test for https://crbug.com/553276670: `file_system_files` URLs
  // must not be sent to hovered renderers on DragTargetDragEnter(), as they
  // contain mount identifiers, user hashes, and full directory paths.
  DropData::FileSystemFileInfo file_system_file;
  file_system_file.url = GURL(
      "filesystem:chrome://file-manager/external/"
      "odfs:odfs:secret_username_hash/private/dir/report.pdf");
  drop_data.file_system_files.push_back(file_system_file);

  // Call DragTargetDragEnter.
  base::RunLoop run_loop;
  GetRenderWidgetHost()->DragTargetDragEnter(
      drop_data, gfx::PointF(), gfx::PointF(),
      blink::DragOperationsMask::kDragOperationEvery, 0,
      base::BindOnce(
          [](base::OnceClosure quit_closure, ui::mojom::DragOperation operation,
             bool document_is_handling_drag) { std::move(quit_closure).Run(); },
          run_loop.QuitClosure()));
  run_loop.Run();

  // Verify that the paths and filesystem URLs sent to renderer are sanitized.
  const auto& captured_drag_data = mock_frame_widget.drag_data();
  ASSERT_TRUE(captured_drag_data);
  ASSERT_EQ(captured_drag_data->items.size(), 3u);

  const auto& item1 = captured_drag_data->items[0];
  ASSERT_TRUE(item1->is_file());
  EXPECT_EQ(item1->get_file()->path,
            base::FilePath(FILE_PATH_LITERAL("file1.txt")));
  EXPECT_EQ(item1->get_file()->display_name,
            base::FilePath(FILE_PATH_LITERAL("display_name.txt")));

  const auto& item2 = captured_drag_data->items[1];
  ASSERT_TRUE(item2->is_file());
  EXPECT_EQ(item2->get_file()->path,
            base::FilePath(FILE_PATH_LITERAL("file2.txt")));
  EXPECT_TRUE(item2->get_file()->display_name.empty());

  const auto& item3 = captured_drag_data->items[2];
  ASSERT_TRUE(item3->is_file_system_file());
  EXPECT_TRUE(item3->get_file_system_file()->url.is_empty());
}

// A plain <img> drag on macOS populates `file_contents` but supplies neither a
// source URL nor a Content-Disposition, so it must not surface as a File in the
// renderer's DataTransfer.files. See crbug.com/522179938.
TEST_F(RenderWidgetHostDragTest,
       ImageDragWithoutSourceUrlProducesNoBinaryItem) {
  DropData drop_data;
  drop_data.file_contents = {1, 2, 3};
  drop_data.file_contents_image_accessible = true;

  blink::mojom::DragDataPtr drag_data =
      DropDataToDragData(drop_data, GetFileSystemAccessManager(),
                         main_test_rfh()->GetProcess()->GetDeprecatedID(),
                         GetChromeBlobStorageContext());

  int binary_items = 0;
  for (const auto& item : drag_data->items) {
    if (item->is_binary()) {
      ++binary_items;
    }
  }
  EXPECT_EQ(binary_items, 0);
}

// A JS-constructed File round-trip carries a source URL, so the binary item
// must still be emitted and stay image-accessible.
TEST_F(RenderWidgetHostDragTest, JsFileDragWithSourceUrlProducesBinaryItem) {
  DropData drop_data;
  drop_data.file_contents = {1, 2, 3};
  drop_data.file_contents_image_accessible = true;
  drop_data.file_contents_source_url = GURL("https://local/image.png");

  blink::mojom::DragDataPtr drag_data =
      DropDataToDragData(drop_data, GetFileSystemAccessManager(),
                         main_test_rfh()->GetProcess()->GetDeprecatedID(),
                         GetChromeBlobStorageContext());

  int binary_items = 0;
  bool image_accessible = false;
  for (const auto& item : drag_data->items) {
    if (item->is_binary()) {
      ++binary_items;
      image_accessible = item->get_binary()->is_image_accessible;
    }
  }
  EXPECT_EQ(binary_items, 1);
  EXPECT_TRUE(image_accessible);
}

// The platform draws drag images outside of the web contents too, so drag
// images from the renderer are cropped to a maximum size, and the cursor
// offset is clamped so that the pointer stays within the image. See
// crbug.com/582885948.
TEST_F(RenderWidgetHostDragTest, DragImageAndCursorOffsetAreClamped) {
  // Pixels and DIP are the same at this scale.
  ASSERT_EQ(1.f, GetRenderWidgetHost()->GetView()->GetDeviceScaleFactor());

  // An oversized image keeps only its top-left region, and an offset that puts
  // the image away from the pointer is clamped to the cropped image.
  SkBitmap large_bitmap;
  large_bitmap.allocN32Pixels(1400, 700);
  large_bitmap.eraseColor(SK_ColorRED);
  large_bitmap.erase(SK_ColorGREEN,
                     SkIRect::MakeWH(blink::kMaxDragImageSize.width(),
                                     blink::kMaxDragImageSize.height()));
  StartDragWithImage(large_bitmap, gfx::Vector2d(700, -500));
  EXPECT_EQ(blink::kMaxDragImageSize, drag_image().size());
  EXPECT_EQ(SK_ColorGREEN, drag_image().bitmap()->getColor(
                               blink::kMaxDragImageSize.width() - 1,
                               blink::kMaxDragImageSize.height() - 1));
  EXPECT_EQ(gfx::Vector2d(blink::kMaxDragImageSize.width(), 0),
            drag_image_cursor_offset());

  StartDragWithImage(large_bitmap, gfx::Vector2d(-300, 2000));
  EXPECT_EQ(blink::kMaxDragImageSize, drag_image().size());
  EXPECT_EQ(gfx::Vector2d(0, blink::kMaxDragImageSize.height()),
            drag_image_cursor_offset());

  // A smaller image is left alone, and so is an offset within it.
  SkBitmap small_bitmap;
  small_bitmap.allocN32Pixels(100, 80);
  small_bitmap.eraseColor(SK_ColorBLUE);
  StartDragWithImage(small_bitmap, gfx::Vector2d(30, 20));
  EXPECT_EQ(gfx::Size(100, 80), drag_image().size());
  EXPECT_EQ(gfx::Vector2d(30, 20), drag_image_cursor_offset());

  // An offset outside of a smaller image is clamped to that image.
  StartDragWithImage(small_bitmap, gfx::Vector2d(-50, 500));
  EXPECT_EQ(gfx::Size(100, 80), drag_image().size());
  EXPECT_EQ(gfx::Vector2d(0, 80), drag_image_cursor_offset());
}

// Regression test for https://crbug.com/597167662.
// Cropping an oversized drag image must produce tightly packed pixel storage
// (rowBytes == minRowBytes) so Mojo serialization (such as macOS App Shim
// remote_cocoa::mojom::WebContentsNSViewProxy::StartDrag) does not CHECK-fail.
TEST_F(RenderWidgetHostDragTest, ClampedDragImageIsTightlyPackedForMojo) {
  ASSERT_EQ(1.f, GetRenderWidgetHost()->GetView()->GetDeviceScaleFactor());

  SkBitmap wide_bitmap;
  wide_bitmap.allocN32Pixels(blink::kMaxDragImageSize.width() + 200, 120);
  wide_bitmap.eraseColor(SK_ColorRED);
  wide_bitmap.erase(SK_ColorGREEN,
                    SkIRect::MakeWH(blink::kMaxDragImageSize.width(), 120));

  StartDragWithImage(wide_bitmap, gfx::Vector2d(10, 10));
  ASSERT_FALSE(drag_image().isNull());
  EXPECT_EQ(gfx::Size(blink::kMaxDragImageSize.width(), 120),
            drag_image().size());

  const SkBitmap* clamped_bitmap = drag_image().bitmap();
  ASSERT_NE(nullptr, clamped_bitmap);
  EXPECT_EQ(clamped_bitmap->rowBytes(), clamped_bitmap->info().minRowBytes());
  EXPECT_EQ(SK_ColorGREEN, clamped_bitmap->getColor(
                               blink::kMaxDragImageSize.width() - 1, 119));

  // Verify the cropped drag image round-trips cleanly through
  // gfx::mojom::ImageSkia (same Mojo path used by macOS App Shims).
  gfx::ImageSkia input = drag_image();
  gfx::ImageSkia output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<gfx::mojom::ImageSkia>(
      input, output));
  ASSERT_FALSE(output.isNull());
  EXPECT_EQ(gfx::Size(blink::kMaxDragImageSize.width(), 120), output.size());
  EXPECT_EQ(SK_ColorGREEN, output.bitmap()->getColor(
                               blink::kMaxDragImageSize.width() - 1, 119));
}

// Hiding the RenderWidgetHostImpl instance via a call to WasHidden should
// not reject a pending pointer lock, if the operation is waiting for the
// user to make a selection on the permission prompt.
TEST_F(RenderWidgetHostTest,
       WasHiddenDoesNotRejectPointerLockIfWaitingForPrompt) {
  // Set up the mock delegate to return true for
  // IsWaitingForPointerLockPrompt().
  EXPECT_CALL(*delegate_, IsWaitingForPointerLockPrompt(
                              static_cast<RenderWidgetHostImpl*>(host_.get())))
      .WillOnce(Return(true));

  // Hide the RenderWidgetHostImpl instance.
  host_->WasHidden();

  EXPECT_FALSE(host_->pointer_lock_rejected());
}

// Hiding the RenderWidgetHostImpl instance via a call to WasHidden should
// reject a pending pointer lock, if the operation is not waiting for the
// user to make a selection on the permission prompt.
TEST_F(RenderWidgetHostTest, WasHiddenRejectsPointerLockIfNotWaitingForPrompt) {
  // Set up the mock delegate to return false for
  // IsWaitingForPointerLockPrompt().
  EXPECT_CALL(*delegate_, IsWaitingForPointerLockPrompt(
                              static_cast<RenderWidgetHostImpl*>(host_.get())))
      .WillOnce(Return(false));

  // Hide the RenderWidgetHostImpl instance.
  host_->WasHidden();

  EXPECT_TRUE(host_->pointer_lock_rejected());
}

class RenderWidgetHostInitialSizeTest : public RenderWidgetHostTest {
 public:
  RenderWidgetHostInitialSizeTest()
      : RenderWidgetHostTest(), initial_size_(200, 100) {}

  void ConfigureView(TestView* view) override {
    view->SetBounds(gfx::Rect(initial_size_));
  }

 protected:
  gfx::Size initial_size_;
};

TEST_F(RenderWidgetHostInitialSizeTest, InitialSize) {
  // Having an initial size set means that the size information had been sent
  // with the request to new up the `blink::WebView` and so subsequent
  // SynchronizeVisualProperties calls should not result in new IPC (unless the
  // size has actually changed).
  EXPECT_FALSE(host_->SynchronizeVisualProperties());
  EXPECT_EQ(initial_size_, host_->old_visual_properties_->new_size_device_px);
  EXPECT_TRUE(host_->visual_properties_ack_pending_);
}

TEST_F(RenderWidgetHostTest, HideUnthrottlesResize) {
  ClearVisualProperties();
  view_->SetBounds(gfx::Rect(100, 100));
  EXPECT_TRUE(host_->SynchronizeVisualProperties());
  // blink::mojom::Widget::UpdateVisualProperties sent to the renderer.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1u, widget_.ReceivedVisualProperties().size());
  {
    // Size sent to the renderer.
    EXPECT_EQ(gfx::Size(100, 100),
              widget_.ReceivedVisualProperties().at(0).new_size_device_px);
  }
  // An ack is pending, throttling further updates.
  EXPECT_TRUE(host_->visual_properties_ack_pending_);

  // Hiding the widget should unthrottle resize.
  host_->WasHidden();
  EXPECT_FALSE(host_->visual_properties_ack_pending_);
}

// Tests that event dispatch after the delegate has been detached doesn't cause
// a crash. See crbug.com/563237.
TEST_F(RenderWidgetHostTest, EventDispatchPostDetach) {
  auto touch_event_consumers = blink::mojom::TouchEventConsumers::New(
      HasTouchEventHandlers(true), HasHitTestableScrollbar(false));
  host_->SetHasTouchEventConsumers(std::move(touch_event_consumers));
  host_->DetachDelegate();

  // Tests RIR::ForwardGestureEventWithLatencyInfo().
  SimulateGestureEventWithLatencyInfo(WebInputEvent::Type::kGestureScrollUpdate,
                                      blink::WebGestureDevice::kTouchscreen,
                                      ui::LatencyInfo());

  // Tests RWHI::ForwardWheelEventWithLatencyInfo().
  SimulateWheelEventWithLatencyInfo(-5, 0, 0, true, ui::LatencyInfo());

  ASSERT_FALSE(host_->input_router()->HasPendingEvents());
}

// If a navigation happens while the widget is hidden, we shouldn't show
// contents of the previous page when we become visible.
TEST_F(RenderWidgetHostTest, NavigateInBackgroundShowsBlank) {
  // When visible, navigation does not immediately call into
  // ClearDisplayedGraphics.
  host_->WasShown({} /* record_tab_switch_time_request */);
  host_->DidNavigate();
  host_->InitializePaintHolding(true);
  EXPECT_FALSE(host_->new_content_rendering_timeout_fired());

  // Hide then show. ClearDisplayedGraphics must be called.
  host_->WasHidden();
  host_->WasShown({} /* record_tab_switch_time_request */);
  EXPECT_TRUE(host_->new_content_rendering_timeout_fired());
  host_->reset_new_content_rendering_timeout_fired();

  // Hide, navigate, then show. ClearDisplayedGraphics must be called.
  host_->WasHidden();
  host_->DidNavigate();
  host_->InitializePaintHolding(true);
  host_->WasShown({} /* record_tab_switch_time_request */);
  EXPECT_TRUE(host_->new_content_rendering_timeout_fired());
}

// Tests that fling events are not dispatched when the wheel event is consumed.
TEST_F(RenderWidgetHostTest, NoFlingEventsWhenLastScrollEventConsumed) {
  // Simulate a consumed wheel event.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // A GestureFlingStart event following a consumed scroll event should not be
  // dispatched.
  SimulateGestureEvent(blink::WebInputEvent::Type::kGestureFlingStart,
                       blink::WebGestureDevice::kTouchpad);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, dispatched_events.size());
}

// Tests that fling events are dispatched when some, but not all, scroll events
// were consumed.
TEST_F(RenderWidgetHostTest, FlingEventsWhenSomeScrollEventsConsumed) {
  // Simulate a consumed wheel event.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseBegan);
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kConsumed);

  // Followed by a not consumed wheel event.
  SimulateWheelEvent(10, 0, 0, true, WebMouseWheelEvent::kPhaseChanged);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, dispatched_events.size());
  ASSERT_TRUE(dispatched_events[0]->ToEvent());
  dispatched_events[0]->ToEvent()->CallCallback(
      blink::mojom::InputEventResultState::kNotConsumed);

  // A GestureFlingStart event following the scroll events should be dispatched.
  SimulateGestureEvent(blink::WebInputEvent::Type::kGestureFlingStart,
                       blink::WebGestureDevice::kTouchpad);
  dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_NE(0u, dispatched_events.size());
}

TEST_F(RenderWidgetHostTest, AddAndRemoveInputEventObserver) {
  MockInputEventObserver observer;

  // Add InputEventObserver.
  host_->AddInputEventObserver(&observer);

  // Confirm OnInputEvent is triggered.
  input::NativeWebKeyboardEvent native_event =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kChar);
  EXPECT_CALL(observer, OnInputEvent(_, _, _)).Times(1);
  std::move(host_->GetRenderInputRouter()->GetDispatchToRendererCallback())
      .Run(native_event, input::DispatchToRendererResult::kNotDispatched);

  // Remove InputEventObserver.
  host_->RemoveInputEventObserver(&observer);

  // Confirm InputEventObserver is removed.
  EXPECT_CALL(observer, OnInputEvent(_, _, _)).Times(0);
  std::move(host_->GetRenderInputRouter()->GetDispatchToRendererCallback())
      .Run(native_event, input::DispatchToRendererResult::kNotDispatched);
}

TEST_F(RenderWidgetHostTest, ScopedObservationWithInputEventObserver) {
  // Verify that the specialization of `ScopedObserverationTraits` correctly
  // adds and removes InputEventObservers.
  MockInputEventObserver observer;
  base::ScopedObservation<RenderWidgetHost,
                          RenderWidgetHost::InputEventObserver>
      scoped_observation(&observer);

  // Add InputEventObserver.
  scoped_observation.Observe(host_.get());

  // Confirm OnInputEvent is triggered.
  input::NativeWebKeyboardEvent native_event =
      CreateNativeWebKeyboardEvent(WebInputEvent::Type::kChar);
  EXPECT_CALL(observer, OnInputEvent(_, _, _)).Times(1);
  std::move(host_->GetRenderInputRouter()->GetDispatchToRendererCallback())
      .Run(native_event, input::DispatchToRendererResult::kNotDispatched);

  // Remove InputEventObserver.
  scoped_observation.Reset();

  // Confirm InputEventObserver is removed.
  EXPECT_CALL(observer, OnInputEvent(_, _, _)).Times(0);
  std::move(host_->GetRenderInputRouter()->GetDispatchToRendererCallback())
      .Run(native_event, input::DispatchToRendererResult::kNotDispatched);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(RenderWidgetHostTest, AddAndRemoveImeInputEventObserver) {
  MockInputEventObserver observer;

  // Add ImeInputEventObserver.
  host_->AddImeInputEventObserver(&observer);

  // Confirm ImeFinishComposingTextEvent is triggered.
  EXPECT_CALL(observer, OnImeFinishComposingTextEvent()).Times(1);
  host_->ImeFinishComposingText(true);

  // Remove ImeInputEventObserver.
  host_->RemoveImeInputEventObserver(&observer);

  // Confirm ImeInputEventObserver is removed.
  EXPECT_CALL(observer, OnImeFinishComposingTextEvent()).Times(0);
  host_->ImeFinishComposingText(true);
}
#endif

TEST_F(RenderWidgetHostTest, SetAndCommitExternallySourcedComposition) {
  std::u16string text = u"hello";
  int length = text.length();
  GlobalDOMNodeId node_id;
  node_id.target_element_dom_id = blink::DOMNodeIdType(123);
  gfx::Range replacement_range(0, 3);

  ui::ImeTextSpan ime_text_span;
  ime_text_span.end_offset = length;
  ime_text_span.underline_style = ui::ImeTextSpan::UnderlineStyle::kDot;
  host_->SetExternallySourcedComposition(
      text, {ime_text_span}, replacement_range, node_id,
      /*on_complete=*/base::OnceCallback<void(const gfx::Range&)>());

  {
    MockWidgetInputHandler::MessageVector dispatched_messages =
        host_->mock_render_input_router()->GetAndResetDispatchedMessages();
    ASSERT_EQ(1u, dispatched_messages.size());
    MockWidgetInputHandler::DispatchedIMEMessage* ime_message =
        dispatched_messages[0]->ToIME();
    ASSERT_TRUE(ime_message);
    EXPECT_EQ("SetComposition", ime_message->name());
    EXPECT_TRUE(ime_message->Matches(
        text, {ime_text_span}, replacement_range, length, length,
        blink::mojom::ImeState::kNone, node_id.target_element_dom_id));
  }

  host_->CommitExternallySourcedComposition(
      text, replacement_range, node_id, /*on_complete=*/base::OnceClosure());

  {
    MockWidgetInputHandler::MessageVector dispatched_messages =
        host_->mock_render_input_router()->GetAndResetDispatchedMessages();
    ASSERT_EQ(1u, dispatched_messages.size());
    MockWidgetInputHandler::DispatchedIMEMessage* ime_message =
        dispatched_messages[0]->ToIME();
    ASSERT_TRUE(ime_message);
    EXPECT_EQ("CommitText", ime_message->name());
    EXPECT_TRUE(ime_message->Matches(
        text, std::vector<ui::ImeTextSpan>(), replacement_range, 0, 0,
        blink::mojom::ImeState::kNone, node_id.target_element_dom_id));
  }
}

TEST_F(RenderWidgetHostTest, PasteIntoNode) {
  std::u16string text = u"hello";
  GlobalDOMNodeId node_id;
  node_id.target_element_dom_id = blink::DOMNodeIdType(123);

  host_->PasteIntoNode(text, node_id);

  {
    MockWidgetInputHandler::MessageVector dispatched_messages =
        host_->mock_render_input_router()->GetAndResetDispatchedMessages();
    ASSERT_EQ(1u, dispatched_messages.size());
    EXPECT_EQ("PasteIntoNode", dispatched_messages[0]->name());
  }
}

TEST_F(RenderWidgetHostTest, GetTextPrecedingSelection) {
  TextInputManager* text_input_manager = delegate_->GetTextInputManager();
  ASSERT_TRUE(text_input_manager);

  // Register the view with TextInputManager.
  view_->GetTextInputManager();

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  state.value = u"Hello world! How are you?";
  state.selection = gfx::Range(12, 12);  // Caret after "Hello world!"
  state.node_id = 42;

  text_input_manager->UpdateTextInputState(view_.get(), state);

  GlobalDOMNodeId matching_node_id;
  matching_node_id.target_element_dom_id = blink::DOMNodeIdType(42);

  // Retrieve text preceding selection.
  std::optional<std::u16string_view> text =
      host_->GetTextPrecedingSelection(matching_node_id);
  ASSERT_TRUE(text.has_value());
  EXPECT_EQ(text.value(), u"Hello world!");

  // Caret at start of text.
  state.selection = gfx::Range(0, 0);
  text_input_manager->UpdateTextInputState(view_.get(), state);
  text = host_->GetTextPrecedingSelection(matching_node_id);
  ASSERT_TRUE(text.has_value());
  EXPECT_EQ(text.value(), u"");

  // Non-empty selection range (selection from index 6 to 11 for "world").
  // Should return text preceding the selection start (index 6, which is "Hello
  // ").
  state.selection = gfx::Range(6, 11);
  text_input_manager->UpdateTextInputState(view_.get(), state);
  text = host_->GetTextPrecedingSelection(matching_node_id);
  ASSERT_TRUE(text.has_value());
  EXPECT_EQ(text.value(), u"Hello ");

  // Target element node ID mismatch.
  GlobalDOMNodeId different_node_id;
  different_node_id.target_element_dom_id = blink::DOMNodeIdType(999);
  EXPECT_EQ(host_->GetTextPrecedingSelection(different_node_id), std::nullopt);

  // Null DOM node ID allows retrieving active state text.
  GlobalDOMNodeId null_node_id;
  text = host_->GetTextPrecedingSelection(null_node_id);
  ASSERT_TRUE(text.has_value());
  EXPECT_EQ(text.value(), u"Hello ");

  // No text value.
  state.value = std::nullopt;
  text_input_manager->UpdateTextInputState(view_.get(), state);
  EXPECT_EQ(host_->GetTextPrecedingSelection(matching_node_id), std::nullopt);
}

// Tests that vertical scroll direction changes are propagated to the delegate.
TEST_F(RenderWidgetHostTest, OnVerticalScrollDirectionChanged) {
  const auto NotifyVerticalScrollDirectionChanged =
      [this](viz::VerticalScrollDirection scroll_direction) {
        static uint32_t frame_token = 1u;
        host_->render_frame_metadata_provider_.DidProcessFrame(
            frame_token, base::TimeTicks::Now());

        cc::RenderFrameMetadata metadata;
        metadata.new_vertical_scroll_direction = scroll_direction;
        static_cast<cc::mojom::RenderFrameMetadataObserverClient*>(
            host_->render_frame_metadata_provider())
            ->OnRenderFrameMetadataChanged(frame_token++, metadata);
      };

  // Verify initial state.
  EXPECT_EQ(0, delegate_->GetOnVerticalScrollDirectionChangedCallCount());
  EXPECT_EQ(viz::VerticalScrollDirection::kNull,
            delegate_->GetLastVerticalScrollDirection());

  // Verify that we will *not* propagate a vertical scroll of |kNull| which is
  // only used to indicate the absence of a change in vertical scroll direction.
  NotifyVerticalScrollDirectionChanged(viz::VerticalScrollDirection::kNull);
  EXPECT_EQ(0, delegate_->GetOnVerticalScrollDirectionChangedCallCount());
  EXPECT_EQ(viz::VerticalScrollDirection::kNull,
            delegate_->GetLastVerticalScrollDirection());

  // Verify that we will propagate a vertical scroll |kUp|.
  NotifyVerticalScrollDirectionChanged(viz::VerticalScrollDirection::kUp);
  EXPECT_EQ(1, delegate_->GetOnVerticalScrollDirectionChangedCallCount());
  EXPECT_EQ(viz::VerticalScrollDirection::kUp,
            delegate_->GetLastVerticalScrollDirection());

  // Verify that we will propagate a vertical scroll |kDown|.
  NotifyVerticalScrollDirectionChanged(viz::VerticalScrollDirection::kDown);
  EXPECT_EQ(2, delegate_->GetOnVerticalScrollDirectionChangedCallCount());
  EXPECT_EQ(viz::VerticalScrollDirection::kDown,
            delegate_->GetLastVerticalScrollDirection());
}

TEST_F(RenderWidgetHostTest, SetCursorWithBitmap) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  bitmap.eraseColor(SK_ColorGREEN);

  const ui::Cursor cursor =
      ui::Cursor::NewCustom(std::move(bitmap), gfx::Point());
  host_->SetCursor(cursor);
  EXPECT_EQ(cursor, view_->last_cursor());
}

TEST_F(RenderWidgetHostTest, SetHungRendererDelayUpdatesTimeout) {
  // Default is input::kHungRendererDelay.
  EXPECT_EQ(host_->GetHungRendererDelayForTesting(), input::kHungRendererDelay);

  // Set custom delay. Make sure it's lower than the default which is 5 seconds
  // for Android and 15 seconds for others.
  host_->SetHungRendererDelay(base::Seconds(3));
  EXPECT_EQ(host_->GetHungRendererDelayForTesting(), base::Seconds(3));
}

// The renderer can send AutoscrollFling when the browser has no autoscroll in
// progress, for example when the browser rejected its AutoscrollStart. The
// fling must be ignored.
TEST_F(RenderWidgetHostTest, AutoscrollFlingWithoutAutoscrollIsIgnored) {
  ASSERT_FALSE(host_->IsAutoscrollInProgress());
  host_->mock_render_input_router()->GetAndResetDispatchedMessages();

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->AutoscrollFling(gfx::Vector2dF(0, 1));

  EXPECT_FALSE(host_->IsAutoscrollInProgress());
  MockWidgetInputHandler::MessageVector dispatched_events =
      host_->mock_render_input_router()->GetAndResetDispatchedMessages();
  EXPECT_EQ(0u, dispatched_events.size());
}

TEST_F(RenderWidgetHostTest, ZoomToFindInPageRectBoundsCheck) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect outside the view's bounds.
  gfx::Rect out_of_bounds_rect(-10, -10, 5, 5);

  // With the fix, it should return early because of bounds check.
  // EXPECT_CALL ensures that ZoomToFindInPageRect is NOT called.
  EXPECT_CALL(mock_owner_delegate_, ZoomToFindInPageRect(_)).Times(0);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->ZoomToFindInPageRectInMainFrame(out_of_bounds_rect);
}

TEST_F(RenderWidgetHostTest, ZoomToFindInPageRectValidBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect inside the view's bounds.
  gfx::Rect valid_rect(10, 10, 5, 5);

  // This should proceed past the bounds check and call ZoomToFindInPageRect.
  // The coordinates are relative to the view. Since this is the root view,
  // they should not be transformed.
  EXPECT_CALL(mock_owner_delegate_,
              ZoomToFindInPageRect(gfx::Rect(10, 10, 5, 5)))
      .Times(1);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->ZoomToFindInPageRectInMainFrame(valid_rect);
}

TEST_F(RenderWidgetHostTest, ZoomToFindInPageRectClippedToViewBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect that overlaps the view bounds but extends well beyond them. The
  // forwarded rect must be clipped so that no part of it (including its
  // center) lies outside the sender's view.
  gfx::Rect overlapping_rect(-1800, -10, 3900, 3900);

  EXPECT_CALL(mock_owner_delegate_,
              ZoomToFindInPageRect(gfx::Rect(0, 0, 200, 200)))
      .Times(1);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->ZoomToFindInPageRectInMainFrame(overlapping_rect);
}

TEST_F(RenderWidgetHostTest, ZoomToFindInPageRectPartiallyClipped) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect that partially overlaps the view bounds; the forwarded rect should
  // be the intersection with the view bounds.
  gfx::Rect partial_rect(150, 150, 100, 100);

  EXPECT_CALL(mock_owner_delegate_,
              ZoomToFindInPageRect(gfx::Rect(150, 150, 50, 50)))
      .Times(1);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->ZoomToFindInPageRectInMainFrame(partial_rect);
}

TEST_F(RenderWidgetHostTest, ZoomToFindInPageRectEmptyBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 0, 0));

  gfx::Rect valid_rect(10, 10, 5, 5);

  EXPECT_CALL(mock_owner_delegate_, ZoomToFindInPageRect(_)).Times(0);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->ZoomToFindInPageRectInMainFrame(valid_rect);
}

TEST_F(RenderWidgetHostTest, AnimateDoubleTapZoomBoundsCheck) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect outside the view's bounds.
  gfx::Rect out_of_bounds_rect(-10, -10, 5, 5);
  gfx::Point tap_point(10, 10);

  // With the fix, it should return early because of bounds check.
  // EXPECT_CALL ensures that AnimateDoubleTapZoom is NOT called.
  EXPECT_CALL(mock_owner_delegate_, AnimateDoubleTapZoom(_, _)).Times(0);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->AnimateDoubleTapZoomInMainFrame(tap_point, out_of_bounds_rect);
}

TEST_F(RenderWidgetHostTest, AnimateDoubleTapZoomValidBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect inside the view's bounds.
  gfx::Rect valid_rect(10, 10, 5, 5);
  gfx::Point tap_point(12, 12);

  // This should proceed past the bounds check and call AnimateDoubleTapZoom.
  EXPECT_CALL(mock_owner_delegate_,
              AnimateDoubleTapZoom(gfx::Point(12, 12), gfx::Rect(10, 10, 5, 5)))
      .Times(1);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->AnimateDoubleTapZoomInMainFrame(tap_point, valid_rect);
}

TEST_F(RenderWidgetHostTest, AnimateDoubleTapZoomRectClippedToViewBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Rect that overlaps the view bounds but extends beyond them. The forwarded
  // rect must be clipped to the sender's view bounds.
  gfx::Rect overlapping_rect(150, 150, 100, 100);
  gfx::Point tap_point(160, 160);

  EXPECT_CALL(
      mock_owner_delegate_,
      AnimateDoubleTapZoom(gfx::Point(160, 160), gfx::Rect(150, 150, 50, 50)))
      .Times(1);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->AnimateDoubleTapZoomInMainFrame(tap_point, overlapping_rect);
}

TEST_F(RenderWidgetHostTest, AnimateDoubleTapZoomEmptyBounds) {
  view_->SetBounds(gfx::Rect(0, 0, 0, 0));

  gfx::Rect valid_rect(10, 10, 5, 5);
  gfx::Point tap_point(12, 12);

  EXPECT_CALL(mock_owner_delegate_, AnimateDoubleTapZoom(_, _)).Times(0);

  static_cast<blink::mojom::FrameWidgetHost*>(host_.get())
      ->AnimateDoubleTapZoomInMainFrame(tap_point, valid_rect);
}

TEST(RenderFrameMetadataMojoTraitsTest, ValidMetadata) {
  cc::RenderFrameMetadata input;
  input.device_scale_factor = 2.0f;
  input.page_scale_factor = 1.0f;
  input.external_page_scale_factor = 1.0f;
  input.browser_controls_metadata.top_controls_height = 100.0f;
  input.browser_controls_metadata.top_controls_shown_ratio = 1.0f;
  input.viewport_size_in_pixels = gfx::Size(800, 600);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  input.browser_controls_metadata.bottom_controls_height = 50.0f;
  input.browser_controls_metadata.bottom_controls_shown_ratio = 0.5f;
  input.browser_controls_metadata.top_controls_min_height_offset = 10.0f;
  input.browser_controls_metadata.bottom_controls_min_height_offset = 5.0f;
  input.min_page_scale_factor = 0.5f;
  input.max_page_scale_factor = 4.0f;
  input.scrollable_viewport_size = gfx::SizeF(800.0f, 600.0f);
  input.root_layer_size = gfx::SizeF(800.0f, 2000.0f);
#endif

  cc::RenderFrameMetadata output;
  EXPECT_TRUE(
      mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
          input, output));
  EXPECT_EQ(input.device_scale_factor, output.device_scale_factor);
  EXPECT_EQ(input.page_scale_factor, output.page_scale_factor);
  EXPECT_EQ(input.external_page_scale_factor,
            output.external_page_scale_factor);
  EXPECT_EQ(input.browser_controls_metadata.top_controls_height,
            output.browser_controls_metadata.top_controls_height);
  EXPECT_EQ(input.browser_controls_metadata.top_controls_shown_ratio,
            output.browser_controls_metadata.top_controls_shown_ratio);
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_EQ(input.browser_controls_metadata.bottom_controls_height,
            output.browser_controls_metadata.bottom_controls_height);
  EXPECT_EQ(input.browser_controls_metadata.bottom_controls_shown_ratio,
            output.browser_controls_metadata.bottom_controls_shown_ratio);
  EXPECT_EQ(input.browser_controls_metadata.top_controls_min_height_offset,
            output.browser_controls_metadata.top_controls_min_height_offset);
  EXPECT_EQ(input.browser_controls_metadata.bottom_controls_min_height_offset,
            output.browser_controls_metadata.bottom_controls_min_height_offset);
  EXPECT_EQ(input.min_page_scale_factor, output.min_page_scale_factor);
  EXPECT_EQ(input.max_page_scale_factor, output.max_page_scale_factor);
#endif
}

TEST(RenderFrameMetadataMojoTraitsTest, BoundaryShownRatios) {
  cc::RenderFrameMetadata input;
  cc::RenderFrameMetadata output;

  for (float ratio : {0.0f, 0.5f, 1.0f}) {
    input.browser_controls_metadata.top_controls_shown_ratio = ratio;
    EXPECT_TRUE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
    EXPECT_EQ(ratio, output.browser_controls_metadata.top_controls_shown_ratio);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
    input.browser_controls_metadata.bottom_controls_shown_ratio = ratio;
    EXPECT_TRUE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
    EXPECT_EQ(ratio,
              output.browser_controls_metadata.bottom_controls_shown_ratio);
#endif
  }
}

TEST(RenderFrameMetadataMojoTraitsTest, InvalidScaleFactors) {
  cc::RenderFrameMetadata input;
  cc::RenderFrameMetadata output;

  const float invalid_scales[] = {
      0.0f,
      -0.001f,
      -1.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float scale : invalid_scales) {
    input = cc::RenderFrameMetadata();
    input.device_scale_factor = scale;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));

    input = cc::RenderFrameMetadata();
    input.page_scale_factor = scale;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));

    input = cc::RenderFrameMetadata();
    input.external_page_scale_factor = scale;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  const float invalid_scale_limits[] = {
      -0.001f,
      -1.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float scale : invalid_scale_limits) {
    input = cc::RenderFrameMetadata();
    input.min_page_scale_factor = scale;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));

    input = cc::RenderFrameMetadata();
    input.max_page_scale_factor = scale;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }

  // Max page scale factor less than min page scale factor.
  input = cc::RenderFrameMetadata();
  input.min_page_scale_factor = 2.0f;
  input.max_page_scale_factor = 1.0f;
  EXPECT_FALSE(
      mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
          input, output));
#endif
}

TEST(RenderFrameMetadataMojoTraitsTest, InvalidTopControlsValues) {
  cc::RenderFrameMetadata input;
  cc::RenderFrameMetadata output;

  const float invalid_heights[] = {
      -0.001f,
      -1.0f,
      -100.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float height : invalid_heights) {
    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.top_controls_height = height;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }

  const float invalid_ratios[] = {
      -0.1f,
      -0.001f,
      1.001f,
      1.1f,
      100.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float ratio : invalid_ratios) {
    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.top_controls_shown_ratio = ratio;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST(RenderFrameMetadataMojoTraitsTest, InvalidBottomControlsAndOffsets) {
  cc::RenderFrameMetadata input;
  cc::RenderFrameMetadata output;

  const float invalid_heights[] = {
      -0.001f,
      -1.0f,
      -100.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float height : invalid_heights) {
    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.bottom_controls_height = height;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));

    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.top_controls_min_height_offset = height;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));

    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.bottom_controls_min_height_offset = height;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }

  const float invalid_ratios[] = {
      -0.1f,
      -0.001f,
      1.001f,
      1.1f,
      100.0f,
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
  };

  for (float ratio : invalid_ratios) {
    input = cc::RenderFrameMetadata();
    input.browser_controls_metadata.bottom_controls_shown_ratio = ratio;
    EXPECT_FALSE(
        mojo::test::SerializeAndDeserialize<cc::mojom::RenderFrameMetadata>(
            input, output));
  }
}
#endif

TEST_F(RenderWidgetHostTest, RenderFrameMetadataOutOfRangeMessageDisconnects) {
  mojo::Remote<cc::mojom::RenderFrameMetadataObserverClient> client_remote;
  mojo::PendingRemote<cc::mojom::RenderFrameMetadataObserver> observer_remote;
  mojo::PendingReceiver<cc::mojom::RenderFrameMetadataObserver>
      observer_receiver = observer_remote.InitWithNewPipeAndPassReceiver();

  host_->RegisterRenderFrameMetadataObserver(
      client_remote.BindNewPipeAndPassReceiver(), std::move(observer_remote));

  base::RunLoop run_loop;
  client_remote.set_disconnect_handler(run_loop.QuitClosure());

  cc::RenderFrameMetadata invalid_metadata;
  invalid_metadata.browser_controls_metadata.top_controls_shown_ratio = 100.0f;

  client_remote->OnRenderFrameMetadataChanged(1u, invalid_metadata);
  run_loop.Run();

  EXPECT_FALSE(client_remote.is_connected());
}

TEST_F(RenderWidgetHostTest, ExpectedUserActivationNotification) {
  base::test::ScopedFeatureList scoped_feature_list(
      blink::features::kTrustedUserActivationTriggers);

  // Mouse down event allows one activation notification, mouse move and up
  // events allow none.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseMove);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseUp);
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Touch start event allows one activation notification, touch move and end
  // events allow none.
  PressTouchPoint(0, 1);
  SendTouchEvent();
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  MoveTouchPoint(0, 10, 10);
  SendTouchEvent();
  ReleaseTouchPoint(0);
  SendTouchEvent();
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Two events allow 2 activation notifications.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  SimulateKeyboardEvent(blink::WebInputEvent::Type::kKeyDown);
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Explicit AddExpectedUserActivationNotification() allows one activation
  // notification, while SimulateUserInteraction() does not.
  static_cast<RenderWidgetHost*>(host_.get())
      ->AddExpectedUserActivationNotification();
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  host_->SimulateUserInteraction(blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseDown));
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Navigation clears expected activation notifications.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  host_->DidNavigate();
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
}

TEST_F(RenderWidgetHostTest, ExpectedUserActivationNotificationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      blink::features::kTrustedUserActivationTriggers);

  static_cast<RenderWidgetHost*>(host_.get())
      ->AddExpectedUserActivationNotification();
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
}

TEST_F(RenderWidgetHostTest, ExpectedUserActivationNotificationExpiry) {
  base::test::ScopedFeatureList scoped_feature_list(
      blink::features::kTrustedUserActivationTriggers);

  const base::TimeDelta timeout = RenderWidgetHostImpl::
      ExpectedUserActivationNotificationQueue::kVerificationTimeout;
  const base::TimeDelta epsilon = base::Milliseconds(10);

  // An event is still valid right at the timeout boundary, and expires
  // afterwards.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout);
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  task_environment_.FastForwardBy(epsilon);
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Each logged event has its own independent expiry: a newer event does not
  // extend the lifetime of an older event.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout / 2);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout / 2 + epsilon);
  // First event is expired; only the second event remains valid.
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Claiming a notification dequeues the oldest unexpired timestamp, keeping
  // newer timestamps valid for their full lifetime.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout / 2);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout / 4);
  // Both events are unexpired; this should dequeue the first (oldest) one.
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  // Advance past the first event's expiry while the second is still valid.
  task_environment_.FastForwardBy(timeout / 4 + epsilon);
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
}

TEST_F(RenderWidgetHostTest, ExpectedUserActivationNotificationQueueLimit) {
  base::test::ScopedFeatureList scoped_feature_list(
      blink::features::kTrustedUserActivationTriggers);

  const size_t max_notifications =
      RenderWidgetHostImpl::ExpectedUserActivationNotificationQueue::kMaxSize;
  const base::TimeDelta timeout = RenderWidgetHostImpl::
      ExpectedUserActivationNotificationQueue::kVerificationTimeout;
  const base::TimeDelta epsilon = base::Milliseconds(10);

  // Queueing more than `kMaxSize` events caps the number of claimable
  // notifications at the maximum.
  for (size_t i = 0; i < max_notifications + 5; ++i) {
    SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  }
  for (size_t i = 0; i < max_notifications; ++i) {
    EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  }
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  // Overflowing the queue evicts the oldest timestamps, preserving the newest
  // ones with their later expiry times.
  for (size_t i = 0; i < max_notifications; ++i) {
    SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  }
  task_environment_.FastForwardBy(timeout / 2);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  task_environment_.FastForwardBy(timeout / 2 + epsilon);
  // All older events have expired; the 2 newer events remain claimable.
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
}

TEST_F(RenderWidgetHostTest, ExpectedUserActivationNotificationHistograms) {
  base::test::ScopedFeatureList scoped_feature_list(
      blink::features::kTrustedUserActivationTriggers);
  base::HistogramTester histogram_tester;

  const size_t max_notifications =
      RenderWidgetHostImpl::ExpectedUserActivationNotificationQueue::kMaxSize;
  const base::TimeDelta timeout = RenderWidgetHostImpl::
      ExpectedUserActivationNotificationQueue::kVerificationTimeout;
  const base::TimeDelta epsilon = base::Milliseconds(10);

  // Basic Add() queue-size and RemoveIfAvailable() result histograms.
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_TRUE(host_->RemoveExpectedUserActivationNotificationIfAvailable());
  EXPECT_FALSE(host_->RemoveExpectedUserActivationNotificationIfAvailable());

  histogram_tester.ExpectBucketCount(
      "Event.UserActivation.Verification.QueueSize", 0, 1);
  histogram_tester.ExpectBucketCount(
      "Event.UserActivation.Verification.QueueSize", 1, 1);
  histogram_tester.ExpectTotalCount(
      "Event.UserActivation.Verification.QueueSize", 2);
  histogram_tester.ExpectBucketCount("Event.UserActivation.Verification.Result",
                                     true, 2);
  histogram_tester.ExpectBucketCount("Event.UserActivation.Verification.Result",
                                     false, 1);

  // Expired entries are pruned at Add() before recording the queue size, so
  // adding after all entries expire records 0 rather than `kMaxSize`.
  for (size_t i = 0; i < max_notifications; ++i) {
    SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  }
  task_environment_.FastForwardBy(timeout + epsilon);
  SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  histogram_tester.ExpectBucketCount(
      "Event.UserActivation.Verification.QueueSize", 0, 3);
  histogram_tester.ExpectBucketCount(
      "Event.UserActivation.Verification.QueueSize", max_notifications, 0);

  // Adding when the queue is full of unexpired entries records `kMaxSize`,
  // indicating eviction of an unexpired entry.
  for (size_t i = 0; i < max_notifications; ++i) {
    SimulateMouseEvent(blink::WebInputEvent::Type::kMouseDown);
  }
  histogram_tester.ExpectBucketCount(
      "Event.UserActivation.Verification.QueueSize", max_notifications, 1);
}

TEST_F(RenderWidgetHostTest, UpdateTooltipFromKeyboardFeatureGate) {
  const gfx::Rect bounds(10, 20, 30, 40);

  // Disabled by default: requests are ignored.
  host_->UpdateTooltipFromKeyboard(u"tooltip", base::i18n::LEFT_TO_RIGHT,
                                   bounds);
  host_->ClearKeyboardTriggeredTooltip();
  EXPECT_EQ(0, view_->keyboard_tooltip_update_count());
  EXPECT_EQ(0, view_->keyboard_tooltip_clear_count());

  // Enabled via kKeyboardAccessibleTooltip feature flag.
  {
    base::test::ScopedFeatureList scoped_feature_list(
        features::kKeyboardAccessibleTooltip);
    host_->UpdateTooltipFromKeyboard(u"tooltip", base::i18n::LEFT_TO_RIGHT,
                                     bounds);
    host_->ClearKeyboardTriggeredTooltip();
    EXPECT_EQ(1, view_->keyboard_tooltip_update_count());
    EXPECT_EQ(1, view_->keyboard_tooltip_clear_count());
    EXPECT_EQ(bounds, view_->last_keyboard_tooltip_bounds());
  }

  // Enabled via --enable-experimental-web-platform-features switch.
  {
    base::test::ScopedCommandLine scoped_command_line;
    scoped_command_line.GetProcessCommandLine()->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    host_->UpdateTooltipFromKeyboard(u"tooltip", base::i18n::LEFT_TO_RIGHT,
                                     bounds);
    host_->ClearKeyboardTriggeredTooltip();
    EXPECT_EQ(2, view_->keyboard_tooltip_update_count());
    EXPECT_EQ(2, view_->keyboard_tooltip_clear_count());
  }
}

}  // namespace content
