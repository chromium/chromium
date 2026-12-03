// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/media/audio/cast_audio_manager_alsa.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/logging.h"
#include "base/memory/free_deleter.h"
#include "base/notimplemented.h"
#include "base/strings/string_view_util.h"
#include "base/task/single_thread_task_runner.h"
#include "chromecast/media/api/cma_backend_factory.h"
#include "chromecast/media/audio/audio_buildflags.h"
#include "media/audio/alsa/alsa_input.h"
#include "media/audio/alsa/alsa_wrapper.h"

namespace chromecast {
namespace media {

namespace {

// TODO(alokp): Query the preferred value from media backend.
const int kDefaultSampleRate = BUILDFLAG(AUDIO_INPUT_SAMPLE_RATE);

// TODO(jyw): Query the preferred value from media backend.
const int kDefaultInputBufferSize = 1024;



// Since "default" and "dmix" devices are virtual devices mapped to real
// devices, we remove them from the list to avoiding duplicate counting.
constexpr std::string_view kInvalidAudioInputDevices[] = {
    "default",
    "dmix",
    "null",
    "communications",
};

// Constants specified by the ALSA API for device hints.
constexpr char kPcmInterfaceName[] = "pcm";
constexpr char kIoHintName[] = "IOID";
constexpr char kNameHintName[] = "NAME";
constexpr char kDescriptionHintName[] = "DESC";

bool IsAlsaDeviceAvailable(CastAudioManagerAlsa::StreamType type,
                           const char* device_name) {
  if (!device_name)
    return false;

  // We do prefix matches on the device name to see whether to include
  // it or not.
  if (type == CastAudioManagerAlsa::kStreamCapture) {
    // Check if the device is in the list of invalid devices.
    for (const auto& invalid_audio_input_device : kInvalidAudioInputDevices) {
      if (invalid_audio_input_device == device_name) {
        return false;
      }
    }
    return true;
  } else {
    CHECK_EQ(CastAudioManagerAlsa::kStreamPlayback, type,
             base::NotFatalUntil::M163);
    // We prefer the device type that maps straight to hardware but
    // goes through software conversion if needed (e.g. incompatible
    // sample rate).
    // TODO(joi): Should we prefer "hw" instead?
    const std::string kDeviceTypeDesired = "plughw";
    return kDeviceTypeDesired == device_name;
  }
}

std::string UnwantedDeviceTypeWhenEnumerating(
    CastAudioManagerAlsa::StreamType wanted_type) {
  return wanted_type == CastAudioManagerAlsa::kStreamPlayback ? "Input"
                                                              : "Output";
}

}  // namespace

CastAudioManagerAlsa::CastAudioManagerAlsa(
    std::unique_ptr<::media::AudioThread> audio_thread,
    ::media::AudioLogFactory* audio_log_factory,
    CastAudioManagerHelper::Delegate* delegate,
    base::RepeatingCallback<CmaBackendFactory*()> backend_factory_getter,
    scoped_refptr<base::SingleThreadTaskRunner> browser_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> media_task_runner)
    : CastAudioManager(std::move(audio_thread),
                       audio_log_factory,
                       delegate,
                       std::move(backend_factory_getter),
                       browser_task_runner,
                       media_task_runner),
      wrapper_(new ::media::AlsaWrapper()) {}

CastAudioManagerAlsa::~CastAudioManagerAlsa() {}

bool CastAudioManagerAlsa::HasAudioInputDevices() {
  return true;
}

bool CastAudioManagerAlsa::GetAudioInputDeviceNames(
    ::media::AudioDeviceNames* device_names) {
  CHECK(device_names->empty(), base::NotFatalUntil::M163);

  // Prepend the default device since we always want it to be on the top of the
  // list for all platforms. Note, pulse has exclusively opened the default
  // device, so we must open the device via the "default" moniker.
  device_names->push_front(::media::AudioDeviceName::CreateDefault());

  return GetAlsaAudioDevices(kStreamCapture, device_names);
}

::media::AudioParameters CastAudioManagerAlsa::GetInputStreamParameters(
    const std::string& device_id) {
  if (device_id == ::media::AudioDeviceDescription::kCommunicationsDeviceId) {
    NOTIMPLEMENTED()
        << "Capture Service is not enabled, return a fake AudioParameters.";
    return ::media::AudioParameters();
  }
  // TODO(jyw): Be smarter about sample rate instead of hardcoding it.
  // Need to send a valid AudioParameters object even when it will be unused.
  return ::media::AudioParameters(
      ::media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      ::media::ChannelLayoutConfig::Stereo(), kDefaultSampleRate,
      kDefaultInputBufferSize);
}

std::unique_ptr<::media::AudioInputStream>
CastAudioManagerAlsa::MakeLinearInputStream(
    const ::media::AudioParameters& params,
    const std::string& device_id,
    const ::media::AudioManager::LogCallback& log_callback) {
  CHECK_EQ(::media::AudioParameters::AUDIO_PCM_LINEAR, params.format(),
           base::NotFatalUntil::M163);
  return MakeInputStream(params, device_id);
}

std::unique_ptr<::media::AudioInputStream>
CastAudioManagerAlsa::MakeLowLatencyInputStream(
    const ::media::AudioParameters& params,
    const std::string& device_id,
    const ::media::AudioManager::LogCallback& log_callback) {
  CHECK_EQ(::media::AudioParameters::AUDIO_PCM_LOW_LATENCY, params.format(),
           base::NotFatalUntil::M163);
  return MakeInputStream(params, device_id);
}

std::unique_ptr<::media::AudioInputStream>
CastAudioManagerAlsa::MakeInputStream(const ::media::AudioParameters& params,
                                      const std::string& device_id) {
  std::string device_name =
      (device_id == ::media::AudioDeviceDescription::kDefaultDeviceId)
          ? ::media::AlsaPcmInputStream::kAutoSelectDevice
          : device_id;
  if (device_name == ::media::AudioDeviceDescription::kCommunicationsDeviceId) {
    NOTIMPLEMENTED() << "Capture Service is not enabled, return nullptr.";
    return nullptr;
  }
  return std::make_unique<::media::AlsaPcmInputStream>(this, device_name,
                                                       params, wrapper_.get());
}

bool CastAudioManagerAlsa::GetAlsaAudioDevices(
    StreamType type,
    ::media::AudioDeviceNames* device_names) {
  int card = -1;

  // Loop through the sound cards to get ALSA device hints.
  bool had_error = false;
  int card_next_result = 0;
  while ((card_next_result = wrapper_->CardNext(&card)) == 0 && card >= 0) {
    void** hints = NULL;
    int hint_result = wrapper_->DeviceNameHint(card, kPcmInterfaceName, &hints);
    if (!hint_result) {
      GetAlsaDevicesInfo(type, hints, device_names);

      // Destroy the hints now that we're done with it.
      wrapper_->DeviceNameFreeHint(hints);
    } else {
      had_error = true;
      DLOG(WARNING) << "GetAlsaAudioDevices: unable to get device hints: "
                    << wrapper_->StrError(hint_result);
    }
  }

  if (card_next_result != 0) {
    had_error = true;
    DLOG(WARNING) << "GetAlsaAudioDevices: unable to get next card: "
                  << wrapper_->StrError(card_next_result);
  }

  return !had_error;
}

void CastAudioManagerAlsa::GetAlsaDevicesInfo(
    StreamType type,
    void** hints,
    ::media::AudioDeviceNames* device_names) {
  const std::string unwanted_device_type =
      UnwantedDeviceTypeWhenEnumerating(type);

  for (void** hint_iter = hints; *hint_iter != NULL; UNSAFE_TODO(hint_iter++)) {
    // Only examine devices of the right type.  Valid values are
    // "Input", "Output", and NULL which means both input and output.
    auto io = wrapper_->DeviceNameGetHint(*hint_iter, kIoHintName);
    if (unwanted_device_type == base::as_string_view(io)) {
      continue;
    }

    // Get the unique device name for the device.
    auto unique_device_name =
        wrapper_->DeviceNameGetHint(*hint_iter, kNameHintName);

    // Find out if the device is available.
    if (IsAlsaDeviceAvailable(type, unique_device_name.data())) {
      // Get the description for the device.
      auto desc = wrapper_->DeviceNameGetHint(*hint_iter, kDescriptionHintName);

      ::media::AudioDeviceName name;
      name.unique_id = base::as_string_view(unique_device_name);
      if (!desc.empty()) {
        // Use the more user friendly description as name.
        // Replace '\n' with '-'.
        std::ranges::replace(desc, '\n', '-');
        name.device_name = base::as_string_view(desc);
      } else {
        // Virtual devices don't necessarily have descriptions.
        // Use their names instead.
        name.device_name = base::as_string_view(unique_device_name);
      }

      // Store the device information.
      device_names->push_back(name);
    }
  }
}

}  // namespace media
}  // namespace chromecast
