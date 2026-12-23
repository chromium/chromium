// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/win/test_support/fake_imm_device.h"

#include <mmdeviceapi.h>
#include <windows.h>

#include <audioclient.h>
#include <endpointvolume.h>
#include <wrl/implements.h>

#include <utility>

#include "media/audio/win/test_support/fake_iaudio_client.h"

namespace media {

namespace {

// Returned by FakeIMMDevice::Activate(IAudioEndpointVolume).
// WASAPIAudioInputStream::SetCaptureDevice() fails Open() with
// OPEN_RESULT_ACTIVATION_FAILED if this interface cannot be activated. Only
// mute is implemented, because Start() and Stop() get and set it for
// kLoopbackWithMuteDeviceId.
class FakeAudioEndpointVolume final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase,
          IAudioEndpointVolume> {
 public:
  // IAudioEndpointVolume:
  IFACEMETHODIMP RegisterControlChangeNotify(
      IAudioEndpointVolumeCallback* notify) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP UnregisterControlChangeNotify(
      IAudioEndpointVolumeCallback* notify) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetChannelCount(UINT* channel_count) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetMasterVolumeLevel(float level_db,
                                      LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetMasterVolumeLevelScalar(float level,
                                            LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetMasterVolumeLevel(float* level_db) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetMasterVolumeLevelScalar(float* level) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetChannelVolumeLevel(UINT channel,
                                       float level_db,
                                       LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetChannelVolumeLevelScalar(UINT channel,
                                             float level,
                                             LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetChannelVolumeLevel(UINT channel, float* level_db) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetChannelVolumeLevelScalar(UINT channel,
                                             float* level) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP SetMute(BOOL mute, LPCGUID event_context) override {
    muted_ = mute;
    return S_OK;
  }
  IFACEMETHODIMP GetMute(BOOL* mute) override {
    *mute = muted_;
    return S_OK;
  }
  IFACEMETHODIMP GetVolumeStepInfo(UINT* step, UINT* step_count) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP VolumeStepUp(LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP VolumeStepDown(LPCGUID event_context) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP QueryHardwareSupport(DWORD* hardware_support_mask) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetVolumeRange(float* min_db,
                                float* max_db,
                                float* increment_db) override {
    return E_NOTIMPL;
  }

 private:
  BOOL muted_ = FALSE;
};

}  // namespace

FakeIMMDevice::FakeIMMDevice(FakeIAudioClient::Config client_config)
    : client_config_(std::move(client_config)),
      endpoint_volume_(Microsoft::WRL::Make<FakeAudioEndpointVolume>()) {}

FakeIMMDevice::~FakeIMMDevice() = default;

IFACEMETHODIMP FakeIMMDevice::Activate(REFIID iid,
                                       DWORD cls_ctx,
                                       PROPVARIANT* activation_params,
                                       void** interface_out) {
  if (iid == __uuidof(IAudioEndpointVolume)) {
    return endpoint_volume_.CopyTo(iid, interface_out);
  }
  if (iid == __uuidof(IAudioClient)) {
    auto client = Microsoft::WRL::Make<FakeIAudioClient>(
        FakeIAudioClient::ClientType::kDefaultDevice, client_config_);
    activated_clients_.push_back(client);
    return client.CopyTo(iid, interface_out);
  }
  *interface_out = nullptr;
  return E_NOINTERFACE;
}

IFACEMETHODIMP FakeIMMDevice::OpenPropertyStore(DWORD access,
                                                IPropertyStore** properties) {
  // RawProcessingSupported() treats a failure as "raw processing not
  // supported" and only logs a warning, so the stream uses its default mode.
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeIMMDevice::GetId(LPWSTR* device_id) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeIMMDevice::GetState(DWORD* state) {
  // SetCaptureDevice() fails Open() with OPEN_RESULT_DEVICE_NOT_ACTIVE unless
  // the device is active.
  *state = DEVICE_STATE_ACTIVE;
  return S_OK;
}

}  // namespace media
