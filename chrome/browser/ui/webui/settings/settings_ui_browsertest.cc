// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/settings_ui.h"

#include <string>

#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/settings_search.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/core/browser/payments/payments_service_url.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/prefs/pref_service.h"
#include "components/sync/base/command_line_switches.h"
#include "components/sync/base/features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

using SettingsUITest = InProcessBrowserTest;

using ::testing::_;
using ui_test_utils::NavigateToURL;

IN_PROC_BROWSER_TEST_F(SettingsUITest, ViewSourceDoesntCrash) {
  ASSERT_TRUE(NavigateToURL(
      browser(),
      GURL(content::kViewSourceScheme + std::string(":") +
           chrome::kChromeUISettingsURL + std::string("strings.js"))));
}

// Catch lifetime issues in message handlers. There was previously a problem
// with PrefMember calling Init again after Destroy.
IN_PROC_BROWSER_TEST_F(SettingsUITest, ToggleJavaScript) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  const auto& handlers = *browser()
                              ->GetTabStripModel()
                              ->GetActiveWebContents()
                              ->GetWebUI()
                              ->GetHandlersForTesting();

  for (const std::unique_ptr<content::WebUIMessageHandler>& handler :
       handlers) {
    handler->AllowJavascriptForTesting();
    handler->DisallowJavascript();
    handler->AllowJavascriptForTesting();
  }
}

IN_PROC_BROWSER_TEST_F(SettingsUITest, TriggerHappinessTrackingSurveys) {
  MockHatsService* mock_hats_service_ = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          browser()->GetProfile(), base::BindRepeating(&BuildMockHatsService)));
  EXPECT_CALL(*mock_hats_service_,
              LaunchDelayedSurveyForWebContents(kHatsSurveyTriggerSettings, _,
                                                _, _, _, _, _, _, _, _));
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));
  base::RunLoop().RunUntilIdle();
}

// Test fixture for testing the kDisableSync flag.
class SettingsUITestDisableSync : public SettingsUITest {
 public:
  SettingsUITestDisableSync() {
    std::vector<base::test::FeatureRef> enabled_features;
#if !BUILDFLAG(IS_CHROMEOS)
    enabled_features.push_back(syncer::kUnoPhase2FollowUp);
#endif
    scoped_feature_list_.InitWithFeatures(enabled_features,
                                          /*disabled_features=*/{});
  }

  void SetUp() override {
    // Append the switch *before* the profile is built.
    base::CommandLine::ForCurrentProcess()->AppendSwitch(syncer::kDisableSync);
    SettingsUITest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Regression test for crbug.com/484893496 and crbug.com/578427565.
// Checks that opening Settings when SyncService is null does not crash or log
// console errors (e.g. from an unbound BatchUploadPromoHandler Mojo pipe).
IN_PROC_BROWSER_TEST_F(
    SettingsUITestDisableSync,
    CreateBatchUploadPromoHandlerWithoutSyncServiceDoesNotCrash) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContentsConsoleObserver console_observer(web_contents);
  console_observer.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));

  ASSERT_TRUE(
      NavigateToURL(browser(), GURL(base::StrCat({chrome::kChromeUISettingsURL,
                                                  chrome::kPeopleSubPage}))));

  ASSERT_EQ(nullptr,
            SyncServiceFactory::GetForProfile(browser()->GetProfile()));

  // Wait for sync controls to load which would initialize the batch upload
  // service if the sync service was not null.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              R"((async () => {
                           await customElements.whenDefined(
                               'settings-sync-controls');
                           await new Promise(r => setTimeout(r, 0));
                         })())"));

  EXPECT_FALSE(
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getBoolean('showBatchUploadPromo'))")
          .ExtractBool());

  // Also navigate to the account subpage where the batch upload promo is
  // initialized, and verify no console errors or service creation occur.
  ASSERT_TRUE(
      NavigateToURL(browser(), GURL(base::StrCat({chrome::kChromeUISettingsURL,
                                                  chrome::kAccountSubPage}))));
  ASSERT_TRUE(content::ExecJs(web_contents,
                              R"((async () => {
                           await customElements.whenDefined(
                               'settings-sync-controls');
                           await new Promise(r => setTimeout(r, 0));
                         })())"));

  EXPECT_EQ(nullptr,
            BatchUploadServiceFactory::GetForProfile(browser()->GetProfile(),
                                                     /*create=*/false));
  EXPECT_TRUE(console_observer.messages().empty())
      << "Unexpected console error: " << console_observer.GetMessageAt(0);
}

IN_PROC_BROWSER_TEST_F(SettingsUITest, GoogleSearchAiModeWorkspaceUrl) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Evaluate the loadTimeData string in settings page using dynamic import.
  std::string url_val =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('googleSearchAiModeWorkspaceUrl'))")
          .ExtractString();

  EXPECT_EQ(url_val, "https://myactivity.google.com/search-services/apps");
}

IN_PROC_BROWSER_TEST_F(SettingsUITest, GoogleSearchAiModeRestrictedUrl) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Evaluate the loadTimeData string in settings page using dynamic import.
  std::string url_val =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('googleSearchAiModeRestrictedUrl'))")
          .ExtractString();

  EXPECT_EQ(url_val, "https://myactivity.google.com/myactivity");
}

struct GmailOtpFillingTestParam {
  std::string test_name;
  bool actor_otp_enabled = false;
  bool autofill_otp_suggestions_enabled = false;
  bool expected_toggle_enabled = false;
};

// Tests that the Gmail OTP filling settings toggle is available when either
// Actor OTP filling or Autofill Gmail OTP suggestions is enabled.
class SettingsUIGmailOtpFillingTest
    : public SettingsUITest,
      public testing::WithParamInterface<GmailOtpFillingTestParam> {
 public:
  SettingsUIGmailOtpFillingTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kGlicActorAutofillOneTimePassword,
          GetParam().actor_otp_enabled},
         {autofill::features::kAutofillShowGmailOtpSuggestions,
          GetParam().autofill_otp_suggestions_enabled}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(SettingsUIGmailOtpFillingTest, ToggleAvailability) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  EXPECT_EQ(GetParam().expected_toggle_enabled,
            content::EvalJs(
                web_contents,
                "import('chrome://resources/js/load_time_data.js').then(m => "
                "m.loadTimeData.getBoolean('autofillGmailOtpFillingEnabled'))")
                .ExtractBool());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SettingsUIGmailOtpFillingTest,
    testing::Values(GmailOtpFillingTestParam{"BothDisabled", false, false,
                                             false},
                    GmailOtpFillingTestParam{"ActorOtpOnly", true, false, true},
                    GmailOtpFillingTestParam{"AutofillOtpSuggestionsOnly",
                                             false, true, true},
                    GmailOtpFillingTestParam{"BothEnabled", true, true, true}),
    [](const testing::TestParamInfo<GmailOtpFillingTestParam>& info) {
      return info.param.test_name;
    });

class SettingsUITestGlicDisabledButAnchored : public SettingsUITest {
 public:
  SettingsUITestGlicDisabledButAnchored() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicAnchorEntryPointForOnboardedUsers},  // Enabled
        {features::kGlic}                                    // Disabled
    );
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsUITestGlicDisabledButAnchored, DoesNotCrash) {
  // Set Glic as completed onboarding.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      glic::prefs::kGlicCompletedFre,
      static_cast<int>(glic::prefs::FreStatus::kCompleted));

  // Navigate to Settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Check that the Glic settings section is hidden because the killswitch
  // (kGlic) is disabled.
  std::string ai_settings_section =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('aiSettingsSection'))")
          .ExtractString();

  EXPECT_EQ("", ai_settings_section);
}

class SettingsUIWalletReminderNoticeTest : public SettingsUITest {
 public:
  SettingsUIWalletReminderNoticeTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableWalletReminderNotice},
        /*disabled_features=*/
        {autofill::features::kAutofillEnableWalletDirectOffers,
         autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsUIWalletReminderNoticeTest,
                       ManageCreditCardsLabel) {
  // Navigate to settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Retrieve the string added to loadTimeData.
  std::string label =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('manageCreditCardsLabel'))")
          .ExtractString();

  std::string expected_label = base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
      IDS_SETTINGS_PAYMENTS_MANAGE_WALLET_DATA,
      base::UTF8ToUTF16(autofill::payments::GetManageSettingsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManageInstrumentsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManagePassesUrl().spec())));

  EXPECT_EQ(label, expected_label);
}

class SettingsUIWalletDirectOffersTest : public SettingsUITest {
 public:
  SettingsUIWalletDirectOffersTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableWalletReminderNotice,
         autofill::features::kAutofillEnableWalletDirectOffers},
        /*disabled_features=*/{
            autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(SettingsUIWalletDirectOffersTest,
                       ManageCreditCardsLabelWithOffers) {
  // Navigate to settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Retrieve the string added to loadTimeData.
  std::string label =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('manageCreditCardsLabel'))")
          .ExtractString();

  std::string expected_label = base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
      IDS_SETTINGS_PAYMENTS_MANAGE_WALLET_DATA_WITH_OFFERS,
      base::UTF8ToUTF16(autofill::payments::GetManageSettingsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManageInstrumentsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManagePassesUrl().spec())));

  EXPECT_EQ(label, expected_label);
}

class SettingsUIWalletDirectOffersTest_WalletReminderNoticeDisabled
    : public SettingsUITest {
 public:
  SettingsUIWalletDirectOffersTest_WalletReminderNoticeDisabled() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableWalletDirectOffers},
        /*disabled_features=*/
        {autofill::features::kAutofillEnableWalletReminderNotice,
         autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    SettingsUIWalletDirectOffersTest_WalletReminderNoticeDisabled,
    ManageCreditCardsLabelWithOffers) {
  // Navigate to settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Retrieve the string added to loadTimeData.
  std::string label =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('manageCreditCardsLabel'))")
          .ExtractString();

  std::string expected_label = base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
      IDS_SETTINGS_PAYMENTS_MANAGE_LOYALTY_CARDS_AND_PAYMENT_METHODS_WITH_OFFERS,
      base::UTF8ToUTF16(autofill::payments::GetManageInstrumentsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManagePassesUrl().spec())));

  EXPECT_EQ(label, expected_label);
}

class SettingsUIOffersAndLoyaltyCardsSettingsTest : public SettingsUITest {
 public:
  SettingsUIOffersAndLoyaltyCardsSettingsTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableWalletReminderNotice,
         autofill::features::kAutofillEnableWalletDirectOffers,
         autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that the payments Wallet link string does not mention loyalty cards or
// offers when they are moved to their own settings leaf.
IN_PROC_BROWSER_TEST_F(SettingsUIOffersAndLoyaltyCardsSettingsTest,
                       ManageCreditCardsLabelWithoutLoyaltyCardsAndOffers) {
  // Navigate to settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Retrieve the string added to loadTimeData.
  std::string label =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('manageCreditCardsLabel'))")
          .ExtractString();

  std::string expected_label = base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
      IDS_SETTINGS_PAYMENTS_MANAGE_WALLET_DATA_AND_PASSES,
      base::UTF8ToUTF16(autofill::payments::GetManageSettingsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManageInstrumentsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManagePassesUrl().spec())));

  EXPECT_EQ(label, expected_label);
}

class SettingsUIOffersAndLoyaltyCardsSettingsTest_WalletReminderNoticeDisabled
    : public SettingsUITest {
 public:
  SettingsUIOffersAndLoyaltyCardsSettingsTest_WalletReminderNoticeDisabled() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableWalletDirectOffers,
         autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings},
        /*disabled_features=*/
        {autofill::features::kAutofillEnableWalletReminderNotice});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that the payments Wallet link string does not mention loyalty cards or
// offers when they are moved to their own settings leaf, with the Wallet
// Reminder Notice disabled.
IN_PROC_BROWSER_TEST_F(
    SettingsUIOffersAndLoyaltyCardsSettingsTest_WalletReminderNoticeDisabled,
    ManageCreditCardsLabelWithoutLoyaltyCardsAndOffers) {
  // Navigate to settings. This should not crash.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Wait for settings UI to be loaded.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "customElements.whenDefined('settings-ui');"));

  // Retrieve the string added to loadTimeData.
  std::string label =
      content::EvalJs(
          web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getString('manageCreditCardsLabel'))")
          .ExtractString();

  std::string expected_label = base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
      IDS_SETTINGS_PAYMENTS_MANAGE_PAYMENT_METHODS_AND_PASSES,
      base::UTF8ToUTF16(autofill::payments::GetManageInstrumentsUrl().spec()),
      base::UTF8ToUTF16(autofill::payments::GetManagePassesUrl().spec())));

  EXPECT_EQ(label, expected_label);
}

class SettingsUISearchTest : public SettingsUITest {
 protected:
  mojo::Remote<settings_search::mojom::SettingsSearchHandlerFactory>
  BindFactory() {
    mojo::Remote<settings_search::mojom::SettingsSearchHandlerFactory> factory;
    browser()
        ->GetTabStripModel()
        ->GetActiveWebContents()
        ->GetWebUI()
        ->GetController()
        ->GetAs<settings::SettingsUI>()
        ->BindInterface(factory.BindNewPipeAndPassReceiver());
    return factory;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      {features::kWebuiRefresh2026, features::kSettingsRefresh2026,
       features::kSettingsSearch2026},
      /*disabled_features=*/{}};
};

IN_PROC_BROWSER_TEST_F(SettingsUISearchTest, OneHandlerPerFactoryConnection) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));
  mojo::Remote<settings_search::mojom::SettingsSearchHandler> first, second,
      third;
  auto factory = BindFactory();
  factory->CreateSettingsSearchHandler(first.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();

  // A reload can reuse SettingsUI, which binds the factory again.
  factory = BindFactory();
  factory->CreateSettingsSearchHandler(second.BindNewPipeAndPassReceiver());
  second.FlushForTesting();
  EXPECT_TRUE(second.is_connected());

  mojo::test::BadMessageObserver bad_message_observer;
  factory->CreateSettingsSearchHandler(third.BindNewPipeAndPassReceiver());
  EXPECT_EQ("CreateSettingsSearchHandler called more than once.",
            bad_message_observer.WaitForBadMessage());
}

class SettingsUIAgentsTest : public base::test::WithFeatureOverride,
                             public SettingsUITest {
 public:
  SettingsUIAgentsTest() : base::test::WithFeatureOverride(features::kAgents) {}
};

IN_PROC_BROWSER_TEST_P(SettingsUIAgentsTest, ShowAgentsSettingsGating) {
  ASSERT_TRUE(NavigateToURL(browser(), GURL(chrome::kChromeUISettingsURL)));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(IsParamFeatureEnabled(),
            content::EvalJs(
                web_contents,
                "import('chrome://resources/js/load_time_data.js').then(m => "
                "m.loadTimeData.getBoolean('showAgentsSettings'))")
                .ExtractBool());

#if !BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* guest_browser = CreateGuestBrowser();
  ASSERT_TRUE(NavigateToURL(guest_browser, GURL(chrome::kChromeUISettingsURL)));
  content::WebContents* guest_web_contents =
      guest_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_FALSE(
      content::EvalJs(
          guest_web_contents,
          "import('chrome://resources/js/load_time_data.js').then(m => "
          "m.loadTimeData.getBoolean('showAgentsSettings'))")
          .ExtractBool());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(SettingsUIAgentsTest);
