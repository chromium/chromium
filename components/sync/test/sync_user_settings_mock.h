// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_TEST_SYNC_USER_SETTINGS_MOCK_H_
#define COMPONENTS_SYNC_TEST_SYNC_USER_SETTINGS_MOCK_H_

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/sync/model/crypto/nigori.h"
#include "components/sync/service/sync_user_settings.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace syncer {

class SyncUserSettingsMock : public SyncUserSettings {
 public:
  SyncUserSettingsMock();
  ~SyncUserSettingsMock() override;
  MOCK_METHOD(bool, IsInitialSyncFeatureSetupComplete, (), (const override));
#if !BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(void, SetInitialSyncFeatureSetupComplete, (), (override));
#endif  // !BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(bool, IsSyncEverythingEnabled, (), (const override));
  MOCK_METHOD(UserSelectableTypeSet, GetSelectedTypes, (), (const override));
  MOCK_METHOD(bool,
              IsTypeManagedByPolicy,
              (UserSelectableType),
              (const override));
  MOCK_METHOD(bool,
              IsTypeManagedByCustodian,
              (UserSelectableType),
              (const override));
  MOCK_METHOD(SyncUserSettings::UserSelectableTypePrefState,
              GetTypePrefStateForAccount,
              (UserSelectableType),
              (const override));
  MOCK_METHOD(void,
              SetSelectedTypes,
              (bool, UserSelectableTypeSet),
              (override));
  MOCK_METHOD(void, SetSelectedType, (UserSelectableType, bool), (override));
  MOCK_METHOD(void, ResetSelectedType, (UserSelectableType), (override));
  MOCK_METHOD(void,
              KeepAccountSettingsPrefsOnlyForUsers,
              (const std::vector<GaiaId>&),
              (override));
  MOCK_METHOD(UserSelectableTypeSet,
              GetRegisteredSelectableTypes,
              (),
              (const override));

#if BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(bool, IsSyncFeatureDisabledViaDashboard, (), (const override));
  MOCK_METHOD(void, ClearSyncFeatureDisabledViaDashboard, (), (override));
  MOCK_METHOD(bool, IsSyncAllOsTypesEnabled, (), (const override));
  MOCK_METHOD(UserSelectableOsTypeSet,
              GetSelectedOsTypes,
              (),
              (const override));
  MOCK_METHOD(bool,
              IsOsTypeManagedByPolicy,
              (UserSelectableOsType),
              (const override));
  MOCK_METHOD(void,
              SetSelectedOsTypes,
              (bool, UserSelectableOsTypeSet),
              (override));
  MOCK_METHOD(UserSelectableOsTypeSet,
              GetRegisteredSelectableOsTypes,
              (),
              (const override));
#endif

  MOCK_METHOD(bool, IsCustomPassphraseAllowed, (), (const override));
  MOCK_METHOD(bool, IsTrustedVaultPassphraseAllowed, (), (const override));
  MOCK_METHOD(bool, IsEncryptEverythingEnabled, (), (const override));
  MOCK_METHOD(DataTypeSet, GetAllEncryptedDataTypes, (), (const override));
  MOCK_METHOD(bool, IsPassphraseRequired, (), (const override));
  MOCK_METHOD(bool,
              IsPassphraseRequiredForPreferredDataTypes,
              (),
              (const override));
  MOCK_METHOD(bool,
              IsPassphrasePromptMutedForCurrentProductVersion,
              (),
              (const override));
  MOCK_METHOD(void,
              MarkPassphrasePromptMutedForCurrentProductVersion,
              (),
              (override));
  MOCK_METHOD(void,
              IsTrustedVaultEnrollmentPossible,
              (base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              EnrollInTrustedVault,
              (base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(bool, IsTrustedVaultKeyRequired, (), (const override));
  MOCK_METHOD(bool, IsKeystoreKeyRequiredForTesting, (), (const override));
  MOCK_METHOD(bool,
              IsTrustedVaultKeyRequiredForPreferredDataTypes,
              (),
              (const override));
  MOCK_METHOD(bool, IsTrustedVaultRecoverabilityDegraded, (), (const override));
  MOCK_METHOD(bool, IsUsingExplicitPassphrase, (), (const override));
  MOCK_METHOD(base::Time, GetExplicitPassphraseTime, (), (const override));
  MOCK_METHOD(std::optional<PassphraseType>,
              GetPassphraseType,
              (),
              (const override));
  MOCK_METHOD(void, SetEncryptionPassphrase, (const std::string&), (override));
  MOCK_METHOD(bool, SetDecryptionPassphrase, (const std::string&), (override));
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_TEST_SYNC_USER_SETTINGS_MOCK_H_
