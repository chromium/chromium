// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_SESSION_AUDIO_FOCUS_DELEGATE_ANDROID_H_
#define CONTENT_BROWSER_MEDIA_SESSION_AUDIO_FOCUS_DELEGATE_ANDROID_H_

#include <jni.h>

#include "base/memory/raw_ptr.h"
#include "content/browser/media/session/audio_focus_delegate.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/AudioFocusDelegate_shared_jni.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace media_session {
namespace mojom {
enum class AudioFocusType;
}  // namespace mojom
}  // namespace media_session

namespace content {

// AudioFocusDelegateAndroid handles the audio focus at a system level on
// Android. It is also proxying the JNI calls.
class CONTENT_EXPORT AudioFocusDelegateAndroid : public AudioFocusDelegate,
                                                 public WebContentsObserver {
 public:
  explicit AudioFocusDelegateAndroid(MediaSessionImpl* media_session);

  AudioFocusDelegateAndroid(const AudioFocusDelegateAndroid&) = delete;
  AudioFocusDelegateAndroid& operator=(const AudioFocusDelegateAndroid&) =
      delete;

  ~AudioFocusDelegateAndroid() override;

  void Initialize();

  AudioFocusResult RequestAudioFocus(
      media_session::mojom::AudioFocusType audio_focus_type) override;
  void AbandonAudioFocus() override;
  std::optional<media_session::mojom::AudioFocusType> GetCurrentFocusType()
      const override;
  const base::UnguessableToken& request_id() const override;
  void ReleaseRequestId() override {}

  // Called when the Android system requests the MediaSession to be suspended.
  // Called by Java through JNI.
  void OnSuspend(JNIEnv* env);

  // Called when the Android system requests the MediaSession to be resumed.
  // Called by Java through JNI.
  void OnResume(JNIEnv* env);

  // Called when the Android system requests the MediaSession to start ducking.
  // Called by Java through JNI.
  void OnStartDucking(JNIEnv* env);

  // Called when the Android system requests the MediaSession to stop ducking.
  // Called by Java through JNI.
  void OnStopDucking(JNIEnv* env);

  void MediaSessionInfoChanged(
      const media_session::mojom::MediaSessionInfoPtr& session_info) override;

 protected:
  // WebContentsObserver
  void OnAudioStateChanged(bool is_audible) override;

 private:
  // Weak pointer because |this| is owned by |media_session_|.
  raw_ptr<MediaSessionImpl> media_session_;
  jni_zero::ScopedJavaGlobalRef<JAudioFocusDelegate> j_media_session_delegate_;
  bool is_deferred_gain_pending_ = false;
  // Whether an Android audio focus loss caused the current suspension.
  bool suspended_for_focus_loss_ = false;
};

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_SESSION_AUDIO_FOCUS_DELEGATE_ANDROID_H_
