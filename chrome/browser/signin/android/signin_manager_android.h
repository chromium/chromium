// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ANDROID_SIGNIN_MANAGER_ANDROID_H_
#define CHROME_BROWSER_SIGNIN_ANDROID_SIGNIN_MANAGER_ANDROID_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "third_party/jni_zero/jni_zero.h"

namespace policy {
class UserPolicySigninService;
}  // namespace policy

namespace signin {
class IdentityManager;
enum class PrimaryAccountEligibility;
}

struct CoreAccountId;
struct CoreAccountInfo;
class PrefService;
class Profile;
class SigninClient;

// TODO(crbug.com/469293318): Merge this enum with DataWipeOption in
// SigninManager.
enum class ClearedTypes {
  // Clear the service worker caches for Google domains.
  kGoogleServiceWorkerCaches,
  // Clear all the profile data.
  kAllData
};

// Android wrapper of Chrome's C++ identity management code which provides
// access from the Java layer. Note that on Android, there's only a single
// profile, and therefore a single instance of this wrapper. The name of the
// Java class is SigninManager. This class should only be accessed from the UI
// thread.
//
// This class implements parts of the sign-in flow, to make sure that policy
// is available before sign-in completes.
class SigninManagerAndroid : public KeyedService {
 public:
  // All pointer parameters must be non-null and outlive this object.
  SigninManagerAndroid(
      Profile* profile,
      signin::IdentityManager* identity_manager,
      SigninClient* signin_client,
      policy::UserPolicySigninService* user_policy_signin_service,
      PrefService* local_state);

  SigninManagerAndroid(const SigninManagerAndroid&) = delete;
  SigninManagerAndroid& operator=(const SigninManagerAndroid&) = delete;

  ~SigninManagerAndroid() override;

  void Shutdown() override;

  jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject();

  // Registers a CloudPolicyClient for fetching policy for a user and fetches
  // the policy if necessary.
  void FetchAndApplyCloudPolicy(JNIEnv* env,
                                const CoreAccountInfo& account,
                                const base::RepeatingClosure& callback);

  void StopApplyingCloudPolicy(JNIEnv* env);

  // Delete all data for this profile.
  void WipeProfileData(JNIEnv* env, const base::RepeatingClosure& callback);

  // Delete service worker caches for google.<eTLD>.
  void WipeGoogleServiceWorkerCaches(JNIEnv* env,
                                     const base::RepeatingClosure& callback);

  // Configures the AccountExtensionTracker to uninstall signed-in account
  // extensions during the next sign-out event.
  void SetUninstallAccountExtensionsOnSignout(JNIEnv* env, bool uninstall);

  // Returns true if there are any signed-in account extensions installed.
  bool HasSignedInAccountExtensions(JNIEnv* env);

  void SetUserAcceptedAccountManagement(JNIEnv* env,
                                        bool accepted_account_management);

  bool GetUserAcceptedAccountManagement(JNIEnv* env);

  // Returns whether the account with `account_id` can become Chrome's primary
  // account. This checks only the `RestrictSigninToPattern` policy, which
  // restricts individual accounts. It doesn't check whether sign-in is allowed
  // at all (see `SigninManager.isSigninAllowed()` in Java). If the account
  // isn't known to `IdentityManager` (or has an empty email) and a policy
  // restricts primary accounts, returns
  // `signin::PrimaryAccountEligibility::kNotAllowedByPolicy`.
  signin::PrimaryAccountEligibility GetPrimaryAccountEligibility(
      const CoreAccountId& account_id) const;

  // Returns true if the `RestrictSigninToPattern` policy restricts which
  // accounts can become Chrome's primary account.
  bool IsPrimaryAccountEligibilityRestrictedByPolicy() const;

 private:
  friend class SigninManagerAndroidEligibilityTest;
  friend class SigninManagerAndroidTest;
  FRIEND_TEST_ALL_PREFIXES(SigninManagerAndroidTest,
                           DeleteGoogleServiceWorkerCaches);

  struct ManagementCredentials {
    ManagementCredentials(const std::string& dm_token,
                          const std::string& client_id,
                          const std::vector<std::string>& user_affiliation_ids);
    ~ManagementCredentials();
    const std::string dm_token;
    const std::string client_id;
    const std::vector<std::string> user_affiliation_ids;
  };

  using RegisterPolicyWithAccountCallback = base::OnceCallback<void(
      const std::optional<ManagementCredentials>& credentials)>;

  // If required registers for policy with given account. callback will be
  // called with credentials if the account is managed.
  void RegisterPolicyWithAccount(const CoreAccountInfo& account,
                                 RegisterPolicyWithAccountCallback callback);

  void OnPolicyRegisterDone(
      const CoreAccountInfo& account_id,
      base::OnceCallback<void()> policy_callback,
      const std::optional<ManagementCredentials>& credentials);

  void FetchPolicyBeforeSignIn(const CoreAccountInfo& account_id,
                               base::OnceCallback<void()> policy_callback,
                               const ManagementCredentials& credentials);

  void OnUsernamePatternChanged();

  static void WipeData(Profile* profile,
                       ClearedTypes cleared_types,
                       base::OnceClosure callback);

  const raw_ref<Profile> profile_;
  const raw_ref<signin::IdentityManager> identity_manager_;
  const raw_ref<SigninClient> signin_client_;
  const raw_ref<policy::UserPolicySigninService> user_policy_signin_service_;
  const raw_ref<PrefService> local_state_;

  // Java-side SigninManager object.
  jni_zero::ScopedJavaGlobalRef<jobject> java_signin_manager_;

  PrefChangeRegistrar local_state_pref_change_registrar_;

  base::WeakPtrFactory<SigninManagerAndroid> weak_factory_;
};

#endif  // CHROME_BROWSER_SIGNIN_ANDROID_SIGNIN_MANAGER_ANDROID_H_
