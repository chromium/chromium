// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/soda_speech_source.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/speech/speech_recognition_service.h"
#include "chrome/browser/ttc/core/speech/soda_speech_installer.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "media/mojo/mojom/speech_recognition_result.h"

#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"
#endif

namespace ttc {

namespace {

speech::SpeechRecognitionService* GetSpeechRecognitionService(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
  return SpeechRecognitionServiceFactory::GetForProfile(profile);
#elif BUILDFLAG(IS_CHROMEOS)
  return CrosSpeechRecognitionServiceFactory::GetForProfile(profile);
#else
  return nullptr;
#endif
}

SodaSpeechSource::SpeechRecognitionContextBinder CreateProfileContextBinder(
    Profile& profile) {
  if (!GetSpeechRecognitionService(&profile)) {
    return {};
  }
  return base::BindRepeating(
      [](base::WeakPtr<Profile> weak_profile,
         mojo::PendingReceiver<media::mojom::SpeechRecognitionContext>
             receiver) {
        if (!weak_profile) {
          return;
        }
        if (speech::SpeechRecognitionService* service =
                GetSpeechRecognitionService(weak_profile.get())) {
          service->BindSpeechRecognitionContext(std::move(receiver));
        }
      },
      profile.GetWeakPtr());
}

}  // namespace

SodaSpeechSource::SodaSpeechSource(Profile& profile)
    : SodaSpeechSource(&profile,
                       /*requires_profile_readiness=*/true,
                       CreateProfileContextBinder(profile)) {}

// static
std::unique_ptr<SodaSpeechSource> SodaSpeechSource::CreateForTesting(
    SpeechRecognitionContextBinder context_binder) {
  CHECK_IS_TEST();
  CHECK(context_binder);
  return base::WrapUnique(new SodaSpeechSource(
      /*profile=*/nullptr,
      /*requires_profile_readiness=*/false, std::move(context_binder)));
}

// static
std::unique_ptr<SodaSpeechSource> SodaSpeechSource::CreateForTesting(
    Profile& profile,
    SpeechRecognitionContextBinder context_binder) {
  CHECK_IS_TEST();
  CHECK(context_binder);
  return base::WrapUnique(new SodaSpeechSource(
      &profile,
      /*requires_profile_readiness=*/true, std::move(context_binder)));
}

SodaSpeechSource::SodaSpeechSource(
    Profile* profile,
    bool requires_profile_readiness,
    SpeechRecognitionContextBinder context_binder)
    : weak_profile_(profile ? profile->GetWeakPtr() : nullptr),
      requires_profile_readiness_(requires_profile_readiness),
      context_binder_(std::move(context_binder)) {}

SodaSpeechSource::~SodaSpeechSource() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
}

void SodaSpeechSource::Start(std::string_view locale,
                             HypothesisCallback on_hypothesis,
                             SegmentResetCallback /*on_segment_reset*/,
                             UnavailableCallback on_unavailable) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!is_started_);
  CHECK(!context_remote_.is_bound());
  CHECK(!locale.empty());
  CHECK(on_hypothesis);
  CHECK(on_unavailable);

  // SODA does not emit separate segment resets; empty finals handle retraction.
  is_started_ = true;
  locale_ = std::string(locale);
  on_hypothesis_ = std::move(on_hypothesis);
  on_unavailable_ = std::move(on_unavailable);
  dropped_audio_before_bind_ = base::TimeDelta();

  if (!context_binder_) {
    PostUnavailable();
    return;
  }

  if (requires_profile_readiness_) {
    if (!weak_profile_ || !PrecacheSodaForTtc(locale_)) {
      PostUnavailable();
      return;
    }
    if (!IsTtcSodaReadyForLanguage(locale_)) {
      soda_installer_observation_.Observe(
          &CHECK_DEREF(speech::SodaInstaller::GetInstance()));
      return;
    }
  } else {
    CHECK_IS_TEST();
  }

  BindContextAndRecognizer();
}

void SodaSpeechSource::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_factory_.InvalidateWeakPtrs();
  is_started_ = false;
  locale_.clear();
  dropped_audio_before_bind_ = base::TimeDelta();
  soda_installer_observation_.Reset();
  on_hypothesis_.Reset();
  on_unavailable_.Reset();
  client_receiver_.reset();
  recognizer_remote_.reset();
  context_remote_.reset();
}

void SodaSpeechSource::PushAudioChunk(base::span<const int16_t> pcm_data,
                                      const media::AudioParameters& params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_started_ || pcm_data.empty()) {
    return;
  }
  CHECK(params.IsValid());
  CHECK_EQ(pcm_data.size() % params.channels(), 0u);

  const int64_t frame_count =
      base::checked_cast<int64_t>(pcm_data.size() / params.channels());
  if (!recognizer_remote_.is_bound()) {
    dropped_audio_before_bind_ += media::AudioTimestampHelper::FramesToTime(
        frame_count, params.sample_rate());
    return;
  }

  auto audio_data = media::mojom::AudioDataS16::New();
  audio_data->channel_count = params.channels();
  audio_data->sample_rate = params.sample_rate();
  audio_data->frame_count = base::checked_cast<int>(frame_count);
  audio_data->data.assign(pcm_data.begin(), pcm_data.end());
  recognizer_remote_->SendAudioToSpeechRecognitionService(std::move(audio_data),
                                                          std::nullopt);
}

void SodaSpeechSource::BindContextAndRecognizer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(is_started_);
  CHECK(!context_remote_.is_bound());

  context_binder_.Run(context_remote_.BindNewPipeAndPassReceiver());
  context_remote_.set_disconnect_handler(base::BindOnce(
      &SodaSpeechSource::HandleUnavailable, base::Unretained(this)));

  auto options = media::mojom::SpeechRecognitionOptions::New();
  options->recognition_mode = media::mojom::SpeechRecognitionMode::kCaption;
  options->enable_formatting = false;
  options->language = locale_;
  options->is_server_based = false;
  options->allow_multi_language = false;
  options->recognizer_client_type = media::mojom::RecognizerClientType::kTtc;

  context_remote_->BindRecognizer(
      recognizer_remote_.BindNewPipeAndPassReceiver(),
      client_receiver_.BindNewPipeAndPassRemote(), std::move(options),
      base::DoNothing());
  recognizer_remote_.set_disconnect_handler(base::BindOnce(
      &SodaSpeechSource::HandleUnavailable, base::Unretained(this)));
  client_receiver_.set_disconnect_handler(base::BindOnce(
      &SodaSpeechSource::HandleUnavailable, base::Unretained(this)));
}

void SodaSpeechSource::OnSpeechRecognitionRecognitionEvent(
    const media::SpeechRecognitionResult& result,
    OnSpeechRecognitionRecognitionEventCallback reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(reply).Run(is_started_);
  // Deliver empty final events so callers can retract noise-rescored partials
  // finalized as silence.
  if (!is_started_ || (result.transcription.empty() && !result.is_final)) {
    return;
  }

  Hypothesis hypothesis;
  hypothesis.text = result.transcription;
  hypothesis.is_final = result.is_final;
  if (result.timing_information.has_value() &&
      result.timing_information->audio_end_time.is_positive()) {
    // TODO(crbug.com/592328064): If the speech service calls ResetSoda()
    // mid-session (e.g. audio format change or language pack update), SODA's
    // `audio_end_time` restarts from 0; track total pushed audio to detect
    // non-monotonic resets and re-anchor the offset.
    const base::TimeDelta segment_start =
        dropped_audio_before_bind_ +
        std::max(result.timing_information->audio_start_time,
                 base::TimeDelta());
    const base::TimeDelta segment_end =
        dropped_audio_before_bind_ +
        std::max(result.timing_information->audio_end_time,
                 std::max(result.timing_information->audio_start_time,
                          base::TimeDelta()));
    hypothesis.audio_end_time = segment_end;
    if (result.timing_information->hypothesis_parts.has_value() &&
        !result.timing_information->hypothesis_parts->empty()) {
      struct RawPart {
        std::string text;
        base::TimeDelta start;
      };
      std::vector<RawPart> raw_parts;
      raw_parts.reserve(result.timing_information->hypothesis_parts->size());
      for (const media::HypothesisParts& part :
           *result.timing_information->hypothesis_parts) {
        if (part.text.empty() || part.text.front().empty()) {
          continue;
        }
        const base::TimeDelta clamped_start =
            std::clamp(segment_start + part.hypothesis_part_offset,
                       segment_start, segment_end);
        raw_parts.push_back(
            {.text = part.text.front(), .start = clamped_start});
      }
      hypothesis.word_timings.reserve(raw_parts.size());
      for (size_t i = 0; i < raw_parts.size(); ++i) {
        const base::TimeDelta word_start = raw_parts[i].start;
        const base::TimeDelta word_end =
            (i + 1 < raw_parts.size())
                ? std::clamp(raw_parts[i + 1].start, word_start, segment_end)
                : segment_end;
        hypothesis.word_timings.push_back({
            .text = std::move(raw_parts[i].text),
            .audio_start_time = word_start,
            .audio_end_time = word_end,
        });
      }
    }
  }

  // Copy the callback in case the handler synchronously calls Stop() or
  // destroys `this`.
  HypothesisCallback callback = on_hypothesis_;
  callback.Run(hypothesis);
}

void SodaSpeechSource::OnSpeechRecognitionStopped() {
  HandleUnavailable();
}

void SodaSpeechSource::OnSpeechRecognitionError() {
  HandleUnavailable();
}

void SodaSpeechSource::OnLanguageIdentificationEvent(
    media::mojom::LanguageIdentificationEventPtr event) {}

void SodaSpeechSource::OnSodaInstalled(speech::LanguageCode language_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_started_ || context_remote_.is_bound()) {
    return;
  }
  if (!weak_profile_) {
    HandleUnavailable();
    return;
  }
  if (!IsTtcSodaReadyForLanguage(locale_)) {
    return;
  }
  soda_installer_observation_.Reset();
  BindContextAndRecognizer();
}

void SodaSpeechSource::OnSodaInstallError(
    speech::LanguageCode language_code,
    speech::SodaInstaller::ErrorCode error_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_started_ || context_remote_.is_bound()) {
    return;
  }
  if (!weak_profile_ ||
      IsRelevantSodaInstallErrorForTtc(locale_, language_code)) {
    HandleUnavailable();
  }
}

void SodaSpeechSource::OnSodaProgress(speech::LanguageCode language_code,
                                      int progress) {}

void SodaSpeechSource::PostUnavailable() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&SodaSpeechSource::HandleUnavailable,
                                weak_factory_.GetWeakPtr()));
}

void SodaSpeechSource::HandleUnavailable() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UnavailableCallback unavailable_cb = std::move(on_unavailable_);
  Stop();
  if (unavailable_cb) {
    std::move(unavailable_cb).Run();
  }
}

}  // namespace ttc
