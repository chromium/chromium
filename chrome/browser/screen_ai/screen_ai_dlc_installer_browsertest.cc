// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <string_view>

#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/screen_ai/pref_names.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chromeos/ash/components/dbus/dlcservice/dlcservice.pb.h"
#include "chromeos/ash/components/dbus/dlcservice/dlcservice_client.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

namespace {

constexpr char kScreenAIDlcName[] = "screen-ai";

// Returns whether the Screen AI DLC is installed, according to the DLC service.
bool IsScreenAIDlcInstalled() {
  base::test::TestFuture<std::string_view, const dlcservice::DlcsWithContent&>
      future;
  ash::DlcserviceClient::Get()->GetExistingDlcs(future.GetCallback());
  return std::ranges::any_of(
      future.Get<1>().dlc_infos(),
      [](const auto& dlc_info) { return dlc_info.id() == kScreenAIDlcName; });
}

}  // namespace

// Tests that the Screen AI DLC is managed when a user session starts, without
// any feature asking for the library. The tests start with a signed-in user,
// so the session has already started when their body runs.
class ScreenAIDlcInstallerBrowserTest : public InProcessBrowserTest {
 protected:
  // InProcessBrowserTest:
  void SetUpInProcessBrowserTestFixture() override {
    InProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    // The tests use a fake DLC service and never run the library. The DLC is
    // not installed on a device that cannot run the library, so make the
    // result the same on every host.
    ScreenAIInstallState::SetDeviceCompatibleForTesting(true);
  }

  void TearDownInProcessBrowserTestFixture() override {
    ScreenAIInstallState::ResetDeviceCompatibilityForTesting();
    InProcessBrowserTest::TearDownInProcessBrowserTestFixture();
  }
};

IN_PROC_BROWSER_TEST_F(ScreenAIDlcInstallerBrowserTest,
                       DlcNotInstalledWhenLibraryNotUsed) {
  ASSERT_TRUE(g_browser_process->local_state()
                  ->GetTime(prefs::kScreenAILastUsedTimePrefName)
                  .is_null());
  EXPECT_FALSE(IsScreenAIDlcInstalled());
}

// Normally the local state has no last used time when the first session
// starts. Here it says that the library was used just before the browser
// started.
class ScreenAIDlcInstallerLibraryUsedBrowserTest
    : public ScreenAIDlcInstallerBrowserTest {
 protected:
  // ScreenAIDlcInstallerBrowserTest:
  void SetUpLocalStatePrefService(PrefService* local_state) override {
    ScreenAIDlcInstallerBrowserTest::SetUpLocalStatePrefService(local_state);
    local_state->SetTime(prefs::kScreenAILastUsedTimePrefName,
                         base::Time::Now());
  }
};

IN_PROC_BROWSER_TEST_F(ScreenAIDlcInstallerLibraryUsedBrowserTest,
                       DlcInstalledWhenLibraryUsedRecently) {
  EXPECT_TRUE(IsScreenAIDlcInstalled());
}

}  // namespace screen_ai
