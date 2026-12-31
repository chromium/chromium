// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_handler.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/new_tab_page/feature_promo_helper/new_tab_page_feature_promo_helper.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/search_provider_logos/logo_service_factory.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller.h"
#include "chrome/browser/ui/search/ntp_user_data_logger.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/webui/cr_components/most_visited/most_visited_handler.h"
#include "chrome/browser/ui/webui/customize_buttons/customize_buttons_handler.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_ui.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/user_education_data.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/webui/resources/cr_components/most_visited/most_visited.mojom.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/new_tab_footer/footer_controller.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#endif

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTabPageElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCustomizeChromeElementId);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kWidgetPresetsIphHiddenEvent);
const WebContentsInteractionTestUtil::DeepQuery kCustomizeChromeIPH{
    "ntp-app", "ntp-customize-buttons", "help-bubble"};
const WebContentsInteractionTestUtil::DeepQuery kWidgetPresetsIPH{
    "ntp-app", "ntp-preset-chip", "help-bubble"};
const WebContentsInteractionTestUtil::DeepQuery kPresetChipButton{
    "ntp-app", "ntp-preset-chip", "#presetButton"};
const WebContentsInteractionTestUtil::DeepQuery kPresetChipProductivityRow{
    "ntp-app", "ntp-preset-chip",
    ".preset-row[data-preset-id=\"productivity\"]"};
const WebContentsInteractionTestUtil::DeepQuery
    kCustomizeChromeProductivityPreset{
        "customize-chrome-app", "customize-chrome-presets",
        ".option[data-preset-id=\"productivity\"]"};
}  // namespace

class MockPage : public new_tab_page::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<new_tab_page::mojom::Page> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, SetTheme, (new_tab_page::mojom::ThemePtr));
  MOCK_METHOD(void,
              SetDisabledModules,
              (bool, const std::vector<std::string>&));
  MOCK_METHOD(void, SetModulesLoadable, ());
  MOCK_METHOD(void, SetActionChipsVisibility, (bool));
  MOCK_METHOD(void, SetModulesFreVisibility, (bool));
  MOCK_METHOD(void, SetCustomizeChromeSidePanelVisibility, (bool));
  MOCK_METHOD(void, ShowWebstoreToast, ());
  MOCK_METHOD(void, SetWallpaperSearchButtonVisibility, (bool));
  MOCK_METHOD(void, FooterVisibilityUpdated, (bool));
  MOCK_METHOD(void,
              ConnectToParentDocument,
              (mojo::PendingRemote<
                  new_tab_page::mojom::MicrosoftAuthUntrustedDocument>));

  mojo::Receiver<new_tab_page::mojom::Page> receiver_{this};
};

class NewTabPageHandlerBaseBrowserTest : public InProcessBrowserTest {
 public:
  void TearDownOnMainThread() override {
    handler_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  Profile* profile() { return browser()->GetProfile(); }
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  MockPage* mock_page() { return &mock_page_; }
  NewTabPageHandler& handler() { return *handler_; }

 protected:
  void CreateHandlerAndVerifyExpectations() {
    handler_ = std::make_unique<NewTabPageHandler>(
        mojo::PendingReceiver<new_tab_page::mojom::PageHandler>(),
        mock_page_.BindAndGetRemote(), profile(),
        NtpCustomBackgroundServiceFactory::GetForProfile(profile()),
        ThemeServiceFactory::GetForProfile(profile()),
        LogoServiceFactory::GetForProfile(profile()),
        /*sync_service=*/nullptr,
        /*segmentation_platform_service=*/nullptr, web_contents(),
        &module_id_details_);
    testing::Mock::VerifyAndClearExpectations(mock_page());
  }

  void OpenNewTabPageInForeground() {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), chrome::ChromeUINewTabPageURLAsGURL(),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

 private:
  std::vector<ntp::ModuleIdDetail> module_id_details_;
  std::unique_ptr<NewTabPageHandler> handler_;
  testing::NiceMock<MockPage> mock_page_;
};

class NewTabPageHandlerCustomizeChromeAutoOpenBrowserTest
    : public InteractiveFeaturePromoTestMixin<
          NewTabPageHandlerBaseBrowserTest> {
 public:
  NewTabPageHandlerCustomizeChromeAutoOpenBrowserTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHDesktopCustomizeChromeAutoOpenFeature})) {}

 protected:
  bool IsCustomizeChromeEntryShowing() {
    auto* controller = customize_chrome::SidePanelController::Get(
        chrome_test_utils::GetActiveTab(this)->GetUnownedUserDataHost());
    return controller->IsCustomizeChromeEntryShowing();
  }

  base::HistogramTester histogram_tester_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      ntp_features::kNtpCustomizeChromeAutoOpen};
};

IN_PROC_BROWSER_TEST_F(NewTabPageHandlerCustomizeChromeAutoOpenBrowserTest,
                       ShouldAutoOpenSidePanelWhenEligible) {
  OpenNewTabPageInForeground();
  RunTestSequence(
      InstrumentTab(kNewTabPageElementId),
      InAnyContext(WaitForShow(
          CustomizeButtonsHandler::kCustomizeChromeButtonElementId)),
      WaitForElementVisible(kNewTabPageElementId, kCustomizeChromeIPH),
      CheckPromoRequested(
          feature_engagement::kIPHDesktopCustomizeChromeAutoOpenFeature),
      WaitForShow(kSidePanelElementId));

  EXPECT_TRUE(IsCustomizeChromeEntryShowing());
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                prefs::kNtpCustomizeChromeSidePanelAutoOpeningsCount),
            1);
  histogram_tester_.ExpectUniqueSample(
      "NewTabPage.CustomizeChromePromoEligibility",
      NTPCustomizeChromePromoEligibility::kCanShowPromo, 1);
  histogram_tester_.ExpectUniqueSample(
      "SidePanel.OpenTrigger",
      SidePanelOpenTrigger::kNewTabPageAutomaticCustomizeChrome, 1);
}

IN_PROC_BROWSER_TEST_F(NewTabPageHandlerCustomizeChromeAutoOpenBrowserTest,
                       ShouldNotAutoOpenSidePanelWhenNotEligible) {
  profile()->GetPrefs()->SetBoolean(prefs::kNtpCustomizeChromeExplicitlyClosed,
                                    true);

  base::StatisticsRecorder::HistogramWaiter promo_eligibility_waiter(
      "NewTabPage.CustomizeChromePromoEligibility");
  OpenNewTabPageInForeground();
  RunTestSequence(InAnyContext(
      WaitForShow(CustomizeButtonsHandler::kCustomizeChromeButtonElementId)));
  promo_eligibility_waiter.Wait();
  RunTestSequence(CheckPromoRequested(
      feature_engagement::kIPHDesktopCustomizeChromeAutoOpenFeature, false));

  EXPECT_FALSE(IsCustomizeChromeEntryShowing());
  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                prefs::kNtpCustomizeChromeSidePanelAutoOpeningsCount),
            0);
  histogram_tester_.ExpectUniqueSample(
      "NewTabPage.CustomizeChromePromoEligibility",
      NTPCustomizeChromePromoEligibility::
          kCustomizeChromeClosedExplicitlyByUser,
      1);
  histogram_tester_.ExpectTotalCount("SidePanel.OpenTrigger", 0);
}

class NewTabPageHandlerWidgetPresetsIphBrowserTest
    : public InteractiveFeaturePromoTestMixin<
          NewTabPageHandlerBaseBrowserTest> {
 public:
  NewTabPageHandlerWidgetPresetsIphBrowserTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHDesktopNtpWidgetPresetsFeature})) {}

 protected:
  void SeedClassicPresetWithWidget() {
    base::ListValue layout;
    layout.Append(
        base::DictValue()
            .Set(ntp::kWidgetIdKey, ntp_modules::kGoogleCalendarModuleId)
            .Set(ntp::kWidgetColSpanKey, 1)
            .Set(ntp::kWidgetRowSpanKey, 1)
            .Set(ntp::kWidgetEnabledKey, true));
    profile()->GetPrefs()->SetDict(
        ntp_prefs::kNtpWidgetPlatformPresets,
        base::DictValue()
            .Set(ntp::kWidgetPlatformActivePresetIdKey,
                 ntp::kClassicWidgetPresetId)
            .Set(ntp::kWidgetPlatformPreviewingKey, false)
            .Set(ntp::kWidgetPlatformPresetsKey,
                 base::DictValue().Set(
                     ntp::kClassicWidgetPresetId,
                     base::DictValue().Set(ntp::kWidgetPresetLayoutKey,
                                           std::move(layout)))));
  }

  void WaitForActivePresetId(std::string_view expected_preset_id) {
    auto is_expected = [&]() {
      return profile()
                 ->GetPrefs()
                 ->GetDict(ntp_prefs::kNtpWidgetPlatformPresets)
                 .FindStr(ntp::kWidgetPlatformActivePresetIdKey) ==
             expected_preset_id;
    };
    if (is_expected()) {
      return;
    }
    base::RunLoop run_loop;
    PrefChangeRegistrar registrar;
    registrar.Init(profile()->GetPrefs());
    registrar.Add(ntp_prefs::kNtpWidgetPlatformPresets,
                  base::BindLambdaForTesting([&]() {
                    if (is_expected()) {
                      run_loop.Quit();
                    }
                  }));
    run_loop.Run();
  }

  static StateChange WidgetPresetsIphHidden() {
    StateChange iph_hidden;
    iph_hidden.type = StateChange::Type::kDoesNotExist;
    iph_hidden.where = kWidgetPresetsIPH;
    iph_hidden.event = kWidgetPresetsIphHiddenEvent;
    return iph_hidden;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      ntp_features::kNtpWidgetPlatform};
};

IN_PROC_BROWSER_TEST_F(NewTabPageHandlerWidgetPresetsIphBrowserTest,
                       ShowsAndClosesOnPresetChipClick) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  SeedClassicPresetWithWidget();
  OpenNewTabPageInForeground();
  RunTestSequence(
      InstrumentTab(kNewTabPageElementId),
      InAnyContext(WaitForShow(NewTabPageUI::kWidgetPresetsChipElementId)),
      WaitForElementVisible(kNewTabPageElementId, kWidgetPresetsIPH),
      CheckPromoRequested(
          feature_engagement::kIPHDesktopNtpWidgetPresetsFeature),
      ClickElement(kNewTabPageElementId, kPresetChipButton),
      WaitForStateChange(kNewTabPageElementId, WidgetPresetsIphHidden()),
      CheckPromoActive(feature_engagement::kIPHDesktopNtpWidgetPresetsFeature,
                       false),
      WaitForElementVisible(kNewTabPageElementId, kPresetChipProductivityRow),
      ClickElement(kNewTabPageElementId, kPresetChipProductivityRow));
  WaitForActivePresetId(ntp::kProductivityWidgetPresetId);
  histogram_tester.ExpectUniqueSample(
      "UserEducation.MessageAction.IPH_DesktopNtpWidgetPresets",
      user_education::FeaturePromoClosedReason::kFeatureEngaged, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "InProductHelp.NotifyUsedEvent.IPH_DesktopNtpWidgetPresets"));
}

IN_PROC_BROWSER_TEST_F(NewTabPageHandlerWidgetPresetsIphBrowserTest,
                       DoesNotShowWhenOnboardingBannerAlreadyShown) {
  SeedClassicPresetWithWidget();
  profile()->GetPrefs()->SetInteger(
      ntp_prefs::kNtpWidgetOnboardingImpressionCount, 1);
  OpenNewTabPageInForeground();
  RunTestSequence(
      InstrumentTab(kNewTabPageElementId),
      InAnyContext(WaitForShow(NewTabPageUI::kWidgetPresetsChipElementId)),
      CheckPromoRequested(
          feature_engagement::kIPHDesktopNtpWidgetPresetsFeature, false),
      EnsureNotPresent(kNewTabPageElementId, kWidgetPresetsIPH));
}

IN_PROC_BROWSER_TEST_F(
    NewTabPageHandlerWidgetPresetsIphBrowserTest,
    ClosesAndRecordsUsageOnceWhenPresetSwitchedInCustomizeChrome) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  SeedClassicPresetWithWidget();
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  // Open an extra background NTP tab to ensure switching presets in Customize
  // Chrome records usage once regardless of how many NTP tabs are open.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabPageURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  SidePanelUI::From(browser())->DisableAnimationsForTesting();
  SidePanelUI::From(browser())->SetNoDelaysForTesting(true);

  RunTestSequence(
      InstrumentTab(kNewTabPageElementId), Do([this]() {
        auto* controller = customize_chrome::SidePanelController::Get(
            chrome_test_utils::GetActiveTab(this)->GetUnownedUserDataHost());
        ASSERT_TRUE(controller);
        ASSERT_TRUE(controller->IsCustomizeChromeEntryAvailable());
        controller->OpenSidePanel(SidePanelOpenTrigger::kAppMenu, std::nullopt);
      }),
      WaitForShow(kCustomizeChromeSidePanelWebViewElementId),
      InstrumentNonTabWebView(kCustomizeChromeElementId,
                              kCustomizeChromeSidePanelWebViewElementId),
      NavigateWebContents(kNewTabPageElementId,
                          chrome::ChromeUINewTabPageURLAsGURL()),
      InAnyContext(WaitForShow(NewTabPageUI::kWidgetPresetsChipElementId)),
      WaitForElementVisible(kNewTabPageElementId, kWidgetPresetsIPH),
      CheckPromoRequested(
          feature_engagement::kIPHDesktopNtpWidgetPresetsFeature),
      WaitForJsResultAt(kCustomizeChromeElementId,
                        kCustomizeChromeProductivityPreset, "el => !!el"),
      ScrollIntoView(kCustomizeChromeElementId,
                     kCustomizeChromeProductivityPreset),
      WaitForElementVisible(kCustomizeChromeElementId,
                            kCustomizeChromeProductivityPreset),
      ClickElement(kCustomizeChromeElementId,
                   kCustomizeChromeProductivityPreset),
      WaitForStateChange(kNewTabPageElementId, WidgetPresetsIphHidden()),
      CheckPromoActive(feature_engagement::kIPHDesktopNtpWidgetPresetsFeature,
                       false));
  histogram_tester.ExpectUniqueSample(
      "UserEducation.MessageAction.IPH_DesktopNtpWidgetPresets",
      user_education::FeaturePromoClosedReason::kFeatureEngaged, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "InProductHelp.NotifyUsedEvent.IPH_DesktopNtpWidgetPresets"));
}

IN_PROC_BROWSER_TEST_F(NewTabPageHandlerBaseBrowserTest,
                       MostVisitedTileNavigationPickUpCujEvents) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  class StubMostVisitedPage : public most_visited::mojom::MostVisitedPage {
   public:
    mojo::Receiver<most_visited::mojom::MostVisitedPage> receiver_{this};
    void SetMostVisitedInfo(most_visited::mojom::MostVisitedInfoPtr) override {}
    void OnMostVisitedTilesAutoRemoval() override {}
  } stub_page;
  MostVisitedHandler mv_handler(
      mojo::PendingReceiver<most_visited::mojom::MostVisitedPageHandler>(),
      stub_page.receiver_.BindNewPipeAndPassRemote(), profile(), web_contents(),
      std::make_unique<NTPUserDataLogger>(
          profile(), chrome::ChromeUINewTabPageURLAsGURL()));

  int enter_count = 0;
  auto enter_sub = ui::ElementTracker::GetElementTracker()
                       ->AddCustomEventInAnyContextCallback(
                           kPickUpEnteredViaNtpShortcutEventId,
                           base::BindLambdaForTesting(
                               [&](ui::TrackedElement*) { ++enter_count; }));

  auto click = [&](bool is_query_tile, bool alt_key) {
    auto tile = most_visited::mojom::MostVisitedTile::New();
    tile->url = url;
    tile->is_query_tile = is_query_tile;
    mv_handler.OnMostVisitedTileNavigation(
        std::move(tile), /*index=*/0, /*mouse_button=*/0, alt_key,
        /*ctrl_key=*/false, /*meta_key=*/false, /*shift_key=*/false);
  };
  click(/*is_query_tile=*/true, /*alt_key=*/false);
  click(/*is_query_tile=*/false, /*alt_key=*/true);
  EXPECT_EQ(enter_count, 0);

  click(/*is_query_tile=*/false, /*alt_key=*/false);
  EXPECT_EQ(enter_count, 1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class NewTabPageHandlerManagedTest : public NewTabPageHandlerBaseBrowserTest,
                                     public testing::WithParamInterface<bool> {
 public:
  NewTabPageHandlerManagedTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpFooter},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    NewTabPageHandlerBaseBrowserTest::SetUpOnMainThread();

    CreateHandlerAndVerifyExpectations();

    // Simulate browser management.
    scoped_browser_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(profile()),
            managed() ? policy::EnterpriseManagementAuthority::DOMAIN_LOCAL
                      : policy::EnterpriseManagementAuthority::NONE);

    NavigateToNewTabPage();
    mock_page()->FlushForTesting();
  }

  void TearDownOnMainThread() override {
    scoped_browser_management_.reset();
    NewTabPageHandlerBaseBrowserTest::TearDownOnMainThread();
  }

  void NavigateToNewTabPage() {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), chrome::ChromeUINewTabPageURLAsGURL(),
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  bool managed() { return GetParam(); }
  PrefService* local_state() { return g_browser_process->local_state(); }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_;
};

INSTANTIATE_TEST_SUITE_P(, NewTabPageHandlerManagedTest, testing::Bool());

IN_PROC_BROWSER_TEST_P(NewTabPageHandlerManagedTest, UpdateFooterVisibility) {
  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated)
      .WillOnce([this](bool visible) { EXPECT_EQ(managed(), visible); });

  handler().UpdateFooterVisibility();
  mock_page()->FlushForTesting();
}

IN_PROC_BROWSER_TEST_P(NewTabPageHandlerManagedTest, SetNoticePolicyPref) {
  bool visible;
  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated)
      .Times(2)
      .WillRepeatedly([&visible](bool visible_arg) { visible = visible_arg; });

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  mock_page()->FlushForTesting();

  EXPECT_FALSE(visible);

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, true);
  mock_page()->FlushForTesting();

  EXPECT_EQ(managed(), visible);
}

// Verifies footer visibility respects user preference when no enterprise label
// is set.
IN_PROC_BROWSER_TEST_P(NewTabPageHandlerManagedTest, SetCustomFooterLabel) {
  bool visible;
  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated)
      .Times(3)
      .WillRepeatedly([&visible](bool visible_arg) { visible = visible_arg; });

  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
  mock_page()->FlushForTesting();

  EXPECT_FALSE(visible);

  local_state()->SetString(prefs::kEnterpriseCustomLabelForBrowser,
                           "CustomLabel");
  mock_page()->FlushForTesting();

  EXPECT_EQ(managed(), visible);

  local_state()->SetString(prefs::kEnterpriseCustomLabelForBrowser, "");
  mock_page()->FlushForTesting();

  EXPECT_FALSE(visible);
}

// Verifies footer visibility respects user preference when no enterprise logo
// is set.
IN_PROC_BROWSER_TEST_P(NewTabPageHandlerManagedTest, SetCustomFooterLogo) {
  bool visible;
  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated)
      .Times(3)
      .WillRepeatedly([&visible](bool visible_arg) { visible = visible_arg; });

  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
  mock_page()->FlushForTesting();

  EXPECT_FALSE(visible);

  local_state()->SetString(prefs::kEnterpriseLogoUrlForBrowser, "logo_url");
  mock_page()->FlushForTesting();

  EXPECT_EQ(managed(), visible);

  local_state()->SetString(prefs::kEnterpriseLogoUrlForBrowser, "");
  mock_page()->FlushForTesting();

  EXPECT_FALSE(visible);
}

class NewTabPageHandler1PFooterRedesignTest
    : public NewTabPageHandlerBaseBrowserTest {
 public:
  NewTabPageHandler1PFooterRedesignTest() {
    feature_list_.InitWithFeatures(
        {ntp_features::kNtpFooter, ntp_features::kNtp1PFooterRedesign}, {});
  }

  void SetUpOnMainThread() override {
    NewTabPageHandlerBaseBrowserTest::SetUpOnMainThread();

    scoped_browser_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(profile()),
            policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);
  }

  void TearDownOnMainThread() override {
    scoped_browser_management_.reset();
    NewTabPageHandlerBaseBrowserTest::TearDownOnMainThread();
  }

  void NavigateTo(const GURL& url,
                  ui::mojom::WindowOpenDisposition disposition =
                      ui::mojom::WindowOpenDisposition::kCurrentTab) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), url, disposition,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  void NavigateAndCreateHandler(const GURL& url) {
    NavigateTo(url);
    CreateHandlerAndVerifyExpectations();
    mock_page()->FlushForTesting();
  }

  PrefService* local_state() { return g_browser_process->local_state(); }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_;
};

IN_PROC_BROWSER_TEST_F(NewTabPageHandler1PFooterRedesignTest,
                       UpdateFooterVisibilityReportsFalse) {
  NavigateAndCreateHandler(chrome::ChromeUINewTabPageURLAsGURL());

  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated(false)).Times(1);
  handler().UpdateFooterVisibility();
  mock_page()->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page());

  // Also verify `chrome://newtab/`, whose virtual URL differs from the
  // rewritten `chrome://new-tab-page/` entry URL.
  NavigateTo(chrome::ChromeUINewTabURLAsGURL());
  ASSERT_EQ(web_contents()->GetLastCommittedURL(),
            chrome::ChromeUINewTabURLAsGURL());
  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated(false)).Times(1);
  handler().UpdateFooterVisibility();
  mock_page()->FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(NewTabPageHandler1PFooterRedesignTest,
                       DoesNotObserveFooterController) {
  NavigateAndCreateHandler(chrome::ChromeUINewTabURLAsGURL());

  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated).Times(0);

  // Open a 3P NTP in another tab so native footer toggles broadcast across the
  // window's `NewTabFooterController` observers.
  NavigateTo(GURL(chrome::kChromeUINewTabPageThirdPartyURL),
             ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  ASSERT_TRUE(
      new_tab_footer::NewTabFooterController::From(browser())->GetFooterVisible(
          web_contents()));

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  ASSERT_FALSE(
      new_tab_footer::NewTabFooterController::From(browser())->GetFooterVisible(
          web_contents()));

  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, true);
  ASSERT_TRUE(
      new_tab_footer::NewTabFooterController::From(browser())->GetFooterVisible(
          web_contents()));

  mock_page()->FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(NewTabPageHandler1PFooterRedesignTest,
                       TracksFooterVisibilityOnNonFirstPartyNtp) {
  // Non-1P NTP origins (such as the NTP component extension) keep the native
  // footer, so `NewTabPageHandler` must continue reporting and observing it.
  NavigateAndCreateHandler(GURL(chrome::kChromeUINewTabPageThirdPartyURL));
  ASSERT_TRUE(
      new_tab_footer::NewTabFooterController::From(browser())->GetFooterVisible(
          web_contents()));

  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated(true)).Times(1);
  handler().UpdateFooterVisibility();
  mock_page()->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page());

  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated(false)).Times(1);
  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, false);
  mock_page()->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(mock_page());

  EXPECT_CALL(*mock_page(), FooterVisibilityUpdated(true)).Times(1);
  local_state()->SetBoolean(prefs::kNTPFooterManagementNoticeEnabled, true);
  mock_page()->FlushForTesting();
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
