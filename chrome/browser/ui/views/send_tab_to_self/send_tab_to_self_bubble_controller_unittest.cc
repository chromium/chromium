// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_util.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace send_tab_to_self {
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

class TestSendTabToSelfBubbleController : public SendTabToSelfBubbleController {
 public:
  explicit TestSendTabToSelfBubbleController(content::WebContents* web_contents)
      : SendTabToSelfBubbleController(web_contents) {}
  ~TestSendTabToSelfBubbleController() override = default;

  std::optional<EntryPointDisplayReason> GetEntryPointDisplayReason() override {
    return EntryPointDisplayReason::kOfferFeature;
  }

  std::vector<syncer::RemoteDeviceInfo> GetValidDevices() override {
    return {syncer::RemoteDeviceInfo(
        "Device_1", "device_guid_1", syncer::DeviceInfo::FormFactor::kDesktop,
        syncer::DeviceInfo::OsType::kLinux, base::Time::Now(),
        /*has_high_precision_timestamp=*/false)};
  }
};

class SendTabToSelfBubbleControllerNullBrowserViewTest
    : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    profile_ = std::make_unique<TestingProfile>();

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, GetWindow()).WillByDefault(Return(&test_window_));
    ON_CALL(std::as_const(browser_), GetWindow())
        .WillByDefault(Return(&test_window_));
    ON_CALL(browser_, GetWeakPtr())
        .WillByDefault(Return(browser_weak_factory_.GetWeakPtr()));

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
    SetWindowWidget(anchor_widget_.get());

    browser_elements_ =
        std::make_unique<TestBrowserElements>(browser_, anchor_widget_.get());

    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserCreated(&browser_);

    auto web_contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    web_contents_ = web_contents.get();
    auto tab_model = std::make_unique<tabs::TabModel>(std::move(web_contents),
                                                      tab_strip_model_.get());
    tab_strip_model_->AppendTab(std::move(tab_model), /*foreground=*/true);

    auto controller =
        std::make_unique<TestSendTabToSelfBubbleController>(web_contents_);
    controller_ = controller.get();
    web_contents_->SetUserData(SendTabToSelfBubbleController::UserDataKey(),
                               std::move(controller));
  }

  void TearDown() override {
    if (controller_ && controller_->send_tab_to_self_bubble_view() &&
        controller_->send_tab_to_self_bubble_view()->GetWidget()) {
      controller_->send_tab_to_self_bubble_view()->GetWidget()->CloseNow();
    }
    controller_ = nullptr;
    web_contents_ = nullptr;
    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserClosed(&browser_);
    browser_elements_.reset();
    SetWindowWidget(nullptr);
    anchor_widget_.reset();
    exclusive_access_manager_.reset();
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void SetWindowWidget(views::Widget* widget) {
    ON_CALL(test_window_, GetNativeWindow())
        .WillByDefault(
            Return(widget ? widget->GetNativeWindow() : gfx::NativeWindow()));
    ON_CALL(test_window_, GetBounds())
        .WillByDefault(
            Return(widget ? widget->GetWindowBoundsInScreen() : gfx::Rect()));
  }

 protected:
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<ui::MockBaseWindow> test_window_;
  NiceMock<MockBrowserWindowInterface> browser_;
  base::WeakPtrFactory<BrowserWindowInterface> browser_weak_factory_{&browser_};
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<ExclusiveAccessManager> exclusive_access_manager_;
  std::unique_ptr<views::Widget> anchor_widget_;
  std::unique_ptr<TestBrowserElements> browser_elements_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  raw_ptr<TestSendTabToSelfBubbleController> controller_ = nullptr;
};

TEST_F(SendTabToSelfBubbleControllerNullBrowserViewTest,
       AnchorsToAvatarButtonElementWhenToolbarButtonProviderIsNull) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(&browser_));

  views::View* const location_bar =
      anchor_widget_->GetContentsView()->AddChildView(
          std::make_unique<views::View>());
  location_bar->SetBounds(20, 10, 200, 30);
  location_bar->SetProperty(views::kElementIdentifierKey,
                            kLocationBarElementId);

  views::View* const avatar_button =
      anchor_widget_->GetContentsView()->AddChildView(
          std::make_unique<views::View>());
  avatar_button->SetBounds(700, 10, 32, 32);
  avatar_button->SetProperty(views::kElementIdentifierKey,
                             kToolbarAvatarButtonElementId);

  controller_->ShowBubble(ShareEntryPoint::kTabMenu);
  ASSERT_TRUE(controller_->IsBubbleShown());
  LocationBarBubbleDelegateView* const bubble_view =
      controller_->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(avatar_button, bubble_view->GetAnchorView());
}

TEST_F(SendTabToSelfBubbleControllerNullBrowserViewTest,
       FallsBackToLocationBarElementWhenAvatarButtonMissing) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(&browser_));

  views::View* const location_bar =
      anchor_widget_->GetContentsView()->AddChildView(
          std::make_unique<views::View>());
  location_bar->SetBounds(20, 10, 200, 30);
  location_bar->SetProperty(views::kElementIdentifierKey,
                            kLocationBarElementId);

  controller_->ShowBubble(ShareEntryPoint::kTabMenu);
  ASSERT_TRUE(controller_->IsBubbleShown());
  LocationBarBubbleDelegateView* const bubble_view =
      controller_->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(location_bar, bubble_view->GetAnchorView());
}

TEST_F(SendTabToSelfBubbleControllerNullBrowserViewTest,
       FallsBackToNativeWindowWhenNoTrackedElementPresent) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(&browser_));

  controller_->ShowBubble(ShareEntryPoint::kTabMenu);
  ASSERT_TRUE(controller_->IsBubbleShown());
  LocationBarBubbleDelegateView* const bubble_view =
      controller_->send_tab_to_self_bubble_view();
  ASSERT_TRUE(bubble_view);
  EXPECT_EQ(nullptr, bubble_view->GetAnchorView());
  EXPECT_EQ(gfx::GetViewForWindow(anchor_widget_->GetNativeWindow()),
            bubble_view->parent_window());
}

TEST_F(SendTabToSelfBubbleControllerNullBrowserViewTest,
       DoesNotCrashWhenNoAnchorAndNoNativeWindow) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser_));
  ASSERT_EQ(nullptr, ToolbarButtonProvider::From(&browser_));
  SetWindowWidget(nullptr);

  controller_->ShowBubble(ShareEntryPoint::kTabMenu);
  EXPECT_FALSE(controller_->IsBubbleShown());
  EXPECT_EQ(std::nullopt, controller_->entry_point());
}

}  // namespace
}  // namespace send_tab_to_self
