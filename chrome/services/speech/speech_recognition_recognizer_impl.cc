// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/speech_recognition_recognizer_impl.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/services/speech/soda/soda_client_impl.h"
#include "chrome/services/speech/speech_timestamp_estimator.h"
#include "components/soda/constants.h"
#include "google_apis/google_api_keys.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_sample_types.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/mojo/common/media_type_converters.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"

namespace speech {

constexpr char kInvalidAudioDataError[] = "Invalid audio data received.";

// The name of the generic biasing model that will be used for enabling
// recognition context biasing. The model was initially created for the android
// speech api, but we are allowed by the speech team to reuse it.
constexpr char kContextInputName[] = "android-speech-api-generic-phrases";

// static
const char
    SpeechRecognitionRecognizerImpl::kCaptionBubbleVisibleHistogramName[] =
        "Accessibility.LiveCaption.Duration.CaptionBubbleVisible3";

// static
const char
    SpeechRecognitionRecognizerImpl::kCaptionBubbleHiddenHistogramName[] =
        "Accessibility.LiveCaption.Duration.CaptionBubbleHidden3";

constexpr char kLiveCaptionLanguageCountHistogramName[] =
    "Accessibility.LiveCaption.LanguageCount";

constexpr char kSodaTfLiteDelegateStatusHistogramName[] =
    "Accessibility.LiveCaption.SodaTfLiteDelegateStatus";

namespace {

// Whether the ASR pipeline's TFLite sessions run on a TFLite delegate.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SodaTfLiteDelegateStatus)
enum class SodaTfLiteDelegateStatus {
  // No delegate was requested in the SODA config.
  kNotDelegated = 0,
  // The delegate was requested and every TFLite session runs on it.
  kDelegateSuccess = 1,
  // The delegate was requested but at least one TFLite session runs TFLite's
  // built-in kernels.
  kDelegateFallback = 2,
  kMaxValue = kDelegateFallback,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:SodaTfLiteDelegateStatus)

// Records whether the ASR pipeline's TFLite sessions run on a TFLite delegate.
void RecordTfLiteDelegateInfo(
    const soda::chrome::SodaTfLiteDelegateInfo& info) {
  const int total = info.tflite_session_count();
  if (total <= 0) {
    return;
  }
  SodaTfLiteDelegateStatus status;
  // XNNPACK is the only delegate Chrome requests today. ResetSoda() sets
  // enable_xnnpack_delegate in the SODA config if and only if this feature is
  // enabled.
  if (!base::FeatureList::IsEnabled(media::kSodaXnnpackDelegate)) {
    status = SodaTfLiteDelegateStatus::kNotDelegated;
  } else if (info.delegated_session_count() >= total) {
    status = SodaTfLiteDelegateStatus::kDelegateSuccess;
  } else {
    status = SodaTfLiteDelegateStatus::kDelegateFallback;
  }
  base::UmaHistogramEnumeration(kSodaTfLiteDelegateStatusHistogramName, status);
}

struct SodaCallbacks {
  SpeechRecognitionRecognizerImpl::OnRecognitionEventCallback recognition;
  SpeechRecognitionRecognizerImpl::OnLanguageIdentificationEventCallback lang;
  SpeechRecognitionRecognizerImpl::OnSpeechRecognitionStoppedCallback stop;
};

class SodaClientRegistry {
 public:
  static SodaClientRegistry* GetInstance() {
    static base::NoDestructor<SodaClientRegistry> instance;
    return instance.get();
  }

  uint32_t Register(SpeechRecognitionRecognizerImpl* recognizer) {
    base::AutoLock auto_lock(lock_);
    uint32_t id = ++next_id_;
    registry_.insert_or_assign(
        id, SodaCallbacks{recognizer->recognition_event_callback(),
                          recognizer->language_identification_event_callback(),
                          recognizer->speech_recognition_stopped_callback()});
    return id;
  }

  void Unregister(uint32_t id) {
    base::AutoLock auto_lock(lock_);
    registry_.erase(id);
  }

  bool GetCallbacks(uint32_t id, SodaCallbacks* out_callbacks) {
    base::AutoLock auto_lock(lock_);
    auto it = registry_.find(id);
    if (it == registry_.end()) {
      return false;
    }
    *out_callbacks = it->second;
    return true;
  }

 private:
  friend class base::NoDestructor<SodaClientRegistry>;
  SodaClientRegistry() = default;

  base::Lock lock_;
  uint32_t next_id_ GUARDED_BY(lock_) = 0;
  // A flat_map is used because the number of concurrent active SODA clients
  // (N) is expected to be very small (typically just 1 or a few tabs).
  // This provides better cache locality than std::map despite O(N) operations.
  base::flat_map<uint32_t, SodaCallbacks> registry_ GUARDED_BY(lock_);
};

// Callback executed by the SODA library on a speech recognition event. The
// callback handle is a void pointer to the SpeechRecognitionRecognizerImpl that
// owns the SODA instance. SpeechRecognitionRecognizerImpl owns the SodaClient
// which owns the instance of SODA and their sequential destruction order
// ensures that this callback will never be called with an invalid callback
// handle to the SpeechRecognitionRecognizerImpl.
void OnSodaResponse(const char* serialized_proto,
                    int length,
                    void* callback_handle) {
  DCHECK(callback_handle);
  soda::chrome::SodaResponse response;
  if (!response.ParseFromArray(serialized_proto, length)) {
    LOG(ERROR) << "Unable to parse result from SODA.";
    return;
  }

  SodaCallbacks callbacks;
  uint32_t id =
      static_cast<uint32_t>(reinterpret_cast<uintptr_t>(callback_handle));
  if (!SodaClientRegistry::GetInstance()->GetCallbacks(id, &callbacks)) {
    return;
  }

  if (response.soda_type() == soda::chrome::SodaResponse::RECOGNITION) {
    const soda::chrome::SodaRecognitionResult& result =
        response.recognition_result();

    // Discard recognition events with no hypotheses. End-of-speech and session
    // completion are signaled via SodaResponse::STOP, so empty hypothesis
    // events contain no transcription data and should not be dispatched.
    if (result.hypothesis_size() == 0) {
      return;
    }

    auto speech_recognition_result = media::SpeechRecognitionResult(
        result.hypothesis(0),
        result.result_type() == soda::chrome::SodaRecognitionResult::FINAL);

    if (result.has_timing_metrics()) {
      speech_recognition_result.timing_information = media::TimingInformation();
      speech_recognition_result.timing_information->audio_start_time = std::max(
          base::Microseconds(result.timing_metrics().audio_start_time_usec()),
          base::TimeDelta());
      speech_recognition_result.timing_information->audio_end_time = std::max(
          base::Microseconds(result.timing_metrics().event_end_time_usec()),
          speech_recognition_result.timing_information->audio_start_time);
      if (result.hypothesis_part_size() > 0) {
        std::vector<media::HypothesisParts> parts;
        parts.reserve(result.hypothesis_part_size());
        for (const auto& part : result.hypothesis_part()) {
          if (part.text().empty()) {
            continue;
          }
          std::vector<std::string> text(part.text().begin(), part.text().end());
          parts.emplace_back(std::move(text),
                             std::max(base::Milliseconds(part.alignment_ms()),
                                      base::TimeDelta()));
        }
        if (!parts.empty()) {
          speech_recognition_result.timing_information->hypothesis_parts =
              std::move(parts);
        }
      }
    }

    callbacks.recognition.Run(std::move(speech_recognition_result));
  }

  if (response.soda_type() == soda::chrome::SodaResponse::LANGID) {
    // TODO(crbug.com/40167928): Use the langid event to prompt users to switch
    // languages.
    soda::chrome::SodaLangIdEvent event = response.langid_event();

    if (event.confidence_level() >
            static_cast<int>(media::mojom::ConfidenceLevel::kHighlyConfident) ||
        event.confidence_level() <
            static_cast<int>(media::mojom::ConfidenceLevel::kUnknown)) {
      LOG(ERROR) << "Invalid confidence level returned by SODA: "
                 << event.confidence_level();
      return;
    }

    callbacks.lang.Run(
        std::string(event.language()),
        static_cast<media::mojom::ConfidenceLevel>(event.confidence_level()),
        static_cast<media::mojom::AsrSwitchResult>(event.asr_switch_result()));
  }

  if (response.soda_type() == soda::chrome::SodaResponse::STOP) {
    callbacks.stop.Run();
  }

  if (response.soda_type() ==
      soda::chrome::SodaResponse::TFLITE_DELEGATE_INFO) {
    RecordTfLiteDelegateInfo(response.tflite_delegate_info());
  }
}

speech::soda::chrome::ExtendedSodaConfigMsg::RecognitionMode
GetSodaSpeechRecognitionMode(
    media::mojom::SpeechRecognitionMode recognition_mode) {
  switch (recognition_mode) {
    case media::mojom::SpeechRecognitionMode::kUnknown:
      return soda::chrome::ExtendedSodaConfigMsg::UNKNOWN;
    case media::mojom::SpeechRecognitionMode::kIme:
      return soda::chrome::ExtendedSodaConfigMsg::IME;
    case media::mojom::SpeechRecognitionMode::kCaption:
      return soda::chrome::ExtendedSodaConfigMsg::CAPTION;
  }
}

}  // namespace

SpeechRecognitionRecognizerImpl::~SpeechRecognitionRecognizerImpl() {
  if (soda_client_id_ > 0) {
    SodaClientRegistry::GetInstance()->Unregister(soda_client_id_);
  }

  if (options_->recognizer_client_type ==
      media::mojom::RecognizerClientType::kLiveCaption) {
    base::UmaHistogramBoolean(
        base::StrCat({"Accessibility.LiveCaption.", primary_language_name_,
                      ".SessionContainsRecognizedSpeech"}),
        session_contains_speech_);
  }
  RecordDuration();
  soda_client_.reset();

  if (speech_recognition_service_) {
    speech_recognition_service_->RemoveObserver(this);
  }
}

void SpeechRecognitionRecognizerImpl::OnLanguagePackInstalled(
    base::flat_map<std::string, base::FilePath> config_paths) {
  config_paths_ = config_paths;
  if (soda_client_ && soda_client_->IsInitialized()) {
    ResetSoda();
  }
}

void SpeechRecognitionRecognizerImpl::Create(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer> receiver,
    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> remote,
    media::mojom::SpeechRecognitionOptionsPtr options,
    const base::FilePath& binary_path,
    const base::flat_map<std::string, base::FilePath>& config_paths,
    const std::string& primary_language_name,
    const bool mask_offensive_words,
    base::WeakPtr<SpeechRecognitionServiceImpl> speech_recognition_service) {
// On Chrome OS, CrosSpeechRecognitionRecognizerImpl will create its own
// CrosSodaClient.
#if BUILDFLAG(IS_CHROMEOS)
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<SpeechRecognitionRecognizerImpl>(
          std::move(remote), std::move(options), binary_path, config_paths,
          primary_language_name, mask_offensive_words,
          speech_recognition_service),
      std::move(receiver));
#else
  auto receiver_ref = mojo::MakeSelfOwnedReceiver(
      std::make_unique<SpeechRecognitionRecognizerImpl>(
          std::move(remote), std::move(options), binary_path, config_paths,
          primary_language_name, mask_offensive_words,
          speech_recognition_service),
      std::move(receiver));
  SpeechRecognitionRecognizerImpl* recognizer =
      static_cast<SpeechRecognitionRecognizerImpl*>(receiver_ref->impl());
  recognizer->CreateSodaClient(binary_path);
#endif
}

bool SpeechRecognitionRecognizerImpl::IsMultichannelSupported() {
  return false;
}

void SpeechRecognitionRecognizerImpl::OnRecognitionEvent(
    media::SpeechRecognitionResult event) {
  if (!event.transcription.empty()) {
    session_contains_speech_ = true;
  }

  if (!client_remote_.is_bound()) {
    return;
  }

  if (event.timing_information.has_value()) {
    using SpeechTimestamp = SpeechTimestampEstimator::SpeechTimestamp;
    auto& timing_info = event.timing_information.value();

    // SODA can emit negative or inverted audio timestamps (e.g. when
    // subtracting preamble length or during text formatting alignment). Clamp
    // timestamps so that `audio_start_time >= 0` and `audio_end_time >=
    // audio_start_time`, as required by Mojo deserialization in
    // TimingInformation StructTraits.
    timing_info.audio_start_time =
        std::max(timing_info.audio_start_time, base::TimeDelta());
    timing_info.audio_end_time =
        std::max(timing_info.audio_end_time, timing_info.audio_start_time);

    if (timing_info.hypothesis_parts.has_value()) {
      base::TimeDelta prev_offset = base::TimeDelta();
      const base::TimeDelta max_offset =
          timing_info.audio_end_time - timing_info.audio_start_time;
      for (auto& part : *timing_info.hypothesis_parts) {
        part.hypothesis_part_offset =
            std::clamp(part.hypothesis_part_offset, prev_offset, max_offset);
        prev_offset = part.hypothesis_part_offset;
      }
    }

    // During ResetSoda(), we reset `timestamp_estimator_`, and the next few
    // transcriptions might have missing or wrong timestamps, but they should
    // quickly return to being consistent.
    //
    // Indeed, due to threading, there might be `OnRecognitionEvent()` calls in
    // flight from a previous SODA session, which arrive after
    // `timestamp_estimator_` and `soda_audio_time_offset_` are updated on
    // non-silence resets. If the `timing_info` passed to the new estimator is
    // out of bounds, nothing happens and `media_timestamps` will be empty. If
    // the `timing_info` is in bounds, `media_timestamps` will have the wrong
    // timestamps, and those timestamps will also be missing from future
    // transcriptions. Similarly, such in-flight results receive the new
    // `soda_audio_time_offset_`.
    //
    // Correctly handling this scenario would add a fair bit more complexity,
    // which might not be warranted at this time.
    std::vector<media::MediaTimestampRange> media_timestamps;
    if (event.is_final) {
      media_timestamps = timestamp_estimator_->TakeTimestampsInRange(
          SpeechTimestamp(timing_info.audio_start_time),
          SpeechTimestamp(timing_info.audio_end_time));
    } else {
      media_timestamps = timestamp_estimator_->PeekTimestampsInRange(
          SpeechTimestamp(timing_info.audio_start_time),
          SpeechTimestamp(timing_info.audio_end_time));
    }
    if (!media_timestamps.empty()) {
      timing_info.originating_media_timestamps = std::move(media_timestamps);
    } else {
      timing_info.originating_media_timestamps.reset();
    }

    // Offset SODA-local timestamps by the base offset for the current SODA
    // instance plus any silent intervals dropped before each timestamp.
    auto offset_soda_time = [&](base::TimeDelta soda_time,
                                bool include_boundary) {
      base::TimeDelta mapped = soda_time + soda_audio_time_offset_;
      for (const auto& gap : dropped_silence_gaps_) {
        if (include_boundary ? gap.soda_audio_time <= soda_time
                             : gap.soda_audio_time < soda_time) {
          mapped += gap.dropped_duration;
        } else {
          break;
        }
      }
      return mapped;
    };

    const base::TimeDelta raw_start = timing_info.audio_start_time;
    const base::TimeDelta raw_end = timing_info.audio_end_time;
    const base::TimeDelta mapped_start =
        offset_soda_time(raw_start, /*include_boundary=*/true);
    const base::TimeDelta mapped_end = std::max(
        offset_soda_time(raw_end, /*include_boundary=*/false), mapped_start);
    if (timing_info.hypothesis_parts.has_value() &&
        !dropped_silence_gaps_.empty()) {
      base::TimeDelta prev_offset;
      const base::TimeDelta max_offset = mapped_end - mapped_start;
      for (auto& part : *timing_info.hypothesis_parts) {
        const base::TimeDelta raw_word_time =
            raw_start + part.hypothesis_part_offset;
        const base::TimeDelta mapped_word_time =
            offset_soda_time(raw_word_time, /*include_boundary=*/true);
        part.hypothesis_part_offset = std::clamp(
            mapped_word_time - mapped_start, prev_offset, max_offset);
        prev_offset = part.hypothesis_part_offset;
      }
    }
    timing_info.audio_start_time = mapped_start;
    timing_info.audio_end_time = mapped_end;

    if (event.is_final) {
      while (!dropped_silence_gaps_.empty() &&
             dropped_silence_gaps_.front().soda_audio_time <= raw_start) {
        soda_audio_time_offset_ +=
            dropped_silence_gaps_.front().dropped_duration;
        dropped_silence_gaps_.pop_front();
      }
    }
  }

  client_remote_->OnSpeechRecognitionRecognitionEvent(
      std::move(event),
      base::BindOnce(&SpeechRecognitionRecognizerImpl::
                         OnSpeechRecognitionRecognitionEventCallback,
                     weak_factory_.GetWeakPtr()));
}

void SpeechRecognitionRecognizerImpl::
    OnSpeechRecognitionRecognitionEventCallback(bool success) {
  is_client_requesting_speech_recognition_ = success;
  if (!is_client_requesting_speech_recognition_ && soda_client_) {
    soda_client_->Destroy();
  }
}

void SpeechRecognitionRecognizerImpl::OnLanguageIdentificationEvent(
    const std::string& language,
    const media::mojom::ConfidenceLevel confidence_level,
    const media::mojom::AsrSwitchResult asr_switch_result) {
  if (client_remote_.is_bound()) {
    client_remote_->OnLanguageIdentificationEvent(
        media::mojom::LanguageIdentificationEvent::New(
            language, confidence_level, asr_switch_result));
  }
}

void SpeechRecognitionRecognizerImpl::OnRecognitionStoppedCallback() {
  if (client_remote_.is_bound()) {
    client_remote_->OnSpeechRecognitionStopped();
  }
}

void SpeechRecognitionRecognizerImpl::UpdateSodaAudioTimeOffset() {
  soda_audio_time_offset_ = total_audio_duration_;
  soda_forwarded_audio_duration_ = base::TimeDelta();
  dropped_silence_gaps_.clear();
}

SpeechRecognitionRecognizerImpl::SpeechRecognitionRecognizerImpl(
    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> remote,
    media::mojom::SpeechRecognitionOptionsPtr options,
    const base::FilePath& binary_path,
    const base::flat_map<std::string, base::FilePath>& config_paths,
    const std::string& primary_language_name,
    const bool mask_offensive_words,
    base::WeakPtr<SpeechRecognitionServiceImpl> speech_recognition_service)
    : options_(std::move(options)),
      client_remote_(std::move(remote)),
      config_paths_(config_paths),
      primary_language_name_(primary_language_name),
      mask_offensive_words_(mask_offensive_words),
      timestamp_estimator_(std::make_unique<SpeechTimestampEstimator>()),
      speech_recognition_service_(speech_recognition_service) {
  recognition_event_callback_ = base::BindPostTaskToCurrentDefault(
      base::BindRepeating(&SpeechRecognitionRecognizerImpl::OnRecognitionEvent,
                          weak_factory_.GetWeakPtr()));
  language_identification_event_callback_ =
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &SpeechRecognitionRecognizerImpl::OnLanguageIdentificationEvent,
          weak_factory_.GetWeakPtr()));
  speech_recognition_stopped_callback_ =
      base::BindPostTaskToCurrentDefault(base::BindRepeating(
          &SpeechRecognitionRecognizerImpl::OnRecognitionStoppedCallback,
          weak_factory_.GetWeakPtr()));

  client_remote_.set_disconnect_handler(
      base::BindOnce(&SpeechRecognitionRecognizerImpl::OnClientHostDisconnected,
                     weak_factory_.GetWeakPtr()));

  if (speech_recognition_service_) {
    speech_recognition_service_->AddObserver(this);
  }

  soda_client_id_ = SodaClientRegistry::GetInstance()->Register(this);
}

void SpeechRecognitionRecognizerImpl::CreateSodaClient(
    const base::FilePath& binary_path) {
  CHECK(base::PathExists(binary_path));
  CHECK(!soda_client_);
  soda_client_ = std::make_unique<::soda::SodaClientImpl>(binary_path);
  if (!soda_client_->BinaryLoadedSuccessfully()) {
    OnSpeechRecognitionError();
  }
}

void SpeechRecognitionRecognizerImpl::SetSodaClientForTesting(
    std::unique_ptr<::soda::SodaClient> soda_client) {
  CHECK(!soda_client_);
  soda_client_ = std::move(soda_client);
}

void SpeechRecognitionRecognizerImpl::OnClientHostDisconnected() {
  is_client_requesting_speech_recognition_ = false;
  if (soda_client_) {
    soda_client_->Destroy();
  }
}

void SpeechRecognitionRecognizerImpl::SendAudioToSpeechRecognitionService(
    media::mojom::AudioDataS16Ptr buffer,
    std::optional<base::TimeDelta> media_start_pts) {
  int channel_count = buffer->channel_count;
  int frame_count = buffer->frame_count;
  int sample_rate = buffer->sample_rate;
  size_t num_samples = 0;
  size_t buffer_size = 0;

  // Update watch time durations.
  if (options_->recognizer_client_type ==
          media::mojom::RecognizerClientType::kLiveCaption ||
      options_->recognizer_client_type ==
          media::mojom::RecognizerClientType::kSchoolTools) {
    base::TimeDelta duration =
        media::AudioTimestampHelper::FramesToTime(frame_count, sample_rate);
    if (is_client_requesting_speech_recognition_) {
      caption_bubble_visible_duration_ += duration;
    } else {
      caption_bubble_hidden_duration_ += duration;
    }
  }
  if (!is_client_requesting_speech_recognition_) {
    return;
  }

  // Verify the channel count.
  if (channel_count <= 0 || channel_count > media::limits::kMaxChannels) {
    mojo::ReportBadMessage(kInvalidAudioDataError);
    return;
  }

  // Verify and calculate the number of samples.
  if (sample_rate <= 0 || frame_count <= 0 ||
      !base::CheckMul(frame_count, channel_count).AssignIfValid(&num_samples) ||
      num_samples != buffer->data.size()) {
    mojo::ReportBadMessage(kInvalidAudioDataError);
    return;
  }

  // Verify and calculate the buffer size.
  if (!base::CheckMul(buffer->data.size(), sizeof(buffer->data[0]))
           .AssignIfValid(&buffer_size)) {
    mojo::ReportBadMessage(kInvalidAudioDataError);
    return;
  }

  auto buffer_duration = SpeechTimestampEstimator::PlaybackDuration(
      media::AudioTimestampHelper::FramesToTime(buffer->frame_count,
                                                buffer->sample_rate));

  // Skip this buffer if there has been no nonzero data for several seconds.
  if (options_->skip_continuously_empty_audio) {
    const bool buffer_is_zero =
        std::all_of(buffer->data.begin(), buffer->data.end(),
                    [](int16_t x) { return x == 0; });
    const base::Time now = base::Time::Now();
    if (!buffer_is_zero) {
      last_non_empty_audio_time_ = now;
    }

    // Brief periods of empty audio can be meaningful input to the speech
    // recognition engine. Only drop `buffer` after 10s of silence to save on
    // computations, once we're fairly sure the silence isn't meaningful.
    constexpr base::TimeDelta kSilenceThreshold = base::Seconds(10);
    if (now - last_non_empty_audio_time_ > kSilenceThreshold) {
      // No nonzero data for several seconds. Don't send this buffer of zeroes,
      // and release the SODA instance to free memory until non-empty audio
      // resumes.
      ReleaseSodaForSilence();
      total_audio_duration_ += buffer_duration.value();
      // When SODA stays alive across dropped silence (e.g. ChromeOS, where
      // `ReleaseSodaForSilence()` is a no-op), record the gap at the current
      // forwarded audio time so delayed pre-gap results are not shifted.
      if (!soda_released_for_silence_ && !marked_done_) {
        if (!dropped_silence_gaps_.empty() &&
            dropped_silence_gaps_.back().soda_audio_time ==
                soda_forwarded_audio_duration_) {
          dropped_silence_gaps_.back().dropped_duration +=
              buffer_duration.value();
        } else {
          dropped_silence_gaps_.push_back(
              {soda_forwarded_audio_duration_, buffer_duration.value()});
        }
      }

      // Forward `media_start_pts` since we can seek into the middle of long
      // stretches of silence.
      AddMediaTimestampToEstimator(media_start_pts);

      timestamp_estimator_->OnSilentMediaDropped(std::move(buffer_duration));
      return;
    }
  }

  // OK, everything is verified, let's send the audio.
  SendAudioToSpeechRecognitionServiceInternal(std::move(buffer));
  // Accumulate after sending so any SODA reset triggered inside `*Internal()`
  // snapshots the duration preceding this buffer.
  total_audio_duration_ += buffer_duration.value();
  soda_forwarded_audio_duration_ += buffer_duration.value();

  // Update `timestamp_estimator_` after sending audio to SODA, since it might
  // be reset along with SODA after audio parameter changes.
  AddMediaTimestampToEstimator(media_start_pts);

  timestamp_estimator_->AppendDuration(std::move(buffer_duration));
}

void SpeechRecognitionRecognizerImpl::OnSpeechRecognitionError() {
  if (client_remote_.is_bound()) {
    client_remote_->OnSpeechRecognitionError();
  }
}

void SpeechRecognitionRecognizerImpl::MarkDone() {
  const bool already_marked_done = std::exchange(marked_done_, true);
  if (soda_released_for_silence_) {
    // SODA is already released, so notify the client directly.
    if (!already_marked_done) {
      speech_recognition_stopped_callback_.Run();
    }
    return;
  }

  soda_client_->MarkDone();
}

void SpeechRecognitionRecognizerImpl::UpdateRecognitionContext(
    const media::SpeechRecognitionRecognitionContext& recognition_context) {
  soda::chrome::RecognitionContext context;
  auto* context_input = context.add_context();
  context_input->set_name(kContextInputName);
  for (const auto& phrase : recognition_context.phrases) {
    auto* p = context_input->mutable_phrases()->add_phrase();
    p->set_phrase(phrase.phrase);
    p->set_boost(phrase.boost);
  }

  auto serialized = context.SerializeAsString();

  RecognitionContext serialized_recognition_context;
  serialized_recognition_context.recognition_context = serialized.c_str();
  serialized_recognition_context.recognition_context_size = serialized.size();
  CHECK(soda_client_);
  soda_client_->UpdateRecognitionContext(serialized_recognition_context);
}

void SpeechRecognitionRecognizerImpl::AddAudio(
    media::mojom::AudioDataS16Ptr buffer) {
  SendAudioToSpeechRecognitionService(std::move(buffer), std::nullopt);
}

void SpeechRecognitionRecognizerImpl::OnAudioCaptureEnd() {
  MarkDone();
}

void SpeechRecognitionRecognizerImpl::OnAudioCaptureError() {
  OnSpeechRecognitionError();
}

void SpeechRecognitionRecognizerImpl::
    SendAudioToSpeechRecognitionServiceInternal(
        media::mojom::AudioDataS16Ptr buffer) {
  channel_count_ = buffer->channel_count;
  sample_rate_ = buffer->sample_rate;
  size_t buffer_size = 0;
  // Verify and calculate the buffer size.
  if (!base::CheckMul(buffer->data.size(), sizeof(buffer->data[0]))
           .AssignIfValid(&buffer_size)) {
    mojo::ReportBadMessage(kInvalidAudioDataError);
    return;
  }
  if (marked_done_) {
    return;
  }

  CHECK(soda_client_);
  if (!soda_client_->IsInitialized() ||
      soda_client_->DidAudioPropertyChange(sample_rate_, channel_count_)) {
    ResetSoda();
  }

  if (soda_client_->IsInitialized()) {
    soda_client_->AddAudio(reinterpret_cast<char*>(buffer->data.data()),
                           buffer_size);
  }
}

void SpeechRecognitionRecognizerImpl::OnLanguageChanged(
    const std::string& language) {
  std::optional<speech::SodaLanguagePackComponentConfig>
      language_component_config = GetLanguageComponentConfig(language);
  if (!language_component_config.has_value()) {
    return;
  }

  // Only reset SODA if the language changed.
  std::string_view language_name = language_component_config->language_name;
  if (language_name == primary_language_name_ ||
      language_component_config->language_code == LanguageCode::kNone) {
    return;
  }

  // Only change the language if the new language pack is installed.
  auto it = config_paths_.find(language_name);
  if (it == config_paths_.end() || it->second.empty()) {
    return;
  }

  if (!task_runner_) {
    task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
  }

  // Changing the language requires a blocking call to check if the language
  // pack exists on the device.
  task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&base::PathExists, it->second),
      base::BindOnce(&SpeechRecognitionRecognizerImpl::ResetSodaWithNewLanguage,
                     weak_factory_.GetWeakPtr(), std::string(language_name)));
}

void SpeechRecognitionRecognizerImpl::OnMaskOffensiveWordsChanged(
    bool mask_offensive_words) {
  mask_offensive_words_ = mask_offensive_words;
  if (soda_client_ && soda_client_->IsInitialized()) {
    ResetSoda();
  }
}

void SpeechRecognitionRecognizerImpl::ResetSodaWithNewLanguage(
    const std::string& language_name,
    bool config_exists) {
  if (config_exists) {
    primary_language_name_ = language_name;
    if (soda_client_ && soda_client_->IsInitialized()) {
      ResetSoda();
    }
  }
}

void SpeechRecognitionRecognizerImpl::RecordDuration() {
  if (options_->recognizer_client_type !=
      media::mojom::RecognizerClientType::kLiveCaption) {
    return;
  }

  // TODO(b:245620092) Create metrics for other features using speech
  // recognition.
  if (caption_bubble_visible_duration_.is_positive()) {
    base::UmaHistogramLongTimes100(kCaptionBubbleVisibleHistogramName,
                                   caption_bubble_visible_duration_);
  }

  if (caption_bubble_hidden_duration_.is_positive()) {
    base::UmaHistogramLongTimes100(kCaptionBubbleHiddenHistogramName,
                                   caption_bubble_hidden_duration_);
  }
}

void SpeechRecognitionRecognizerImpl::ResetSoda() {
  if (!is_client_requesting_speech_recognition_ || marked_done_) {
    return;
  }

  // Initialize the SODA instance.
  auto api_key = google_apis::GetSodaAPIKey();

  // TODO(crbug.com/40162502): Use language from SpeechRecognitionOptions
  // to determine the appropriate language pack path. Note that
  // SodaInstaller::GetLanguagePath() is not implemented outside of Chrome OS,
  // and options_->language is not set for Live Caption.
  std::optional<speech::SodaLanguagePackComponentConfig> language_config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(
          primary_language_name_);
  std::string language_pack_directory =
      config_paths_[language_config.has_value()
                        ? language_config.value().language_name
                        : primary_language_name_]
          .AsUTF8Unsafe();

  // Initialize the SODA instance with the serialized config.
  config_msg_ = soda::chrome::ExtendedSodaConfigMsg();
  config_msg_.set_channel_count(channel_count_);
  config_msg_.set_sample_rate(sample_rate_);
  config_msg_.set_api_key(api_key);
  config_msg_.set_language_pack_directory(language_pack_directory);
  config_msg_.set_simulate_realtime_testonly(false);
  config_msg_.set_enable_lang_id(false);
  config_msg_.set_recognition_mode(
      GetSodaSpeechRecognitionMode(options_->recognition_mode));
  config_msg_.set_enable_formatting(options_->enable_formatting);
  config_msg_.set_enable_speaker_change_detection(
      base::FeatureList::IsEnabled(media::kSpeakerChangeDetection));
  config_msg_.set_mask_offensive_words(mask_offensive_words_);
  // Only set when enabled so the serialized config is unchanged otherwise.
  if (base::FeatureList::IsEnabled(media::kSodaXnnpackDelegate)) {
    config_msg_.set_enable_xnnpack_delegate(true);
  }
  if (config_paths_.size() > 0 && options_->allow_multi_language) {
    auto* multilang_config = config_msg_.mutable_multilang_config();
    multilang_config->set_rewind_when_switching_language(true);
    auto& multilang_language_pack_directory =
        *(multilang_config->mutable_multilang_language_pack_directory());
    for (const auto& config : config_paths_) {
      multilang_language_pack_directory[base::ToLowerASCII(config.first)] =
          config.second.AsUTF8Unsafe();
    }

    base::UmaHistogramCounts100(kLiveCaptionLanguageCountHistogramName,
                                config_paths_.size());
  }
  if (options_->recognition_context.has_value()) {
    auto* context_input =
        config_msg_.mutable_recognition_context()->add_context();
    context_input->set_name(kContextInputName);
    for (const auto& phrase : options_->recognition_context.value().phrases) {
      auto* p = context_input->mutable_phrases()->add_phrase();
      p->set_phrase(phrase.phrase);
      p->set_boost(phrase.boost);
    }
  }

  auto serialized = config_msg_.SerializeAsString();

  SerializedSodaConfig config;
  config.soda_config = serialized.c_str();
  config.soda_config_size = serialized.size();
  config.callback = &OnSodaResponse;
  config.callback_handle =
      reinterpret_cast<void*>(static_cast<uintptr_t>(soda_client_id_));
  CHECK(soda_client_);
  soda_client_->Reset(config, sample_rate_, channel_count_);
  if (soda_client_->IsInitialized()) {
    soda_released_for_silence_ = false;
    UpdateSodaAudioTimeOffset();
  }

  timestamp_estimator_ = std::make_unique<SpeechTimestampEstimator>();
}

void SpeechRecognitionRecognizerImpl::ReleaseSodaForSilence() {
  if (!soda_client_ || marked_done_) {
    return;
  }

  if (soda_client_->IsInitialized()) {
    // Unregister first to drop the STOP event emitted during Destroy().
    SodaClientRegistry::GetInstance()->Unregister(soda_client_id_);
    soda_client_->Destroy();
    soda_client_id_ = SodaClientRegistry::GetInstance()->Register(this);
  }
  soda_released_for_silence_ = true;
}

soda::chrome::ExtendedSodaConfigMsg*
SpeechRecognitionRecognizerImpl::GetExtendedSodaConfigMsgForTesting() {
  return &config_msg_;
}

void SpeechRecognitionRecognizerImpl::AddMediaTimestampToEstimator(
    const std::optional<base::TimeDelta>& media_start_pts) {
  if (!media_start_pts.has_value()) {
    return;
  }

  timestamp_estimator_->AddPlaybackStart(
      SpeechTimestampEstimator::MediaTimestamp(media_start_pts.value()));
}

}  // namespace speech
