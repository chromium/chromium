// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/statistics_recorder.h"
#include "base/notreached.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/collaboration/messaging/messaging_backend_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/common_animation_values.h"
#include "chrome/browser/ui/views/animations/organizer_panel_animations.h"
#include "chrome/browser/ui/views/animations/tab_strip_animations.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_tabs_menu_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tabs/organizer/layout_constants.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_host.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_view.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_tray_view.h"
#include "chrome/browser/ui/views/test/vertical_tabs_interactive_test_mixin.h"
#include "chrome/browser/ui/webui/organizer_panel/organizer_panel.mojom-shared.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager_test_api.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_state.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/collaboration/public/messaging/empty_messaging_backend_service.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/fake_session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "components/tab_groups/tab_group_color.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/hit_test.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/test/ui_controls.h"
#include "ui/compositor/layer.h"
#include "ui/decoration/shadow.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/interaction/view_focus_observer.h"
#include "ui/views/interaction/widget_focus_observer.h"
#include "ui/views/view_decoration.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/non_client_view.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/signin/cross_device_signin_qr_bubble.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_user_settings.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"
#include "ui/events/event.h"
#include "ui/events/event_targeter.h"
#endif  // defined(USE_AURA)

namespace {
constexpr int kBrowserWindowWidth = 1400;
constexpr int kBrowserWindowHeight = 800;

DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kShowAnimationComplete);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kHideAnimationComplete);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kCollapseComplete);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kExpandOnHoverComplete);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebContentsId);

std::vector<base::CallbackListSubscription> SubscribeToAnimations(
    BrowserWindowInterface* browser) {
  std::vector<base::CallbackListSubscription> subscriptions;

  subscriptions.emplace_back(
      BrowserAnimationController::From(browser)->Subscribe(
          OrganizerPanelAnimations::kOrganizerPanel,
          base::BindLambdaForTesting([browser](const BrowserAnimationController*
                                                   controller,
                                               BrowserAnimationUpdate update) {
            if (update == BrowserAnimationUpdate::kEnded) {
              const auto motion = controller->GetCurrentMotion(
                  OrganizerPanelAnimations::kOrganizerPanel);
              auto* const browser_view =
                  BrowserView::GetBrowserViewForBrowser(browser);
              views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
                  OrganizerPanelAnimations::IsShow(motion)
                      ? kShowAnimationComplete
                      : kHideAnimationComplete,
                  browser_view);
            }
          })));

  subscriptions.emplace_back(
      BrowserAnimationController::From(browser)->Subscribe(
          TabStripAnimations::kVerticalTabStrip,
          base::BindLambdaForTesting([browser](const BrowserAnimationController*
                                                   controller,
                                               BrowserAnimationUpdate update) {
            if (update == BrowserAnimationUpdate::kEnded) {
              const auto motion = controller->GetCurrentMotion(
                  TabStripAnimations::kVerticalTabStrip);
              auto* const browser_view =
                  BrowserView::GetBrowserViewForBrowser(browser);
              if (motion == TabStripAnimations::kExpandOnHover) {
                views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
                    kExpandOnHoverComplete, browser_view);
              }
              if (motion != TabStripAnimations::kExpand) {
                views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
                    kCollapseComplete, browser_view);
              }
            }
          })));

  return subscriptions;
}

std::string GetOpenTabCountJs() {
  return content::JsReplace(
      "el => "
      "Array.from(el.shadowRoot.querySelectorAll('organizer-list-section'))"
      ".find(s => s.delegate?.getId() === $1)?.items.length ?? -1",
      std::to_underlying(organizer_panel::mojom::SectionId::kOpenTabs));
}

}  // namespace

class OrganizerPanelUiTest : public InteractiveBrowserTest {
 public:
  OrganizerPanelUiTest() {
    scoped_feature_list_.InitAndEnableFeature(organizer_panel::kOrganizerPanel);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    InteractiveBrowserTest::SetUpOnMainThread();

    browser()->GetProfile()->GetPrefs()->SetBoolean(
        prefs::kTabSearchPinnedToTabstrip, true);

    // Resize the window to be wide enough to accommodate a wide vertical tab
    // strip and the toolbar.
    browser()->GetWindow()->SetBounds(
        gfx::Rect(0, 0, kBrowserWindowWidth, kBrowserWindowHeight));

    animation_subscriptions_ = SubscribeToAnimations(browser());
  }

  void TearDownOnMainThread() override {
    animation_subscriptions_.clear();
    expand_on_hover_lock_.reset();
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  GURL GetTestUrl(std::string_view host,
                  std::string_view path = "/title1.html") const {
    return embedded_test_server()->GetURL(host, path);
  }

  [[nodiscard]] bool NavigateCurrentTab(BrowserWindowInterface* target_browser,
                                        const GURL& url) {
    return ui_test_utils::NavigateToURL(target_browser, url);
  }

  [[nodiscard]] bool AddNavigatedForegroundTab(
      BrowserWindowInterface* target_browser,
      const GURL& url) {
    return ui_test_utils::NavigateToURLWithDisposition(
               target_browser, url,
               ui::mojom::WindowOpenDisposition::kNewForegroundTab,
               ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP) != nullptr;
  }

  static int SectionIndex(organizer_panel::mojom::SectionId section_id,
                          bool is_incognito = false) {
    using organizer_panel::mojom::SectionId;
    switch (section_id) {
      case SectionId::kOpenTabs:
        return 1;
      case SectionId::kRecentlyClosed:
        CHECK(!is_incognito);
        return 2;
      case SectionId::kTabGroups:
        return is_incognito ? 2 : 3;
      case SectionId::kCrossDeviceTabs:
        CHECK(!is_incognito);
        return 4;
    }
    NOTREACHED();
  }

  static DeepQuery SectionQuery(organizer_panel::mojom::SectionId section_id,
                                bool is_incognito = false) {
    return {"organizer-panel-app", "organizer-list",
            base::StringPrintf("organizer-list-section:nth-of-type(%d)",
                               SectionIndex(section_id, is_incognito))};
  }

  static DeepQuery SectionItemQuery(
      organizer_panel::mojom::SectionId section_id,
      const std::string& item_selector,
      bool is_incognito = false) {
    return SectionQuery(section_id, is_incognito) + item_selector;
  }

  static DeepQuery FirstSectionItemQuery(
      organizer_panel::mojom::SectionId section_id,
      bool is_incognito = false) {
    return SectionItemQuery(section_id,
                            "organizer-list-section-item[data-index='0']",
                            is_incognito);
  }

  auto WaitForSectionItems(organizer_panel::mojom::SectionId section_id,
                           size_t expected_visible_count,
                           bool is_incognito = false) {
    auto steps = Steps(WaitForJsResultAt(
        kWebContentsId, SectionQuery(section_id, is_incognito),
        content::JsReplace(
            "el => el.delegate?.getId() === $1 && "
            "el.shadowRoot.querySelectorAll("
            "'organizer-list-section-item[data-index]').length === $2",
            std::to_underlying(section_id),
            static_cast<int>(expected_visible_count)),
        true));
    AddDescriptionPrefix(steps, "WaitForSectionItems()");
    return steps;
  }

  auto RevealWebUiElement(const DeepQuery& query) {
    auto steps =
        Steps(WaitForJsResultAt(kWebContentsId, query,
                                "el => { const rect = "
                                "el.getBoundingClientRect(); "
                                "return rect.width > 0 && rect.height > 0; }",
                                true),
              ScrollIntoView(kWebContentsId, query),
              WaitForElementVisible(kWebContentsId, query));
    AddDescriptionPrefix(steps, "RevealWebUiElement()");
    return steps;
  }

  auto ClickWebUiElement(const DeepQuery& query) {
    auto steps =
        Steps(RevealWebUiElement(query), ClickElement(kWebContentsId, query));
    AddDescriptionPrefix(steps, "ClickWebUiElement()");
    return steps;
  }

  auto RightClickWebUiElement(const DeepQuery& query) {
    auto steps =
        Steps(RevealWebUiElement(query), MoveMouseTo(kWebContentsId, query),
              ClickMouse(ui_controls::RIGHT));
    AddDescriptionPrefix(steps, "RightClickWebUiElement()");
    return steps;
  }

  auto HoverAndClickActionButton(const DeepQuery& item_query) {
    const DeepQuery action_button_query = item_query + "#actionButton";
    auto steps = Steps(
        RevealWebUiElement(item_query), MoveMouseTo(kWebContentsId, item_query),
        WaitForJsResultAt(kWebContentsId, action_button_query,
                          "el => el.getBoundingClientRect().width > 0 && "
                          "getComputedStyle(el).pointerEvents === 'auto'",
                          true),
        MoveMouseTo(kWebContentsId, action_button_query), ClickMouse());
    AddDescriptionPrefix(steps, "HoverAndClickActionButton()");
    return steps;
  }

  auto CheckActiveTabUrl(BrowserWindowInterface* target_browser,
                         const GURL& expected_url) {
    return CheckResult(
        [target_browser]() {
          return target_browser->GetTabStripModel()
              ->GetActiveWebContents()
              ->GetLastCommittedURL();
        },
        expected_url,
        base::StringPrintf("CheckActiveTabUrl(%s)",
                           expected_url.spec().c_str()));
  }

  auto CheckTabCount(int expected_count) {
    return CheckResult(
        [this]() { return browser()->GetTabStripModel()->count(); },
        expected_count,
        base::StringPrintf("CheckTabCount(%d)", expected_count));
  }

  auto CheckTabGroupCount(size_t expected_count) {
    return CheckResult(
        [this]() {
          return browser()
              ->GetTabStripModel()
              ->group_model()
              ->ListTabGroups()
              .size();
        },
        expected_count,
        base::StringPrintf("CheckTabGroupCount(%zu)", expected_count));
  }

  auto SetVerticalTabsEnabled(bool vertical_tabs_enabled,
                              bool expand_on_hover_enabled = true) {
    auto steps =
        Steps(Do([this, vertical_tabs_enabled, expand_on_hover_enabled]() {
                auto* const controller =
                    tabs::VerticalTabStripStateController::From(browser());
                controller->SetVerticalTabsEnabled(vertical_tabs_enabled);
                controller->SetExpandOnHoverEnabled(expand_on_hover_enabled);
                animation_subscriptions_ = SubscribeToAnimations(browser());
                RunScheduledLayouts();
              }),
              WaitForShow(vertical_tabs_enabled
                              ? kVerticalTabStripTopContainerElementId
                              : kTabSearchButtonElementId));
    AddDescriptionPrefix(steps, "SetVerticalTabsEnabled()");
    return steps;
  }

  auto CollapseTabStrip() {
    auto steps = Steps(PressButton(kVerticalTabStripCollapseButtonElementId),
                       WaitForEvent(kBrowserViewElementId, kCollapseComplete),
                       Do([this]() { RunScheduledLayouts(); }));
    AddDescriptionPrefix(steps, "CollapseTabStrip()");
    return steps;
  }

  auto WaitForExpandOnHover() {
    auto steps =
        Steps(WaitForEvent(kBrowserViewElementId, kExpandOnHoverComplete),
              CheckView(
                  kTabStripRegionElementId,
                  [this](VerticalTabStripRegionView* region) {
                    const bool is_eoh = region->is_expanded_on_hover();
                    if (!expand_on_hover_lock_) {
                      expand_on_hover_lock_ = region->GetExpandOnHoverLock(
                          ExpandOnHoverLockType::kKeepExpanded);
                    }
                    return is_eoh;
                  },
                  true)
                  .SetDescription("Check and lock expand-on-hover."),
              Do([this]() { RunScheduledLayouts(); }));
    AddDescriptionPrefix(steps, "WaitForExpandOnHover()");
    return steps;
  }

  auto ExpandOnHover() {
    auto steps = Steps(WithView(kTabStripRegionElementId,
                                [this](VerticalTabStripRegionView* region) {
                                  expand_on_hover_lock_ =
                                      region->GetExpandOnHoverLock(
                                          ExpandOnHoverLockType::kKeepExpanded);
                                }),
                       WaitForExpandOnHover());
    AddDescriptionPrefix(steps, "ExpandOnHover()");
    return steps;
  }

  auto WaitForPanelOpen() {
    auto steps = Steps(
        InParallel(RunSubsequence(WaitForEvent(kBrowserViewElementId,
                                               kShowAnimationComplete)),
                   RunSubsequence(WaitForShow(kOrganizerPanelElementId))));
    AddDescriptionPrefix(steps, "WaitForPanelOpen()");
    return steps;
  }

  auto OpenOrganizerPanel() {
    auto steps =
        Steps(EnsureNotPresent(kOrganizerPanelElementId),
              PressButton(kTabSearchButtonElementId), WaitForPanelOpen());
    AddDescriptionPrefix(steps, "OpenOrganizerPanel()");
    return steps;
  }

  auto WaitForPanelClose() {
    auto steps = Steps(
        InParallel(RunSubsequence(WaitForEvent(kBrowserViewElementId,
                                               kHideAnimationComplete)),
                   RunSubsequence(WaitForHide(kOrganizerPanelElementId))));
    AddDescriptionPrefix(steps, "WaitForPanelClose()");
    return steps;
  }

  auto WaitForPanelLoad() {
    auto steps =
        Steps(UninstrumentWebContents(kWebContentsId,
                                      /*fail_if_not_instrumented=*/false),
              WaitForShow(OrganizerPanelView::kWebViewElementId),
              CheckView(OrganizerPanelView::kWebViewElementId,
                        [](views::View* view) {
                          return view->size() == view->parent()->size();
                        })
                  .SetDescription("WebView fills parent view."),
              InstrumentNonTabWebView(kWebContentsId,
                                      OrganizerPanelView::kWebViewElementId),
              WaitForWebContentsReady(kWebContentsId,
                                      GURL(chrome::kChromeUIOrganizerPanelURL)),
              WaitForWebContentsPainted(kWebContentsId));
    AddDescriptionPrefix(steps, "WaitForPanelLoad()");
    return steps;
  }

  auto CloseOrganizerPanel() {
    auto steps =
        Steps(EnsurePresent(kOrganizerPanelElementId),
              PressButton(kTabSearchButtonElementId), WaitForPanelClose());
    AddDescriptionPrefix(steps, "CloseOrganizerPanel()");
    return steps;
  }

  auto ClickFirstOpenTabItem() {
    const DeepQuery kFirstOpenTabItemQuery{
        "organizer-panel-app",
        "organizer-list",
        "organizer-list-section",
        "organizer-list-section-item",
    };
    auto steps =
        Steps(WaitForElementVisible(kWebContentsId, kFirstOpenTabItemQuery),
              ClickElement(kWebContentsId, kFirstOpenTabItemQuery));
    AddDescriptionPrefix(steps, "ClickFirstOpenTabItem()");
    return steps;
  }

  static void MergeChildProcessHistograms() {
    content::FetchHistogramsFromChildProcesses();
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  }

  auto ResizeVerticalTabsRegionToWidth(int width) {
    return Do([this, width]() {
      auto* vt_region_view =
          browser_view()->vertical_tab_strip_region_view_for_testing();
      vt_region_view->OnResize(width - vt_region_view->width(), true);
      RunScheduledLayouts();
    });
  }

  auto CheckControllerState(bool visible) {
    return CheckResult(
               [this]() {
                 return organizer_panel_controller()->IsOrganizerPanelVisible();
               },
               visible)
        .SetDescription("CheckControllerState");
  }

  auto CheckCurrentAnimation(BrowserAnimationMotion expected_motion) {
    return CheckResult(
        [this]() {
          return BrowserAnimationController::From(browser())->GetCurrentMotion(
              OrganizerPanelAnimations::kOrganizerPanel);
        },
        expected_motion, "CheckCurrentAnimation()");
  }

  auto CheckPanelVisuals(int expected_width, bool should_have_rounded_corners) {
    auto steps = Steps(
        CheckView(
            kOrganizerPanelElementId,
            [](OrganizerPanelView* panel_view) { return panel_view->width(); },
            expected_width)
            .SetDescription("Panel has expected width."),
        CheckView(
            kOrganizerPanelElementId,
            [](OrganizerPanelView* panel_view) { return panel_view->height(); },
            testing::Gt(0))
            .SetDescription("Panel has nonzero height."),
        CheckView(
            kOrganizerPanelElementId,
            [](OrganizerPanelView* panel_view) {
              const auto radii = panel_view->layer()->rounded_corner_radii();
              // Leading corners may be rounded to accommodate the window
              // itself, so only count the trailing corners.
              return radii.upper_right() > 0.0f || radii.lower_right() > 0.0f;
            },
            should_have_rounded_corners)
            .SetDescription("Panel has expected corners."));
    AddDescriptionPrefix(steps, "CheckPanelVisuals");
    return steps;
  }

  auto ExpectPanelLocation(OrganizerPanelLocation location) {
    return CheckResult(
        [this]() {
          return OrganizerPanelController::From(browser())
              ->GetCurrentOrganizerPanelLocation();
        },
        location, "ExpectPanelLocation()");
  }

  void VerifyPreloadedOpenReloadsAndRecordsTimeToShow(
      content::Visibility expected_preloaded_visibility) {
    RunTestSequence(SetVerticalTabsEnabled(false));

    WebUIContentsPreloadManagerTestAPI preload_api;
    preload_api.PreloadUrl(browser()->GetProfile(),
                           GURL(chrome::kChromeUIOrganizerPanelURL));
    content::WebContents* preloaded = preload_api.GetPreloadedWebContents();
    ASSERT_TRUE(preloaded);
    ASSERT_TRUE(content::WaitForLoadStop(preloaded));

    auto* preload_state = WebUIContentsPreloadState::FromWebContents(preloaded);
    ASSERT_TRUE(preload_state);
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return preload_state->ready_to_show; }));
    EXPECT_EQ(expected_preloaded_visibility, preloaded->GetVisibility());

    AddBlankTabAndShow(browser());

    const DeepQuery kListQuery{"organizer-panel-app", "organizer-list"};
    base::HistogramTester histogram_tester;
    base::StatisticsRecorder::HistogramWaiter waiter(
        "Tabs.Organizer.TimeToShow.PreloadedWebContents");
    RunTestSequence(OpenOrganizerPanel(), WaitForPanelLoad());
    waiter.Wait();
    RunTestSequence(
        CheckJsResultAt(kWebContentsId, kListQuery, GetOpenTabCountJs(), 2));
    histogram_tester.ExpectTotalCount("Tabs.Organizer.TimeToShow", 1);
    histogram_tester.ExpectTotalCount(
        "Tabs.Organizer.TimeToShow.PreloadedWebContents", 1);
  }

  OrganizerPanelController* organizer_panel_controller() {
    return OrganizerPanelController::From(browser());
  }

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  gfx::AnimationTestApi::RenderModeResetter rich_animation_lock_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  std::vector<base::CallbackListSubscription> animation_subscriptions_;
  std::unique_ptr<ExpandOnHoverLock> expand_on_hover_lock_;
};

// Horizontal tab strip state with tray.

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, OpenClosePanelHorizontalTabs) {
  RunTestSequence(
      SetVerticalTabsEnabled(false), CheckControllerState(false),
      OpenOrganizerPanel(), CheckControllerState(true),
      ExpectPanelLocation(OrganizerPanelLocation::kOrganizerTray),
      CheckPanelVisuals(organizer_panel::kOrganizerPanelDefaultWidth,
                        /*should_have_rounded_corners=*/true),
      WaitForPanelLoad(), CloseOrganizerPanel(), CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       TopAreaNotWindowCaptionInHorizontalTabs) {
  RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
      CheckView(
          kOrganizerPanelElementId,
          [this](views::View* panel) {
            auto* const browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            gfx::Point point_in_ncv =
                panel->GetBoundsInScreen().origin() + gfx::Vector2d(10, 10);
            views::View::ConvertPointFromScreen(
                browser_view->GetWidget()->non_client_view(), &point_in_ncv);
            return browser_view->GetWidget()
                       ->non_client_view()
                       ->NonClientHitTest(point_in_ncv) == HTCLIENT;
          }),
      CloseOrganizerPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       OpenClosePanelHorizontalTabsUsingAccelerator) {
  ui::Accelerator tab_search_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_TAB_SEARCH, &tab_search_accelerator));

  RunTestSequence(
      SetVerticalTabsEnabled(false),
      SendAccelerator(kBrowserViewElementId, tab_search_accelerator),
      WaitForPanelOpen(),
      SendAccelerator(kBrowserViewElementId, tab_search_accelerator),
      WaitForPanelClose());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayCloseOnClickOutside) {
  RunTestSequence(SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
                  // Click on the Omnibox (outside the panel).
                  MoveMouseTo(kOmniboxElementId), ClickMouse(),
                  // This should close the tray.
                  WaitForPanelClose(), CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayGrabsFocusOnOpen) {
  RunTestSequence(SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
                  CheckViewProperty(OrganizerPanelView::kWebViewElementId,
                                    &views::View::HasFocus, true));
}

// This test checks that the organizer panel closes when focus is switched to
// another UI element like the web contents.
IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayClosesOnFocusLost) {
  RunTestSequence(SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
                  // Focus the web contents.
                  FocusElement(ContentsWebView::kContentsWebViewElementId),
                  WaitForPanelClose(), CheckControllerState(false));
}

// Switching tabs while the browser window is inactive must not make the tray
// lose focus and close when the window is activated again.
IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       TrayStaysOpenAfterTabSwitchWhileInactive) {
  RunTestSequence(
      SetVerticalTabsEnabled(false), Do([this]() {
        BrowserWindowInterface* const other_browser =
            CreateBrowser(browser()->GetProfile());
        ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(other_browser));
        ASSERT_FALSE(browser_view()->GetWidget()->IsActive());
        // Switching tabs while inactive defers focus restoration to the next
        // activation.
        ASSERT_TRUE(AddTabAtIndex(0, GURL(url::kAboutBlankURL),
                                  ui::PAGE_TRANSITION_LINK));
        organizer_panel_controller()->SetOrganizerVisible(true,
                                                          /*immediate=*/true);
      }),
      // The tray requests focus once its WebUI loads, which activates the
      // window. The tray must keep focus and stay open.
      WaitForPanelLoad(), Do([this]() {
        ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
      }),
      CheckControllerState(true),
      CheckViewProperty(OrganizerPanelView::kWebViewElementId,
                        &views::View::HasFocus, true));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       CloseButtonNavigationAndActionInWebUI) {
  const DeepQuery kAppQuery{"organizer-panel-app"};
  const DeepQuery kCloseButtonQuery{"organizer-panel-app", "#closeButton"};

  RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      // Initially, search field should be focused in WebUI.
      CheckJsResultAt(kWebContentsId, kAppQuery,
                      "el => el.$.searchField.isSearchFocused()", true),
      // Focus the close button in WebUI.
      ExecuteJsAt(kWebContentsId, kCloseButtonQuery, "el => el.focus()"),
      CheckJsResultAt(kWebContentsId, kAppQuery,
                      "el => el.shadowRoot.activeElement.id === 'closeButton'",
                      true),
      // Click close button in WebUI -> closes the organizer panel.
      ClickElement(kWebContentsId, kCloseButtonQuery), WaitForPanelClose(),
      CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayRestoresFocusOnClose) {
  RunTestSequence(SetVerticalTabsEnabled(false),
                  // Focus the web contents.
                  FocusElement(ContentsWebView::kContentsWebViewElementId),
                  CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                                    &views::View::HasFocus, true),
                  OpenOrganizerPanel(),
                  CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                                    &views::View::HasFocus, false),
                  CloseOrganizerPanel(),
                  CheckViewProperty(ContentsWebView::kContentsWebViewElementId,
                                    &views::View::HasFocus, true));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayDoesNotCloseOnClickInside) {
  RunTestSequence(SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
                  MoveMouseTo(kOrganizerPanelElementId), ClickMouse(),
                  // Ensure controller doesn't think it's collapsing.
                  CheckControllerState(true),
                  CheckCurrentAnimation(BrowserAnimationMotion()),
                  EnsurePresent(OrganizerTrayView::kTrayElementId));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, TrayClosesOnEscPressed) {
  RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
      SendAccelerator(kBrowserViewElementId,
                      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForPanelClose(), CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       RecordsTimeToShowOnDemandAndReshow) {
  const DeepQuery kListQuery{"organizer-panel-app", "organizer-list"};
  WebUIContentsPreloadManagerTestAPI preload_api;
  base::HistogramTester histogram_tester;

  {
    base::StatisticsRecorder::HistogramWaiter waiter(
        "Tabs.Organizer.TimeToShow");
    RunTestSequence(
        SetVerticalTabsEnabled(false),
        Do([&]() { preload_api.SetPreloadedContents(nullptr); }),
        OpenOrganizerPanel(), WaitForPanelLoad(),
        CheckJsResultAt(kWebContentsId, kListQuery, GetOpenTabCountJs(), 1));
    waiter.Wait();
  }
  histogram_tester.ExpectTotalCount("Tabs.Organizer.TimeToShow", 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.TimeToShow.PreloadedWebContents", 0);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.TimeToShow.ReshowingWebContents", 0);
  EXPECT_EQ(
      1, histogram_tester.GetTotalCountForPrefix("Tabs.Organizer.TimeToShow."));

  {
    base::StatisticsRecorder::HistogramWaiter waiter(
        "Tabs.Organizer.TimeToShow.ReshowingWebContents");
    RunTestSequence(CloseOrganizerPanel(),
                    Do([this]() { AddBlankTabAndShow(browser()); }),
                    OpenOrganizerPanel());
    waiter.Wait();
    RunTestSequence(
        CheckJsResultAt(kWebContentsId, kListQuery, GetOpenTabCountJs(), 2));
  }
  histogram_tester.ExpectTotalCount("Tabs.Organizer.TimeToShow", 2);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.TimeToShow.ReshowingWebContents", 1);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, RecordsTimeToShowPreloaded) {
  VerifyPreloadedOpenReloadsAndRecordsTimeToShow(content::Visibility::HIDDEN);
}

class OrganizerPanelPreloadNoHideUiTest : public OrganizerPanelUiTest {
 public:
  OrganizerPanelPreloadNoHideUiTest() {
    hide_when_ready_disabled_feature_list_.InitWithFeatures(
        {features::kPreloadTopChromeWebUI},
        {features::kPreloadTopChromeWebUIHideWhenReady});
  }

 private:
  base::test::ScopedFeatureList hide_when_ready_disabled_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OrganizerPanelPreloadNoHideUiTest,
                       RecordsTimeToShowPreloaded) {
  VerifyPreloadedOpenReloadsAndRecordsTimeToShow(content::Visibility::VISIBLE);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       PreloadedOpenExcludesPreloadIdleFromTimeToAction) {
  RunTestSequence(SetVerticalTabsEnabled(false));

  WebUIContentsPreloadManagerTestAPI preload_api;
  preload_api.PreloadUrl(browser()->GetProfile(),
                         GURL(chrome::kChromeUIOrganizerPanelURL));
  content::WebContents* preloaded = preload_api.GetPreloadedWebContents();
  ASSERT_TRUE(preloaded);
  ASSERT_TRUE(content::WaitForLoadStop(preloaded));

  auto* preload_state = WebUIContentsPreloadState::FromWebContents(preloaded);
  ASSERT_TRUE(preload_state);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return preload_state->ready_to_show; }));
  EXPECT_EQ(content::Visibility::HIDDEN, preloaded->GetVisibility());
  EXPECT_EQ(std::nullopt, organizer_panel_controller()->GetDisplayedDuration());

  base::HistogramTester histogram_tester;
  std::optional<base::ElapsedTimer> after_open_trigger;
  RunTestSequence(
      Do([&]() { after_open_trigger.emplace(); }), OpenOrganizerPanel(),
      CheckResult(
          [this]() { return organizer_panel_controller()->web_contents(); },
          preloaded),
      WaitForPanelLoad(), ClickFirstOpenTabItem(), WaitForPanelClose(),
      CheckControllerState(false));

  MergeChildProcessHistograms();
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction", OrganizerPanelCloseAction::kSwitchToTab, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfSwitchTabInUnfilteredList", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.WebUI.TimeToSwitchTabInUnfilteredList", 1);
  EXPECT_LE(histogram_tester.GetTotalSum(
                "Tabs.Organizer.WebUI.TimeToSwitchTabInUnfilteredList"),
            after_open_trigger->Elapsed().InMilliseconds());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       ColdOpenCapturesFullLoadTimeInTimeToAction) {
  WebUIContentsPreloadManagerTestAPI preload_api;
  base::HistogramTester histogram_tester;
  std::optional<base::ElapsedTimer> after_open_trigger;
  RunTestSequence(
      SetVerticalTabsEnabled(false),
      Do([&]() { preload_api.SetPreloadedContents(nullptr); }),
      CheckResult(
          [this]() { return organizer_panel_controller()->web_contents(); },
          nullptr),
      Do([&]() { after_open_trigger.emplace(); }), OpenOrganizerPanel(),
      WaitForPanelLoad(), ClickFirstOpenTabItem(), WaitForPanelClose(),
      CheckControllerState(false));

  MergeChildProcessHistograms();
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction", OrganizerPanelCloseAction::kSwitchToTab, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfSwitchTabInUnfilteredList", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.WebUI.TimeToSwitchTabInUnfilteredList", 1);
  const int64_t time_to_action_ms = histogram_tester.GetTotalSum(
      "Tabs.Organizer.WebUI.TimeToSwitchTabInUnfilteredList");
  histogram_tester.ExpectTotalCount("Tabs.Organizer.WebUI.LoadCompletedTime",
                                    1);
  const int64_t load_completed_ms =
      histogram_tester.GetTotalSum("Tabs.Organizer.WebUI.LoadCompletedTime");
  EXPECT_GE(time_to_action_ms, load_completed_ms);
  EXPECT_LE(time_to_action_ms, after_open_trigger->Elapsed().InMilliseconds());
}

// Vertical tab strip with tray or embedded organizer panel.

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, OpenClosePanelVerticalTabs) {
  const DeepQuery kAppQuery{"organizer-panel-app"};
  RunTestSequence(
      SetVerticalTabsEnabled(true), CheckControllerState(false),
      OpenOrganizerPanel(), CheckControllerState(true),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(tabs::VerticalTabStripStateController::From(browser())
                            ->GetUncollapsedWidth(),
                        /*should_have_rounded_corners=*/false),
      WaitForPanelLoad(),
      CheckJsResultAt(
          kWebContentsId, kAppQuery,
          "el => el.shadowRoot.querySelector('#closeButton') === null", true),
      CloseOrganizerPanel(), CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       OpenClosePanelVerticalTabsUsingAccelerator) {
  ui::Accelerator tab_search_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_TAB_SEARCH, &tab_search_accelerator));

  RunTestSequence(
      SetVerticalTabsEnabled(true),
      SendAccelerator(kBrowserViewElementId, tab_search_accelerator),
      WaitForPanelOpen(),
      SendAccelerator(kBrowserViewElementId, tab_search_accelerator),
      WaitForPanelClose());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       PanelClosesOnEscInVerticalTabsWhenFocused) {
  RunTestSequence(
      SetVerticalTabsEnabled(true), OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckViewProperty(OrganizerPanelView::kWebViewElementId,
                        &views::View::HasFocus, true),
      SendAccelerator(kBrowserViewElementId,
                      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForPanelClose(), CheckControllerState(false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       PanelDoesNotCloseOnEscInVerticalTabsWhenUnfocused) {
  RunTestSequence(
      SetVerticalTabsEnabled(true), OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      FocusElement(ContentsWebView::kContentsWebViewElementId),
      CheckViewProperty(OrganizerPanelView::kWebViewElementId,
                        &views::View::HasFocus, false),
      SendAccelerator(kBrowserViewElementId,
                      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)),
      CheckControllerState(true), EnsurePresent(kOrganizerPanelElementId));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       MatchesVerticalTabsWidthWhenLargerThanMinWidth) {
  constexpr int kVerticalTabsRegionWidth =
      organizer_panel::kOrganizerPanelMinWidth + 100;
  RunTestSequence(
      SetVerticalTabsEnabled(true),
      ResizeVerticalTabsRegionToWidth(kVerticalTabsRegionWidth),
      OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(kVerticalTabsRegionWidth,
                        /*should_have_rounded_corners=*/false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       MatchesVerticalTabsWidthAtMinAllowedEmbedWidth) {
  constexpr int kVerticalTabsRegionWidth =
      organizer_panel::kOrganizerPanelMinWidth -
      organizer_panel::kOrganizerPanelMinOverlap + 1;
  RunTestSequence(
      SetVerticalTabsEnabled(true),
      ResizeVerticalTabsRegionToWidth(kVerticalTabsRegionWidth),
      OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(kVerticalTabsRegionWidth,
                        /*should_have_rounded_corners=*/false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       AppearsInTrayWhenVerticalTabsBelowMinAllowedEmbedWidth) {
  constexpr int kVerticalTabsRegionWidth =
      organizer_panel::kOrganizerPanelMinWidth -
      organizer_panel::kOrganizerPanelMinOverlap;
  RunTestSequence(SetVerticalTabsEnabled(true),
                  ResizeVerticalTabsRegionToWidth(kVerticalTabsRegionWidth),
                  OpenOrganizerPanel(),
                  ExpectPanelLocation(OrganizerPanelLocation::kOrganizerTray),
                  CheckPanelVisuals(organizer_panel::kOrganizerPanelMinWidth,
                                    /*should_have_rounded_corners=*/true));
}

IN_PROC_BROWSER_TEST_F(
    OrganizerPanelUiTest,
    AppearsInTrayWhenVerticalTabsCollapsedAndNotExpandOnHover) {
  const DeepQuery kAppQuery{"organizer-panel-app"};
  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/false),
      CollapseTabStrip(), OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kOrganizerTray),
      CheckPanelVisuals(organizer_panel::kOrganizerPanelMinWidth,
                        /*should_have_rounded_corners=*/true),
      WaitForPanelLoad(),
      CheckJsResultAt(
          kWebContentsId, kAppQuery,
          "el => el.shadowRoot.querySelector('#closeButton') !== null", true),
      CloseOrganizerPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       PanelAreaNotWindowCaptionInVerticalTabsTray) {
  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/false),
      CollapseTabStrip(), OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kOrganizerTray),
      CheckView(
          kOrganizerPanelElementId,
          [this](views::View* panel) {
            auto* const browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            gfx::Point point_in_ncv = panel->GetBoundsInScreen().bottom_left() +
                                      gfx::Vector2d(50, -50);
            views::View::ConvertPointFromScreen(
                browser_view->GetWidget()->non_client_view(), &point_in_ncv);
            return browser_view->GetWidget()
                       ->non_client_view()
                       ->NonClientHitTest(point_in_ncv) == HTCLIENT;
          }),
      CloseOrganizerPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       DragRegionInVerticalTabsTargetsFrame) {
  const DeepQuery kDragRegionQuery{"organizer-panel-app", "#dragRegion"};
  const DeepQuery kSearchFieldQuery{"organizer-panel-app", "#searchField"};

  gfx::Point drag_point_in_screen;
  gfx::Point search_point_in_screen;
  content::WebContents* panel_contents = nullptr;

  RunTestSequence(
      SetVerticalTabsEnabled(true), OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      WaitForPanelLoad(),
      WaitForElementVisible(kWebContentsId, kDragRegionQuery),
      WaitForElementVisible(kWebContentsId, kSearchFieldQuery),
      WithElement(
          kWebContentsId,
          [&](ui::TrackedElement* el) {
            auto* const contents = el->AsA<TrackedElementWebContents>();
            ASSERT_TRUE(contents);
            panel_contents = contents->owner()->web_contents();
            const gfx::Rect drag_bounds =
                contents->owner()->GetElementBoundsInScreen(kDragRegionQuery);
            const gfx::Rect search_bounds =
                contents->owner()->GetElementBoundsInScreen(kSearchFieldQuery);
            ASSERT_FALSE(drag_bounds.IsEmpty());
            ASSERT_FALSE(search_bounds.IsEmpty());
            drag_point_in_screen = drag_bounds.CenterPoint();
            search_point_in_screen = search_bounds.CenterPoint();
          }),
      PollUntil(
          [this, &drag_point_in_screen]() {
            auto* const ncv = browser_view()->GetWidget()->non_client_view();
            gfx::Point point_in_ncv = drag_point_in_screen;
            views::View::ConvertPointFromScreen(ncv, &point_in_ncv);
            return ncv->NonClientHitTest(point_in_ncv) == HTCAPTION;
          },
          "WaitForDragRegionCaptionHitTest"));

  ASSERT_TRUE(panel_contents);
  auto* const widget = browser_view()->GetWidget();
  auto* const ncv = widget->non_client_view();
  auto* const root_view = widget->GetRootView();
  gfx::NativeView panel_native_view = panel_contents->GetContentNativeView();
  ASSERT_TRUE(panel_native_view);

  gfx::Point drag_point_in_root_view = drag_point_in_screen;
  views::View::ConvertPointFromScreen(root_view, &drag_point_in_root_view);
  EXPECT_FALSE(browser_view()->ShouldDescendIntoChildForEventHandling(
      panel_native_view, drag_point_in_root_view));

  gfx::Point search_point_in_ncv = search_point_in_screen;
  views::View::ConvertPointFromScreen(ncv, &search_point_in_ncv);
  EXPECT_EQ(ncv->NonClientHitTest(search_point_in_ncv), HTCLIENT);

  gfx::Point search_point_in_root_view = search_point_in_screen;
  views::View::ConvertPointFromScreen(root_view, &search_point_in_root_view);
  EXPECT_TRUE(browser_view()->ShouldDescendIntoChildForEventHandling(
      panel_native_view, search_point_in_root_view));

#if defined(USE_AURA)
  aura::Window* const browser_window = widget->GetNativeView();
  aura::Window* const root_window = browser_window->GetRootWindow();
  ASSERT_TRUE(root_window);
  ui::EventTargeter* const targeter =
      root_window->GetHost()->dispatcher()->GetDefaultEventTargeter();
  ASSERT_TRUE(targeter);

  gfx::Point drag_point_in_root_window = drag_point_in_root_view;
  aura::Window::ConvertPointToTarget(browser_window, root_window,
                                     &drag_point_in_root_window);
  ui::MouseEvent drag_press(ui::EventType::kMousePressed,
                            drag_point_in_root_view, drag_point_in_root_window,
                            base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                            ui::EF_LEFT_MOUSE_BUTTON);
  EXPECT_EQ(targeter->FindTargetForEvent(browser_window, &drag_press),
            browser_window);

  gfx::Point search_point_in_root_window = search_point_in_root_view;
  aura::Window::ConvertPointToTarget(browser_window, root_window,
                                     &search_point_in_root_window);
  ui::MouseEvent search_press(
      ui::EventType::kMousePressed, search_point_in_root_view,
      search_point_in_root_window, base::TimeTicks::Now(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  auto* const search_target = static_cast<aura::Window*>(
      targeter->FindTargetForEvent(browser_window, &search_press));
  EXPECT_TRUE(panel_native_view->Contains(search_target));
#endif  // defined(USE_AURA)
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       TriggersExpandOnHoverWhenOpenedViaAccelerator) {
  ui::Accelerator tab_search_accelerator;
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
      IDC_TAB_SEARCH, &tab_search_accelerator));

  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/true),
      CollapseTabStrip(),
      SendAccelerator(kBrowserViewElementId, tab_search_accelerator),
      WaitForExpandOnHover(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(tabs::kVerticalTabStripDefaultUncollapsedWidth, false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       AppearsInTabStripWhenVerticalTabsExpandOnHover) {
  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/true),
      MoveMouseTo(kOmniboxElementId), CollapseTabStrip(), ExpandOnHover(),
      OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(tabs::kVerticalTabStripDefaultUncollapsedWidth, false));
}

IN_PROC_BROWSER_TEST_F(
    OrganizerPanelUiTest,
    TabSearchButtonVisibleInExpandOnHoverWhenPreviouslyWider) {
  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/true),
      ResizeVerticalTabsRegionToWidth(
          tabs::kVerticalTabStripDefaultUncollapsedWidth + 100),
      MoveMouseTo(kOmniboxElementId), CollapseTabStrip(), ExpandOnHover(),
      WaitForShow(kTabSearchButtonElementId),
      CheckView(kTabSearchButtonElementId,
                [this](views::View* button) {
                  auto* const top_container =
                      BrowserElementsViews::From(browser())->GetView(
                          kVerticalTabStripTopContainerElementId);
                  return top_container->GetBoundsInScreen().Contains(
                      button->GetBoundsInScreen());
                }),
      OpenOrganizerPanel(),
      ExpectPanelLocation(OrganizerPanelLocation::kVerticalTabStrip),
      CheckPanelVisuals(tabs::kVerticalTabStripDefaultUncollapsedWidth, false));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, EmbeddedPanelPaneFocusRotation) {
  const DeepQuery kAppQuery{"organizer-panel-app"};
  ui::Accelerator next_pane;
  ui::Accelerator prev_pane;
  ASSERT_TRUE(browser_view()->GetAccelerator(IDC_FOCUS_NEXT_PANE, &next_pane));
  ASSERT_TRUE(
      browser_view()->GetAccelerator(IDC_FOCUS_PREVIOUS_PANE, &prev_pane));

  RunTestSequence(
      ObserveState(views::test::kCurrentFocusedViewId,
                   browser_view()->GetWidget()),
      SetVerticalTabsEnabled(true), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      // Rotating to the next pane from `collapse_button_` exits
      // `VerticalTabStripRegionView` to the web contents, and rotating back to
      // the previous pane returns to #searchField.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kTabSearchButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kVerticalTabStripCollapseButtonElementId),
      SendAccelerator(kBrowserViewElementId, next_pane),
      WaitForState(views::test::kCurrentFocusedViewId,
                   ContentsWebView::kContentsWebViewElementId),
      SendAccelerator(kBrowserViewElementId, prev_pane),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      // Even if #list held focus before rotating panes, returning to the
      // vertical tab strip pane resets WebUI focus back to #searchField.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.shadowRoot.activeElement === el.$.list && "
                        "!el.$.searchField.isSearchFocused()",
                        true),
      SendAccelerator(kBrowserViewElementId, next_pane),
      WaitForState(views::test::kCurrentFocusedViewId,
                   ContentsWebView::kContentsWebViewElementId),
      SendAccelerator(kBrowserViewElementId, prev_pane),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      // Escape still closes the panel after entering via pane rotation.
      SendAccelerator(kBrowserViewElementId,
                      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForPanelClose());
}

class OrganizerPanelAnimationUiTest : public OrganizerPanelUiTest {
 public:
  OrganizerPanelAnimationUiTest() = default;
  ~OrganizerPanelAnimationUiTest() override = default;

  void SetUpOnMainThread() override {
    OrganizerPanelUiTest::SetUpOnMainThread();

    container_ = base::MakeRefCounted<gfx::AnimationContainer>();
    BrowserAnimationController::From(browser())
        ->SetAnimationContainerForTesting(
            OrganizerPanelAnimations::kOrganizerPanel, container_.get());
    animation_test_api_ =
        std::make_unique<gfx::AnimationContainerTestApi>(container_.get());
  }

  void TearDownOnMainThread() override {
    animation_test_api_.reset();
    container_.reset();
    OrganizerPanelUiTest::TearDownOnMainThread();
  }

  auto AdvanceAnimationByFraction(double fraction) {
    return Do([this, fraction]() {
      // Recreate the test API after an animation starts because
      // `AnimationContainer::Start()` restarts the wall-clock runner timer.
      animation_test_api_ =
          std::make_unique<gfx::AnimationContainerTestApi>(container_.get());
      const base::TimeDelta duration =
          BrowserAnimationController::From(browser())->GetMotionDuration(
              OrganizerPanelAnimations::kOrganizerPanel);
      animation_test_api_->IncrementTime(duration * fraction);
    });
  }

 protected:
  scoped_refptr<gfx::AnimationContainer> container_;
  std::unique_ptr<gfx::AnimationContainerTestApi> animation_test_api_;
};

IN_PROC_BROWSER_TEST_F(OrganizerPanelAnimationUiTest,
                       PanelSlidesAcrossVerticalTabStrip) {
  gfx::Rect original_tab_strip_bounds;
  gfx::Rect region_bounds;
  gfx::Rect tab_strip_bounds;
  gfx::Rect organizer_panel_bounds;

  RunTestSequence(
      SetVerticalTabsEnabled(true),
      WithElement(kTabStripElementId,
                  [&](ui::TrackedElement* el) {
                    original_tab_strip_bounds = el->GetScreenBounds();
                  }),
      PressButton(kTabSearchButtonElementId), Do([this]() {
        animation_test_api_->IncrementTime(
            base::Milliseconds(browser_animations::kShortExpandShowMs / 2));
      }),
      WaitForShow(kOrganizerPanelElementId),
      WithElement(kTabStripRegionElementId,
                  [&](ui::TrackedElement* el) {
                    region_bounds = el->GetScreenBounds();
                  }),
      WithElement(kTabStripElementId,
                  [&](ui::TrackedElement* el) {
                    tab_strip_bounds = el->GetScreenBounds();
                  }),
      WithElement(kOrganizerPanelElementId,
                  [&](ui::TrackedElement* el) {
                    organizer_panel_bounds = el->GetScreenBounds();
                  }),
      Check([&]() { return !region_bounds.IsEmpty(); },
            "Region bounds not empty."),
      Check([&]() { return !tab_strip_bounds.IsEmpty(); },
            "Tab strip bounds not empty."),
      Check([&]() { return !organizer_panel_bounds.IsEmpty(); },
            "Organizer panel bounds not empty."),
      Check([&]() { return original_tab_strip_bounds == tab_strip_bounds; },
            "Tab strip bounds don't change."),
      Check(
          [&]() {
            return organizer_panel_bounds.width() == region_bounds.width();
          },
          "Organizer and region have same width."),
      Check([&]() { return tab_strip_bounds.width() == region_bounds.width(); },
            "Tab strip and region have same width."),
      Check([&]() { return organizer_panel_bounds.x() < region_bounds.x(); },
            "Organizer panel is clipped on the left."));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelAnimationUiTest,
                       EmbeddedPanelFocusTrappingAndAnimation) {
  const DeepQuery kAppQuery{"organizer-panel-app"};
  ui::Accelerator prev_pane;
  ASSERT_TRUE(
      browser_view()->GetAccelerator(IDC_FOCUS_PREVIOUS_PANE, &prev_pane));
  std::unique_ptr<views::BubbleDialogDelegate> anchored_bubble;
  std::unique_ptr<views::Widget> anchored_bubble_widget;

  RunTestSequence(
      ObserveState(views::test::kCurrentFocusedViewId,
                   browser_view()->GetWidget()),
      SetVerticalTabsEnabled(true), PressButton(kTabSearchButtonElementId),
      AdvanceAnimationByFraction(0.5), WaitForShow(kOrganizerPanelElementId),
      WaitForPanelLoad(),
      // During the open animation (0 < show_percent < 1), `content_area_view_`
      // and `NewTabButton` remain visible, and even an anchored dialog inside
      // `content_area_view_` is skipped by Tab / Shift+Tab focus traversal.
      EnsurePresent(kNewTabButtonElementId),
      WithView(kNewTabButtonElementId,
               [&anchored_bubble,
                &anchored_bubble_widget](views::View* new_tab_button) {
                 anchored_bubble =
                     std::make_unique<views::BubbleDialogDelegate>(
                         new_tab_button, views::BubbleBorder::LEFT_CENTER);
                 anchored_bubble->set_close_on_deactivate(false);
                 anchored_bubble->SetContentsView(
                     std::make_unique<views::LabelButton>(
                         views::Button::PressedCallback(), u"Test"));
                 anchored_bubble_widget =
                     views::BubbleDialogDelegate::CreateBubble(
                         anchored_bubble.get());
                 anchored_bubble_widget->ShowInactive();
               }),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      // Shift+Tab from #searchField visits close button -> collapse button ->
      // wraps to the last #list control without entering the anchored dialog
      // or overwriting focus back to #searchField.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kTabSearchButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kVerticalTabStripCollapseButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.shadowRoot.activeElement === el.$.list && "
                        "!el.$.searchField.isSearchFocused()",
                        true),
      // Forward Tab from that last #list control wraps back through collapse
      // button -> close button -> #searchField, also skipping
      // `content_area_view_` and the anchored dialog.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kVerticalTabStripCollapseButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kTabSearchButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB),
      WaitForState(views::test::kCurrentFocusedViewId,
                   OrganizerPanelView::kWebViewElementId),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      Do([&anchored_bubble_widget, &anchored_bubble]() {
        if (anchored_bubble_widget) {
          anchored_bubble_widget->CloseNow();
          anchored_bubble_widget.reset();
        }
        anchored_bubble.reset();
      }),
      // Finish opening, then start closing so the panel is mid-hide animation.
      AdvanceAnimationByFraction(0.5), WaitForPanelOpen(),
      PressButton(kTabSearchButtonElementId), AdvanceAnimationByFraction(0.5),
      EnsurePresent(kOrganizerPanelElementId),
      // Focus stops being trapped as soon as `SetOrganizerVisible(false)`
      // starts closing, even while the panel view is still visible
      // mid-animation.
      FocusElement(kVerticalTabStripCollapseButtonElementId),
      WaitForState(views::test::kCurrentFocusedViewId,
                   kVerticalTabStripCollapseButtonElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_TAB, ui::EF_SHIFT_DOWN),
      PollUntil(
          [this]() {
            auto* const focused_view =
                browser_view()->GetFocusManager()->GetFocusedView();
            return focused_view &&
                   !browser_view()
                        ->vertical_tab_strip_region_view_for_testing()
                        ->Contains(focused_view);
          },
          "Focus escapes vertical tab strip once panel starts closing."),
      // Finish the hide animation and verify normal vertical tab strip focus
      // behavior returns (rotating into the pane focuses the active tab).
      AdvanceAnimationByFraction(1.0), WaitForPanelClose(),
      FocusElement(ContentsWebView::kContentsWebViewElementId),
      WaitForState(views::test::kCurrentFocusedViewId,
                   ContentsWebView::kContentsWebViewElementId),
      SendAccelerator(kBrowserViewElementId, prev_pane),
      PollUntil(
          [this]() {
            return browser_view()
                       ->vertical_tab_strip_region_view_for_testing()
                       ->GetFocusedTabIndex() == 0;
          },
          "Rotating into the pane focuses active tab after panel closes."));
}

class OrganizerPanelPixelTest : public OrganizerPanelUiTest {
 public:
  OrganizerPanelPixelTest() = default;
  ~OrganizerPanelPixelTest() override = default;

  // Screenshots segments of the panel top and bottom to ensure visual
  // consistency. Remember to add any tests which use this to the file
  // `pixel_tests.filter`.
  auto ScreenshotPanel() {
    constexpr std::string kBaselineCL = "8477611";
    auto steps = Steps(
        WaitForPanelLoad(),
        SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                                "Screenshot not supported on all platforms."),
        Screenshot(kBrowserViewElementId, "panel_top", kBaselineCL,
                   [this]() {
                     auto rect = GetPanelRectInBrowser();
                     rect.set_height(1);
                     rect.Outset(gfx::Outsets::TLBR(16, 8, 8, 8));
                     return rect;
                   }),
        Screenshot(kBrowserViewElementId, "panel_bottom", kBaselineCL,
                   [this]() {
                     auto rect = GetPanelRectInBrowser();
                     rect.set_y(rect.bottom() - 1);
                     rect.set_height(1);
                     rect.Outset(gfx::Outsets::TLBR(8, 8, 16, 8));
                     return rect;
                   }),
        SetOnIncompatibleAction(OnIncompatibleAction::kFailTest,
                                "Restoring default state."));

    AddDescriptionPrefix(steps, "MaybeScreenshotPanel()");
    return steps;
  }

 private:
  gfx::Rect GetPanelRectInBrowser() const {
    auto* const elements = BrowserElementsViews::From(browser());
    auto* const browser_view = elements->GetView(kBrowserViewElementId);
    auto* const panel_view = elements->GetView(kOrganizerPanelElementId);
    return views::View::ConvertRectToTarget(panel_view, browser_view,
                                            panel_view->GetLocalBounds());
  }
};

IN_PROC_BROWSER_TEST_F(OrganizerPanelPixelTest, HorizontalTabs) {
  RunTestSequence(SetVerticalTabsEnabled(false), OpenOrganizerPanel(),
                  ScreenshotPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelPixelTest, VerticalTabsEmbedded) {
  RunTestSequence(SetVerticalTabsEnabled(true), OpenOrganizerPanel(),
                  ScreenshotPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelPixelTest, VerticalTabsWithTray) {
  constexpr int kVerticalTabsRegionWidth =
      organizer_panel::kOrganizerPanelMinWidth -
      organizer_panel::kOrganizerPanelMinOverlap;
  RunTestSequence(SetVerticalTabsEnabled(true),
                  ResizeVerticalTabsRegionToWidth(kVerticalTabsRegionWidth),
                  OpenOrganizerPanel(), ScreenshotPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelPixelTest, VerticalTabsCollapsedWithTray) {
  RunTestSequence(
      SetVerticalTabsEnabled(true, /*expand_on_hover_enabled=*/false),
      OpenOrganizerPanel(), ScreenshotPanel());
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, CloseOpenTabAndSplitTabInWebUi) {
  const GURL active_url = GetTestUrl("active.example");
  ASSERT_TRUE(NavigateCurrentTab(browser(), active_url));
  ASSERT_TRUE(
      AddNavigatedForegroundTab(browser(), GetTestUrl("single.example")));
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  base::HistogramTester histogram_tester;
  const DeepQuery kFirstOpenTabQuery =
      FirstSectionItemQuery(organizer_panel::mojom::SectionId::kOpenTabs);

  // Start with one inactive single tab so it is deterministically first.
  ASSERT_TRUE(RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 2),
      HoverAndClickActionButton(kFirstOpenTabQuery),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 1),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kRecentlyClosed,
                          1),
      CheckControllerState(true), CheckTabCount(1),
      CheckActiveTabUrl(browser(), active_url), CloseOrganizerPanel()));

  MergeChildProcessHistograms();
  histogram_tester.ExpectUniqueSample("Tabs.Organizer.CloseAction",
                                      OrganizerPanelCloseAction::kClosedTab, 1);
  histogram_tester.ExpectUniqueSample("Tabs.Organizer.NumTabsClosedPerInstance",
                                      1, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfCloseTabInUnfilteredList", 0, 1);

  // Add a split pair so Open Tabs has only the active tab and the split item.
  ASSERT_TRUE(
      AddNavigatedForegroundTab(browser(), GetTestUrl("split-left.example")));
  ASSERT_TRUE(
      AddNavigatedForegroundTab(browser(), GetTestUrl("split-right.example")));
  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_EQ(3, browser()->GetTabStripModel()->count());

  ASSERT_TRUE(RunTestSequence(
      OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 2),
      HoverAndClickActionButton(kFirstOpenTabQuery),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 1),
      CheckControllerState(true), CheckTabCount(1),
      CheckActiveTabUrl(browser(), active_url), CloseOrganizerPanel()));

  MergeChildProcessHistograms();
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kClosedTab, 2);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     2, 1);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest, RestoreRecentlyClosedTabInWebUi) {
  const GURL closed_url = GetTestUrl("restored.example");
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("home.example")));
  ASSERT_TRUE(AddNavigatedForegroundTab(browser(), closed_url));
  browser()->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);

  sessions::TabRestoreService* const tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(tab_restore_service);

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(RunTestSequence(
      PollUntil(
          [tab_restore_service]() {
            return !tab_restore_service->entries().empty();
          },
          "WaitForTabRestoreEntry"),
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kRecentlyClosed,
                          1),
      ClickWebUiElement(FirstSectionItemQuery(
          organizer_panel::mojom::SectionId::kRecentlyClosed)),
      WaitForPanelClose(), CheckControllerState(false), CheckTabCount(2),
      CheckActiveTabUrl(browser(), closed_url)));

  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenRecentlyClosed, 1);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       MultiWindowSwitchToTabActivatesTargetWindow) {
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("window1.example")));

  BrowserWindowInterface* const second_browser =
      CreateBrowser(browser()->GetProfile());
  base::ScopedClosureRunner close_second_browser(base::BindLambdaForTesting(
      [&]() { CloseBrowserSynchronously(second_browser); }));
  second_browser->GetWindow()->SetBounds(
      gfx::Rect(40, 40, kBrowserWindowWidth, kBrowserWindowHeight));
  const GURL window2_inactive_url = GetTestUrl("window2-target.example");
  ASSERT_TRUE(
      NavigateCurrentTab(second_browser, GetTestUrl("window2-active.example")));
  ASSERT_TRUE(AddNavigatedForegroundTab(second_browser, window2_inactive_url));
  second_browser->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  const DeepQuery kTargetItemQuery =
      FirstSectionItemQuery(organizer_panel::mojom::SectionId::kOpenTabs);

  RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus),
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 3),
      CheckJsResultAt(
          kWebContentsId, kTargetItemQuery,
          content::JsReplace("el => el.item?.data?.tab?.url?.includes($1)",
                             window2_inactive_url.GetHost()),
          true),
      ClickWebUiElement(kTargetItemQuery), WaitForPanelClose(),
      WaitForState(
          views::test::kCurrentWidgetFocus,
          BrowserView::GetBrowserViewForBrowser(second_browser)->GetWidget()),
      CheckActiveTabUrl(second_browser, window2_inactive_url),
      CheckResult([this]() { return browser_view()->GetWidget()->IsActive(); },
                  false, "Original browser window is inactive."));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       IncognitoModeHidesRecentlyClosedAndIsolatesRegularData) {
  const GURL regular_open_url = GetTestUrl("regular-open.example");
  ASSERT_TRUE(NavigateCurrentTab(browser(), regular_open_url));
  ASSERT_TRUE(AddNavigatedForegroundTab(browser(),
                                        GetTestUrl("regular-closed.example")));
  browser()->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);

  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  std::vector<base::CallbackListSubscription> incognito_subscriptions =
      SubscribeToAnimations(incognito_browser);
  base::ScopedClosureRunner cleanup_incognito(base::BindLambdaForTesting([&]() {
    incognito_subscriptions.clear();
    CloseBrowserSynchronously(incognito_browser);
  }));
  incognito_browser->GetWindow()->SetBounds(
      gfx::Rect(40, 40, kBrowserWindowWidth, kBrowserWindowHeight));
  ASSERT_TRUE(NavigateCurrentTab(incognito_browser,
                                 GetTestUrl("incognito-only.example")));
  ASSERT_TRUE(AddNavigatedForegroundTab(incognito_browser,
                                        GetTestUrl("incognito-group.example")));
  incognito_browser->GetTabStripModel()->AddToNewGroup({1});
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(incognito_browser));

  const DeepQuery kListQuery{"organizer-panel-app", "organizer-list"};
  const DeepQuery kIncognitoOpenTabsQuery = SectionQuery(
      organizer_panel::mojom::SectionId::kOpenTabs, /*is_incognito=*/true);

  RunTestSequenceInContext(
      BrowserElements::From(incognito_browser)->GetContext(),
      OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForJsResultAt(
          kWebContentsId, kListQuery,
          content::JsReplace(
              "el => { "
              "const ids = el.getVisibleSections().map("
              "s => s.delegate?.getId()); "
              "return ids.length === 2 && ids[0] === $1 && ids[1] === $2; }",
              std::to_underlying(organizer_panel::mojom::SectionId::kOpenTabs),
              std::to_underlying(
                  organizer_panel::mojom::SectionId::kTabGroups)),
          true),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 2,
                          /*is_incognito=*/true),
      CheckJsResultAt(
          kWebContentsId, kIncognitoOpenTabsQuery,
          content::JsReplace(
              "el => el.items.every(i => i.data?.tab?.url?.includes($1)) && "
              "!el.items.some(i => i.data?.tab?.url?.includes($2))",
              "incognito", regular_open_url.GetHost()),
          true),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 1,
                          /*is_incognito=*/true));
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       SearchFilterAndKeyboardNavigationOpensTab) {
  const GURL target_url = GetTestUrl("zebra.example");
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("first.example")));
  ASSERT_TRUE(
      AddNavigatedForegroundTab(browser(), GetTestUrl("second.example")));
  ASSERT_TRUE(AddNavigatedForegroundTab(browser(), target_url));
  ASSERT_TRUE(
      AddNavigatedForegroundTab(browser(), GetTestUrl("third.example")));
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  base::HistogramTester histogram_tester;
  const DeepQuery kAppQuery{"organizer-panel-app"};
  const DeepQuery kListQuery{"organizer-panel-app", "organizer-list"};
  const DeepQuery kOpenTabsHeaderQuery =
      SectionItemQuery(organizer_panel::mojom::SectionId::kOpenTabs, "#header");
  const DeepQuery kFilteredItemQuery =
      FirstSectionItemQuery(organizer_panel::mojom::SectionId::kOpenTabs);

  ASSERT_TRUE(RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.isSearchFocused()", true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_Z),
      WaitForJsResultAt(kWebContentsId, kAppQuery,
                        "el => el.$.searchField.getValue()", "z"),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 1),
      WaitForJsResultAt(kWebContentsId, kListQuery,
                        "el => el.getVisibleSections().length === 1", true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN),
      WaitForJsResultAt(kWebContentsId, kOpenTabsHeaderQuery,
                        "el => el.matches(':focus-within')", true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN),
      WaitForJsResultAt(kWebContentsId, kFilteredItemQuery,
                        "el => el.matches(':focus-within')", true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN), WaitForPanelClose(),
      CheckControllerState(false), CheckActiveTabUrl(browser(), target_url)));

  MergeChildProcessHistograms();
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction", OrganizerPanelCloseAction::kSwitchToTab, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfSwitchTabInFilteredList", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.WebUI.TimeToSwitchTabInFilteredList", 1);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelUiTest,
                       SectionOptionsMenuEscAndStatePersistence) {
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("tab0.example")));
  for (int i = 1; i <= 5; ++i) {
    ASSERT_TRUE(AddNavigatedForegroundTab(
        browser(), GetTestUrl(base::StringPrintf("tab%d.example", i))));
  }
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  const DeepQuery kOpenTabsHeaderMenuButton =
      SectionQuery(organizer_panel::mojom::SectionId::kOpenTabs) + "#header" +
      "#menuButton";
  const DeepQuery kOpenTabsHeaderMenu =
      SectionQuery(organizer_panel::mojom::SectionId::kOpenTabs) + "#header" +
      "#menu";
  const DeepQuery kOpenTabsShowAllButton =
      SectionQuery(organizer_panel::mojom::SectionId::kOpenTabs) + "#header" +
      "#showAllButton";

  RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 3),
      ClickWebUiElement(kOpenTabsHeaderMenuButton),
      WaitForJsResultAt(kWebContentsId, kOpenTabsHeaderMenu, "el => el.open",
                        true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE),
      WaitForJsResultAt(kWebContentsId, kOpenTabsHeaderMenu, "el => el.open",
                        false),
      CheckControllerState(true), EnsurePresent(kOrganizerPanelElementId),
      ClickWebUiElement(kOpenTabsHeaderMenuButton),
      WaitForJsResultAt(kWebContentsId, kOpenTabsHeaderMenu, "el => el.open",
                        true),
      ClickWebUiElement(kOpenTabsShowAllButton),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 6),
      CloseOrganizerPanel(), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kOpenTabs, 6));
}

class OrganizerPanelTabGroupsUiTest : public OrganizerPanelUiTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    OrganizerPanelUiTest::SetUpBrowserContextKeyedServices(context);
    collaboration::messaging::MessagingBackendServiceFactory::GetInstance()
        ->SetTestingFactory(
            context,
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<
                      collaboration::messaging::EmptyMessagingBackendService>();
                }));
  }

  void SetUpOnMainThread() override {
    OrganizerPanelUiTest::SetUpOnMainThread();
    ASSERT_TRUE(
        tab_groups::WaitForTabGroupSyncServiceInitialized(sync_service()));
  }

  tab_groups::TabGroupSyncService* sync_service() {
    return tab_groups::TabGroupSyncServiceFactory::GetForProfile(
        browser()->GetProfile());
  }

  base::Uuid AddSavedGroup(const std::u16string& title, const GURL& url) {
    base::Uuid group_guid = base::Uuid::GenerateRandomV4();
    tab_groups::SavedTabGroupTab tab(url, u"Saved Tab", group_guid,
                                     /*position=*/0);
    tab_groups::SavedTabGroup group(title, tab_groups::TabGroupColorId::kBlue,
                                    {tab}, /*position=*/std::nullopt,
                                    group_guid);
    sync_service()->AddGroup(group);
    return group_guid;
  }

  auto CheckGroupOpenedLocally(const base::Uuid& saved_guid) {
    return CheckResult(
        [this, saved_guid]() {
          const std::optional<tab_groups::SavedTabGroup> group =
              sync_service()->GetGroup(saved_guid);
          return group.has_value() && group->local_group_id().has_value();
        },
        true, "Saved tab group is opened locally.");
  }
};

IN_PROC_BROWSER_TEST_F(OrganizerPanelTabGroupsUiTest,
                       TabGroupsWebUiOpenAndCreateGroup) {
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("base.example")));
  const base::Uuid saved_guid =
      AddSavedGroup(u"Launch Group", GetTestUrl("saved-group.example"));
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  base::HistogramTester histogram_tester;
  const DeepQuery kFirstGroupQuery =
      FirstSectionItemQuery(organizer_panel::mojom::SectionId::kTabGroups);
  const DeepQuery kCreateGroupQuery =
      SectionItemQuery(organizer_panel::mojom::SectionId::kTabGroups,
                       "organizer-list-section-item:not([data-index])");
  views::Widget* editor_bubble_widget = nullptr;

  ASSERT_TRUE(RunTestSequence(
      ObserveState(views::test::kCurrentWidgetFocus),
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 1),
      WaitForElementVisible(kWebContentsId, kCreateGroupQuery),
      ClickWebUiElement(kFirstGroupQuery), WaitForPanelClose(),
      CheckGroupOpenedLocally(saved_guid), CheckTabGroupCount(1u),
      OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 1),
      ClickWebUiElement(kCreateGroupQuery), WaitForPanelClose(),
      WaitForShow(kTabGroupEditorBubbleId), CheckControllerState(false),
      WithView(kTabGroupEditorBubbleId,
               [&editor_bubble_widget](views::View* bubble) {
                 editor_bubble_widget = bubble->GetWidget();
               }),
      WaitForState(views::test::kCurrentWidgetFocus,
                   std::ref(editor_bubble_widget)),
      CheckTabGroupCount(2u)));

  MergeChildProcessHistograms();
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kOpenTabGroup,
                                     1);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kCreateTabGroup,
                                     1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfOpenTabGroupInUnfilteredList", 0, 1);
}

IN_PROC_BROWSER_TEST_F(OrganizerPanelTabGroupsUiTest,
                       TabGroupsWebUiContextMenuInteractions) {
  auto* const dialog_controller =
      tab_groups::DeletionDialogController::From(browser());
  ASSERT_TRUE(dialog_controller);
  dialog_controller->SetPrefsPreventShowingDialogForTesting(true);
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("base.example")));
  const base::Uuid saved_guid =
      AddSavedGroup(u"Menu Group", GetTestUrl("menu-group.example"));
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  base::HistogramTester histogram_tester;
  const DeepQuery kFirstGroupQuery =
      FirstSectionItemQuery(organizer_panel::mojom::SectionId::kTabGroups);

  // Action button click opens context menu without EventObserver closing tray,
  // and Escape dismisses only the context menu.
  ASSERT_TRUE(RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 1),
      HoverAndClickActionButton(kFirstGroupQuery),
      InAnyContext(WaitForShow(tab_groups::STGTabsMenuModel::kOpenGroup)),
      CheckControllerState(true), EnsurePresent(kOrganizerPanelElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE),
      InAnyContext(WaitForHide(tab_groups::STGTabsMenuModel::kOpenGroup)),
      CheckControllerState(true), EnsurePresent(kOrganizerPanelElementId),
      // Right-click opens context menu and selecting Open closes panel.
      RightClickWebUiElement(kFirstGroupQuery),
      InAnyContext(WaitForShow(tab_groups::STGTabsMenuModel::kOpenGroup)),
      InSameContext(SelectMenuItem(tab_groups::STGTabsMenuModel::kOpenGroup)),
      WaitForPanelClose(), CheckGroupOpenedLocally(saved_guid),
      // Re-open and delete via context menu, verifying panel remains open.
      OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 1),
      HoverAndClickActionButton(kFirstGroupQuery),
      InAnyContext(
          WaitForShow(tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem)),
      InSameContext(
          SelectMenuItem(tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem)),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kTabGroups, 0),
      CheckControllerState(true), EnsurePresent(kOrganizerPanelElementId),
      CheckResult(
          [this, &saved_guid]() {
            return sync_service()->GetGroup(saved_guid).has_value();
          },
          false, "Saved tab group is deleted.")));

  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenTabGroupMenu, 1);
}

class OrganizerPanelForeignTabsUiTest : public OrganizerPanelUiTest {
 public:
  OrganizerPanelForeignTabsUiTest() {
    foreign_tabs_feature_list_.InitWithFeatures(
        {
            organizer_panel::kOrganizerPanelForeignTabs,
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
            switches::kCrossDeviceSigninFromDesktop,
            switches::kCrossDeviceSigninFromDesktopFollowup,
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
        },
        {});
  }

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    OrganizerPanelUiTest::SetUpBrowserContextKeyedServices(context);
    SessionSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<sync_sessions::FakeSessionSyncService>();
            }));
    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::FakeDeviceInfoSyncService>();
            }));
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
  }

  sync_sessions::FakeSessionSyncService* session_sync_service() {
    return static_cast<sync_sessions::FakeSessionSyncService*>(
        SessionSyncServiceFactory::GetInstance()->GetForProfile(
            browser()->GetProfile()));
  }

  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetInstance()->GetForProfile(
            browser()->GetProfile()));
  }

 private:
  base::test::ScopedFeatureList foreign_tabs_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OrganizerPanelForeignTabsUiTest,
                       OpenForeignTabFromWebUi) {
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("local.example")));
  const GURL foreign_url = GetTestUrl("remote-device.example");
  auto* const open_tabs = session_sync_service()->GetOpenTabsUIDelegate();
  sync_sessions::SyncedSession* const session =
      open_tabs->AddForeignSession("session_laptop", base::Time::Now());
  session->SetSessionName("MacBook Pro");
  sessions::SessionTab* const session_tab =
      open_tabs->AddTabToForeignSession("session_laptop", foreign_url);
  session_tab->timestamp = base::Time::Now();
  session_tab->navigations[0].set_title(u"Remote Laptop Tab");

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kCrossDeviceTabs,
                          1),
      ClickWebUiElement(FirstSectionItemQuery(
          organizer_panel::mojom::SectionId::kCrossDeviceTabs)),
      WaitForPanelClose(), CheckControllerState(false), CheckTabCount(2),
      CheckActiveTabUrl(browser(), foreign_url)));

  MergeChildProcessHistograms();
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenCrossDeviceTab, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.WebUI.IndexOfOpenCrossDeviceTabInUnfilteredList", 0, 1);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(OrganizerPanelForeignTabsUiTest,
                       ClickCrossDeviceSignInPromoOpensQrBubble) {
  ASSERT_TRUE(NavigateCurrentTab(browser(), GetTestUrl("local.example")));
  signin::IdentityManager* const identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakePrimaryAccountAvailable(identity_manager, "user@example.com",
                                      signin::ConsentLevel::kSignin);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, /*is_type_on=*/true);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  base::HistogramTester histogram_tester;
  const DeepQuery kPromoItemQuery =
      SectionItemQuery(organizer_panel::mojom::SectionId::kCrossDeviceTabs,
                       "organizer-list-section-item:not([data-index])");

  ASSERT_TRUE(RunTestSequence(
      SetVerticalTabsEnabled(false), OpenOrganizerPanel(), WaitForPanelLoad(),
      WaitForSectionItems(organizer_panel::mojom::SectionId::kCrossDeviceTabs,
                          0),
      ClickWebUiElement(kPromoItemQuery), WaitForPanelClose(),
      InAnyContext(WaitForShow(kCrossDeviceSigninQrBubbleWebViewElementId)),
      CheckControllerState(false),
      CheckResult(
          [this]() {
            return IsCrossDeviceSigninPromoBubbleOpen(browser()->GetProfile());
          },
          true, "Cross-device sign-in promo bubble is open.")));

  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenCrossDevicePromo, 1);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
