// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/ash_test_helper.h"

#include "ash/public/cpp/ash_prefs.h"
#include "ash/session/session_controller_impl.h"
#include "ash/shell.h"
#include "base/test/task_environment.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/session_manager_types.h"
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

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, MultipleUsers) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  const AccountId kUser1 = AccountId::FromUserEmail("user1@example.com");
  const AccountId kUser2 = AccountId::FromUserEmail("user2@example.com");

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

  ash_test_helper.TearDown();
}

TEST(AshTestHelperInitParamsTest, InitialLogin) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::MainThreadType::UI};
  auto local_state = CreateLocalState();
  AshTestHelper ash_test_helper;

  const AccountId kUser1 = AccountId::FromUserEmail("user1@example.com");
  const AccountId kUser2 = AccountId::FromUserEmail("user2@example.com");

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

  ash_test_helper.TearDown();
}

}  // namespace ash
