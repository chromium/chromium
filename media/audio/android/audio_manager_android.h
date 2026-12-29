// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_ANDROID_AUDIO_MANAGER_ANDROID_H_
#define MEDIA_AUDIO_ANDROID_AUDIO_MANAGER_ANDROID_H_

#include "base/android/requires_api.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "media/audio/android/aaudio_bluetooth_output.h"
#include "media/audio/android/aaudio_input.h"
#include "media/audio/android/audio_device.h"
#include "media/audio/android/audio_device_id.h"
#include "media/audio/audio_manager_base.h"
#include "media/base/audio_parameters.h"

namespace media {

class MuteableAudioOutputStream;

// Android implementation of AudioManager.
class MEDIA_EXPORT AudioManagerAndroid : public AudioManagerBase {
 public:
  struct JniAudioDevice {
   public:
    JniAudioDevice(int id,
                   std::optional<std::string> name,
                   int type,
                   std::vector<int> sample_rates);

    JniAudioDevice(const JniAudioDevice&);
    JniAudioDevice& operator=(const JniAudioDevice&);
    JniAudioDevice(JniAudioDevice&&);
    JniAudioDevice& operator=(JniAudioDevice&&);

    ~JniAudioDevice();

    int id;
    std::optional<std::string> name;
    int type;

    // Empty if arbitrary sample rates are supported.
    std::vector<int> sample_rates;
  };

  class JniDelegate {
   public:
    virtual ~JniDelegate() = default;

    // Initializes the device listener, which listens for changes to the list of
    // audio devices exposed by the OS.
    virtual void InitDeviceListener() = 0;

    // Initializes the HDMI audio plug broadcast receiver, which listens for
    // HDMI plug state and encoding format changes.
    virtual void InitHdmiAudioPlugReceiver() = 0;

    // Initializes the SCO state listener, which listens for changes to the SCO
    // state reported by the OS.
    virtual void InitScoStateListener() = 0;

    // Initializes the microphone mute state listener and returns the current
    // system microphone mute state.
    virtual bool InitMicrophoneMuteStateListener() = 0;

    // Returns metadata about the available audio devices as reported by the
    // Android framework, filtered to input devices if `inputs` is true, and to
    // output devices otherwise.
    virtual std::vector<JniAudioDevice> GetDevices(bool inputs) = 0;

    // Returns metadata about the available "synthetic" communication devices,
    // which abstractly represent an input/output audio device pair. If the
    // process lacks `MODIFY_AUDIO_SETTINGS` or `RECORD_AUDIO` permissions,
    // returns `std::nullopt` instead.
    virtual std::optional<std::vector<JniAudioDevice>>
    GetCommunicationDevices() = 0;

    virtual int GetMinInputFramesPerBuffer(int sample_rate, int channels) = 0;

    virtual bool AcousticEchoCancelerIsAvailable() = 0;

    virtual base::TimeDelta GetOutputLatency() = 0;

    virtual void SetCommunicationAudioModeOn(bool on) = 0;

    virtual bool SetCommunicationDevice(std::string_view device_id) = 0;

    // Requests for Bluetooth SCO to be enabled or disabled. This request may
    // fail.
    virtual void MaybeSetBluetoothScoState(bool state) = 0;

    virtual int GetNativeOutputSampleRate() = 0;

    virtual bool IsAudioLowLatencySupported() = 0;

    virtual int GetAudioLowLatencyOutputFramesPerBuffer() = 0;

    virtual int GetMinOutputFramesPerBuffer(int sample_rate, int channels) = 0;

    // Returns a bitmask of audio encoding formats supported by all connected
    // HDMI output devices.
    virtual AudioParameters::Format GetHdmiOutputEncodingFormats() = 0;

    virtual int GetLayoutWithMaxChannels() = 0;
  };

  AudioManagerAndroid(std::unique_ptr<AudioThread> audio_thread,
                      AudioLogFactory* audio_log_factory);

  AudioManagerAndroid(const AudioManagerAndroid&) = delete;
  AudioManagerAndroid& operator=(const AudioManagerAndroid&) = delete;

  ~AudioManagerAndroid() override;

  void InitializeIfNeeded();

  // Implementation of AudioManager.
  bool HasAudioOutputDevices() override;
  bool HasAudioInputDevices() override;
  bool GetAudioInputDeviceNames(AudioDeviceNames* device_names) override;
  bool GetAudioOutputDeviceNames(AudioDeviceNames* device_names) override;
  AudioParameters GetInputStreamParameters(
      const std::string& device_id) override;

  AudioOutputStream* MakeAudioOutputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;
  AudioInputStream* MakeAudioInputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;
  void ReleaseOutputStream(AudioOutputStream* stream) override;
  void ReleaseInputStream(AudioInputStream* stream) override;
  const std::string_view GetName() override;

  // Implementation of AudioManagerBase.
  AudioOutputStream* MakeLinearOutputStream(
      const AudioParameters& params,
      const LogCallback& log_callback) override;
  AudioOutputStream* MakeLowLatencyOutputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;
#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
  AudioOutputStream* MakeBitstreamOutputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;
#endif
  std::unique_ptr<AudioInputStream> MakeLinearInputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;
  std::unique_ptr<AudioInputStream> MakeLowLatencyInputStream(
      const AudioParameters& params,
      const std::string& device_id,
      const LogCallback& log_callback) override;

  void SetMute(bool muted);

  // Called by the Java `AudioManagerAndroid` when the Bluetooth SCO state
  // changes. Note that this is called on the main thread.
  void OnScoStateChanged(bool state);

  // Called by the Java `AudioManagerAndroid` on the main thread when the system
  // microphone mute state changes.
  void OnMicrophoneMuteStateChanged(bool muted);

  [[nodiscard]] std::optional<base::CallbackListSubscription>
  AddInputMuteStateChangeCallback(
      base::RepeatingCallback<void(bool)> callback) override;

  // Get the latency introduced by the hardware.  It relies on
  // AudioManager.getOutputLatency, which is both (a) hidden and (b) not
  // guaranteed to be meaningful.  Do not use this, except in the context of
  // b/80326798 to adjust (hackily) for hardware latency that OpenSLES isn't
  // otherwise accounting for.
  base::TimeDelta GetOutputLatency();

  bool IsMicrophoneMuted();
  bool IsBluetoothScoEnabledForTesting();

  // Returns a bitmask of audio encoding formats supported by all connected HDMI
  // output devices.
  static AudioParameters::Format GetHdmiOutputEncodingFormats();

  // Posts `on_flushed` to Java's main Looper so tests can synchronize with
  // pending AudioDeviceCallback / BroadcastReceiver dispatches on it.
  static void FlushMainLooperForTesting(base::OnceClosure on_flushed);

  // Acquires the Bluetooth SCO state for an AAudio input stream.
  // Must be called on the audio thread before attempting to start the stream
  // to ensure SCO is active.
  void AcquireScoState(AAudioInputStream* stream);

  // Releases the Bluetooth SCO state for an AAudio input stream when it is
  // stopped or fails to start. Must be called on the audio thread.
  void ReleaseScoState(AAudioInputStream* stream);

  // Called by an `AAudioInputStream` when its underlying audio device is
  // changed, i.e. it stops and restarts providing audio data.
  void OnAAudioInputStreamDeviceChanged(AAudioInputStream* stream);

  bool IsUsingBluetoothSco(AAudioInputStream* stream);

  void SetJniDelegateForTesting(std::unique_ptr<JniDelegate> jni_delegate);

 protected:
  void ShutdownOnAudioThread() override;
  AudioParameters GetPreferredOutputStreamParameters(
      const std::string& output_device_id,
      const AudioParameters& input_params) override;

 private:
  using DeviceCache =
      base::flat_map<android::AudioDeviceId, android::AudioDevice>;
  using OutputStreams = base::flat_set<raw_ptr<MuteableAudioOutputStream>>;
  using BluetoothOutputStreams =
      base::flat_set<raw_ptr<AAudioBluetoothOutputStream>>;
  using InputStreams = base::flat_set<raw_ptr<AudioInputStream>>;

  enum class AudioDeviceDirection {
    kInput,   // Audio source
    kOutput,  // Audio sink
  };

  JniDelegate& GetJniDelegate();

  bool HasNoAudioInputStreams();
  void GetDeviceNames(AudioDeviceNames* device_names,
                      AudioDeviceDirection direction);
  void GetCommunicationDeviceNames(AudioDeviceNames* device_names);

  void UpdateDeviceCache(AudioDeviceDirection direction);

  // Retrieve a mapping from device IDs to devices for the specified `direction`
  // which exclusively contains information about devices present during the
  // most recent call to `GetDeviceNames()` for the respective direction.
  const DeviceCache& GetDeviceCache(AudioDeviceDirection direction) const;

  // Retrieves an appropriate `android::AudioDevice` based on the provided
  // device ID string. Returns `std::nullopt` if the device ID is valid but its
  // corresponding device is not available, which usually indicates that the
  // device was disconnected.
  std::optional<android::AudioDevice> GetDeviceForAAudioStream(
      std::string_view id_string,
      AudioDeviceDirection direction);

  // Selects a sample rate to be used by audio streams which use the given
  // `device`. The optional `preferred_sample_rate` parameter can be provided to
  // specify a preferred value, which may be taken into account when determining
  // the result.
  int SelectSampleRate(const android::AudioDevice& device,
                       std::optional<int> preferred_sample_rate);

  int GetOptimalOutputFramesPerBuffer(int sample_rate, int channels);
  ChannelLayoutConfig GetLayoutWithMaxChannels();

  void DoSetMuteOnAudioThread(bool muted);
  void OnScoStateChangedOnAudioThread(bool state);
  void OnMicrophoneMuteStateChangedOnAudioThread(bool muted);

  std::unique_ptr<JniDelegate> jni_delegate_;

  // The current system-wide SCO state. If the actual initial SCO state is
  // `true`, an SCO state change callback will immediately update the value, so
  // it can initially be assumed to be `false` here.
  bool is_bluetooth_sco_enabled_ = false;

  bool is_microphone_muted_ = false;
  base::RepeatingCallbackList<void(bool)>
      microphone_mute_state_change_callbacks_;

  // Most recently fetched device data. See `GetDeviceCache` for more details.
  DeviceCache input_device_cache_;
  DeviceCache output_device_cache_;

  OutputStreams output_streams_;
  BluetoothOutputStreams bluetooth_output_streams_;

  // The set of active input streams that have acquired the Bluetooth SCO state.
  // The global SCO state is turned on when this set transitions from empty to
  // non-empty, and turned off when it transitions back to empty.
  InputStreams input_streams_requiring_sco_;

  // Enabled when first input stream is created and set to false when last
  // input stream is destroyed. Also affects the stream type of output streams.
  bool communication_mode_is_on_;
};

MEDIA_EXPORT void JNI_AudioManagerAndroid_OnDevicesChanged(bool added);
MEDIA_EXPORT void JNI_AudioManagerAndroid_OnHdmiAudioPlugChanged();
MEDIA_EXPORT void JNI_AudioManagerAndroid_SetMute(bool muted);
MEDIA_EXPORT void JNI_AudioManagerAndroid_OnScoStateChanged(bool state);
MEDIA_EXPORT void JNI_AudioManagerAndroid_OnMicrophoneMuteStateChanged(
    bool muted);

}  // namespace media

#endif  // MEDIA_AUDIO_ANDROID_AUDIO_MANAGER_ANDROID_H_
