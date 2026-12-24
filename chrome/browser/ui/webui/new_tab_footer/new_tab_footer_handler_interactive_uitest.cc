// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_footer/new_tab_footer_handler.h"

#include <memory>
#include <utility>

#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/ui/webui/new_tab_footer/footer_context_menu.h"
#include "chrome/browser/ui/webui/new_tab_footer/mock_new_tab_footer_document.h"
#include "chrome/browser/ui/webui/new_tab_footer/new_tab_footer.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/search/ntp_features.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

class NewTabFooterHandlerInteractiveUiTest : public InProcessBrowserTest {
 public:
  NewTabFooterHandlerInteractiveUiTest() {
    feature_list_.InitWithFeatures({ntp_features::kNtpFooter}, {});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    document_.receiver_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void CreateHandler(bool is_inline) {
    handler_.reset();
    document_.receiver_.reset();
    handler_ = std::make_unique<NewTabFooterHandler>(
        mojo::PendingReceiver<new_tab_footer::mojom::NewTabFooterHandler>(),
        document_.BindAndGetRemote(),
        base::WeakPtr<TopChromeWebUIController::Embedder>(),
        NtpCustomBackgroundServiceFactory::GetForProfile(GetProfile()),
        web_contents(), is_inline);
  }

  void ResetHandler() { handler_.reset(); }

  NewTabFooterHandler& handler() { return *handler_; }

  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

#if !BUILDFLAG(IS_MAC)
  gfx::Point GetOpenMenuWidgetOrigin() {
    ui::TrackedElement* tracked_element =
        ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
            FooterContextMenu::kHideFooterIdForTesting);
    EXPECT_TRUE(tracked_element);
    if (!tracked_element) {
      return gfx::Point();
    }
    auto* menu_item = views::AsViewClass<views::MenuItemView>(
        tracked_element->AsA<views::TrackedElementViews>()->view());
    EXPECT_TRUE(menu_item);
    views::SubmenuView* submenu = menu_item->GetParentMenuItem()->GetSubmenu();
    EXPECT_TRUE(submenu);
    views::Widget* menu_widget = submenu->GetWidget();
    EXPECT_TRUE(menu_widget);
    return menu_widget->GetWindowBoundsInScreen().origin();
  }
#endif  // !BUILDFLAG(IS_MAC)

 private:
  base::test::ScopedFeatureList feature_list_;
  testing::NiceMock<MockNewTabFooterDocument> document_;
  std::unique_ptr<NewTabFooterHandler> handler_;
};

IN_PROC_BROWSER_TEST_F(NewTabFooterHandlerInteractiveUiTest,
                       ShowContextMenu_NullEmbedderNotInline_DoesNotOpenMenu) {
  CreateHandler(/*is_inline=*/false);

  handler().ShowContextMenu(gfx::Point(10, 20));
  EXPECT_FALSE(handler().HasContextMenuForTesting());
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
}

// macOS `views::MenuRunner` runs a native synchronous modal `NSMenu` loop
// rather than `views::MenuController`, so `views::MenuController`-based tests
// are skipped on macOS.
#if !BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(
    NewTabFooterHandlerInteractiveUiTest,
    ShowContextMenu_InlineFallback_OpensReplacesAndCancelsOnDestroy) {
  CreateHandler(/*is_inline=*/true);

  handler().ShowContextMenu(gfx::Point(10, 20));
  ASSERT_NE(views::MenuController::GetActiveInstance(), nullptr);
  EXPECT_TRUE(handler().HasContextMenuForTesting());
  EXPECT_NE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                FooterContextMenu::kHideFooterIdForTesting),
            nullptr);
  const gfx::Point first_origin = GetOpenMenuWidgetOrigin();

  // Calling ShowContextMenu again while open must cleanly replace the menu at
  // the new coordinates.
  handler().ShowContextMenu(gfx::Point(30, 40));
  ASSERT_NE(views::MenuController::GetActiveInstance(), nullptr);
  EXPECT_TRUE(handler().HasContextMenuForTesting());
  EXPECT_NE(ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                FooterContextMenu::kHideFooterIdForTesting),
            nullptr);
  const gfx::Point second_origin = GetOpenMenuWidgetOrigin();
  EXPECT_EQ(second_origin - first_origin, gfx::Vector2d(20, 20));

  // Destroying the handler while the menu is open must cancel it cleanly.
  ResetHandler();
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
}

IN_PROC_BROWSER_TEST_F(
    NewTabFooterHandlerInteractiveUiTest,
    ShowContextMenu_InlineFallback_EarlyReturnWhenAnotherMenuActive) {
  views::Widget* browser_widget = views::Widget::GetTopLevelWidgetForNativeView(
      web_contents()->GetNativeView());
  ASSERT_TRUE(browser_widget);

  views::Widget other_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  params.parent = browser_widget->GetNativeView();
  params.bounds = gfx::Rect(0, 0, 10, 10);
  other_widget.Init(std::move(params));

  ui::SimpleMenuModel other_menu_model(nullptr);
  other_menu_model.AddItem(1, u"Item");
  views::MenuRunner other_runner(
      &other_menu_model,
      views::MenuRunner::CONTEXT_MENU | views::MenuRunner::IS_NESTED);
  other_runner.RunMenuAt(&other_widget, nullptr, gfx::Rect(0, 0, 10, 10),
                         views::MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(other_runner.IsRunning());

  CreateHandler(/*is_inline=*/true);
  handler().ShowContextMenu(gfx::Point(10, 20));

  EXPECT_FALSE(handler().HasContextMenuForTesting());
  EXPECT_FALSE(other_runner.IsRunning());
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
  ResetHandler();
}

IN_PROC_BROWSER_TEST_F(
    NewTabFooterHandlerInteractiveUiTest,
    ShowContextMenu_InlineFallback_AppliesZoomAndContainerOffset) {
  CreateHandler(/*is_inline=*/true);

  content::HostZoomMap::SetZoomLevel(web_contents(),
                                     blink::ZoomFactorToZoomLevel(1.5));

  const gfx::Point input_point(100, 50);
  handler().ShowContextMenu(input_point);
  ASSERT_NE(views::MenuController::GetActiveInstance(), nullptr);

  ui::TrackedElement* tracked_element =
      ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
          FooterContextMenu::kHideFooterIdForTesting);
  ASSERT_TRUE(tracked_element);
  auto* menu_item = views::AsViewClass<views::MenuItemView>(
      tracked_element->AsA<views::TrackedElementViews>()->view());
  ASSERT_TRUE(menu_item);
  views::SubmenuView* submenu = menu_item->GetParentMenuItem()->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::Widget* menu_widget = submenu->GetWidget();
  ASSERT_TRUE(menu_widget);

  const gfx::Point expected_point =
      gfx::ScaleToRoundedPoint(input_point, 1.5f) +
      web_contents()->GetContainerBounds().OffsetFromOrigin();
  const gfx::Insets border_insets =
      submenu->GetScrollViewContainer()->outside_border_insets();
  const gfx::Point actual_anchor_origin =
      menu_widget->GetWindowBoundsInScreen().origin() +
      gfx::Vector2d(border_insets.left(), border_insets.top());
  EXPECT_EQ(actual_anchor_origin, expected_point);

  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);
}

#endif  // !BUILDFLAG(IS_MAC)

}  // namespace
