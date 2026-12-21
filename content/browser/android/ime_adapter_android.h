// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_IME_ADAPTER_ANDROID_H_
#define CONTENT_BROWSER_ANDROID_IME_ADAPTER_ANDROID_H_

#include <jni.h>

#include <vector>

#include "base/memory/raw_ptr.h"
#include "content/browser/android/render_widget_host_connector.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/ImeAdapterImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/keyevent_jni_headers/KeyEvent_shared_jni.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"

namespace ui {

namespace mojom {
class TextInputState;
}  // namespace mojom

struct ImeTextSpan;

}  // namespace ui

namespace blink {
namespace mojom {

class FrameWidgetInputHandler;

}  // namespace mojom
}  // namespace blink

namespace content {

class RenderFrameHost;
class RenderWidgetHostImpl;
class RenderWidgetHostViewAndroid;

// This class is in charge of dispatching key events from the java side
// and forward to renderer along with input method results via
// corresponding host view.
class CONTENT_EXPORT ImeAdapterAndroid : public RenderWidgetHostConnector {
 public:
  explicit ImeAdapterAndroid(WebContents* web_contents);
  ~ImeAdapterAndroid() override;

  void Destroy(JNIEnv* env);

  // Called from java -> native
  void Initialize(JNIEnv* env);
  bool SendKeyEvent(JNIEnv* env,
                    jni_zero::JavaRef<JKeyEvent> original_key_event,
                    int type,
                    int modifiers,
                    int64_t time_ms,
                    int key_code,
                    int scan_code,
                    bool is_system_key,
                    int unicode_text);
  void SetComposingText(JNIEnv* env,
                        jni_zero::JavaRef<JImeAdapterImpl> obj,
                        jni_zero::JavaRef<JCharSequence> text,
                        jni_zero::JavaRef<jstring> text_str,
                        int relative_cursor_pos,
                        bool is_text_suggestion_selected);
  void CommitText(JNIEnv* env,
                  jni_zero::JavaRef<JImeAdapterImpl> obj,
                  jni_zero::JavaRef<JCharSequence> text,
                  jni_zero::JavaRef<jstring> text_str,
                  int relative_cursor_pos);
  void ReplaceText(JNIEnv* env,
                   jni_zero::JavaRef<JImeAdapterImpl> obj,
                   int start,
                   int end,
                   jni_zero::JavaRef<JCharSequence> text,
                   jni_zero::JavaRef<jstring> text_str,
                   int relative_cursor_pos);
  void FinishComposingText(JNIEnv* env);
  void SetEditableSelectionOffsets(JNIEnv*, int start, int end);
  void SetComposingRegion(JNIEnv*, int start, int end);
  void DeleteSurroundingText(JNIEnv*, int before, int after);
  void DeleteSurroundingTextInCodePoints(JNIEnv*, int before, int after);
  void RequestCursorUpdate(JNIEnv*, bool immediateRequest, bool monitorRequest);
  bool RequestTextInputStateUpdate(JNIEnv*);
  void HandleStylusWritingGestureAction(JNIEnv*,
                                        const int32_t,
                                        jni_zero::JavaRef<JByteBuffer>);
  void CancelPreviewGesture();

  void OnStylusWritingGestureActionCompleted(
      int,
      blink::mojom::HandwritingGestureResult);

  void SetImeRenderWidgetHost();

  // RendetWidgetHostConnector implementation.
  void UpdateRenderProcessConnection(
      RenderWidgetHostViewAndroid* old_rwhva,
      RenderWidgetHostViewAndroid* new_rhwva) override;

  void UpdateFrameInfo(const gfx::SelectionBound& selection_start,
                       float dip_scale,
                       float content_offset_ypix);
  void OnRenderFrameMetadataChangedAfterActivation(const gfx::SizeF& new_size);

  // Called from native -> java
  void CancelComposition();
  void FocusedNodeChanged(bool is_editable_node,
                          const gfx::Rect& node_bounds_in_screen);
  // Check if stylus writing can be started.
  bool ShouldInitiateStylusWriting();

  void OnEditElementFocusedForStylusWriting(
      const gfx::Rect& focused_edit_bounds,
      const gfx::Rect& caret_bounds);

  bool InsertMediaFromBytes(JNIEnv* env,
                            int render_process_id,
                            int render_frame_id,
                            jni_zero::JavaRef<jbyteArray> bytes,
                            jni_zero::JavaRef<jstring> extension);

  jni_zero::ScopedJavaLocalRef<JImeAdapterImpl> java_ime_adapter_for_testing(
      JNIEnv* env);

  void UpdateState(const ui::mojom::TextInputState& state);
  void UpdateOnTouchDown();

  void AdvanceFocusForIME(JNIEnv*, int32_t);

  jni_zero::ScopedJavaLocalRef<jobjectArray> GetSupportedMimeTypes(JNIEnv*);

  void PerformSpellCheck(JNIEnv* env);

  void AppendAutocorrectUnderlineSpan(JNIEnv* env, int32_t start, int32_t end);

  void ClearAllAutocorrectUnderlineSpans(JNIEnv* env);

 private:
  jni_zero::ScopedJavaLocalRef<JImeAdapterImpl> GetJavaObject(JNIEnv* env);
  RenderWidgetHostImpl* GetFocusedWidget();
  RenderFrameHost* GetFocusedFrame();
  blink::mojom::FrameWidgetInputHandler* GetFocusedFrameWidgetInputHandler();
  std::vector<ui::ImeTextSpan> GetImeTextSpansFromJava(
      JNIEnv* env,
      jni_zero::JavaRef<JImeAdapterImpl> obj,
      jni_zero::JavaRef<JCharSequence> text,
      const std::u16string& text16);

  gfx::SizeF old_viewport_size_;

  // Current RenderWidgetHostView connected to this instance. Can be null.
  raw_ptr<RenderWidgetHostViewAndroid> rwhva_;
  base::WeakPtrFactory<ImeAdapterAndroid> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_IME_ADAPTER_ANDROID_H_
