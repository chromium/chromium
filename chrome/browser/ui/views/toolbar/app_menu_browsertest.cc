// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/app_menu.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_deref.h"
#include "base/containers/fixed_flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "base/timer/elapsed_timer.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_load_waiter.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/hats/mock_trust_safety_sentiment_service.h"
#include "chrome/browser/ui/hats/trust_safety_sentiment_service_factory.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/safety_hub/safety_hub_hats_service.h"
#include "chrome/browser/ui/safety_hub/safety_hub_hats_service_factory.h"
#include "chrome/browser/ui/safety_hub/safety_hub_test_util.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder_test_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_ui.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/app_menu_button_observer.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/browser_app_menu_button.h"
#include "chrome/browser/ui/views/toolbar/test_support/app_menu_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/engine/data_type_processor.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/widget_test.h"

namespace {
using testing::AllOf;
using testing::Contains;
using testing::Eq;
using testing::Pointee;
using testing::Property;

class AXAlertObserver : public views::AXUpdateObserver {
 public:
  AXAlertObserver() { observation_.Observe(views::AXUpdateNotifier::Get()); }
  void OnViewEvent(views::View* view, ax::mojom::Event event_type) override {
    if (event_type == ax::mojom::Event::kAlert) {
      ++alert_count_;
    }
  }
  int alert_count() const { return alert_count_; }

 private:
  int alert_count_ = 0;
  base::ScopedObservation<views::AXUpdateNotifier, views::AXUpdateObserver>
      observation_{this};
};

class AppMenuBrowserTest : public UiBrowserTest {
 public:
  AppMenuBrowserTest() {
    // Disable the comparison tables submenu.
    scoped_feature_list_.InitWithFeatures(
        {}, /*disabled_features=*/{features::kAppMenuGlowUp});
  }

  // UiBrowserTest:
  void ShowUi(const std::string& name) override;
  bool VerifyUi() override;
  void WaitForUserDismissal() override;

 protected:
  // Changes the return value of `browser()` as long as the returned object is
  // alive. This resetting behavior is necessary to null `browser_` before its
  // destruction, lest the allocator complain about dangling refs.
  [[nodiscard]] base::AutoReset<raw_ptr<BrowserWindowInterface>> SetBrowser(
      BrowserWindowInterface* browser) {
    return base::AutoReset<raw_ptr<BrowserWindowInterface>>(&browser_, browser);
  }

  BrowserWindowInterface* browser() {
    return browser_ ? browser_.get() : UiBrowserTest::browser();
  }

  AppMenuTestAccessor app_menu_test_accessor() {
    return AppMenuTestAccessor(browser());
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  std::optional<int> command_id_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

void AppMenuBrowserTest::ShowUi(const std::string& name) {
  // Include mnemonics in screenshots so that we detect changes to them.
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);

  if (base::StartsWith(name, "main")) {
    return;
  }

  constexpr auto kSubmenus = base::MakeFixedFlatMap<std::string_view, int>({
      // Submenus present in all versions.
      {"history", AppMenuModel::kRecentTabsMenuPlaceholder},
      {"bookmarks", AppMenuModel::kBookmarksMenuPlaceholder},
      {"bookmarks_comparison_tables", AppMenuModel::kBookmarksMenuPlaceholder},
      {"more_tools", AppMenuModel::kMoreToolsMenuPlaceholder},
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      {"help", AppMenuModel::kHelpMenuPlaceholder},
#endif

      // Submenus only present after Chrome Refresh.
      {"passwords_and_autofill",
       AppMenuModel::kPasswordsAndAutofillMenuPlaceholder},
      {"reading_list",
       AppMenuModel::kReadingListMenuPlaceholder},  // Inside the bookmarks
                                                    // menu.
      {"extensions", AppMenuModel::kExtensionsSubmenuPlaceholder},
      {"find_and_edit", AppMenuModel::kFindAndEditMenuPlaceholder},
      {"save_and_share", AppMenuModel::kSaveAndShareMenuPlaceholder},
      {"profile_menu_in_app_menu_signed_out",
       AppMenuModel::kProfileMenuPlaceholder},
      {"profile_menu_in_app_menu_signed_in",
       AppMenuModel::kProfileMenuPlaceholder},
      {"profile_menu_in_app_menu_signin_not_allowed",
       AppMenuModel::kProfileMenuPlaceholder},
      {"profile_menu_in_app_menu_no_ring",
       AppMenuModel::kProfileMenuPlaceholder},
      {"profile_menu_in_app_menu_single_ring",
       AppMenuModel::kProfileMenuPlaceholder},
      {"profile_menu_in_app_menu_two_consecutive_rings",
       AppMenuModel::kProfileMenuPlaceholder},
      {"other_device_tabs_with_devices",
       AppMenuModel::kOtherDeviceTabsMenuPlaceholder},
      {"other_device_tabs_no_devices",
       AppMenuModel::kOtherDeviceTabsMenuPlaceholder},
      {"other_device_tabs_all_hidden",
       AppMenuModel::kOtherDeviceTabsMenuPlaceholder},
  });
  const auto id_entry = kSubmenus.find(name);
  if (id_entry == kSubmenus.end()) {
    ADD_FAILURE() << "Unknown submenu " << name;
    return;
  }
  command_id_ = id_entry->second;
  views::MenuItemView* const menu_root =
      app_menu_test_accessor().GetRootMenuItemView();
  menu_root->GetMenuController()->SelectItemAndOpenSubmenu(
      menu_root->GetMenuItemByID(command_id_.value()));
}

bool AppMenuBrowserTest::VerifyUi() {
  if (!app_menu_test_accessor().IsMenuShowing()) {
    return false;
  }
  views::MenuItemView* menu_item =
      app_menu_test_accessor().GetRootMenuItemView();
  if (command_id_.has_value()) {
    menu_item = menu_item->GetMenuItemByID(command_id_.value());
  }
  if (!menu_item->SubmenuIsShowing()) {
    return false;
  }

  const auto* const test_info =
      testing::UnitTest::GetInstance()->current_test_info();
  std::string screenshot_name = test_info->name();
  if (std::string_view(test_info->test_suite_name()) ==
          "AppMenuAiRingBrowserTest" &&
      base::StartsWith(screenshot_name, "InvokeUi_profile_menu_in_app_menu_")) {
    // Baseline Gerrit CL number of the most recent CL that modified the UI.
    screenshot_name += "_8622683";
  }
  return VerifyPixelUi(menu_item->GetSubmenu()->GetScrollViewContainer(),
                       test_info->test_suite_name(),
                       screenshot_name) != ui::test::ActionResult::kFailed;
}

void AppMenuBrowserTest::WaitForUserDismissal() {
  base::RunLoop run_loop;

  class CloseWaiter : public AppMenuButtonObserver {
   public:
    explicit CloseWaiter(base::RepeatingClosure quit_closure)
        : quit_closure_(std::move(quit_closure)) {}

    // AppMenuButtonObserver:
    void AppMenuClosed() override { quit_closure_.Run(); }

   private:
    const base::RepeatingClosure quit_closure_;
  } waiter(run_loop.QuitClosure());

  base::ScopedObservation<AppMenuControl, CloseWaiter> observation(&waiter);
  observation.Observe(app_menu_test_accessor().GetControl());

  run_loop.Run();
}

// This test shows the app-menu with a closed window added to the
// TabRestoreService. This is a regression test to ensure menu code handles this
// properly (this was triggering a crash in AppMenu where it was trying to make
// use of RecentTabsMenuModelDelegate before created). See
// https://crbug.com/40197719 for more.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, ShowWithRecentlyClosedWindow) {
  // Create an additional browser, close it, and ensure it is added to the
  // TabRestoreService.
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  TabRestoreServiceLoadWaiter tab_restore_service_load_waiter(
      tab_restore_service);
  tab_restore_service_load_waiter.Wait();
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  content::WebContents* new_contents = chrome::AddSelectedTabWithURL(
      second_browser,
      chrome_test_utils::GetTestUrl(
          base::FilePath(), base::FilePath().AppendASCII("simple.html")),
      ui::PAGE_TRANSITION_TYPED);
  EXPECT_TRUE(content::WaitForLoadStop(new_contents));
  ui_test_utils::BrowserDestroyedObserver observer(second_browser);
  chrome::CloseWindow(second_browser);
  observer.Wait();
  EXPECT_TRUE(std::ranges::contains(tab_restore_service->entries(),
                                    sessions::tab_restore::Type::WINDOW,
                                    &sessions::tab_restore::Entry::type));

  // Show the AppMenu.
  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, ExpandCollapse) {
  content::ScopedAccessibilityModeOverride mode_override(ui::kAXModeComplete);

  EXPECT_FALSE(app_menu_test_accessor().IsMenuShowing());

  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kExpand;
  app_menu_test_accessor().HandleAccessibleAction(action_data);
  EXPECT_TRUE(app_menu_test_accessor().IsMenuShowing());
  action_data.action = ax::mojom::Action::kCollapse;
  app_menu_test_accessor().HandleAccessibleAction(action_data);
  EXPECT_FALSE(app_menu_test_accessor().IsMenuShowing());
}

// There should be at least one subtest below for every distinct submenu of the
// app menu; note that the "main" menu also counts as a submenu. More tests are
// needed if a submenu can have distinct appearances that should all be tested,
// e.g. if different profile data alters the menu appearance.

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, InvokeUi_main) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, InvokeUi_main_upgrade_available) {
  UpgradeDetector::GetInstance()->set_upgrade_notification_stage_for_testing(
      UpgradeDetector::UPGRADE_ANNOYANCE_CRITICAL);
  UpgradeDetector::GetInstance()->NotifyUpgradeForTesting();
  ShowAndVerifyUi();
}

// TODO(crbug.com/484789570): Flaky on Windows 10 x64 builds.
#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_X86_64)
#define MAYBE_InvokeUi_main_guest DISABLED_InvokeUi_main_guest
#else
#define MAYBE_InvokeUi_main_guest InvokeUi_main_guest
#endif
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, MAYBE_InvokeUi_main_guest) {
// TODO(crbug.com/40899974): ChromeOS specific profile logic still needs to be
// updated, setup this test for a Guest user session with appropriate command
// line switches afterwards.
#if !BUILDFLAG(IS_CHROMEOS)
  auto browser_resetter = SetBrowser(CreateGuestBrowser());
  ShowAndVerifyUi();
#endif
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_main_incognito) {
  auto browser_resetter = SetBrowser(CreateIncognitoBrowser());
  ShowAndVerifyUi();
}

class AppMenuBrowserIsolatedModeTest : public AppMenuBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(AppMenuBrowserIsolatedModeTest,
                       DISABLED_InvokeUi_main_isolated) {
  // Incognito browser with isolated mode replacing incognito.
  auto browser_resetter = SetBrowser(CreateIncognitoBrowser());
  ShowAndVerifyUi();
}

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_history) {
  ShowAndVerifyUi();
}

// TODO(crbug.com/520132855): Re-enable test after features::kMenuSimplification
// is fully enabled
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_bookmarks) {
  ShowAndVerifyUi();
}
// Flaky b/40261456
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_more_tools) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, AppMenuViewAccessibleProperties) {
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  auto* app_menu_view = AppMenu::GetZoomAppMenuViewForTest(
      app_menu_test_accessor().GetRootMenuItemView());
  ui::AXNodeData data;

  ASSERT_TRUE(app_menu_view);
  app_menu_view->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kMenu);
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, FullscreenButtonState) {
  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
  views::View& zoom_view = CHECK_DEREF(AppMenu::GetZoomAppMenuViewForTest(
      app_menu_test_accessor().GetRootMenuItemView()));

  EXPECT_THAT(
      zoom_view.GetChildrenInZOrder(),
      Contains(Pointee(AllOf(
          Property(&views::View::GetTooltipText, Eq(u"Full screen")),
          Property(&views::View::GetViewAccessibility,
                   Property(&views::ViewAccessibility::GetCachedName,
                            ::testing::Truly([](std::u16string_view value) {
                              return value.starts_with(u"Full screen");
                            }))),
          Property(&views::View::GetEnabled, Eq(true))))));

  BrowserView::GetBrowserViewForBrowser(browser())->SetCanFullscreen(false);

  EXPECT_THAT(
      zoom_view.GetChildrenInZOrder(),
      Contains(Pointee(AllOf(
          Property(&views::View::GetTooltipText, Eq(u"Full screen disabled")),
          Property(&views::View::GetViewAccessibility,
                   Property(&views::ViewAccessibility::GetCachedName,
                            ::testing::Truly([](std::u16string_view value) {
                              return value.starts_with(u"Full screen disabled");
                            }))),
          Property(&views::View::GetEnabled, Eq(false))))));
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, FullscreenButtonStateInFullscreen) {
  chrome::ToggleFullscreenMode(browser());
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->IsFullscreen());

  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
  views::View& zoom_view = CHECK_DEREF(AppMenu::GetZoomAppMenuViewForTest(
      app_menu_test_accessor().GetRootMenuItemView()));

  EXPECT_THAT(
      zoom_view.GetChildrenInZOrder(),
      Contains(Pointee(AllOf(
          Property(&views::View::GetTooltipText, Eq(u"Exit full screen")),
          Property(&views::View::GetViewAccessibility,
                   Property(&views::ViewAccessibility::GetCachedName,
                            ::testing::Truly([](std::u16string_view value) {
                              return value.starts_with(u"Exit full screen");
                            }))),
          Property(&views::View::GetEnabled, Eq(true))))));

  // User should not be trapped in fullscreen mode so button is still enabled
  BrowserView::GetBrowserViewForBrowser(browser())->SetCanFullscreen(false);

  EXPECT_THAT(
      zoom_view.GetChildrenInZOrder(),
      Contains(Pointee(AllOf(
          Property(&views::View::GetTooltipText, Eq(u"Exit full screen")),
          Property(&views::View::GetViewAccessibility,
                   Property(&views::ViewAccessibility::GetCachedName,
                            ::testing::Truly([](std::u16string_view value) {
                              return value.starts_with(u"Exit full screen");
                            }))),
          Property(&views::View::GetEnabled, Eq(true))))));
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, ZoomAlertOnlyOnActiveZoomChange) {
  AXAlertObserver alert_observer;

  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
  views::View* zoom_view = AppMenu::GetZoomAppMenuViewForTest(
      app_menu_test_accessor().GetRootMenuItemView());
  ASSERT_NE(zoom_view, nullptr);

  // Opening the menu should not fire an alert on construction.
  EXPECT_EQ(alert_observer.alert_count(), 0);

  // A zoom change on another host/scheme in the profile should not fire an
  // alert because the active tab's zoom percentage is unchanged.
  content::HostZoomMap* host_zoom_map =
      content::HostZoomMap::GetDefaultForBrowserContext(
          browser()->GetProfile());
  host_zoom_map->SetZoomLevelForHostAndScheme("https", "other.example.com",
                                              2.0);
  EXPECT_EQ(alert_observer.alert_count(), 0);

  // A zoom change on the active tab should fire an alert.
  content::WebContents* active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_NE(active_contents, nullptr);
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(active_contents);
  ASSERT_NE(zoom_controller, nullptr);
  zoom_controller->SetZoomLevel(host_zoom_map->GetDefaultZoomLevel() + 1.0);

  EXPECT_EQ(alert_observer.alert_count(), 1);
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, InvokeUi_help) {
  ShowAndVerifyUi();
}
#endif

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest,
                       DISABLED_InvokeUi_passwords_and_autofill) {
  ShowAndVerifyUi();
}

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_reading_list) {
  ShowAndVerifyUi();
}

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_extensions) {
  ShowAndVerifyUi();
}

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, DISABLED_InvokeUi_find_and_edit) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, InvokeUi_save_and_share) {
  ShowAndVerifyUi();
}

#if !BUILDFLAG(IS_CHROMEOS)

// TODO(crbug.com/520132855): Re-enable test after features::kMenuSimplification
// is fully enabled
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest,
                       DISABLED_InvokeUi_main_profile_signed_in) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakePrimaryAccountAvailable(identity_manager, "user@example.com",
                                      signin::ConsentLevel::kSignin);
  ShowAndVerifyUi();
}

// TODO(crbug.com/375132024): Re-enable test.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest,
                       DISABLED_InvokeUi_profile_menu_in_app_menu_signed_out) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  base::FilePath new_path = profile_manager->GenerateNextProfileDirectoryPath();
  profiles::testing::CreateProfileSync(profile_manager, new_path);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest,
                       InvokeUi_profile_menu_in_app_menu_signed_in) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakePrimaryAccountAvailable(identity_manager, "user@example.com",
                                      signin::ConsentLevel::kSignin);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest,
                       InvokeUi_profile_menu_in_app_menu_signin_not_allowed) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);
  ShowAndVerifyUi();
}

class AppMenuAiRingBrowserTest : public AppMenuBrowserTest {
 public:
  AppMenuAiRingBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        switches::kEnableAiSubscriptionAvatarRing);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AppMenuAiRingBrowserTest,
                       InvokeUi_profile_menu_in_app_menu_no_ring) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();

  // Profiles without rings.
  base::FilePath path1 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params1;
  params1.profile_path = path1;
  params1.profile_name = u"Profile 1";
  storage.AddProfile(std::move(params1));

  base::FilePath path2 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params2;
  params2.profile_path = path2;
  params2.profile_name = u"Profile 2";
  storage.AddProfile(std::move(params2));

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuAiRingBrowserTest,
                       InvokeUi_profile_menu_in_app_menu_single_ring) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();

  // Profile with ring
  base::FilePath path1 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params1;
  params1.profile_path = path1;
  params1.profile_name = u"Profile 1";
  storage.AddProfile(std::move(params1));
  storage.GetProfileAttributesWithPath(path1)->SetAiSubscriptionTier(1);

  // Profile without ring
  base::FilePath path2 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params2;
  params2.profile_path = path2;
  params2.profile_name = u"Profile 2";
  storage.AddProfile(std::move(params2));

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(
    AppMenuAiRingBrowserTest,
    InvokeUi_profile_menu_in_app_menu_two_consecutive_rings) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ProfileAttributesStorage& storage =
      profile_manager->GetProfileAttributesStorage();

  // Profile with ring
  base::FilePath path1 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params1;
  params1.profile_path = path1;
  params1.profile_name = u"Profile 1";
  storage.AddProfile(std::move(params1));
  storage.GetProfileAttributesWithPath(path1)->SetAiSubscriptionTier(1);

  // Profile with ring
  base::FilePath path2 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params2;
  params2.profile_path = path2;
  params2.profile_name = u"Profile 2";
  storage.AddProfile(std::move(params2));
  storage.GetProfileAttributesWithPath(path2)->SetAiSubscriptionTier(1);

  // Profile without ring
  base::FilePath path3 = profile_manager->GenerateNextProfileDirectoryPath();
  ProfileAttributesInitParams params3;
  params3.profile_path = path3;
  params3.profile_name = u"Profile 3";
  storage.AddProfile(std::move(params3));

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuAiRingBrowserTest,
                       InvokeUi_main_signedin_profile_signin_pending_state) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@example.com", signin::ConsentLevel::kSignin);
  gfx::Image fake_image = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
  signin::SimulateAccountImageFetch(
      identity_manager, account_info.GetAccountId(),
      "http://example.com/avatar.jpg", fake_image);

  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuAiRingBrowserTest,
                       InvokeUi_main_signedin_profile_with_ai_subscription) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@example.com", signin::ConsentLevel::kSignin);
  gfx::Image fake_image = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
  signin::SimulateAccountImageFetch(
      identity_manager, account_info.GetAccountId(),
      "http://example.com/avatar.jpg", fake_image);

  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(
    AppMenuAiRingBrowserTest,
    InvokeUi_main_signed_in_profile_with_ai_subscription_signin_pending) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@example.com", signin::ConsentLevel::kSignin);
  gfx::Image fake_image = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
  signin::SimulateAccountImageFetch(
      identity_manager, account_info.GetAccountId(),
      "http://example.com/avatar.jpg", fake_image);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  ShowAndVerifyUi();
}
#endif

// Test case for Safety Hub notification.
IN_PROC_BROWSER_TEST_F(AppMenuBrowserTest, Safety_Hub_shown_notification) {
  auto* mock_sentiment_service = static_cast<MockTrustSafetySentimentService*>(
      TrustSafetySentimentServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              browser()->GetProfile(),
              base::BindRepeating(&BuildMockTrustSafetySentimentService)));
  safety_hub_test_util::RunUntilPasswordCheckCompleted(browser()->GetProfile());
  safety_hub_test_util::GenerateSafetyHubMenuNotification(
      browser()->GetProfile());
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  // Set the elapsed timer of the menu to start 10 seconds ago. The override
  // applies process-wide, so only backdate the clock on the UI thread: other
  // threads (e.g. the IO thread's ThreadController) DCHECK if time goes
  // backwards.
  {
    base::subtle::ScopedTimeClockOverrides override(
        /*time_override=*/
        nullptr,
        /*time_ticks_override=*/
        []() {
          base::TimeTicks now = base::subtle::TimeTicksNowIgnoringOverride();
          return content::BrowserThread::CurrentlyOn(content::BrowserThread::UI)
                     ? now - base::Seconds(10)
                     : now;
        },
        /*thread_ticks_override=*/nullptr);
    app_menu_test_accessor().SetMenuTimerForTesting(base::ElapsedTimer());
  }
  EXPECT_CALL(
      *mock_sentiment_service,
      TriggerSafetyHubSurvey(
          TrustSafetySentimentService::FeatureArea::kSafetyHubNotification,
          testing::_));
  app_menu_test_accessor().CloseMenu();
}

#if !BUILDFLAG(IS_CHROMEOS)
class AppMenuProfileGradientRingBrowserTest : public AppMenuBrowserTest {
 public:
  AppMenuProfileGradientRingBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        switches::kEnableAiSubscriptionAvatarRing);
  }

  void SetAiSubscriptionTierForProfile(int32_t subscription_tier) {
    browser()->GetProfile()->GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier,
        subscription_tier);
  }

  int GetProfileIconWidth() {
    views::MenuItemView* menu_root =
        app_menu_test_accessor().GetRootMenuItemView();
    CHECK(menu_root);
    views::MenuItemView* profile_item =
        menu_root->GetMenuItemByID(AppMenuModel::kProfileMenuPlaceholder);
    CHECK(profile_item);
    ui::ImageModel icon = profile_item->GetIcon();
    CHECK(!icon.IsEmpty());
    return icon.Size().width();
  }

  void CloseMenuAndWait() {
    views::MenuItemView* menu_root =
        app_menu_test_accessor().GetRootMenuItemView();
    ASSERT_TRUE(menu_root);
    views::SubmenuView* submenu = menu_root->GetSubmenu();
    ASSERT_TRUE(submenu);
    views::Widget* menu_widget = submenu->GetWidget();
    ASSERT_TRUE(menu_widget);

    views::test::WidgetDestroyedWaiter waiter(menu_widget);
    app_menu_test_accessor().CloseMenu();
    waiter.Wait();
    ASSERT_FALSE(app_menu_test_accessor().IsMenuShowing());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AppMenuProfileGradientRingBrowserTest,
                       ProfileMenuIconHasGradientRing) {
  // Sign in with an image to get a non-placeholder avatar.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@example.com", signin::ConsentLevel::kSignin);

  // Simulate account image fetch.
  gfx::Image fake_image = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
  signin::SimulateAccountImageFetch(
      identity_manager, account_info.GetAccountId(),
      "http://example.com/avatar.jpg", fake_image);

  // 1. Get initial size (no subscription).
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int initial_size = GetProfileIconWidth();
  ASSERT_GT(initial_size, 0);
  CloseMenuAndWait();

  // 2. Set AI subscription and check size increases.
  SetAiSubscriptionTierForProfile(1);
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int size_with_ring = GetProfileIconWidth();
  EXPECT_GT(size_with_ring, initial_size);
  CloseMenuAndWait();

  // 3. Clear subscription and check size goes back to initial.
  SetAiSubscriptionTierForProfile(0);
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int final_size = GetProfileIconWidth();
  EXPECT_EQ(final_size, initial_size);
  CloseMenuAndWait();
}

IN_PROC_BROWSER_TEST_F(AppMenuProfileGradientRingBrowserTest,
                       ProfileMenuIconDottedRingPrecedenceOverGradientRing) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@example.com", signin::ConsentLevel::kSignin);

  gfx::Image fake_image = gfx::test::CreateImage(20, 20, SK_ColorBLUE);
  signin::SimulateAccountImageFetch(
      identity_manager, account_info.GetAccountId(),
      "http://example.com/avatar.jpg", fake_image);

  // Initial avatar size without subscription.
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int initial_size = GetProfileIconWidth();
  ASSERT_GT(initial_size, 0);
  CloseMenuAndWait();

  // Setting AI subscription increases avatar width because of gradient ring.
  SetAiSubscriptionTierForProfile(1);
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int size_with_gradient_ring = GetProfileIconWidth();
  EXPECT_GT(size_with_gradient_ring, initial_size);
  CloseMenuAndWait();

  // Persistent auth error causes dotted ring to take precedence, which renders
  // at the standard avatar icon size rather than the expanded gradient ring
  // size.
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  app_menu_test_accessor().ShowMenu(views::MenuRunner::SHOULD_SHOW_MNEMONICS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  int size_with_dotted_ring = GetProfileIconWidth();
  EXPECT_EQ(size_with_dotted_ring, initial_size);
  CloseMenuAndWait();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

views::MenuItemView* FindMenuItemByTitle(views::MenuItemView* parent,
                                         const std::u16string& title) {
  if (!parent || !parent->HasSubmenu()) {
    return nullptr;
  }
  for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
    if (item->title() == title) {
      return item;
    }
  }
  return nullptr;
}

class AppMenuOtherDeviceTabsBrowserTest : public AppMenuBrowserTest {
 public:
  AppMenuOtherDeviceTabsBrowserTest() {
    other_device_tabs_feature_list_.InitAndEnableFeature(
        syncer::kCrossDeviceTabsInAppMenu);
  }

  std::unique_ptr<syncer::DataTypeProcessor> StartSessionSync() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
      AccountInfo account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
      signin::UpdateAccountInfoForAccount(
          identity_manager,
          signin::WithGeneratedUserInfo(account_info, "Test"));
    }

    syncer::SyncUserSettings* user_settings =
        SyncServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetUserSettings();
    user_settings->SetSelectedType(syncer::UserSelectableType::kTabs, true);
    user_settings->SetSelectedType(syncer::UserSelectableType::kHistory, true);

    sync_sessions::SessionSyncService* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile());
    syncer::DataTypeActivationRequest activation_request;
    activation_request.cache_guid = "test_cache_guid";
    activation_request.error_handler = base::DoNothing();

    std::unique_ptr<syncer::DataTypeActivationResponse> activation_response;
    base::RunLoop loop;
    session_sync_service->GetControllerDelegate()->OnSyncStarting(
        activation_request,
        base::BindLambdaForTesting(
            [&](std::unique_ptr<syncer::DataTypeActivationResponse> response) {
              activation_response = std::move(response);
              loop.Quit();
            }));
    loop.Run();
    CHECK(activation_response);
    CHECK(activation_response->type_processor);
    std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
        std::move(activation_response->type_processor);
    sync_processor->ConnectSync(
        std::make_unique<testing::NiceMock<syncer::MockCommitQueue>>());
    return sync_processor;
  }

 private:
  base::test::ScopedFeatureList other_device_tabs_feature_list_;
};

// Verifies that live rebuilds of `OtherDeviceTabsSubMenuModel` while the legacy
// `AppMenu` is open erase stale command IDs (including nested overflow flyout
// items) from `command_id_to_entry_` before repopulating.
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuLiveRebuild) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  auto add_device = [&](int device_index, int base_minutes_ago) {
    helper.AddSession();
    helper.AddWindow(device_index);
    for (int i = 0; i < 12; ++i) {
      helper.AddTabWithInfo(device_index, 0,
                            now - base::Minutes(base_minutes_ago + i),
                            u"D" + base::NumberToString16(device_index) +
                                u" Tab " + base::NumberToString16(i));
    }
  };

  add_device(/*device_index=*/0, /*base_minutes_ago=*/60);
  helper.ExportToSessionSync(sync_processor.get());

  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());
  views::MenuItemView* root = app_menu_test_accessor().GetRootMenuItemView();
  ASSERT_TRUE(root);
  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(other_device_tabs_item);
  ASSERT_TRUE(other_device_tabs_item->HasSubmenu());

  auto find_flyouts = [&](int hidden_tab_count) {
    const std::u16string label = l10n_util::GetPluralStringFUTF16(
        IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, hidden_tab_count);
    std::vector<views::MenuItemView*> flyouts;
    if (!other_device_tabs_item->HasSubmenu()) {
      return flyouts;
    }
    for (views::MenuItemView* item :
         other_device_tabs_item->GetSubmenu()->GetMenuItems()) {
      if (item->title() == label) {
        flyouts.push_back(item);
      }
    }
    return flyouts;
  };

  // 1 device: 10 inline tabs + 2-tab flyout.
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 9"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 10"));
  std::vector<views::MenuItemView*> flyouts = find_flyouts(2);
  ASSERT_EQ(1u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(2u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  EXPECT_TRUE(FindMenuItemByTitle(flyouts[0], u"D0 Tab 10"));

  // Cross 1 -> 2 devices live (5 inline tabs + 7-tab flyout per device).
  // Re-assigns command IDs from `kMinOtherDeviceTabsCommandId` without tripping
  // the duplicate-ID DCHECK in `AppMenu::AddMenuItem`.
  add_device(/*device_index=*/1, /*base_minutes_ago=*/20);
  helper.ExportToSessionSync(sync_processor.get());

  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 4"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 5"));
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 4"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 5"));
  EXPECT_TRUE(find_flyouts(2).empty());
  flyouts = find_flyouts(7);
  ASSERT_EQ(2u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(7u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  views::MenuItemView* d1_flyout_tab =
      FindMenuItemByTitle(flyouts[0], u"D1 Tab 5");
  ASSERT_TRUE(d1_flyout_tab);
  ASSERT_TRUE(flyouts[1]->HasSubmenu());
  EXPECT_EQ(7u, flyouts[1]->GetSubmenu()->GetMenuItems().size());
  views::MenuItemView* d0_second_flyout_tab =
      FindMenuItemByTitle(flyouts[1], u"D0 Tab 5");
  ASSERT_TRUE(d0_second_flyout_tab);
  auto* app_menu = static_cast<AppMenu*>(root->GetDelegate());
  ASSERT_TRUE(app_menu);
  const int d0_second_flyout_tab_command = d0_second_flyout_tab->GetCommand();
  EXPECT_TRUE(app_menu->HasCommandIdForTesting(d0_second_flyout_tab_command));

  // Execute a command on a rebuilt overflow flyout tab.
  const int initial_tab_count = browser()->GetTabStripModel()->count();
  app_menu_test_accessor().ExecuteCommand(d1_flyout_tab->GetCommand(),
                                          /*mouse_event_flags=*/0);
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());

  // Shrink back from 2 -> 1 device live so stale command IDs from the 2-device
  // layout (including its nested flyout items) are erased cleanly.
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
          ->GetOpenTabsUIDelegate();
  ASSERT_TRUE(open_tabs);
  open_tabs->DeleteForeignSession(
      "session_tag" + base::NumberToString(helper.GetSessionID(1).id()));

  EXPECT_FALSE(app_menu->HasCommandIdForTesting(d0_second_flyout_tab_command));
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 9"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 10"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 0"));
  EXPECT_TRUE(find_flyouts(7).empty());
  flyouts = find_flyouts(2);
  ASSERT_EQ(1u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(2u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  views::MenuItemView* d0_flyout_tab =
      FindMenuItemByTitle(flyouts[0], u"D0 Tab 10");
  ASSERT_TRUE(d0_flyout_tab);
  const int d0_flyout_tab_command = d0_flyout_tab->GetCommand();
  EXPECT_TRUE(app_menu->HasCommandIdForTesting(d0_flyout_tab_command));
  app_menu_test_accessor().ExecuteCommand(d0_flyout_tab_command,
                                          /*mouse_event_flags=*/0);
  EXPECT_EQ(initial_tab_count + 2, browser()->GetTabStripModel()->count());

  // Shrink from 1 -> 0 devices live.
  open_tabs->DeleteForeignSession(
      "session_tag" + base::NumberToString(helper.GetSessionID(0).id()));
  EXPECT_FALSE(app_menu->HasCommandIdForTesting(d0_flyout_tab_command));
  std::vector<std::u16string> expected_titles;
  if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
    expected_titles = {
        l10n_util::GetStringUTF16(
            IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE),
        l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE)};
  }
  std::vector<std::u16string> titles;
  if (other_device_tabs_item->HasSubmenu()) {
    for (views::MenuItemView* item :
         other_device_tabs_item->GetSubmenu()->GetMenuItems()) {
      titles.push_back(item->title());
    }
  }
  EXPECT_THAT(titles, testing::ElementsAreArray(expected_titles));

  app_menu_test_accessor().CloseMenu();
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuOpenMetrics) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  base::HistogramTester histogram_tester;
  app_menu_test_accessor().ShowMenu(views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(app_menu_test_accessor().IsMenuShowing());

  views::MenuItemView* root = app_menu_test_accessor().GetRootMenuItemView();
  ASSERT_TRUE(root);
  auto* app_menu = static_cast<AppMenu*>(root->GetDelegate());
  ASSERT_TRUE(app_menu);

  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(AppMenuModel::kOtherDeviceTabsMenuPlaceholder);
  ASSERT_TRUE(other_device_tabs_item);

  app_menu->WillShowMenu(other_device_tabs_item);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_OTHER_DEVICE_TABS, 1);

  app_menu->WillShowMenu(other_device_tabs_item);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_OTHER_DEVICE_TABS, 2);

  app_menu_test_accessor().CloseMenu();
}

class AppMenuOtherDeviceTabsVisibilityBrowserTest
    : public AppMenuOtherDeviceTabsBrowserTest {
 public:
  AppMenuOtherDeviceTabsVisibilityBrowserTest() {
    visibility_feature_list_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsVisibilityBrowserTest,
                       InvokeUi_other_device_tabs_with_devices) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();
  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.SetSessionName(0, "Laptop");
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(1), u"Tab 1");
  helper.AddTabWithInfo(0, 0, now - base::Minutes(2), u"Tab 2");
  helper.ExportToSessionSync(sync_processor.get());
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsVisibilityBrowserTest,
                       InvokeUi_other_device_tabs_no_devices) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();
  RecentTabsBuilderTestHelper().ExportToSessionSync(sync_processor.get());
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsVisibilityBrowserTest,
                       InvokeUi_other_device_tabs_all_hidden) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();
  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.SetSessionName(0, "Laptop");
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(1), u"Tab 1");
  helper.ExportToSessionSync(sync_processor.get());
  sync_sessions::SessionSyncPrefs(browser()->GetProfile()->GetPrefs())
      .SetSessionVisibility(
          "session_tag" + base::NumberToString(helper.GetSessionID(0).id()),
          sync_sessions::SessionVisibility::kHidden);
  ShowAndVerifyUi();
}

}  // namespace
