// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/content_settings/core/common/features.h"
#include "content/public/test/browser_test.h"


class SettingsFocusTest : public WebUIMochaFocusTest {
 protected:
  SettingsFocusTest() { set_test_loader_host(chrome::kChromeUISettingsHost); }
};

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, ContactInfoPageFocus) {
  RunTest("settings/contact_info_page_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, ControlsFocus) {
  RunTest("settings/controls_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, DeepLink) {
  RunTest("settings/deep_link_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, DownloadsPage) {
  RunTest("settings/downloads_page_test.js",
          "runMochaSuite('DownloadsPageFocus')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, FocusListContainer) {
  RunTest("settings/focus_list_container_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, PaymentsPageInteractive) {
  RunTest("settings/payments_page_interactive_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, PaymentsPageFocus) {
  RunTest("settings/payments_page_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, PerformancePageIndex) {
  RunTest("settings/performance_page_index_test.js",
          "runMochaSuite('PerformancePageIndexFocus')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SettingsMain) {
  RunTest("settings/settings_main_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SettingsViewMixinLit) {
  RunTest("settings/settings_view_mixin_lit_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, Subpage) {
  RunTest("settings/settings_subpage_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SyncPage) {
  RunTest("settings/people_page_sync_page_interactive_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SecureDns) {
  RunTest("settings/security/secure_dns_interactive_test.js", "mocha.run()");
}
#endif

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, StartupUrlsPage) {
  RunTest("settings/startup_urls_page_focus_test.js", "mocha.run()");
}

#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SettingsFocusTest, EditDictionaryPage) {
  RunTest("settings/edit_dictionary_page_test.js",
          "runMochaSuite('EditDictionaryPageFocus')");
}
#endif

// Times out on Mac. See https://crbug.com/40679346.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SettingsUIToolbarAndDrawer DISABLED_SettingsUIToolbarAndDrawer
#else
#define MAYBE_SettingsUIToolbarAndDrawer SettingsUIToolbarAndDrawer
#endif
IN_PROC_BROWSER_TEST_F(SettingsFocusTest, MAYBE_SettingsUIToolbarAndDrawer) {
  RunTest("settings/settings_ui_test.js",
          "runMochaSuite('SettingsUIToolbarAndDrawer')");
}

// Times out on Mac. See https://crbug.com/40679346.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SettingsUISearch DISABLED_SettingsUISearch
#else
#define MAYBE_SettingsUISearch SettingsUISearch
#endif
IN_PROC_BROWSER_TEST_F(SettingsFocusTest, MAYBE_SettingsUISearch) {
  RunTest("settings/settings_ui_test.js", "runMochaSuite('SettingsUISearch')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SettingsSearch2026) {
  RunTest("settings/settings_ui_test.js",
          "runMochaSuite('SettingsSearch2026')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, Menu) {
  RunTest("settings/settings_menu_interactive_ui_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, AllSites) {
  RunTest("settings/all_sites_test.js", "runMochaSuite('AllSitesFocus')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, ChooserExceptionListEntry) {
  RunTest("settings/chooser_exception_list_entry_test.js",
          "runMochaSuite('ChooserExceptionListEntryFocus')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, SiteList) {
  RunTest("settings/site_list_test.js", "runMochaSuite('SiteListFocus')");
}

IN_PROC_BROWSER_TEST_F(SettingsFocusTest, ZoomLevels) {
  RunTest("settings/zoom_levels_test.js", "runMochaSuite('ZoomLevelsFocus')");
}

class SettingsGlicSubpageFocusTest : public SettingsFocusTest {
 public:
  SettingsGlicSubpageFocusTest() = default;

 private:
  glic::GlicTestEnvironment glic_test_env_;
};

// TODO(crbug.com/424864547): Investigate flakiness and enable on Mac64 and
// Win64.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#define MAYBE_GlicSubpageFocus DISABLED_GlicSubpageFocus
#else
#define MAYBE_GlicSubpageFocus GlicSubpageFocus
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(SettingsGlicSubpageFocusTest, MAYBE_GlicSubpageFocus) {
  RunTest("settings/glic_subpage_focus_test.js", "mocha.run()");
}
