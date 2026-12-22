// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/webrtc/helpers.h"

#include <string>

#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "build/config/chromebox_for_meetings/buildflags.h"
#include "media/base/media_switches.h"
#include "media/webrtc/webrtc_features.h"
#include "third_party/webrtc/api/audio/audio_processing.h"
#include "third_party/webrtc/api/audio/builtin_audio_processing_builder.h"
#include "third_party/webrtc/api/audio/echo_canceller3_config.h"
#include "third_party/webrtc/api/audio/neural_residual_echo_estimator_creator.h"
#include "third_party/webrtc/api/audio/tflite_model_handle.h"
#include "third_party/webrtc/api/make_ref_counted.h"
#include "third_party/webrtc/modules/audio_processing/aec_dump/aec_dump_factory.h"
#include "third_party/webrtc_overrides/environment.h"

#if !BUILDFLAG(IS_FUCHSIA)
#include "components/optimization_guide/core/tflite_op_resolver.h"  // nogncheck
#endif

namespace media {
namespace {

class ChromeTfliteModelHandle : public webrtc::TfliteModelHandle {
 public:
  explicit ChromeTfliteModelHandle(scoped_refptr<media::MlModelHandle> handle)
      : handle_(std::move(handle)) {
    DCHECK(handle_);
  }

  const tflite::FlatBufferModel& Get() const override { return handle_->Get(); }

 private:
  const scoped_refptr<media::MlModelHandle> handle_;
};

using Agc1Mode = webrtc::AudioProcessing::Config::GainController1::Mode;

using DownmixMethod =
    ::webrtc::AudioProcessing::Config::Pipeline::DownmixMethod;
const base::FeatureParam<DownmixMethod>::Option kDownmixMethodOptions[] = {
    {DownmixMethod::kAverageChannels, "average"},
    {DownmixMethod::kUseFirstChannel, "first"}};
constexpr DownmixMethod kDefaultDownmixMethod =
    webrtc::AudioProcessing::Config::Pipeline{}.capture_downmix_method;
const base::FeatureParam<DownmixMethod> kWebRtcApmDownmixMethodParam = {
    &::features::kWebRtcApmDownmixCaptureAudioMethod, "method",
    kDefaultDownmixMethod, &kDownmixMethodOptions};

void ConfigAutomaticGainControl(const AudioProcessingSettings& settings,
                                webrtc::AudioProcessing::Config& apm_config) {
  if (!settings.automatic_gain_control) {
    // Disable AGC.
    apm_config.gain_controller1.enabled = false;
    apm_config.gain_controller2.enabled = false;
    return;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  const bool kInputVolumeAdjustmentOverrideAllowed = true;
#elif BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
  const bool kInputVolumeAdjustmentOverrideAllowed = false;
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
  // Use AGC2 digital and input volume controller.
  // TODO(crbug.com/40872787): Remove `kWebRtcAllowInputVolumeAdjustment` safely
  // and set `input_volume_controller.enabled` true.
  apm_config.gain_controller2.input_volume_controller.enabled =
      !kInputVolumeAdjustmentOverrideAllowed ||
      base::FeatureList::IsEnabled(
          ::features::kWebRtcAllowInputVolumeAdjustment);
  // Enable AGC2 digital.
  apm_config.gain_controller2.enabled = true;
  apm_config.gain_controller2.adaptive_digital.enabled = true;
#if BUILDFLAG(PLATFORM_CFM)
  // Allow gain adaptation to quieter speakers in conference rooms where
  // multiple participants share one microphone.
  apm_config.gain_controller2.adaptive_digital.ignore_background_speech = false;
#else
  apm_config.gain_controller2.adaptive_digital.ignore_background_speech = true;
#endif
  // Entirely disable AGC1.
  apm_config.gain_controller1.enabled = false;
  apm_config.gain_controller1.analog_gain_controller.enabled = false;
  apm_config.gain_controller1.analog_gain_controller.enable_digital_adaptive =
      false;
  return;
#elif BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS) || BUILDFLAG(IS_CASTOS) || \
    BUILDFLAG(IS_CAST_ANDROID)
  // Configure AGC for mobile.
  apm_config.gain_controller1.enabled = false;
  apm_config.gain_controller2.enabled = true;
  apm_config.gain_controller2.fixed_digital.gain_db = 6.0f;
  apm_config.gain_controller2.adaptive_digital.enabled = false;
  apm_config.gain_controller2.input_volume_controller.enabled = false;
  return;
#else
#error Undefined AGC configuration. Add a case above for the current platform.
#endif
}
}  // namespace

webrtc::StreamConfig CreateStreamConfig(const AudioParameters& parameters) {
  int channels = parameters.channels();

  // Mapping all discrete channel layouts to max two channels assuming that any
  // required channel remix takes place in the native audio layer.
  if (parameters.channel_layout() == CHANNEL_LAYOUT_DISCRETE) {
    channels = std::min(parameters.channels(), 2);
  }
  const int rate = parameters.sample_rate();

  return webrtc::StreamConfig(rate, channels);
}

void StartEchoCancellationDump(webrtc::AudioProcessing* audio_processing,
                               base::File aec_dump_file,
                               webrtc::TaskQueueBase* worker_queue) {
  DCHECK(aec_dump_file.IsValid());

  FILE* stream = base::FileToFILE(std::move(aec_dump_file), "w");
  if (!stream) {
    LOG(DFATAL) << "Failed to open AEC dump file";
    return;
  }

  auto aec_dump = webrtc::AecDumpFactory::Create(
      stream, -1 /* max_log_size_bytes */, worker_queue);
  if (!aec_dump) {
    LOG(ERROR) << "Failed to start AEC debug recording";
    return;
  }
  audio_processing->AttachAecDump(std::move(aec_dump));
}

void StopEchoCancellationDump(webrtc::AudioProcessing* audio_processing) {
  audio_processing->DetachAecDump();
}

std::pair<webrtc::scoped_refptr<webrtc::AudioProcessing>, base::TimeDelta>
CreateWebRtcAudioProcessingModule(
    const AudioProcessingSettings& settings,
    scoped_refptr<media::MlModelHandle> residual_echo_estimator_model) {
  if (!settings.NeedWebrtcAudioProcessing()) {
    return {nullptr, base::TimeDelta()};
  }

  webrtc::Environment env = WebRtcEnvironment();
  webrtc::AudioProcessing::Config apm_config;
  apm_config.pipeline.capture_downmix_method =
      kWebRtcApmDownmixMethodParam.Get();
  apm_config.noise_suppression.enabled = settings.noise_suppression;
  apm_config.noise_suppression.level =
      webrtc::AudioProcessing::Config::NoiseSuppression::Level::kHigh;
  apm_config.echo_canceller.enabled = settings.echo_cancellation;
  ConfigAutomaticGainControl(settings, apm_config);

  webrtc::BuiltinAudioProcessingBuilder apm_builder(apm_config);
  base::TimeDelta added_delay;
  std::unique_ptr<webrtc::NeuralResidualEchoEstimator> echo_estimator;

  // Fuchsia does not use the optimization guide.
  // Avoid linking the op resolver to keep Fuchsia binary size down.
  // TODO(crbug.com/450466837): Investigate if this build guard can be avoided.
#if !BUILDFLAG(IS_FUCHSIA)
  if (residual_echo_estimator_model) {
    if (base::FeatureList::IsEnabled(
            features::kWebRtcNeuralResidualEchoEstimationAsyncInit)) {
      echo_estimator = webrtc::CreateNeuralResidualEchoEstimatorAsync(
          env,
          webrtc::make_ref_counted<ChromeTfliteModelHandle>(
              std::move(residual_echo_estimator_model)),
          std::make_unique<optimization_guide::TFLiteOpResolver>());
    } else {
      optimization_guide::TFLiteOpResolver op_resolver;
      echo_estimator = webrtc::CreateNeuralResidualEchoEstimator(
          &residual_echo_estimator_model->Get(), &op_resolver);
    }
    if (!echo_estimator) {
      LOG(ERROR) << "Failed to initialize neural residual echo estimator.";
    }
  }
#endif  // !BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)
  if (settings.use_loopback_aec_reference) {
    added_delay = media::GetAecAddedDelay();
    int num_filters = media::GetAecDelayNumFilters();
    webrtc::EchoCanceller3Config aec3_config;
    webrtc::EchoCanceller3Config multichannel_aec3_config =
        webrtc::EchoCanceller3Config::CreateDefaultMultichannelConfig();
    // If we are using system loopback as AEC reference, we delay the capture
    // signal so that the reference signal arrives before the capture signal.
    // AEC considers the delay to be provided at 16 kHz sample rate.
    aec3_config.delay.fixed_capture_delay_samples =
        added_delay.InMilliseconds() * 16;
    aec3_config.delay.num_filters = num_filters;
    multichannel_aec3_config.delay.fixed_capture_delay_samples =
        aec3_config.delay.fixed_capture_delay_samples;
    multichannel_aec3_config.delay.num_filters = aec3_config.delay.num_filters;
    apm_builder.SetEchoCancellerConfig(aec3_config, multichannel_aec3_config);
  }
#endif  // BUILDFLAG(SYSTEM_LOOPBACK_AS_AEC_REFERENCE)

  apm_builder.SetNeuralResidualEchoEstimator(std::move(echo_estimator));
  return {apm_builder.Build(env), added_delay};
}
}  // namespace media
