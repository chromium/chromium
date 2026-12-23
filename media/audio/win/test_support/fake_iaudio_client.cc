// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/win/test_support/fake_iaudio_client.h"

#include <objbase.h>

#include <mmdeviceapi.h>
#include <windows.h>

#include <audioclient.h>
#include <ksmedia.h>
#include <wrl.h>

#include <bit>
#include <functional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "media/audio/win/core_audio_util_win.h"
#include "media/audio/win/test_support/fake_iaudio_capture_client.h"

namespace {

// The audio engine typically processes events at a rate of 100Hz.
constexpr base::TimeDelta kSamplingPeriodMs = base::Milliseconds(10);
// Maximum latency for the current stream.
constexpr base::TimeDelta kStreamLatencyMs = 10 * kSamplingPeriodMs;

GUID GetSubFormat(const WAVEFORMATEXTENSIBLE& format) {
  if (format.Format.wFormatTag == WAVE_FORMAT_PCM) {
    return KSDATAFORMAT_SUBTYPE_PCM;
  }
  if (format.Format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
    return KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
  }
  return format.SubFormat;
}

bool IsExtensibleFormat(const WAVEFORMATEXTENSIBLE& format) {
  return format.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
         format.Format.cbSize >= 22;
}

HRESULT DuplicateEventHandle(HANDLE source, base::win::ScopedHandle& out) {
  HANDLE duplicated = nullptr;
  if (!::DuplicateHandle(::GetCurrentProcess(), source, ::GetCurrentProcess(),
                         &duplicated, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
    return HRESULT_FROM_WIN32(::GetLastError());
  }
  out.Set(duplicated);
  return S_OK;
}

// Returned by FakeIAudioClient::GetService(). WASAPIAudioInputStream requests
// ISimpleAudioVolume for every non-process-loopback stream and fails Open()
// with OPEN_RESULT_NO_AUDIO_VOLUME if it is missing. It also backs
// SetVolume()/GetVolume()/IsMuted(), so the fake stores level and mute state.
class FakeSimpleAudioVolume final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase,
          ISimpleAudioVolume> {
 public:
  // ISimpleAudioVolume:
  IFACEMETHODIMP SetMasterVolume(float level, LPCGUID event_context) override {
    level_ = level;
    return S_OK;
  }
  IFACEMETHODIMP GetMasterVolume(float* level) override {
    *level = level_;
    return S_OK;
  }
  IFACEMETHODIMP SetMute(const BOOL mute, LPCGUID event_context) override {
    muted_ = mute;
    return S_OK;
  }
  IFACEMETHODIMP GetMute(BOOL* mute) override {
    *mute = muted_;
    return S_OK;
  }

 private:
  float level_ = 1.0f;
  BOOL muted_ = FALSE;
};

}  // namespace

namespace media {

FakeIAudioClient::Config::Config() = default;
FakeIAudioClient::Config::Config(const Config&) = default;
FakeIAudioClient::Config& FakeIAudioClient::Config::operator=(const Config&) =
    default;
FakeIAudioClient::Config::Config(Config&&) noexcept = default;
FakeIAudioClient::Config& FakeIAudioClient::Config::operator=(
    Config&&) noexcept = default;
FakeIAudioClient::Config::~Config() = default;

FakeIAudioClient::DataStreamer::DataStreamer(
    base::win::ScopedHandle buffer_ready_event_handle)
    : buffer_ready_event_handle_(std::move(buffer_ready_event_handle)) {
  // Stream once immediately.
  StreamData();
  // And again every kSamplingPeriodMs milliseconds.
  timer_.Start(FROM_HERE, kSamplingPeriodMs,
               base::BindRepeating(&FakeIAudioClient::DataStreamer::StreamData,
                                   base::Unretained(this)));
}

FakeIAudioClient::DataStreamer::~DataStreamer() = default;

void FakeIAudioClient::DataStreamer::Stop(base::WaitableEvent& stop_event) {
  timer_.Stop();
  stop_event.Signal();
}

void FakeIAudioClient::DataStreamer::StreamData() {
  if (buffer_ready_event_handle_.is_valid()) {
    ::SetEvent(buffer_ready_event_handle_.Get());
  }
}

FakeIAudioClient::FakeIAudioClient(ClientType client_type)
    : FakeIAudioClient(client_type, Config{}) {}

FakeIAudioClient::FakeIAudioClient(ClientType client_type, Config config)
    : client_type_(client_type), config_(std::move(config)) {}

FakeIAudioClient::~FakeIAudioClient() {
  // WASAPIAudioInputStream never calls Stop() on its endpoint loopback render
  // client, so its streamer may still be running here. Stop it synchronously
  // so the timer does not outlive the client.
  Stop();
}

IFACEMETHODIMP FakeIAudioClient::GetBufferSize(UINT32* buffer_size) {
  *buffer_size = buffer_size_frames_;
  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::GetCurrentPadding(UINT32* padding) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeIAudioClient::GetDevicePeriod(
    REFERENCE_TIME* default_device_period,
    REFERENCE_TIME* minimum_device_period) {
  const REFERENCE_TIME period_in_100ns_units =
      kSamplingPeriodMs.InMicroseconds() * 10;
  if (default_device_period) {
    *default_device_period = period_in_100ns_units;
  }
  if (minimum_device_period) {
    *minimum_device_period = period_in_100ns_units;
  }
  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::GetMixFormat(WAVEFORMATEX** device_format) {
  // Like the real API, allocate with CoTaskMemAlloc: the caller owns the
  // result and frees it with CoTaskMemFree (via base::win::ScopedCoMem).
  WAVEFORMATEXTENSIBLE* pFormat = static_cast<WAVEFORMATEXTENSIBLE*>(
      CoTaskMemAlloc(sizeof(WAVEFORMATEXTENSIBLE)));
  CHECK(pFormat);
  if (config_.mix_format.has_value()) {
    *pFormat = *config_.mix_format;
  } else {
    // For testing purposes, we default to Signed 16-bit integer.
    *pFormat = {};
    pFormat->Format.wFormatTag = WAVE_FORMAT_PCM;
    pFormat->Format.nChannels = 2;
    pFormat->Format.nSamplesPerSec = 44100;
    pFormat->Format.wBitsPerSample = 16;
    pFormat->Format.nBlockAlign =
        (pFormat->Format.nChannels * pFormat->Format.wBitsPerSample) / 8;
    pFormat->Format.nAvgBytesPerSec =
        pFormat->Format.nSamplesPerSec * pFormat->Format.nBlockAlign;
    pFormat->Format.cbSize = 22;

    pFormat->Samples.wValidBitsPerSample = 16;
    pFormat->dwChannelMask = KSAUDIO_SPEAKER_STEREO;
    pFormat->SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
  }

  *device_format = reinterpret_cast<WAVEFORMATEX*>(pFormat);
  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::GetService(REFIID riid, void** service) {
  if (frame_size_bytes_ == 0) {
    return AUDCLNT_E_NOT_INITIALIZED;
  }

  if (riid == __uuidof(IAudioCaptureClient)) {
    audio_capture_client_ = Microsoft::WRL::Make<FakeIAudioCaptureClient>(
        client_type_, buffer_size_frames_, frame_size_bytes_,
        config_.frame_bytes);
    audio_capture_client_.CopyTo(
        reinterpret_cast<IAudioCaptureClient**>(service));
    return S_OK;
  }

  if (riid == __uuidof(ISimpleAudioVolume)) {
    auto volume = Microsoft::WRL::Make<FakeSimpleAudioVolume>();
    return volume.CopyTo(riid, service);
  }

  return E_NOTIMPL;
}

IFACEMETHODIMP FakeIAudioClient::GetStreamLatency(REFERENCE_TIME* latency) {
  const REFERENCE_TIME latency_in_100ns_units =
      kStreamLatencyMs.InMicroseconds() * 10;
  *latency = latency_in_100ns_units;
  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::Initialize(AUDCLNT_SHAREMODE share_mode,
                                            DWORD stream_flags,
                                            REFERENCE_TIME buffer_duration,
                                            REFERENCE_TIME periodicity,
                                            const WAVEFORMATEX* format,
                                            LPCGUID audio_session_guid) {
  VLOG(1) << CoreAudioUtil::WaveFormatToString(
      const_cast<WAVEFORMATEX*>(format));

  WAVEFORMATEXTENSIBLE copy = {};
  // Only read the extensible part when the header says it is there; a plain
  // WAVEFORMATEX is shorter than WAVEFORMATEXTENSIBLE.
  if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= 22) {
    copy = *reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
  } else {
    copy.Format = *format;
  }

  if (config_.require_matching_channel_mask &&
      copy.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
      copy.dwChannelMask != 0 &&
      std::popcount(copy.dwChannelMask) != copy.Format.nChannels) {
    return E_INVALIDARG;
  }

  if (config_.require_mix_format_for_loopback &&
      (stream_flags & AUDCLNT_STREAMFLAGS_LOOPBACK) &&
      config_.mix_format.has_value()) {
    const WAVEFORMATEXTENSIBLE& mix = *config_.mix_format;
    bool matches_mix =
        copy.Format.nChannels == mix.Format.nChannels &&
        copy.Format.nSamplesPerSec == mix.Format.nSamplesPerSec &&
        copy.Format.wBitsPerSample == mix.Format.wBitsPerSample &&
        copy.Format.nBlockAlign == mix.Format.nBlockAlign &&
        IsEqualGUID(GetSubFormat(copy), GetSubFormat(mix));
    if (matches_mix && IsExtensibleFormat(mix)) {
      matches_mix =
          IsExtensibleFormat(copy) && copy.dwChannelMask == mix.dwChannelMask &&
          copy.Samples.wValidBitsPerSample == mix.Samples.wValidBitsPerSample;
    }
    if (!matches_mix) {
      return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }
  }

  initialized_format_ = copy;
  initialized_flags_ = stream_flags;
  buffer_size_frames_ = static_cast<UINT32>(
      (format->nSamplesPerSec * kSamplingPeriodMs.InMicroseconds()) /
      base::Time::kMicrosecondsPerSecond);
  frame_size_bytes_ = (format->wBitsPerSample / 8) * format->nChannels;

  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::IsFormatSupported(
    AUDCLNT_SHAREMODE share_mode,
    const WAVEFORMATEX* format,
    WAVEFORMATEX** closest_match) {
  if (closest_match) {
    *closest_match = nullptr;
  }
  return config_.is_format_supported_result;
}

IFACEMETHODIMP FakeIAudioClient::Reset() {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeIAudioClient::SetEventHandle(HANDLE event_handle) {
  if (!event_handle) {
    buffer_ready_event_handle_.Close();
    return S_OK;
  }
  // Keep our own duplicate instead of the caller's handle; see the comment on
  // `buffer_ready_event_handle_`.
  return DuplicateEventHandle(event_handle, buffer_ready_event_handle_);
}

IFACEMETHODIMP FakeIAudioClient::Start() {
  // A client initialized without AUDCLNT_STREAMFLAGS_EVENTCALLBACK has no
  // event handle. That is the case for the endpoint loopback capture client,
  // whose buffer events come from a separate render client instead. Starting
  // it is a no-op here, as the stream reads it when the render client fires.
  if (!buffer_ready_event_handle_.is_valid() || !streamer_.is_null()) {
    return S_OK;  // No event handle or already running.
  }

  base::win::ScopedHandle streamer_event;
  const HRESULT hr =
      DuplicateEventHandle(buffer_ready_event_handle_.Get(), streamer_event);
  if (FAILED(hr)) {
    return hr;
  }

  // Start the streamer, giving it its own handle to signal. The streamer runs
  // on another sequence, so a separate handle keeps it valid even if
  // SetEventHandle() closes or replaces `buffer_ready_event_handle_`.
  streamer_.emplace(base::ThreadPool::CreateSequencedTaskRunner({}),
                    std::move(streamer_event));
  return S_OK;
}

IFACEMETHODIMP FakeIAudioClient::Stop() {
  if (streamer_.is_null()) {
    return S_OK;  // Not running.
  }

  // Stop the streamer and wait for it to acknowledge.
  base::WaitableEvent stop_event;
  streamer_.AsyncCall(&DataStreamer::Stop).WithArgs(std::ref(stop_event));
  stop_event.Wait();

  // Destroy the streamer.
  streamer_.Reset();

  return S_OK;
}

}  // namespace media
