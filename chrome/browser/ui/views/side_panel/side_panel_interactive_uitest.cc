// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/side_panel.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/bookmark_sub_menu_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/side_panel_animations.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel_animation_content_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel_resize_area.h"
#include "chrome/browser/ui/views/side_panel/side_panel_zoom_helper.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/interaction/interaction_test_util_browser.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/interaction/tracked_element_webcontents.h"
#include "chrome/test/interaction/webcontents_interaction_test_util.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/reading_list/core/reading_list_entry.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/layout/animating_layout_manager_test_util.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "url/gurl.h"

class SidePanelInteractiveTest : public InteractiveBrowserTest {
 public:
  SidePanelInteractiveTest() = default;
  ~SidePanelInteractiveTest() override = default;

  void SetUp() override {
    set_open_about_blank_on_browser_launch(true);
    InteractiveBrowserTest::SetUp();
  }

  // Helper to register and show a lightweight side panel
  // that includes a ready indicator for synchronization.
  auto RegisterAndShowBasicSidePanel(
      ui::ElementIdentifier ready_indicator_id,
      SidePanelType panel_type = SidePanelType::kContent) {
    return Steps(
        ActivateSurface(kBrowserViewElementId),
        Do([&, ready_indicator_id, panel_type]() {
          auto* registry =
              SidePanelRegistry::From(browser()->GetActiveTabInterface());
          registry->Deregister(
              SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome));
          registry->Register(std::make_unique<SidePanelEntry>(
              panel_type,
              SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome),
              base::BindRepeating(
                  [](ui::ElementIdentifier indicator_id, SidePanelEntryScope&) {
                    auto content_view = std::make_unique<views::View>();
                    content_view->SetLayoutManager(
                        std::make_unique<views::FillLayout>());
                    auto label =
                        std::make_unique<views::Label>(u"Side Panel Ready");
                    label->SetProperty(views::kElementIdentifierKey,
                                       indicator_id);
                    content_view->AddChildView(std::move(label));
                    return content_view;
                  },
                  ready_indicator_id),
              /*default_content_width_callback=*/base::NullCallback()));
          SidePanelUI::From(browser())->Show(
              SidePanelEntry::Id::kCustomizeChrome);
        }),
        WaitForShow(kSidePanelElementId),
        // Wait for the indicator to show.
        WaitForShow(ready_indicator_id));
  }

  auto CheckResizeHandleFocusRingVisible(bool visible) {
    return CheckView(kSidePanelResizeAreaElementId,
                     [visible](views::SidePanelResizeArea* resize_area) {
                       auto* handle = resize_area->resize_handle_for_testing();
                       auto* ring = views::FocusRing::Get(handle);
                       return (ring && ring->ShouldPaintForTesting()) ==
                              visible;
                     });
  }

  auto SimulateMouseHoverOnResizeArea(bool hover) {
    return WithView(kSidePanelResizeAreaElementId,
                    [hover](views::SidePanelResizeArea* view) {
                      ui::EventType type = hover ? ui::EventType::kMouseEntered
                                                 : ui::EventType::kMouseExited;
                      ui::MouseEvent event(type, gfx::Point(), gfx::Point(),
                                           base::TimeTicks(), 0, 0);
                      if (hover) {
                        view->OnMouseEntered(event);
                      } else {
                        view->OnMouseExited(event);
                      }
                    });
  }
};

// This test is specifically to guard against this regression
// (crbug.com/40900604).
IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest, SidePanelNotShownOnPwa) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTabElementId);
  GURL second_tab_url("https://test.com");
  auto* const side_panel_ui = SidePanelUI::From(browser());

  RunTestSequence(
      // Add a second tab to the tab strip
      AddInstrumentedTab(kSecondTabElementId, second_tab_url),
      CheckResult(
          ([&]() { return browser()->GetTabStripModel()->active_index(); }), 1),
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      CheckResult(([&]() {
                    return browser()
                        ->GetTabStripModel()
                        ->GetActiveWebContents()
                        ->GetLastCommittedURL();
                  }),
                  second_tab_url),
      Do(([&]() {
        auto* registry =
            SidePanelRegistry::From(browser()->GetActiveTabInterface());
        registry->Register(std::make_unique<SidePanelEntry>(
            SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome),
            base::BindRepeating([](SidePanelEntryScope&) {
              return std::make_unique<views::View>();
            }),
            /*default_content_width_callback=*/base::NullCallback()));
        side_panel_ui->Show(SidePanelEntry::Id::kCustomizeChrome);
      })),
      WaitForShow(kSidePanelElementId),
      CheckResult(([&]() {
                    return side_panel_ui->IsSidePanelEntryShowing(
                        SidePanelEntryKey(SidePanelEntryId::kCustomizeChrome));
                  }),
                  true));

  // Install an app using second_tab_url.
  auto app_id = web_app::test::InstallDummyWebApp(browser()->GetProfile(),
                                                  "App Name", second_tab_url);

  // Move second_tab contents to app, simulating open pwa from omnibox intent
  // picker.
  BrowserWindowInterface* app_browser =
      web_app::ReparentWebContentsIntoAppBrowser(
          browser()->GetTabStripModel()->GetActiveWebContents(), app_id);
  EXPECT_TRUE(app_browser->GetType() == BrowserWindowInterface::TYPE_APP);

  // App does not show side panel.
  EXPECT_FALSE(BrowserView::GetBrowserViewForBrowser(app_browser)
                   ->side_panel()
                   ->GetVisible());
}

IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest, VisibilityToggleOnHover) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelReadyIndicatorId);

  auto disable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  RunTestSequence(
      // This test runs through the the base case of a user mousing
      // over the resize area, handle appearing, and then mousing away.
      RegisterAndShowBasicSidePanel(kSidePanelReadyIndicatorId),
      WaitForShow(kSidePanelResizeAreaElementId),

      // Reset state.
      SimulateMouseHoverOnResizeArea(false),
      WaitForHide(kSidePanelResizeHandleElementId),
      CheckResizeHandleFocusRingVisible(false),

      SimulateMouseHoverOnResizeArea(true),
      WaitForShow(kSidePanelResizeHandleElementId),
      CheckResizeHandleFocusRingVisible(false),

      SimulateMouseHoverOnResizeArea(false),
      WaitForHide(kSidePanelResizeHandleElementId),
      CheckResizeHandleFocusRingVisible(false));
}

IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest,
                       VisibilityToggleOnHoverWithFocus) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelReadyIndicatorId);

  auto disable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  RunTestSequence(
      // This test covers the visual sequencing for the
      // resize handle and its focus ring when interacted with
      // via. a combination of mouse hover and focus/tab events.
      RegisterAndShowBasicSidePanel(kSidePanelReadyIndicatorId),
      WaitForShow(kSidePanelResizeAreaElementId),

      // Reset state.
      SimulateMouseHoverOnResizeArea(false),
      WaitForHide(kSidePanelResizeHandleElementId),
      CheckResizeHandleFocusRingVisible(false),

      WithView(kSidePanelResizeAreaElementId,
               [](views::View* view) { view->RequestFocus(); }),
      WaitForShow(kSidePanelResizeHandleElementId),
      CheckResizeHandleFocusRingVisible(true),

      SimulateMouseHoverOnResizeArea(true),
      WaitForShow(kSidePanelResizeHandleElementId),

      SimulateMouseHoverOnResizeArea(false),
      CheckResizeHandleFocusRingVisible(true),
      WaitForShow(kSidePanelResizeHandleElementId),

      Do(([&]() {
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetFocusManager()
            ->ClearFocus();
      })),
      CheckResizeHandleFocusRingVisible(false),
      WaitForHide(kSidePanelResizeHandleElementId));
}

// Test case for menus that only appear with the kSidePanelPinning feature
// enabled.
class PinnedSidePanelInteractiveTest : public InteractiveFeaturePromoTest {
 public:
  PinnedSidePanelInteractiveTest()
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHSidePanelGenericPinnableFeature})) {}
  ~PinnedSidePanelInteractiveTest() override = default;

  void SetUp() override {
    set_open_about_blank_on_browser_launch(true);
    InteractiveFeaturePromoTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTest::SetUpOnMainThread();
    PinnedToolbarActionsModel* const actions_model =
        PinnedToolbarActionsModel::Get(browser()->GetProfile());
    actions_model->UpdatePinnedState(kActionShowChromeLabs, false);
    actions_model->UpdatePinnedState(kActionTabSearch, false);
    PinnedActionTestAccessor::WaitForAnimation(browser());
  }

  auto OpenBookmarksSidePanel() {
    // TODO(crbug.com/40286543): When initially writing this step, opening the
    // bookmarks submenu is flaky and sometimes causes a crash but the crash
    // doesn't seem reproducible anymore. Unsure if the crash was fixed so will
    // need to track down cause of crash if this step becomes flaky again.
    return Steps(
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kBookmarksMenuItem),
        SelectMenuItem(BookmarkSubMenuModel::kShowBookmarkSidePanelItem),
        WaitForShow(kSidePanelElementId));
  }

  auto CheckActionPinnedToToolbar(const actions::ActionId& id,
                                  bool should_pin) {
    return CheckResult(
        [this, id]() {
          return PinnedActionTestAccessor(browser(), id).IsPinned();
        },
        should_pin);
  }

  auto CheckPinButtonToggleState(bool should_toggle) {
    return CheckViewProperty(kSidePanelPinButtonElementId,
                             &views::ToggleImageButton::GetToggled,
                             should_toggle);
  }

  auto OpenReadingModeSidePanel() {
    return Steps(
        Do(([&]() {
          // Reading mode opens in "Immersive" / full-screen view by default.
          // In order to test that the side panel view of reading mode in side
          // panel tests, set its presentation state to side panel.
          browser()->GetProfile()->GetPrefs()->SetInteger(
              prefs::kAccessibilityReadAnythingLastOpenedPresentationState,
              static_cast<int>(
                  read_anything::mojom::ReadAnythingWebUiOwner::kSidePanel));
          chrome::ExecuteCommandWithContext(
              browser(), IDC_SHOW_READING_MODE,
              actions::ActionInvocationContext::Builder()
                  .SetProperty(
                      kSidePanelOpenTriggerKey,
                      static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                          SidePanelOpenTrigger::kToolbarButton))
                  .Build());
        })),
        WaitForShow(kSidePanelElementId));
  }

  auto OpenCustomizeChromeSidePanel() {
    return Steps(
        Do(([&]() {
          chrome::ExecuteCommandWithContext(
              browser(), IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL,
              actions::ActionInvocationContext::Builder()
                  .SetProperty(
                      kSidePanelOpenTriggerKey,
                      static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                          SidePanelOpenTrigger::kToolbarButton))
                  .Build());
        })),
        WaitForShow(kSidePanelElementId));
  }

  auto CheckActionHighlighted(const actions::ActionId& id, bool is_active) {
    return Steps(CheckResult(
        [this, id]() {
          return PinnedActionTestAccessor(browser(), id).IsHighlighted();
        },
        is_active));
  }

  auto ShowSidePanelForKey(SidePanelEntryKey key) {
    return Do(([this, key]() { SidePanelUI::From(browser())->Show(key); }));
  }
};

// Verify that we can open the ReadingMode side panel from the 3dot -> More
// tools context menu.
IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       OpenReadingModeSidePanel) {
  // Replace the contents of the ReadingMode side panel with an empty view so it
  // loads faster.
  auto* const registry =
      SidePanelRegistry::From(browser()->GetActiveTabInterface());
  registry->Deregister(SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));
  registry->Register(std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything),
      base::BindRepeating(
          [](SidePanelEntryScope&) { return std::make_unique<views::View>(); }),
      /*default_content_width_callback=*/base::NullCallback()));

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  RunTestSequence(OpenReadingModeSidePanel(),
                  CheckResult(
                      [side_panel_ui]() {
                        return side_panel_ui->IsSidePanelEntryShowing(
                            SidePanelEntryKey(SidePanelEntryId::kReadAnything));
                      },
                      true));
}

// Verify that we can open the CustomizeChrome side panel from the 3dot -> More
// tools context menu.
IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       OpenCustomizeChromeSidePanel) {
  // Replace the contents of the CustomizeChrome side panel with an empty view
  // so it loads faster.
  auto* registry = SidePanelRegistry::From(browser()->GetActiveTabInterface());
  registry->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome));
  registry->Register(std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome),
      base::BindRepeating(
          [](SidePanelEntryScope&) { return std::make_unique<views::View>(); }),
      /*default_content_width_callback=*/base::NullCallback()));

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  RunTestSequence(
      EnsureNotPresent(kSidePanelElementId), OpenCustomizeChromeSidePanel(),
      CheckResult(([&]() {
                    return side_panel_ui->IsSidePanelEntryShowing(
                        SidePanelEntryKey(SidePanelEntryId::kCustomizeChrome));
                  }),
                  true));
}

// Verify that we can open the history cluster side panel from the app menu.
IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       OpenHistoryClusterSidePanel) {
  auto* const registry = SidePanelRegistry::From(browser());
  registry->Deregister(
      SidePanelEntry::Key(SidePanelEntry::Id::kHistoryClusters));
  registry->Register(std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kHistoryClusters),
      base::BindRepeating(
          [](SidePanelEntryScope&) { return std::make_unique<views::View>(); }),
      /*default_content_width_callback=*/base::NullCallback()));

  chrome::ExecuteCommandWithContext(
      browser(), IDC_SHOW_HISTORY_CLUSTERS_SIDE_PANEL,
      actions::ActionInvocationContext::Builder()
          .SetProperty(
              kSidePanelOpenTriggerKey,
              static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                  SidePanelOpenTrigger::kAppMenu))
          .Build());

  EXPECT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kHistoryClusters)));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       PanelPinnedStateUpdatesOnPinButtonPress) {
  RunTestSequence(
      EnsureNotPresent(kSidePanelElementId), OpenBookmarksSidePanel(),
      CheckPinButtonToggleState(false),
      // Pin the bookmarks side panel
      PressButton(kSidePanelPinButtonElementId),
      CheckActionPinnedToToolbar(kActionSidePanelShowBookmarks, true),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(WaitForShow(kPinnedToolbarActionsContainerDividerElementId))),
      CheckPinButtonToggleState(true),
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId),
      CheckActionPinnedToToolbar(kActionSidePanelShowBookmarks, true),
      OpenBookmarksSidePanel(),
      CheckActionPinnedToToolbar(kActionSidePanelShowBookmarks, true),
      CheckPinButtonToggleState(true),
      // Unpin the bookmarks side panel
      PressButton(kSidePanelPinButtonElementId),
      CheckActionPinnedToToolbar(kActionSidePanelShowBookmarks, false),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(WaitForHide(kPinnedToolbarActionsContainerDividerElementId))),
      CheckPinButtonToggleState(false));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       SidePanelPinButtonsHideInIncognitoMode) {
  BrowserWindowInterface* const incognito = CreateIncognitoBrowser();
  RunTestSequence(
      InContext(BrowserElements::From(incognito)->GetContext(),
                WaitForShow(kBrowserViewElementId)),
      InSameContext(ActivateSurface(kBrowserViewElementId),
                    EnsureNotPresent(kSidePanelElementId),
                    OpenBookmarksSidePanel(),
                    EnsureNotPresent(kSidePanelPinButtonElementId)));
}

class SidePanelEnterpriseIsolatedModeTest
    : public PinnedSidePanelInteractiveTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(SidePanelEnterpriseIsolatedModeTest,
                       SidePanelPinButtonsHideInEnterpriseIsolatedMode) {
  BrowserWindowInterface* const isolated_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());
  RunTestSequence(
      InContext(BrowserElements::From(isolated_browser)->GetContext(),
                WaitForShow(kBrowserViewElementId)),
      InSameContext(ActivateSurface(kBrowserViewElementId),
                    EnsureNotPresent(kSidePanelElementId),
                    OpenBookmarksSidePanel(),
                    EnsureNotPresent(kSidePanelPinButtonElementId)));
}

// TODO(crbug.com/417601707): Re-enable this test
#if BUILDFLAG(IS_MAC)
#define MAYBE_PinnedToolbarButtonsHighlightWhileSidePanelVisible \
  DISABLED_PinnedToolbarButtonsHighlightWhileSidePanelVisible
#else
#define MAYBE_PinnedToolbarButtonsHighlightWhileSidePanelVisible \
  PinnedToolbarButtonsHighlightWhileSidePanelVisible
#endif
IN_PROC_BROWSER_TEST_F(
    PinnedSidePanelInteractiveTest,
    MAYBE_PinnedToolbarButtonsHighlightWhileSidePanelVisible) {
  // Replace the contents of the ReadingMode side panel with an empty view so it
  // loads faster.
  auto* const registry =
      SidePanelRegistry::From(browser()->GetActiveTabInterface());
  registry->Deregister(SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));
  registry->Register(std::make_unique<SidePanelEntry>(
      SidePanelEntryKey(SidePanelEntry::Id::kReadAnything),
      base::BindRepeating(
          [](SidePanelEntryScope&) { return std::make_unique<views::View>(); }),
      /*default_content_width_callback=*/base::NullCallback()));

  SidePanelUI* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  PinnedToolbarActionsModel* const actions_model =
      PinnedToolbarActionsModel::Get(browser()->GetProfile());

  actions_model->UpdatePinnedState(kActionSidePanelShowBookmarks, true);

  RunTestSequence(
      // Verify side panel is closed.
      EnsureNotPresent(kSidePanelElementId),
      // Verify the bookmarks pinned toolbar button is not highlighted.
      CheckActionHighlighted(kActionSidePanelShowBookmarks, false),
      // Open the bookmarks side panel.
      OpenBookmarksSidePanel(),
      // Verify bookmarks is pinned to the toolbar.
      Check(([&]() {
        return actions_model->Contains(kActionSidePanelShowBookmarks);
      })),
      WaitForShow(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(CheckView(kPinnedToolbarActionsContainerElementId,
                        [](views::View* view) {
                          return view->children().size() == 2u;
                        }),
              CheckViewProperty(kPinnedToolbarActionsContainerDividerElementId,
                                &views::View::GetVisible, true))),
      // Verify the bookmarks pinned toolbar button is highlighted.
      CheckActionHighlighted(kActionSidePanelShowBookmarks, true),
      // Close the side panel.
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId),
      // Verify the bookmarks pinned toolbar button is not highlighted.
      CheckActionHighlighted(kActionSidePanelShowBookmarks, false),
      // Open non-bookmarks side panel.
      OpenReadingModeSidePanel(),
      // Verify the bookmarks pinned toolbar button is not highlighted.
      CheckActionHighlighted(kActionSidePanelShowBookmarks, false));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       ToggleSidePanelVisibility) {
  RunTestSequence(
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      EnsureNotPresent(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      // Open bookmarks sidepanel
      OpenBookmarksSidePanel(), WaitForShow(kSidePanelElementId),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(WaitForShow(kPinnedToolbarActionsContainerElementId))),
      // Pin the button
      CheckPinButtonToggleState(false),
      PressButton(kSidePanelPinButtonElementId),
      CheckActionPinnedToToolbar(kActionSidePanelShowBookmarks, true),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(EnsurePresent(kPinnedToolbarActionsContainerElementId))),
      WaitForShow(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      // Toggle side panel
      PressButton(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      WaitForHide(kSidePanelElementId));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       SwitchBetweenDifferentEntries) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kBookmarksWebContentsId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kReadLaterWebContentsId);
  auto* const side_panel_ui = SidePanelUI::From(browser());

  RunTestSequence(
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      // Click the toolbar button to open the side panel
      OpenBookmarksSidePanel(), WaitForShow(kSidePanelElementId),
      InstrumentNonTabWebView(kBookmarksWebContentsId,
                              kBookmarkSidePanelWebViewElementId),

      CheckResult(([&]() {
                    return side_panel_ui->IsSidePanelEntryShowing(
                        SidePanelEntryKey(SidePanelEntryId::kBookmarks));
                  }),
                  true),
      // Switch to the reading list entry.
      ShowSidePanelForKey(SidePanelEntryKey(SidePanelEntry::Id::kReadingList)),
      InstrumentNonTabWebView(kReadLaterWebContentsId,
                              kReadLaterSidePanelWebViewElementId),

      CheckResult(([&]() {
                    return side_panel_ui->IsSidePanelEntryShowing(
                        SidePanelEntryKey(SidePanelEntryId::kReadingList));
                  }),
                  true),
      // Click on the close button to dismiss the side panel
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       StaysOpenOnTabSwitchWithActiveGlobalEntry) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondTabElementId);

  RunTestSequence(
      // Add a second tab to the tab strip
      AddInstrumentedTab(kSecondTabElementId, GURL(url::kAboutBlankURL)),
      CheckResult(
          ([&]() { return browser()->GetTabStripModel()->active_index(); }),
          testing::Eq(1)),
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      // Click the toolbar button to open the side panel
      OpenBookmarksSidePanel(), WaitForShow(kSidePanelElementId),
      // Switch to the first tab again with the side panel open
      SelectTab(kTabStripElementId, 0),
      // Ensure the side panel is still visible
      CheckViewProperty(kSidePanelElementId, &views::View::GetVisible, true),
      // Click on the close button to dismiss the side panel
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       ToolbarButtonDisappearsOnEntryDeregister) {
  RunTestSequence(
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      EnsureNotPresent(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      // Open bookmarks sidepanel
      OpenBookmarksSidePanel(), WaitForShow(kSidePanelElementId),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(WaitForShow(kPinnedToolbarActionsContainerElementId))),
      WaitForShow(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      // Deregister the entry and verify the side panel and ephemeral toolbar
      // button are hidden.
      Do([this]() {
        SidePanelRegistry::From(browser())->Deregister(
            SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
      }),
      WaitForHide(kSidePanelElementId),
      WaitForHide(kPinnedToolbarActionShowSidePanelBookmarksElementId));
}

// Regression test for crbug.com/452911460 where the side panel header close
// button triggers the side panel to close but the controller is destroyed and
// triggers a seg fault when trying to retrieve the
// BrowserUserEducationInterface.
IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest, CloseSidePanel) {
  auto disable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  RunTestSequence(
      // Ensure the side panel isn't open
      EnsureNotPresent(kSidePanelElementId),
      EnsureNotPresent(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      // Open bookmarks sidepanel
      OpenBookmarksSidePanel(), WaitForShow(kSidePanelElementId),
      If([&]() { return !features::IsWebUIPinnedToolbarActionsEnabled(); },
         Then(WaitForShow(kPinnedToolbarActionsContainerElementId))),
      WaitForShow(kPinnedToolbarActionShowSidePanelBookmarksElementId),
      WaitForPromo(feature_engagement::kIPHSidePanelGenericPinnableFeature),
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest, CloseRestoresFocus) {
  auto disable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  RunTestSequence(
      EnsureNotPresent(kSidePanelElementId), OpenBookmarksSidePanel(),
      WaitForShow(kSidePanelElementId),
      WaitForShow(kSidePanelCloseButtonElementId),
      FocusElement(kSidePanelCloseButtonElementId),
      // Ensure the close button has focus.
      CheckView(kSidePanelCloseButtonElementId,
                [](views::View* view) { return view->HasFocus(); }),
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kSidePanelElementId),
      // Verify the focus is no longer on the side panel after close.
      CheckResult(
          [this]() {
            views::FocusManager* focus_manager =
                BrowserView::GetBrowserViewForBrowser(browser())
                    ->GetFocusManager();
            SidePanel* side_panel =
                BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
            views::View* focused_view = focus_manager->GetStoredFocusView();
            return focused_view && !side_panel->Contains(focused_view);
          },
          true));
}

class SidePanelAnimationPerfUiTest : public SidePanelInteractiveTest {
 public:
  SidePanelAnimationPerfUiTest() = default;
  ~SidePanelAnimationPerfUiTest() override = default;

  auto StartCollectingSamples() {
    return Do([this]() {
      histogram_tester_ = std::make_unique<base::HistogramTester>();
    });
  }

  auto OpenBookmarksSidePanel() {
    return Steps(
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kBookmarksMenuItem),
        SelectMenuItem(BookmarkSubMenuModel::kShowBookmarkSidePanelItem),
        WaitForEvent(kSidePanelElementId,
                     SidePanel::kOpenAnimationCompletedEvent)
            .SetMustBeVisibleAtStart(false));
  }

  auto OpenToolbarHeightSidePanel() {
    DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestSidePanelId);
    return InParallel(
        RunSubsequence(RegisterAndShowBasicSidePanel(kTestSidePanelId,
                                                     SidePanelType::kToolbar)),
        RunSubsequence(WaitForEvent(kSidePanelElementId,
                                    SidePanel::kOpenAnimationCompletedEvent)
                           .SetMustBeVisibleAtStart(false)));
  }

  auto CloseSidePanel() {
    return Steps(PressButton(kSidePanelCloseButtonElementId),
                 WaitForEvent(kSidePanelElementId,
                              SidePanel::kCloseAnimationCompletedEvent),
                 WaitForHide(kSidePanelElementId));
  }

 protected:
  std::unique_ptr<base::HistogramTester> histogram_tester_;
};

IN_PROC_BROWSER_TEST_F(SidePanelAnimationPerfUiTest, OpenSidePanel) {
  bool has_fps = false;
  RunTestSequence(StartCollectingSamples(), OpenBookmarksSidePanel(),
                  Do([this, &has_fps]() {
                    histogram_tester_->ExpectTotalCount(
                        "SidePanel.Open.TimeOfLongestAnimationStep", 1);
                    has_fps = histogram_tester_->GetTotalCountForPrefix(
                                  "SidePanel.Open.AnimationFPS") > 0;
                  }),
                  CheckResult(
                      [this]() {
                        return histogram_tester_->GetTotalSum(
                            "SidePanel.Open.TimeOfLongestAnimationStep");
                      },
                      testing::Gt(0), "Check longest step is nonzero."),
                  If([&] { return has_fps; },
                     Then(CheckResult(
                         [this]() {
                           return histogram_tester_->GetTotalSum(
                               "SidePanel.Open.AnimationFPS");
                         },
                         testing::Gt(0), "Check fps is nonzero.")),
                     Else(Log("Compositor failed to render during test."))));
}

IN_PROC_BROWSER_TEST_F(SidePanelAnimationPerfUiTest, CloseSidePanel) {
  bool has_fps = false;
  RunTestSequence(OpenBookmarksSidePanel(), StartCollectingSamples(),
                  CloseSidePanel(), Do([this, &has_fps]() {
                    histogram_tester_->ExpectTotalCount(
                        "SidePanel.Close.TimeOfLongestAnimationStep", 1);
                    has_fps = histogram_tester_->GetTotalCountForPrefix(
                                  "SidePanel.Close.AnimationFPS") > 0;
                  }),
                  CheckResult(
                      [this]() {
                        return histogram_tester_->GetTotalSum(
                            "SidePanel.Close.TimeOfLongestAnimationStep");
                      },
                      testing::Gt(0), "Check longest step is nonzero."),
                  If([&] { return has_fps; },
                     Then(CheckResult(
                         [this]() {
                           return histogram_tester_->GetTotalSum(
                               "SidePanel.Close.AnimationFPS");
                         },
                         testing::Gt(0), "Check fps is nonzero.")),
                     Else(Log("Compositor failed to render during test."))));
}

IN_PROC_BROWSER_TEST_F(SidePanelAnimationPerfUiTest,
                       OpenToolbarHeightSidePanel) {
  bool has_fps = false;
  RunTestSequence(
      StartCollectingSamples(), OpenToolbarHeightSidePanel(),
      Do([this, &has_fps]() {
        histogram_tester_->ExpectTotalCount(
            "SidePanelToolbarHeight.Open.TimeOfLongestAnimationStep", 1);
        has_fps = histogram_tester_->GetTotalCountForPrefix(
                      "SidePanelToolbarHeight.Open.AnimationFPS") > 0;
      }),
      CheckResult(
          [this]() {
            return histogram_tester_->GetTotalSum(
                "SidePanelToolbarHeight.Open.TimeOfLongestAnimationStep");
          },
          testing::Gt(0), "Check longest step is nonzero."),
      If([&] { return has_fps; },
         Then(CheckResult(
             [this]() {
               return histogram_tester_->GetTotalSum(
                   "SidePanelToolbarHeight.Open.AnimationFPS");
             },
             testing::Gt(0), "Check fps is nonzero.")),
         Else(Log("Compositor failed to render during test."))));
}

IN_PROC_BROWSER_TEST_F(SidePanelAnimationPerfUiTest,
                       CloseToolbarHeightSidePanel) {
  bool has_fps = false;
  RunTestSequence(
      OpenToolbarHeightSidePanel(), StartCollectingSamples(), CloseSidePanel(),
      Do([this, &has_fps]() {
        histogram_tester_->ExpectTotalCount(
            "SidePanelToolbarHeight.Close.TimeOfLongestAnimationStep", 1);
        has_fps = histogram_tester_->GetTotalCountForPrefix(
                      "SidePanelToolbarHeight.Close.AnimationFPS") > 0;
      }),
      CheckResult(
          [this]() {
            return histogram_tester_->GetTotalSum(
                "SidePanelToolbarHeight.Close.TimeOfLongestAnimationStep");
          },
          testing::Gt(0), "Check longest step is nonzero."),
      If([&] { return has_fps; },
         Then(CheckResult(
             [this]() {
               return histogram_tester_->GetTotalSum(
                   "SidePanelToolbarHeight.Close.AnimationFPS");
             },
             testing::Gt(0), "Check fps is nonzero.")),
         Else(Log("Compositor failed to render during test."))));
}

IN_PROC_BROWSER_TEST_F(PinnedSidePanelInteractiveTest,
                       PinActiveItemHighlightsButton) {
  auto* registry = SidePanelRegistry::From(browser());
  auto* entry = registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntryId::kReadingList));
  ASSERT_TRUE(entry);
  entry->set_should_show_ephemerally_in_toolbar(false);

  RunTestSequence(
      // Ensure the side panel isn't open and action is not pinned.
      EnsureNotPresent(kSidePanelElementId),
      CheckActionPinnedToToolbar(kActionSidePanelShowReadingList, false),

      // Open reading list side panel.
      ShowSidePanelForKey(SidePanelEntryKey(SidePanelEntry::Id::kReadingList)),
      WaitForShow(kSidePanelElementId),

      // Since ephemeral is disabled, no button for reading list should be added
      // yet.
      CheckActionPinnedToToolbar(kActionSidePanelShowReadingList, false),

      // Pin reading list action.
      Do(([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowReadingList, true);
      })),

      // Verify it is pinned and highlighted immediately.
      CheckActionPinnedToToolbar(kActionSidePanelShowReadingList, true),
      CheckActionHighlighted(kActionSidePanelShowReadingList, true),

      // Unpin reading list action while open.
      Do(([&]() {
        PinnedToolbarActionsModel::Get(browser()->GetProfile())
            ->UpdatePinnedState(kActionSidePanelShowReadingList, false);
      })),

      // Verify it is no longer pinned and is removed from the toolbar.
      CheckActionPinnedToToolbar(kActionSidePanelShowReadingList, false));
}

IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest, GetAccessiblePanes) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSidePanelReadyIndicatorId);
  SidePanel* side_panel =
      BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  ASSERT_NE(side_panel, nullptr);
  ASSERT_FALSE(side_panel->GetVisible());

  // When hidden/closed with an empty content parent, falls back to `this`.
  std::vector<views::View*> panes;
  side_panel->GetAccessiblePanes(&panes);
  EXPECT_THAT(panes, testing::ElementsAre(side_panel));

  views::View sub_pane_1;
  views::View sub_pane_2;

  RunTestSequence(
      RegisterAndShowBasicSidePanel(kSidePanelReadyIndicatorId), Do([&]() {
        ASSERT_TRUE(side_panel->GetVisible());
        ASSERT_FALSE(side_panel->GetContentParentView()->children().empty());
        views::View* content_view =
            side_panel->GetContentParentView()->children()[0];

        // Without an accessible-panes callback, falls back to `side_panel`.
        panes.clear();
        side_panel->GetAccessiblePanes(&panes);
        EXPECT_THAT(panes, testing::ElementsAre(side_panel));

        // Returning an empty sub-pane list also falls back to `side_panel`.
        SidePanel::SetAccessiblePanesCallback(
            content_view,
            base::BindRepeating(
                []() -> std::vector<views::View*> { return {}; }));
        panes.clear();
        side_panel->GetAccessiblePanes(&panes);
        EXPECT_THAT(panes, testing::ElementsAre(side_panel));

        // Custom sub-panes are only supported for headerless entries.
        side_panel->RemoveHeaderView();

        // With custom sub-panes, visible `resize_area_` precedes `sub_panes`.
        SidePanel::SetAccessiblePanesCallback(
            content_view,
            base::BindLambdaForTesting([&]() -> std::vector<views::View*> {
              return {&sub_pane_1, &sub_pane_2};
            }));
        panes.clear();
        side_panel->GetAccessiblePanes(&panes);
        EXPECT_THAT(panes,
                    testing::ElementsAre(side_panel->resize_area_for_testing(),
                                         &sub_pane_1, &sub_pane_2));

        // Hidden `resize_area_` is omitted.
        side_panel->resize_area_for_testing()->SetVisible(false);
        panes.clear();
        side_panel->GetAccessiblePanes(&panes);
        EXPECT_THAT(panes, testing::ElementsAre(&sub_pane_1, &sub_pane_2));
        side_panel->resize_area_for_testing()->SetVisible(true);

        // Clearing the callback restores the default `side_panel` fallback and
        // releases references to stack-local sub-panes.
        SidePanel::SetAccessiblePanesCallback(content_view, {});
        panes.clear();
        side_panel->GetAccessiblePanes(&panes);
        EXPECT_THAT(panes, testing::ElementsAre(side_panel));
      }));
}

// Shows a side panel entry whose content is a `views::WebView` tagged with
// `kSidePanelZoomableWebViewKey`, hosting `WebContents` owned by the test.
class SidePanelZoomInteractiveTest : public SidePanelInteractiveTest {
 public:
  void SetUpOnMainThread() override {
    SidePanelInteractiveTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
    panel_contents_ = CreateZoomableContents();

    auto* const registry =
        SidePanelRegistry::From(browser()->GetActiveTabInterface());
    registry->Deregister(
        SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome));
    registry->Register(std::make_unique<SidePanelEntry>(
        SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome),
        base::BindRepeating(
            &SidePanelZoomInteractiveTest::CreateZoomableContent,
            base::Unretained(this)),
        /*default_content_width_callback=*/base::NullCallback()));
  }

  void TearDownOnMainThread() override {
    panel_contents_.reset();
    SidePanelInteractiveTest::TearDownOnMainThread();
  }

  // Creates `WebContents` that the zoom commands can act on.
  std::unique_ptr<content::WebContents> CreateZoomableContents() {
    std::unique_ptr<content::WebContents> contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
    zoom::ZoomController::CreateForWebContents(contents.get());
    EXPECT_TRUE(content::NavigateToURL(
        contents.get(), embedded_test_server()->GetURL("/title1.html")));
    return contents;
  }

  // Shows the zoomable entry and waits for the zoom commands to target its
  // focused `WebContents`.
  void ShowAndFocusZoomableEntry() {
    side_panel_ui()->Show(SidePanelEntry::Id::kCustomizeChrome);
    // The `views::WebView` can only take focus once the side panel hosts it.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return side_panel_ui()->IsSidePanelEntryShowing(
                 SidePanelEntry::Key(SidePanelEntry::Id::kCustomizeChrome)) &&
             zoomable_web_view() && zoomable_web_view()->GetWidget();
    }));
    zoomable_web_view()->RequestFocus();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return side_panel_ui()->GetFocusedZoomableContents() ==
             zoomable_web_view()->web_contents();
    }));
  }

  SidePanelUI* side_panel_ui() { return SidePanelUI::From(browser()); }

  SidePanel* side_panel() {
    return BrowserView::GetBrowserViewForBrowser(browser())->side_panel();
  }

  views::WebView* zoomable_web_view() {
    return views::AsViewClass<views::WebView>(web_view_tracker_.view());
  }

  content::WebContents* panel_contents() { return panel_contents_.get(); }

  content::WebContents* tab_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

 private:
  std::unique_ptr<views::View> CreateZoomableContent(SidePanelEntryScope&) {
    auto web_view = std::make_unique<views::WebView>(browser()->GetProfile());
    web_view->SetProperty(kSidePanelZoomableWebViewKey, true);
    web_view->SetWebContents(panel_contents_.get());
    web_view_tracker_.SetView(web_view.get());
    return web_view;
  }

  std::unique_ptr<content::WebContents> panel_contents_;
  views::ViewTracker web_view_tracker_;
};

// The zoom commands stop acting on a zoomable entry once another entry replaces
// it or the side panel is closed, and act on the active tab again.
IN_PROC_BROWSER_TEST_F(SidePanelZoomInteractiveTest,
                       ZoomCommandsStopTargetingReplacedOrClosedEntry) {
  auto* const panel_zoom =
      zoom::ZoomController::FromWebContents(panel_contents());
  auto* const tab_zoom = zoom::ZoomController::FromWebContents(tab_contents());
  ASSERT_TRUE(panel_zoom);
  ASSERT_TRUE(tab_zoom);
  ASSERT_TRUE(tab_zoom->IsAtDefaultZoom());

  ShowAndFocusZoomableEntry();
  EXPECT_EQ(panel_contents(), chrome::GetZoomTargetWebContents(browser()));
  double panel_zoom_level = panel_zoom->GetZoomLevel();
  chrome::ExecuteCommand(browser(), IDC_ZOOM_PLUS);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return panel_zoom->GetZoomLevel() > panel_zoom_level; }));
  EXPECT_TRUE(tab_zoom->IsAtDefaultZoom());
  panel_zoom_level = panel_zoom->GetZoomLevel();

  // An entry that is not zoomable replaces the zoomable entry.
  side_panel_ui()->Show(SidePanelEntry::Id::kBookmarks);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui()->IsSidePanelEntryShowing(
        SidePanelEntry::Key(SidePanelEntry::Id::kBookmarks));
  }));
  EXPECT_FALSE(side_panel_ui()->GetFocusedZoomableContents());
  EXPECT_EQ(tab_contents(), chrome::GetZoomTargetWebContents(browser()));
  double tab_zoom_level = tab_zoom->GetZoomLevel();
  chrome::ExecuteCommand(browser(), IDC_ZOOM_PLUS);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_zoom->GetZoomLevel() > tab_zoom_level; }));
  EXPECT_EQ(panel_zoom_level, panel_zoom->GetZoomLevel());
  tab_zoom_level = tab_zoom->GetZoomLevel();

  // The side panel is closed while the zoomable entry has focus.
  ShowAndFocusZoomableEntry();
  EXPECT_EQ(panel_contents(), chrome::GetZoomTargetWebContents(browser()));
  side_panel_ui()->Close();
  EXPECT_FALSE(side_panel_ui()->GetFocusedZoomableContents());
  EXPECT_EQ(tab_contents(), chrome::GetZoomTargetWebContents(browser()));
  chrome::ExecuteCommand(browser(), IDC_ZOOM_PLUS);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_zoom->GetZoomLevel() > tab_zoom_level; }));
  EXPECT_EQ(panel_zoom_level, panel_zoom->GetZoomLevel());
}

// The entry keeps showing while the side panel animates closed. The zoom
// commands do not target it then, even if its `WebContents` have focus.
IN_PROC_BROWSER_TEST_F(SidePanelZoomInteractiveTest,
                       ZoomCommandsDoNotTargetClosingSidePanel) {
  auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ShowAndFocusZoomableEntry();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel()->state() == SidePanel::State::kOpen; }));

  side_panel_ui()->Close();
  ASSERT_EQ(side_panel()->state(), SidePanel::State::kClosing);
  // Closing may move focus out of the side panel, so move it back in.
  zoomable_web_view()->RequestFocus();
  ASSERT_TRUE(panel_contents()->GetRenderWidgetHostView()->HasFocus());
  ASSERT_EQ(side_panel()->state(), SidePanel::State::kClosing);
  EXPECT_FALSE(side_panel_ui()->GetFocusedZoomableContents());
  EXPECT_EQ(tab_contents(), chrome::GetZoomTargetWebContents(browser()));

  // Showing the entry again cancels the close, so the zoom commands target the
  // side panel again.
  side_panel_ui()->Show(SidePanelEntry::Id::kCustomizeChrome);
  ASSERT_NE(side_panel()->state(), SidePanel::State::kClosing);
  EXPECT_EQ(panel_contents(), side_panel_ui()->GetFocusedZoomableContents());
}

// The zoom commands follow the `WebContents` that the zoomable `views::WebView`
// hosts when they are swapped or destroyed while the entry is showing.
IN_PROC_BROWSER_TEST_F(SidePanelZoomInteractiveTest,
                       ZoomCommandsFollowSwappedWebContents) {
  ShowAndFocusZoomableEntry();
  ASSERT_EQ(panel_contents(), side_panel_ui()->GetFocusedZoomableContents());

  std::unique_ptr<content::WebContents> other_contents =
      CreateZoomableContents();
  zoomable_web_view()->SetWebContents(other_contents.get());
  zoomable_web_view()->RequestFocus();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui()->GetFocusedZoomableContents() ==
           other_contents.get();
  }));
  EXPECT_EQ(other_contents.get(), chrome::GetZoomTargetWebContents(browser()));

  other_contents.reset();
  EXPECT_FALSE(side_panel_ui()->GetFocusedZoomableContents());
  EXPECT_EQ(tab_contents(), chrome::GetZoomTargetWebContents(browser()));
}

IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest,
                       CloseAndReplaceWhileInactiveDoNotActivateWindow) {
  class ActivationRecorder : public views::WidgetObserver {
   public:
    explicit ActivationRecorder(views::Widget* widget) {
      observation_.Observe(widget);
    }
    bool activated() const { return activated_; }
    void OnWidgetActivationChanged(views::Widget*, bool active) override {
      if (active) {
        activated_ = true;
      }
    }
    void OnWidgetDestroying(views::Widget*) override { observation_.Reset(); }

   private:
    bool activated_ = false;
    base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
        this};
  };

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  views::View* contents_web_view = browser_view->GetActiveContentsWebView();
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  SidePanelRegistry* registry = SidePanelRegistry::From(browser());
  views::ViewTracker view_a_tracker;
  views::ViewTracker view_b_tracker;
  auto register_focusable = [registry](SidePanelEntryId id,
                                       views::ViewTracker* tracker) {
    SidePanelEntry::Key key(id);
    registry->Deregister(key);
    registry->Register(std::make_unique<SidePanelEntry>(
        key,
        base::BindRepeating(
            [](views::ViewTracker* out, SidePanelEntryScope&) {
              auto view = std::make_unique<views::View>();
              view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
              view->GetViewAccessibility().SetRole(ax::mojom::Role::kRegion);
              view->GetViewAccessibility().SetName(u"Test side panel");
              out->SetView(view.get());
              return view;
            },
            base::Unretained(tracker)),
        /*default_content_width_callback=*/base::NullCallback()));
    return key;
  };
  const SidePanelEntry::Key key_a =
      register_focusable(SidePanelEntryId::kBookmarks, &view_a_tracker);
  const SidePanelEntry::Key key_b =
      register_focusable(SidePanelEntryId::kReadingList, &view_b_tracker);

  BrowserWindowInterface* other_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(other_browser));
  BrowserView* other_view =
      BrowserView::GetBrowserViewForBrowser(other_browser);
  ASSERT_TRUE(other_view->IsActive());
  ASSERT_TRUE(base::test::RunUntil(
      [browser_view]() { return !browser_view->IsActive(); }));

  ActivationRecorder recorder(browser_view->GetWidget());
  SidePanelUI::ShowOptions no_focus(
      SidePanelOpenTrigger::kPinnedEntryToolbarButton);
  no_focus.focus_on_show = false;
  no_focus.suppress_animations = true;

  // Direct close clears stored panel focus without activating.
  side_panel_ui->Show(key_a, no_focus);
  ASSERT_NE(nullptr, view_a_tracker.view());
  focus_manager->SetStoredFocusView(view_a_tracker.view());
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/true);
  EXPECT_EQ(nullptr, focus_manager->GetStoredFocusView());

  // Direct close preserves stored focus outside the side panel.
  side_panel_ui->Show(key_a, no_focus);
  focus_manager->SetStoredFocusView(contents_web_view);
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/true);
  EXPECT_EQ(contents_web_view, focus_manager->GetStoredFocusView());

  // Replacing with `focus_on_show = false` clears stored panel focus without
  // activating, and preserves stored focus outside the side panel.
  side_panel_ui->Show(key_a, no_focus);
  ASSERT_NE(nullptr, view_a_tracker.view());
  focus_manager->SetStoredFocusView(view_a_tracker.view());
  side_panel_ui->Show(key_b, no_focus);
  EXPECT_EQ(nullptr, focus_manager->GetStoredFocusView());

  focus_manager->SetStoredFocusView(contents_web_view);
  side_panel_ui->Show(key_a, no_focus);
  EXPECT_EQ(contents_web_view, focus_manager->GetStoredFocusView());

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      other_view->GetBoundsInScreen().CenterPoint(),
      other_view->GetWidget()->GetNativeWindow()));
  EXPECT_FALSE(recorder.activated());
  EXPECT_FALSE(browser_view->IsActive());
  EXPECT_TRUE(other_view->IsActive());

  registry->Deregister(key_a);
  registry->Deregister(key_b);
}

namespace {

bool RegisterFocusableSidePanelEntry(SidePanelRegistry* registry,
                                     const SidePanelEntry::Key& key,
                                     views::ViewTracker* out_view_tracker) {
  registry->Deregister(key);
  return registry->Register(std::make_unique<SidePanelEntry>(
      key,
      base::BindRepeating(
          [](views::ViewTracker* out, SidePanelEntryScope&) {
            auto view = std::make_unique<views::View>();
            view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
            view->GetViewAccessibility().SetRole(ax::mojom::Role::kRegion);
            view->GetViewAccessibility().SetName(u"Test side panel");
            out->SetView(view.get());
            return view;
          },
          base::Unretained(out_view_tracker)),
      /*default_content_width_callback=*/base::NullCallback()));
}

}  // namespace

// Verifies crbug.com/593046030: `ShowFrom()` preserves live focus across
// reparenting into and out of `SidePanelAnimationContentView` (clearing
// `kRetainsFocusWhenReparented` when initially unset), and closing
// mid-transition restores focus to the active tab's WebContents.
IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest,
                       ShowFromRetainsFocusAcrossTransitionAndRestoresOnClose) {
  const auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view->IsActive());
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  views::View* contents_web_view = browser_view->GetActiveContentsWebView();
  SidePanel* side_panel = browser_view->side_panel();
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  scoped_refptr<gfx::AnimationContainer> container =
      base::MakeRefCounted<gfx::AnimationContainer>();
  BrowserAnimationController::From(browser())->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi animation_api(container.get());

  SidePanelRegistry* registry = SidePanelRegistry::From(browser());
  const SidePanelEntry::Key key(SidePanelEntryId::kAboutThisSite);
  views::ViewTracker entry_view_tracker;
  ASSERT_TRUE(
      RegisterFocusableSidePanelEntry(registry, key, &entry_view_tracker));

  side_panel_ui->Show(key, SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);
  ASSERT_NE(nullptr, entry_view_tracker.view());

  // Cancel an animated close via `ShowFrom()` and verify live focus survives
  // the return reparent from `SidePanelAnimationContentView` back into
  // `SidePanel`.
  contents_web_view->RequestFocus();
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_EQ(SidePanel::State::kClosing, side_panel->state());
  side_panel_ui->ShowFrom(key, gfx::Rect(0, 0, 100, 100));
  animation_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(nullptr, browser_view->GetSidePanelAnimationContent());
  ASSERT_TRUE(side_panel->GetContentParentView()->children().empty());
  EXPECT_EQ(entry_view_tracker.view(), focus_manager->GetFocusedView());
  EXPECT_EQ(entry_view_tracker.view(), focus_manager->GetStoredFocusView());

  animation_api.IncrementTime(base::Milliseconds(350));
  ASSERT_EQ(nullptr, browser_view->GetSidePanelAnimationContent());
  ASSERT_EQ(1u, side_panel->GetContentParentView()->children().size());
  ASSERT_EQ(SidePanel::State::kOpen, side_panel->state());
  EXPECT_EQ(entry_view_tracker.view(), focus_manager->GetFocusedView());
  EXPECT_EQ(entry_view_tracker.view(), focus_manager->GetStoredFocusView());
  EXPECT_FALSE(entry_view_tracker.view()->GetProperty(
      views::kRetainsFocusWhenReparented));

  // Closing mid-transition while the animating view holds focus restores focus
  // to the active tab's WebContents.
  contents_web_view->RequestFocus();
  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_EQ(SidePanel::State::kClosing, side_panel->state());
  side_panel_ui->ShowFrom(key, gfx::Rect(0, 0, 100, 100));
  animation_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(nullptr, browser_view->GetSidePanelAnimationContent());
  ASSERT_EQ(entry_view_tracker.view(), focus_manager->GetFocusedView());

  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/true);
  EXPECT_EQ(nullptr, browser_view->GetSidePanelAnimationContent());
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  EXPECT_EQ(contents_web_view, focus_manager->GetFocusedView());
  EXPECT_EQ(contents_web_view, focus_manager->GetStoredFocusView());

  registry->Deregister(key);
}

// Verifies crbug.com/593046030: `ShowFrom()` does not clear a pre-existing
// `kRetainsFocusWhenReparented = true` property when reparenting the content
// view into and out of `SidePanelAnimationContentView`.
IN_PROC_BROWSER_TEST_F(SidePanelInteractiveTest,
                       ShowFromPreservesExistingRetainsFocusProperty) {
  const auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view->IsActive());
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  SidePanel* side_panel = browser_view->side_panel();
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->SetNoDelaysForTesting(true);

  scoped_refptr<gfx::AnimationContainer> container =
      base::MakeRefCounted<gfx::AnimationContainer>();
  BrowserAnimationController::From(browser())->SetAnimationContainerForTesting(
      SidePanelAnimations::kSidePanel, container.get());
  gfx::AnimationContainerTestApi animation_api(container.get());

  SidePanelRegistry* registry = SidePanelRegistry::From(browser());
  const SidePanelEntry::Key key(SidePanelEntryId::kAboutThisSite);
  views::ViewTracker entry_view_tracker;
  ASSERT_TRUE(
      RegisterFocusableSidePanelEntry(registry, key, &entry_view_tracker));

  side_panel_ui->Show(key, SidePanelOpenTrigger::kPinnedEntryToolbarButton,
                      /*suppress_animations=*/true);
  ASSERT_NE(nullptr, entry_view_tracker.view());
  entry_view_tracker.view()->SetProperty(views::kRetainsFocusWhenReparented,
                                         true);

  side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                       /*suppress_animations=*/false);
  ASSERT_EQ(SidePanel::State::kClosing, side_panel->state());
  side_panel_ui->ShowFrom(key, gfx::Rect(0, 0, 100, 100));
  animation_api.IncrementTime(base::Milliseconds(150));
  ASSERT_NE(nullptr, browser_view->GetSidePanelAnimationContent());
  EXPECT_TRUE(entry_view_tracker.view()->GetProperty(
      views::kRetainsFocusWhenReparented));

  animation_api.IncrementTime(base::Milliseconds(350));
  ASSERT_EQ(nullptr, browser_view->GetSidePanelAnimationContent());
  ASSERT_EQ(SidePanel::State::kOpen, side_panel->state());
  EXPECT_EQ(entry_view_tracker.view(), focus_manager->GetFocusedView());
  EXPECT_TRUE(entry_view_tracker.view()->GetProperty(
      views::kRetainsFocusWhenReparented));

  registry->Deregister(key);
}
