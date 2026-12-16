// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_content_analysis_controller.h"

#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/task/sequenced_task_runner.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/ios_cloud_binary_upload_service_factory.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"
#import "ios/chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_service.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_service_factory.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_util.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/enterprise/enterprise_dialog/model/warning_dialog.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_cancel_handler.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/spinning_overlay_request_config.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/web_state_keyboard_util.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/components/enterprise/analysis/features.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace enterprise_connectors {

namespace {

// Returns true if the paste analysis is blocking or `settings` has no value,
// false if it is an audit only scan.
bool ShouldWaitForVerdict(const std::optional<AnalysisSettings>& settings) {
  return !(settings.has_value() &&
           settings->block_until_verdict == BlockUntilVerdict::kNoBlock);
}

// Checks if Bulk Data Entry Connector is enabled for the profile.
bool IsConnectorEnabledForProfile(ProfileIOS* profile) {
  if (!profile) {
    return false;
  }
  ConnectorsService* service = ConnectorsServiceFactory::GetForProfile(profile);
  return service && IsBulkDataEntryConnectorEnabled(service);
}

// Cancel handler for the paste content-analysis spinner overlay request.
// Allows `PasteContentAnalysisController` to cancel only its own spinner
// request and notifies it synchronously when the request leaves the queue.
class PasteSpinnerCancelHandler : public OverlayRequestCancelHandler {
 public:
  PasteSpinnerCancelHandler(OverlayRequest* request,
                            OverlayRequestQueue* queue,
                            base::OnceClosure on_destroyed)
      : OverlayRequestCancelHandler(request, queue),
        on_destroyed_(std::move(on_destroyed)) {}

  ~PasteSpinnerCancelHandler() override {
    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

  // Cancels only the associated spinner request from the overlay queue.
  // Destroys `this` synchronously inside `OverlayRequestQueueImpl`.
  void Cancel() { CancelRequest(); }

  base::WeakPtr<PasteSpinnerCancelHandler> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::OnceClosure on_destroyed_;
  base::WeakPtrFactory<PasteSpinnerCancelHandler> weak_factory_{this};
};

}  // namespace

PasteContentAnalysisController::PasteContentAnalysisController(
    web::WebState* web_state,
    GetPasteboardContentCallback get_pasteboard_content_callback)
    : web_state_(web_state),
      get_pasteboard_content_callback_(
          std::move(get_pasteboard_content_callback)) {
  CHECK(web_state_);
  CHECK(get_pasteboard_content_callback_);
}

PasteContentAnalysisController::~PasteContentAnalysisController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DismissPasteSpinnerIfPresented();
}

void PasteContentAnalysisController::SetEnterpriseDialogHandler(
    id<EnterpriseCommands> handler) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  enterprise_dialog_handler_ = handler;
}

void PasteContentAnalysisController::SetSnackbarHandler(
    id<SnackbarCommands> snackbar_handler) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  snackbar_handler_ = snackbar_handler;
}

// static
bool PasteContentAnalysisController::IsEnabledForProfiles(
    ProfileIOS* source_profile,
    ProfileIOS* destination_profile) {
  return IsConnectorEnabledForProfile(source_profile) ||
         IsConnectorEnabledForProfile(destination_profile);
}

void PasteContentAnalysisController::PasteIfAllowedByContentAnalysis(
    const GURL& destination_url,
    ProfileIOS* source_profile,
    ProfileIOS* destination_profile,
    ContentMetaData::CopiedTextSource copied_source,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This should not be called when there is an active blocking scan.
  CHECK(state_ == PasteAnalysisState::kIdle, base::NotFatalUntil::M164);
  if (state_ != PasteAnalysisState::kIdle) {
    std::move(callback).Run(false);
    return;
  }

  bool source_profile_connector_enabled =
      IsConnectorEnabledForProfile(source_profile);
  bool destination_profile_connector_enabled =
      IsConnectorEnabledForProfile(destination_profile);

  if (!source_profile_connector_enabled &&
      !destination_profile_connector_enabled) {
    FinishAnalysis(std::move(callback), /*allowed=*/true);
    return;
  }

  // Prioritize using the destination profile's enterprise connector if it is
  // enabled.
  ProfileIOS* profile = destination_profile_connector_enabled
                            ? destination_profile
                            : source_profile;

  StartAnalysis(destination_url, profile, std::move(copied_source),
                std::move(callback));
}

bool PasteContentAnalysisController::HasActiveBlockingPaste() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_ != PasteAnalysisState::kIdle;
}

void PasteContentAnalysisController::InvalidateCurrentPaste(
    EnterprisePasteProtectionInvalidatedType reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (state_) {
    case PasteAnalysisState::kIdle:
    case PasteAnalysisState::kPasteEventStale:
      break;
    case PasteAnalysisState::kDisplayingWarningDialog:
      state_ = PasteAnalysisState::kIdle;
      [enterprise_dialog_handler_ dismissEnterpriseWarningDialog];
      break;
    case PasteAnalysisState::kWaitingScanDecision:
    case PasteAnalysisState::kDisplayingSpinner:
      DismissPasteSpinnerIfPresented();
      state_ = PasteAnalysisState::kPasteEventStale;
      base::UmaHistogramEnumeration(
          kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram, reason);
      break;
  }
}

void PasteContentAnalysisController::OnWebStateDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState);
  paste_spinner_timer_.Stop();
  cancel_spinner_callback_.Reset();
  web_state_ = nullptr;
}

void PasteContentAnalysisController::StartAnalysis(
    const GURL& destination_url,
    ProfileIOS* profile,
    ContentMetaData::CopiedTextSource copied_source,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ConnectorsService* connectors_service =
      ConnectorsServiceFactory::GetForProfile(profile);
  CHECK(connectors_service);
  std::optional<AnalysisSettings> settings =
      connectors_service->GetAnalysisSettings(
          destination_url, AnalysisConnector::BULK_DATA_ENTRY);

  if (ShouldWaitForVerdict(settings)) {
    // Start the oneshot timer for showing the spinner overlay if scanning takes
    // longer than `kSpinnerOverlayDelay`.
    paste_spinner_timer_.Start(
        FROM_HERE, kSpinnerOverlayDelay,
        base::BindOnce(&PasteContentAnalysisController::ShowPasteSpinner,
                       weak_factory_.GetWeakPtr(), destination_url));
    state_ = PasteAnalysisState::kWaitingScanDecision;
    get_pasteboard_content_callback_.Run(base::BindOnce(
        &PasteContentAnalysisController::RunBlockingPastedContentAnalysis,
        weak_factory_.GetWeakPtr(), destination_url, profile->AsWeakPtr(),
        std::move(settings), std::move(copied_source), std::move(callback)));
    return;
  }

  // If the user is spamming paste and reaches the `kMaxAuditPasteEvents` limit
  // to send paste for scanning, block the paste.
  if (audit_paste_events_.size() >= kMaxAuditPasteEvents) {
    FinishAnalysis(std::move(callback), /*allowed=*/false);
    return;
  }

  // Dispatch the async pasteboard read before invoking `callback` to avoid
  // UAF if `callback` destroys `this`, with no latency impact on allowing
  // the paste.
  get_pasteboard_content_callback_.Run(base::BindOnce(
      &PasteContentAnalysisController::RunNonBlockingPastedContentAnalysis,
      weak_factory_.GetWeakPtr(), destination_url, profile->AsWeakPtr(),
      std::move(settings), std::move(copied_source)));
  std::move(callback).Run(true);
}

std::unique_ptr<PasteboardContentHandlerIOS>
PasteContentAnalysisController::CreateContentHandler(
    const GURL& destination_url,
    ProfileIOS* profile,
    std::optional<AnalysisSettings> settings,
    ContentMetaData::CopiedTextSource copied_source,
    PasteboardInfo pasteboard_info,
    base::OnceCallback<void(RequestHandlerResult)> result_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto content_analysis_info = std::make_unique<ContentAnalysisInfo>(
      destination_url, std::move(settings).value_or(AnalysisSettings()),
      ContentAnalysisRequest::CLIPBOARD_PASTE, *web_state_);

  return std::make_unique<PasteboardContentHandlerIOS>(
      std::move(pasteboard_info),
      IOSCloudBinaryUploadServiceFactory::GetForProfile(profile),
      IOSReportingEventRouterFactory::GetForProfile(profile),
      std::move(copied_source), std::move(content_analysis_info),
      base::BindRepeating([]() -> policy::BrowserPolicyConnector* {
        return GetApplicationContext()->GetBrowserPolicyConnector();
      }),
      std::move(result_callback));
}

void PasteContentAnalysisController::RunBlockingPastedContentAnalysis(
    const GURL& destination_url,
    base::WeakPtr<ProfileIOS> profile,
    std::optional<AnalysisSettings> settings,
    ContentMetaData::CopiedTextSource copied_source,
    base::OnceCallback<void(bool)> callback,
    std::optional<PasteboardInfo> pasteboard_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This method should be guarded by `IsBulkDataEntryConnectorEnabled()` check
  // in `PasteIfAllowedByContentAnalysis()`.
  CHECK(base::FeatureList::IsEnabled(kEnableBulkDataEntryConnectorIOS));

  // If `pasteboard_info` does not have a value, the pasteboard text/image size
  // exceeds the processing limit and we directly block the paste without
  // scanning.
  if (!pasteboard_info.has_value()) {
    RequestHandlerResult result;
    result.final_result = FinalContentAnalysisResult::FAILURE;
    OnBlockingAnalysisResult(std::move(callback), std::move(result));
    return;
  }

  // Silently block the paste event without showing the snackbar since it is
  // no longer valid if:
  // 1. The `WebState` or profile with pasted content analysis turned on is
  // destroyed, so we block the paste to prevent bypassing rules.
  // 2. The user navigates away from the page while reading pasteboard content.
  // 3. The paste was invalidated (pasteboard changed, tab hidden, spinner
  // interrupted) while the pasteboard content was being read.
  if (!web_state_ || !profile ||
      destination_url != web_state_->GetLastCommittedURL() ||
      state_ == PasteAnalysisState::kPasteEventStale) {
    FinishAnalysis(std::move(callback), /*allowed=*/false);
    return;
  }

  pasteboard_content_handler_ = CreateContentHandler(
      destination_url, profile.get(), std::move(settings),
      std::move(copied_source), std::move(*pasteboard_info),
      base::BindOnce(&PasteContentAnalysisController::OnBlockingAnalysisResult,
                     weak_factory_.GetWeakPtr(), std::move(callback)));

  pasteboard_content_handler_->StartContentAnalysisRequest();
}

void PasteContentAnalysisController::RunNonBlockingPastedContentAnalysis(
    const GURL& destination_url,
    base::WeakPtr<ProfileIOS> profile,
    std::optional<AnalysisSettings> settings,
    ContentMetaData::CopiedTextSource copied_source,
    std::optional<PasteboardInfo> pasteboard_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This method should be guarded by `IsBulkDataEntryConnectorEnabled` check in
  // `PasteIfAllowedByContentAnalysis`.
  CHECK(base::FeatureList::IsEnabled(kEnableBulkDataEntryConnectorIOS));

  // Don't run content analysis if the information is invalid.
  if (!web_state_ || !pasteboard_info.has_value() || !profile ||
      destination_url != web_state_->GetLastCommittedURL()) {
    return;
  }

  size_t event_index = audit_paste_event_index_++;
  std::unique_ptr<PasteboardContentHandlerIOS> handler = CreateContentHandler(
      destination_url, profile.get(), std::move(settings),
      std::move(copied_source), std::move(*pasteboard_info),
      base::BindOnce(
          &PasteContentAnalysisController::OnReceiveAuditOnlyPasteResult,
          weak_factory_.GetWeakPtr(), event_index));

  PasteboardContentHandlerIOS* handler_ptr = handler.get();
  audit_paste_events_[event_index] = std::move(handler);
  handler_ptr->StartContentAnalysisRequest();
}

void PasteContentAnalysisController::OnBlockingAnalysisResult(
    base::OnceCallback<void(bool)> callback,
    RequestHandlerResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Discard the stale paste event if the paste was invalidated before content
  // analysis completed.
  if (state_ == PasteAnalysisState::kPasteEventStale) {
    FinishAnalysis(std::move(callback), /*allowed=*/false);
    return;
  }

  DismissPasteSpinnerIfPresented();

  RequestHandlerResultActionLevel action_level = ResultToActionLevel(result);
  switch (action_level) {
    case RequestHandlerResultActionLevel::kNotScan:
    case RequestHandlerResultActionLevel::kAudit:
      // TODO(crbug.com/561973212): Bring up the keyboard again if paste is
      // allowed.
      FinishAnalysis(std::move(callback), /*allowed=*/true);
      break;
    case RequestHandlerResultActionLevel::kWarn: {
      if (enterprise_dialog_handler_) {
        state_ = PasteAnalysisState::kDisplayingWarningDialog;
        [enterprise_dialog_handler_
            showEnterpriseWarningDialog:enterprise::DialogType::
                                            kPastedContentWarn
                     organizationDomain:std::string_view()
                               callback:base::BindOnce(
                                            &PasteContentAnalysisController::
                                                OnWarningDialogDecision,
                                            weak_factory_.GetWeakPtr(),
                                            std::move(callback))];
      } else {
        FinishAnalysis(std::move(callback), /*allowed=*/false);
      }
      break;
    }
    case RequestHandlerResultActionLevel::kBlock: {
      SnackbarMessage* message = [[SnackbarMessage alloc]
          initWithTitle:
              l10n_util::GetNSString(
                  IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_BLOCKED_MESSAGE)];
      [snackbar_handler_ showSnackbarMessageAfterDismissingKeyboard:message];
      FinishAnalysis(std::move(callback), /*allowed=*/false);
      break;
    }
  }
}

void PasteContentAnalysisController::OnWarningDialogDecision(
    base::OnceCallback<void(bool)> callback,
    bool bypassed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (bypassed) {
    CHECK(pasteboard_content_handler_);
    pasteboard_content_handler_->ReportWarningBypass();
  }
  FinishAnalysis(std::move(callback), /*allowed=*/bypassed);
}

void PasteContentAnalysisController::FinishAnalysis(
    base::OnceCallback<void(bool)> callback,
    bool allowed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Try to dismiss the spinner again in case the paste event did not go through
  // `OnBlockingAnalysisResult` and has a spinner showing.
  DismissPasteSpinnerIfPresented();
  pasteboard_content_handler_.reset();
  state_ = PasteAnalysisState::kIdle;
  std::move(callback).Run(allowed);
}

void PasteContentAnalysisController::OnReceiveAuditOnlyPasteResult(
    size_t index,
    RequestHandlerResult /*result*/) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Using `PostTask` to avoid deleting the handler while getting the result
  // synchronously in `StartContentAnalysisRequest`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<PasteContentAnalysisController> controller,
             size_t idx) {
            if (controller) {
              controller->audit_paste_events_.erase(idx);
            }
          },
          weak_factory_.GetWeakPtr(), index));
}

void PasteContentAnalysisController::ShowPasteSpinner(
    const GURL& destination_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // If the `WebState` was destroyed, hidden, or navigated away before the
  // spinner timer fired, mark the paste as stale and do not show the spinner
  // overlay.
  if (!web_state_ || !web_state_->IsVisible() ||
      web_state_->GetLastCommittedURL() != destination_url) {
    state_ = PasteAnalysisState::kPasteEventStale;
    return;
  }

  // Dismiss the keyboard before showing the spinning overlay.
  DismissKeyboardForWebState(web_state_);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_, OverlayModality::kWebContentArea);
  std::unique_ptr<OverlayRequest> request =
      OverlayRequest::CreateWithConfig<SpinningOverlayRequestConfig>(
          /*label_text=*/nil, /*is_cancellable=*/false);
  auto cancel_handler = std::make_unique<PasteSpinnerCancelHandler>(
      request.get(), queue,
      base::BindOnce(&PasteContentAnalysisController::OnPasteSpinnerRemoved,
                     weak_factory_.GetWeakPtr()));
  queue->CancelAllRequests();
  cancel_spinner_callback_ = base::BindOnce(&PasteSpinnerCancelHandler::Cancel,
                                            cancel_handler->GetWeakPtr());
  state_ = PasteAnalysisState::kDisplayingSpinner;
  queue->AddRequest(std::move(request), std::move(cancel_handler));
}

void PasteContentAnalysisController::DismissPasteSpinnerIfPresented() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  paste_spinner_timer_.Stop();
  if (web_state_ && state_ == PasteAnalysisState::kDisplayingSpinner) {
    // This can either come from `OnBlockingAnalysisResult` because the scan
    // finished or `InvalidateCurrentPaste` because of user actions.
    // Setting `state_` back to `kWaitingScanDecision` as an intermediate state
    // prevents `OnPasteSpinnerRemoved` from treating programmatic dismissal as
    // an external interruption; callers then transition to the final state.
    state_ = PasteAnalysisState::kWaitingScanDecision;
    if (cancel_spinner_callback_) {
      std::move(cancel_spinner_callback_).Run();
    }
  }
}

void PasteContentAnalysisController::OnPasteSpinnerRemoved() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cancel_spinner_callback_.Reset();

  // If the spinner is not showing, it was dismissed by ourselves and we do not
  // need to do anything.
  if (state_ != PasteAnalysisState::kDisplayingSpinner) {
    return;
  }

  base::UmaHistogramEnumeration(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted);

  // The spinner has already been removed from the overlay queue by another
  // overlay, paste event was interrupted by other activities and should be
  // marked as stale.
  state_ = PasteAnalysisState::kPasteEventStale;
}

}  // namespace enterprise_connectors
