// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/ttc_keyed_service_android.h"

#include <memory>

#include "base/android/jni_string.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/android/session_view_android.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ttc/android/jni_headers/TtcKeyedServiceFactory_jni.h"
#include "chrome/browser/ttc/android/jni_headers/TtcKeyedService_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace ttc {

namespace {
const char kTtcKeyedServiceBridgeKey[] = "ttc_keyed_service_bridge";
}  // namespace

// static
TtcKeyedServiceAndroid& TtcKeyedServiceAndroid::Get(TtcKeyedService& service) {
  auto* bridge = static_cast<TtcKeyedServiceAndroid*>(
      service.GetUserData(kTtcKeyedServiceBridgeKey));
  if (!bridge) {
    service.SetUserData(kTtcKeyedServiceBridgeKey,
                        std::make_unique<TtcKeyedServiceAndroid>(service));
    bridge = static_cast<TtcKeyedServiceAndroid*>(
        service.GetUserData(kTtcKeyedServiceBridgeKey));
  }
  return CHECK_DEREF(bridge);
}

ScopedJavaLocalRef<JTtcKeyedService> JNI_TtcKeyedServiceFactory_GetForProfile(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  // Null when the feature is disabled for this profile.
  TtcKeyedService* service =
      TtcKeyedServiceFactory::GetTtcKeyedService(profile);
  if (!service) {
    return nullptr;
  }
  return TtcKeyedServiceAndroid::Get(*service).GetJavaObject();
}

TtcKeyedServiceAndroid::TtcKeyedServiceAndroid(TtcKeyedService& service)
    : service_(service) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(
      env, TtcKeyedServiceJni::create(env, reinterpret_cast<int64_t>(this)));
  state_changed_subscription_ = service_->RegisterStateChangedCallback(
      base::BindRepeating(&TtcKeyedServiceAndroid::OnServiceStateChanged,
                          base::Unretained(this)));
}

TtcKeyedServiceAndroid::~TtcKeyedServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

ScopedJavaLocalRef<JTtcKeyedService> TtcKeyedServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JTtcKeyedService>(java_obj_);
}

bool TtcKeyedServiceAndroid::IsEnabled() {
  return service_->IsEnabled();
}

bool TtcKeyedServiceAndroid::IsSessionActive() {
  return service_->is_session_active();
}

int32_t TtcKeyedServiceAndroid::GetSessionLifecycle() {
  SessionController* controller = service_->session_controller();
  return static_cast<int32_t>(controller ? controller->GetSessionLifecycle()
                                         : SessionLifecycle::kFinished);
}

void TtcKeyedServiceAndroid::StartSession() {
  if (!service_->IsEnabled() || service_->is_session_active()) {
    return;
  }
  service_->StartSession();
}

void TtcKeyedServiceAndroid::EndSession() {
  service_->EndSession();
}

bool TtcKeyedServiceAndroid::SetMicMuted(bool muted) {
  return service_->SetMicMuted(muted);
}

bool TtcKeyedServiceAndroid::IsMicMuted() {
  return service_->IsMicMuted();
}

int32_t TtcKeyedServiceAndroid::GetSpeaker() {
  return static_cast<int32_t>(service_->GetSpeaker());
}

bool TtcKeyedServiceAndroid::CanSaveDebugTrace() {
  return service_->CanSaveActiveSessionDebugTrace();
}

void TtcKeyedServiceAndroid::SaveDebugTrace() {
  service_->SaveActiveSessionDebugTrace();
}

void TtcKeyedServiceAndroid::OnAudioLevelChanged(float audio_level) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onAudioLevelChanged(env, audio_level);
}

void TtcKeyedServiceAndroid::OnError(ErrorCode error) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onError(env, static_cast<int32_t>(error));
}

void TtcKeyedServiceAndroid::OnTranscriptionsUpdated(
    const std::string& user_transcript,
    const std::string& model_transcript) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onTranscriptionsUpdated(env, user_transcript, model_transcript);
}

void TtcKeyedServiceAndroid::OnMicMutedChanged(bool muted) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onMicMutedChanged(env, muted);
}

void TtcKeyedServiceAndroid::OnSpeakerChanged(Speaker speaker) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onSpeakerChanged(env, static_cast<int32_t>(speaker));
}

void TtcKeyedServiceAndroid::OnVoiceFocusedWindowChanged(
    ui::WindowAndroid& window) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onVoiceFocusedWindowChanged(env, &window);
}

void TtcKeyedServiceAndroid::SetSessionView(SessionViewAndroid* session_view) {
  session_view_ = session_view;
}

void TtcKeyedServiceAndroid::OnServiceStateChanged(ServiceState state) {
  JNIEnv* env = AttachCurrentThread();
  // Sent with the state so that Java knows which window shows the session UI
  // from the start, rather than every window until the first focus report.
  java_obj_->onServiceStateChanged(
      env, static_cast<int32_t>(state),
      session_view_ ? session_view_->GetVoiceFocusedWindow() : nullptr);
}

void TtcKeyedServiceAndroid::OnSessionLifecycleChanged(
    SessionLifecycle lifecycle) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onSessionLifecycleChanged(env, static_cast<int32_t>(lifecycle));
}

}  // namespace ttc

DEFINE_JNI(TtcKeyedService)
DEFINE_JNI(TtcKeyedServiceFactory)
