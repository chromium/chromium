// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_view.h"

#include <algorithm>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/tab_strip_animations.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_view_horizontal_layout.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_footer_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_label_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_bubble_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/tab/agent_tab_indicator_view.h"
#include "chrome/browser/ui/views/tabs/tab/glow_hover_controller.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab/tab_title.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "media/base/media_switches.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_test_api.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button_controller.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget_utils.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "components/prefs/pref_service.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class TestWebContentsObserver : public content::WebContentsObserver {
 public:
  explicit TestWebContentsObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}
  ~TestWebContentsObserver() override = default;

  void DidStartLoading() override {
    if (start_loading_callback_) {
      std::move(start_loading_callback_).Run();
    }
  }

  void SetStartLoadingCallback(base::OnceClosure callback) {
    start_loading_callback_ = std::move(callback);
  }

 private:
  base::OnceClosure start_loading_callback_;
};

// This class observes TabStripModel for the first new tab that is added, then
// observes the changes to that new tab's title.
class NewTabTitleObserver : public TabStripModelObserver {
 public:
  explicit NewTabTitleObserver(
      TabStripModel* tab_strip_model,
      RootTabCollectionNode* root_node,
      base::RepeatingCallback<void(std::u16string_view)> title_changed_callback)
      : tab_strip_model_(tab_strip_model),
        root_node_(root_node),
        title_changed_callback_(title_changed_callback) {
    tab_strip_model_->AddObserver(this);
  }
  ~NewTabTitleObserver() override {  // NOLINT(modernize-use-equals-default)
    tab_strip_model_->RemoveObserver(this);
  }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kInserted) {
      const auto& insert = *change.GetInsert();
      const auto& content = insert.contents[0];
      TabCollectionNode* tab_node =
          root_node_->children()[1]->children()[content.index].get();
      TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
      views::Label* title = views::AsViewClass<views::Label>(
          tab_view->GetViewByElementId(kVerticalTabTitleElementId));
      views::PropertyChangedCallback callback =
          base::BindRepeating(
              [](views::Label* title) { return title->GetText(); }, title)
              .Then(title_changed_callback_);
      callback.Run();
      text_changed_subscription_ = title->AddTextChangedCallback(callback);
      tab_strip_model_->RemoveObserver(this);
    }
  }

 private:
  raw_ptr<TabStripModel> tab_strip_model_;
  raw_ptr<RootTabCollectionNode> root_node_;
  base::RepeatingCallback<void(std::u16string_view)> title_changed_callback_;
  base::CallbackListSubscription text_changed_subscription_;
};

class TestContextMenuController : public views::ContextMenuController {
 public:
  TestContextMenuController() = default;
  ~TestContextMenuController() override = default;

  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override {
    opened_ = true;
  }

  bool opened() const { return opened_; }

 private:
  bool opened_ = false;
};

class TabViewTestBase : public TabStripBrowserTestMixin<InProcessBrowserTest> {
 public:
  void SetUp() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_ =
        std::make_unique<views::test::MockActivationController>();
#endif
    TabStripBrowserTestMixin<InProcessBrowserTest>::SetUp();
  }

  void SetUpOnMainThread() override {
    TabStripBrowserTestMixin<InProcessBrowserTest>::SetUpOnMainThread();
#if BUILDFLAG(IS_MAC)
    // MockActivationController bypasses NativeWidgetMacNSWindowHost, preventing
    // InProcessBrowserTest's ScopedFakeFullKeyboardAccess from propagating to
    // FocusManager.
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetFocusManager()
        ->SetKeyboardAccessible(true);
#endif
  }

  void TearDownOnMainThread() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_.reset();
#endif
    TabStripBrowserTestMixin<InProcessBrowserTest>::TearDownOnMainThread();
  }

  void WaitForLayout(views::View* view) {
    ASSERT_TRUE(base::test::RunUntil([&]() { return !view->needs_layout(); }));
  }

  static void LayoutTab(TabView* tab) {
    tab->InvalidateLayout();
    tab->SetBoundsRect(tab->bounds());
  }

  static AlertIndicatorButton* GetAlertIndicator(TabView* tab) {
    return views::AsViewClass<AlertIndicatorButton>(
        tab->GetViewByElementId(kTabAlertIndicatorButtonElementId));
  }

  static void StopFadeAnimationIfNecessary(TabView* tab) {
    if (gfx::Animation* fade_animation =
            GetAlertIndicator(tab)->fade_animation_.get()) {
      fade_animation->Stop();
    }
  }

  static base::Time GetCameraMicIndicatorStartTime(TabView* tab) {
    return GetAlertIndicator(tab)->camera_mic_indicator_start_time_;
  }

  static void SetCameraMicIndicatorStartTime(TabView* tab, base::Time time) {
    GetAlertIndicator(tab)->camera_mic_indicator_start_time_ = time;
  }

  static base::TimeDelta GetFadeoutAnimationDuration(TabView* tab) {
    return GetAlertIndicator(tab)->fadeout_animation_duration_for_testing_;
  }
  TabView* GetTabView(int index) {
    auto* region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
    if (!region_view) {
      return nullptr;
    }
    tabs::TabInterface* tab = tab_strip_model()->GetTabAtIndex(index);
    if (!tab) {
      return nullptr;
    }
    return views::AsViewClass<TabView>(
        region_view->GetTabAnchorView(tab->GetHandle()));
  }

  void ResetTabHoverStates() {
    for (int i = 0; i < tab_strip_model()->count(); ++i) {
      if (TabView* tab_view = GetTabView(i)) {
        tab_view->UpdateHovered(false);
        if (GlowHoverController* hover_controller =
                tab_view->GetHoverControllerForTesting()) {
          hover_controller->Hide(TabStyle::HideHoverStyle::kImmediate);
        }
      }
    }
  }

  void AppendTab() {
    TabStripBrowserTestMixin<InProcessBrowserTest>::AppendTab();
    RunScheduledLayouts();
    ResetTabHoverStates();
  }

  void AppendPinnedTab() {
    TabStripBrowserTestMixin<InProcessBrowserTest>::AppendPinnedTab();
    RunScheduledLayouts();
    ResetTabHoverStates();
  }

 private:
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  // Emulates widget activation in-process via RAII so parallel browser_tests
  // shards cannot steal OS window activation and clobber FocusManager focus.
  std::unique_ptr<views::test::MockActivationController> activation_controller_;
#endif
};

class TabViewTest : public TabViewTestBase,
                    public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }

  void SwapThemeSupplier(scoped_refptr<CustomThemeSupplier> theme_supplier) {
    ThemeServiceFactory::GetForProfile(browser()->GetProfile())
        ->SwapThemeSupplier(std::move(theme_supplier));
  }

  void SetUpOnMainThread() override {
    TabViewTestBase::SetUpOnMainThread();
    if (GetParam() == TabStripOrientation::kHorizontal) {
      ResetTabHoverStates();
    }
  }

  ui::KeyboardCode PreviousKey() const {
    return GetParam() == TabStripOrientation::kVertical ? ui::VKEY_UP
                                                        : ui::VKEY_LEFT;
  }

  ui::KeyboardCode NextKey() const {
    return GetParam() == TabStripOrientation::kVertical ? ui::VKEY_DOWN
                                                        : ui::VKEY_RIGHT;
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         TabViewTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

IN_PROC_BROWSER_TEST_P(TabViewTest, IconDataChanged) {
  ASSERT_TRUE(embedded_test_server()->Start());

  auto* icon = BrowserElementsViews::From(browser())->GetViewAs<TabIcon>(
      kTabIconElementId);

  // Expect the favicon to be in the active state and not be loading initially.
  ASSERT_TRUE(icon->GetActiveStateForTesting());
  ASSERT_FALSE(icon->GetShowingLoadingAnimation());
  ASSERT_FALSE(icon->GetShowingAttentionIndicator());
  ASSERT_FALSE(icon->GetShowingDiscardIndicator());

  // After changing network state, expect the favicon to be loading.
  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();
  TestWebContentsObserver observer(web_contents);
  base::RunLoop run_loop;
  observer.SetStartLoadingCallback(run_loop.QuitClosure());
  browser()->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                         embedded_test_server()->GetURL("/title1.html"),
                         ui::mojom::WindowOpenDisposition::kCurrentTab,
                         ui::PAGE_TRANSITION_LINK),
                     base::DoNothing());
  run_loop.Run();
  EXPECT_TRUE(icon->GetShowingLoadingAnimation());
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  // After setting the tab as blocked, expect the attention indicator to not be
  // showing because the tab is active.
  tab_strip_model()->SetTabBlocked(0, true);
  EXPECT_FALSE(icon->GetShowingAttentionIndicator());

  // After adding a new tab, the old tab is no longer activated so the icon
  // should not be active, and the attention indicator should be showing.
  AppendTab();
  EXPECT_FALSE(icon->GetActiveStateForTesting());
  EXPECT_TRUE(icon->GetShowingAttentionIndicator());

  // After setting the tab as not blocked, expect the attention indicator to not
  // be showing.
  tab_strip_model()->SetTabBlocked(0, false);
  EXPECT_FALSE(icon->GetShowingAttentionIndicator());

  // After setting the tab as needing attention, expect the attention indicator
  // to be showing.
  tabs::TabInterface* tab = tab_strip_model()->GetTabAtIndex(0);
  TabUIHelper::From(tab)->SetNeedsAttention(true);
  EXPECT_TRUE(icon->GetShowingAttentionIndicator());

  // After discarding the tab, the icon should show the discard indicator.
  performance_manager::user_tuning::UserPerformanceTuningManager::GetInstance()
      ->DiscardPageForTesting(tab->GetContents());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return icon->GetShowingDiscardIndicator(); }));
}

IN_PROC_BROWSER_TEST_P(TabViewTest, TitleDataChanged) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL initial_url = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  views::Label* title =
      BrowserElementsViews::From(browser())->GetViewAs<views::Label>(
          kVerticalTabTitleElementId);

  // Expect the initial title to match the one in content/test/data/title2.html
  EXPECT_EQ(u"Title Of Awesomeness", title->GetText());

  // After navigating, expect title to be updated and match the one in
  // content/test/data/title3.html
  GURL changed_url = embedded_test_server()->GetURL("/title3.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), changed_url));
  EXPECT_EQ(u"Title Of More Awesomeness", title->GetText());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, TitleLoading) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL initial_url = embedded_test_server()->GetURL("/link_new_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  // Open a link to a new page. Expect that the title shows a loading
  // placeholder
#if BUILDFLAG(IS_MAC)
  std::u16string expected_title =
      l10n_util::GetStringUTF16(IDS_BROWSER_WINDOW_MAC_TAB_UNTITLED);
#else
  std::u16string expected_title =
      l10n_util::GetStringUTF16(IDS_TAB_LOADING_TITLE);
#endif
  base::RunLoop run_loop;
  NewTabTitleObserver observer(
      browser()->GetTabStripModel(), root_node(),
      base::BindRepeating(
          [&](base::RepeatingClosure quit_closure,
              std::u16string expected_title, std::u16string_view title) {
            if (title == expected_title) {
              quit_closure.Run();
            }
          },
          run_loop.QuitClosure(), expected_title));
  ASSERT_TRUE(
      ExecJs(browser()->GetTabStripModel()->GetActiveWebContents(),
             "setTimeout(() => "
             "document.getElementById('new-page-link').click(), 1000);"));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(TabViewTest, AlertIndicatorDataChanged) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  auto* alert_indicator = GetAlertIndicator(tab_view);
  auto* icon = tab_view->GetTabIconForTesting();
  auto* close_button = tab_view->close_button_for_testing();

  // The alert indicator should not be visible initially; icon and close button
  // are visible on an active unpinned tab.
  ASSERT_TRUE(icon->GetVisible());
  ASSERT_FALSE(alert_indicator->GetVisible());
  ASSERT_TRUE(close_button->GetVisible());
  ASSERT_EQ(std::nullopt, alert_indicator->alert_state_for_testing());
  ASSERT_EQ(std::nullopt, alert_indicator->showing_alert_state());

  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();

  // After changing the tab alert state, expect the indicator to be visible.
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  web_contents->SetAudioMuted(false);
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);
  WaitForLayout(tab_view);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_TRUE(close_button->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->showing_alert_state());

  // After changing the tab alert, expect the indicator state to change.
  web_contents->SetAudioMuted(true);
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);
  WaitForLayout(tab_view);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_TRUE(close_button->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->showing_alert_state());

  // After removing the tab alert, expect the indicator to still be visible
  // (because it is fading out).
  scoped_closure_runner.RunAndReset();
  // There is a 2 second hysteresis for the audible state, controlled by
  // RecentlyAudibleHelper. Fire the timer manually to remove the tab alert.
  RecentlyAudibleHelper* recently_audible_helper =
      RecentlyAudibleHelper::FromWebContents(web_contents);
  recently_audible_helper->SetNotRecentlyAudibleForTesting();
  recently_audible_helper->FireRecentlyAudibleTimerForTesting();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);
  WaitForLayout(tab_view);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_TRUE(close_button->GetVisible());
  EXPECT_EQ(std::nullopt, alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->showing_alert_state());

  // Stop the fade animation to verify that the indicator hides and the icon and
  // close button remain visible.
  StopFadeAnimationIfNecessary(tab_view);
  WaitForLayout(tab_view);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_FALSE(alert_indicator->GetVisible());
  EXPECT_TRUE(close_button->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, AlertIndicatorDataChanged_PinnedTab) {
  AppendPinnedTab();
  content::WebContents* web_contents = tab_strip_model()->GetWebContentsAt(0);
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL(url::kAboutBlankURL)));
  tab_strip_model()->ActivateTabAt(1);
  TabView* media_tab = GetTabView(0);
  ASSERT_TRUE(media_tab);
  WaitForLayout(media_tab);

  auto* icon = media_tab->GetTabIconForTesting();
  auto* alert_indicator = GetAlertIndicator(media_tab);
  auto* close_button = media_tab->close_button_for_testing();

  // Pinned inactive tab only has an icon; close button and alert indicator are
  // hidden.
  ASSERT_TRUE(icon->GetVisible());
  ASSERT_FALSE(alert_indicator->GetVisible());
  ASSERT_FALSE(close_button->GetVisible());
  ASSERT_EQ(std::nullopt, alert_indicator->alert_state_for_testing());
  ASSERT_EQ(std::nullopt, alert_indicator->showing_alert_state());

  // After changing the tab alert state, expect the indicator to be visible and
  // the icon to be hidden (swapped).
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  web_contents->SetAudioMuted(false);
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetTabAtIndex(0),
                                      TabChangeType::kAll);
  WaitForLayout(media_tab);
  EXPECT_FALSE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(close_button->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->showing_alert_state());

  // After changing the tab alert, expect the indicator state to change while
  // the icon remains hidden.
  web_contents->SetAudioMuted(true);
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetTabAtIndex(0),
                                      TabChangeType::kAll);
  WaitForLayout(media_tab);
  EXPECT_FALSE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(close_button->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->showing_alert_state());

  // After removing the tab alert, expect the indicator to still be visible
  // (because it is fading out) and the icon to remain hidden.
  scoped_closure_runner.RunAndReset();
  // There is a 2 second hysteresis for the audible state, controlled by
  // RecentlyAudibleHelper. Fire the timer manually to remove the tab alert.
  RecentlyAudibleHelper* recently_audible_helper =
      RecentlyAudibleHelper::FromWebContents(web_contents);
  recently_audible_helper->SetNotRecentlyAudibleForTesting();
  recently_audible_helper->FireRecentlyAudibleTimerForTesting();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetTabAtIndex(0),
                                      TabChangeType::kAll);
  WaitForLayout(media_tab);
  EXPECT_FALSE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(close_button->GetVisible());
  EXPECT_EQ(std::nullopt, alert_indicator->alert_state_for_testing());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->showing_alert_state());

  // Stop the fade animation directly to verify that the indicator hides and the
  // icon is restored.
  StopFadeAnimationIfNecessary(media_tab);
  WaitForLayout(media_tab);
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_FALSE(alert_indicator->GetVisible());
  EXPECT_FALSE(close_button->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, AlertIndicatorMuteEnabled) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  auto* alert_indicator =
      BrowserElementsViews::From(browser())->GetViewAs<AlertIndicatorButton>(
          kTabAlertIndicatorButtonElementId);

  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);

  // The audio playing indicator should be visible but not enabled, because the
  // flag kEnableTabMuting is off.
  WaitForLayout(tab_view);
  ASSERT_TRUE(alert_indicator->GetVisible());
  ASSERT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->alert_state_for_testing());
  ASSERT_FALSE(alert_indicator->GetEnabled());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, CloseButtonPressed) {
  // Add a second tab.
  AppendTab();

  // The second tab is the second child of the unpinned collection.
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[1].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  TabCloseButton* close_button = tab_view->close_button_for_testing();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return close_button->GetVisible(); }));

  // Expect there to be two tabs initially.
  ASSERT_EQ(2, tab_strip_model()->count());

  // After pressing the close button, there should only be 1 tab remaining.
  close_button->button_controller()->NotifyClick();
  EXPECT_EQ(1, tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, RenderInactiveWhenClosing) {
  // Add a second tab.
  AppendTab();
  ASSERT_EQ(2, tab_strip_model()->count());

  // The second tab is active.
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[1].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  tab_view->UpdateHovered(true);

  ASSERT_TRUE(tab_view->IsActive());
  EXPECT_TRUE(tab_view->IsHoverAnimationActive());

  // Close the tab.
  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);

  // The tab_view should now be inactive despite being the active tab
  // just before closing.
  EXPECT_FALSE(tab_view->IsActive());
  EXPECT_TRUE(tab_view->IsHoverAnimationActive());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, PinnedTabsHideCloseButton) {
  AppendPinnedTab();

  // The initial tab is the first child of the pinned collection.
  TabCollectionNode* tab_node = pinned_collection_node()->children()[0].get();
  TabView* tab = views::AsViewClass<TabView>(tab_node->view());

  // The favicon should be visible but the close button is not.
  EXPECT_TRUE(tab->GetViewByElementId(kTabIconElementId)->GetVisible());
  EXPECT_FALSE(
      tab->GetViewByElementId(kTabAlertIndicatorButtonElementId)->GetVisible());
  EXPECT_FALSE(tab->close_button_for_testing()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, LogsTabCloseMetrics) {
  base::UserActionTester user_action_tester;

  AppendTab();
  TabCollectionNode* tab_node = root_node()->GetNodeForHandle(
      tab_strip_model()->GetActiveTab()->GetHandle());
  TabCloseButton* close_button =
      views::AsViewClass<TabView>(tab_node->view())->close_button_for_testing();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return close_button->GetVisible(); }));

  close_button->button_controller()->NotifyClick();

  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_NoAlertIndicator"), 1);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, LogsTabCloseMetrics_AudioIndicator) {
  base::UserActionTester user_action_tester;

  AppendTab();
  RecentlyAudibleHelper::FromWebContents(tab_strip_model()->GetWebContentsAt(0))
      ->SetCurrentlyAudibleForTesting();
  tab_strip_model()->ActivateTabAt(0);

  TabCollectionNode* tab_node = root_node()->GetNodeForHandle(
      tab_strip_model()->GetActiveTab()->GetHandle());
  TabCloseButton* close_button =
      views::AsViewClass<TabView>(tab_node->view())->close_button_for_testing();
  ASSERT_TRUE(close_button->GetVisible());

  close_button->button_controller()->NotifyClick();

  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_AudioIndicator"), 1);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, LogsTabCloseMetrics_RecordingIndicator) {
  base::UserActionTester user_action_tester;

  AppendTab();
  blink::mojom::StreamDevices devices;
  blink::MediaStreamDevice video_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE, "fake_media_device",
      "fake_media_device");
  devices.video_device = video_device;
  MediaCaptureDevicesDispatcher* dispatcher =
      MediaCaptureDevicesDispatcher::GetInstance();

  std::unique_ptr<content::MediaStreamUI> video_stream_ui =
      dispatcher->GetMediaStreamCaptureIndicator()->RegisterMediaStream(
          tab_strip_model()->GetWebContentsAt(0), devices);
  video_stream_ui->OnStarted(
      base::RepeatingClosure(), content::MediaStreamUI::SourceCallback(),
      /*label=*/std::string(),
      /*screen_capture_ids=*/{}, content::MediaStreamUI::StateChangeCallback());
  tab_strip_model()->ActivateTabAt(0);

  TabCollectionNode* tab_node = root_node()->GetNodeForHandle(
      tab_strip_model()->GetActiveTab()->GetHandle());
  TabCloseButton* close_button =
      views::AsViewClass<TabView>(tab_node->view())->close_button_for_testing();
  ASSERT_TRUE(close_button->GetVisible());

  close_button->button_controller()->NotifyClick();

  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_RecordingIndicator"),
            1);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, LogsTabCloseMetrics_SplitView) {
  base::UserActionTester user_action_tester;

  AppendSplitTab();
  TabCollectionNode* tab_node = root_node()->GetNodeForHandle(
      tab_strip_model()->GetActiveTab()->GetHandle());
  TabCloseButton* close_button =
      views::AsViewClass<TabView>(tab_node->view())->close_button_for_testing();
  WaitForLayout(tab_node->view());
  ASSERT_TRUE(close_button->GetVisible());

  close_button->button_controller()->NotifyClick();

  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_NoAlertIndicator"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_StartTabInSplit"), 1);

  user_action_tester.ResetCounts();

  AppendSplitTab();
  tab_node = root_node()->GetNodeForHandle(
      tab_strip_model()
          ->GetTabAtIndex(tab_strip_model()->active_index() + 1)
          ->GetHandle());
  close_button =
      views::AsViewClass<TabView>(tab_node->view())->close_button_for_testing();
  WaitForLayout(tab_node->view());
  ASSERT_TRUE(close_button->GetVisible());

  close_button->button_controller()->NotifyClick();

  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_NoAlertIndicator"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("CloseTab_EndTabInSplit"), 1);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       SplitTabsAnchorHoverCardToParentSplitViewContainer) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  AppendSplitTab();
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  tabs::TabInterface* tab_1 = tab_strip_model()->GetTabAtIndex(1);
  tabs::TabInterface* tab_2 = tab_strip_model()->GetTabAtIndex(2);
  TabCollectionNode* split_tab_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::SPLIT);
  SplitTabView* split_tab_view =
      views::AsViewClass<SplitTabView>(split_tab_node->view());
  TabView* tab_1_view = views::AsViewClass<TabView>(
      root_node()->GetNodeForHandle(tab_1->GetHandle())->view());
  TabView* tab_2_view = views::AsViewClass<TabView>(
      root_node()->GetNodeForHandle(tab_2->GetHandle())->view());
  views::View* expected_anchor_1 =
      GetParam() == TabStripOrientation::kVertical
          ? static_cast<views::View*>(split_tab_view)
          : static_cast<views::View*>(tab_1_view);
  views::View* expected_anchor_2 =
      GetParam() == TabStripOrientation::kVertical
          ? static_cast<views::View*>(split_tab_view)
          : static_cast<views::View*>(tab_2_view);

  hover_card_controller()->UpdateHoverCard(tab_1_view,
                                           HoverCardUpdateType::kHover);

  ASSERT_TRUE(hover_card_controller()->hover_card_for_testing());
  EXPECT_EQ(hover_card_controller()->hover_card_for_testing()->GetAnchorView(),
            expected_anchor_1);

  hover_card_controller()->UpdateHoverCard(tab_2_view,
                                           HoverCardUpdateType::kHover);

  ASSERT_TRUE(hover_card_controller()->hover_card_for_testing());
  EXPECT_EQ(hover_card_controller()->hover_card_for_testing()->GetAnchorView(),
            expected_anchor_2);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       HoverCardControllerSetsCorrectAnchorTarget) {
  AppendSplitTab();
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  // Get the view for the non split tab, and both tabs in the split.
  // Tab at 0 is the ordinary non-split tab.
  tabs::TabInterface* tab_0 = tab_strip_model()->GetTabAtIndex(0);
  tabs::TabInterface* tab_1 = tab_strip_model()->GetTabAtIndex(1);
  tabs::TabInterface* tab_2 = tab_strip_model()->GetTabAtIndex(2);

  TabView* tab_0_target = AsViewClass<TabView>(
      root_node()->GetNodeForHandle(tab_0->GetHandle())->view());

  TabView* tab_1_target = AsViewClass<TabView>(
      root_node()->GetNodeForHandle(tab_1->GetHandle())->view());

  TabView* tab_2_target = AsViewClass<TabView>(
      root_node()->GetNodeForHandle(tab_2->GetHandle())->view());

  // Show hover card for each tab and then check that we set the
  // target tab is set correctly.
  hover_card_controller()->UpdateHoverCard(tab_0_target,
                                           HoverCardUpdateType::kHover);
  EXPECT_EQ(tab_0_target, hover_card_controller()->target_tab());

  hover_card_controller()->UpdateHoverCard(tab_1_target,
                                           HoverCardUpdateType::kHover);
  EXPECT_EQ(tab_1_target, hover_card_controller()->target_tab());

  hover_card_controller()->UpdateHoverCard(tab_2_target,
                                           HoverCardUpdateType::kHover);
  EXPECT_EQ(tab_2_target, hover_card_controller()->target_tab());

  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kTabRemoved);
  EXPECT_EQ(nullptr, hover_card_controller()->target_tab());
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       HoverCardRefreshesOnLiveTitleAndAlertStateChanges) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  AppendTab();
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  TabView* const tab1 = GetTabView(1);
  ASSERT_NE(tab0, nullptr);
  ASSERT_NE(tab1, nullptr);

  tabs::TabData data = tab0->data();
  data.last_committed_url = GURL("https://example.com");
  data.title = u"Initial Title";
  data.alert_state = std::nullopt;
  tab0->SetDataForTesting(data);
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());

  hover_card_controller()->UpdateHoverCard(tab0, HoverCardUpdateType::kHover);
  TabHoverCardBubbleView* const bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_NE(bubble, nullptr);
  auto displayed_alert_state = [&]() {
    return bubble->GetFooterViewForTesting()
        ->GetAlertRowForTesting()
        ->GetPrimaryViewForTesting()
        ->GetData()
        .alert_state;
  };
  ASSERT_EQ(bubble->GetTitleViewForTesting()->GetText(), u"Initial Title");
  ASSERT_EQ(bubble->GetDomainViewForTesting()->GetText(), u"example.com");
  ASSERT_EQ(displayed_alert_state(), std::nullopt);

  data.title = u"Updated Title";
  data.last_committed_url = GURL("https://updated.example");
  tab0->SetDataForTesting(data);

  EXPECT_EQ(bubble->GetTitleViewForTesting()->GetText(), u"Updated Title");
  EXPECT_EQ(bubble->GetDomainViewForTesting()->GetText(), u"updated.example");

  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab0->SetDataForTesting(data);

  EXPECT_EQ(displayed_alert_state(), tabs::TabAlert::kAudioPlaying);

  data.alert_state = tabs::TabAlert::kAudioMuting;
  tab0->SetDataForTesting(data);

  EXPECT_EQ(displayed_alert_state(), tabs::TabAlert::kAudioMuting);

  data.alert_state = std::nullopt;
  tab0->SetDataForTesting(data);

  EXPECT_EQ(displayed_alert_state(), std::nullopt);

  tabs::TabData other_data = tab1->data();
  other_data.last_committed_url = GURL("https://other.example");
  other_data.title = u"Other Tab Title";
  other_data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab1->SetDataForTesting(other_data);

  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
  EXPECT_EQ(bubble->GetTitleViewForTesting()->GetText(), u"Updated Title");
  EXPECT_EQ(displayed_alert_state(), std::nullopt);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       HoverCardRefreshesOnSplitTabAndIsolatesSibling) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  AppendSplitTab();
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();

  TabView* const tab1 = GetTabView(1);
  TabView* const tab2 = GetTabView(2);
  ASSERT_NE(tab1, nullptr);
  ASSERT_NE(tab2, nullptr);
  tabs::TabData data1 = tab1->data();
  data1.last_committed_url = GURL("https://first.example");
  data1.title = u"First Split";
  tab1->SetDataForTesting(data1);

  hover_card_controller()->UpdateHoverCard(tab1, HoverCardUpdateType::kHover);
  TabHoverCardBubbleView* const bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_NE(bubble, nullptr);
  ASSERT_EQ(bubble->GetTitleViewForTesting()->GetText(), u"First Split");

  data1.title = u"First Split Updated";
  tab1->SetDataForTesting(data1);
  tabs::TabData data2 = tab2->data();
  data2.last_committed_url = GURL("https://second.example");
  data2.title = u"Second Split";
  tab2->SetDataForTesting(data2);

  EXPECT_EQ(hover_card_controller()->target_tab(), tab1);
  EXPECT_EQ(bubble->GetTitleViewForTesting()->GetText(),
            u"First Split Updated");
}

IN_PROC_BROWSER_TEST_P(
    TabViewTest,
    TabDataUpdateDoesNotShowOrCrashWhenHoverCardPendingOrFading) {
  auto rich_animations = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  tabs::TabData data = tab0->data();
  data.last_committed_url = GURL("https://example.com");
  data.title = u"Initial";
  tab0->SetDataForTesting(data);

  // Pending delayed-show timer: `target_tab()` is set but card is not visible.
  hover_card_controller()->UpdateHoverCard(tab0, HoverCardUpdateType::kHover);
  ASSERT_EQ(hover_card_controller()->target_tab(), tab0);
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());

  data.title = u"Updated While Pending";
  tab0->SetDataForTesting(data);

  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);

  // Open the hover card immediately, then re-enable hover card animations so
  // hiding starts a real fade-out animation (card stays visible while fading).
  {
    TabHoverCardController::set_disable_animations_for_testing(true);
    base::ScopedClosureRunner restore_animations(base::BindOnce(
        &TabHoverCardController::set_disable_animations_for_testing, false));
    hover_card_controller()->UpdateHoverCard(tab0, HoverCardUpdateType::kHover);
    ASSERT_TRUE(hover_card_controller()->IsHoverCardVisible());
  }
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kHover);
  ASSERT_TRUE(hover_card_controller()->IsHoverCardVisible());

  data.title = u"Updated While Fading";
  tab0->SetDataForTesting(data);

  EXPECT_EQ(hover_card_controller()->target_tab(), nullptr);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, HoverCardRefreshesOnDocumentTitleUpdate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  hover_card_controller()->UpdateHoverCard(tab0, HoverCardUpdateType::kHover);
  TabHoverCardBubbleView* const bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_NE(bubble, nullptr);
  ASSERT_NE(bubble->GetTitleViewForTesting()->GetText(), u"Dynamic Title");

  content::WebContents* const contents = tab_strip_model()->GetWebContentsAt(0);
  content::TitleWatcher title_watcher(contents, u"Dynamic Title");
  ASSERT_TRUE(content::ExecJs(contents, "document.title = 'Dynamic Title';"));
  ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"Dynamic Title");

  EXPECT_EQ(bubble->GetTitleViewForTesting()->GetText(), u"Dynamic Title");
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
// Verifies that horizontal tabs ignore mouse enter/move in the bottom 6px
// hover-card overlap deadzone on Linux/ChromeOS and activate hover once the
// cursor crosses above it, while vertical tabs have no bottom deadzone.
IN_PROC_BROWSER_TEST_P(TabViewTest, BottomHoverCardOverlapDeadzone) {
  constexpr int kHoverCardOverlap = 6;
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  ResetTabHoverStates();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  ASSERT_GT(tab0->height(), kHoverCardOverlap);
  ASSERT_FALSE(tab0->IsHovering());
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());
  views::View* const tab0_view = tab0;
  const int mid_x = tab0->width() / 2;

  const gfx::Point bottom_edge(mid_x, tab0->height() - 1);
  tab0_view->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                           bottom_edge, bottom_edge,
                                           ui::EventTimeForNow(), 0, 0));

  // Vertical tabs have no bottom overlap deadzone, so entering the bottom edge
  // hovers immediately.
  if (GetParam() == TabStripOrientation::kVertical) {
    EXPECT_TRUE(tab0->IsHovering());
    EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
    EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
    return;
  }

  EXPECT_FALSE(tab0->IsHovering());
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), nullptr);

  // The top boundary of the 6px deadzone (`height - 6`) is still ignored.
  const gfx::Point deadzone_top(mid_x, tab0->height() - kHoverCardOverlap);
  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved,
                                         deadzone_top, deadzone_top,
                                         ui::EventTimeForNow(), 0, 0));

  EXPECT_FALSE(tab0->IsHovering());
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), nullptr);

  // Crossing above the deadzone triggers hover and shows the hover card.
  const gfx::Point above_deadzone(mid_x,
                                  tab0->height() - kHoverCardOverlap - 1);
  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved,
                                         above_deadzone, above_deadzone,
                                         ui::EventTimeForNow(), 0, 0));

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
}

// Verifies that RootView-dispatched mouse moves onto a tab's close button (both
// directly and when crossing upward from the horizontal bottom deadzone) hover
// the tab and show its hover card.
IN_PROC_BROWSER_TEST_P(TabViewTest,
                       RootViewCloseButtonEnterAndDeadzoneTransitionHoverTab) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  ResetTabHoverStates();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  TabCloseButton* const close_button = tab0->close_button_for_testing();
  ASSERT_NE(close_button, nullptr);
  ASSERT_TRUE(close_button->GetVisible());
  views::View* const root_view = tab0->GetWidget()->GetRootView();
  ASSERT_NE(root_view, nullptr);

  auto move_in_root = [root_view](const gfx::Point& point) {
    root_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, point,
                                           point, ui::EventTimeForNow(), 0, 0));
  };
  const gfx::Point close_center_in_root = views::View::ConvertPointToTarget(
      close_button, root_view, close_button->GetLocalBounds().CenterPoint());
  const gfx::Point below_tab_in_root = views::View::ConvertPointToTarget(
      tab0, root_view,
      gfx::Point(close_button->bounds().CenterPoint().x(),
                 tab0->height() + 20));
  const gfx::Point deadzone_in_root = views::View::ConvertPointToTarget(
      tab0, root_view,
      gfx::Point(close_button->bounds().CenterPoint().x(), tab0->height() - 2));

  move_in_root(below_tab_in_root);
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);
  ASSERT_FALSE(tab0->IsHovering());
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());

  // Direct entry onto the close button via RootView verifies that child-to-tab
  // coordinate conversion avoids RootView's unconverted enter coordinates.
  move_in_root(close_center_in_root);

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);

  move_in_root(below_tab_in_root);
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);
  ASSERT_FALSE(tab0->IsHovering());
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());

  // Entering the deadzone first and then moving onto the close button does not
  // trigger a second `TabView` enter, so `ChildMouseEventHandler` must recover
  // hover on child `kMouseEntered`.
  move_in_root(deadzone_in_root);
  if (GetParam() == TabStripOrientation::kHorizontal) {
    EXPECT_FALSE(tab0->IsHovering());
    EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());
  }

  move_in_root(close_center_in_root);

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

// Verifies that dismissing an open hover card suppresses re-opening on
// subsequent `OnMouseMoved()` events until the cursor exits and re-enters the
// tab.
IN_PROC_BROWSER_TEST_P(TabViewTest,
                       DismissedHoverCardDoesNotReopenOnMouseMoveUntilExit) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  ResetTabHoverStates();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  views::View* const tab0_view = tab0;
  const gfx::Point center(tab0->width() / 2, tab0->height() / 2);

  tab0_view->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                           center, ui::EventTimeForNow(), 0,
                                           0));
  ASSERT_TRUE(hover_card_controller()->IsHoverCardVisible());
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());

  // Mouse movement while still inside the tab must not reopen a dismissed card.
  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, center,
                                         center, ui::EventTimeForNow(), 0, 0));

  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());

  // Exiting clears `mouse_hovered_`, allowing the next entry to show the card
  // again.
  tab0_view->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseExited, center,
                                          center, ui::EventTimeForNow(), 0, 0));
  tab0_view->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                           center, ui::EventTimeForNow(), 0,
                                           0));

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       HideHoverAndReparentingResetMouseHoverState) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  ResetTabHoverStates();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  views::View* const tab0_view = tab0;
  const gfx::Point center(tab0->width() / 2, tab0->height() / 2);

  tab0_view->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                           center, ui::EventTimeForNow(), 0,
                                           0));
  ASSERT_TRUE(hover_card_controller()->IsHoverCardVisible());
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);
  tab0->HideHover(TabStyle::HideHoverStyle::kImmediate);

  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, center,
                                         center, ui::EventTimeForNow(), 0, 0));

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);

  // Grouping reparents `tab0` across containers (triggering `RemovedFromWidget`
  // without `OnMouseExited`), which must also reset `mouse_hovered_`.
  tab_strip_model()->AddToNewGroup({0});
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);
  ASSERT_EQ(GetTabView(0), tab0);
  ASSERT_FALSE(tab0->IsHovering());

  const gfx::Point grouped_center(tab0->width() / 2, tab0->height() / 2);
  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved,
                                         grouped_center, grouped_center,
                                         ui::EventTimeForNow(), 0, 0));

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       TouchSynthesizedMouseEventsDoNotShowHoverCard) {
  TabHoverCardController::set_disable_animations_for_testing(true);
  base::ScopedClosureRunner reset_animations(base::BindOnce(
      &TabHoverCardController::set_disable_animations_for_testing, false));
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  ResetTabHoverStates();
  hover_card_controller()->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kEvent);

  TabView* const tab0 = GetTabView(0);
  ASSERT_NE(tab0, nullptr);
  ASSERT_FALSE(tab0->IsHovering());
  ASSERT_FALSE(hover_card_controller()->IsHoverCardVisible());
  views::View* const tab0_view = tab0;
  const gfx::Point center(tab0->width() / 2, tab0->height() / 2);

  tab0_view->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                           center, ui::EventTimeForNow(),
                                           ui::EF_FROM_TOUCH, 0));
  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, center,
                                         center, ui::EventTimeForNow(),
                                         ui::EF_FROM_TOUCH, 0));

  EXPECT_FALSE(tab0->IsHovering());
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), nullptr);

  tab0_view->OnMouseMoved(ui::MouseEvent(ui::EventType::kMouseMoved, center,
                                         center, ui::EventTimeForNow(), 0, 0));

  EXPECT_TRUE(tab0->IsHovering());
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
  EXPECT_EQ(hover_card_controller()->target_tab(), tab0);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, MultiSelectUserActions) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);

  views::View* tab_view_1 = unpinned_collection_node()->children()[1]->view();
  views::View* tab_view_2 = unpinned_collection_node()->children()[2]->view();
  views::View* tab_view_3 = unpinned_collection_node()->children()[3]->view();

  const ui::EventFlags ctrl_modifier =
#if BUILDFLAG(IS_MAC)
      ui::EF_COMMAND_DOWN;
#else
      ui::EF_CONTROL_DOWN;
#endif

  ui::MouseEvent ctrl_click(ui::EventType::kMousePressed, gfx::Point(0, 0),
                            gfx::Point(0, 0), ui::EventTimeForNow(),
                            ui::EF_LEFT_MOUSE_BUTTON | ctrl_modifier,
                            ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_1->OnMousePressed(ctrl_click);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("TabMultiSelect_ToggleSelected"));
  ui::MouseEvent release_ctrl(ui::EventType::kMouseReleased, gfx::Point(0, 0),
                              gfx::Point(0, 0), ui::EventTimeForNow(),
                              ui::EF_LEFT_MOUSE_BUTTON | ctrl_modifier,
                              ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_1->OnMouseReleased(release_ctrl);

  ui::MouseEvent shift_click(ui::EventType::kMousePressed, gfx::Point(0, 0),
                             gfx::Point(0, 0), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
                             ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_2->OnMousePressed(shift_click);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));
  ui::MouseEvent release_shift(ui::EventType::kMouseReleased, gfx::Point(0, 0),
                               gfx::Point(0, 0), ui::EventTimeForNow(),
                               ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
                               ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_2->OnMouseReleased(release_shift);

  ui::MouseEvent shift_ctrl_click(
      ui::EventType::kMousePressed, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN | ctrl_modifier,
      ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_3->OnMousePressed(shift_ctrl_click);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "TabMultiSelect_AddSelectionFromAnchorTo"));
  ui::MouseEvent release_shift_ctrl(
      ui::EventType::kMouseReleased, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN | ctrl_modifier,
      ui::EF_LEFT_MOUSE_BUTTON);
  tab_view_3->OnMouseReleased(release_shift_ctrl);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, KeyboardExtendTabSelection_Boundary) {
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);

  views::View* tab_view_0 = GetTabView(0);
  views::View* tab_view_2 = GetTabView(2);
  ASSERT_TRUE(tab_view_0);
  ASSERT_TRUE(tab_view_2);

  // Leading boundary check: Shift + Previous on the first tab is consumed
  // without wrapping around to the last tab.
  tab_view_0->GetFocusManager()->SetFocusedView(tab_view_0);
  ui::KeyEvent shift_prev(ui::EventType::kKeyPressed, PreviousKey(),
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_0->OnKeyPressed(shift_prev));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(0));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(1));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_view_0->HasFocus());

  // Trailing boundary check: Shift + Next on the last tab is consumed without
  // wrapping around to the first tab.
  tab_strip_model()->ActivateTabAt(2);
  tab_view_2->GetFocusManager()->SetFocusedView(tab_view_2);
  ui::KeyEvent shift_next(ui::EventType::kKeyPressed, NextKey(),
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_2->OnKeyPressed(shift_next));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_view_2->HasFocus());
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       KeyboardExtendTabSelection_AfterFocusTraversal) {
  AppendTab();
  AppendTab();
  AppendTab();
  AppendTab();
  // Select and anchor at tab 0.
  tab_strip_model()->ActivateTabAt(0);
  ASSERT_TRUE(tab_strip_model()->IsTabSelected(0));
  ASSERT_FALSE(tab_strip_model()->IsTabSelected(2));

  views::View* tab_view_2 = GetTabView(2);
  views::View* tab_view_3 = GetTabView(3);
  ASSERT_TRUE(tab_view_2);
  ASSERT_TRUE(tab_view_3);

  // Simulate plain arrow-key focus traversal to tab 2 without updating
  // selection.
  tab_view_2->GetFocusManager()->SetFocusedView(tab_view_2);
  ASSERT_TRUE(tab_view_2->HasFocus());
  ASSERT_TRUE(tab_strip_model()->IsTabSelected(0));
  ASSERT_FALSE(tab_strip_model()->IsTabSelected(2));

  // Pressing Shift + Next on unfocused tab 2 should re-anchor at tab 2 and
  // select tabs 2 and 3 rather than extending from the old anchor (tab 0).
  ui::KeyEvent shift_next(ui::EventType::kKeyPressed, NextKey(),
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_2->OnKeyPressed(shift_next));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(3));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(4));
  EXPECT_TRUE(tab_view_3->HasFocus());
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       KeyboardExtendTabSelection_CollapsedGroupAndPinned) {
  AppendTab();
  AppendTab();
  AppendTab();
  // Tab 0 is pinned; Tab 1 is unpinned; Tabs 2 and 3 are in a collapsed group.
  tab_strip_model()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = tab_strip_model()->AddToNewGroup({2, 3});
  const TabGroup* group =
      tab_strip_model()->group_model()->GetTabGroup(group_id);
  ASSERT_TRUE(group);
  root_node()->GetController()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  ASSERT_TRUE(root_node()->GetController()->IsGroupCollapsed(group_id));

  views::View* tab_view_0 = GetTabView(0);
  views::View* tab_view_1 = GetTabView(1);
  views::View* tab_view_2 = GetTabView(2);
  ASSERT_TRUE(tab_view_0);
  ASSERT_TRUE(tab_view_1);
  ASSERT_TRUE(tab_view_2);

  // Activate and focus pinned tab 0, then extend across the pinned/unpinned
  // boundary to tab 1.
  tab_strip_model()->ActivateTabAt(0);
  tab_view_0->GetFocusManager()->SetFocusedView(tab_view_0);
  ui::KeyEvent shift_next(ui::EventType::kKeyPressed, NextKey(),
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_0->OnKeyPressed(shift_next));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_view_1->HasFocus());

  // Extend from tab 1 into tab 2 (inside the collapsed group). The group
  // should auto-expand so focus lands on a visible tab view.
  EXPECT_TRUE(tab_view_1->OnKeyPressed(shift_next));
  EXPECT_FALSE(root_node()->GetController()->IsGroupCollapsed(group_id));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_view_2->HasFocus());
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       KeyboardExtendTabSelection_PreservesPaneFocus) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);

  TabStripRegionView* region_view =
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view();
  views::View* tab_view_0 = GetTabView(0);
  views::View* tab_view_1 = GetTabView(1);
  ASSERT_TRUE(tab_view_0);
  ASSERT_TRUE(tab_view_1);

  region_view->SetPaneFocus(tab_view_0);
  ASSERT_TRUE(tab_view_0->HasFocus());
  ASSERT_TRUE(region_view->pane_has_focus());

  ui::KeyEvent shift_next(ui::EventType::kKeyPressed, NextKey(),
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_0->OnKeyPressed(shift_next));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_view_1->HasFocus());
  EXPECT_TRUE(region_view->pane_has_focus());
}

// Regression test for http://crbug.com/40310973. Performing layout more than
// once shouldn't change the insets of the close button.
IN_PROC_BROWSER_TEST_P(TabViewTest, CloseButtonLayout) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  tab_view->SetBounds(0, 0, 100, 50);
  LayoutTab(tab_view);
  gfx::Insets close_button_insets =
      tab_view->close_button_for_testing()->GetInsets();
  LayoutTab(tab_view);
  gfx::Insets close_button_insets_2 =
      tab_view->close_button_for_testing()->GetInsets();
  EXPECT_EQ(close_button_insets.top(), close_button_insets_2.top());
  EXPECT_EQ(close_button_insets.left(), close_button_insets_2.left());
  EXPECT_EQ(close_button_insets.bottom(), close_button_insets_2.bottom());
  EXPECT_EQ(close_button_insets.right(), close_button_insets_2.right());
}

// Regression test for http://crbug.com/40468176. Ensure TabCloseButton does not
// get focus on right click.
IN_PROC_BROWSER_TEST_P(TabViewTest, CloseButtonFocus) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  TabCloseButton* tab_close_button = tab_view->close_button_for_testing();

  ui::MouseEvent right_click_event(ui::EventType::kMousePressed, gfx::Point(),
                                   gfx::Point(), base::TimeTicks(),
                                   ui::EF_RIGHT_MOUSE_BUTTON, 0);
  tab_close_button->OnMousePressed(right_click_event);
  EXPECT_NE(tab_close_button,
            tab_close_button->GetFocusManager()->GetFocusedView());
}

IN_PROC_BROWSER_TEST_P(TabViewTest, TitleHiddenWhenSmall) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  tab_view->SetBounds(0, 0, 100, 50);
  LayoutTab(tab_view);
  EXPECT_TRUE(tab_view->title_for_testing()->GetVisible());
  EXPECT_GT(tab_view->title_for_testing()->bounds().width(), 0);
  tab_view->SetBounds(0, 0, 0, 50);
  LayoutTab(tab_view);
  EXPECT_TRUE(!tab_view->title_for_testing()->GetVisible() ||
              tab_view->title_for_testing()->bounds().width() == 0);
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       FaviconDoesntMoveWhenShowingAlertIndicator) {
  AppendTab();
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);

  for (bool is_active_tab : {false, true}) {
    tab_strip_model()->ActivateTabAt(is_active_tab ? 0 : 1);
    WaitForLayout(tab_view);

    views::View* icon = tab_view->GetTabIconForTesting();
    int icon_x = icon->x();
    tabs::TabData data = tab_view->data();
    data.alert_state = {tabs::TabAlert::kAudioPlaying};
    tab_view->SetDataForTesting(data);
    WaitForLayout(tab_view);
    EXPECT_EQ(icon_x, icon->x());

    data.alert_state = std::nullopt;
    tab_view->SetDataForTesting(data);
    StopFadeAnimationIfNecessary(tab_view);
    WaitForLayout(tab_view);
  }
}

// Regression test for crbug.com/41413304. Ensures tab title text has sufficient
// contrast against the tab background across different active/inactive color
// schemes.
IN_PROC_BROWSER_TEST_P(TabViewTest, TitleTextHasSufficientContrast) {
  constexpr SkColor kDarkGray = SkColorSetRGB(0x22, 0x22, 0x22);
  constexpr SkColor kLightGray = SkColorSetRGB(0x99, 0x99, 0x99);
  struct ColorScheme {
    SkColor bg_active;
    SkColor fg_active;
    SkColor bg_inactive;
    SkColor fg_inactive;
  } color_schemes[] = {
      {
          SK_ColorBLACK,
          SK_ColorWHITE,
          SK_ColorBLACK,
          SK_ColorWHITE,
      },
      {
          SK_ColorBLACK,
          SK_ColorWHITE,
          SK_ColorWHITE,
          SK_ColorBLACK,
      },
      {
          kDarkGray,
          kLightGray,
          kDarkGray,
          kLightGray,
      },
  };

  AppendTab();
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);

  for (const auto& colors : color_schemes) {
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundActiveFrameActive, colors.bg_active);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundActiveFrameInactive, colors.bg_active);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundInactiveFrameActive, colors.bg_inactive);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabBackgroundInactiveFrameInactive, colors.bg_inactive);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundActiveFrameActive, colors.fg_active);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundActiveFrameInactive, colors.fg_active);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundInactiveFrameActive, colors.fg_inactive);
    tab_view->GetColorProvider()->SetColorForTesting(
        kColorTabForegroundInactiveFrameInactive, colors.fg_inactive);
    for (bool is_active : {true, false}) {
      tab_strip_model()->ActivateTabAt(is_active ? 0 : 1);
      const SkColor fg_color = tab_view->title_for_testing()->GetEnabledColor();
      const SkColor bg_color = TabStyle::Get()->GetTabBackgroundColor(
          is_active ? TabStyle::TabSelectionState::kActive
                    : TabStyle::TabSelectionState::kInactive,
          /*hovered=*/false, tab_view->GetWidget()->ShouldPaintAsActive(),
          tab_view->GetColorProvider());
      const float contrast = color_utils::GetContrastRatio(fg_color, bg_color);
      EXPECT_GE(contrast, color_utils::kMinimumReadableContrastRatio);
    }
  }
}

// Verifies that the alert indicator for a camera and/or mic is visible at
// least for 5 seconds even if a camera/mic stopped being used.
IN_PROC_BROWSER_TEST_P(TabViewTest, MinHoldDurationTest) {
  TabView* media_tab = GetTabView(0);
  ASSERT_TRUE(media_tab);
  WaitForLayout(media_tab);

  auto* alert_indicator = GetAlertIndicator(media_tab);
  EXPECT_FALSE(alert_indicator->GetVisible());
  EXPECT_EQ(base::Time(), GetCameraMicIndicatorStartTime(media_tab));

  tabs::TabData start_media = media_tab->data();
  start_media.alert_state = {tabs::TabAlert::kMediaRecording};
  media_tab->SetDataForTesting(start_media);
  WaitForLayout(media_tab);

  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_NE(base::Time(), GetCameraMicIndicatorStartTime(media_tab));

  tabs::TabData stop_media = media_tab->data();
  stop_media.alert_state = std::nullopt;
  media_tab->SetDataForTesting(stop_media);
  WaitForLayout(media_tab);

  // The indicator's start time should be reset and the fadeout duration should
  // hold for ~5 seconds.
  EXPECT_EQ(base::Time(), GetCameraMicIndicatorStartTime(media_tab));
  EXPECT_GT(GetFadeoutAnimationDuration(media_tab), base::Seconds(4));
  EXPECT_LE(GetFadeoutAnimationDuration(media_tab), base::Seconds(5));
}

// Verifies that the alert indicator for a camera and/or mic has a 1-second
// fadeout animation after it was visible for longer than 5 seconds.
IN_PROC_BROWSER_TEST_P(TabViewTest, 1SecondFadeoutAnimationTest) {
  TabView* media_tab = GetTabView(0);
  ASSERT_TRUE(media_tab);
  WaitForLayout(media_tab);

  auto* alert_indicator = GetAlertIndicator(media_tab);
  EXPECT_FALSE(alert_indicator->GetVisible());
  EXPECT_EQ(base::Time(), GetCameraMicIndicatorStartTime(media_tab));

  tabs::TabData start_media = media_tab->data();
  start_media.alert_state = {tabs::TabAlert::kMediaRecording};
  media_tab->SetDataForTesting(start_media);
  WaitForLayout(media_tab);

  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_NE(base::Time(), GetCameraMicIndicatorStartTime(media_tab));

  // Simulate the indicator having been displayed for 6 seconds.
  SetCameraMicIndicatorStartTime(
      media_tab, GetCameraMicIndicatorStartTime(media_tab) - base::Seconds(6));

  tabs::TabData stop_media = media_tab->data();
  stop_media.alert_state = std::nullopt;
  media_tab->SetDataForTesting(stop_media);
  WaitForLayout(media_tab);

  // The indicator's start time should be reset and the fadeout duration should
  // be 1 second.
  EXPECT_EQ(base::Time(), GetCameraMicIndicatorStartTime(media_tab));
  EXPECT_EQ(base::Seconds(1), GetFadeoutAnimationDuration(media_tab));
}

IN_PROC_BROWSER_TEST_P(TabViewTest, TabCloseButtonSizeInTouchMode) {
  ui::TouchUiController::TouchUiScoperForTesting scoper(true);

  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);

  TabCloseButton* button = tab_view->close_button_for_testing();
  EXPECT_EQ(24, GetLayoutConstant(LayoutConstant::kTabCloseButtonSize));
  EXPECT_EQ(gfx::Size(36, 36), button->GetPreferredSize());
}

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_P(TabViewTest, ContextMenuFromControlReturnMac) {
  views::View* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);

  TestContextMenuController menu_controller;
  tab_view->set_context_menu_controller(&menu_controller);

  EXPECT_TRUE(tab_view->OnKeyPressed(ui::KeyEvent(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_CONTROL_DOWN)));
  EXPECT_TRUE(menu_controller.opened());
}
#endif

IN_PROC_BROWSER_TEST_P(TabViewTest, LogsTabSwitchMetrics) {
  // Disable animations so that tabs can be immediately clicked after being
  // added to a group.
  const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  // Add the initial tab to a group, then add a new tab.
  tab_strip_model()->AddToNewGroup({0});
  AppendTab();

  // Get the view for the initial tab that is in a group.
  tabs::TabInterface* tab = tab_strip_model()->GetTabAtIndex(0);
  TabCollectionNode* tab_node = root_node()->GetNodeForHandle(tab->GetHandle());
  views::View* tab_view = tab_node->view();
  ASSERT_TRUE(views::IsViewClass<TabView>(tab_view));

  ASSERT_EQ(1, tab_strip_model()->active_index());
  ASSERT_EQ(
      0, histogram_tester.GetBucketCount("TabStrip.Tab.Views.ActivationAction",
                                         TabActivationTypes::kTab));
  ASSERT_EQ(0, user_action_tester.GetActionCount("TabGroups_SwitchGroupedTab"));
  ASSERT_EQ(0, user_action_tester.GetActionCount("SwitchTab_Click"));

  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(0, 0),
                             gfx::Point(0, 0), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  tab_view->OnMousePressed(press_event);
  ui::MouseEvent release_event(ui::EventType::kMouseReleased, gfx::Point(0, 0),
                               gfx::Point(0, 0), ui::EventTimeForNow(),
                               ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
  tab_view->OnMouseReleased(release_event);

  EXPECT_EQ(0, tab_strip_model()->active_index());
  histogram_tester.ExpectBucketCount("TabStrip.Tab.Views.ActivationAction",
                                     TabActivationTypes::kTab, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount("TabGroups_SwitchGroupedTab"));
  EXPECT_EQ(1, user_action_tester.GetActionCount("SwitchTab_Click"));
}

class TabViewTabMutingEnabledTest : public TabViewTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = TabViewTest::GetEnabledFeatures();
    enabled.push_back({media::kEnableTabMuting, {}});
    enabled.push_back({features::kTabStripDeclutter, {}});
    return enabled;
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         TabViewTabMutingEnabledTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

// TODO(crbug.com/579848718): Re-enable this test.
IN_PROC_BROWSER_TEST_P(TabViewTabMutingEnabledTest,
                       DISABLED_AlertIndicatorMuteEnabled) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  auto* alert_indicator =
      BrowserElementsViews::From(browser())->GetViewAs<AlertIndicatorButton>(
          kTabAlertIndicatorButtonElementId);

  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);

  // Normally tab width would be a function of the size of the tab strip and
  // whether the tab is in a split/group. To make this test not depend on the
  // layouts of those classes, manually set the bounds of the tab.
  auto set_tab_width = [&](int width) {
    tab_view->InvalidateLayout();
    tab_view->SetBounds(tab_view->x(), tab_view->y(), width,
                        tab_view->height());
  };
  constexpr int kEnabledWidth = 128;
  const int kDisabledWidth =
      GetParam() == TabStripOrientation::kVertical ? 48 : 72;

  // Initially the audio playing indicator should be visible and enabled.
  set_tab_width(kEnabledWidth);
  ASSERT_TRUE(alert_indicator->GetVisible());
  ASSERT_TRUE(alert_indicator->GetEnabled());

  // Add a second tab. The alert indicator should still be enabled.
  AppendTab();
  set_tab_width(kEnabledWidth);
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_TRUE(alert_indicator->GetEnabled());

  // Resize the original tab so that there is not enough width outside of the
  // alert indicator to activate it. The alert indicator should be disabled.
  set_tab_width(kDisabledWidth);
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(alert_indicator->GetEnabled());

  // Activate the original tab. The alert indicator should be enabled again.
  tab_strip_model()->ActivateTabAt(0);
  set_tab_width(kDisabledWidth);
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_TRUE(alert_indicator->GetEnabled());
}

IN_PROC_BROWSER_TEST_P(TabViewTabMutingEnabledTest, AlertIndicatorMuteToggle) {
  base::HistogramTester histogram_tester;
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  auto* alert_indicator =
      BrowserElementsViews::From(browser())->GetViewAs<AlertIndicatorButton>(
          kTabAlertIndicatorButtonElementId);

  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetActiveTab(),
                                      TabChangeType::kAll);

  // Audio should be playing initially.
  WaitForLayout(tab_view);
  ASSERT_TRUE(alert_indicator->GetVisible());
  ASSERT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->alert_state_for_testing());
  ASSERT_FALSE(web_contents->IsAudioMuted());
  ASSERT_EQ(0,
            histogram_tester.GetBucketCount("Media.Audio.TabAudioMuted", true));
  ASSERT_EQ(
      0, histogram_tester.GetBucketCount("Media.Audio.TabAudioMuted", false));

  // After clicking the alert indicator, audio should be muted.
  ASSERT_TRUE(alert_indicator->GetEnabled());
  alert_indicator->button_controller()->NotifyClick();
  WaitForLayout(tab_view);
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioMuting,
            alert_indicator->alert_state_for_testing());
  EXPECT_TRUE(web_contents->IsAudioMuted());
  histogram_tester.ExpectBucketCount("Media.Audio.TabAudioMuted", true, 1);
  histogram_tester.ExpectBucketCount("Media.Audio.TabAudioMuted", false, 0);

  // After clicking the alert indicator again, audio should no longer be muted.
  ASSERT_TRUE(alert_indicator->GetEnabled());
  alert_indicator->button_controller()->NotifyClick();
  WaitForLayout(tab_view);
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_EQ(tabs::TabAlert::kAudioPlaying,
            alert_indicator->alert_state_for_testing());
  EXPECT_FALSE(web_contents->IsAudioMuted());
  histogram_tester.ExpectBucketCount("Media.Audio.TabAudioMuted", true, 1);
  histogram_tester.ExpectBucketCount("Media.Audio.TabAudioMuted", false, 1);
}

class VerticalTabViewTest : public TabViewTestBase {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return TabStripOrientation::kVertical;
  }
};

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, CloseButtonVisibilityActiveTab) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  TabCloseButton* close_button = tab_view->close_button_for_testing();

  // Expect the close button to be showing initially.
  EXPECT_TRUE(close_button->GetVisible());

  // After adding a new tab, the old tab is no longer activated so the close
  // button should no longer be showing.
  AppendTab();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !close_button->GetVisible(); }));
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, CloseButtonVisibilityHover) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  TabCloseButton* close_button = tab_view->close_button_for_testing();

  // Deactivate the tab and explicitly reset hovered state so mouse cursor
  // placement doesn't keep the close button visible.
  {
    // Disable tab add animation as that could cause the hover state to be
    // reset during the rest of this test.
    const auto disable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    AppendTab();
  }
  tab_view->UpdateHovered(false);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !close_button->GetVisible(); }));

  // After the mouse enters the tab, the close button should be showing.
  tab_view->UpdateHovered(true);
  WaitForLayout(tab_view);
  EXPECT_TRUE(close_button->GetVisible());

  // After the mouse exits the tab, the close button should be hidden.
  tab_view->UpdateHovered(false);
  WaitForLayout(tab_view);
  EXPECT_FALSE(close_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, CloseButtonVisibilityCollapsed) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  TabCloseButton* close_button = tab_view->close_button_for_testing();

  // Deactivate the tab.
  AppendTab();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !close_button->GetVisible(); }));

  // Collapse the tab strip.
  tabs::VerticalTabStripStateController::From(browser())->RequestCollapse(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !BrowserAnimationController::From(browser())->IsAnimating(
        TabStripAnimations::kVerticalTabStrip);
  }));

  // After collapsing the tab strip, the close button should be hidden because
  // the tab is not hovered.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !close_button->GetVisible(); }));

  // After the mouse enters the tab, the close button should still be hidden
  // because the tab is not active.
  tab_view->UpdateHovered(true);
  WaitForLayout(tab_view);
  EXPECT_FALSE(close_button->GetVisible());

  // After the mouse exits the tab, the close button should be hidden.
  tab_view->UpdateHovered(false);
  WaitForLayout(tab_view);
  EXPECT_FALSE(close_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest,
                       CloseButtonVisibilityActiveCollapsed) {
  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());
  TabCloseButton* close_button = tab_view->close_button_for_testing();

  // Collapse the tab strip.
  tabs::VerticalTabStripStateController::From(browser())->RequestCollapse(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !BrowserAnimationController::From(browser())->IsAnimating(
        TabStripAnimations::kVerticalTabStrip);
  }));

  // Now that the tab is collapsed the close button should be hidden.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !close_button->GetVisible(); }));

  // Hovering the active tab while collapsed should show the close button.
  // TODO(crbug.com/492603554): Investigate why using EventGenerator here
  // flakes.
  tab_view->UpdateHovered(true);
  WaitForLayout(tab_view);
  EXPECT_TRUE(close_button->GetVisible());
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, PinnedTabsRenderBorder) {
  AppendPinnedTab();

  // The initial tab is the first child of the pinned collection.
  TabView* pinned_tab = views::AsViewClass<TabView>(
      pinned_collection_node()->children()[0].get()->view());

  EXPECT_TRUE(pinned_tab->GetBorder());

  // Unpin the tab.
  tab_strip_model()->SetTabPinned(0, false);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return unpinned_collection_node()->children().size() == 2u; }));

  // The first child of the unpinned collection is the tab that has been
  // unpinned.
  TabView* unpinned_tab = views::AsViewClass<TabView>(
      unpinned_collection_node()->children()[0].get()->view());

  EXPECT_FALSE(unpinned_tab->GetBorder());
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, AlertIndicatorDecorateOnCollapse) {
  tabs::VerticalTabStripStateController::From(browser())->RequestCollapse(true);

  // Wait for the collapse animation to finish and ensure the width reaches
  // kCollapsedWidth.
  VerticalTabStripRegionView* const region_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->vertical_tab_strip_region_view_for_testing();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !BrowserAnimationController::From(browser())->IsAnimating(
               TabStripAnimations::kVerticalTabStrip) &&
           region_view->width() <= tabs::kVerticalTabStripCollapsedWidth;
  }));

  TabCollectionNode* tab_node = unpinned_collection_node()->children()[0].get();
  TabView* tab_view = views::AsViewClass<TabView>(tab_node->view());

  // Ensure the tab is active and hovered so that the close button is visible.
  tab_strip_model()->ActivateTabAt(0);
  // TODO(crbug.com/492603554): Investigate why using EventGenerator here
  // flakes.
  tab_view->UpdateHovered(true);

  auto* alert_indicator =
      tab_view->GetViewByElementId(kTabAlertIndicatorButtonElementId);

  // Set alert state to audio playing.
  content::WebContents* web_contents =
      tab_strip_model()->GetActiveWebContents();
  base::ScopedClosureRunner scoped_closure_runner = web_contents->MarkAudible();
  tab_strip_model()->NotifyTabChanged(tab_strip_model()->GetTabAtIndex(0),
                                      TabChangeType::kAll);
  WaitForLayout(tab_view);

  // In collapsed mode, the active and hovered tab shows the close button as the
  // first visible child. The alert indicator is the second visible child, so it
  // should be hidden from normal rendering and instead trigger the
  // decorate_on_collapse logic.
  const gfx::Rect tab_bounds = tab_view->GetLocalBounds();
  const gfx::Rect expected_bounds(tab_bounds.width() / 2,
                                  tab_bounds.height() / 2, 0, 0);
  EXPECT_EQ(expected_bounds, alert_indicator->bounds());
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, KeyboardExtendTabSelection_Down) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  views::View* tab_view_1 = unpinned_collection_node()->children()[1]->view();
  views::View* tab_view_2 = unpinned_collection_node()->children()[2]->view();
  views::View* tab_view_3 = unpinned_collection_node()->children()[3]->view();

  tab_view_1->GetFocusManager()->SetFocusedView(tab_view_1);

  // In vertical mode, Shift + Down extends selection downwards.
  ui::KeyEvent shift_down(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_1->OnKeyPressed(shift_down));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(3));
  EXPECT_TRUE(tab_view_2->HasFocus());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));

  // Sequential Shift + Down from newly focused tab 2 extends to tab 3.
  EXPECT_TRUE(tab_view_2->OnKeyPressed(shift_down));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(3));
  EXPECT_TRUE(tab_view_3->HasFocus());
  EXPECT_EQ(
      2, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest, KeyboardContractTabSelection_Up) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  views::View* tab_view_1 = unpinned_collection_node()->children()[1]->view();
  views::View* tab_view_2 = unpinned_collection_node()->children()[2]->view();

  // Anchor at tab 1 and extend downwards to tab 2.
  tab_view_1->GetFocusManager()->SetFocusedView(tab_view_1);
  ui::KeyEvent shift_down(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_1->OnKeyPressed(shift_down));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_view_2->HasFocus());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));

  // Contracting: Shift + Up from tab 2 back towards anchor tab 1 contracts the
  // selection.
  ui::KeyEvent shift_up(ui::EventType::kKeyPressed, ui::VKEY_UP,
                        ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_view_2->OnKeyPressed(shift_up));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_view_1->HasFocus());
  EXPECT_EQ(
      2, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));
}

IN_PROC_BROWSER_TEST_F(VerticalTabViewTest,
                       PinnedSplitTabUnsplitUpdatesLayerRoundedCorners) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  AppendPinnedTab();
  AppendPinnedTab();
  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  auto* layout_manager = static_cast<TabCollectionAnimatingLayoutManager*>(
      pinned_collection_node()->view()->GetLayoutManager());
  RunScheduledLayouts();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !layout_manager->is_animating(); }));

  TabView* remaining_tab = GetTabView(0);
  ASSERT_TRUE(remaining_tab);
  EXPECT_TRUE(remaining_tab->pinned());
  EXPECT_TRUE(remaining_tab->split());
  EXPECT_FALSE(remaining_tab->GetBoundsInScreen().IsEmpty());

  // Closing one tab in the pinned split reparents the remaining tab back to the
  // pinned container with a layer for the animation. Its layer corner radius
  // and clip path should reflect the non-split pinned vertical tab corner
  // radius.
  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_FALSE(remaining_tab->split());
  EXPECT_EQ(remaining_tab->clip_path(), remaining_tab->GetPath());
  ASSERT_NE(remaining_tab->layer(), nullptr);
  EXPECT_EQ(remaining_tab->layer()->rounded_corner_radii(),
            gfx::RoundedCornersF(
                GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius)));

  RunScheduledLayouts();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !layout_manager->is_animating(); }));
  EXPECT_EQ(remaining_tab->layer(), nullptr);
}

class HorizontalTabViewTest : public TabViewTestBase {
 public:
  const std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    auto disabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetDisabledFeatures();
    disabled.push_back(features::kTabStripDeclutter);
    return disabled;
  }

  void SetUpOnMainThread() override {
    TabViewTestBase::SetUpOnMainThread();
    ResetTabHoverStates();
  }

  static int VisibleIconCount(TabView& tab) {
    return tab.GetTabIconForTesting()->GetVisible() +
           GetAlertIndicator(&tab)->GetVisible() +
           tab.close_button_for_testing()->GetVisible();
  }

  static void CheckForExpectedLayoutAndVisibilityOfElements(TabView& tab) {
    TabIcon* const icon = tab.GetTabIconForTesting();
    AlertIndicatorButton* const alert_indicator = GetAlertIndicator(&tab);
    TabCloseButton* const close_button = tab.close_button_for_testing();
    TabTitle* const title = tab.title_for_testing();

    const bool showing_icon = icon->GetVisible();
    const bool showing_alert_indicator = alert_indicator->GetVisible();
    const bool showing_close_button = close_button->GetVisible();
    const int visible_icon_count = VisibleIconCount(tab);
    const bool has_alert = tab.data().alert_state.has_value();

    // Check whether elements are visible when they are supposed to be, given
    // TabView size and tabs::TabData state.
    if (tab.pinned()) {
      EXPECT_EQ(1, visible_icon_count);
      EXPECT_EQ(!has_alert, showing_icon);
      EXPECT_EQ(has_alert, showing_alert_indicator);
      EXPECT_FALSE(title->GetVisible());
      EXPECT_FALSE(showing_close_button);
    } else if (tab.IsActive()) {
      EXPECT_TRUE(showing_close_button);
      switch (visible_icon_count) {
        case 1:
          EXPECT_FALSE(showing_icon);
          EXPECT_FALSE(showing_alert_indicator);
          break;
        case 2:
          EXPECT_EQ(!has_alert, showing_icon);
          EXPECT_EQ(has_alert, showing_alert_indicator);
          break;
        default:
          EXPECT_EQ(3, visible_icon_count);
          EXPECT_TRUE(has_alert);
          break;
      }
    } else {  // Tab not active and not pinned tab.
      switch (visible_icon_count) {
        case 1:
          EXPECT_FALSE(showing_close_button);
          EXPECT_EQ(!has_alert, showing_icon);
          EXPECT_EQ(has_alert, showing_alert_indicator);
          break;
        case 2:
          EXPECT_TRUE(showing_icon);
          EXPECT_EQ(has_alert, showing_alert_indicator);
          break;
        default:
          EXPECT_EQ(3, visible_icon_count);
          EXPECT_TRUE(has_alert);
      }
    }

    // Check the tab icon's positioning. Icons should be positioned at the
    // start of the tab. Favicons should be centered within their icons. We
    // extend the bounds vertically down along the tab so that the crashed tabs
    // and alerts icons can be placed. This means that the true bounds are not
    // centered on the contents bounds.
    const gfx::Rect contents_bounds = tab.GetContentsBounds();
    const gfx::Rect alert_bounds = alert_indicator->bounds();
    const bool center_icon = !tab.pinned() && !tab.IsActive() &&
                             contents_bounds.width() <
                                 (showing_alert_indicator ? alert_bounds.width()
                                                          : gfx::kFaviconSize);
    if (showing_icon) {
      gfx::Rect icon_bounds = icon->bounds();
      icon_bounds.Inset(icon->GetInsets());
      if (center_icon) {
        EXPECT_LE(icon_bounds.x(), contents_bounds.x());
      } else {
        EXPECT_LE(contents_bounds.x(), icon_bounds.x());
      }
      if (title->GetVisible()) {
        EXPECT_LE(icon->bounds().right(), title->x());
      }

      // Tab Icon content now exactly fits the content bounds.
      EXPECT_EQ(icon_bounds.y(), contents_bounds.y());
      EXPECT_GE(icon->bounds().bottom(), contents_bounds.bottom());
    }

    if (showing_icon && showing_alert_indicator) {
      // When checking for overlap, other views should not overlap the main
      // favicon (covered by kFaviconSize) but can overlap the extra space
      // reserved for the attention indicator.
      int icon_visual_right = icon->bounds().x() + gfx::kFaviconSize;
      EXPECT_LE(icon_visual_right, alert_bounds.x());
    }

    if (showing_alert_indicator) {
      if (title->GetVisible()) {
        EXPECT_LE(title->bounds().right(), alert_bounds.x());
      }
      if (center_icon) {
        EXPECT_LE(contents_bounds.right(), alert_bounds.right());
      } else {
        EXPECT_LE(alert_bounds.right(), contents_bounds.right());
      }

      // The alert indicator should be centered in the content bounds.
      EXPECT_EQ(alert_bounds.CenterPoint().y(),
                contents_bounds.CenterPoint().y());
    }

    const int close_button_visual_x =
        close_button->bounds().x() + close_button->GetInsets().left();
    if (showing_alert_indicator && showing_close_button) {
      // Note: The alert indicator can overlap the left-insets of the close box,
      // but should otherwise be to the left of the close button.
      EXPECT_LE(alert_bounds.right(), close_button_visual_x);
    }
    if (showing_close_button) {
      // Note: The title bounds can overlap the left-insets of the close box,
      // but should otherwise be to the left of the close button.
      if (title->GetVisible()) {
        EXPECT_LE(title->bounds().right(), close_button_visual_x);
      }

      // The close button has a larger hit target than the content bounds.
      const gfx::Rect close_bounds = close_button->bounds();
      EXPECT_LE(close_bounds.right(), tab.GetLocalBounds().right());
      EXPECT_LE(close_bounds.y(), contents_bounds.y());
      EXPECT_LE(contents_bounds.bottom(), close_bounds.bottom());
    }
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, TitleAnimation) {
  TabView* tab_view = GetTabView(0);
  tabs::TabData tab_data = tab_view->data();
  ASSERT_TRUE(tab_data.should_display_favicon);
  const views::View* icon = tab_view->GetTabIconForTesting();
  TabTitle* title = tab_view->title_for_testing();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  EXPECT_TRUE(icon->GetVisible());
  const int title_x_with_favicon = title->x();
  const int title_x_no_favicon =
      tab_view->tab_styling()->GetContentsInsets().left();
  EXPECT_EQ(icon->x() + icon->GetInsets().left(), title_x_no_favicon);

  // When the favicon stops showing, the title should animate towards the left
  // to the beginning of the tab (where the favicon was).
  tab_data.should_display_favicon = false;
  tab_view->SetDataForTesting(tab_data);
  int prev_title_bounds_x = title_x_with_favicon;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    if (title->bounds().x() == title_x_no_favicon) {
      return true;
    }
    EXPECT_GE(prev_title_bounds_x, title->x());
    EXPECT_GT(title->x(), title_x_no_favicon);
    prev_title_bounds_x = title->x();
    return false;
  }));
  EXPECT_FALSE(icon->GetVisible());

  // When the favicon is shown, the title should animate towards the right so
  // that it is after the favicon.
  tab_data.should_display_favicon = true;
  tab_view->SetDataForTesting(tab_data);
  prev_title_bounds_x = title_x_no_favicon;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    if (title->bounds().x() == title_x_with_favicon) {
      return true;
    }
    EXPECT_LE(prev_title_bounds_x, title->bounds().x());
    EXPECT_LT(title->bounds().x(), title_x_with_favicon);
    prev_title_bounds_x = title->bounds().x();
    return false;
  }));
  EXPECT_TRUE(icon->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       TitleAnimationOnAlertFaviconSwap) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  EXPECT_TRUE(tab_view->IsActive());
  auto* layout =
      static_cast<TabViewHorizontalLayout*>(tab_view->GetLayoutManager());
  const views::View* icon = tab_view->GetTabIconForTesting();
  const views::View* alert = GetAlertIndicator(tab_view);
  const views::View* title = tab_view->title_for_testing();
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int alert_icon_width = alert->GetPreferredSize().width();
  const int width = tab_view->tab_styling()->GetContentsInsets().width() +
                    close_button_width + alert_icon_width + gfx::kFaviconSize -
                    1;
  tab_view->SetBounds(0, 0, width, height);
  LayoutTab(tab_view);
  ASSERT_TRUE(icon->GetVisible());
  ASSERT_TRUE(title->GetVisible());
  ASSERT_FALSE(layout->is_title_animating_for_testing());
  const int title_x_with_favicon = title->x();

  tabs::TabData data = tab_view->data();
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);

  EXPECT_FALSE(icon->GetVisible());
  EXPECT_TRUE(alert->GetVisible());
  EXPECT_TRUE(title->GetVisible());
  EXPECT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);

  const int title_x_no_favicon =
      tab_view->tab_styling()->GetContentsInsets().left();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  gfx::AnimationTestApi test_api(&layout->title_animation_for_testing());
  test_api.SetStartTime(start_time);
  test_api.Step(start_time + base::Milliseconds(50));
  EXPECT_LT(title->x(), title_x_with_favicon);
  EXPECT_GT(title->x(), title_x_no_favicon);

  test_api.Step(start_time + base::Milliseconds(100));
  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_no_favicon);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       TitleAnimationSkippedWhenIconVisibilityUnchanged) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  auto* layout =
      static_cast<TabViewHorizontalLayout*>(tab_view->GetLayoutManager());
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int narrow_width =
      tab_view->tab_styling()->GetContentsInsets().width() +
      close_button_width + gfx::kFaviconSize - 1;
  tab_view->SetBounds(0, 0, narrow_width, height);
  LayoutTab(tab_view);
  ASSERT_FALSE(tab_view->GetTabIconForTesting()->GetVisible());
  ASSERT_TRUE(tab_view->title_for_testing()->GetVisible());
  ASSERT_TRUE(layout->is_title_animating_for_testing());
  const base::TimeTicks start_time = base::TimeTicks::Now();
  gfx::AnimationTestApi test_api(&layout->title_animation_for_testing());
  test_api.SetStartTime(start_time);
  test_api.Step(start_time + base::Milliseconds(100));
  ASSERT_FALSE(layout->is_title_animating_for_testing());

  tabs::TabData data = tab_view->data();
  data.should_display_favicon = false;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);

  EXPECT_FALSE(tab_view->GetTabIconForTesting()->GetVisible());
  EXPECT_FALSE(layout->is_title_animating_for_testing());

  tab_view->SetBounds(0, 0, narrow_width - 1, height);
  LayoutTab(tab_view);

  EXPECT_FALSE(layout->is_title_animating_for_testing());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       TitleAnimationMidAnimationTransitions) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  auto* layout =
      static_cast<TabViewHorizontalLayout*>(tab_view->GetLayoutManager());
  const views::View* title = tab_view->title_for_testing();
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  tab_view->SetBounds(0, 0, 200, height);
  LayoutTab(tab_view);
  ASSERT_TRUE(tab_view->GetTabIconForTesting()->GetVisible());
  ASSERT_TRUE(title->GetVisible());
  const int title_x_with_favicon = title->x();
  const int title_x_no_favicon =
      tab_view->tab_styling()->GetContentsInsets().left();

  tabs::TabData data = tab_view->data();
  data.should_display_favicon = false;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);
  ASSERT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);

  data.should_display_favicon = true;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);

  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);

  data.should_display_favicon = false;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);
  ASSERT_TRUE(layout->is_title_animating_for_testing());

  const base::TimeTicks t0 = base::TimeTicks::Now();
  gfx::AnimationTestApi test_api(&layout->title_animation_for_testing());
  test_api.SetStartTime(t0);
  test_api.Step(t0 + base::Milliseconds(50));
  const int midpoint_x = title->x();
  ASSERT_LT(midpoint_x, title_x_with_favicon);
  ASSERT_GT(midpoint_x, title_x_no_favicon);

  LayoutTab(tab_view);

  EXPECT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), midpoint_x);

  data.should_display_favicon = true;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);

  EXPECT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), midpoint_x);
  const base::TimeTicks t1 = base::TimeTicks::Now();
  test_api.SetStartTime(t1);
  test_api.Step(t1 + base::Milliseconds(50));
  EXPECT_GT(title->x(), midpoint_x);
  EXPECT_LT(title->x(), title_x_with_favicon);

  tab_view->SetBounds(0, 0, 180, height);
  LayoutTab(tab_view);

  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       TitleAnimationSkippedWhenHiddenOrReducedMotion) {
  gfx::AnimationTestApi::RenderModeResetter rich_animation_mode =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  auto* layout =
      static_cast<TabViewHorizontalLayout*>(tab_view->GetLayoutManager());
  const views::View* title = tab_view->title_for_testing();
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int title_x_no_favicon =
      tab_view->tab_styling()->GetContentsInsets().left();
  tab_view->SetBounds(0, 0, 200, height);
  LayoutTab(tab_view);
  ASSERT_TRUE(title->GetVisible());

  tab_view->SetBounds(0, 0, TabStyle::Get()->GetMinimumActiveWidth(false),
                      height);
  LayoutTab(tab_view);
  ASSERT_FALSE(title->GetVisible());

  tabs::TabData data = tab_view->data();
  data.should_display_favicon = false;
  tab_view->SetDataForTesting(data);
  tab_view->SetBounds(0, 0, 200, height);
  LayoutTab(tab_view);

  EXPECT_TRUE(title->GetVisible());
  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_no_favicon);

  rich_animation_mode.reset();
  rich_animation_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  ASSERT_FALSE(gfx::Animation::ShouldRenderRichAnimation());
  data.should_display_favicon = true;
  tab_view->SetDataForTesting(data);
  LayoutTab(tab_view);

  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_GT(title->x(), title_x_no_favicon);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, HorizontalSeparators) {
  AppendTab();
  AppendTab();
  AppendTab();

  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  TabView* tab2 = GetTabView(2);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);

  // Tab 0 is active.
  tab_strip_model()->ActivateTabAt(0);

  // Tab 0 is active, so neither separator is shown.
  auto opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  // Tab 1 is inactive and has Tab 2 after it. With unification enabled, tabs
  // render trailing separators, so Tab 1 renders trailing (right) separator.
  auto opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 1.0f);

  // Tab 2 is inactive and the last tab in the strip, so it renders its trailing
  // separator on the right.
  auto opacities2 = tab2->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities2.left, 0.0f);
  EXPECT_EQ(opacities2.right, 1.0f);

  // When Tab 1 is active:
  tab_strip_model()->ActivateTabAt(1);

  // Tab 0 is next to active Tab 1 -> trailing is 0.0f.
  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  // Tab 1 is active -> no separators.
  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);

  // Tab 2 is last tab -> trailing is 1.0f.
  opacities2 = tab2->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities2.left, 0.0f);
  EXPECT_EQ(opacities2.right, 1.0f);

  // When Tab 2 is active:
  tab_strip_model()->ActivateTabAt(2);

  // Tab 0 is inactive and has inactive Tab 1 following -> trailing is 1.0f.
  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 1.0f);

  // Tab 1 is next to active Tab 2 -> trailing is 0.0f.
  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);

  opacities2 = tab2->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities2.left, 0.0f);
  EXPECT_EQ(opacities2.right, 0.0f);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, HorizontalSeparators_RTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  AppendTab();
  AppendTab();

  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);

  // Tab 0 is active.
  tab_strip_model()->ActivateTabAt(0);

  // In RTL, the leading separator is placed on the physical right
  // (opacities.right), and the trailing separator is on the physical left
  // (opacities.left).
  auto opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  // Tab 1 is inactive and last tab -> trailing (left) is 1.0f, leading (right)
  // is 0.0f.
  auto opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 1.0f);
  EXPECT_EQ(opacities1.right, 0.0f);

  // When Tab 1 is active:
  tab_strip_model()->ActivateTabAt(1);

  // Tab 0 is inactive and next to active Tab 1 -> trailing (left) is 0.0f.
  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       KeyboardExtendTabSelection_Right) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  views::View* tab_1 = GetTabView(1);
  views::View* tab_2 = GetTabView(2);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);

  tab_1->GetFocusManager()->SetFocusedView(tab_1);

  // In horizontal mode, Shift + Right extends selection towards the right.
  ui::KeyEvent shift_right(ui::EventType::kKeyPressed, ui::VKEY_RIGHT,
                           ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_1->OnKeyPressed(shift_right));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(3));
  EXPECT_TRUE(tab_2->HasFocus());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, KeyboardExtendTabSelection_RTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  views::View* tab_1 = GetTabView(1);
  views::View* tab_2 = GetTabView(2);
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);

  tab_1->GetFocusManager()->SetFocusedView(tab_1);

  // In RTL horizontal mode, Shift + Left means "next" (extends towards higher
  // model index 2).
  ui::KeyEvent shift_left(ui::EventType::kKeyPressed, ui::VKEY_LEFT,
                          ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_1->OnKeyPressed(shift_left));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(2));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(3));
  EXPECT_TRUE(tab_2->HasFocus());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));

  // In RTL horizontal mode, Shift + Right from tab 2 means "previous"
  // (contracts back towards lower model index 1).
  ui::KeyEvent shift_right(ui::EventType::kKeyPressed, ui::VKEY_RIGHT,
                           ui::EF_SHIFT_DOWN);
  EXPECT_TRUE(tab_2->OnKeyPressed(shift_right));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model()->IsTabSelected(1));
  EXPECT_FALSE(tab_strip_model()->IsTabSelected(2));
  EXPECT_TRUE(tab_1->HasFocus());
  EXPECT_EQ(
      2, user_action_tester.GetActionCount("TabMultiSelect_ExtendSelectionTo"));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       UnsplitTabAnimationDoesNotSetLayerRoundedCorners) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  AppendSplitTab();

  auto* layout_manager = static_cast<TabCollectionAnimatingLayoutManager*>(
      unpinned_collection_node()->view()->GetLayoutManager());
  RunScheduledLayouts();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !layout_manager->is_animating(); }));

  TabView* remaining_tab = GetTabView(1);
  ASSERT_TRUE(remaining_tab);
  EXPECT_TRUE(remaining_tab->split());
  EXPECT_FALSE(remaining_tab->GetBoundsInScreen().IsEmpty());
  EXPECT_EQ(remaining_tab->layer(), nullptr);

  // Closing the right tab in the split reparents the remaining tab back to the
  // unpinned container with a layer for the animation. Horizontal tabs must not
  // apply vertical tab rounded corners to their layer, as doing so clips the
  // outward-flaring bottom corners of the horizontal tab shape.
  tab_strip_model()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_FALSE(remaining_tab->split());
  ASSERT_NE(remaining_tab->layer(), nullptr);
  EXPECT_TRUE(remaining_tab->layer()->rounded_corner_radii().IsEmpty());

  RunScheduledLayouts();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !layout_manager->is_animating(); }));
  EXPECT_EQ(remaining_tab->layer(), nullptr);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       SplitTabLeftAndRightFollowViewModelOrder) {
  AppendTab();
  // Activate tab 1 and add tab 0 to a new split with it so that tab 0 is
  // inserted into the split before tab 1 in the view model.
  tab_strip_model()->ActivateTabAt(1);
  const split_tabs::SplitTabId split_id = tab_strip_model()->AddToNewSplit(
      {0}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  TabView* first_tab = GetTabView(0);
  TabView* second_tab = GetTabView(1);
  ASSERT_TRUE(first_tab);
  ASSERT_TRUE(second_tab);

  EXPECT_TRUE(first_tab->tab_styling()->delegate()->IsLeftSplitTab());
  EXPECT_FALSE(first_tab->tab_styling()->delegate()->IsRightSplitTab());
  EXPECT_FALSE(second_tab->tab_styling()->delegate()->IsLeftSplitTab());
  EXPECT_TRUE(second_tab->tab_styling()->delegate()->IsRightSplitTab());

  // Reversing the tabs in the split updates the view model order without
  // reordering views::View::children().
  tab_strip_model()->ReverseTabsInSplit(split_id);
  EXPECT_EQ(GetTabView(0), second_tab);
  EXPECT_EQ(GetTabView(1), first_tab);

  EXPECT_TRUE(second_tab->tab_styling()->delegate()->IsLeftSplitTab());
  EXPECT_FALSE(second_tab->tab_styling()->delegate()->IsRightSplitTab());
  EXPECT_FALSE(first_tab->tab_styling()->delegate()->IsLeftSplitTab());
  EXPECT_TRUE(first_tab->tab_styling()->delegate()->IsRightSplitTab());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, HitTest) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);

  // Attempt to click on the left curved extender. This is not a part of the
  // hit target.
  // x ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  int middle_y = tab_view->height() / 2;
  EXPECT_FALSE(tab_view->HitTestPoint(gfx::Point(0, middle_y)));

  // Attempt to click above the tab. This is not a part of the hit target.
  //        x
  //   ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  int middle_x = tab_view->width() / 2;
  int tab_starting_y = GetLayoutConstant(LayoutConstant::kTabStripHeight) -
                       GetLayoutConstant(LayoutConstant::kTabHeight);
  EXPECT_FALSE(
      tab_view->HitTestPoint(gfx::Point(middle_x, tab_starting_y - 1)));

  // Attempt to click on the top pixel of the tab. This should be part of the
  // hit target.
  //   ╭────x────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_TRUE(tab_view->HitTestPoint(gfx::Point(middle_x, tab_starting_y)));

  // In maximized mode, attempt to click on the top pixel of the tab and in the
  // padding above the tab. This should be part of the hit target.
  //   ╭────x────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  // Maximize() is asynchronous on Linux (X11/Wayland), so wait until
  // IsMaximized() updates and BrowserFrameView::IsFrameCondensed() is true.
  tab_view->GetWidget()->Maximize();
  ASSERT_TRUE(ui_test_utils::WaitForMaximized(browser()));
  WaitForLayout(tab_view);
  EXPECT_TRUE(tab_view->HitTestPoint(gfx::Point(middle_x, tab_starting_y)));
  EXPECT_TRUE(tab_view->HitTestPoint(gfx::Point(middle_x, tab_starting_y - 1)));

  // Attempt to click on the left curved extender. This is not a part of the
  // hit target.
  // x ╭─────────╮
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_FALSE(tab_view->HitTestPoint(gfx::Point(0, tab_starting_y)));

  // Attempt to click on the right curved extender. This is not a part of the
  // hit target.
  //   ╭─────────╮ x
  //   │ Content │
  // ┏─╯         ╰─┐
  EXPECT_FALSE(tab_view->HitTestPoint(
      gfx::Point(tab_view->width() - 1, tab_starting_y)));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, LayoutAndVisibilityOfElements) {
  static const std::optional<tabs::TabAlert> kAlertStatesToTest[] = {
      std::nullopt,
      tabs::TabAlert::kTabCapturing,
      tabs::TabAlert::kAudioPlaying,
      tabs::TabAlert::kAudioMuting,
      tabs::TabAlert::kPipPlaying,
  };

  AppendTab();

  // Perform layout over all possible combinations, checking for correct
  // results.
  for (bool is_pinned_tab : {false, true}) {
    tab_strip_model()->SetTabPinned(0, is_pinned_tab);
    for (bool is_active_tab : {false, true}) {
      tab_strip_model()->ActivateTabAt(is_active_tab ? 0 : 1);
      RunScheduledLayouts();
      TabView* tab_view = GetTabView(0);
      ASSERT_TRUE(tab_view);
      for (std::optional<tabs::TabAlert> alert_state : kAlertStatesToTest) {
        SCOPED_TRACE(
            ::testing::Message()
            << (is_active_tab ? "Active" : "Inactive") << ' '
            << (is_pinned_tab ? "Pinned " : "") << "Tab with alert_state="
            << (alert_state ? static_cast<int>(alert_state.value()) : -1));

        tabs::TabData data = tab_view->data();
        data.alert_state = alert_state;
        tab_view->SetDataForTesting(std::move(data));
        StopFadeAnimationIfNecessary(tab_view);

        // Test layout for every width from standard to minimum.
        if (is_pinned_tab) {
          const int pinned_width =
              TabStyle::Get()->GetPinnedWidth(/*is_split=*/false);
          tab_view->SetBounds(0, 0, pinned_width,
                              TabStyle::Get()->GetStandardHeight());
          LayoutTab(tab_view);
          CheckForExpectedLayoutAndVisibilityOfElements(*tab_view);
        } else {
          const int max_width =
              TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
          const int min_width =
              is_active_tab ? TabStyle::Get()->GetMinimumActiveWidth(
                                  /*is_split=*/false)
                            : TabStyle::Get()->GetMinimumInactiveWidth();
          for (int width = max_width; width >= min_width; --width) {
            SCOPED_TRACE(::testing::Message() << "width=" << width);
            tab_view->SetBounds(0, 0, width,
                                TabStyle::Get()->GetStandardHeight());
            LayoutTab(tab_view);
            CheckForExpectedLayoutAndVisibilityOfElements(*tab_view);
          }
        }
      }
    }
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, SmallTabsHideCloseButton) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  EXPECT_FALSE(tab_view->IsActive());

  constexpr int kMinimumContentsWidthForCloseButtons = 68;
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int width = tab_view->tab_styling()->GetContentsInsets().width() +
                    kMinimumContentsWidthForCloseButtons;
  tab_view->SetBounds(0, 0, width, height);
  LayoutTab(tab_view);
  const views::View* close = tab_view->close_button_for_testing();
  EXPECT_TRUE(close->GetVisible());

  // Shrink the tab. The close button should disappear.
  tab_view->SetBounds(0, 0, width - 1, height);
  LayoutTab(tab_view);
  EXPECT_FALSE(close->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, TitleToCloseButtonPadding) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  EXPECT_TRUE(tab_view->IsActive());
  const views::View* close = tab_view->close_button_for_testing();
  const views::View* title = tab_view->title_for_testing();
  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);

  for (bool touch_ui : {false, true}) {
    SCOPED_TRACE(::testing::Message() << "touch_ui=" << touch_ui);
    ui::TouchUiController::TouchUiScoperForTesting touch_scoper(touch_ui);

    tab_view->SetBounds(0, 0, 200, height);
    LayoutTab(tab_view);

    ASSERT_TRUE(close->GetVisible());
    ASSERT_TRUE(title->GetVisible());
    const int close_button_visible_size =
        GetLayoutConstant(LayoutConstant::kTabCloseButtonSize);
    const int non_visible_left_padding =
        (close->width() - close_button_visible_size) / 2;
    const int close_button_visible_left = close->x() + non_visible_left_padding;
    EXPECT_EQ(close_button_visible_left - title->bounds().right(),
              2 * GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding));
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest,
                       ExtraAlertPaddingNotShownOnSmallActiveTab) {
  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  EXPECT_TRUE(tab_view->IsActive());

  tabs::TabData data = tab_view->data();
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab_view->SetDataForTesting(std::move(data));

  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  tab_view->SetBounds(0, 0, 200, height);
  LayoutTab(tab_view);
  EXPECT_TRUE(tab_view->GetTabIconForTesting()->GetVisible());
  const views::View* close = tab_view->close_button_for_testing();
  const views::View* alert = GetAlertIndicator(tab_view);
  const int original_spacing = close->x() - alert->bounds().right();

  const int insets_width = tab_view->GetInsets().width();
  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int alert_icon_width = alert->GetPreferredSize().width();
  const int min_width_for_close_and_alert =
      insets_width + close_button_width + alert_icon_width;

  tab_view->SetBounds(
      0, 0, min_width_for_close_and_alert + gfx::kFaviconSize - 1, height);
  LayoutTab(tab_view);
  EXPECT_FALSE(tab_view->GetTabIconForTesting()->GetVisible());

  tab_view->SetBounds(0, 0, min_width_for_close_and_alert, height);
  LayoutTab(tab_view);
  EXPECT_TRUE(close->GetVisible());
  EXPECT_TRUE(alert->GetVisible());

  // The alert indicator moves closer because the extra padding is gone.
  EXPECT_LT(close->x() - alert->bounds().right(), original_spacing);

  tab_view->SetBounds(0, 0, min_width_for_close_and_alert - 1, height);
  LayoutTab(tab_view);
  EXPECT_TRUE(close->GetVisible());
  EXPECT_FALSE(alert->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, DiscardIndicatorResponsiveness) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  EXPECT_FALSE(tab_view->IsActive());

  struct TestCase {
    int tab_width;
    int expected_radius;
  };
  const TestCase kTestCases[] = {
      {256, 2}, {45, 2}, {44, 2}, {43, 0}, {32, 0},
  };

  for (const auto& test_case : kTestCases) {
    tab_view->SetBounds(0, 0, test_case.tab_width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));
    LayoutTab(tab_view);
    EXPECT_EQ(test_case.expected_radius,
              tab_view->GetTabIconForTesting()
                  ->GetIncreasedDiscardIndicatorRadiusForTesting())
        << "for tab_width=" << test_case.tab_width;
  }
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewTest, HideContentsWhenVeryNarrow) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  AppendTab();
  TabView* tab_view = GetTabView(1);
  ASSERT_TRUE(tab_view);

  tabs::TabData data = tab_view->data();
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab_view->SetDataForTesting(std::move(data));

  // Closing the tab puts `tab_view` into the closing state so its layout allows
  // widths narrower than `GetMinimumInactiveWidth()` during the exit animation.
  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  ASSERT_TRUE(tab_view->IsClosing());

  for (int width : {1, 0}) {
    tab_view->SetBounds(0, 0, width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));
    LayoutTab(tab_view);
    EXPECT_FALSE(tab_view->GetTabIconForTesting()->GetVisible());
    EXPECT_FALSE(GetAlertIndicator(tab_view)->GetVisible());
    EXPECT_FALSE(tab_view->close_button_for_testing()->GetVisible());
    EXPECT_FALSE(tab_view->title_for_testing()->GetVisible());
  }
}

namespace {

class TestCustomThemeSupplier : public CustomThemeSupplier {
 public:
  TestCustomThemeSupplier() : CustomThemeSupplier(ThemeType::kExtension) {}
  std::string_view extension_id() const override { return "test_theme_id"; }
  bool HasCustomImage(int id) const override {
    return id == IDR_THEME_TOOLBAR || id == IDR_THEME_TAB_BACKGROUND;
  }

 protected:
  ~TestCustomThemeSupplier() override = default;
};

}  // namespace

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       ClosingHoveredTabWithCustomThemePaintsWithoutCrash) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  SwapThemeSupplier(base::MakeRefCounted<TestCustomThemeSupplier>());
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  TabView* closing_tab = GetTabView(1);
  ASSERT_TRUE(closing_tab);
  closing_tab->UpdateHovered(true);
  if (GlowHoverController* hover_controller =
          closing_tab->GetHoverControllerForTesting()) {
    hover_controller->animation_for_testing()->End();
  }
  ASSERT_TRUE(closing_tab->IsHovering());
  ASSERT_TRUE(closing_tab->IsHoverAnimationActive());
  gfx::Canvas canvas(closing_tab->size(), 1.0f, false);

  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  closing_tab->tab_styling()->PaintTab(&canvas);

  EXPECT_TRUE(closing_tab->IsClosing());
  EXPECT_EQ(closing_tab->tab_styling()->delegate()->GetBrowserWindowInterface(),
            browser());
  EXPECT_NE(closing_tab->tab_styling()->delegate()->GetBrowserFrameView(),
            nullptr);
}

class HorizontalTabViewPinnedStylingEnabledTest : public HorizontalTabViewTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = HorizontalTabViewTest::GetEnabledFeatures();
    enabled.push_back({tabs::kNewHorizontalPinnedTabStyling, {}});
    return enabled;
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewPinnedStylingEnabledTest,
                       HorizontalSeparators_PinnedTabsStylingEnabled) {
  AppendPinnedTab();
  AppendTab();

  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);

  // Tab 1 is active.
  tab_strip_model()->ActivateTabAt(1);

  // Pinned tabs never draw separators. Tab 1 is active so no separators.
  auto opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  auto opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);

  // Tab 0 (pinned) is active.
  tab_strip_model()->ActivateTabAt(0);

  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  // Tab 1 is inactive and last tab. With pinned tab styling enabled, pinned
  // tabs have visible backgrounds, so no leading separator is needed between
  // the pinned and unpinned containers. Its trailing separator is drawn.
  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 1.0f);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewPinnedStylingEnabledTest,
                       HorizontalPinnedTabStyle_UpdatedEnabled) {
  AppendPinnedTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  TabView* tab0 = GetTabView(0);
  ASSERT_TRUE(tab0);
  tab0->SetBounds(0, 0, 50, 40);

  // When inactive, pinned tabs have stroke thickness 1 (border) and squarcle
  // path.
  EXPECT_FALSE(tab0->IsActive());
  EXPECT_EQ(tab0->tab_styling()->GetStrokeThickness(), 1);
  SkPath inactive_path =
      tab0->tab_styling()->GetPath(TabStyle::PathType::kActiveTab, 1.0f, {});
  EXPECT_TRUE(inactive_path.isRRect(nullptr));

  // When active, stroke thickness is 0 and uses folder path.
  tab_strip_model()->ActivateTabAt(0);
  EXPECT_TRUE(tab0->IsActive());
  EXPECT_EQ(tab0->tab_styling()->GetStrokeThickness(), 0);
  SkPath active_path =
      tab0->tab_styling()->GetPath(TabStyle::PathType::kActiveTab, 1.0f, {});
  EXPECT_FALSE(active_path.isRRect(nullptr));
}

class HorizontalTabViewPinnedStylingDisabledTest
    : public HorizontalTabViewTest {
 public:
  const std::vector<base::test::FeatureRef> GetDisabledFeatures() override {
    return {tabs::kNewHorizontalPinnedTabStyling};
  }
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewPinnedStylingDisabledTest,
                       HorizontalSeparators_PinnedTabsStylingDisabled) {
  AppendPinnedTab();
  AppendTab();
  AppendTab();

  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  TabView* tab2 = GetTabView(2);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);

  // Tab 1 is active.
  tab_strip_model()->ActivateTabAt(1);

  auto opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  auto opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);

  // Tab 0 (pinned) is active.
  tab_strip_model()->ActivateTabAt(0);

  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 0.0f);

  // When pinned tab styling is disabled and Tab 0 is active, Tab 1 leading
  // separator is 0.0f because Tab 0 has a visible background. Tab 1 trailing
  // separator is 1.0f (between Tab 1 and Tab 2).
  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 1.0f);

  // When Tab 2 is active, both Tab 0 (pinned) and Tab 1 (unpinned) are
  // inactive. Only Tab 0 renders a trailing separator at the container seam.
  tab_strip_model()->ActivateTabAt(2);

  opacities0 = tab0->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities0.left, 0.0f);
  EXPECT_EQ(opacities0.right, 1.0f);

  opacities1 = tab1->tab_styling()->GetSeparatorOpacitiesForTesting();
  EXPECT_EQ(opacities1.left, 0.0f);
  EXPECT_EQ(opacities1.right, 0.0f);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewPinnedStylingDisabledTest,
                       HorizontalPinnedTabStyle_UpdatedDisabled) {
  AppendPinnedTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);

  TabView* tab0 = GetTabView(0);
  ASSERT_TRUE(tab0);
  tab0->SetBounds(0, 0, 50, 40);

  // When disabled, inactive pinned tabs match the folder structure with
  // extended border tabs with no border (stroke thickness 0, non-RRect folder
  // path).
  EXPECT_FALSE(tab0->IsActive());
  EXPECT_EQ(tab0->tab_styling()->GetStrokeThickness(), 0);
  SkPath inactive_path =
      tab0->tab_styling()->GetPath(TabStyle::PathType::kActiveTab, 1.0f, {});
  EXPECT_FALSE(inactive_path.isRRect(nullptr));

  // When active, pinned tab still has no stroke and uses folder path.
  tab_strip_model()->ActivateTabAt(0);
  EXPECT_TRUE(tab0->IsActive());
  EXPECT_EQ(tab0->tab_styling()->GetStrokeThickness(), 0);
  SkPath active_path =
      tab0->tab_styling()->GetPath(TabStyle::PathType::kActiveTab, 1.0f, {});
  EXPECT_FALSE(active_path.isRRect(nullptr));
}

class HorizontalTabViewDeclutterTest
    : public HorizontalTabViewPinnedStylingDisabledTest {
 public:
  explicit HorizontalTabViewDeclutterTest(
      base::FieldTrialParams declutter_params = {})
      : declutter_params_(std::move(declutter_params)) {}

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        HorizontalTabViewPinnedStylingDisabledTest::GetEnabledFeatures();
    enabled.emplace_back(features::kTabStripDeclutter,
                         base::FieldTrialParams{});
    enabled.emplace_back(features::kTabStripDeclutterFollowUp,
                         declutter_params_);
    return enabled;
  }

  void AppendUnpinnedTabSynchronously() {
    std::unique_ptr<content::WebContents> contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
    tab_strip_model()->InsertWebContentsAt(tab_strip_model()->count(),
                                           std::move(contents), ADD_ACTIVE);
    ResetTabHoverStates();
  }

 private:
  const base::FieldTrialParams declutter_params_;
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest,
                       HorizontalSeparators_DeclutterThresholdRepaintsTabs) {
  AppendPinnedTab();
  AppendPinnedTab();

  while (tab_strip_model()->count() <
         TabStyle::kTabStripDeclutterMinTabsForSeparatorHide - 1) {
    AppendUnpinnedTabSynchronously();
  }
  RunScheduledLayouts();

  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  TabView* tab2 = GetTabView(2);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);
  ASSERT_FALSE(tab0->IsActive());
  ASSERT_FALSE(tab1->IsActive());
  ASSERT_FALSE(tab2->IsActive());

  views::View* pinned_container = pinned_collection_node()->view();
  views::View* unpinned_container = unpinned_collection_node()->view();
  ASSERT_TRUE(pinned_container);
  ASSERT_TRUE(unpinned_container);
  ASSERT_TRUE(pinned_container->layer());
  ASSERT_TRUE(unpinned_container->layer());
  ui::LayerTestApi pinned_layer_test_api(pinned_container->layer());
  ui::LayerTestApi unpinned_layer_test_api(unpinned_container->layer());

  // Just below the declutter threshold (19 tabs), inactive pinned and unpinned
  // tabs render separators.
  EXPECT_EQ(tab0->tab_styling()->GetSeparatorOpacitiesForTesting().right, 1.0f);
  EXPECT_EQ(tab2->tab_styling()->GetSeparatorOpacitiesForTesting().right, 1.0f);

  pinned_container->layer()->SendDamagedRects();
  unpinned_container->layer()->SendDamagedRects();
  ASSERT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  ASSERT_TRUE(unpinned_layer_test_api.damaged_region().IsEmpty());

  // Adding an unpinned tab to reach the declutter threshold (20 tabs) hides
  // separators and must synchronously schedule a repaint on both layer-backed
  // containers before layout runs and without requiring mouse hover.
  AppendUnpinnedTabSynchronously();

  EXPECT_EQ(tab0->tab_styling()->GetSeparatorOpacitiesForTesting().right, 0.0f);
  EXPECT_EQ(tab2->tab_styling()->GetSeparatorOpacitiesForTesting().right, 0.0f);
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().Contains(tab0->bounds()));
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().Contains(tab1->bounds()));
  EXPECT_TRUE(
      unpinned_layer_test_api.damaged_region().Contains(tab2->bounds()));
  RunScheduledLayouts();

  // Adding and closing a tab while staying at or above the threshold (20 <->
  // 21) should not schedule full-container repaints on either container.
  pinned_container->layer()->SendDamagedRects();
  unpinned_container->layer()->SendDamagedRects();
  ASSERT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  ASSERT_TRUE(unpinned_layer_test_api.damaged_region().IsEmpty());

  AppendUnpinnedTabSynchronously();
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  EXPECT_FALSE(
      unpinned_layer_test_api.damaged_region().Contains(tab2->bounds()));
  RunScheduledLayouts();

  pinned_container->layer()->SendDamagedRects();
  unpinned_container->layer()->SendDamagedRects();
  ASSERT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  ASSERT_TRUE(unpinned_layer_test_api.damaged_region().IsEmpty());

  tab_strip_model()->CloseWebContentsAt(tab_strip_model()->count() - 1,
                                        TabCloseTypes::CLOSE_NONE);
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  EXPECT_FALSE(
      unpinned_layer_test_api.damaged_region().Contains(tab2->bounds()));
  RunScheduledLayouts();

  // Closing an unpinned tab to drop below the declutter threshold (20 -> 19)
  // restores separators and must synchronously schedule a repaint on both
  // containers.
  pinned_container->layer()->SendDamagedRects();
  unpinned_container->layer()->SendDamagedRects();
  ASSERT_TRUE(pinned_layer_test_api.damaged_region().IsEmpty());
  ASSERT_TRUE(unpinned_layer_test_api.damaged_region().IsEmpty());

  tab_strip_model()->CloseWebContentsAt(tab_strip_model()->count() - 1,
                                        TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(tab0->tab_styling()->GetSeparatorOpacitiesForTesting().right, 1.0f);
  EXPECT_EQ(tab2->tab_styling()->GetSeparatorOpacitiesForTesting().right, 1.0f);
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().Contains(tab0->bounds()));
  EXPECT_TRUE(pinned_layer_test_api.damaged_region().Contains(tab1->bounds()));
  EXPECT_TRUE(
      unpinned_layer_test_api.damaged_region().Contains(tab2->bounds()));
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest,
                       CloseButtonVisibilityInDeclutteredState) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(1);
  TabView* tab = GetTabView(0);
  ASSERT_TRUE(tab);
  EXPECT_FALSE(tab->IsActive());

  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int insets_width = tab->tab_styling()->GetContentsInsets().width();
  const views::View* close = tab->close_button_for_testing();
  tab->GetFocusManager()->ClearFocus();

  // In non-decluttered state (available width > max), close button should be
  // visible. We add favicon width because it's subtracted before the declutter
  // check.
  const int non_decluttered_width = insets_width + 150 + gfx::kFaviconSize;
  tab->SetBounds(0, 0, non_decluttered_width, height);
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  // In decluttered state (available width <= max), close button should be
  // hidden for an inactive, unhovered tab.
  const int decluttered_width = insets_width + 80 + gfx::kFaviconSize;
  tab->SetBounds(0, 0, decluttered_width, height);
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // If hovered, it should be visible even in decluttered state.
  tab->UpdateHovered(true);
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  tab->UpdateHovered(false);
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // If the tab is focused, the close button becomes visible.
  tab->GetFocusManager()->SetFocusedView(tab);
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  // If focus moves to the close button, it should remain visible.
  tab->GetFocusManager()->SetFocusedView(const_cast<views::View*>(close));
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());

  tab->GetFocusManager()->ClearFocus();
  LayoutTab(tab);
  EXPECT_FALSE(close->GetVisible());

  // Active tab should show close button at decluttered width.
  tab_strip_model()->ActivateTabAt(0);
  tab->SetBounds(0, 0, decluttered_width, height);
  LayoutTab(tab);
  EXPECT_TRUE(close->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest,
                       ActiveTabFaviconSwapWithCloseOnHover) {
  TabView* active_tab = GetTabView(0);
  ASSERT_TRUE(active_tab);
  EXPECT_TRUE(active_tab->IsActive());

  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int favicon_width = gfx::kFaviconSize;

  // Set width such that it can fit favicon OR close button, but not both.
  const int insets_width =
      active_tab->tab_styling()->GetContentsInsets().width();
  const int total_width = insets_width + favicon_width + close_button_width - 1;
  active_tab->SetBounds(0, 0, total_width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));
  LayoutTab(active_tab);

  // When not hovered, favicon is shown and close button is hidden.
  EXPECT_TRUE(active_tab->GetTabIconForTesting()->GetVisible());
  EXPECT_FALSE(active_tab->close_button_for_testing()->GetVisible());

  // When hovered, close button replaces favicon.
  active_tab->UpdateHovered(true);
  LayoutTab(active_tab);
  EXPECT_FALSE(active_tab->GetTabIconForTesting()->GetVisible());
  EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());

  // On exit, it should swap back.
  active_tab->UpdateHovered(false);
  LayoutTab(active_tab);
  EXPECT_TRUE(active_tab->GetTabIconForTesting()->GetVisible());
  EXPECT_FALSE(active_tab->close_button_for_testing()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest,
                       TitleAnimationOnHoverFaviconSwap) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !static_cast<TabCollectionAnimatingLayoutManager*>(
                unpinned_collection_node()->view()->GetLayoutManager())
                ->is_animating();
  }));
  TabView* active_tab = GetTabView(0);
  ASSERT_TRUE(active_tab);
  EXPECT_TRUE(active_tab->IsActive());
  auto* layout =
      static_cast<TabViewHorizontalLayout*>(active_tab->GetLayoutManager());
  const views::View* icon = active_tab->GetTabIconForTesting();
  const views::View* title = active_tab->title_for_testing();
  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int total_width =
      active_tab->tab_styling()->GetContentsInsets().width() +
      gfx::kFaviconSize + close_button_width - 1;
  active_tab->SetBounds(0, 0, total_width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));
  LayoutTab(active_tab);
  ASSERT_TRUE(icon->GetVisible());
  ASSERT_TRUE(title->GetVisible());
  ASSERT_FALSE(layout->is_title_animating_for_testing());
  const int title_x_with_favicon = title->x();

  active_tab->UpdateHovered(true);
  LayoutTab(active_tab);

  EXPECT_FALSE(icon->GetVisible());
  EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());
  EXPECT_TRUE(title->GetVisible());
  EXPECT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);

  const int title_x_no_favicon =
      active_tab->tab_styling()->GetContentsInsets().left();
  const base::TimeTicks hover_start_time = base::TimeTicks::Now();
  gfx::AnimationTestApi test_api(&layout->title_animation_for_testing());
  test_api.SetStartTime(hover_start_time);
  test_api.Step(hover_start_time + base::Milliseconds(50));
  EXPECT_LT(title->x(), title_x_with_favicon);
  EXPECT_GT(title->x(), title_x_no_favicon);

  test_api.Step(hover_start_time + base::Milliseconds(100));
  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_no_favicon);

  active_tab->UpdateHovered(false);
  LayoutTab(active_tab);

  EXPECT_TRUE(icon->GetVisible());
  EXPECT_FALSE(active_tab->close_button_for_testing()->GetVisible());
  EXPECT_TRUE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_no_favicon);

  const base::TimeTicks unhover_start_time = base::TimeTicks::Now();
  test_api.SetStartTime(unhover_start_time);
  test_api.Step(unhover_start_time + base::Milliseconds(50));
  EXPECT_GT(title->x(), title_x_no_favicon);
  EXPECT_LT(title->x(), title_x_with_favicon);

  test_api.Step(unhover_start_time + base::Milliseconds(100));
  EXPECT_FALSE(layout->is_title_animating_for_testing());
  EXPECT_EQ(title->x(), title_x_with_favicon);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest,
                       CloseButtonOnlyIconShowingOnHoverAndCentered) {
  TabView* active_tab = GetTabView(0);
  ASSERT_TRUE(active_tab);

  // Make the tab small enough so that only the close button shows
  // and it is centered.
  const int max_width_to_center_icon =
      GetLayoutConstant(LayoutConstant::kTabPreTitlePadding) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int total_width =
      active_tab->tab_styling()->GetContentsInsets().width() +
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      max_width_to_center_icon - 1;
  active_tab->SetBounds(0, 0, total_width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));

  // On hover, it should show close button and hide favicon.
  active_tab->UpdateHovered(true);
  LayoutTab(active_tab);

  EXPECT_FALSE(active_tab->GetTabIconForTesting()->GetVisible());
  EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());
  // Close button should be centered.
  EXPECT_NEAR(
      active_tab->width() / 2,
      active_tab->close_button_for_testing()->bounds().CenterPoint().x(), 1);
}

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterTest, SingleElementCentering) {
  AppendTab();
  TabView* active_tab = GetTabView(0);
  TabView* inactive_tab = GetTabView(1);
  ASSERT_TRUE(active_tab);
  ASSERT_TRUE(inactive_tab);
  tab_strip_model()->ActivateTabAt(0);

  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int min_inactive_width = TabStyle::Get()->GetMinimumInactiveWidth();
  const int min_active_width =
      TabStyle::Get()->GetMinimumActiveWidth(/*is_split=*/false);

  {
    SCOPED_TRACE("Favicon only");
    // Inactive tab doesn't show close button by default if small.
    // Minimum inactive width to hide title, but large enough for favicon.
    inactive_tab->SetBounds(0, 0, min_inactive_width, height);
    LayoutTab(inactive_tab);
    EXPECT_TRUE(inactive_tab->GetTabIconForTesting()->GetVisible());
    EXPECT_FALSE(GetAlertIndicator(inactive_tab)->GetVisible());
    EXPECT_FALSE(inactive_tab->close_button_for_testing()->GetVisible());
    EXPECT_FALSE(inactive_tab->title_for_testing()->GetVisible());
    EXPECT_NEAR(
        min_inactive_width / 2,
        inactive_tab->GetTabIconForTesting()->bounds().CenterPoint().x(), 1);
  }

  {
    SCOPED_TRACE("Alert indicator only");
    tabs::TabData data = inactive_tab->data();
    data.should_display_favicon = false;
    data.alert_state = tabs::TabAlert::kAudioPlaying;
    inactive_tab->SetDataForTesting(std::move(data));
    StopFadeAnimationIfNecessary(inactive_tab);
    inactive_tab->SetBounds(0, 0, min_inactive_width, height);
    LayoutTab(inactive_tab);
    EXPECT_FALSE(inactive_tab->GetTabIconForTesting()->GetVisible());
    EXPECT_TRUE(GetAlertIndicator(inactive_tab)->GetVisible());
    EXPECT_FALSE(inactive_tab->close_button_for_testing()->GetVisible());
    EXPECT_NEAR(min_inactive_width / 2,
                GetAlertIndicator(inactive_tab)->bounds().CenterPoint().x(), 1);
  }

  {
    SCOPED_TRACE("Close button only");
    tabs::TabData data = active_tab->data();
    data.should_display_favicon = false;
    active_tab->SetDataForTesting(std::move(data));
    // Active tab shows close button on hover; width small enough that
    // favicon/alert wouldn't fit, and title is hidden.
    active_tab->SetBounds(0, 0, min_active_width, height);
    active_tab->UpdateHovered(true);
    LayoutTab(active_tab);
    EXPECT_FALSE(active_tab->GetTabIconForTesting()->GetVisible());
    EXPECT_FALSE(GetAlertIndicator(active_tab)->GetVisible());
    EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());
    EXPECT_NEAR(
        min_active_width / 2,
        active_tab->close_button_for_testing()->bounds().CenterPoint().x(), 1);
  }

  {
    SCOPED_TRACE("Title only (no icons or close button)");
    tabs::TabData data = inactive_tab->data();
    data.should_display_favicon = false;
    data.alert_state = std::nullopt;
    inactive_tab->SetDataForTesting(std::move(data));
    StopFadeAnimationIfNecessary(inactive_tab);
    inactive_tab->UpdateHovered(false);
    inactive_tab->SetBounds(0, 0, 60, height);
    LayoutTab(inactive_tab);
    EXPECT_FALSE(inactive_tab->IsActive());
    EXPECT_FALSE(inactive_tab->GetTabIconForTesting()->GetVisible());
    EXPECT_FALSE(GetAlertIndicator(inactive_tab)->GetVisible());
    EXPECT_FALSE(inactive_tab->close_button_for_testing()->GetVisible());
    EXPECT_TRUE(inactive_tab->title_for_testing()->GetVisible());
  }
}

class HorizontalTabViewDeclutterActiveCloseHideDisabledTest
    : public HorizontalTabViewDeclutterTest {
 public:
  HorizontalTabViewDeclutterActiveCloseHideDisabledTest()
      : HorizontalTabViewDeclutterTest(
            {{features::kTabStripDeclutterActiveTabCloseHideEnabled.name,
              "false"}}) {}
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterActiveCloseHideDisabledTest,
                       ActiveTabCloseHideDisabledByParam) {
  TabView* active_tab = GetTabView(0);
  ASSERT_TRUE(active_tab);
  EXPECT_TRUE(active_tab->IsActive());

  const int close_button_width =
      GetLayoutConstant(LayoutConstant::kTabCloseButtonSize) +
      GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding);
  const int favicon_width = gfx::kFaviconSize;
  const int insets_width =
      active_tab->tab_styling()->GetContentsInsets().width();
  const int total_width = insets_width + favicon_width + close_button_width - 1;

  active_tab->SetBounds(0, 0, total_width,
                        GetLayoutConstant(LayoutConstant::kTabHeight));
  LayoutTab(active_tab);

  // Even when not hovered and space is limited, active tab still shows close
  // button and hides favicon when
  // `tab_strip_declutter_active_tab_close_hide_enabled` is false.
  EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());
  EXPECT_FALSE(active_tab->GetTabIconForTesting()->GetVisible());
}

class HorizontalTabViewDeclutterCustomMaxWidthTest
    : public HorizontalTabViewDeclutterTest {
 public:
  HorizontalTabViewDeclutterCustomMaxWidthTest()
      : HorizontalTabViewDeclutterTest(
            {{features::kTabStripDeclutterMaxTabWidthForCloseHide.name,
              "120"}}) {}
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterCustomMaxWidthTest,
                       CloseButtonVisibilityCustomMaxTabWidthParam) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  TabView* inactive_tab = GetTabView(1);
  ASSERT_TRUE(inactive_tab);
  EXPECT_FALSE(inactive_tab->IsActive());
  inactive_tab->GetFocusManager()->ClearFocus();

  const int height = GetLayoutConstant(LayoutConstant::kTabHeight);
  const int insets_width =
      inactive_tab->tab_styling()->GetContentsInsets().width();

  // At available width 110 (above default 100, but <= custom 120), close
  // button should be hidden for an inactive, unhovered tab.
  inactive_tab->SetBounds(0, 0, insets_width + 110 + gfx::kFaviconSize, height);
  LayoutTab(inactive_tab);
  EXPECT_FALSE(inactive_tab->close_button_for_testing()->GetVisible());

  // At available width 130 (> custom 120), close button should be visible.
  inactive_tab->SetBounds(0, 0, insets_width + 130 + gfx::kFaviconSize, height);
  LayoutTab(inactive_tab);
  EXPECT_TRUE(inactive_tab->close_button_for_testing()->GetVisible());
}

class HorizontalTabViewDeclutterInactiveCloseHideDisabledTest
    : public HorizontalTabViewDeclutterTest {
 public:
  HorizontalTabViewDeclutterInactiveCloseHideDisabledTest()
      : HorizontalTabViewDeclutterTest(
            {{features::kTabStripDeclutterInactiveTabCloseHideEnabled.name,
              "false"}}) {}
};

IN_PROC_BROWSER_TEST_F(HorizontalTabViewDeclutterInactiveCloseHideDisabledTest,
                       InactiveTabCloseHideDisabledByParam) {
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  TabView* inactive_tab = GetTabView(1);
  ASSERT_TRUE(inactive_tab);
  EXPECT_FALSE(inactive_tab->IsActive());
  inactive_tab->GetFocusManager()->ClearFocus();

  const int insets_width =
      inactive_tab->tab_styling()->GetContentsInsets().width();

  // At available width 80 (<= default 100, but >= minimum width for close
  // buttons), close button should remain visible when inactive_tab_close_hide
  // is false.
  inactive_tab->SetBounds(0, 0, insets_width + 80 + gfx::kFaviconSize,
                          GetLayoutConstant(LayoutConstant::kTabHeight));
  LayoutTab(inactive_tab);
  EXPECT_TRUE(inactive_tab->close_button_for_testing()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewTest,
                       ThrobberPaintsToLayerAndLogsUpdateThrobberNotCached) {
  const auto disable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  TabView* tab_view = GetTabView(0);
  ASSERT_TRUE(tab_view);
  RunScheduledLayouts();

  TabIcon* icon = tab_view->GetTabIconForTesting();
  ASSERT_TRUE(icon);
  ASSERT_FALSE(icon->GetContentsBounds().IsEmpty());
  // Wait for any startup loading or favicon animation on the initial tab to
  // finish before measuring layer creation.
  ASSERT_TRUE(base::test::RunUntil([&]() { return icon->layer() == nullptr; }));

  base::HistogramTester histogram_tester;

  tabs::TabData loading_data = tab_view->data();
  loading_data.network_state = tabs::TabNetworkState::kWaiting;
  tab_view->SetDataForTesting(loading_data);
  tab_view->StepLoadingAnimation(base::Milliseconds(100));

  EXPECT_NE(icon->layer(), nullptr);
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectTotalCount("Tab.Icon.UpdateThrobber.Time.NotCached",
                                      1);
  }

  tabs::TabData idle_data = loading_data;
  idle_data.network_state = tabs::TabNetworkState::kNone;
  tab_view->SetDataForTesting(idle_data);

  EXPECT_EQ(icon->layer(), nullptr);
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectTotalCount("Tab.Icon.UpdateThrobber.Time.NotCached",
                                      2);
  }
}

IN_PROC_BROWSER_TEST_P(TabViewTest, FocusRingColorsUpdateWithTabState) {
  AppendTab();
  TabView* tab0 = GetTabView(0);
  TabView* tab1 = GetTabView(1);
  ASSERT_TRUE(tab0);
  ASSERT_TRUE(tab1);
  ASSERT_FALSE(tab0->IsActive());
  ASSERT_TRUE(tab1->IsActive());
  views::FocusRing* focus_ring0 = views::FocusRing::Get(tab0);
  views::FocusRing* focus_ring1 = views::FocusRing::Get(tab1);
  ASSERT_TRUE(focus_ring0);
  ASSERT_TRUE(focus_ring1);

  EXPECT_EQ(focus_ring0->GetColorId(), kColorTabFocusRingInactive);
  EXPECT_EQ(focus_ring1->GetColorId(), kColorTabFocusRingActive);

  tab_strip_model()->ActivateTabAt(0);

  EXPECT_EQ(focus_ring0->GetColorId(), kColorTabFocusRingActive);
  EXPECT_EQ(focus_ring1->GetColorId(), kColorTabFocusRingInactive);

  tab_strip_model()->SelectTabAt(1);

  ASSERT_FALSE(tab0->IsActive());
  ASSERT_TRUE(tab1->IsActive());
  EXPECT_EQ(focus_ring0->GetColorId(), kColorTabFocusRingActive);
  EXPECT_EQ(focus_ring1->GetColorId(), kColorTabFocusRingActive);

  tab_strip_model()->DeselectTabAt(0);

  EXPECT_FALSE(tab0->IsActive());
  EXPECT_TRUE(tab1->IsActive());
  EXPECT_EQ(focus_ring0->GetColorId(), kColorTabFocusRingInactive);
  EXPECT_EQ(focus_ring1->GetColorId(), kColorTabFocusRingActive);
}

IN_PROC_BROWSER_TEST_P(TabViewTest, ClosingLoadingTabDestroysThrobberLayer) {
  const auto enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  AppendTab();
  tab_strip_collection_controller()
      ->animation_coordinator()
      .StopAllAnimationsForTesting();
  RunScheduledLayouts();
  TabView* closing_tab = GetTabView(1);
  ASSERT_TRUE(closing_tab);
  TabIcon* icon = closing_tab->GetTabIconForTesting();
  ASSERT_TRUE(icon);
  ASSERT_FALSE(icon->GetContentsBounds().IsEmpty());
  views::ViewTracker closing_tab_tracker(closing_tab);
  views::ViewTracker icon_tracker(icon);
  tabs::TabData loading_data = closing_tab->data();
  loading_data.network_state = tabs::TabNetworkState::kWaiting;
  closing_tab->SetDataForTesting(loading_data);
  ASSERT_NE(icon->layer(), nullptr);

  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);

  ASSERT_EQ(closing_tab_tracker.view(), closing_tab);
  ASSERT_EQ(icon_tracker.view(), icon);
  EXPECT_TRUE(closing_tab->IsClosing());
  EXPECT_TRUE(
      tab_strip_collection_controller()->animation_coordinator().IsAnimating());
  EXPECT_EQ(icon->layer(), nullptr);

  icon->SetBounds(icon->x(), icon->y(), icon->width() + 1, icon->height());

  EXPECT_EQ(icon->layer(), nullptr);
}

class TabViewAgentActivityTest : public TabViewTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    std::vector<base::test::FeatureRefAndParams> enabled =
        TabViewTest::GetEnabledFeatures();
    enabled.emplace_back(features::kAgents, base::FieldTrialParams{});
    return enabled;
  }

 protected:
  void SetAgentActivityState(TabView* tab, tabs::AgentActivityState state) {
    tabs::TabData data = tab->data();
    data.agent_activity_state = state;
    data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kAroundTab;
    tab->SetDataForTesting(data);
  }

  float TrailingSeparatorOpacity(TabView* tab) {
    return tab->tab_styling()->GetSeparatorOpacitiesForTesting().right;
  }

  void WaitForContainerAnimations(TabCollectionNode* container) {
    RunScheduledLayouts();
    auto* layout_manager = static_cast<TabCollectionAnimatingLayoutManager*>(
        container->view()->GetLayoutManager());
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !layout_manager->is_animating(); }));
  }

  SkBitmap PaintTab(TabView* tab) {
    // `View::Paint()` offsets by `tab->bounds().origin()`, so size the root
    // paint canvas to encompass `tab->bounds()` even for non-zero origins
    // (such as the right half of a vertical SplitTabView).
    const gfx::Size canvas_size(
        std::max(tab->width(), tab->bounds().right()),
        std::max(tab->height(), tab->bounds().bottom()));
    SkBitmap bitmap;
    ui::CanvasPainter painter(&bitmap, canvas_size, 1.0f, SK_ColorTRANSPARENT,
                              /*is_pixel_canvas=*/true);
    tab->Paint(
        views::PaintInfo::CreateRootPaintInfo(painter.context(), canvas_size));
    return bitmap;
  }

  void ExpectAgentActivityPaintsDelta(TabView* tab,
                                      tabs::AgentActivityState state) {
    SetAgentActivityState(tab, tabs::AgentActivityState::kNone);
    SkBitmap idle = PaintTab(tab);
    SetAgentActivityState(tab, state);
    EXPECT_FALSE(gfx::test::AreBitmapsEqual(idle, PaintTab(tab)));
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         TabViewAgentActivityTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityTest,
                       ZOrderPrecedenceSeparatorsAndFadeOutLifecycle) {
  AppendTab();
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  WaitForContainerAnimations(unpinned_collection_node());
  ResetTabHoverStates();

  TabView* leading_idle_tab = GetTabView(1);
  TabView* target_tab = GetTabView(2);
  ASSERT_TRUE(leading_idle_tab);
  ASSERT_TRUE(target_tab);
  target_tab->GetFocusManager()->ClearFocus();

  // Idle tab has default z-order and visible horizontal separators.
  EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
            TabCollectionZOrderManager::ZOrderLevel::kDefault);
  if (GetParam() == TabStripOrientation::kHorizontal) {
    EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(leading_idle_tab), 1.0f);
    EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(target_tab), 1.0f);
  }

  // Active agent activity elevates to kAgentActivity and hides adjacent
  // horizontal separators; snap opacity to 1.0f via reduced motion so fade-out
  // runs from full opacity once reduced motion is released.
  {
    const gfx::AnimationTestApi::PrefersReducedMotionResetter
        reduced_motion_on =
            gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
    SetAgentActivityState(target_tab, tabs::AgentActivityState::kWorking);
  }
  EXPECT_TRUE(target_tab->HasAgentActivityEffect());
  EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
            TabCollectionZOrderManager::ZOrderLevel::kAgentActivity);
  if (GetParam() == TabStripOrientation::kHorizontal) {
    EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(leading_idle_tab), 0.0f);
    EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(target_tab), 0.0f);
  }

  // Hovered outranks kAgentActivity, and unhovering falls back to it.
  target_tab->UpdateHovered(true);
  EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
            TabCollectionZOrderManager::ZOrderLevel::kHovered);
  target_tab->UpdateHovered(false);
  EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
            TabCollectionZOrderManager::ZOrderLevel::kAgentActivity);

  // Mid-fade-out keeps kAgentActivity z-order and hidden separators until
  // OnAgentActivityFadeOutComplete() fires; finalize deterministically via a
  // visibility toggle to avoid wall-clock compositor waits.
  {
    const gfx::AnimationTestApi::PrefersReducedMotionResetter
        reduced_motion_off =
            gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);
    SetAgentActivityState(target_tab, tabs::AgentActivityState::kNone);
    EXPECT_TRUE(target_tab->HasAgentActivityEffect());
    EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
              TabCollectionZOrderManager::ZOrderLevel::kAgentActivity);
    if (GetParam() == TabStripOrientation::kHorizontal) {
      EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(leading_idle_tab), 0.0f);
    }

    target_tab->SetVisible(false);
    target_tab->SetVisible(true);
    EXPECT_FALSE(target_tab->HasAgentActivityEffect());
    EXPECT_EQ(target_tab->GetProperty(kTabZOrderKey),
              TabCollectionZOrderManager::ZOrderLevel::kDefault);
    if (GetParam() == TabStripOrientation::kHorizontal) {
      EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(leading_idle_tab), 1.0f);
      EXPECT_FLOAT_EQ(TrailingSeparatorOpacity(target_tab), 1.0f);
    }
  }

  // Closing a tab with an active effect tears down cleanly via
  // ResetCollectionNode().
  SetAgentActivityState(target_tab, tabs::AgentActivityState::kWorking);
  EXPECT_TRUE(target_tab->HasAgentActivityEffect());
  tab_strip_model()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  RunScheduledLayouts();
}

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityTest,
                       CloseButtonVisibilityAndActiveViewingSuppression) {
  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  WaitForContainerAnimations(unpinned_collection_node());
  ResetTabHoverStates();

  TabView* active_tab = GetTabView(0);
  TabView* target_tab = GetTabView(1);
  ASSERT_TRUE(active_tab);
  ASSERT_TRUE(target_tab);
  target_tab->GetFocusManager()->ClearFocus();

  if (GetParam() == TabStripOrientation::kVertical) {
    target_tab->UpdateHovered(true);
  }
  RunScheduledLayouts();

  // Viewing does not invalidate layout and keeps the close button visible.
  SetAgentActivityState(target_tab, tabs::AgentActivityState::kViewing);
  EXPECT_FALSE(target_tab->needs_layout());
  EXPECT_TRUE(target_tab->close_button_for_testing()->GetVisible());

  // Working invalidates layout and hides the close button on inactive tabs
  // (even when hovered on vertical tabs).
  SetAgentActivityState(target_tab, tabs::AgentActivityState::kWorking);
  EXPECT_TRUE(target_tab->needs_layout());
  RunScheduledLayouts();
  EXPECT_FALSE(target_tab->close_button_for_testing()->GetVisible());

  // Paused invalidates layout and restores the close button.
  SetAgentActivityState(target_tab, tabs::AgentActivityState::kPaused);
  EXPECT_TRUE(target_tab->needs_layout());
  RunScheduledLayouts();
  EXPECT_TRUE(target_tab->close_button_for_testing()->GetVisible());

  // Active tab suppresses Viewing on horizontal (bottom outer glow is clipped
  // by the toolbar) while keeping it showing on vertical (inner rim), and
  // toggles cleanly across active <-> inactive transitions.
  const gfx::AnimationTestApi::PrefersReducedMotionResetter reduced_motion_on =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_NE(nullptr, service);
  constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  agents::Agent agent(kExtensionId);
  agents::Agent::Conversation conversation;
  conversation.id = "c1";
  agent.conversations.push_back(std::move(conversation));
  service->SetAgentsForTesting({std::move(agent)});

  const tabs::TabHandle target_handle =
      tab_strip_model()->GetTabAtIndex(1)->GetHandle();
  browser()->GetProfile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsTabIndicatorStyle,
      static_cast<int>(agents::prefs::TabIndicatorStyle::kAroundTab));
  agents::Agent::Conversation::Task task;
  task.title = u"Task";
  task.permissions.allowed_read_tabs = {target_handle};
  ASSERT_TRUE(service->StartTask(kExtensionId, "c1", std::move(task)));
  ASSERT_TRUE(service->SetTabStates(
      kExtensionId, "c1",
      {{target_handle,
        agents::Agent::Conversation::Task::TabState::kReading}}));
  EXPECT_TRUE(target_tab->HasAgentActivityEffect());

  tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(target_tab->HasAgentActivityEffect(),
            GetParam() == TabStripOrientation::kVertical);

  tab_strip_model()->ActivateTabAt(0);
  EXPECT_TRUE(target_tab->HasAgentActivityEffect());
  ASSERT_TRUE(service->StopTask(kExtensionId, "c1"));
#else
  SetAgentActivityState(active_tab, tabs::AgentActivityState::kViewing);
  EXPECT_EQ(active_tab->HasAgentActivityEffect(),
            GetParam() == TabStripOrientation::kVertical);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  // Active tab in Working keeps kActive z-order and its close button.
  SetAgentActivityState(active_tab, tabs::AgentActivityState::kWorking);
  LayoutTab(active_tab);
  EXPECT_EQ(active_tab->GetProperty(kTabZOrderKey),
            TabCollectionZOrderManager::ZOrderLevel::kActive);
  EXPECT_TRUE(active_tab->close_button_for_testing()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityTest,
                       PaintsVisibleAgentActivityAcrossStandardNarrowAndSplit) {
  const gfx::AnimationTestApi::PrefersReducedMotionResetter reduced_motion_on =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);

  AppendTab();
  AppendTab();
  tab_strip_model()->ActivateTabAt(0);
  WaitForContainerAnimations(unpinned_collection_node());
  ResetTabHoverStates();

  TabView* target_tab = GetTabView(1);
  ASSERT_TRUE(target_tab);
  ExpectAgentActivityPaintsDelta(target_tab,
                                 tabs::AgentActivityState::kWorking);

  // Narrow (`limited_tab_space`) horizontal tab paints visibly while clipping
  // horizontally at the pill seams so glow does not bleed across neighbors.
  if (GetParam() == TabStripOrientation::kHorizontal) {
    constexpr int kNarrowWidth = 34;
    target_tab->SetBounds(0, 0, kNarrowWidth,
                          GetLayoutConstant(LayoutConstant::kTabStripHeight));
    SetAgentActivityState(target_tab, tabs::AgentActivityState::kNone);
    SkBitmap narrow_idle = PaintTab(target_tab);
    SetAgentActivityState(target_tab, tabs::AgentActivityState::kPaused);
    SkBitmap narrow_active = PaintTab(target_tab);
    EXPECT_FALSE(gfx::test::AreBitmapsEqual(narrow_idle, narrow_active));

    const TabStyle* style = target_tab->tab_styling()->tab_style();
    const int extension = style->GetBottomCornerRadius();
    const int separator_overlap = style->GetSeparatorMargins().width() +
                                  style->GetSeparatorSize().width();
    const int seam_left = extension - separator_overlap / 2;
    const int seam_right = kNarrowWidth - seam_left;
    // Pixels outside `[seam_left, seam_right)` must remain fully transparent
    // (zero horizontal glow bleed, and trailing separator hidden).
    int bleed_pixels = 0;
    for (int y = 0; y < narrow_active.height(); ++y) {
      for (int x = 0; x < seam_left; ++x) {
        if (SkColorGetA(narrow_active.getColor(x, y)) != 0u) {
          ++bleed_pixels;
        }
      }
      for (int x = seam_right; x < kNarrowWidth; ++x) {
        if (SkColorGetA(narrow_active.getColor(x, y)) != 0u) {
          ++bleed_pixels;
        }
      }
    }
    EXPECT_EQ(bleed_pixels, 0);
  }

  // Split tabs paint visible agent activity deltas when both active and
  // inactive.
  tab_strip_model()->ActivateTabAt(1);
  tab_strip_model()->AddToNewSplit(
      {2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  WaitForContainerAnimations(unpinned_collection_node());
  for (int active_index : {1, 0}) {
    tab_strip_model()->ActivateTabAt(active_index);
    RunScheduledLayouts();
    for (int index : {1, 2}) {
      TabView* split_tab = GetTabView(index);
      ASSERT_TRUE(split_tab);
      ASSERT_FALSE(split_tab->size().IsEmpty());
      ExpectAgentActivityPaintsDelta(split_tab,
                                     tabs::AgentActivityState::kPaused);
    }
  }

  // Vertical pinned split tabs paint their inner rim over SplitTabView's
  // merged background.
  if (GetParam() == TabStripOrientation::kVertical) {
    AppendPinnedTab();
    AppendPinnedTab();
    tab_strip_model()->ActivateTabAt(0);
    tab_strip_model()->AddToNewSplit(
        {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
    WaitForContainerAnimations(pinned_collection_node());
    TabView* pinned_split_tab = GetTabView(0);
    ASSERT_TRUE(pinned_split_tab);
    ASSERT_FALSE(pinned_split_tab->size().IsEmpty());
    ExpectAgentActivityPaintsDelta(pinned_split_tab,
                                   tabs::AgentActivityState::kWorking);
  }
}

class TabViewAgentActivityNewPinnedPillTest : public TabViewAgentActivityTest {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    std::vector<base::test::FeatureRefAndParams> enabled =
        TabViewAgentActivityTest::GetEnabledFeatures();
    enabled.emplace_back(tabs::kNewHorizontalPinnedTabStyling,
                         base::FieldTrialParams{});
    return enabled;
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         TabViewAgentActivityNewPinnedPillTest,
                         testing::Values(TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityNewPinnedPillTest,
                       PaintsVisibleAgentActivityOnInactivePinnedAndSplitPill) {
  const gfx::AnimationTestApi::PrefersReducedMotionResetter reduced_motion_on =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);

  AppendPinnedTab();
  AppendPinnedTab();
  AppendTab();
  // Activate the unpinned tab so both pinned tabs hit the inactive pinned-pill
  // branch in `TabAgentActivityPainter::BuildPaintParams()`.
  tab_strip_model()->ActivateTabAt(2);
  WaitForContainerAnimations(pinned_collection_node());

  TabView* pinned_tab = GetTabView(0);
  ASSERT_TRUE(pinned_tab);
  ASSERT_FALSE(pinned_tab->size().IsEmpty());
  ExpectAgentActivityPaintsDelta(pinned_tab,
                                 tabs::AgentActivityState::kWorking);

  tab_strip_model()->ActivateTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  tab_strip_model()->ActivateTabAt(2);
  WaitForContainerAnimations(pinned_collection_node());
  for (int index : {0, 1}) {
    TabView* pinned_split_tab = GetTabView(index);
    ASSERT_TRUE(pinned_split_tab);
    ASSERT_FALSE(pinned_split_tab->size().IsEmpty());
    ExpectAgentActivityPaintsDelta(pinned_split_tab,
                                   tabs::AgentActivityState::kPaused);
  }
}

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityTest,
                       LeadingAndFaviconAgentIndicatorLayoutAndPriority) {
  AppendTab();
  WaitForContainerAnimations(unpinned_collection_node());

  TabView* tab = GetTabView(1);
  ASSERT_TRUE(tab);
  AgentTabIndicatorView* agent_indicator = tab->agent_indicator_for_testing();
  TabIcon* icon = tab->GetTabIconForTesting();
  TabTitle* title = tab->title_for_testing();
  AlertIndicatorButton* alert_indicator = tab->alert_indicator_for_testing();
  ASSERT_TRUE(agent_indicator);
  ASSERT_TRUE(icon);
  ASSERT_TRUE(title);
  ASSERT_TRUE(alert_indicator);

  // kLeftOfFavicon: renders leading agent badge to the left of the favicon,
  // shifts favicon and title right, suppresses the tab outline, and coexists
  // with kAudioPlaying.
  tabs::TabData data = tab->data();
  data.title = u"Agent Tab";
  data.should_display_favicon = true;
  data.agent_activity_state = tabs::AgentActivityState::kWorking;
  data.agent_indicator_state = tabs::AgentIndicatorState::kWorking;
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kLeftOfFavicon;
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab->SetDataForTesting(data);
  RunScheduledLayouts();

  EXPECT_TRUE(agent_indicator->GetVisible());
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(tab->HasAgentActivityEffect());
  EXPECT_EQ(tabs::AgentIndicatorState::kNone,
            icon->GetAgentIndicatorStateForTesting());
  EXPECT_LT(agent_indicator->bounds().right(),
            icon->bounds().x() + icon->GetInsets().left());
  EXPECT_LT(icon->bounds().right(), title->bounds().x());

  // kAroundFavicon: hides leading badge, routes badge styling to TabIcon, and
  // keeps the tab outline suppressed.
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kAroundFavicon;
  tab->SetDataForTesting(data);
  RunScheduledLayouts();

  EXPECT_FALSE(agent_indicator->GetVisible());
  EXPECT_TRUE(icon->GetVisible());
  EXPECT_TRUE(alert_indicator->GetVisible());
  EXPECT_FALSE(tab->HasAgentActivityEffect());
  EXPECT_EQ(tabs::AgentIndicatorState::kWorking,
            icon->GetAgentIndicatorStateForTesting());

  // kRightOfTab: neither leading badge, TabIcon badge, nor tab outline is
  // active.
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kRightOfTab;
  tab->SetDataForTesting(data);
  RunScheduledLayouts();

  EXPECT_FALSE(agent_indicator->GetVisible());
  EXPECT_FALSE(tab->HasAgentActivityEffect());
  EXPECT_EQ(tabs::AgentIndicatorState::kNone,
            icon->GetAgentIndicatorStateForTesting());

  // kAroundTab: shows the glowing tab outline while suppressing both leading
  // and favicon badge indicators.
  {
    const gfx::AnimationTestApi::PrefersReducedMotionResetter
        reduced_motion_on =
            gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
    data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kAroundTab;
    tab->SetDataForTesting(data);
    RunScheduledLayouts();

    EXPECT_FALSE(agent_indicator->GetVisible());
    EXPECT_EQ(tabs::AgentIndicatorState::kNone,
              icon->GetAgentIndicatorStateForTesting());
    EXPECT_TRUE(tab->HasAgentActivityEffect());

    // Switching back away from kAroundTab clears the tab outline immediately
    // under reduced motion.
    data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kRightOfTab;
    tab->SetDataForTesting(data);
    RunScheduledLayouts();
    EXPECT_FALSE(tab->HasAgentActivityEffect());
  }

  // Pinned tabs under kLeftOfFavicon: favicon takes priority over leading
  // badge.
  AppendPinnedTab();
  WaitForContainerAnimations(pinned_collection_node());
  TabView* pinned_tab = GetTabView(0);
  ASSERT_TRUE(pinned_tab);
  tabs::TabData pinned_data = pinned_tab->data();
  pinned_data.should_display_favicon = true;
  pinned_data.alert_state = std::nullopt;
  pinned_data.agent_indicator_state =
      tabs::AgentIndicatorState::kNeedsAttention;
  pinned_data.agent_tab_indicator_style =
      tabs::AgentTabIndicatorStyle::kLeftOfFavicon;
  pinned_tab->SetDataForTesting(pinned_data);
  RunScheduledLayouts();

  EXPECT_TRUE(pinned_tab->GetTabIconForTesting()->GetVisible());
  EXPECT_FALSE(pinned_tab->agent_indicator_for_testing()->GetVisible());

  // Toggling `should_display_favicon` off on a pinned tab immediately reveals
  // the leading agent badge without needing an unrelated layout pass.
  pinned_data.should_display_favicon = false;
  pinned_tab->SetDataForTesting(pinned_data);
  RunScheduledLayouts();

  EXPECT_TRUE(pinned_tab->agent_indicator_for_testing()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabViewAgentActivityTest,
                       LeadingAgentIndicatorAvoidsOverlapAtNarrowWidths) {
  AppendTab();
  WaitForContainerAnimations(unpinned_collection_node());

  TabView* tab = GetTabView(1);
  ASSERT_TRUE(tab);
  AgentTabIndicatorView* agent_indicator = tab->agent_indicator_for_testing();
  TabIcon* icon = tab->GetTabIconForTesting();
  AlertIndicatorButton* alert_indicator = tab->alert_indicator_for_testing();
  ASSERT_TRUE(agent_indicator);
  ASSERT_TRUE(icon);
  ASSERT_TRUE(alert_indicator);

  tabs::TabData data = tab->data();
  data.title = u"Agent Tab";
  data.should_display_favicon = true;
  data.agent_activity_state = tabs::AgentActivityState::kPaused;
  data.agent_indicator_state = tabs::AgentIndicatorState::kNeedsAttention;
  data.agent_tab_indicator_style = tabs::AgentTabIndicatorStyle::kLeftOfFavicon;
  data.alert_state = tabs::TabAlert::kAudioPlaying;
  tab->SetDataForTesting(data);
  RunScheduledLayouts();

  if (GetParam() == TabStripOrientation::kHorizontal) {
    // At contents_width 76px (active tab) and 70px (inactive tab with close
    // button), all four icons cannot fit with extra alert padding; the leading
    // agent indicator yields so alert_indicator_ never overlaps the favicon.
    const int insets_width = tab->GetInsets().width();
    const int height = tab->height();

    // Active hovered tab at 76px contents width (close button forced visible):
    // extra_alert_indicator_padding makes all four icons exceed 76px, so
    // agent_indicator_ yields and alert_indicator_ never overlaps the favicon.
    tab_strip_model()->ActivateTabAt(1);
    tab->UpdateHovered(true);
    RunScheduledLayouts();
    tab->SetBounds(0, 0, 76 + insets_width, height);
    LayoutTab(tab);
    EXPECT_FALSE(agent_indicator->GetVisible());
    EXPECT_TRUE(icon->GetVisible());
    EXPECT_TRUE(alert_indicator->GetVisible());
    EXPECT_LE(icon->bounds().right() - icon->GetInsets().right(),
              alert_indicator->bounds().x());

    // Inactive tab at 70px contents width.
    tab->UpdateHovered(false);
    tab_strip_model()->ActivateTabAt(0);
    RunScheduledLayouts();
    tab->SetBounds(0, 0, 70 + insets_width, height);
    LayoutTab(tab);
    EXPECT_FALSE(agent_indicator->GetVisible());
    EXPECT_TRUE(icon->GetVisible());
    EXPECT_TRUE(alert_indicator->GetVisible());
    EXPECT_LE(icon->bounds().right() - icon->GetInsets().right(),
              alert_indicator->bounds().x());
  } else {
    // Vertical tab with close button + audio indicator at 80px contents width:
    // agent_indicator_ yields so icon_ keeps non-empty bounds instead of being
    // evicted by the trailing children.
    tab_strip_model()->ActivateTabAt(1);
    RunScheduledLayouts();
    const int contents_insets_width =
        tab->tab_styling()->GetContentsInsets().width();
    tab->SetBounds(0, 0, 80 + contents_insets_width, tab->height());
    LayoutTab(tab);
    EXPECT_FALSE(agent_indicator->GetVisible());
    EXPECT_TRUE(icon->GetVisible());
    EXPECT_FALSE(icon->bounds().IsEmpty());
  }
}
