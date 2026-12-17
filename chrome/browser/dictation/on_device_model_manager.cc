// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/on_device_model_manager.h"

#include <memory>
#include <optional>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/speech/on_device_speech_recognition_util.h"
#include "chrome/common/pref_names.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"
#include "media/mojo/mojom/speech_recognizer.mojom-shared.h"

namespace dictation {

OnDeviceModelManager::OnDeviceModelManager(Profile* profile,
                                           bool is_enabled_by_policy)
    : profile_(profile), is_enabled_by_policy_(is_enabled_by_policy) {
  CHECK(profile_);
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kVoiceTypingOnDeviceEnabled,
      base::BindRepeating(&OnDeviceModelManager::OnOnDevicePrefChanged,
                          base::Unretained(this)));

  if (ShouldUseOnDeviceBackend() && is_enabled_by_policy_) {
    AfterStartupTaskUtils::PostTask(
        FROM_HERE, content::GetUIThreadTaskRunner({}),
        base::BindOnce(&OnDeviceModelManager::EnsureSubscriber,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

OnDeviceModelManager::~OnDeviceModelManager() = default;

void OnDeviceModelManager::Shutdown() {
  // Shutdown() runs before OptimizationGuideKeyedService::Shutdown(), while
  // ~OnDeviceModelManager() runs afterwards. Invalidate the deferred startup
  // task and stop observing prefs so nothing re-creates model_broker_client_
  // after this point.
  weak_ptr_factory_.InvalidateWeakPtrs();
  pref_change_registrar_.RemoveAll();
  model_broker_client_.reset();
}

void OnDeviceModelManager::SetEnabledByPolicy(bool enabled) {
  if (is_enabled_by_policy_ == enabled) {
    return;
  }
  is_enabled_by_policy_ = enabled;
  if (!is_enabled_by_policy_) {
    model_broker_client_.reset();
    return;
  }
  EnsureSubscriber();
}

bool OnDeviceModelManager::ShouldUseOnDeviceBackend() const {
  if (kDictationEvalMode.Get()) {
    return false;
  }
  return kWebSpeechApiBackend.Get() || IsPrefEnabled();
}

bool OnDeviceModelManager::ShouldShowPartials() const {
  return kShowPartials.Get() || (!kDictationEvalMode.Get() && IsPrefEnabled());
}

OnDeviceModelManager::Availability
OnDeviceModelManager::CheckAvailabilityOrRequestDownload() {
  if (!speech::IsOnDeviceSpeechRecognitionSupportedForLanguage(
          speech::GetOnDeviceSpeechRecognitionLanguage(*profile_->GetPrefs()),
          media::mojom::SpeechRecognitionQuality::kDictation)) {
    return Availability::kUnsupported;
  }

  EnsureSubscriber();
  if (!model_broker_client_) {
    return Availability::kUnsupported;
  }

  optimization_guide::ModelSubscriber& subscriber =
      model_broker_client_->GetSubscriber(
          optimization_guide::mojom::OnDeviceFeature::
              kSpeechRecognitionSmallExpertModel);
  if (subscriber.client()) {
    return Availability::kAvailable;
  }

  const std::optional<optimization_guide::mojom::ModelUnavailableReason>
      reason = subscriber.unavailable_reason();
  if (!reason.has_value()) {
    return Availability::kInitializing;
  }

  switch (*reason) {
    case optimization_guide::mojom::ModelUnavailableReason::kUnknown:
      return Availability::kInitializing;
    case optimization_guide::mojom::ModelUnavailableReason::kPendingUsage:
    case optimization_guide::mojom::ModelUnavailableReason::kPendingAssets:
      model_broker_client_->RequestAssetsFor(
          optimization_guide::mojom::OnDeviceFeature::
              kSpeechRecognitionSmallExpertModel,
          optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
      return Availability::kNotReady;
    case optimization_guide::mojom::ModelUnavailableReason::kTransientError:
      // Request at kUserBlocking so the broker re-evaluates transient
      // conditions (e.g. stale disk-space checks or metered network) and
      // immediately starts a foreground download if they have cleared.
      model_broker_client_->RequestAssetsFor(
          optimization_guide::mojom::OnDeviceFeature::
              kSpeechRecognitionSmallExpertModel,
          optimization_guide::mojom::AssetRequestPriority::kUserBlocking);
      return Availability::kUnsupported;
    case optimization_guide::mojom::ModelUnavailableReason::kNotSupported:
      return Availability::kUnsupported;
  }
}

void OnDeviceModelManager::EnsureSubscriber() {
  if (model_broker_client_ || !ShouldUseOnDeviceBackend() ||
      !is_enabled_by_policy_) {
    return;
  }
  OptimizationGuideKeyedService* opt_guide =
      OptimizationGuideKeyedServiceFactory::GetForProfile(profile_);
  if (!opt_guide) {
    return;
  }
  model_broker_client_ = opt_guide->CreateModelBrokerClient();
  if (!model_broker_client_) {
    return;
  }
  // Initiate subscription to promote broker initialization and receive live
  // availability updates.
  model_broker_client_->GetSubscriber(
      optimization_guide::mojom::OnDeviceFeature::
          kSpeechRecognitionSmallExpertModel);
}

void OnDeviceModelManager::OnOnDevicePrefChanged() {
  if (!is_enabled_by_policy_ || !ShouldUseOnDeviceBackend()) {
    model_broker_client_.reset();
    return;
  }
  EnsureSubscriber();
  if (IsPrefEnabled() && model_broker_client_) {
    model_broker_client_->RequestAssetsFor(
        optimization_guide::mojom::OnDeviceFeature::
            kSpeechRecognitionSmallExpertModel,
        optimization_guide::mojom::AssetRequestPriority::kBestEffort);
  }
}

bool OnDeviceModelManager::IsPrefEnabled() const {
  return base::FeatureList::IsEnabled(kDictationOnDeviceSetting) &&
         profile_->GetPrefs()->GetBoolean(prefs::kVoiceTypingOnDeviceEnabled);
}

}  // namespace dictation
