// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/field_trial_param_associator.h"

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/map_util.h"
#include "base/logging.h"
#include "base/metrics/field_trial.h"
#include "base/no_destructor.h"

namespace base {

FieldTrialParamAssociator::FieldTrialParamAssociator() = default;
FieldTrialParamAssociator::~FieldTrialParamAssociator() = default;

// static
FieldTrialParamAssociator* FieldTrialParamAssociator::GetInstance() {
  static NoDestructor<FieldTrialParamAssociator> instance;
  return instance.get();
}

bool FieldTrialParamAssociator::AssociateFieldTrialParams(
    const std::string& trial_name,
    const std::string& group_name,
    FieldTrialParams params) {
  if (FieldTrialList::IsTrialActive(trial_name)) {
    DLOG(ERROR) << "Field trial " << trial_name << " is already active.";
    return false;
  }

  std::vector<std::pair<std::string, std::string>> entries;
  entries.reserve(params.size());
  while (!params.empty()) {
    auto node = params.extract(params.begin());
    entries.emplace_back(std::move(node.key()), std::move(node.mapped()));
  }
  StoredFieldTrialParams stored_params(sorted_unique, std::move(entries));
  FieldTrialKey key(trial_name, group_name);

  AutoLock scoped_lock(lock_);
  auto [it, inserted] =
      field_trial_params_.try_emplace(std::move(key), std::move(stored_params));
  if (!inserted) {
    DLOG(ERROR) << "You can't override the existing params for field trial: "
                << trial_name << "." << group_name;
    return false;
  }

  return true;
}

bool FieldTrialParamAssociator::GetFieldTrialParams(FieldTrial* field_trial,
                                                    FieldTrialParams* params) {
  if (!field_trial) {
    return false;
  }
  // First try the local map, falling back to getting it from shared memory.
  if (GetFieldTrialParamsWithoutFallback(field_trial->trial_name(),
                                         field_trial->group_name(), params)) {
    return true;
  }

  // TODO(lawrencewu): add the params to field_trial_params_ for next time.
  return FieldTrialList::GetParamsFromSharedMemory(
      PassKey<FieldTrialParamAssociator>(), *field_trial, params);
}

bool FieldTrialParamAssociator::GetFieldTrialParamsWithoutFallback(
    std::string_view trial_name,
    std::string_view group_name,
    FieldTrialParams* params) {
  AutoLock scoped_lock(lock_);

  const StoredFieldTrialParams* stored_params = base::FindOrNull(
      field_trial_params_, FieldTrialRefKey(trial_name, group_name));
  if (!stored_params) {
    return false;
  }

  params->clear();
  params->insert(stored_params->begin(), stored_params->end());
  return true;
}

std::optional<std::string> FieldTrialParamAssociator::GetFieldTrialParamValue(
    FieldTrial* field_trial,
    std::string_view param_name) {
  if (!field_trial) {
    return std::nullopt;
  }

  // Calling group_name() activates `field_trial`, matching
  // GetFieldTrialParams().
  const std::string& trial_name = field_trial->trial_name();
  const std::string& group_name = field_trial->group_name();

  // First try the local map, falling back to shared memory only if this
  // (trial, group) has no cached entry. Release `lock_` before querying
  // FieldTrialList to preserve lock ordering (FieldTrialList::lock_ ->
  // FieldTrialParamAssociator::lock_).
  {
    AutoLock scoped_lock(lock_);
    if (const StoredFieldTrialParams* stored_params = base::FindOrNull(
            field_trial_params_, FieldTrialRefKey(trial_name, group_name))) {
      const std::string* value = base::FindOrNull(*stored_params, param_name);
      return value ? std::optional<std::string>(*value) : std::nullopt;
    }
  }

  return FieldTrialList::GetParamValueFromSharedMemory(
      PassKey<FieldTrialParamAssociator>(), *field_trial, param_name);
}

void FieldTrialParamAssociator::ClearAllParamsForTesting() {
  {
    AutoLock scoped_lock(lock_);
    field_trial_params_.clear();
  }
  FieldTrialList::ClearParamsFromSharedMemoryForTesting();
}

void FieldTrialParamAssociator::ClearParamsForTesting(
    std::string_view trial_name,
    std::string_view group_name) {
  AutoLock scoped_lock(lock_);
  const FieldTrialRefKey key(trial_name, group_name);
  auto it = field_trial_params_.find(key);
  if (it != field_trial_params_.end()) {
    field_trial_params_.erase(it);
  }
}

void FieldTrialParamAssociator::ClearAllCachedParamsForTesting() {
  AutoLock scoped_lock(lock_);
  field_trial_params_.clear();
}

void FieldTrialParamAssociator::ClearAllCachedParams(
    PassKey<AppShimController>) {
  AutoLock scoped_lock(lock_);
  field_trial_params_.clear();
}

}  // namespace base
