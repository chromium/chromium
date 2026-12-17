// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/runtime_field_trial_overrides.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/dcheck_is_on.h"
#if DCHECK_IS_ON()
#include "base/debug/stack_trace.h"
#endif
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker_impl.h"

namespace base {

namespace {

void CheckSequence(const SequenceCheckerImpl& sequence_checker) {
#if DCHECK_IS_ON()
  std::unique_ptr<debug::StackTrace> bound_at;
  CHECK(sequence_checker.CalledOnValidSequence(&bound_at))
      << (bound_at ? "\nWas attached to sequence at:\n" + bound_at->ToString()
                   : "");
#else
  CHECK(sequence_checker.CalledOnValidSequence());
#endif
}

// Verifies that callers have already rebound every registered runtime-mutable
// `FeatureList` override away from the `RuntimeFieldTrialInfo` instances about
// to be erased, preventing dangling `raw_ptr` entries in
// `FeatureList::runtime_mutable_overrides_`.
void CheckNoFeatureListReferences(
    const flat_set<const RuntimeFieldTrialInfo*>& evicted_infos) {
  if (evicted_infos.empty()) {
    return;
  }
  const FeatureList* feature_list = FeatureList::GetInstance();
  if (!feature_list) {
    return;
  }
  feature_list->ForEachRuntimeMutableFeatureOverride(
      [&evicted_infos](std::string_view feature_name,
                       const RuntimeFieldTrialInfo& override_info,
                       FeatureList::OverrideState) {
        CHECK(!evicted_infos.contains(&override_info))
            << "Cannot evict RuntimeFieldTrialInfo '"
            << override_info.trial_name() << "' while FeatureList entry '"
            << feature_name << "' still references it.";
      });
}

}  // namespace

void RuntimeFieldTrialOverrides::Observer::
    OnRuntimeFieldTrialOverridesApplied() {}

RuntimeFieldTrialOverrides::~RuntimeFieldTrialOverrides() = default;

// static
RuntimeFieldTrialOverrides* RuntimeFieldTrialOverrides::GetInstance() {
  static base::NoDestructor<RuntimeFieldTrialOverrides> instance;
  return instance.get();
}

ScopedClosureRunner RuntimeFieldTrialOverrides::CreateOverrideBatch(
    base::PassKey<variations::VariationsService>) {
  return CreateOverrideBatchImpl();
}

ScopedClosureRunner
RuntimeFieldTrialOverrides::CreateOverrideBatchForTesting() {
  return CreateOverrideBatchImpl();
}

bool RuntimeFieldTrialOverrides::IsApplyingOverrides() const {
  CheckCalledOnValidSequence();
  return batch_scope_active_;
}

bool RuntimeFieldTrialOverrides::ApplyRuntimeOverride(
    base::PassKey<variations::VariationsService>,
    std::unique_ptr<RuntimeFieldTrialInfo> override_info,
    std::string_view previous_override_trial_name) {
  return ApplyRuntimeOverrideImpl(std::move(override_info),
                                  previous_override_trial_name);
}

void RuntimeFieldTrialOverrides::ApplyRuntimeOverridesForChildProcess(
    base::PassKey<variations::ChildProcessFieldTrialSyncer>,
    span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
    const flat_set<std::string_view>& keep_trial_names,
    span<RuntimeFieldTrialInfo*> trials_to_activate) {
  ApplyRuntimeOverridesForChildProcessImpl(override_infos, keep_trial_names,
                                           trials_to_activate);
}

void RuntimeFieldTrialOverrides::ApplyRuntimeOverridesForChildProcessForTesting(
    span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
    const flat_set<std::string_view>& keep_trial_names,
    span<RuntimeFieldTrialInfo*> trials_to_activate) {
  ApplyRuntimeOverridesForChildProcessImpl(override_infos, keep_trial_names,
                                           trials_to_activate);
}

bool RuntimeFieldTrialOverrides::ApplyRuntimeOverrideForTesting(
    std::unique_ptr<RuntimeFieldTrialInfo> override_info,
    std::string_view previous_override_trial_name) {
  return ApplyRuntimeOverrideImpl(std::move(override_info),
                                  previous_override_trial_name);
}

ScopedClosureRunner RuntimeFieldTrialOverrides::CreateOverrideBatchImpl() {
  CheckCalledOnValidSequence();
  CHECK(!is_notifying_observers_);
  CHECK(!batch_scope_active_);
  batch_scope_active_ = true;
  batch_has_applied_overrides_ = false;
  // `RuntimeFieldTrialOverrides` is a `base::NoDestructor` singleton, so
  // `base::Unretained(this)` is safe for the lifetime of the process.
  return ScopedClosureRunner(BindOnce(
      &RuntimeFieldTrialOverrides::EndOverrideBatch, Unretained(this)));
}

void RuntimeFieldTrialOverrides::EndOverrideBatch() {
  CheckCalledOnValidSequence();
  CHECK(batch_scope_active_);
  CHECK(!is_notifying_observers_);
  const bool should_notify = batch_has_applied_overrides_;
  batch_scope_active_ = false;
  batch_has_applied_overrides_ = false;
  if (should_notify) {
    AutoReset<bool> notifying_observers(&is_notifying_observers_, true);
    for (auto& observer : observers_) {
      observer.OnRuntimeFieldTrialOverridesApplied();
    }
  }
}

void RuntimeFieldTrialOverrides::ApplyRuntimeOverridesForChildProcessImpl(
    span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
    const flat_set<std::string_view>& keep_trial_names,
    span<RuntimeFieldTrialInfo*> trials_to_activate) {
  CheckCalledOnValidSequence();
  CHECK(!is_notifying_observers_);

  // Determine any `previous_override_trial_name` lineage for incoming entries
  // before evicting replaced or absent entries.
  flat_set<std::string_view> incoming_names;
  incoming_names.reserve(override_infos.size());
  for (const auto& info : override_infos) {
    CHECK(info);
    CHECK(incoming_names.insert(info->trial_name()).second);
  }

  auto is_evicted = [&](std::string_view name) {
    return !keep_trial_names.contains(name) || incoming_names.contains(name);
  };

  for (const RuntimeFieldTrialInfo* existing : trials_to_activate) {
    CHECK(existing);
    auto it = overrides_.find(existing->trial_name());
    CHECK(it != overrides_.end() && it->second.get() == existing);
    CHECK(!is_evicted(existing->trial_name()));
  }

  std::vector<std::string> previous_names;
  previous_names.reserve(override_infos.size());
  for (const auto& info : override_infos) {
    std::string previous_name;
    if (info->overridden_trial()) {
      for (const auto& [existing_name, existing_info] : overrides_) {
        if (is_evicted(existing_name) &&
            existing_info->overridden_trial() == info->overridden_trial()) {
          previous_name = existing_name;
          break;
        }
      }
    } else if (auto it = overrides_.find(info->trial_name());
               it != overrides_.end() && !it->second->overridden_trial()) {
      previous_name = info->trial_name();
    }
    previous_names.push_back(std::move(previous_name));
  }

  // Verify no `FeatureList` runtime-mutable entry still references an override
  // scheduled for eviction, then erase entries absent from the cumulative
  // snapshot or replaced by an incoming entry.
  flat_set<const RuntimeFieldTrialInfo*> evicted_infos;
  for (const auto& [existing_name, existing_info] : overrides_) {
    if (is_evicted(existing_name)) {
      evicted_infos.insert(existing_info.get());
    }
  }
  CheckNoFeatureListReferences(evicted_infos);

  const bool evicted_any = !evicted_infos.empty();
  if (evicted_any) {
    EraseIf(overrides_,
            [&](const auto& entry) { return is_evicted(entry.first); });
  }

  if (override_infos.empty() && trials_to_activate.empty() && !evicted_any) {
    return;
  }

  ScopedClosureRunner implicit_batch = CreateOverrideBatchImpl();

  {
    AutoReset<bool> notifying_observers(&is_notifying_observers_, true);
    std::vector<raw_ptr<RuntimeFieldTrialInfo>> inserted_overrides;
    inserted_overrides.reserve(override_infos.size());
    for (auto& info : override_infos) {
      auto [it, inserted] =
          overrides_.try_emplace(info->trial_name(), std::move(info));
      CHECK(inserted);
      inserted_overrides.push_back(it->second.get());
    }

    // Deliver all `OnRuntimeFieldTrialOverride()` notifications before any
    // activation so same-batch retired-name reuse or swaps cannot remove a
    // freshly activated entry.
    for (size_t i = 0; i < inserted_overrides.size(); ++i) {
      for (auto& observer : observers_) {
        observer.OnRuntimeFieldTrialOverride(*inserted_overrides[i],
                                             previous_names[i]);
      }
    }
    for (RuntimeFieldTrialInfo* info : inserted_overrides) {
      info->MarkRegistered();
      if (info->is_active()) {
        NotifyRuntimeOverrideActivated(*info);
      }
    }

    for (RuntimeFieldTrialInfo* existing : trials_to_activate) {
      if (!existing->is_active()) {
        existing->Activate();
      }
    }
  }

  if (!override_infos.empty() || evicted_any) {
    batch_has_applied_overrides_ = true;
  }
}

bool RuntimeFieldTrialOverrides::ApplyRuntimeOverrideImpl(
    std::unique_ptr<RuntimeFieldTrialInfo> override_info,
    std::string_view previous_override_trial_name) {
  CheckCalledOnValidSequence();

  // Observers must not apply overrides while they are being notified. A nested
  // call could remove the override that the notification is about while it is
  // still in use.
  CHECK(!is_notifying_observers_);

  CHECK(override_info);

  // Validate everything before modifying `overrides_`, so that a failed call
  // leaves the existing overrides untouched. This matters because other code
  // (e.g. `FeatureList`) holds unowned pointers to the entries.
  auto previous_override = overrides_.end();
  if (!previous_override_trial_name.empty()) {
    previous_override = overrides_.find(previous_override_trial_name);
    if (previous_override == overrides_.end()) {
      return false;
    }

    // The previous override should be overriding the same trial as the
    // new override. (Or, they should both be null -- i.e. not be overriding
    // any specific trial).
    if (previous_override->second->overridden_trial() !=
        override_info->overridden_trial()) {
      return false;
    }
  }

  // The override trial name should not already exist, unless it is the name of
  // the previous override being replaced. E.g. it is valid if "MyTrial" is
  // overridden by "MyTrialKillswitch/Disabled50Pct" and then later overridden
  // again by "MyTrialKillswitch/Disabled100Pct".
  // On the other hand, if there is an actual trial name collision, it is not
  // valid. For example, if a seed is received with a very generic runtime
  // override trial name "Killswitch" that killswitches "MyTrial". Then, later,
  // a new seed is received, this time with the same runtime override trial name
  // "Killswitch" that this time killswitches a completely different and
  // unrelated trial "MyOtherTrial". In this case, the second override should be
  // rejected (otherwise it would result in reporting duplicate trial names with
  // potentially different groups in metrics systems like UMA).
  // The caller should ensure that this does not happen.
  if (override_info->trial_name() != previous_override_trial_name &&
      overrides_.contains(override_info->trial_name())) {
    return false;
  }

  // Open an implicit batch scope if the caller did not already open one so
  // `IsApplyingOverrides()` stays true during notifications and
  // `EndOverrideBatch()` fires `OnRuntimeFieldTrialOverridesApplied()` on
  // return (after `notifying_observers` resets `is_notifying_observers_`).
  ScopedClosureRunner implicit_batch;
  if (!batch_scope_active_) {
    implicit_batch = CreateOverrideBatchImpl();
  }
  batch_has_applied_overrides_ = true;

  // Copy the name before removing the previous override: the caller's view may
  // point into that override (e.g. its `trial_name()`), which is destroyed
  // below, and the name is still needed to notify observers.
  const std::string previous_override_name(previous_override_trial_name);

  // If this override is replacing a previous override, verify no `FeatureList`
  // runtime-mutable entry still references it and remove it first.
  if (previous_override != overrides_.end()) {
    CheckNoFeatureListReferences({previous_override->second.get()});
    overrides_.erase(previous_override);
  }

  auto [it, inserted] = overrides_.try_emplace(override_info->trial_name(),
                                               std::move(override_info));
  CHECK(inserted);

  RuntimeFieldTrialInfo& new_override = *it->second;

  {
    AutoReset<bool> notifying_observers(&is_notifying_observers_, true);
    for (auto& observer : observers_) {
      observer.OnRuntimeFieldTrialOverride(new_override,
                                           previous_override_name);
    }
    // Set `trial_registered_` only after all observers have been notified via
    // `OnRuntimeFieldTrialOverride()`. If an observer activates `new_override`
    // inside `OnRuntimeFieldTrialOverride()` (or if `override_info` was already
    // activated before `ApplyRuntimeOverride()`), deferring
    // `NotifyRuntimeOverrideActivated()` until after the loop guarantees that
    // every observer receives `OnRuntimeFieldTrialOverride()` for this trial
    // before `OnRuntimeFieldTrialOverrideActivated()`.
    new_override.MarkRegistered();
    if (new_override.is_active()) {
      NotifyRuntimeOverrideActivated(new_override);
    }
  }
  return true;
}

bool RuntimeFieldTrialOverrides::IsRuntimeOverrideActive(
    std::string_view trial_name) const {
  CheckCalledOnValidSequence();
  auto it = overrides_.find(trial_name);
  return it != overrides_.end() && it->second->is_active();
}

const flat_map<std::string, std::unique_ptr<RuntimeFieldTrialInfo>>&
RuntimeFieldTrialOverrides::GetRuntimeOverrides() const {
  CheckCalledOnValidSequence();
  return overrides_;
}

RuntimeFieldTrialInfo* RuntimeFieldTrialOverrides::GetRuntimeOverride(
    std::string_view trial_name) const {
  CheckCalledOnValidSequence();
  auto it = overrides_.find(trial_name);
  if (it == overrides_.end()) {
    return nullptr;
  }
  return it->second.get();
}

bool RuntimeFieldTrialOverrides::IsFieldTrialOverridden(
    const FieldTrial& trial) const {
  return IsTrialNameOverridden(trial.trial_name());
}

bool RuntimeFieldTrialOverrides::IsTrialNameOverridden(
    std::string_view trial_name) const {
  CheckCalledOnValidSequence();
  for (const auto& [name, override_info] : overrides_) {
    if (override_info->overridden_trial() &&
        override_info->overridden_trial()->trial_name() == trial_name) {
      return true;
    }
  }
  return false;
}

void RuntimeFieldTrialOverrides::AddObserver(Observer* observer) {
  CheckCalledOnValidSequence();
  observers_.AddObserver(observer);
}

void RuntimeFieldTrialOverrides::RemoveObserver(Observer* observer) {
  CheckCalledOnValidSequence();
  observers_.RemoveObserver(observer);
}

void RuntimeFieldTrialOverrides::ResetForTesting() {
  CheckCalledOnValidSequence();
  CHECK(!is_notifying_observers_);
  CHECK(!batch_scope_active_);
  overrides_.clear();
  observers_.Clear();
  batch_has_applied_overrides_ = false;
}

RuntimeFieldTrialOverrides::RuntimeFieldTrialOverrides() = default;

void RuntimeFieldTrialOverrides::NotifyRuntimeOverrideActivated(
    const RuntimeFieldTrialInfo& override_info) {
  CheckCalledOnValidSequence();
  if (batch_scope_active_) {
    batch_has_applied_overrides_ = true;
  }
  // This can be nested (an observer may activate another override), in which
  // case `AutoReset` keeps the flag set until the outermost call returns.
  AutoReset<bool> notifying_observers(&is_notifying_observers_, true);
  for (auto& observer : observers_) {
    observer.OnRuntimeFieldTrialOverrideActivated(override_info);
  }
}

void RuntimeFieldTrialOverrides::CheckCalledOnValidSequence() const {
  CheckSequence(sequence_checker_);
}

RuntimeFieldTrialInfo::RuntimeFieldTrialInfo(std::string trial_name,
                                             std::string group_name,
                                             base::FieldTrialParams params,
                                             const FieldTrial* overridden_trial)
    : trial_name_(std::move(trial_name)),
      group_name_(std::move(group_name)),
      params_(std::move(params)),
      overridden_trial_(overridden_trial) {
  CHECK(!trial_name_.empty());
  CHECK(!group_name_.empty());
}

RuntimeFieldTrialInfo::~RuntimeFieldTrialInfo() {
  CheckCalledOnValidSequence();
}

const std::string& RuntimeFieldTrialInfo::trial_name() const {
  CheckCalledOnValidSequence();
  return trial_name_;
}

const std::string& RuntimeFieldTrialInfo::group_name() const {
  CheckCalledOnValidSequence();
  return group_name_;
}

const base::FieldTrialParams& RuntimeFieldTrialInfo::params() const {
  CheckCalledOnValidSequence();
  return params_;
}

const FieldTrial* RuntimeFieldTrialInfo::overridden_trial() const {
  CheckCalledOnValidSequence();
  return overridden_trial_;
}

uint64_t RuntimeFieldTrialInfo::applied_generation_id() const {
  CheckCalledOnValidSequence();
  return applied_generation_id_;
}

void RuntimeFieldTrialInfo::set_applied_generation_id(uint64_t generation_id) {
  CheckCalledOnValidSequence();
  CHECK_EQ(applied_generation_id_, 0u);
  CHECK_GT(generation_id, 0u);
  applied_generation_id_ = generation_id;
}

bool RuntimeFieldTrialInfo::is_active() const {
  CheckCalledOnValidSequence();
  return is_active_;
}

void RuntimeFieldTrialInfo::Activate() {
  CheckCalledOnValidSequence();
  if (is_active_) {
    return;
  }
  is_active_ = true;
  if (trial_registered_) {
    RuntimeFieldTrialOverrides::GetInstance()->NotifyRuntimeOverrideActivated(
        *this);
  }
}

void RuntimeFieldTrialInfo::MarkRegistered() {
  CheckCalledOnValidSequence();
  trial_registered_ = true;
}

void RuntimeFieldTrialInfo::CheckCalledOnValidSequence() const {
  CheckSequence(sequence_checker_);
}

}  // namespace base
