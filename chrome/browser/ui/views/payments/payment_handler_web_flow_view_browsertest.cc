// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/permissions/one_time_permissions_tracker_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/location_icon_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/payments/payment_handler_web_flow_view_controller.h"
#include "chrome/browser/ui/views/payments/payment_handler_web_flow_view_test_api.h"
#include "chrome/browser/ui/views/payments/payment_request_browsertest_base.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_ids.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_test_api.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_interface.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/permissions/chip/permission_dashboard_view.h"
#include "chrome/grit/generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/page_info/page_info.h"
#include "components/payments/content/payment_request_state.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/features.h"
#include "components/payments/core/native_error_strings.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "media/base/media_switches.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace payments {

namespace {

class VideoCaptureWaiter : public MediaStreamCaptureIndicator::Observer {
 public:
  explicit VideoCaptureWaiter(content::WebContents* web_contents)
      : target_web_contents_(web_contents) {
    if (scoped_refptr<MediaStreamCaptureIndicator> indicator =
            MediaCaptureDevicesDispatcher::GetInstance()
                ->GetMediaStreamCaptureIndicator()) {
      observation_.Observe(indicator.get());
      is_capturing_ = indicator->IsCapturingVideo(web_contents);
    }
  }

  ~VideoCaptureWaiter() override = default;

  void WaitForCaptureState(bool capture_state) {
    if (is_capturing_ == capture_state) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void OnIsCapturingVideoChanged(content::WebContents* web_contents,
                                 bool is_capturing_video) override {
    if (web_contents == target_web_contents_) {
      is_capturing_ = is_capturing_video;
      if (quit_closure_) {
        std::move(quit_closure_).Run();
      }
    }
  }

 private:
  raw_ptr<content::WebContents> target_web_contents_;
  bool is_capturing_ = false;
  base::OnceClosure quit_closure_;
  base::ScopedObservation<MediaStreamCaptureIndicator,
                          MediaStreamCaptureIndicator::Observer>
      observation_{this};
};

class ChipAnimationWaiter : public PermissionChipInterface::Observer {
 public:
  explicit ChipAnimationWaiter(PermissionChipInterface* chip) {
    observation_.Observe(chip);
  }

  ~ChipAnimationWaiter() override = default;

  void WaitForExpandAnimation() {
    if (expand_ended_) {
      return;
    }
    base::RunLoop run_loop;
    expand_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForCollapseAnimation() {
    if (collapse_ended_) {
      return;
    }
    base::RunLoop run_loop;
    collapse_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void OnExpandAnimationEnded() override {
    expand_ended_ = true;
    if (expand_quit_closure_) {
      std::move(expand_quit_closure_).Run();
    }
  }

  void OnCollapseAnimationEnded() override {
    collapse_ended_ = true;
    if (collapse_quit_closure_) {
      std::move(collapse_quit_closure_).Run();
    }
  }

 private:
  bool expand_ended_ = false;
  bool collapse_ended_ = false;
  base::OnceClosure expand_quit_closure_;
  base::OnceClosure collapse_quit_closure_;
  base::ScopedObservation<PermissionChipInterface,
                          PermissionChipInterface::Observer>
      observation_{this};
};

}  // namespace

class PaymentHandlerWebFlowViewTest : public PaymentRequestBrowserTestBase {
 public:
  PaymentHandlerWebFlowViewTest() = default;

 protected:
  // Launches a payment handler and waits for it to load. Returns the payment
  // handler's WebContents.
  content::WebContents* LaunchPaymentHandler() {
    NavigateTo("/payment_handler.html");
    std::string method_name;
    InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

    ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                                 DialogEvent::PROCESSING_SPINNER_HIDDEN,
                                 DialogEvent::DIALOG_OPENED,
                                 DialogEvent::LOADING_VIEW_SHOWN,
                                 DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                                 DialogEvent::LOADING_VIEW_HIDDEN,
                                 DialogEvent::PAYMENT_HANDLER_TITLE_SET});
    EXPECT_EQ("success", content::EvalJs(GetActiveWebContents(),
                                         content::JsReplace(
                                             "launchWithoutWaitForResponse($1)",
                                             method_name)));
    EXPECT_TRUE(WaitForObservedEvent());

    views::View* top_view = test_api(dialog_view()).view_stack()->top();
    auto* web_flow_controller =
        static_cast<PaymentHandlerWebFlowViewController*>(
            test_api(dialog_view()).controller_map()->at(top_view).get());
    return web_flow_controller->web_contents();
  }

  // Shows a web-modal dialog on `web_contents`.
  views::Widget* ShowWebModalDialog(content::WebContents* web_contents) {
    auto dialog_model = ui::DialogModel::Builder()
                            .SetTitle(u"Test Modal")
                            .AddOkButton(base::DoNothing())
                            .Build();
    return constrained_window::ShowWebModal(std::move(dialog_model),
                                            web_contents);
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPaymentRequestMandatoryPaymentAppUi};
};

class TestClient : public ChromeContentBrowserClient {
 public:
  void CreateThrottlesForNavigation(
      content::NavigationThrottleRegistry& registry) override {
    ChromeContentBrowserClient::CreateThrottlesForNavigation(registry);
    content::NavigationHandle& handle = registry.GetNavigationHandle();
    if (handle.GetURL().DomainIs(url_to_intercept)) {
      saw_navigation_ = true;
      initiator_origin_ = handle.GetInitiatorOrigin();
    }
  }

  std::string url_to_intercept;
  bool saw_navigation_ = false;
  std::optional<url::Origin> initiator_origin_;
};

class PermissionPromptWaiter
    : public permissions::PermissionRequestManager::Observer {
 public:
  explicit PermissionPromptWaiter(
      permissions::PermissionRequestManager* manager) {
    observation_.Observe(manager);
  }

  void OnPromptAdded() override { prompt_added_run_loop_.Quit(); }

  void OnPromptRemoved() override { prompt_removed_run_loop_.Quit(); }

  void OnRequestsFinalized() override { requests_finalized_run_loop_.Quit(); }

  void WaitUntilPromptAdded() { prompt_added_run_loop_.Run(); }
  void WaitUntilPromptRemoved() { prompt_removed_run_loop_.Run(); }
  void WaitUntilRequestsFinalized() { requests_finalized_run_loop_.Run(); }

 private:
  base::RunLoop prompt_added_run_loop_;
  base::RunLoop prompt_removed_run_loop_;
  base::RunLoop requests_finalized_run_loop_;
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      observation_{this};
};

// Test that the content view itself is not in a ScrollView, as the web view
// should be a static size that is itself scrollable.
IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       ContentViewNotScrollable) {
  NavigateTo("/payment_handler.html");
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
  // shown. Since it also defines a CONTENT_VIEW, we have to explicitly test
  // the front PaymentHandler view here.
  views::View* top_view = test_api(dialog_view()).view_stack()->top();

  views::View* sheet_view = GetChildByDialogViewID(
      top_view, DialogViewID::PAYMENT_APP_OPENED_WINDOW_SHEET);
  // The content view should be within the sheet view.
  EXPECT_NE(nullptr,
            GetChildByDialogViewID(sheet_view, DialogViewID::CONTENT_VIEW));

  // There should be no scroll view.
  EXPECT_EQ(nullptr, GetChildByDialogViewID(
                         top_view, DialogViewID::PAYMENT_SHEET_SCROLL_VIEW));
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       WebModalDialogParentedToPaymentHandlerWidget) {
  base::HistogramTester histogram_tester;

  NavigateTo("/payment_handler.html");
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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  views::Widget* payment_dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, payment_dialog_widget);

  // Show a web-modal dialog on the payment handler's WebContents.
  auto dialog_model = ui::DialogModel::Builder()
                          .SetTitle(u"Test Modal")
                          .AddOkButton(base::DoNothing())
                          .Build();
  views::Widget* modal_widget = constrained_window::ShowWebModal(
      std::move(dialog_model), payment_handler_contents);
  ASSERT_NE(nullptr, modal_widget);

  // The modal dialog should be visible and positioned relative to the payment
  // handler widget.
  EXPECT_TRUE(modal_widget->IsVisible());
  gfx::Rect modal_bounds = modal_widget->GetWindowBoundsInScreen();
  gfx::Rect payment_bounds = payment_dialog_widget->GetWindowBoundsInScreen();
  EXPECT_TRUE(payment_bounds.Intersects(modal_bounds));

  // The modal dialog host's host view should match the payment dialog widget's
  // native view.
  auto* manager = web_modal::WebContentsModalDialogManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);
  ASSERT_NE(nullptr, manager->delegate());
  web_modal::WebContentsModalDialogHost* host =
      manager->delegate()->GetWebContentsModalDialogHost(
          payment_handler_contents);
  ASSERT_NE(nullptr, host);
  EXPECT_EQ(payment_dialog_widget->GetNativeView(), host->GetHostView());

  // Close the payment request dialog and wait for child modal and outer dialog
  // teardown.
  views::test::WidgetDestroyedWaiter modal_destroyed_waiter(modal_widget);
  views::test::WidgetDestroyedWaiter dialog_destroyed_waiter(
      payment_dialog_widget);
  dialog_view()->CloseDialog();
  modal_destroyed_waiter.Wait();
  dialog_destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  EXPECT_THAT(content::EvalJs(payment_tab, "responsePromise").ExtractError(),
              testing::HasSubstr(errors::kUserCancelled));
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

// Closing a web-modal dialog shown by the payment handler restores focus to the
// payment handler's WebContents while the payment handler dialog is visible.
IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       WebModalDialogCloseFocusesVisiblePaymentHandler) {
  content::WebContents* payment_handler_contents = LaunchPaymentHandler();
  ASSERT_NE(nullptr, payment_handler_contents);
  views::Widget* payment_dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, payment_dialog_widget);

  views::Widget* modal_widget = ShowWebModalDialog(payment_handler_contents);
  ASSERT_NE(nullptr, modal_widget);
  EXPECT_TRUE(payment_dialog_widget->IsVisible());

  // Closing the web-modal dialog unblocks the payment handler's WebContents
  // and gives it focus, since its dialog is visible. Focus changes can be
  // asynchronous on some platforms, so wait for it.
  views::test::WidgetDestroyedWaiter modal_waiter(modal_widget);
  modal_widget->Close();
  modal_waiter.Wait();
  content::RenderWidgetHostView* rwhv =
      payment_handler_contents->GetRenderWidgetHostView();
  ASSERT_NE(nullptr, rwhv);
  EXPECT_TRUE(base::test::RunUntil([&]() { return rwhv->HasFocus(); }));

  views::test::WidgetDestroyedWaiter dialog_waiter(payment_dialog_widget);
  dialog_view()->CloseDialog();
  dialog_waiter.Wait();
}

// Closing a web-modal dialog shown by the payment handler must not move focus
// into the payment handler's WebContents while the payment handler dialog is
// hidden (e.g. because its tab is no longer the active tab).
IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       WebModalDialogCloseDoesNotFocusHiddenPaymentHandler) {
  content::WebContents* payment_handler_contents = LaunchPaymentHandler();
  ASSERT_NE(nullptr, payment_handler_contents);
  views::Widget* payment_dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, payment_dialog_widget);

  views::Widget* modal_widget = ShowWebModalDialog(payment_handler_contents);
  ASSERT_NE(nullptr, modal_widget);

  // Switch to a new foreground tab, which hides the payment handler dialog.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  EXPECT_FALSE(payment_dialog_widget->IsVisible());

  // Closing the web-modal dialog unblocks the payment handler's WebContents,
  // but must not give it focus while its dialog is hidden.
  views::test::WidgetDestroyedWaiter modal_waiter(modal_widget);
  modal_widget->Close();
  modal_waiter.Wait();
  ASSERT_NE(nullptr, payment_handler_contents->GetRenderWidgetHostView());
  EXPECT_FALSE(payment_handler_contents->GetRenderWidgetHostView()->HasFocus());

  views::test::WidgetDestroyedWaiter dialog_waiter(payment_dialog_widget);
  dialog_view()->CloseDialog();
  dialog_waiter.Wait();
}

// Starting a nested PaymentRequest inside a Payment Handler window is rejected
// with ALREADY_SHOWING because the outer PaymentRequest already holds the
// profile-wide display lock, leaving the outer Payment Handler dialog intact.
IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       StartPaymentRequestInsidePaymentHandlerWindow) {
  content::WebContents* payment_handler_contents = LaunchPaymentHandler();
  ASSERT_NE(nullptr, payment_handler_contents);
  ASSERT_TRUE(content::WaitForLoadStop(payment_handler_contents));
  views::Widget* outer_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, outer_widget);

  base::HistogramTester histogram_tester;
  EXPECT_EQ(
      base::StrCat({"AbortError: ", errors::kAnotherUiShowing}),
      content::EvalJs(payment_handler_contents,
                      "new PaymentRequest("
                      "    [{supportedMethods: window.location.origin}],"
                      "    {total: {label: 'Total', amount: {currency: 'USD', "
                      "value: '1.00'}}})"
                      "  .show().then(r => String(r), e => e.toString());"));

  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome", PaymentRequestOutcome::kNotShownAlreadyShowing,
      1);

  // The outer Payment Handler dialog should remain open.
  EXPECT_FALSE(outer_widget->IsClosed());
  EXPECT_TRUE(outer_widget->IsVisible());

  views::test::WidgetDestroyedWaiter outer_destroyed_waiter(outer_widget);
  outer_widget->Close();
  outer_destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  EXPECT_THAT(content::EvalJs(payment_tab, "responsePromise").ExtractError(),
              testing::HasSubstr(errors::kUserCancelled));
  histogram_tester.ExpectBucketCount("PaymentRequest.Outcome",
                                     PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectTotalCount("PaymentRequest.Outcome", 2);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest,
                       WebModalDialogPositionClampedAtTop) {
  NavigateTo("/payment_handler.html");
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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = web_modal::WebContentsModalDialogManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);
  ASSERT_NE(nullptr, manager->delegate());
  web_modal::WebContentsModalDialogHost* host =
      manager->delegate()->GetWebContentsModalDialogHost(
          payment_handler_contents);
  ASSERT_NE(nullptr, host);

  views::View* host_view = dialog_view();
  const gfx::Size host_size = host_view->size();
  ASSERT_FALSE(host_size.IsEmpty());

  // 1. Dialog smaller than host view: centered vertically (y > 0).
  const gfx::Size small_size(host_size.width() / 2, host_size.height() / 2);
  gfx::Point small_pos = host->GetDialogPosition(small_size);
  views::View::ConvertPointFromWidget(host_view, &small_pos);
  EXPECT_EQ((host_size.height() - small_size.height()) / 2, small_pos.y());
  EXPECT_GT(small_pos.y(), 0);
  EXPECT_EQ((host_size.width() - small_size.width()) / 2, small_pos.x());

  // 2. Dialog exact same height as host view: boundary condition (y == 0).
  const gfx::Size exact_size(host_size.width() / 2, host_size.height());
  gfx::Point exact_pos = host->GetDialogPosition(exact_size);
  views::View::ConvertPointFromWidget(host_view, &exact_pos);
  EXPECT_EQ(0, exact_pos.y());
  EXPECT_EQ((host_size.width() - exact_size.width()) / 2, exact_pos.x());

  // 3. Dialog taller than host view: y clamped to 0 (preventing negative y).
  const gfx::Size tall_size(host_size.width() / 2, host_size.height() + 200);
  gfx::Point tall_pos = host->GetDialogPosition(tall_size);
  views::View::ConvertPointFromWidget(host_view, &tall_pos);
  EXPECT_EQ(0, tall_pos.y());
  EXPECT_EQ((host_size.width() - tall_size.width()) / 2, tall_pos.x());
}

class PaymentHandlerWebFlowViewUseInitiatorInUrlLoadEnabledTest
    : public PaymentRequestBrowserTestBase {
 public:
  PaymentHandlerWebFlowViewUseInitiatorInUrlLoadEnabledTest() {
    feature_list_.InitWithFeatures(
        {payments::features::kPaymentHandlerDialogUseInitiatorInUrlLoad,
         payments::features::kPaymentHandlerDialogUseFrameOriginAsInitiator,
         payments::features::kPaymentRequestMandatoryPaymentAppUi},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewUseInitiatorInUrlLoadEnabledTest,
    InitiatorOriginSet) {
  const std::string kPaymentAppHost = "a.com";
  TestClient test_client;
  test_client.url_to_intercept = kPaymentAppHost;
  content::ScopedContentBrowserClientSetting scoped_setting(&test_client);

  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp(kPaymentAppHost, "/payment_handler_sw.js", &method_name);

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

  EXPECT_TRUE(test_client.saw_navigation_);
  ASSERT_TRUE(test_client.initiator_origin_.has_value());
  EXPECT_EQ(url::Origin::Create(GetActiveWebContents()->GetLastCommittedURL()),
            test_client.initiator_origin_.value());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewUseInitiatorInUrlLoadEnabledTest,
    CrossOriginIframeInitiatorOriginSet) {
  const std::string kPaymentAppHost = "a.com";
  const std::string kTopLevelHost = "b.com";

  NavigateTo(kTopLevelHost, "/payment_request_main.html");
  ASSERT_TRUE(
      content::ExecJs(GetActiveWebContents(),
                      "document.getElementById('test').allow = 'payment';"));
  GURL iframe_url =
      https_server()->GetURL(kPaymentAppHost, "/payment_handler.html");
  ASSERT_TRUE(
      content::NavigateIframeToURL(GetActiveWebContents(), "test", iframe_url));
  content::RenderFrameHost* iframe =
      content::ChildFrameAt(GetActiveWebContents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe);

  std::string method_name;
  InstallPaymentApp(kPaymentAppHost, "/payment_handler_sw.js", &method_name);

  TestClient test_client;
  test_client.url_to_intercept = kPaymentAppHost;
  content::ScopedContentBrowserClientSetting scoped_setting(&test_client);

  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});

  ASSERT_EQ("success",
            content::EvalJs(
                iframe, content::JsReplace("launchWithoutWaitForResponse($1)",
                                           method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  EXPECT_TRUE(test_client.saw_navigation_);
  ASSERT_TRUE(test_client.initiator_origin_.has_value());
  EXPECT_EQ(iframe->GetLastCommittedOrigin(),
            test_client.initiator_origin_.value());
  EXPECT_NE(
      GetActiveWebContents()->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      test_client.initiator_origin_.value());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewTest, UserInteractionRecorded) {
  NavigateTo("/payment_handler.html");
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

  // Check that user interaction has not been recorded yet.
  auto payment_requests = GetPaymentRequests();
  ASSERT_EQ(1u, payment_requests.size());
  PaymentRequestState* request_state = payment_requests[0]->state().get();
  ASSERT_NE(nullptr, request_state);
  EXPECT_FALSE(request_state->user_interaction_in_web_payment_app());

  // Get the payment handler web contents.
  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  // Simulate click on the page. Note that input events to a page may not work
  // right after a page load because of paint holding.
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(
      payment_handler_contents);
  content::SimulateMouseClick(payment_handler_contents, /*modifiers=*/0,
                              blink::WebMouseEvent::Button::kLeft);

  EXPECT_TRUE(request_state->user_interaction_in_web_payment_app());
}

// Action to perform after the payment handler calls window.close(). The API
// is expected to ignore window.close() and rely on below action to close the
// payment dialog.
enum class PostWindowCloseAction {
  kCloseTab,
  kCompletePayment,
  kRejectPayment,
};

struct WindowCloseTestParams {
  PostWindowCloseAction post_window_close_action;
  std::string test_name;
};

// Test suite that verifies the window.close() from JS will be ignored and
// PaymentHandler UI can handle different post-window-close actions correctly.
class PaymentHandlerWindowCloseTest
    : public PaymentRequestBrowserTestBase,
      public testing::WithParamInterface<WindowCloseTestParams> {
 protected:
  PaymentHandlerWindowCloseTest() { SetBypassUserInteractionForTesting(); }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPaymentRequestMandatoryPaymentAppUi};
};

IN_PROC_BROWSER_TEST_P(PaymentHandlerWindowCloseTest, WindowCloseIsIgnored) {
  const WindowCloseTestParams& params = GetParam();
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest, and wait until the PaymentHandler has loaded.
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

  // Get the controller of the top view on the stack.
  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* controller_map = test_api(dialog_view()).controller_map();
  auto it = controller_map->find(top_view);
  ASSERT_NE(it, controller_map->end());
  auto* controller =
      static_cast<PaymentHandlerWebFlowViewController*>(it->second.get());
  content::WebContents* payment_handler_web_contents =
      controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_web_contents);

  // Wait until the PaymentHandler page finishes loading. There is a race
  // condition between the web page finish loading (i.e. the Service Worker
  // dispatching the confirmation message to the PaymentRequest dialog) and
  // below window.close() javascript execution. If window.close() is executed
  // before the Service Worker has dispatched the confirmation message, the
  // remaining html body script parsing and loading will be canceled, and the
  // PaymentRequest response promise will never be resolved.
  ASSERT_TRUE(content::WaitForLoadStop(payment_handler_web_contents));

  // Verify that window.close() is ignored.
  autofill::EventWaiter<PaymentRequestBrowserTestBase::DialogEvent> waiter(
      {PaymentRequestBrowserTestBase::DialogEvent::DIALOG_CLOSED},
      base::Seconds(2));
  ASSERT_TRUE(content::ExecJs(payment_handler_web_contents, "window.close();"));
  ASSERT_FALSE(waiter.Wait());

  // Verify that the payment handler sheet is still the top view (it did not
  // close).
  views::View* top_view_after_window_close =
      test_api(dialog_view()).view_stack()->top();
  EXPECT_EQ(top_view, top_view_after_window_close);

  switch (params.post_window_close_action) {
    case PostWindowCloseAction::kCloseTab: {
      // Verify that tab close can still close the payment dialog properly.
      ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
      chrome::CloseTab(browser());
      ASSERT_TRUE(WaitForObservedEvent());
      EXPECT_TRUE(GetPaymentRequests().empty());
      break;
    }
    case PostWindowCloseAction::kCompletePayment: {
      // Complete the payment request successfully on the merchant side.
      ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
      ASSERT_EQ("success", content::EvalJs(GetActiveWebContents(),
                                           "completeResponse('success')"));
      ASSERT_TRUE(WaitForObservedEvent());
      break;
    }
    case PostWindowCloseAction::kRejectPayment: {
      // Make reject payment request promise by clicking the cancel-button.
      ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_HIDDEN,
                                   DialogEvent::ERROR_MESSAGE_SHOWN});
      ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                                  "completeResponse('fail')",
                                  content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
      ASSERT_TRUE(WaitForObservedEvent());
      break;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PaymentHandlerWindowCloseTest,
    // Verifies that window.close() is ignored using different closure methods:
    // - Tab Close: Verifies window.close() was ignored without causing resource
    //   leaks or state corruption, and that closing the tab still cleanly
    //   destroys the dialog.
    // - Complete / Reject Payment: If window.close() had taken effect, the
    //   dialog and underlying PaymentRequest would already be destroyed,
    //   causing these actions to fail. Completing/rejecting successfully
    //   proves the dialog stayed open.
    testing::Values(
        WindowCloseTestParams{
            .post_window_close_action = PostWindowCloseAction::kCloseTab,
            .test_name = "TabCloseCanCloseDialog"},
        WindowCloseTestParams{
            .post_window_close_action = PostWindowCloseAction::kCompletePayment,
            .test_name = "PaymentRequestCanBeCompleted"},
        WindowCloseTestParams{
            .post_window_close_action = PostWindowCloseAction::kRejectPayment,
            .test_name = "PaymentRequestCanBeRejected"}),
    [](const testing::TestParamInfo<WindowCloseTestParams>& info) {
      return info.param.test_name;
    });

class PaymentHandlerWebFlowViewMandatoryUiEnabledTest
    : public PaymentRequestBrowserTestBase {
 public:
  PaymentHandlerWebFlowViewMandatoryUiEnabledTest() = default;

 private:
  base::test::ScopedFeatureList feature_list_{
      payments::features::kPaymentRequestMandatoryPaymentAppUi};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiEnabledTest,
                       PaymentResponseDeferredUntilUserInteraction) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN, DialogEvent::DIALOG_OPENED,
       DialogEvent::LOADING_VIEW_SHOWN,
       DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
       // Note: LOADING_VIEW_HIDDEN comes after PAYMENT_HANDLER_WINDOW_OPENED
       // because the loading view is hidden asynchronously.
       DialogEvent::LOADING_VIEW_HIDDEN,
       DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ("success",
            content::EvalJs(
                GetActiveWebContents(),
                content::JsReplace("launchAndComplete($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // Check that user interaction has not been recorded yet.
  auto payment_requests = GetPaymentRequests();
  ASSERT_EQ(1u, payment_requests.size());
  PaymentRequestState* request_state = payment_requests[0]->state().get();
  ASSERT_NE(nullptr, request_state);
  EXPECT_FALSE(request_state->user_interaction_in_web_payment_app());

  // Get the payment handler web contents.
  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  // Wait for the payment to be processed.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN, DialogEvent::DIALOG_CLOSED});

  // Simulate click on the page.
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(
      payment_handler_contents);
  content::SimulateMouseClick(payment_handler_contents, /*modifiers=*/0,
                              blink::WebMouseEvent::Button::kLeft);

  EXPECT_TRUE(request_state->user_interaction_in_web_payment_app());
  ASSERT_TRUE(WaitForObservedEvent());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiEnabledTest,
                       DialogClosedOnErrorAfterUserInteraction) {
  base::HistogramTester histogram_tester;

  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com",
                    "/payment_handler_sw_error_after_user_interaction.js",
                    &method_name);

  // Trigger PaymentRequest and wait until the payment app signals readiness.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN, DialogEvent::DIALOG_OPENED,
       DialogEvent::LOADING_VIEW_SHOWN,
       DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
       // Note: LOADING_VIEW_HIDDEN comes after PAYMENT_HANDLER_WINDOW_OPENED
       // because the loading view is hidden asynchronously.
       DialogEvent::LOADING_VIEW_HIDDEN,
       DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ("success",
            content::EvalJs(GetActiveWebContents(),
                            content::JsReplace("launchAndWaitUntilAppReady($1)",
                                               method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  PaymentRequestDialogView* current_dialog_view = dialog_view();
  ASSERT_NE(nullptr, current_dialog_view);
  content::WebContents* payment_handler_contents =
      test_api(current_dialog_view).GetPaymentHandlerWebContents();
  ASSERT_NE(nullptr, payment_handler_contents);
  views::Widget* dialog_widget = current_dialog_view->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  // Wait for the WebView to finish composition and load.
  content::WaitForCopyableViewInWebContents(payment_handler_contents);
  // Reject the promise with a user interaction.
  content::SimulateMouseClickOrTapElementWithId(payment_handler_contents,
                                                "reject-button");
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  EXPECT_THAT(content::EvalJs(payment_tab, "responsePromise").ExtractError(),
              testing::HasSubstr(errors::kPaymentEventRejected));
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome",
      PaymentRequestOutcome::kAbortedInstrumentDetailsError, 1);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiEnabledTest,
                       ErrorMessageShownOnErrorWithoutUserInteraction) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com",
                    "/payment_handler_sw_error_without_user_interaction.js",
                    &method_name);

  // Trigger PaymentRequest. We expect the error message sheet to be shown
  // because the app rejects the payment immediately before any user
  // interaction occurs.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN, DialogEvent::DIALOG_OPENED,
       DialogEvent::LOADING_VIEW_SHOWN,
       DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
       // Note: LOADING_VIEW_HIDDEN comes after PAYMENT_HANDLER_WINDOW_OPENED
       // because the loading view is hidden asynchronously.
       DialogEvent::LOADING_VIEW_HIDDEN, DialogEvent::PAYMENT_HANDLER_TITLE_SET,
       DialogEvent::PROCESSING_SPINNER_HIDDEN,
       DialogEvent::ERROR_MESSAGE_SHOWN});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiEnabledTest,
                       LoadingViewShownAndHiddenEvents) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest and verify that the loading view shown and hidden
  // events are observed when mandatory UI is enabled.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN, DialogEvent::DIALOG_OPENED,
       DialogEvent::LOADING_VIEW_SHOWN,
       DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
       // Note: LOADING_VIEW_HIDDEN comes after PAYMENT_HANDLER_WINDOW_OPENED
       // because the loading view is hidden asynchronously.
       DialogEvent::LOADING_VIEW_HIDDEN,
       DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace("launchWithoutWaitForResponse($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());
}

// Test that cancelling from the payment app sheet closes the dialog and rejects
// the payment request with AbortError.
IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiEnabledTest,
                       CancelFromPaymentApp) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  // Look up CANCEL_BUTTON on the top view because the hidden initial payment
  // sheet below it on the stack also defines a CANCEL_BUTTON.
  views::View* cancel_button =
      GetChildByDialogViewID(top_view, DialogViewID::CANCEL_BUTTON);
  ASSERT_NE(nullptr, cancel_button);
  ClickOnDialogViewAndWait(cancel_button, /*wait_for_animation=*/false);

  EXPECT_THAT(
      content::EvalJs(GetActiveWebContents(), "responsePromise").ExtractError(),
      ::testing::HasSubstr("AbortError: User closed the Payment Request UI."));
}

class PaymentHandlerWebFlowViewMandatoryUiDisabledTest
    : public PaymentRequestBrowserTestBase {
 public:
  PaymentHandlerWebFlowViewMandatoryUiDisabledTest() {
    feature_list_.InitAndDisableFeature(
        payments::features::kPaymentRequestMandatoryPaymentAppUi);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiDisabledTest,
                       PaymentResponseCompletesImmediately) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  // Trigger PaymentRequest. We expect it to complete and close the dialog
  // automatically because the mandatory UI feature is disabled.
  ResetEventWaiterForSequence(
      {DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN, DialogEvent::DIALOG_OPENED,
       DialogEvent::PROCESSING_SPINNER_SHOWN,
       DialogEvent::PROCESSING_SPINNER_HIDDEN,
       DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
       DialogEvent::PAYMENT_HANDLER_TITLE_SET,
       DialogEvent::PROCESSING_SPINNER_SHOWN, DialogEvent::DIALOG_CLOSED});
  ASSERT_EQ("success",
            content::EvalJs(
                GetActiveWebContents(),
                content::JsReplace("launchAndComplete($1)", method_name)));
  ASSERT_TRUE(WaitForObservedEvent());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewMandatoryUiDisabledTest,
                       ErrorMessageShownOnErrorAfterUserInteraction) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com",
                    "/payment_handler_sw_error_after_user_interaction.js",
                    &method_name);

  // Trigger PaymentRequest.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ("success",
            content::EvalJs(GetActiveWebContents(),
                            content::JsReplace("launchAndWaitUntilAppReady($1)",
                                               method_name)));
  ASSERT_TRUE(WaitForObservedEvent());

  // Get the payment handler web contents.
  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  // Expect error message screen is shown.
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::ERROR_MESSAGE_SHOWN});

  // Wait for the WebView to finish composition and load.
  content::WaitForCopyableViewInWebContents(payment_handler_contents);
  // Reject the promise with a user interaction.
  content::SimulateMouseClickOrTapElementWithId(payment_handler_contents,
                                                "reject-button");

}

class PaymentHandlerWebFlowViewCameraDisabledTest
    : public PaymentRequestBrowserTestBase {
 private:
  base::test::ScopedFeatureList feature_list_{
      {features::kPaymentRequestMandatoryPaymentAppUi},
      {features::kPaymentHandlerCameraAccessUx}};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraDisabledTest,
                       CameraRequestReturnsNotSupportedError) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  EXPECT_EQ(
      nullptr,
      test_api(web_flow_controller).one_time_permissions_tracker_helper());
  EXPECT_EQ(nullptr, permissions::PermissionRequestManager::FromWebContents(
                         payment_handler_contents));
  EXPECT_NE(nullptr, PaymentHandlerWebFlowViewController::FromWebContents(
                         payment_handler_contents));
  EXPECT_EQ(nullptr, web_flow_controller->GetPageInfoIconView());
  EXPECT_NE(nullptr, top_view->GetViewByID(static_cast<int>(
                         DialogViewID::PAYMENT_APP_HEADER_ICON)));
  EXPECT_TRUE(bubble_anchor_util::GetPermissionPromptBubbleAnchorConfiguration(
                  payment_handler_contents)
                  .anchor.IsNull());

  std::string result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )")
                           .ExtractString();
  EXPECT_EQ("NotSupportedError", result);
}

class PaymentHandlerWebFlowViewCameraTest
    : public PaymentRequestBrowserTestBase {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    PaymentRequestBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kUseFakeDeviceForMediaStream);
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      {features::kPaymentHandlerCameraAccessUx,
       features::kPaymentRequestMandatoryPaymentAppUi}};
};

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraAccessPreGrantedSuccess) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  // Ensure that the Payment Handler window has installed a
  // OneTimePermissionsTrackerHelper (to support "Allow this time" permissions
  // from a nested pop-up window persisting through this session) and a
  // PermissionRequestManager (for permission prompting and indicators) on its
  // WebContents.
  EXPECT_NE(
      nullptr,
      test_api(web_flow_controller).one_time_permissions_tracker_helper());
  EXPECT_NE(nullptr, permissions::PermissionRequestManager::FromWebContents(
                         payment_handler_contents));

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  std::string result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true})
      .then(stream =>
          stream.getVideoTracks().length > 0 ? 'success' : 'no-tracks')
      .catch(err => err.name);
  )")
                           .ExtractString();
  EXPECT_EQ("success", result);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest, AudioAccessDenied) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_MIC,
                                      CONTENT_SETTING_ALLOW);

  std::string result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({audio: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )")
                           .ExtractString();
  EXPECT_EQ("NotSupportedError", result);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       AudioAndVideoAccessDenied) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  EXPECT_EQ("NotSupportedError", content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({audio: true, video: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )"));

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_MIC,
                                      CONTENT_SETTING_ALLOW);
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  std::string result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({audio: true, video: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )")
                           .ExtractString();
  EXPECT_EQ("NotSupportedError", result);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraAccessBlocked) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  std::string result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )")
                           .ExtractString();
  EXPECT_EQ("NotAllowedError", result);
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    PermissionPromptBubble_AnchorsToAppIconInPaymentHandler) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  views::View* page_info_icon = web_flow_controller->GetPageInfoIconView();
  ASSERT_NE(nullptr, page_info_icon);
  EXPECT_EQ(page_info_icon,
            views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
                PaymentHandlerWebFlowViewController::kAppIconElementId,
                views::ElementTrackerViews::GetContextForView(top_view)));

  bubble_anchor_util::AnchorConfiguration config =
      bubble_anchor_util::GetPermissionPromptBubbleAnchorConfiguration(
          payment_handler_contents);
  EXPECT_EQ(page_info_icon, config.anchor.GetIfView());
  EXPECT_EQ(PaymentHandlerWebFlowViewController::kAppIconElementId,
            config.highlighted_element);
  EXPECT_EQ(views::BubbleBorder::TOP_LEFT, config.bubble_arrow);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       AppIconButton_OpensPaymentHandlerPageInfo) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);

  views::View* page_info_icon = web_flow_controller->GetPageInfoIconView();
  ASSERT_NE(nullptr, page_info_icon);
  auto* location_icon_view =
      views::AsViewClass<LocationIconView>(page_info_icon);
  ASSERT_NE(nullptr, location_icon_view);

  views::test::ButtonTestApi(location_icon_view)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON,
                                  ui::EF_LEFT_MOUSE_BUTTON));

  views::BubbleDialogDelegateView* bubble =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(
          web_flow_controller->web_contents());
  ASSERT_NE(nullptr, bubble);
  EXPECT_EQ(PageInfoBubbleViewBase::BUBBLE_PAGE_INFO,
            PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(
                web_flow_controller->web_contents()));

  auto* page_info_bubble = static_cast<PageInfoBubbleView*>(bubble);
  // Verify navigating to security sub-page and cookies sub-page does not
  // crash.
  page_info_bubble->OpenSecurityPage();
  page_info_bubble->OpenCookiesPage();

  // In a real browser, clicking the app icon while the bubble is showing
  // deactivates the bubble widget (closing it), while LocationIconView captures
  // suppression on mouse press so the subsequent mouse release does not
  // re-open the bubble. Simulate this sequence in the browser test:
  views::Widget* bubble_widget = bubble->GetWidget();
  views::test::WidgetDestroyedWaiter waiter(bubble_widget);

  const gfx::Point center = location_icon_view->GetLocalBounds().CenterPoint();
  const ui::MouseEvent press_event(
      ui::EventType::kMousePressed, center, center, base::TimeTicks::Now(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  location_icon_view->OnMousePressed(press_event);

  // Simulate the bubble being closed due to losing focus.
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  waiter.Wait();

  const ui::MouseEvent release_event(
      ui::EventType::kMouseReleased, center, center, base::TimeTicks::Now(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  location_icon_view->OnMouseReleased(release_event);

  // Because the button release was suppressed, no new bubble was created and
  // the bubble remains closed.
  EXPECT_FALSE(
      PageInfoBubbleViewBase::IsShowing(web_flow_controller->web_contents()));
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    OpenURLFromTab_RejectsCurrentTabAndRoutesNewTabToParent) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  // Verify CURRENT_TAB returns nullptr to preserve internal dialog navigation
  // behavior and prevent accidental parent tab navigation.
  content::OpenURLParams current_tab_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://example.com"),
          ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);
  EXPECT_EQ(nullptr, payment_handler_contents->GetDelegate()->OpenURLFromTab(
                         payment_handler_contents, current_tab_params,
                         base::NullCallback()));

  // Verify NEW_FOREGROUND_TAB (e.g. PageInfo "Learn more") routes to the
  // parent tab's WebContents.
  content::OpenURLParams new_tab_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL("https://example.com"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  content::WebContents* result =
      payment_handler_contents->GetDelegate()->OpenURLFromTab(
          payment_handler_contents, new_tab_params, base::NullCallback());
  EXPECT_NE(nullptr, result);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraInUseIndicator_TogglesOnVideoCapture) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  // Initial state: not capturing.
  EXPECT_NE(nullptr, web_flow_controller->GetPageInfoIconView());
  ASSERT_NE(nullptr, test_api(web_flow_controller).location_icon_view());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
  auto* const dashboard =
      test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  EXPECT_FALSE(dashboard->GetVisible());

  auto* const indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);
  ChipAnimationWaiter animation_waiter(indicator_chip);

  // Start video capture.
  VideoCaptureWaiter waiter(payment_handler_contents);
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  window.activeStream = stream;
                  return 'success';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(true);
  animation_waiter.WaitForExpandAnimation();

  // PermissionDashboardView should be visible, LocationIconView hidden.
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTooltipText());
  EXPECT_EQ(indicator_chip, web_flow_controller->GetPageInfoIconView());

  // Stop video capture.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  waiter.WaitForCaptureState(false);

  // Indicator stays visible and collapse timer should start.
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  // Fire collapse timer and wait for collapse animation to finish.
  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  animation_waiter.WaitForCollapseAnimation();

  if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
    test_api(web_flow_controller).fire_indicator_dismiss_timer();
  }

  // PermissionDashboardView should now be hidden, LocationIconView visible
  // again.
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
  EXPECT_EQ(test_api(web_flow_controller).location_icon_view(),
            web_flow_controller->GetPageInfoIconView());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraInUseIndicator_ExpandsAndAutoCollapses) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);

  ChipAnimationWaiter animation_waiter(indicator_chip);

  VideoCaptureWaiter waiter(payment_handler_contents);
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  window.activeStream = stream;
                  return 'success';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(true);
  animation_waiter.WaitForExpandAnimation();

  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTooltipText());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTextForTesting());
  // Verify collapse timer is running while expanded, then fire it.
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());
  animation_waiter.WaitForCollapseAnimation();

  // Collapsed indicator chip maintains fixed 24px circular width.
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());
  EXPECT_EQ(24, dashboard->GetPreferredSize().width());

  // Stop video capture and verify clean state restoration.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  waiter.WaitForCaptureState(false);

  // Stopping video capture while collapsed triggers the dismiss timer.
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_TRUE(dashboard->GetVisible());

  // Firing the dismiss timer hides the indicator chip.
  test_api(web_flow_controller).fire_indicator_dismiss_timer();
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraInUseIndicator_UpdatesParentTabAlert) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  tabs::TabAlertController* tab_alert_controller =
      tabs::TabAlertController::From(
          tabs::TabInterface::GetFromContents(GetActiveWebContents()));
  ASSERT_NE(nullptr, tab_alert_controller);

  // Initial state: parent tab has no video recording alert.
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kVideoRecording));

  {
    // Start video capture in the Payment Handler.
    VideoCaptureWaiter waiter(payment_handler_contents);
    ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                navigator.mediaDevices.getUserMedia({video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    return 'success';
                  })
                  .catch(err => err.name);
              )"));
    waiter.WaitForCaptureState(true);

    // Parent tab alert should show video recording.
    EXPECT_TRUE(
        tab_alert_controller->IsAlertActive(tabs::TabAlert::kVideoRecording));
    EXPECT_EQ(tabs::TabAlert::kVideoRecording,
              tab_alert_controller->GetAlertToShow());

    // Stop video capture in the Payment Handler.
    ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
                window.activeStream.getVideoTracks().forEach(t => t.stop());
                'stopped';
              )"));
    waiter.WaitForCaptureState(false);

    // Parent tab alert should be cleared.
    EXPECT_FALSE(
        tab_alert_controller->IsAlertActive(tabs::TabAlert::kVideoRecording));

    // Restart video capture in the Payment Handler.
    ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                navigator.mediaDevices.getUserMedia({video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    return 'success';
                  })
                  .catch(err => err.name);
              )"));
    waiter.WaitForCaptureState(true);
    EXPECT_TRUE(
        tab_alert_controller->IsAlertActive(tabs::TabAlert::kVideoRecording));
  }

  // Close the Payment Handler dialog while capture is still active to verify
  // Stop() releases the parent tab alert.
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  dialog_view()->CloseDialog();
  ASSERT_TRUE(WaitForObservedEvent());
  EXPECT_FALSE(
      tab_alert_controller->IsAlertActive(tabs::TabAlert::kVideoRecording));
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraInUseIndicator_IgnoresForeignWebContents) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);

  // Initial state: not capturing.
  ASSERT_NE(nullptr, test_api(web_flow_controller).permission_dashboard_view());
  EXPECT_FALSE(
      test_api(web_flow_controller).permission_dashboard_view()->GetVisible());
  ASSERT_NE(nullptr, test_api(web_flow_controller).location_icon_view());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Trigger video capture on parent tab WebContents.
  content::WebContents* parent_contents = GetActiveWebContents();
  GURL parent_url = parent_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(parent_url, parent_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  VideoCaptureWaiter parent_waiter(parent_contents);
  ASSERT_EQ("success", content::EvalJs(parent_contents, R"(
                         navigator.mediaDevices.getUserMedia({video: true})
                           .then(stream => {
                             window.activeStream = stream;
                             return 'success';
                           })
                           .catch(err => err.name);
                       )"));
  parent_waiter.WaitForCaptureState(true);

  // Verify Payment Handler indicator remains hidden (not affected by parent
  // tab).
  EXPECT_FALSE(
      test_api(web_flow_controller).permission_dashboard_view()->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Clean up parent stream.
  ASSERT_EQ("stopped", content::EvalJs(parent_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  parent_waiter.WaitForCaptureState(false);
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    PermissionPrompt_ShowsAnimatedRequestChipAndAnchorsBubble) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  // Initial state: not capturing, no prompt.
  EXPECT_FALSE(
      test_api(web_flow_controller).permission_dashboard_view()->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  PermissionPromptWaiter prompt_waiter(manager);

  // Add camera permission request.
  manager->AddRequest(payment_handler_contents->GetPrimaryMainFrame(),
                      std::make_unique<permissions::MockPermissionRequest>(
                          permissions::RequestType::kCameraStream));
  prompt_waiter.WaitUntilPromptAdded();

  // Verify prompt chip is displayed.
  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Verify bubble anchors to request_chip via GetPageInfoIconView().
  EXPECT_EQ(dashboard->GetRequestChip(),
            web_flow_controller->GetPageInfoIconView());

  // Test toggling: clicking the chip when prompt is active dismisses the
  // prompt.
  views::test::ButtonTestApi(dashboard->GetRequestChip())
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks::Now(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  prompt_waiter.WaitUntilPromptRemoved();
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    PermissionPrompt_AllowCameraHidesPromptImmediatelyAndTransitionsToInUseIndicator) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  // Initial state: not capturing, no prompt.
  EXPECT_FALSE(
      test_api(web_flow_controller).permission_dashboard_view()->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  PermissionPromptWaiter prompt_waiter(manager);

  // Add camera permission request.
  manager->AddRequest(payment_handler_contents->GetPrimaryMainFrame(),
                      std::make_unique<permissions::MockPermissionRequest>(
                          permissions::RequestType::kCameraStream));
  prompt_waiter.WaitUntilPromptAdded();

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_MEDIA_CAPTURE_VIDEO_ONLY_PERMISSION_CHIP),
      dashboard->GetRequestChip()->GetText());

  // Allow the request.
  manager->Accept(std::monostate());

  // In 1:1 parity with Omnibox, camera permission skips the confirmation chip
  // because the LHS activity indicator takes over upon capture. The prompt chip
  // is reset immediately, restoring location_icon_view until stream starts.
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_FALSE(dashboard->GetIndicatorChip()->GetVisible());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Video capture starts.
  GURL app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  ChipAnimationWaiter animation_waiter(dashboard->GetIndicatorChip());
  VideoCaptureWaiter waiter(payment_handler_contents);
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                         navigator.mediaDevices.getUserMedia({video: true})
                           .then(stream => {
                             window.activeStream = stream;
                             return 'success';
                           })
                           .catch(err => err.name);
                       )"));
  waiter.WaitForCaptureState(true);
  animation_waiter.WaitForExpandAnimation();

  // Indicator chip expands with "Camera in use".
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(dashboard->GetIndicatorChip()->GetVisible());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            dashboard->GetIndicatorChip()->GetText());
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Stop video stream and verify it holds visible while expanded.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  waiter.WaitForCaptureState(false);

  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  animation_waiter.WaitForCollapseAnimation();

  if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
    test_api(web_flow_controller).fire_indicator_dismiss_timer();
  }

  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    BlockedCameraIndicator_DismissalLifecycleAndRepeatDismissal) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  PermissionPromptWaiter prompt_waiter(manager);

  // Request camera via getUserMedia, triggering permission prompt.
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  prompt_waiter.WaitUntilPromptAdded();

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(dashboard->GetRequestChip()->GetVisible());

  PermissionChipView* const indicator_chip = dashboard->GetIndicatorChip();
  ChipAnimationWaiter animation_waiter(indicator_chip);

  // User dismisses prompt (e.g. clicking prompt close button).
  manager->Dismiss(std::monostate());

  // Prompt chip is reset, and blocked indicator chip is shown and expands.
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(PermissionChipTheme::kBlockedActivityIndicator,
            indicator_chip->GetThemeForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_NOT_ALLOWED),
            indicator_chip->GetTextForTesting());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Wait for expand animation to end.
  animation_waiter.WaitForExpandAnimation();
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().height());

  // Collapse timer (4s) starts.
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  // Fire collapse timer; indicator collapses to 24px circular icon.
  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());
  animation_waiter.WaitForCollapseAnimation();

  EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().height());
  EXPECT_EQ(24, dashboard->GetPreferredSize().width());
  EXPECT_EQ(24, dashboard->GetPreferredSize().height());

  // Compact dismiss timer (4s) starts.
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());

  // Second camera request while compact dismiss timer is active.
  PermissionPromptWaiter second_prompt_waiter(manager);
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  second_prompt_waiter.WaitUntilPromptAdded();

  // Dismiss second prompt; blocked indicator remains in compact mode and
  // resets dismiss timer.
  manager->Dismiss(std::monostate());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().height());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());

  // Fire reset compact dismiss timer; indicator hides and LocationIconView is
  // restored.
  test_api(web_flow_controller).fire_indicator_dismiss_timer();
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_FALSE(indicator_chip->GetVisible());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Verify committed navigation immediately hides an active blocked indicator.
  PermissionPromptWaiter nav_prompt_waiter(manager);
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  nav_prompt_waiter.WaitUntilPromptAdded();
  manager->Dismiss(std::monostate());
  EXPECT_TRUE(indicator_chip->GetVisible());

  ASSERT_TRUE(content::NavigateToURL(
      payment_handler_contents,
      https_server()->GetURL("a.com", "/payment_handler.html")));
  EXPECT_FALSE(indicator_chip->GetVisible());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    BlockedCameraIndicator_PreBlockedCamera_ClickWhileExpandingOpensPageInfoAndHidesOnClose) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  // Pre-block camera for payment app origin.
  GURL app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(app_url, app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  PermissionChipView* const indicator_chip = dashboard->GetIndicatorChip();

  ChipAnimationWaiter animation_waiter(indicator_chip);

  // Request camera via getUserMedia; pre-blocked origin is denied by
  // controller.
  ASSERT_EQ("NotAllowedError", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(() => 'unexpected')
                .catch(err => err.name);
            )"));

  // Verify blocked indicator is shown and expands.
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(PermissionChipTheme::kBlockedActivityIndicator,
            indicator_chip->GetThemeForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_NOT_ALLOWED),
            indicator_chip->GetTextForTesting());
  EXPECT_FALSE(
      test_api(web_flow_controller).location_icon_view()->GetVisible());

  // Click indicator chip immediately while it is still expanding.
  views::test::ButtonTestApi(indicator_chip)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks::Now(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  views::BubbleDialogDelegateView* page_info =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(
          payment_handler_contents);
  ASSERT_NE(nullptr, page_info);
  page_info->set_close_on_deactivate(false);

  views::Widget* page_info_widget = page_info->GetWidget();
  ASSERT_NE(nullptr, page_info_widget);
  views::test::WidgetDestroyedWaiter bubble_destroyed_waiter(page_info_widget);

  // Wait for expand animation to finish while PageInfo is open.
  animation_waiter.WaitForExpandAnimation();

  // Verify collapse timer is NOT started by OnExpandAnimationEnded while
  // PageInfo is open.
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  // Close PageInfo bubble.
  page_info_widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  bubble_destroyed_waiter.Wait();

  // Closing PageInfo dismisses the blocked indicator and restores
  // location_icon_view.
  EXPECT_FALSE(indicator_chip->GetVisible());
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    BlockedCameraIndicator_ToInUseCapture_ResetsThemeAndIcon) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  PermissionPromptWaiter prompt_waiter(manager);

  // Request camera via getUserMedia, triggering permission prompt.
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  prompt_waiter.WaitUntilPromptAdded();

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  PermissionChipView* const indicator_chip = dashboard->GetIndicatorChip();

  ChipAnimationWaiter expand_waiter(indicator_chip);

  // Explicitly deny prompt to trigger blocked indicator.
  manager->Deny(std::monostate());
  expand_waiter.WaitForExpandAnimation();

  EXPECT_EQ(PermissionChipTheme::kBlockedActivityIndicator,
            indicator_chip->GetThemeForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_NOT_ALLOWED),
            indicator_chip->GetTextForTesting());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  // Allow camera permission so getUserMedia can start capture.
  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  // Start active video capture.
  VideoCaptureWaiter video_waiter(payment_handler_contents);
  ChipAnimationWaiter in_use_expand_waiter(indicator_chip);
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    window.captureResult = navigator.mediaDevices.getUserMedia({video: true})
      .then(stream => {
        window.activeStream = stream;
        return 'success';
      })
      .catch(err => err.name);
  )");
  video_waiter.WaitForCaptureState(true);

  // Blocked timers should be stopped, and theme/icon reset to in-use.
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_EQ(PermissionChipTheme::kInUseActivityIndicator,
            indicator_chip->GetThemeForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTextForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTooltipText());

  in_use_expand_waiter.WaitForExpandAnimation();

  // Indicator collapse timer should run for in-use capture.
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());
  EXPECT_EQ(PaymentHandlerWebFlowViewController::IndicatorType::kInUse,
            test_api(web_flow_controller).indicator_type());

  ASSERT_EQ("success",
            content::EvalJs(payment_handler_contents, "window.captureResult;"));

  // Stop video capture and verify clean state restoration.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  video_waiter.WaitForCaptureState(false);

  // In-use indicator stays visible and collapse timer continues to run.
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  in_use_expand_waiter.WaitForCollapseAnimation();

  if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
    test_api(web_flow_controller).fire_indicator_dismiss_timer();
  }

  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    BlockedCameraIndicator_RepeatRequestShowsCompactIconWithoutExpanding) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  PermissionChipView* const indicator_chip = dashboard->GetIndicatorChip();

  // First request: dismiss prompt and let verbose indicator expand and hide.
  {
    PermissionPromptWaiter prompt_waiter(manager);
    content::ExecuteScriptAsync(payment_handler_contents, R"(
      navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
    )");
    prompt_waiter.WaitUntilPromptAdded();

    ChipAnimationWaiter expand_waiter(indicator_chip);
    manager->Dismiss(std::monostate());
    expand_waiter.WaitForExpandAnimation();

    ChipAnimationWaiter collapse_waiter(indicator_chip);
    test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
    collapse_waiter.WaitForCollapseAnimation();

    test_api(web_flow_controller).fire_indicator_dismiss_timer();
    EXPECT_FALSE(indicator_chip->GetVisible());
    EXPECT_TRUE(
        test_api(web_flow_controller).location_icon_view()->GetVisible());
  }

  // Second request: re-request camera. Since verbose indicator was already
  // displayed, subsequent disallow shows compact 24px icon directly.
  {
    PermissionPromptWaiter prompt_waiter(manager);
    content::ExecuteScriptAsync(payment_handler_contents, R"(
      navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
    )");
    prompt_waiter.WaitUntilPromptAdded();

    manager->Dismiss(std::monostate());

    EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
    EXPECT_TRUE(dashboard->GetVisible());
    EXPECT_TRUE(indicator_chip->GetVisible());
    EXPECT_EQ(PermissionChipTheme::kBlockedActivityIndicator,
              indicator_chip->GetThemeForTesting());
    EXPECT_EQ(
        PaymentHandlerWebFlowViewController::IndicatorDisplayPhase::kCompact,
        test_api(web_flow_controller).indicator_phase());
    EXPECT_FALSE(test_api(web_flow_controller)
                     .is_indicator_chip_collapse_timer_running());
    EXPECT_TRUE(
        test_api(web_flow_controller).is_indicator_dismiss_timer_running());

    test_api(web_flow_controller).fire_indicator_dismiss_timer();
    EXPECT_FALSE(indicator_chip->GetVisible());
    EXPECT_FALSE(dashboard->GetVisible());
    EXPECT_TRUE(
        test_api(web_flow_controller).location_icon_view()->GetVisible());
  }
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    PermissionPrompt_CollapsesActiveBlockedIndicatorAndExpandsPromptCleanly) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  PermissionPromptWaiter prompt_waiter(manager);

  // Request camera via getUserMedia, triggering permission prompt.
  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  prompt_waiter.WaitUntilPromptAdded();

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  EXPECT_NE(nullptr, dashboard->GetDividerView()->background());

  PermissionChipView* const indicator_chip = dashboard->GetIndicatorChip();
  ChipAnimationWaiter expand_waiter(indicator_chip);

  // User dismisses prompt (e.g. clicking prompt close button).
  manager->Dismiss(std::monostate());

  // Wait for expand animation to end.
  expand_waiter.WaitForExpandAnimation();

  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_GT(indicator_chip->GetPreferredSize().width(), 24);

  // Now, while indicator is expanded, request camera again via getUserMedia.
  ChipAnimationWaiter prompt_expand_waiter(dashboard->GetRequestChip());
  ChipAnimationWaiter indicator_collapse_waiter(indicator_chip);
  PermissionPromptWaiter prompt_waiter2(manager);

  content::ExecuteScriptAsync(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});
  )");
  prompt_waiter2.WaitUntilPromptAdded();

  // Prompt chip must remain hidden while indicator is collapsing.
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());

  // Verify OnPromptAdded() triggers collapse on indicator chip
  indicator_collapse_waiter.WaitForCollapseAnimation();

  EXPECT_LE(dashboard->GetPreferredSize().width(), 176);

  // Wait for prompt chip to expand once indicator collapse animation ends.
  prompt_expand_waiter.WaitForExpandAnimation();

  EXPECT_TRUE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_GT(dashboard->GetRequestChip()->GetPreferredSize().width(), 24);

  // Dismiss prompt to cleanly remove prompt UI before test teardown.
  manager->Dismiss(std::monostate());
  prompt_waiter2.WaitUntilPromptRemoved();
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
    test_api(web_flow_controller).fire_indicator_dismiss_timer();
  }
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    CameraInUseIndicator_CaptureStopsImmediately_HoldsAndAutoHides) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);

  ChipAnimationWaiter animation_waiter(indicator_chip);
  VideoCaptureWaiter waiter(payment_handler_contents);

  // Request camera and immediately stop tracks upon acquiring the stream.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  stream.getVideoTracks().forEach(t => t.stop());
                  return 'stopped';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(false);

  // In parity with Omnibox, stopping capture immediately does not cut off the
  // indicator. The chip animates expand and holds minimum duration.
  animation_waiter.WaitForExpandAnimation();
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_TRUE(indicator_chip->GetVisible());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_CAMERA_IN_USE),
            indicator_chip->GetTextForTesting());
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_chip_collapse_timer_running());

  // Fire collapse timer after 4s hold.
  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  animation_waiter.WaitForCollapseAnimation();

  if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
    test_api(web_flow_controller).fire_indicator_dismiss_timer();
  }

  // Total display time exceeded minimum hold duration, auto-hiding cleanly.
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    CameraInUseIndicator_CaptureRestartsDuringHold_ResumesWithoutFlicker) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  auto* const dashboard =
      test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* const indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);

  VideoCaptureWaiter waiter(payment_handler_contents);

  // First capture: expand, collapse, and stop.
  ChipAnimationWaiter animation_waiter(indicator_chip);
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  window.activeStream = stream;
                  return 'success';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(true);
  animation_waiter.WaitForExpandAnimation();
  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  animation_waiter.WaitForCollapseAnimation();

  // Stop video capture -> enters compact hold (dismiss timer is running).
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  waiter.WaitForCaptureState(false);
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_TRUE(dashboard->GetVisible());

  // Restart video capture during hold. Dismiss timer is cancelled and the
  // indicator stays compact without re-expanding or flickering.
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  window.activeStream = stream;
                  return 'success';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(true);
  EXPECT_FALSE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_TRUE(dashboard->GetVisible());
  EXPECT_FALSE(indicator_chip->IsAnimating());
  EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());

  // Stop capture again. Enters compact hold; firing timer hides indicator.
  ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
              window.activeStream.getVideoTracks().forEach(t => t.stop());
              'stopped';
            )"));
  waiter.WaitForCaptureState(false);
  EXPECT_TRUE(
      test_api(web_flow_controller).is_indicator_dismiss_timer_running());
  EXPECT_TRUE(dashboard->GetVisible());
  test_api(web_flow_controller).fire_indicator_dismiss_timer();
  EXPECT_FALSE(dashboard->GetVisible());
  EXPECT_TRUE(test_api(web_flow_controller).location_icon_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    PaymentHandlerWebFlowViewCameraTest,
    CameraInUseIndicator_RepeatRequestShowsCompactIconWithoutExpanding) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  auto* const dashboard =
      test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* const indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);

  VideoCaptureWaiter waiter(payment_handler_contents);

  // First request: expands, collapses, and hides after hold duration.
  {
    ChipAnimationWaiter animation_waiter(indicator_chip);
    ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                navigator.mediaDevices.getUserMedia({video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    return 'success';
                  })
                  .catch(err => err.name);
              )"));
    waiter.WaitForCaptureState(true);
    animation_waiter.WaitForExpandAnimation();

    ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
                window.activeStream.getVideoTracks().forEach(t => t.stop());
                'stopped';
              )"));
    waiter.WaitForCaptureState(false);

    test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
    animation_waiter.WaitForCollapseAnimation();

    if (test_api(web_flow_controller).is_indicator_dismiss_timer_running()) {
      test_api(web_flow_controller).fire_indicator_dismiss_timer();
    }

    EXPECT_FALSE(dashboard->GetVisible());
    EXPECT_TRUE(
        test_api(web_flow_controller).location_icon_view()->GetVisible());
  }

  // Second request: since verbose indicator was already displayed on this tab,
  // subsequent camera access directly shows the compact 24px icon.
  {
    ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                navigator.mediaDevices.getUserMedia({video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    return 'success';
                  })
                  .catch(err => err.name);
              )"));
    waiter.WaitForCaptureState(true);

    EXPECT_TRUE(dashboard->GetVisible());
    EXPECT_TRUE(indicator_chip->GetVisible());
    EXPECT_FALSE(indicator_chip->IsAnimating());
    EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());
    EXPECT_EQ(
        PaymentHandlerWebFlowViewController::IndicatorDisplayPhase::kCompact,
        test_api(web_flow_controller).indicator_phase());
    EXPECT_FALSE(test_api(web_flow_controller)
                     .is_indicator_chip_collapse_timer_running());

    // Stop capture: enters compact dismiss timer.
    ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
                window.activeStream.getVideoTracks().forEach(t => t.stop());
                'stopped';
              )"));
    waiter.WaitForCaptureState(false);
    EXPECT_TRUE(
        test_api(web_flow_controller).is_indicator_dismiss_timer_running());

    // Spamming capture during hold resets the dismiss timer.
    ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
                navigator.mediaDevices.getUserMedia({video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    return 'success';
                  })
                  .catch(err => err.name);
              )"));
    waiter.WaitForCaptureState(true);
    EXPECT_FALSE(
        test_api(web_flow_controller).is_indicator_dismiss_timer_running());
    EXPECT_FALSE(indicator_chip->IsAnimating());
    EXPECT_EQ(24, indicator_chip->GetPreferredSize().width());

    ASSERT_EQ("stopped", content::EvalJs(payment_handler_contents, R"(
                window.activeStream.getVideoTracks().forEach(t => t.stop());
                'stopped';
              )"));
    waiter.WaitForCaptureState(false);
    EXPECT_TRUE(
        test_api(web_flow_controller).is_indicator_dismiss_timer_running());

    test_api(web_flow_controller).fire_indicator_dismiss_timer();
    EXPECT_FALSE(dashboard->GetVisible());
    EXPECT_TRUE(
        test_api(web_flow_controller).location_icon_view()->GetVisible());
  }
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       IndicatorChip_TogglesPageInfoClosedOnSecondClick) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* web_flow_controller = static_cast<PaymentHandlerWebFlowViewController*>(
      test_api(dialog_view()).controller_map()->at(top_view).get());
  ASSERT_NE(nullptr, web_flow_controller);

  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* indicator_chip = dashboard->GetIndicatorChip();
  ASSERT_NE(nullptr, indicator_chip);

  ChipAnimationWaiter animation_waiter(indicator_chip);

  VideoCaptureWaiter waiter(payment_handler_contents);
  ASSERT_EQ("success", content::EvalJs(payment_handler_contents, R"(
              navigator.mediaDevices.getUserMedia({video: true})
                .then(stream => {
                  window.activeStream = stream;
                  return 'success';
                })
                .catch(err => err.name);
            )"));
  waiter.WaitForCaptureState(true);
  animation_waiter.WaitForExpandAnimation();

  // Fire collapse timer and wait for collapse animation so indicator is in
  // kCompact state.
  test_api(web_flow_controller).fire_indicator_chip_collapse_timer();
  animation_waiter.WaitForCollapseAnimation();
  EXPECT_EQ(
      PaymentHandlerWebFlowViewController::IndicatorDisplayPhase::kCompact,
      test_api(web_flow_controller).indicator_phase());

  const ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                                   gfx::Point(), base::TimeTicks::Now(),
                                   ui::EF_LEFT_MOUSE_BUTTON,
                                   ui::EF_LEFT_MOUSE_BUTTON);

  // First click: opens PageInfo bubble.
  indicator_chip->OnMousePressed(mouse_event);
  views::test::ButtonTestApi(indicator_chip).NotifyClick(mouse_event);

  views::BubbleDialogDelegateView* bubble =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(
          payment_handler_contents);
  ASSERT_NE(nullptr, bubble);
  EXPECT_EQ(PageInfoBubbleViewBase::BUBBLE_PAGE_INFO,
            PageInfoBubbleViewBase::GetShownBubbleTypeForTesting(
                payment_handler_contents));

  // Second click while PageInfo is showing: toggles PageInfo closed.
  views::Widget* bubble_widget = bubble->GetWidget();
  ASSERT_NE(nullptr, bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  indicator_chip->OnMousePressed(mouse_event);
  views::test::ButtonTestApi(indicator_chip).NotifyClick(mouse_event);

  destroyed_waiter.Wait();
  EXPECT_FALSE(PageInfoBubbleViewBase::IsShowing(payment_handler_contents));

  dialog_view()->CloseDialog();
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       PromptAction_Granted) {
  base::HistogramTester histogram_tester;
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  {
    PermissionPromptWaiter prompt_waiter(manager);

    manager->AddRequest(payment_handler_contents->GetPrimaryMainFrame(),
                        std::make_unique<permissions::MockPermissionRequest>(
                            permissions::RequestType::kCameraStream));
    prompt_waiter.WaitUntilPromptAdded();
  }

  manager->Accept(std::monostate());

  histogram_tester.ExpectUniqueSample("PaymentRequest.Camera.PromptAction",
                                      permissions::PermissionAction::GRANTED,
                                      1);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       PromptAction_Dismissed) {
  base::HistogramTester histogram_tester;
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  {
    PermissionPromptWaiter prompt_waiter(manager);

    manager->AddRequest(payment_handler_contents->GetPrimaryMainFrame(),
                        std::make_unique<permissions::MockPermissionRequest>(
                            permissions::RequestType::kCameraStream));
    prompt_waiter.WaitUntilPromptAdded();
  }

  manager->Dismiss(std::monostate());

  histogram_tester.ExpectUniqueSample("PaymentRequest.Camera.PromptAction",
                                      permissions::PermissionAction::DISMISSED,
                                      1);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       MediaAccessRequest_WindowClosedDuringPrompt) {
  base::HistogramTester histogram_tester;
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  {
    PermissionPromptWaiter prompt_waiter(manager);
    EXPECT_TRUE(content::ExecJs(
        payment_handler_contents,
        "navigator.mediaDevices.getUserMedia({video: true}).catch(() => {});",
        content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
    prompt_waiter.WaitUntilPromptAdded();
  }

  histogram_tester.ExpectUniqueSample("PaymentRequest.Camera.AccessRequested",
                                      true, 1);
  histogram_tester.ExpectTotalCount("PaymentRequest.Camera.RequestOutcome", 0);

  // Close the dialog while the prompt is active.
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  dialog_view()->CloseDialog();
  ASSERT_TRUE(WaitForObservedEvent());

  // Window closure dismisses the pending media request.
  histogram_tester.ExpectUniqueSample("PaymentRequest.Camera.AccessRequested",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Camera.RequestOutcome",
      blink::mojom::MediaStreamRequestResult::PERMISSION_DISMISSED, 1);
  histogram_tester.ExpectTotalCount("PaymentRequest.Camera.PromptAction", 0);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       MediaAccessResponse_ErrorAndSystemMetrics) {
  base::HistogramTester histogram_tester;
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);

  // Verify that PaymentRequest.Camera.RequestOutcome properly records all valid
  // MediaStreamRequestResult enum values passed to OnMediaAccessResponse.
  size_t expected_count = 0;
  for (auto i = std::to_underlying(
           blink::mojom::MediaStreamRequestResult::kMinValue);
       i <=
       std::to_underlying(blink::mojom::MediaStreamRequestResult::kMaxValue);
       ++i) {
    auto result = static_cast<blink::mojom::MediaStreamRequestResult>(i);
    if (!blink::mojom::IsKnownEnumValue(result)) {
      continue;
    }
    test_api(web_flow_controller)
        .OnMediaAccessResponse(base::DoNothing(),
                               blink::mojom::StreamDevicesSet(), result,
                               /*ui=*/nullptr);
    histogram_tester.ExpectBucketCount("PaymentRequest.Camera.RequestOutcome",
                                       result, 1);
    ++expected_count;
  }
  histogram_tester.ExpectTotalCount("PaymentRequest.Camera.RequestOutcome",
                                    expected_count);
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       MediaAccessRequest_RecordsCameraMetrics) {
  base::HistogramTester histogram_tester;
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* sheet_controller =
      test_api(dialog_view()).controller_map()->at(top_view).get();
  auto* web_flow_controller =
      static_cast<PaymentHandlerWebFlowViewController*>(sheet_controller);
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();
  ASSERT_NE(nullptr, payment_handler_contents);

  // 1. Audio-only request is rejected and records AccessRequested as false.
  std::string audio_result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({audio: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )")
                                 .ExtractString();
  EXPECT_EQ("NotSupportedError", audio_result);
  histogram_tester.ExpectBucketCount("PaymentRequest.Camera.AccessRequested",
                                     false, 1);
  histogram_tester.ExpectBucketCount("PaymentRequest.Camera.AccessRequested",
                                     true, 0);
  histogram_tester.ExpectTotalCount("PaymentRequest.Camera.RequestOutcome", 0);

  // 2. Pre-grant camera permission for the origin so getUserMedia({video:
  // true}) succeeds through RequestMediaAccessPermission and
  // OnMediaAccessResponse.
  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  std::string video_result = content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: true})
      .then(stream =>
          stream.getVideoTracks().length > 0 ? 'success' : 'no-tracks')
      .catch(err => err.name);
  )")
                                 .ExtractString();
  EXPECT_EQ("success", video_result);

  histogram_tester.ExpectBucketCount("PaymentRequest.Camera.AccessRequested",
                                     true, 1);
  histogram_tester.ExpectTotalCount("PaymentRequest.Camera.AccessRequested", 2);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Camera.RequestOutcome",
      blink::mojom::MediaStreamRequestResult::OK, 1);

  // 3. Close the dialog for clean teardown.
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  dialog_view()->CloseDialog();
  ASSERT_TRUE(WaitForObservedEvent());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       CameraBlockedByPermissionsPolicy) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* web_flow_controller = static_cast<PaymentHandlerWebFlowViewController*>(
      test_api(dialog_view()).controller_map()->at(top_view).get());
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(payment_app_url, payment_app_url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  ASSERT_TRUE(content::ExecJs(payment_handler_contents, R"(
    new Promise(resolve => {
      const iframe = document.createElement('iframe');
      iframe.allow = "camera 'none'";
      iframe.src = location.href;
      iframe.onload = resolve;
      document.body.appendChild(iframe);
    });
  )"));

  content::RenderFrameHost* subframe_rfh =
      content::ChildFrameAt(payment_handler_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(nullptr, subframe_rfh);

  EXPECT_EQ("NotAllowedError", content::EvalJs(subframe_rfh, R"(
    navigator.mediaDevices.getUserMedia({video: true})
      .then(() => 'allowed')
      .catch(err => err.name);
  )"));

  EXPECT_FALSE(
      test_api(web_flow_controller).permission_dashboard_view()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(PaymentHandlerWebFlowViewCameraTest,
                       NonCameraPermissionRequestsDenied) {
  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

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

  views::View* top_view = test_api(dialog_view()).view_stack()->top();
  auto* web_flow_controller = static_cast<PaymentHandlerWebFlowViewController*>(
      test_api(dialog_view()).controller_map()->at(top_view).get());
  content::WebContents* payment_handler_contents =
      web_flow_controller->web_contents();

  GURL payment_app_url = payment_handler_contents->GetLastCommittedURL();
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  ASSERT_EQ(CONTENT_SETTING_ASK, settings_map->GetContentSetting(
                                     payment_app_url, payment_app_url,
                                     ContentSettingsType::NOTIFICATIONS));
  EXPECT_EQ("default", content::EvalJs(payment_handler_contents,
                                       "Notification.requestPermission()"));
  EXPECT_EQ(CONTENT_SETTING_ASK, settings_map->GetContentSetting(
                                     payment_app_url, payment_app_url,
                                     ContentSettingsType::NOTIFICATIONS));

  auto* dashboard = test_api(web_flow_controller).permission_dashboard_view();
  ASSERT_NE(nullptr, dashboard);
  auto* manager = permissions::PermissionRequestManager::FromWebContents(
      payment_handler_contents);
  ASSERT_NE(nullptr, manager);

  // Every non-camera permission request type sent to PermissionRequestManager
  // is immediately cancelled without showing a prompt.
  for (int i = 0; i <= std::to_underlying(permissions::RequestType::kMaxValue);
       ++i) {
    auto request_type = static_cast<permissions::RequestType>(i);
    if (request_type == permissions::RequestType::kCameraStream) {
      continue;
    }
    permissions::MockPermissionRequest::MockPermissionRequestState state;
    manager->AddRequest(payment_handler_contents->GetPrimaryMainFrame(),
                        std::make_unique<permissions::MockPermissionRequest>(
                            request_type, state.GetWeakPtr()));
    EXPECT_TRUE(state.cancelled);
    EXPECT_FALSE(state.granted);
    EXPECT_FALSE(manager->IsRequestInProgress());
    EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  }

  // Camera requests with pan-tilt-zoom are rejected as unsupported without
  // prompting.
  EXPECT_EQ("NotSupportedError", content::EvalJs(payment_handler_contents, R"(
    navigator.mediaDevices.getUserMedia({video: {pan: true}})
      .then(() => 'allowed')
      .catch(e => e.name);
  )"));
  EXPECT_FALSE(manager->IsRequestInProgress());
  EXPECT_FALSE(dashboard->GetRequestChip()->GetVisible());
  EXPECT_EQ(CONTENT_SETTING_ASK,
            settings_map->GetContentSetting(
                payment_app_url, payment_app_url,
                ContentSettingsType::CAMERA_PAN_TILT_ZOOM));

  // Pre-existing ALLOW grants in the user's profile continue working without
  // prompting.
  settings_map->SetContentSettingDefaultScope(
      payment_app_url, payment_app_url, ContentSettingsType::NOTIFICATIONS,
      CONTENT_SETTING_ALLOW);
  EXPECT_EQ("granted", content::EvalJs(payment_handler_contents,
                                       "Notification.requestPermission()"));
}

}  // namespace payments
