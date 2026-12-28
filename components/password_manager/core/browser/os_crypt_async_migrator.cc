// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/os_crypt_async_migrator.h"


#include "base/time/time.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"

namespace password_manager {

OSCryptAsyncMigrator::OSCryptAsyncMigrator(PasswordStoreInterface* store,
                                           IsAccountStore is_account_store,
                                           PrefService* prefs)
    : store_(store),
      store_pref_name_(is_account_store
                           ? prefs::kAccountStoreMigratedToOSCryptAsync
                           : prefs::kProfileStoreMigratedToOSCryptAsync),
      prefs_(prefs) {}

OSCryptAsyncMigrator::~OSCryptAsyncMigrator() = default;

bool OSCryptAsyncMigrator::NeedsCleaning() {
  // Phase 1 of OSCryptMigration is enabled by default since M133.
  // Phase 2 of OSCryptMigration is also enabled by default since M137.
  return !prefs_->GetBoolean(store_pref_name_);
}

void OSCryptAsyncMigrator::StartCleaning(Observer* observer) {
  CHECK(NeedsCleaning());
  CHECK(observer);
  CHECK(!observer_);
  observer_ = observer;
  store_->GetAutofillableLogins(weak_ptr_factory_.GetWeakPtr());
}

void OSCryptAsyncMigrator::OnGetPasswordStoreResultsOrErrorFrom(
    PasswordStoreInterface* store,
    base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
        results_or_error) {
  CHECK(store_ == store);
  if (!results_or_error) {
    // Notify observer that cleaning is complete. Although don't mark it as such
    // to retry again in the future.
    observer_->CleaningCompleted();
    return;
  }

  std::vector<StoredCredential> logins = std::move(*results_or_error);

  if (logins.empty()) {
    MarkMigrationComplete();
    return;
  }

  store->UpdateLogins(
      std::move(logins),
      base::BindOnce(&OSCryptAsyncMigrator::MarkMigrationComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void OSCryptAsyncMigrator::MarkMigrationComplete() {
  CHECK(observer_);
  CHECK(!prefs_->GetBoolean(store_pref_name_));

  prefs_->SetBoolean(store_pref_name_, true);
  observer_->CleaningCompleted();
}

}  // namespace password_manager
