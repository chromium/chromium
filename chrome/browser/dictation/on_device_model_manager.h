// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_ON_DEVICE_MODEL_MANAGER_H_
#define CHROME_BROWSER_DICTATION_ON_DEVICE_MODEL_MANAGER_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace optimization_guide {
class ModelBrokerClient;
}

namespace dictation {

// Manages on-device speech recognition opt-in state, persistent model broker
// subscription, background model downloads, and synchronous pre-session
// availability checks for Dictation.
class OnDeviceModelManager {
 public:
  // Outcome of checking whether the on-device speech recognition model is ready
  // to serve a dictation session.
  enum class Availability {
    // Model assets are installed and ready to serve immediately.
    kAvailable,
    // Model broker initialization or subscription state is still in flight.
    kInitializing,
    // Model is supported but assets are not yet ready (e.g. downloadable or
    // currently downloading).
    kNotReady,
    // Model is not supported or unavailable on this device/profile/language.
    kUnsupported,
  };

  OnDeviceModelManager(Profile* profile, bool is_enabled_by_policy);
  OnDeviceModelManager(const OnDeviceModelManager&) = delete;
  OnDeviceModelManager& operator=(const OnDeviceModelManager&) = delete;
  ~OnDeviceModelManager();

  // Releases resources held against keyed service dependencies. Must be called
  // from `DictationKeyedService::Shutdown()`.
  void Shutdown();

  // Updates whether dictation is enabled by enterprise policy. Resets the model
  // broker client when disabled, or subscribes when enabled and on-device mode
  // is active.
  void SetEnabledByPolicy(bool enabled);

  // Returns true if dictation streams should use the on-device Web Speech API
  // backend.
  bool ShouldUseOnDeviceBackend() const;

  // Returns true if partial transcriptions should be streamed into the target.
  bool ShouldShowPartials() const;

  // Checks whether the on-device model is ready to serve a dictation session
  // based on the model broker subscription state, connecting the subscriber if
  // needed. Requests model assets at `kUserBlocking` priority when downloads
  // are pending or hit a transient error (e.g. stale disk-space check or
  // metered network).
  Availability CheckAvailabilityOrRequestDownload();

 private:
  // Connects to the Optimization Guide model broker and registers a subscriber
  // for the on-device model. Does not start model downloads or load model
  // weights into memory.
  void EnsureSubscriber();
  void OnOnDevicePrefChanged();
  bool IsPrefEnabled() const;

  raw_ptr<Profile> profile_;
  bool is_enabled_by_policy_;
  PrefChangeRegistrar pref_change_registrar_;
  std::unique_ptr<optimization_guide::ModelBrokerClient> model_broker_client_;
  base::WeakPtrFactory<OnDeviceModelManager> weak_ptr_factory_{this};
};

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_ON_DEVICE_MODEL_MANAGER_H_
