// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/ensure_profile_window_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_actuator/local_actuation/test/fake_test_browser.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/test/mock_base_window.h"

namespace browser_actuator {
namespace {

EnsureProfileWindowRequest MakeRequest(const std::string& profile_dir) {
  EnsureProfileWindowRequest request;
  request.set_profile_dir(profile_dir);
  return request;
}

class EnsureProfileWindowHandlerTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/false));
  }

  void TearDown() override { ResetProfileManager(); }

  void ResetProfileManager() {
    handler_.reset();
    if (profile_manager_) {
      profile_manager_->UnblockAsyncLoading();
      profile_manager_ = nullptr;
    }
    task_environment_.RunUntilIdle();
    opened_window_profiles_.clear();
    testing_profile_manager_.reset();
    TestingBrowserProcess::GetGlobal()->SetShuttingDown(false);
    browser_shutdown::ResetShutdownGlobalsForTesting();
  }

  void InitProfileManager(bool defer_async_loading) {
    ResetProfileManager();
    open_window_succeeds_ = true;
    temp_dir_.emplace();
    ASSERT_TRUE(temp_dir_->CreateUniqueTempDir());

    auto fake_pm = std::make_unique<FakeProfileManager>(temp_dir_->GetPath(),
                                                        defer_async_loading);
    profile_manager_ = fake_pm.get();
    testing_profile_manager_.emplace(TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(testing_profile_manager_->SetUp(temp_dir_->GetPath(),
                                                std::move(fake_pm)));

    handler_ = EnsureProfileWindowHandler::CreateForTesting(
        base::BindLambdaForTesting([this](Profile* profile) {
          opened_window_profiles_.push_back(profile);
          return open_window_succeeds_;
        }));
  }

  LocalActuationResponse RunHandle(const EnsureProfileWindowRequest& request) {
    base::test::TestFuture<LocalActuationResponse> future;
    handler_->Handle(request, future.GetCallback());
    return future.Take();
  }

  ProfileAttributesEntry* AddUnloadedProfileEntry(const std::string& dir_name) {
    const base::FilePath profile_path = temp_dir_->GetPath().Append(dir_name);
    ProfileAttributesInitParams params;
    params.profile_path = profile_path;
    params.profile_name = u"Test Profile";
    testing_profile_manager_->profile_attributes_storage()->AddProfile(
        std::move(params));
    return testing_profile_manager_->profile_attributes_storage()
        ->GetProfileAttributesWithPath(profile_path);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::optional<base::ScopedTempDir> temp_dir_;
  std::optional<TestingProfileManager> testing_profile_manager_;
  raw_ptr<ProfileManager> profile_manager_ = nullptr;
  bool open_window_succeeds_ = true;
  std::vector<raw_ptr<Profile>> opened_window_profiles_;
  std::unique_ptr<EnsureProfileWindowHandler> handler_;
};

TEST_F(EnsureProfileWindowHandlerTest, InvalidProfileDirReturnsInvalidRequest) {
  for (const std::string& invalid : {"", ".", "..", "../Default", "a/b"}) {
    LocalActuationResponse response = RunHandle(MakeRequest(invalid));
    EXPECT_EQ(response.result_case(), LocalActuationResponse::kError);
    EXPECT_EQ(response.error(), LocalActuationResponse::INVALID_REQUEST);
  }
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       NullProfileManagerReturnsProfileUnavailable) {
  ResetProfileManager();
  handler_ = EnsureProfileWindowHandler::CreateForTesting(
      base::BindLambdaForTesting([this](Profile* profile) {
        opened_window_profiles_.push_back(profile);
        return open_window_succeeds_;
      }));

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       UnknownProfileReturnsProfileUnavailable) {
  LocalActuationResponse response = RunHandle(MakeRequest("MissingProfile"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       ProfileMarkedForDeletionReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  MarkProfileDirectoryForDeletion(profile->GetPath());

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       OmittedProfileReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  ProfileAttributesEntry* entry =
      testing_profile_manager_->profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);
  entry->SetIsEphemeral(true);
  entry->SetIsOmitted(true);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       EphemeralProfileReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  ProfileAttributesEntry* entry =
      testing_profile_manager_->profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);
  entry->SetIsEphemeral(true);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest, LockedProfileReturnsProfileUnavailable) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter(true);
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  ProfileAttributesEntry* entry =
      testing_profile_manager_->profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);
  entry->LockForceSigninProfile(true);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       ForceEphemeralPrefReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  profile->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, true);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       LoadedProfileWithExistingNormalWindowActivatesWindow) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  FakeTestBrowser browser(profile);
  EXPECT_CALL(browser.window(), Activate()).Times(1);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       SkipsMoreRecentlyActiveNonNormalAndClosingWindows) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  FakeTestBrowser normal_browser(profile);
  FakeTestBrowser app_browser(profile, BrowserWindowInterface::TYPE_APP);
  FakeTestBrowser closing_browser(profile, BrowserWindowInterface::TYPE_NORMAL,
                                  /*delete_scheduled=*/true);
  app_browser.NotifyDidBecomeActive();
  closing_browser.NotifyDidBecomeActive();

  EXPECT_CALL(normal_browser.window(), Activate()).Times(1);
  EXPECT_CALL(app_browser.window(), Activate()).Times(0);
  EXPECT_CALL(closing_browser.window(), Activate()).Times(0);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       IgnoresNonNormalAndClosingWindowsAndCreatesNewWindow) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  FakeTestBrowser app_browser(profile, BrowserWindowInterface::TYPE_APP);
  FakeTestBrowser closing_browser(profile, BrowserWindowInterface::TYPE_NORMAL,
                                  /*delete_scheduled=*/true);
  EXPECT_CALL(app_browser.window(), Activate()).Times(0);
  EXPECT_CALL(closing_browser.window(), Activate()).Times(0);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_THAT(opened_window_profiles_, testing::ElementsAre(profile));
}

TEST_F(EnsureProfileWindowHandlerTest,
       LoadedProfileWithoutWindowOpensNewWindow) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_THAT(opened_window_profiles_, testing::ElementsAre(profile));
}

TEST_F(EnsureProfileWindowHandlerTest,
       UnloadedEligibleProfileLoadsAsyncAndOpensWindow) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));

  base::test::TestFuture<LocalActuationResponse> future;
  handler_->Handle(MakeRequest("Profile 2"), future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  profile_manager_->UnblockAsyncLoading();
  LocalActuationResponse response = future.Take();
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  ASSERT_EQ(opened_window_profiles_.size(), 1u);
  EXPECT_EQ(opened_window_profiles_[0]->GetPath(),
            temp_dir_->GetPath().Append("Profile 2"));
}

TEST_F(EnsureProfileWindowHandlerTest,
       OmittedDuringAsyncLoadReturnsProfileUnavailable) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ProfileAttributesEntry* entry = AddUnloadedProfileEntry("Profile 2");
  ASSERT_TRUE(entry);

  base::test::TestFuture<LocalActuationResponse> future;
  handler_->Handle(MakeRequest("Profile 2"), future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  entry->SetIsEphemeral(true);
  entry->SetIsOmitted(true);
  profile_manager_->UnblockAsyncLoading();
  LocalActuationResponse response = future.Take();
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       DestroyingHandlerDropsReplyAndIgnoresLateLoad) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));

  bool replied = false;
  bool reply_destroyed = false;
  EnsureProfileWindowHandler::ReplyCallback reply = base::BindOnce(
      [](bool* replied, base::ScopedClosureRunner on_destroyed,
         LocalActuationResponse response) { *replied = true; },
      &replied,
      base::ScopedClosureRunner(base::BindOnce(
          [](bool* destroyed) { *destroyed = true; }, &reply_destroyed)));

  handler_->Handle(MakeRequest("Profile 2"), std::move(reply));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(replied);

  handler_.reset();
  profile_manager_->UnblockAsyncLoading();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(replied);
  EXPECT_TRUE(reply_destroyed);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       MinimizedWindowActivatesWithoutCallingRestore) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  FakeTestBrowser browser(profile);
  ON_CALL(browser.window(), IsMinimized()).WillByDefault(testing::Return(true));
  EXPECT_CALL(browser.window(), Restore()).Times(0);
  EXPECT_CALL(browser.window(), Activate()).Times(1);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       MultipleNormalWindowsActivatesMostRecentlyActivated) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);

  FakeTestBrowser first_browser(profile);
  FakeTestBrowser second_browser(profile);
  second_browser.NotifyDidBecomeActive();

  EXPECT_CALL(second_browser.window(), Activate()).Times(1);
  EXPECT_CALL(first_browser.window(), Activate()).Times(0);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       NonRegularProfileReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  profile->SetGuestSession(true);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       ShuttingDownProfileReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  profile->MaybeSendDestroyedNotification();

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       ShuttingDownBrowserProcessReturnsProfileUnavailable) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));

  // Immediate rejection when shutdown has already started at Handle().
  TestingBrowserProcess::GetGlobal()->SetShuttingDown(true);
  {
    LocalActuationResponse response = RunHandle(MakeRequest("Profile 2"));
    ASSERT_EQ(response.result_case(),
              LocalActuationResponse::kEnsureProfileWindow);
    EXPECT_EQ(response.ensure_profile_window().outcome(),
              EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  }

  // Rejection when shutdown starts while an async profile load is in flight.
  TestingBrowserProcess::GetGlobal()->SetShuttingDown(false);
  base::test::TestFuture<LocalActuationResponse> future;
  handler_->Handle(MakeRequest("Profile 2"), future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  browser_shutdown::SetTryingToQuit(true);
  profile_manager_->UnblockAsyncLoading();
  LocalActuationResponse response = future.Take();
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       WindowCreationDisallowedReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  profile->GetPrefs()->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kForced));

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       WindowCreationDisallowedRejectsEvenWithExistingWindow) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  FakeTestBrowser browser(profile);
  profile->GetPrefs()->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kForced));
  EXPECT_CALL(browser.window(), Activate()).Times(0);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       FailedProfileLoadReturnsProfileUnavailable) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));
  const base::FilePath profile_path = temp_dir_->GetPath().Append("Profile 2");

  base::test::TestFuture<LocalActuationResponse> future;
  handler_->Handle(MakeRequest("Profile 2"), future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  MarkProfileDirectoryForDeletion(profile_path);
  profile_manager_->UnblockAsyncLoading();
  LocalActuationResponse response = future.Take();
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
  EXPECT_EQ(profile_manager_->GetProfileByPath(profile_path), nullptr);
}

TEST_F(EnsureProfileWindowHandlerTest,
       GuestModeEnforcedPolicyReturnsProfileUnavailable) {
  ASSERT_NO_FATAL_FAILURE(InitProfileManager(/*defer_async_loading=*/true));
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_TRUE(local_state);
  local_state->SetBoolean(prefs::kBrowserGuestModeEnabled, true);
  local_state->SetBoolean(prefs::kBrowserGuestModeEnforced, true);
  {
    LocalActuationResponse response = RunHandle(MakeRequest("Profile 2"));
    ASSERT_EQ(response.result_case(),
              LocalActuationResponse::kEnsureProfileWindow);
    EXPECT_EQ(response.ensure_profile_window().outcome(),
              EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  }

  local_state->SetBoolean(prefs::kBrowserGuestModeEnforced, false);
  base::test::TestFuture<LocalActuationResponse> future;
  handler_->Handle(MakeRequest("Profile 2"), future.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  local_state->SetBoolean(prefs::kBrowserGuestModeEnforced, true);
  profile_manager_->UnblockAsyncLoading();
  LocalActuationResponse response = future.Take();
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       GuestModeSwitchReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  FakeTestBrowser browser(profile);
  EXPECT_CALL(browser.window(), Activate()).Times(0);

  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_TRUE(local_state);
  local_state->SetBoolean(prefs::kBrowserGuestModeEnabled, true);

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(switches::kGuest);

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_TRUE(opened_window_profiles_.empty());
}

TEST_F(EnsureProfileWindowHandlerTest,
       ConcurrentRequestsForUnloadedProfileOpenOnlyOneWindow) {
  ASSERT_TRUE(AddUnloadedProfileEntry("Profile 2"));
  std::unique_ptr<FakeTestBrowser> created_browser;
  int new_window_calls = 0;
  auto local_handler = EnsureProfileWindowHandler::CreateForTesting(
      base::BindLambdaForTesting([&](Profile* profile) {
        ++new_window_calls;
        created_browser = std::make_unique<FakeTestBrowser>(profile);
        EXPECT_CALL(created_browser->window(), Activate()).Times(1);
        return true;
      }));

  base::test::TestFuture<LocalActuationResponse> future1;
  base::test::TestFuture<LocalActuationResponse> future2;
  local_handler->Handle(MakeRequest("Profile 2"), future1.GetCallback());
  local_handler->Handle(MakeRequest("Profile 2"), future2.GetCallback());

  LocalActuationResponse response1 = future1.Take();
  LocalActuationResponse response2 = future2.Take();
  ASSERT_EQ(response1.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response1.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  ASSERT_EQ(response2.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response2.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::WINDOW_READY);
  EXPECT_EQ(new_window_calls, 1);
}

TEST_F(EnsureProfileWindowHandlerTest,
       NewWindowFailureReturnsProfileUnavailable) {
  TestingProfile* profile =
      testing_profile_manager_->CreateTestingProfile("Default");
  ASSERT_TRUE(profile);
  open_window_succeeds_ = false;

  LocalActuationResponse response = RunHandle(MakeRequest("Default"));
  ASSERT_EQ(response.result_case(),
            LocalActuationResponse::kEnsureProfileWindow);
  EXPECT_EQ(response.ensure_profile_window().outcome(),
            EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
  EXPECT_THAT(opened_window_profiles_, testing::ElementsAre(profile));
}

}  // namespace
}  // namespace browser_actuator
