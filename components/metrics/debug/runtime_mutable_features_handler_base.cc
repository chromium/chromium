// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/debug/runtime_mutable_features_handler_base.h"

#include <cstdint>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/feature_list_internal.h"
#include "base/logging.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/strings/strcat.h"
#include "components/variations/hashing.h"
#include "components/variations/proto/variations_seed.pb.h"
#include "components/variations/service/variations_service.h"

namespace metrics {

namespace {

std::string FormatNameOrHash(std::string_view name, bool show_names) {
  if (name.empty()) {
    return "-";
  }
  if (show_names) {
    return std::string(name);
  }
  return base::StrCat({"#", variations::HashNameAsHexString(name)});
}

}  // namespace

RuntimeMutableFeaturesHandlerBase::RuntimeMutableFeaturesHandlerBase(
    Delegate* delegate,
    variations::VariationsService* variations_service,
    bool show_names,
    bool can_modify)
    : delegate_(delegate),
      variations_service_(variations_service),
      show_names_(show_names),
      can_modify_(can_modify) {}

RuntimeMutableFeaturesHandlerBase::~RuntimeMutableFeaturesHandlerBase() =
    default;

void RuntimeMutableFeaturesHandlerBase::HandleFetchRuntimeMutableFeatures(
    const base::Value& callback_id) {
  base::ListValue features_list;

  base::FeatureList* feature_list = base::FeatureList::GetInstance();
  CHECK(feature_list);

  // Get the list of all runtime-mutable features.
  const auto& features = feature_list->GetRuntimeMutableFeatureState(
      base::PassKey<RuntimeMutableFeaturesHandlerBase>());

  for (const auto& [name, feature_state] : features) {
    const base::Feature& feature = feature_state.feature.get();
    base::FeatureList::OverrideState override_state =
        feature_list->GetOverrideStateWithoutActivation(
            feature, base::PassKey<RuntimeMutableFeaturesHandlerBase>());
    const bool enabled =
        (override_state == base::FeatureList::OVERRIDE_ENABLE_FEATURE) ||
        (override_state == base::FeatureList::OVERRIDE_USE_DEFAULT &&
         feature.GetDefaultState() == base::FEATURE_ENABLED_BY_DEFAULT);

    // Determine which field trial, if any, is controlling the feature's
    // enabled/disabled state, and retrieve its group. Note, that we can
    // use string_view for `trial_name` and `group_name` because we're
    // referencing strings within the FeatureList::RuntimeMutableFeatureState
    // object or the FieldTrial object, both of which outlive this handler call.
    std::string_view trial_name;
    std::string_view group_name;
    bool runtime_override = false;
    if (feature_state.override_info) {
      // The feature is being controlled by a runtime-mutable field trial.
      CHECK(!feature_state.override_info->trial_name().empty());
      CHECK(!feature_state.override_info->group_name().empty());
      trial_name = feature_state.override_info->trial_name();
      group_name = feature_state.override_info->group_name();
      runtime_override = true;
    } else {
      // The feature is not being controlled by a runtime-mutable field trial.
      // Check if it's being controlled by a regular field trial.
      base::FieldTrial* regular_trial =
          base::FeatureList::GetFieldTrial(feature);
      if (regular_trial) {
        trial_name = regular_trial->trial_name();
        group_name = regular_trial->GetGroupNameWithoutActivation();
      }
    }
    // Prepend the trial name, if any, with "[command-line] " if the
    // command line is responsible for the feature's override state.
    std::string_view trial_prefix =
        feature_list->IsFeatureOverriddenFromCommandLine(feature.name)
            ? "[command-line] "
            : "";
    std::string final_trial_name = FormatNameOrHash(trial_name, show_names_);
    std::string final_group_name = FormatNameOrHash(group_name, show_names_);

    // Append the feature attributes to the features_list.
    features_list.Append(
        base::DictValue()
            .Set("name", feature.name)
            .Set("enabled", enabled)
            .Set("fieldTrial", base::StrCat({trial_prefix, final_trial_name}))
            .Set("fieldTrialGroup", final_group_name)
            .Set("runtimeOverride", runtime_override));
  }

  delegate_->ResolvePageCallback(callback_id, features_list);
}

void RuntimeMutableFeaturesHandlerBase::HandleIsSeedFetchingPaused(
    const base::Value& callback_id) {
  bool paused =
      variations_service_ && variations_service_->IsSeedFetchingPaused();
  delegate_->ResolvePageCallback(callback_id, base::Value(paused));
}

void RuntimeMutableFeaturesHandlerBase::HandleSetSeedFetchingPaused(
    const base::Value& callback_id,
    bool paused) {
  DVLOG(1) << "RuntimeMutableFeaturesHandler: SetSeedFetchingPaused("
           << (paused ? "true" : "false") << ")";

  if (can_modify_ && variations_service_) {
    variations_service_->SetSeedFetchingPaused(
        base::PassKey<RuntimeMutableFeaturesHandlerBase>(), paused);
  }

  delegate_->ResolvePageCallback(callback_id, base::Value());
}

void RuntimeMutableFeaturesHandlerBase::HandleUploadSeed(
    const base::Value& callback_id,
    const base::Value& seed_value) {
  if (!can_modify_ || !seed_value.is_blob()) {
    delegate_->ResolvePageCallback(callback_id, base::Value());
    return;
  }
  base::span<const uint8_t> seed_bytes = seed_value.GetBlob();

  DVLOG(1) << "RuntimeMutableFeaturesHandler: UploadSeed (size: "
           << seed_bytes.size() << " bytes)";

  if (variations_service_) {
    variations::VariationsSeed seed;
    // TODO(crbug.com/524226260): Expose an error if the loaded seed cannot be
    // properly parsed, simulated and applied.
    const bool parsed =
        seed.ParseFromArray(seed_bytes.data(), seed_bytes.size());
    DVLOG(1) << "RuntimeMutableFeaturesHandler: parsing uploaded seed "
             << (parsed ? "succeeded" : "failed");
    if (parsed) {
      variations_service_->SimulateAndApplyUploadedSeed(
          base::PassKey<RuntimeMutableFeaturesHandlerBase>(), std::move(seed));
    }
  }

  delegate_->ResolvePageCallback(callback_id, base::Value());
}

}  // namespace metrics
