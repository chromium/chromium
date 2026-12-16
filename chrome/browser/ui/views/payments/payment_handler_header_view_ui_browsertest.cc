// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/location_bar/location_icon_view.h"
#include "chrome/browser/ui/views/payments/payment_handler_web_flow_view_controller.h"
#include "chrome/browser/ui/views/payments/payment_request_browsertest_base.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_ids.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_test_api.h"
#include "chrome/browser/ui/views/payments/payment_request_views_util.h"
#include "chrome/test/payments/payment_app_install_util.h"
#include "components/omnibox/browser/buildflags.h"
#include "components/payments/content/icon/icon_size.h"
#include "components/payments/core/features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/theme_change_waiter.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_highlight.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/animation/ink_drop_ripple.h"
#include "ui/views/background.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"

namespace payments {
namespace {

using IconInstall = test::PaymentAppInstallUtil::IconInstall;

class PaymentHandlerHeaderViewUITest : public PaymentRequestBrowserTestBase {
 public:
  void SetUpOnMainThread() override {
    PaymentRequestBrowserTestBase::SetUpOnMainThread();
    NavigateTo("/payment_handler.html");
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      {features::kPaymentRequestMandatoryPaymentAppUi,
       features::kPaymentHandlerHtmlHeadThemeColor,
       features::kPaymentHandlerCameraAccessUx,
       features::kPaymentHandlerPageInfoThemeColor}};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest,
                       HeaderHasCorrectDetails) {
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest, and wait until the PaymentHandler has loaded a
  // web-contents that has set a title.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // We always push the initial browser sheet to the stack, even if it isn't
  // shown. Since it also defines a SHEET_TITLE, we have to explicitly test the
  // front PaymentHandler view here.
  ViewStack* view_stack = test_api(dialog_view()).view_stack();

  EXPECT_TRUE(IsViewVisible(DialogViewID::CANCEL_BUTTON, view_stack->top()));
  EXPECT_FALSE(IsViewVisible(DialogViewID::BACK_BUTTON, view_stack->top()));
  EXPECT_TRUE(IsViewVisible(DialogViewID::SHEET_TITLE, view_stack->top()));

  // With kPaymentHandlerCameraAccessUx enabled the payment app icon is replaced
  // by the PageInfo LocationIconView (`kAppIconElementId`), so
  // PAYMENT_APP_HEADER_ICON is not shown.
  EXPECT_NE(
      nullptr,
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          PaymentHandlerWebFlowViewController::kAppIconElementId,
          views::ElementTrackerViews::GetContextForView(view_stack->top())));
  EXPECT_FALSE(
      IsViewVisible(DialogViewID::PAYMENT_APP_HEADER_ICON, view_stack->top()));

  EXPECT_TRUE(IsViewVisible(DialogViewID::PAYMENT_APP_OPENED_WINDOW_SHEET,
                            view_stack->top()));

  // Only the origin is shown and is marked as the title. For this test, the
  // origin can be derived from the method name.
  ASSERT_TRUE(base::StartsWith(method_name, "https://"));
  EXPECT_EQ(base::ASCIIToUTF16(method_name.substr(8)),
            GetLabelText(DialogViewID::SHEET_TITLE, view_stack->top()));
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest, HeaderWithoutIcon) {
  std::string method_name;
  InstallPaymentAppWithoutIcon("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest. Since the Payment App has no icon this will show
  // the browser sheet first, and we have to manually select the payment app to
  // continue.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // Select the installed payment app.
  OpenPaymentMethodScreen();
  ResetEventWaiter(DialogEvent::BACK_NAVIGATION);
  views::View* list_view = dialog_view()->GetViewByID(
      static_cast<int>(DialogViewID::PAYMENT_METHOD_SHEET_LIST_VIEW));
  ASSERT_TRUE(list_view);
  EXPECT_EQ(1u, list_view->children().size());
  ClickOnDialogViewAndWait(list_view->children()[0]);

  // The pay button should be enabled now.
  ASSERT_TRUE(IsPayButtonEnabled());
  ResetEventWaiterForSequence({DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ClickOnDialogViewAndWait(DialogViewID::PAY_BUTTON);

  // The payment app has no icon, so PAYMENT_APP_HEADER_ICON should not be
  // displayed on the header, while the PageInfo LocationIconView is still
  // displayed.
  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  EXPECT_NE(
      nullptr,
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          PaymentHandlerWebFlowViewController::kAppIconElementId,
          views::ElementTrackerViews::GetContextForView(view_stack->top())));
  EXPECT_FALSE(IsViewVisible(DialogViewID::PAYMENT_APP_HEADER_ICON));
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest, CloseButtonPressed) {
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_handler_sw.js", &b_method_name);

  // Trigger PaymentRequest. Since there are two payment apps this will show
  // the browser sheet first, and we have to manually select the payment app to
  // continue.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace(
              "launchWithoutWaitForResponseWithMethods([{supportedMethods:$1}"
              ", {supportedMethods:$2}])",
              a_method_name, b_method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // Select the installed payment app.
  OpenPaymentMethodScreen();
  ResetEventWaiter(DialogEvent::BACK_NAVIGATION);
  views::View* list_view = dialog_view()->GetViewByID(
      static_cast<int>(DialogViewID::PAYMENT_METHOD_SHEET_LIST_VIEW));
  ASSERT_TRUE(list_view);
  EXPECT_EQ(2u, list_view->children().size());
  ClickOnDialogViewAndWait(list_view->children()[0]);

  // The pay button should be enabled now.
  ASSERT_TRUE(IsPayButtonEnabled());
  ResetEventWaiterForSequence({DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ClickOnDialogViewAndWait(DialogViewID::PAY_BUTTON);

  // The cancel button is shown and closes the dialog.
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  ClickOnDialogViewAndWait(DialogViewID::CANCEL_BUTTON,
                           /*wait_for_animation=*/false);
}

// Test that the header and dialog heights are consistent with when there is no
// title.
// Flakily failing: https://crbug.com/40901693
IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest,
                       DISABLED_ConsistentHeaderHeight) {
  // Install a payment app that will open a window.
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  int header_height_with_title =
      view_stack->top()
          ->GetViewByID(static_cast<int>(DialogViewID::PAYMENT_APP_HEADER))
          ->height();
  int dialog_height_with_title = view_stack->top()->height();

  // Close the dialog.
  ClickOnCancel();

  // Now trigger PaymentRequest for a PaymentHandler with a window that has no
  // title.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN});
  ASSERT_EQ("success",
            content::EvalJs(
                GetActiveWebContents(),
                content::JsReplace("launchWithoutWaitForResponse($1, "
                                   "'payment_handler_window_no_title.html')",
                                   method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // Expect the dialog and header height with a title to be the same as before.
  view_stack = test_api(dialog_view()).view_stack();
  EXPECT_EQ(dialog_height_with_title, view_stack->top()->height());
  EXPECT_EQ(
      header_height_with_title,
      view_stack->top()
          ->GetViewByID(static_cast<int>(DialogViewID::PAYMENT_APP_HEADER))
          ->height());

  ClickOnCancel();
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest, HtmlHeadThemeColor) {
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  std::string method_name;
  // Use 127.0.0.1 because the test server's certificate is not valid for
  // a.com. With --ignore-certificate-errors a.com still loads, but the Page
  // Info icon shows "Not secure". Real payment apps never show that, because
  // the dialog closes on pages that are not secure.
  InstallPaymentApp("127.0.0.1", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest, and wait until the PaymentHandler has loaded a
  // web-contents that has set a title.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  views::View* header_view = view_stack->top()->GetViewByID(
      static_cast<int>(DialogViewID::PAYMENT_APP_HEADER));
  ASSERT_TRUE(header_view);

  auto* controller_map = test_api(dialog_view()).controller_map();
  auto it = controller_map->find(view_stack->top());
  ASSERT_NE(it, controller_map->end());
  auto* controller =
      static_cast<PaymentHandlerWebFlowViewController*>(it->second.get());
  content::WebContents* payment_handler_web_contents =
      controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_web_contents);

  auto* location_icon =
      views::AsViewClass<LocationIconView>(controller->GetPageInfoIconView());
  ASSERT_NE(nullptr, location_icon);
  EXPECT_EQ(nullptr, location_icon->background());
  EXPECT_FALSE(color_utils::IsDark(location_icon->GetForegroundColor()));
  EXPECT_NE(SK_ColorWHITE, header_view->background()->color().ResolveToSkColor(
                               header_view->GetColorProvider()));

  // A white HTML theme in Dark Mode makes the Page Info icon dark.
  ResetEventWaiter(DialogEvent::PAYMENT_HANDLER_THEME_COLOR_SET);
  ASSERT_TRUE(content::ExecJs(
      payment_handler_web_contents,
      "const meta = document.createElement('meta'); meta.name = 'theme-color';"
      "meta.content = '#FFFFFF'; document.head.appendChild(meta);"));
  ASSERT_TRUE(WaitForObservedEvent());

  EXPECT_EQ(SK_ColorWHITE, header_view->background()->color().ResolveToSkColor(
                               header_view->GetColorProvider()));
  EXPECT_EQ(nullptr, location_icon->background());
  EXPECT_TRUE(color_utils::IsDark(location_icon->GetForegroundColor()));
  // The hover highlight follows the icon color rather than the Omnibox hover
  // color, which would be invisible on a white header in Dark Mode.
  std::unique_ptr<views::InkDropHighlight> highlight =
      views::InkDrop::Get(location_icon)->CreateInkDropHighlight();
  ASSERT_TRUE(highlight);
  const ui::LayerSolidColor* highlight_layer =
      highlight->layer()->AsSolidColor();
  ASSERT_TRUE(highlight_layer);
  EXPECT_EQ(location_icon->GetForegroundColor(),
            highlight_layer->background_color().toSkColor());

  // Navigating to a page without a theme color restores the light icon color.
  content::ThemeChangeWaiter waiter(payment_handler_web_contents);
  ASSERT_TRUE(content::NavigateToURL(
      payment_handler_web_contents,
      https_server()->GetURL("127.0.0.1", "/payment_handler.html")));
  waiter.Wait();
  EXPECT_EQ(nullptr, location_icon->background());
  EXPECT_FALSE(color_utils::IsDark(location_icon->GetForegroundColor()));
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest, HeaderHeight) {
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest, and wait until the PaymentHandler has loaded a
  // web-contents that has set a title.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  views::View* top_view = view_stack->top();
  views::test::RunScheduledLayout(top_view);
  EXPECT_EQ(
      kPaymentHandlerHeaderHeight,
      top_view->GetViewByID(static_cast<int>(DialogViewID::PAYMENT_APP_HEADER))
          ->height());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewUITest,
                       PageInfoIconHasNoBackground) {
  auto* theme_service =
      ThemeServiceFactory::GetForProfile(browser()->GetProfile());
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  std::string method_name;
  // Use 127.0.0.1 so the test server certificate is valid and the Page Info
  // button stays icon-only without a "Not secure" label.
  InstallPaymentApp("127.0.0.1", "/payment_handler_sw.js", &method_name);

  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  auto* location_icon = views::AsViewClass<LocationIconView>(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          PaymentHandlerWebFlowViewController::kAppIconElementId,
          views::ElementTrackerViews::GetContextForView(view_stack->top())));
  ASSERT_NE(nullptr, location_icon);

  for (auto color_scheme : {ThemeService::BrowserColorScheme::kLight,
                            ThemeService::BrowserColorScheme::kDark,
                            ThemeService::BrowserColorScheme::kLight}) {
    SCOPED_TRACE(color_scheme == ThemeService::BrowserColorScheme::kLight
                     ? "Light"
                     : "Dark");
    theme_service->SetBrowserColorScheme(color_scheme);
    EXPECT_EQ(nullptr, location_icon->background());
    EXPECT_EQ(color_scheme == ThemeService::BrowserColorScheme::kLight,
              color_utils::IsDark(location_icon->GetForegroundColor()));
    EXPECT_EQ(views::InkDropHost::InkDropMode::ON,
              views::InkDrop::Get(location_icon)->GetMode());
    // The default InkDropHighlight is tinted with the icon color rather than
    // using the Omnibox Refresh2023 hover color.
    std::unique_ptr<views::InkDropHighlight> highlight =
        views::InkDrop::Get(location_icon)->CreateInkDropHighlight();
    ASSERT_TRUE(highlight);
    const ui::LayerSolidColor* highlight_layer =
        highlight->layer()->AsSolidColor();
    ASSERT_TRUE(highlight_layer);
    EXPECT_EQ(location_icon->GetForegroundColor(),
              highlight_layer->background_color().toSkColor());
    EXPECT_NE(nullptr,
              views::InkDrop::Get(location_icon)->CreateInkDropRipple());
    EXPECT_EQ(location_icon->GetForegroundColor(),
              views::InkDrop::Get(location_icon)->GetBaseColor());
    EXPECT_EQ(views::PlatformStyle::kDefaultFocusBehavior,
              location_icon->GetFocusBehavior());
    EXPECT_EQ(ax::mojom::Role::kPopUpButton,
              location_icon->GetViewAccessibility().GetCachedRole());
    EXPECT_FALSE(location_icon->GetViewAccessibility().GetCachedName().empty());
    EXPECT_FALSE(location_icon->GetTooltipText().empty());
  }

  // Custom browser themes change the toolbar color without changing the dialog
  // header background, so the icon and ink drop still contrast with the dialog.
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorBLACK);
  EXPECT_EQ(nullptr, location_icon->background());
  EXPECT_TRUE(color_utils::IsDark(location_icon->GetForegroundColor()));
  EXPECT_EQ(location_icon->GetForegroundColor(),
            views::InkDrop::Get(location_icon)->GetBaseColor());

  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorWHITE);
  EXPECT_EQ(nullptr, location_icon->background());
  EXPECT_FALSE(color_utils::IsDark(location_icon->GetForegroundColor()));
  EXPECT_EQ(location_icon->GetForegroundColor(),
            views::InkDrop::Get(location_icon)->GetBaseColor());
}

class PaymentHandlerHeaderViewAppIconUITest
    : public PaymentHandlerHeaderViewUITest {
 private:
  base::test::ScopedFeatureList app_icon_feature_list_{
      {},
      {features::kPaymentHandlerCameraAccessUx}};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewAppIconUITest, LargeIcon) {
  // Install a payment app with a large icon that will be sized down at render.
  std::string method_name = test::PaymentAppInstallUtil::InstallPaymentApp(
      *GetActiveWebContents()->GetPrimaryMainFrame(), *https_server(), "a.com",
      "/payment_handler_sw.js", IconInstall::kWithLargeIcon);

  // Trigger PaymentRequest, and wait until the PaymentHandler has loaded a
  // web-contents that has set a title.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // We always push the initial browser sheet to the stack, even if it isn't
  // shown. Since it also defines a SHEET_TITLE, we have to explicitly test the
  // front PaymentHandler view here.
  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  EXPECT_TRUE(
      IsViewVisible(DialogViewID::PAYMENT_APP_HEADER_ICON, view_stack->top()));
  EXPECT_EQ(
      gfx::Size(
          IconSizeCalculator::kPaymentAppDeviceIndependentIdealIconHeight,
          IconSizeCalculator::kPaymentAppDeviceIndependentIdealIconHeight),
      static_cast<views::ImageView*>(
          GetChildByDialogViewID(view_stack,
                                 DialogViewID::PAYMENT_APP_HEADER_ICON))
          ->GetImageBounds()
          .size());
}

class PaymentHandlerHeaderViewPageInfoThemeColorDisabledUITest
    : public PaymentHandlerHeaderViewUITest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      {},
      {features::kPaymentHandlerPageInfoThemeColor}};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerHeaderViewPageInfoThemeColorDisabledUITest,
                       HtmlHeadThemeColor) {
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  std::string method_name;
  InstallPaymentApp("127.0.0.1", "/payment_handler_sw.js", &method_name);

  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  ViewStack* view_stack = test_api(dialog_view()).view_stack();
  views::View* header_view = view_stack->top()->GetViewByID(
      static_cast<int>(DialogViewID::PAYMENT_APP_HEADER));
  ASSERT_TRUE(header_view);

  auto* controller_map = test_api(dialog_view()).controller_map();
  auto it = controller_map->find(view_stack->top());
  ASSERT_NE(it, controller_map->end());
  auto* controller =
      static_cast<PaymentHandlerWebFlowViewController*>(it->second.get());
  ASSERT_NE(nullptr, controller->web_contents());
  auto* location_icon =
      views::AsViewClass<LocationIconView>(controller->GetPageInfoIconView());
  ASSERT_NE(nullptr, location_icon);

  ResetEventWaiter(DialogEvent::PAYMENT_HANDLER_THEME_COLOR_SET);
  ASSERT_TRUE(content::ExecJs(
      controller->web_contents(),
      "const meta = document.createElement('meta'); meta.name = 'theme-color';"
      "meta.content = '#FFFFFF'; document.head.appendChild(meta);"));
  ASSERT_TRUE(WaitForObservedEvent());

  // The header follows the theme color but the Page Info icon keeps the
  // Omnibox pill and color.
  EXPECT_EQ(SK_ColorWHITE, header_view->background()->color().ResolveToSkColor(
                               header_view->GetColorProvider()));
  EXPECT_NE(nullptr, location_icon->background());
  EXPECT_FALSE(color_utils::IsDark(location_icon->GetForegroundColor()));
}

}  // namespace
}  // namespace payments
