// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_view.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toasts/toast_view.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_editor_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/groups/ephemeral_tab_group_promotion_bubble_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_group_header.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/waap/initial_webui_window_metrics_manager.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/data_sharing/public/features.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/label_button_image_container.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/ash_element_identifiers.h"
#include "ash/public/cpp/tablet_mode.h"
#include "base/test/run_until.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/strings/grit/ui_strings.h"
#endif

class TabGroupEditorBubbleViewDialogBrowserTest : public DialogBrowserTest {
 public:
  TabGroupEditorBubbleViewDialogBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kTabGroupsFocusing, features::kNonGroupFocus},
        {data_sharing::features::kDataSharingFeature,
         data_sharing::features::kDataSharingJoinOnly});
  }

 protected:
  void ShowUi(const std::string& name) override {
    group_ = browser()->GetTabStripModel()->AddToNewGroup({0});
    browser()->GetTabStripModel()->OpenTabGroupEditor(group_.value());
  }

  // Returns the widget for the bubble opened by OpenTabGroupEditor(): the
  // editor bubble for regular groups, or the promotion bubble for ephemeral
  // groups.
  static views::Widget* WaitForAndGetEditorBubbleWidget() {
    auto find_open_widget = [](ui::ElementIdentifier id) -> views::Widget* {
      for (views::View* view : views::ElementTrackerViews::GetInstance()
                                   ->GetAllMatchingViewsInAnyContext(id)) {
        if (views::Widget* widget = view->GetWidget();
            widget && !widget->IsClosed()) {
          return widget;
        }
      }
      return nullptr;
    };

    views::Widget* widget =
        find_open_widget(TabGroupEditorBubbleView::kTabGroupEditorBubbleViewId);
    if (!widget) {
      widget = find_open_widget(EphemeralTabGroupPromotionBubbleView::
                                    kEphemeralTabGroupPromotionBubbleViewId);
    }
    if (!widget) {
      return nullptr;
    }

    views::test::WidgetVisibleWaiter(widget).Wait();
    return widget;
  }

  TabGroupModel* group_model() {
    return browser()->GetTabStripModel()->group_model();
  }

  std::optional<tab_groups::TabGroupId> group_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class TabGroupEditorBubbleViewPixelBrowserTest
    : public TabGroupEditorBubbleViewDialogBrowserTest {
 protected:
  void ShowUi(const std::string& name) override {
    if (name == "ephemeral_group") {
      // An ephemeral (non-group focus) group gets the promotion prompt rather
      // than the full editor. Open it through the same public entry point as
      // the default case so this test keeps exercising whatever UI backs it.
      group_ = browser()->GetTabStripModel()->EnterFocusMode({0});
      browser()->GetTabStripModel()->OpenTabGroupEditor(group_.value());
    } else {
      TabGroupEditorBubbleViewDialogBrowserTest::ShowUi(name);
    }
    views::Widget* widget = WaitForAndGetEditorBubbleWidget();
    if (widget) {
      auto* test_info = testing::UnitTest::GetInstance()->current_test_info();
      if (test_info && std::string(test_info->name()).find("InvokeUi_") == 0) {
        widget->widget_delegate()
            ->AsBubbleDialogDelegate()
            ->set_close_on_deactivate(false);
      }
    }
  }
};

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewPixelBrowserTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

// Pixel baseline for the ephemeral group promotion prompt (title, color picker
// and Create / Cancel buttons).
IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewPixelBrowserTest,
                       InvokeUi_ephemeral_group) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       NewTabInGroup) {
  base::HistogramTester histogram_tester;

  ShowUi("SetUp");

  TabGroupModel* group_model = browser()->GetTabStripModel()->group_model();
  std::vector<tab_groups::TabGroupId> group_list = group_model->ListTabGroups();
  ASSERT_EQ(1u, group_list.size());
  ASSERT_EQ(1u, group_model->GetTabGroup(group_list[0])->ListTabs().length());

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  views::Button* const new_tab_button =
      views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_NEW_TAB_IN_GROUP));
  EXPECT_NE(nullptr, new_tab_button);

  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), base::TimeTicks(), 0, 0);
  views::test::ButtonTestApi(new_tab_button).NotifyClick(released_event);

  EXPECT_EQ(2u, group_model->GetTabGroup(group_list[0])->ListTabs().length());

  histogram_tester.ExpectUniqueSample("TabGroups.TabGroupBubble.TabCount", 2,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kNewTabInGroup,
      1);
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       EmojiDoesNotCloseBubble) {
  ShowUi("SetUp");

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  auto* title_field = views::AsViewClass<views::Textfield>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleId,
          views::ElementTrackerViews::GetContextForWidget(editor_bubble)));
  ASSERT_NE(nullptr, title_field);

  // Create a test element to simulate the Emoji Picker.
  ui::test::TestElement emoji_picker(
      ash::kEmojiPickerElementId,
      views::ElementTrackerViews::GetContextForWidget(editor_bubble));
  emoji_picker.Show();

  // Execute Emoji command.
  title_field->ExecuteCommand(IDS_CONTENT_CONTEXT_EMOJI, 0);

  // Simulate focus shifting to the emoji picker (bubble deactivates).
  editor_bubble->Deactivate();
  base::WeakPtr<views::Widget> bubble_weak_ptr = editor_bubble->GetWeakPtr();
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return bubble_weak_ptr && !bubble_weak_ptr->IsActive();
  }));
  EXPECT_TRUE(bubble_weak_ptr && !bubble_weak_ptr->IsClosed());

  // Simulate user clicking back into the bubble (activating it and closing
  // picker).
  editor_bubble->Activate();
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return bubble_weak_ptr && bubble_weak_ptr->IsActive();
  }));
  emoji_picker.Hide();
  EXPECT_TRUE(bubble_weak_ptr && !bubble_weak_ptr->IsClosed());

  // Deactivate the bubble again (click away).
  editor_bubble->Deactivate();
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return !bubble_weak_ptr || bubble_weak_ptr->IsClosed();
  }));
  EXPECT_TRUE(!bubble_weak_ptr || bubble_weak_ptr->IsClosed());
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       EmojiPickerClickOffClosesBubble) {
  ShowUi("SetUp");

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  auto* title_field = views::AsViewClass<views::Textfield>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleId,
          views::ElementTrackerViews::GetContextForWidget(editor_bubble)));
  ASSERT_NE(nullptr, title_field);

  // Create a test element to simulate the Emoji Picker.
  ui::test::TestElement emoji_picker(
      ash::kEmojiPickerElementId,
      views::ElementTrackerViews::GetContextForWidget(editor_bubble));
  emoji_picker.Show();

  // Execute Emoji command.
  title_field->ExecuteCommand(IDS_CONTENT_CONTEXT_EMOJI, 0);

  // Deactivate the bubble (simulate clicking off the bubble while emoji picker
  // is open).
  editor_bubble->Deactivate();
  base::WeakPtr<views::Widget> bubble_weak_ptr = editor_bubble->GetWeakPtr();
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return bubble_weak_ptr && !bubble_weak_ptr->IsActive();
  }));
  EXPECT_TRUE(bubble_weak_ptr && !bubble_weak_ptr->IsClosed());

  // Simulate the emoji picker closing (clicking off both).
  emoji_picker.Hide();

  // Since the bubble was deactivated, it should close now.
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return !bubble_weak_ptr || bubble_weak_ptr->IsClosed();
  }));
  EXPECT_TRUE(!bubble_weak_ptr || bubble_weak_ptr->IsClosed());
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       ConvertingToTabletModeClosesEditorBubble) {
  ASSERT_FALSE(display::Screen::Get()->InTabletMode());
  ShowUi("SetUp");
  views::Widget* const editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);
  ASSERT_FALSE(editor_bubble->IsClosed());
  const base::WeakPtr<views::Widget> bubble_weak_ptr =
      editor_bubble->GetWeakPtr();
  // Name the group first, the way a user would before converting. The title is
  // committed to the model on each keystroke, so dismissing the bubble must
  // leave it in place rather than discard the edit.
  auto* const title_field = views::AsViewClass<views::Textfield>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleId,
          views::ElementTrackerViews::GetContextForWidget(editor_bubble)));
  ASSERT_NE(nullptr, title_field);
  title_field->InsertOrReplaceText(u"Vacation");
  ASSERT_EQ(u"Vacation",
            group_model()->GetTabGroup(group_.value())->visual_data()->title());
  ash::TabletMode::Get()->SetEnabledForTest(true);
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return !bubble_weak_ptr || bubble_weak_ptr->IsClosed();
  }));
  EXPECT_TRUE(!bubble_weak_ptr || bubble_weak_ptr->IsClosed());
  // Dismissing the bubble edits nothing: the group and its new name survive.
  ASSERT_TRUE(group_model()->ContainsTabGroup(group_.value()));
  EXPECT_EQ(u"Vacation",
            group_model()->GetTabGroup(group_.value())->visual_data()->title());
  ash::TabletMode::Get()->SetEnabledForTest(false);
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       ConvertingToClamshellModeClosesEditorBubble) {
  ash::TabletMode::Get()->SetEnabledForTest(true);
  ASSERT_TRUE(display::Screen::Get()->InTabletMode());
  ShowUi("SetUp");
  views::Widget* const editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);
  ASSERT_FALSE(editor_bubble->IsClosed());
  const base::WeakPtr<views::Widget> bubble_weak_ptr =
      editor_bubble->GetWeakPtr();
  ash::TabletMode::Get()->SetEnabledForTest(false);
  ASSERT_TRUE(base::test::RunUntil([&]() -> bool {
    return !bubble_weak_ptr || bubble_weak_ptr->IsClosed();
  }));
  EXPECT_TRUE(!bubble_weak_ptr || bubble_weak_ptr->IsClosed());
}
#endif

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest, Ungroup) {
  base::HistogramTester histogram_tester;

  // Allow the Ungroup command to be immediately performed for saved groups.
  if (tab_groups::DeletionDialogController::From(browser())) {
    tab_groups::DeletionDialogController::From(browser())
        ->SetPrefsPreventShowingDialogForTesting(
            /*should_prevent_dialog=*/true);
  }

  ShowUi("SetUp");

  TabStripModel* tsm = browser()->GetTabStripModel();
  ASSERT_EQ(1, tsm->count());
  TabGroupModel* group_model = tsm->group_model();
  std::vector<tab_groups::TabGroupId> group_list = group_model->ListTabGroups();
  ASSERT_EQ(1u, group_list.size());
  ASSERT_EQ(1u, group_model->GetTabGroup(group_list[0])->ListTabs().length());

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  views::Button* const ungroup_button =
      views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_UNGROUP));
  EXPECT_NE(nullptr, ungroup_button);

  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), base::TimeTicks(), 0, 0);
  views::test::ButtonTestApi(ungroup_button).NotifyClick(released_event);

  EXPECT_EQ(0u, group_model->ListTabGroups().size());
  EXPECT_FALSE(group_model->ContainsTabGroup(group_list[0]));
  EXPECT_EQ(1, tsm->count());

  // Should not record for 0 tabs.
  histogram_tester.ExpectTotalCount("TabGroups.TabGroupBubble.TabCount", 0);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kUngroup,
      1);
}

// TODO(crbug.com/388544209): Flaky on linux-win-cross-rel.
#if BUILDFLAG(IS_WIN)
#define MAYBE_MoveGroupToNewWindow DISABLED_MoveGroupToNewWindow
#else
#define MAYBE_MoveGroupToNewWindow MoveGroupToNewWindow
#endif
IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       MAYBE_MoveGroupToNewWindow) {
  base::HistogramTester histogram_tester;
  // Add a tab so theres more than just the group in the tabstrip
  InProcessBrowserTest::AddBlankTabAndShow(browser());

  ShowUi("SetUp");

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  views::Button* const move_group_button =
      views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::
              TAB_GROUP_HEADER_CXMENU_MOVE_GROUP_TO_NEW_WINDOW));
  EXPECT_NE(nullptr, move_group_button);

  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), base::TimeTicks(), 0, 0);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  views::test::ButtonTestApi(move_group_button).NotifyClick(released_event);
  ui_test_utils::WaitForBrowserSetLastActive(browser_created_observer.Wait());

  EXPECT_EQ(0u, group_model()->ListTabGroups().size());
  EXPECT_FALSE(group_model()->ContainsTabGroup(group_.value()));
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  BrowserWindowInterface* active_browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  ASSERT_NE(active_browser, browser());
  EXPECT_EQ(1, active_browser->GetTabStripModel()->count());
  EXPECT_EQ(1u, active_browser->GetTabStripModel()
                    ->group_model()
                    ->ListTabGroups()
                    .size());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kMoveGroupToNewWindow,
      1);
}

// TODO(crbug.com/388544209): Flaky on linux-win-cross-rel.
#if BUILDFLAG(IS_WIN)
#define MAYBE_MoveGroupToNewWindowWithTriggerTime \
  DISABLED_MoveGroupToNewWindowWithTriggerTime
#else
#define MAYBE_MoveGroupToNewWindowWithTriggerTime \
  MoveGroupToNewWindowWithTriggerTime
#endif
IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       MAYBE_MoveGroupToNewWindowWithTriggerTime) {
  auto move_group_with_event = [&](const ui::Event& event,
                                   base::TimeTicks expected_trigger_time) {
    InProcessBrowserTest::AddBlankTabAndShow(browser());
    ShowUi("SetUp");

    views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
    ASSERT_NE(nullptr, editor_bubble);

    views::Button* const move_group_button =
        views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
            TabGroupEditorBubbleView::
                TAB_GROUP_HEADER_CXMENU_MOVE_GROUP_TO_NEW_WINDOW));
    ASSERT_NE(nullptr, move_group_button);

    views::test::WidgetDestroyedWaiter bubble_destroyed_waiter(editor_bubble);
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    views::test::ButtonTestApi(move_group_button).NotifyClick(event);
    BrowserWindowInterface* new_browser = browser_created_observer.Wait();
    ASSERT_TRUE(new_browser);
    auto* manager = InitialWebUIWindowMetricsManager::From(new_browser);
    ASSERT_TRUE(manager);
    EXPECT_EQ(waap::NewWindowCreationSource::kMoveTabsToNewWindow,
              manager->GetCreationSourceForTesting());
    EXPECT_EQ(expected_trigger_time, manager->GetTriggerTimeForTesting());
    bubble_destroyed_waiter.Wait();
    CloseBrowserSynchronously(new_browser);
  };

  const base::TimeTicks trigger_time =
      base::TimeTicks::Now() - base::Milliseconds(25);
  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), trigger_time, 0, 0);
  ASSERT_NO_FATAL_FAILURE(move_group_with_event(released_event, trigger_time));

  // A synthetic kUnknown event receives a fallback timestamp from ui::Event and
  // must not be recorded as a user trigger time.
  ui::test::TestEvent unknown_event;
  ASSERT_FALSE(unknown_event.time_stamp().is_null());
  ASSERT_NO_FATAL_FAILURE(
      move_group_with_event(unknown_event, base::TimeTicks()));
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       MoveGroupToNewWindowDisabledWhenOnlyGroup) {
  TabStripModel* tsm = browser()->GetTabStripModel();
  // Collect tabs to close first before closing them to avoid modifying the
  // underlying tab collection while actively iterating over it.
  std::vector<tabs::TabInterface*> tabs_to_close;
  for (tabs::TabInterface* tab : *tsm) {
    if (tab->GetGroup() != group_) {
      tabs_to_close.push_back(tab);
    }
  }
  for (tabs::TabInterface* tab : tabs_to_close) {
    tsm->CloseWebContents(tab->GetContents(), TabCloseTypes::CLOSE_NONE);
  }

  ShowUi("SetUp");

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  views::Button* const move_group_button =
      views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::
              TAB_GROUP_HEADER_CXMENU_MOVE_GROUP_TO_NEW_WINDOW));
  EXPECT_NE(nullptr, move_group_button);
  EXPECT_FALSE(move_group_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       CollapsingGroupFreezesAllTabs) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  InProcessBrowserTest::AddBlankTabAndShow(browser());
  InProcessBrowserTest::AddBlankTabAndShow(browser());

  TabStripModel* tsm = browser()->GetTabStripModel();
  ASSERT_EQ(3, tsm->count());
  std::optional<tab_groups::TabGroupId> group = tsm->AddToNewGroup({0, 1});

  auto tab_has_freezing_vote = [&](int tab_index, FreezingVoteReason reason) {
    const auto* controller =
        tabs::TabFreezingVoteController::From(tsm->GetTabAtIndex(tab_index));
    return controller && controller->HasFreezingVote(reason);
  };

  ASSERT_FALSE(tab_has_freezing_vote(0, FreezingVoteReason::kCollapsedGroup));
  ASSERT_FALSE(tab_has_freezing_vote(1, FreezingVoteReason::kCollapsedGroup));
  ASSERT_FALSE(tab_has_freezing_vote(2, FreezingVoteReason::kCollapsedGroup));
  if (auto* tab_strip = browser_view->horizontal_tab_strip_for_testing()) {
    tab_strip->ToggleTabGroupCollapsedState(group.value());
  } else {
    views::View* anchor =
        browser_view->tab_strip_view()->GetTabGroupAnchorView(group.value());
    auto* tab_group_view = views::AsViewClass<TabGroupView>(anchor);
    if (!tab_group_view && anchor && anchor->parent()) {
      tab_group_view = views::AsViewClass<TabGroupView>(anchor->parent());
    }
    ASSERT_TRUE(tab_group_view);
    tab_group_view->ToggleCollapsedState(
        ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  }
  EXPECT_TRUE(tab_has_freezing_vote(0, FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(tab_has_freezing_vote(1, FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(tab_has_freezing_vote(2, FreezingVoteReason::kCollapsedGroup));
}

class TabGroupEditorBubbleViewDialogBrowserTestWithSavedGroup
    : public TabGroupEditorBubbleViewDialogBrowserTest {
 public:
  TabGroupEditorBubbleViewDialogBrowserTestWithSavedGroup() = default;

  void SetUpOnMainThread() override {
    TabGroupEditorBubbleViewDialogBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(tab_groups::WaitForTabGroupSyncServiceInitialized(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser()->GetProfile())));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTestWithSavedGroup,
                       UngroupSavedGroupShowsDialog) {
  base::HistogramTester histogram_tester;

  ShowUi("SetUp");

  TabStripModel* tsm = browser()->GetTabStripModel();
  ASSERT_EQ(1, tsm->count());
  TabGroupModel* group_model = tsm->group_model();
  std::vector<tab_groups::TabGroupId> group_list = group_model->ListTabGroups();
  ASSERT_EQ(1u, group_list.size());
  ASSERT_EQ(1u, group_model->GetTabGroup(group_list[0])->ListTabs().length());

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  {  // Ungroup the group.
    views::Button* const ungroup_button =
        views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
            TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_UNGROUP));
    ASSERT_NE(nullptr, ungroup_button);
    ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                  gfx::PointF(), base::TimeTicks(), 0, 0);
    views::test::ButtonTestApi(ungroup_button).NotifyClick(released_event);
  }

  // Make sure that the ungroup action did not occur.
  EXPECT_EQ(1u, group_model->ListTabGroups().size());
  EXPECT_TRUE(group_model->ContainsTabGroup(group_list[0]));
  EXPECT_EQ(1, tsm->count());

  // Make sure the dialog is shown, and fake clicking the button.
  tab_groups::DeletionDialogController* deletion_dialog_controller =
      tab_groups::DeletionDialogController::From(browser());
  EXPECT_TRUE(deletion_dialog_controller->IsShowingDialog());

  // Pull the dialog state and call the OnDialogOk method.
  deletion_dialog_controller->SimulateOkButtonForTesting();

  // Make sure that the ungroup action occurred.
  EXPECT_EQ(0u, group_model->ListTabGroups().size());
  EXPECT_FALSE(group_model->ContainsTabGroup(group_list[0]));
  EXPECT_EQ(1, tsm->count());
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTestWithSavedGroup,
                       CloseGroupedTab) {
  InProcessBrowserTest::AddBlankTabAndShow(browser());
  InProcessBrowserTest::AddBlankTabAndShow(browser());

  TabStripModel* tsm = browser()->GetTabStripModel();
  ASSERT_EQ(3, tsm->count());
  tsm->AddToNewGroup({0});
  tsm->ActivateTabAt(0);
  tsm->CloseSelectedTabs();
  tab_groups::DeletionDialogController* deletion_dialog_controller =
      tab_groups::DeletionDialogController::From(browser());

  EXPECT_TRUE(deletion_dialog_controller->IsShowingDialog());

  deletion_dialog_controller->SimulateOkButtonForTesting();

  EXPECT_FALSE(deletion_dialog_controller->IsShowingDialog());
  EXPECT_EQ(2, tsm->count());
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTestWithSavedGroup,
                       CloseGroupedTabWithPreventShowDialog) {
  InProcessBrowserTest::AddBlankTabAndShow(browser());
  InProcessBrowserTest::AddBlankTabAndShow(browser());

  tab_groups::DeletionDialogController* deletion_dialog_controller =
      tab_groups::DeletionDialogController::From(browser());
  deletion_dialog_controller->SetPrefsPreventShowingDialogForTesting(true);

  TabStripModel* tsm = browser()->GetTabStripModel();
  ASSERT_EQ(3, tsm->count());
  tsm->AddToNewGroup({0});
  tsm->ActivateTabAt(0);
  tsm->CloseSelectedTabs();

  EXPECT_FALSE(deletion_dialog_controller->IsShowingDialog());
  EXPECT_EQ(2, tsm->count());
}

class TabGroupEditorBubbleViewDialogBrowserTestWithFocusingEnabled
    : public TabGroupEditorBubbleViewDialogBrowserTest {
 public:
  TabGroupEditorBubbleViewDialogBrowserTestWithFocusingEnabled() {
    scoped_feature_list_.InitAndEnableFeature(features::kTabGroupsFocusing);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    TabGroupEditorBubbleViewDialogBrowserTestWithFocusingEnabled,
    ToggleFocusGroup) {
  ShowUi("SetUp");

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  TabStripModel* const tsm = browser()->GetTabStripModel();
  ASSERT_TRUE(group_.has_value());
  const tab_groups::TabGroupId group_id = group_.value();

  // 1. Initially, no group is focused.
  EXPECT_FALSE(tsm->GetFocusedGroup().has_value());
  histogram_tester.ExpectTotalCount("TabGroups.Focus.EntryPoint", 0);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);
  ASSERT_NE(nullptr, editor_bubble->GetContentsView());

  views::View* focus_button_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleFocusGroupButtonId,
          views::ElementTrackerViews::GetContextForView(
              editor_bubble->GetRootView()));
  ASSERT_NE(nullptr, focus_button_view);
  views::LabelButton* const focus_button =
      views::AsViewClass<views::LabelButton>(focus_button_view);
  EXPECT_EQ(focus_button->GetText(),
            l10n_util::GetStringUTF16(IDS_TAB_GROUP_HEADER_CXMENU_FOCUS_GROUP));

  // 2. Click to focus the group.
  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), base::TimeTicks(), 0, 0);
  base::WeakPtr<views::Widget> weak_widget = editor_bubble->GetWeakPtr();
  views::test::ButtonTestApi(focus_button).NotifyClick(released_event);

  // The bubble should close. Wait for it to be fully destroyed.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget; }));

  EXPECT_TRUE(tsm->GetFocusedGroup().has_value());
  EXPECT_EQ(group_id, tsm->GetFocusedGroup().value());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.EntryPoint", TabGroupFocusEntryPoint::kEditorBubble, 1);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kFocusOrUnfocusGroup,
      1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_FocusGroup"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_UnfocusGroup"));

  // 3. Open the editor again to unfocus.
  browser()->GetTabStripModel()->OpenTabGroupEditor(group_id);
  views::Widget* editor_bubble2 = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble2);
  ASSERT_NE(nullptr, editor_bubble2->GetContentsView());

  views::View* unfocus_button_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleUnfocusGroupButtonId,
          views::ElementTrackerViews::GetInstance()->GetContextForView(
              editor_bubble2->GetRootView()));
  ASSERT_NE(nullptr, unfocus_button_view);
  views::LabelButton* const unfocus_button =
      views::AsViewClass<views::LabelButton>(unfocus_button_view);
  EXPECT_EQ(
      unfocus_button->GetText(),
      l10n_util::GetStringUTF16(IDS_TAB_GROUP_HEADER_CXMENU_UNFOCUS_GROUP));

  // 4. Click to unfocus the group.
  base::WeakPtr<views::Widget> weak_widget2 = editor_bubble2->GetWeakPtr();
  views::test::ButtonTestApi(unfocus_button).NotifyClick(released_event);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget2; }));

  EXPECT_FALSE(tsm->GetFocusedGroup().has_value());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.EntryPoint", TabGroupFocusEntryPoint::kEditorBubble, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason", TabGroupFocusExitReason::kEditorBubble, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kFocusOrUnfocusGroup,
      2);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_FocusGroup"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_UnfocusGroup"));
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(
    TabGroupEditorBubbleViewDialogBrowserTestWithFocusingEnabled,
    FocusGroupIsAvailableInGuestProfile) {
  BrowserWindowInterface* const guest_browser = CreateGuestBrowser();
  const std::optional<tab_groups::TabGroupId> group_id =
      guest_browser->GetTabStripModel()->AddToNewGroup({0});
  ASSERT_TRUE(group_id.has_value());

  guest_browser->GetTabStripModel()->OpenTabGroupEditor(group_id.value());

  views::Widget* const editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);
  ASSERT_NE(nullptr, editor_bubble->GetContentsView());

  views::View* const focus_button_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleFocusGroupButtonId,
          views::ElementTrackerViews::GetContextForView(
              editor_bubble->GetRootView()));
  EXPECT_NE(nullptr, focus_button_view);
}
#endif

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       AdjustIfOffscreen) {
  browser()->GetWindow()->SetBounds(
      display::Screen::Get()
          ->GetDisplayNearestWindow(browser()->GetWindow()->GetNativeWindow())
          .work_area());

  group_ = browser()->GetTabStripModel()->AddToNewGroup({0});
  ASSERT_TRUE(group_.has_value());

  const gfx::Rect window_bounds =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetWidget()
          ->GetWindowBoundsInScreen();

  // Show the bubble near the top-left of the window. The frame arrow should
  // stay on the top-left without horizontal offset.
  std::unique_ptr<views::Widget> widget = TabGroupEditorBubbleView::Show(
      browser(), group_.value(),
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view(),
      gfx::Rect(window_bounds.x() + 50, window_bounds.y() + 50, 50, 30), false);
  views::test::WidgetVisibleWaiter(widget.get()).Wait();

  TabGroupEditorBubbleView* bubble_view =
      static_cast<TabGroupEditorBubbleView*>(
          widget->widget_delegate()->AsBubbleDialogDelegate());
  views::BubbleFrameView* frame_view = bubble_view->GetBubbleFrameView();

  EXPECT_EQ(frame_view->GetArrow(), views::BubbleBorder::Arrow::TOP_LEFT);
  EXPECT_EQ(frame_view->bubble_border()->arrow_offset(), 0);
  EXPECT_TRUE(window_bounds.Contains(bubble_view->GetBubbleBounds()));

  // Move the anchor near the bottom-left of the window. The frame arrow should
  // flip vertically to the bottom-left.
  bubble_view->SetAnchorRect(
      gfx::Rect(window_bounds.x() + 50, window_bounds.bottom() - 50, 50, 30));
  EXPECT_EQ(frame_view->GetArrow(), views::BubbleBorder::Arrow::BOTTOM_LEFT);
  EXPECT_EQ(frame_view->bubble_border()->arrow_offset(), 0);
  EXPECT_TRUE(window_bounds.Contains(bubble_view->GetBubbleBounds()));

  // Move the anchor near the top-right of the window. Because
  // `TabGroupEditorBubbleView` uses `PreferredArrowAdjustment::kOffset`, the
  // frame arrow remains `TOP_LEFT` and offsets horizontally to stay inside the
  // browser window.
  bubble_view->SetAnchorRect(
      gfx::Rect(window_bounds.right() - 80, window_bounds.y() + 50, 50, 30));
  EXPECT_EQ(frame_view->GetArrow(), views::BubbleBorder::Arrow::TOP_LEFT);
  EXPECT_NE(frame_view->bubble_border()->arrow_offset(), 0);
  EXPECT_TRUE(window_bounds.Contains(bubble_view->GetBubbleBounds()));

  // Move the anchor near the bottom-right of the window. The frame arrow flips
  // vertically to `BOTTOM_LEFT` and offsets horizontally to stay inside the
  // browser window.
  bubble_view->SetAnchorRect(gfx::Rect(window_bounds.right() - 80,
                                       window_bounds.bottom() - 50, 50, 30));
  EXPECT_EQ(frame_view->GetArrow(), views::BubbleBorder::Arrow::BOTTOM_LEFT);
  EXPECT_NE(frame_view->bubble_border()->arrow_offset(), 0);
  EXPECT_TRUE(window_bounds.Contains(bubble_view->GetBubbleBounds()));

  widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewDialogBrowserTest,
                       EditorBubbleNameChangeAndCloseGroupMetrics) {
  base::HistogramTester histogram_tester;
  InProcessBrowserTest::AddBlankTabAndShow(browser());
  ShowUi("SetUp");

  // 1. Rename the group and close the bubble.
  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  auto* title_field = views::AsViewClass<views::Textfield>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kTabGroupEditorBubbleId,
          views::ElementTrackerViews::GetContextForWidget(editor_bubble)));
  ASSERT_NE(nullptr, title_field);
  title_field->InsertOrReplaceText(u"Renamed Group");

  base::WeakPtr<views::Widget> weak_widget = editor_bubble->GetWeakPtr();
  editor_bubble->Close();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget; }));

  histogram_tester.ExpectBucketCount(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kNameChanged,
      1);

  // 2. Reopen the bubble and click "Close group".
  browser()->GetTabStripModel()->OpenTabGroupEditor(group_.value());
  views::Widget* editor_bubble2 = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble2);

  views::Button* const close_group_button =
      views::Button::AsButton(editor_bubble2->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP));
  ASSERT_NE(nullptr, close_group_button);

  ui::MouseEvent released_event(ui::EventType::kMouseReleased, gfx::PointF(),
                                gfx::PointF(), base::TimeTicks(), 0, 0);
  base::WeakPtr<views::Widget> weak_widget2 = editor_bubble2->GetWeakPtr();
  views::test::ButtonTestApi(close_group_button).NotifyClick(released_event);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_widget2; }));

  histogram_tester.ExpectBucketCount(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kCloseGroup,
      1);
}

class TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest
    : public TabGroupEditorBubbleViewDialogBrowserTest {
 public:
  TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kTabCopyLinks);
  }
  TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest(
      const TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest&) = delete;
  TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest& operator=(
      const TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest&) = delete;
  ~TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewCopyLinksDisabledBrowserTest,
                       CopyLinks_FeatureDisabled_MenuItemNotPresent) {
  ShowUi("SetUp");

  views::Widget* editor_bubble = WaitForAndGetEditorBubbleWidget();
  ASSERT_NE(nullptr, editor_bubble);

  views::Button* const copy_links_button =
      views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_COPY_LINKS));
  EXPECT_EQ(nullptr, copy_links_button);
}

class TabGroupEditorBubbleViewCopyLinksBrowserTest
    : public TabGroupEditorBubbleViewDialogBrowserTest {
 public:
  TabGroupEditorBubbleViewCopyLinksBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kTabCopyLinks);
  }

 protected:
  void CreateTabGroupWithUrlsAndOpenBubble(base::span<const GURL> urls) {
    ASSERT_FALSE(urls.empty());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), urls[0]));

    for (size_t i = 1; i < urls.size(); ++i) {
      InProcessBrowserTest::AddBlankTabAndShow(browser());
      ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), urls[i]));
    }

    TabStripModel* const tsm = browser()->GetTabStripModel();
    ASSERT_EQ(base::checked_cast<int>(urls.size()), tsm->count());

    std::vector<int> tab_indices;
    tab_indices.reserve(urls.size());
    for (size_t i = 0; i < urls.size(); ++i) {
      tab_indices.push_back(base::checked_cast<int>(i));
    }

    const tab_groups::TabGroupId group = tsm->AddToNewGroup(tab_indices);
    tsm->OpenTabGroupEditor(group);
  }

  void ClickCopyLinksAndWaitForBubbleClose() {
    views::Widget* const editor_bubble = WaitForAndGetEditorBubbleWidget();
    ASSERT_NE(nullptr, editor_bubble);

    views::Button* const copy_links_button =
        views::Button::AsButton(editor_bubble->GetContentsView()->GetViewByID(
            TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_COPY_LINKS));
    ASSERT_NE(nullptr, copy_links_button);

    views::test::WidgetDestroyedWaiter destroyed_waiter(editor_bubble);

    const ui::MouseEvent released_event(ui::EventType::kMouseReleased,
                                        gfx::PointF(), gfx::PointF(),
                                        base::TimeTicks(), 0, 0);
    views::test::ButtonTestApi(copy_links_button).NotifyClick(released_event);

    destroyed_waiter.Wait();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewCopyLinksBrowserTest,
                       CopyLinks_FeatureEnabled_CopiesValidUrls) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1 = embedded_test_server()->GetURL("a.com", "/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("b.com", "/title2.html");

  // The third tab has an internal URL (`chrome://version`), which should be
  // filtered out.
  ASSERT_NO_FATAL_FAILURE(CreateTabGroupWithUrlsAndOpenBubble(
      {url1, url2, GURL("chrome://version")}));

  ASSERT_NO_FATAL_FAILURE(ClickCopyLinksAndWaitForBubbleClose());

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_CopyLinks"));
  histogram_tester.ExpectBucketCount(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kCopyLinks,
      1);
  histogram_tester.ExpectUniqueSample("TabGroups.CopyLinks.Count", 2, 1);

  const std::vector<ui::ClipboardUrlInfo> url_infos =
      ui::clipboard_test_util::ReadURLs(ui::Clipboard::GetForCurrentThread(),
                                        /*data_dst=*/nullptr);
  ASSERT_EQ(2u, url_infos.size());
  EXPECT_EQ(url1, url_infos[0].url);
  EXPECT_EQ(url2, url_infos[1].url);

  ToastController* const toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(), ToastId::kLinkCopied);
  EXPECT_EQ(toast_controller->GetToastViewForTesting()
                ->label_for_testing()
                ->GetDisplayTextForTesting(),
            u"Links copied");
  histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                     ToastId::kLinkCopied, 1);
}

IN_PROC_BROWSER_TEST_F(TabGroupEditorBubbleViewCopyLinksBrowserTest,
                       CopyLinks_FeatureEnabled_ZeroValidUrls) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  ASSERT_NO_FATAL_FAILURE(CreateTabGroupWithUrlsAndOpenBubble(
      {GURL("chrome://version"), GURL("chrome://settings")}));

  ASSERT_NO_FATAL_FAILURE(ClickCopyLinksAndWaitForBubbleClose());

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupBubble_CopyLinks"));
  histogram_tester.ExpectBucketCount(
      "TabGroups.ContextMenu.EditorBubble.Action",
      tab_groups::saved_tab_groups::metrics::TabGroupEditorBubbleAction::
          kCopyLinks,
      1);
  histogram_tester.ExpectTotalCount("TabGroups.CopyLinks.Count", 0);

  const std::vector<ui::ClipboardUrlInfo> url_infos =
      ui::clipboard_test_util::ReadURLs(ui::Clipboard::GetForCurrentThread(),
                                        /*data_dst=*/nullptr);
  EXPECT_TRUE(url_infos.empty());
  EXPECT_TRUE(ui::clipboard_test_util::ReadText(
                  ui::Clipboard::GetForCurrentThread(),
                  ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr)
                  .empty());

  ToastController* const toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_FALSE(toast_controller->IsShowingToast());
  histogram_tester.ExpectBucketCount("Toast.TriggeredToShow",
                                     ToastId::kLinkCopied, 0);
}
