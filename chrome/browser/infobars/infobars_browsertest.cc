// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/buildflags.h"
#include "chrome/browser/devtools/devtools_infobar_delegate.h"
#include "chrome/browser/extensions/api/debugger/extension_dev_tools_infobar_delegate.h"
#include "chrome/browser/extensions/api/messaging/incognito_connectability_infobar_delegate.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/theme_installed_infobar_delegate.h"
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/browser/infobars/test_support/infobar_observer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/installation_error_infobar_delegate.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_navigation_observer.h"
#include "chrome/browser/ui/page_info/page_info_infobar_delegate.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/startup/automation_infobar_delegate.h"
#include "chrome/browser/ui/startup/bad_flags_prompt.h"
#include "chrome/browser/ui/startup/google_api_keys_infobar_delegate.h"
#include "chrome/browser/ui/startup/obsolete_system_infobar_delegate.h"
#include "chrome/browser/ui/startup/oscryptasync_availability_infobar_delegate.h"
#include "chrome/browser/ui/tab_sharing/mock_tab_sharing_ui.h"
#include "chrome/browser/ui/tab_sharing/tab_sharing_infobar_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_infobar.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/views/js_optimization/js_optimizations_infobar_delegate.h"
#include "chrome/browser/ui/views/site_data/page_specific_site_data_dialog_controller.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/session_restore_infobar/session_restore_infobar_manager.h"
#endif
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/crx_file/crx_verifier.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/common/buildflags.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/crx_installer.h"
#include "extensions/browser/extension_dialog_auto_confirm.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/sandboxed_unpacker.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/strings/grit/extensions_strings.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "sandbox/policy/switches.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/api/identity/web_auth_flow.h"
#include "chrome/browser/extensions/api/identity/web_auth_flow_info_bar_delegate.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/startup/default_browser_prompt/default_browser_infobar_delegate.h"
#endif

#if BUILDFLAG(IS_MAC) && BUILDFLAG(ENABLE_UPDATER)
#include "chrome/browser/ui/cocoa/keystone_infobar_delegate.h"
#endif

using extensions::InstallPromptData;

class InfoBarsTest : public InProcessBrowserTest {
 protected:
  InfoBarsTest() = default;

  void InstallExtension(const char* filename) {
    base::FilePath path = chrome_test_utils::GetTestFilePath(
        base::FilePath().AppendASCII("extensions"),
        base::FilePath().AppendASCII(filename));
    extensions::TestExtensionRegistryObserver observer(
        extensions::ExtensionRegistry::Get(browser()->GetProfile()));

    std::unique_ptr<ExtensionInstallPrompt> client(new ExtensionInstallPrompt(
        browser()->tab_strip_model()->GetActiveWebContents(),
        std::make_unique<InstallPromptData>(
            InstallPromptData::UNSET_PROMPT_TYPE)));
    scoped_refptr<extensions::CrxInstaller> installer(
        extensions::CrxInstaller::Create(browser()->GetProfile(),
                                         std::move(client)));
    installer->InstallCrx(path);

    observer.WaitForExtensionLoaded();
  }
};

IN_PROC_BROWSER_TEST_F(InfoBarsTest, TestInfoBarsCloseOnNewTheme) {
  extensions::SandboxedUnpacker::ScopedVerifierFormatOverrideForTest
      verifier_format_override(crx_file::VerifierFormat::CRX3);
  extensions::ScopedTestDialogAutoConfirm auto_confirm(
      extensions::ScopedTestDialogAutoConfirm::ACCEPT);
  ASSERT_TRUE(embedded_test_server()->Start());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  infobars::ContentInfoBarManager* infobar_manager1 =
      infobars::ContentInfoBarManager::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents());

  // Adding a theme should create an infobar.
  {
    InfoBarObserver observer(infobar_manager1,
                             InfoBarObserver::Type::kInfoBarAdded);
    InstallExtension("theme.crx");
    observer.Wait();
    EXPECT_EQ(1u, infobar_manager1->infobars().size());
  }

  infobars::ContentInfoBarManager* infobar_manager2 = nullptr;

  // Adding a theme in a new tab should close the old tab's infobar.
  {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), embedded_test_server()->GetURL("/simple.html"),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    infobar_manager2 = infobars::ContentInfoBarManager::FromWebContents(
        browser()->tab_strip_model()->GetActiveWebContents());
    InfoBarObserver observer_added(infobar_manager2,
                                   InfoBarObserver::Type::kInfoBarAdded);
    InfoBarObserver observer_removed(infobar_manager1,
                                     InfoBarObserver::Type::kInfoBarRemoved);
    InstallExtension("theme2.crx");
    observer_removed.Wait();
    observer_added.Wait();
    EXPECT_EQ(0u, infobar_manager1->infobars().size());
    EXPECT_EQ(1u, infobar_manager2->infobars().size());
  }

  // Switching back to the default theme should close the infobar.
  {
    InfoBarObserver observer(infobar_manager2,
                             InfoBarObserver::Type::kInfoBarRemoved);
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->UseDefaultTheme();
    observer.Wait();
    EXPECT_EQ(0u, infobar_manager2->infobars().size());
  }
}

class InfoBarUiTest : public TestInfoBar,
                      public testing::WithParamInterface<bool> {
 public:
  InfoBarUiTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeatureWithParameters(
          infobars::kCentralizedInfoBarFramework,
          {{"MigratedAlternateNav", "true"},
           {"MigratedCollectedCookies", "true"},
           {"MigratedFileAccessDisabled", "true"},
           {"MigratedPageInfo", "true"},
           {"MigratedGoogleApiKeys", "true"},
           {"MigratedKeystonePromotion", "true"},
           {"MigratedObsoleteSystem", "true"},
           {"MigratedThemeInstalled", "true"},
           {"MigratedExtensionDevTools", "true"},
           {"MigratedAutomation", "true"},
           {"MigratedBadFlags", "true"},
           {"MigratedJsOptimizations", "true"},
           {"MigratedWebAuthFlow", "true"}});
    } else {
      feature_list_.InitAndDisableFeature(
          infobars::kCentralizedInfoBarFramework);
    }
  }

  InfoBarUiTest(const InfoBarUiTest&) = delete;
  InfoBarUiTest& operator=(const InfoBarUiTest&) = delete;

  // TestInfoBar:
  void ShowUi(const std::string& name) override;
  bool VerifyUi() override;

  // InProcessBrowserTest:
  void TearDownOnMainThread() override;

 private:
  using IBD = infobars::InfoBarDelegate;

  base::test::ScopedFeatureList feature_list_;
  MockTabSharingUI mock_tab_sharing_ui_views_;

  // Held for the lifetime of the test so the extension devtools infobar does
  // not autoclose while the test is still verifying it. See ShowUi().
  base::CallbackListSubscription extension_dev_tools_subscription_;
};

void InfoBarUiTest::ShowUi(const std::string& name) {
  if (name == "multiple_infobars") {
    ShowUi("dev_tools");
    ShowUi("extension_dev_tools");
    ShowUi("incognito_connectability");
    ShowUi("theme_installed");
    return;
  }

  constexpr auto kIdentifiers =
      base::MakeFixedFlatMap<std::string_view, IBD::InfoBarIdentifier>({
          {"alternate_nav", IBD::ALTERNATE_NAV_INFOBAR_DELEGATE},
          {"dev_tools", IBD::DEV_TOOLS_INFOBAR_DELEGATE},
          {"extension_dev_tools", IBD::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE},
          {"incognito_connectability",
           IBD::INCOGNITO_CONNECTABILITY_INFOBAR_DELEGATE},
          {"theme_installed", IBD::THEME_INSTALLED_INFOBAR_DELEGATE},
          {"file_access_disabled", IBD::FILE_ACCESS_DISABLED_INFOBAR_DELEGATE},
          {"keystone_promotion", IBD::KEYSTONE_PROMOTION_INFOBAR_DELEGATE_MAC},
          {"collected_cookies", IBD::COLLECTED_COOKIES_INFOBAR_DELEGATE},
          {"js_optimizations", IBD::JS_OPTIMIZATIONS_INFOBAR_DELEGATE},
          {"installation_error", IBD::INSTALLATION_ERROR_INFOBAR_DELEGATE},
          {"bad_flags", IBD::BAD_FLAGS_INFOBAR_DELEGATE},
          {"default_browser", IBD::DEFAULT_BROWSER_INFOBAR_DELEGATE},
          {"google_api_keys", IBD::GOOGLE_API_KEYS_INFOBAR_DELEGATE},
          {"obsolete_system", IBD::OBSOLETE_SYSTEM_INFOBAR_DELEGATE},
          {"oscryptasync_availability",
           IBD::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE},
          {"page_info", IBD::PAGE_INFO_INFOBAR_DELEGATE},
          {"automation", IBD::AUTOMATION_INFOBAR_DELEGATE},
          {"tab_sharing", IBD::TAB_SHARING_INFOBAR_DELEGATE},
#if BUILDFLAG(ENABLE_EXTENSIONS)
          {"web_auth_flow", IBD::EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE},
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
          {"session_restore", IBD::SESSION_RESTORE_INFOBAR_DELEGATE},
#endif

      });
  const auto id_entry = kIdentifiers.find(name);
  if (id_entry == kIdentifiers.end()) {
    ADD_FAILURE() << "Unexpected infobar " << name;
    return;
  }
  const auto infobar_identifier = id_entry->second;
  AddExpectedInfoBar(infobar_identifier);
  switch (infobar_identifier) {
    case IBD::ALTERNATE_NAV_INFOBAR_DELEGATE: {
      AutocompleteMatch match;
      match.destination_url = GURL("http://intranetsite/");
      ChromeOmniboxNavigationObserver::ShowAlternativeNavInfoBar(
          GetWebContents(), std::u16string(), match,
          GURL("http://example.test/"));
      break;
    }

    case IBD::DEV_TOOLS_INFOBAR_DELEGATE:
      DevToolsInfoBarDelegate::Create(
          l10n_util::GetStringFUTF16(
              IDS_DEV_TOOLS_CONFIRM_ADD_FILE_SYSTEM_MESSAGE, u"file_path"),
          base::DoNothing());
      break;

    case IBD::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::
                  EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE)) {
        if (auto* browser_infobar_manager =
                infobars::BrowserInfoBarManager::From(g_browser_process)) {
          infobars::InfoBarShowParams params;
          params.message_text = l10n_util::GetStringFUTF16(
              IDS_DEV_TOOLS_INFOBAR_LABEL, u"Extension");
          browser_infobar_manager->ShowGlobally(
              infobars::InfoBarDelegate::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE,
              std::move(params));
        }
      } else {
        extension_dev_tools_subscription_ =
            extensions::ExtensionDevToolsInfoBarDelegate::Create(
                "id", "Extension", base::DoNothing());
      }
      break;

    case IBD::INCOGNITO_CONNECTABILITY_INFOBAR_DELEGATE: {
      extensions::IncognitoConnectabilityInfoBarDelegate::Create(
          GetInfoBarManager(),
          l10n_util::GetStringFUTF16(
              IDS_EXTENSION_PROMPT_EXTENSION_CONNECT_FROM_INCOGNITO,
              u"http://example.com", u"Test Extension"),
          base::DoNothing());
      break;
    }

    case IBD::THEME_INSTALLED_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::THEME_INSTALLED_INFOBAR_DELEGATE)) {
        ThemeService::ShowThemeInstalledInfoBar(
            browser()->GetProfile(), "New Theme", "id",
            std::make_unique<ThemeService::ThemeReinstaller>(
                browser()->GetProfile(), base::OnceClosure()));
      } else {
        ThemeInstalledInfoBarDelegate::Create(
            GetInfoBarManager(),
            ThemeServiceFactory::GetForProfile(browser()->GetProfile()),
            "New Theme", "id",
            std::make_unique<ThemeService::ThemeReinstaller>(
                browser()->GetProfile(), base::OnceClosure()));
      }
      break;

    case IBD::FILE_ACCESS_DISABLED_INFOBAR_DELEGATE:
      ChromeSelectFilePolicy(GetWebContents()).SelectFileDenied();
      break;

    case IBD::KEYSTONE_PROMOTION_INFOBAR_DELEGATE_MAC:
#if BUILDFLAG(IS_MAC) && BUILDFLAG(ENABLE_UPDATER)
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::
                  KEYSTONE_PROMOTION_INFOBAR_DELEGATE_MAC)) {
        auto* browser_infobar_manager =
            infobars::BrowserInfoBarManager::From(g_browser_process);
        CHECK(browser_infobar_manager);
        browser_infobar_manager->ShowGlobally(
            infobars::InfoBarDelegate::KEYSTONE_PROMOTION_INFOBAR_DELEGATE_MAC);
      } else {
        KeystonePromotionInfoBarDelegate::Create(GetWebContents());
      }
#else
      ADD_FAILURE() << "This infobar is not supported on this OS.";
#endif
      break;

    case IBD::COLLECTED_COOKIES_INFOBAR_DELEGATE:
      PageSpecificSiteDataDialogController::ShowInfoBar(GetWebContents());
      break;

    case IBD::JS_OPTIMIZATIONS_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::JS_OPTIMIZATIONS_INFOBAR_DELEGATE)) {
        auto* browser_infobar_manager =
            infobars::BrowserInfoBarManager::From(g_browser_process);
        CHECK(browser_infobar_manager);
        browser_infobar_manager->Show(
            GetTab(),
            infobars::InfoBarDelegate::JS_OPTIMIZATIONS_INFOBAR_DELEGATE);
      } else {
        JsOptimizationsInfoBarDelegate::Create(GetInfoBarManager());
      }
      break;

    case IBD::INSTALLATION_ERROR_INFOBAR_DELEGATE: {
      const std::u16string msg =
          l10n_util::GetStringUTF16(IDS_EXTENSION_INSTALL_DISALLOWED_ON_SITE);
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::INSTALLATION_ERROR_INFOBAR_DELEGATE)) {
        infobars::InfoBarShowParams params;
        params.message_text = msg;
        params.link_text = l10n_util::GetStringUTF16(IDS_LEARN_MORE);
        infobars::BrowserInfoBarManager::From(g_browser_process)
            ->Show(
                browser()->GetTabStripModel()->GetActiveTab(),
                infobars::InfoBarDelegate::INSTALLATION_ERROR_INFOBAR_DELEGATE,
                std::move(params));
      } else {
        InstallationErrorInfoBarDelegate::Create(
            GetInfoBarManager(),
            extensions::CrxInstallError(
                extensions::CrxInstallErrorType::OTHER,
                extensions::CrxInstallErrorDetail::OFFSTORE_INSTALL_DISALLOWED,
                msg));
      }
      break;
    }

    case IBD::BAD_FLAGS_INFOBAR_DELEGATE:
      ShowBadFlagsInfoBar(GetWebContents(), IDS_BAD_FLAGS_WARNING_MESSAGE,
                          sandbox::policy::switches::kNoSandbox);
      break;

    case IBD::DEFAULT_BROWSER_INFOBAR_DELEGATE:
#if BUILDFLAG(IS_CHROMEOS)
      ADD_FAILURE() << "This infobar is not supported on this OS.";
#else
      DefaultBrowserInfoBarDelegate::Create(GetInfoBarManager(),
                                            browser()->GetProfile(),
                                            /*can_pin_to_taskbar=*/false);
#endif
      break;

    case IBD::GOOGLE_API_KEYS_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::GOOGLE_API_KEYS_INFOBAR_DELEGATE)) {
        if (auto* browser_infobar_manager =
                infobars::BrowserInfoBarManager::From(g_browser_process)) {
          browser_infobar_manager->Show(
              GetTab(),
              infobars::InfoBarDelegate::GOOGLE_API_KEYS_INFOBAR_DELEGATE);
        }
      } else {
        GoogleApiKeysInfoBarDelegate::Create(GetInfoBarManager());
      }
      break;

    case IBD::OBSOLETE_SYSTEM_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::OBSOLETE_SYSTEM_INFOBAR_DELEGATE)) {
        if (auto* browser_infobar_manager =
                infobars::BrowserInfoBarManager::From(g_browser_process)) {
          browser_infobar_manager->Show(
              GetTab(),
              infobars::InfoBarDelegate::OBSOLETE_SYSTEM_INFOBAR_DELEGATE);
        }
      } else {
        ObsoleteSystemInfoBarDelegate::Create(GetInfoBarManager());
      }
      break;

    case IBD::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              IBD::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE)) {
        if (auto* browser_infobar_manager =
                infobars::BrowserInfoBarManager::From(g_browser_process)) {
          browser_infobar_manager->Show(
              GetTab(), IBD::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE);
        }
      } else {
        OSCryptAsyncAvailabilityInfoBarDelegate::Create(GetInfoBarManager());
      }
      break;

    case IBD::PAGE_INFO_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE)) {
        auto* browser_infobar_manager =
            infobars::BrowserInfoBarManager::From(g_browser_process);
        if (browser_infobar_manager) {
          browser_infobar_manager->Show(
              GetTab(), infobars::InfoBarDelegate::PAGE_INFO_INFOBAR_DELEGATE);
        }
      } else {
        PageInfoInfoBarDelegate::Create(GetInfoBarManager());
      }
      break;

    case IBD::AUTOMATION_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(IBD::AUTOMATION_INFOBAR_DELEGATE)) {
        infobars::BrowserInfoBarManager::From(g_browser_process)
            ->ShowGlobally(IBD::AUTOMATION_INFOBAR_DELEGATE);
      } else {
        AutomationInfoBarDelegate::Create();
      }
      break;

    case IBD::TAB_SHARING_INFOBAR_DELEGATE:
      TabSharingInfoBarDelegate::Create(
          /*infobar_manager=*/GetInfoBarManager(),
          /*old_infobar=*/nullptr,
          /*shared_tab_id=*/content::GlobalRenderFrameHostId(),
          /*capturer_id=*/content::GlobalRenderFrameHostId(),
          /*shared_tab_name=*/u"example.com",
          /*capturer_name=*/u"application.com",
          /*web_contents=*/nullptr,
          /*role=*/TabSharingInfoBarDelegate::TabRole::kOtherTab,
          /*share_this_tab_instead_button_state=*/
          TabSharingInfoBarDelegate::ButtonState::ENABLED,
          /*captured_surface_control_active=*/false,
          /*ui=*/&mock_tab_sharing_ui_views_,
          TabSharingInfoBarDelegate::TabShareType::CAPTURE);
      break;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    case IBD::SESSION_RESTORE_INFOBAR_DELEGATE:
      session_restore_infobar::SessionRestoreInfoBarManager::GetInstance()
          ->ShowInfoBar(*browser()->GetProfile(),
                        session_restore_infobar::InfobarMessageType::
                            kTurnOffFromRestart);
      break;
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
    case IBD::EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE:
      if (infobars::IsInfoBarMigrated(
              infobars::InfoBarDelegate::
                  EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE)) {
        auto* browser_infobar_manager =
            infobars::BrowserInfoBarManager::From(g_browser_process);
        CHECK(browser_infobar_manager);

        infobars::InfoBarShowParams params;
        params.substitutions = {
            MessageSubstitution(u"Test Extension", /*is_link=*/false,
                                /*accessible_name=*/std::nullopt)};
        browser_infobar_manager->Show(
            GetTab(),
            infobars::InfoBarDelegate::
                EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE,
            std::move(params));
      } else {
        extensions::WebAuthFlowInfoBarDelegate::Create(GetWebContents(),
                                                       "Test Extension");
      }
      break;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

    default:
      ADD_FAILURE() << "Unhandled infobar " << name;
      break;
  }
}

void InfoBarUiTest::TearDownOnMainThread() {
  extension_dev_tools_subscription_ = {};
  TestInfoBar::TearDownOnMainThread();
}

bool InfoBarUiTest::VerifyUi() {
  const auto* const test_info =
      testing::UnitTest::GetInstance()->current_test_info();
  return TestInfoBar::VerifyUi() &&
         (VerifyPixelUi(BrowserView::GetBrowserViewForBrowser(browser())
                            ->infobar_container(),
                        test_info->test_suite_name(),
                        test_info->name()) != ui::test::ActionResult::kFailed);
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_alternate_nav) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(IS_WIN)
// TODO(crbug.com/40261456): This test case has been frequently failing on
// "Win10 Tests x64" since 2024-05-08.
#define MAYBE_InvokeUi_dev_tools DISABLED_InvokeUi_dev_tools
#else
#define MAYBE_InvokeUi_dev_tools InvokeUi_dev_tools
#endif
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, MAYBE_InvokeUi_dev_tools) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_extension_dev_tools) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_incognito_connectability) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_theme_installed) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_file_access_disabled) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(IS_MAC) && BUILDFLAG(ENABLE_UPDATER)
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_keystone_promotion) {
  ShowAndVerifyUi();
}
#endif

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_collected_cookies) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_js_optimizations) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_installation_error) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_bad_flags) {
  ShowAndVerifyUi();
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_default_browser) {
  ShowAndVerifyUi();
}
#endif

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_google_api_keys) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_obsolete_system) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_oscryptasync_availability) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_page_info) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_session_restore) {
  ShowAndVerifyUi();
}
#endif

#if BUILDFLAG(IS_WIN)
// TODO(crbug.com/40261456): This test case has been frequently failing on
// "Win10 Tests x64" since 2024-05-08.
#define MAYBE_InvokeUi_automation DISABLED_InvokeUi_automation
#else
#define MAYBE_InvokeUi_automation InvokeUi_automation
#endif
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, MAYBE_InvokeUi_automation) {
  ShowAndVerifyUi();
}

// Consistently failing on Windows https://crbug.com/40921752.
#if BUILDFLAG(IS_WIN)
#define MAYBE_InvokeUi_tab_sharing DISABLED_InvokeUi_tab_sharing
#else
#define MAYBE_InvokeUi_tab_sharing InvokeUi_tab_sharing
#endif
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, MAYBE_InvokeUi_tab_sharing) {
  ShowAndVerifyUi();
}

// Consistently failing on Windows https://crbug.com/40921752.
#if BUILDFLAG(IS_WIN)
#define MAYBE_InvokeUi_multiple_infobars DISABLED_InvokeUi_multiple_infobars
#else
#define MAYBE_InvokeUi_multiple_infobars InvokeUi_multiple_infobars
#endif
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, MAYBE_InvokeUi_multiple_infobars) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
IN_PROC_BROWSER_TEST_P(InfoBarUiTest, InvokeUi_web_auth_flow) {
  ShowAndVerifyUi();
}
#endif

INSTANTIATE_TEST_SUITE_P(All,
                         InfoBarUiTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Migrated" : "Legacy";
                         });
