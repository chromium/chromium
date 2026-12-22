// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/browser/android/flinging_controller_bridge.h"

#include <cstdint>

#include "base/android/jni_string.h"
#include "base/time/time.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/media_router/browser/android/jni_headers/FlingingControllerBridge_jni.h"
#include "components/media_router/browser/android/jni_headers/MediaStatusBridge_jni.h"

namespace media_router {

// From Android MediaStatus documentation.
// https://developers.google.com/android/reference/com/google/android/gms/cast/MediaStatus.html
const int PLAYER_STATE_UNKOWN = 0;
const int PLAYER_STATE_IDLE = 1;
const int PLAYER_STATE_PLAYING = 2;
const int PLAYER_STATE_PAUSED = 3;
const int PLAYER_STATE_BUFFERING = 4;
const int IDLE_REASON_FINISHED = 1;

FlingingControllerBridge::FlingingControllerBridge(
    jni_zero::JavaRef<JFlingingControllerBridge> controller)
    : j_flinging_controller_bridge_(controller) {}

FlingingControllerBridge::~FlingingControllerBridge() {
  if (observer_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    j_flinging_controller_bridge_->clearNativeFlingingController(env);
  }
}

void FlingingControllerBridge::Play() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->play(env);
}

void FlingingControllerBridge::Pause() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->pause(env);
}

void FlingingControllerBridge::SetMute(bool mute) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->setMute(env, mute);
}

void FlingingControllerBridge::SetVolume(float volume) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->setVolume(env, volume);
}

void FlingingControllerBridge::Seek(base::TimeDelta time) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->seek(env, time.InMilliseconds());
}

media::MediaController* FlingingControllerBridge::GetMediaController() {
  return this;
}

void FlingingControllerBridge::AddMediaStatusObserver(
    media::MediaStatusObserver* observer) {
  DCHECK(!observer_);
  observer_ = observer;

  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->addNativeFlingingController(
      env, jni_zero::MakeRaw(this));
}

void FlingingControllerBridge::RemoveMediaStatusObserver(
    media::MediaStatusObserver* observer) {
  DCHECK_EQ(observer_, observer);
  observer_ = nullptr;

  JNIEnv* env = jni_zero::AttachCurrentThread();
  j_flinging_controller_bridge_->clearNativeFlingingController(env);
}

void FlingingControllerBridge::OnMediaStatusUpdated(
    JNIEnv* env,
    jni_zero::JavaRef<JMediaStatusBridge> j_status) {
  if (!observer_) {
    return;
  }

  media::MediaStatus status;

  int player_state = j_status->playerState(env);

  switch (player_state) {
    case PLAYER_STATE_UNKOWN:
      status.state = media::MediaStatus::State::kUnknown;
      break;
    case PLAYER_STATE_PLAYING:
      status.state = media::MediaStatus::State::kPlaying;
      break;
    case PLAYER_STATE_PAUSED:
      status.state = media::MediaStatus::State::kPaused;
      break;
    case PLAYER_STATE_BUFFERING:
      status.state = media::MediaStatus::State::kBuffering;
      break;
    case PLAYER_STATE_IDLE:
      status.state = media::MediaStatus::State::kStopped;
      int idle_reason = j_status->idleReason(env);
      status.reached_end_of_stream = (idle_reason == IDLE_REASON_FINISHED);
      break;
  }

  status.title =
      base::android::ConvertJavaStringToUTF8(env, j_status->title(env));
  status.can_play_pause = j_status->canPlayPause(env);
  status.can_mute = j_status->canMute(env);
  status.can_set_volume = j_status->canSetVolume(env);
  status.can_seek = j_status->canSeek(env);
  status.is_muted = j_status->isMuted(env);
  status.volume = j_status->volume(env);
  status.duration = base::Milliseconds(j_status->duration(env));
  status.current_time = base::Milliseconds(j_status->currentTime(env));

  observer_->OnMediaStatusUpdated(status);
}

base::TimeDelta FlingingControllerBridge::GetApproximateCurrentTime() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  int64_t time_in_ms =
      j_flinging_controller_bridge_->getApproximateCurrentTime(env);

  return base::Milliseconds(time_in_ms);
}

}  // namespace media_router

DEFINE_JNI(FlingingControllerBridge)
DEFINE_JNI(MediaStatusBridge)
