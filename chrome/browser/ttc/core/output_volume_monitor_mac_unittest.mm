// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_mac.h"

#include <AudioToolbox/AudioServices.h>
#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/bit_cast.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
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
using ::testing::IsEmpty;

constexpr AudioObjectID kDevice1 = 101;
constexpr AudioObjectID kDevice2 = 202;

constexpr AudioObjectPropertyAddress kDefaultOutputDeviceAddress = {
    kAudioHardwarePropertyDefaultOutputDevice,
    kAudioObjectPropertyScopeGlobal,
    kAudioObjectPropertyElementMain,
};

constexpr AudioObjectPropertyAddress kVirtualMainVolumeAddress = {
    kAudioHardwareServiceDeviceProperty_VirtualMainVolume,
    kAudioObjectPropertyScopeOutput,
    kAudioObjectPropertyElementMain,
};

constexpr AudioObjectPropertyAddress kMainVolumeScalarAddress = {
    kAudioDevicePropertyVolumeScalar,
    kAudioObjectPropertyScopeOutput,
    kAudioObjectPropertyElementMain,
};

constexpr AudioObjectPropertyAddress kChannel1VolumeScalarAddress = {
    kAudioDevicePropertyVolumeScalar,
    kAudioObjectPropertyScopeOutput,
    1,
};

constexpr AudioObjectPropertyAddress kMainMuteAddress = {
    kAudioDevicePropertyMute,
    kAudioObjectPropertyScopeOutput,
    kAudioObjectPropertyElementMain,
};

constexpr AudioObjectPropertyAddress kChannel1MuteAddress = {
    kAudioDevicePropertyMute,
    kAudioObjectPropertyScopeOutput,
    1,
};

using AddressTuple = std::tuple<AudioObjectPropertySelector,
                                AudioObjectPropertyScope,
                                AudioObjectPropertyElement>;
using PropertyKey = std::pair<AudioObjectID, AddressTuple>;

AddressTuple ToTuple(const AudioObjectPropertyAddress& address) {
  return {address.mSelector, address.mScope, address.mElement};
}

// Thread-safe fake CoreAudio state shared across the test main thread and the
// monitor's worker sequence. Mutable fields are guarded by `lock_`, and
// `Notify` invokes listener blocks after releasing `lock_`.
class FakeCoreAudioState
    : public base::RefCountedThreadSafe<FakeCoreAudioState> {
 public:
  template <typename T>
  void SetProperty(AudioObjectID object_id,
                   const AudioObjectPropertyAddress& address,
                   T value) {
    auto bytes = base::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
    base::AutoLock lock(lock_);
    properties_[{object_id, ToTuple(address)}] =
        std::vector<uint8_t>(bytes.begin(), bytes.end());
  }

  void SetDefaultDevice(AudioObjectID device_id) {
    SetProperty<AudioObjectID>(kAudioObjectSystemObject,
                               kDefaultOutputDeviceAddress, device_id);
  }

  bool HasProperty(AudioObjectID object_id,
                   const AudioObjectPropertyAddress& address) {
    base::AutoLock lock(lock_);
    return properties_.contains({object_id, ToTuple(address)});
  }

  OSStatus GetPropertyData(AudioObjectID object_id,
                           const AudioObjectPropertyAddress& address,
                           base::span<uint8_t> data) {
    base::AutoLock lock(lock_);
    auto it = properties_.find({object_id, ToTuple(address)});
    if (it == properties_.end()) {
      return kAudioHardwareUnknownPropertyError;
    }
    if (it->second.size() != data.size()) {
      return kAudioHardwareBadPropertySizeError;
    }
    data.copy_from(it->second);
    return noErr;
  }

  OSStatus AddPropertyListenerBlock(AudioObjectID object_id,
                                    const AudioObjectPropertyAddress& address,
                                    dispatch_queue_t queue,
                                    AudioObjectPropertyListenerBlock block) {
    base::AutoLock lock(lock_);
    listeners_.push_back({object_id, address, queue, block});
    return noErr;
  }

  OSStatus RemovePropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) {
    base::AutoLock lock(lock_);
    const size_t removed =
        std::erase_if(listeners_, [&](const ListenerEntry& entry) {
          return entry.object_id == object_id &&
                 ToTuple(entry.address) == ToTuple(address) &&
                 entry.queue == queue && entry.block == block;
        });
    if (removed > 0) {
      return noErr;
    }
    return kAudioHardwareUnknownPropertyError;
  }

  void Notify(AudioObjectID object_id,
              const AudioObjectPropertyAddress& address) {
    std::vector<AudioObjectPropertyListenerBlock> matching;
    {
      base::AutoLock lock(lock_);
      for (const ListenerEntry& entry : listeners_) {
        if (entry.object_id == object_id &&
            ToTuple(entry.address) == ToTuple(address)) {
          matching.push_back(entry.block);
        }
      }
    }
    for (AudioObjectPropertyListenerBlock block : matching) {
      block(1, &address);
    }
  }

  size_t ListenerCount() {
    base::AutoLock lock(lock_);
    return listeners_.size();
  }

  size_t ListenerCountForObject(AudioObjectID object_id) {
    base::AutoLock lock(lock_);
    size_t count = 0;
    for (const ListenerEntry& entry : listeners_) {
      if (entry.object_id == object_id) {
        ++count;
      }
    }
    return count;
  }

 private:
  friend class base::RefCountedThreadSafe<FakeCoreAudioState>;
  ~FakeCoreAudioState() = default;

  struct ListenerEntry {
    AudioObjectID object_id;
    AudioObjectPropertyAddress address;
    dispatch_queue_t queue;
    AudioObjectPropertyListenerBlock block;
  };

  base::Lock lock_;
  std::map<PropertyKey, std::vector<uint8_t>> properties_ GUARDED_BY(lock_);
  std::vector<ListenerEntry> listeners_ GUARDED_BY(lock_);
};

class FakeCoreAudioClient : public CoreAudioClient {
 public:
  explicit FakeCoreAudioClient(scoped_refptr<FakeCoreAudioState> state)
      : state_(std::move(state)) {}

  // CoreAudioClient:
  bool HasProperty(AudioObjectID object_id,
                   const AudioObjectPropertyAddress& address) override {
    return state_->HasProperty(object_id, address);
  }

  OSStatus GetPropertyData(AudioObjectID object_id,
                           const AudioObjectPropertyAddress& address,
                           base::span<uint8_t> data) override {
    return state_->GetPropertyData(object_id, address, data);
  }

  OSStatus AddPropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) override {
    return state_->AddPropertyListenerBlock(object_id, address, queue, block);
  }

  OSStatus RemovePropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) override {
    return state_->RemovePropertyListenerBlock(object_id, address, queue,
                                               block);
  }

 private:
  scoped_refptr<FakeCoreAudioState> state_;
};

class OutputVolumeMonitorMacTest : public testing::Test {
 protected:
  std::unique_ptr<OutputVolumeMonitor> CreateMonitor() {
    return CreateOutputVolumeMonitorMacForTesting(
        base::BindRepeating(&OutputVolumeMonitorMacTest::OnStateChanged,
                            base::Unretained(this)),
        std::make_unique<FakeCoreAudioClient>(state_));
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
  scoped_refptr<FakeCoreAudioState> state_ =
      base::MakeRefCounted<FakeCoreAudioState>();
  std::vector<OutputVolumeState> events_;
};

TEST_F(OutputVolumeMonitorMacTest, ReadsInitialStateAndDeduplicatesUpdates) {
  state_->SetDefaultDevice(kDevice1);
  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress, 0.5f);
  state_->SetProperty<UInt32>(kDevice1, kMainMuteAddress, 0);

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();

  const OutputVolumeState initial{.muted = false, .level = 0.5f};
  EXPECT_EQ(monitor->GetState(), initial);
  EXPECT_THAT(events_, ElementsAre(initial));

  // Unchanged state notifications are dropped.
  state_->Notify(kDevice1, kVirtualMainVolumeAddress);
  Flush();
  EXPECT_THAT(events_, ElementsAre(initial));

  state_->SetProperty<UInt32>(kDevice1, kMainMuteAddress, 1);
  state_->Notify(kDevice1, kMainMuteAddress);
  Flush();
  const OutputVolumeState muted{.muted = true, .level = 0.5f};
  EXPECT_EQ(monitor->GetState(), muted);
  EXPECT_THAT(events_, ElementsAre(initial, muted));
}

TEST_F(OutputVolumeMonitorMacTest, FallsBackAcrossVolumeAndMuteProperties) {
  state_->SetDefaultDevice(kDevice1);
  state_->SetProperty<Float32>(kDevice1, kMainVolumeScalarAddress, 0.4f);
  state_->SetProperty<UInt32>(kDevice1, kChannel1MuteAddress, 1);

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = true, .level = 0.4f}));

  // Switch to a device exposing only channel 1 scalar volume and no mute bit.
  state_->SetDefaultDevice(kDevice2);
  state_->SetProperty<Float32>(kDevice2, kChannel1VolumeScalarAddress, 0.25f);
  state_->Notify(kAudioObjectSystemObject, kDefaultOutputDeviceAddress);
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = 0.25f}));
}

TEST_F(OutputVolumeMonitorMacTest, ClampsAndRejectsNonFiniteVolumes) {
  state_->SetDefaultDevice(kDevice1);
  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress, 1.5f);

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = 1.0f}));

  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress, -0.25f);
  state_->Notify(kDevice1, kVirtualMainVolumeAddress);
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = 0.0f}));

  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress,
                               std::numeric_limits<Float32>::quiet_NaN());
  state_->Notify(kDevice1, kVirtualMainVolumeAddress);
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = std::nullopt}));

  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress,
                               std::numeric_limits<Float32>::infinity());
  state_->Notify(kDevice1, kVirtualMainVolumeAddress);
  Flush();
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = std::nullopt}));
}

TEST_F(OutputVolumeMonitorMacTest, HandlesDefaultDeviceSwitchAndUnknownDevice) {
  state_->SetDefaultDevice(kDevice1);
  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress, 0.6f);

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();
  // One default-device listener plus only the single existing device property.
  EXPECT_EQ(state_->ListenerCountForObject(kAudioObjectSystemObject), 1u);
  EXPECT_EQ(state_->ListenerCountForObject(kDevice1), 1u);

  state_->SetDefaultDevice(kDevice2);
  state_->SetProperty<Float32>(kDevice2, kVirtualMainVolumeAddress, 0.2f);
  state_->SetProperty<UInt32>(kDevice2, kMainMuteAddress, 0);
  state_->Notify(kAudioObjectSystemObject, kDefaultOutputDeviceAddress);
  Flush();
  EXPECT_EQ(state_->ListenerCountForObject(kDevice1), 0u);
  EXPECT_EQ(state_->ListenerCountForObject(kDevice2), 2u);
  EXPECT_EQ(monitor->GetState(),
            (OutputVolumeState{.muted = false, .level = 0.2f}));

  // Unknown default device clears cached state without firing the callback.
  const size_t event_count_before_unknown = events_.size();
  state_->SetDefaultDevice(kAudioObjectUnknown);
  state_->Notify(kAudioObjectSystemObject, kDefaultOutputDeviceAddress);
  Flush();
  EXPECT_EQ(state_->ListenerCountForObject(kDevice2), 0u);
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_EQ(events_.size(), event_count_before_unknown);
}

TEST_F(OutputVolumeMonitorMacTest, UnknownInitialDeviceDoesNotNotify) {
  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();
  EXPECT_EQ(monitor->GetState(), std::nullopt);
  EXPECT_THAT(events_, IsEmpty());
}

TEST_F(OutputVolumeMonitorMacTest, RemovesAllListenersOnDestruction) {
  state_->SetDefaultDevice(kDevice1);
  state_->SetProperty<Float32>(kDevice1, kVirtualMainVolumeAddress, 0.5f);
  state_->SetProperty<UInt32>(kDevice1, kMainMuteAddress, 0);

  std::unique_ptr<OutputVolumeMonitor> monitor = CreateMonitor();
  Flush();
  EXPECT_EQ(state_->ListenerCount(), 3u);

  monitor.reset();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(state_->ListenerCount(), 0u);
}

}  // namespace
}  // namespace ttc
