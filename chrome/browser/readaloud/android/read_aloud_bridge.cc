// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/readaloud/android/read_aloud_bridge.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/notreached.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/readaloud/read_aloud_service_factory.h"
#include "chrome/browser/readaloud/read_aloud_voice_catalog.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// JNI header generated automatically by JNI Zero.
#include "chrome/browser/readaloud/android/jni_headers/ReadAloudNativeBridge_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace readaloud {

namespace {

// Maps the Mojo playback state onto the integer values of the Java
// PlaybackListener.State @IntDef. The Java values are authoritative here, and
// deliberately do not match the Mojo enum's own numbering.
//
// TODO(b/522838540): Remove this mapping once PlaybackListener.State is
// renumbered to match read_aloud.mojom.PlaybackState. This switch exists only
// to bridge the legacy Android numbering.
int32_t ToJavaPlaybackState(read_aloud::mojom::PlaybackState state) {
  // No `default:` case, so a new mojom state fails to compile here.
  switch (state) {
    case read_aloud::mojom::PlaybackState::kError:
      return 1;  // PlaybackListener.State.ERROR
    case read_aloud::mojom::PlaybackState::kBuffering:
      return 3;  // PlaybackListener.State.BUFFERING
    case read_aloud::mojom::PlaybackState::kPaused:
    case read_aloud::mojom::PlaybackState::kEndOfStream:
      return 4;  // PlaybackListener.State.PAUSED
    case read_aloud::mojom::PlaybackState::kPlaying:
      return 5;  // PlaybackListener.State.PLAYING
    case read_aloud::mojom::PlaybackState::kStopped:
      return 6;  // PlaybackListener.State.STOPPED
    case read_aloud::mojom::PlaybackState::kPlaybackCreation:
      return 7;  // PlaybackListener.State.PLAYBACK_CREATION
  }
  NOTREACHED();
}

// Maps Pitch onto the integer values of Java PlaybackVoice.Pitch @IntDef.
int32_t ToJavaVoicePitch(Pitch pitch) {
  switch (pitch) {
    case Pitch::kNone:
      return 0;
    case Pitch::kLow:
      return 1;
    case Pitch::kMid:
      return 2;
  }
  NOTREACHED();
}

// Maps Tone onto the integer values of Java PlaybackVoice.Tone @IntDef.
int32_t ToJavaVoiceTone(Tone tone) {
  switch (tone) {
    case Tone::kNone:
      return 0;
    case Tone::kBold:
      return 1;
    case Tone::kCalm:
      return 2;
    case Tone::kSteady:
      return 3;
    case Tone::kSmooth:
      return 4;
    case Tone::kRelaxed:
      return 5;
    case Tone::kWarm:
      return 6;
    case Tone::kSerene:
      return 7;
    case Tone::kGentle:
      return 8;
    case Tone::kBright:
      return 9;
    case Tone::kBreezy:
      return 10;
    case Tone::kSoothing:
      return 11;
    case Tone::kPeaceful:
      return 12;
  }
  NOTREACHED();
}

// Maps the integer values of Java PlaybackArgs.PlaybackMode onto
// ReadAloudService::PlaybackMode.
ReadAloudService::PlaybackMode FromJavaPlaybackMode(int mode) {
  switch (mode) {
    case 0:
      return ReadAloudService::PlaybackMode::kUnspecified;
    case 1:
      return ReadAloudService::PlaybackMode::kClassic;
    case 2:
      return ReadAloudService::PlaybackMode::kOverview;
  }
  NOTREACHED();
}

// LINT.IfChange(FromJavaAiPlaybackFeedbackType)
// Maps Java `Feedback.FeedbackType` values onto
// `ReadAloudService::FeedbackType`.
ReadAloudService::FeedbackType FromJavaAiPlaybackFeedbackType(
    int32_t feedback_type) {
  switch (feedback_type) {
    case 0:
      return ReadAloudService::FeedbackType::kNone;
    case 1:
      return ReadAloudService::FeedbackType::kPositive;
    case 2:
      return ReadAloudService::FeedbackType::kNegative;
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/android/modules/readaloud/public/java/src/org/chromium/chrome/modules/readaloud/Feedback.java:FeedbackType)

// LINT.IfChange(FromJavaNegativeFeedbackReason)
// Maps Java `Feedback.NegativeFeedbackReason` values onto
// `ReadAloudService::NegativeFeedbackReason`.
ReadAloudService::NegativeFeedbackReason FromJavaNegativeFeedbackReason(
    int32_t reason) {
  using Reason = ReadAloudService::NegativeFeedbackReason;
  switch (reason) {
    case 0:
      return Reason::kNotFactuallyCorrect;
    case 1:
      return Reason::kBadVoice;
    case 2:
      return Reason::kNotEngaging;
    case 3:
      return Reason::kOffensiveContent;
    case 4:
      return Reason::kTechnicalIssue;
    case 5:
      return Reason::kOther;
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/android/modules/readaloud/public/java/src/org/chromium/chrome/modules/readaloud/Feedback.java:NegativeFeedbackReason)

}  // namespace

ReadAloudBridge::ReadAloudBridge(JNIEnv* env,
                                 const JavaRef<jobject>& j_native_bridge,
                                 ReadAloudService* service)
    : weak_java_native_bridge_(env, j_native_bridge), service_(service) {}

ReadAloudBridge::~ReadAloudBridge() {
  OnNativeDestroyed();
}

// ============================================================================
// ReadAloudService::Delegate (Outbound Callbacks: C++ -> Java)
// ============================================================================

void ReadAloudBridge::OnMetadataAvailable(std::string_view title,
                                          std::string_view publisher) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onMetadataAvailable(
      env, j_bridge, std::string(title), std::string(publisher));
}

void ReadAloudBridge::OnPlaybackProgressUpdated(base::TimeDelta elapsed,
                                                base::TimeDelta duration) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onPlaybackProgressUpdated(
      env, j_bridge, elapsed.InNanoseconds(), duration.InNanoseconds());
}

void ReadAloudBridge::OnPlaybackStateChanged(
    read_aloud::mojom::PlaybackState playback_state) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onPlaybackStateChanged(
      env, j_bridge, ToJavaPlaybackState(playback_state));
}

void ReadAloudBridge::OnVoicesAvailable(base::span<const VoiceInfo> voices) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }

  std::vector<std::string> ids;
  std::vector<std::string> display_names;
  std::vector<std::string> langs;
  std::vector<std::string> regions;
  std::vector<int32_t> pitches;
  std::vector<int32_t> tones;
  ids.reserve(voices.size());
  display_names.reserve(voices.size());
  langs.reserve(voices.size());
  regions.reserve(voices.size());
  pitches.reserve(voices.size());
  tones.reserve(voices.size());
  for (const auto& voice : voices) {
    ids.emplace_back(voice.id);
    display_names.emplace_back(voice.display_name);
    langs.emplace_back(voice.lang);
    regions.emplace_back(voice.region);
    pitches.push_back(ToJavaVoicePitch(voice.pitch));
    tones.push_back(ToJavaVoiceTone(voice.tone));
  }

  Java_ReadAloudNativeBridge_onVoicesAvailable(
      env, j_bridge, ids, display_names, langs, regions, pitches, tones);
}

void ReadAloudBridge::OnWordHighlightUpdated(int absolute_start_index,
                                             int absolute_end_index) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onWordHighlightUpdated(
      env, j_bridge, absolute_start_index, absolute_end_index);
}

void ReadAloudBridge::OnTextChunked(const std::vector<std::u16string>& chunks) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onTextChunked(env, j_bridge, chunks);
}

void ReadAloudBridge::OnHighlightingSupported(bool supported) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onHighlightingSupported(env, j_bridge, supported);
}

void ReadAloudBridge::OnFallbackEngaged() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onFallbackEngaged(env, j_bridge);
}

void ReadAloudBridge::OnPlaybackError(std::string_view error_message) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onPlaybackError(env, j_bridge,
                                             std::string(error_message));
}

void ReadAloudBridge::OnVoicePreviewPlaybackStateChanged(
    std::string_view voice_id,
    read_aloud::mojom::PlaybackState playback_state) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onVoicePreviewPlaybackStateChanged(
      env, j_bridge, std::string(voice_id),
      ToJavaPlaybackState(playback_state));
}

void ReadAloudBridge::OnReadabilityResult(const GURL& url, bool is_readable) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (!j_bridge) {
    return;
  }
  Java_ReadAloudNativeBridge_onReadabilityResult(env, j_bridge, url,
                                                 is_readable);
}

void ReadAloudBridge::OnNativeDestroyed() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_bridge = weak_java_native_bridge_.get(env);
  if (j_bridge) {
    Java_ReadAloudNativeBridge_onNativeDestroyed(env, j_bridge);
  }
  weak_java_native_bridge_.reset();
  service_ = nullptr;
}

// ============================================================================
// JNI Inbound Methods (Java -> C++ Commands)
// ============================================================================

static jni_zero::JniRawPtr<ReadAloudBridge> JNI_ReadAloudNativeBridge_Init(
    JNIEnv* env,
    Profile* profile,
    const JavaRef<jobject>& j_native_bridge) {
  if (!profile) {
    return nullptr;
  }
  ReadAloudService* service = ReadAloudServiceFactory::GetForProfile(profile);
  if (!service) {
    return nullptr;
  }
  auto bridge =
      std::make_unique<ReadAloudBridge>(env, j_native_bridge, service);
  auto* bridge_ptr = bridge.get();
  service->SetDelegate(std::move(bridge));
  return jni_zero::MakeRaw(bridge_ptr);
}

void ReadAloudBridge::InitializeSession(JNIEnv* env,
                                        content::WebContents* web_contents) {
  if (service_) {
    service_->Initialize(web_contents);
  }
}

void ReadAloudBridge::Play(JNIEnv* env, content::WebContents* web_contents) {
  if (service_) {
    service_->Play(web_contents);
  }
}

void ReadAloudBridge::Pause(JNIEnv* env) {
  if (service_) {
    service_->Pause();
  }
}

void ReadAloudBridge::Stop(JNIEnv* env) {
  if (service_) {
    service_->Stop();
  }
}

void ReadAloudBridge::SeekToWord(JNIEnv* env,
                                 int32_t segment_index,
                                 int32_t character_offset) {
  if (service_) {
    service_->SeekToWord(segment_index, character_offset);
  }
}

void ReadAloudBridge::Seek(JNIEnv* env, jlong absolute_time_nanos) {
  if (service_ && absolute_time_nanos >= 0) {
    service_->Seek(base::Nanoseconds(absolute_time_nanos));
  }
}

void ReadAloudBridge::SeekRelative(JNIEnv* env, jlong offset_nanos) {
  if (service_) {
    service_->SeekRelative(base::Nanoseconds(offset_nanos));
  }
}

void ReadAloudBridge::SetPlaybackRate(JNIEnv* env, jfloat rate) {
  if (service_) {
    service_->SetPlaybackRate(rate);
  }
}

void ReadAloudBridge::SetVoice(JNIEnv* env, const std::string& voice_id) {
  if (service_) {
    service_->SetVoice(voice_id);
  }
}

void ReadAloudBridge::SetLanguageCode(JNIEnv* env,
                                      const std::string& language_code) {
  if (service_) {
    service_->SetLanguageCode(language_code);
  }
}

void ReadAloudBridge::PreviewVoice(JNIEnv* env,
                                   const std::string& voice_id,
                                   const std::u16string& preview_text) {
  if (service_) {
    service_->PreviewVoice(voice_id, preview_text);
  }
}

void ReadAloudBridge::PauseVoicePreview(JNIEnv* env) {
  if (service_) {
    service_->PauseVoicePreview();
  }
}

void ReadAloudBridge::StopVoicePreview(JNIEnv* env) {
  if (service_) {
    service_->StopVoicePreview();
  }
}

void ReadAloudBridge::SetPlaybackMode(JNIEnv* env, int32_t mode) {
  if (service_) {
    service_->SetPlaybackMode(FromJavaPlaybackMode(mode));
  }
}

void ReadAloudBridge::SetHighlightingEnabled(JNIEnv* env, jboolean enabled) {
  if (service_) {
    service_->SetHighlightingEnabled(enabled);
  }
}

bool ReadAloudBridge::SendAiPlaybackFeedback(
    JNIEnv* env,
    content::WebContents* web_contents,
    int32_t feedback_type,
    const std::vector<int32_t>& reasons) {
  if (!service_) {
    return false;
  }
  ReadAloudService::NegativeFeedbackReasons service_reasons;
  for (int32_t reason : reasons) {
    service_reasons.Put(FromJavaNegativeFeedbackReason(reason));
  }
  return service_->SendAiPlaybackFeedback(
      web_contents,
      ReadAloudService::AiPlaybackFeedbackSurface::kAndroidReadAloud,
      FromJavaAiPlaybackFeedbackType(feedback_type), service_reasons,
      /*other_text=*/{});
}

void ReadAloudBridge::CheckReadability(JNIEnv* env, const GURL& url) {
  if (service_) {
    service_->CheckReadability(url);
  }
}

void ReadAloudBridge::InitVoices(JNIEnv* env) {
  if (service_) {
    service_->InitVoices();
  }
}

void ReadAloudBridge::Destroy(JNIEnv* env) {
  if (ScopedJavaLocalRef<jobject> j_bridge =
          weak_java_native_bridge_.get(env)) {
    Java_ReadAloudNativeBridge_releaseNativePtr(env, j_bridge);
  }
  weak_java_native_bridge_.reset();
  if (service_) {
    service_->SetDelegate(nullptr);
  }
}

}  // namespace readaloud

DEFINE_JNI(ReadAloudNativeBridge)
