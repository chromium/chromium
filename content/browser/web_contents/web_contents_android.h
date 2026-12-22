// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_ANDROID_H_
#define CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_ANDROID_H_

#include <jni.h>

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "content/browser/android/render_widget_host_connector.h"
#include "content/browser/navigation_transitions/back_forward_transition_animator.h"
#include "content/browser/renderer_host/navigation_controller_android.h"
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/WebContentsImpl_shared_jni.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom-forward.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/browser_controls_offset_tag_definitions.h"

class GURL;

namespace ui {
struct AXTreeUpdate;
}

namespace content {

class BackForwardTransitionAnimationManagerAndroid;
class WebContents;
class WebContentsImpl;

// Android wrapper around WebContents that provides safer passage from java and
// back to native and provides java with a means of communicating with its
// native counterpart.
class CONTENT_EXPORT WebContentsAndroid {
 public:
  explicit WebContentsAndroid(WebContentsImpl* web_contents);

  WebContentsAndroid(const WebContentsAndroid&) = delete;
  WebContentsAndroid& operator=(const WebContentsAndroid&) = delete;

  ~WebContentsAndroid();

  void Init();

  WebContentsImpl* web_contents() const { return web_contents_; }

  jni_zero::ScopedJavaLocalRef<JWebContentsImpl> GetJavaObject();

  // Ensure that the RenderFrameHost etc are ready to handle JS eval
  // (e.g. recover from a crashed state).
  bool InitializeRenderFrameForJavaScript();

  // Methods called from Java
  void ClearNativeReference();
  jni_zero::ScopedJavaLocalRef<JWindowAndroid> GetTopLevelNativeWindow();
  void SetTopLevelNativeWindow(
      jni_zero::JavaRef<JWindowAndroid> jwindow_android);
  void SetViewAndroidDelegate(
      jni_zero::JavaRef<JViewAndroidDelegate> jview_delegate);
  jni_zero::ScopedJavaLocalRef<JRenderFrameHost> GetMainFrame() const;
  jni_zero::ScopedJavaLocalRef<JRenderFrameHost> GetFocusedFrame() const;
  bool IsFocusedElementEditable();
  jni_zero::ScopedJavaLocalRef<JRenderFrameHost> GetRenderFrameHostFromId(
      int32_t render_process_id,
      int32_t render_frame_id) const;
  jni_zero::ScopedJavaLocalRef<JArray<JRenderFrameHost>> GetAllRenderFrameHosts(
      JNIEnv* env) const;
  jni_zero::ScopedJavaLocalRef<jstring> GetTitle(JNIEnv* env) const;
  jni_zero::ScopedJavaLocalRef<JGURL> GetVisibleURL(JNIEnv* env) const;
  int32_t GetVirtualKeyboardMode() const;

  bool IsLoading() const;
  bool ShouldShowLoadingUI() const;
  bool HasUncommittedNavigationInPrimaryMainFrame() const;

  void DispatchBeforeUnload(bool auto_cancel);

  void Stop();
  void Cut();
  void Copy();
  void Paste();
  void PasteAsPlainText();
  void Replace(JNIEnv* env, jni_zero::JavaRef<jstring> jstr);
  void SelectAll();
  void CollapseSelection();
  int32_t GetBackgroundColor();
  jni_zero::ScopedJavaLocalRef<JGURL> GetLastCommittedURL(JNIEnv* env) const;
  bool IsIncognito();

  void ResumeLoadingCreatedWebContents();

  void SetPrimaryPageImportance(int32_t main_frame_importance,
                                int32_t subframe_importance);
  void SuspendAllMediaPlayers();
  void SetAudioMuted(bool mute);
  bool IsAudioMuted();

  bool FocusLocationBarByDefault();
  bool IsFullscreenForCurrentTab();
  void ExitFullscreen();
  void ScrollFocusedEditableNodeIntoView();
  void SelectAroundCaret(int32_t granularity,
                         bool should_show_handle,
                         bool should_show_context_menu,
                         int32_t startOffset,
                         int32_t endOffset,
                         int32_t surroundingTextLength);
  void AdjustSelectionByCharacterOffset(int32_t start_adjust,
                                        int32_t end_adjust,
                                        bool show_selection_menu);
  void EvaluateJavaScript(JNIEnv* env,
                          jni_zero::JavaRef<jstring> script,
                          jni_zero::JavaRef<JJavaScriptCallback> callback);
  void EvaluateJavaScriptForTests(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> script,
      jni_zero::JavaRef<JJavaScriptCallback> callback);

  void AddMessageToDevToolsConsole(JNIEnv* env,
                                   int32_t level,
                                   jni_zero::JavaRef<jstring> message);

  void PostMessageToMainFrame(JNIEnv* env,
                              jni_zero::JavaRef<JMessagePayload> jmessage,
                              jni_zero::JavaRef<jstring> jsource_origin,
                              jni_zero::JavaRef<jstring> jtarget_origin,
                              jni_zero::JavaRef<JArray<JMessagePort>> jports);

  bool HasAccessedInitialDocument();

  bool HasViewTransitionOptIn();

  // No theme color is represented by SK_ColorTRANSPARENT.
  int32_t GetThemeColor();

  float GetLoadProgress();

  void RequestSmartClipExtract(
      jni_zero::JavaRef<JWebContentsImpl_SmartClipCallback> callback,
      int32_t x,
      int32_t y,
      int32_t width,
      int32_t height);

  void RequestAccessibilitySnapshot(
      jni_zero::JavaRef<JViewStructure> view_structure_root,
      jni_zero::JavaRef<JViewStructureBuilder> view_structure_builder,
      base::OnceClosure&& callback);

  jni_zero::ScopedJavaLocalRef<jstring> GetEncoding(JNIEnv* env) const;

  void Discard(base::OnceClosure&& on_discarded);

  void SetOverscrollRefreshHandler(
      jni_zero::JavaRef<JOverscrollRefreshHandler> overscroll_refresh_handler);

  void SetSpatialNavigationDisabled(bool disabled);

  void SetStylusHandwritingEnabled(bool enabled);

  int DownloadImage(JNIEnv* env,
                    jni_zero::JavaRef<JGURL> url,
                    bool is_fav_icon,
                    int32_t max_bitmap_size,
                    bool bypass_cache,
                    jni_zero::JavaRef<JImageDownloadCallback> jcallback);
  void SetHasPersistentVideo(bool value);
  bool HasActiveEffectivelyFullscreenVideo();
  bool IsPictureInPictureAllowedForFullscreenVideo();

  // Qualified to avoid colliding with org.chromium.gfx.mojom.Rect.
  jni_zero::ScopedJavaLocalRef<::JNI::android::graphics::JRect>
  GetFullscreenVideoSize(JNIEnv* env);
  void SetSize(int32_t width, int32_t height);
  int GetWidth();
  int GetHeight();
  bool IsBeingCaptured();

  jni_zero::ScopedJavaLocalRef<JEventForwarder> GetOrCreateEventForwarder();

  void SendOrientationChangeEvent(int32_t orientation);

  void OnScaleFactorChanged();
  void SetFocus(bool focused);
  void ClearFocusedElement();
  bool IsBeingDestroyed();

  void SetDisplayCutoutSafeArea(int top, int left, int bottom, int right);

  void NotifyRendererPreferenceUpdate();

  void NotifyBrowserControlsHeightChanged();

  bool NeedToFireBeforeUnloadOrUnloadEvents();
  bool NeedToFireBeforeUnload();

  jni_zero::ScopedJavaLocalRef<JRenderWidgetHostViewImpl>
  GetRenderWidgetHostView();

  int32_t GetVisibility();

  void UpdateWebContentsVisibility(int32_t visibility);

  void UpdateOffsetTagDefinitions(
      JNIEnv* env,
      jni_zero::JavaRef<JBrowserControlsOffsetTagDefinitions>
          joffset_tag_definitions);

  RenderWidgetHostViewAndroid* GetRenderWidgetHostViewAndroid();

  class DestructionObserver : public base::CheckedObserver {
   public:
    // Invoked when the Java reference to the WebContents is being destroyed.
    virtual void WebContentsAndroidDestroyed(
        WebContentsAndroid* web_contents_android) = 0;
  };

  void AddDestructionObserver(DestructionObserver* observer);
  void RemoveDestructionObserver(DestructionObserver* observer);

  BackForwardTransitionAnimationManagerAndroid*
  GetBackForwardTransitionAnimationManager();

  void CaptureContentAsBitmapForTesting(
      jni_zero::JavaRef<JCallback<JBitmap>> jcallback);
  void OnFinishGetContentBitmapForTesting(
      jni_zero::JavaRef<JCallback<JBitmap>> callback,
      gfx::Image snapshot);

  void SetLongPressLinkSelectText(bool enabled);

  void SetCanAcceptLoadDrops(bool enabled);

  bool GetCanAcceptLoadDropsForTesting();

  void SetSupportsForwardTransitionAnimation(bool enabled);

  bool HasOpener();

  int32_t GetOriginalWindowOpenDisposition();

  void UpdateWindowControlsOverlay(int32_t left,
                                   int32_t top,
                                   int32_t right,
                                   int32_t bottom);

  void SetSupportsDraggableRegions(bool supports_draggable_regions);

  // Adds a crash report, like DumpWithoutCrashing(), including the Java stack
  // trace from which `web_contents` was created. This is meant to help debug
  // cases where BrowserContext is destroyed before its WebContents.
  static void ReportDanglingPtrToBrowserContext(JNIEnv* env,
                                                WebContents* web_contents);

  jni_zero::ScopedJavaLocalRef<JWebContents>
  GetDocumentPictureInPictureOpener();

 private:
  void OnFinishDownloadImage(jni_zero::JavaRef<JImageDownloadCallback> callback,
                             int id,
                             int http_status_code,
                             const GURL& url,
                             const std::vector<SkBitmap>& bitmaps,
                             const std::vector<gfx::Size>& sizes);
  void SelectAroundCaretAck(int startOffset,
                            int endOffset,
                            int surroundingTextLength,
                            blink::mojom::SelectAroundCaretResultPtr result);
  // Walks over the AXTreeUpdate and creates a light weight snapshot.
  void AXTreeSnapshotCallback(
      jni_zero::JavaRef<JViewStructure> view_structure_root,
      jni_zero::JavaRef<JViewStructureBuilder> view_structure_builder,
      base::OnceClosure&& callback,
      ui::AXTreeUpdate& result);

  raw_ptr<WebContentsImpl> web_contents_;

  NavigationControllerAndroid navigation_controller_;

  // ID of the Java WebContentsImpl, used to look it up without a global ref.
  int64_t java_peer_id_;

  base::ObserverList<DestructionObserver> destruction_observers_;

  class BrowserControlsOffsetTagMediator : public RenderWidgetHostConnector {
   public:
    explicit BrowserControlsOffsetTagMediator(WebContents* web_contents);
    ~BrowserControlsOffsetTagMediator() override;

    void SetOffsetTagDefinitions(const ui::BrowserControlsOffsetTagDefinitions&
                                     new_offset_tag_definitions);

    void UpdateRenderProcessConnection(
        RenderWidgetHostViewAndroid* old_rwhva,
        RenderWidgetHostViewAndroid* new_rhwva) override;

   private:
    raw_ptr<RenderWidgetHostViewAndroid> rwhva_ = nullptr;
    ui::BrowserControlsOffsetTagDefinitions offset_tag_definitions_;
  };

  raw_ptr<BrowserControlsOffsetTagMediator> offset_tag_mediator_ = nullptr;

  base::WeakPtrFactory<WebContentsAndroid> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_WEB_CONTENTS_WEB_CONTENTS_ANDROID_H_
