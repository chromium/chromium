// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_OVERLAY_OVERLAY_WINDOW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_OVERLAY_OVERLAY_WINDOW_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "chrome/android/chrome_jni_headers/VideoOverlayActivity_shared_jni.h"
#include "content/public/browser/immersive_playback_options.h"
#include "content/public/browser/overlay_window.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/mojom/mediasession/media_session.mojom.h"
#include "third_party/blink/public/mojom/picture_in_picture/picture_in_picture.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/android/window_android_observer.h"
#include "ui/gfx/geometry/size.h"

namespace cc::slim {
class SurfaceLayer;
}

namespace content {
class VideoPictureInPictureWindowController;
}

namespace thin_webview {
namespace android {
class CompositorView;
}  // namespace android
}  // namespace thin_webview

class OverlayWindowAndroid : public content::VideoOverlayWindow,
                             public ui::WindowAndroidObserver {
 public:
  static OverlayWindowAndroid* FromToken(const base::UnguessableToken& token);
  explicit OverlayWindowAndroid(
      content::VideoPictureInPictureWindowController* controller);
  ~OverlayWindowAndroid() override;
  void DestroyStartedByJava(JNIEnv* env);
  void TogglePlayPause(bool toggleOn);
  void NextTrack();
  void PreviousTrack();
  void NextSlide();
  void PreviousSlide();
  void ToggleMicrophone(bool toggleOn);
  void ToggleCamera(bool toggleOn);
  void HangUp();
  // Keeps `JNIEnv*` to distinguish this JNI entry point (which notifies
  // `AutoPictureInPictureTabHelper`) from `VideoOverlayWindow::Hide()`.
  void Hide(JNIEnv* env);
  void CompositorViewCreated(
      jni_zero::JavaRef<JCompositorView> compositor_view);
  virtual void OnViewSizeChanged(int32_t width, int32_t height);
  void OnBackToTab();
  void OnDismissal();
  void SeekTo(int64_t position_ms);

  // ui::WindowAndroidObserver implementation.
  void OnRootWindowVisibilityChanged(bool visible) override {}
  void OnAttachCompositor() override;
  void OnDetachCompositor() override;
  void OnAnimate(base::TimeTicks frame_begin_time) override {}
  void OnActivityStopped() override;
  void OnActivityStarted() override {}

  // VideoOverlayWindow implementation.
  bool IsActive() const override;
  void Close() override;
  void ShowInactive() override {}
  void Hide() override;
  bool IsVisible() const override;
  gfx::Rect GetBounds() override;
  void UpdateNaturalSize(const gfx::Size& natural_size) override;
  void SetPlaybackState(PlaybackState playback_state) override;
  void SetPlayPauseButtonVisibility(bool is_visible) override;
  void SetSkipAdButtonVisibility(bool is_visible) override {}
  void SetNextTrackButtonVisibility(bool is_visible) override;
  void SetPreviousTrackButtonVisibility(bool is_visible) override;
  void SetMicrophoneMuted(bool muted) override;
  void SetCameraState(bool turned_on) override;
  void SetMediaMuted(bool muted) override {}
  void SetHidePictureInPictureButtonVisibility(bool is_visible) override;
  void SetToggleMicrophoneButtonVisibility(bool is_visible) override;
  void SetToggleCameraButtonVisibility(bool is_visible) override;
  void SetHangUpButtonVisibility(bool is_visible) override;
  void SetNextSlideButtonVisibility(bool is_visible) override;
  void SetPreviousSlideButtonVisibility(bool is_visible) override;
  void SetMediaPosition(const media_session::MediaPosition&) override;
  void SetSourceTitle(const std::u16string& source_title) override {}
  void SetFaviconImages(
      const std::vector<media_session::MediaImage>& images) override {}
  void SetSurfaceId(const viz::SurfaceId& surface_id) override;
  void SetPlaybackControlsVisibility(bool is_visible) override {}
  void SetImmersiveVideoOptions(
      const content::ImmersiveOptions& options) override {}

  virtual void Initialize(JNIEnv* env,
                          jni_zero::JavaRef<JVideoOverlayActivity> self,
                          ui::WindowAndroid* window_android);

  void OnWindowDestroyedJava();
  void UpdateVideoSizeJava(int width, int height);
  void SetPlaybackStateJava(PlaybackState playback_state);
  void CloseJava();
  void UpdateVisibleActionsJava(const std::vector<int>& actions);
  void SetMicrophoneMutedJava(bool muted);
  void SetCameraStateJava(bool turned_on);
  void SetMediaPositionJava(const media_session::MediaPosition& position);
  void SetImmersiveVideoOptionsJava(
      const content::ImmersiveOptions& immersive_options);

 protected:
  // Maybe update visible actions. Returns true if update happened.
  void MaybeUpdateVisibleAction(
      const media_session::mojom::MediaSessionAction& action,
      bool is_visible);
  void CloseInternal();

  bool IsInAutoPictureInPicture() const;

  base::UnguessableToken token_{base::UnguessableToken::Create()};

  jni_zero::ScopedJavaGlobalWeakRef<JVideoOverlayActivity> java_ref_;
  raw_ptr<ui::WindowAndroid> window_android_;
  raw_ptr<thin_webview::android::CompositorView> compositor_view_;
  scoped_refptr<cc::slim::SurfaceLayer> surface_layer_;
  gfx::Rect bounds_;
  gfx::Size video_size_;

  PlaybackState playback_state_ = PlaybackState::kEndOfVideo;
  absl::flat_hash_set<int> visible_actions_;
  std::optional<media_session::MediaPosition> media_position_;

  bool microphone_muted_ = false;
  bool camera_on_ = false;

  std::unique_ptr<base::OneShotTimer> update_action_timer_;

  raw_ptr<content::VideoPictureInPictureWindowController> controller_;

 private:
  void MaybeNotifyVisibleActionsChanged();
  virtual void CreateJavaActivity() = 0;
};

#endif  // CHROME_BROWSER_UI_ANDROID_OVERLAY_OVERLAY_WINDOW_ANDROID_H_
