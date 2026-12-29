// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/test/widget_test.h"

namespace {

const char* kTestURL = "chrome://test";
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestAnchorElementId);

}  // namespace

class Profile;

class TestWebUIController : public TopChromeWebUIController {
  WEB_UI_CONTROLLER_TYPE_DECL();
};
WEB_UI_CONTROLLER_TYPE_IMPL(TestWebUIController)

template <>
class WebUIContentsWrapperT<TestWebUIController> : public WebUIContentsWrapper {
 public:
  WebUIContentsWrapperT(const GURL& webui_url,
                        Profile* profile,
                        int task_manager_string_id,
                        bool webui_resizes_host = true,
                        bool esc_closes_ui = true,
                        bool supports_draggable_regions = false)
      : WebUIContentsWrapper(webui_url,
                             profile,
                             task_manager_string_id,
                             webui_resizes_host,
                             esc_closes_ui,
                             supports_draggable_regions,
                             "Test") {}
  void ReloadWebContents() override {}
  base::WeakPtr<WebUIContentsWrapper> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<WebUIContentsWrapper> weak_ptr_factory_{this};
};

class WebUIBubbleManagerTest : public ChromeViewsTestBase {
 public:
  WebUIBubbleManagerTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  WebUIBubbleManagerTest(const WebUIBubbleManagerTest&) = delete;
  WebUIBubbleManagerTest& operator=(const WebUIBubbleManagerTest&) = delete;
  ~WebUIBubbleManagerTest() override = default;

  // ChromeViewsTestBase:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    testing_profile_ = profile_manager_.CreateTestingProfile("Person 1");
    browser_window_interface_ = std::make_unique<MockBrowserWindowInterface>();
    ON_CALL(*browser_window_interface_, GetProfile())
        .WillByDefault(::testing::Return(testing_profile_.get()));
    ON_CALL(*browser_window_interface_, GetWindow())
        .WillByDefault(::testing::Return(&mock_base_window_));
    ON_CALL(mock_base_window_, GetNativeWindow()).WillByDefault([this]() {
      return GetContext();
    });
    ChromeViewsTestBase::SetUp();
  }

  BrowserWindowInterface* browser_window_interface() {
    return browser_window_interface_.get();
  }

 protected:
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> testing_profile_;
  std::unique_ptr<MockBrowserWindowInterface> browser_window_interface_;
  testing::NiceMock<ui::MockBaseWindow> mock_base_window_;
};

TEST_F(WebUIBubbleManagerTest, CreateWebUIBubbleDialogWithAnchorRectProvided) {
  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  ON_CALL(mock_base_window_, GetNativeWindow())
      .WillByDefault(::testing::Return(anchor_widget->GetNativeWindow()));
  auto bubble_manager = WebUIBubbleManager::Create<TestWebUIController>(
      browser_window_interface(), GURL(kTestURL), 1);
  bubble_manager->DisableCloseBubbleHelperForTesting();

  gfx::Rect anchor(666, 666, 0, 0);
  bubble_manager->ShowBubble(anchor);
  auto bubble_view = bubble_manager->bubble_view_for_testing();

  EXPECT_EQ(bubble_view->GetAnchorRect(), anchor);
}

TEST_F(WebUIBubbleManagerTest, CreateWebUIBubbleDialogWithAnchorViewProvided) {
  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  auto bubble_manager = WebUIBubbleManager::Create<TestWebUIController>(
      browser_window_interface(), GURL(kTestURL), 1);
  bubble_manager->DisableCloseBubbleHelperForTesting();

  views::View* anchor_view = anchor_widget->GetContentsView();
  bubble_manager->ShowBubble(anchor_view);
  auto bubble_view = bubble_manager->bubble_view_for_testing();

  EXPECT_EQ(bubble_view->GetAnchorView(), anchor_view);
}

TEST_F(WebUIBubbleManagerTest,
       CreateWebUIBubbleDialogWithTrackedElementProvided) {
  std::unique_ptr<views::Widget> anchor_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
  const gfx::Rect initial_bounds(100, 200, 34, 34);
  ui::test::TestElement anchor_element(
      kTestAnchorElementId,
      views::ElementTrackerViews::GetContextForWidget(anchor_widget.get()));
  anchor_element.SetNativeView(anchor_widget->GetNativeView());
  anchor_element.SetScreenBounds(initial_bounds);
  anchor_element.Show();

  auto bubble_manager = WebUIBubbleManager::Create<TestWebUIController>(
      browser_window_interface(), GURL(kTestURL), 1);
  bubble_manager->DisableCloseBubbleHelperForTesting();

  bubble_manager->ShowBubble(&anchor_element);
  auto bubble_view = bubble_manager->bubble_view_for_testing();
  EXPECT_EQ(bubble_view->GetAnchor().GetIfElement(), &anchor_element);
  EXPECT_EQ(bubble_view->GetAnchorRect(), initial_bounds);

  const gfx::Rect updated_bounds(140, 200, 34, 34);
  anchor_element.SetScreenBounds(updated_bounds);
  anchor_element.SendCustomEvent(
      views::ViewSubregionAnchor::kAnchorBoundsChangedEvent);
  EXPECT_EQ(bubble_view->GetAnchorRect(), updated_bounds);
}
