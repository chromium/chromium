// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_win.h"

#include <objbase.h>

#include <mmdeviceapi.h>

#include <endpointvolume.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ttc/core/async_output_volume_monitor.h"

namespace ttc {

namespace {

std::optional<float> SanitizeVolumeLevel(float level) {
  if (!std::isfinite(level)) {
    return std::nullopt;
  }
  return std::clamp(level, 0.0f, 1.0f);
}

std::optional<OutputVolumeState> ReadEndpointState(
    IAudioEndpointVolume* endpoint_volume) {
  if (!endpoint_volume) {
    return std::nullopt;
  }
  BOOL muted = FALSE;
  const HRESULT mute_hr = endpoint_volume->GetMute(&muted);
  float level = 0.0f;
  const HRESULT level_hr = endpoint_volume->GetMasterVolumeLevelScalar(&level);
  if (FAILED(mute_hr) && FAILED(level_hr)) {
    return std::nullopt;
  }
  return OutputVolumeState{
      .muted = SUCCEEDED(mute_hr) && muted != FALSE,
      .level = SUCCEEDED(level_hr) ? SanitizeVolumeLevel(level) : std::nullopt,
  };
}

// Runs all blocking Windows Core Audio COM calls on a MayBlock() worker
// sequence (browser thread-pool workers join COM MTA on Windows).
class Backend : public AsyncOutputVolumeMonitor::Backend {
 public:
  Backend(AsyncOutputVolumeMonitor::StateCallback on_state,
          Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator)
      : on_state_(std::move(on_state)), enumerator_(std::move(enumerator)) {
    if (!enumerator_) {
      HRESULT hr =
          CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator_));
      if (FAILED(hr) || !enumerator_) {
        return;
      }
    }

    client_ = Microsoft::WRL::Make<NotificationClient>(
        base::SequencedTaskRunner::GetCurrentDefault(),
        weak_factory_.GetWeakPtr());
    if (SUCCEEDED(
            enumerator_->RegisterEndpointNotificationCallback(client_.Get()))) {
      enumerator_registered_ = true;
    }

    BindDefaultEndpoint();
    ReadAndNotify();
  }

  Backend(const Backend&) = delete;
  Backend& operator=(const Backend&) = delete;

  ~Backend() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    weak_factory_.InvalidateWeakPtrs();
    UnbindEndpoint();
    if (enumerator_registered_ && enumerator_ && client_) {
      enumerator_->UnregisterEndpointNotificationCallback(client_.Get());
    }
  }

 private:
  // COM-refcounted callback object so OS MTA threads cannot race with
  // Backend destruction.
  class NotificationClient
      : public Microsoft::WRL::RuntimeClass<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
            IMMNotificationClient,
            IAudioEndpointVolumeCallback> {
   public:
    NotificationClient(scoped_refptr<base::SequencedTaskRunner> worker_runner,
                       base::WeakPtr<Backend> backend)
        : worker_runner_(std::move(worker_runner)),
          backend_(std::move(backend)) {}

    // IMMNotificationClient:
    IFACEMETHODIMP OnDefaultDeviceChanged(EDataFlow flow,
                                          ERole role,
                                          LPCWSTR default_device_id) override {
      if (flow == eRender && role == eConsole) {
        worker_runner_->PostTask(
            FROM_HERE,
            base::BindOnce(&Backend::OnDefaultDeviceChanged, backend_));
      }
      return S_OK;
    }
    IFACEMETHODIMP OnDeviceStateChanged(LPCWSTR device_id,
                                        DWORD new_state) override {
      return S_OK;
    }
    IFACEMETHODIMP OnDeviceAdded(LPCWSTR device_id) override { return S_OK; }
    IFACEMETHODIMP OnDeviceRemoved(LPCWSTR device_id) override { return S_OK; }
    IFACEMETHODIMP OnPropertyValueChanged(LPCWSTR device_id,
                                          const PROPERTYKEY key) override {
      return S_OK;
    }

    // IAudioEndpointVolumeCallback:
    IFACEMETHODIMP OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override {
      // Re-read the active endpoint on the worker sequence instead of
      // forwarding `data` directly so an in-flight callback from a previous
      // default endpoint cannot overwrite the newly bound endpoint's state.
      worker_runner_->PostTask(
          FROM_HERE, base::BindOnce(&Backend::ReadAndNotify, backend_));
      return S_OK;
    }

   private:
    const scoped_refptr<base::SequencedTaskRunner> worker_runner_;
    const base::WeakPtr<Backend> backend_;
  };

  void BindDefaultEndpoint() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    UnbindEndpoint();

    Microsoft::WRL::ComPtr<IMMDevice> device;
    if (FAILED(
            enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
        !device) {
      return;
    }

    Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpoint_volume;
    if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume),
                                CLSCTX_INPROC_SERVER, nullptr,
                                &endpoint_volume)) ||
        !endpoint_volume) {
      return;
    }

    if (SUCCEEDED(
            endpoint_volume->RegisterControlChangeNotify(client_.Get()))) {
      endpoint_registered_ = true;
    }
    endpoint_volume_ = std::move(endpoint_volume);
  }

  void UnbindEndpoint() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (endpoint_registered_ && endpoint_volume_ && client_) {
      endpoint_volume_->UnregisterControlChangeNotify(client_.Get());
    }
    endpoint_registered_ = false;
    endpoint_volume_.Reset();
  }

  void OnDefaultDeviceChanged() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    BindDefaultEndpoint();
    ReadAndNotify();
  }

  void ReadAndNotify() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    on_state_.Run(ReadEndpointState(endpoint_volume_.Get()));
  }

  SEQUENCE_CHECKER(sequence_checker_);
  const AsyncOutputVolumeMonitor::StateCallback on_state_;
  Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
  Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpoint_volume_;
  Microsoft::WRL::ComPtr<NotificationClient> client_;
  bool enumerator_registered_ = false;
  bool endpoint_registered_ = false;
  base::WeakPtrFactory<Backend> weak_factory_{this};
};

std::unique_ptr<OutputVolumeMonitor> CreateMonitor(
    OutputVolumeMonitor::StateChangedCallback callback,
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator) {
  auto factory = base::BindOnce(
      [](Microsoft::WRL::ComPtr<IMMDeviceEnumerator> bound_enumerator,
         AsyncOutputVolumeMonitor::StateCallback on_state)
          -> std::unique_ptr<AsyncOutputVolumeMonitor::Backend> {
        return std::make_unique<Backend>(std::move(on_state),
                                         std::move(bound_enumerator));
      },
      std::move(enumerator));
  return std::make_unique<AsyncOutputVolumeMonitor>(std::move(callback),
                                                    std::move(factory));
}

}  // namespace

std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorWinForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator) {
  CHECK(enumerator);
  return CreateMonitor(std::move(callback), std::move(enumerator));
}

// static
std::unique_ptr<OutputVolumeMonitor> OutputVolumeMonitor::CreateForPlatform(
    StateChangedCallback callback) {
  return CreateMonitor(std::move(callback), nullptr);
}

}  // namespace ttc
