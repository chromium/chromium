// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_UTIL_MANAGEMENT_ACCEPTANCE_OBSERVER_ANDROID_H_
#define CHROME_BROWSER_ENTERPRISE_UTIL_MANAGEMENT_ACCEPTANCE_OBSERVER_ANDROID_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "google_apis/gaia/gaia_id.h"

class Profile;

namespace enterprise_util {

// Observes changes to account management acceptance for a specific `gaia_id`
// in `profile` via `UserAcceptedAccountManagementAndroid()`. Only invokes
// `callback` when the acceptance state actually changes, filtering out
// unrelated `SigninPrefs` updates.
//
// Because the underlying `SigninPrefs` bit is shared with per-account
// device-signals consent, `callback` also fires when that consent is updated
// directly or pruned via `SigninPrefs::RemoveAllAccountPrefsExcept()`. This
// observer does not track `UserAcceptedAccountManagement(profile)`.
//
// Callers should destroy `ManagementAcceptanceObserver` before `profile` is
// destroyed; if `profile` is destroyed first, observation stops automatically.
class ManagementAcceptanceObserver : public ProfileObserver {
 public:
  // Called with the new acceptance state whenever it flips (false -> true or
  // true -> false). It is safe for the callback to destroy `this`.
  using AcceptanceChangedCallback =
      base::RepeatingCallback<void(bool accepted)>;

  // `profile` must be non-null (and non-OTR) and is retained until either
  // `this` or `profile` is destroyed. `gaia_id` must be non-empty and
  // `callback` must be non-null.
  ManagementAcceptanceObserver(Profile* profile,
                               const GaiaId& gaia_id,
                               AcceptanceChangedCallback callback);
  ManagementAcceptanceObserver(const ManagementAcceptanceObserver&) = delete;
  ManagementAcceptanceObserver& operator=(const ManagementAcceptanceObserver&) =
      delete;
  ~ManagementAcceptanceObserver() override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

 private:
  void OnSigninPrefsChanged();

  raw_ptr<Profile> profile_;
  const GaiaId gaia_id_;
  bool last_accepted_ = false;
  AcceptanceChangedCallback callback_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
};

}  // namespace enterprise_util

#endif  // CHROME_BROWSER_ENTERPRISE_UTIL_MANAGEMENT_ACCEPTANCE_OBSERVER_ANDROID_H_
