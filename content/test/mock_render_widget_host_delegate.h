// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_TEST_MOCK_RENDER_WIDGET_HOST_DELEGATE_H_
#define CONTENT_TEST_MOCK_RENDER_WIDGET_HOST_DELEGATE_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/browser/renderer_host/visible_time_request_trigger.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/test/stub_render_view_host_delegate_view.h"

namespace content {

class RenderWidgetHostImpl;

class MockRenderWidgetHostDelegate
    : public RenderWidgetHostDelegate,
      public input::RenderWidgetHostInputEventRouter::Delegate {
 public:
  MockRenderWidgetHostDelegate();

  MockRenderWidgetHostDelegate(const MockRenderWidgetHostDelegate&) = delete;
  MockRenderWidgetHostDelegate& operator=(const MockRenderWidgetHostDelegate&) =
      delete;

  ~MockRenderWidgetHostDelegate() override;

  const input::NativeWebKeyboardEvent* last_keyboard_event() const {
    return last_keyboard_event_.get();
  }
  const blink::WebMouseEvent* last_mouse_event() const {
    return last_mouse_event_.get();
  }
  const blink::WebGestureEvent* last_gesture_event() const {
    return last_gesture_event_.get();
  }
  void set_widget_host(RenderWidgetHostImpl* rwh) { rwh_ = rwh; }
  void set_is_fullscreen(bool is_fullscreen) { is_fullscreen_ = is_fullscreen; }
  void set_base_background_color(std::optional<SkColor> color) {
    base_background_color_ = color;
  }
  void set_color_mode(ui::ColorProviderKey::ColorMode mode) {
    color_mode_ = mode;
  }
  void set_focused_widget(RenderWidgetHostImpl* focused_widget) {
    focused_widget_ = focused_widget;
  }
  void set_primary_main_frame_widget(
      std::optional<RenderWidgetHostImpl*> primary_main_frame_widget) {
    primary_main_frame_widget_ = primary_main_frame_widget;
  }
  void set_pre_handle_keyboard_event_result(
      KeyboardEventProcessingResult result) {
    pre_handle_keyboard_event_result_ = result;
  }
  void set_pre_handle_mouse_event_result(bool result) {
    pre_handle_mouse_event_result_ = result;
  }
  void set_pre_handle_gesture_event_result(bool result) {
    pre_handle_gesture_event_result_ = result;
  }
  void set_popup_line_of_death(std::optional<int> line_of_death) {
    popup_line_of_death_ = line_of_death;
  }

  void CreateInputEventRouter();
  void ResetInputEventRouter() { rwh_input_event_router_.reset(); }

  void FlushInkRenderer() { delegated_ink_point_renderer_.FlushForTesting(); }

  // RenderWidgetHostDelegate:
  void ResizeDueToAutoResize(RenderWidgetHostImpl* render_widget_host,
                             const gfx::Size& new_size) override;
  KeyboardEventProcessingResult PreHandleKeyboardEvent(
      const input::NativeWebKeyboardEvent& event) override;
  bool PreHandleMouseEvent(const blink::WebMouseEvent& event) override;
  bool PreHandleGestureEvent(const blink::WebGestureEvent& event) override;
  void ExecuteEditCommand(const std::string& command,
                          const std::optional<std::u16string>& value) override;
  void Undo() override;
  void Redo() override;
  void Cut() override;
  void Copy() override;
  void Paste() override;
  void PasteAndMatchStyle() override;
  void SelectAll() override;
  input::RenderWidgetHostInputEventRouter* GetInputEventRouter() override;
  RenderWidgetHostImpl* GetFocusedRenderWidgetHost(
      RenderWidgetHostImpl* widget_host) override;
  RenderWidgetHostImpl* GetRenderWidgetHostWithPageFocus() override;
  void SendScreenRects() override;
  TextInputManager* GetTextInputManager() override;
  bool IsWidgetForPrimaryMainFrame(
      RenderWidgetHostImpl* render_widget_host) override;
  bool IsFullscreen() override;
  std::optional<SkColor> GetBaseBackgroundColor() override;
  ui::ColorProviderKey::ColorMode GetColorMode() const override;
  RenderViewHostDelegateView* GetDelegateView() override;
  VisibleTimeRequestTrigger& GetVisibleTimeRequestTrigger() override;
  gfx::mojom::DelegatedInkPointRenderer* GetDelegatedInkRenderer(
      ui::Compositor* compositor) override;
  std::optional<int> GetPopupLineOfDeath() override;

  //  RenderWidgetHostInputEventRouter::Delegate
  input::TouchEmulator* GetTouchEmulator(bool create_if_necessary) override;
  void CancelAutoscroll(input::RenderWidgetHostViewInput* view) override;

 private:
  std::unique_ptr<input::NativeWebKeyboardEvent> last_keyboard_event_;
  std::unique_ptr<blink::WebMouseEvent> last_mouse_event_;
  std::unique_ptr<blink::WebGestureEvent> last_gesture_event_;
  raw_ptr<RenderWidgetHostImpl, DanglingUntriaged> rwh_ = nullptr;
  scoped_refptr<input::RenderWidgetHostInputEventRouter>
      rwh_input_event_router_;
  mojo::Remote<gfx::mojom::DelegatedInkPointRenderer>
      delegated_ink_point_renderer_;
  bool is_fullscreen_ = false;
  std::optional<SkColor> base_background_color_;
  ui::ColorProviderKey::ColorMode color_mode_ =
      ui::ColorProviderKey::ColorMode::kLight;
  TextInputManager text_input_manager_;
  raw_ptr<RenderWidgetHostImpl, DanglingUntriaged> focused_widget_ = nullptr;
  std::optional<raw_ptr<RenderWidgetHostImpl>> primary_main_frame_widget_;
  KeyboardEventProcessingResult pre_handle_keyboard_event_result_ =
      KeyboardEventProcessingResult::NOT_HANDLED;
  bool pre_handle_mouse_event_result_ = false;
  bool pre_handle_gesture_event_result_ = false;
  std::optional<int> popup_line_of_death_;
  StubRenderViewHostDelegateView rvh_delegate_view_;
  VisibleTimeRequestTrigger visible_time_request_trigger_;
};

}  // namespace content

#endif  // CONTENT_TEST_MOCK_RENDER_WIDGET_HOST_DELEGATE_H_
