// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IMM_DEVICE_H_
#define MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IMM_DEVICE_H_

#include <mmdeviceapi.h>
#include <windows.h>

#include <endpointvolume.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <vector>

#include "media/audio/win/test_support/fake_iaudio_client.h"

namespace media {

// Minimal IMMDevice fake for WASAPI endpoint capture/loopback tests.
// Activates FakeIAudioClient instances configured with `client_config` and a
// stub IAudioEndpointVolume.
//
// WASAPIAudioInputStream gets every non-process-loopback IAudioClient from an
// IMMDevice (SetCaptureDevice() and ActivateAudioClientInterface()), and for
// endpoint loopback it activates a second IAudioClient on the same device to
// drive capture with render events. Without a fake device, those tests would
// need real hardware with the right mix format. Inject it with
// WASAPIAudioInputStream::SetEndpointDeviceForTesting().
// Instances must be destroyed before `base::test::TaskEnvironment` teardown
// because `activated_clients_` retains `FakeIAudioClient` instances past
// `stream.Close()`, and `~FakeIAudioClient()` synchronously waits on the
// ThreadPool to stop any still-running streamer.
class FakeIMMDevice final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase,
          IMMDevice> {
 public:
  explicit FakeIMMDevice(FakeIAudioClient::Config client_config = {});
  FakeIMMDevice(const FakeIMMDevice&) = delete;
  FakeIMMDevice& operator=(const FakeIMMDevice&) = delete;
  ~FakeIMMDevice() override;

  // Every FakeIAudioClient returned by Activate(), in activation order. For
  // endpoint loopback, [0] is the loopback capture client and [1] is the
  // render client that provides buffer events. Holding references keeps the
  // clients alive after the stream closes so tests can inspect them.
  const std::vector<Microsoft::WRL::ComPtr<FakeIAudioClient>>&
  activated_clients() const {
    return activated_clients_;
  }

  // IMMDevice:
  IFACEMETHODIMP Activate(REFIID iid,
                          DWORD cls_ctx,
                          PROPVARIANT* activation_params,
                          void** interface_out) override;
  IFACEMETHODIMP OpenPropertyStore(DWORD access,
                                   IPropertyStore** properties) override;
  IFACEMETHODIMP GetId(LPWSTR* device_id) override;
  IFACEMETHODIMP GetState(DWORD* state) override;

 private:
  const FakeIAudioClient::Config client_config_;
  Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpoint_volume_;
  std::vector<Microsoft::WRL::ComPtr<FakeIAudioClient>> activated_clients_;
};

}  // namespace media

#endif  // MEDIA_AUDIO_WIN_TEST_SUPPORT_FAKE_IMM_DEVICE_H_
