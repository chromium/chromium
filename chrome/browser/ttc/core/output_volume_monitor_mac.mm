// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor_mac.h"

#include <AudioToolbox/AudioServices.h>
#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/bit_cast.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ttc/core/async_output_volume_monitor.h"

namespace ttc {

namespace {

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

class RealCoreAudioClient : public CoreAudioClient {
 public:
  // CoreAudioClient:
  bool HasProperty(AudioObjectID object_id,
                   const AudioObjectPropertyAddress& address) override {
    return AudioObjectHasProperty(object_id, &address);
  }

  OSStatus GetPropertyData(AudioObjectID object_id,
                           const AudioObjectPropertyAddress& address,
                           base::span<uint8_t> data) override {
    UInt32 size = base::checked_cast<UInt32>(data.size());
    OSStatus status = AudioObjectGetPropertyData(object_id, &address, 0,
                                                 nullptr, &size, data.data());
    if (status == noErr && size != data.size()) {
      return kAudioHardwareBadPropertySizeError;
    }
    return status;
  }

  OSStatus AddPropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) override {
    return AudioObjectAddPropertyListenerBlock(object_id, &address, queue,
                                               block);
  }

  OSStatus RemovePropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) override {
    return AudioObjectRemovePropertyListenerBlock(object_id, &address, queue,
                                                  block);
  }
};

template <typename T>
std::optional<T> ReadProperty(CoreAudioClient& client,
                              AudioObjectID object_id,
                              const AudioObjectPropertyAddress& address) {
  std::array<uint8_t, sizeof(T)> bytes{};
  OSStatus status = client.GetPropertyData(object_id, address, bytes);
  if (status != noErr) {
    return std::nullopt;
  }
  return base::bit_cast<T>(bytes);
}

std::optional<float> ReadVolumeProperty(
    CoreAudioClient& client,
    AudioObjectID device_id,
    const AudioObjectPropertyAddress& address) {
  std::optional<Float32> value =
      ReadProperty<Float32>(client, device_id, address);
  if (!value || !std::isfinite(*value)) {
    return std::nullopt;
  }
  return std::clamp(static_cast<float>(*value), 0.0f, 1.0f);
}

std::optional<OutputVolumeState> ReadDeviceState(CoreAudioClient& client,
                                                 AudioObjectID device_id) {
  if (device_id == kAudioObjectUnknown) {
    return std::nullopt;
  }

  std::optional<float> level =
      ReadVolumeProperty(client, device_id, kVirtualMainVolumeAddress);
  if (!level) {
    level = ReadVolumeProperty(client, device_id, kMainVolumeScalarAddress);
  }
  if (!level) {
    level = ReadVolumeProperty(client, device_id, kChannel1VolumeScalarAddress);
  }

  std::optional<UInt32> muted =
      ReadProperty<UInt32>(client, device_id, kMainMuteAddress);
  if (!muted) {
    muted = ReadProperty<UInt32>(client, device_id, kChannel1MuteAddress);
  }

  return OutputVolumeState{
      .muted = muted.value_or(0) != 0,
      .level = level,
  };
}

// Runs all blocking CoreAudio HAL IPCs on a MayBlock() worker sequence.
class Backend : public AsyncOutputVolumeMonitor::Backend {
 public:
  Backend(AsyncOutputVolumeMonitor::StateCallback on_state,
          std::unique_ptr<CoreAudioClient> client)
      : on_state_(std::move(on_state)),
        client_(std::move(client)),
        queue_(dispatch_queue_create("com.google.chrome.ttc.output_volume",
                                     DISPATCH_QUEUE_SERIAL)) {
    CHECK(client_);
    scoped_refptr<base::SequencedTaskRunner> worker_runner =
        base::SequencedTaskRunner::GetCurrentDefault();
    base::WeakPtr<Backend> weak_self = weak_factory_.GetWeakPtr();

    default_device_block_ = ^(UInt32 /*number_addresses*/,
                              const AudioObjectPropertyAddress* /*addresses*/) {
      worker_runner->PostTask(
          FROM_HERE,
          base::BindOnce(&Backend::OnDefaultDeviceChanged, weak_self));
    };

    device_property_block_ =
        ^(UInt32 /*number_addresses*/,
          const AudioObjectPropertyAddress* /*addresses*/) {
          worker_runner->PostTask(
              FROM_HERE, base::BindOnce(&Backend::ReadAndNotify, weak_self));
        };

    OSStatus status = client_->AddPropertyListenerBlock(
        kAudioObjectSystemObject, kDefaultOutputDeviceAddress, queue_,
        default_device_block_);
    default_device_listener_registered_ = (status == noErr);

    BindDefaultDevice();
    ReadAndNotify();
  }

  Backend(const Backend&) = delete;
  Backend& operator=(const Backend&) = delete;

  ~Backend() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    weak_factory_.InvalidateWeakPtrs();
    UnbindCurrentDevice();
    if (default_device_listener_registered_) {
      client_->RemovePropertyListenerBlock(kAudioObjectSystemObject,
                                           kDefaultOutputDeviceAddress, queue_,
                                           default_device_block_);
    }
  }

 private:
  void BindDefaultDevice() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    UnbindCurrentDevice();

    device_id_ = ReadProperty<AudioObjectID>(*client_, kAudioObjectSystemObject,
                                             kDefaultOutputDeviceAddress)
                     .value_or(kAudioObjectUnknown);
    if (device_id_ == kAudioObjectUnknown) {
      return;
    }

    constexpr AudioObjectPropertyAddress kWatchedProperties[] = {
        kVirtualMainVolumeAddress,    kMainVolumeScalarAddress,
        kChannel1VolumeScalarAddress, kMainMuteAddress,
        kChannel1MuteAddress,
    };
    for (const AudioObjectPropertyAddress& address : kWatchedProperties) {
      if (!client_->HasProperty(device_id_, address)) {
        continue;
      }
      OSStatus status = client_->AddPropertyListenerBlock(
          device_id_, address, queue_, device_property_block_);
      if (status == noErr) {
        watched_properties_.push_back(address);
      }
    }
  }

  void UnbindCurrentDevice() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (device_id_ != kAudioObjectUnknown) {
      for (const AudioObjectPropertyAddress& address : watched_properties_) {
        client_->RemovePropertyListenerBlock(device_id_, address, queue_,
                                             device_property_block_);
      }
    }
    watched_properties_.clear();
    device_id_ = kAudioObjectUnknown;
  }

  void OnDefaultDeviceChanged() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    BindDefaultDevice();
    ReadAndNotify();
  }

  void ReadAndNotify() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    on_state_.Run(ReadDeviceState(*client_, device_id_));
  }

  SEQUENCE_CHECKER(sequence_checker_);
  const AsyncOutputVolumeMonitor::StateCallback on_state_;
  const std::unique_ptr<CoreAudioClient> client_;
  dispatch_queue_t queue_;
  AudioObjectPropertyListenerBlock default_device_block_;
  AudioObjectPropertyListenerBlock device_property_block_;
  bool default_device_listener_registered_ = false;
  AudioObjectID device_id_ = kAudioObjectUnknown;
  std::vector<AudioObjectPropertyAddress> watched_properties_;
  base::WeakPtrFactory<Backend> weak_factory_{this};
};

std::unique_ptr<OutputVolumeMonitor> CreateMonitor(
    OutputVolumeMonitor::StateChangedCallback callback,
    std::unique_ptr<CoreAudioClient> client) {
  auto factory = base::BindOnce(
      [](std::unique_ptr<CoreAudioClient> client,
         AsyncOutputVolumeMonitor::StateCallback on_state)
          -> std::unique_ptr<AsyncOutputVolumeMonitor::Backend> {
        return std::make_unique<Backend>(std::move(on_state),
                                         std::move(client));
      },
      std::move(client));
  return std::make_unique<AsyncOutputVolumeMonitor>(std::move(callback),
                                                    std::move(factory));
}

}  // namespace

std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorMacForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    std::unique_ptr<CoreAudioClient> client) {
  return CreateMonitor(std::move(callback), std::move(client));
}

// static
std::unique_ptr<OutputVolumeMonitor> OutputVolumeMonitor::CreateForPlatform(
    StateChangedCallback callback) {
  return CreateMonitor(std::move(callback),
                       std::make_unique<RealCoreAudioClient>());
}

}  // namespace ttc
