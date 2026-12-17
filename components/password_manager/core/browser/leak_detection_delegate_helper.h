// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_LEAK_DETECTION_DELEGATE_HELPER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_LEAK_DETECTION_DELEGATE_HELPER_H_

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "url/gurl.h"

namespace password_manager {

class LeakDetectionCheck;
class PasswordStoreInterface;

// Helper class to asynchronously requests all credentials with
// a specific password from the `PasswordStoreInterface`.
class LeakDetectionDelegateHelper : public PasswordStoreConsumer {
 public:
  // Type alias for `callback_`.
  using LeakTypeReply = base::OnceCallback<void(PasswordForm::Store,
                                                IsReused,
                                                IsSavedAsBackup,
                                                StoredCredential,
                                                std::vector<GURL>)>;

  // `profile_store` must be non-null and outlive this object.
  // `account_store` may be null; if non-null, it must also outlive this object.
  LeakDetectionDelegateHelper(PasswordStoreInterface* profile_store,
                              PasswordStoreInterface* account_store,
                              LeakTypeReply callback);

  LeakDetectionDelegateHelper(const LeakDetectionDelegateHelper&) = delete;
  LeakDetectionDelegateHelper& operator=(const LeakDetectionDelegateHelper&) =
      delete;

  ~LeakDetectionDelegateHelper() override;

  // Request all credentials with `password` from the store.
  // Results are passed to `OnGetPasswordStoreResults`.
  void ProcessLeakedPassword(StoredCredential credentials);

 private:
  // PasswordStoreConsumer:
  // Is called by the `PasswordStoreInterface` once all credentials with the
  // specific password are retrieved.
  void OnGetPasswordStoreResultsOrErrorFrom(
      PasswordStoreInterface* store,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          results_or_error) override;

  // Called when all password store results are available. Computes the
  // resulting credential type and invokes `callback_`.
  void ProcessResults();

  const raw_ref<PasswordStoreInterface> profile_store_;
  raw_ptr<PasswordStoreInterface> account_store_;
  LeakTypeReply callback_;
  StoredCredential credentials_;

  base::RepeatingClosure barrier_closure_;
  std::vector<StoredCredential> partial_results_;

  base::WeakPtrFactory<LeakDetectionDelegateHelper> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_LEAK_DETECTION_DELEGATE_HELPER_H_
