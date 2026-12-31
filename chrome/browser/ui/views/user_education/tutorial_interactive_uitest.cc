// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/user_education/common/tutorial/tutorial.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/webui/customize_buttons/customize_buttons_handler.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_ui.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/interaction/interaction_test_util_browser.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/interaction/tracked_element_webcontents.h"
#include "components/user_education/common/feature_promo/impl/feature_promo_controller_impl.h"
#include "components/user_education/common/help_bubble/help_bubble_params.h"
#include "components/user_education/common/tutorial/tutorial_description.h"
#include "components/user_education/common/tutorial/tutorial_registry.h"
#include "components/user_education/common/tutorial/tutorial_service.h"
#include "components/user_education/views/help_bubble_factory_views.h"
#include "components/user_education/views/help_bubble_view.h"
#include "components/user_education/views/help_bubble_views.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/interaction/interaction_sequence_test_util.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/view_utils.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

namespace {
constexpr char kTestTutorialId[] = "TutorialInteractiveUitest Tutorial";
constexpr char kTestTutorialMetricPrefix[] = "Test";
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kCustomEventType1);
}  // namespace

using user_education::FeaturePromoControllerImpl;
using user_education::HelpBubbleArrow;
using user_education::HelpBubbleViews;
using user_education::TutorialDescription;
using user_education::TutorialService;

class TutorialInteractiveUitest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    WaitForInitialWebUIToolbar(browser());
    GetTutorialService()->tutorial_registry()->AddTutorial(
        kTestTutorialId, GetDefaultTutorialDescription());
  }

  void TearDownOnMainThread() override {
    auto* const service = GetTutorialService();
    service->CancelTutorialIfRunning();
    service->tutorial_registry()->RemoveTutorialForTesting(kTestTutorialId);
  }

  static void ClearEventQueue() {
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 protected:
  TutorialService* GetTutorialService() {
    return static_cast<FeaturePromoControllerImpl*>(
               UserEducationServiceFactory::GetForBrowserContext(
                   browser()->GetProfile())
                   ->GetFeaturePromoControllerForTesting())
        ->tutorial_service_for_testing();
  }

  ui::TrackedElement* GetElement(ui::ElementIdentifier id) {
    return BrowserElements::From(browser())->GetElement(id);
  }

  TutorialDescription GetDefaultTutorialDescription() {
    return TutorialDescription::Create<kTestTutorialMetricPrefix>(
        TutorialDescription::BubbleStep(kToolbarAppMenuButtonElementId)
            .SetBubbleBodyText(IDS_TUTORIAL_TAB_GROUP_ADD_TAB_TO_GROUP)
            .SetBubbleArrow(HelpBubbleArrow::kTopRight),
        TutorialDescription::EventStep(kCustomEventType1),
        TutorialDescription::HiddenStep::WaitForActivated(
            kToolbarAppMenuButtonElementId),
        TutorialDescription::BubbleStep(kToolbarAppMenuButtonElementId)
            .SetBubbleBodyText(IDS_TUTORIAL_TAB_GROUP_ADD_TAB_TO_GROUP)
            .SetBubbleArrow(HelpBubbleArrow::kTopRight));
  }

  base::HistogramTester histogram_tester_;
};

IN_PROC_BROWSER_TEST_F(TutorialInteractiveUitest, SampleTutorial) {
  UNCALLED_MOCK_CALLBACK(TutorialService::CompletedCallback, completed);
  UNCALLED_MOCK_CALLBACK(TutorialService::AbortedCallback, aborted);

  GetTutorialService()->StartTutorial(
      kTestTutorialId, BrowserElements::From(browser())->GetContext(),
      completed.Get(), aborted.Get());
  ClearEventQueue();
  EXPECT_TRUE(GetTutorialService()->IsRunningTutorial());

  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      GetElement(kTabStripElementId), kCustomEventType1);
  ClearEventQueue();

  ui::test::InteractionTestUtil test_util;
  test_util.AddSimulator(
      std::make_unique<views::test::InteractionTestUtilSimulatorViews>());
  InteractionTestUtilBrowser::PopulateSimulators(test_util);
  EXPECT_EQ(ui::test::ActionResult::kSucceeded,
            test_util.PressButton(GetElement(kToolbarAppMenuButtonElementId)));
  ClearEventQueue();

  views::Button* default_button = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* const bubble =
        GetTutorialService()->currently_displayed_bubble_for_testing();
    if (!bubble || !bubble->IsA<HelpBubbleViews>()) {
      return false;
    }
    auto* const bubble_view = AsViewClass<user_education::HelpBubbleView>(
        bubble->AsA<HelpBubbleViews>()->bubble_view_for_testing());
    if (bubble_view && bubble_view->GetDefaultButtonForTesting() != nullptr) {
      default_button = bubble_view->GetDefaultButtonForTesting();
      return true;
    }
    return false;
  }));

  // Simulate pressing the default button to complete the tutorial.
  EXPECT_ASYNC_CALL_IN_SCOPE(
      completed, Run,
      views::test::InteractionTestUtilSimulatorViews::PressButton(
          default_button, ui::test::InteractionTestUtil::InputType::kKeyboard));

  const auto histogram_name =
      base::StringPrintf("Tutorial.%s.Completion", kTestTutorialMetricPrefix);
  histogram_tester_.ExpectBucketCount(histogram_name, 0, 0);
  histogram_tester_.ExpectBucketCount(histogram_name, 1, 1);
}

class WebUITutorialInteractiveUitest : public InteractiveBrowserTest {
 public:
  void SetUp() override {
    set_open_about_blank_on_browser_launch(true);
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    GetTutorialService()->tutorial_registry()->AddTutorial(
        kTestTutorialId, GetDefaultTutorialDescription());
    embedded_test_server()->StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    auto* const service = GetTutorialService();
    service->CancelTutorialIfRunning();
    service->tutorial_registry()->RemoveTutorialForTesting(kTestTutorialId);
    EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  auto CheckWebUIHelpBubbleIsShowing(bool showing) {
    return InAnyContext(CheckElement(
        CustomizeButtonsHandler::kCustomizeChromeButtonElementId,
        [](ui::TrackedElement* el) {
          return el->AsA<ui::TrackedElementWebUI>()
              ->handler()
              ->GetHelpBubbleHandler()
              ->IsHelpBubbleShowingForTesting(el->identifier());
        },
        showing));
  }

  auto StartTutorial(ui::ElementIdentifier page_id) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kHelpBubbleShownEvent);
    StateChange help_bubble_shown;
    help_bubble_shown.where = {"ntp-app", "ntp-customize-buttons",
                               "help-bubble"};
    help_bubble_shown.type = StateChange::Type::kExists;
    help_bubble_shown.event = kHelpBubbleShownEvent;

    auto steps =
        Steps(Do([this]() {
                auto* const service = GetTutorialService();
                service->StartTutorial(
                    kTestTutorialId,
                    BrowserElements::From(browser())->GetContext());
              }),
              WaitForStateChange(page_id, help_bubble_shown));
    AddDescriptionPrefix(steps, "StartTutorial()");
    return steps;
  }

  auto CancelTutorial(ui::ElementIdentifier page_id) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kHelpBubbleHiddenEvent);
    StateChange help_bubble_hidden;
    help_bubble_hidden.type = StateChange::Type::kDoesNotExist;
    help_bubble_hidden.where = {"ntp-app", "ntp-customize-buttons",
                                "help-bubble"};
    help_bubble_hidden.event = kHelpBubbleHiddenEvent;

    auto steps = Steps(Do([this]() {
                         auto* const service = GetTutorialService();
                         service->CancelTutorialIfRunning(kTestTutorialId);
                       }),
                       WaitForStateChange(page_id, help_bubble_hidden));
    AddDescriptionPrefix(steps, "CancelTutorial()");
    return steps;
  }

 protected:
  TutorialService* GetTutorialService() {
    return UserEducationServiceFactory::GetForBrowserContext(
               browser()->GetProfile())
        ->tutorial_service();
  }

  TutorialDescription GetDefaultTutorialDescription() {
    TutorialDescription description;
    description.steps.emplace_back(
        TutorialDescription::BubbleStep(
            CustomizeButtonsHandler::kCustomizeChromeButtonElementId)
            .SetBubbleBodyText(IDS_TUTORIAL_TAB_GROUP_ADD_TAB_TO_GROUP)
            .SetBubbleArrow(HelpBubbleArrow::kTopRight)
            .InAnyContext());
    description.steps.emplace_back(
        TutorialDescription::EventStep(kCustomEventType1));
    description.steps.emplace_back(
        TutorialDescription::BubbleStep(kToolbarAppMenuButtonElementId)
            .SetBubbleBodyText(IDS_TUTORIAL_TAB_GROUP_ADD_TAB_TO_GROUP));
    return description;
  }
};

// Regression test for crbug.com/40898569.
IN_PROC_BROWSER_TEST_F(WebUITutorialInteractiveUitest,
                       CloseTabWithTutorialBubble) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTabPageId);
  constexpr char kTabCloseButtonId[] = "Tab Close Button";
  RunTestSequence(
      AddInstrumentedTab(kNewTabPageId, chrome::ChromeUINewTabPageURLAsGURL()),
      StartTutorial(kNewTabPageId),
      NameViewRelative(
          kBrowserViewElementId, kTabCloseButtonId,
          base::BindOnce([](BrowserView* browser_view) -> views::View* {
            auto* const model = browser_view->browser()->GetTabStripModel();
            if (model->count() <= 1) {
              return nullptr;
            }
            views::View* const tab_view =
                browser_view->tab_strip_view()->GetTabAnchorView(
                    model->GetTabAtIndex(1)->GetHandle());
            if (auto* const tab = views::AsViewClass<Tab>(tab_view)) {
              return tab->close_button();
            }
            if (auto* const unified_tab =
                    views::AsViewClass<TabView>(tab_view)) {
              return unified_tab->close_button_for_testing();
            }
            return nullptr;
          })),
      PressButton(kTabCloseButtonId), WaitForHide(kNewTabPageId));
}

// Regression test for a possible cause of crbug.com/40070061.
IN_PROC_BROWSER_TEST_F(WebUITutorialInteractiveUitest,
                       CancelTutorialClosesBubble) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTabPageId);

  RunTestSequence(
      AddInstrumentedTab(kNewTabPageId, GURL("chrome://new-tab-page")),
      StartTutorial(kNewTabPageId), CheckWebUIHelpBubbleIsShowing(true),
      CancelTutorial(kNewTabPageId), CheckWebUIHelpBubbleIsShowing(false),
      StartTutorial(kNewTabPageId), CheckWebUIHelpBubbleIsShowing(true));
}

// Regression test for a possible cause of crbug.com/40070061.
IN_PROC_BROWSER_TEST_F(WebUITutorialInteractiveUitest,
                       StartTutorialTwiceInARow) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTabPageId);
  RunTestSequence(
      AddInstrumentedTab(kNewTabPageId, GURL("chrome://new-tab-page")),
      StartTutorial(kNewTabPageId), CheckWebUIHelpBubbleIsShowing(true),
      // This should cancel the previous tutorial and close the help bubble so
      // that the new tutorial can start immediately.
      StartTutorial(kNewTabPageId), CheckWebUIHelpBubbleIsShowing(true));
}
