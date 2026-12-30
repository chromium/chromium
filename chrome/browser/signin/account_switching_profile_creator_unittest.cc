// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_profile_creator.h"

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/task_environment.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {

namespace {

std::unique_ptr<TestingProfile> BuildTestingProfile(
    const base::FilePath& path,
    Profile::Delegate* delegate,
    Profile::CreateMode create_mode,
    bool tokens_loaded) {
  TestingProfile::Builder profile_builder;
  profile_builder.SetDelegate(delegate);
  profile_builder.SetCreateMode(create_mode);
  profile_builder.SetPath(path);
  profile_builder.AddTestingFactory(
      TemplateURLServiceFactory::GetInstance(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(profile_builder);
  if (!tokens_loaded) {
    IdentityTestEnvironmentProfileAdaptor adaptor(profile.get());
    adaptor.identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  }
  return profile;
}

class UnittestProfileManager : public FakeProfileManager {
 public:
  explicit UnittestProfileManager(const base::FilePath& user_data_dir)
      : FakeProfileManager(user_data_dir) {}

  std::unique_ptr<TestingProfile> BuildTestingProfile(
      const base::FilePath& path,
      Profile::Delegate* delegate,
      Profile::CreateMode create_mode) override {
    return ::signin::BuildTestingProfile(path, delegate, create_mode,
                                         /*tokens_loaded=*/false);
  }
};

}  // namespace

class AccountSwitchingProfileCreatorTest : public testing::Test,
                                           public ProfileManagerObserver {
 public:
  AccountSwitchingProfileCreatorTest() {
    auto profile_manager = std::make_unique<UnittestProfileManager>(
        base::CreateUniqueTempDirectoryScopedToTest());
    profile_manager_ = profile_manager.get();
    TestingBrowserProcess::GetGlobal()->SetProfileManager(
        std::move(profile_manager));
    source_profile_ = BuildTestingProfile(base::FilePath(),
                                          /*delegate=*/nullptr,
                                          Profile::CreateMode::kSynchronous,
                                          /*tokens_loaded=*/true);
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            source_profile_.get());
    profile_manager_observation_.Observe(profile_manager_);
  }

  ~AccountSwitchingProfileCreatorTest() override {
    DeleteSourceProfile();
    added_profile_ = nullptr;
    profile_manager_observation_.Reset();
    profile_manager_ = nullptr;
    TestingBrowserProcess::GetGlobal()->SetProfileManager(nullptr);
  }

  AccountInfo SetupPrimaryAndCandidateAccounts() {
    identity_test_env_adaptor_->identity_test_env()
        ->MakePrimaryAccountAvailable("alice@gmail.com", ConsentLevel::kSignin);
    return identity_test_env_adaptor_->identity_test_env()
        ->MakeAccountAvailable("bob@gmail.com");
  }

  void StartProfileCreationAndWaitForNewProfile(
      const CoreAccountId& target_account_id,
      AccountSwitchingProfileCreationCallback callback) {
    base::RunLoop profile_added_loop;
    profile_added_closure_ = profile_added_loop.QuitClosure();
    StartAccountSwitchingProfileCreation(
        source_profile_->GetPrefs(),
        ChromeSigninClientFactory::GetForProfile(source_profile_.get()),
        IdentityManagerFactory::GetForProfile(source_profile_.get()),
        SyncServiceFactory::GetForProfile(source_profile_.get()),
        ProfileMetricsServiceFactory::GetForProfile(source_profile_.get()),
        TemplateURLServiceFactory::GetForProfile(source_profile_.get()),
        source_profile_->GetPath(), target_account_id, std::move(callback));
    profile_added_loop.Run();
  }

  void DeleteSourceProfile() {
    identity_test_env_adaptor_.reset();
    source_profile_.reset();
  }

  UnittestProfileManager* profile_manager() { return profile_manager_; }
  TestingProfile* source_profile() { return source_profile_.get(); }
  Profile* added_profile() { return added_profile_; }

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override {
    added_profile_ = profile;
    if (profile_added_closure_) {
      std::move(profile_added_closure_).Run();
    }
  }

 private:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  raw_ptr<UnittestProfileManager> profile_manager_ = nullptr;
  std::unique_ptr<TestingProfile> source_profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<Profile> added_profile_ = nullptr;
  base::OnceClosure profile_added_closure_;
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};
};

TEST_F(AccountSwitchingProfileCreatorTest,
       AbortsWhenSourceIdentityManagerShutsDown) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreationAndWaitForNewProfile(candidate.GetAccountId(),
                                           result_future.GetCallback());
  ASSERT_TRUE(added_profile());
  EXPECT_FALSE(result_future.IsReady());

  DeleteSourceProfile();
  ASSERT_TRUE(result_future.IsReady());
  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_FALSE(result.new_profile);
  EXPECT_FALSE(result.new_browser);

  {
    IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
    adaptor.identity_test_env()->ReloadAccountsFromDisk();
  }
  IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(added_profile());
  EXPECT_TRUE(new_identity_manager->GetAccountsWithRefreshTokens().empty());
  EXPECT_FALSE(new_identity_manager->HasPrimaryAccount(ConsentLevel::kSignin));
}

TEST_F(AccountSwitchingProfileCreatorTest,
       AbortsOnlyWhenSourceProfileMarkedForPermanentDeletion) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  std::unique_ptr<TestingProfile> other_profile = BuildTestingProfile(
      base::FilePath(), /*delegate=*/nullptr, Profile::CreateMode::kSynchronous,
      /*tokens_loaded=*/true);
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreationAndWaitForNewProfile(candidate.GetAccountId(),
                                           result_future.GetCallback());
  ASSERT_TRUE(added_profile());
  EXPECT_FALSE(result_future.IsReady());

  profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(
      other_profile.get());
  EXPECT_FALSE(result_future.IsReady());

  Profile* otr_profile =
      source_profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(otr_profile);
  EXPECT_FALSE(result_future.IsReady());

  profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(
      source_profile());
  ASSERT_TRUE(result_future.IsReady());
  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_FALSE(result.new_profile);
  EXPECT_FALSE(result.new_browser);
}

TEST_F(AccountSwitchingProfileCreatorTest,
       IgnoresSourceProfileDeletionAfterNewProfileCreated) {
  AccountInfo candidate = SetupPrimaryAndCandidateAccounts();
  base::test::TestFuture<AccountSwitchingProfileCreationResult> result_future;

  StartProfileCreationAndWaitForNewProfile(candidate.GetAccountId(),
                                           result_future.GetCallback());
  ASSERT_TRUE(added_profile());

  {
    IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
    adaptor.identity_test_env()->ReloadAccountsFromDisk();
  }
  EXPECT_EQ(IdentityManagerFactory::GetForProfile(added_profile())
                ->GetPrimaryAccountId(ConsentLevel::kSignin),
            candidate.GetAccountId());
  EXPECT_FALSE(result_future.IsReady());

  profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(
      source_profile());
  EXPECT_FALSE(result_future.IsReady());

  DeleteSourceProfile();
  EXPECT_FALSE(result_future.IsReady());

  profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(added_profile());
  ASSERT_TRUE(result_future.IsReady());
  AccountSwitchingProfileCreationResult result = result_future.Get();
  EXPECT_FALSE(result.new_profile);
  EXPECT_FALSE(result.new_browser);
}

}  // namespace signin
