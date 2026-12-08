// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"

#include <optional>
#include <string_view>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_observer.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_omnibox_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/accessibility_features.h"
#include "url/url_constants.h"

using read_anything::ReadAnythingEntryPointController;

using read_anything::mojom::ReadAnythingOpenTrigger;

class TabRemovedWaiter : public TabStripModelObserver {
 public:
  explicit TabRemovedWaiter(TabStripModel* tab_strip_model)
      : tab_strip_model_(tab_strip_model) {
    tab_strip_model_->AddObserver(this);
  }
  ~TabRemovedWaiter() override { tab_strip_model_->RemoveObserver(this); }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kRemoved) {
      run_loop_.Quit();
    }
  }

  void Wait() { run_loop_.Run(); }

 private:
  base::RunLoop run_loop_;
  raw_ptr<TabStripModel> tab_strip_model_;
};

class ReadAnythingEntryPointControllerTestBase
    : public InProcessBrowserTest,
      public page_actions::PageActionObserver {
 public:
  ReadAnythingEntryPointControllerTestBase()
      : PageActionObserver(kActionSidePanelShowReadAnything) {}

  void VerifyUIState() {
    auto* controller =
        ReadAnythingController::From(browser()->GetActiveTabInterface());
    ASSERT_EQ(controller->GetWebUiOwner(),
              ReadAnythingController::WebUiOwner::kImmersiveOverlay);
  }

  void RegisterPageActionObserver() {
    auto* page_action_controller = page_actions::PageActionController::From(
        browser()->GetActiveTabInterface());
    CHECK(page_action_controller);
    RegisterAsPageActionObserver(*page_action_controller);
  }

  void VerifyPageActionIsShowing(bool expected_state) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetCurrentPageActionState().showing == expected_state;
    }));
  }

  void VerifyChipIsShowing(bool expected_state) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetCurrentPageActionState().chip_showing == expected_state;
    }));
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ReadAnythingEntryPointControllerBrowserTest
    : public ReadAnythingEntryPointControllerTestBase {};

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerBrowserTest,
                       ShowSidePanelFromPinned) {
  base::HistogramTester histogram_tester;
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, -1);
  context.SetProperty(
      kSidePanelOpenTriggerKey,
      static_cast<int>(SidePanelOpenTrigger::kPinnedEntryToolbarButton));

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kPinnedSidePanelEntryToolbarButton, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerBrowserTest,
                       ShowSidePanelFromAppMenu) {
  base::HistogramTester histogram_tester;
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));

  ReadAnythingEntryPointController::ShowUI(browser(),
                                           ReadAnythingOpenTrigger::kAppMenu);

  VerifyUIState();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kAppMenu, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerBrowserTest,
                       ShowSidePanelFromContextMenu) {
  base::HistogramTester histogram_tester;
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));

  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu);

  VerifyUIState();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kReadAnythingContextMenu, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerBrowserTest,
                       ShowUIInSidePanel) {
  base::HistogramTester histogram_tester;
  auto* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  ASSERT_TRUE(controller);

  // Reading Mode opens in the immersive overlay by default, but kSidePanel
  // opens it in the side panel.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kAppMenu, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerBrowserTest,
                       ShowUIInSidePanelFromImmersiveOverlay) {
  base::HistogramTester histogram_tester;
  auto* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  ASSERT_TRUE(controller);
  ReadAnythingEntryPointController::ShowUI(browser(),
                                           ReadAnythingOpenTrigger::kAppMenu);
  VerifyUIState();

  // Reading Mode moves from the immersive overlay to the side panel. It was
  // already open, so this isn't recorded as another open.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kAppMenu, 1);

  // The immersive overlay was closed and handed its WebUI to the side panel,
  // so Reading Mode can move back to the immersive overlay. This is checked
  // right away because the page has no content, so Reading Mode moves itself
  // to the side panel once it finishes distilling the page.
  ReadAnythingEntryPointController::ShowUI(browser(),
                                           ReadAnythingOpenTrigger::kAppMenu);
  VerifyUIState();
}

class ReadAnythingEntryPointControllerOmniboxDisabledBrowserTest
    : public ReadAnythingEntryPointControllerTestBase {
 public:
  ReadAnythingEntryPointControllerOmniboxDisabledBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
            features::kReadAnythingOmniboxChip,
            feature_engagement::kIPHReadingModePageActionLabelFeature});
  }
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxDisabledBrowserTest,
    ShowSidePanelFromOmnibox_DoesNothingWithFlagDisabled) {
  base::HistogramTester histogram_tester;
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  histogram_tester.ExpectTotalCount("SidePanel.ReadAnything.ShowTriggered", 0);
  histogram_tester.ExpectTotalCount("Accessibility.ReadAnything.ShowTriggered",
                                    0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxDisabledBrowserTest,
    OnPageActionIgnored_DoesNothingWithFlagDisabled) {
  ReadAnythingEntryPointController::OnPageActionIgnored(browser());

  EXPECT_FALSE(browser()->GetProfile()->GetPrefs()->HasPrefPath(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount));
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxDisabledBrowserTest,
    UpdatePageActionVisibility_DoesNothingWithFlagDisabled) {
  EXPECT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.google.com")));
  RegisterPageActionObserver();

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface());

  ASSERT_FALSE(GetCurrentPageActionState().showing);
}

class ReadAnythingEntryPointControllerOmniboxBrowserTest
    : public InteractiveFeaturePromoTestMixin<
          ReadAnythingEntryPointControllerTestBase> {
 public:
  ReadAnythingEntryPointControllerOmniboxBrowserTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHReadingModePageActionLabelFeature})),
        test_min_pdf_text_length_for_omnibox_(
            ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(
                500)),
        debounce_delay_(
            ReadAnythingOmniboxController::SetDebounceDelayForTesting(
                base::Days(1))) {
    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingOmniboxChip,
         feature_engagement::kIPHReadingModePageActionLabelFeature},
        {});
  }

  void FireDebounceTimer() {
    auto* controller =
        ReadAnythingController::From(browser()->GetActiveTabInterface());
    CHECK(controller);
    auto* omnibox_controller = controller->omnibox_controller_for_testing();
    CHECK(omnibox_controller);
    base::OneShotTimer& timer =
        omnibox_controller->GetDebounceTimerForTesting();
    CHECK(timer.IsRunning());
    timer.FireNow();
  }

  void ShowPageActionPromo() {
    base::test::TestFuture<user_education::FeaturePromoResult> future;
    ReadAnythingEntryPointController::UpdatePageActionVisibility(
        true, browser()->GetActiveTabInterface(), future.GetCallback());
    ASSERT_TRUE(future.Wait());
    ASSERT_EQ(future.Get(), user_education::FeaturePromoResult::Success());
    ASSERT_TRUE(IsPageActionPromoActive());
  }

  bool IsPageActionPromoActive() {
    return BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
        feature_engagement::kIPHReadingModePageActionLabelFeature);
  }

  // Closes Reading Mode, then tries to show the promo again.
  user_education::FeaturePromoResult CloseUIAndShowPromo() {
    ReadAnythingEntryPointController::CloseUI(
        browser(), ReadAnythingCloseReason::kClosedByUser);
    base::test::TestFuture<user_education::FeaturePromoResult> future;
    ReadAnythingEntryPointController::UpdatePageActionVisibility(
        true, browser()->GetActiveTabInterface(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    return future.Get();
  }

  void VerifyPromoClosedAsUsed(const base::HistogramTester& histogram_tester) {
    EXPECT_FALSE(IsPageActionPromoActive());
    histogram_tester.ExpectUniqueSample(
        "UserEducation.MessageAction.IPH_ReadingModePageActionLabel",
        user_education::FeaturePromoClosedReason::kFeatureEngaged, 1);
  }

  void ExpectPdfDecisionForUrl(
      std::string_view relative_url,
      bool expected_should_show,
      ReadAnythingOmniboxChipDecision expected_decision) {
    ASSERT_TRUE(embedded_test_server()->Start());

    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(relative_url)));
    ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
    base::test::TestFuture<bool> future;

    base::HistogramTester histogram_tester;
    ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
        browser(), future.GetCallback());

    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(future.Get(), expected_should_show);
    histogram_tester.ExpectUniqueSample(
        "Accessibility.ReadAnything.OmniboxChipDecision", expected_decision, 1);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::AutoReset<size_t> test_min_pdf_text_length_for_omnibox_;
  base::AutoReset<base::TimeDelta> debounce_delay_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowSidePanelFromOmnibox) {
  base::HistogramTester histogram_tester;
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ShowTriggered",
      ReadAnythingOpenTrigger::kOmniboxChip, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowSidePanelFromOmnibox_ResetsIgnoredCount) {
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_FALSE(side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kReadAnything)));
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 3);

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowSidePanelFromOmnibox_HidesPromoAsUsed) {
  base::HistogramTester histogram_tester;
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);
  ShowPageActionPromo();

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  VerifyPromoClosedAsUsed(histogram_tester);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowUI_NonOmniboxHidesPromoAsUsed) {
  base::HistogramTester histogram_tester;
  ShowPageActionPromo();

  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu);

  VerifyUIState();
  VerifyPromoClosedAsUsed(histogram_tester);
  EXPECT_EQ(CloseUIAndShowPromo(),
            user_education::FeaturePromoResult::kPermanentlyDismissed);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowUI_SidePanelHidesPromoAsUsed) {
  base::HistogramTester histogram_tester;
  ShowPageActionPromo();

  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu,
      ReadAnythingEntryPointController::Presentation::kSidePanel);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  EXPECT_EQ(ReadAnythingController::From(browser()->GetActiveTabInterface())
                ->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
  VerifyPromoClosedAsUsed(histogram_tester);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ToggleUI_NonOmniboxHidesPromoAsUsed) {
  base::HistogramTester histogram_tester;
  ShowPageActionPromo();

  ReadAnythingEntryPointController::ToggleUI(browser(),
                                             ReadAnythingOpenTrigger::kAppMenu);

  VerifyUIState();
  VerifyPromoClosedAsUsed(histogram_tester);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       OpenFromOmnibox_SuppressesFuturePromo) {
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  EXPECT_EQ(CloseUIAndShowPromo(),
            user_education::FeaturePromoResult::kBlockedByConfig);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowUI_NonOmniboxDoesNotSuppressUnshownPromo) {
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu);

  VerifyUIState();
  EXPECT_EQ(CloseUIAndShowPromo(),
            user_education::FeaturePromoResult::Success());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       ShowUI_TabSwitchDoesNotMarkPromoUsed) {
  ShowPageActionPromo();

  ReadAnythingEntryPointController::ShowUI(browser(),
                                           ReadAnythingOpenTrigger::kTabSwitch);

  VerifyUIState();
  EXPECT_TRUE(IsPageActionPromoActive());

  // Close Reading Mode and the promo, then check the promo can show again.
  ReadAnythingEntryPointController::CloseUI(
      browser(), ReadAnythingCloseReason::kClosedByUser);
  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());
  ASSERT_FALSE(IsPageActionPromoActive());
  ShowPageActionPromo();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       UpdatePageActionVisibility_ShowsAndHidesPageAction) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  RegisterPageActionObserver();
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  FireDebounceTimer();
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(true);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(false);
  VerifyChipIsShowing(false);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(true);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    UpdatePageActionVisibility_DoesNotShowChipIfIgnoredManyTimes) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 10);
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  RegisterPageActionObserver();
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  FireDebounceTimer();
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(false);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(false);
  VerifyChipIsShowing(false);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       UpdatePageActionVisibility_CollapsesChipOnFourthPage) {
  // On the 4th page where it would show (ignored 3 times), the chip collapses.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 3);
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  RegisterPageActionObserver();
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  FireDebounceTimer();
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(false);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(false);
  VerifyChipIsShowing(false);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface());
  VerifyPageActionIsShowing(true);
  VerifyChipIsShowing(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       UpdatePageActionVisibility_ShowsPromo) {
  base::test::TestFuture<user_education::FeaturePromoResult> future;

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(), user_education::FeaturePromoResult::Success());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       UpdatePageActionVisibility_AbortsPromo) {
  base::HistogramTester histogram_tester;
  auto* const user_ed = BrowserUserEducationInterface::From(browser());
  base::test::TestFuture<user_education::FeaturePromoResult> future;
  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      true, browser()->GetActiveTabInterface(), future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHReadingModePageActionLabelFeature));

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());

  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHReadingModePageActionLabelFeature));
  histogram_tester.ExpectUniqueSample(
      "UserEducation.MessageAction.IPH_ReadingModePageActionLabel",
      user_education::FeaturePromoClosedReason::kAbortedByFeature, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    UpdatePageActionVisibility_DoesNotAbortPromoIfAlreadyHidden) {
  base::HistogramTester histogram_tester;
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);
  ShowPageActionPromo();

  ReadAnythingEntryPointController::InvokePageAction(browser(), context);

  VerifyUIState();
  VerifyPromoClosedAsUsed(histogram_tester);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());
  histogram_tester.ExpectBucketCount(
      "UserEducation.MessageAction.IPH_ReadingModePageActionLabel",
      user_education::FeaturePromoClosedReason::kAbortedByFeature, 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    UpdatePageActionVisibility_DoesNotAbortPromoIfNeverShown) {
  base::HistogramTester histogram_tester;
  actions::ActionInvocationContext context;
  context.SetProperty(page_actions::kPageActionTriggerKey, 1);

  ReadAnythingEntryPointController::UpdatePageActionVisibility(
      false, browser()->GetActiveTabInterface());

  histogram_tester.ExpectBucketCount(
      "UserEducation.MessageAction.IPH_ReadingModePageActionLabel",
      user_education::FeaturePromoClosedReason::kAbortedByFeature, 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_OptimizationGuideYesAndReadabilityYesIsCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowArticle, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_OptimizationGuideNoAndReadabilityYesIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideOptimizationGuide, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_OptimizationGuideYesAndReadabilityNoIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideReadability, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_OptimizationGuideNoAndReadabilityNoIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideOptimizationGuide, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       CheckIfShouldSuggestReadingMode_LongerPdfIsCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL(
          "/pdf/accessibility/paragraphs-and-heading-untagged.pdf")));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_ShorterPdfIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/pdf/test.pdf")));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideShortPdf, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_LongerPdfWithLotsOfSymbolsIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL(
          "/pdf/accessibility/paragraphs-and-heading-untagged-nonsense.pdf")));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideLowAlphabeticPdf, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_PdfWithShortFirstPageFallsBackToSecondPage) {
  ExpectPdfDecisionForUrl("/reading_mode/short_cover_page.pdf",
                          /*expected_should_show=*/true,
                          ReadAnythingOmniboxChipDecision::kShowPdf);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_PdfWithLowAlphaFirstPageDoesNotFallBackToSecondPage) {
  ExpectPdfDecisionForUrl(
      "/reading_mode/low_alpha_first_page.pdf", /*expected_should_show=*/false,
      ReadAnythingOmniboxChipDecision::kHideLowAlphabeticPdf);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_MultiPageShortPdfIsNotCandidate) {
  ExpectPdfDecisionForUrl("/pdf/accessibility/multi-page.pdf",
                          /*expected_should_show=*/false,
                          ReadAnythingOmniboxChipDecision::kHideShortPdf);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_MultiPagePdfWithShortFirstAndLowAlphaSecondIsNotCandidate) {
  ExpectPdfDecisionForUrl(
      "/reading_mode/short_cover_low_alpha_second_page.pdf",
      /*expected_should_show=*/false,
      ReadAnythingOmniboxChipDecision::kHideLowAlphabeticPdf);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_MultiPagePdfStopsFallbackAfterSecondPage) {
  ExpectPdfDecisionForUrl("/reading_mode/prose_on_third_page.pdf",
                          /*expected_should_show=*/false,
                          ReadAnythingOmniboxChipDecision::kHideShortPdf);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_HtmlWithIframePdfIsNotTreatedAsPdf) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/pdf/test-iframe.html")));
  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(iframe));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideOptimizationGuide, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_LocalFileShorterPdfIsNotCandidate) {
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf")),
      base::FilePath(FILE_PATH_LITERAL("test.pdf")));
  ASSERT_TRUE(url.SchemeIsFile());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideShortPdf, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       CheckIfShouldSuggestReadingMode_NonHttpIsNotCandidate) {
  EXPECT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideNonHttp, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxBrowserTest,
    CheckIfShouldSuggestReadingMode_DeniedDomainIsNotCandidate) {
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://www.docs.google.com")));
  base::test::TestFuture<bool> future;

  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideDenyList, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       OnPageActionIgnored_IncrementsIgnoredCount) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 3);

  ReadAnythingEntryPointController::OnPageActionIgnored(browser());

  EXPECT_EQ(4, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerOmniboxBrowserTest,
                       OnPageActionIgnored_HidesChipAfterIgnoredThreshold) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  RegisterPageActionObserver();
  OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
      ->AddHintForTesting(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          std::optional<optimization_guide::OptimizationMetadata>());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  FireDebounceTimer();
  VerifyChipIsShowing(true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 2);

  ReadAnythingEntryPointController::OnPageActionIgnored(browser());

  VerifyChipIsShowing(false);
}

// This test needs to be in a separate test suite because it requires a mock
// OptimizationGuideKeyedService to delay the callback until after WebContents
// destruction, which must be registered before the profile is created.
class ReadAnythingEntryPointControllerTabCloseBrowserTest
    : public ReadAnythingEntryPointControllerTestBase {
 public:
  ReadAnythingEntryPointControllerTabCloseBrowserTest() {
    subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                RegisterMockOptimizationGuideKeyedServiceFactory));

    scoped_feature_list_.InitWithFeatures(
        {features::kReadAnythingOmniboxChip}, {});
  }

  void SetUpOnMainThread() override {
    ReadAnythingEntryPointControllerTestBase::SetUpOnMainThread();
    mock_optimization_guide_keyed_service_ =
        static_cast<testing::NiceMock<MockOptimizationGuideKeyedService>*>(
            OptimizationGuideKeyedServiceFactory::GetForProfile(
                browser()->GetProfile()));
    ASSERT_TRUE(mock_optimization_guide_keyed_service_);
  }

  void TearDownOnMainThread() override {
    mock_optimization_guide_keyed_service_ = nullptr;
    ReadAnythingEntryPointControllerTestBase::TearDownOnMainThread();
  }

  MockOptimizationGuideKeyedService& mock_optimization_guide_keyed_service() {
    return *mock_optimization_guide_keyed_service_;
  }

  void ExpectCheckResultWithoutOptimizationGuide(
      bool expected_result,
      ReadAnythingOmniboxChipDecision expected_decision) {
    EXPECT_CALL(
        mock_optimization_guide_keyed_service(),
        CanApplyOptimization(
            testing::_, optimization_guide::proto::READER_MODE_ELIGIBLE,
            testing::An<
                optimization_guide::OptimizationGuideDecisionCallback>()))
        .Times(0);

    base::test::TestFuture<bool> future;
    base::HistogramTester histogram_tester;
    ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
        browser(), future.GetCallback());

    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(future.Get(), expected_result);
    histogram_tester.ExpectUniqueSample(
        "Accessibility.ReadAnything.OmniboxChipDecision", expected_decision, 1);
  }

 private:
  static void RegisterMockOptimizationGuideKeyedServiceFactory(
      content::BrowserContext* context) {
    OptimizationGuideKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<MockOptimizationGuideKeyedService>>();
        }));
  }

  raw_ptr<testing::NiceMock<MockOptimizationGuideKeyedService>>
    mock_optimization_guide_keyed_service_;
  base::CallbackListSubscription subscription_;
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_TabClosedBeforeCallback) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Add a tab so we don't close the browser.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  optimization_guide::OptimizationGuideDecisionCallback callback;

  EXPECT_CALL(
      mock_optimization_guide_keyed_service(),
      CanApplyOptimization(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(
          [&](const GURL& url,
              optimization_guide::proto::OptimizationType optimization_type,
              optimization_guide::OptimizationGuideDecisionCallback cb) {
            callback = std::move(cb);
          });

  base::test::TestFuture<bool> future;

  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  ASSERT_TRUE(callback);

  TabRemovedWaiter waiter(browser()->GetTabStripModel());

  browser()->GetTabStripModel()->CloseWebContentsAt(
      browser()->GetTabStripModel()->active_index(),
      TabCloseTypes::CLOSE_USER_GESTURE);

  waiter.Wait();

  std::move(callback).Run(optimization_guide::OptimizationGuideDecision::kTrue,
                          optimization_guide::OptimizationMetadata());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_OptimizationGuideUnknownIsNotCandidate) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL("/long_text_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  EXPECT_CALL(
      mock_optimization_guide_keyed_service(),
      CanApplyOptimization(
          url, optimization_guide::proto::READER_MODE_ELIGIBLE,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(
          [](const GURL&, optimization_guide::proto::OptimizationType,
             optimization_guide::OptimizationGuideDecisionCallback callback) {
            std::move(callback).Run(
                optimization_guide::OptimizationGuideDecision::kUnknown,
                optimization_guide::OptimizationMetadata());
          });

  base::test::TestFuture<bool> future;
  base::HistogramTester histogram_tester;
  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kHideOptimizationGuideUnknown, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_LocalFileHtmlIsNotCandidate) {
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(),
      base::FilePath(FILE_PATH_LITERAL("long_text_page.html")));
  ASSERT_TRUE(url.SchemeIsFile());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  ExpectCheckResultWithoutOptimizationGuide(
      /*expected_result=*/false, ReadAnythingOmniboxChipDecision::kHideNonHttp);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_LocalFileHtmlWithIframePdfIsNotCandidate) {
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf")),
      base::FilePath(FILE_PATH_LITERAL("test-iframe.html")));
  ASSERT_TRUE(url.SchemeIsFile());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::RenderFrameHost* iframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(iframe));

  ExpectCheckResultWithoutOptimizationGuide(
      /*expected_result=*/false, ReadAnythingOmniboxChipDecision::kHideNonHttp);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_LocalFilePdfDoesNotQueryOptimizationGuide) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf/accessibility")),
      base::FilePath(FILE_PATH_LITERAL("paragraphs-and-heading-untagged.pdf")));
  ASSERT_TRUE(url.SchemeIsFile());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents));

  ExpectCheckResultWithoutOptimizationGuide(
      /*expected_result=*/true, ReadAnythingOmniboxChipDecision::kShowPdf);
}

namespace {

// Triggers `CheckIfShouldSuggestReadingMode()` as soon as `target_url` commits,
// before the PDF plugin subframe creates `PDFDocumentHelper`.
class CheckOnCommitObserver : public content::WebContentsObserver {
 public:
  CheckOnCommitObserver(BrowserWindowInterface* browser,
                        content::WebContents* contents,
                        GURL target_url,
                        base::OnceCallback<void(bool)> result_callback)
      : content::WebContentsObserver(contents),
        browser_(browser),
        target_url_(std::move(target_url)),
        result_callback_(std::move(result_callback)) {}

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!result_callback_ || !navigation_handle->IsInPrimaryMainFrame() ||
        !navigation_handle->HasCommitted() ||
        navigation_handle->GetURL() != target_url_) {
      return;
    }
    saw_no_helper_at_commit_ =
        !pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(*web_contents());
    histogram_tester_.emplace();
    ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
        browser_, std::move(result_callback_));
  }

  bool saw_no_helper_at_commit() const { return saw_no_helper_at_commit_; }
  const base::HistogramTester& histogram_tester() const {
    return *histogram_tester_;
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
  GURL target_url_;
  base::OnceCallback<void(bool)> result_callback_;
  bool saw_no_helper_at_commit_ = false;
  std::optional<base::HistogramTester> histogram_tester_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerTabCloseBrowserTest,
    CheckIfShouldSuggestReadingMode_LocalFilePdfBeforeHelperCreated) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf/accessibility")),
      base::FilePath(FILE_PATH_LITERAL("paragraphs-and-heading-untagged.pdf")));
  ASSERT_TRUE(url.SchemeIsFile());

  // Other features (such as commerce) query unrelated optimization types during
  // navigation; allow those while asserting READER_MODE_ELIGIBLE is not
  // queried.
  EXPECT_CALL(
      mock_optimization_guide_keyed_service(),
      CanApplyOptimization(
          testing::_, testing::_,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      mock_optimization_guide_keyed_service(),
      CanApplyOptimization(
          testing::_, optimization_guide::proto::READER_MODE_ELIGIBLE,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  base::test::TestFuture<bool> future;
  CheckOnCommitObserver observer(
      browser(), browser()->GetTabStripModel()->GetActiveWebContents(), url,
      future.GetCallback());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  EXPECT_TRUE(observer.saw_no_helper_at_commit());
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get());
  // The tab's omnibox controller may also run a debounced check if the PDF
  // takes longer than 1s to load on a slow bot, so verify every recorded
  // decision is `kShowPdf`.
  const int show_pdf_count = observer.histogram_tester().GetBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf);
  EXPECT_GE(show_pdf_count, 1);
  observer.histogram_tester().ExpectTotalCount(
      "Accessibility.ReadAnything.OmniboxChipDecision", show_pdf_count);
}

// In order to test that Omnibox isn't used in automated tests,
// an embedded_test_server needs to be set up in SetUpOnMainThread.
// Since this isn't needed for the rest of the omnibox tests, this is handled
// in a separate test subclass.
class ReadAnythingEntryPointControllerOmniboxAutomationBrowserTest
    : public ReadAnythingEntryPointControllerOmniboxBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kEnableAutomation);
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    InProcessBrowserTest::SetUpOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingEntryPointControllerOmniboxAutomationBrowserTest,
    CheckIfShouldSuggestReadingMode_AutomationEnabledIsNotCandidate) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/web_distiller/simple_article.html")));

  bool is_good_candidate = true;
  base::RunLoop run_loop;
  auto result_callback = base::BindOnce(
      [](bool* result_out, base::RunLoop* run_loop, bool result_in) {
        *result_out = result_in;
        run_loop->Quit();
      },
      &is_good_candidate, &run_loop);

  ReadAnythingEntryPointController::CheckIfShouldSuggestReadingMode(
      browser(), std::move(result_callback));
  run_loop.Run();

  EXPECT_FALSE(is_good_candidate);
}

class ReadAnythingEntryPointControllerUserEducationBrowserTest
    : public ReadAnythingEntryPointControllerTestBase {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    ReadAnythingEntryPointControllerTestBase::
        SetUpInProcessBrowserTestFixture();
    user_ed_override_ =
        BrowserWindowFeatures::GetUserDataFactoryForTesting()
            .AddOverrideForTesting(
                base::BindRepeating([](BrowserWindowInterface& window) {
                  return std::make_unique<
                      testing::NiceMock<MockBrowserUserEducationInterface>>(
                      &window);
                }));
  }

  MockBrowserUserEducationInterface* mock_user_education_interface() {
    return static_cast<MockBrowserUserEducationInterface*>(
        BrowserUserEducationInterface::From(browser()));
  }

 private:
  ui::UserDataFactory::ScopedOverride user_ed_override_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingEntryPointControllerUserEducationBrowserTest,
                       ToggleUI_KeyboardShortcutNotifiesFeatureUsed) {
  // Opening Reading Mode from the omnibox also marks its promo as used.
  EXPECT_CALL(*mock_user_education_interface(),
              NotifyFeaturePromoFeatureUsed(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *mock_user_education_interface(),
      NotifyFeaturePromoFeatureUsed(
          testing::Ref(
              feature_engagement::kIPHReadingModeKeyboardShortcutFeature),
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent))
      .Times(0);
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);
  testing::Mock::VerifyAndClearExpectations(mock_user_education_interface());

  EXPECT_CALL(
      *mock_user_education_interface(),
      NotifyFeaturePromoFeatureUsed(
          testing::Ref(
              feature_engagement::kIPHReadingModeKeyboardShortcutFeature),
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent))
      .Times(2);
  // Closes Reading Mode.
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kKeyboardShortcut);
  // Opens Reading Mode.
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kKeyboardShortcut);
}
