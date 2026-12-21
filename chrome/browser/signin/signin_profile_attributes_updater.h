// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_SIGNIN_PROFILE_ATTRIBUTES_UPDATER_H_
#define CHROME_BROWSER_SIGNIN_SIGNIN_PROFILE_ATTRIBUTES_UPDATER_H_

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_manager.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "components/prefs/pref_change_registrar.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class ProfileAttributesStorage;

// This class listens to various signin events and updates the signin-related
// fields of ProfileAttributes.
class SigninProfileAttributesUpdater
    : public KeyedService,
      public signin::IdentityManager::Observer {
 public:
  SigninProfileAttributesUpdater(
      signin::IdentityManager* identity_manager,
      ProfileAttributesStorage* profile_attributes_storage,
      const base::FilePath& profile_path,
      PrefService* prefs);

  SigninProfileAttributesUpdater(const SigninProfileAttributesUpdater&) =
      delete;
  SigninProfileAttributesUpdater& operator=(
      const SigninProfileAttributesUpdater&) = delete;

  ~SigninProfileAttributesUpdater() override;

 private:
  // KeyedService:
  void Shutdown() override;

  // Updates the profile attributes on signin and signout events.
  void UpdateProfileAttributes();

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Updates the cached Smart Account Switching tag in `ProfileAttributesEntry`.
  void UpdateAccountSwitchingTag();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  // IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event) override;

  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<ProfileAttributesStorage> profile_attributes_storage_;
  const base::FilePath profile_path_;
  raw_ptr<PrefService> prefs_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  PrefChangeRegistrar pref_change_registrar_;
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
};

#endif  // CHROME_BROWSER_SIGNIN_SIGNIN_PROFILE_ATTRIBUTES_UPDATER_H_
