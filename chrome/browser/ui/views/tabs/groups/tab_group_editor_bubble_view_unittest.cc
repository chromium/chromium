// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_view.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/collaboration/collaboration_service_factory.h"
#include "chrome/browser/collaboration/messaging/messaging_backend_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/groups/ephemeral_tab_group_promotion_bubble_view.h"
#include "chrome/browser/ui/views/tabs/groups/recent_activity_bubble_dialog_view.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/collaboration/public/messaging/empty_messaging_backend_service.h"
#include "components/collaboration/public/service_status.h"
#include "components/collaboration/test_support/mock_collaboration_service.h"
#include "components/data_sharing/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/sync/base/collaboration_id.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

class TabGroupEditorBubbleViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<tab_groups::FakeTabGroupSyncService>();
        }));
    profile_builder.AddTestingFactory(
        collaboration::CollaborationServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<
              NiceMock<collaboration::MockCollaborationService>>();
          collaboration::ServiceStatus status;
          status.signin_status = collaboration::SigninStatus::kSignedIn;
          status.sync_status = collaboration::SyncStatus::kSyncEnabled;
          status.collaboration_status =
              collaboration::CollaborationStatus::kEnabledCreateAndJoin;
          ON_CALL(*service, GetServiceStatus()).WillByDefault(Return(status));
          return service;
        }));
    profile_builder.AddTestingFactory(
        collaboration::messaging::MessagingBackendServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              collaboration::messaging::EmptyMessagingBackendService>();
        }));
    profile_ = profile_builder.Build();

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));

    delegate_.SetBrowserWindowInterface(&browser_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&delegate_, profile_.get());
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(std::as_const(browser_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));

    exclusive_access_manager_ = std::make_unique<ExclusiveAccessManager>(
        &browser_, nullptr, nullptr, nullptr);

    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    anchor_widget_->SetBounds(gfx::Rect(100, 100, 800, 600));
    anchor_widget_->Show();
  }

  void TearDown() override {
    recent_activity_coordinator_.reset();
    anchor_widget_.reset();
    exclusive_access_manager_.reset();
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void AppendTab() {
    auto web_contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    auto tab_model = std::make_unique<tabs::TabModel>(std::move(web_contents),
                                                      tab_strip_model_.get());
    tab_strip_model_->AppendTab(std::move(tab_model), /*foreground=*/true);
  }

 protected:
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<ExclusiveAccessManager> exclusive_access_manager_;
  std::unique_ptr<RecentActivityBubbleCoordinator> recent_activity_coordinator_;
  std::unique_ptr<views::Widget> anchor_widget_;
};

TEST_F(TabGroupEditorBubbleViewTest, ShowsWithoutBrowserViewOrWindow) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, browser_.GetWindow());
  ASSERT_EQ(nullptr, BrowserUserEducationInterface::From(&browser_));

  AppendTab();
  const tab_groups::TabGroupId group = tab_strip_model_->AddToNewGroup({0});

  std::unique_ptr<views::Widget> widget_with_rect =
      TabGroupEditorBubbleView::Show(
          &browser_, group, anchor_widget_->GetContentsView(),
          gfx::Rect(120, 120, 80, 28), /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(widget_with_rect);
  ASSERT_TRUE(widget_with_rect->GetContentsView());
  EXPECT_TRUE(widget_with_rect->GetContentsView()->GetViewByID(
      TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_NEW_TAB_IN_GROUP));
  EXPECT_TRUE(widget_with_rect->GetContentsView()->GetViewByID(
      TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP));
  widget_with_rect->CloseNow();

  std::unique_ptr<views::Widget> widget_without_rect =
      TabGroupEditorBubbleView::Show(&browser_, group,
                                     anchor_widget_->GetContentsView(),
                                     /*anchor_rect=*/std::nullopt,
                                     /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(widget_without_rect);
  widget_without_rect->CloseNow();
}

TEST_F(TabGroupEditorBubbleViewTest,
       ShowsEphemeralPromotionBubbleWithoutBrowserView) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, BrowserUserEducationInterface::From(&browser_));

  AppendTab();
  const std::optional<tab_groups::TabGroupId> group =
      tab_strip_model_->EnterFocusMode({0});
  ASSERT_TRUE(group.has_value());
  ASSERT_TRUE(tab_strip_model_->IsEphemeralTabGroup(*group));

  std::unique_ptr<views::Widget> widget = TabGroupEditorBubbleView::Show(
      &browser_, *group, anchor_widget_->GetContentsView(),
      gfx::Rect(120, 120, 80, 28), /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(widget);
  ASSERT_TRUE(widget->widget_delegate());
  ASSERT_TRUE(widget->widget_delegate()->GetContentsView());
  EXPECT_EQ(EphemeralTabGroupPromotionBubbleView::
                kEphemeralTabGroupPromotionBubbleViewId,
            widget->widget_delegate()->GetContentsView()->GetProperty(
                views::kElementIdentifierKey));

  widget->CloseNow();
}

TEST_F(
    TabGroupEditorBubbleViewTest,
    RecentActivityPressedFallsBackWithoutBrowserViewAndGuardsAlreadyShowing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      data_sharing::features::kDataSharingFeature);

  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));

  AppendTab();
  const tab_groups::TabGroupId group = tab_strip_model_->AddToNewGroup({0});

  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);
  tab_groups::SavedTabGroup saved_group(
      u"Shared", tab_groups::TabGroupColorId::kBlue, /*urls=*/{},
      /*position=*/std::nullopt, /*saved_guid=*/std::nullopt, group);
  saved_group.SetCollaborationId(syncer::CollaborationId("collab_id"));
  sync_service->AddGroup(saved_group);

  recent_activity_coordinator_ =
      std::make_unique<RecentActivityBubbleCoordinator>(&browser_);

  const gfx::Rect explicit_anchor_rect(150, 140, 90, 30);
  std::unique_ptr<views::Widget> editor_widget = TabGroupEditorBubbleView::Show(
      &browser_, group, anchor_widget_->GetContentsView(), explicit_anchor_rect,
      /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(editor_widget);

  views::Button* const recent_activity_button =
      views::Button::AsButton(editor_widget->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_RECENT_ACTIVITY));
  ASSERT_TRUE(recent_activity_button);
  ASSERT_TRUE(recent_activity_button->GetVisible());

  ui::MouseEvent click_event(ui::EventType::kMouseReleased, gfx::PointF(),
                             gfx::PointF(), base::TimeTicks(), 0, 0);
  views::test::ButtonTestApi(recent_activity_button).NotifyClick(click_event);

  ASSERT_TRUE(recent_activity_coordinator_->IsShowing());
  RecentActivityBubbleDialogView* const activity_bubble =
      recent_activity_coordinator_->GetBubble();
  ASSERT_TRUE(activity_bubble);
  EXPECT_EQ(explicit_anchor_rect, activity_bubble->GetAnchorRect());

  // Clicking again while already showing must not crash or replace the bubble.
  views::test::ButtonTestApi(recent_activity_button).NotifyClick(click_event);
  EXPECT_TRUE(recent_activity_coordinator_->IsShowing());
  EXPECT_EQ(activity_bubble, recent_activity_coordinator_->GetBubble());

  activity_bubble->GetWidget()->CloseNow();
  editor_widget->CloseNow();
}

TEST_F(TabGroupEditorBubbleViewTest,
       RecentActivityBubbleSurvivesEditorCloseWhenAnchorViewIsNull) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      data_sharing::features::kDataSharingFeature);

  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));

  AppendTab();
  const tab_groups::TabGroupId group = tab_strip_model_->AddToNewGroup({0});

  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);
  tab_groups::SavedTabGroup saved_group(
      u"Shared", tab_groups::TabGroupColorId::kBlue, /*urls=*/{},
      /*position=*/std::nullopt, /*saved_guid=*/std::nullopt, group);
  saved_group.SetCollaborationId(syncer::CollaborationId("collab_id"));
  sync_service->AddGroup(saved_group);

  recent_activity_coordinator_ =
      std::make_unique<RecentActivityBubbleCoordinator>(&browser_);

  const gfx::Rect explicit_anchor_rect(150, 140, 90, 30);
  std::unique_ptr<views::Widget> editor_widget = TabGroupEditorBubbleView::Show(
      &browser_, group, anchor_widget_->GetContentsView(), explicit_anchor_rect,
      /*stop_context_menu_propagation=*/false);
  ASSERT_TRUE(editor_widget);

  auto* editor_bubble =
      static_cast<TabGroupEditorBubbleView*>(editor_widget->widget_delegate());
  ASSERT_TRUE(editor_bubble);
  editor_bubble->SetAnchorView(nullptr);
  ASSERT_EQ(nullptr, editor_bubble->GetAnchorView());

  views::Button* const recent_activity_button =
      views::Button::AsButton(editor_widget->GetContentsView()->GetViewByID(
          TabGroupEditorBubbleView::TAB_GROUP_HEADER_CXMENU_RECENT_ACTIVITY));
  ASSERT_TRUE(recent_activity_button);
  ASSERT_TRUE(recent_activity_button->GetVisible());

  ui::MouseEvent click_event(ui::EventType::kMouseReleased, gfx::PointF(),
                             gfx::PointF(), base::TimeTicks(), 0, 0);
  views::test::ButtonTestApi(recent_activity_button).NotifyClick(click_event);

  ASSERT_TRUE(recent_activity_coordinator_->IsShowing());
  RecentActivityBubbleDialogView* const activity_bubble =
      recent_activity_coordinator_->GetBubble();
  ASSERT_TRUE(activity_bubble);
  EXPECT_EQ(explicit_anchor_rect, activity_bubble->GetAnchorRect());
  EXPECT_EQ(anchor_widget_.get(), activity_bubble->anchor_widget());
  EXPECT_EQ(anchor_widget_.get(), activity_bubble->GetWidget()->parent());

  editor_widget->CloseNow();
  EXPECT_TRUE(recent_activity_coordinator_->IsShowing());
  EXPECT_EQ(activity_bubble, recent_activity_coordinator_->GetBubble());

  activity_bubble->GetWidget()->CloseNow();
}

}  // namespace
