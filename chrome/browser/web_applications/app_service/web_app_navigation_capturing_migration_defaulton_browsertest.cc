// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/apps/app_service/app_registry_cache_waiter.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/intent_helper/preferred_apps_test_util.h"
#include "chrome/browser/apps/link_capturing/chromeos_link_capturing_user_choice.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/app_service/web_app_publisher_helper.h"
#include "chrome/browser/web_applications/link_capturing_features.h"
#include "chrome/browser/web_applications/model/migration_behavior.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_provider_factory.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_types.h"
#include "components/services/app_service/public/cpp/intent_filter.h"
#include "components/services/app_service/public/cpp/intent_filter_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace web_app {

using apps_util::PreferredAppsListReadyWaiter;

namespace {

webapps::AppId FindAppIdByPath(WebAppProvider& provider,
                               std::string_view path) {
  for (const WebApp& app : provider.registrar_unsafe().GetApps()) {
    if (app.start_url().path() == path) {
      return app.app_id();
    }
  }
  ADD_FAILURE() << "App not found for path: " << path;
  return "";
}

// The migration runs from a posted task, so wait for its result.
[[nodiscard]] bool WaitForMigrationState(Profile* profile,
                                         MigrationState state) {
  return base::test::RunUntil([&]() {
    return static_cast<MigrationState>(profile->GetPrefs()->GetInteger(
               prefs::kLastNavigationCapturingMigrationState)) == state;
  });
}

void WaitForPreferredAppsList(Profile* profile) {
  PreferredAppsListReadyWaiter(
      apps::AppServiceProxyFactory::GetForProfile(profile)->PreferredAppsList())
      .Wait();
}

}  // namespace

// Verifies the automated startup migration routine for PWA navigation capturing
// user preferences across two successive browser sessions:
// 1. `PRE_*`: Establishes a pre-migration baseline state
//    (`MigrationState::kDefaultOff`). Installs test applications and leaves
//    only App B preferred by the user.
// 2. Main test: Restarts the browser. Startup migration transitions from
//    `kDefaultOff` to `kDefaultOn`, keeping App B preferred and migrating App A
//    and App C to preferred.
using WebAppNavigationCapturingMigrationSuccessTest = WebAppBrowserTestBase;

IN_PROC_BROWSER_TEST_F(WebAppNavigationCapturingMigrationSuccessTest,
                       PRE_MigrationOnStartup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  // Install App A (standard web app, no client mode).
  const GURL url_a =
      embedded_test_server()->GetURL("/web_apps/site_d/basic.html");
  webapps::AppId app_a = InstallWebAppFromManifest(browser(), url_a);
  apps::AppReadinessWaiter(profile(), app_a).Await();

  // Install App B (standard web app, no client mode).
  const GURL url_b =
      embedded_test_server()->GetURL("/web_apps/standalone/basic.html");
  webapps::AppId app_b = InstallWebAppFromManifest(browser(), url_b);
  apps::AppReadinessWaiter(profile(), app_b).Await();

  // Install App C (has client mode: focus-existing).
  const GURL url_c = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?"
      "launch_handler_client_mode_focus_existing.json");
  webapps::AppId app_c = InstallWebAppFromPage(browser(), url_c);
  apps::AppReadinessWaiter(profile(), app_c).Await();

  // Simulate a profile from before the default-on migration: only App B is
  // preferred, and no explicit opt-out is recorded on App A or App C.
  apps_util::RemoveSupportedLinksPreferenceAndWait(profile(), app_a);
  apps_util::SetSupportedLinksPreferenceAndWait(profile(), app_b);
  apps_util::RemoveSupportedLinksPreferenceAndWait(profile(), app_c);

  PrefService* prefs = profile()->GetPrefs();
  prefs->SetInteger(prefs::kLastNavigationCapturingMigrationState,
                    static_cast<int>(MigrationState::kDefaultOff));

  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  EXPECT_FALSE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_a));
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_b));
  EXPECT_FALSE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_c));
  // TODO(crbug.com/537369804): Replace with a targeted waiter for disk writes.
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(WebAppNavigationCapturingMigrationSuccessTest,
                       MigrationOnStartup) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  webapps::AppId app_a =
      FindAppIdByPath(provider(), "/web_apps/site_d/basic.html");
  webapps::AppId app_b =
      FindAppIdByPath(provider(), "/web_apps/standalone/basic.html");
  webapps::AppId app_c = FindAppIdByPath(provider(), "/web_apps/basic.html");

  // App A was migrated to preferred regardless of client_mode.
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_a));
  // App B remains preferred (user setting).
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_b));
  // App C is now preferred.
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_c));
}

#if BUILDFLAG(IS_CHROMEOS)
// Verifies that migration is blocked if a conflicting System Web App is already
// preferred for the same scope.
using WebAppNavigationCapturingMigrationSwaConflictTest = WebAppBrowserTestBase;

IN_PROC_BROWSER_TEST_F(WebAppNavigationCapturingMigrationSwaConflictTest,
                       PRE_SwaConflictOnStartup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  // Install App A (standard web app).
  GURL scope("https://example.com/site/");
  GURL start_url_a("https://example.com/site/index_a.html");
  GURL start_url_e("https://example.com/site/index_e.html");

  auto info_a = std::make_unique<WebAppInstallInfo>(
      GenerateManifestIdFromStartUrlOnly(start_url_a), start_url_a);
  info_a->scope = scope;
  info_a->title = u"Web App A";
  info_a->user_display_mode = mojom::UserDisplayMode::kStandalone;
  webapps::AppId app_a = test::InstallWebApp(profile(), std::move(info_a));
  apps::AppReadinessWaiter(profile(), app_a).Await();

  // Install App E (System Web App) using SYSTEM_DEFAULT.
  auto info_e = std::make_unique<WebAppInstallInfo>(
      GenerateManifestIdFromStartUrlOnly(start_url_e), start_url_e);
  info_e->scope = scope;
  info_e->title = u"SWA App E";
  info_e->user_display_mode = mojom::UserDisplayMode::kStandalone;
  webapps::AppId app_e =
      test::InstallWebApp(profile(), std::move(info_e),
                          /*overwrite_existing_manifest_fields=*/true,
                          webapps::WebappInstallSource::SYSTEM_DEFAULT);
  apps::AppReadinessWaiter(profile(), app_e).Await();
  EXPECT_TRUE(provider().registrar_unsafe().IsSystemApp(app_e));

  // Mark SWA E as preferred (capturing the link). This overrides App A.
  apps_util::SetSupportedLinksPreferenceAndWait(profile(), app_e);
  profile()->GetPrefs()->SetInteger(
      prefs::kLastNavigationCapturingMigrationState,
      static_cast<int>(MigrationState::kDefaultOff));

  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  EXPECT_FALSE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_a));
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_e));
  // TODO(crbug.com/537369804): Replace with a targeted waiter for disk writes.
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_F(WebAppNavigationCapturingMigrationSwaConflictTest,
                       SwaConflictOnStartup) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile());
  GURL start_url_a("https://example.com/site/index_a.html");
  webapps::AppId app_a = GenerateAppIdFromManifestId(
      GenerateManifestIdFromStartUrlOnly(start_url_a));

  // App A must NOT be migrated to preferred, because SWA E is currently set as
  // preferred for the conflicting scope.
  EXPECT_FALSE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_a));

  GURL start_url_e("https://example.com/site/index_e.html");
  webapps::AppId app_e = GenerateAppIdFromManifestId(
      GenerateManifestIdFromStartUrlOnly(start_url_e));
  EXPECT_TRUE(
      proxy->PreferredAppsList().IsPreferredAppForSupportedLinks(app_e));
}

namespace {

constexpr char kAppAStartUrl[] = "https://app-a.example/app/index.html";
constexpr char kAppBStartUrl[] = "https://app-b.example/app/index.html";
constexpr char kAppCStartUrl[] = "https://app-c.example/app/index.html";
// Installed as `SUGGESTED_FROM_MIGRATION`, so `CanCaptureLinksInScope()` is
// false.
constexpr char kAppFStartUrl[] = "https://app-f.example/app/index.html";
constexpr char kAppXStartUrl[] = "https://app-x.example/app/index.html";
// Hosts of pairs of web apps with the same scope. See `SameScopePair`.
constexpr char kSameScopeOptedInFirstHost[] = "same-scope-1.example";
constexpr char kSameScopeOptedInSecondHost[] = "same-scope-2.example";
// An app that is not a web app (for example, an ARC app). It exists only as an
// entry in the PreferredAppsList.
constexpr char kNonWebAppId[] = "non-web-app-for-link-capturing-test";

webapps::AppId AppIdForStartUrl(const GURL& start_url) {
  return GenerateAppIdFromManifestId(
      GenerateManifestIdFromStartUrlOnly(start_url));
}

webapps::AppId InstallAppWithOwnScope(Profile* profile, const GURL& start_url) {
  auto info = std::make_unique<WebAppInstallInfo>(
      GenerateManifestIdFromStartUrlOnly(start_url), start_url);
  info->scope = start_url.GetWithoutFilename();
  info->title = u"Test App";
  info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  webapps::AppId app_id = test::InstallWebApp(profile, std::move(info));
  apps::AppReadinessWaiter(profile, app_id).Await();
  return app_id;
}

webapps::AppId InstallSuggestedFromMigrationApp(Profile* profile,
                                                WebAppProvider& provider,
                                                const GURL& start_url) {
  auto info = std::make_unique<WebAppInstallInfo>(
      GenerateManifestIdFromStartUrlOnly(start_url), start_url);
  info->scope = start_url.GetWithoutFilename();
  info->title = u"Suggested App";
  info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  info->migration_sources.emplace_back(
      webapps::ManifestId(start_url.GetWithoutFilename()),
      MigrationBehavior::kSuggest);

  WebAppInstallParams params;
  params.install_state = proto::InstallState::SUGGESTED_FROM_MIGRATION;
  params.add_to_applications_menu = false;
  params.add_to_desktop = false;
  params.add_to_quick_launch_bar = false;

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_future;
  provider.scheduler().InstallFromInfoWithParams(
      std::move(info), /*overwrite_existing_manifest_fields=*/false,
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      install_future.GetCallback(), params);
  EXPECT_TRUE(install_future.Wait());
  EXPECT_EQ(install_future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kSuccessNewInstall);
  webapps::AppId app_id = install_future.Get<webapps::AppId>();
  apps::AppReadinessWaiter(profile, app_id, apps::Readiness::kDisabledByUser)
      .Await();
  return app_id;
}

bool IsPreferred(Profile* profile, const webapps::AppId& app_id) {
  return apps::AppServiceProxyFactory::GetForProfile(profile)
      ->PreferredAppsList()
      .IsPreferredAppForSupportedLinks(app_id);
}

std::optional<std::string> PreferredAppForUrl(Profile* profile,
                                              const GURL& url) {
  return apps::AppServiceProxyFactory::GetForProfile(profile)
      ->PreferredAppsList()
      .FindPreferredAppForUrl(url);
}

// Does the same as an ARC-side change (for example, in Android settings): App
// Service replaces `replaced_app_id` with a non-web app directly, and no record
// is written.
void SetNonWebAppPreferredForScope(Profile* profile,
                                   const GURL& start_url,
                                   const webapps::AppId& replaced_app_id) {
  apps::AppServiceProxy* proxy =
      apps::AppServiceProxyFactory::GetForProfile(profile);
  apps_util::PreferredAppUpdateWaiter waiter(proxy->PreferredAppsList(),
                                             replaced_app_id,
                                             /*is_preferred_app=*/false);
  apps::IntentFilters filters;
  filters.push_back(
      apps_util::MakeIntentFilterForUrlScope(start_url.GetWithoutFilename()));
  proxy->SetSupportedLinksPreference(kNonWebAppId, std::move(filters));
  waiter.Wait();
}

// Does the same as the ChromeOS Settings "Opening supported links" choice in
// `AppManagementPageHandlerChromeOs::SetPreferredApp()`, then waits until the
// web app commands write the recorded choices. The preferred apps list must be
// ready, so that the App Service change is synchronous.
void SimulateSettingsChoice(Profile* profile,
                            WebAppProvider& provider,
                            const webapps::AppId& app_id,
                            bool open_in_app) {
  apps::SetSupportedLinksPreferenceByUser(profile, app_id, open_in_app);
  provider.command_manager().AwaitAllCommandsCompleteForTesting();
}

// Two web apps with the same scope (https://<host>/app/). The migration visits
// the apps in app_id order, because `WebAppRegistrar::Registry` is a
// `std::map`. If that container changes, the pair checks can fail. `opted_in`
// is the app that the user sets to "Open in app". `opted_in_first` selects if
// the migration visits `opted_in` before or after `other`. The app ids do not
// change, so the selection is the same in all `PRE_` steps.
struct SameScopePair {
  webapps::AppId opted_in;
  webapps::AppId other;
};

GURL SameScopeStartUrl(std::string_view host, std::string_view file_name) {
  return GURL(base::StrCat({"https://", host, "/app/", file_name}));
}

void InstallSameScopePair(Profile* profile, std::string_view host) {
  InstallAppWithOwnScope(profile, SameScopeStartUrl(host, "one.html"));
  InstallAppWithOwnScope(profile, SameScopeStartUrl(host, "two.html"));
}

SameScopePair GetSameScopePair(std::string_view host, bool opted_in_first) {
  webapps::AppId first = AppIdForStartUrl(SameScopeStartUrl(host, "one.html"));
  webapps::AppId second = AppIdForStartUrl(SameScopeStartUrl(host, "two.html"));
  if (second < first) {
    std::swap(first, second);
  }
  return opted_in_first ? SameScopePair{first, second}
                        : SameScopePair{second, first};
}

void ExpectExactlyOnePreferred(Profile* profile,
                               const webapps::AppId& app_id1,
                               const webapps::AppId& app_id2) {
  EXPECT_NE(IsPreferred(profile, app_id1), IsPreferred(profile, app_id2));
}

}  // namespace

// b/578641259: The default-on migration keeps explicit user choices and
// existing non-web-app preferences:
// 1. `PRE_*`: Establishes pre-migration state (`kDefaultOff`). App A has no
//    choice. The user selects "Open in app" for App B and "Open in Chrome
//    browser" for App C. App F is `SUGGESTED_FROM_MIGRATION` (not installed in
//    Chrome, so `CanCaptureLinksInScope()` is false). A non-web app (such as
//    an ARC app) is preferred for App X's scope.
// 2. Main test: Migration runs on startup. App A gets the new default. App B
//    stays preferred. App C and App F stay in the browser, unless the kill
//    switch is off. App X does not displace the preferred non-web app,
//    regardless of the kill switch.
class WebAppNavigationCapturingMigrationUserChoiceTest
    : public WebAppBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  WebAppNavigationCapturingMigrationUserChoiceTest() {
    feature_list_.InitWithFeatureState(
        apps::features::kRespectUserLinkCapturingChoiceOnChromeOS, GetParam());
  }

 protected:
  bool RespectUserChoice() const { return GetParam(); }

  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(WebAppNavigationCapturingMigrationUserChoiceTest,
                       PRE_KeepsExplicitChoice) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  webapps::AppId app_a = InstallAppWithOwnScope(profile(), GURL(kAppAStartUrl));
  webapps::AppId app_b = InstallAppWithOwnScope(profile(), GURL(kAppBStartUrl));
  webapps::AppId app_c = InstallAppWithOwnScope(profile(), GURL(kAppCStartUrl));
  webapps::AppId app_f = InstallSuggestedFromMigrationApp(profile(), provider(),
                                                          GURL(kAppFStartUrl));
  webapps::AppId app_x = InstallAppWithOwnScope(profile(), GURL(kAppXStartUrl));

  // Clear default-on preferred state without recording a user choice.
  apps_util::RemoveSupportedLinksPreferenceAndWait(profile(), app_a);
  if (IsPreferred(profile(), app_f)) {
    apps_util::RemoveSupportedLinksPreferenceAndWait(profile(), app_f);
  }

  SimulateSettingsChoice(profile(), provider(), app_b, /*open_in_app=*/true);
  SimulateSettingsChoice(profile(), provider(), app_c, /*open_in_app=*/false);
  SetNonWebAppPreferredForScope(profile(), GURL(kAppXStartUrl), app_x);

  profile()->GetPrefs()->SetInteger(
      prefs::kLastNavigationCapturingMigrationState,
      static_cast<int>(MigrationState::kDefaultOff));

  EXPECT_FALSE(IsPreferred(profile(), app_a));
  EXPECT_TRUE(IsPreferred(profile(), app_b));
  EXPECT_FALSE(IsPreferred(profile(), app_c));
  EXPECT_FALSE(IsPreferred(profile(), app_f));
  EXPECT_FALSE(IsPreferred(profile(), app_x));
  EXPECT_EQ(PreferredAppForUrl(profile(), GURL(kAppXStartUrl)),
            std::string(kNonWebAppId));
  EXPECT_FALSE(provider().registrar_unsafe().CanCaptureLinksInScope(app_f));
  EXPECT_EQ(provider()
                .registrar_unsafe()
                .GetAppById(app_c)
                ->user_link_capturing_preference(),
            proto::NAVIGATION_CAPTURING_PREFERENCE_DO_NOT_CAPTURE);
  // TODO(crbug.com/537369804): Replace with a targeted waiter for disk writes.
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_P(WebAppNavigationCapturingMigrationUserChoiceTest,
                       KeepsExplicitChoice) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  webapps::AppId app_a = AppIdForStartUrl(GURL(kAppAStartUrl));
  webapps::AppId app_b = AppIdForStartUrl(GURL(kAppBStartUrl));
  webapps::AppId app_c = AppIdForStartUrl(GURL(kAppCStartUrl));
  webapps::AppId app_f = AppIdForStartUrl(GURL(kAppFStartUrl));
  webapps::AppId app_x = AppIdForStartUrl(GURL(kAppXStartUrl));

  // No user choice: gets the new default.
  EXPECT_TRUE(IsPreferred(profile(), app_a));
  // Explicit "Open in app": kept.
  EXPECT_TRUE(IsPreferred(profile(), app_b));
  // Explicit "Open in Chrome browser": kept, unless the kill switch is off.
  EXPECT_EQ(IsPreferred(profile(), app_c), !RespectUserChoice());
  // `CanCaptureLinksInScope()` is false: no default, unless the kill switch is
  // off.
  EXPECT_EQ(IsPreferred(profile(), app_f), !RespectUserChoice());
  // Preferred non-web app (e.g. ARC app) is not displaced by the migration,
  // regardless of the kill switch.
  EXPECT_FALSE(IsPreferred(profile(), app_x));
  EXPECT_EQ(PreferredAppForUrl(profile(), GURL(kAppXStartUrl)),
            std::string(kNonWebAppId));
}

IN_PROC_BROWSER_TEST_P(WebAppNavigationCapturingMigrationUserChoiceTest,
                       PRE_KeepsSameScopeOptedInApp) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  InstallSameScopePair(profile(), kSameScopeOptedInFirstHost);
  InstallSameScopePair(profile(), kSameScopeOptedInSecondHost);

  const SameScopePair first =
      GetSameScopePair(kSameScopeOptedInFirstHost, /*opted_in_first=*/true);
  const SameScopePair second =
      GetSameScopePair(kSameScopeOptedInSecondHost, /*opted_in_first=*/false);
  for (const SameScopePair& pair : {first, second}) {
    // Clear initial install state without recording a user choice, then apply
    // an explicit "Open in app" choice to `opted_in`.
    if (IsPreferred(profile(), pair.other)) {
      apps_util::RemoveSupportedLinksPreferenceAndWait(profile(), pair.other);
    }
    SimulateSettingsChoice(profile(), provider(), pair.opted_in,
                           /*open_in_app=*/true);
    EXPECT_TRUE(IsPreferred(profile(), pair.opted_in));
    EXPECT_FALSE(IsPreferred(profile(), pair.other));
  }

  profile()->GetPrefs()->SetInteger(
      prefs::kLastNavigationCapturingMigrationState,
      static_cast<int>(MigrationState::kDefaultOff));
  // TODO(crbug.com/537369804): Replace with a targeted waiter for disk writes.
  content::RunAllTasksUntilIdle();
}

IN_PROC_BROWSER_TEST_P(WebAppNavigationCapturingMigrationUserChoiceTest,
                       KeepsSameScopeOptedInApp) {
  WaitForPreferredAppsList(profile());
  ASSERT_TRUE(WaitForMigrationState(profile(), MigrationState::kDefaultOn));

  const SameScopePair first =
      GetSameScopePair(kSameScopeOptedInFirstHost, /*opted_in_first=*/true);
  const SameScopePair second =
      GetSameScopePair(kSameScopeOptedInSecondHost, /*opted_in_first=*/false);
  // The migration does not replace the opted-in app of a same-scope pair, for
  // both app_id orders. If the kill switch is off, the result depends on the
  // order.
  for (const SameScopePair& pair : {first, second}) {
    if (RespectUserChoice()) {
      EXPECT_TRUE(IsPreferred(profile(), pair.opted_in));
      EXPECT_FALSE(IsPreferred(profile(), pair.other));
    } else {
      ExpectExactlyOnePreferred(profile(), pair.opted_in, pair.other);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebAppNavigationCapturingMigrationUserChoiceTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "RespectUserChoice"
                                             : "KillSwitchOff";
                         });
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace web_app
