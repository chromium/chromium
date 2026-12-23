// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_BRIDGE_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_BRIDGE_H_

#include <jni.h>

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/password_manager/android/jni_headers/PasswordStoreBridge_shared_jni.h"
#include "chrome/browser/password_manager/android/jni_headers/PasswordStoreCredential_shared_jni.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

class PasswordStoreBridge
    : public password_manager::SavedPasswordsPresenter::Observer {
 public:
  PasswordStoreBridge(jni_zero::JavaRef<JPasswordStoreBridge> java_bridge,
                      Profile* profile);
  ~PasswordStoreBridge() override;

  PasswordStoreBridge(const PasswordStoreBridge&) = delete;
  PasswordStoreBridge& operator=(const PasswordStoreBridge&) = delete;

  // Called by Java to store a new credential into the profile password store.
  void InsertPasswordCredentialInProfileStoreForTesting(
      JNIEnv* env,
      jni_zero::JavaRef<JPasswordStoreCredential> credential);

  // Called by Java to store a new credential into the account password store.
  void InsertPasswordCredentialInAccountStoreForTesting(
      JNIEnv* env,
      jni_zero::JavaRef<JPasswordStoreCredential> credential);

  void BlocklistForTesting(const std::string& url);

  // Called by Java to edit a credential.
  bool EditPassword(JNIEnv* env,
                    jni_zero::JavaRef<JPasswordStoreCredential> credential,
                    const std::u16string& new_password);

  // Called by Java to get the number of stored credentials for both profile and
  // account stores.
  int32_t GetPasswordStoreCredentialsCountForAllStores() const;

  // Called by Java to get the number of stored credentials in the account
  // storage.
  int32_t GetPasswordStoreCredentialsCountForAccountStore() const;

  // Called by Java to get the number of stored credentials in the local
  // storage.
  int32_t GetPasswordStoreCredentialsCountForProfileStore() const;

  // Called by Java to get all stored credentials.
  void GetAllCredentials(JNIEnv* env,
                         jni_zero::JavaRef<JArray<JPasswordStoreCredential>>
                             java_credentials) const;

  // Called by Java to clear all stored passwords.
  void ClearAllPasswords();

  // Called by Java to destroy `this`.
  void Destroy();

 private:
  // SavedPasswordsPresenter::Observer:
  void OnSavedPasswordsChanged(
      const password_manager::PasswordStoreChangeList& changes) override;

  void OnEdited(const password_manager::CredentialUIEntry& form) override;

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JPasswordStoreBridge> java_bridge_;

  raw_ptr<Profile> profile_;

  const scoped_refptr<password_manager::PasswordStoreInterface> profile_store_;
  const scoped_refptr<password_manager::PasswordStoreInterface> account_store_;

  // Used to fetch and edit passwords.
  // TODO(crbug.com/40267119): Use PasswordStore directly.
  password_manager::SavedPasswordsPresenter saved_passwords_presenter_;

  // A scoped observer for `saved_passwords_presenter_`.
  base::ScopedObservation<password_manager::SavedPasswordsPresenter,
                          password_manager::SavedPasswordsPresenter::Observer>
      observed_saved_password_presenter_{this};

  // `weak_factory_` is used for all callback uses.
  base::WeakPtrFactory<PasswordStoreBridge> weak_factory_{this};
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_BRIDGE_H_
