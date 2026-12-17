// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/ash_test_helper.h"

#include "ash/constants/ash_pref_names.h"
#include "ash/public/cpp/ash_prefs.h"
#include "ash/public/cpp/session/session_types.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "components/account_id/account_id.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_names.h"
#include "components/user_manager/user_type.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/views/widget/widget.h"

namespace ash {

namespace {

std::unique_ptr<TestingPrefServiceSimple> CreateLocalState() {
  auto local_state = std::make_unique<TestingPrefServiceSimple>();
  RegisterLocalStatePrefs(local_state->registry(), /*for_test=*/true);
  return local_state;
}

// Expects that `account_id` is the active user consistently in UserManager,
// SessionManager and ash's SessionController, and the session is active.
void ExpectActiveUser(const AccountId& account_id) {
  EXPECT_TRUE(user_manager::UserManager::Get()->IsUserLoggedIn());

  auto* session_manager = session_manager::SessionManager::Get();
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            session_manager->session_state());
  const session_manager::Session* session = session_manager->GetActiveSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(account_id, session->account_id());

  auto* session_controller = Shell::Get()->session_controller();
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            session_controller->GetSessionState());
  EXPECT_EQ(account_id, session_controller->GetActiveAccountId());
}

}  // namespace

// Tests for AshTestHelper. Who will watch the watchers? And who will test
// the tests?
class AshTestHelperTest : public testing::Test {
 public:
  AshTestHelperTest() = default;

  AshTestHelperTest(const AshTestHelperTest&) = delete;
  AshTestHelperTest& operator=(const AshTestHelperTest&) = delete;

  ~AshTestHelperTest() override = default;

  void SetUp() override {
    ash_test_helper_.SetUp({.users = AshTestHelper::InitParams::DefaultUsers(),
                            .local_state = local_state_.get()});
  }

  void TearDown() override { ash_test_helper_.TearDown(); }

  AshTestHelper* ash_test_helper() { return &ash_test_helper_; }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};

  std::unique_ptr<TestingPrefServiceSimple> local_state_ = CreateLocalState();
  AshTestHelper ash_test_helper_;
};

// Ensure that we have initialized enough of Ash to create and show a window.
TEST_F(AshTestHelperTest, AshTestHelper) {
  // Check initial state.
  ASSERT_TRUE(Shell::HasInstance());
  EXPECT_TRUE(Shell::Get()->shell_delegate());
  EXPECT_TRUE(ash_test_helper()->GetContext());
  EXPECT_EQ(1, Shell::Get()->session_controller()->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            Shell::Get()->session_controller()->GetSessionState());

  // Enough state is initialized to create a window.
  using views::Widget;
  std::unique_ptr<Widget> w1(new Widget);
  Widget::InitParams params(Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET);
  params.context = ash_test_helper()->GetContext();
  w1->Init(std::move(params));
  w1->Show();
  EXPECT_TRUE(w1->IsActive());
  EXPECT_TRUE(w1->IsVisible());
}

TEST(AshTestHelperInitParamsTest, EmptyUsers) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  // No user is logged in by default.
  ash_test_helper.SetUp({.local_state = local_state.get()});

  EXPECT_EQ(0, Shell::Get()->session_controller()->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::LOGIN_PRIMARY,
            Shell::Get()->session_controller()->GetSessionState());

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, DefaultUsers) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  ash_test_helper.SetUp({.users = AshTestHelper::InitParams::DefaultUsers(),
                         .local_state = local_state.get()});

  EXPECT_EQ(1, Shell::Get()->session_controller()->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            Shell::Get()->session_controller()->GetSessionState());

  // The default user is logged in also to UserManager and SessionManager.
  const AccountId default_account_id =
      *AshTestHelper::InitParams::DefaultUsers()[0].account_id;
  EXPECT_FALSE(default_account_id.GetGaiaId().empty());
  ExpectActiveUser(default_account_id);

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, LegacyLogin) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  ash_test_helper.SetUp({.users = AshTestHelper::InitParams::DefaultUsers(),
                         .use_legacy_login = true,
                         .local_state = local_state.get()});

  // The default user is logged in only to ash's SessionController.
  auto* session_controller = Shell::Get()->session_controller();
  EXPECT_EQ(1, session_controller->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            session_controller->GetSessionState());
  auto* user_manager = user_manager::UserManager::Get();
  EXPECT_FALSE(user_manager->IsUserLoggedIn());
  EXPECT_TRUE(session_manager::SessionManager::Get()->sessions().empty());
  EXPECT_FALSE(user_manager->FindUser(
      *AshTestHelper::InitParams::DefaultUsers()[0].account_id));

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, MultipleUsers) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  const AccountId kUser1 = AccountId::FromUserEmailGaiaId(
      "user1@example.com", GaiaId("fake-gaia-id-1"));
  const AccountId kUser2 = AccountId::FromUserEmailGaiaId(
      "user2@example.com", GaiaId("fake-gaia-id-2"));

  AshTestHelper::InitParams init_params;
  init_params.users.push_back({.account_id = kUser1});
  init_params.users.push_back({.account_id = kUser2});
  init_params.local_state = local_state.get();
  ash_test_helper.SetUp(std::move(init_params));

  auto* session_controller = Shell::Get()->session_controller();
  EXPECT_EQ(2, session_controller->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            session_controller->GetSessionState());
  ASSERT_TRUE(session_controller->GetPrimaryUserSession());
  EXPECT_EQ(kUser1,
            session_controller->GetPrimaryUserSession()->user_info.account_id);
  EXPECT_EQ(kUser2, session_controller->GetActiveAccountId());

  auto* session_manager = session_manager::SessionManager::Get();
  ASSERT_EQ(2u, session_manager->sessions().size());
  ASSERT_TRUE(session_manager->GetPrimarySession());
  EXPECT_EQ(kUser1, session_manager->GetPrimarySession()->account_id());
  ExpectActiveUser(kUser2);

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, InitialLogin) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  const AccountId kUser1 = AccountId::FromUserEmailGaiaId(
      "user1@example.com", GaiaId("fake-gaia-id-1"));
  const AccountId kUser2 = AccountId::FromUserEmailGaiaId(
      "user2@example.com", GaiaId("fake-gaia-id-2"));

  AshTestHelper::InitParams init_params;
  init_params.users.push_back({.account_id = kUser1});
  init_params.users.push_back({.account_id = kUser2, .initial_login = false});
  init_params.local_state = local_state.get();
  ash_test_helper.SetUp(std::move(init_params));

  // Only the user with `initial_login == true` is logged in.
  auto* session_controller = Shell::Get()->session_controller();
  EXPECT_EQ(1, session_controller->NumberOfLoggedInUsers());
  EXPECT_EQ(session_manager::SessionState::ACTIVE,
            session_controller->GetSessionState());
  EXPECT_EQ(kUser1, session_controller->GetActiveAccountId());
  ExpectActiveUser(kUser1);

  // The other user is registered, so can be logged in later.
  ash_test_helper.LogIn(kUser2);
  EXPECT_EQ(2, session_controller->NumberOfLoggedInUsers());
  ExpectActiveUser(kUser2);

  ash_test_helper.TearDown();
}

TEST(AshTestHelperLogInTest, LoginInfo) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  const AccountId kUser = AccountId::FromUserEmailGaiaId(
      "user@example.com", GaiaId("fake-gaia-id"));

  AshTestHelper::InitParams init_params;
  init_params.users.push_back({
      .account_id = kUser,
      .display_email = "User@example.com",
      .init_pref_service_value =
          base::DictValue().Set(prefs::kAccessibilityLargeCursorEnabled, true),
      .given_name = "Given",
      .is_account_managed = true,
      .initial_login = false,
  });
  init_params.local_state = local_state.get();
  ash_test_helper.SetUp(std::move(init_params));

  auto* session_controller = Shell::Get()->session_controller();
  auto* user_manager = user_manager::UserManager::Get();
  EXPECT_EQ(0, session_controller->NumberOfLoggedInUsers());
  EXPECT_FALSE(user_manager->IsUserLoggedIn());

  ash_test_helper.LogIn(kUser);
  ExpectActiveUser(kUser);
  EXPECT_FALSE(user_manager->IsCurrentUserNew());

  const UserSession* session = session_controller->GetPrimaryUserSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(user_manager::UserType::kRegular, session->user_info.type);
  EXPECT_EQ("User@example.com", session->user_info.display_email);
  EXPECT_EQ("Given", session->user_info.given_name);
  EXPECT_TRUE(session->user_info.is_managed);
  EXPECT_TRUE(session->user_info.has_gaia_account);
  EXPECT_FALSE(session->user_info.is_new_profile);
  EXPECT_TRUE(session_controller->CanLockScreen());

  PrefService* prefs = session_controller->GetUserPrefServiceForUser(kUser);
  ASSERT_TRUE(prefs);
  EXPECT_TRUE(prefs->GetBoolean(prefs::kAccessibilityLargeCursorEnabled));

  ash_test_helper.TearDown();
}

TEST(AshTestHelperLogInTest, UserRegisteredDirectly) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;
  ash_test_helper.SetUp({.local_state = local_state.get()});

  const AccountId kUser = AccountId::FromUserEmailGaiaId(
      "child@example.com", GaiaId("fake-gaia-id"));
  ASSERT_TRUE(
      ash_test_helper.user_session_test_environment().AddChildUser(kUser));

  ash_test_helper.LogIn(kUser);
  ExpectActiveUser(kUser);

  // The user type is taken from UserManager.
  const UserSession* session =
      Shell::Get()->session_controller()->GetPrimaryUserSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(user_manager::UserType::kChild, session->user_info.type);

  ash_test_helper.TearDown();
}

TEST(AshTestHelperLogInTest, Guest) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;
  ash_test_helper.SetUp({.local_state = local_state.get()});

  // Guest user can log in without registration.
  ash_test_helper.LogIn(user_manager::GuestAccountId());
  ExpectActiveUser(user_manager::GuestAccountId());
  EXPECT_TRUE(user_manager::UserManager::Get()->IsLoggedInAsGuest());

  auto* session_controller = Shell::Get()->session_controller();
  const UserSession* session = session_controller->GetPrimaryUserSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(user_manager::UserType::kGuest, session->user_info.type);
  EXPECT_FALSE(session_controller->CanLockScreen());

  ash_test_helper.TearDown();
}

TEST(AshTestHelperLogInTest, AddNewUserThenLogIn) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;
  ash_test_helper.SetUp({.local_state = local_state.get()});

  const AccountId kUser =
      AccountId::FromUserEmailGaiaId("new@example.com", GaiaId("fake-gaia-id"));
  auto* user_manager = user_manager::UserManager::Get();
  ASSERT_FALSE(user_manager->FindUser(kUser));

  ash_test_helper.AddNewUserThenLogIn({.account_id = kUser});
  ExpectActiveUser(kUser);
  EXPECT_TRUE(user_manager->FindUser(kUser));
  EXPECT_TRUE(user_manager->IsCurrentUserNew());

  const UserSession* session =
      Shell::Get()->session_controller()->GetPrimaryUserSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(user_manager::UserType::kRegular, session->user_info.type);
  EXPECT_TRUE(session->user_info.is_new_profile);

  ash_test_helper.TearDown();
}

TEST(AshTestHelperLogInTest, AddNewUserThenLogInWithLoginInfo) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;
  ash_test_helper.SetUp({.local_state = local_state.get()});

  const AccountId kUser = AccountId::FromUserEmailGaiaId(
      "child@example.com", GaiaId("fake-gaia-id"));
  ash_test_helper.AddNewUserThenLogIn({
      .account_id = kUser,
      .display_email = "Child@example.com",
      .user_type = user_manager::UserType::kChild,
      .init_pref_service_value =
          base::DictValue().Set(prefs::kAccessibilityLargeCursorEnabled, true),
      .given_name = "Given",
      .is_account_managed = true,
  });
  ExpectActiveUser(kUser);
  EXPECT_TRUE(user_manager::UserManager::Get()->IsCurrentUserNew());

  auto* session_controller = Shell::Get()->session_controller();
  const UserSession* session = session_controller->GetPrimaryUserSession();
  ASSERT_TRUE(session);
  EXPECT_EQ(user_manager::UserType::kChild, session->user_info.type);
  EXPECT_EQ("Child@example.com", session->user_info.display_email);
  EXPECT_EQ("Given", session->user_info.given_name);
  EXPECT_TRUE(session->user_info.is_managed);
  EXPECT_TRUE(session->user_info.is_new_profile);

  PrefService* prefs = session_controller->GetUserPrefServiceForUser(kUser);
  ASSERT_TRUE(prefs);
  EXPECT_TRUE(prefs->GetBoolean(prefs::kAccessibilityLargeCursorEnabled));

  ash_test_helper.TearDown();
}

}  // namespace ash
