// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/media_stream_constraints_util_audio.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

#include "base/feature_list.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "media/audio/audio_features.h"
#include "media/base/audio_parameters.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"
#include "media/webrtc/constants.h"
#include "media/webrtc/webrtc_features.h"
#include "third_party/blink/public/common/mediastream/media_stream_controls.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/modules/mediastream/media_stream_video_source.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_boolean_string.h"
#include "third_party/blink/renderer/modules/mediastream/media_constraints.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_constraints_util_audio.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_constraints_util_sets.h"
#include "third_party/blink/renderer/modules/mediastream/processed_local_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_processor_options.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

using blink::AudioCaptureSettings;
using blink::AudioProcessingProperties;
using ConstraintSet = MediaTrackConstraintSetPlatform;
using BooleanConstraint = blink::BooleanConstraint;
using VoiceIsolationType = AudioProcessingProperties::VoiceIsolationType;
using ProcessingType = AudioCaptureSettings::ProcessingType;
using StringConstraint = blink::StringConstraint;

template <class T>
using NumericRangeSet = blink::media_constraints::NumericRangeSet<T>;

namespace {
using BoolSet = blink::media_constraints::DiscreteSet<bool>;
using DoubleRangeSet = blink::media_constraints::NumericRangeSet<double>;
using VoiceIsolationTypeSet =
    blink::media_constraints::DiscreteSet<VoiceIsolationType>;
using IntRangeSet = blink::media_constraints::NumericRangeSet<int>;
using StringSet = blink::media_constraints::DiscreteSet<std::string>;
using EchoCancellationModeSet =
    blink::media_constraints::DiscreteSet<EchoCancellationMode>;

// The sample size is set to 16 due to the Signed-16 format representation.
int32_t GetSampleSize() {
  return media::SampleFormatToBitsPerChannel(media::kSampleFormatS16);
}

enum class AudioCaptureApi {
  // Standard microphone capture using getUserMedia
  kGumMicrophone,
  // All forms of screen capture via extension APIs, including tab, window and
  // desktop/system capture
  kExtensionScreenShare,
  // All other capture, including getDisplayMedia
  kOther,
};

AudioCaptureApi GetAudioCaptureApi(mojom::blink::MediaStreamType stream_type,
                                   const std::string& media_stream_source) {
  if (stream_type == mojom::blink::MediaStreamType::DEVICE_AUDIO_CAPTURE) {
    return AudioCaptureApi::kGumMicrophone;
  }
  return media_stream_source.empty() ? AudioCaptureApi::kOther
                                     : AudioCaptureApi::kExtensionScreenShare;
}

// Returns true if kAll and kRemoteOnly should be added as choices for a given
// device if supported.
bool ShouldSupportExtendedEchoCancellationModes(AudioCaptureApi capture_type) {
  return RuntimeEnabledFeatures::GetUserMediaEchoCancellationModesEnabled() &&
         (capture_type == AudioCaptureApi::kGumMicrophone);
}

// ============================================================================
// 4-Tier Audio Candidate Container Hierarchy
// ============================================================================
// The audio constraint resolution engine organizes candidate configurations
// into a 4-tier tree structure:
//
// [Tier 4: CandidatesContainer]
//    Top-level orchestrator. Holds a Vector<DeviceContainer> for all eligible
//    physical audio devices (or content capture capabilities). Coordinates the
//    two-phase lifecycle: Phase 1 (ApplyConstraintSet for Basic/Advanced sets)
//    followed by Phase 2 (SelectSettingsAndScore).
//
// [Tier 3: DeviceContainer]
//    Encapsulates all candidate configurations for a single physical/virtual
//    device. Manages device-level properties (deviceId, groupId,
//    disableLocalEcho, renderToAssociatedSink) and owns up to three
//    ProcessingBasedContainer variants.
//
// [Tier 2: ProcessingBasedContainer]
//    Represents a specific audio capture pipeline for a device:
//      - kUnprocessed: Raw hardware capture (LocalMediaStreamAudioSource).
//      - kNoApmProcessed: Hardware capture with mirroring, no WebRTC APM.
//      - kApmProcessed: Software APM capture (ProcessedLocalAudioSource) with
//        WebRTC/AudioService AEC, AGC, NS, and ML Voice Isolation.
//    Enforces pipeline-specific invariants and cross-constraint validation.
//
// [Tier 1: Specialized Property Containers]
//    Leaf containers wrapping DiscreteSet or NumericRangeSet for individual
//    properties:
//      - BooleanContainer (disableLocalEcho, renderToAssociatedSink,
//      noiseSuppression)
//      - StringContainer (deviceId, groupId, mediaStreamSource)
//      - NumericRangeSetContainer / NumericDiscreteSetContainer (sampleRate,
//      latency, channels)
//      - AutoGainControlContainer (handles AGC boolean set and ideal fitness)
//      - VoiceIsolationContainer (handles VI boolean set, ExcludeEnabled,
//      IsStrictlyEnabled)
//      - EchoCancellationContainer (handles EchoCancellationModeSet and default
//      propagation)

// ============================================================================
// Composite Scoring & Ranking (Score)
// ============================================================================
// Candidates surviving Phase 1 pruning are ranked using a 4-tuple composite
// score compared lexicographically:
//
//   Score = <fitness, is_default_device, ec_mode_score, processing_priority>
//
// 1. fitness (double):
//    Normalized W3C fitness value (similarly defined by the W3C specification:
//    https://w3c.github.io/mediacapture-main/#dfn-fitness-distance).
//    1.0 for an exact or ideal match; 1.0 - distance for continuous numeric
//    properties.
// 2. is_default_device (bool):
//    Tie-breaker prioritizing the system default audio input device (1 if
//    matched, 0 otherwise).
// 3. ec_mode_score (EcModeScore enum):
//    Prioritizes standard browser echo cancellation over restricted modes:
//    kBrowserDecides (4) > kAll (3) > kRemoteOnly (2) > kDisabled (1).
// 4. processing_priority (int):
//    Prioritizes APM processing for microphone capture (kApmProcessed = 3)
//    or unprocessed capture for desktop screen capture (kUnprocessed = 3).
//
// Differently from the definition in the W3C specification, the present
// algorithm maximizes the score.
struct Score {
 public:
  enum class EcModeScore : int {
    kDisabled = 1,
    kRemoteOnly = 2,
    kAll = 3,
    kBrowserDecides = 4,
  };

  explicit Score(double fitness,
                 bool is_default_device_id = false,
                 EcModeScore ec_mode_score = EcModeScore::kDisabled,
                 int processing_priority = -1) {
    score = std::make_tuple(fitness, is_default_device_id, ec_mode_score,
                            processing_priority);
  }

  bool operator>(const Score& other) const { return score > other.score; }

  Score& operator+=(const Score& other) {
    std::get<0>(score) += std::get<0>(other.score);
    std::get<1>(score) |= std::get<1>(other.score);
    // Among the priorities in the two score objects, we store the highest one.
    std::get<2>(score) = std::max(std::get<2>(score), std::get<2>(other.score));
    // Select the highest processing priority.
    std::get<3>(score) = std::max(std::get<3>(score), std::get<3>(other.score));
    return *this;
  }

  Score& operator+=(double fitness) {
    std::get<0>(score) += fitness;
    return *this;
  }

  Score& operator+=(bool is_default_device) {
    std::get<1>(score) |= is_default_device;
    return *this;
  }

  void set_ec_mode_score(EcModeScore ec_mode_score) {
    std::get<2>(score) = ec_mode_score;
  }

  void set_processing_priority(int priority) { std::get<3>(score) = priority; }

  std::tuple<double, bool, EcModeScore, int> score;
};

// Information regarding an active source, if that exists.
class SourceInfo {
 public:
  static std::optional<SourceInfo> FromSource(
      blink::MediaStreamAudioSource* source) {
    if (!source) {
      return std::nullopt;
    }

    media::AudioParameters source_parameters = source->GetAudioParameters();
    std::optional<AudioProcessingProperties> properties =
        source->GetAudioProcessingProperties();
    CHECK(properties);

    return SourceInfo(*properties, IsVoiceIsolationInitiallyEnabled(source),
                      source_parameters.channels(),
                      source_parameters.sample_rate(),
                      source_parameters.GetBufferDuration().InSecondsF());
  }

  const AudioProcessingProperties& properties() const { return properties_; }
  bool voice_isolation_available() const { return voice_isolation_available_; }
  int channels() const { return channels_; }
  int sample_rate() const { return sample_rate_; }
  double latency() const { return latency_; }

 private:
  SourceInfo(const AudioProcessingProperties& properties,
             bool voice_isolation_available,
             int channels,
             int sample_rate,
             double latency)
      : properties_(properties),
        voice_isolation_available_(voice_isolation_available),
        channels_(std::move(channels)),
        sample_rate_(std::move(sample_rate)),
        latency_(latency) {}

  const AudioProcessingProperties properties_;

  // Voice isolation is available if it was enabled when the source was created.
  const bool voice_isolation_available_;
  const int channels_;
  const int sample_rate_;
  const double latency_;
};

// Container for each independent boolean constrainable property.
class BooleanContainer {
 public:
  explicit BooleanContainer(BoolSet allowed_values = BoolSet())
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const BooleanConstraint& constraint) {
    allowed_values_ = allowed_values_.Intersection(
        blink::media_constraints::BoolSetFromConstraint(constraint));
    return allowed_values_.IsEmpty() ? constraint.GetName() : nullptr;
  }

  std::tuple<double, bool> SelectSettingsAndScore(
      const BooleanConstraint& constraint,
      bool default_setting) const {
    DCHECK(!IsEmpty());

    if (constraint.HasIdeal() && allowed_values_.Contains(constraint.Ideal())) {
      return std::make_tuple(1.0, constraint.Ideal());
    }

    if (allowed_values_.is_universal()) {
      return std::make_tuple(0.0, default_setting);
    }

    DCHECK_EQ(allowed_values_.elements().size(), 1U);
    return std::make_tuple(0.0, allowed_values_.FirstElement());
  }

  bool IsEmpty() const { return allowed_values_.IsEmpty(); }

 private:
  BoolSet allowed_values_;
};

// Container for each independent string constrainable property.
class StringContainer {
 public:
  explicit StringContainer(StringSet allowed_values = StringSet())
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const StringConstraint& constraint) {
    allowed_values_ = allowed_values_.Intersection(
        blink::media_constraints::StringSetFromConstraint(constraint));
    return allowed_values_.IsEmpty() ? constraint.GetName() : nullptr;
  }

  // Selects the best value from the nonempty |allowed_values_|, subject to
  // |constraint_set.*constraint_member_| and determines the associated fitness.
  // The first selection criteria is inclusion in the constraint's ideal value,
  // followed by equality to |default_value|. There is always a single best
  // value.
  std::tuple<double, std::string> SelectSettingsAndScore(
      const StringConstraint& constraint,
      std::string default_setting) const {
    DCHECK(!IsEmpty());
    if (constraint.HasIdeal()) {
      for (const String& ideal_candidate : constraint.Ideal()) {
        std::string candidate = ideal_candidate.Utf8();
        if (allowed_values_.Contains(candidate)) {
          return std::make_tuple(1.0, candidate);
        }
      }
    }

    std::string setting = allowed_values_.Contains(default_setting)
                              ? default_setting
                              : allowed_values_.FirstElement();

    return std::make_tuple(0.0, setting);
  }

  bool IsEmpty() const { return allowed_values_.IsEmpty(); }

 private:
  StringSet allowed_values_;
};

// Container for each independent numeric constrainable property.
template <class T, class C>
class NumericRangeSetContainer {
 public:
  explicit NumericRangeSetContainer(
      NumericRangeSet<T> allowed_values = NumericRangeSet<T>())
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const C& constraint) {
    auto constraint_set = NumericRangeSet<T>::FromConstraint(constraint);
    allowed_values_ = allowed_values_.Intersection(constraint_set);
    return IsEmpty() ? constraint.GetName() : nullptr;
  }

  // This function will return a fitness with the associated setting.
  // The setting will be the ideal value, if such value is provided and
  // admitted, or the closest value to it.
  // When no ideal is available and |default_setting| is provided, the setting
  // will be |default_setting| or the closest value to it.
  // When |default_setting| is **not** provided, the setting will be a value iff
  // |allowed_values_| contains only a single value, otherwise std::nullopt is
  // returned to signal that it was not possible to make a decision.
  std::tuple<double, std::optional<T>> SelectSettingsAndScore(
      const C& constraint,
      const std::optional<T>& default_setting = std::nullopt) const {
    DCHECK(!IsEmpty());

    if (constraint.HasIdeal()) {
      if (allowed_values_.Contains(constraint.Ideal())) {
        return std::make_tuple(1.0, constraint.Ideal());
      }

      T value = SelectClosestValueTo(constraint.Ideal());
      double fitness = 1.0 - blink::NumericConstraintFitnessDistance(
                                 value, constraint.Ideal());
      return std::make_tuple(fitness, value);
    }

    if (default_setting) {
      if (allowed_values_.Contains(*default_setting)) {
        return std::make_tuple(0.0, *default_setting);
      }

      // If the default value provided is not contained, select the value
      // closest to it.
      return std::make_tuple(0.0, SelectClosestValueTo(*default_setting));
    }

    if (allowed_values_.Min() && allowed_values_.Max() &&
        *allowed_values_.Min() == *allowed_values_.Max()) {
      return std::make_tuple(0.0, *allowed_values_.Min());
    }

    return std::make_tuple(0.0, std::nullopt);
  }

  bool IsEmpty() const { return allowed_values_.IsEmpty(); }

 private:
  T SelectClosestValueTo(T value) const {
    DCHECK(allowed_values_.Min() || allowed_values_.Max());
    DCHECK(!allowed_values_.Contains(value));
    return allowed_values_.Min() && value < *allowed_values_.Min()
               ? *allowed_values_.Min()
               : *allowed_values_.Max();
  }

  NumericRangeSet<T> allowed_values_;
};

using IntegerRangeContainer =
    NumericRangeSetContainer<int, blink::LongConstraint>;
using DoubleRangeContainer =
    NumericRangeSetContainer<double, blink::DoubleConstraint>;

// Container for numeric constrainable properties that allow a fixed set of
// values.
template <class T, class C>
class NumericDiscreteSetContainer {
 public:
  // It's the responsibility of the caller to ensure there are no repeated
  // values.
  explicit NumericDiscreteSetContainer(Vector<T> allowed_values)
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const C& constraint) {
    auto constraint_set = NumericRangeSet<T>::FromConstraint(constraint);
    auto to_remove = std::ranges::remove_if(
        allowed_values_, [&constraint_set](const auto& t) {
          return !constraint_set.Contains(t);
        });
    allowed_values_.erase(to_remove.begin(), to_remove.end());

    return IsEmpty() ? constraint.GetName() : nullptr;
  }

  // This function will return a fitness with the associated setting. The
  // setting will be the ideal value, if ideal is provided and
  // allowed, or the closest value to it (using fitness distance).
  // When no ideal is available and |default_setting| is provided, the setting
  // will be |default_setting| or the closest value to it (using fitness
  // distance).
  // When |default_setting| is **not** provided, the setting will be a value iff
  // |allowed_values_| contains only a single value, otherwise std::nullopt is
  // returned to signal that it was not possible to make a decision.
  std::tuple<double, std::optional<T>> SelectSettingsAndScore(
      const C& constraint,
      const std::optional<T>& default_setting = std::nullopt) const {
    DCHECK(!IsEmpty());

    if (constraint.HasIdeal()) {
      if (allowed_values_.Contains(constraint.Ideal())) {
        return std::make_tuple(1.0, constraint.Ideal());
      }

      T value = SelectClosestValueTo(constraint.Ideal());
      double fitness =
          1.0 - NumericConstraintFitnessDistance(value, constraint.Ideal());
      return std::make_tuple(fitness, value);
    }

    if (default_setting) {
      if (allowed_values_.Contains(*default_setting)) {
        return std::make_tuple(0.0, *default_setting);
      }

      // If the default value provided is not contained, select the value
      // closest to it.
      return std::make_tuple(0.0, SelectClosestValueTo(*default_setting));
    }

    if (allowed_values_.size() == 1) {
      return std::make_tuple(0.0, *allowed_values_.begin());
    }

    return std::make_tuple(0.0, std::nullopt);
  }

  bool IsEmpty() const { return allowed_values_.empty(); }

 private:
  T SelectClosestValueTo(T target) const {
    DCHECK(!IsEmpty());
    T best_value = *allowed_values_.begin();
    double best_distance = HUGE_VAL;
    for (auto value : allowed_values_) {
      double distance = blink::NumericConstraintFitnessDistance(value, target);
      if (distance < best_distance) {
        best_value = value;
        best_distance = distance;
      }
    }
    return best_value;
  }

  Vector<T> allowed_values_;
};

using IntegerDiscreteContainer =
    NumericDiscreteSetContainer<int, blink::LongConstraint>;

EchoCancellationModeSet EchoCancellationModeSetFromConstraint(
    const BooleanOrStringConstraint& constraint,
    AudioCaptureApi api) {
  if (!constraint.HasExact()) {
    return EchoCancellationModeSet::UniversalSet();
  }
  if (constraint.HasExactBoolean()) {
    return EchoCancellationModeSet({constraint.ExactBoolean()
                                        ? EchoCancellationMode::kBrowserDecides
                                        : EchoCancellationMode::kDisabled});
  }
  if (ShouldSupportExtendedEchoCancellationModes(api)) {
    String mode = constraint.ExactString();
    if (mode == kEchoCancellationModeRemoteOnly) {
      return EchoCancellationModeSet({EchoCancellationMode::kRemoteOnly});
    }
    if (mode == kEchoCancellationModeAll) {
      return EchoCancellationModeSet({EchoCancellationMode::kAll});
    }
  }
  return EchoCancellationModeSet::EmptySet();
}

std::optional<EchoCancellationMode> IdealEchoCancellationModeFromConstraint(
    const BooleanOrStringConstraint& constraint,
    AudioCaptureApi api) {
  if (!constraint.HasIdeal()) {
    return std::nullopt;
  }
  if (constraint.HasIdealBoolean()) {
    return constraint.IdealBoolean() ? EchoCancellationMode::kBrowserDecides
                                     : EchoCancellationMode::kDisabled;
  }
  if (ShouldSupportExtendedEchoCancellationModes(api)) {
    CHECK(constraint.HasIdealString());
    String mode = constraint.IdealString();
    if (mode == kEchoCancellationModeRemoteOnly) {
      return EchoCancellationMode::kRemoteOnly;
    }
    if (mode == kEchoCancellationModeAll) {
      return EchoCancellationMode::kAll;
    }
  }
  return std::nullopt;
}

bool IsEnabledEchoCancellationMode(EchoCancellationMode ec_mode) {
  return ec_mode != EchoCancellationMode::kDisabled;
}

// Container to manage the properties related to echo cancellation.
class EchoCancellationContainer {
 public:
  // Default constructor intended to temporarily create an empty object.
  EchoCancellationContainer()
      : ec_allowed_values_(EchoCancellationModeSet::EmptySet()),
        device_parameters_(media::AudioParameters::UnavailableDeviceParams()),
        api_(AudioCaptureApi::kGumMicrophone) {}

  EchoCancellationContainer(Vector<EchoCancellationMode> allowed_values,
                            std::optional<SourceInfo> source_info,
                            AudioCaptureApi api,
                            media::AudioParameters device_parameters,
                            bool is_full_reconfiguration_allowed)
      : ec_allowed_values_(EchoCancellationModeSet(std::move(allowed_values))),
        device_parameters_(device_parameters),
        api_(api) {
    if (!source_info) {
      return;
    }

    // If HW echo cancellation is used, reconfiguration is not always supported
    // and only the current values are allowed. Otherwise, allow all possible
    // values for echo cancellation.
    // TODO(crbug.com/1481032): Consider extending to other platforms. It is not
    // known at the moment what OSes support this behavior.
    const bool is_aec_reconfiguration_supported =
#if BUILDFLAG(IS_CHROMEOS)
        // ChromeOS is currently the only platform where we have confirmed
        // support for simultaneous streams with and without hardware AEC on the
        // same device.
        true;
#elif BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
        // Allowing it when the system echo cancellation is enforced via flag,
        // for evaluation purposes, or when echo cancellation on this device is
        // not platform-provided (since EchoCanceller::From(kDisabled, ...)
        // returns Type::kNone, substitute kBrowserDecides when the active
        // source has kDisabled to check whether enabling default AEC on the
        // device would use platform AEC).
        media::IsSystemEchoCancellationEnforced() ||
        !EchoCanceller::From(
             source_info->properties().echo_cancellation_mode ==
                     EchoCancellationMode::kDisabled
                 ? EchoCancellationMode::kBrowserDecides
                 : source_info->properties().echo_cancellation_mode,
             device_parameters.effects())
             .IsPlatformProvided();
#else
        // Allowing it when the system echo cancellation is enforced via flag,
        // for evaluation purposes.
        media::IsSystemEchoCancellationEnforced() ||
        (source_info->properties().echo_cancellation_mode !=
             EchoCancellationMode::kDisabled &&
         !EchoCanceller::From(source_info->properties(),
                              device_parameters.effects())
              .IsPlatformProvided());
#endif
    if (is_full_reconfiguration_allowed && is_aec_reconfiguration_supported) {
      return;
    }

    ec_allowed_values_ = EchoCancellationModeSet(
        {source_info->properties().echo_cancellation_mode});
  }

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    // Convert the constraints into discrete sets.
    EchoCancellationModeSet ec_set = EchoCancellationModeSetFromConstraint(
        constraint_set.echo_cancellation, api_);

    // Apply echoCancellation constraint.
    ec_allowed_values_ = ec_allowed_values_.Intersection(ec_set);
    return IsEmpty() ? constraint_set.echo_cancellation.GetName() : nullptr;
  }

  std::tuple<Score, EchoCancellationMode> SelectSettingsAndScore(
      const ConstraintSet& constraint_set,
      bool exclude_remote_only) const {
    EchoCancellationMode selected_ec_mode =
        SelectBestEcMode(constraint_set, exclude_remote_only);
    double fitness =
        Fitness(selected_ec_mode, constraint_set.echo_cancellation);
    Score score(fitness);
    score.set_ec_mode_score(GetEcModeScore(selected_ec_mode));
    return std::make_tuple(score, selected_ec_mode);
  }

  bool IsEmpty() const { return ec_allowed_values_.IsEmpty(); }

  bool AreAllAllowedModesIn(const Vector<EchoCancellationMode>& modes) const {
    return !IsEmpty() && !ec_allowed_values_.is_universal() &&
           std::ranges::all_of(ec_allowed_values_.elements(),
                               [&modes](EchoCancellationMode mode) {
                                 return modes.Contains(mode);
                               });
  }

  bool IsStrictlyRemoteOnly() const {
    return AreAllAllowedModesIn({EchoCancellationMode::kRemoteOnly});
  }

  void ExcludeModes(const Vector<EchoCancellationMode>& excluded_modes) {
    Vector<EchoCancellationMode> modes = {
        EchoCancellationMode::kBrowserDecides, EchoCancellationMode::kAll,
        EchoCancellationMode::kRemoteOnly, EchoCancellationMode::kDisabled};
    EraseIf(modes, [&excluded_modes](EchoCancellationMode mode) {
      return excluded_modes.Contains(mode);
    });
    ec_allowed_values_ = ec_allowed_values_.Intersection(
        EchoCancellationModeSet(std::move(modes)));
  }

  void ExcludeRemoteOnly() {
    ExcludeModes({EchoCancellationMode::kRemoteOnly});
  }

  // Audio-processing properties are disabled by default for content capture,
  // or if the |echo_cancellation| constraint is false.
  void UpdateDefaultValues(
      const BooleanOrStringConstraint& echo_cancellation_constraint,
      AudioProcessingProperties* properties) const {
    bool default_audio_processing_value =
        GetDefaultValueForAudioProperties(echo_cancellation_constraint);

    properties->auto_gain_control &= default_audio_processing_value;

    properties->noise_suppression &= default_audio_processing_value;
    properties->voice_isolation = kVoiceIsolationDefaultValue;
  }

  bool GetDefaultValueForAudioProperties(
      const BooleanOrStringConstraint& ec_constraint) const {
    std::optional<EchoCancellationMode> ideal_mode =
        IdealEchoCancellationModeFromConstraint(ec_constraint, api_);
    if (ideal_mode && ec_allowed_values_.Contains(*ideal_mode)) {
      return (api_ != AudioCaptureApi::kExtensionScreenShare) &&
             IsEnabledEchoCancellationMode(*ideal_mode);
    }

    if (ec_allowed_values_.Contains(EchoCancellationMode::kBrowserDecides) ||
        ec_allowed_values_.Contains(EchoCancellationMode::kAll) ||
        ec_allowed_values_.Contains(EchoCancellationMode::kRemoteOnly)) {
      return api_ != AudioCaptureApi::kExtensionScreenShare;
    }

    return false;
  }

  EchoCancellationMode SelectBestEcMode(const ConstraintSet& constraint_set,
                                        bool exclude_remote_only) const {
    CHECK(!IsEmpty());
    EchoCancellationModeSet candidates = ec_allowed_values_;
    if (exclude_remote_only) {
      candidates = candidates.Intersection(EchoCancellationModeSet(
          {EchoCancellationMode::kBrowserDecides, EchoCancellationMode::kAll,
           EchoCancellationMode::kDisabled}));
    }
    CHECK(!candidates.IsEmpty());

    // Try to use an ideal candidate, if supplied.
    std::optional<EchoCancellationMode> ideal_mode =
        IdealEchoCancellationModeFromConstraint(
            constraint_set.echo_cancellation, api_);
    if (ideal_mode && candidates.Contains(*ideal_mode)) {
      return *ideal_mode;
    }

    // If no ideal could be selected and the set contains only one value, pick
    // that one.
    if (candidates.elements().size() == 1) {
      return candidates.FirstElement();
    }

    switch (api_) {
      case AudioCaptureApi::kGumMicrophone:
      case AudioCaptureApi::kOther:
        if (candidates.Contains(EchoCancellationMode::kBrowserDecides)) {
          return EchoCancellationMode::kBrowserDecides;
        }
        if (RuntimeEnabledFeatures::
                GetUserMediaEchoCancellationModesEnabled()) {
          if (candidates.Contains(EchoCancellationMode::kAll)) {
            return EchoCancellationMode::kAll;
          }
          if (candidates.Contains(EchoCancellationMode::kRemoteOnly)) {
            return EchoCancellationMode::kRemoteOnly;
          }
        }
        CHECK(candidates.Contains(EchoCancellationMode::kDisabled));
        return EchoCancellationMode::kDisabled;

      case AudioCaptureApi::kExtensionScreenShare:
        if (candidates.Contains(EchoCancellationMode::kDisabled)) {
          return EchoCancellationMode::kDisabled;
        }
        CHECK(candidates.Contains(EchoCancellationMode::kBrowserDecides));
        return EchoCancellationMode::kBrowserDecides;
    }
  }

 private:
  static Score::EcModeScore GetEcModeScore(EchoCancellationMode ec_type) {
    switch (ec_type) {
      case EchoCancellationMode::kDisabled:
        return Score::EcModeScore::kDisabled;
      case EchoCancellationMode::kBrowserDecides:
        return Score::EcModeScore::kBrowserDecides;
      case EchoCancellationMode::kAll:
        return Score::EcModeScore::kAll;
      case EchoCancellationMode::kRemoteOnly:
        return Score::EcModeScore::kRemoteOnly;
    }
  }

  // This function computes the fitness score of the given |ec_mode|. The
  // fitness is determined by the ideal values of |ec_constraint|. If |ec_mode|
  // satisfies the constraint, the fitness score results in a value of 1, and 0
  // otherwise. If no ideal value is specified, the fitness is 1.
  double Fitness(EchoCancellationMode ec_mode,
                 const BooleanOrStringConstraint& ec_constraint) const {
    std::optional<EchoCancellationMode> ideal_mode =
        IdealEchoCancellationModeFromConstraint(ec_constraint, api_);
    if (!ideal_mode) {
      return 1.0;
    }

    switch (*ideal_mode) {
      case EchoCancellationMode::kBrowserDecides:
        return ec_mode != EchoCancellationMode::kDisabled;
      case EchoCancellationMode::kDisabled:
        return ec_mode == EchoCancellationMode::kDisabled;
      case EchoCancellationMode::kAll:
        return ec_mode == EchoCancellationMode::kAll;
      case EchoCancellationMode::kRemoteOnly:
        return ec_mode == EchoCancellationMode::kRemoteOnly;
    }
  }

  EchoCancellationModeSet ec_allowed_values_;
  media::AudioParameters device_parameters_;
  AudioCaptureApi api_;
};

class AutoGainControlContainer {
 public:
  explicit AutoGainControlContainer(BoolSet allowed_values = BoolSet())
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    BoolSet agc_set = blink::media_constraints::BoolSetFromConstraint(
        constraint_set.auto_gain_control);
    // Apply autoGainControl constraint.
    allowed_values_ = allowed_values_.Intersection(agc_set);
    return IsEmpty() ? constraint_set.auto_gain_control.GetName() : nullptr;
  }

  std::tuple<double, bool> SelectSettingsAndScore(
      const ConstraintSet& constraint_set,
      bool default_setting) const {
    BooleanConstraint agc_constraint = constraint_set.auto_gain_control;

    if (agc_constraint.HasIdeal()) {
      bool agc_ideal = agc_constraint.Ideal();
      if (allowed_values_.Contains(agc_ideal)) {
        return std::make_tuple(1.0, agc_ideal);
      }
    }

    if (allowed_values_.is_universal()) {
      return std::make_tuple(0.0, default_setting);
    }

    return std::make_tuple(0.0, allowed_values_.FirstElement());
  }

  bool IsEmpty() const { return allowed_values_.IsEmpty(); }

 private:
  BoolSet allowed_values_;
};

class VoiceIsolationContainer {
 public:
  // Default constructor intended to temporarily create an empty object.
  explicit VoiceIsolationContainer(BoolSet allowed_values = BoolSet())
      : allowed_values_(std::move(allowed_values)) {}

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    BoolSet voice_isolation_set =
        blink::media_constraints::BoolSetFromConstraint(
            constraint_set.voice_isolation);
    // Apply voice isolation constraint.
    allowed_values_ = allowed_values_.Intersection(voice_isolation_set);
    return IsEmpty() ? constraint_set.voice_isolation.GetName() : nullptr;
  }

  std::tuple<double, VoiceIsolationType> SelectSettingsAndScore(
      const ConstraintSet& constraint_set,
      VoiceIsolationType default_setting) const {
    BooleanConstraint voice_isolation_constraint =
        constraint_set.voice_isolation;

    if (voice_isolation_constraint.HasIdeal() &&
        allowed_values_.Contains(voice_isolation_constraint.Ideal())) {
      VoiceIsolationType voice_isolation_type_ideal =
          voice_isolation_constraint.Ideal()
              ? VoiceIsolationType::kVoiceIsolationEnabled
              : VoiceIsolationType::kVoiceIsolationDisabled;

      return std::make_tuple(1.0, voice_isolation_type_ideal);
    }

    if (allowed_values_.is_universal()) {
      return std::make_tuple(0.0, default_setting);
    }

    VoiceIsolationType voice_isolation_first =
        allowed_values_.FirstElement()
            ? VoiceIsolationType::kVoiceIsolationEnabled
            : VoiceIsolationType::kVoiceIsolationDisabled;

    return std::make_tuple(0.0, voice_isolation_first);
  }

  bool IsEmpty() const { return allowed_values_.IsEmpty(); }

  bool IsStrictlyEnabled() const {
    return allowed_values_.Contains(true) && !allowed_values_.Contains(false);
  }

  void ExcludeEnabled() {
    allowed_values_ = allowed_values_.Intersection(BoolSet({false}));
  }

 private:
  BoolSet allowed_values_;
};

Vector<int> GetApmSupportedChannels(
    const media::AudioParameters& device_params) {
  Vector<int> result;
  // APM always supports mono output;
  result.push_back(1);
  const int channels = device_params.channels();
  if (channels > 1) {
    result.push_back(channels);
  }
  return result;
}

// This container represents the supported audio settings for a given type of
// audio source. In practice, there are three types of sources: processed
// using APM, processed without APM, and unprocessed. Processing using APM has
// two flavors: one for the systems where audio processing is done in the
// renderer, another for the systems where audio processing is done in the
// audio service.
class ProcessingBasedContainer {
 public:
  // Creates an instance of ProcessingBasedContainer for the WebRTC processed
  // source type. The source type allows (a) any type of echo cancellation,
  // though the system echo cancellation type depends on the availability of
  // the related |parameters.effects()|, and (b) any combination of processing
  // properties settings.
  static ProcessingBasedContainer CreateApmProcessedContainer(
      std::optional<SourceInfo> source_info,
      AudioCaptureApi api,
      const media::AudioParameters& device_parameters,
      bool is_full_reconfiguration_allowed,
      std::optional<bool> voice_isolation_value,
      Vector<EchoCancellationMode> ec_modes_disallowing_voice_isolation) {
    Vector<EchoCancellationMode> echo_cancellation_modes;
    echo_cancellation_modes.push_back(EchoCancellationMode::kBrowserDecides);
    if (ShouldSupportExtendedEchoCancellationModes(api)) {
      // kRemoteOnly is not supported on mobile platforms.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
      echo_cancellation_modes.push_back(EchoCancellationMode::kRemoteOnly);
#endif
      if (EchoCanceller::IsSystemWideAecAvailable(
              device_parameters.effects())) {
        echo_cancellation_modes.push_back(EchoCancellationMode::kAll);
      }
    }
    echo_cancellation_modes.push_back(EchoCancellationMode::kDisabled);
    BoolSet voice_isolation_set(
        GetSupportedVoiceIsolationValues(device_parameters.effects()));
    CHECK(!voice_isolation_value.has_value() ||
          voice_isolation_set.Contains(*voice_isolation_value));

#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
    if (!is_full_reconfiguration_allowed) {
      ec_modes_disallowing_voice_isolation.clear();
      // When full reconfiguration is not allowed, the track is bound to the
      // active source and cannot open a separate source:
      // - If the active source was initially started with voice isolation
      //   disabled (`source_info->voice_isolation_available() == false`), voice
      //   isolation cannot be enabled dynamically on it, so restrict
      //   `voice_isolation_set` to `{false}`.
      // - Otherwise, if the device supports voice isolation
      //   (`voice_isolation_set.Contains(true)`) and a sibling track on the
      //   active source holds an `exact` voice isolation constraint
      //   (`voice_isolation_value.has_value()`), restrict `voice_isolation_set`
      //   to that sibling track's value (`{*voice_isolation_value}`).
      if (source_info && !source_info->voice_isolation_available()) {
        voice_isolation_set = BoolSet({false});
      } else if (voice_isolation_set.Contains(true) &&
                 voice_isolation_value.has_value()) {
        voice_isolation_set = BoolSet({*voice_isolation_value});
      }
    }
#else
    ec_modes_disallowing_voice_isolation.clear();
    if (voice_isolation_set.Contains(true) &&
        voice_isolation_value.has_value()) {
      voice_isolation_set = BoolSet({*voice_isolation_value});
    }
#endif
    return ProcessingBasedContainer(
        ProcessingType::kApmProcessed, std::move(echo_cancellation_modes),
        /*auto_gain_control_set=*/BoolSet(),
        /*noise_suppression_set=*/BoolSet(), voice_isolation_set,
        /*sample_size_range=*/IntRangeSet::FromValue(GetSampleSize()),
        /*channels_set=*/GetApmSupportedChannels(device_parameters),
        /*sample_rate_range=*/
        IntRangeSet::FromValue(media::WebRtcAudioProcessingSampleRateHz()),
        source_info, api, device_parameters, is_full_reconfiguration_allowed,
        std::move(ec_modes_disallowing_voice_isolation));
  }

  // Creates an instance of ProcessingBasedContainer for the processed
  // source type. The source type allows (a) either system echo cancellation,
  // if allowed by the |parameters.effects()|, or none, while (b) all
  // processing properties settings cannot be enabled.
  static ProcessingBasedContainer CreateNoApmProcessedContainer(
      std::optional<SourceInfo> source_info,
      AudioCaptureApi api,
      const media::AudioParameters& device_parameters,
      bool is_full_reconfiguration_allowed) {
    BoolSet voice_isolation_set;
#if !BUILDFLAG(IS_CHROMEOS)
    // Voice Isolation is only supported on ChromeOS.
    voice_isolation_set = BoolSet({false});
#endif
    return ProcessingBasedContainer(
        ProcessingType::kNoApmProcessed, {EchoCancellationMode::kDisabled},
        /*auto_gain_control_set=*/BoolSet({false}),
        /*noise_suppression_set=*/BoolSet({false}), voice_isolation_set,
        /*sample_size_range=*/IntRangeSet::FromValue(GetSampleSize()),
        /*channels_set=*/{device_parameters.channels()},
        /*sample_rate_range=*/
        IntRangeSet::FromValue(device_parameters.sample_rate()), source_info,
        api, device_parameters, is_full_reconfiguration_allowed);
  }

  // Creates an instance of ProcessingBasedContainer for the unprocessed
  // source type. The source type allows (a) either system echo cancellation,
  // if allowed by the |parameters.effects()|, or none, while (c) all
  // processing properties settings cannot be enabled.
  static ProcessingBasedContainer CreateUnprocessedContainer(
      std::optional<SourceInfo> source_info,
      AudioCaptureApi api,
      const media::AudioParameters& device_parameters,
      bool is_full_reconfiguration_allowed) {
    return ProcessingBasedContainer(
        ProcessingType::kUnprocessed, {EchoCancellationMode::kDisabled},
        /*auto_gain_control_set=*/BoolSet({false}),
        /*noise_suppression_set=*/BoolSet({false}),
        /*voice_isolation_set=*/BoolSet({false}),
        /*sample_size_range=*/IntRangeSet::FromValue(GetSampleSize()),
        /*channels_set=*/{device_parameters.channels()},
        /*sample_rate_range=*/
        IntRangeSet::FromValue(device_parameters.sample_rate()), source_info,
        api, device_parameters, is_full_reconfiguration_allowed);
  }

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    for (const char* failed_constraint_name : {
             echo_cancellation_container_.ApplyConstraintSet(constraint_set),
             auto_gain_control_container_.ApplyConstraintSet(constraint_set),
             voice_isolation_container_.ApplyConstraintSet(constraint_set),
             sample_size_container_.ApplyConstraintSet(
                 constraint_set.sample_size),
             channels_container_.ApplyConstraintSet(
                 constraint_set.channel_count),
             sample_rate_container_.ApplyConstraintSet(
                 constraint_set.sample_rate),
             latency_container_.ApplyConstraintSet(constraint_set.latency),
             noise_suppression_container_.ApplyConstraintSet(
                 constraint_set.noise_suppression),
         }) {
      if (failed_constraint_name) {
        return failed_constraint_name;
      }
    }

    // Cross-constraint pruning between `echo_cancellation` and
    // `voice_isolation` (see resolution matrix in `SelectSettingsAndScore`):
    // `voice_isolation = true` cannot be paired with:
    //   1. `EchoCancellationMode::kRemoteOnly` (Voice Isolation runs in the
    //      Audio Service, whereas Remote-Only AEC runs in the Renderer).
    //   2. Any mode in `ec_modes_disallowing_voice_isolation_` (an active
    //      source's EC mode on the device, started with voice isolation
    //      enabled, with a track reconfigured to `voiceIsolation: {exact:
    //      false}`; selecting both would reuse that source and conflict with
    //      that constraint).
    Vector<EchoCancellationMode> modes_disallowing_voice_isolation =
        ec_modes_disallowing_voice_isolation_;
    modes_disallowing_voice_isolation.push_back(
        EchoCancellationMode::kRemoteOnly);
    const bool ec_strictly_disallows_voice_isolation =
        echo_cancellation_container_.AreAllAllowedModesIn(
            modes_disallowing_voice_isolation);

    if (ec_strictly_disallows_voice_isolation) {
      voice_isolation_container_.ExcludeEnabled();
      if (voice_isolation_container_.IsEmpty()) {
        return constraint_set.voice_isolation.GetName();
      }
    } else if (voice_isolation_container_.IsStrictlyEnabled()) {
      echo_cancellation_container_.ExcludeModes(
          modes_disallowing_voice_isolation);
      CHECK(!echo_cancellation_container_.IsEmpty());
    }

    return nullptr;
  }

  std::tuple<Score,
             AudioProcessingProperties,
             std::optional<int> /* requested_buffer_size */,
             int /* num_channels */>
  SelectSettingsAndScore(const ConstraintSet& constraint_set,
                         const media::AudioParameters& parameters) const {
    DCHECK(!IsEmpty());

    Score score(0.0);
    double sub_score(0.0);

    std::tie(sub_score, std::ignore) =
        sample_size_container_.SelectSettingsAndScore(
            constraint_set.sample_size, GetSampleSize());
    score += sub_score;

    std::optional<int> num_channels;
    std::tie(sub_score, num_channels) =
        channels_container_.SelectSettingsAndScore(constraint_set.channel_count,
                                                   /*default_setting=*/1);
    DCHECK(num_channels);
    score += sub_score;

    std::optional<int> sample_size;
    std::tie(sub_score, sample_size) =
        sample_rate_container_.SelectSettingsAndScore(
            constraint_set.sample_rate);
    DCHECK(sample_size != std::nullopt);
    score += sub_score;

    std::optional<double> latency;
    std::tie(sub_score, latency) =
        latency_container_.SelectSettingsAndScore(constraint_set.latency);
    score += sub_score;

    // Only request an explicit change to the buffer size for the unprocessed
    // container, and only if it's based on a specific user constraint.
    std::optional<int> requested_buffer_size;
    if (processing_type_ == ProcessingType::kUnprocessed && latency &&
        !constraint_set.latency.IsUnconstrained()) {
      auto [min_buffer_size, max_buffer_size] =
          GetMinMaxBufferSizesForAudioParameters(parameters);
      // The device's default buffer size is not guaranteed to lie within its
      // reported hardware limits (e.g. when overridden with
      // `--audio-buffer-size` or by a driver reporting an inconsistent
      // default), so clamp it to satisfy the `GetExactBufferSize()`
      // preconditions.
      const int hardware_buffer_size = std::clamp(
          parameters.frames_per_buffer(), min_buffer_size, max_buffer_size);
      requested_buffer_size = media::AudioLatency::GetExactBufferSize(
          base::Seconds(*latency), parameters.sample_rate(),
          hardware_buffer_size, min_buffer_size, max_buffer_size,
          max_buffer_size);
    }

    AudioProcessingProperties properties;

    // Update the default settings for each audio-processing properties
    // according to |echo_cancellation| and whether the source considered is
    // device capture.
    echo_cancellation_container_.UpdateDefaultValues(
        constraint_set.echo_cancellation, &properties);

    // ApplyConstraintSet guarantees that contradictory exact constraints were
    // eliminated before reaching scoring.
    if (voice_isolation_container_.IsStrictlyEnabled()) {
      CHECK(!echo_cancellation_container_.IsStrictlyRemoteOnly());
    }
    if (echo_cancellation_container_.IsStrictlyRemoteOnly()) {
      CHECK(!voice_isolation_container_.IsStrictlyEnabled());
    }

    // Voice Isolation requires ML processing in the Audio Service, whereas
    // Remote-Only Echo Cancellation requires WebRTC playout reference audio
    // available only in the Renderer process. Since APM cannot execute in both
    // processes simultaneously, their combination is resolved as follows:
    //
    // 1. exact VI=true + exact AEC="remote-only":
    //    Rejected with OverconstrainedError (handled in ApplyConstraintSet).
    // 2. exact VI=true + ideal AEC="remote-only":
    //    VI is enabled; "remote-only" AEC is excluded and relaxes to
    //    kBrowserDecides.
    // 3. ideal VI=true + exact AEC="remote-only":
    //    AEC is "remote-only"; VI is forced to kVoiceIsolationDisabled.
    // 4. ideal VI=true + ideal AEC="remote-only":
    //    VI takes precedence and enables; AEC relaxes to kBrowserDecides.
    // 5. exact/ideal VI=false + ideal AEC="remote-only":
    //    VI remains disabled; "remote-only" AEC is selected.
    // 6. VI=true + AEC="all" or AEC=false:
    //    Both are satisfied (both run in the Audio Service).

    // Voice Isolation runs in the Audio Service and cannot run concurrently
    // with Remote-Only Echo Cancellation (Renderer), so select Voice Isolation
    // before Echo Cancellation.
    // However, if an active source on the device, started with voice isolation
    // enabled, has a track reconfigured to `voiceIsolation: {exact: false}`,
    // and `echoCancellation` will resolve to that source's mode (in
    // `ec_modes_disallowing_voice_isolation_`), enabling voice isolation would
    // reuse that source and conflict with that `exact: false` constraint. In
    // that case, exclude `voice_isolation = true` so ideal
    // `voiceIsolation: true` downgrades to disabled (opening a separate
    // source), while still allowing `voice_isolation = true` when
    // `echoCancellation` prefers a different mode.
    VoiceIsolationContainer voice_isolation_container =
        voice_isolation_container_;
    if (!ec_modes_disallowing_voice_isolation_.empty() &&
        !echo_cancellation_container_.IsStrictlyRemoteOnly() &&
        ec_modes_disallowing_voice_isolation_.Contains(
            echo_cancellation_container_.SelectBestEcMode(
                constraint_set, /*exclude_remote_only=*/true))) {
      voice_isolation_container.ExcludeEnabled();
      CHECK(!voice_isolation_container.IsEmpty());
    }
    std::tie(sub_score, properties.voice_isolation) =
        voice_isolation_container.SelectSettingsAndScore(
            constraint_set, properties.voice_isolation);
    score += sub_score;

    // If Voice Isolation is enabled, exclude Remote-Only Echo Cancellation.
    bool exclude_remote_only =
        (properties.voice_isolation ==
         AudioProcessingProperties::VoiceIsolationType::kVoiceIsolationEnabled);

    Score ec_score(0.0);
    std::tie(ec_score, properties.echo_cancellation_mode) =
        echo_cancellation_container_.SelectSettingsAndScore(
            constraint_set, exclude_remote_only);
    score += ec_score;

    std::tie(sub_score, properties.auto_gain_control) =
        auto_gain_control_container_.SelectSettingsAndScore(
            constraint_set, properties.auto_gain_control);
    score += sub_score;

    std::tie(sub_score, properties.noise_suppression) =
        noise_suppression_container_.SelectSettingsAndScore(
            constraint_set.noise_suppression, properties.noise_suppression);
    score += sub_score;

    // Voice Isolation and Remote-Only AEC cannot execute concurrently.
    CHECK(!(properties.voice_isolation ==
                AudioProcessingProperties::VoiceIsolationType::
                    kVoiceIsolationEnabled &&
            properties.echo_cancellation_mode ==
                EchoCancellationMode::kRemoteOnly));

    score.set_processing_priority(
        GetProcessingPriority(constraint_set.echo_cancellation));
    return std::make_tuple(score, properties, requested_buffer_size,
                           *num_channels);
  }

  // The ProcessingBasedContainer is considered empty if at least one of the
  // containers owned by it is empty.
  bool IsEmpty() const {
    return voice_isolation_container_.IsEmpty() ||
           echo_cancellation_container_.IsEmpty() ||
           auto_gain_control_container_.IsEmpty() ||
           noise_suppression_container_.IsEmpty() ||
           sample_size_container_.IsEmpty() || channels_container_.IsEmpty() ||
           sample_rate_container_.IsEmpty() || latency_container_.IsEmpty();
  }

  ProcessingType processing_type() const { return processing_type_; }

 private:
  // Private constructor intended to instantiate different variants of this
  // class based on the initial values provided. The appropriate way to
  // instantiate this class is via the three factory methods provided.
  ProcessingBasedContainer(
      ProcessingType processing_type,
      Vector<EchoCancellationMode> echo_cancellation_modes,
      BoolSet auto_gain_control_set,
      BoolSet noise_suppression_set,
      BoolSet voice_isolation_set,
      IntRangeSet sample_size_range,
      Vector<int> channels_set,
      IntRangeSet sample_rate_range,
      std::optional<SourceInfo> source_info,
      AudioCaptureApi api,
      media::AudioParameters device_parameters,
      bool is_full_reconfiguration_allowed,
      Vector<EchoCancellationMode> ec_modes_disallowing_voice_isolation = {})
      : processing_type_(processing_type),
        ec_modes_disallowing_voice_isolation_(
            std::move(ec_modes_disallowing_voice_isolation)),
        sample_size_container_(sample_size_range),
        channels_container_(std::move(channels_set)),
        sample_rate_container_(sample_rate_range),
        latency_container_(
            GetAllowedLatency(processing_type, device_parameters)) {
    // If the device parameters indicate that system echo cancellation is
    // available, add support for it to `echo_cancellation_modes`.
    if (EchoCanceller::IsPlatformAecAvailable(device_parameters.effects())) {
      if (!std::ranges::contains(echo_cancellation_modes,
                                 EchoCancellationMode::kBrowserDecides)) {
        echo_cancellation_modes.push_back(
            EchoCancellationMode::kBrowserDecides);
      }
      if (ShouldSupportExtendedEchoCancellationModes(api) &&
          !std::ranges::contains(echo_cancellation_modes,
                                 EchoCancellationMode::kAll)) {
        echo_cancellation_modes.push_back(EchoCancellationMode::kAll);
      }
    }
    echo_cancellation_container_ = EchoCancellationContainer(
        std::move(echo_cancellation_modes), source_info, api, device_parameters,
        is_full_reconfiguration_allowed);

    auto_gain_control_container_ =
        AutoGainControlContainer(auto_gain_control_set);

    voice_isolation_container_ = VoiceIsolationContainer(voice_isolation_set);

    noise_suppression_container_ = BooleanContainer(noise_suppression_set);

    // Allow the full set of supported values when the device is not open or
    // when the candidate settings would open the device using an unprocessed
    // source.
    if (!source_info || (is_full_reconfiguration_allowed &&
                         processing_type_ == ProcessingType::kUnprocessed)) {
      return;
    }

    // If the device is already opened, restrict supported values for
    // non-reconfigurable settings to what is already configured. The
    // rationale for this is that opening multiple instances of the APM is
    // costly.
    // TODO(crbug.com/1147928): Consider removing this restriction.
    auto_gain_control_container_ = AutoGainControlContainer(
        BoolSet({source_info->properties().auto_gain_control}));

    noise_suppression_container_ = BooleanContainer(
        BoolSet({source_info->properties().noise_suppression}));

    channels_container_ = IntegerDiscreteContainer({source_info->channels()});
    sample_rate_container_ = IntegerRangeContainer(
        IntRangeSet::FromValue(source_info->sample_rate()));
    latency_container_ =
        DoubleRangeContainer(DoubleRangeSet::FromValue(source_info->latency()));
  }

  // The allowed latency is expressed in a range latencies in seconds.
  static const DoubleRangeSet GetAllowedLatency(
      ProcessingType processing_type,
      const media::AudioParameters& device_parameters) {
    double fallback_latency =
        static_cast<double>(blink::kFallbackAudioLatencyMs) / 1000;
    double device_latency = device_parameters.GetBufferDuration().InSecondsF();
    double allowed_latency = device_parameters.frames_per_buffer() > 0
                                 ? device_latency
                                 : fallback_latency;
    switch (processing_type) {
      case ProcessingType::kApmProcessed:
        return DoubleRangeSet::FromValue(fallback_latency);
      case ProcessingType::kNoApmProcessed:
        return DoubleRangeSet::FromValue(allowed_latency);
      case ProcessingType::kUnprocessed:
        auto [min_latency, max_latency] =
            GetMinMaxLatenciesForAudioParameters(device_parameters);
        return DoubleRangeSet(min_latency, max_latency);
    }
  }

  // The priority of each processing-based container depends on the default
  // value assigned to the audio processing properties. When the value is true
  // the preference gives higher priority to the WebRTC processing.
  // On the contrary, if the value is false the preference is flipped towards
  // the option without processing.
  int GetProcessingPriority(
      const BooleanOrStringConstraint& ec_constraint) const {
    bool use_processing_by_default =
        echo_cancellation_container_.GetDefaultValueForAudioProperties(
            ec_constraint);

    switch (processing_type_) {
      case ProcessingType::kUnprocessed:
        return use_processing_by_default ? 1 : 3;
      case ProcessingType::kNoApmProcessed:
        return 2;
      case ProcessingType::kApmProcessed:
        return use_processing_by_default ? 3 : 1;
    }
  }

  ProcessingType processing_type_;
  // EchoCancellationModes on this device that have an active source, started
  // with voice isolation enabled, with a track reconfigured to
  // `voiceIsolation: {exact: false}`. Selecting any of these modes together
  // with `voice_isolation = true` is disallowed because it would reuse that
  // source and conflict with that constraint.
  Vector<EchoCancellationMode> ec_modes_disallowing_voice_isolation_;
  EchoCancellationContainer echo_cancellation_container_;
  AutoGainControlContainer auto_gain_control_container_;
  BooleanContainer noise_suppression_container_;
  VoiceIsolationContainer voice_isolation_container_;
  IntegerRangeContainer sample_size_container_;
  IntegerDiscreteContainer channels_container_;
  IntegerRangeContainer sample_rate_container_;
  DoubleRangeContainer latency_container_;
};

// Container for the constrainable properties of a single audio device.
class DeviceContainer {
 public:
  DeviceContainer(const AudioDeviceCaptureCapability& capability,
                  mojom::blink::MediaStreamType stream_type,
                  AudioCaptureApi api,
                  bool is_full_reconfiguration_allowed,
                  const MediaStreamAudioTrack* current_track = nullptr)
      : device_parameters_(capability.Parameters()) {
    if (!capability.DeviceID().empty()) {
      device_id_container_ =
          StringContainer(StringSet({capability.DeviceID().Utf8()}));
    }

    if (!capability.GroupID().empty()) {
      group_id_container_ =
          StringContainer(StringSet({capability.GroupID().Utf8()}));
    }

    // If the device is in use, a source will be provided. If reconfiguration
    // is not allowed (e.g., for applyConstraints), the containers are
    // restricted to match the active source's settings. Otherwise, we can
    // still open new sources of different types (e.g., an unprocessed source
    // alongside a processed one).
    std::optional<SourceInfo> source_info =
        SourceInfo::FromSource(capability.source());

    // Three variations of the processing-based container. Each variant is
    // associated to a different type of audio processing configuration,
    // namely unprocessed, processed by WebRTC, or processed by other means.
    std::optional<bool> voice_isolation_value =
        capability.GetVoiceIsolationExactConstraint(current_track);

    bool add_unprocessed = true;
    bool add_no_apm_processed = true;
    bool add_apm_processed = true;

    // If reconfiguration is not allowed (e.g., for applyConstraints on an
    // existing or cloned track), we must restrict the candidate containers
    // to the active source's processing type. This ensures we don't try to
    // transition the track to a different source type (which is not allowed
    // and would bypass exact constraint checks on sibling tracks).
    if (!is_full_reconfiguration_allowed && source_info) {
      if (capability.source()->IsProcessedSource()) {
        add_unprocessed = false;
        if (capability.source()->IsApmProcessedSource()) {
          add_no_apm_processed = false;
        } else {
          add_apm_processed = false;
        }
      } else {
        add_no_apm_processed = false;
        add_apm_processed = false;
      }
    }

    if (add_unprocessed) {
      processing_based_containers_.push_back(
          ProcessingBasedContainer::CreateUnprocessedContainer(
              source_info, api, device_parameters_,
              is_full_reconfiguration_allowed));
    }
    if (add_no_apm_processed) {
      processing_based_containers_.push_back(
          ProcessingBasedContainer::CreateNoApmProcessedContainer(
              source_info, api, device_parameters_,
              is_full_reconfiguration_allowed));
    }
    if (add_apm_processed) {
      processing_based_containers_.push_back(
          ProcessingBasedContainer::CreateApmProcessedContainer(
              source_info, api, device_parameters_,
              is_full_reconfiguration_allowed, voice_isolation_value,
              capability.ec_modes_disallowing_voice_isolation()));
    }
#if DCHECK_IS_ON()
    size_t expected_size = 3u;
    if (!is_full_reconfiguration_allowed && source_info) {
      expected_size = 1u;
    }
    DCHECK_EQ(processing_based_containers_.size(), expected_size);
    for (const auto& container : processing_based_containers_) {
      DCHECK(!container.IsEmpty());
    }
#endif

    if (!source_info) {
      return;
    }

    blink::MediaStreamAudioSource* source = capability.source();
    boolean_containers_[kDisableLocalEcho] =
        BooleanContainer(BoolSet({source->disable_local_echo()}));

    boolean_containers_[kRenderToAssociatedSink] =
        BooleanContainer(BoolSet({source->RenderToAssociatedSinkEnabled()}));

#if DCHECK_IS_ON()
    for (const auto& container : boolean_containers_) {
      DCHECK(!container.IsEmpty());
    }
#endif
  }

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    const char* failed_constraint_name;

    failed_constraint_name =
        device_id_container_.ApplyConstraintSet(constraint_set.device_id);
    if (failed_constraint_name) {
      return failed_constraint_name;
    }

    failed_constraint_name =
        group_id_container_.ApplyConstraintSet(constraint_set.group_id);
    if (failed_constraint_name) {
      return failed_constraint_name;
    }

    for (const auto& info : kBooleanPropertyContainerInfoMap) {
      failed_constraint_name =
          boolean_containers_[info.index].ApplyConstraintSet(
              constraint_set.*(info.constraint_member));
      if (failed_constraint_name) {
        return failed_constraint_name;
      }
    }

    // For each processing based container, apply the constraints and only fail
    // if all of them failed.
    auto to_remove = std::ranges::remove_if(
        processing_based_containers_,
        [&constraint_set, &failed_constraint_name](auto& t) {
          DCHECK(!t.IsEmpty());
          failed_constraint_name = t.ApplyConstraintSet(constraint_set);
          return !!failed_constraint_name;
        });
    processing_based_containers_.erase(to_remove.begin(), to_remove.end());

    if (processing_based_containers_.empty()) {
      DCHECK_NE(failed_constraint_name, nullptr);
      return failed_constraint_name;
    }

    return nullptr;
  }

  std::tuple<Score, AudioCaptureSettings> SelectSettingsAndScore(
      const ConstraintSet& constraint_set,
      bool is_destkop_source,
      std::string default_device_id) const {
    DCHECK(!IsEmpty());
    Score score(0.0);

    auto [sub_score, device_id] = device_id_container_.SelectSettingsAndScore(
        constraint_set.device_id, default_device_id);
    score += sub_score;

    std::tie(sub_score, std::ignore) =
        group_id_container_.SelectSettingsAndScore(constraint_set.group_id,
                                                   std::string());
    score += sub_score;

    bool disable_local_echo;
    std::tie(sub_score, disable_local_echo) =
        boolean_containers_[kDisableLocalEcho].SelectSettingsAndScore(
            constraint_set.disable_local_echo, !is_destkop_source);
    score += sub_score;

    bool render_to_associated_sink;
    std::tie(sub_score, render_to_associated_sink) =
        boolean_containers_[kRenderToAssociatedSink].SelectSettingsAndScore(
            constraint_set.render_to_associated_sink, false);
    score += sub_score;

    // To determine which properties to use, we have to compare and compute the
    // scores of each properties set and use the best performing one. In this
    // loop we are also determining the best settings that should be applied to
    // the best performing candidate.
    Score best_score(-1.0);
    AudioProcessingProperties best_properties;
    const ProcessingBasedContainer* best_container = nullptr;
    std::optional<int> best_requested_buffer_size;
    int best_num_channels = 1;
    for (const auto& container : processing_based_containers_) {
      if (container.IsEmpty()) {
        continue;
      }

      auto [container_score, container_properties, requested_buffer_size,
            num_channels] =
          container.SelectSettingsAndScore(constraint_set, device_parameters_);
      if (container_score > best_score) {
        best_score = container_score;
        best_properties = container_properties;
        best_container = &container;
        best_requested_buffer_size = requested_buffer_size;
        best_num_channels = num_channels;
      }
    }

    DCHECK_NE(best_container, nullptr);
    score += best_score;

    // The score at this point can be considered complete only when the settings
    // are compared against the default device id, which is used as arbitrator
    // in case multiple candidates are available.
    return std::make_tuple(
        score, AudioCaptureSettings(
                   device_id, best_requested_buffer_size, disable_local_echo,
                   render_to_associated_sink, best_container->processing_type(),
                   best_properties, best_num_channels));
  }

  // The DeviceContainer is considered empty if at least one of the
  // containers owned is empty.
  bool IsEmpty() const {
    DCHECK(!boolean_containers_.empty());

    for (auto& container : boolean_containers_) {
      if (container.IsEmpty()) {
        return true;
      }
    }

    return device_id_container_.IsEmpty() || group_id_container_.IsEmpty();
  }

 private:
  enum BooleanContainerId {
    kDisableLocalEcho,
    kRenderToAssociatedSink,
    kNumBooleanContainerIds
  };

  // This struct groups related fields or entries from
  // DeviceContainer::boolean_containers_ and MediaTrackConstraintSetPlatform.
  struct BooleanPropertyContainerInfo {
    BooleanContainerId index;
    BooleanConstraint ConstraintSet::* constraint_member;
  };

  static constexpr BooleanPropertyContainerInfo
      kBooleanPropertyContainerInfoMap[] = {
          {kDisableLocalEcho, &ConstraintSet::disable_local_echo},
          {kRenderToAssociatedSink, &ConstraintSet::render_to_associated_sink}};

  media::AudioParameters device_parameters_;
  StringContainer device_id_container_;
  StringContainer group_id_container_;
  std::array<BooleanContainer, kNumBooleanContainerIds> boolean_containers_;
  Vector<ProcessingBasedContainer> processing_based_containers_;
};

constexpr DeviceContainer::BooleanPropertyContainerInfo
    DeviceContainer::kBooleanPropertyContainerInfoMap[];

// This class represents a set of possible candidate settings.  The
// SelectSettings algorithm starts with a set containing all possible candidates
// based on system/hardware capabilities and/or allowed values for supported
// properties. The set is then reduced progressively as the basic and advanced
// constraint sets are applied. In the end, if the set of candidates is empty,
// SelectSettings fails. If not, the ideal values (if any) or tie breaker rules
// are used to select the final settings based on the candidates that survived
// the application of the constraint sets. This class is implemented as a
// collection of more specific sets for the various supported properties. If any
// of the specific sets is empty, the whole CandidatesContainer is considered
// empty as well.
class CandidatesContainer {
 public:
  CandidatesContainer(const AudioDeviceCaptureCapabilities& capabilities,
                      mojom::blink::MediaStreamType stream_type,
                      std::string& media_stream_source,
                      std::string& default_device_id,
                      bool is_full_reconfiguration_allowed,
                      const MediaStreamAudioTrack* current_track = nullptr)
      : default_device_id_(default_device_id) {
    AudioCaptureApi api = GetAudioCaptureApi(stream_type, media_stream_source);
    for (const auto& capability : capabilities) {
      devices_.emplace_back(capability, stream_type, api,
                            is_full_reconfiguration_allowed, current_track);
      DCHECK(!devices_.back().IsEmpty());
    }
  }

  const char* ApplyConstraintSet(const ConstraintSet& constraint_set) {
    const char* latest_failed_constraint_name = nullptr;
    auto to_remove = std::ranges::remove_if(
        devices_, [&constraint_set, &latest_failed_constraint_name](auto& t) {
          DCHECK(!t.IsEmpty());
          const auto* failed_constraint_name =
              t.ApplyConstraintSet(constraint_set);
          if (failed_constraint_name) {
            latest_failed_constraint_name = failed_constraint_name;
          }
          return !!failed_constraint_name;
        });
    devices_.erase(to_remove.begin(), to_remove.end());
    return IsEmpty() ? latest_failed_constraint_name : nullptr;
  }

  std::tuple<Score, AudioCaptureSettings> SelectSettingsAndScore(
      const ConstraintSet& constraint_set,
      bool is_desktop_source) const {
    DCHECK(!IsEmpty());
    // Make a copy of the settings initially provided, to track the default
    // settings.
    AudioCaptureSettings best_settings;
    Score best_score(-1.0);
    for (const auto& candidate : devices_) {
      auto [score, settings] = candidate.SelectSettingsAndScore(
          constraint_set, is_desktop_source, default_device_id_);

      score += default_device_id_ == settings.device_id();
      if (score > best_score) {
        best_score = score;
        best_settings = std::move(settings);
      }
    }
    return std::make_tuple(best_score, best_settings);
  }

  bool IsEmpty() const { return devices_.empty(); }

 private:
  std::string default_device_id_;
  Vector<DeviceContainer> devices_;
};

std::string GetMediaStreamSource(const MediaConstraints& constraints) {
  std::string source;
  if (constraints.Basic().media_stream_source.HasIdeal() &&
      constraints.Basic().media_stream_source.Ideal().size() > 0) {
    source = constraints.Basic().media_stream_source.Ideal()[0].Utf8();
  }
  if (constraints.Basic().media_stream_source.HasExact() &&
      constraints.Basic().media_stream_source.Exact().size() > 0) {
    source = constraints.Basic().media_stream_source.Exact()[0].Utf8();
  }

  return source;
}

}  // namespace

V8UnionBooleanOrString* EchoCancellationModeToBooleanOrString(
    EchoCancellationMode mode) {
  switch (mode) {
    case EchoCancellationMode::kDisabled:
      return MakeGarbageCollected<V8UnionBooleanOrString>(false);
    case EchoCancellationMode::kBrowserDecides:
      return MakeGarbageCollected<V8UnionBooleanOrString>(true);
    case EchoCancellationMode::kAll:
      return MakeGarbageCollected<V8UnionBooleanOrString>(
          String(kEchoCancellationModeAll));
    case EchoCancellationMode::kRemoteOnly:
      return MakeGarbageCollected<V8UnionBooleanOrString>(
          String(kEchoCancellationModeRemoteOnly));
  }
}

Vector<EchoCancellationMode> GetSupportedEchoCancellationModes(
    int platform_effects,
    mojom::blink::MediaStreamType type) {
  Vector<EchoCancellationMode> result = {EchoCancellationMode::kBrowserDecides,
                                         EchoCancellationMode::kDisabled};
  if (RuntimeEnabledFeatures::GetUserMediaEchoCancellationModesEnabled() &&
      type == mojom::blink::MediaStreamType::DEVICE_AUDIO_CAPTURE) {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    result.push_back(EchoCancellationMode::kRemoteOnly);
#endif
    if (EchoCanceller::IsSystemWideAecAvailable(platform_effects)) {
      result.push_back(EchoCancellationMode::kAll);
    }
  }
  return result;
}

Vector<bool> GetSupportedVoiceIsolationValues(int platform_effects) {
  if (IsVoiceIsolationSupported() &&
      (platform_effects & media::AudioParameters::VOICE_ISOLATION_SUPPORTED)) {
    return {true, false};
  }
  return {false};
}

bool IsVoiceIsolationInitiallyEnabled(
    const MediaStreamAudioSource* audio_source) {
  std::optional<AudioProcessingProperties> initial_properties =
      audio_source ? audio_source->GetInitialAudioProcessingProperties()
                   : std::nullopt;
  return initial_properties &&
         initial_properties->voice_isolation ==
             AudioProcessingProperties::VoiceIsolationType::
                 kVoiceIsolationEnabled;
}

std::optional<bool> GetSiblingVoiceIsolationExactConstraint(
    const MediaStreamAudioSource* source,
    const MediaStreamAudioTrack* excluding_track) {
  if (!source) {
    return std::nullopt;
  }
  for (MediaStreamAudioTrack* track : source->GetTracks()) {
    if (track == excluding_track) {
      continue;
    }
    std::optional<bool> voice_isolation =
        track->VoiceIsolationExactConstraint();
    if (voice_isolation.has_value()) {
      return voice_isolation;
    }
  }
  return std::nullopt;
}

std::optional<EchoCancellationMode> GetEcModeDisallowingVoiceIsolation(
    const MediaStreamAudioSource* source) {
  CHECK(source);
#if BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  if (IsVoiceIsolationInitiallyEnabled(source) &&
      GetSiblingVoiceIsolationExactConstraint(source) == false) {
    if (std::optional<AudioProcessingProperties> properties =
            source->GetAudioProcessingProperties()) {
      return properties->echo_cancellation_mode;
    }
  }
#endif
  return std::nullopt;
}

bool IsVoiceIsolationSupported() {
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(CHROME_WIDE_ECHO_CANCELLATION)
  return true;
#else
  return false;
#endif
}

AudioDeviceCaptureCapability::AudioDeviceCaptureCapability()
    : parameters_(media::AudioParameters::UnavailableDeviceParams()) {}

AudioDeviceCaptureCapability::AudioDeviceCaptureCapability(
    blink::MediaStreamAudioSource* source)
    : source_(source) {
  if (std::optional<EchoCancellationMode> ec_mode =
          GetEcModeDisallowingVoiceIsolation(source_)) {
    ec_modes_disallowing_voice_isolation_.push_back(*ec_mode);
  }
}

AudioDeviceCaptureCapability::AudioDeviceCaptureCapability(
    blink::MediaStreamAudioSource* source,
    Vector<EchoCancellationMode> ec_modes_disallowing_voice_isolation)
    : source_(source),
      ec_modes_disallowing_voice_isolation_(
          std::move(ec_modes_disallowing_voice_isolation)) {}

AudioDeviceCaptureCapability::AudioDeviceCaptureCapability(
    String device_id,
    String group_id,
    const media::AudioParameters& parameters)
    : device_id_(std::move(device_id)),
      group_id_(std::move(group_id)),
      parameters_(parameters) {
  DCHECK(!device_id_.empty());
}

AudioDeviceCaptureCapability::AudioDeviceCaptureCapability(
    const AudioDeviceCaptureCapability&) = default;

AudioDeviceCaptureCapability& AudioDeviceCaptureCapability::operator=(
    const AudioDeviceCaptureCapability&) = default;

String AudioDeviceCaptureCapability::DeviceID() const {
  return source_ ? String(source_->device().id.data()) : device_id_;
}

String AudioDeviceCaptureCapability::GroupID() const {
  return source_ && source_->device().group_id
             ? String(source_->device().group_id->data())
             : group_id_;
}

const media::AudioParameters& AudioDeviceCaptureCapability::Parameters() const {
  return source_ ? source_->device().input : parameters_;
}

std::optional<bool>
AudioDeviceCaptureCapability::GetVoiceIsolationExactConstraint(
    const MediaStreamAudioTrack* current_track) const {
  return GetSiblingVoiceIsolationExactConstraint(source_, current_track);
}

AudioCaptureSettings SelectSettingsAudioCapture(
    const AudioDeviceCaptureCapabilities& capabilities,
    const MediaConstraints& constraints,
    mojom::blink::MediaStreamType stream_type,
    bool is_full_reconfiguration_allowed,
    const MediaStreamAudioTrack* current_track) {
  if (capabilities.empty()) {
    return AudioCaptureSettings();
  }

  std::string media_stream_source = GetMediaStreamSource(constraints);
  std::string default_device_id;
  AudioCaptureApi api = GetAudioCaptureApi(stream_type, media_stream_source);
  if ((api != AudioCaptureApi::kExtensionScreenShare) &&
      !capabilities.empty()) {
    default_device_id = capabilities.begin()->DeviceID().Utf8();
  }

  CandidatesContainer candidates(
      capabilities, stream_type, media_stream_source, default_device_id,
      is_full_reconfiguration_allowed, current_track);
  DCHECK(!candidates.IsEmpty());

  auto* failed_constraint_name =
      candidates.ApplyConstraintSet(constraints.Basic());
  if (failed_constraint_name) {
    return AudioCaptureSettings(failed_constraint_name);
  }

  for (const auto& advanced_set : constraints.Advanced()) {
    CandidatesContainer copy = candidates;
    failed_constraint_name = candidates.ApplyConstraintSet(advanced_set);
    if (failed_constraint_name) {
      candidates = std::move(copy);
    }
  }
  DCHECK(!candidates.IsEmpty());

  // Score is ignored as it is no longer needed.
  AudioCaptureSettings settings;
  std::tie(std::ignore, settings) = candidates.SelectSettingsAndScore(
      constraints.Basic(),
      media_stream_source == blink::kMediaStreamSourceDesktop);

  return settings;
}

AudioCaptureSettings SelectSettingsAudioCapture(
    blink::MediaStreamAudioSource* source,
    const MediaConstraints& constraints,
    const MediaStreamAudioTrack* current_track) {
  DCHECK(source);
  if (source->device().type !=
          blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE &&
      source->device().type !=
          blink::mojom::MediaStreamType::GUM_TAB_AUDIO_CAPTURE &&
      source->device().type !=
          blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE) {
    return AudioCaptureSettings();
  }

  std::string media_stream_source = GetMediaStreamSource(constraints);
  if (source->device().type ==
          blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE &&
      !media_stream_source.empty()) {
    return AudioCaptureSettings(
        constraints.Basic().media_stream_source.GetName());
  }

  if (source->device().type ==
          blink::mojom::MediaStreamType::GUM_TAB_AUDIO_CAPTURE &&
      !media_stream_source.empty() &&
      media_stream_source != blink::kMediaStreamSourceTab) {
    return AudioCaptureSettings(
        constraints.Basic().media_stream_source.GetName());
  }
  if (source->device().type ==
          blink::mojom::MediaStreamType::GUM_DESKTOP_AUDIO_CAPTURE &&
      !media_stream_source.empty() &&
      media_stream_source != blink::kMediaStreamSourceSystem &&
      media_stream_source != blink::kMediaStreamSourceDesktop) {
    return AudioCaptureSettings(
        constraints.Basic().media_stream_source.GetName());
  }

  AudioDeviceCaptureCapabilities capabilities = {
      AudioDeviceCaptureCapability(source)};

  return SelectSettingsAudioCapture(
      capabilities, constraints, source->device().type,
      /*is_full_reconfiguration_allowed=*/false, current_track);
}

MODULES_EXPORT base::expected<Vector<blink::AudioCaptureSettings>, std::string>
SelectEligibleSettingsAudioCapture(
    const AudioDeviceCaptureCapabilities& capabilities,
    const MediaConstraints& constraints,
    mojom::blink::MediaStreamType stream_type,
    bool is_full_reconfiguration_allowed) {
  Vector<AudioCaptureSettings> settings;
  std::string failed_constraint_name;
  for (const auto& device : capabilities) {
    const auto device_settings = SelectSettingsAudioCapture(
        {device}, constraints, stream_type, is_full_reconfiguration_allowed);
    if (device_settings.HasValue()) {
      settings.push_back(device_settings);
    } else {
      failed_constraint_name = device_settings.failed_constraint_name();
    }
  }

  if (settings.empty()) {
    return base::unexpected(failed_constraint_name);
  }
  return settings;
}

std::tuple<int, int> GetMinMaxBufferSizesForAudioParameters(
    const media::AudioParameters& parameters) {
  const int default_buffer_size = parameters.frames_per_buffer();
  DCHECK_GT(default_buffer_size, 0);

  const std::optional<media::AudioParameters::HardwareCapabilities>
      hardware_capabilities = parameters.hardware_capabilities();

  // Only support platforms where we have both fixed min and max buffer size
  // values in order to simplify comparison logic.
  DCHECK(!hardware_capabilities ||
         (hardware_capabilities &&
          // Windows returns a HardwareCapabilities with both values set to 0 if
          // they're unknown rather than returning null.
          ((hardware_capabilities->min_frames_per_buffer == 0 &&
            hardware_capabilities->max_frames_per_buffer == 0) ||
           (hardware_capabilities->min_frames_per_buffer > 0 &&
            hardware_capabilities->max_frames_per_buffer > 0))))
      << "Variable input latency requires both a min and max to be set";

  return (hardware_capabilities &&
          hardware_capabilities->min_frames_per_buffer > 0 &&
          hardware_capabilities->max_frames_per_buffer > 0)
             ? std::make_tuple(hardware_capabilities->min_frames_per_buffer,
                               hardware_capabilities->max_frames_per_buffer)
             : std::make_tuple(default_buffer_size, default_buffer_size);
}

std::tuple<double, double> GetMinMaxLatenciesForAudioParameters(
    const media::AudioParameters& parameters) {
  auto [min_buffer_size, max_buffer_size] =
      GetMinMaxBufferSizesForAudioParameters(parameters);

  // Doing the microseconds conversion to match what is done in
  // AudioParameters::GetBufferDuration() so that values reported to the user
  // are truncated consistently to the microseconds decimal place.
  return std::make_tuple(
      base::Microseconds(
          static_cast<int64_t>(min_buffer_size *
                               base::Time::kMicrosecondsPerSecond /
                               static_cast<float>(parameters.sample_rate())))
          .InSecondsF(),
      base::Microseconds(
          static_cast<int64_t>(max_buffer_size *
                               base::Time::kMicrosecondsPerSecond /
                               static_cast<float>(parameters.sample_rate())))
          .InSecondsF());
}

}  // namespace blink
