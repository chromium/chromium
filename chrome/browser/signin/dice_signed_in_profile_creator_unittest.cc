// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/dice_signed_in_profile_creator.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_file_util.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const char16_t kProfileTestName[] = u"profile_test_name";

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

  void set_tokens_loaded_at_creation(bool loaded) {
    tokens_loaded_at_creation_ = loaded;
  }

  std::unique_ptr<TestingProfile> BuildTestingProfile(
      const base::FilePath& path,
      Profile::Delegate* delegate,
      Profile::CreateMode create_mode) override {
    return ::BuildTestingProfile(path, delegate, create_mode,
                                 tokens_loaded_at_creation_);
  }

  bool tokens_loaded_at_creation_ = true;
};

}  // namespace

class DiceSignedInProfileCreatorTest : public testing::Test,
                                       public ProfileManagerObserver {
 public:
  DiceSignedInProfileCreatorTest() {
    auto profile_manager_unique = std::make_unique<UnittestProfileManager>(
        base::CreateUniqueTempDirectoryScopedToTest());
    profile_manager_ = profile_manager_unique.get();
    TestingBrowserProcess::GetGlobal()->SetProfileManager(
        std::move(profile_manager_unique));
    profile_ = BuildTestingProfile(base::FilePath(), /*delegate=*/nullptr,
                                   Profile::CreateMode::kSynchronous,
                                   /*tokens_loaded=*/true);
    identity_test_env_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    profile_manager()->AddObserver(this);
  }

  ~DiceSignedInProfileCreatorTest() override { DeleteProfiles(); }

  UnittestProfileManager* profile_manager() { return profile_manager_; }

  // Test environment attached to profile().
  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_profile_adaptor_->identity_test_env();
  }

  // Source profile (the one which we are extracting credentials from).
  Profile* profile() { return profile_.get(); }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(profile());
  }

  TemplateURLService* template_url_service() {
    return TemplateURLServiceFactory::GetForProfile(profile());
  }

  // Profile created by the DiceSignedInProfileCreator.
  Profile* signed_in_profile() { return signed_in_profile_; }

  // Profile added to the ProfileManager. In general this should be the same as
  // signed_in_profile() except in error cases.
  Profile* added_profile() { return added_profile_; }

  bool creator_callback_called() { return creator_callback_called_; }

  void set_profile_added_closure(base::OnceClosure closure) {
    profile_added_closure_ = std::move(closure);
  }

  void DeleteSourceProfile() {
    identity_test_env_profile_adaptor_.reset();

    // Delete the profile first to make sure all observers to the profile
    // manager are cleared to avoid heap-use-after-free when the observer try to
    // stop observing the manager.
    profile_.reset();
  }

  void DeleteProfiles() {
    DeleteSourceProfile();
    if (profile_manager_) {
      profile_manager()->RemoveObserver(this);
      TestingBrowserProcess::GetGlobal()->SetProfileManager(nullptr);
      profile_manager_ = nullptr;
    }
  }

  // Callback for the DiceSignedInProfileCreator.
  void OnProfileCreated(base::OnceClosure quit_closure, Profile* profile) {
    creator_callback_called_ = true;
    signed_in_profile_ = profile;
    if (quit_closure) {
      std::move(quit_closure).Run();
    }
  }

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override {
    added_profile_ = profile;
    if (profile_added_closure_) {
      std::move(profile_added_closure_).Run();
    }
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  raw_ptr<UnittestProfileManager, DanglingUntriaged> profile_manager_ = nullptr;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_profile_adaptor_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<Profile, DanglingUntriaged> signed_in_profile_ = nullptr;
  raw_ptr<Profile, DanglingUntriaged> added_profile_ = nullptr;
  base::OnceClosure profile_added_closure_;
  bool creator_callback_called_ = false;
};

TEST_F(DiceSignedInProfileCreatorTest, CreateWithTokensLoaded) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  size_t kTestIcon = profiles::GetModernAvatarIconStartIndex();

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          kProfileTestName, kTestIcon,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  // Check that the account was moved.
  EXPECT_TRUE(creator_callback_called());
  EXPECT_TRUE(signed_in_profile());
  EXPECT_NE(profile(), signed_in_profile());
  EXPECT_EQ(signed_in_profile(), added_profile());
  EXPECT_FALSE(IdentityManagerFactory::GetForProfile(profile())
                   ->HasAccountWithRefreshToken(account_info.GetAccountId()));
  signin::IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(signed_in_profile());
  EXPECT_EQ(1u, new_identity_manager->GetAccountsWithRefreshTokens().size());
  EXPECT_TRUE(IdentityManagerFactory::GetForProfile(signed_in_profile())
                  ->HasAccountWithRefreshToken(account_info.GetAccountId()));
  EXPECT_TRUE(
      new_identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Check profile type
  ASSERT_FALSE(signed_in_profile()->IsGuestSession());

  // Check the profile name and icon.
  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(signed_in_profile()->GetPath());
  ASSERT_TRUE(entry);
  EXPECT_EQ(kProfileTestName, entry->GetLocalProfileName());
  EXPECT_EQ(kTestIcon, entry->GetAvatarIconIndex());
}

TEST_F(DiceSignedInProfileCreatorTest, CreateWithCustomAccessPoint) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          kProfileTestName, profiles::GetModernAvatarIconStartIndex(),
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kAccountSwitchingPromo);
  loop.Run();

  ASSERT_TRUE(signed_in_profile());
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);
}

TEST_F(DiceSignedInProfileCreatorTest, CreateWithTokensNotLoaded) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  profile_manager()->set_tokens_loaded_at_creation(false);

  base::RunLoop creator_loop;
  base::RunLoop profile_added_loop;
  set_profile_added_closure(profile_added_loop.QuitClosure());
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          std::u16string(), std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), creator_loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  profile_added_loop.Run();
  base::RunLoop().RunUntilIdle();

  // The profile was created, but tokens not loaded. The callback has not been
  // called yet.
  EXPECT_FALSE(creator_callback_called());
  EXPECT_TRUE(added_profile());
  EXPECT_NE(profile(), added_profile());

  // Load the tokens.
  IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
  adaptor.identity_test_env()->ReloadAccountsFromDisk();
  creator_loop.Run();

  // Check that the account was moved.
  EXPECT_EQ(signed_in_profile(), added_profile());
  EXPECT_TRUE(creator_callback_called());
  EXPECT_FALSE(IdentityManagerFactory::GetForProfile(profile())
                   ->HasAccountWithRefreshToken(account_info.GetAccountId()));
  EXPECT_EQ(1u, IdentityManagerFactory::GetForProfile(signed_in_profile())
                    ->GetAccountsWithRefreshTokens()
                    .size());
  EXPECT_TRUE(IdentityManagerFactory::GetForProfile(signed_in_profile())
                  ->HasAccountWithRefreshToken(account_info.GetAccountId()));
}

// Deleting the creator while it is running does not crash.
TEST_F(DiceSignedInProfileCreatorTest, DeleteWhileCreating) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          std::u16string(), std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), base::OnceClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  EXPECT_FALSE(creator_callback_called());
  creator.reset();
  base::RunLoop().RunUntilIdle();
}

// Deleting the profile while waiting for the tokens.
TEST_F(DiceSignedInProfileCreatorTest, DeleteProfile) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  profile_manager()->set_tokens_loaded_at_creation(false);

  base::RunLoop creator_loop;
  base::RunLoop profile_added_loop;
  set_profile_added_closure(profile_added_loop.QuitClosure());
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          std::u16string(), std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), creator_loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  profile_added_loop.Run();
  base::RunLoop().RunUntilIdle();

  // The profile was created, but tokens not loaded. The callback has not been
  // called yet.
  EXPECT_FALSE(creator_callback_called());
  EXPECT_TRUE(added_profile());
  EXPECT_NE(profile(), added_profile());

  DeleteProfiles();
  creator_loop.Run();

  // The callback is called with nullptr profile.
  EXPECT_TRUE(creator_callback_called());
  EXPECT_FALSE(signed_in_profile());
}

// Deleting only the source profile while waiting for the new profile's tokens
// shuts down the source IdentityManager and resolves the callback with nullptr
// once the new profile's tokens finish loading.
TEST_F(DiceSignedInProfileCreatorTest,
       DeleteSourceProfileWhileWaitingForTokens) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");
  profile_manager()->set_tokens_loaded_at_creation(false);

  base::RunLoop creator_loop;
  base::RunLoop profile_added_loop;
  set_profile_added_closure(profile_added_loop.QuitClosure());
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          std::u16string(), std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), creator_loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  profile_added_loop.Run();

  ASSERT_TRUE(added_profile());
  EXPECT_NE(profile(), added_profile());
  EXPECT_FALSE(creator_callback_called());

  DeleteSourceProfile();
  EXPECT_FALSE(creator_callback_called());

  {
    IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
    adaptor.identity_test_env()->ReloadAccountsFromDisk();
  }
  creator_loop.Run();

  EXPECT_TRUE(creator_callback_called());
  EXPECT_FALSE(signed_in_profile());
  signin::IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(added_profile());
  EXPECT_TRUE(new_identity_manager->GetAccountsWithRefreshTokens().empty());
  EXPECT_FALSE(
      new_identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

TEST_F(DiceSignedInProfileCreatorTest, CreateWithMultipleTokensLoaded) {
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("initiator@example.com");
  AccountInfo secondary_info1 =
      identity_test_env()->MakeAccountAvailable("secondary1@example.com");
  AccountInfo secondary_info2 =
      identity_test_env()->MakeAccountAvailable("secondary2@example.com");

  std::vector<CoreAccountId> secondary_ids = {secondary_info1.GetAccountId(),
                                              secondary_info2.GetAccountId()};

  std::vector<CoreAccountId> all_account_ids = {initiator_info.GetAccountId(),
                                                secondary_info1.GetAccountId(),
                                                secondary_info2.GetAccountId()};

  size_t kTestIcon = profiles::GetModernAvatarIconStartIndex();

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          initiator_info.GetAccountId(), secondary_ids, kProfileTestName,
          kTestIcon,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  // Check that the accounts were moved.
  EXPECT_TRUE(creator_callback_called());
  EXPECT_TRUE(signed_in_profile());
  EXPECT_NE(profile(), signed_in_profile());
  EXPECT_EQ(signed_in_profile(), added_profile());

  // Verify accounts removed from source profile.
  for (const auto& id : all_account_ids) {
    EXPECT_FALSE(IdentityManagerFactory::GetForProfile(profile())
                     ->HasAccountWithRefreshToken(id));
  }

  signin::IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(signed_in_profile());
  EXPECT_EQ(3u, new_identity_manager->GetAccountsWithRefreshTokens().size());

  // Verify accounts added to target profile.
  for (const auto& id : all_account_ids) {
    EXPECT_TRUE(new_identity_manager->HasAccountWithRefreshToken(id));
  }

  // Verify initiator is set as primary.
  EXPECT_EQ(
      new_identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      initiator_info.GetAccountId());

  // Check profile type
  ASSERT_FALSE(signed_in_profile()->IsGuestSession());

  // Check the profile name and icon.
  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(signed_in_profile()->GetPath());
  ASSERT_TRUE(entry);
  EXPECT_EQ(kProfileTestName, entry->GetLocalProfileName());
  EXPECT_EQ(kTestIcon, entry->GetAvatarIconIndex());
}

TEST_F(DiceSignedInProfileCreatorTest, CreateWithMissingTokens) {
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("initiator@example.com");
  AccountInfo secondary_info_with_token =
      identity_test_env()->MakeAccountAvailable(
          "secondary_with_token@example.com");
  AccountInfo secondary_info_no_token =
      identity_test_env()->MakeAccountAvailable(
          "secondary_no_token@example.com");

  // Secondary 2 doesn't have a refresh token in the source profile.
  identity_test_env()->RemoveRefreshTokenForAccount(
      secondary_info_no_token.GetAccountId());

  std::vector<CoreAccountId> secondary_ids = {
      secondary_info_with_token.GetAccountId(),
      secondary_info_no_token.GetAccountId()};

  size_t kTestIcon = profiles::GetModernAvatarIconStartIndex();

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          initiator_info.GetAccountId(), secondary_ids, kProfileTestName,
          kTestIcon,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  EXPECT_TRUE(creator_callback_called());
  EXPECT_TRUE(signed_in_profile());
  EXPECT_NE(profile(), signed_in_profile());

  signin::IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(signed_in_profile());

  // Only initiator and secondary with token should have been moved.
  EXPECT_EQ(2u, new_identity_manager->GetAccountsWithRefreshTokens().size());
  EXPECT_TRUE(new_identity_manager->HasAccountWithRefreshToken(
      initiator_info.GetAccountId()));
  EXPECT_TRUE(new_identity_manager->HasAccountWithRefreshToken(
      secondary_info_with_token.GetAccountId()));
  EXPECT_FALSE(new_identity_manager->HasAccountWithRefreshToken(
      secondary_info_no_token.GetAccountId()));
}

TEST_F(DiceSignedInProfileCreatorTest, CreateWithInitiatorTokenRemoved) {
  base::HistogramTester histogram_tester;
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("initiator@example.com");
  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("secondary@example.com");

  // Ensure the last-used profile exists in `profile_manager()` so deleting the
  // newly created profile does not trigger fallback profile creation.
  profile_manager()->RemoveObserver(this);
  profile_manager()->GetProfile(profile_manager()->GetLastUsedProfileDir());
  profile_manager()->AddObserver(this);

  profile_manager()->set_tokens_loaded_at_creation(false);

  base::RunLoop creator_loop;
  base::RunLoop profile_added_loop;
  set_profile_added_closure(profile_added_loop.QuitClosure());
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          initiator_info.GetAccountId(),
          std::vector<CoreAccountId>{secondary_info.GetAccountId()},
          std::u16string(), std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), creator_loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  profile_added_loop.Run();

  // The profile was created, but tokens not loaded. The callback has not been
  // called yet.
  EXPECT_FALSE(creator_callback_called());
  ASSERT_TRUE(added_profile());
  EXPECT_NE(profile(), added_profile());
  const base::FilePath added_profile_path = added_profile()->GetPath();
  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  EXPECT_TRUE(storage.GetProfileAttributesWithPath(added_profile_path));

  // Remove the initiator's refresh token while profile creation is in progress.
  identity_test_env()->RemoveRefreshTokenForAccount(
      initiator_info.GetAccountId());

  // Load the tokens.
  {
    IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
    adaptor.identity_test_env()->ReloadAccountsFromDisk();
  }
  creator_loop.Run();

  // The callback is called with nullptr profile, the newly created profile is
  // deleted, and secondary accounts remain in the source profile.
  EXPECT_TRUE(creator_callback_called());
  EXPECT_FALSE(signed_in_profile());
  EXPECT_FALSE(storage.GetProfileAttributesWithPath(added_profile_path));
  histogram_tester.ExpectUniqueSample(
      "Profile.DeleteProfileAction",
      ProfileMetrics::DELETE_PROFILE_ACCOUNT_REMOVED_WHILE_CREATING, 1);
  EXPECT_TRUE(IdentityManagerFactory::GetForProfile(profile())
                  ->HasAccountWithRefreshToken(secondary_info.GetAccountId()));
}

TEST_F(DiceSignedInProfileCreatorTest,
       LoadExistingProfileWithInitiatorTokenRemoved) {
  base::HistogramTester histogram_tester;
  AccountInfo initiator_info =
      identity_test_env()->MakeAccountAvailable("initiator@example.com");
  AccountInfo secondary_info =
      identity_test_env()->MakeAccountAvailable("secondary@example.com");

  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  const base::FilePath existing_profile_path =
      profile_manager()->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params;
  params.profile_path = existing_profile_path;
  params.profile_name = kProfileTestName;
  storage.AddProfile(std::move(params));
  ASSERT_TRUE(storage.GetProfileAttributesWithPath(existing_profile_path));

  profile_manager()->set_tokens_loaded_at_creation(false);

  base::RunLoop creator_loop;
  base::RunLoop profile_added_loop;
  set_profile_added_closure(profile_added_loop.QuitClosure());
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), initiator_info.GetAccountId(),
          std::vector<CoreAccountId>{secondary_info.GetAccountId()},
          existing_profile_path,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), creator_loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  profile_added_loop.Run();

  // The existing profile was loaded, but tokens are not loaded yet.
  EXPECT_FALSE(creator_callback_called());
  ASSERT_TRUE(added_profile());
  EXPECT_EQ(existing_profile_path, added_profile()->GetPath());

  // Remove the initiator's refresh token while profile loading is in progress.
  identity_test_env()->RemoveRefreshTokenForAccount(
      initiator_info.GetAccountId());

  // Load the tokens.
  {
    IdentityTestEnvironmentProfileAdaptor adaptor(added_profile());
    adaptor.identity_test_env()->ReloadAccountsFromDisk();
  }
  creator_loop.Run();

  // The callback is called with nullptr profile, the existing profile is not
  // deleted, and secondary accounts remain in the source profile.
  EXPECT_TRUE(creator_callback_called());
  EXPECT_FALSE(signed_in_profile());
  EXPECT_TRUE(storage.GetProfileAttributesWithPath(existing_profile_path));
  histogram_tester.ExpectTotalCount("Profile.DeleteProfileAction", 0);
  EXPECT_TRUE(IdentityManagerFactory::GetForProfile(profile())
                  ->HasAccountWithRefreshToken(secondary_info.GetAccountId()));
}

TEST_F(DiceSignedInProfileCreatorTest, CreatePropagatesSearchEngineChoiceData) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  search_engines::MarkSearchEngineChoiceCompletedForTesting(
      *profile()->GetPrefs());
  const search_engines::ChoiceCompletionMetadataSetOrError
      original_metadata_set =
          search_engines::ChoiceCompletionMetadataStore(*profile()->GetPrefs())
              .GetAllMetadata();
  ASSERT_TRUE(original_metadata_set.has_value());
  ASSERT_EQ(original_metadata_set->size(), 1u);
  const search_engines::ChoiceCompletionMetadata& original_metadata =
      *original_metadata_set->begin();

  TemplateURLService* source_template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  TemplateURLData custom_dse;
  custom_dse.SetShortName(u"Custom Search");
  custom_dse.SetKeyword(u"custom");
  custom_dse.SetURL("https://custom.example.com/search?q={searchTerms}");
  TemplateURL* added_dse = source_template_url_service->Add(
      std::make_unique<TemplateURL>(custom_dse));
  source_template_url_service->SetUserSelectedDefaultSearchProvider(added_dse);

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          kProfileTestName, /*icon_index=*/std::nullopt,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  ASSERT_TRUE(signed_in_profile());
  const search_engines::ChoiceCompletionMetadataSetOrError new_metadata_set =
      search_engines::ChoiceCompletionMetadataStore(
          *signed_in_profile()->GetPrefs())
          .GetAllMetadata();
  ASSERT_TRUE(new_metadata_set.has_value());
  ASSERT_EQ(new_metadata_set->size(), 1u);
  const search_engines::ChoiceCompletionMetadata& new_metadata =
      *new_metadata_set->begin();
  EXPECT_EQ(new_metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds(),
            original_metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  EXPECT_EQ(new_metadata.version, original_metadata.version);
  EXPECT_EQ(new_metadata.serialized_program,
            original_metadata.serialized_program);

  TemplateURLService* new_template_url_service =
      TemplateURLServiceFactory::GetForProfile(signed_in_profile());
  ASSERT_TRUE(new_template_url_service->GetDefaultSearchProvider());
  EXPECT_EQ(new_template_url_service->GetDefaultSearchProvider()->url(),
            custom_dse.url());
}

TEST_F(DiceSignedInProfileCreatorTest,
       LoadExistingProfileDoesNotOverwriteSearchEngineChoiceData) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  search_engines::MarkSearchEngineChoiceCompletedForTesting(
      *profile()->GetPrefs());
  TemplateURLService* source_template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  TemplateURLData source_dse;
  source_dse.SetShortName(u"Source Search");
  source_dse.SetKeyword(u"source");
  source_dse.SetURL("https://source.example.com/search?q={searchTerms}");
  TemplateURL* added_dse = source_template_url_service->Add(
      std::make_unique<TemplateURL>(source_dse));
  source_template_url_service->SetUserSelectedDefaultSearchProvider(added_dse);

  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  const base::FilePath existing_profile_path =
      profile_manager()->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params;
  params.profile_path = existing_profile_path;
  params.profile_name = kProfileTestName;
  storage.AddProfile(std::move(params));

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), account_info.GetAccountId(),
          std::vector<CoreAccountId>{}, existing_profile_path,
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  ASSERT_TRUE(signed_in_profile());
  const search_engines::ChoiceCompletionMetadataSetOrError existing_metadata =
      search_engines::ChoiceCompletionMetadataStore(
          *signed_in_profile()->GetPrefs())
          .GetAllMetadata();
  ASSERT_FALSE(existing_metadata.has_value());
  EXPECT_EQ(existing_metadata.error(),
            search_engines::ChoiceCompletionMetadata::ParseError::kAbsent);
  TemplateURLService* existing_template_url_service =
      TemplateURLServiceFactory::GetForProfile(signed_in_profile());
  ASSERT_TRUE(existing_template_url_service->GetDefaultSearchProvider());
  EXPECT_NE(existing_template_url_service->GetDefaultSearchProvider()->url(),
            source_dse.url());
}

TEST_F(DiceSignedInProfileCreatorTest,
       CreateSetsChromeSigninUserChoiceWhenProvided) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          kProfileTestName, profiles::GetPlaceholderAvatarIndex(),
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience,
          ChromeSigninUserChoice::kSignin);
  loop.Run();

  ASSERT_TRUE(signed_in_profile());
  EXPECT_EQ(
      SigninPrefs(*signed_in_profile()->GetPrefs())
          .GetChromeSigninInterceptionUserChoice(account_info.GetGaiaId()),
      ChromeSigninUserChoice::kSignin);
}

TEST_F(DiceSignedInProfileCreatorTest,
       CreateLeavesChromeSigninUserChoiceUnsetByDefault) {
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("bob@example.com");

  base::RunLoop loop;
  std::unique_ptr<DiceSignedInProfileCreator> creator =
      std::make_unique<DiceSignedInProfileCreator>(
          identity_manager(), profile()->GetPrefs(), template_url_service(),
          account_info.GetAccountId(), std::vector<CoreAccountId>{},
          kProfileTestName, profiles::GetPlaceholderAvatarIndex(),
          base::BindOnce(&DiceSignedInProfileCreatorTest::OnProfileCreated,
                         base::Unretained(this), loop.QuitClosure()),
          signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience);
  loop.Run();

  ASSERT_TRUE(signed_in_profile());
  EXPECT_EQ(
      SigninPrefs(*signed_in_profile()->GetPrefs())
          .GetChromeSigninInterceptionUserChoice(account_info.GetGaiaId()),
      ChromeSigninUserChoice::kNoChoice);
}
