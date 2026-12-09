// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_ANDROID_SESSION_VIEW_ANDROID_H_
#define CHROME_BROWSER_TTC_ANDROID_SESSION_VIEW_ANDROID_H_

#include <string>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ttc/core/session_view.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/ttc/app/public/error_codes.h"

namespace gfx {
class Point;
}  // namespace gfx

namespace ttc {

class SessionViewDelegate;
class TtcKeyedServiceAndroid;

// Android SessionView. The session UI itself lives in Java, so this forwards
// the session's UI events to the profile's TtcKeyedServiceAndroid bridge,
// which relays them to the Java TtcKeyedService observers. The pointer mark is
// the exception: it is shown directly on the view that holds the contents.
class SessionViewAndroid : public SessionView {
 public:
  explicit SessionViewAndroid(SessionViewDelegate& delegate);
  SessionViewAndroid(const SessionViewAndroid&) = delete;
  SessionViewAndroid& operator=(const SessionViewAndroid&) = delete;
  ~SessionViewAndroid() override;

  // SessionController::Observer:
  void OnSessionLifecycleChanged(SessionLifecycle lifecycle) override;
  void OnError(ErrorCode error) override;
  void OnTranscriptionsUpdated(const std::string& user_transcript,
                               const std::string& model_transcript) override;
  void OnUserAudioLevelUpdate(float audio_level) override;
  void OnMicMutedChanged(bool muted) override;
  void OnSpeakerChanged(Speaker speaker) override;
  void OnPointerLocationsReported(base::span<const gfx::Point> points) override;

 private:
  // Owned by the TtcKeyedService, which outlives the session this view
  // belongs to.
  const raw_ref<TtcKeyedServiceAndroid> bridge_;
};

// Returns where the pointer mark for `point` goes in the view that holds the
// contents, in that view's pixels. `point` is in DIPs from the top left of the
// contents' viewport. The view also covers the top controls, so the offsets
// are those that ui::ViewAndroid::SetAnchorRect() adds: a horizontal one in
// pixels and a vertical one in DIPs. Exposed for testing.
gfx::Point PointerMarkCenterInContainer(const gfx::Point& point,
                                        float dip_scale,
                                        float content_offset_x_px,
                                        float content_offset_y_dip);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_ANDROID_SESSION_VIEW_ANDROID_H_
