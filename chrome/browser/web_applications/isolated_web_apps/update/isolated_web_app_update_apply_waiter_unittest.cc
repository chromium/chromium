// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_apply_waiter.h"

#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_app_ui_manager.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/web_package/signed_web_bundles/signed_web_bundle_id.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#include "content/public/browser/isolated_web_apps_policy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace web_app {
namespace {

using ::testing::IsFalse;
using ::testing::IsNull;
using ::testing::IsTrue;
using ::testing::NotNull;
using ::testing::SizeIs;

using WaiterFuture =
    base::test::TestFuture<std::unique_ptr<ScopedKeepAlive>,
                           std::unique_ptr<ScopedProfileKeepAlive>>;

class IsolatedWebAppUpdateApplyWaiterTest : public WebAppTest {
 protected:
  size_t CountProfileKeepAlives(Profile* profile) {
    return profile_manager()
        .profile_manager()
        ->GetKeepAlivesByPath(profile->GetPath())
        .size();
  }

  FakeWebAppUiManager& ui_manager() {
    return static_cast<FakeWebAppUiManager&>(fake_provider().GetUiManager());
  }

  webapps::AppId InstallSubApp(std::string_view path) {
    auto sub_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(
        url_info_.origin().GetURL().Resolve(path));
    sub_app_info->parent_app_id = url_info_.app_id();
    return test::InstallWebApp(profile(), std::move(sub_app_info));
  }

  // Closes the app's windows and lets the waiter's locked re-check run.
  void CloseWindows(const webapps::AppId& app_id) {
    ui_manager().SetNumWindowsForApp(app_id, 0);
    fake_provider().command_manager().AwaitAllCommandsCompleteForTesting();
  }

  IsolatedWebAppUrlInfo url_info_ =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(
          test::GetDefaultEd25519WebBundleId());
};

TEST_F(IsolatedWebAppUpdateApplyWaiterTest, AwaitsWindowsClosed) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  // There is one keep alive by default that waits for the first browser window
  // to open.
  EXPECT_EQ(CountProfileKeepAlives(profile()), 1ul);
  ui_manager().SetNumWindowsForApp(url_info_.app_id(), 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  EXPECT_EQ(CountProfileKeepAlives(profile()), 1ul);

  base::MockRepeatingCallback<void(webapps::AppId)> callback;
  EXPECT_CALL(callback, Run(url_info_.app_id())).WillOnce([&]() {
    ui_manager().SetNumWindowsForApp(url_info_.app_id(), 0);
  });
  ui_manager().SetOnNotifyOnAllAppWindowsClosedCallback(callback.Get());

  base::test::TestFuture<std::unique_ptr<ScopedKeepAlive>,
                         std::unique_ptr<ScopedProfileKeepAlive>>
      future;
  waiter.Wait(profile(), future.GetCallback());
  EXPECT_EQ(CountProfileKeepAlives(profile()), 2ul);
  EXPECT_FALSE(future.IsReady());
  auto [keep_alive, profile_keep_alive] = future.Take();
  EXPECT_NE(keep_alive, nullptr);
  EXPECT_NE(profile_keep_alive, nullptr);

  EXPECT_EQ(CountProfileKeepAlives(profile()), 2ul);
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest,
       SynchronouslyCallsCallbackWhenWindowsAlreadyClosed) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());

  ui_manager().SetNumWindowsForApp(url_info_.app_id(), 0);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());

  base::MockRepeatingCallback<void(webapps::AppId)> callback;
  EXPECT_CALL(callback, Run(url_info_.app_id())).Times(0);
  ui_manager().SetOnNotifyOnAllAppWindowsClosedCallback(callback.Get());

  base::test::TestFuture<std::unique_ptr<ScopedKeepAlive>,
                         std::unique_ptr<ScopedProfileKeepAlive>>
      future;
  waiter.Wait(profile(), future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  auto [keep_alive, profile_keep_alive] = future.Take();
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest, AwaitsOnlyOpenSubAppWindowClosed) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  webapps::AppId sub_app_id = InstallSubApp("/sub-app");
  ui_manager().SetNumWindowsForApp(sub_app_id, 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  WaiterFuture future;
  waiter.Wait(profile(), future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_THAT(waiter.AsDebugValue(),
              base::test::DictionaryHasValue("awaited_app_id",
                                             base::Value(sub_app_id)));
  CloseWindows(sub_app_id);
  EXPECT_TRUE(future.IsReady());
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest,
       AwaitsSubAppWindowOpenedWhileWaiting) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  webapps::AppId sub_app_id = InstallSubApp("/sub-app");
  ui_manager().SetNumWindowsForApp(url_info_.app_id(), 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  WaiterFuture future;
  waiter.Wait(profile(), future.GetCallback());

  ui_manager().SetNumWindowsForApp(sub_app_id, 1);
  CloseWindows(url_info_.app_id());
  EXPECT_FALSE(future.IsReady());
  CloseWindows(sub_app_id);
  EXPECT_TRUE(future.IsReady());
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest,
       AwaitsSecondSubAppAfterFirstCloses) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  webapps::AppId sub_app_1 = InstallSubApp("/sub-app-1");
  webapps::AppId sub_app_2 = InstallSubApp("/sub-app-2");
  ui_manager().SetNumWindowsForApp(sub_app_1, 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  WaiterFuture future;
  waiter.Wait(profile(), future.GetCallback());

  // The waiter watches `sub_app_1`, the only open app. After it closes, the
  // re-check must find `sub_app_2`.
  ui_manager().SetNumWindowsForApp(sub_app_2, 1);
  CloseWindows(sub_app_1);
  EXPECT_FALSE(future.IsReady());
  CloseWindows(sub_app_2);
  EXPECT_TRUE(future.IsReady());
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest, AwaitsSubAppBeingUninstalled) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  webapps::AppId sub_app_id = InstallSubApp("/sub-app");
  {
    ScopedRegistryUpdate update =
        fake_provider().sync_bridge_unsafe().BeginUpdate();
    update->UpdateApp(sub_app_id)->SetIsUninstalling(true);
  }
  ui_manager().SetNumWindowsForApp(sub_app_id, 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  WaiterFuture future;
  waiter.Wait(profile(), future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  CloseWindows(sub_app_id);
  EXPECT_TRUE(future.IsReady());
}

TEST_F(IsolatedWebAppUpdateApplyWaiterTest, IgnoresUnrelatedAppWindows) {
  test::AwaitStartWebAppProviderAndSubsystems(profile());
  webapps::AppId unrelated_app_id = test::InstallWebApp(
      profile(), WebAppInstallInfo::CreateWithStartUrlForTesting(
                     GURL("https://unrelated.example/")));
  ui_manager().SetNumWindowsForApp(unrelated_app_id, 1);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, fake_provider());
  WaiterFuture future;
  waiter.Wait(profile(), future.GetCallback());

  EXPECT_TRUE(future.IsReady());
}

// Other platforms do not have a `WebAppProvider` in guest sessions.
#if BUILDFLAG(IS_CHROMEOS)
TEST_F(IsolatedWebAppUpdateApplyWaiterTest,
       NoProfileKeepAliveWhenOffTheRecord) {
  // In ChromeOS guest sessions, the profile is both a guest profile and off the
  // record.
  Profile* profile = profile_manager().CreateGuestProfile();
  ASSERT_THAT(profile->GetAllOffTheRecordProfiles(), SizeIs(1));
  profile = profile->GetAllOffTheRecordProfiles()[0];

  EXPECT_THAT(profile->IsGuestSession(), IsTrue());
  EXPECT_THAT(profile->IsOffTheRecord(), IsTrue());
  EXPECT_THAT(AreWebAppsEnabled(profile), IsTrue());
  EXPECT_THAT(content::AreIsolatedWebAppsEnabled(profile), IsFalse());

  auto* provider = FakeWebAppProvider::Get(profile);
  test::AwaitStartWebAppProviderAndSubsystems(profile);

  IsolatedWebAppUpdateApplyWaiter waiter(url_info_, *provider);
  base::test::TestFuture<std::unique_ptr<ScopedKeepAlive>,
                         std::unique_ptr<ScopedProfileKeepAlive>>
      future;
  waiter.Wait(profile, future.GetCallback());
  auto [keep_alive, profile_keep_alive] = future.Take();
  EXPECT_THAT(keep_alive, NotNull());
  EXPECT_THAT(profile_keep_alive, IsNull());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace web_app
