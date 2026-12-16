// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/util/management_acceptance_observer_android.h"

#include <utility>

#include "base/android/callback_android.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "components/signin/public/base/signin_prefs.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/enterprise/util/jni_headers/ManagementAcceptanceObserver_jni.h"

namespace enterprise_util {

ManagementAcceptanceObserver::ManagementAcceptanceObserver(
    Profile* profile,
    const GaiaId& gaia_id,
    AcceptanceChangedCallback callback)
    : profile_(profile), gaia_id_(gaia_id), callback_(std::move(callback)) {
  CHECK(profile_);
  CHECK(!profile_->IsOffTheRecord());
  CHECK(!gaia_id_.empty());
  CHECK(callback_);
  if (profile_->ShutdownStarted()) {
    profile_ = nullptr;
    callback_.Reset();
    return;
  }
  last_accepted_ = UserAcceptedAccountManagementAndroid(profile_, gaia_id_);
  profile_observation_.Observe(profile_);
  pref_change_registrar_.Init(profile_->GetPrefs());
  SigninPrefs::ObserveSigninPrefsChanges(
      pref_change_registrar_,
      base::BindRepeating(&ManagementAcceptanceObserver::OnSigninPrefsChanged,
                          base::Unretained(this)));
}

ManagementAcceptanceObserver::~ManagementAcceptanceObserver() = default;

void ManagementAcceptanceObserver::OnProfileWillBeDestroyed(Profile* profile) {
  CHECK_EQ(profile, profile_);
  pref_change_registrar_.Reset();
  profile_observation_.Reset();
  profile_ = nullptr;
  callback_.Reset();
}

void ManagementAcceptanceObserver::OnSigninPrefsChanged() {
  CHECK(profile_);

  const bool accepted =
      UserAcceptedAccountManagementAndroid(profile_, gaia_id_);
  if (accepted == last_accepted_) {
    return;
  }

  last_accepted_ = accepted;
  // Copy `callback_` onto the stack since invoking it may destroy `this`.
  AcceptanceChangedCallback callback = callback_;
  callback.Run(accepted);
}

static jni_zero::JniUniquePtr<ManagementAcceptanceObserver>
JNI_ManagementAcceptanceObserver_Init(
    Profile* profile,
    const GaiaId& gaia_id,
    base::RepeatingCallback<void(bool)> callback) {
  return jni_zero::MakeUnique<ManagementAcceptanceObserver>(
      profile, gaia_id, std::move(callback));
}

}  // namespace enterprise_util

DEFINE_JNI(ManagementAcceptanceObserver)
