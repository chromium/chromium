// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

namespace {

using EntryPoint = PickUpCujController::EntryPoint;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::ReturnRef;

constexpr std::pair<EntryPoint, ui::CustomElementEventType>
    kEntryPointEvents[] = {
        {EntryPoint::kBookmark, kPickUpEnteredViaBookmarkEventId},
        {EntryPoint::kHistory, kPickUpEnteredViaHistoryEventId},
        {EntryPoint::kNtpShortcut, kPickUpEnteredViaNtpShortcutEventId},
        {EntryPoint::kOmniboxHistory, kPickUpEnteredViaOmniboxHistoryEventId},
        {EntryPoint::kRecentTabs, kPickUpEnteredViaRecentTabsEventId},
        {EntryPoint::kReopenClosedTab, kPickUpEnteredViaReopenClosedTabEventId},
        {EntryPoint::kSavedTabGroup, kPickUpEnteredViaSavedTabGroupEventId},
        {EntryPoint::kTabSearch, kPickUpEnteredViaTabSearchEventId},
};

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElements(BrowserWindowInterface& browser, ui::ElementContext ctx)
      : BrowserElements(browser), ctx_(ctx) {}
  ui::ElementContext GetContext() override { return ctx_; }

 private:
  const ui::ElementContext ctx_;
};
DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class TestPickUpWindow {
 public:
  explicit TestPickUpWindow(
      Profile& profile,
      int initial_tabs = 0,
      ui::ElementContext ctx =
          ui::ElementContext::CreateFakeContextForTesting(1))
      : profile_(profile),
        tab_strip_model_(&delegate_, &profile),
        browser_view_(kBrowserViewElementId, ctx) {
    delegate_.SetBrowserWindowInterface(&browser_);
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(browser_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(browser_, GetProfile()).WillByDefault(Return(&profile));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, IsDeleteScheduled()).WillByDefault(Return(false));
    ON_CALL(browser_, capabilities()).WillByDefault(Return(nullptr));
    elements_.emplace(browser_, ctx);
    browser_view_.Show();

    auto sub = [&](ui::CustomElementEventType event) {
      subscriptions_.push_back(
          ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
              event, ctx,
              base::BindLambdaForTesting([this, event](ui::TrackedElement*) {
                events_.push_back(event);
              })));
    };
    for (auto [_, event] : kEntryPointEvents) {
      sub(event);
    }
    sub(kPickUpCompletedEventId);
    sub(kPickUpExitedQuickBounceEventId);

    controller_ = std::make_unique<PickUpCujController>(browser_);
    for (int i = 0; i < initial_tabs; ++i) {
      AddTab();
    }
  }

  ~TestPickUpWindow() {
    controller_.reset();
    tab_strip_model_.CloseAllTabs();
    delegate_.SetBrowserWindowInterface(nullptr);
  }

  tabs::TabInterface* AddTab(const char* url = "https://a.test",
                             bool foreground = true) {
    auto wc = content::WebContentsTester::CreateTestWebContents(&profile_.get(),
                                                                nullptr);
    content::WebContentsTester::For(wc.get())->NavigateAndCommit(GURL(url));
    auto* raw = wc.get();
    tab_strip_model_.AppendWebContents(std::move(wc), foreground);
    return tab_strip_model_.GetTabForWebContents(raw);
  }

  auto TakeEvents() { return std::exchange(events_, {}); }
  PickUpCujController& controller() { return *controller_; }
  MockBrowserWindowInterface& browser() { return browser_; }
  TabStripModel& model() { return tab_strip_model_; }
  void DestroyController() { controller_.reset(); }

 private:
  const raw_ref<Profile> profile_;
  ui::UnownedUserDataHost user_data_host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  TabStripModel tab_strip_model_;
  std::optional<TestBrowserElements> elements_;
  ui::test::TestElement browser_view_;
  std::vector<ui::CustomElementEventType> events_;
  std::vector<base::CallbackListSubscription> subscriptions_;
  std::unique_ptr<PickUpCujController> controller_;
};

class PickUpCujControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  PickUpCujControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 private:
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

TEST_F(PickUpCujControllerTest, AllEntryPointsCompleteAfterSustainedDwell) {
  TestPickUpWindow w(*profile(), /*initial_tabs=*/2);
  EXPECT_EQ(PickUpCujController::From(&w.browser()), &w.controller());
  EXPECT_EQ(PickUpCujController::From(nullptr), nullptr);

  auto* tab = w.model().GetActiveTab();
  for (auto [entry_point, start_event] : kEntryPointEvents) {
    PickUpCujController::NotifyRevisit(entry_point, tab->GetContents());
    task_environment()->FastForwardBy(base::Seconds(14));
    EXPECT_THAT(w.TakeEvents(), ElementsAre(start_event));

    task_environment()->FastForwardBy(base::Seconds(1));
    EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpCompletedEventId));

    // Post-completion tab switch does not emit a spurious exit.
    w.model().ActivateTabAt(0);
    w.model().ActivateTabAt(1);
    EXPECT_THAT(w.TakeEvents(), IsEmpty());
  }
}

TEST_F(PickUpCujControllerTest, BackNavigationQuickBounceAndIgnoredNavs) {
  TestPickUpWindow w(*profile(), /*initial_tabs=*/1);
  auto* tab = w.model().GetActiveTab();
  auto& controller = tab->GetContents()->GetController();

  // Initial revisit commit, same-document Back, and uncommitted Back do not
  // bounce.
  PickUpCujController::NotifyRevisit(EntryPoint::kBookmark, tab->GetContents());
  content::WebContentsTester::For(tab->GetContents())
      ->NavigateAndCommit(GURL("https://revisit.test/page1"));
  content::WebContentsTester::For(tab->GetContents())
      ->NavigateAndCommit(GURL("https://revisit.test/page2"));

  content::RenderFrameHostTester::For(tab->GetContents()->GetPrimaryMainFrame())
      ->SimulateUserActivation();
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://revisit.test/page2#section"),
      tab->GetContents()->GetPrimaryMainFrame())
      ->CommitSameDocument();
  content::NavigationSimulator::GoBack(tab->GetContents());

  controller.GetBackForwardCache().Flush();
  content::NavigationSimulator::GoBackAndFail(tab->GetContents(),
                                              net::ERR_ABORTED);
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaBookmarkEventId));

  // Primary main frame Back navigation before 15s emits quick bounce.
  content::NavigationSimulator::GoBack(tab->GetContents());
  EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpExitedQuickBounceEventId));

  // Forward navigation does not bounce and completes at 15s.
  PickUpCujController::NotifyRevisit(EntryPoint::kHistory, tab->GetContents());
  content::NavigationSimulator::GoForward(tab->GetContents());
  task_environment()->FastForwardBy(base::Seconds(15));
  EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaHistoryEventId,
                                          kPickUpCompletedEventId));
}

TEST_F(PickUpCujControllerTest, TabCloseAndTabSwitchQuickBounce) {
  TestPickUpWindow w(*profile(), /*initial_tabs=*/2);

  // Closing the target tab before 15s emits quick bounce.
  auto* target = w.AddTab("https://revisit.test");
  PickUpCujController::NotifyRevisit(EntryPoint::kReopenClosedTab,
                                     target->GetContents());
  task_environment()->FastForwardBy(base::Seconds(5));
  w.model().CloseWebContentsAt(w.model().GetIndexOfTab(target),
                               TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_THAT(w.TakeEvents(),
              ElementsAre(kPickUpEnteredViaReopenClosedTabEventId,
                          kPickUpExitedQuickBounceEventId));

  // Switching away to another tab before 15s emits quick bounce.
  PickUpCujController::NotifyRevisit(EntryPoint::kOmniboxHistory,
                                     w.model().GetActiveTab()->GetContents());
  task_environment()->FastForwardBy(base::Seconds(3));
  w.model().ActivateTabAt(0);
  EXPECT_THAT(w.TakeEvents(),
              ElementsAre(kPickUpEnteredViaOmniboxHistoryEventId,
                          kPickUpExitedQuickBounceEventId));
}

TEST_F(PickUpCujControllerTest, BackgroundRevisitAndPreemption) {
  TestPickUpWindow w(*profile(), /*initial_tabs=*/1);
  auto* fg_tab = w.model().GetActiveTab();
  auto* bg_tab = w.AddTab("https://bg.test", /*foreground=*/false);

  // Background revisits are ignored and do not disturb an active dwell.
  PickUpCujController::NotifyRevisit(EntryPoint::kBookmark, nullptr);
  PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                     bg_tab->GetContents());
  PickUpCujController::NotifyRevisit(EntryPoint::kHistory,
                                     fg_tab->GetContents());
  task_environment()->FastForwardBy(base::Seconds(5));
  PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                     bg_tab->GetContents());
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaHistoryEventId,
                                          kPickUpCompletedEventId));

  // Preemption resets the 15s dwell timer.
  PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                     fg_tab->GetContents());
  task_environment()->FastForwardBy(base::Seconds(10));
  PickUpCujController::NotifyRevisit(EntryPoint::kOmniboxHistory,
                                     fg_tab->GetContents());
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_THAT(w.TakeEvents(),
              ElementsAre(kPickUpEnteredViaBookmarkEventId,
                          kPickUpEnteredViaOmniboxHistoryEventId));
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpCompletedEventId));
}

TEST_F(PickUpCujControllerTest,
       WindowCloseCrossWindowDragAndTeardownSuppressExit) {
  // Closing the last tab suppresses quick bounce, and CloseAllTabsStopped
  // resets the suppression so a subsequent tab can still complete.
  {
    TestPickUpWindow w(*profile(), /*initial_tabs=*/1);
    PickUpCujController::NotifyRevisit(EntryPoint::kHistory,
                                       w.model().GetActiveTab()->GetContents());
    w.model().CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
    EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaHistoryEventId));

    auto* reopened = w.AddTab("https://reopened.test");
    PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                       reopened->GetContents());
    task_environment()->FastForwardBy(base::Seconds(15));
    EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaBookmarkEventId,
                                            kPickUpCompletedEventId));
  }

  // Cross-window drag detaches without emitting quick bounce.
  {
    TestPickUpWindow w1(*profile(), /*initial_tabs=*/2,
                        ui::ElementContext::CreateFakeContextForTesting(1));
    TestPickUpWindow w2(*profile(), /*initial_tabs=*/1,
                        ui::ElementContext::CreateFakeContextForTesting(2));
    auto* target = w1.model().GetActiveTab();
    PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                       target->GetContents());
    auto detached =
        w1.model().DetachTabAtForInsertion(w1.model().GetIndexOfTab(target));
    w2.model().InsertDetachedTabAt(1, std::move(detached),
                                   AddTabTypes::ADD_ACTIVE);
    task_environment()->FastForwardBy(base::Seconds(20));
    EXPECT_THAT(w1.TakeEvents(), ElementsAre(kPickUpEnteredViaBookmarkEventId));
    EXPECT_THAT(w2.TakeEvents(), IsEmpty());
  }

  // Controller destruction before 15s cancels the timer without dangling or
  // emitting exit/completion.
  {
    TestPickUpWindow w(*profile(), /*initial_tabs=*/2);
    PickUpCujController::NotifyRevisit(EntryPoint::kBookmark,
                                       w.model().GetActiveTab()->GetContents());
    w.DestroyController();
    task_environment()->FastForwardBy(base::Seconds(20));
    EXPECT_THAT(w.TakeEvents(), ElementsAre(kPickUpEnteredViaBookmarkEventId));
  }
}

}  // namespace
