// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/payment_request.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "components/payments/content/content_payment_request_delegate.h"
#include "components/payments/content/has_enrolled_instrument_query_factory.h"
#include "components/payments/content/payment_app.h"
#include "components/payments/content/payment_details_converter.h"
#include "components/payments/content/payment_event_response_util.h"
#include "components/payments/content/payment_request_converter.h"
#include "components/payments/content/payment_request_web_contents_manager.h"
#include "components/payments/content/secure_payment_confirmation_transaction_mode.h"
#include "components/payments/content/secure_payment_confirmation_validation.h"
#include "components/payments/core/error_message_util.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/features.h"
#include "components/payments/core/has_enrolled_instrument_query.h"
#include "components/payments/core/journey_logger.h"
#include "components/payments/core/method_strings.h"
#include "components/payments/core/native_error_strings.h"
#include "components/payments/core/payment_details.h"
#include "components/payments/core/payment_details_validation.h"
#include "components/payments/core/payment_prefs.h"
#include "components/payments/core/payment_request_delegate.h"
#include "components/payments/core/payments_experimental_features.h"
#include "components/payments/core/payments_validators.h"
#include "components/payments/core/url_util.h"
#include "components/prefs/pref_service.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/schemeful_site.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/origin.h"

namespace payments {
namespace {

using ::payments::mojom::CanMakePaymentQueryResult;
using ::payments::mojom::HasEnrolledInstrumentQueryResult;

// Redact shipping address before exposing it in ShippingAddressChangeEvent.
// https://w3c.github.io/payment-request/#shipping-address-changed-algorithm
mojom::PaymentAddressPtr RedactShippingAddress(
    mojom::PaymentAddressPtr address) {
  DCHECK(address);
  address->organization.clear();
  address->phone.clear();
  address->recipient.clear();
  address->address_line.clear();
  return address;
}

// Returns an error code indicating if the requested method data and payment
// options represent a valid SecurePaymentConfirmation (SPC) request. Returns
// `SecurePaymentConfirmationRequestValidationError::kOk` if the request is
// valid, or a specific error code if any structural or parameters constraints
// are violated.
//
// Should only be called if `method_data` contains at least one SPC method.
SecurePaymentConfirmationRequestValidationError
ValidateSecurePaymentConfirmationRequest(
    const std::vector<mojom::PaymentMethodDataPtr>& method_data,
    const mojom::PaymentOptionsPtr& options,
    const url::Origin& initiator_origin,
    const std::string& application_locale) {
  CHECK_GT(method_data.size(), 0u);

  if (!base::FeatureList::IsEnabled(::features::kSecurePaymentConfirmation)) {
    // If the SPC feature is not enabled and a website specifies
    // "secure-payment-confirmation", the renderer should pass the browser a
    // null SPC object.
    for (const auto& method_data_entry : method_data) {
      if (method_data_entry->supported_method ==
              methods::kSecurePaymentConfirmation &&
          method_data_entry->secure_payment_confirmation.get() != nullptr) {
        return SecurePaymentConfirmationRequestValidationError::
            kSPCMethodMustBeNull;
      }
    }

    return SecurePaymentConfirmationRequestValidationError::kOk;
  }

  if (method_data.size() > 1) {
    return SecurePaymentConfirmationRequestValidationError::
        kMultiplePaymentMethodsNotAllowed;
  }

  if (options->request_payer_name || options->request_payer_email ||
      options->request_payer_phone || options->request_shipping) {
    return SecurePaymentConfirmationRequestValidationError::kUnsupportedOptions;
  }

  const auto& method_data_entry = method_data.at(0);
  CHECK_EQ(method_data_entry->supported_method,
           payments::methods::kSecurePaymentConfirmation);

  if (method_data_entry->secure_payment_confirmation.get() == nullptr) {
    return SecurePaymentConfirmationRequestValidationError::
        kSPCMethodMustNotBeNull;
  }

  RecordSpcLocaleOutcome(method_data_entry->secure_payment_confirmation,
                         application_locale);

  return IsValidSecurePaymentConfirmationRequest(
      method_data_entry->secure_payment_confirmation, initiator_origin,
      application_locale);
}

constexpr char kTimeToCheckoutInitToCompleteSuccessfullyHistogramName[] =
    "PaymentRequest.TimeToCheckout.InitToCompleteSuccessfully";
constexpr char kTimeToCheckoutShowToCompleteSuccessfullyHistogramName[] =
    "PaymentRequest.TimeToCheckout.ShowToCompleteSuccessfully";

}  // namespace

// Describes why Init() failed, carrying the details RejectInit() needs for
// logging, metrics, and renderer error reporting.
struct PaymentRequest::InitError {
  enum class Type {
    kDiscardedWebContents,
    kLogOnly,
    kInvalidOriginOrSsl,
    kInvalidSpc,
  };

  Type type;
  std::string error_message;
  // Whether validation got far enough to record the kInitiated funnel step.
  bool initiated = false;
  // Only meaningful when `initiated` is true.
  IsCrossSiteIframe is_cross_site_iframe{false};
  std::optional<SecurePaymentConfirmationRequestValidationError> spc_error;
};

// Failure details for Show().
struct PaymentRequest::ShowError {
  struct NotShown {
    mojom::PaymentErrorReason error_reason;
    JourneyLogger::NotShownReason not_shown_reason;
    // True when this rejected call still consumes the tab's activationless
    // show.
    IsActivationlessShow is_activationless_show{false};
  };

  // Web-developer-facing error message (DevTools console / DOMException).
  std::string error_message;
  // Populated when a valid Show() call could not display UI; absent for
  // protocol/phase violations.
  std::optional<NotShown> not_shown;
};

PaymentRequest::PaymentRequest(
    std::unique_ptr<ContentPaymentRequestDelegate> delegate,
    mojo::PendingReceiver<mojom::PaymentRequest> receiver,
    base::SelfDeletingPassKey key)
    : DocumentService(*delegate->GetRenderFrameHost(),
                      std::move(receiver),
                      key),
      WebContentsObserver(content::WebContents::FromRenderFrameHost(
          delegate->GetRenderFrameHost())),
      log_(web_contents()),
      delegate_(std::move(delegate)),
      display_manager_(delegate_->GetDisplayManager()->GetWeakPtr()),
      display_handle_(nullptr),
      top_level_origin_(url_formatter::FormatUrlForSecurityDisplay(
          web_contents()->GetLastCommittedURL())),
      frame_origin_(url_formatter::FormatUrlForSecurityDisplay(
          delegate_->GetRenderFrameHost()->GetLastCommittedURL())),
      frame_security_origin_(
          delegate_->GetRenderFrameHost()->GetLastCommittedOrigin()),
      spc_transaction_mode_(
          PaymentRequestWebContentsManager::GetOrCreateForWebContents(
              web_contents())
              ->transaction_mode()),
      journey_logger_(delegate_->GetRenderFrameHost()->GetPageUkmSourceId()) {
  CHECK(!delegate_->GetRenderFrameHost()->IsInLifecycleState(
      content::RenderFrameHost::LifecycleState::kPrerendering));
  payment_handler_host_ = std::make_unique<PaymentHandlerHost>(
      web_contents(), weak_ptr_factory_.GetWeakPtr());
}

PaymentRequest::~PaymentRequest() {
  client_.reset();
  payment_handler_host_->Disconnect();
  delegate_->CloseDialog();
  display_handle_.reset();
  if (observer_for_testing_)
    observer_for_testing_->OnConnectionTerminated();

  // If another reason wasn't recorded, we were self-deleted, along with closing
  // the mojo connection. We just self-delete immediately instead of waiting
  // for the round trip of reporting an error to the renderer, but we report it
  // as if we did wait for the round trip.
  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_MOJO_CONNECTION_ERROR);
}

base::expected<PaymentRequest::IsCrossSiteIframe, PaymentRequest::InitError>
PaymentRequest::PrepareInit(
    const std::vector<mojom::PaymentMethodDataPtr>& method_data,
    const mojom::PaymentDetailsPtr& details,
    const mojom::PaymentOptionsPtr& options) const {
  if (!web_contents() || web_contents()->WasDiscarded()) {
    return base::unexpected(
        InitError{.type = InitError::Type::kDiscardedWebContents});
  }

  content::RenderFrameHost* rfh = delegate_->GetRenderFrameHost();
  const IsCrossSiteIframe is_cross_site_iframe(
      rfh && rfh->GetParent() && rfh->GetMainFrame() &&
      !net::SchemefulSite::IsSameSite(
          rfh->GetLastCommittedOrigin(),
          rfh->GetMainFrame()->GetLastCommittedOrigin()));

  const GURL last_committed_url = delegate_->GetLastCommittedURL();
  if (!network::IsUrlPotentiallyTrustworthy(last_committed_url)) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kNotInASecureOrigin,
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  const bool opaque_origin =
      base::FeatureList::IsEnabled(
          features::kPaymentRequestRejectOpaqueOrigins) &&
      frame_security_origin_.opaque();
  const bool allowed_origin =
      UrlUtil::IsOriginAllowedToUseWebPaymentApis(last_committed_url);
  std::string invalid_origin_or_ssl_message;
  if (opaque_origin) {
    invalid_origin_or_ssl_message = errors::kProhibitedSandboxOrOpaqueOrigin;
  } else if (!allowed_origin) {
    invalid_origin_or_ssl_message = errors::kProhibitedOrigin;
  } else if (last_committed_url.SchemeIsCryptographic()) {
    invalid_origin_or_ssl_message =
        delegate_->GetInvalidSslCertificateErrorMessage();
  }
  if (!invalid_origin_or_ssl_message.empty()) {
    return base::unexpected(
        InitError{.type = InitError::Type::kInvalidOriginOrSsl,
                  .error_message = std::move(invalid_origin_or_ssl_message),
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  if (method_data.empty()) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kMethodDataRequired,
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  if (std::ranges::any_of(method_data, [](const auto& datum) {
        return !datum || datum->supported_method.empty();
      })) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kMethodNameRequired,
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  if (!options) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kInvalidPaymentOptions,
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  // If SPC is present, validate that the renderer has sent valid data for it.
  if (std::ranges::any_of(method_data, [](const auto& datum) {
        return datum &&
               datum->supported_method == methods::kSecurePaymentConfirmation;
      })) {
    SecurePaymentConfirmationRequestValidationError validation_result =
        ValidateSecurePaymentConfirmationRequest(
            method_data, options, frame_security_origin_,
            std::string(delegate_->GetApplicationLocale().tag_string()));
    if (validation_result !=
        SecurePaymentConfirmationRequestValidationError::kOk) {
      return base::unexpected(
          InitError{.type = InitError::Type::kInvalidSpc,
                    .error_message =
                        SecurePaymentConfirmationRequestValidationErrorToString(
                            validation_result),
                    .initiated = true,
                    .is_cross_site_iframe = is_cross_site_iframe,
                    .spc_error = validation_result});
    }
  }

  if (!details || !details->id || !details->total) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kInvalidPaymentDetails,
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  std::string error;
  if (!ValidatePaymentDetails(ConvertPaymentDetails(details), &error)) {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = std::move(error),
                  .initiated = true,
                  .is_cross_site_iframe = is_cross_site_iframe});
  }

  return is_cross_site_iframe;
}

void PaymentRequest::RecordInitiated(IsCrossSiteIframe is_cross_site_iframe) {
  journey_logger_.RecordCheckoutStep(
      JourneyLogger::CheckoutFunnelStep::kInitiated);
  if (is_cross_site_iframe.value()) {
    journey_logger_.SetInitiatedInCrossSiteIframe();
  }
}

base::expected<PaymentRequest::IsActivationlessShow, PaymentRequest::ShowError>
PaymentRequest::PrepareShow(bool has_display_handle,
                            bool had_user_activation) const {
  if (!has_display_handle) {
    return base::unexpected(ShowError{
        .error_message = errors::kAnotherUiShowing,
        .not_shown = ShowError::NotShown{
            .error_reason = mojom::PaymentErrorReason::ALREADY_SHOWING,
            .not_shown_reason =
                JourneyLogger::NOT_SHOWN_REASON_ALREADY_SHOWING}});
  }

  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << ").show(); had_user_activation: " << had_user_activation;

  IsActivationlessShow is_activationless_show(false);
  if (!had_user_activation) {
    PaymentRequestWebContentsManager* manager =
        PaymentRequestWebContentsManager::GetOrCreateForWebContents(
            web_contents());
    VLOG(2) << "PaymentRequest (" << *spec_->details().id
            << ").show(); manager->HadActivationlessShow(): "
            << manager->HadActivationlessShow();
    if (manager->HadActivationlessShow()) {
      return base::unexpected(ShowError{
          .error_message = errors::kCannotShowWithoutUserActivation,
          .not_shown = ShowError::NotShown{
              .error_reason =
                  mojom::PaymentErrorReason::USER_ACTIVATION_REQUIRED,
              .not_shown_reason =
                  JourneyLogger::NOT_SHOWN_REASON_USER_ACTIVATION_REQUIRED}});
    }
    VLOG(2) << "PaymentRequest (" << *spec_->details().id
            << ").show(); allowing activationless show";
    is_activationless_show = IsActivationlessShow(true);
  }

  if (!delegate_->IsBrowserWindowActive()) {
    return base::unexpected(ShowError{
        .error_message = errors::kCannotShowInBackgroundTab,
        .not_shown = ShowError::NotShown{
            .error_reason = mojom::PaymentErrorReason::USER_CANCEL,
            .not_shown_reason = JourneyLogger::NOT_SHOWN_REASON_BACKGROUND_TAB,
            .is_activationless_show = is_activationless_show}});
  }

  return is_activationless_show;
}

void PaymentRequest::RecordShowCalled(
    IsActivationlessShow is_activationless_show) {
  journey_logger_.RecordCheckoutStep(
      JourneyLogger::CheckoutFunnelStep::kShowCalled);
  if (is_activationless_show.value()) {
    PaymentRequestWebContentsManager::GetOrCreateForWebContents(web_contents())
        ->RecordActivationlessShow();
  }
}

void PaymentRequest::RejectInit(
    const InitError& error,
    mojo::PendingRemote<mojom::PaymentRequestClient> client) {
  if (error.initiated) {
    RecordInitiated(error.is_cross_site_iframe);
  }
  switch (error.type) {
    case InitError::Type::kDiscardedWebContents:
      RecordFirstAbortReason(JourneyLogger::ABORT_REASON_OTHER);
      ResetAndDeleteThis();
      return;
    case InitError::Type::kLogOnly:
      RejectWithLog(error.error_message);
      return;
    case InitError::Type::kInvalidOriginOrSsl:
      // Intentionally don't set |spec_| and |state_|, so the UI is never shown.
      client_.Bind(std::move(client));
      log_.Error(error.error_message);
      log_.Error(errors::kProhibitedOriginOrInvalidSslExplanation);
      client_->OnError(
          mojom::PaymentErrorReason::NOT_SUPPORTED_FOR_INVALID_ORIGIN_OR_SSL,
          error.error_message);
      ResetAndDeleteThis();
      return;
    case InitError::Type::kInvalidSpc:
      log_.Error(error.error_message);
      // We return an error because the renderer cannot check for:
      // - WebAuthn extensions: the renderer doesn't know whether the page
      //   origin can claim the relying party ID.
      // - Locale matches: the renderer doesn't know the browser's UI locale.
      //
      // All other failures indicate an invalid request. In that case we
      // report it as a bad message and mojo will kill the renderer.
      if (error.spc_error == SecurePaymentConfirmationRequestValidationError::
                                 kWebAuthnExtensionsNotSupported ||
          error.spc_error == SecurePaymentConfirmationRequestValidationError::
                                 kLocaleDoesNotMatch) {
        client_.Bind(std::move(client));
        client_->OnError(mojom::PaymentErrorReason::NOT_SUPPORTED,
                         error.error_message);
      } else {
        mojo::ReportBadMessage("Invalid SecurePaymentConfirmationRequest: " +
                               error.error_message);
      }
      ResetAndDeleteThis();
      return;
  }
}

void PaymentRequest::RejectShow(const ShowError& error) {
  if (!error.not_shown.has_value()) {
    RejectWithLog(error.error_message);
    return;
  }
  RecordShowCalled(error.not_shown->is_activationless_show);
  log_.Error(error.error_message);
  DCHECK(!has_recorded_completion_);
  has_recorded_completion_ = true;
  journey_logger_.SetNotShown(error.not_shown->not_shown_reason);
  client_->OnError(error.not_shown->error_reason, error.error_message);
  ResetAndDeleteThis();
}

void PaymentRequest::RejectWithLog(const std::string& error_message) {
  log_.Error(error_message);
  ResetAndDeleteThis();
}

void PaymentRequest::EnterShowing(PreparingToShow preparing,
                                  bool select_default_shipping) {
  // Only allowing URL based payment apps to skip the payment sheet.
  const ShouldSkipUi should_skip_ui = ShouldSkipUi(
      !spec()->IsSecurePaymentConfirmationRequested() &&
      spec()->url_payment_method_identifiers().size() > 0 &&
      base::FeatureList::IsEnabled(features::kWebPaymentsSingleAppUiSkip) &&
      base::FeatureList::IsEnabled(::features::kServiceWorkerPaymentApps) &&
      state()->IsInitialized() && spec()->IsInitialized() &&
      OnlySingleAppCanProvideAllRequiredInformation() &&
      // The available app should be preselectable.
      state()->selected_app() != nullptr);
  phase_.emplace<Showing>(Showing{
      .init_time = preparing.init_time,
      .show_time = preparing.show_time,
      .skipped_payment_request_ui = should_skip_ui.value(),
      .reject_show_error_reason = preparing.reject_show_error_reason,
      .reject_show_error_message =
          std::move(preparing.reject_show_error_message),
  });
  RecordShownState(should_skip_ui, preparing.is_activationless_show);

  if (should_skip_ui.value()) {
    Pay();
  } else {
    // If not skipping UI, then make sure that the browser payment sheet is
    // being displayed.
    if (!display_handle_->was_shown()) {
      display_handle_->Show(weak_ptr_factory_.GetWeakPtr());
    }
    if (select_default_shipping && spec_->request_shipping()) {
      state_->SelectDefaultShippingAddressAndNotifyObservers();
    }
  }
}

void PaymentRequest::Init(
    mojo::PendingRemote<mojom::PaymentRequestClient> client,
    std::vector<mojom::PaymentMethodDataPtr> method_data,
    mojom::PaymentDetailsPtr details,
    mojom::PaymentOptionsPtr options) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  auto already_initialized = [] {
    return base::unexpected(
        InitError{.type = InitError::Type::kLogOnly,
                  .error_message = errors::kAttemptedInitializationTwice});
  };
  base::expected<IsCrossSiteIframe, InitError> result =
      std::visit<base::expected<IsCrossSiteIframe, InitError>>(
          absl::Overload{
              [&](const Uninitialized&) {
                return PrepareInit(method_data, details, options);
              },
              [&](const Initialized&) { return already_initialized(); },
              [&](const PreparingToShow&) { return already_initialized(); },
              [&](const Showing&) { return already_initialized(); },
              [&](const Completed&) { return already_initialized(); },
          },
          phase_);
  if (!result.has_value()) {
    RejectInit(result.error(), std::move(client));
    return;
  }

  phase_.emplace<Initialized>(Initialized{.init_time = base::TimeTicks::Now()});
  RecordInitiated(*result);
  client_.Bind(std::move(client));

  spec_ = std::make_unique<PaymentRequestSpec>(
      std::move(options), std::move(details), std::move(method_data),
      /*observer=*/weak_ptr_factory_.GetWeakPtr(),
      delegate_->GetApplicationLocale());
  state_ = std::make_unique<PaymentRequestState>(
      std::make_unique<PaymentAppService>(
          render_frame_host().GetBrowserContext()),
      &render_frame_host(), top_level_origin_, frame_origin_,
      frame_security_origin_, spec(),
      /*delegate=*/weak_ptr_factory_.GetWeakPtr(),
      delegate_->GetApplicationLocale(), delegate_->GetPersonalDataManager(),
      delegate_->GetContentWeakPtr(), journey_logger_.GetWeakPtr(),
      /*csp_checker=*/weak_ptr_factory_.GetWeakPtr());
  if (observer_for_testing_) {
    observer_for_testing_->OnPaymentRequestStateInitDone(state_.get());
  }

  journey_logger_.SetRequestedInformation(
      spec_->request_shipping(), spec_->request_payer_email(),
      spec_->request_payer_phone(), spec_->request_payer_name());

  // Log metrics around which payment methods are requested by the merchant.
  GURL google_pay_url(methods::kGooglePay);
  GURL google_pay_authentication_url(methods::kGooglePayAuthentication);
  GURL android_pay_url(methods::kAndroidPay);
  GURL google_play_billing_url(methods::kGooglePlayBilling);
  std::vector<JourneyLogger::PaymentMethodCategory> method_categories;
  if (std::ranges::contains(spec_->url_payment_method_identifiers(),
                            google_pay_url) ||
      std::ranges::contains(spec_->url_payment_method_identifiers(),
                            android_pay_url)) {
    method_categories.push_back(JourneyLogger::PaymentMethodCategory::kGoogle);
  }
  if (std::ranges::contains(spec_->url_payment_method_identifiers(),
                            google_pay_authentication_url)) {
    method_categories.push_back(
        JourneyLogger::PaymentMethodCategory::kGooglePayAuthentication);
  }
  if (std::ranges::contains(spec_->url_payment_method_identifiers(),
                            google_play_billing_url)) {
    method_categories.push_back(
        JourneyLogger::PaymentMethodCategory::kPlayBilling);
  }
  if (spec_->IsSecurePaymentConfirmationRequested()) {
    method_categories.push_back(
        JourneyLogger::PaymentMethodCategory::kSecurePaymentConfirmation);
  }
  if (std::ranges::any_of(
          spec_->url_payment_method_identifiers(), [&](const GURL& url) {
            return url != google_pay_url && url != android_pay_url &&
                   url != google_play_billing_url &&
                   url != google_pay_authentication_url;
          })) {
    method_categories.push_back(JourneyLogger::PaymentMethodCategory::kOther);
  }
  journey_logger_.SetRequestedPaymentMethods(method_categories);

  payment_handler_host_->set_payment_request_id_for_logs(*spec_->details().id);

  if (spec_->IsSecurePaymentConfirmationRequested()) {
    delegate_->set_dialog_type(
        PaymentRequestDelegate::DialogType::SECURE_PAYMENT_CONFIRMATION);
  }

  if (VLOG_IS_ON(2)) {
    std::vector<std::string> payment_method_identifiers(
        spec_->payment_method_identifiers_set().begin(),
        spec_->payment_method_identifiers_set().end());
    std::string total = spec_->details().total
                            ? (spec_->details().total->amount->currency +
                               spec_->details().total->amount->value)
                            : "N/A";
    VLOG(2) << "Initialized PaymentRequest (" << *spec_->details().id << ")"
            << "\n    Top origin: " << top_level_origin_.spec()
            << "\n    Frame origin: " << frame_origin_.spec()
            << "\n    Requested methods: "
            << base::JoinString(payment_method_identifiers, ", ")
            << "\n    Total: " << total
            << "\n    Options: shipping = " << spec_->request_shipping()
            << ", name = " << spec_->request_payer_name()
            << ", phone = " << spec_->request_payer_phone()
            << ", email = " << spec_->request_payer_email();
  }
}

void PaymentRequest::Show(bool wait_for_updated_details,
                          bool had_user_activation) {
  auto already_showing = [] {
    return base::unexpected(
        ShowError{.error_message = errors::kCannotShowTwice});
  };
  std::unique_ptr<PaymentRequestDisplayManager::DisplayHandle> display_handle;
  auto next_phase = std::visit<base::expected<PreparingToShow, ShowError>>(
      absl::Overload{
          [](const Uninitialized&) {
            return base::unexpected(
                ShowError{.error_message = errors::kCannotShowWithoutInit});
          },
          [&](const Initialized& initialized) {
            // A tab can display only one PaymentRequest UI at a time.
            if (display_manager_) {
              display_handle =
                  display_manager_->TryShow(delegate_->GetContentWeakPtr());
            }
            return PrepareShow(display_handle != nullptr, had_user_activation)
                .transform([&](IsActivationlessShow is_activationless_show) {
                  return PreparingToShow{
                      .init_time = initialized.init_time,
                      .show_time = base::TimeTicks::Now(),
                      .is_activationless_show = is_activationless_show};
                });
          },
          [&](const PreparingToShow&) { return already_showing(); },
          [&](const Showing&) { return already_showing(); },
          [&](const Completed&) { return already_showing(); },
      },
      phase_);
  if (!next_phase.has_value()) {
    RejectShow(next_phase.error());
    return;
  }

  const IsActivationlessShow is_activationless_show =
      next_phase->is_activationless_show;
  phase_.emplace<PreparingToShow>(std::move(*next_phase));
  RecordShowCalled(is_activationless_show);
  display_handle_ = std::move(display_handle);

  if (wait_for_updated_details) {
    // Put |spec_| into uninitialized state, so the UI knows to show a spinner.
    // This method does not block.
    spec_->StartWaitingForUpdateWith(
        PaymentRequestSpec::UpdateReason::INITIAL_PAYMENT_DETAILS);
    spec_->AddInitializationObserver(this);
  } else {
    DCHECK(spec_->details().total);
  }

  // If an app store billing payment method is one of the payment methods being
  // requested, then don't show any user interface until its known whether it's
  // possible to skip UI directly into an app store billing payment app.
  if (!spec_->IsAppStoreBillingAlsoRequested())
    display_handle_->Show(weak_ptr_factory_.GetWeakPtr());

  state_->AreRequestedMethodsSupported(
      base::BindOnce(&PaymentRequest::AreRequestedMethodsSupportedCallback,
                     weak_ptr_factory_.GetWeakPtr()));
}

void PaymentRequest::Retry(mojom::PaymentValidationErrorsPtr errors) {
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) {
                return errors::kCannotRetryWithoutInit;
              },
              [](const Initialized&) {
                return errors::kCannotRetryWithoutShow;
              },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  std::string error;
  if (!PaymentsValidators::IsValidPaymentValidationErrorsFormat(errors,
                                                                &error)) {
    log_.Error(error);
    client_->OnError(mojom::PaymentErrorReason::USER_CANCEL, error);
    ResetAndDeleteThis();
    return;
  }

  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << ") retry with error: " << error;

  state()->SetAvailablePaymentAppForRetry();
  spec()->Retry(std::move(errors));
  display_handle_->Retry();
}

void PaymentRequest::UpdateWith(mojom::PaymentDetailsPtr details) {
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) {
                return errors::kCannotUpdateWithoutInit;
              },
              [](const Initialized&) {
                return errors::kCannotUpdateWithoutShow;
              },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  // The "secure-payment-confirmation" dialog displays a snapshot of the
  // payment details at the time it is shown and does not refresh, so the only
  // permitted update is the resolution of the promise passed into show()
  // before the dialog has displayed anything.
  if (spec_->IsSecurePaymentConfirmationRequested() && spec_->IsInitialized()) {
    log_.Error(errors::kSecurePaymentConfirmationUpdateWithNotAllowed);
    mojo::ReportBadMessage(
        errors::kSecurePaymentConfirmationUpdateWithNotAllowed);
    ResetAndDeleteThis();
    return;
  }

  // ID cannot be updated. Updating the total is optional.
  if (!details || details->id) {
    log_.Error(errors::kInvalidPaymentDetails);
    ResetAndDeleteThis();
    return;
  }

  std::string error;
  if (!ValidatePaymentDetails(ConvertPaymentDetails(details), &error)) {
    log_.Error(error);
    ResetAndDeleteThis();
    return;
  }

  if (details->shipping_address_errors &&
      !PaymentsValidators::IsValidAddressErrorsFormat(
          details->shipping_address_errors, &error)) {
    log_.Error(error);
    ResetAndDeleteThis();
    return;
  }

  bool is_resolving_promise_passed_into_show_method = !spec_->IsInitialized();
  if (is_resolving_promise_passed_into_show_method && !details->error.empty()) {
    log_.Error(errors::kInvalidState);
    ResetAndDeleteThis();
    return;
  }

  if (state()->selected_app() && state()->IsPaymentAppInvoked() &&
      state()->selected_app()->IsWaitingForPaymentDetailsUpdate()) {
    state()->selected_app()->UpdateWith(
        PaymentDetailsConverter::ConvertToPaymentRequestDetailsUpdate(
            details, state()->selected_app()->HandlesShippingAddress(),
            base::BindRepeating(&PaymentApp::IsValidForPaymentMethodIdentifier,
                                state()->selected_app()->AsWeakPtr())));
  }

  // spec_->UpdateWith() can synchronously trigger observers that destroy the
  // payment window's WebContents and delete `this`.
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  spec_->UpdateWith(std::move(details));
  if (!weak_this) {
    return;
  }

  if (is_resolving_promise_passed_into_show_method) {
    DCHECK(spec_->details().total);
    auto* preparing = std::get_if<PreparingToShow>(&phase_);
    if (preparing && preparing->is_requested_methods_supported_invoked) {
      EnterShowing(std::move(*preparing), /*select_default_shipping=*/true);
    }
  }
}

void PaymentRequest::OnPaymentDetailsNotUpdated() {
  // This Mojo call is triggered by the user of the API doing nothing in
  // response to a shipping address update event, so the error messages cannot
  // be more verbose.
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) { return errors::kNotInitialized; },
              [](const Initialized&) { return errors::kNotShown; },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  spec_->RecomputeSpecForDetails();

  if (state()->IsPaymentAppInvoked() && state()->selected_app() &&
      state()->selected_app()->IsWaitingForPaymentDetailsUpdate()) {
    state()->selected_app()->OnPaymentDetailsNotUpdated();
  }
}

void PaymentRequest::Abort() {
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) {
                return errors::kCannotAbortWithoutInit;
              },
              [](const Initialized&) {
                return errors::kCannotAbortWithoutShow;
              },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  // The API user has decided to abort. If a successful abort message is
  // returned to the renderer, the Mojo message pipe is closed, which triggers
  // the destruction of this object.
  // Otherwise, the abort promise is rejected and the pipe is not closed.
  // The abort is only successful if the payment app wasn't yet invoked.
  // TODO(crbug.com/40518000): Add a merchant abort metric

  if (observer_for_testing_)
    observer_for_testing_->OnAbortCalled();

  if (!state_->IsPaymentAppInvoked() || !state_->selected_app()) {
    OnAbortResult(/*aborted=*/true);
    return;
  }

  state_->selected_app()->AbortPaymentApp(base::BindOnce(
      &PaymentRequest::OnAbortResult, weak_ptr_factory_.GetWeakPtr()));
}

void PaymentRequest::Complete(mojom::PaymentComplete result) {
  struct CompletePlan {
    base::TimeTicks init_time;
    base::TimeTicks show_time;
    Completed next_phase;
  };
  auto plan = std::visit<base::expected<CompletePlan, std::string_view>>(
      absl::Overload{
          [](const Uninitialized&) {
            return base::unexpected(errors::kCannotCompleteWithoutInit);
          },
          [](const Initialized&) {
            return base::unexpected(errors::kCannotAbortWithoutShow);
          },
          [](const PreparingToShow& preparing) {
            return CompletePlan{.init_time = preparing.init_time,
                                .show_time = preparing.show_time,
                                .next_phase = Completed{
                                    .skipped_payment_request_ui = false,
                                    .reject_show_error_reason =
                                        preparing.reject_show_error_reason,
                                    .reject_show_error_message =
                                        preparing.reject_show_error_message}};
          },
          [](const Showing& showing) {
            return CompletePlan{
                .init_time = showing.init_time,
                .show_time = showing.show_time,
                .next_phase = Completed{.skipped_payment_request_ui =
                                            showing.skipped_payment_request_ui,
                                        .reject_show_error_reason =
                                            showing.reject_show_error_reason,
                                        .reject_show_error_message =
                                            showing.reject_show_error_message}};
          },
          [](const Completed&) {
            return base::unexpected(errors::kInvalidState);
          },
      },
      phase_);
  if (!plan.has_value()) {
    RejectWithLog(std::string(plan.error()));
    return;
  }

  if (base::FeatureList::IsEnabled(
          blink::features::kPaymentRequestRejectPostCompleteCalls)) {
    phase_.emplace<Completed>(std::move(plan->next_phase));
  }

  if (observer_for_testing_) {
    observer_for_testing_->OnCompleteCalled();
  }

  // Failed transactions show an error. Successful and unknown-state
  // transactions don't show an error.
  if (result == mojom::PaymentComplete::FAIL) {
    ShowErrorMessageAndAbortPayment();
  } else {
    DCHECK(!has_recorded_completion_);
    journey_logger_.SetCompleted();
    has_recorded_completion_ = true;
    base::UmaHistogramLongTimes(
        kTimeToCheckoutInitToCompleteSuccessfullyHistogramName,
        base::TimeTicks::Now() - plan->init_time);
    base::UmaHistogramLongTimes(
        kTimeToCheckoutShowToCompleteSuccessfullyHistogramName,
        base::TimeTicks::Now() - plan->show_time);
    DCHECK(spec_->details().total);

    delegate_->GetPrefService()->SetBoolean(kPaymentsFirstTransactionCompleted,
                                            true);
    // When the renderer closes the connection this object will be destroyed.
    client_->OnComplete();
    state_->RecordUseStats();
  }
}

void PaymentRequest::CanMakePayment() {
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) {
                return errors::kCannotCallCanMakePaymentWithoutInit;
              },
              [](const Initialized&) { return std::nullopt; },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  // It's valid to call canMakePayment() without calling show() first.
  journey_logger_.SetCanMakePaymentCalled();

  if (observer_for_testing_)
    observer_for_testing_->OnCanMakePaymentCalled();

  // The kCanMakePaymentEnabled pref does not apply to SPC, where
  // canMakePayment() is only used for feature detection and does not
  // communicate with any applications.
  bool can_make_payment_allowed_by_pref = true;
  if (!spec_->IsSecurePaymentConfirmationRequested()) {
    can_make_payment_allowed_by_pref =
        delegate_->GetPrefService()->GetBoolean(kCanMakePaymentEnabled);
    base::UmaHistogramBoolean("PaymentRequest.CanMakePayment.CallAllowedByPref",
                              can_make_payment_allowed_by_pref);
  }

  if (!can_make_payment_allowed_by_pref) {
    // When the pref is disabled, we lie and always tell the website that the
    // payment method is supported. This reduces data leakage, by requiring the
    // site to call show() (which should show UX if the app is available) if it
    // wants to know if the user can make a payment.
    CanMakePaymentCallback(true);
  } else {
    state_->CanMakePayment(
        base::BindOnce(&PaymentRequest::CanMakePaymentCallback,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentRequest::HasEnrolledInstrument() {
  if (auto error = std::visit<std::optional<std::string_view>>(
          absl::Overload{
              [](const Uninitialized&) {
                return errors::kCannotCallHasEnrolledInstrumentWithoutInit;
              },
              [](const Initialized&) { return std::nullopt; },
              [](const PreparingToShow&) { return std::nullopt; },
              [](const Showing&) { return std::nullopt; },
              [](const Completed&) { return errors::kInvalidState; },
          },
          phase_)) {
    RejectWithLog(std::string(*error));
    return;
  }

  // It's valid to call hasEnrolledInstrument() without calling show() first.
  journey_logger_.SetHasEnrolledInstrumentCalled();

  if (observer_for_testing_)
    observer_for_testing_->OnHasEnrolledInstrumentCalled();

  // The kCanMakePaymentEnabled pref does not apply to SPC, where
  // hasEnrolledInstrument() is only used for feature detection and does not
  // communicate with any applications.
  bool has_enrolled_instrument_allowed_by_pref = true;
  if (!spec_->IsSecurePaymentConfirmationRequested()) {
    has_enrolled_instrument_allowed_by_pref =
        delegate_->GetPrefService()->GetBoolean(kCanMakePaymentEnabled);
    base::UmaHistogramBoolean(
        "PaymentRequest.HasEnrolledInstrument.CallAllowedByPref",
        has_enrolled_instrument_allowed_by_pref);
  }

  if (!has_enrolled_instrument_allowed_by_pref) {
    HasEnrolledInstrumentCallback(/*has_enrolled_instrument=*/false);
  } else {
    state_->HasEnrolledInstrument(
        base::BindOnce(&PaymentRequest::HasEnrolledInstrumentCallback,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

bool PaymentRequest::ChangePaymentMethod(const std::string& method_name,
                                         const std::string& stringified_data) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  DCHECK(!method_name.empty());

  if (!state_ || !state_->IsPaymentAppInvoked() || !client_)
    return false;

  client_->OnPaymentMethodChange(method_name, stringified_data);
  return true;
}

bool PaymentRequest::ChangeShippingOption(
    const std::string& shipping_option_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  DCHECK(!shipping_option_id.empty());

  bool is_valid_id = false;
  if (spec_ && spec_->details().shipping_options) {
    for (const auto& option : spec_->GetShippingOptions()) {
      if (option->id == shipping_option_id) {
        is_valid_id = true;
        break;
      }
    }
  }

  if (!state_ || !state_->IsPaymentAppInvoked() || !client_ || !spec_ ||
      !spec_->request_shipping() || !is_valid_id) {
    return false;
  }

  client_->OnShippingOptionChange(shipping_option_id);
  return true;
}

bool PaymentRequest::ChangeShippingAddress(
    mojom::PaymentAddressPtr shipping_address) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  DCHECK(shipping_address);

  if (!state_ || !state_->IsPaymentAppInvoked() || !client_ || !spec_ ||
      !spec_->request_shipping()) {
    return false;
  }

  client_->OnShippingAddressChange(
      RedactShippingAddress(std::move(shipping_address)));
  return true;
}

void PaymentRequest::AreRequestedMethodsSupportedCallback(
    bool methods_supported,
    const std::string& error_message,
    AppCreationFailureReason error_reason) {
  struct Ignore {};
  struct NotSupported {};
  struct WaitForDetails {
    IsActivationlessShow is_activationless_show{false};
  };
  using Action =
      std::variant<Ignore, NotSupported, WaitForDetails, PreparingToShow>;

  // Prepare: decide the outcome from the current phase and readiness state.
  Action action = std::visit<Action>(
      absl::Overload{
          [](const Uninitialized&) -> Action { NOTREACHED(); },
          [](const Initialized&) -> Action { NOTREACHED(); },
          [&](PreparingToShow& preparing) -> Action {
            preparing.is_requested_methods_supported_invoked = true;
            if (!methods_supported) {
              return NotSupported{};
            }
            if (!spec_->IsInitialized()) {
              return WaitForDetails{preparing.is_activationless_show};
            }
            return std::move(preparing);
          },
          [](const Showing&) -> Action {
            // Unreachable even when AreRequestedMethodsSupported() is async:
            // this callback is bound once in Show(), and EnterShowing() is only
            // called from here or from UpdateWith() after
            // `is_requested_methods_supported_invoked` is set.
            NOTREACHED();
          },
          // Complete() can be called while app discovery is still in flight.
          [](const Completed&) -> Action { return Ignore{}; },
      },
      phase_);

  if (!std::holds_alternative<Ignore>(action) && spec_ &&
      spec_->IsInitialized() && observer_for_testing_) {
    observer_for_testing_->OnAppListReady(weak_ptr_factory_.GetWeakPtr());
  }

  // Handle errors or transition.
  std::visit<void>(
      absl::Overload{
          [](const Ignore&) {},
          [&](const NotSupported&) {
            VLOG(2) << "PaymentRequest (" << *spec_->details().id
                    << "): requested method not supported.";
            DCHECK(!has_recorded_completion_);
            has_recorded_completion_ = true;
            journey_logger_.SetNotShown(
                JourneyLogger::NOT_SHOWN_REASON_NO_SUPPORTED_PAYMENT_METHOD);
            client_->OnError(
                mojom::PaymentErrorReason::NOT_SUPPORTED,
                GetNotSupportedErrorMessage(
                    spec_ ? spec_->payment_method_identifiers_set()
                          : std::set<std::string>()) +
                    (error_message.empty() ? "" : " " + error_message));
            if (observer_for_testing_) {
              observer_for_testing_->OnNotSupportedError();
            }
            ResetAndDeleteThis();
          },
          [&](const WaitForDetails& wait) {
            // The promise passed into show() has not resolved yet, so
            // UpdateWith() enters Showing once the details are ready.
            RecordShownState(ShouldSkipUi(false), wait.is_activationless_show);
            if (!display_handle_->was_shown()) {
              display_handle_->Show(weak_ptr_factory_.GetWeakPtr());
            }
          },
          [&](PreparingToShow& preparing) {
            EnterShowing(std::move(preparing),
                         /*select_default_shipping=*/false);
          },
      },
      action);
}

base::WeakPtr<PaymentRequest> PaymentRequest::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void PaymentRequest::AllowConnectToSource(
    const GURL& url,
    const GURL& url_before_redirects,
    bool did_follow_redirect,
    base::OnceCallback<void(bool)> result_callback) {
  if (!client_) {
    std::move(result_callback).Run(false);
    return;
  }

  // Round-trip to the renderer, even if the CSP will be bypassed due to a
  // feature flag, so the renderer can print a deprecation warning about CSP
  // bypass.
  client_->AllowConnectToSource(url, url_before_redirects, did_follow_redirect,
                                std::move(result_callback));
}

void PaymentRequest::OnInitialized(InitializationTask* initialization_task) {
  DCHECK_EQ(spec_.get(), initialization_task);
  DCHECK_EQ(PaymentRequestSpec::UpdateReason::INITIAL_PAYMENT_DETAILS,
            spec_->current_update_reason());
  std::visit<void>(absl::Overload{
                       [](const Uninitialized&) { NOTREACHED(); },
                       [](const Initialized&) { NOTREACHED(); },
                       [&](const PreparingToShow&) {
                         if (state_ && state_->is_get_all_apps_finished() &&
                             observer_for_testing_) {
                           observer_for_testing_->OnAppListReady(
                               weak_ptr_factory_.GetWeakPtr());
                         }
                       },
                       [](const Showing&) { NOTREACHED(); },
                       [](const Completed&) { NOTREACHED(); },
                   },
                   phase_);
}

bool PaymentRequest::OnlySingleAppCanProvideAllRequiredInformation() const {
  DCHECK(state()->IsInitialized());
  DCHECK(spec()->IsInitialized());

  if (!spec()->request_shipping() && !spec()->request_payer_name() &&
      !spec()->request_payer_phone() && !spec()->request_payer_email()) {
    return state()->available_apps().size() == 1;
  }

  bool an_app_can_provide_all_info = false;
  for (const auto& app : state()->available_apps()) {
    if ((!spec()->request_shipping() || app->HandlesShippingAddress()) &&
        (!spec()->request_payer_name() || app->HandlesPayerName()) &&
        (!spec()->request_payer_phone() || app->HandlesPayerPhone()) &&
        (!spec()->request_payer_email() || app->HandlesPayerEmail())) {
      // There is another available app that can provide all merchant requested
      // information information.
      if (an_app_can_provide_all_info)
        return false;

      an_app_can_provide_all_info = true;
    }
  }
  return an_app_can_provide_all_info;
}

void PaymentRequest::RecordShownState(
    ShouldSkipUi should_skip_ui,
    IsActivationlessShow is_activationless_show) {
  if (should_skip_ui.value()) {
    DCHECK(state()->IsInitialized() && spec()->IsInitialized());
    journey_logger_.SetSkippedShow();
  } else if (state()->IsInitialized() && spec()->IsInitialized()) {
    // Set "shown" only after state() and spec() initialization.
    journey_logger_.SetShown();
  }
  if (is_activationless_show.value()) {
    journey_logger_.SetActivationlessShow();
  }
}

void PaymentRequest::OnPaymentResponseAvailable(
    mojom::PaymentResponsePtr response) {
  DCHECK(!response->method_name.empty());
  DCHECK(!response->stringified_details.empty());

  // If currently interactive, show the processing spinner. Autofill payment
  // apps request a CVC, so they are always interactive at this point. A payment
  // handler may elect to be non-interactive by not showing a confirmation page
  // to the user.
  if (delegate_->IsInteractive()) {
    // ShowProcessingSpinner() can synchronously change view visibility and
    // trigger re-entrant teardown of the document or WebContents, deleting
    // `this`.
    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    delegate_->ShowProcessingSpinner();
    if (!weak_this) {
      return;
    }
  }

  client_->OnPaymentResponse(std::move(response));
}

void PaymentRequest::OnPaymentResponseError(
    mojom::PaymentEventResponseType error,
    const std::string& error_message) {
  CHECK(error != mojom::PaymentEventResponseType::PAYMENT_EVENT_SUCCESS);

  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_INSTRUMENT_DETAILS_ERROR);

  std::visit<void>(
      absl::Overload{
          [](const Uninitialized&) {},
          [](const Initialized&) {},
          [&](PreparingToShow& preparing) {
            preparing.reject_show_error_message = error_message;
            preparing.reject_show_error_reason =
                ConvertPaymentEventResponseTypeToErrorReason(error);
          },
          [&](Showing& showing) {
            showing.reject_show_error_message = error_message;
            showing.reject_show_error_reason =
                ConvertPaymentEventResponseTypeToErrorReason(error);
          },
          [](const Completed&) {},
      },
      phase_);

  // If the user has interacted with the payment handler window before any error
  // occurred, close the dialog directly without navigating to the error message
  // view.
  if (base::FeatureList::IsEnabled(
          features::kPaymentRequestMandatoryPaymentAppUi) &&
      state_->WasPaymentHandlerWindowInteractedWith()) {
    delegate_->CloseDialog();
    return;
  }

  ShowErrorMessageAndAbortPayment();
}

void PaymentRequest::OnShippingOptionIdSelected(
    std::string shipping_option_id) {
  client_->OnShippingOptionChange(shipping_option_id);
}

void PaymentRequest::OnShippingAddressSelected(
    mojom::PaymentAddressPtr address) {
  client_->OnShippingAddressChange(RedactShippingAddress(std::move(address)));
}

void PaymentRequest::OnPayerInfoSelected(mojom::PayerDetailPtr payer_info) {
  client_->OnPayerDetailChange(std::move(payer_info));
}

void PaymentRequest::OnInternalError(const std::string& error_message) {
  // To avoid tearing down the PaymentRequest class while it or its delegate
  // may still be on the call stack (e.g., during ShowDialog() or if showing
  // the dialog triggers a synchronous browser window resize), post the error
  // handling and self-deletion asynchronously.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&PaymentRequest::OnInternalErrorImpl,
                                weak_ptr_factory_.GetWeakPtr(), error_message));
}

void PaymentRequest::SetWindowSizeCheckRejectionReason(
    JourneyLogger::WindowSizeCheckRejectionReason reason) {
  journey_logger_.SetWindowSizeCheckRejectionReason(reason);
}

bool PaymentRequest::skipped_payment_request_ui() const {
  return std::visit<bool>(absl::Overload{
                              [](const Uninitialized&) { return false; },
                              [](const Initialized&) { return false; },
                              [](const PreparingToShow&) { return false; },
                              [](const Showing& showing) {
                                return showing.skipped_payment_request_ui;
                              },
                              [](const Completed& completed) {
                                return completed.skipped_payment_request_ui;
                              },
                          },
                          phase_);
}

void PaymentRequest::OnUserAuthAnotherWay() {
  // If |client_| is not bound, then the object is already being destroyed as
  // a result of a renderer event.
  if (!client_.is_bound()) {
    return;
  }

  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_ABORTED_BY_USER);

  // This sends an error to the renderer, which informs the API user.
  client_->OnError(mojom::PaymentErrorReason::NOT_ALLOWED_ERROR,
                   errors::kWebAuthnOperationTimedOutOrNotAllowed);

  ResetAndDeleteThis();
}

void PaymentRequest::OnUserCancelled() {
  // If |client_| is not bound, then the object is already being destroyed as
  // a result of a renderer event.
  if (!client_.is_bound())
    return;

  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_ABORTED_BY_USER);

  auto send_error = [&](std::optional<mojom::PaymentErrorReason> reject_reason,
                        std::string_view reject_message) {
    client_->OnError(
        reject_reason.value_or(mojom::PaymentErrorReason::USER_CANCEL),
        !reject_message.empty() ? std::string(reject_message)
                                : errors::kUserCancelled);
  };
  std::visit<void>(
      absl::Overload{
          [&](const Uninitialized&) { send_error(std::nullopt, ""); },
          [&](const Initialized&) { send_error(std::nullopt, ""); },
          [&](const PreparingToShow& preparing) {
            send_error(preparing.reject_show_error_reason,
                       preparing.reject_show_error_message);
          },
          [&](const Showing& showing) {
            send_error(showing.reject_show_error_reason,
                       showing.reject_show_error_message);
          },
          [&](const Completed& completed) {
            send_error(completed.reject_show_error_reason,
                       completed.reject_show_error_message);
          },
      },
      phase_);

  ResetAndDeleteThis();
}

void PaymentRequest::OnUserOptedOut() {
  // This should only be called for SPC.
  DCHECK(spec_->IsSecurePaymentConfirmationRequested());

  // If |client_| is not bound, then the object is already being destroyed as
  // a result of a renderer event.
  if (!client_.is_bound())
    return;

  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_USER_OPTED_OUT);

  // This sends an error to the renderer, which informs the API user.
  client_->OnError(mojom::PaymentErrorReason::USER_OPT_OUT,
                   errors::kSpcUserOptedOut);

  ResetAndDeleteThis();
}

void PaymentRequest::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  auto navigation_in_frame_will_destroy_or_cache_document_in_frame =
      [](content::GlobalRenderFrameHostId previous_frame_id,
         content::RenderFrameHost* frame) {
        if (!previous_frame_id)
          return false;

        // If a navigation to a new document is happening inside this frame, or
        // an ancestor, then the current document will be gone shortly. We have
        // to look at the `previous_frame_id` as the navigation may be occurring
        // in a new RenderFrameHost, replacing the current RenderFrameHost.
        for (; frame; frame = frame->GetParentOrOuterDocument()) {
          if (frame->GetGlobalId() == previous_frame_id)
            return true;
        }
        return false;
      };

  // This method watches for cross-document navigations that would lead to the
  // PaymentRequest being destroyed in the future; and it wants to track if such
  // a navigation is browser- or renderer-initiated.
  //
  // We could track that as a state on PaymentRequest that is used at time of
  // destruction, but we instead just record the metrics event here, which has a
  // slight chance of being incorrect - for instance if the tab is torn down
  // instead of completing the navigation.

  // This checks if the upcoming navigation would destroy (or put into the
  // BackForwardCache) the current document in `render_frame_host()`, which the
  // PaymentRequest is attached to.
  if (!navigation_in_frame_will_destroy_or_cache_document_in_frame(
          navigation_handle->GetPreviousRenderFrameHostId(),
          &render_frame_host())) {
    return;
  }

  // Since the PaymentRequest dialog blocks the content of the WebContents,
  // the user cannot click on a link to navigate away. Therefore, if the
  // navigation is initiated in the renderer, it does not come from the user.
  bool is_user_initiated = !navigation_handle->IsRendererInitiated();
  RecordFirstAbortReason(is_user_initiated
                             ? JourneyLogger::ABORT_REASON_USER_NAVIGATION
                             : JourneyLogger::ABORT_REASON_MERCHANT_NAVIGATION);
}

void PaymentRequest::WasDiscarded() {
  // WebContentsImpl::Discard() notifies observers even when
  // FrameTree::Discard() declines the discard (e.g., pending-commit
  // navigation), leaving WebContents::WasDiscarded() false.
  if (!web_contents() || !web_contents()->WasDiscarded()) {
    return;
  }
  // Under kWebContentsDiscard, discarding a tab preserves the RenderFrameHost
  // and its DocumentServices until the next reload. Tear down the
  // PaymentRequest immediately so it and its dialog cannot outlive the
  // discarded document.
  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_OTHER);
  ResetAndDeleteThis();
}

void PaymentRequest::WillBeDestroyed(
    content::DocumentServiceDestructionReason reason) {
  switch (reason) {
    case content::DocumentServiceDestructionReason::kConnectionTerminated:
      RecordFirstAbortReason(JourneyLogger::ABORT_REASON_MOJO_CONNECTION_ERROR);
      break;
    case content::DocumentServiceDestructionReason::kEndOfDocumentLifetime:
      // RenderFrameHost is usually deleted explicitly before PaymentRequest
      // destruction if the user closes the tab or browser window without
      // closing the payment request dialog.
      RecordFirstAbortReason(JourneyLogger::ABORT_REASON_ABORTED_BY_USER);
      break;
  }
}

void PaymentRequest::Pay() {
  if (observer_for_testing_) {
    observer_for_testing_->OnPayCalled();
  }

  journey_logger_.SetPayClicked();
  journey_logger_.RecordCheckoutStep(
      JourneyLogger::CheckoutFunnelStep::kPaymentHandlerInvoked);
  DCHECK(state_->selected_app());
  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << "): paying with app: " << state_->selected_app()->GetLabel();

  if (!display_handle_->was_shown() &&
      state_->selected_app()->type() != PaymentApp::Type::NATIVE_MOBILE_APP) {
    // If not paying with a native mobile app (such as app store billing), then
    // make sure that the browser payment sheet is being displayed.
    display_handle_->Show(weak_ptr_factory_.GetWeakPtr());
  }

  // Log the correct "selected method".
  journey_logger_.SetSelectedMethod(GetSelectedMethodCategory());

  display_handle_->SetPaymentHandlerOrigin(
      state_->selected_app()->GetPaymentHandlerOrigin());

  state_->selected_app()->SetPaymentHandlerHost(
      payment_handler_host_->AsWeakPtr());
  state_->GeneratePaymentResponse();
}

JourneyLogger::PaymentMethodCategory PaymentRequest::GetSelectedMethodCategory()
    const {
  const PaymentApp* selected_app = state_->selected_app();
  DCHECK(selected_app);
  switch (state_->selected_app()->type()) {
    case PaymentApp::Type::SERVICE_WORKER_APP:
      // Intentionally fall through.
    case PaymentApp::Type::NATIVE_MOBILE_APP: {
      for (const std::string& method : selected_app->GetAppMethodNames()) {
        if (method == methods::kGooglePay || method == methods::kAndroidPay) {
          return JourneyLogger::PaymentMethodCategory::kGoogle;
        } else if (method == methods::kGooglePayAuthentication) {
          return JourneyLogger::PaymentMethodCategory::kGooglePayAuthentication;
        } else if (method == methods::kGooglePlayBilling) {
          return JourneyLogger::PaymentMethodCategory::kPlayBilling;
        }
      }
      break;
    }
    case PaymentApp::Type::INTERNAL: {
      if (spec_->IsSecurePaymentConfirmationRequested())
        return JourneyLogger::PaymentMethodCategory::kSecurePaymentConfirmation;
      break;
    }
    case PaymentApp::Type::UNDEFINED:
      NOTREACHED();
  }
  return JourneyLogger::PaymentMethodCategory::kOther;
}

bool PaymentRequest::IsOffTheRecord() const {
  return delegate_->IsOffTheRecord();
}

void PaymentRequest::OnPaymentHandlerOpenWindowCalled() {
  DCHECK(state_->selected_app());
  // UKM for payment app origin should get recorded only when the origin of the
  // invoked payment app is shown to the user.
  journey_logger_.SetPaymentAppUkmSourceId(
      state_->selected_app()->UkmSourceId());
  journey_logger_.SetPaymentAppWindowOpened();
}

void PaymentRequest::RecordFirstAbortReason(
    JourneyLogger::AbortReason abort_reason) {
  if (!has_recorded_completion_) {
    has_recorded_completion_ = true;
    journey_logger_.SetAborted(abort_reason);
  }
}

void PaymentRequest::CanMakePaymentCallback(bool can_make_payment) {
  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << "): canMakePayment = " << can_make_payment;
  client_->OnCanMakePayment(
      can_make_payment ? mojom::CanMakePaymentQueryResult::CAN_MAKE_PAYMENT
                       : mojom::CanMakePaymentQueryResult::CANNOT_MAKE_PAYMENT);

  if (observer_for_testing_)
    observer_for_testing_->OnCanMakePaymentReturned();
}

void PaymentRequest::HasEnrolledInstrumentCallback(
    bool has_enrolled_instrument) {
  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << "): hasEnrolledInstrument = " << has_enrolled_instrument;

  if (!spec_ || HasEnrolledInstrumentQueryFactory::GetInstance()
                    ->GetForContext(render_frame_host().GetBrowserContext())
                    ->CanQuery(top_level_origin_, frame_origin_,
                               spec_->query_for_quota())) {
    RespondToHasEnrolledInstrumentQuery(has_enrolled_instrument,
                                        /*warn_local_development=*/false);
  } else if (UrlUtil::IsLocalDevelopmentUrl(frame_origin_)) {
    RespondToHasEnrolledInstrumentQuery(has_enrolled_instrument,
                                        /*warn_local_development=*/true);
  } else {
    client_->OnHasEnrolledInstrument(
        HasEnrolledInstrumentQueryResult::QUERY_QUOTA_EXCEEDED);
  }

  if (observer_for_testing_)
    observer_for_testing_->OnHasEnrolledInstrumentReturned();
}

void PaymentRequest::RespondToHasEnrolledInstrumentQuery(
    bool has_enrolled_instrument,
    bool warn_local_development) {
  HasEnrolledInstrumentQueryResult positive =
      warn_local_development
          ? HasEnrolledInstrumentQueryResult::WARNING_HAS_ENROLLED_INSTRUMENT
          : HasEnrolledInstrumentQueryResult::HAS_ENROLLED_INSTRUMENT;
  HasEnrolledInstrumentQueryResult negative =
      warn_local_development
          ? HasEnrolledInstrumentQueryResult::WARNING_HAS_NO_ENROLLED_INSTRUMENT
          : HasEnrolledInstrumentQueryResult::HAS_NO_ENROLLED_INSTRUMENT;

  client_->OnHasEnrolledInstrument(has_enrolled_instrument ? positive
                                                           : negative);
}

void PaymentRequest::OnAbortResult(bool aborted) {
  VLOG(2) << "PaymentRequest (" << *spec_->details().id
          << "): abort = " << aborted;
  if (client_.is_bound())
    client_->OnAbort(aborted);

  if (aborted) {
    RecordFirstAbortReason(JourneyLogger::ABORT_REASON_ABORTED_BY_MERCHANT);
    state_->OnAbort();
  }
}

void PaymentRequest::OnInternalErrorImpl(const std::string& error_message) {
  // If |client_| is not bound, then the object is already being destroyed as
  // a result of a renderer event.
  if (!client_.is_bound()) {
    return;
  }

  RecordFirstAbortReason(JourneyLogger::ABORT_REASON_INTERNAL_ERROR);

  client_->OnError(mojom::PaymentErrorReason::NOT_SUPPORTED, error_message);

  if (observer_for_testing_) {
    observer_for_testing_->OnInternalError();
  }

  ResetAndDeleteThis();
}

void PaymentRequest::ShowErrorMessageAndAbortPayment() {
  // Note that both branches of the if-else will invoke the OnUserCancelled()
  // method.
  if (display_handle_ && display_handle_->was_shown()) {
    // Will invoke OnUserCancelled() asynchronously when the user closes the
    // error message UI.
    // ShowErrorMessage() can synchronously close the dialog and destroy `this`.
    // We save `observer_for_testing_` locally so it can be safely invoked
    // even during teardown. Do not access `this` below this point.
    base::WeakPtr<ObserverForTest> observer = observer_for_testing_;
    delegate_->ShowErrorMessage();
    if (observer) {
      observer->OnErrorDisplayed();
    }
  } else {
    // Only app store billing apps do not display any browser payment UI.
    DCHECK(spec_->IsAppStoreBillingAlsoRequested());
    OnUserCancelled();
  }
}

}  // namespace payments
