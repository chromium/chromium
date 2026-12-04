// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_ui.h"

#include "base/metrics/histogram_functions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/webui/drive_picker_host/untrusted/drive_picker_host_untrusted_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/drive_picker_host_resources.h"
#include "chrome/grit/drive_picker_host_resources_map.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/contextual_search/consent_kit/consent_kit_result_parser.h"
#include "components/contextual_search/consent_kit/consent_kit_url_builder.h"
#include "components/contextual_search/consent_kit/proto/iframe_interface.pb.h"
#include "components/contextual_search/footprints/public/fpop_service.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/pref_names.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "google_apis/google_api_keys.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_utils.h"
#include "ui/webui/webui_util.h"
#include "url/origin.h"

namespace {

// Extracts the numeric Cloud Project Number from a full OAuth2 Client ID string
// (e.g., extracts "77185425430" from "77185425430.apps.googleusercontent.com").
//
// This extraction is necessary because the Google Picker API's `setAppId`
// method specifically requires the numeric "Cloud project number" as its input,
// rather than the full OAuth2 Client ID string used by the identity service.
//
// Providing the correct numeric Project Number (App ID) is required for the
// Picker to perform a "PreOpen" request to the backend. This request
// authorizes the specific Cloud project to interact with the selected file,
// which is a prerequisite for using the limited `drive.readonly` OAuth scope.
std::string ExtractProjectNumber(const std::string& client_id) {
  size_t dot_pos = client_id.find('.');
  if (dot_pos != std::string::npos) {
    return client_id.substr(0, dot_pos);
  }
  return client_id;
}

int GetSessionIndexForPrimaryAccount(
    signin::IdentityManager* identity_manager) {
  CoreAccountId primary_account_id =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_account_id.empty()) {
    return 0;
  }
  signin::AccountsInCookieJarInfo accounts_in_jar =
      identity_manager->GetAccountsInCookieJar();
  const auto& signed_in_accounts =
      accounts_in_jar.GetPotentiallyInvalidSignedInAccounts();
  for (size_t i = 0; i < signed_in_accounts.size(); ++i) {
    if (signed_in_accounts[i].id == primary_account_id) {
      return static_cast<int>(i);
    }
  }
  return 0;
}

}  // namespace

DrivePickerHostUIConfig::DrivePickerHostUIConfig()
    : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                  chrome::kChromeUIDrivePickerHostHost,
                                  ProcessModel::kDedicatedProcess) {}

// static
bool DrivePickerHostUIConfig::IsEnabled(
    content::BrowserContext* browser_context) {
  // Shared with the untrusted WebUI, which can't depend on this target.
  return DrivePickerUntrustedHostUIConfig::IsEnabled(browser_context);
}

bool DrivePickerHostUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return IsEnabled(browser_context);
}

DrivePickerHostUI::DrivePickerHostUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui),
      content::WebContentsObserver(web_ui->GetWebContents()) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      Profile::FromWebUI(web_ui), chrome::kChromeUIDrivePickerHostHost);

  webui::SetupWebUIDataSource(source, kDrivePickerHostResources,
                              IDR_DRIVE_PICKER_HOST_DRIVE_PICKER_HOST_HTML);

  // Allow iframing the untrusted drive picker.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FrameSrc,
      "frame-src chrome-untrusted://drive-picker-host/;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ChildSrc,
      "child-src 'self' chrome-untrusted://drive-picker-host/;");

  web_ui->AddRequestableScheme(content::kChromeUIUntrustedScheme);
}

DrivePickerHostUI::~DrivePickerHostUI() = default;

base::WeakPtr<DrivePickerUntrustedHostUI::Delegate>
DrivePickerHostUI::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void DrivePickerHostUI::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  MaybeBindUntrustedBridge(render_frame_host);
}

void DrivePickerHostUI::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted()) {
    MaybeBindUntrustedBridge(navigation_handle->GetRenderFrameHost());
  }
  UpdateConsentKitTimeoutResult(navigation_handle);
}

void DrivePickerHostUI::MaybeBindUntrustedBridge(
    content::RenderFrameHost* render_frame_host) {
  if (untrusted_bridge_remote_.is_bound() &&
      untrusted_bridge_remote_.is_connected()) {
    return;
  }

  if (render_frame_host && render_frame_host->GetWebUI()) {
    auto* untrusted_ui = render_frame_host->GetWebUI()
                             ->GetController()
                             ->GetAs<DrivePickerUntrustedHostUI>();
    if (untrusted_ui) {
      mojo::PendingRemote<drive_picker_host_untrusted::mojom::DrivePickerBridge>
          bridge;
      untrusted_ui->BindInterface(bridge.InitWithNewPipeAndPassReceiver());
      SetBridge(std::move(bridge));
      untrusted_ui->SetDelegate(GetWeakPtr());
    }
  }
}

void DrivePickerHostUI::UpdateConsentKitTimeoutResult(
    content::NavigationHandle* navigation_handle) {
  // Skip same-document navigations, which load nothing. Match the first URL, so
  // a ConsentKit redirect that fails, e.g. to sign in, still counts.
  if (!consent_kit_timeout_result_ || navigation_handle->IsSameDocument() ||
      !consent_kit_origin_.IsSameOriginWith(
          navigation_handle->GetRedirectChain().front())) {
    return;
  }

  const net::Error net_error = navigation_handle->GetNetErrorCode();
  // An aborted navigation, e.g. when "Try again" replaces the ConsentKit frame,
  // doesn't say whether ConsentKit can load.
  if (net_error == net::ERR_ABORTED) {
    return;
  }

  const net::HttpResponseHeaders* headers =
      navigation_handle->GetResponseHeaders();
  if (headers && headers->response_code() >= 400) {
    consent_kit_timeout_result_ = ConsentKitLoadResult::kTimeoutHttpError;
  } else if (net_error != net::OK) {
    consent_kit_timeout_result_ = ConsentKitLoadResult::kTimeoutNetError;
  } else {
    consent_kit_timeout_result_ = ConsentKitLoadResult::kTimeoutAfterCommit;
  }
}

void DrivePickerHostUI::RecordConsentKitLoadResult(
    ConsentKitLoadResult result) {
  base::UmaHistogramEnumeration("ContextualSearch.Drive.ConsentKitLoadResult",
                                result);
  consent_kit_timeout_result_.reset();
}

void DrivePickerHostUI::TriggerDrivePickerHost(
    std::unique_ptr<drive_picker_host::DrivePickerHostRequest> request) {
  if (untrusted_bridge_remote_.is_bound() &&
      untrusted_bridge_remote_.is_connected()) {
    if (request->type() ==
        drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi) {
      FetchTokenAndShowPicker(
          request->TakeResultHandler(),
          request->style() ==
              drive_picker_host::DrivePickerHostRequest::Style::kGlic);
    } else if (request->type() == drive_picker_host::DrivePickerHostRequest::
                                      RequestType::kConsentDialog) {
      ShowConsentKitDialog(request->TakeResultHandler());
    }
  } else {
    if (pending_request_ && pending_request_->has_result_handler()) {
      mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler>(
          pending_request_->TakeResultHandler())
          ->OnCancel();
    }
    pending_request_ = std::move(request);
  }
}

void DrivePickerHostUI::SetBridge(
    mojo::PendingRemote<drive_picker_host_untrusted::mojom::DrivePickerBridge>
        untrusted_bridge) {
  untrusted_bridge_remote_.reset();
  untrusted_bridge_remote_.Bind(std::move(untrusted_bridge));
  untrusted_bridge_remote_.set_disconnect_handler(base::BindOnce(
      [](base::WeakPtr<DrivePickerHostUI> self) {
        if (!self) {
          return;
        }
        if (self->pending_request_ &&
            self->pending_request_->has_result_handler()) {
          mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler>(
              self->pending_request_->TakeResultHandler())
              ->OnError(drive_picker_host::mojom::DrivePickerError::
                            kMojoDisconnected);
        }
        if (self->consent_result_handler_) {
          self->consent_verification_weak_factory_.InvalidateWeakPtrs();
          self->consent_result_handler_->OnError(
              drive_picker_host::mojom::DrivePickerError::kMojoDisconnected);
          self->consent_result_handler_.reset();
        }
      },
      weak_ptr_factory_.GetWeakPtr()));

  if (pending_request_) {
    TriggerDrivePickerHost(std::move(pending_request_));
  }
}

void DrivePickerHostUI::FetchTokenAndShowPicker(
    mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
        result_handler,
    bool is_glic) {
  VLOG(1) << "[DrivePickerHostUI] FetchTokenAndShowPicker called";
  Profile* profile = Profile::FromWebUI(web_ui());
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  if (access_token_fetcher_ || !identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler> handler(
        std::move(result_handler));
    handler->OnError(
        drive_picker_host::mojom::DrivePickerError::kTokenFetchFailure);
    return;
  }

  // Drive is only available for users if they are (1) signed into Chrome and
  // (2) the browser identity matches the AIM identity. We can only get to this
  // point into the flow is these conditions are met, so we can assume that the
  // OAuth token is available.
  access_token_fetcher_ =
      std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
          signin::OAuthConsumerId::kDrivePickerHost, identity_manager,
          base::BindOnce(&DrivePickerHostUI::OnAccessTokenFetched,
                         weak_ptr_factory_.GetWeakPtr(),
                         std::move(result_handler), is_glic),
          signin::PrimaryAccountAccessTokenFetcher::Mode::kWaitUntilAvailable,
          signin::ConsentLevel::kSignin);
}

void DrivePickerHostUI::OnAccessTokenFetched(
    mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
        result_handler,
    bool is_glic,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  VLOG(1) << "[DrivePickerHostUI] OnAccessTokenFetched completed. ErrorState: "
          << error.state();
  access_token_fetcher_.reset();

  if (error.state() != GoogleServiceAuthError::NONE) {
    mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler> handler(
        std::move(result_handler));
    handler->OnError(
        drive_picker_host::mojom::DrivePickerError::kTokenFetchFailure);
    return;
  }

  if (untrusted_bridge_remote_.is_bound() &&
      untrusted_bridge_remote_.is_connected()) {
    drive_picker_host_untrusted::mojom::DrivePickerKeysPtr keys =
        drive_picker_host_untrusted::mojom::DrivePickerKeys::New();
    keys->oauth_token = access_token_info.token;
    keys->api_key = google_apis::GetAPIKey();
    // Omit `setAppId` when invoked from Glic so the Picker API does not record
    // a redundant per-file `drive.file` ACL grant to Chrome's OAuth project
    // (Gemini's backend fetches the file content server-side using its own
    // authority).
    keys->app_id = is_glic
                       ? std::string()
                       : ExtractProjectNumber(google_apis::GetOAuth2ClientID(
                             google_apis::OAuth2Client::CLIENT_MAIN));
    keys->is_glic = is_glic;

    untrusted_bridge_remote_->ShowDrivePicker(std::move(result_handler),
                                              std::move(keys));
  } else {
    mojo::Remote<drive_picker_host::mojom::DrivePickerResultHandler> handler(
        std::move(result_handler));
    handler->OnError(
        drive_picker_host::mojom::DrivePickerError::kMojoDisconnected);
  }
}

void DrivePickerHostUI::BindInterface(
    mojo::PendingReceiver<drive_picker_host::mojom::DrivePickerHostHandler>
        receiver) {
  if (!DrivePickerHostUIConfig::IsEnabled(
          web_ui()->GetWebContents()->GetBrowserContext())) {
    mojo::ReportBadMessage("The Drive picker host is disabled.");
    return;
  }
  receiver_.reset();
  receiver_.Bind(std::move(receiver));
}

void DrivePickerHostUI::LoadConsentKitUrl(const GURL& consent_kit_url) {
  if (untrusted_bridge_remote_.is_bound() &&
      untrusted_bridge_remote_.is_connected()) {
    consent_kit_origin_ = url::Origin::Create(consent_kit_url);
    consent_kit_timeout_result_ = ConsentKitLoadResult::kTimeoutBeforeResponse;
    untrusted_bridge_remote_->LoadConsentKitUrl(consent_kit_url);
  }
}

void DrivePickerHostUI::OnConsentKitIframeMessage(
    mojo_base::ProtoWrapper message_wrapper) {
  VLOG(1) << "[DrivePickerHostUI] OnConsentKitIframeMessage received";
  std::optional<identity_consent::IframeMessage> message =
      message_wrapper.As<identity_consent::IframeMessage>();
  if (!message.has_value()) {
    DLOG(ERROR) << "Failed to parse IframeMessage proto";
    mojo::ReportBadMessage("Failed to parse IframeMessage proto");
    return;
  }

  if (message->event() == identity_consent::Event::DECISION_RESPONSE_EVENT) {
    if (message->has_privacy_flow_result()) {
      HandlePrivacyFlowResult(message->privacy_flow_result());
    }
  } else if (message->event() == identity_consent::Event::TERMINATE_EVENT) {
    // ConsentKit unconditionally sends `TERMINATE_EVENT` right after
    // `DECISION_RESPONSE_EVENT` once its telemetry flushes. Ignore it while
    // backend verification of a granted decision is in flight so it does not
    // cancel the pending transition to the picker.
    if (consent_result_handler_ &&
        !consent_verification_weak_factory_.HasWeakPtrs()) {
      consent_result_handler_->OnCancel();
      consent_result_handler_.reset();
    }
  } else if (message->event() == identity_consent::Event::UI_RENDERED_EVENT) {
    if (consent_kit_timeout_result_) {
      RecordConsentKitLoadResult(ConsentKitLoadResult::kRendered);
    }
  }
}

void DrivePickerHostUI::OnConsentKitPrivacyFlowResult(
    mojo_base::ProtoWrapper result_wrapper) {
  VLOG(1) << "[DrivePickerHostUI] OnConsentKitPrivacyFlowResult received";
  std::optional<identity_consent::PrivacyFlowResult> result =
      result_wrapper.As<identity_consent::PrivacyFlowResult>();
  if (!result.has_value()) {
    DLOG(ERROR) << "Failed to parse PrivacyFlowResult proto";
    mojo::ReportBadMessage("Failed to parse PrivacyFlowResult proto");
    return;
  }

  HandlePrivacyFlowResult(*result);
}

void DrivePickerHostUI::OnConsentKitError(const std::string& error_message) {
  DLOG(ERROR) << "ConsentKit error: " << error_message;
  consent_verification_weak_factory_.InvalidateWeakPtrs();
  if (consent_result_handler_) {
    consent_result_handler_->OnError(
        drive_picker_host::mojom::DrivePickerError::kUnknown);
    consent_result_handler_.reset();
  }
}

void DrivePickerHostUI::OnShowErrorDialog() {
  // The untrusted page shows the error screen when ConsentKit doesn't respond
  // in time.
  if (consent_kit_timeout_result_) {
    RecordConsentKitLoadResult(*consent_kit_timeout_result_);
  }
  if (delegate_) {
    delegate_->OnTransitionToError();
  }
}

void DrivePickerHostUI::OnHideErrorDialog() {
  // The untrusted page hides the error screen to load ConsentKit again.
  consent_kit_timeout_result_ = ConsentKitLoadResult::kTimeoutBeforeResponse;
  if (delegate_) {
    delegate_->OnTransitionToConsent();
  }
}

void DrivePickerHostUI::HandlePrivacyFlowResult(
    const identity_consent::PrivacyFlowResult& result) {
  VLOG(1)
      << "[DrivePickerHostUI] HandlePrivacyFlowResult entry. flow_completed: "
      << result.has_flow_completed()
      << ", flow_not_completed: " << result.has_flow_not_completed()
      << ", decisions: " << result.decision_size();
  if (!consent_result_handler_.is_bound() ||
      consent_verification_weak_factory_.HasWeakPtrs()) {
    DLOG(WARNING) << "PrivacyFlowResult received with no awaiting consent flow";
    return;
  }

  if (!drive::IsExpectedConsentFlow(
          result, omnibox::kComposeboxDriveConsentFlowId.Get())) {
    DLOG(WARNING) << "Unexpected or missing flow_id";
    OnConsentKitError("Unexpected or missing flow_id");
    return;
  }

  if (drive::HasGrantedDriveConsent(result)) {
    // `PrivacyFlowResult` originates from the untrusted renderer, which can
    // forge it: the expected `flow_id` is a public constant and the
    // `consent.google.com` origin check only runs in untrusted JS. Confirm with
    // the Footprints backend (the source of truth for this consent) before
    // recording consent or minting an OAuth token.
    drive_picker::DriveDisclaimerController* controller =
        GetDriveDisclaimerController();
    if (!controller) {
      OnConsentKitError("Unable to verify Drive consent");
      return;
    }
    controller->CheckDisclaimerStatusAsync(
        base::BindOnce(&DrivePickerHostUI::OnConsentVerified,
                       consent_verification_weak_factory_.GetWeakPtr()));
  } else {
    if (consent_result_handler_) {
      consent_result_handler_->OnCancel();
      consent_result_handler_.reset();
    }
  }
}

void DrivePickerHostUI::OnConsentVerified(
    drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
  consent_verification_weak_factory_.InvalidateWeakPtrs();

  // The flow was cancelled or errored while verification was outstanding.
  if (!consent_result_handler_.is_bound()) {
    return;
  }

  if (status !=
      drive_picker::DriveDisclaimerController::DisclaimerStatus::kAccepted) {
    OnConsentKitError("Drive consent not confirmed by backend");
    return;
  }

  VLOG(1) << "[DrivePickerHostUI] Handling decision consent. "
             "Transitioning to Picker.";
  Profile* profile = Profile::FromWebUI(web_ui());
  profile->GetPrefs()->SetInteger(
      contextual_search::kDriveConsentState,
      static_cast<int>(contextual_search::DriveConsentState::kConsent));

  if (delegate_) {
    delegate_->OnTransitionToPicker();
  }

  // Transition straight to the Drive Picker UI.
  FetchTokenAndShowPicker(consent_result_handler_.Unbind(), /*is_glic=*/false);
}

drive_picker::DriveDisclaimerController*
DrivePickerHostUI::GetDriveDisclaimerController() {
  if (!drive_disclaimer_controller_) {
    Profile* profile = Profile::FromWebUI(web_ui());
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    if (!identity_manager) {
      return nullptr;
    }
    drive_disclaimer_controller_ =
        std::make_unique<drive_picker::DriveDisclaimerController>(
            contextual_search::FpopService::Create(
                identity_manager,
                profile->GetDefaultStoragePartition()
                    ->GetURLLoaderFactoryForBrowserProcess()));
  }
  return drive_disclaimer_controller_.get();
}

void DrivePickerHostUI::SetDriveDisclaimerControllerForTesting(
    std::unique_ptr<drive_picker::DriveDisclaimerController> controller) {
  drive_disclaimer_controller_ = std::move(controller);
}

void DrivePickerHostUI::ShowConsentKitDialog(
    mojo::PendingRemote<drive_picker_host::mojom::DrivePickerResultHandler>
        result_handler) {
  Profile* profile = Profile::FromWebUI(web_ui());
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  drive::ConsentKitUrlBuilder builder;
  if (identity_manager) {
    builder.SetSessionIndex(GetSessionIndexForPrimaryAccount(identity_manager));
  }
  builder.SetLocale(
      g_browser_process->GetFeatures()->application_locale_storage()->GetTag());
  builder.SetHostOrigins(
      {url::Origin::Create(GURL(chrome::kChromeUIDrivePickerHostUntrustedURL))
           .Serialize(),
       url::Origin::Create(GURL(chrome::kChromeUIDrivePickerHostURL))
           .Serialize()});
  builder.SetFlowId(omnibox::kComposeboxDriveConsentFlowId.Get());
  builder.SetProductId(omnibox::kComposeboxDriveConsentProductId.Get());
  builder.SetProductSurface(
      omnibox::kComposeboxDriveConsentProductSurface.Get());
  builder.SetEntrypointId(omnibox::kComposeboxDriveConsentEntrypointId.Get());
  bool is_dark = color_utils::IsDark(
      web_ui()->GetWebContents()->GetColorProvider().GetColor(
          ui::kColorDialogBackground));
  builder.SetDarkMode(is_dark);

  GURL consent_kit_url = builder.Build();
  consent_verification_weak_factory_.InvalidateWeakPtrs();
  consent_result_handler_.reset();
  consent_result_handler_.Bind(std::move(result_handler));
  consent_result_handler_.set_disconnect_handler(base::BindOnce(
      [](base::WeakPtr<DrivePickerHostUI> self) {
        if (!self) {
          return;
        }
        self->consent_verification_weak_factory_.InvalidateWeakPtrs();
        self->consent_result_handler_.reset();
      },
      weak_ptr_factory_.GetWeakPtr()));
  LoadConsentKitUrl(consent_kit_url);
}

WEB_UI_CONTROLLER_TYPE_IMPL(DrivePickerHostUI)
