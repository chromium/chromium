// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/data_sharing/data_sharing_bubble_controller.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/webui/data_sharing/data_sharing_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/collaboration/public/collaboration_controller_delegate.h"
#include "components/data_sharing/public/features.h"
#include "components/data_sharing/public/group_data.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()

  TestBrowserElements(BrowserWindowInterface& browser, views::Widget* widget)
      : BrowserElements(browser), widget_(widget) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override {
    return widget_ ? views::ElementTrackerViews::GetContextForWidget(widget_)
                   : ui::ElementContext();
  }

 private:
  raw_ptr<views::Widget> widget_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class DataSharingBubbleControllerTest : public ChromeViewsTestBase {
 public:
  DataSharingBubbleControllerTest() {
    feature_list_.InitAndEnableFeature(
        data_sharing::features::kDataSharingFeature);
  }

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    WebUIContentsPreloadManager::GetInstance()->ReenableNavigationForTesting();

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<tab_groups::FakeTabGroupSyncService>();
        }));
    profile_ = profile_builder.Build();

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, GetWindow()).WillByDefault(Return(&test_window_));
    ON_CALL(std::as_const(browser_), GetWindow())
        .WillByDefault(Return(&test_window_));

    delegate_.SetBrowserWindowInterface(&browser_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&delegate_, profile_.get());
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(std::as_const(browser_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));

    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    anchor_widget_->SetBounds(gfx::Rect(100, 100, 800, 600));
    anchor_widget_->Show();

    browser_elements_ =
        std::make_unique<TestBrowserElements>(browser_, anchor_widget_.get());
    controller_ = std::make_unique<DataSharingBubbleController>(
        &browser_, profile_.get(), tab_strip_model_.get());
  }

  void TearDown() override {
    base::WeakPtr<views::Widget> bubble_widget;
    if (auto bubble_view = controller_->BubbleViewForTesting();
        bubble_view && bubble_view->GetWidget()) {
      bubble_widget = bubble_view->GetWidget()->GetWeakPtr();
    }
    controller_->Close();
    // Avoid entering RunUntil when no widget was created; under MOCK_TIME,
    // TabStripModel's repeating timer otherwise starves idle callbacks.
    if (bubble_widget) {
      ASSERT_TRUE(base::test::RunUntil([&]() { return !bubble_widget; }));
    }
    controller_.reset();
    browser_elements_.reset();
    anchor_widget_.reset();
    tab_strip_model_.reset();
    profile_.reset();
    WebUIContentsPreloadManager::GetInstance()->DisableNavigationForTesting();
    ChromeViewsTestBase::TearDown();
  }

  tab_groups::TabGroupId AddSavedGroup() {
    const tab_groups::TabGroupId group_id =
        tab_groups::TabGroupId::GenerateNew();
    auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
    tab_groups::SavedTabGroup saved_group(
        u"Group", tab_groups::TabGroupColorId::kBlue, /*urls=*/{},
        /*position=*/std::nullopt, /*saved_guid=*/std::nullopt, group_id);
    sync_service->AddGroup(saved_group);
    return group_id;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  content::ScopedWebUIConfigRegistration config_registration_{
      std::make_unique<DataSharingUIConfig>()};
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<ui::MockBaseWindow> test_window_;
  NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<views::Widget> anchor_widget_;
  std::unique_ptr<TestBrowserElements> browser_elements_;
  std::unique_ptr<DataSharingBubbleController> controller_;
};

TEST_F(DataSharingBubbleControllerTest,
       ShareFlowReturnsEarlyWhenBrowserViewAndElementsNull) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  const tab_groups::TabGroupId group_id = AddSavedGroup();

  bool share_callback_cancelled = false;
  controller_->SetOnShareLinkRequestedCallback(base::BindOnce(
      [](bool* cancelled,
         collaboration::CollaborationControllerDelegate::Outcome outcome,
         std::optional<data_sharing::GroupToken>) {
        *cancelled =
            outcome ==
            collaboration::CollaborationControllerDelegate::Outcome::kCancel;
      },
      &share_callback_cancelled));

  controller_->Show(
      data_sharing::RequestInfo(group_id, data_sharing::FlowType::kShare));
  EXPECT_EQ(nullptr, controller_->BubbleViewForTesting());
  EXPECT_TRUE(share_callback_cancelled);
}

TEST_F(DataSharingBubbleControllerTest,
       ShareFlowFallsBackToTrackedElementWhenBrowserViewIsNull) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  const tab_groups::TabGroupId group_id = AddSavedGroup();

  views::View* const location_bar =
      anchor_widget_->GetContentsView()->AddChildView(
          std::make_unique<views::View>());
  location_bar->SetBounds(20, 10, 200, 30);
  location_bar->SetProperty(views::kElementIdentifierKey,
                            kLocationBarElementId);

  controller_->Show(
      data_sharing::RequestInfo(group_id, data_sharing::FlowType::kShare));
  ASSERT_TRUE(controller_->BubbleViewForTesting());
  EXPECT_EQ(location_bar, controller_->BubbleViewForTesting()->GetAnchorView());

  base::WeakPtr<views::Widget> bubble_widget =
      controller_->BubbleViewForTesting()->GetWidget()->GetWeakPtr();
  controller_->Close();
  EXPECT_EQ(nullptr, controller_->BubbleViewForTesting());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !bubble_widget; }));
}

TEST_F(DataSharingBubbleControllerTest,
       ModalFlowReturnsEarlyWithoutCrashWhenNativeWindowIsNull) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_FALSE(browser_.GetWindow()->GetNativeWindow());

  bool join_callback_cancelled = false;
  bool error_callback_called = false;
  controller_->SetJoinCallback(base::BindOnce(
      [](bool* cancelled,
         collaboration::CollaborationControllerDelegate::Outcome outcome) {
        *cancelled =
            outcome ==
            collaboration::CollaborationControllerDelegate::Outcome::kCancel;
      },
      &join_callback_cancelled));
  controller_->SetShowErrorDialogCallback(base::BindOnce(
      [](bool* called) { *called = true; }, &error_callback_called));

  data_sharing::GroupToken token(data_sharing::GroupId("group_id"),
                                 "access_token");
  controller_->Show(
      data_sharing::RequestInfo(token, data_sharing::FlowType::kJoin));
  EXPECT_EQ(nullptr, controller_->BubbleViewForTesting());
  EXPECT_TRUE(join_callback_cancelled);
  EXPECT_FALSE(error_callback_called);
}

}  // namespace
