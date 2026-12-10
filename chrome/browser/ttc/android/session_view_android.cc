// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/session_view_android.h"

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/android/ttc_keyed_service_android.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ttc/android/jni_headers/TtcPointerMark_jni.h"

namespace ttc {

SessionViewAndroid::SessionViewAndroid(SessionViewDelegate& delegate)
    : SessionView(delegate),
      bridge_(TtcKeyedServiceAndroid::Get(
          CHECK_DEREF(TtcKeyedService::Get(delegate.GetProfile())))) {
  bridge_->SetSessionView(this);
}

SessionViewAndroid::~SessionViewAndroid() {
  bridge_->SetSessionView(nullptr);
}

// TODO(danielmendz): We should probably change this and OnMicMutedChanged() to
// not override but instead react to the OnUiStateChanged event and forward
// that UiState to the bridge.
void SessionViewAndroid::OnSessionLifecycleChanged(SessionLifecycle lifecycle) {
  SessionView::OnSessionLifecycleChanged(lifecycle);
  bridge_->OnSessionLifecycleChanged(lifecycle);
}

void SessionViewAndroid::OnError(ErrorCode error) {
  bridge_->OnError(error);
}

void SessionViewAndroid::OnTranscriptionsUpdated(
    const std::string& user_transcript,
    const std::string& model_transcript) {
  bridge_->OnTranscriptionsUpdated(user_transcript, model_transcript);
}

void SessionViewAndroid::OnUserAudioLevelUpdate(float audio_level) {
  bridge_->OnAudioLevelChanged(audio_level);
}

void SessionViewAndroid::OnMicMutedChanged(bool muted) {
  SessionView::OnMicMutedChanged(muted);
  bridge_->OnMicMutedChanged(muted);
}

// Not part of the UiState, so forwarded as is.
void SessionViewAndroid::OnSpeakerChanged(Speaker speaker) {
  bridge_->OnSpeakerChanged(speaker);
}

void SessionViewAndroid::OnVoiceFocusChanged() {
  // Not reporting a window that doesn't host the session UI keeps the UI in
  // the last tabbed window, as desktop's OverlayController does.
  if (ui::WindowAndroid* window = GetVoiceFocusedWindow()) {
    bridge_->OnVoiceFocusedWindowChanged(*window);
  }
}

ui::WindowAndroid* SessionViewAndroid::GetVoiceFocusedWindow() {
  BrowserWindowInterface* browser = delegate().GetBrowserWindowInterface();
  // TODO(b/594443282): Remove the type check once voice focus ignores these
  // windows.
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return nullptr;
  }
  ui::BaseWindow* window = browser->GetWindow();
  return window ? window->GetNativeWindow() : nullptr;
}

// The mark is not part of the session UI that the Java TtcKeyedService
// observers show. It goes straight to the view that holds the contents, where
// it adds to the marks that are showing.
void SessionViewAndroid::OnPointerLocationsReported(
    base::span<const gfx::Point> points) {
  // `points` are relative to these contents.
  content::WebContents* contents = delegate().GetVoiceFocusedWebContents();
  ui::WindowAndroid* window =
      contents ? contents->GetTopLevelNativeWindow() : nullptr;
  if (!window) {
    return;
  }
  ui::ViewAndroid* view = contents->GetNativeView();
  const base::android::ScopedJavaLocalRef<jobject> container =
      view->GetContainerView();
  if (!container) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  const auto java_window = window->GetJavaObject();
  for (const gfx::Point& point : points) {
    // `point` is in DIPs from the top left of the contents' viewport.
    const gfx::Point center =
        gfx::ToRoundedPoint(view->ViewportDipToContainerPx(gfx::PointF(point)));
    Java_TtcPointerMark_show(env, container, java_window, center.x(),
                             center.y());
  }
}

}  // namespace ttc

DEFINE_JNI(TtcPointerMark)
