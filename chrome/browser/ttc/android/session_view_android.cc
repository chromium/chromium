// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/session_view_android.h"

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ttc/android/ttc_keyed_service_android.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "components/actor/core/actor_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ttc/android/jni_headers/TtcPointerMark_jni.h"

namespace ttc {

SessionViewAndroid::SessionViewAndroid(SessionViewDelegate& delegate)
    : SessionView(delegate),
      bridge_(TtcKeyedServiceAndroid::Get(
          CHECK_DEREF(TtcKeyedService::Get(delegate.GetProfile())))) {}

SessionViewAndroid::~SessionViewAndroid() = default;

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

// The mark is not part of the session UI that the Java TtcKeyedService
// observers show in every window. It goes straight to the view that holds the
// contents, where it adds to the marks that are showing.
void SessionViewAndroid::OnPointerLocationsReported(
    base::span<const gfx::Point> points) {
  if (!actor::kActorGetPointerToolShowMark.Get()) {
    return;
  }
  // TODO(crbug.com/594872350): Get the voice-focused contents, which `points`
  // are relative to, from the delegate instead.
  TabListInterface* tab_list =
      TabListInterface::From(delegate().GetBrowserWindowInterface());
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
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
  // These are the same for every point.
  const auto java_window = window->GetJavaObject();
  const float dip_scale = view->GetDipScale();
  const float content_offset_x_px = view->content_offset_x();
  const float content_offset_y_dip = view->content_offset();
  for (const gfx::Point& point : points) {
    const gfx::Point center = PointerMarkCenterInContainer(
        point, dip_scale, content_offset_x_px, content_offset_y_dip);
    Java_TtcPointerMark_show(env, container, java_window, center.x(),
                             center.y());
  }
}

// TODO(crbug.com/594871315): Share this with ui::ViewAndroid::SetAnchorRect(),
// which does the same arithmetic.
gfx::Point PointerMarkCenterInContainer(const gfx::Point& point,
                                        float dip_scale,
                                        float content_offset_x_px,
                                        float content_offset_y_dip) {
  return gfx::ToRoundedPoint(
      gfx::PointF(content_offset_x_px + point.x() * dip_scale,
                  (content_offset_y_dip + point.y()) * dip_scale));
}

}  // namespace ttc

DEFINE_JNI(TtcPointerMark)
