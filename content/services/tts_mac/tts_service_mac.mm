// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "content/services/tts_mac/tts_service_mac.h"

#import <AVFAudio/AVFAudio.h>
#import <Foundation/Foundation.h>
#include <objc/runtime.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/checked_math.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"

namespace {

const void* const kUtteranceGenerationKey = &kUtteranceGenerationKey;

struct SpeechUtteranceResult {
  AVSpeechUtterance* __strong utterance = nil;
  size_t utf16_length = 0;
};

SpeechUtteranceResult MakeSpeechUtterance(uint64_t generation,
                                          const std::string& text) {
  NSString* ns_text = base::SysUTF8ToNSString(text);
  if (!ns_text) {
    return {};
  }
  AVSpeechUtterance* utterance =
      [AVSpeechUtterance speechUtteranceWithString:ns_text];
  if (!utterance) {
    return {};
  }
  objc_setAssociatedObject(utterance, kUtteranceGenerationKey, @(generation),
                           OBJC_ASSOCIATION_RETAIN);
  return {utterance, static_cast<size_t>(ns_text.length)};
}

uint64_t GetSpeechUtteranceGeneration(AVSpeechUtterance* utterance) {
  NSNumber* identifier = base::apple::ObjCCast<NSNumber>(
      objc_getAssociatedObject(utterance, kUtteranceGenerationKey));
  return identifier ? identifier.unsignedLongLongValue : 0;
}

}  // namespace

@interface ChromeTtsServiceDelegate : NSObject <AVSpeechSynthesizerDelegate>
- (instancetype)initWithService:(base::WeakPtr<content::TtsServiceMac>)service
                     taskRunner:
                         (scoped_refptr<base::SequencedTaskRunner>)taskRunner;
@end

namespace content {

struct TtsServiceMac::ObjCStorage {
  AVSpeechSynthesizer* __strong speech_synthesizer;
  ChromeTtsServiceDelegate* __strong synthesizer_delegate;
};

// static
float TtsServiceMac::MapWebSpeechRateToAVSpeechRate(double web_rate) {
  if (!std::isfinite(web_rate)) {
    return AVSpeechUtteranceDefaultSpeechRate;
  }
  constexpr double kWebSpeechDefault = 1.0;
  constexpr double kWebSpeechMaxSupported = 4.0;
  const float rate =
      static_cast<float>(std::clamp(web_rate, 0.0, kWebSpeechMaxSupported));
  float av_rate = AVSpeechUtteranceDefaultSpeechRate;
  if (rate < 1.0f) {
    av_rate = rate * AVSpeechUtteranceDefaultSpeechRate;
  } else {
    const float av_speech_rate_headroom =
        AVSpeechUtteranceMaximumSpeechRate - AVSpeechUtteranceDefaultSpeechRate;
    const float capped_excess = rate - static_cast<float>(kWebSpeechDefault);
    const float headroom_proportion =
        capped_excess /
        static_cast<float>(kWebSpeechMaxSupported - kWebSpeechDefault);
    av_rate = AVSpeechUtteranceDefaultSpeechRate +
              headroom_proportion * av_speech_rate_headroom;
  }
  return std::clamp(av_rate, AVSpeechUtteranceMinimumSpeechRate,
                    AVSpeechUtteranceMaximumSpeechRate);
}

// static
float TtsServiceMac::MapWebSpeechPitchToAVSpeechPitch(double web_pitch) {
  if (!std::isfinite(web_pitch)) {
    return 1.0f;
  }
  return static_cast<float>(std::clamp(web_pitch, 0.5, 2.0));
}

// static
float TtsServiceMac::MapWebSpeechVolumeToAVSpeechVolume(double web_volume) {
  if (!std::isfinite(web_volume)) {
    return 1.0f;
  }
  return static_cast<float>(std::clamp(web_volume, 0.0, 1.0));
}

TtsServiceMac::TtsServiceMac(
    mojo::PendingReceiver<tts_mac::mojom::TtsService> receiver)
    : objc_storage_(std::make_unique<ObjCStorage>()),
      receiver_(this, std::move(receiver)) {
  objc_storage_->speech_synthesizer = [[AVSpeechSynthesizer alloc] init];
  objc_storage_->synthesizer_delegate = [[ChromeTtsServiceDelegate alloc]
      initWithService:weak_factory_.GetWeakPtr()
           taskRunner:base::SequencedTaskRunner::GetCurrentDefault()];
  objc_storage_->speech_synthesizer.delegate =
      objc_storage_->synthesizer_delegate;
}

TtsServiceMac::~TtsServiceMac() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  active_generation_ = 0;
  active_utf16_length_ = 0;
  weak_factory_.InvalidateWeakPtrs();
  objc_storage_->speech_synthesizer.delegate = nil;
  [objc_storage_->speech_synthesizer
      stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
}

void TtsServiceMac::Speak(
    tts_mac::mojom::TtsUtteranceRequestPtr utterance,
    mojo::PendingRemote<tts_mac::mojom::TtsEventObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(utterance);

  Stop();
  observer_.Bind(std::move(observer));
  // `base::Unretained(this)` is safe because `this` owns `observer_`.
  observer_.set_disconnect_handler(
      base::BindOnce(&TtsServiceMac::Stop, base::Unretained(this)));

  const uint64_t generation = next_generation_++;
  SpeechUtteranceResult created =
      MakeSpeechUtterance(generation, utterance->text);
  if (!created.utterance) {
    observer_->OnError();
    observer_.reset();
    return;
  }

  active_generation_ = generation;
  active_utf16_length_ = created.utf16_length;

  AVSpeechUtterance* speech_utterance = created.utterance;
  if (!utterance->native_voice_identifier.empty()) {
    if (NSString* voice_id =
            base::SysUTF8ToNSString(utterance->native_voice_identifier)) {
      speech_utterance.voice =
          [AVSpeechSynthesisVoice voiceWithIdentifier:voice_id];
    }
  }
  if (std::isfinite(utterance->rate) && utterance->rate >= 0.0) {
    speech_utterance.rate = MapWebSpeechRateToAVSpeechRate(utterance->rate);
  }
  if (std::isfinite(utterance->pitch) && utterance->pitch >= 0.0) {
    speech_utterance.pitchMultiplier =
        MapWebSpeechPitchToAVSpeechPitch(utterance->pitch);
  }
  if (std::isfinite(utterance->volume) && utterance->volume >= 0.0) {
    speech_utterance.volume =
        MapWebSpeechVolumeToAVSpeechVolume(utterance->volume);
  }

  [objc_storage_->speech_synthesizer speakUtterance:speech_utterance];
}

void TtsServiceMac::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observer_.reset();
  active_generation_ = 0;
  active_utf16_length_ = 0;
  started_ = false;
  paused_ = false;
  [objc_storage_->speech_synthesizer
      stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
}

void TtsServiceMac::Pause() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active_generation_ != 0) {
    paused_ = true;
    [objc_storage_->speech_synthesizer
        pauseSpeakingAtBoundary:AVSpeechBoundaryImmediate];
  }
}

void TtsServiceMac::Resume() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active_generation_ != 0) {
    paused_ = false;
    [objc_storage_->speech_synthesizer continueSpeaking];
  }
}

void TtsServiceMac::OnDidStart(uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation == 0 || generation != active_generation_ || started_) {
    return;
  }
  started_ = true;
  // A pause requested before the synthesizer has started speaking may not
  // take effect, so it is requested again here.
  if (paused_) {
    [objc_storage_->speech_synthesizer
        pauseSpeakingAtBoundary:AVSpeechBoundaryImmediate];
  }
  if (observer_.is_bound()) {
    observer_->OnStarted();
  }
}

void TtsServiceMac::OnDidFinish(uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation == 0 || generation != active_generation_) {
    return;
  }
  active_generation_ = 0;
  active_utf16_length_ = 0;
  started_ = false;
  paused_ = false;
  if (observer_.is_bound()) {
    observer_->OnFinished();
    observer_.reset();
  }
}

void TtsServiceMac::OnDidCancel(uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation == 0 || generation != active_generation_) {
    return;
  }
  active_generation_ = 0;
  active_utf16_length_ = 0;
  started_ = false;
  paused_ = false;
  if (observer_.is_bound()) {
    observer_->OnError();
    observer_.reset();
  }
}

void TtsServiceMac::OnWillSpeakRange(uint64_t generation,
                                     size_t char_index,
                                     size_t char_length) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (generation == 0 || generation != active_generation_ ||
      !observer_.is_bound()) {
    return;
  }
  const base::CheckedNumeric<size_t> end_index =
      base::CheckAdd(char_index, char_length);
  if (char_length == 0 || !end_index.Cast<int>().IsValid() ||
      end_index.ValueOrDie() > active_utf16_length_) {
    return;
  }
  observer_->OnWordBoundary(static_cast<uint32_t>(char_index),
                            static_cast<uint32_t>(char_length));
}

}  // namespace content

@implementation ChromeTtsServiceDelegate {
  base::WeakPtr<content::TtsServiceMac> _service;
  scoped_refptr<base::SequencedTaskRunner> _taskRunner;
}

- (instancetype)initWithService:(base::WeakPtr<content::TtsServiceMac>)service
                     taskRunner:
                         (scoped_refptr<base::SequencedTaskRunner>)taskRunner {
  if ((self = [super init])) {
    _service = std::move(service);
    _taskRunner = std::move(taskRunner);
  }
  return self;
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer
    didStartSpeechUtterance:(AVSpeechUtterance*)utterance {
  const uint64_t generation = GetSpeechUtteranceGeneration(utterance);
  _taskRunner->PostTask(
      FROM_HERE, base::BindOnce(&content::TtsServiceMac::OnDidStart, _service,
                                generation));
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer
    didFinishSpeechUtterance:(AVSpeechUtterance*)utterance {
  const uint64_t generation = GetSpeechUtteranceGeneration(utterance);
  _taskRunner->PostTask(
      FROM_HERE, base::BindOnce(&content::TtsServiceMac::OnDidFinish, _service,
                                generation));
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer
    didCancelSpeechUtterance:(AVSpeechUtterance*)utterance {
  const uint64_t generation = GetSpeechUtteranceGeneration(utterance);
  _taskRunner->PostTask(
      FROM_HERE, base::BindOnce(&content::TtsServiceMac::OnDidCancel, _service,
                                generation));
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer
    willSpeakRangeOfSpeechString:(NSRange)characterRange
                       utterance:(AVSpeechUtterance*)utterance {
  const uint64_t generation = GetSpeechUtteranceGeneration(utterance);
  _taskRunner->PostTask(
      FROM_HERE,
      base::BindOnce(&content::TtsServiceMac::OnWillSpeakRange, _service,
                     generation, static_cast<size_t>(characterRange.location),
                     static_cast<size_t>(characterRange.length)));
}

@end
