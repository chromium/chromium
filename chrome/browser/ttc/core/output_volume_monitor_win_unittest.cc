// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_win.h"

#include <objbase.h>

#include <mmdeviceapi.h>

#include <endpointvolume.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/task_environment.h"
#include "base/thread_annotations.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using ::testing::ElementsAre;

class FakeAudioEndpointVolume final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IAudioEndpointVolume> {
 public:
  FakeAudioEndpointVolume(bool muted, float level)
      : muted_(muted), level_(level) {}

  FakeAudioEndpointVolume(const FakeAudioEndpointVolume&) = delete;
  FakeAudioEndpointVolume& operator=(const FakeAudioEndpointVolume&) = delete;
  ~FakeAudioEndpointVolume() override = default;

  void SetState(bool muted, float level) {
    base::AutoLock auto_lock(lock_);
    muted_ = muted;
    level_ = level;
  }

  void SetResults(HRESULT mute_hr, HRESULT level_hr) {
    base::AutoLock auto_lock(lock_);
    mute_hr_ = mute_hr;
    level_hr_ = level_hr;
  }

  void Notify() {
    Microsoft::WRL::ComPtr<IAudioEndpointVolumeCallback> callback;
    {
      base::AutoLock auto_lock(lock_);
      callback = callback_;
    }
    ASSERT_TRUE(callback);
    AUDIO_VOLUME_NOTIFICATION_DATA data = {};
    EXPECT_EQ(callback->OnNotify(&data), S_OK);
  }

  bool has_callback() const {
    base::AutoLock auto_lock(lock_);
    return callback_ != nullptr;
  }

  int register_count() const {
    base::AutoLock auto_lock(lock_);
    return register_count_;
  }

  int unregister_count() const {
    base::AutoLock auto_lock(lock_);
    return unregister_count_;
  }

  // IAudioEndpointVolume:
  IFACEMETHODIMP RegisterControlChangeNotify(
      IAudioEndpointVolumeCallback* notify) override {
    base::AutoLock auto_lock(lock_);
    callback_ = notify;
    ++register_count_;
    return S_OK;
  }

  IFACEMETHODIMP UnregisterControlChangeNotify(
      IAudioEndpointVolumeCallback* notify) override {
    base::AutoLock auto_lock(lock_);
    if (callback_.Get() != notify) {
      return E_INVALIDARG;
    }
    callback_.Reset();
    ++unregister_count_;
    return S_OK;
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
    base::AutoLock auto_lock(lock_);
    if (FAILED(level_hr_)) {
      return level_hr_;
    }
    *level = level_;
    return S_OK;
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
    return E_NOTIMPL;
  }

  IFACEMETHODIMP GetMute(BOOL* mute) override {
    base::AutoLock auto_lock(lock_);
    if (FAILED(mute_hr_)) {
      return mute_hr_;
    }
    *mute = muted_ ? TRUE : FALSE;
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
  mutable base::Lock lock_;
  bool muted_ GUARDED_BY(lock_) = false;
  float level_ GUARDED_BY(lock_) = 0.0f;
  HRESULT mute_hr_ GUARDED_BY(lock_) = S_OK;
  HRESULT level_hr_ GUARDED_BY(lock_) = S_OK;
  Microsoft::WRL::ComPtr<IAudioEndpointVolumeCallback> callback_
      GUARDED_BY(lock_);
  int register_count_ GUARDED_BY(lock_) = 0;
  int unregister_count_ GUARDED_BY(lock_) = 0;
};

class FakeMMDevice final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMMDevice> {
 public:
  explicit FakeMMDevice(
      Microsoft::WRL::ComPtr<FakeAudioEndpointVolume> endpoint_volume)
      : endpoint_volume_(std::move(endpoint_volume)) {}

  FakeMMDevice(const FakeMMDevice&) = delete;
  FakeMMDevice& operator=(const FakeMMDevice&) = delete;
  ~FakeMMDevice() override = default;

  // IMMDevice:
  IFACEMETHODIMP Activate(REFIID iid,
                          DWORD cls_ctx,
                          PROPVARIANT* activation_params,
                          void** interface_out) override {
    if (iid != __uuidof(IAudioEndpointVolume)) {
      *interface_out = nullptr;
      return E_NOINTERFACE;
    }
    if (!endpoint_volume_) {
      *interface_out = nullptr;
      return E_FAIL;
    }
    return endpoint_volume_.CopyTo(iid, interface_out);
  }

  IFACEMETHODIMP OpenPropertyStore(DWORD access,
                                   IPropertyStore** properties) override {
    return E_NOTIMPL;
  }
  IFACEMETHODIMP GetId(LPWSTR* device_id) override { return E_NOTIMPL; }
  IFACEMETHODIMP GetState(DWORD* state) override { return E_NOTIMPL; }

 private:
  const Microsoft::WRL::ComPtr<FakeAudioEndpointVolume> endpoint_volume_;
};

class FakeMMDeviceEnumerator final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMMDeviceEnumerator> {
 public:
  FakeMMDeviceEnumerator() = default;
  FakeMMDeviceEnumerator(const FakeMMDeviceEnumerator&) = delete;
  FakeMMDeviceEnumerator& operator=(const FakeMMDeviceEnumerator&) = delete;
  ~FakeMMDeviceEnumerator() override = default;

  void SetDefaultDevice(Microsoft::WRL::ComPtr<IMMDevice> device) {
    base::AutoLock auto_lock(lock_);
    default_device_ = std::move(device);
  }

  void NotifyDefaultDeviceChanged(EDataFlow flow, ERole role) {
    Microsoft::WRL::ComPtr<IMMNotificationClient> client;
    {
      base::AutoLock auto_lock(lock_);
      client = client_;
    }
    ASSERT_TRUE(client);
    EXPECT_EQ(client->OnDefaultDeviceChanged(flow, role, L"device"), S_OK);
  }

  bool has_client() const {
    base::AutoLock auto_lock(lock_);
    return client_ != nullptr;
  }

  int register_count() const {
    base::AutoLock auto_lock(lock_);
    return register_count_;
  }

  int unregister_count() const {
    base::AutoLock auto_lock(lock_);
    return unregister_count_;
  }

  // IMMDeviceEnumerator:
  IFACEMETHODIMP EnumAudioEndpoints(EDataFlow data_flow,
                                    DWORD state_mask,
                                    IMMDeviceCollection** devices) override {
    return E_NOTIMPL;
  }

  IFACEMETHODIMP GetDefaultAudioEndpoint(EDataFlow data_flow,
                                         ERole role,
                                         IMMDevice** endpoint) override {
    base::AutoLock auto_lock(lock_);
    if (data_flow != eRender || role != eConsole || !default_device_) {
      *endpoint = nullptr;
      return E_FAIL;
    }
    return default_device_.CopyTo(endpoint);
  }

  IFACEMETHODIMP GetDevice(LPCWSTR device_id, IMMDevice** device) override {
    return E_NOTIMPL;
  }

  IFACEMETHODIMP RegisterEndpointNotificationCallback(
      IMMNotificationClient* client) override {
    base::AutoLock auto_lock(lock_);
    client_ = client;
    ++register_count_;
    return S_OK;
  }

  IFACEMETHODIMP UnregisterEndpointNotificationCallback(
      IMMNotificationClient* client) override {
    base::AutoLock auto_lock(lock_);
    if (client_.Get() != client) {
      return E_INVALIDARG;
    }
    client_.Reset();
    ++unregister_count_;
    return S_OK;
  }

 private:
  mutable base::Lock lock_;
  Microsoft::WRL::ComPtr<IMMDevice> default_device_ GUARDED_BY(lock_);
  Microsoft::WRL::ComPtr<IMMNotificationClient> client_ GUARDED_BY(lock_);
  int register_count_ GUARDED_BY(lock_) = 0;
  int unregister_count_ GUARDED_BY(lock_) = 0;
};

class OutputVolumeMonitorWinTest : public testing::Test {
 protected:
  std::unique_ptr<OutputVolumeMonitor> CreateMonitor() {
    return CreateOutputVolumeMonitorWinForTesting(
        base::BindRepeating(&OutputVolumeMonitorWinTest::OnStateChanged,
                            base::Unretained(this)),
        enumerator_);
  }

  void Flush() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void OnStateChanged(const OutputVolumeState& state) {
    events_.push_back(state);
  }

  base::test::TaskEnvironment task_environment_;
  Microsoft::WRL::ComPtr<FakeMMDeviceEnumerator> enumerator_ =
      Microsoft::WRL::Make<FakeMMDeviceEnumerator>();
  std::vector<OutputVolumeState> events_;
};

TEST_F(OutputVolumeMonitorWinTest, ReadsInitialStateAndSanitizesVolume) {
  auto endpoint = Microsoft::WRL::Make<FakeAudioEndpointVolume>(false, 1.5f);
  enumerator_->SetDefaultDevice(Microsoft::WRL::Make<FakeMMDevice>(endpoint));

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState clamped_high{.muted = false, .level = 1.0f};
  EXPECT_EQ(monitor->GetState(), clamped_high);

  endpoint->SetState(false, -0.25f);
  endpoint->Notify();
  Flush();

  const OutputVolumeState clamped_low{.muted = false, .level = 0.0f};
  EXPECT_EQ(monitor->GetState(), clamped_low);

  endpoint->SetState(false, std::numeric_limits<float>::quiet_NaN());
  endpoint->Notify();
  Flush();

  const OutputVolumeState nan_level{.muted = false, .level = std::nullopt};
  EXPECT_EQ(monitor->GetState(), nan_level);

  endpoint->SetState(true, std::numeric_limits<float>::infinity());
  endpoint->Notify();
  Flush();

  const OutputVolumeState inf_muted{.muted = true, .level = std::nullopt};
  EXPECT_EQ(monitor->GetState(), inf_muted);
  EXPECT_THAT(events_,
              ElementsAre(clamped_high, clamped_low, nan_level, inf_muted));
}

TEST_F(OutputVolumeMonitorWinTest, HandlesPartialAndTotalReadFailures) {
  auto endpoint = Microsoft::WRL::Make<FakeAudioEndpointVolume>(true, 0.4f);
  endpoint->SetResults(/*mute_hr=*/E_FAIL, /*level_hr=*/S_OK);
  enumerator_->SetDefaultDevice(Microsoft::WRL::Make<FakeMMDevice>(endpoint));

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState level_only{.muted = false, .level = 0.4f};
  EXPECT_EQ(monitor->GetState(), level_only);

  endpoint->SetResults(/*mute_hr=*/S_OK, /*level_hr=*/E_FAIL);
  endpoint->Notify();
  Flush();

  const OutputVolumeState mute_only{.muted = true, .level = std::nullopt};
  EXPECT_EQ(monitor->GetState(), mute_only);

  endpoint->SetResults(/*mute_hr=*/E_FAIL, /*level_hr=*/E_FAIL);
  endpoint->Notify();
  Flush();

  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, ElementsAre(level_only, mute_only));
}

TEST_F(OutputVolumeMonitorWinTest, TracksDefaultDeviceSwitchAndFiltersRoles) {
  auto endpoint1 = Microsoft::WRL::Make<FakeAudioEndpointVolume>(false, 0.5f);
  auto endpoint2 = Microsoft::WRL::Make<FakeAudioEndpointVolume>(true, 0.8f);
  enumerator_->SetDefaultDevice(Microsoft::WRL::Make<FakeMMDevice>(endpoint1));

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState initial{.muted = false, .level = 0.5f};
  EXPECT_EQ(monitor->GetState(), initial);
  EXPECT_TRUE(endpoint1->has_callback());

  // Non-render or non-console default device changes are ignored.
  enumerator_->SetDefaultDevice(Microsoft::WRL::Make<FakeMMDevice>(endpoint2));
  enumerator_->NotifyDefaultDeviceChanged(eRender, eCommunications);
  enumerator_->NotifyDefaultDeviceChanged(eCapture, eConsole);
  Flush();

  EXPECT_EQ(monitor->GetState(), initial);
  EXPECT_TRUE(endpoint1->has_callback());
  EXPECT_FALSE(endpoint2->has_callback());

  // Switching the console render endpoint unregisters the old endpoint and
  // reads the new one.
  enumerator_->NotifyDefaultDeviceChanged(eRender, eConsole);
  Flush();

  const OutputVolumeState switched{.muted = true, .level = 0.8f};
  EXPECT_EQ(monitor->GetState(), switched);
  EXPECT_FALSE(endpoint1->has_callback());
  EXPECT_EQ(endpoint1->unregister_count(), 1);
  EXPECT_TRUE(endpoint2->has_callback());

  // Losing the default output device clears cached state without notifying.
  enumerator_->SetDefaultDevice(nullptr);
  enumerator_->NotifyDefaultDeviceChanged(eRender, eConsole);
  Flush();

  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_FALSE(endpoint2->has_callback());
  EXPECT_EQ(endpoint2->unregister_count(), 1);
  EXPECT_THAT(events_, ElementsAre(initial, switched));
}

TEST_F(OutputVolumeMonitorWinTest, UnregistersCallbacksOnDestruction) {
  auto endpoint = Microsoft::WRL::Make<FakeAudioEndpointVolume>(false, 0.6f);
  enumerator_->SetDefaultDevice(Microsoft::WRL::Make<FakeMMDevice>(endpoint));

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  EXPECT_TRUE(enumerator_->has_client());
  EXPECT_EQ(enumerator_->register_count(), 1);
  EXPECT_TRUE(endpoint->has_callback());
  EXPECT_EQ(endpoint->register_count(), 1);

  monitor.reset();
  Flush();

  EXPECT_FALSE(enumerator_->has_client());
  EXPECT_EQ(enumerator_->unregister_count(), 1);
  EXPECT_FALSE(endpoint->has_callback());
  EXPECT_EQ(endpoint->unregister_count(), 1);
}

}  // namespace
}  // namespace ttc
