// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/payments/payment_request_dialog_view.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/numerics/clamped_math.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/views/extensions/security_dialog_tracker.h"
#include "chrome/browser/ui/views/payments/contact_info_editor_view_controller.h"
#include "chrome/browser/ui/views/payments/error_message_view_controller.h"
#include "chrome/browser/ui/views/payments/order_summary_view_controller.h"
#include "chrome/browser/ui/views/payments/payment_app_loading_view.h"
#include "chrome/browser/ui/views/payments/payment_handler_web_flow_view_controller.h"
#include "chrome/browser/ui/views/payments/payment_method_view_controller.h"
#include "chrome/browser/ui/views/payments/payment_request_views_util.h"
#include "chrome/browser/ui/views/payments/payment_sheet_view_controller.h"
#include "chrome/browser/ui/views/payments/profile_list_view_controller.h"
#include "chrome/browser/ui/views/payments/shipping_address_editor_view_controller.h"
#include "chrome/browser/ui/views/payments/shipping_option_view_controller.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/payments/content/payment_request.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/features.h"
#include "components/payments/core/journey_logger.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/views/background.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/view_hierarchy_changed_details.h"

namespace payments {

namespace {

// The minimum ratio of browser window to Payment Request/Handler dialog that is
// considered "large enough". We add a small buffer because even if the dialog
// can technically fit, it's a bad experience if it consumes the entire window.
constexpr float kMinimumWindowToDialogRatio = 1.05f;

// The ratio of browser content area to payment handler dialog used when
// shrinking a dialog with a preferred size to fit the browser. It is larger
// than kMinimumWindowToDialogRatio because the dialog also needs room for its
// frame and its offset within the browser window, so that the shrunk dialog
// still passes GetWindowSizeCheckResult().
constexpr float kShrinkToBrowserRatio = 1.15f;

// The amount of time to wait before re-checking if the dialog fits in the
// browser window during a resize.
constexpr int kResizeThrottleMs = 100;

constexpr char kLoadingViewShownDurationCompletedHistogramName[] =
    "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Completed";
constexpr char kLoadingViewShownDurationAbortedHistogramName[] =
    "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Aborted";

views::Widget* GetBrowserWindowWidget(content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  return views::Widget::GetTopLevelWidgetForNativeView(
      web_contents->GetNativeView());
}

// This function creates an instance of a PaymentRequestSheetController
// subclass of concrete type |Controller|, passing it non-owned pointers to
// |dialog| and the |request| that initiated that dialog. |map| should be owned
// by |dialog|.
std::unique_ptr<views::View> CreateViewAndInstallController(
    std::unique_ptr<PaymentRequestSheetController> controller,
    payments::ControllerMap* map) {
  std::unique_ptr<views::View> view = controller->CreateView();
  (*map)[view.get()] = std::move(controller);
  return view;
}

gfx::Size GetDefaultDialogSize() {
  return gfx::Size(
      views::LayoutProvider::Get()->GetSnappedDialogWidth(kDialogMinWidth),
      kDialogHeight);
}

}  // namespace

// static
base::WeakPtr<PaymentRequestDialogView> PaymentRequestDialogView::Create(
    base::WeakPtr<PaymentRequest> request) {
  return (new PaymentRequestDialogView(request, /*observer=*/nullptr))
      ->weak_ptr_factory_.GetWeakPtr();
}

void PaymentRequestDialogView::RequestFocus() {
  if (loading_view_overlay_ && loading_view_overlay_->GetVisible()) {
    loading_view_overlay_->RequestFocus();
  } else if (view_stack_) {
    view_stack_->RequestFocus();
  }
}

views::View* PaymentRequestDialogView::GetInitiallyFocusedView() {
  return view_stack_;
}

void PaymentRequestDialogView::OnDialogClosed() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!loading_view_shown_time_.is_null()) {
    base::UmaHistogramTimes(kLoadingViewShownDurationAbortedHistogramName,
                            base::TimeTicks::Now() - loading_view_shown_time_);
    loading_view_shown_time_ = base::TimeTicks();
  }
  // Called when the widget is about to close. We send a message to the
  // PaymentRequest object to signal user cancellation.
  //
  // The order of destruction is important here. First destroy all the views
  // because they may have pointers/delegates to their controllers. Then destroy
  // all the controllers, because they may have pointers to PaymentRequestSpec/
  // PaymentRequestState. Then send the signal to PaymentRequest to destroy.
  being_closed_ = true;
  for (const auto& controller : controller_map_) {
    controller.second->Stop();
  }
  RemoveChildViewT(std::exchange(view_stack_, nullptr));
  controller_map_.clear();
  if (request_) {
    request_->OnUserCancelled();
  }

  if (observer_for_testing_) {
    observer_for_testing_->OnDialogClosed();
  }
}

bool PaymentRequestDialogView::ShouldShowCloseButton() const {
  // Don't show the normal close button on the dialog. This is because the
  // typical dialog header doesn't allow displaying anything other that the
  // title and the close button. This is insufficient for the PaymentRequest
  // dialog, which must sometimes show the back arrow next to the title.
  // Moreover, the title (and back arrow) should animate with the view they're
  // attached to.
  return false;
}

void PaymentRequestDialogView::ShowDialog() {
  const WindowSizeCheckResult window_size_check_result =
      GetWindowSizeCheckResult();
  if (window_size_check_result == WindowSizeCheckResult::kDoesNotFit) {
    VLOG(2) << "ShowDialog: Rejected because dialog does not fit";
    request_->SetWindowSizeCheckRejectionReason(
        JourneyLogger::WindowSizeCheckRejectionReason::kRejectedAtShow);
    request_->OnInternalError(errors::kBrowserWindowTooSmall);

    // Because we never handed over ownership of this object to the widget in
    // ShowWebModalDialogViews, we need to manually delete ourselves.
    //
    // TODO(crbug.com/483413436): Refactor ownership model so that explicit
    // deletion of 'this' is not required.
    delete this;
    return;
  }

  // Only record a passing result if the dialog was actually measured. Later
  // rejections (e.g. on resize) overwrite this value.
  if (window_size_check_result == WindowSizeCheckResult::kFits) {
    request_->SetWindowSizeCheckRejectionReason(
        JourneyLogger::WindowSizeCheckRejectionReason::kNotRejected);
  }

  views::Widget* widget = constrained_window::ShowWebModalDialogViews(
      this, request_->web_contents());
  extensions::SecurityDialogTracker::GetInstance()->AddSecurityDialog(widget);
  occlusion_observation_.Observe(widget);
}

void PaymentRequestDialogView::CloseDialog() {
  if (GetWidget()) {
    if (base::FeatureList::IsEnabled(
            features::kPaymentRequestMandatoryPaymentAppUi)) {
      // To avoid deleting the PaymentRequest and ChromePaymentRequestDelegate
      // while their methods are on the call stack, we post a task to close the
      // widget.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&views::Widget::Close, GetWidget()->GetWeakPtr()));
    } else {
      // This calls PaymentRequestDialogView::Cancel() before closing.
      // ViewHierarchyChanged() also gets called after Cancel().
      GetWidget()->Close();
    }
  }
}

void PaymentRequestDialogView::ShowErrorMessage() {
  if (being_closed_ || !request_ || !request_->spec()) {
    return;
  }

  // Pushing with `animate = false` synchronously hides covered sheets
  // (including any Payment Handler WebView). Hiding that opaque Aura window
  // synchronously recomputes occlusion, which can transition a discarded or
  // needs-reload merchant tab to VISIBLE and tear down `request_` (and, when
  // widget close is synchronous, this dialog) before Push() returns.
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  view_stack_->Push(CreateViewAndInstallController(
                        std::make_unique<ErrorMessageViewController>(
                            request_->spec(), request_->state(),
                            weak_ptr_factory_.GetWeakPtr()),
                        &controller_map_),
                    /* animate = */ false);
  if (!weak_this || being_closed_ || !request_) {
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kPaymentRequestMandatoryPaymentAppUi)) {
    int width = views::LayoutProvider::Get()->GetSnappedDialogWidth(
        kPreferredPaymentHandlerDialogWidth);
    int preferred_height = view_stack_->top()->GetHeightForWidth(width);
    int height = std::clamp(preferred_height,
                            kPreferredPaymentHandlerErrorMessageDialogHeight,
                            kPreferredPaymentHandlerDialogHeight);
    ResizeDialogWindow(gfx::Size(width, height));
  }

  HideProcessingSpinner();

  if (observer_for_testing_) {
    observer_for_testing_->OnErrorMessageShown();
  }
}

void PaymentRequestDialogView::ShowProcessingSpinner() {
  CHECK(!throbber_overlay_);

  // Create an overlay with a centered spinner and "Processing" label.
  throbber_overlay_ = AddChildView(std::make_unique<views::View>());

  throbber_overlay_->SetPaintToLayer();
  // Currently layers don't clip to the bounds of the parent window opaque
  // layer. Until this is fixed, we have to set rounded corners directly here.
  //
  // TODO(crbug.com/358379367): Remove once layers obey the clip by default.
  throbber_overlay_->layer()->SetRoundedCornerRadius(
      gfx::RoundedCornersF(GetCornerRadius()));
  // The throbber overlay has to have a solid white background to hide whatever
  // would be under it.
  throbber_overlay_->SetBackground(
      views::CreateSolidBackground(ui::kColorDialogBackground));

  views::BoxLayout* layout =
      throbber_overlay_->SetLayoutManager(std::make_unique<views::BoxLayout>(
          views::BoxLayout::Orientation::kVertical));
  layout->set_main_axis_alignment(views::BoxLayout::MainAxisAlignment::kCenter);
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);

  throbber_overlay_->AddChildView(std::make_unique<views::Throbber>())->Start();
  throbber_overlay_->AddChildView(std::make_unique<views::Label>(
      l10n_util::GetStringUTF16(IDS_PAYMENTS_PROCESSING_MESSAGE)));

  view_stack_->SetVisible(false);
  if (observer_for_testing_) {
    observer_for_testing_->OnProcessingSpinnerShown();
  }
}

void PaymentRequestDialogView::ShowLoadingView() {
  CHECK(request_->state()->selected_app());
  ResizeToPaymentHandlerSize();
  loading_view_shown_time_ = base::TimeTicks::Now();
  loading_view_overlay_ = AddChildView(std::make_unique<PaymentAppLoadingView>(
      request_->state()->selected_app()->icon_bitmap(),
      GURL(request_->state()->selected_app()->GetId()),
      request_->state()->GetTopOrigin(),
      base::BindRepeating(&PaymentRequestDialogView::CloseDialog,
                          weak_ptr_factory_.GetWeakPtr())));
  // loading_view_overlay_ paints to a layer, and currently layers don't clip to
  // the bounds of the window opaque layer. Until this is fixed, we have to set
  // rounded corners directly here.
  // TODO(crbug.com/358379367): Remove once layers obey the clip by default.
  loading_view_overlay_->layer()->SetRoundedCornerRadius(
      gfx::RoundedCornersF(GetCornerRadius()));
  view_stack_->SetVisible(false);
  RequestFocus();
  if (observer_for_testing_) {
    observer_for_testing_->OnLoadingViewShown();
  }
}

bool PaymentRequestDialogView::IsInteractive() const {
  return !throbber_overlay_ &&
         (!loading_view_overlay_ || !loading_view_overlay_->GetVisible());
}

void PaymentRequestDialogView::ShowPaymentHandlerScreen(
    const GURL& url,
    const std::optional<gfx::Size>& preferred_web_contents_size,
    PaymentHandlerOpenWindowCallback callback) {
  if (!request_->spec()) {
    return;
  }

  if (preferred_web_contents_size.has_value() &&
      base::FeatureList::IsEnabled(
          blink::features::kPaymentHandlerStaticCustomSize)) {
    ResizeToFitPaymentHandlerWebContents(*preferred_web_contents_size);
  } else {
    ResizeToPaymentHandlerSize();
  }

  // Once we have resized the dialog, re-check that it still fits in the
  // available window space.
  if (GetWindowSizeCheckResult() == WindowSizeCheckResult::kDoesNotFit) {
    VLOG(2) << "ShowPaymentHandlerScreen: Rejected because dialog does not fit";
    request_->SetWindowSizeCheckRejectionReason(
        JourneyLogger::WindowSizeCheckRejectionReason::
            kRejectedAtPaymentHandlerTransition);
    std::move(callback).Run(false, 0, 0);
    request_->OnInternalError(errors::kBrowserWindowTooSmall);
    return;
  }

  view_stack_->Push(
      CreateViewAndInstallController(
          std::make_unique<PaymentHandlerWebFlowViewController>(
              request_->spec(), request_->state(),
              weak_ptr_factory_.GetWeakPtr(), GetProfile(), url,
              std::move(callback)),
          &controller_map_),
      // Do not animate: the slide animation is for switching between payment
      // sheets, but the user never sees the payment sheet right before the
      // Payment Handler window. It is either skipped (single payment app) or
      // covered by an overlay(loading view) while the payment app is loading.
      /* animate = */ false);
  request_->OnPaymentHandlerOpenWindowCalled();
  if (base::FeatureList::IsEnabled(
          features::kPaymentRequestMandatoryPaymentAppUi)) {
    HideLoadingView();
  } else {
    HideProcessingSpinner();
  }
  if (observer_for_testing_) {
    observer_for_testing_->OnPaymentHandlerWindowOpened();
  }
}

void PaymentRequestDialogView::RetryDialog() {
  if (!request_->spec()) {
    return;
  }

  HideProcessingSpinner();
  GoBackToPaymentSheet(false /* animate */);

  if (request_->spec()->has_shipping_address_error()) {
    autofill::AutofillProfile* profile =
        request_->state()->invalid_shipping_profile();
    ShowShippingAddressEditor(
        BackNavigationType::kOneStep,
        /*on_edited=*/
        base::BindOnce(&PaymentRequestState::SetSelectedShippingProfile,
                       request_->state(), profile),
        /*on_added=*/
        base::OnceCallback<void(const autofill::AutofillProfile&)>(), profile);
  }

  if (request_->spec()->has_payer_error()) {
    autofill::AutofillProfile* profile =
        request_->state()->invalid_contact_profile();
    ShowContactInfoEditor(
        BackNavigationType::kOneStep,
        /*on_edited=*/
        base::BindOnce(&PaymentRequestState::SetSelectedContactProfile,
                       request_->state(), profile),
        /*on_added=*/
        base::OnceCallback<void(const autofill::AutofillProfile&)>(), profile);
  }
}

void PaymentRequestDialogView::ConfirmPaymentForTesting() {
  Pay();
}

bool PaymentRequestDialogView::ClickOptOutForTesting() {
  NOTIMPLEMENTED();
  return false;
}

void PaymentRequestDialogView::OnStartUpdating(
    PaymentRequestSpec::UpdateReason reason) {
  ShowProcessingSpinner();
}

void PaymentRequestDialogView::OnSpecUpdated() {
  if (!request_->spec()) {
    return;
  }

  if (request_->spec()->current_update_reason() !=
      PaymentRequestSpec::UpdateReason::NONE) {
    HideProcessingSpinner();
  }

  if (observer_for_testing_) {
    observer_for_testing_->OnSpecDoneUpdating();
  }
}

void PaymentRequestDialogView::OnInitialized(
    InitializationTask* initialization_task) {
  initialization_task->RemoveInitializationObserver(this);
  if (--number_of_initialization_tasks_ > 0) {
    return;
  }

  HideProcessingSpinner();

  if (request_->state()->are_requested_methods_supported()) {
    OnDialogOpened();
  }
}

void PaymentRequestDialogView::OnWidgetDestroying(views::Widget* widget) {
  browser_widget_observation_.Reset();
}

void PaymentRequestDialogView::OnWidgetBoundsChanged(
    views::Widget* widget,
    const gfx::Rect& new_bounds) {
  // Note that the widget we are tracking in this method is that of the
  // containing browser window, not of the Payment Request/Handler dialog.

  if (new_bounds.size() == last_observed_browser_window_size_) {
    return;
  }
  last_observed_browser_window_size_ = new_bounds.size();

  // Throttle calls to `CheckIfDialogFitsInBrowserWindow`, as it requires
  // (re)calculating widget bounds each time it is called.
  base::TimeDelta elapsed =
      base::TimeTicks::Now() - last_check_for_too_small_window_time_;
  if (elapsed >= base::Milliseconds(kResizeThrottleMs)) {
    check_for_too_small_window_timer_.Stop();
    CheckIfDialogFitsInBrowserWindow();
  } else if (!check_for_too_small_window_timer_.IsRunning()) {
    check_for_too_small_window_timer_.Start(
        FROM_HERE, base::Milliseconds(kResizeThrottleMs) - elapsed,
        base::BindOnce(
            &PaymentRequestDialogView::CheckIfDialogFitsInBrowserWindow,
            weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentRequestDialogView::Pay() {
  request_->Pay();
}

void PaymentRequestDialogView::GoBack() {
  // `GoBack()` is only used to navigate back from sub-sheets (e.g. contact
  // info, shipping, or payment method) to the previous sheet in the Payment
  // Request flow. The Payment Handler window should never reach here.
  CHECK_NE(view_stack_->top()->GetID(),
           static_cast<int>(DialogViewID::PAYMENT_APP_OPENED_WINDOW_SHEET));
  view_stack_->Pop();

  if (observer_for_testing_) {
    observer_for_testing_->OnBackNavigation();
  }
}

void PaymentRequestDialogView::GoBackToPaymentSheet(bool animate) {
  // This assumes that the Payment Sheet is the first view in the stack. Thus if
  // there is only one view, we are already showing the payment sheet.
  if (view_stack_->GetSize() > 1) {
    view_stack_->PopMany(view_stack_->GetSize() - 1, animate);
    ResizeDialogWindow(GetDefaultDialogSize());
  }
  if (observer_for_testing_) {
    observer_for_testing_->OnBackToPaymentSheetNavigation();
  }
}

void PaymentRequestDialogView::ShowContactProfileSheet() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(
      CreateViewAndInstallController(
          ProfileListViewController::GetContactProfileViewController(
              request_->spec(), request_->state(),
              weak_ptr_factory_.GetWeakPtr()),
          &controller_map_),
      /* animate */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnContactInfoOpened();
  }
}

void PaymentRequestDialogView::ShowOrderSummary() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(CreateViewAndInstallController(
                        std::make_unique<OrderSummaryViewController>(
                            request_->spec(), request_->state(),
                            weak_ptr_factory_.GetWeakPtr()),
                        &controller_map_),
                    /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnOrderSummaryOpened();
  }
}

void PaymentRequestDialogView::ShowPaymentMethodSheet() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(CreateViewAndInstallController(
                        std::make_unique<PaymentMethodViewController>(
                            request_->spec(), request_->state(),
                            weak_ptr_factory_.GetWeakPtr()),
                        &controller_map_),
                    /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnPaymentMethodOpened();
  }
}

void PaymentRequestDialogView::ShowShippingProfileSheet() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(
      CreateViewAndInstallController(
          ProfileListViewController::GetShippingProfileViewController(
              request_->spec(), request_->state(),
              weak_ptr_factory_.GetWeakPtr()),
          &controller_map_),
      /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnShippingAddressSectionOpened();
  }
}

void PaymentRequestDialogView::ShowShippingOptionSheet() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(CreateViewAndInstallController(
                        std::make_unique<ShippingOptionViewController>(
                            request_->spec(), request_->state(),
                            weak_ptr_factory_.GetWeakPtr()),
                        &controller_map_),
                    /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnShippingOptionSectionOpened();
  }
}

void PaymentRequestDialogView::ShowShippingAddressEditor(
    BackNavigationType back_navigation_type,
    base::OnceClosure on_edited,
    base::OnceCallback<void(const autofill::AutofillProfile&)> on_added,
    autofill::AutofillProfile* profile) {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(
      CreateViewAndInstallController(
          std::make_unique<ShippingAddressEditorViewController>(
              request_->spec(), request_->state(),
              weak_ptr_factory_.GetWeakPtr(), back_navigation_type,
              std::move(on_edited), std::move(on_added), profile,
              request_->IsOffTheRecord()),
          &controller_map_),
      /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnShippingAddressEditorOpened();
  }
}

void PaymentRequestDialogView::ShowContactInfoEditor(
    BackNavigationType back_navigation_type,
    base::OnceClosure on_edited,
    base::OnceCallback<void(const autofill::AutofillProfile&)> on_added,
    autofill::AutofillProfile* profile) {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(
      CreateViewAndInstallController(
          std::make_unique<ContactInfoEditorViewController>(
              request_->spec(), request_->state(),
              weak_ptr_factory_.GetWeakPtr(), back_navigation_type,
              std::move(on_edited), std::move(on_added), profile,
              request_->IsOffTheRecord()),
          &controller_map_),
      /* animate = */ true);
  if (observer_for_testing_) {
    observer_for_testing_->OnContactInfoEditorOpened();
  }
}

void PaymentRequestDialogView::EditorViewUpdated() {
  if (observer_for_testing_) {
    observer_for_testing_->OnEditorViewUpdated();
  }
}

void PaymentRequestDialogView::HideProcessingSpinner() {
  // OnDialogClosed() destroys `view_stack_` and sets `being_closed_`; nothing
  // remains to reveal or notify once the dialog is tearing down.
  if (being_closed_) {
    return;
  }
  if (throbber_overlay_) {
    RemoveChildViewT(std::exchange(throbber_overlay_, nullptr));
  }
  view_stack_->SetVisible(true);
  RequestFocus();
  if (observer_for_testing_) {
    observer_for_testing_->OnProcessingSpinnerHidden();
  }
}

void PaymentRequestDialogView::HideLoadingView() {
  if (loading_view_overlay_) {
    loading_view_overlay_->Hide(
        base::BindOnce(&PaymentRequestDialogView::RemoveLoadingView,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentRequestDialogView::RemoveLoadingView() {
  if (loading_view_overlay_) {
    if (!loading_view_shown_time_.is_null()) {
      base::UmaHistogramTimes(
          kLoadingViewShownDurationCompletedHistogramName,
          base::TimeTicks::Now() - loading_view_shown_time_);
      loading_view_shown_time_ = base::TimeTicks();
    }
    RemoveChildViewT(std::exchange(loading_view_overlay_, nullptr));
    // RemoveLoadingView() can be invoked after OnDialogClosed(), so view_stack_
    // might have already been destroyed.
    if (view_stack_) {
      view_stack_->SetVisible(true);
      RequestFocus();
    }
    if (observer_for_testing_) {
      observer_for_testing_->OnLoadingViewHidden();
    }
  }
}

Profile* PaymentRequestDialogView::GetProfile() {
  return Profile::FromBrowserContext(
      request_->web_contents()->GetBrowserContext());
}

PaymentRequestDialogView::PaymentRequestDialogView(
    base::WeakPtr<PaymentRequest> request,
    base::WeakPtr<PaymentRequestDialogView::ObserverForTest> observer)
    : request_(request), observer_for_testing_(observer) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK(request, base::NotFatalUntil::M162);
  CHECK(request->spec(), base::NotFatalUntil::M162);

  // Observe our top-level browser window widget, in order to reject the Payment
  // Request/Handler dialog if the window is resized (programmatically or by the
  // user) to be too small to contain the dialog.
  if (base::FeatureList::IsEnabled(
          features::kPaymentRequestRejectTooSmallWindows)) {
    views::Widget* browser_widget =
        GetBrowserWindowWidget(request_->web_contents());
    if (browser_widget) {
      browser_widget_observation_.Observe(browser_widget);
      last_observed_browser_window_size_ =
          browser_widget->GetWindowBoundsInScreen().size();
    }
  }

  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetModalType(ui::mojom::ModalType::kChild);

  SetCloseCallback(base::BindOnce(&PaymentRequestDialogView::OnDialogClosed,
                                  weak_ptr_factory_.GetWeakPtr()));
  // The dialog's CancelCallback may be called during initialization e.g. by
  // pressing the escape key, calling OnDialogClosed will ensure the correct
  // order of destruction.
  SetCancelCallback(base::BindOnce(&PaymentRequestDialogView::OnDialogClosed,
                                   weak_ptr_factory_.GetWeakPtr()));

  request->spec()->AddObserver(this);
  SetLayoutManager(std::make_unique<views::FillLayout>());

  view_stack_ = AddChildView(std::make_unique<ViewStack>());
  // ViewStack paints to a layer, and currently layers don't clip to the bounds
  // of the window opaque layer. Until this is fixed, we have to set rounded
  // corners directly here.
  //
  // TODO(crbug.com/358379367): Remove once layers obey the clip by default.
  view_stack_->layer()->SetRoundedCornerRadius(
      gfx::RoundedCornersF(GetCornerRadius()));

  if (!request->state()->IsInitialized()) {
    request->state()->AddInitializationObserver(this);
    ++number_of_initialization_tasks_;
  }

  if (!request->spec()->IsInitialized()) {
    request->spec()->AddInitializationObserver(this);
    ++number_of_initialization_tasks_;
  }

  if (number_of_initialization_tasks_ > 0) {
    ShowProcessingSpinner();
  } else if (observer_for_testing_) {
    // When testing, signal that the processing spinner events have passed, even
    // though the UI does not need to show it.
    observer_for_testing_->OnProcessingSpinnerShown();
    observer_for_testing_->OnProcessingSpinnerHidden();
  }

  SetPreferredSize(GetDefaultDialogSize());
  ShowInitialPaymentSheet();
}

PaymentRequestDialogView::~PaymentRequestDialogView() {
  if (!loading_view_shown_time_.is_null()) {
    base::UmaHistogramTimes(kLoadingViewShownDurationAbortedHistogramName,
                            base::TimeTicks::Now() - loading_view_shown_time_);
  }
}

void PaymentRequestDialogView::OnDialogOpened() {
  if (!request_->spec()) {
    return;
  }

  if (observer_for_testing_) {
    observer_for_testing_->OnDialogOpened();
  }
}

void PaymentRequestDialogView::ShowInitialPaymentSheet() {
  if (!request_->spec()) {
    return;
  }

  view_stack_->Push(CreateViewAndInstallController(
                        std::make_unique<PaymentSheetViewController>(
                            request_->spec(), request_->state(),
                            weak_ptr_factory_.GetWeakPtr()),
                        &controller_map_),
                    /* animate = */ false);

  if (number_of_initialization_tasks_ > 0) {
    return;
  }

  if (request_->state()->are_requested_methods_supported()) {
    OnDialogOpened();
  }
}

void PaymentRequestDialogView::OnPaymentHandlerTitleSet() {
  if (observer_for_testing_) {
    observer_for_testing_->OnPaymentHandlerTitleSet();
  }
}

void PaymentRequestDialogView::OnPaymentHandlerThemeColorSet() {
  if (observer_for_testing_) {
    observer_for_testing_->OnPaymentHandlerThemeColorSet();
  }
}

void PaymentRequestDialogView::ResizeToFitPaymentHandlerWebContents(
    const gfx::Size& preferred_web_contents_size) {
  // 1. Clamp the requested size to the static [min, max] dialog bounds. The
  // dialog height includes Chrome's header and progress bar, which are above
  // the payment handler WebContents.
  int width =
      std::clamp(preferred_web_contents_size.width(),
                 kPaymentHandlerMinDialogWidth, kPaymentHandlerMaxDialogWidth);
  // Use `base::ClampAdd` to avoid integer overflow if height is near `INT_MAX`.
  int height = std::clamp<int>(
      base::ClampAdd(preferred_web_contents_size.height(),
                     kPaymentHandlerHeaderHeight,
                     kPaymentHandlerProgressBarHeight),
      kPaymentHandlerMinDialogHeight, kPaymentHandlerMaxDialogHeight);

  // 2. Snap the clamped width. This is done before fitting to the browser
  // window so that snapping cannot make the dialog wider than the browser.
  width = views::LayoutProvider::Get()->GetSnappedDialogWidth(width);

  // 3. Shrink to fit the browser if needed, leaving room for the too-small
  // window check (see kShrinkToBrowserRatio), but never below min bounds.
  if (request_->web_contents()) {
    gfx::Size max_size = gfx::ScaleToFlooredSize(
        request_->web_contents()->GetContainerBounds().size(),
        1.0f / kShrinkToBrowserRatio);
    width = std::max(kPaymentHandlerMinDialogWidth,
                     std::min(width, max_size.width()));
    height = std::max(kPaymentHandlerMinDialogHeight,
                      std::min(height, max_size.height()));
  }

  ResizeDialogWindow(gfx::Size(width, height));
}

bool PaymentRequestDialogView::IsShowingInteractivePaymentHandlerWindow() {
  return IsInteractive() && view_stack_ && view_stack_->GetSize() > 0 &&
         view_stack_->top()->GetID() ==
             static_cast<int>(DialogViewID::PAYMENT_APP_OPENED_WINDOW_SHEET);
}

void PaymentRequestDialogView::ViewHierarchyChanged(
    const views::ViewHierarchyChangedDetails& details) {
  if (being_closed_) {
    return;
  }

  // When a view that is associated with a controller is removed from this
  // view's descendants, dispose of the controller.
  if (!details.is_add &&
      controller_map_.find(details.child) != controller_map_.end()) {
    CHECK(!details.move_view, base::NotFatalUntil::M162);
    controller_map_.erase(details.child);
  }
}

void PaymentRequestDialogView::OnOcclusionStateChanged(bool occluded) {
  if (occluded) {
    SetEnabled(false);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&PaymentRequestDialogView::CloseDialog,
                                  weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentRequestDialogView::ResizeDialogWindow(const gfx::Size& size) {
  // Because CloseDialog() posts Widget::Close() asynchronously when
  // kPaymentRequestMandatoryPaymentAppUi is enabled, `request_` can be
  // destroyed before OnDialogClosed() runs (e.g., if a payment handler
  // resizeTo() IPC arrives while close is pending).
  if (!request_) {
    return;
  }
  SetPreferredSize(size);
  content::WebContents* const web_contents = request_->web_contents();
  if (GetWidget() && web_contents) {
    constrained_window::UpdateWebContentsModalDialogPosition(
        GetWidget(),
        web_modal::WebContentsModalDialogManager::FromWebContents(web_contents)
            ->delegate()
            ->GetWebContentsModalDialogHost(web_contents));
  }
}

void PaymentRequestDialogView::ResizeToPaymentHandlerSize() {
  int browser_window_content_height =
      request_->web_contents()
          ? request_->web_contents()->GetContainerBounds().height()
          : 0;
  int height =
      std::max(kDialogHeight, std::min(kPreferredPaymentHandlerDialogHeight,
                                       browser_window_content_height));
  ResizeDialogWindow(
      gfx::Size(views::LayoutProvider::Get()->GetSnappedDialogWidth(
                    kPreferredPaymentHandlerDialogWidth),
                height));
}

void PaymentRequestDialogView::CheckIfDialogFitsInBrowserWindow() {
  last_check_for_too_small_window_time_ = base::TimeTicks::Now();
  if (GetWindowSizeCheckResult() == WindowSizeCheckResult::kDoesNotFit) {
    VLOG(2) << "After browser resize: Rejected because dialog does not fit";
    request_->SetWindowSizeCheckRejectionReason(
        JourneyLogger::WindowSizeCheckRejectionReason::kRejectedAtResize);
    request_->OnInternalError(errors::kBrowserWindowTooSmall);
  }

  if (observer_for_testing_) {
    observer_for_testing_->OnDialogSizeCheckAfterBrowserResize();
  }
}

PaymentRequestDialogView::WindowSizeCheckResult
PaymentRequestDialogView::GetWindowSizeCheckResult() const {
  VLOG(2) << "GetWindowSizeCheckResult called";
  if (!base::FeatureList::IsEnabled(
          features::kPaymentRequestRejectTooSmallWindows)) {
    VLOG(2) << "GetWindowSizeCheckResult: Feature disabled, not checked";
    return WindowSizeCheckResult::kNotChecked;
  }

  // This method may trigger from the timer after our PaymentRequest is no
  // longer valid but before we ourselves have been torn down.
  if (!request_) {
    VLOG(2) << "GetWindowSizeCheckResult: request_ is null, not checked";
    return WindowSizeCheckResult::kNotChecked;
  }

  if (!request_->window_size_check_enabled()) {
    VLOG(2) << "GetWindowSizeCheckResult: Window size check disabled, not "
               "checked";
    return WindowSizeCheckResult::kNotChecked;
  }

  views::Widget* browser_widget =
      GetBrowserWindowWidget(request_->web_contents());
  if (browser_widget) {
    gfx::Rect browser_bounds = browser_widget->GetWindowBoundsInScreen();

    // This may be called during initial dialog show, before the widget exists,
    // in order to avoid a flicker before rejecting the show. In that case, we
    // can only do a rough estimation based on the preferred size. If the widget
    // exists, we can use it directly to do the size calculation.
    gfx::Size payment_request_size = GetPreferredSize();
    gfx::Point origin_in_browser;
    if (GetWidget()) {
      gfx::Rect dialog_bounds = GetWidget()->GetWindowBoundsInScreen();
      origin_in_browser = views::View::ConvertPointFromScreen(
          browser_widget->GetRootView(), dialog_bounds.origin());
      payment_request_size = dialog_bounds.size();
      VLOG(2) << "GetWindowSizeCheckResult: Dialog widget exists. "
              << "Dialog bounds: " << dialog_bounds.ToString()
              << ", origin in browser: " << origin_in_browser.ToString();
    } else {
      VLOG(2) << "GetWindowSizeCheckResult: Dialog widget does not exist. "
              << "Preferred size: " << payment_request_size.ToString();
    }

    gfx::Size unscaled_payment_request_size = payment_request_size;
    // Add a small buffer, as even if the Payment Request/Dialog can technically
    // fit in the window, it is a bad experience if it consumes the entire
    // window - the user should remain aware of the background context.
    payment_request_size = gfx::ScaleToRoundedSize(payment_request_size,
                                                   kMinimumWindowToDialogRatio);
    gfx::Size scaled_dialog_size = payment_request_size;

    // Offset the size by the position of the dialog within the browser window,
    // to find the actual size the browser window needs to have to fit it.
    payment_request_size.Enlarge(origin_in_browser.x(), origin_in_browser.y());

    VLOG(2) << "GetWindowSizeCheckResult: "
            << "Browser bounds: " << browser_bounds.ToString()
            << ", Dialog size (unscaled): "
            << unscaled_payment_request_size.ToString()
            << ", Dialog size (scaled): " << scaled_dialog_size.ToString()
            << ", Required window size (scaled + offset): "
            << payment_request_size.ToString();

    if (browser_bounds.width() < payment_request_size.width() ||
        browser_bounds.height() < payment_request_size.height()) {
      VLOG(2) << "GetWindowSizeCheckResult: Dialog does NOT fit";
      return WindowSizeCheckResult::kDoesNotFit;
    }
  } else {
    VLOG(2) << "GetWindowSizeCheckResult: Browser widget is null, not checked";
    return WindowSizeCheckResult::kNotChecked;
  }

  VLOG(2) << "GetWindowSizeCheckResult: Dialog fits";
  return WindowSizeCheckResult::kFits;
}

BEGIN_METADATA(PaymentRequestDialogView)
END_METADATA

}  // namespace payments
