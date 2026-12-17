// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_H_
#define CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/sync/base/user_selectable_type.h"
#include "content/public/browser/browsing_data_remover.h"

namespace content {
class BrowserContext;
}  // namespace content

class ChromeBrowsingDataLifetimeManagerDelegate;
class Profile;

namespace browsing_data {

// The fields of each item defined in the BrowsingDataSettings policy.
namespace policy_fields {
extern const char kTimeToLiveInHours[];
extern const char kDataTypes[];
}  // namespace policy_fields

}  // namespace browsing_data

// Controls the lifetime of some browsing data.
class ChromeBrowsingDataLifetimeManager : public KeyedService {
 public:
  struct ScheduledRemovalSettings {
    uint64_t remove_mask;
    uint64_t origin_type_mask;
    int time_to_live_in_hours;
  };

  explicit ChromeBrowsingDataLifetimeManager(
      content::BrowserContext* browser_context);
  ChromeBrowsingDataLifetimeManager(const ChromeBrowsingDataLifetimeManager&) =
      delete;
  ChromeBrowsingDataLifetimeManager& operator=(
      const ChromeBrowsingDataLifetimeManager&) = delete;
  ~ChromeBrowsingDataLifetimeManager() override;

  // KeyedService:
  void Shutdown() override;

  // Sets the end time of the period for which data must be deleted, for all
  // configurations. If this is |end_time_for_testing| has no value, use the
  // computed end time from each configuration.
  void SetEndTimeForTesting(std::optional<base::Time> end_time_for_testing) {
    end_time_for_testing_ = std::move(end_time_for_testing);
  }
  void SetBrowsingDataRemoverObserverForTesting(
      content::BrowsingDataRemover::Observer* observer) {
    testing_data_remover_observer_ = observer;
  }

  // Deletes all browsing data specified by the `ClearBrowsingDataOnExitList`
  // policy for on-the-record profiles. Called when the last browser window of a
  // `Profile` is closed, or at the next startup if an earlier deletion did not
  // finish. When `keep_browser_alive` is true, holds a `ScopedKeepAlive` until
  // deletion completes so the profile is not torn down mid-deletion (which
  // would abort removal while still notifying observers). Platform-specific
  // shutdown deferral and keep-alive release behavior is delegated to
  // `ChromeBrowsingDataLifetimeManagerDelegate`.
  void ClearBrowsingDataForOnExitPolicy(bool keep_browser_alive);

 private:
  // Updates the  scheduled removal settings from the prefs.
  void UpdateScheduledRemovalSettings();
  // Deletes data that needs to be deleted, and schedules the next deletion.
  void StartScheduledBrowsingDataRemoval();
  // Clears `kClearBrowsingDataOnExitDeletionPending` if `deletion_id` matches
  // the latest on-exit request and removal succeeded with no failed types.
  void OnExitDeletionDone(uint64_t deletion_id, uint64_t failed_data_types);
  // Invalidates earlier on-exit deletion IDs and flushes prefs when releasing
  // the keep-alive before deletion finishes so
  // `kClearBrowsingDataOnExitDeletionPending` remains set for the next profile
  // load.
  void OnExitKeepAliveReleased();
  // Notifies `delegate_` whenever `kClearBrowsingDataOnExitList` is non-empty.
  void NotifyDelegateIfOnExitPolicyConfigured();

  std::vector<ScheduledRemovalSettings> scheduled_removals_settings_;
  PrefChangeRegistrar pref_change_registrar_;
  raw_ptr<Profile> profile_;
  std::unique_ptr<ChromeBrowsingDataLifetimeManagerDelegate> delegate_;
  raw_ptr<content::BrowsingDataRemover::Observer, DanglingUntriaged>
      testing_data_remover_observer_ = nullptr;
  std::optional<base::Time> end_time_for_testing_;
  uint64_t latest_on_exit_deletion_id_ = 0;
  // Invalidated on `UpdateScheduledRemovalSettings()` and `Shutdown()` to
  // cancel scheduled removal timers.
  base::WeakPtrFactory<ChromeBrowsingDataLifetimeManager> weak_ptr_factory_{
      this};
  // Invalidated only on `Shutdown()` / destruction so scheduled-removal pref
  // updates do not cancel in-flight on-exit completion callbacks.
  base::WeakPtrFactory<ChromeBrowsingDataLifetimeManager>
      on_exit_deletion_weak_ptr_factory_{this};

  // Checks that the conditions needed to clear the browsing data types are
  // satisfied. 'sync_types' are checked if neither sync nor
  // browser sign in are disabled.
  bool IsConditionSatisfiedForBrowsingDataRemoval(
      const syncer::UserSelectableTypeSet sync_types);
};

#endif  // CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_H_
