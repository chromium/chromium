// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/test/bind.h"
#include "base/values.h"
#include "chrome/browser/about_flags.h"
#include "chrome/browser/ash/login/session/user_session_manager_test_api.h"
#include "chrome/browser/ash/login/test/guest_session_mixin.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/login/test/session_manager_state_waiter.h"
#include "chrome/browser/ash/settings/about_flags.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/browser/ui/webui/flags/flags_ui_handler.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "chromeos/ash/components/dbus/cryptohome/rpc.pb.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/login/auth/public/user_context.h"
#include "components/account_id/account_id.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user_manager.h"
#include "components/webui/flags/feature_entry_macros.h"
#include "components/webui/flags/flags_state.h"
#include "components/webui/flags/pref_service_flags_storage.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_web_ui.h"

namespace ash {

namespace {

class TestFlagsUIHandler : public FlagsUIHandler {
 public:
  using FlagsUIHandler::set_web_ui;
};

}  // namespace

// Checks whether per-user feature flags get correctly applied at session start
// by restarting the browser.
class UserFlagsLoginTest : public MixinBasedInProcessBrowserTest {
 public:
  UserFlagsLoginTest()
      : scoped_feature_entries_({
            {"feature-1", "name-1", "description-1", flags_ui::kOsCrOS,
             SINGLE_VALUE_TYPE("switch-1")},
            {"feature-2", "name-2", "description-2", flags_ui::kOsCrOS,
             ORIGIN_LIST_VALUE_TYPE("switch-2", "")},
        }) {
    set_exit_when_last_browser_closes(false);
    login_manager_.set_session_restore_enabled();
    login_manager_.AppendRegularUsers(2);
  }
  ~UserFlagsLoginTest() override = default;

  // MixinBasedInProcessBrowserTest:
  void SetUpOnMainThread() override {
    FakeSessionManagerClient::Get()->set_supports_browser_restart(true);
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();
  }

 protected:
  ::about_flags::testing::ScopedFeatureEntries scoped_feature_entries_;
  LoginManagerMixin login_manager_{&mixin_host_, {}};
};

// Start a session and set up flag configuration.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest, PRE_PRE_RestartToApplyFlags) {
  auto context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[0]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));

  flags_ui::PrefServiceFlagsStorage flags_storage(
      ProfileManager::GetActiveUserProfile()->GetPrefs());
  flags_storage.SetFlags({"feature-1", "feature-2"});
  flags_storage.SetOriginListFlag("feature-2", "http://example.com");
  flags_storage.CommitPendingWrites();

  // Mark the session as stopped so PRE_RestartToApplyFlags starts at the login
  // screen.
  FakeSessionManagerClient::Get()->StopSession(
      login_manager::SessionStopReason::BROWSER_SHUTDOWN);
}

// Triggers a login. A restart should be performed to apply flags.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest, PRE_RestartToApplyFlags) {
  bool restart_requested = false;
  SessionStateWaiter waiter;
  test::UserSessionManagerTestApi session_manager_test_api(
      UserSessionManager::GetInstance());
  session_manager_test_api.SetAttemptRestartClosureInTests(
      base::BindLambdaForTesting([&]() {
        // Signal |waiter| to exit its RunLoop.
        waiter.OnUserSessionStarted(true);
        restart_requested = true;
      }));
  login_manager_.set_should_wait_for_profile(false);
  login_manager_.LoginWithDefaultContext(login_manager_.users()[0]);
  waiter.Wait();
  EXPECT_TRUE(restart_requested);
}

// Verifies that the flag configuration gets applied after restart.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest, RestartToApplyFlags) {
  login_manager_.WaitForActiveSession();

  EXPECT_TRUE(base::CommandLine::ForCurrentProcess()->HasSwitch("switch-1"));
  EXPECT_EQ(
      "http://example.com",
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("switch-2"));
}

// Verifies that flags of a secondary user is not applied.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest, FlagsNotAppliedForSecondary) {
  // Signs in the primary user.
  auto context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[0]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));
  const session_manager::Session* primary_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(primary_session);
  const AccountId primary_account_id = primary_session->account_id();

  // Adds a secondary user.
  UserAddingScreen::Get()->Start();
  context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[1]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));

  // Current active user should be the secondary user, which is different from
  // the primary user.
  const session_manager::Session* secondary_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(secondary_session);
  const AccountId secondary_account_id = secondary_session->account_id();
  ASSERT_NE(primary_account_id, secondary_account_id);

  // Sets the flags for the secondary user.
  PrefService* secondary_user_prefs =
      ProfileManager::GetActiveUserProfile()->GetPrefs();
  flags_ui::PrefServiceFlagsStorage flags_storage(secondary_user_prefs);
  flags_storage.SetFlags({"feature-1", "feature-2"});
  flags_storage.SetOriginListFlag("feature-2", "http://example.com");
  flags_storage.CommitPendingWrites();

  // Update flags.
  about_flags::FeatureFlagsUpdate(flags_storage, secondary_user_prefs)
      .UpdateSessionManager();

  // Session manager client should not get flags for secondary user.
  EXPECT_FALSE(FakeSessionManagerClient::Get()->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(secondary_account_id),
      nullptr));
}

// Verifies that secondary user flags are not written to the primary user when
// the primary user's desktop is active.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest,
                       FlagsNotAppliedForSecondaryWhenPrimaryActive) {
  auto* session_manager = session_manager::SessionManager::Get();
  auto* session_manager_client = FakeSessionManagerClient::Get();

  auto context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[0]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));
  const session_manager::Session* primary_session =
      session_manager->GetPrimarySession();
  ASSERT_TRUE(primary_session);
  const AccountId primary_account_id = primary_session->account_id();
  PrefService* primary_user_prefs =
      ProfileManager::GetActiveUserProfile()->GetPrefs();

  UserAddingScreen::Get()->Start();
  context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[1]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));
  PrefService* secondary_user_prefs =
      ProfileManager::GetActiveUserProfile()->GetPrefs();
  ASSERT_NE(primary_user_prefs, secondary_user_prefs);

  // Switch back to the primary user so `GetActiveSession() ==
  // GetPrimarySession()`.
  user_manager::UserManager::Get()->SwitchActiveUser(primary_account_id);
  ASSERT_EQ(session_manager->GetActiveSession(),
            session_manager->GetPrimarySession());

  flags_ui::PrefServiceFlagsStorage secondary_flags_storage(
      secondary_user_prefs);
  secondary_flags_storage.SetFlags({"feature-1", "feature-2"});
  secondary_flags_storage.SetOriginListFlag("feature-2", "http://example.com");
  secondary_flags_storage.CommitPendingWrites();

  about_flags::FeatureFlagsUpdate(secondary_flags_storage, secondary_user_prefs)
      .UpdateSessionManager();

  // Primary user's flags in session manager must remain untouched.
  std::vector<std::string> primary_flags;
  EXPECT_FALSE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(primary_account_id),
      &primary_flags));

  // Primary user's own flags still apply as expected.
  flags_ui::PrefServiceFlagsStorage primary_flags_storage(primary_user_prefs);
  primary_flags_storage.SetFlags({"feature-1"});
  primary_flags_storage.CommitPendingWrites();

  about_flags::FeatureFlagsUpdate(primary_flags_storage, primary_user_prefs)
      .UpdateSessionManager();
  EXPECT_TRUE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(primary_account_id),
      &primary_flags));
  EXPECT_FALSE(primary_flags.empty());
}

// Verifies that `FlagsUIHandler::HandleRestartBrowser()` ignores requests from
// a secondary profile while still applying flags from a primary incognito tab.
IN_PROC_BROWSER_TEST_F(UserFlagsLoginTest,
                       HandleRestartBrowserForSecondaryAndPrimaryIncognito) {
  auto* session_manager = session_manager::SessionManager::Get();
  auto* session_manager_client = FakeSessionManagerClient::Get();
  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();

  auto context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[0]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));
  const session_manager::Session* primary_session =
      session_manager->GetPrimarySession();
  ASSERT_TRUE(primary_session);
  const AccountId primary_account_id = primary_session->account_id();
  Profile* primary_profile = ProfileManager::GetActiveUserProfile();

  UserAddingScreen::Get()->Start();
  context =
      LoginManagerMixin::CreateDefaultUserContext(login_manager_.users()[1]);
  ASSERT_TRUE(login_manager_.LoginAndWaitForActiveSession(context));
  const session_manager::Session* secondary_session =
      session_manager->GetActiveSession();
  ASSERT_TRUE(secondary_session);
  const AccountId secondary_account_id = secondary_session->account_id();
  Profile* secondary_profile = ProfileManager::GetActiveUserProfile();
  ASSERT_NE(primary_profile, secondary_profile);

  // Switch back to the primary user so `GetActiveSession() ==
  // GetPrimarySession()`.
  user_manager::UserManager::Get()->SwitchActiveUser(primary_account_id);
  ASSERT_EQ(session_manager->GetActiveSession(),
            session_manager->GetPrimarySession());

  // A secondary profile's restart request neither writes flags nor restarts.
  {
    auto secondary_storage =
        std::make_unique<flags_ui::PrefServiceFlagsStorage>(
            secondary_profile->GetPrefs());
    secondary_storage->SetFlags({"feature-1"});
    secondary_storage->CommitPendingWrites();

    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(secondary_profile));
    content::TestWebUI web_ui;
    web_ui.set_web_contents(web_contents.get());

    TestFlagsUIHandler handler;
    handler.Init(std::move(secondary_storage),
                 flags_ui::FlagAccess::kGeneralAccessFlagsOnly);
    handler.set_web_ui(&web_ui);
    handler.HandleRestartBrowser(base::ListValue());
  }

  EXPECT_FALSE(keep_alive_registry->IsRestarting());
  std::vector<std::string> primary_flags;
  EXPECT_FALSE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(primary_account_id),
      &primary_flags));
  std::vector<std::string> secondary_flags;
  EXPECT_FALSE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(secondary_account_id),
      &secondary_flags));

  // A primary user's OTR profile still writes flags via the original profile's
  // prefs and initiates restart. Run this last because `AttemptRestart()`
  // posts browser shutdown.
  Profile* primary_otr_profile =
      primary_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(primary_otr_profile->IsOffTheRecord());
  ASSERT_NE(primary_otr_profile->GetPrefs(), primary_profile->GetPrefs());
  {
    auto primary_storage = std::make_unique<flags_ui::PrefServiceFlagsStorage>(
        primary_profile->GetPrefs());
    primary_storage->SetFlags({"feature-1"});
    primary_storage->CommitPendingWrites();

    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(primary_otr_profile));
    content::TestWebUI web_ui;
    web_ui.set_web_contents(web_contents.get());

    TestFlagsUIHandler handler;
    handler.Init(std::move(primary_storage),
                 flags_ui::FlagAccess::kOwnerAccessToFlags);
    handler.set_web_ui(&web_ui);
    handler.HandleRestartBrowser(base::ListValue());
  }

  EXPECT_TRUE(keep_alive_registry->IsRestarting());
  EXPECT_TRUE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(primary_account_id),
      &primary_flags));
  EXPECT_FALSE(primary_flags.empty());
}

// Verifies that Guest sessions still apply flags and restart through
// `FlagsUIHandler` even though `UserManager` registers the OTR `PrefService`
// while `FlagsUIHandler` passes the original profile's prefs.
class UserFlagsGuestLoginTest : public MixinBasedInProcessBrowserTest {
 public:
  UserFlagsGuestLoginTest()
      : scoped_feature_entries_({
            {"feature-1", "name-1", "description-1", flags_ui::kOsCrOS,
             SINGLE_VALUE_TYPE("switch-1")},
        }) {
    set_exit_when_last_browser_closes(false);
  }
  ~UserFlagsGuestLoginTest() override = default;

  // MixinBasedInProcessBrowserTest:
  void SetUpOnMainThread() override {
    FakeSessionManagerClient::Get()->set_supports_browser_restart(true);
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();
  }

 protected:
  ::about_flags::testing::ScopedFeatureEntries scoped_feature_entries_;
  GuestSessionMixin guest_session_{&mixin_host_};
};

IN_PROC_BROWSER_TEST_F(UserFlagsGuestLoginTest, GuestRestartAppliesFlags) {
  auto* session_manager = session_manager::SessionManager::Get();
  auto* session_manager_client = FakeSessionManagerClient::Get();
  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();

  const session_manager::Session* primary_session =
      session_manager->GetPrimarySession();
  ASSERT_TRUE(primary_session);
  const AccountId guest_account_id = primary_session->account_id();

  Profile* guest_profile = ProfileManager::GetActiveUserProfile();
  Profile* original_profile = guest_profile->GetOriginalProfile();
  ASSERT_TRUE(guest_profile->IsGuestSession());
  ASSERT_TRUE(guest_profile->IsOffTheRecord());
  ASSERT_NE(guest_profile->GetPrefs(), original_profile->GetPrefs());

  {
    auto guest_storage = std::make_unique<flags_ui::PrefServiceFlagsStorage>(
        original_profile->GetPrefs());
    guest_storage->SetFlags({"feature-1"});
    guest_storage->CommitPendingWrites();

    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(guest_profile));
    content::TestWebUI web_ui;
    web_ui.set_web_contents(web_contents.get());

    TestFlagsUIHandler handler;
    handler.Init(std::move(guest_storage),
                 flags_ui::FlagAccess::kGeneralAccessFlagsOnly);
    handler.set_web_ui(&web_ui);
    handler.HandleRestartBrowser(base::ListValue());
  }

  EXPECT_TRUE(keep_alive_registry->IsRestarting());
  std::vector<std::string> guest_flags;
  EXPECT_TRUE(session_manager_client->GetFlagsForUser(
      cryptohome::CreateAccountIdentifierFromAccountId(guest_account_id),
      &guest_flags));
  EXPECT_FALSE(guest_flags.empty());
}

}  // namespace ash
