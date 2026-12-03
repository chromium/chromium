// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIGNIN_DICE_MIGRATION_SERVICE_H_
#define CHROME_BROWSER_UI_SIGNIN_DICE_MIGRATION_SERVICE_H_

#include <optional>

#include "base/auto_reset.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/keyed_service/core/keyed_service.h"

class BrowserWindowInterface;
class Profile;
namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

// Tracks whether the user has been migrated to explicitly signed-in state
// following the DICe migration flow.
extern const char kDiceMigrationMigrated[];

class DiceMigrationService : public KeyedService {
 public:
  explicit DiceMigrationService(Profile* profile);
  DiceMigrationService(const DiceMigrationService&) = delete;
  DiceMigrationService& operator=(const DiceMigrationService&) = delete;
  ~DiceMigrationService() override;

  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  // KeyedService:
  void Shutdown() override;

  // Returns whether a migration toast is scheduled to be shown (either waiting
  // on the grace-period timer or waiting for a browser window to open).
  bool IsToastPending() const;

  base::OneShotTimer& GetToastTriggerTimerForTesting();
  static base::AutoReset<std::optional<base::TimeDelta>>
  SetToastTriggerDelayForTesting(base::TimeDelta delay);

 private:
  bool ForceMigrateUserIfEligible();
  void OnToastTriggerTimerFired();
  void OnBrowserAddedForToast(BrowserWindowInterface* browser);

  raw_ptr<Profile> profile_ = nullptr;

  // Timer used to trigger the toast after a grace period.
  base::OneShotTimer toast_trigger_timer_;

  // True after `toast_trigger_timer_` fires without an open browser window and
  // while waiting for `BrowserAddedForProfileObserver` to notify us.
  bool waiting_for_browser_to_show_toast_ = false;

  base::WeakPtrFactory<DiceMigrationService> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_SIGNIN_DICE_MIGRATION_SERVICE_H_
