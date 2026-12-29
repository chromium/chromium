// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/android/audio_manager_android.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "base/android/android_info.h"
#include "base/android/callback_android.h"
#include "base/android/device_info.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/synchronization/lock.h"
#include "base/system/system_monitor.h"
#include "base/thread_annotations.h"
#include "base/trace_event/trace_event.h"
#include "media/audio/android/aaudio_bluetooth_output.h"
#include "media/audio/android/aaudio_input.h"
#include "media/audio/android/aaudio_output.h"
#include "media/audio/android/audio_device.h"
#include "media/audio/android/audio_device_id.h"
#include "media/audio/android/audio_device_type.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/audio_features.h"
#include "media/audio/audio_manager.h"
#include "media/audio/fake_audio_input_stream.h"
#include "media/base/audio_latency.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/base/localized_strings.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"
#include "third_party/jni_zero/jni_zero.h"

#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
#include "media/audio/android/audio_track_output_stream.h"
#endif

#if BUILDFLAG(USE_OPENSLES)
#include "media/audio/android/opensles_input.h"
#include "media/audio/android/opensles_output.h"
#endif

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/base/android/media_jni_headers/AudioManagerAndroid_jni.h"

using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;
using media::android::AudioDevice;
using media::android::AudioDeviceId;
using media::android::AudioDeviceType;
using media::android::IntToAudioDeviceType;
using JniAudioDevice = media::AudioManagerAndroid::JniAudioDevice;

namespace media {
namespace {

// Maximum number of output streams that can be open simultaneously.
constexpr int kMaxOutputStreams = 10;
constexpr int kDesktopMaxOutputStreams = 50;

constexpr int kDefaultInputBufferSize = 1024;
constexpr int kDefaultOutputBufferSize = 2048;
// Randomly picked up frame size which is close to return value on N4.
// Return this value when getProperty(PROPERTY_OUTPUT_FRAMES_PER_BUFFER)
// fails.
constexpr int kDefaultLowLatencyOutputBufferSize = 256;

constexpr char kPreferredOutputFramesPerBufferMetricsName[] =
    "Media.Audio.Android.PreferredOutputFramesPerBuffer";
constexpr char kRequestedOutputFramesPerBufferMetricsName[] =
    "Media.Audio.Android.RequestedOutputFramesPerBuffer";
constexpr char kRequestedInputFramesPerBufferMetricsName[] =
    "Media.Audio.Android.RequestedInputFramesPerBuffer";

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(DeviceChangeKind)
enum class DeviceChangeKind {
  kAdded = 0,
  kRemoved = 1,
  kMaxValue = kRemoved,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:DeviceChangeKind)

struct InstanceHolder {
  base::Lock lock;
  raw_ptr<AudioManagerAndroid> instance GUARDED_BY(lock) = nullptr;
};

InstanceHolder& GetInstanceHolder() {
  static base::NoDestructor<InstanceHolder> holder;
  return *holder;
}

class JniDelegateImpl : public AudioManagerAndroid::JniDelegate {
 public:
  explicit JniDelegateImpl(AudioManagerAndroid* audio_manager)
      : audio_manager_(raw_ref<AudioManagerAndroid>::from_ptr(audio_manager)) {
    {
      auto& holder = GetInstanceHolder();
      base::AutoLock auto_lock(holder.lock);
      CHECK(!holder.instance);
      holder.instance = &*audio_manager_;
    }
    JNIEnv* env = AttachCurrentThread();
    j_audio_manager_.Reset(
        AudioManagerAndroidJni::createAudioManagerAndroid(env));
    j_audio_manager_->init(env);
  }

  ~JniDelegateImpl() override {
    j_audio_manager_->close(AttachCurrentThread());
    j_audio_manager_.Reset();
    auto& holder = GetInstanceHolder();
    base::AutoLock auto_lock(holder.lock);
    CHECK_EQ(holder.instance, &*audio_manager_);
    holder.instance = nullptr;
  }

  void InitDeviceListener() override {
    j_audio_manager_->initDeviceListener(AttachCurrentThread());
  }

  void InitHdmiAudioPlugReceiver() override {
    j_audio_manager_->initHdmiAudioPlugReceiver(AttachCurrentThread());
  }

  void InitScoStateListener() override {
    j_audio_manager_->initScoStateListener(AttachCurrentThread());
  }

  bool InitMicrophoneMuteStateListener() override {
    return j_audio_manager_->initMicrophoneMuteStateListener(
        AttachCurrentThread());
  }

  std::vector<JniAudioDevice> GetDevices(bool inputs) override {
    JNIEnv* env = AttachCurrentThread();
    ScopedJavaLocalRef<JArray<JAudioManagerAndroid_AudioDevice>> j_devices =
        j_audio_manager_->getDevices(env, inputs);
    std::vector<JniAudioDevice> devices;
    for (ScopedJavaLocalRef<JAudioManagerAndroid_AudioDevice> j_device :
         j_devices.CreateView(env)) {
      devices.emplace_back(j_device->id(env), j_device->name(env),
                           j_device->type(env), j_device->sampleRates(env));
    }
    return devices;
  }

  std::optional<std::vector<JniAudioDevice>> GetCommunicationDevices()
      override {
    JNIEnv* env = AttachCurrentThread();
    ScopedJavaLocalRef<JArray<JAudioManagerAndroid_AudioDevice>> j_devices =
        j_audio_manager_->getCommunicationDevices(env);
    if (j_devices.is_null()) {
      return std::nullopt;
    }

    std::vector<JniAudioDevice> devices;
    for (ScopedJavaLocalRef<JAudioManagerAndroid_AudioDevice> j_device :
         j_devices.CreateView(env)) {
      devices.emplace_back(j_device->id(env), j_device->name(env),
                           j_device->type(env), j_device->sampleRates(env));
    }
    return devices;
  }

  int GetMinInputFramesPerBuffer(int sample_rate, int channels) override {
    return AudioManagerAndroidJni::getMinInputFramesPerBuffer(
        AttachCurrentThread(), sample_rate, channels);
  }

  bool AcousticEchoCancelerIsAvailable() override {
    return AudioManagerAndroidJni::acousticEchoCancelerIsAvailable(
        AttachCurrentThread());
  }

  base::TimeDelta GetOutputLatency() override {
    return base::Milliseconds(
        j_audio_manager_->getOutputLatency(AttachCurrentThread()));
  }

  void SetCommunicationAudioModeOn(bool on) override {
    TRACE_EVENT("audio", "AudioManagerAndroid::SetCommunicationAudioModeOn",
                "on", on);
    j_audio_manager_->setCommunicationAudioModeOn(AttachCurrentThread(), on);
  }

  bool SetCommunicationDevice(std::string_view device_id) override {
    // Send the unique device ID to the Java audio manager and make the
    // device switch. Provide an empty string to the Java audio manager
    // if the default device is selected.
    ScopedJavaLocalRef<jstring> j_device_id =
        base::android::ConvertUTF8ToJavaString(
            AttachCurrentThread(),
            device_id == AudioDeviceDescription::kDefaultDeviceId
                ? std::string()
                : device_id);
    return j_audio_manager_->setCommunicationDevice(AttachCurrentThread(),
                                                    j_device_id);
  }

  void MaybeSetBluetoothScoState(bool state) override {
    DVLOG(1) << __func__ << "(" << base::ToString(state) << ")";
    return j_audio_manager_->maybeSetBluetoothScoState(AttachCurrentThread(),
                                                       state);
  }

  int GetNativeOutputSampleRate() override {
    return j_audio_manager_->getNativeOutputSampleRate(AttachCurrentThread());
  }

  bool IsAudioLowLatencySupported() override {
    return j_audio_manager_->isAudioLowLatencySupported(AttachCurrentThread());
  }

  int GetAudioLowLatencyOutputFramesPerBuffer() override {
    return j_audio_manager_->getAudioLowLatencyOutputFramesPerBuffer(
        AttachCurrentThread());
  }

  int GetMinOutputFramesPerBuffer(int sample_rate, int channels) override {
    return AudioManagerAndroidJni::getMinOutputFramesPerBuffer(
        AttachCurrentThread(), sample_rate, channels);
  }

  AudioParameters::Format GetHdmiOutputEncodingFormats() override {
    return AudioManagerAndroidJni::getHdmiOutputEncodingFormats(
        AttachCurrentThread());
  }

  int GetLayoutWithMaxChannels() override {
    return j_audio_manager_->getLayoutWithMaxChannels(AttachCurrentThread());
  }

 private:
  const raw_ref<AudioManagerAndroid> audio_manager_;
  jni_zero::ScopedJavaGlobalRef<JAudioManagerAndroid> j_audio_manager_;
};

void AddDefaultDevice(AudioDeviceNames* device_names) {
  DCHECK(device_names->empty());
  device_names->push_front(AudioDeviceName::CreateDefault());
}

std::string GetFallbackDeviceNameForType(AudioDeviceType type) {
  switch (type) {
    case AudioDeviceType::kBuiltinEarpiece:
    case AudioDeviceType::kBuiltinSpeaker:
    case AudioDeviceType::kBuiltinSpeakerSafe:
      return GetLocalizedStringUTF8(
          MessageId::INTERNAL_SPEAKER_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kBuiltinMic:
      return GetLocalizedStringUTF8(MessageId::INTERNAL_MIC_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kWiredHeadset:
    case AudioDeviceType::kWiredHeadphones:
      return GetLocalizedStringUTF8(
          MessageId::WIRED_HEADPHONES_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kBluetoothSco:
    case AudioDeviceType::kBluetoothA2dp:
    case AudioDeviceType::kBleHeadset:
    case AudioDeviceType::kBleSpeaker:
    case AudioDeviceType::kBleBroadcast:
    case AudioDeviceType::kHearingAid:
      return GetLocalizedStringUTF8(MessageId::BLUETOOTH_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kUsbDevice:
    case AudioDeviceType::kUsbAccessory:
    case AudioDeviceType::kUsbHeadset:
      return GetLocalizedStringUTF8(MessageId::USB_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kHdmi:
    case AudioDeviceType::kHdmiArc:
    case AudioDeviceType::kHdmiEarc:
      return GetLocalizedStringUTF8(MessageId::HDMI_AUDIO_DEVICE_NAME);
    case AudioDeviceType::kUnknown:
    case AudioDeviceType::kLineAnalog:
    case AudioDeviceType::kLineDigital:
    case AudioDeviceType::kDock:
    case AudioDeviceType::kFm:
    case AudioDeviceType::kFmTuner:
    case AudioDeviceType::kTvTuner:
    case AudioDeviceType::kTelephony:
    case AudioDeviceType::kAuxLine:
    case AudioDeviceType::kIp:
    case AudioDeviceType::kBus:
    case AudioDeviceType::kRemoteSubmix:
    case AudioDeviceType::kEchoReference:
    case AudioDeviceType::kDockAnalog:
    case AudioDeviceType::kMultichannelGroup:
      return GetLocalizedStringUTF8(MessageId::GENERIC_AUDIO_DEVICE_NAME);
  }
}

// Utility function used by `UpdateDeviceCache()` to find an A2DP/SCO device
// pair, if present, and combine it into a single A2DP device with an associated
// SCO device.
void CombineBluetoothClassicDevices(std::vector<AudioDevice>& devices) {
  constexpr auto is_a2dp_predicate = [](const AudioDevice& device) -> bool {
    return device.GetType() == AudioDeviceType::kBluetoothA2dp;
  };
  constexpr auto is_sco_predicate = [](const AudioDevice& device) -> bool {
    return device.GetType() == AudioDeviceType::kBluetoothSco;
  };

  // It is assumed that only up to 1 of each of these device types will be
  // present. If this assumption is invalidated, we can't determine associations
  // between A2DP and SCO devices, and it is uncertain how to handle them.
  // Here, we choose to not do any combining in this case.
  if (std::ranges::count_if(devices, is_a2dp_predicate) > 1 ||
      std::ranges::count_if(devices, is_sco_predicate) > 1) {
    LOG(WARNING) << "Found multiple A2DP or SCO output devices";
    return;
  }

  auto a2dp_device = std::ranges::find_if(devices, is_a2dp_predicate);
  if (a2dp_device == devices.end()) {
    return;
  }
  auto sco_device = std::ranges::find_if(devices, is_sco_predicate);
  if (sco_device == devices.end()) {
    return;
  }

  a2dp_device->SetAssociatedScoDevice(
      std::make_unique<AudioDevice>(*sco_device));
  devices.erase(sco_device);
}

bool UseAAudioOutput() {
  return base::FeatureList::IsEnabled(features::kUseAAudioDriver);
}

bool UseAAudioInput() {
  if (!base::FeatureList::IsEnabled(features::kUseAAudioInput)) {
    return false;
  }

  // Disable AAudio input on Unisoc devices running Android 11 and below due
  // to missing/broken echo cancellation. See https://crbug.com/344607452.
  if (base::StartsWith(base::android::android_info::board(), "ums",
                       base::CompareCase::INSENSITIVE_ASCII) &&
      base::android::android_info::sdk_int() <
          base::android::android_info::SDK_VERSION_S) {
    return false;
  }

  return true;
}

void RecordUsesOpenSLESInput(bool uses_opensles) {
  base::UmaHistogramBoolean("Media.Audio.Android.UsesOpenSLES.Input",
                            uses_opensles);
}

void RecordUsesOpenSLESOutput(bool uses_opensles) {
  base::UmaHistogramBoolean("Media.Audio.Android.UsesOpenSLES.Output",
                            uses_opensles);
}

// `kAAudioPerStreamDeviceSelection` is only enabled on Desktop devices for now.
bool UseAAudioPerStreamDeviceSelection() {
  return UseAAudioInput() && UseAAudioOutput() &&
         base::android::device_info::is_desktop() &&
         base::FeatureList::IsEnabled(
             features::kAAudioPerStreamDeviceSelection);
}

}  // namespace

// Called by the Java AudioManagerAndroid on the main thread when the system
// reports a change to the list of available audio devices. `added` is `true` if
// the invocation is caused by devices being added, and `false` if it is caused
// by devices being removed.
void JNI_AudioManagerAndroid_OnDevicesChanged(bool added) {
  auto& holder = GetInstanceHolder();
  base::AutoLock auto_lock(holder.lock);
  if (!holder.instance) {
    return;
  }
  if (auto* system_monitor = base::SystemMonitor::Get()) {
    // Asynchronous call
    system_monitor->ProcessDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);

    base::UmaHistogramEnumeration(
        "Media.Audio.Android.DevicesChanged",
        added ? DeviceChangeKind::kAdded : DeviceChangeKind::kRemoved);
  }
}

void JNI_AudioManagerAndroid_OnHdmiAudioPlugChanged() {
  auto& holder = GetInstanceHolder();
  base::AutoLock auto_lock(holder.lock);
  if (!holder.instance) {
    return;
  }
  if (auto* system_monitor = base::SystemMonitor::Get()) {
    system_monitor->ProcessDevicesChanged(base::SystemMonitor::DEVTYPE_AUDIO);
  }
}

void JNI_AudioManagerAndroid_SetMute(bool muted) {
  auto& holder = GetInstanceHolder();
  base::AutoLock auto_lock(holder.lock);
  if (holder.instance) {
    holder.instance->SetMute(muted);
  }
}

void JNI_AudioManagerAndroid_OnScoStateChanged(bool state) {
  auto& holder = GetInstanceHolder();
  base::AutoLock auto_lock(holder.lock);
  if (holder.instance) {
    holder.instance->OnScoStateChanged(state);
  }
}

void JNI_AudioManagerAndroid_OnMicrophoneMuteStateChanged(bool muted) {
  auto& holder = GetInstanceHolder();
  base::AutoLock auto_lock(holder.lock);
  if (holder.instance) {
    holder.instance->OnMicrophoneMuteStateChanged(muted);
  }
}

static bool
JNI_AudioManagerAndroid_IsAudioPlaybackCaptureAllowedFeatureEnabled() {
  return base::FeatureList::IsEnabled(media::kAllowAudioPlaybackCapture);
}

std::unique_ptr<AudioManager> CreateAudioManager(
    std::unique_ptr<AudioThread> audio_thread,
    AudioLogFactory* audio_log_factory) {
  return std::make_unique<AudioManagerAndroid>(std::move(audio_thread),
                                               audio_log_factory);
}

JniAudioDevice::JniAudioDevice(int id,
                               std::optional<std::string> name,
                               int type,
                               std::vector<int> sample_rates) {
  this->id = id;
  this->name = std::move(name);
  this->type = type;
  this->sample_rates = sample_rates;
}

JniAudioDevice::JniAudioDevice(const JniAudioDevice&) = default;

JniAudioDevice& JniAudioDevice::operator=(const JniAudioDevice&) = default;

JniAudioDevice::JniAudioDevice(JniAudioDevice&&) = default;

JniAudioDevice& JniAudioDevice::operator=(JniAudioDevice&&) = default;

JniAudioDevice::~JniAudioDevice() = default;

AudioManagerAndroid::AudioManagerAndroid(
    std::unique_ptr<AudioThread> audio_thread,
    AudioLogFactory* audio_log_factory)
    : AudioManagerBase(std::move(audio_thread), audio_log_factory),
      communication_mode_is_on_(false) {
  const int max_output_streams = base::android::device_info::is_desktop()
                                     ? kDesktopMaxOutputStreams
                                     : kMaxOutputStreams;
  SetMaxOutputStreamsAllowed(max_output_streams);
}

AudioManagerAndroid::~AudioManagerAndroid() = default;

void AudioManagerAndroid::InitializeIfNeeded() {
  GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(base::IgnoreResult(&AudioManagerAndroid::GetJniDelegate),
                     base::Unretained(this)));
}

void AudioManagerAndroid::ShutdownOnAudioThread() {
  AudioManagerBase::ShutdownOnAudioThread();

  // Destroy the JNI delegate here because the Java AudioManagerAndroid can only
  // be closed on the audio thread.
  jni_delegate_.reset();
}

bool AudioManagerAndroid::HasAudioOutputDevices() {
  return true;
}

bool AudioManagerAndroid::HasAudioInputDevices() {
  return true;
}

bool AudioManagerAndroid::GetAudioInputDeviceNames(
    AudioDeviceNames* device_names) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (UseAAudioPerStreamDeviceSelection()) {
    GetDeviceNames(device_names, AudioDeviceDirection::kInput);
    return true;
  }

  // Android devices in general do not have robust support for specifying
  // devices individually per input or output stream, and as such
  // `AAudioPerStreamDeviceSelection` is usually disabled. Instead, if a
  // specific device is requested, we set a single input/output pair (a.k.a. a
  // "communication device") to be used for streams. Note that it is possible
  // for a communication device to be an output-only device. In these cases,
  // the framework seems to choose some other available input device for
  // communication streams. It's not clear whether this is a real issue,
  // considering how long this code has been around for...
  //
  // For compatibility with Android R-, which predates the concept of
  // Android communication devices, the externally exposed devices are
  // "synthetic" devices which abstract away the internal device IDs and
  // manufacturer-given names provided by the Android framework (e.g.
  // "Bluetooth headset" instead of "FooBuds Pro 2.0"):
  // * On Android S+, these devices correspond to actual communication
  // devices.
  // * On Android R-, these devices don't correspond to devices from a list,
  // but each one can be controlled via appropriate Android API calls, e.g.
  // AudioManager#startBluetoothSco() for Bluetooth.
  GetCommunicationDeviceNames(device_names);
  return true;
}

bool AudioManagerAndroid::GetAudioOutputDeviceNames(
    AudioDeviceNames* device_names) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (UseAAudioPerStreamDeviceSelection()) {
    GetDeviceNames(device_names, AudioDeviceDirection::kOutput);
    return true;
  }

  // Android devices in general do not have robust support for specifying
  // devices individually per input or output stream, and as such
  // `AAudioPerStreamDeviceSelection` is usually disabled. In these
  // situations, if a specific device is requested, we set a single
  // input/output pair (a.k.a. a "communication device") to be used for
  // streams system-wide.
  //
  // We've only returned "default" here for quite some time, relying on output
  // device selection being controlled by input device selection (see
  // `GetAudioInputDeviceNames`). Populating this list with other devices has
  // prevented confusion for users; it would've given them the option to set a
  // different input and output device, which wouldn't actually work. However,
  // since communication devices on Android are technically output devices for
  // which an input device is automatically chosen, it could be more
  // appropriate to invert the input and output device lists.
  AddDefaultDevice(device_names);
  return true;
}

void AudioManagerAndroid::GetDeviceNames(AudioDeviceNames* device_names,
                                         AudioDeviceDirection direction) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  DCHECK(device_names);

  // Always add default device parameters as first element.
  DCHECK(device_names->empty());
  AddDefaultDevice(device_names);

  UpdateDeviceCache(direction);
  const DeviceCache& devices = GetDeviceCache(direction);

  for (auto& pair : devices) {
    const AudioDevice& device = pair.second;

    std::string device_name;
    if (device.GetName().has_value()) {
      device_name = device.GetName().value();
    } else {
      device_name = GetFallbackDeviceNameForType(device.GetType());
    }

    std::string device_id_string =
        base::NumberToString(device.GetId().ToAAudioDeviceId());

    device_names->emplace_back(std::move(device_name),
                               std::move(device_id_string));
  }
}

void AudioManagerAndroid::GetCommunicationDeviceNames(
    AudioDeviceNames* device_names) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  DCHECK(device_names);

  // Always add default device parameters as first element.
  DCHECK(device_names->empty());
  AddDefaultDevice(device_names);

  std::optional<std::vector<JniAudioDevice>> j_devices =
      GetJniDelegate().GetCommunicationDevices();
  if (!j_devices) {
    // Most probable reason for an `std::nullopt` result here is that the
    // process lacks MODIFY_AUDIO_SETTINGS or RECORD_AUDIO permissions.
    return;
  }

  for (auto& j_device : j_devices.value()) {
    // The device name should always be one of the predefined communication
    // device names and so it should always be present.
    CHECK(j_device.name);

    std::string device_id_string = base::NumberToString(j_device.id);
    device_names->emplace_back(std::move(j_device.name).value(),
                               std::move(device_id_string));
  }
}

void AudioManagerAndroid::UpdateDeviceCache(AudioDeviceDirection direction) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  std::vector<JniAudioDevice> j_devices =
      GetJniDelegate().GetDevices(direction == AudioDeviceDirection::kInput);

  std::vector<AudioDevice> devices;
  for (auto& j_device : j_devices) {
    std::optional<AudioDeviceId> device_id =
        AudioDeviceId::NonDefault(j_device.id);
    if (!device_id.has_value()) {
      LOG(WARNING) << "Unexpectedly received device with default ID";
      continue;
    }

    std::optional<AudioDeviceType> device_type =
        IntToAudioDeviceType(j_device.type);
    if (!device_type.has_value()) {
      LOG(WARNING) << "No device type matching integer value: "
                   << j_device.type;
      device_type = AudioDeviceType::kUnknown;
    }

    std::optional<std::string> device_name = std::move(j_device.name);

    // For both `JniAudioDevice`s and non-default `AudioDevice`s, an empty
    // vector of sample rates means arbitrary sample rates are supported.
    std::vector<int> sample_rates = std::move(j_device.sample_rates);

    devices.emplace_back(std::move(device_id).value(), device_type.value(),
                         std::move(device_name), std::move(sample_rates));
  }

  // If a Bluetooth SCO output device and a Bluetooth A2DP output device are
  // both present, remove the SCO device from `devices`, and instead make it
  // "associated" with the A2DP device.
  if (direction == AudioDeviceDirection::kOutput) {
    CombineBluetoothClassicDevices(devices);
  }

  auto device_map = base::MakeFlatMap<AudioDeviceId, AudioDevice>(
      devices, /*comp=*/{}, /*proj=*/[](const AudioDevice& device) {
        return std::make_pair(device.GetId(), device);
      });
  switch (direction) {
    case AudioDeviceDirection::kInput:
      input_device_cache_ = device_map;
      break;
    case AudioDeviceDirection::kOutput:
      output_device_cache_ = device_map;
      break;
  }
}

const AudioManagerAndroid::DeviceCache& AudioManagerAndroid::GetDeviceCache(
    AudioDeviceDirection direction) const {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  switch (direction) {
    case AudioDeviceDirection::kInput:
      return input_device_cache_;
    case AudioDeviceDirection::kOutput:
      return output_device_cache_;
  }
}

std::optional<AudioDevice> AudioManagerAndroid::GetDeviceForAAudioStream(
    std::string_view id_string,
    AudioDeviceDirection direction) {
  if (!UseAAudioPerStreamDeviceSelection()) {
    return AudioDevice::Default();
  }

  AudioDeviceId id =
      AudioDeviceId::Parse(id_string).value_or(AudioDeviceId::Default());
  if (id.IsDefault()) {
    return AudioDevice::Default();
  }

  const DeviceCache& devices = GetDeviceCache(direction);
  auto device = devices.find(id);
  if (device == devices.end()) {
    return std::nullopt;
  }
  return device->second;
}

AudioParameters AudioManagerAndroid::GetInputStreamParameters(
    const std::string& device_id) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  // Use mono as preferred number of input channels on Android to save
  // resources. Using mono also avoids a driver issue seen on Samsung
  // Galaxy S3 and S4 devices. See http://crbug.com/256851 for details.
  const ChannelLayoutConfig channel_layout_config =
      base::FeatureList::IsEnabled(features::kAudioStereoInputStreamParameters)
          ? ChannelLayoutConfig::Stereo()
          : ChannelLayoutConfig::Mono();

  int sample_rate;
  if (UseAAudioPerStreamDeviceSelection()) {
    AudioDevice device =
        GetDeviceForAAudioStream(device_id, AudioDeviceDirection::kInput)
            .value_or(AudioDevice::Default());
    sample_rate =
        SelectSampleRate(device, /*preferred_sample_rate=*/std::nullopt);
  } else {
    sample_rate = GetJniDelegate().GetNativeOutputSampleRate();
  }

  int frames_per_buffer = GetJniDelegate().GetMinInputFramesPerBuffer(
      sample_rate, channel_layout_config.channels());
  if (frames_per_buffer <= 0) {
    frames_per_buffer = kDefaultInputBufferSize;
  }
  int user_buffer_size = GetUserBufferSize();
  if (user_buffer_size) {
    frames_per_buffer = user_buffer_size;
  }

  AudioParameters::PlatformEffectsMask effects =
      GetJniDelegate().AcousticEchoCancelerIsAvailable()
          ? AudioParameters::ECHO_CANCELLER
          : AudioParameters::NO_EFFECTS;

  AudioParameters params(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                         channel_layout_config, sample_rate, frames_per_buffer);
  params.set_effects(effects);
  return params;
}

const std::string_view AudioManagerAndroid::GetName() {
  return "Android";
}

AudioOutputStream* AudioManagerAndroid::MakeAudioOutputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  AudioOutputStream* stream = AudioManagerBase::MakeAudioOutputStream(
      params, device_id, AudioManager::LogCallback());
  if (stream) {
    output_streams_.insert(static_cast<MuteableAudioOutputStream*>(stream));
    base::UmaHistogramSparse(kRequestedOutputFramesPerBufferMetricsName,
                             params.frames_per_buffer());
    base::UmaHistogramSparse(
        base::StrCat({kRequestedOutputFramesPerBufferMetricsName, ".",
                      media::AudioLatency::ToString(params.latency_tag())}),
        params.frames_per_buffer());
  }
  return stream;
}

AudioInputStream* AudioManagerAndroid::MakeAudioInputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  TRACE_EVENT("audio", "AudioManagerAndroid::MakeAudioInputStream", "device_id",
              device_id, "params", params.AsHumanReadableString(),
              "communication_mode_is_on", communication_mode_is_on_,
              "per_stream_device_selection",
              UseAAudioPerStreamDeviceSelection());
  bool has_input_streams = !HasNoAudioInputStreams();
  AudioInputStream* stream = AudioManagerBase::MakeAudioInputStream(
      params, device_id, AudioManager::LogCallback());
  if (stream) {
    base::UmaHistogramSparse(kRequestedInputFramesPerBufferMetricsName,
                             params.frames_per_buffer());
    base::UmaHistogramSparse(
        base::StrCat({kRequestedInputFramesPerBufferMetricsName, ".",
                      media::AudioLatency::ToString(params.latency_tag())}),
        params.frames_per_buffer());
  }
  // Avoid changing the communication mode if there are existing input streams.
  if (!stream || has_input_streams || UseAAudioPerStreamDeviceSelection()) {
    return stream;
  }

  // By default, the audio manager for Android creates streams intended for
  // real-time VoIP sessions and therefore sets the audio mode to
  // MODE_IN_COMMUNICATION. However, the user might have asked for a special
  // mode where all audio input processing is disabled, and if that is the case
  // we avoid changing the mode.
  if (params.effects() != AudioParameters::NO_EFFECTS) {
    communication_mode_is_on_ = true;
    GetJniDelegate().SetCommunicationAudioModeOn(true);
  }
  return stream;
}

void AudioManagerAndroid::ReleaseOutputStream(AudioOutputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  output_streams_.erase(static_cast<MuteableAudioOutputStream*>(stream));
  bluetooth_output_streams_.erase(stream);

  AudioManagerBase::ReleaseOutputStream(stream);
}

void AudioManagerAndroid::ReleaseInputStream(AudioInputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  AudioManagerBase::ReleaseInputStream(stream);

  // Restore the audio mode which was used before the first communication-
  // mode stream was created.
  if (HasNoAudioInputStreams() && communication_mode_is_on_) {
    communication_mode_is_on_ = false;
    GetJniDelegate().SetCommunicationAudioModeOn(false);
  }
}

AudioOutputStream* AudioManagerAndroid::MakeLinearOutputStream(
    const AudioParameters& params,
    const LogCallback& log_callback) {
  DCHECK_EQ(AudioParameters::AUDIO_PCM_LINEAR, params.format());
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (UseAAudioOutput()) {
    RecordUsesOpenSLESOutput(false);
    return new AAudioOutputStream(
        this, params, AudioDevice::Default(), AAUDIO_USAGE_MEDIA,
        base::BindRepeating(&AudioManager::TraceAmplitudePeak,
                            base::Unretained(this),
                            /*trace_start=*/false));
  }

#if BUILDFLAG(USE_OPENSLES)
  RecordUsesOpenSLESOutput(true);
  return new OpenSLESOutputStream(this, params, SL_ANDROID_STREAM_MEDIA);
#else
  return nullptr;
#endif
}

AudioOutputStream* AudioManagerAndroid::MakeLowLatencyOutputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DCHECK_EQ(AudioParameters::AUDIO_PCM_LOW_LATENCY, params.format());
  TRACE_EVENT("audio", "AudioManagerAndroid::MakeLowLatencyOutputStream",
              "device_id", device_id, "params", params.AsHumanReadableString(),
              "communication_mode_is_on", communication_mode_is_on_);

  if (UseAAudioOutput()) {
    DLOG_IF(WARNING, !UseAAudioPerStreamDeviceSelection() &&
                         !AudioDeviceDescription::IsDefaultDevice(device_id))
        << "Non-default output device requested for output communication "
           "stream.";

    std::optional<AudioDevice> device =
        GetDeviceForAAudioStream(device_id, AudioDeviceDirection::kOutput);
    if (!device.has_value()) {
      return nullptr;
    }

    const aaudio_usage_t usage = communication_mode_is_on_
                                     ? AAUDIO_USAGE_VOICE_COMMUNICATION
                                     : AAUDIO_USAGE_MEDIA;

    auto peak_detected_cb = base::BindRepeating(
        &AudioManager::TraceAmplitudePeak, base::Unretained(this),
        /*trace_start=*/false);
    RecordUsesOpenSLESOutput(false);
    if (device->GetAssociatedScoDevice().has_value()) {
      // Use a specialized stream implementation to handle "combined" A2DP/SCO
      // devices.
      auto* stream = new AAudioBluetoothOutputStream(
          *this, params, std::move(device).value(),
          /*use_sco_device=*/is_bluetooth_sco_enabled_, usage,
          peak_detected_cb);
      bluetooth_output_streams_.insert(stream);
      return stream;
    }

    return new AAudioOutputStream(this, params, std::move(device).value(),
                                  usage, peak_detected_cb);
  }

  // Set stream type which matches the current system-wide audio mode used by
  // the Android audio manager.
#if BUILDFLAG(USE_OPENSLES)
  const SLint32 stream_type = communication_mode_is_on_
                                  ? SL_ANDROID_STREAM_VOICE
                                  : SL_ANDROID_STREAM_MEDIA;

  RecordUsesOpenSLESOutput(true);
  return new OpenSLESOutputStream(this, params, stream_type);
#else
  return nullptr;
#endif
}

#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
AudioOutputStream* AudioManagerAndroid::MakeBitstreamOutputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DCHECK(params.IsBitstreamFormat());
  return new AudioTrackOutputStream(this, params);
}
#endif

std::unique_ptr<AudioInputStream> AudioManagerAndroid::MakeLinearInputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DCHECK_EQ(AudioParameters::AUDIO_PCM_LINEAR, params.format());

  if (UseAAudioInput()) {
    std::optional<AudioDevice> device =
        GetDeviceForAAudioStream(device_id, AudioDeviceDirection::kInput);
    if (!device.has_value()) {
      return nullptr;
    }
    RecordUsesOpenSLESInput(false);
    return std::make_unique<AAudioInputStream>(this, params,
                                               std::move(device).value());
  }

#if BUILDFLAG(USE_OPENSLES)
  RecordUsesOpenSLESInput(true);
  return std::make_unique<OpenSLESInputStream>(this, params);
#else
  return nullptr;
#endif
}

std::unique_ptr<AudioInputStream>
AudioManagerAndroid::MakeLowLatencyInputStream(
    const AudioParameters& params,
    const std::string& device_id,
    const LogCallback& log_callback) {
  DVLOG(1) << "MakeLowLatencyInputStream: " << params.effects();
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  DCHECK_EQ(AudioParameters::AUDIO_PCM_LOW_LATENCY, params.format());
  DLOG_IF(ERROR, device_id.empty()) << "Invalid device ID!";

  if (!UseAAudioPerStreamDeviceSelection()) {
    // Use the device ID to select the correct communication device. If the
    // default device is requested, a communication device will be chosen based
    // on an internal selection scheme. Note that a communication device is an
    // output device that the system associates with an input device, and this
    // selection switches the device used for all input and output streams with
    // communication usage set.
    if (!GetJniDelegate().SetCommunicationDevice(device_id)) {
      LOG(ERROR) << "Unable to select communication device!";
      return nullptr;
    }
  }

  if (UseAAudioInput()) {
    std::optional<AudioDevice> device =
        GetDeviceForAAudioStream(device_id, AudioDeviceDirection::kInput);
    if (!device.has_value()) {
      return nullptr;
    }
    RecordUsesOpenSLESInput(false);
    return std::make_unique<AAudioInputStream>(this, params,
                                               std::move(device).value());
  }

  // Create a new audio input stream and enable or disable all audio effects
  // given |params.effects()|.
#if BUILDFLAG(USE_OPENSLES)
  RecordUsesOpenSLESInput(true);
  return std::make_unique<OpenSLESInputStream>(this, params);
#else
  return nullptr;
#endif
}

// Manages the Bluetooth SCO state when a Bluetooth SCO input device is
// requested, either explicitly or system decided (implicitly chosen). The
// Android framework strictly requires the SCO state to be set via the framework
// API prior to the stream starting (see b/459531858 and b/514903919). The SCO
// state should be acquired before starting the stream, and released if the
// start fails.
void AudioManagerAndroid::AcquireScoState(AAudioInputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (!IsUsingBluetoothSco(stream)) {
    return;
  }

  input_streams_requiring_sco_.insert(stream);
  GetJniDelegate().MaybeSetBluetoothScoState(true);
}

void AudioManagerAndroid::ReleaseScoState(AAudioInputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (input_streams_requiring_sco_.erase(stream) == 0) {
    return;
  }
  if (!input_streams_requiring_sco_.empty()) {
    return;
  }
  GetJniDelegate().MaybeSetBluetoothScoState(false);
}

bool AudioManagerAndroid::IsUsingBluetoothSco(AAudioInputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  if (!UseAAudioPerStreamDeviceSelection()) {
    // With per-stream device selection disabled, SCO is instead managed via the
    // Java `CommunicationDeviceSelector`.
    return false;
  }

  std::optional<AudioDeviceId> actual_device_id = stream->GetActualDeviceId();
  if (!actual_device_id.has_value()) {
    // It is not possible to determine whether the stream requires SCO without
    // the actual device ID.
    return false;
  }

  auto devices = GetDeviceCache(AudioDeviceDirection::kInput);
  auto actual_device = devices.find(actual_device_id);
  if (actual_device == devices.end()) {
    // Although it should be uncommon, it is theoretically possible for the
    // default device to be resolved to a device that was connected later than
    // the most recent device cache update. Thus, the cache is refreshed and
    // checked again after the first failed lookup.
    UpdateDeviceCache(AudioDeviceDirection::kInput);

    devices = GetDeviceCache(AudioDeviceDirection::kInput);
    actual_device = devices.find(actual_device_id);
    if (actual_device == devices.end()) {
      // It is not possible to determine whether the stream requires SCO without
      // the device metadata. Furthermore, this situation likely means that the
      // device assigned to this stream has since been disconnected.
      return false;
    }
  }

  return actual_device->second.GetType() == AudioDeviceType::kBluetoothSco;
}



void AudioManagerAndroid::OnAAudioInputStreamDeviceChanged(
    AAudioInputStream* stream) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  // If BT SCO is explicitly requested on this stream, fine to ignore the
  // device changed callback from system.
  if (stream->IsExplicitlyRequestingBluetoothSco()) {
    return;
  }

  const bool was_requiring_sco = input_streams_requiring_sco_.contains(stream);

  if (was_requiring_sco) {
    // Always release the current SCO state to handle BT-to-BT cycle and
    // BT-to-Speaker transitions correctly.
    ReleaseScoState(stream);
  }

  // Re-acquire the SCO state if the new device requires it.
  AcquireScoState(stream);
}

void AudioManagerAndroid::SetMute(bool muted) {
  GetTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&AudioManagerAndroid::DoSetMuteOnAudioThread,
                                base::Unretained(this), muted));
}

void AudioManagerAndroid::OnScoStateChanged(bool state) {
  GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&AudioManagerAndroid::OnScoStateChangedOnAudioThread,
                     base::Unretained(this), state));
}

void AudioManagerAndroid::OnMicrophoneMuteStateChanged(bool muted) {
  if (GetTaskRunner()->BelongsToCurrentThread()) {
    OnMicrophoneMuteStateChangedOnAudioThread(muted);
    return;
  }

  // `base::Unretained` is safe because `ShutdownOnAudioThread()` unregisters
  // the Java listener, and `Shutdown()` stops and joins this task runner before
  // `this` is destroyed.
  GetTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &AudioManagerAndroid::OnMicrophoneMuteStateChangedOnAudioThread,
          base::Unretained(this), muted));
}

std::optional<base::CallbackListSubscription>
AudioManagerAndroid::AddInputMuteStateChangeCallback(
    base::RepeatingCallback<void(bool)> callback) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  return microphone_mute_state_change_callbacks_.Add(std::move(callback));
}

base::TimeDelta AudioManagerAndroid::GetOutputLatency() {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  return GetJniDelegate().GetOutputLatency();
}

bool AudioManagerAndroid::IsMicrophoneMuted() {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  return is_microphone_muted_;
}

bool AudioManagerAndroid::IsBluetoothScoEnabledForTesting() {
  CHECK(GetTaskRunner()->BelongsToCurrentThread());
  return is_bluetooth_sco_enabled_;
}

AudioParameters AudioManagerAndroid::GetPreferredOutputStreamParameters(
    const std::string& output_device_id,
    const AudioParameters& input_params) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  bool input_params_are_valid = input_params.IsValid();
  std::optional<int> input_sample_rate =
      input_params_are_valid ? std::optional<int>(input_params.sample_rate())
                             : std::nullopt;

  ChannelLayoutConfig channel_layout_config = ChannelLayoutConfig::Stereo();

  int sample_rate;
  if (UseAAudioPerStreamDeviceSelection()) {
    AudioDevice device = GetDeviceForAAudioStream(output_device_id,
                                                  AudioDeviceDirection::kOutput)
                             .value_or(AudioDevice::Default());

    // Use the device's associated SCO device when applicable
    if (is_bluetooth_sco_enabled_) {
      std::optional<AudioDevice> associated_sco_device =
          device.GetAssociatedScoDevice();
      if (associated_sco_device.has_value()) {
        device = associated_sco_device.value();
      }
    }

    sample_rate =
        SelectSampleRate(device, /*preferred_sample_rate=*/input_sample_rate);
  } else {
    sample_rate = input_sample_rate.value_or(
        GetJniDelegate().GetNativeOutputSampleRate());
  }

  int frames_per_buffer = GetOptimalOutputFramesPerBuffer(sample_rate, 2);

  // Use the client's input parameters if they are valid.
  if (input_params_are_valid) {
    // AudioManager APIs for GetOptimalOutputFramesPerBuffer() don't support
    // channel layouts greater than stereo unless low latency audio is
    // supported or we support reinitializing the sink based on source
    // audio channels on an automotive device.
    if (input_params.channels() <= 2 ||
        GetJniDelegate().IsAudioLowLatencySupported() ||
        (base::FeatureList::IsEnabled(media::kMatchSourceAudioChannelLayout) &&
         base::android::device_info::is_automotive())) {
      channel_layout_config = input_params.channel_layout_config();
    }

    // For high latency playback on supported platforms, pass through the
    // requested buffer size; this provides significant power savings (~25%) and
    // reduces the potential for glitches under load.
    if (input_params.latency_tag() == AudioLatency::Type::kPlayback) {
      frames_per_buffer = input_params.frames_per_buffer();
    } else {
      frames_per_buffer = GetOptimalOutputFramesPerBuffer(
          sample_rate, channel_layout_config.channels());
    }
    base::UmaHistogramSparse(
        base::StrCat(
            {kPreferredOutputFramesPerBufferMetricsName, ".",
             media::AudioLatency::ToString(input_params.latency_tag())}),
        frames_per_buffer);
  } else {
    base::UmaHistogramSparse(
        base::StrCat({kPreferredOutputFramesPerBufferMetricsName,
                      ".InvalidInputParams"}),
        frames_per_buffer);
  }
  base::UmaHistogramSparse(kPreferredOutputFramesPerBufferMetricsName,
                           frames_per_buffer);

  if (base::FeatureList::IsEnabled(kUseAudioManagerMaxChannelLayout)) {
    // Since channel count never changes over the lifetime of an output stream,
    // use the max number of channels supported. This can prevent down-sampling
    // and loss of channel information (e.g. if a stream starts as stereo and
    // changes to 5.1)
    ChannelLayoutConfig max_channel_layout_config = GetLayoutWithMaxChannels();
    if (max_channel_layout_config.channels() >
        channel_layout_config.channels()) {
      channel_layout_config = max_channel_layout_config;
    }
  }

  int user_buffer_size = GetUserBufferSize();
  if (user_buffer_size) {
    frames_per_buffer = user_buffer_size;
  }

#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
  // Specify hardware capabilities for HDMI audio passthrough
  AudioParameters::HardwareCapabilities hardware_capabilities(
      GetJniDelegate().GetHdmiOutputEncodingFormats(),
      /*require_encapsulation=*/false);
#else
  AudioParameters::HardwareCapabilities hardware_capabilities;
#endif

  return AudioParameters(AudioParameters::AUDIO_PCM_LOW_LATENCY,
                         channel_layout_config, sample_rate, frames_per_buffer,
                         hardware_capabilities);
}

bool AudioManagerAndroid::HasNoAudioInputStreams() {
  return input_stream_count() == 0;
}

AudioManagerAndroid::JniDelegate& AudioManagerAndroid::GetJniDelegate() {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  if (!jni_delegate_) {
    // Create the JNI delegate on the audio thread; prepare the list of audio
    // devices and register receivers for device notifications.
    jni_delegate_ = std::make_unique<JniDelegateImpl>(this);

    is_microphone_muted_ = jni_delegate_->InitMicrophoneMuteStateListener();

    // These features are checked for on the native side in order to avoid build
    // dependency conflicts when using the Java `ChromeFeatureList`.
    jni_delegate_->InitDeviceListener();
#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
    jni_delegate_->InitHdmiAudioPlugReceiver();
#endif
    if (UseAAudioPerStreamDeviceSelection()) {
      // Listen for SCO state changes to forward them to
      // `AAudioBluetoothOutputStream`s.
      jni_delegate_->InitScoStateListener();
    }
  }
  return *jni_delegate_;
}

int AudioManagerAndroid::SelectSampleRate(
    const AudioDevice& device,
    std::optional<int> preferred_sample_rate) {
  const std::optional<std::vector<int>>& supported_sample_rates =
      device.GetSampleRates();

  if (!supported_sample_rates.has_value()) {
    // The set of supported sample rates is unknown.
    //
    // For the specific case where supported sample rates are unknown and there
    // is no preferred sample rate, the OS provides a system-wide "native"
    // sample rate which can be used as a default.
    return preferred_sample_rate.value_or(
        GetJniDelegate().GetNativeOutputSampleRate());
  }

  constexpr int kDefaultTargetSampleRate = 48000;
  int target_sample_rate =
      preferred_sample_rate.value_or(kDefaultTargetSampleRate);

  if (supported_sample_rates->empty()) {
    // Arbitrary sample rates are supported, including the target sample rate.
    return target_sample_rate;
  }

  // Select one of the supported sample rates using absolute difference from the
  // target sample rate as a rough heuristic.
  return std::ranges::min(supported_sample_rates.value(),
                          /*comp=*/{},
                          /*proj=*/[target_sample_rate](int sample_rate) {
                            return abs(sample_rate - target_sample_rate);
                          });
}

int AudioManagerAndroid::GetOptimalOutputFramesPerBuffer(int sample_rate,
                                                         int channels) {
  if (base::FeatureList::IsEnabled(
          features::kAlwaysUseAudioManagerOutputFramesPerBuffer)) {
    int frames_per_buffer =
        GetJniDelegate().GetAudioLowLatencyOutputFramesPerBuffer();
    // Use AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER value if Android
    // supports it.
    if (frames_per_buffer) {
      return frames_per_buffer;
    }
    // Use small buffer size for low latency audio devices as a fallback.
    if (GetJniDelegate().IsAudioLowLatencySupported()) {
      return kDefaultLowLatencyOutputBufferSize;
    }
  } else if (GetJniDelegate().IsAudioLowLatencySupported()) {
    int frames_per_buffer =
        GetJniDelegate().GetAudioLowLatencyOutputFramesPerBuffer();
    if (frames_per_buffer == 0) {
      frames_per_buffer = kDefaultLowLatencyOutputBufferSize;
    }
    return frames_per_buffer;
  }

  // Use 2048 frames or bigger buffer size for non-low latency audio devices to
  // be conservative.
  return std::max(
      kDefaultOutputBufferSize,
      GetJniDelegate().GetMinOutputFramesPerBuffer(sample_rate, channels));
}

AudioParameters::Format AudioManagerAndroid::GetHdmiOutputEncodingFormats() {
  // This method is static, so it cannot use the `JniDelegate`.
  JNIEnv* env = AttachCurrentThread();
  return AudioManagerAndroidJni::getHdmiOutputEncodingFormats(env);
}

void AudioManagerAndroid::DoSetMuteOnAudioThread(bool muted) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  for (auto stream : output_streams_) {
    stream->SetMute(muted);
  }
}

void AudioManagerAndroid::OnScoStateChangedOnAudioThread(bool state) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());

  DCHECK_NE(is_bluetooth_sco_enabled_, state);
  is_bluetooth_sco_enabled_ = state;

  if (bluetooth_output_streams_.empty()) {
    return;
  }

  DVLOG(1) << "Calling SetUseScoDevice(" << base::ToString(state) << ") for "
           << bluetooth_output_streams_.size() << " Bluetooth streams";

  for (auto stream : bluetooth_output_streams_) {
    stream->SetUseSco(state);
  }
}

void AudioManagerAndroid::OnMicrophoneMuteStateChangedOnAudioThread(
    bool muted) {
  DCHECK(GetTaskRunner()->BelongsToCurrentThread());
  if (is_microphone_muted_ == muted) {
    return;
  }

  is_microphone_muted_ = muted;
  microphone_mute_state_change_callbacks_.Notify(muted);
}

ChannelLayoutConfig AudioManagerAndroid::GetLayoutWithMaxChannels() {
  int value = GetJniDelegate().GetLayoutWithMaxChannels();
  CHECK_GT(value, 0);
  CHECK_LE(value, CHANNEL_LAYOUT_MAX);
  ChannelLayout channel_layout = static_cast<ChannelLayout>(value);
  return ChannelLayoutConfig::FromLayout(channel_layout);
}

void AudioManagerAndroid::SetJniDelegateForTesting(
    std::unique_ptr<JniDelegate> jni_delegate) {
  jni_delegate_ = std::move(jni_delegate);
}

// static
void AudioManagerAndroid::FlushMainLooperForTesting(
    base::OnceClosure on_flushed) {
  AudioManagerAndroidJni::flushMainLooperForTesting(  // IN-TEST
      AttachCurrentThread(), std::move(on_flushed));
}

}  // namespace media

DEFINE_JNI(AudioManagerAndroid)
