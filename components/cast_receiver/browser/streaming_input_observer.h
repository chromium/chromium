// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_INPUT_OBSERVER_H_
#define COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_INPUT_OBSERVER_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/process/kill.h"
#include "components/cast_receiver/proto/input_event.pb.h"
#include "components/cast_receiver/proto/keyboard_input_service.pb.h"
#include "components/cast_receiver/proto/mouse_input_service.pb.h"
#include "components/cast_receiver/proto/touch_input_service.pb.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "ui/gfx/geometry/size.h"

namespace content {
class Page;
class RenderFrameHost;
}  // namespace content

namespace blink {
class WebKeyboardEvent;
class WebMouseEvent;
class WebMouseWheelEvent;
class WebTouchEvent;
}  // namespace blink

namespace cast_receiver {

// Observes standard Chromium input events on a WebContents (via
// RenderWidgetHost) as well as synthetic BrowserBack events relayed from the
// streaming page over a WebMessagePort, and translates them to input protos.
class StreamingInputObserver
    : public content::WebContentsObserver,
      public content::RenderWidgetHost::InputEventObserver,
      public content::RenderWidgetHostObserver,
      public blink::WebMessagePort::MessageReceiver {
 public:
  using InputEventCallback =
      base::RepeatingCallback<void(const cast_receiver::InputEvent&)>;

  // |web_contents| must outlive this instance.
  StreamingInputObserver(content::WebContents* web_contents,
                         InputEventCallback callback);
  ~StreamingInputObserver() override;

  StreamingInputObserver(const StreamingInputObserver&) = delete;
  StreamingInputObserver& operator=(const StreamingInputObserver&) = delete;

 private:
  friend class StreamingInputObserverTest;

  // content::WebContentsObserver overrides:
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void DOMContentLoaded(content::RenderFrameHost* render_frame_host) override;
  void PrimaryPageChanged(content::Page& page) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // content::RenderWidgetHost::InputEventObserver overrides:
  void OnInputEvent(const content::RenderWidgetHost& host,
                    const blink::WebInputEvent& event,
                    InputEventSource source) override;

  // content::RenderWidgetHostObserver overrides:
  void RenderWidgetHostDestroyed(
      content::RenderWidgetHost* widget_host) override;

  // blink::WebMessagePort::MessageReceiver overrides:
  bool OnMessage(blink::WebMessagePort::Message message) override;
  void OnPipeError() override;

  // Transfers a WebMessagePort to the primary main frame once its data:
  // document has completed DOMContentLoaded so synthetic BrowserBack events can
  // be relayed to `callback_`.
  void MaybeBindBackPressPort();

  // Helper method to translate mouse events. Returns the translated proto if
  // the event should be handled, or std::nullopt if ignored.
  std::optional<cast_receiver::MouseEvent> HandleMouseEvent(
      const blink::WebMouseEvent& mouse_event,
      const gfx::Size& visible_viewport_size);

  content::RenderWidgetHost* observed_widget_ = nullptr;
  InputEventCallback callback_;
  // Host-side endpoint of the MessagePort transferred to the streaming page to
  // receive synthetic BrowserBack notifications.
  blink::WebMessagePort back_press_port_;

  // Helper method to translate touch events. Returns the translated proto if
  // the event should be handled, or std::nullopt if ignored.
  std::optional<cast_receiver::TouchEvent> HandleTouchEvent(
      const blink::WebTouchEvent& touch_event,
      const gfx::Size& visible_viewport_size);

  // Helper method to translate wheel events. Returns the translated proto if
  // the event should be handled, or std::nullopt if ignored.
  std::optional<cast_receiver::MouseEvent> HandleMouseWheelEvent(
      const blink::WebMouseWheelEvent& wheel_event,
      const gfx::Size& visible_viewport_size);

  // Helper method to translate keyboard events. Returns the translated proto if
  // the event should be handled, or std::nullopt if ignored.
  std::optional<cast_receiver::KeyboardEvent> HandleKeyEvent(
      const blink::WebKeyboardEvent& key_event);
};

}  // namespace cast_receiver

#endif  // COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_INPUT_OBSERVER_H_
