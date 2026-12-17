// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_METRICS_RUNTIME_FIELD_TRIAL_OVERRIDES_H_
#define BASE_METRICS_RUNTIME_FIELD_TRIAL_OVERRIDES_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_export.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/observer_list.h"
#include "base/sequence_checker_impl.h"
#include "base/thread_annotations.h"
#include "base/types/pass_key.h"

namespace variations {
class ChildProcessFieldTrialSyncer;
class VariationsService;
}  // namespace variations

namespace base {

class ScopedClosureRunner;

// Information about a FieldTrial runtime override. This class is not
// thread-safe and must only be accessed and destroyed on the main sequence.
class BASE_EXPORT RuntimeFieldTrialInfo {
 public:
  RuntimeFieldTrialInfo(std::string trial_name,
                        std::string group_name,
                        base::FieldTrialParams params,
                        const FieldTrial* overridden_trial);
  RuntimeFieldTrialInfo(const RuntimeFieldTrialInfo&) = delete;
  RuntimeFieldTrialInfo& operator=(const RuntimeFieldTrialInfo&) = delete;
  ~RuntimeFieldTrialInfo();

  const std::string& trial_name() const;
  const std::string& group_name() const;
  const base::FieldTrialParams& params() const;
  const FieldTrial* overridden_trial() const;
  uint64_t applied_generation_id() const;
  void set_applied_generation_id(uint64_t generation_id);
  bool is_active() const;

  // Marks this runtime override as active and notifies
  // RuntimeFieldTrialOverrides observers if it is registered and was not
  // previously active.
  void Activate();

 private:
  friend class RuntimeFieldTrialOverrides;

  // Marks this override as registered in RuntimeFieldTrialOverrides so that
  // subsequent calls to `Activate()` notify observers.
  void MarkRegistered();

  // Verifies that the current call is on the main sequence, crashing via CHECK
  // (even in release builds) if violated.
  void CheckCalledOnValidSequence() const
      ASSERT_EXCLUSIVE_LOCK(sequence_checker_);

  // The trial name of the override.
  std::string trial_name_ GUARDED_BY(sequence_checker_);

  // The group name of the override.
  std::string group_name_ GUARDED_BY(sequence_checker_);

  // Field trial parameters associated with this override.
  base::FieldTrialParams params_ GUARDED_BY(sequence_checker_);

  // The FieldTrial that is being overridden. This may be null if no
  // specific trial is being overridden (e.g. a killswitch for an
  // ENABLED_BY_DEFAULT feature). Weak pointer (owned by the FieldTrialList
  // singleton).
  raw_ptr<const FieldTrial> overridden_trial_ GUARDED_BY(sequence_checker_);
  // Generation ID at which this override instance was published (0 before
  // publication or when child-process sync is disabled). Write-once via
  // `set_applied_generation_id()`.
  uint64_t applied_generation_id_ GUARDED_BY(sequence_checker_) = 0;
  // Whether this runtime override has been activated (e.g. due to an associated
  // feature being queried).
  bool is_active_ GUARDED_BY(sequence_checker_) = false;
  // Whether this override has been registered in RuntimeFieldTrialOverrides
  // and thus should notify observers when it is activated.
  bool trial_registered_ GUARDED_BY(sequence_checker_) = false;

  // Uses `SequenceCheckerImpl` directly so that sequence violations crash via
  // CHECK even in release builds.
  SequenceCheckerImpl sequence_checker_;
};

// Manages (applying and retrieving) runtime FieldTrial overrides for features
// that have been declared as runtime mutable (BASE_RUNTIME_MUTABLE_FEATURE).
// This class is not thread-safe and should only be used on the main sequence.
class BASE_EXPORT RuntimeFieldTrialOverrides {
 public:
  // Observer interface for being notified when a runtime override is applied.
  class BASE_EXPORT Observer : public CheckedObserver {
   public:
    // Called when a runtime override is applied. `override_info` contains
    // the information about the override. `previous_override_trial_name`, if
    // non-empty, is the name of the previous override that is being replaced
    // by this override.
    //
    // For example, if a trial named "MyTrial" is being overridden and
    // killswitched for the first time by the trial "MyTrialKillswitch50Pct",
    // then `previous_override_trial_name` will be empty. If it is then
    // overridden again by "MyTrialKillswitch100Pct", then this will be called
    // with `previous_override_trial_name` set to "MyTrialKillswitch50Pct" to
    // indicate that this previous override has been superseded.
    //
    // NOTE: Do not add/remove observers in this callback, and do not call
    // `ApplyRuntimeOverride()` from it (doing so is a CHECK failure).
    virtual void OnRuntimeFieldTrialOverride(
        const RuntimeFieldTrialInfo& override_info,
        std::string_view previous_override_trial_name) = 0;

    // Called when a runtime override becomes active (e.g. upon feature query
    // for an ACTIVATE_ON_QUERY override).
    //
    // NOTE: Do not call `ApplyRuntimeOverride()` from this callback (doing so
    // is a CHECK failure).
    virtual void OnRuntimeFieldTrialOverrideActivated(
        const RuntimeFieldTrialInfo& override_info) {}

    // Called once after `ApplyRuntimeOverride()` or
    // `ApplyRuntimeOverridesForChildProcess()` finishes if overrides changed,
    // or once when a `CreateOverrideBatch()` scope exits if any override was
    // applied, removed, or activated during the scope.
    //
    // NOTE: Do not call `ApplyRuntimeOverride()`,
    // `ApplyRuntimeOverridesForChildProcess()`, or `CreateOverrideBatch()` from
    // this callback (doing so is a CHECK failure).
    virtual void OnRuntimeFieldTrialOverridesApplied();
  };

  RuntimeFieldTrialOverrides(const RuntimeFieldTrialOverrides&) = delete;
  RuntimeFieldTrialOverrides& operator=(const RuntimeFieldTrialOverrides&) =
      delete;
  ~RuntimeFieldTrialOverrides();

  // Returns the singleton instance.
  static RuntimeFieldTrialOverrides* GetInstance();

  // Opens a batch scope that defers `OnRuntimeFieldTrialOverridesApplied()`
  // until the returned `ScopedClosureRunner` is destroyed. Nested batches are
  // disallowed (`CHECK`).
  [[nodiscard]] ScopedClosureRunner CreateOverrideBatch(
      PassKey<variations::VariationsService> pass_key);
  [[nodiscard]] ScopedClosureRunner CreateOverrideBatchForTesting();

  // Returns true while applying runtime overrides or while a
  // `CreateOverrideBatch()` scope is open; false during standalone activations
  // and inside `OnRuntimeFieldTrialOverridesApplied()`.
  bool IsApplyingOverrides() const;

  // Applies a FieldTrial runtime override. Returns false if the application
  // fails, in which case the existing overrides are left unchanged and
  // observers are not notified. Fires `OnRuntimeFieldTrialOverridesApplied()`
  // once after the override (and any immediate activation) is notified, unless
  // deferred by an open `CreateOverrideBatch()` scope. Callers must first
  // rebind every registered runtime-mutable `FeatureList` override away from
  // any entry named in `previous_override_trial_name` (enforced via `CHECK`
  // before erasure when a `FeatureList` instance is installed). Must not be
  // called from an `Observer` callback.
  //
  // `override_info`: Non-null information about the runtime override to apply.
  // `previous_override_trial_name`: The name of the previous override that this
  //     override is replacing, if any. If this is non-empty, the previous
  //     override will be removed before the new override is applied.
  //     For example, consider a field trial "MyTrial" being overridden by
  //     "Killswitch50Pct" which is later overridden by "Killswitch100Pct".
  //     When "MyTrial" is overridden by "Killswitch50Pct", this field should
  //     be empty. When "Killswitch50Pct" is later overridden by
  //     "Killswitch100Pct", this field should be set to "Killswitch50Pct".
  //     Note: in a more realistic scenario, the override trial name would stay
  //     the same, and only the group name would change. For example,
  //     "MyTrial/Enabled" would be overridden by "Killswitch/Disabled50Pct"
  //     and then later overridden by "Killswitch/Disabled100Pct" (this field
  //     should be set to "Killswitch" at that time). In this final state, the
  //     final override is "Killswitch/Disabled100Pct" (i.e. this is what should
  //     be reported in the various metrics systems like UMA).
  //
  // TODO(crbug.com/482451143): Consider making `previous_override_trial_name`
  // not an input but rather something that is tracked by this class internally.
  bool ApplyRuntimeOverride(
      PassKey<variations::VariationsService> pass_key,
      std::unique_ptr<RuntimeFieldTrialInfo> override_info,
      std::string_view previous_override_trial_name);

  // Applies a cumulative child-process snapshot: evicts existing entries
  // absent from `keep_trial_names` or replaced by `override_infos`, inserts
  // `override_infos`, and activates `trials_to_activate`. Calls
  // `OnRuntimeFieldTrialOverridesApplied()` once if anything was applied,
  // evicted, or activated. `override_infos` must contain non-null entries
  // with unique names; `keep_trial_names` views must not alias keys owned by
  // `GetRuntimeOverrides()`; and `trials_to_activate` entries must be non-null
  // pointers to existing overrides that survive eviction (not absent from
  // `keep_trial_names` and not replaced by `override_infos`). Callers must
  // first rebind every registered runtime-mutable `FeatureList` override away
  // from any entry scheduled for eviction (enforced via `CHECK` before erasure
  // when a `FeatureList` instance is installed). For standalone overrides
  // (`overridden_trial() == nullptr`), `previous_override_trial_name` lineage
  // is preserved only for same-name replacements; cross-name replacements pass
  // an empty previous name (observers still rebuild active state from the
  // updated map in `OnRuntimeFieldTrialOverridesApplied()`).
  void ApplyRuntimeOverridesForChildProcess(
      PassKey<variations::ChildProcessFieldTrialSyncer> pass_key,
      span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
      const flat_set<std::string_view>& keep_trial_names,
      span<RuntimeFieldTrialInfo*> trials_to_activate = {});

  void ApplyRuntimeOverridesForChildProcessForTesting(
      span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
      const flat_set<std::string_view>& keep_trial_names,
      span<RuntimeFieldTrialInfo*> trials_to_activate = {});

  bool ApplyRuntimeOverrideForTesting(
      std::unique_ptr<RuntimeFieldTrialInfo> override_info,
      std::string_view previous_override_trial_name = "");

  // Returns true if the registered runtime trial override with name
  // `trial_name` exists and is currently active.
  bool IsRuntimeOverrideActive(std::string_view trial_name) const;

  // Returns all applied runtime overrides. The returned map should not be
  // accessed other than on the main sequence.
  const flat_map<std::string, std::unique_ptr<RuntimeFieldTrialInfo>>&
  GetRuntimeOverrides() const;

  // Returns the runtime field trial associated with `trial_name`, if any.
  RuntimeFieldTrialInfo* GetRuntimeOverride(std::string_view trial_name) const;

  // Returns true if the given `trial` is currently being overridden by a
  // runtime FieldTrial override.
  bool IsFieldTrialOverridden(const FieldTrial& trial) const;

  // Returns true if `trial_name` matches the startup trial overridden by any
  // registered runtime override, whether active or not.
  bool IsTrialNameOverridden(std::string_view trial_name) const;

  // Adds/removes an observer to be notified when a runtime override is
  // applied. Observers are not notified of existing overrides when they are
  // added.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Clears internal state for testing.
  void ResetForTesting();

 private:
  friend class base::NoDestructor<RuntimeFieldTrialOverrides>;
  friend class RuntimeFieldTrialInfo;

  // Private constructor to enforce singleton pattern.
  RuntimeFieldTrialOverrides();

  // Opens a batch scope and returns the runner that ends it on destruction.
  ScopedClosureRunner CreateOverrideBatchImpl();

  // Closes the active batch scope and notifies observers if any overrides were
  // applied, evicted, or activated during the scope.
  void EndOverrideBatch();

  // Validates and installs `override_info`, replacing any entry named by
  // `previous_override_trial_name`, and notifies observers.
  bool ApplyRuntimeOverrideImpl(
      std::unique_ptr<RuntimeFieldTrialInfo> override_info,
      std::string_view previous_override_trial_name);

  // Evicts removed or replaced entries, installs `override_infos`, activates
  // `trials_to_activate`, and notifies observers.
  void ApplyRuntimeOverridesForChildProcessImpl(
      span<std::unique_ptr<RuntimeFieldTrialInfo>> override_infos,
      const flat_set<std::string_view>& keep_trial_names,
      span<RuntimeFieldTrialInfo*> trials_to_activate);

  // Notifies observers that `override_info` has been activated. Called by
  // `RuntimeFieldTrialInfo::Activate()`.
  void NotifyRuntimeOverrideActivated(
      const RuntimeFieldTrialInfo& override_info);

  // Verifies that the current call is on the main sequence, crashing via CHECK
  // (even in release builds) if violated.
  void CheckCalledOnValidSequence() const
      ASSERT_EXCLUSIVE_LOCK(sequence_checker_);

  // Map of all applied runtime FieldTrial overrides. Keyed by the override's
  // trial name. E.g., if the runtime override trial
  // "MyFeatureKillswitch" overrides the "MyFeature" trial, the key would be
  // "MyFeatureKillswitch".
  flat_map<std::string, std::unique_ptr<RuntimeFieldTrialInfo>> overrides_
      GUARDED_BY(sequence_checker_);

  // List of observers to notify when a runtime override is applied or
  // activated. Reentrancy is allowed because an observer's
  // `OnRuntimeFieldTrialOverride()` implementation may query a feature (e.g.
  // via `FeatureList::IsEnabled()`), which synchronously calls
  // `RuntimeFieldTrialInfo::Activate()` and notifies
  // `OnRuntimeFieldTrialOverrideActivated()`.
  base::ObserverList<Observer,
                     /*check_empty=*/false,
                     base::ObserverListReentrancyPolicy::kAllowReentrancy>
      observers_ GUARDED_BY(sequence_checker_);

  // True while observers are being notified. Used to detect calls to
  // `ApplyRuntimeOverride()` or `ApplyRuntimeOverridesForChildProcess()` made
  // by observers, which are not supported.
  bool is_notifying_observers_ GUARDED_BY(sequence_checker_) = false;

  // True while a batch scope (explicit via `CreateOverrideBatch()` or implicit
  // during `ApplyRuntimeOverride()` / `ApplyRuntimeOverridesForChildProcess()`)
  // is open.
  bool batch_scope_active_ GUARDED_BY(sequence_checker_) = false;

  // True if overrides were applied, evicted, or activated (via
  // `ApplyRuntimeOverride()`, `ApplyRuntimeOverridesForChildProcess()`, or
  // `NotifyRuntimeOverrideActivated()`) in the open batch scope, so
  // `EndOverrideBatch()` fires `OnRuntimeFieldTrialOverridesApplied()`.
  bool batch_has_applied_overrides_ GUARDED_BY(sequence_checker_) = false;

  // Uses `SequenceCheckerImpl` directly so that sequence violations crash via
  // CHECK even in release builds.
  SequenceCheckerImpl sequence_checker_;
};

}  // namespace base

#endif  // BASE_METRICS_RUNTIME_FIELD_TRIAL_OVERRIDES_H_
