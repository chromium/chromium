// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IAUDIO_CLIENT_H_
#define MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IAUDIO_CLIENT_H_

#include <mmdeviceapi.h>
#include <windows.h>

#include <audioclient.h>
#include <stdint.h>
#include <wrl.h>

#include <optional>
#include <vector>

#include "base/synchronization/waitable_event.h"
#include "base/threading/sequence_bound.h"
#include "base/timer/timer.h"
#include "base/win/scoped_handle.h"

namespace media {

// Mock IAudioClient for testing without audio hardware or real WASAPI.
// Used by FakeWinWASAPIEnvironment (process loopback) and FakeIMMDevice
// (endpoint capture and loopback, configured via `Config`).
// Instances must be destroyed before `base::test::TaskEnvironment` teardown,
// because `~FakeIAudioClient()` synchronously stops its ThreadPool streamer
// when still running (for example, the endpoint loopback render helper).
class FakeIAudioClient
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase,
          IAudioClient> {
 public:
  enum class ClientType { kDefaultDevice, kProcessLoopbackDevice };

  struct Config {
    Config();
    Config(const Config&);
    Config& operator=(const Config&);
    Config(Config&&) noexcept;
    Config& operator=(Config&&) noexcept;
    ~Config();

    // Returned by GetMixFormat(). Defaults to 2ch 44.1 kHz 16-bit PCM if unset.
    std::optional<WAVEFORMATEXTENSIBLE> mix_format;
    // Returned by IsFormatSupported(). Defaults to E_NOTIMPL.
    HRESULT is_format_supported_result = E_NOTIMPL;
    // Rejects AUDCLNT_STREAMFLAGS_LOOPBACK Initialize() calls with
    // AUDCLNT_E_UNSUPPORTED_FORMAT unless the format matches `mix_format`.
    bool require_mix_format_for_loopback = false;
    // Rejects WAVEFORMATEXTENSIBLE Initialize() calls with E_INVALIDARG if a
    // non-zero `dwChannelMask` bit count disagrees with `nChannels`.
    bool require_matching_channel_mask = false;
    // Optional single-frame raw byte payload repeated across each packet by
    // FakeIAudioCaptureClient (defaults to 1-filled bytes when empty).
    std::vector<uint8_t> frame_bytes;
  };

  explicit FakeIAudioClient(ClientType client_type);
  FakeIAudioClient(ClientType client_type, Config config);
  FakeIAudioClient(const FakeIAudioClient&) = delete;
  FakeIAudioClient& operator=(const FakeIAudioClient&) = delete;
  ~FakeIAudioClient() override;

  // Format and stream flags from the last successful Initialize() call.
  const std::optional<WAVEFORMATEXTENSIBLE>& initialized_format() const {
    return initialized_format_;
  }
  DWORD initialized_flags() const { return initialized_flags_; }

  // IAudioClient methods
  IFACEMETHODIMP(GetBufferSize)(UINT32* buffer_size) override;
  IFACEMETHODIMP(GetCurrentPadding)(UINT32* padding) override;
  IFACEMETHODIMP(GetDevicePeriod)(
      REFERENCE_TIME* default_device_period,
      REFERENCE_TIME* minimum_device_period) override;
  IFACEMETHODIMP(GetMixFormat)(WAVEFORMATEX** device_format) override;
  IFACEMETHODIMP(GetService)(REFIID riid, void** service) override;
  IFACEMETHODIMP(GetStreamLatency)(REFERENCE_TIME* phnsLatency) override;
  IFACEMETHODIMP(Initialize)(AUDCLNT_SHAREMODE share_mode,
                             DWORD stream_flags,
                             REFERENCE_TIME buffer_duration,
                             REFERENCE_TIME periodicity,
                             const WAVEFORMATEX* format,
                             LPCGUID audio_session_guid) override;
  IFACEMETHODIMP(IsFormatSupported)(AUDCLNT_SHAREMODE share_mode,
                                    const WAVEFORMATEX* format,
                                    WAVEFORMATEX** closest_match) override;
  IFACEMETHODIMP(Reset)() override;
  IFACEMETHODIMP(SetEventHandle)(HANDLE event_handle) override;
  IFACEMETHODIMP(Start)() override;
  IFACEMETHODIMP(Stop)() override;

 private:
  class DataStreamer {
   public:
    explicit DataStreamer(base::win::ScopedHandle buffer_ready_event_handle);
    DataStreamer(const DataStreamer&) = delete;
    DataStreamer& operator=(const DataStreamer&) = delete;
    ~DataStreamer();

    void Stop(base::WaitableEvent& stop_event);

   private:
    void StreamData();

    base::win::ScopedHandle buffer_ready_event_handle_;
    base::RepeatingTimer timer_;
  };

  const ClientType client_type_;
  const Config config_;
  std::optional<WAVEFORMATEXTENSIBLE> initialized_format_;
  DWORD initialized_flags_ = 0;
  // Owned duplicate of the SetEventHandle() event so the streamer never
  // signals a closed handle if this fake outlives the stream.
  base::win::ScopedHandle buffer_ready_event_handle_;
  // Have the `streamer_` run on a sequence, to make sure that it can be stopped
  // properly when the `FakeIAudioClient` is destructed.
  base::SequenceBound<DataStreamer> streamer_;
  Microsoft::WRL::ComPtr<IAudioCaptureClient> audio_capture_client_ = nullptr;
  // Size of each audio buffer in audio frames.
  // Example: 10ms between samples and 48kHz sample rate => 480 audio frames.
  UINT32 buffer_size_frames_ = 0;
  // The size of an audio frame in bytes.
  WORD frame_size_bytes_ = 0;
};

}  // namespace media

#endif  // MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IAUDIO_CLIENT_H_
