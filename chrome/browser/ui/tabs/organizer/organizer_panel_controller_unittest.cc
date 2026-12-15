// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/mock_vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_host_delegate.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/organizer/organizer_prefs.h"
#include "chrome/browser/ui/views/animations/organizer_panel_animations.h"
#include "chrome/browser/ui/views/tabs/organizer/layout_constants.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_test.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_view.h"
#include "chrome/browser/ui/webui/organizer_panel/organizer_panel.mojom-shared.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/site_engagement/content/site_engagement_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"

namespace {

class TestOrganizerPanelView : public OrganizerPanelView {
 public:
  explicit TestOrganizerPanelView(BrowserWindowInterface& browser)
      : OrganizerPanelView(browser) {}
  ~TestOrganizerPanelView() override = default;

  void AttachWebContents(content::WebContents* web_contents) override {
    attached_web_contents_ = web_contents;
  }

  content::WebContents* attached_web_contents() const {
    return attached_web_contents_;
  }

 private:
  raw_ptr<content::WebContents> attached_web_contents_ = nullptr;
};

}  // namespace

class OrganizerPanelControllerTest : public testing::Test {
 public:
  OrganizerPanelControllerTest() = default;
  ~OrganizerPanelControllerTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();

    WebUIContentsPreloadManager::GetInstance()->DisableNavigationForTesting();

    EXPECT_CALL(mock_browser_window_interface_, GetUnownedUserDataHost)
        .WillRepeatedly(testing::ReturnRef(unowned_user_data_host_));
    EXPECT_CALL(mock_browser_window_interface_, GetProfile())
        .WillRepeatedly(testing::Return(&profile_));

    animation_controller_ = std::make_unique<BrowserAnimationController>(
        mock_browser_window_interface_);
    animation_controller_->AddAnimationProvider(
        std::make_unique<OrganizerPanelAnimations>());

    vertical_tab_strip_controller_ =
        std::make_unique<tabs::test::MockVerticalTabStripStateController>(
            mock_browser_window_interface_);
    EXPECT_CALL(*vertical_tab_strip_controller_, ShouldDisplayVerticalTabs)
        .WillRepeatedly(testing::Return(false));

    // Action items like ToggleOrganizerPanel are tested in interactive ui
    // tests.
    controller_ = std::make_unique<OrganizerPanelController>(
        mock_browser_window_interface_, /*root_action_item=*/nullptr);
    panel_view_ = std::make_unique<TestOrganizerPanelView>(
        mock_browser_window_interface_);
    controller_->RegisterPanelView(panel_view_.get());
  }

  void TearDown() override {
    if (controller_) {
      controller_->UnregisterPanelView(panel_view_.get());
    }
    panel_view_.reset();
    controller_.reset();
    vertical_tab_strip_controller_.reset();
    animation_controller_.reset();
    WebUIContentsPreloadManager::GetInstance()->ReenableNavigationForTesting();
    testing::Test::TearDown();
  }

  OrganizerPanelController* controller() { return controller_.get(); }

 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  std::unique_ptr<BrowserAnimationController> animation_controller_;
  std::unique_ptr<tabs::test::MockVerticalTabStripStateController>
      vertical_tab_strip_controller_;
  std::unique_ptr<OrganizerPanelController> controller_;
  std::unique_ptr<TestOrganizerPanelView> panel_view_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  MockBrowserWindowInterface mock_browser_window_interface_;
};

TEST_F(OrganizerPanelControllerTest, Initial) {
  EXPECT_FALSE(controller()->IsOrganizerPanelVisible());
}

TEST_F(OrganizerPanelControllerTest, OrganizerPanelEnabled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  controller()->SetOrganizerVisible(true);
  EXPECT_TRUE(controller()->IsOrganizerPanelVisible());
  EXPECT_EQ(1, user_action_tester.GetActionCount("OrganizerPanel.Open"));
  EXPECT_EQ(0, user_action_tester.GetActionCount("OrganizerPanel.Close"));
  histogram_tester.ExpectTotalCount("Tabs.Organizer.PanelDisplayedDuration", 0);

  controller()->SetOrganizerVisible(false);
  EXPECT_FALSE(controller()->IsOrganizerPanelVisible());
  EXPECT_EQ(1, user_action_tester.GetActionCount("OrganizerPanel.Open"));
  EXPECT_EQ(1, user_action_tester.GetActionCount("OrganizerPanel.Close"));
  histogram_tester.ExpectTotalCount("Tabs.Organizer.PanelDisplayedDuration", 1);
}

TEST_F(OrganizerPanelControllerTest, Subscription) {
  UNCALLED_MOCK_CALLBACK(OrganizerPanelController::StateChangedCallback,
                         callback);
  const auto subscription =
      controller()->RegisterOnStateChanged(callback.Get());

  EXPECT_CALL_IN_SCOPE(callback, Run, controller()->SetOrganizerVisible(true));
  EXPECT_TRUE(controller()->IsOrganizerPanelVisible());

  // Setting to same value should not trigger a notification.
  controller()->SetOrganizerVisible(true);
}

TEST_F(OrganizerPanelControllerTest, LazyWebContentsInitializationAndReuse) {
  EXPECT_EQ(controller()->web_contents(), nullptr);
  EXPECT_EQ(controller()->site_engagement_helper(), nullptr);
  controller()->SetOrganizerVisible(true);
  content::WebContents* const web_contents = controller()->web_contents();
  EXPECT_NE(web_contents, nullptr);
  EXPECT_NE(controller()->site_engagement_helper(), nullptr);

  controller()->SetOrganizerVisible(false);
  EXPECT_EQ(controller()->web_contents(), web_contents);
  EXPECT_NE(controller()->site_engagement_helper(), nullptr);

  controller()->SetOrganizerVisible(true);
  EXPECT_EQ(controller()->web_contents(), web_contents);
  EXPECT_NE(controller()->site_engagement_helper(), nullptr);
}

TEST_F(OrganizerPanelControllerTest, ShowUIIgnoresClosedPanel) {
  base::HistogramTester histogram_tester;

  controller()->ShowUI();

  controller()->SetOrganizerVisible(true);
  controller()->CloseUI();
  EXPECT_FALSE(controller()->IsOrganizerPanelVisible());
  controller()->ShowUI();

  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix("Tabs.Organizer.TimeToShow"),
      testing::IsEmpty());
}

TEST_F(OrganizerPanelControllerTest, ResizingBlocksOpenAndMetrics) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*vertical_tab_strip_controller_, IsResizing())
      .WillOnce(testing::Return(true));

  controller()->SetOrganizerVisible(true);
  EXPECT_FALSE(controller()->IsOrganizerPanelVisible());
  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix("Tabs.Organizer.Section."),
      testing::IsEmpty());
}

TEST_F(OrganizerPanelControllerTest, RecordsSectionStateMetricsOnOpen) {
  base::HistogramTester histogram_tester;

  controller()->SetOrganizerVisible(true);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.Section.OpenTabs.ExpandedStateOnOpen", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.Section.OpenTabs.ShowAllStateOnOpen", false, 1);
  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix("Tabs.Organizer.Section."),
      testing::UnorderedElementsAre(
          testing::Pair("Tabs.Organizer.Section.OpenTabs.ExpandedStateOnOpen",
                        1),
          testing::Pair("Tabs.Organizer.Section.OpenTabs.ShowAllStateOnOpen",
                        1),
          testing::Pair(
              "Tabs.Organizer.Section.RecentlyClosed.ExpandedStateOnOpen", 1),
          testing::Pair(
              "Tabs.Organizer.Section.RecentlyClosed.ShowAllStateOnOpen", 1),
          testing::Pair("Tabs.Organizer.Section.TabGroups.ExpandedStateOnOpen",
                        1),
          testing::Pair("Tabs.Organizer.Section.TabGroups.ShowAllStateOnOpen",
                        1)));

  // Re-opening with updated prefs records the new values without double-logging
  // on redundant show or close calls.
  controller()->SetOrganizerVisible(true);
  controller()->SetOrganizerVisible(false);

  organizer::SetSectionExpanded(*profile_.GetPrefs(),
                                organizer_panel::mojom::SectionId::kOpenTabs,
                                false);
  organizer::SetSectionShowAll(
      *profile_.GetPrefs(), organizer_panel::mojom::SectionId::kOpenTabs, true);

  controller()->SetOrganizerVisible(true);
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.Section.OpenTabs.ExpandedStateOnOpen", false, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.Section.OpenTabs.ShowAllStateOnOpen", true, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.OpenTabs.ExpandedStateOnOpen", 2);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.OpenTabs.ShowAllStateOnOpen", 2);
}

TEST_F(OrganizerPanelControllerTest,
       CrossDeviceTabsMetricsRequireFeatureAndSignIn) {
  base::HistogramTester histogram_tester;

  // Feature enabled while signed out does not record CrossDeviceTabs.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({organizer_panel::kOrganizerPanel,
                                   organizer_panel::kOrganizerPanelForeignTabs},
                                  {});
    controller()->SetOrganizerVisible(true);
    controller()->SetOrganizerVisible(false);
  }

  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(&profile_), "user@example.com",
      signin::ConsentLevel::kSignin);

  // Feature disabled while signed in does not record CrossDeviceTabs.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(organizer_panel::kOrganizerPanel);
    controller()->SetOrganizerVisible(true);
    controller()->SetOrganizerVisible(false);
  }

  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.CrossDeviceTabs.ExpandedStateOnOpen", 0);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.CrossDeviceTabs.ShowAllStateOnOpen", 0);

  // Feature enabled while signed in records CrossDeviceTabs.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({organizer_panel::kOrganizerPanel,
                                 organizer_panel::kOrganizerPanelForeignTabs},
                                {});
  controller()->SetOrganizerVisible(true);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.Section.CrossDeviceTabs.ExpandedStateOnOpen", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.Section.CrossDeviceTabs.ShowAllStateOnOpen", false, 1);
}

TEST_F(OrganizerPanelControllerTest,
       IncognitoSkipsRecentlyClosedAndCrossDeviceMetrics) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({organizer_panel::kOrganizerPanel,
                                 organizer_panel::kOrganizerPanelForeignTabs},
                                {});
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(&profile_), "user@example.com",
      signin::ConsentLevel::kSignin);

  Profile* const incognito_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_CALL(mock_browser_window_interface_, GetProfile())
      .WillRepeatedly(testing::Return(incognito_profile));

  base::HistogramTester histogram_tester;
  controller()->SetOrganizerVisible(true);

  histogram_tester.ExpectUniqueSample(
      "Tabs.Organizer.Section.OpenTabs.ExpandedStateOnOpen", true, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.RecentlyClosed.ExpandedStateOnOpen", 0);
  histogram_tester.ExpectTotalCount(
      "Tabs.Organizer.Section.CrossDeviceTabs.ExpandedStateOnOpen", 0);
}

TEST_F(OrganizerPanelControllerTest, RecordsCloseMetricsOnHide) {
  base::HistogramTester histogram_tester;

  // Closing without actions records kNoAction and 0 tabs closed.
  controller()->SetOrganizerVisible(true);
  controller()->SetOrganizerVisible(false);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kNoAction, 1);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     0, 1);

  // Subsequent actions update close action (last wins) and accumulate closed
  // tab counts.
  controller()->SetOrganizerVisible(true);
  controller()->SetCloseAction(OrganizerPanelCloseAction::kClosedTab);
  controller()->IncrementNumTabsClosed(1);
  controller()->IncrementNumTabsClosed(2);
  controller()->SetCloseAction(OrganizerPanelCloseAction::kSwitchToTab);
  controller()->SetOrganizerVisible(false);
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.CloseAction", OrganizerPanelCloseAction::kSwitchToTab, 1);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kClosedTab, 0);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     3, 1);

  // Re-opening and closing without actions resets both metrics.
  controller()->SetOrganizerVisible(true);
  controller()->SetOrganizerVisible(false);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kNoAction, 2);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     0, 2);
}

TEST_F(OrganizerPanelControllerTest, IgnoresCloseMetricUpdatesWhileHidden) {
  base::HistogramTester histogram_tester;

  controller()->SetCloseAction(OrganizerPanelCloseAction::kSwitchToTab);
  controller()->IncrementNumTabsClosed(2);

  controller()->SetOrganizerVisible(true);
  controller()->SetOrganizerVisible(false);

  histogram_tester.ExpectUniqueSample("Tabs.Organizer.CloseAction",
                                      OrganizerPanelCloseAction::kNoAction, 1);
  histogram_tester.ExpectUniqueSample("Tabs.Organizer.NumTabsClosedPerInstance",
                                      0, 1);
}

TEST_F(OrganizerPanelControllerTest,
       RecordsCloseMetricsOnDestructionWhileOpen) {
  base::HistogramTester histogram_tester;

  controller()->SetOrganizerVisible(true);
  controller()->SetCloseAction(OrganizerPanelCloseAction::kOpenTabGroup);
  controller()->IncrementNumTabsClosed(2);

  histogram_tester.ExpectTotalCount("Tabs.Organizer.CloseAction", 0);
  histogram_tester.ExpectTotalCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                    0);

  controller_->UnregisterPanelView(panel_view_.get());
  controller_.reset();

  histogram_tester.ExpectUniqueSample("Tabs.Organizer.CloseAction",
                                      OrganizerPanelCloseAction::kOpenTabGroup,
                                      1);
  histogram_tester.ExpectUniqueSample("Tabs.Organizer.NumTabsClosedPerInstance",
                                      2, 1);
}

TEST_F(OrganizerPanelControllerTest,
       SkipsCloseMetricsOnDestructionWhileClosed) {
  base::HistogramTester histogram_tester;

  controller()->SetOrganizerVisible(true);
  controller()->SetOrganizerVisible(false);

  histogram_tester.ExpectTotalCount("Tabs.Organizer.CloseAction", 1);
  histogram_tester.ExpectTotalCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                    1);

  controller_->UnregisterPanelView(panel_view_.get());
  controller_.reset();

  histogram_tester.ExpectTotalCount("Tabs.Organizer.CloseAction", 1);
  histogram_tester.ExpectTotalCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                    1);
}

TEST_F(OrganizerPanelControllerTest, TracksDisplayedDurationPerOpenSession) {
  EXPECT_EQ(std::nullopt, controller()->GetDisplayedDuration());

  // Idle time before opening (e.g., while preloaded) does not accumulate.
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_EQ(std::nullopt, controller()->GetDisplayedDuration());

  controller()->SetOrganizerVisible(true);
  task_environment_.FastForwardBy(base::Milliseconds(250));
  EXPECT_EQ(base::Milliseconds(250), controller()->GetDisplayedDuration());

  controller()->SetOrganizerVisible(false);
  EXPECT_EQ(std::nullopt, controller()->GetDisplayedDuration());

  task_environment_.FastForwardBy(base::Seconds(10));
  controller()->SetOrganizerVisible(true);
  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(base::Milliseconds(100), controller()->GetDisplayedDuration());
}

TEST_F(OrganizerPanelControllerTest,
       SnapHideAnimationDoesNotNotifyStateChanged) {
  auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  controller()->SetOrganizerVisible(true, /*immediate=*/true);

  UNCALLED_MOCK_CALLBACK(OrganizerPanelController::StateChangedCallback,
                         callback);
  const auto subscription =
      controller()->RegisterOnStateChanged(callback.Get());

  EXPECT_CALL_IN_SCOPE(callback, Run, controller()->SetOrganizerVisible(false));
  EXPECT_TRUE(animation_controller_->IsAnimating(
      OrganizerPanelAnimations::kOrganizerPanel));

  // Snapping an already-hidden panel finishes the hide animation without
  // re-notifying state-change observers.
  controller()->SetOrganizerVisible(false, /*immediate=*/true);
  EXPECT_FALSE(animation_controller_->IsAnimating(
      OrganizerPanelAnimations::kOrganizerPanel));
  EXPECT_EQ(std::optional<double>(0.0),
            animation_controller_->GetCurrentValue(
                OrganizerPanelAnimations::kOrganizerPanel,
                OrganizerPanelAnimations::kVisibleWidth));
}

// Test suite that ensures that the panel gets parented to the tray and the
// vertical tab strip if the tab strip is enabled.
class OrganizerPanelControllerMovePanelTest
    : public organizer_panel::test::OrganizerPanelTestBase {
 public:
  OrganizerPanelControllerMovePanelTest() {
    feature_list_.InitAndEnableFeature(organizer_panel::kOrganizerPanel);
  }
  ~OrganizerPanelControllerMovePanelTest() override = default;

  virtual bool StartInVerticalTabStrip() const { return true; }

  void BeforeSetPanel() override {
    SetTabstripProperties(StartInVerticalTabStrip(), false, true,
                          organizer_panel::kOrganizerPanelMinWidth);
  }

  auto ConfigureVerticalTabStrip(
      bool enabled,
      bool collapsed = false,
      bool expand_on_hover = true,
      int uncollapsed_width = organizer_panel::kOrganizerPanelMinWidth) {
    return Do([=, this]() {
             vertical_tab_strip_controller_->NotifyModeWillChange();
             SetTabstripProperties(enabled, collapsed, expand_on_hover,
                                   uncollapsed_width);
             vertical_tab_strip_controller_->NotifyModeChanged();
           })
        .SetDescription("ConfigureVerticalTabstrip()");
  }

  auto ExpectPanel(bool in_tab_strip) {
    auto steps = Steps(
        WaitForShow(kOrganizerPanelElementId),
        CheckView(
            kOrganizerPanelElementId,
            [this, in_tab_strip](views::View* view) {
              return (in_tab_strip ? static_cast<views::View*>(tab_strip())
                                   : tray_view())
                  ->Contains(view);
            },
            true),
        CheckResult(
            [this]() {
              return state_controller_
                  ->IsOrganizerPanelEmbeddedInVerticalTabStrip();
            },
            in_tab_strip));
    AddDescriptionPrefix(steps, "ExpectPanel");
    return steps;
  }

  views::View* GetExpectedParent(bool expect_tab_strip) {
    if (expect_tab_strip) {
      return tab_strip();
    }
    return tray_view();
  }

 private:
  void SetTabstripProperties(bool enabled,
                             bool collapsed,
                             bool expand_on_hover,
                             int uncollapsed_width) {
    EXPECT_CALL(*vertical_tab_strip_controller_, ShouldDisplayVerticalTabs)
        .WillRepeatedly(testing::Return(enabled));
    EXPECT_CALL(*vertical_tab_strip_controller_, IsCollapsed)
        .WillRepeatedly(testing::Return(collapsed));
    EXPECT_CALL(*vertical_tab_strip_controller_, IsExpandOnHoverEnabled)
        .WillRepeatedly(testing::Return(expand_on_hover));
    EXPECT_CALL(*vertical_tab_strip_controller_, GetUncollapsedWidth)
        .WillRepeatedly(testing::Return(uncollapsed_width));
  }

  base::test::ScopedFeatureList feature_list_;
};

TEST_F(OrganizerPanelControllerMovePanelTest, HorizontalTabStrip) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(false), TogglePanel(),
                  SetAnimationValue(1.0), ExpectPanel(false));
}

TEST_F(OrganizerPanelControllerMovePanelTest,
       LargeUncollapsedVerticalTabStrip) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(true), TogglePanel(),
                  SetAnimationValue(1.0), ExpectPanel(true));
}

TEST_F(OrganizerPanelControllerMovePanelTest,
       SmallUncollapsedVerticalTabStrip) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(
                      true, false, true,
                      organizer_panel::kOrganizerPanelMinWidth -
                          (organizer_panel::kOrganizerPanelMinOverlap + 10)),
                  TogglePanel(), SetAnimationValue(1.0), ExpectPanel(false));
}

TEST_F(OrganizerPanelControllerMovePanelTest,
       CollapsedVerticalTabStripWithExpandOnHover) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(true, true, true), TogglePanel(),
                  SetAnimationValue(1.0), ExpectPanel(true));
}

TEST_F(OrganizerPanelControllerMovePanelTest,
       CollapsedVerticalTabStripWithoutExpandOnHover) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(true, true, false), TogglePanel(),
                  SetAnimationValue(1.0), ExpectPanel(false));
}

TEST_F(OrganizerPanelControllerMovePanelTest,
       NotifiesStateChangedWhenLocationChangesWhileHidden) {
  ASSERT_FALSE(state_controller_->IsOrganizerPanelVisible());
  ASSERT_EQ(OrganizerPanelLocation::kVerticalTabStrip,
            state_controller_->GetCurrentOrganizerPanelLocation());

  UNCALLED_MOCK_CALLBACK(OrganizerPanelController::StateChangedCallback,
                         callback);
  const auto subscription =
      state_controller_->RegisterOnStateChanged(callback.Get());

  EXPECT_CALL_IN_SCOPE(callback, Run, {
    vertical_tab_strip_controller_->NotifyModeWillChange();
    EXPECT_CALL(*vertical_tab_strip_controller_, ShouldDisplayVerticalTabs)
        .WillRepeatedly(testing::Return(false));
    vertical_tab_strip_controller_->NotifyModeChanged();
  });
  EXPECT_EQ(OrganizerPanelLocation::kOrganizerTray,
            state_controller_->GetCurrentOrganizerPanelLocation());

  // Re-notifying with the same location should not trigger another callback.
  vertical_tab_strip_controller_->NotifyModeChanged();
}

class OrganizerPanelControllerConfigurationTest
    : public OrganizerPanelControllerMovePanelTest,
      public testing::WithParamInterface<bool> {
 public:
  OrganizerPanelControllerConfigurationTest() = default;
  ~OrganizerPanelControllerConfigurationTest() override = default;

  bool StartInVerticalTabStrip() const override { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(,
                         OrganizerPanelControllerConfigurationTest,
                         testing::Bool(),
                         [](testing::TestParamInfo<bool> v) {
                           return v.param ? "Vertical" : "Horizontal";
                         });

TEST_P(OrganizerPanelControllerConfigurationTest, PanelStartsInCorrectPlace) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId), TogglePanel(),
                  SetAnimationValue(1.0),
                  ExpectPanel(StartInVerticalTabStrip()));
}

TEST_P(OrganizerPanelControllerConfigurationTest, PanelMoved) {
  RunTestSequence(EnsureNotPresent(kOrganizerPanelElementId),
                  ConfigureVerticalTabStrip(!StartInVerticalTabStrip()),
                  TogglePanel(), SetAnimationValue(1.0),
                  ExpectPanel(!StartInVerticalTabStrip()));
}

namespace {

class FakeOrganizerPanelHostDelegate : public OrganizerPanelHostDelegate {
 public:
  FakeOrganizerPanelHostDelegate() = default;
  ~FakeOrganizerPanelHostDelegate() override = default;

  OrganizerPanelLocation GetCurrentLocation() const override {
    return location_;
  }

  bool UpdateHostLocation(OrganizerPanelLocation preferred_location) override {
    if (location_ == preferred_location) {
      return false;
    }
    location_ = preferred_location;
    return true;
  }

  bool CanAttachWebContents() const override { return can_attach_; }

  void AttachWebContents(content::WebContents* web_contents) override {
    attached_web_contents_ = web_contents;
  }

  void set_can_attach(bool can_attach) { can_attach_ = can_attach; }
  content::WebContents* attached_web_contents() {
    return attached_web_contents_;
  }

 private:
  OrganizerPanelLocation location_ = OrganizerPanelLocation::kNone;
  bool can_attach_ = true;
  raw_ptr<content::WebContents> attached_web_contents_ = nullptr;
};

}  // namespace

// Tests that OrganizerPanelController operates cleanly with a custom
// OrganizerPanelHostDelegate without BrowserElementsViews or
// OrganizerPanelView.
class OrganizerPanelControllerHostDelegateTest : public testing::Test {
 public:
  OrganizerPanelControllerHostDelegateTest() {
    feature_list_.InitAndEnableFeature(organizer_panel::kOrganizerPanel);
  }
  ~OrganizerPanelControllerHostDelegateTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();
    WebUIContentsPreloadManager::GetInstance()->DisableNavigationForTesting();

    EXPECT_CALL(browser_, GetUnownedUserDataHost)
        .WillRepeatedly(testing::ReturnRef(unowned_user_data_host_));
    EXPECT_CALL(browser_, GetProfile())
        .WillRepeatedly(testing::Return(&profile_));
    EXPECT_CALL(browser_, GetType())
        .WillRepeatedly(testing::Return(BrowserWindowInterface::TYPE_NORMAL));

    animation_controller_ =
        std::make_unique<BrowserAnimationController>(browser_);
    animation_controller_->AddAnimationProvider(
        std::make_unique<OrganizerPanelAnimations>());

    vertical_tab_strip_controller_ = std::make_unique<
        testing::NiceMock<tabs::test::MockVerticalTabStripStateController>>(
        browser_);
    SetVerticalTabStripState(/*enabled=*/false, /*collapsed=*/false,
                             /*expand_on_hover=*/true,
                             organizer_panel::kOrganizerPanelMinWidth);

    controller_ = std::make_unique<OrganizerPanelController>(
        browser_, /*root_action_item=*/nullptr);
  }

  void TearDown() override {
    if (controller_) {
      controller_->SetHostDelegate(nullptr);
      controller_.reset();
    }
    vertical_tab_strip_controller_.reset();
    animation_controller_.reset();
    WebUIContentsPreloadManager::GetInstance()->ReenableNavigationForTesting();
    testing::Test::TearDown();
  }

  void SetVerticalTabStripState(bool enabled,
                                bool collapsed,
                                bool expand_on_hover,
                                int uncollapsed_width) {
    ON_CALL(*vertical_tab_strip_controller_, ShouldDisplayVerticalTabs)
        .WillByDefault(testing::Return(enabled));
    ON_CALL(*vertical_tab_strip_controller_, IsCollapsed)
        .WillByDefault(testing::Return(collapsed));
    ON_CALL(*vertical_tab_strip_controller_, IsExpandOnHoverEnabled)
        .WillByDefault(testing::Return(expand_on_hover));
    ON_CALL(*vertical_tab_strip_controller_, GetUncollapsedWidth)
        .WillByDefault(testing::Return(uncollapsed_width));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  gfx::AnimationTestApi::RenderModeResetter rich_animation_mode_{
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED)};
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<BrowserAnimationController> animation_controller_;
  std::unique_ptr<
      testing::NiceMock<tabs::test::MockVerticalTabStripStateController>>
      vertical_tab_strip_controller_;
  FakeOrganizerPanelHostDelegate delegate_;
  std::unique_ptr<OrganizerPanelController> controller_;
};

TEST_F(OrganizerPanelControllerHostDelegateTest,
       CustomHostDelegateHostsWebContentsWithoutViews) {
  UNCALLED_MOCK_CALLBACK(OrganizerPanelController::StateChangedCallback,
                         callback);
  const auto subscription = controller_->RegisterOnStateChanged(callback.Get());

  EXPECT_EQ(OrganizerPanelLocation::kNone,
            controller_->GetCurrentOrganizerPanelLocation());

  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetHostDelegate(&delegate_));
  EXPECT_EQ(OrganizerPanelLocation::kOrganizerTray,
            controller_->GetCurrentOrganizerPanelLocation());
  EXPECT_EQ(nullptr, controller_->web_contents());
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());

  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetOrganizerVisible(true));
  ASSERT_NE(nullptr, controller_->web_contents());
  EXPECT_EQ(controller_->web_contents(), delegate_.attached_web_contents());
  EXPECT_EQ(&browser_,
            webui::GetBrowserWindowInterface(controller_->web_contents()));
  EXPECT_EQ(OrganizerPanelAnimations::kShowInTray,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  content::WebContents* const initial_contents = controller_->web_contents();
  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetOrganizerVisible(false));
  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetOrganizerVisible(true));
  EXPECT_EQ(initial_contents, controller_->web_contents());
  EXPECT_EQ(initial_contents, delegate_.attached_web_contents());

  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetHostDelegate(nullptr));
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
  EXPECT_EQ(OrganizerPanelLocation::kNone,
            controller_->GetCurrentOrganizerPanelLocation());
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       CustomHostDelegateUpdatesLocationOnVerticalTabStripChanges) {
  controller_->SetHostDelegate(&delegate_);
  ASSERT_EQ(OrganizerPanelLocation::kOrganizerTray,
            controller_->GetCurrentOrganizerPanelLocation());

  // Switch to wide vertical tab strip while hidden: notifies state changed and
  // updates location to kVerticalTabStrip without BrowserElementsViews.
  UNCALLED_MOCK_CALLBACK(OrganizerPanelController::StateChangedCallback,
                         callback);
  const auto subscription = controller_->RegisterOnStateChanged(callback.Get());

  EXPECT_CALL_IN_SCOPE(callback, Run, {
    SetVerticalTabStripState(/*enabled=*/true, /*collapsed=*/false,
                             /*expand_on_hover=*/true,
                             organizer_panel::kOrganizerPanelMinWidth);
    vertical_tab_strip_controller_->NotifyModeChanged();
  });
  EXPECT_EQ(OrganizerPanelLocation::kVerticalTabStrip,
            controller_->GetCurrentOrganizerPanelLocation());

  // Opening now uses the vertical-strip embedded motion.
  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetOrganizerVisible(true));
  EXPECT_TRUE(controller_->IsOrganizerPanelEmbeddedInVerticalTabStrip());
  EXPECT_EQ(OrganizerPanelAnimations::kShowInVerticalTabs,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  // Shrinking vertical tab strip width below threshold moves host back to
  // kOrganizerTray and immediately closes the visible panel.
  EXPECT_CALL_IN_SCOPE(callback, Run, {
    SetVerticalTabStripState(
        /*enabled=*/true, /*collapsed=*/false, /*expand_on_hover=*/true,
        organizer_panel::kOrganizerPanelMinWidth -
            (organizer_panel::kOrganizerPanelMinOverlap + 10));
    vertical_tab_strip_controller_->NotifyCollapseChanged(
        tabs::VerticalTabStripCollapseState::kExpanded);
  });
  EXPECT_EQ(OrganizerPanelLocation::kOrganizerTray,
            controller_->GetCurrentOrganizerPanelLocation());
  EXPECT_FALSE(controller_->IsOrganizerPanelVisible());

  // Re-opening in narrow vertical strip uses expand-from-vertical motion.
  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetOrganizerVisible(true));
  EXPECT_FALSE(controller_->IsOrganizerPanelEmbeddedInVerticalTabStrip());
  EXPECT_EQ(OrganizerPanelAnimations::kShowExpandFromVerticalTabs,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  EXPECT_CALL_IN_SCOPE(callback, Run, controller_->SetHostDelegate(nullptr));
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       SetHostDelegateSwitchesBetweenDefaultPanelViewAndCustomDelegate) {
  TestOrganizerPanelView panel_view(browser_);
  controller_->RegisterPanelView(&panel_view);
  base::ScopedClosureRunner unregister_panel_view(
      base::BindOnce(&OrganizerPanelController::UnregisterPanelView,
                     base::Unretained(controller_.get()), &panel_view));
  controller_->SetOrganizerVisible(true);
  content::WebContents* const contents = controller_->web_contents();
  ASSERT_NE(nullptr, contents);
  EXPECT_EQ(contents, panel_view.attached_web_contents());

  controller_->SetHostDelegate(&delegate_);
  EXPECT_EQ(nullptr, panel_view.attached_web_contents());
  EXPECT_EQ(contents, delegate_.attached_web_contents());
  EXPECT_EQ(OrganizerPanelLocation::kOrganizerTray,
            controller_->GetCurrentOrganizerPanelLocation());

  controller_->SetHostDelegate(nullptr);
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
  EXPECT_EQ(contents, panel_view.attached_web_contents());
  EXPECT_EQ(OrganizerPanelLocation::kNone,
            controller_->GetCurrentOrganizerPanelLocation());

  controller_->SetOrganizerVisible(false);
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       SetHostDelegateWhileVisibleUpdatesShowStateAndMotion) {
  SetVerticalTabStripState(/*enabled=*/true, /*collapsed=*/false,
                           /*expand_on_hover=*/true,
                           organizer_panel::kOrganizerPanelMinWidth);

  controller_->SetOrganizerVisible(true);
  EXPECT_FALSE(controller_->has_pending_show_metric_for_testing());
  EXPECT_EQ(OrganizerPanelAnimations::kShowExpandFromVerticalTabs,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  controller_->SetHostDelegate(&delegate_);
  ASSERT_NE(nullptr, controller_->web_contents());
  EXPECT_EQ(controller_->web_contents(), delegate_.attached_web_contents());
  EXPECT_EQ(OrganizerPanelLocation::kVerticalTabStrip,
            controller_->GetCurrentOrganizerPanelLocation());
  EXPECT_TRUE(controller_->has_pending_show_metric_for_testing());
  EXPECT_EQ(OrganizerPanelAnimations::kShowInVerticalTabs,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  // Switching back to the unready default manager clears stale show metrics and
  // reconciles the animation motion back to the non-embedded location.
  controller_->SetHostDelegate(nullptr);
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
  EXPECT_FALSE(controller_->has_pending_show_metric_for_testing());
  EXPECT_EQ(OrganizerPanelAnimations::kShowExpandFromVerticalTabs,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       SetHostDelegateWhileVisiblePreservesUnchangedAnimationMotion) {
  controller_->SetOrganizerVisible(true);
  ASSERT_EQ(OrganizerPanelAnimations::kShowInTray,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));

  bool animation_restarted_or_canceled = false;
  const auto subscription = animation_controller_->Subscribe(
      OrganizerPanelAnimations::kOrganizerPanel,
      base::BindRepeating(
          [](bool* restarted_or_canceled, const BrowserAnimationController*,
             BrowserAnimationUpdate update) {
            if (update == BrowserAnimationUpdate::kStarted ||
                update == BrowserAnimationUpdate::kCanceled) {
              *restarted_or_canceled = true;
            }
          },
          &animation_restarted_or_canceled));

  // Switching from kNone to kOrganizerTray in horizontal mode keeps kShowInTray
  // running without canceling or restarting it.
  controller_->SetHostDelegate(&delegate_);
  EXPECT_EQ(OrganizerPanelLocation::kOrganizerTray,
            controller_->GetCurrentOrganizerPanelLocation());
  EXPECT_EQ(OrganizerPanelAnimations::kShowInTray,
            animation_controller_->GetCurrentMotion(
                OrganizerPanelAnimations::kOrganizerPanel));
  EXPECT_FALSE(animation_restarted_or_canceled);
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       DestructionDetachesWebContentsFromHostDelegate) {
  controller_->SetHostDelegate(&delegate_);
  controller_->SetOrganizerVisible(true);
  ASSERT_NE(nullptr, delegate_.attached_web_contents());

  controller_.reset();
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
}

TEST_F(OrganizerPanelControllerHostDelegateTest,
       CustomHostDelegateNotReadySkipsWebContentsCreationAndShowUI) {
  base::HistogramTester histogram_tester;
  delegate_.set_can_attach(false);
  controller_->SetHostDelegate(&delegate_);

  controller_->SetOrganizerVisible(true);
  EXPECT_TRUE(controller_->IsOrganizerPanelVisible());
  EXPECT_EQ(nullptr, controller_->web_contents());
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());

  controller_->ShowUI();
  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix("Tabs.Organizer.TimeToShow"),
      testing::IsEmpty());

  // Once the host becomes ready, re-opening creates and attaches WebContents.
  delegate_.set_can_attach(true);
  controller_->SetOrganizerVisible(false);
  controller_->SetOrganizerVisible(true);
  ASSERT_NE(nullptr, controller_->web_contents());
  EXPECT_EQ(controller_->web_contents(), delegate_.attached_web_contents());

  controller_->SetHostDelegate(nullptr);
  EXPECT_EQ(nullptr, delegate_.attached_web_contents());
}
