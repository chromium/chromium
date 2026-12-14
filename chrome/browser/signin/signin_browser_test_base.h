// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_SIGNIN_BROWSER_TEST_BASE_H_
#define CHROME_BROWSER_SIGNIN_SIGNIN_BROWSER_TEST_BASE_H_

#include <concepts>
#include <memory>
#include <vector>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "services/network/test/test_url_loader_factory.h"

// Template for adding account management utilities to any test fixture which is
// derived from PlatformBrowserTest (InProcessBrowserTest on desktop,
// AndroidBrowserTest on Android).
//
// Sets up the test environment and account consistency to simplify the
// management of accounts and cookies state.
//
// If you don't need to derive from some existing test class, prefer to use
// `SigninBrowserTestBase`.
template <typename T>
  requires(std::derived_from<T, PlatformBrowserTest>)
class SigninBrowserTestBaseT : public T {
 public:
  // `use_main_profile` controls whether the main profile is used (the default
  // `Profile` created by the `PlatformBrowserTest`). Secondary profiles require
  // multiple profiles support, which is disabled on Android.
  explicit SigninBrowserTestBaseT(bool use_main_profile = true)
      : use_main_profile_(use_main_profile) {
    CHECK(use_main_profile_ || profiles::IsMultipleProfilesEnabled())
        << "Secondary profiles require multiple profiles support.";
  }

  ~SigninBrowserTestBaseT() override = default;

  // Sets accounts in the environment to new ones based on the given `emails`.
  // The primary account is automatically set by Chrome when explicit signin is
  // disabled, and remains unset when it is enabled. Returns `AccountInfo`s for
  // each added account, in the same order as `emails`.
  std::vector<AccountInfo> SetAccountsCookiesAndTokens(
      const std::vector<std::string>& emails) {
    auto account_availability_options =
        identity_test_env()
            ->CreateAccountAvailabilityOptionsBuilder()
            .WithCookie();

    std::vector<AccountInfo> accounts_info;
    for (const auto& email : emails) {
      accounts_info.push_back(identity_test_env()->MakeAccountAvailable(
          account_availability_options.Build(email)));
    }
    return accounts_info;
  }

  // Returns the profile attached to the `signin::IdentityTestEnvironment`. This
  // may not be the same as `T::GetProfile()` (the main profile).
  Profile* GetProfile() const { return profile_; }

  signin::IdentityTestEnvironment* identity_test_env() const {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }

  signin::IdentityManager* identity_manager() const {
    return identity_test_env()->identity_manager();
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  // Enables automatic issuance of OAuth2 access tokens on the current profile
  // and any regular profiles subsequently added to `ProfileManager`.
  void EnableAutomaticIssueOfAccessTokensForAllProfiles() {
    identity_test_env()->SetAutomaticIssueOfAccessTokens(true);
    if (!auto_issue_access_tokens_observer_) {
      auto_issue_access_tokens_observer_ =
          std::make_unique<AutoIssueAccessTokensObserver>(
              g_browser_process->profile_manager());
    }
  }

 protected:
  // PlatformBrowserTest:
  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();

    if (use_main_profile_) {
      // On Android, this is the profile of the `TabModel`, which
      // `AndroidBrowserTest` creates before `SetUpOnMainThread()` runs.
      profile_ = T::GetProfile();
    } else {
      // Only generate a new profile directory when one is needed: multiple
      // profiles are not supported on all platforms (e.g. Android).
      ProfileManager* profile_manager = g_browser_process->profile_manager();
      profile_ = &profiles::testing::CreateProfileSync(
          profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    }

    DCHECK(GetProfile());

    if (GetProfile()->IsOffTheRecord()) {
      return;
    }

    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(GetProfile());
    identity_test_env()->SetTestURLLoaderFactory(&test_url_loader_factory_);
  }

  void TearDownOnMainThread() override {
    auto_issue_access_tokens_observer_.reset();
    // Must be destroyed before the Profile.
    identity_test_env_profile_adaptor_.reset();

    T::TearDownOnMainThread();
  }

  void SetUpInProcessBrowserTestFixture() override {
    T::SetUpInProcessBrowserTestFixture();

    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &SigninBrowserTestBaseT::OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  virtual void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

 private:
  class AutoIssueAccessTokensObserver : public ProfileManagerObserver {
   public:
    explicit AutoIssueAccessTokensObserver(ProfileManager* profile_manager) {
      observation_.Observe(profile_manager);
    }

    void OnProfileAdded(Profile* profile) override {
      if (profile->IsRegularProfile()) {
        signin::IdentityManager* identity_manager =
            IdentityManagerFactory::GetForProfile(profile);
        CHECK(identity_manager);
        signin::SetAutomaticIssueOfAccessTokens(identity_manager, true);
      }
    }

   private:
    base::ScopedObservation<ProfileManager, ProfileManagerObserver>
        observation_{this};
  };

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  std::unique_ptr<AutoIssueAccessTokensObserver>
      auto_issue_access_tokens_observer_;
  base::CallbackListSubscription create_services_subscription_;
  raw_ptr<Profile, DanglingUntriaged> profile_ = nullptr;
  const bool use_main_profile_;

  network::TestURLLoaderFactory test_url_loader_factory_;
};

// Base class for browser tests that rely on accounts.
//
// Sets up the test environment and account consistency to simplify the
// management of accounts and cookies state.
using SigninBrowserTestBase = SigninBrowserTestBaseT<PlatformBrowserTest>;

#endif  // CHROME_BROWSER_SIGNIN_SIGNIN_BROWSER_TEST_BASE_H_
