// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/loader/fetch_keepalive_process_manager.h"

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "ui/gfx/win/singleton_hwnd.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

class FetchKeepAliveProcessManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test_profile");
    ASSERT_FALSE(IsKeepAliveRegistered());
  }

  void TearDown() override {
    chrome::OnClosingAllBrowsers(false);
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !IsKeepAliveRegistered(); }));
  }

  void FlushUIThread() {
    base::RunLoop run_loop;
    content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                                 run_loop.QuitClosure());
    run_loop.Run();
  }

  bool IsKeepAliveRegistered() const {
    return KeepAliveRegistry::GetInstance()->IsOriginRegistered(
        KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST);
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
};

TEST_F(FetchKeepAliveProcessManagerTest, ReleasesKeepAliveAsynchronously) {
  FetchKeepAliveProcessManager manager;
  base::ScopedClosureRunner token = manager.AcquireHoldForRequest(*profile_);
  EXPECT_TRUE(IsKeepAliveRegistered());

  token.RunAndReset();
  EXPECT_TRUE(IsKeepAliveRegistered());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !IsKeepAliveRegistered(); }));
}

TEST_F(FetchKeepAliveProcessManagerTest,
       ReacquireBeforeAsyncReleaseRunsKeepsHoldRegistered) {
  FetchKeepAliveProcessManager manager;
  base::ScopedClosureRunner first_token =
      manager.AcquireHoldForRequest(*profile_);
  EXPECT_TRUE(IsKeepAliveRegistered());

  first_token.RunAndReset();
  EXPECT_TRUE(IsKeepAliveRegistered());

  base::ScopedClosureRunner second_token =
      manager.AcquireHoldForRequest(*profile_);
  FlushUIThread();
  EXPECT_TRUE(IsKeepAliveRegistered());

  second_token.RunAndReset();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !IsKeepAliveRegistered(); }));
}

TEST_F(FetchKeepAliveProcessManagerTest,
       ClosingAllBrowsersReleasesKeepAliveAsynchronously) {
  FetchKeepAliveProcessManager manager;
  base::ScopedClosureRunner token = manager.AcquireHoldForRequest(*profile_);
  EXPECT_TRUE(IsKeepAliveRegistered());

  chrome::OnClosingAllBrowsers(true);
  EXPECT_TRUE(IsKeepAliveRegistered());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !IsKeepAliveRegistered(); }));
}

#if BUILDFLAG(IS_WIN)
TEST_F(FetchKeepAliveProcessManagerTest,
       WindowsEndSessionTriggersShutdownOnlyWhileActive) {
  FetchKeepAliveProcessManager manager;
  int session_ending_calls = 0;
  manager.SetSessionEndingCallbackForTesting(
      base::BindLambdaForTesting([&]() { ++session_ending_calls; }));

  base::ScopedClosureRunner token = manager.AcquireHoldForRequest(*profile_);
  HWND singleton_hwnd = gfx::SingletonHwnd::GetInstance()->hwnd();
  ASSERT_TRUE(singleton_hwnd);

  ::SendMessage(singleton_hwnd, WM_ENDSESSION, FALSE, 0);
  EXPECT_EQ(session_ending_calls, 0);

  ::SendMessage(singleton_hwnd, WM_ENDSESSION, TRUE, 0);
  EXPECT_EQ(session_ending_calls, 1);

  token.RunAndReset();
  ::SendMessage(singleton_hwnd, WM_ENDSESSION, TRUE, 0);
  EXPECT_EQ(session_ending_calls, 2);

  FlushUIThread();
  EXPECT_FALSE(IsKeepAliveRegistered());
  ::SendMessage(singleton_hwnd, WM_ENDSESSION, TRUE, 0);
  EXPECT_EQ(session_ending_calls, 2);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace
