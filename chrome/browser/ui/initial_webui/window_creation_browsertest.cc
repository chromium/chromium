// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/window_creation.h"

#include "base/memory/raw_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"
#include "chrome/browser/ui/tabs/existing_base_sub_menu_model.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/actions/actions.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/scoped_time.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/view.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_MAC)
#include "ui/base/accelerators/accelerator.h"
#endif  // !BUILDFLAG(IS_MAC)

namespace initial_webui {

namespace {

class TabMenuDelegate : public ui::SimpleMenuModel::Delegate {
 public:
  TabMenuDelegate(TabStripModel* tab_strip_model, int index)
      : tab_strip_model_(tab_strip_model), index_(index) {}

  void ExecuteCommand(int command_id, int event_flags) override {
    tab_strip_model_->ExecuteContextMenuCommand(
        tab_strip_model_->GetTabAtIndex(index_),
        static_cast<TabStripModel::ContextMenuCommand>(command_id));
  }

 private:
  const raw_ptr<TabStripModel> tab_strip_model_;
  const int index_;
};

void ExpectMoveTabsToNewWindowTriggerTime(
    ui_test_utils::BrowserCreatedObserver& observer,
    base::TimeTicks expected_trigger_time) {
  BrowserWindowInterface* new_browser = observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(NewWindowCreationSource::kMoveTabsToNewWindow,
            manager->GetCreationSourceForTesting());
  EXPECT_EQ(expected_trigger_time, manager->GetTriggerTimeForTesting());
}

void NavigateToTestLinkPage(BrowserWindowInterface* browser) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser, GURL("data:text/html,<a id='link' href='about:blank' "
                    "style='position:fixed;inset:0;display:block'>link</a>")));
}

void ExpectNavigationTriggerTime(
    ui_test_utils::BrowserCreatedObserver& observer,
    base::TimeTicks expected_trigger_time) {
  BrowserWindowInterface* new_browser = observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(NewWindowCreationSource::kNavigation,
            manager->GetCreationSourceForTesting());
  EXPECT_EQ(expected_trigger_time, manager->GetTriggerTimeForTesting());
}

}  // namespace

using InitialWebUIWindowCreationBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       CreateBrowserWindowAndRecordCreationSource) {
  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  BrowserWindowInterface* new_browser =
      CreateBrowserWindowAndRecordCreationSource(
          BrowserWindowCreateParams(*browser()->GetProfile(),
                                    /*from_user_gesture=*/false),
          NewWindowCreationSource::kNewEmptyWindow, trigger_time);

  ASSERT_TRUE(new_browser);
  ASSERT_NE(new_browser, browser());
  EXPECT_EQ(new_browser->GetProfile(), browser()->GetProfile());
  EXPECT_EQ(BrowserWindowInterface::TYPE_NORMAL, new_browser->GetType());
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(NewWindowCreationSource::kNewEmptyWindow,
            manager->GetCreationSourceForTesting());
  EXPECT_EQ(trigger_time, manager->GetTriggerTimeForTesting());
}

#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(
    InitialWebUIWindowCreationBrowserTest,
    AcceleratorPressedWithTimestampRecordsFromTriggerMetric) {
  constexpr char kFromTrigger[] =
      "InitialWebUI.NewWindow.NewEmptyWindow.WithExistingWindow."
      "BrowserWindow.FirstPaint.FromTrigger3";
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(kFromTrigger);
  // Records new-window metrics even if `browser()` has not painted.
  InitialWebUIMetricsService::SkipStartupForTesting();
  ui_test_utils::BrowserCreatedObserver browser_created_observer;

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  EXPECT_TRUE(browser_view->AcceleratorPressed(
      ui::Accelerator(ui::VKEY_N, ui::EF_PLATFORM_ACCELERATOR,
                      ui::Accelerator::KeyState::PRESSED, trigger_time)));

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(trigger_time, manager->GetTriggerTimeForTesting());
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kFromTrigger, 1);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       NewIncognitoWindowAcceleratorSetsTriggerTime) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  EXPECT_TRUE(browser_view->AcceleratorPressed(ui::Accelerator(
      ui::VKEY_N, ui::EF_PLATFORM_ACCELERATOR | ui::EF_SHIFT_DOWN,
      ui::Accelerator::KeyState::PRESSED, trigger_time)));

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  EXPECT_TRUE(new_browser->GetProfile()->IsIncognitoProfile());
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(trigger_time, manager->GetTriggerTimeForTesting());
}
#endif  // !BUILDFLAG(IS_MAC)

// Commands run without an input event, such as from the app menu, carry no
// event time.
IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       CommandWithoutInputEventHasNoTriggerTime) {
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_NEW_WINDOW));

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->GetTriggerTimeForTesting().is_null());
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       CreateBrowserWindowAsyncAndRecordCreationSource) {
  base::test::TestFuture<BrowserWindowInterface*> future;
  CreateBrowserWindowAndRecordCreationSource(
      BrowserWindowCreateParams(*browser()->GetProfile(),
                                /*from_user_gesture=*/false),
      NewWindowCreationSource::kTest, future.GetCallback());
  BrowserWindowInterface* new_browser = future.Get();

  ASSERT_TRUE(new_browser);
  ASSERT_NE(new_browser, browser());
  EXPECT_EQ(new_browser->GetProfile(), browser()->GetProfile());
  EXPECT_EQ(BrowserWindowInterface::TYPE_NORMAL, new_browser->GetType());
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(NewWindowCreationSource::kTest,
            manager->GetCreationSourceForTesting());
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       MoveActiveTabToNewWindowCommandRecordsTriggerTime) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(chrome::ExecuteCommandWithContext(
      browser(), IDC_MOVE_TAB_TO_NEW_WINDOW,
      actions::ActionInvocationContext::Builder()
          .SetProperty(chrome::kActionInvocationEventTimeKey, trigger_time)
          .Build()));

  ExpectMoveTabsToNewWindowTriggerTime(browser_created_observer, trigger_time);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       MoveTabToNewWindowContextMenuRecordsTriggerTime) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  TabMenuDelegate delegate(browser()->GetTabStripModel(), 0);
  TabMenuModel menu(&delegate, TabMenuModelDelegate::From(browser()),
                    browser()->GetTabStripModel(),
                    browser()->GetTabStripModel()->GetTabAtIndex(0));

  std::optional<size_t> move_index =
      menu.GetIndexOfCommandId(TabStripModel::CommandMoveTabsToNewWindow);
  ASSERT_TRUE(move_index.has_value());

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  {
    ui::ScopedTime scoped_event_time(ui::kInputEventTime, trigger_time);
    menu.ActivatedAt(*move_index, 0);
  }
  ExpectMoveTabsToNewWindowTriggerTime(browser_created_observer, trigger_time);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       MoveTabToNewWindowSubmenuRecordsTriggerTime) {
  ASSERT_TRUE(CreateBrowser(browser()->GetProfile()));
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  TabMenuDelegate delegate(browser()->GetTabStripModel(), 0);
  TabMenuModel menu(&delegate, TabMenuModelDelegate::From(browser()),
                    browser()->GetTabStripModel(),
                    browser()->GetTabStripModel()->GetTabAtIndex(0));

  std::optional<size_t> submenu_index =
      menu.GetIndexOfCommandId(TabStripModel::CommandMoveToExistingWindow);
  ASSERT_TRUE(submenu_index.has_value());
  ui::MenuModel* submenu = menu.GetSubmenuModelAt(*submenu_index);
  ASSERT_TRUE(submenu);
  ASSERT_GT(submenu->GetItemCount(), 0u);
  EXPECT_EQ(ExistingBaseSubMenuModel::kMinExistingWindowCommandId,
            submenu->GetCommandIdAt(0));

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  {
    ui::ScopedTime scoped_event_time(ui::kInputEventTime, trigger_time);
    submenu->ActivatedAt(0, 0);
  }
  ExpectMoveTabsToNewWindowTriggerTime(browser_created_observer, trigger_time);
}

// Views OmniboxViewViews is only created when WebUILocationBar is disabled.
class InitialWebUIWindowCreationBrowserTestWithViewsOmnibox
    : public InProcessBrowserTest {
 public:
  InitialWebUIWindowCreationBrowserTestWithViewsOmnibox() {
    scoped_feature_list_.InitWithFeatures(
        {}, {features::kWebUILocationBar, features::kWebUIToolbar});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTestWithViewsOmnibox,
                       OmniboxShiftEnterRecordsFromTriggerMetric) {
  constexpr char kFromTrigger[] =
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow."
      "BrowserWindow.FirstPaint.FromTrigger3";
  ASSERT_TRUE(embedded_test_server()->Start());
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  OmniboxViewViews* omnibox_view =
      browser_view->GetLocationBarView()->omnibox_view();
  ASSERT_TRUE(omnibox_view);

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(kFromTrigger);
  InitialWebUIMetricsService::SkipStartupForTesting();

  omnibox_view->SetFocus(/*is_user_initiated=*/true);
  omnibox_view->SetUserText(base::ASCIIToUTF16(
      embedded_test_server()->GetURL("/title1.html").spec()));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  ui::KeyEvent return_event(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                            ui::EF_SHIFT_DOWN, trigger_time);
  EXPECT_TRUE(
      static_cast<views::View*>(omnibox_view)->OnKeyPressed(return_event));

  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);
  auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
  ASSERT_TRUE(manager);
  EXPECT_EQ(NewWindowCreationSource::kNavigation,
            manager->GetCreationSourceForTesting());
  EXPECT_EQ(trigger_time, manager->GetTriggerTimeForTesting());

  waiter.Wait();
  histogram_tester.ExpectTotalCount(kFromTrigger, 1);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       RendererShiftClickLinkRecordsFromTriggerMetric) {
  constexpr char kFromTrigger[] =
      "InitialWebUI.NewWindow.Navigation.WithExistingWindow."
      "BrowserWindow.FirstPaint.FromTrigger3";
  ASSERT_NO_FATAL_FAILURE(NavigateToTestLinkPage(browser()));

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter waiter(kFromTrigger);
  InitialWebUIMetricsService::SkipStartupForTesting();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseDown,
                                   blink::WebInputEvent::kShiftKey,
                                   trigger_time);
  mouse_event.button = blink::WebMouseEvent::Button::kLeft;
  mouse_event.click_count = 1;
  mouse_event.SetPositionInWidget(50, 50);

  content::RenderWidgetHost* rwh = browser()
                                       ->GetTabStripModel()
                                       ->GetActiveWebContents()
                                       ->GetPrimaryMainFrame()
                                       ->GetRenderWidgetHost();
  rwh->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  rwh->ForwardMouseEvent(mouse_event);

  ASSERT_NO_FATAL_FAILURE(
      ExpectNavigationTriggerTime(browser_created_observer, trigger_time));
  waiter.Wait();
  histogram_tester.ExpectTotalCount(kFromTrigger, 1);
}

IN_PROC_BROWSER_TEST_F(InitialWebUIWindowCreationBrowserTest,
                       RendererSyntheticShiftClickDoesNotRecordTriggerTime) {
  ASSERT_NO_FATAL_FAILURE(NavigateToTestLinkPage(browser()));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(content::ExecJs(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      "document.getElementById('link').dispatchEvent("
      "new MouseEvent('click', {shiftKey: true, bubbles: true, cancelable: "
      "true}));"));

  ExpectNavigationTriggerTime(browser_created_observer, base::TimeTicks());
}
}  // namespace initial_webui
