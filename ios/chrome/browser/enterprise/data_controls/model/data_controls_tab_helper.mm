// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"

#import <string>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/utf_string_conversions.h"
#import "components/enterprise/common/proto/connectors.pb.h"
#import "components/enterprise/connectors/core/analysis_settings.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/enterprise/data_controls/core/browser/features.h"
#import "components/enterprise/data_controls/core/browser/prefs.h"
#import "components/enterprise/data_controls/core/browser/rule.h"
#import "components/policy/core/common/policy_types.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/ios_cloud_binary_upload_service_factory.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"
#import "ios/chrome/browser/enterprise/common/util.h"
#import "ios/chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_service.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_service_factory.h"
#import "ios/chrome/browser/enterprise/connectors/connectors_util.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_metrics.h"
#import "ios/chrome/browser/enterprise/data_controls/utils/ios_clipboard_context.h"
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
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/components/enterprise/analysis/features.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "ui/base/clipboard/clipboard_format_type.h"
#import "ui/base/clipboard/clipboard_metadata.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace data_controls {

using enterprise_connectors::AnalysisConnector;
using enterprise_connectors::AnalysisSettings;
using enterprise_connectors::BlockUntilVerdict;
using enterprise_connectors::ConnectorsService;
using enterprise_connectors::ConnectorsServiceFactory;
using enterprise_connectors::ContentAnalysisInfo;
using enterprise_connectors::ContentAnalysisRequest;
using enterprise_connectors::ContentMetaData;
using enterprise_connectors::FinalContentAnalysisResult;
using enterprise_connectors::IOSCloudBinaryUploadServiceFactory;
using enterprise_connectors::IOSReportingEventRouterFactory;
using enterprise_connectors::IsBulkDataEntryConnectorEnabled;
using enterprise_connectors::kEnableBulkDataEntryConnectorIOS;
using enterprise_connectors::PasteboardContentHandlerIOS;
using enterprise_connectors::PasteboardInfo;
using enterprise_connectors::RequestHandlerResult;
using enterprise_connectors::RequestHandlerResultActionLevel;

namespace {

bool ShouldWaitForVerdict(const std::optional<AnalysisSettings>& settings) {
  return !(settings.has_value() &&
           settings->block_until_verdict == BlockUntilVerdict::kNoBlock);
}

// Cancel handler for the paste content-analysis spinner overlay request.
// Allows `DataControlsTabHelper` to cancel only its own spinner request and
// notifies it synchronously when the request leaves the queue.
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

DataControlsTabHelper::DataControlsTabHelper(web::WebState* web_state)
    : web_state_(web_state) {
  web_state->AddObserver(this);
  scoped_observation_.Observe(DataControlsPasteboardManager::GetInstance());
}

DataControlsTabHelper::~DataControlsTabHelper() {
  if (web_state_) {
    web_state_->RemoveObserver(this);
    web_state_ = nullptr;
  }
}

void DataControlsTabHelper::ShouldAllowCopy(
    base::OnceCallback<void(bool)> callback) {
  // TODO(crbug.com/444224082): Include size and format type for copy
  // operations.
  ui::ClipboardMetadata metadata;
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  const GURL& source_url = web_state_->GetLastCommittedURL();
  CopyPolicyVerdicts verdicts =
      IsCopyAllowedByPolicy(source_url, metadata, profile);

  std::string domain = GetManagementDomain(profile);
  NSString* snackbar_title =
      domain.empty()
          ? l10n_util::GetNSString(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)
          : l10n_util::GetNSStringF(IDS_DATA_CONTROLS_BLOCKED_LABEL_WITH_DOMAIN,
                                    base::UTF8ToUTF16(domain));

  switch (verdicts.copy_action_verdict.level()) {
    case Rule::Level::kWarn:
      ShowWarningDialog(
          enterprise::DialogType::kClipboardCopyWarn,
          GetManagementDomain(profile),
          base::BindOnce(&DataControlsTabHelper::FinishCopy,
                         weak_factory_.GetWeakPtr(), source_url,
                         profile->AsWeakPtr(), metadata, std::move(verdicts),
                         std::move(callback)));
      break;
    case Rule::Level::kBlock:
      ShowRestrictSnackbar(snackbar_title);
      [[fallthrough]];
    case Rule::Level::kReport:
    case Rule::Level::kAllow:
    case Rule::Level::kNotSet:
      FinishCopy(source_url, profile->AsWeakPtr(), metadata,
                 std::move(verdicts), std::move(callback),
                 /*bypassed=*/false);
      break;
  }
}

void DataControlsTabHelper::ShouldAllowPaste(
    base::OnceCallback<void(bool)> callback) {
  // A previous paste event (warning dialog, pasteboard read, or content
  // analysis) is still in progress. Block this paste until it finishes so the
  // previous paste's callback isn't dropped.
  if (paste_event_state_ != PasteEventState::kIdle) {
    // Only record consecutive paste blocked triggered by content analysis. When
    // a warning dialog is showing but there is no
    // `pasteboard_content_handler_`, the warning dialog originates from Data
    // Controls and we don't record the block.
    if (paste_event_state_ != PasteEventState::kDisplayingWarningDialog ||
        pasteboard_content_handler_) {
      base::UmaHistogramBoolean(
          kIOSPasteProtectionScanTriggeredConsecutivePasteBlockedHistogram,
          true);
    }
    std::move(callback).Run(false);
    return;
  }

  // TODO(crbug.com/444224082): Include size and format type for paste
  // operations.
  ui::ClipboardMetadata metadata;
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  const GURL& destination_url = web_state_->GetLastCommittedURL();

  DataControlsPasteboardManager* pasteboard_manager =
      DataControlsPasteboardManager::GetInstance();
  PasteboardSource source =
      pasteboard_manager->GetCurrentPasteboardItemsSource();

  PastePolicyVerdict policy_verdict =
      IsPasteAllowedByPolicy(source.source_url, destination_url, metadata,
                             source.source_profile, profile);
  std::string domain = policy_verdict.dialog_triggered_by_source
                           ? GetManagementDomain(source.source_profile)
                           : GetManagementDomain(profile);
  base::WeakPtr<ProfileIOS> weakSourceProfile =
      source.source_profile ? source.source_profile->AsWeakPtr()
                            : base::WeakPtr<ProfileIOS>{};

  NSString* snackbar_title =
      domain.empty()
          ? l10n_util::GetNSString(IDS_POLICY_ACTION_BLOCKED_BY_ORGANIZATION)
          : l10n_util::GetNSStringF(IDS_DATA_CONTROLS_BLOCKED_LABEL_WITH_DOMAIN,
                                    base::UTF8ToUTF16(domain));

  switch (policy_verdict.verdict.level()) {
    case Rule::Level::kWarn:
      paste_event_state_ = PasteEventState::kDisplayingWarningDialog;
      ShowWarningDialog(
          enterprise::DialogType::kClipboardPasteWarn, domain,
          base::BindOnce(
              &DataControlsTabHelper::PasteIfAllowedByDataControls,
              weak_factory_.GetWeakPtr(), destination_url, source.source_url,
              profile->AsWeakPtr(), weakSourceProfile, metadata,
              std::move(policy_verdict.verdict), std::move(callback)));
      break;
    case Rule::Level::kBlock:
      ShowRestrictSnackbar(snackbar_title);
      [[fallthrough]];
    case Rule::Level::kReport:
    case Rule::Level::kAllow:
    case Rule::Level::kNotSet:
      PasteIfAllowedByDataControls(destination_url, source.source_url,
                                   profile->AsWeakPtr(), weakSourceProfile,
                                   metadata, std::move(policy_verdict.verdict),
                                   std::move(callback),
                                   /*bypassed=*/false);
      break;
  }
}

void DataControlsTabHelper::PasteIfAllowedByDataControls(
    const GURL& destination_url,
    const GURL& source_url,
    base::WeakPtr<ProfileIOS> destination_profile,
    base::WeakPtr<ProfileIOS> source_profile,
    const ui::ClipboardMetadata& metadata,
    Verdict verdict,
    base::OnceCallback<void(bool)> callback,
    bool bypassed) {
  // Record the verdict level to the Paste histogram.
  base::UmaHistogramEnumeration(
      kIOSWebStateDataControlsClipboardPasteVerdictHistogram, verdict.level());

  if (verdict.level() > Rule::Level::kNotSet && destination_profile.get()) {
    MaybeReportDataControlsPaste(
        source_url, destination_url, source_profile.get(),
        destination_profile.get(), metadata, verdict, bypassed);
  }

  // The user may have navigated away from the page into which the paste
  // operation was initiated. If the URL has changed, we should block the paste
  // operation as the original destination is no longer available.
  if (destination_url != web_state_->GetLastCommittedURL()) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  bool allowed = verdict.level() != Rule::Level::kBlock;
  if (verdict.level() == Rule::Level::kWarn) {
    allowed = bypassed;

    // Record whether user ignores the warning and decides to paste anyway.
    base::UmaHistogramBoolean(
        kIOSWebStateDataControlsClipboardPasteClipboardWarningBypassedHistogram,
        bypassed);
  }

  // Block the paste if it is not allowed or if the destination_profile is
  // destroyed.
  if (!allowed || !destination_profile) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  // Get the connector service for both source profile and destination profile.
  // Only when neither profile has Bulk Data Entry enabled, we allow the paste.
  // Otherwise, run the Pasted Content Analysis.
  ConnectorsService* source_profile_service = nullptr;
  if (source_profile) {
    source_profile_service =
        ConnectorsServiceFactory::GetForProfile(source_profile.get());
  }

  // No need to check destination profile here because paste will be blocked if
  // it is destroyed.
  ConnectorsService* destination_profile_service =
      ConnectorsServiceFactory::GetForProfile(destination_profile.get());

  bool source_profile_connector_enabled =
      (source_profile_service &&
       IsBulkDataEntryConnectorEnabled(source_profile_service));
  bool destination_profile_connector_enabled =
      (destination_profile_service &&
       IsBulkDataEntryConnectorEnabled(destination_profile_service));

  if (!source_profile_connector_enabled &&
      !destination_profile_connector_enabled) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/allowed,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  // Prioritize using the destination profile's enterprise connector if it is
  // enabled.
  base::WeakPtr<ProfileIOS> profile = destination_profile_connector_enabled
                                          ? destination_profile
                                          : source_profile;

  PasteIfNonBlockingAnalysis(destination_url, source_url, profile,
                             source_profile, destination_profile,
                             std::move(callback));
}

void DataControlsTabHelper::PasteIfNonBlockingAnalysis(
    const GURL& destination_url,
    const GURL& source_url,
    base::WeakPtr<ProfileIOS> profile,
    base::WeakPtr<ProfileIOS> source_profile,
    base::WeakPtr<ProfileIOS> destination_profile,
    base::OnceCallback<void(bool)> callback) {
  ContentMetaData::CopiedTextSource copy_source =
      IOSClipboardContext::GetCopiedTextSource(
          source_url, source_profile.get(), destination_profile.get(),
          enterprise_connectors::kOnBulkDataEntryScopePref);

  std::optional<AnalysisSettings> settings;

  ConnectorsService* connectors_service =
      ConnectorsServiceFactory::GetForProfile(profile.get());
  if (connectors_service) {
    settings = connectors_service->GetAnalysisSettings(
        destination_url, AnalysisConnector::BULK_DATA_ENTRY);
  }

  if (ShouldWaitForVerdict(settings)) {
    // Start the oneshot timer for showing the spinner overlay if scanning takes
    // longer than `kSpinnerOverlayDelay`.
    paste_spinner_timer_.Start(
        FROM_HERE, kSpinnerOverlayDelay,
        base::BindOnce(&DataControlsTabHelper::ShowPasteSpinner,
                       weak_factory_.GetWeakPtr(), destination_url));
    paste_event_state_ = PasteEventState::kWaitingScanDecision;
    DataControlsPasteboardManager::GetInstance()->GetPasteboardTextAndImage(
        base::BindOnce(&DataControlsTabHelper::RunBlockingPastedContentAnalysis,
                       weak_factory_.GetWeakPtr(), destination_url, profile,
                       std::move(settings), std::move(copy_source),
                       std::move(callback)));
    return;
  }

  // If the user is spamming paste and reaches the kMaxAuditPasteEvents limit
  // to send paste for scanning, we should block the paste.
  if (audit_paste_events_.size() >= kMaxAuditPasteEvents) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  // If the setting is non-blocking, allow the paste event without waiting for
  // the scan result.
  FinishPaste(std::move(callback), /*verdict_or_scan_success=*/true,
              /*analysis_warn_bypassed=*/false);
  DataControlsPasteboardManager::GetInstance()->GetPasteboardTextAndImage(
      base::BindOnce(
          &DataControlsTabHelper::RunNonBlockingPastedContentAnalysis,
          weak_factory_.GetWeakPtr(), destination_url, profile,
          std::move(settings), std::move(copy_source)));
}

void DataControlsTabHelper::PasteIfAllowedByContentAnalysis(
    base::OnceCallback<void(bool)> callback,
    RequestHandlerResult result) {
  // Pasteboard content changed because the user copied new content before
  // content analysis was done, the old paste event is stale and should be
  // discarded.
  if (paste_event_state_ == PasteEventState::kPasteEventStale) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  DismissPasteSpinnerIfPresented();

  RequestHandlerResultActionLevel action_level = ResultToActionLevel(result);

  // Always call `FinishPaste` if the paste is allowed because the pasteboard
  // items might need to be restored before pasting.
  switch (action_level) {
    case RequestHandlerResultActionLevel::kNotScan:
    case RequestHandlerResultActionLevel::kAudit:
      // TODO(crbug.com/561973212): Bring up the keyboard again if paste is
      // allowed.
      FinishPaste(std::move(callback), /*verdict_or_scan_success=*/true,
                  /*analysis_warn_bypassed=*/false);
      break;
    case RequestHandlerResultActionLevel::kWarn:
      paste_event_state_ = PasteEventState::kDisplayingWarningDialog;
      ShowWarningDialog(
          enterprise::DialogType::kPastedContentWarn, std::string(),
          base::BindOnce(&DataControlsTabHelper::FinishPaste,
                         weak_factory_.GetWeakPtr(), std::move(callback),
                         /*verdict_or_scan_success=*/false));
      break;
    case RequestHandlerResultActionLevel::kBlock:
      ShowRestrictSnackbar(l10n_util::GetNSString(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_BLOCKED_MESSAGE));
      FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                  /*analysis_warn_bypassed=*/false);
      break;
  }
}

void DataControlsTabHelper::RunBlockingPastedContentAnalysis(
    const GURL& destination_url,
    base::WeakPtr<ProfileIOS> profile,
    std::optional<AnalysisSettings> settings,
    ContentMetaData::CopiedTextSource copied_source,
    base::OnceCallback<void(bool)> callback,
    std::optional<PasteboardContentDLP> pasteboard_content) {
  // This method should be guarded by `IsBulkDataEntryConnectorEnabled` check in
  // the `PasteIfAllowedByDataControls` method.
  CHECK(base::FeatureList::IsEnabled(kEnableBulkDataEntryConnectorIOS));

  // If the `pasteboard_content` does not have a value, the pasteboard
  // text/image size exceeds 100MB and we directly block the paste without
  // scanning.
  if (!pasteboard_content.has_value()) {
    RequestHandlerResult result;
    result.final_result = FinalContentAnalysisResult::FAILURE;
    PasteIfAllowedByContentAnalysis(std::move(callback), std::move(result));
    return;
  }

  // Silently block the paste event without showing the snackbar since it is
  // no longer valid if:
  // 1. The profile with the pasted content analysis turned on is destroyed,
  // and we cannot get the connevtor service, we should block the paste to
  // prevent user trying to bypass the rules.
  // 2. The user navigates away from the page while we were trying to get
  // the pasteboard content.
  // 3. The paste was invalidated (pasteboard changed, tab hidden, spinner
  // interrupted) while the pasteboard content was being read.
  if (!profile || destination_url != web_state_->GetLastCommittedURL() ||
      paste_event_state_ == PasteEventState::kPasteEventStale) {
    FinishPaste(std::move(callback), /*verdict_or_scan_success=*/false,
                /*analysis_warn_bypassed=*/false);
    return;
  }

  // Create a `PasteboardContentHandlerIOS` and use it to upload the content for
  // scanning and pass the result to `PasteIfAllowedByContentAnalysis` as a
  // callback.
  auto content_analysis_info = std::make_unique<ContentAnalysisInfo>(
      destination_url, std::move(settings).value_or(AnalysisSettings()),
      ContentAnalysisRequest::CLIPBOARD_PASTE, *web_state_);

  PasteboardInfo info = {.text = std::move(pasteboard_content->text),
                         .image = std::move(pasteboard_content->image),
                         .destination_url = destination_url};

  pasteboard_content_handler_ = std::make_unique<PasteboardContentHandlerIOS>(
      std::move(info),
      IOSCloudBinaryUploadServiceFactory::GetForProfile(profile.get()),
      IOSReportingEventRouterFactory::GetForProfile(profile.get()),
      std::move(copied_source), std::move(content_analysis_info),
      base::BindRepeating([]() -> policy::BrowserPolicyConnector* {
        return GetApplicationContext()->GetBrowserPolicyConnector();
      }),
      base::BindOnce(&DataControlsTabHelper::PasteIfAllowedByContentAnalysis,
                     weak_factory_.GetWeakPtr(), std::move(callback)));

  pasteboard_content_handler_->StartContentAnalysisRequest();
}

void DataControlsTabHelper::RunNonBlockingPastedContentAnalysis(
    const GURL& destination_url,
    base::WeakPtr<ProfileIOS> profile,
    std::optional<AnalysisSettings> settings,
    ContentMetaData::CopiedTextSource copied_source,
    std::optional<PasteboardContentDLP> pasteboard_content) {
  // This method should be guarded by `IsBulkDataEntryConnectorEnabled` check in
  // the `PasteIfAllowedByDataControls` method.
  CHECK(base::FeatureList::IsEnabled(kEnableBulkDataEntryConnectorIOS));

  // Don't run the content analysis if the information is invalid.
  if (!pasteboard_content.has_value() || !profile ||
      destination_url != web_state_->GetLastCommittedURL()) {
    return;
  }

  auto content_analysis_info = std::make_unique<ContentAnalysisInfo>(
      destination_url, std::move(settings).value_or(AnalysisSettings()),
      ContentAnalysisRequest::CLIPBOARD_PASTE, *web_state_);

  PasteboardInfo info = {.text = std::move(pasteboard_content->text),
                         .image = std::move(pasteboard_content->image),
                         .destination_url = destination_url};

  auto handler = std::make_unique<PasteboardContentHandlerIOS>(
      std::move(info),
      IOSCloudBinaryUploadServiceFactory::GetForProfile(profile.get()),
      IOSReportingEventRouterFactory::GetForProfile(profile.get()),
      std::move(copied_source), std::move(content_analysis_info),
      base::BindRepeating([]() -> policy::BrowserPolicyConnector* {
        return GetApplicationContext()->GetBrowserPolicyConnector();
      }),
      base::BindOnce(&DataControlsTabHelper::OnReceiveAuditOnlyPasteResult,
                     weak_factory_.GetWeakPtr(), audit_paste_event_index_));

  PasteboardContentHandlerIOS* handler_ptr = handler.get();
  audit_paste_events_[audit_paste_event_index_++] = std::move(handler);
  handler_ptr->StartContentAnalysisRequest();
}

void DataControlsTabHelper::OnReceiveAuditOnlyPasteResult(
    size_t index,
    RequestHandlerResult /*result*/) {
  // Using `PostTask` to avoid deleting the handler while getting the result
  // synchronously in `StartContentAnalysisRequest`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<DataControlsTabHelper> helper, size_t idx) {
            if (helper) {
              helper->audit_paste_events_.erase(idx);
            }
          },
          weak_factory_.GetWeakPtr(), index));
}

void DataControlsTabHelper::ShouldAllowCut(
    base::OnceCallback<void(bool)> callback) {
  // "Cut" is treated the same way as "copy".
  ShouldAllowCopy(std::move(callback));
}

bool DataControlsTabHelper::ShouldAllowShare() {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  const GURL& source_url = web_state_->GetLastCommittedURL();

  Verdict verdict = IsShareAllowedByPolicy(source_url, profile);

  return verdict.level() != Rule::Level::kBlock;
}

bool DataControlsTabHelper::IsSearchWithFeatureEnabled() {
  return base::FeatureList::IsEnabled(data_controls::kDataControlsSearchWith);
}

bool DataControlsTabHelper::IsSearchWithAllowed() {
  if (!IsSearchWithFeatureEnabled()) {
    return true;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  const GURL& source_url = web_state_->GetLastCommittedURL();

  Verdict verdict = IsSearchWithAllowedByPolicy(source_url, profile);

  return verdict.level() != Rule::Level::kBlock;
}

void DataControlsTabHelper::ShouldAllowSearchWith(
    size_t text_length,
    base::OnceCallback<void(bool)> callback) {
  if (!IsSearchWithFeatureEnabled()) {
    std::move(callback).Run(true);
    return;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  const GURL& source_url = web_state_->GetLastCommittedURL();

  Verdict verdict = IsSearchWithAllowedByPolicy(source_url, profile);

  base::UmaHistogramEnumeration(
      kIOSWebStateDataControlsSearchWithVerdictHistogram, verdict.level());

  ui::ClipboardMetadata metadata{
      .size = text_length * sizeof(std::u16string::value_type),
      .format_type = ui::ClipboardFormatType::PlainTextType()};

  switch (verdict.level()) {
    case Rule::Level::kBlock:
      // The menu item should have been blocked synchronously.
      std::move(callback).Run(false);
      break;
    case Rule::Level::kWarn:
      ShowWarningDialog(
          enterprise::DialogType::kClipboardActionWarn,
          GetManagementDomain(profile),
          base::BindOnce(&DataControlsTabHelper::FinishSearchWith,
                         weak_factory_.GetWeakPtr(), source_url,
                         profile->AsWeakPtr(), metadata, std::move(verdict),
                         std::move(callback)));
      break;
    case Rule::Level::kReport:
      MaybeReportDataControlsCopy(source_url, profile, metadata, verdict,
                                  /*bypassed=*/false);
      [[fallthrough]];
    case Rule::Level::kAllow:
    case Rule::Level::kNotSet:
      std::move(callback).Run(true);
      break;
  }
}

void DataControlsTabHelper::SetEnterpriseCommandsHandler(
    id<EnterpriseCommands> handler) {
  enterprise_handler_ = handler;
}

void DataControlsTabHelper::SetSnackbarHandler(
    id<SnackbarCommands> snackbar_handler) {
  snackbar_handler_ = snackbar_handler;
}

void DataControlsTabHelper::DidFinishClipboardRead() {
  DataControlsPasteboardManager::GetInstance()
      ->RestorePlaceholderToGeneralPasteboardIfNeeded();
}

void DataControlsTabHelper::FinishCopy(const GURL& source_url,
                                       base::WeakPtr<ProfileIOS> source_profile,
                                       const ui::ClipboardMetadata& metadata,
                                       CopyPolicyVerdicts verdicts,
                                       base::OnceCallback<void(bool)> callback,
                                       bool bypassed) {
  if (verdicts.copy_action_verdict.level() > Rule::Level::kNotSet &&
      source_profile.get()) {
    MaybeReportDataControlsCopy(source_url, source_profile.get(), metadata,
                                verdicts.copy_action_verdict, bypassed);
  }

  // The user may have navigated away from the page from which the copy
  // operation was initiated. If the URL has changed, we should block the copy
  // operation as the original content is no longer available.
  if (source_url != web_state_->GetLastCommittedURL()) {
    std::move(callback).Run(false);
    return;
  }

  Verdict verdict = std::move(verdicts.copy_action_verdict);

  // Record the verdict level to the Copy histogram.
  base::UmaHistogramEnumeration(
      kIOSWebStateDataControlsClipboardCopyVerdictHistogram, verdict.level());

  bool allowed = verdict.level() != Rule::Level::kBlock;
  if (verdict.level() == Rule::Level::kWarn) {
    allowed = bypassed;

    // Record whether user ignores the warning and decides to copy anyway.
    base::UmaHistogramBoolean(
        kIOSWebStateDataControlsClipboardCopyClipboardWarningBypassedHistogram,
        bypassed);
  }

  if (allowed) {
    ProfileIOS* profile =
        ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
    auto* pasteboard_manager = DataControlsPasteboardManager::GetInstance();
    pasteboard_manager->SetNextPasteboardItemsSource(
        source_url, profile, verdicts.copy_to_os_clipbord);
  }

  std::move(callback).Run(allowed);
}

void DataControlsTabHelper::FinishSearchWith(
    const GURL& source_url,
    base::WeakPtr<ProfileIOS> source_profile,
    const ui::ClipboardMetadata& metadata,
    Verdict verdict,
    base::OnceCallback<void(bool)> callback,
    bool bypassed) {
  if (source_profile) {
    MaybeReportDataControlsCopy(source_url, source_profile.get(), metadata,
                                std::move(verdict), bypassed);
  }
  std::move(callback).Run(bypassed);
}

void DataControlsTabHelper::FinishShare(const GURL& source_url,
                                        Verdict verdict,
                                        base::OnceCallback<void(bool)> callback,
                                        bool bypassed) {
  // The user may have navigated away from the page from which the share
  // operation was initiated. If the URL has changed, we should block the share
  // operation as the original content is no longer available.
  if (source_url != web_state_->GetLastCommittedURL()) {
    std::move(callback).Run(false);
    return;
  }

  bool allowed = verdict.level() != Rule::Level::kBlock;
  if (verdict.level() == Rule::Level::kWarn) {
    allowed = bypassed;
  }

  std::move(callback).Run(allowed);
}

void DataControlsTabHelper::FinishPaste(base::OnceCallback<void(bool)> callback,
                                        bool verdict_or_scan_success,
                                        bool analysis_warn_bypassed) {
  bool allowed = analysis_warn_bypassed || verdict_or_scan_success;

  if (analysis_warn_bypassed) {
    // `analysis_warn_bypassed` should only be true when
    // `pasteboard_content_handler_` is not null.
    CHECK(pasteboard_content_handler_);
    pasteboard_content_handler_->ReportWarningBypass();
  }

  // Try to dismiss the spinner again in case the paste event did not go through
  // `PasteIfAllowedByContentAnalysis` and has a spinner showing.
  DismissPasteSpinnerIfPresented();

  if (allowed) {
    DataControlsPasteboardManager::GetInstance()
        ->RestoreItemsToGeneralPasteboardIfNeeded(
            base::BindOnce(std::move(callback), allowed));
  } else {
    std::move(callback).Run(false);
  }
  pasteboard_content_handler_.reset();
  paste_event_state_ = PasteEventState::kIdle;
}

void DataControlsTabHelper::ShowWarningDialog(
    enterprise::DialogType dialog_type,
    std::string_view org_domain,
    base::OnceCallback<void(bool)> on_bypassed_callback) {
  if (enterprise_handler_) {
    [enterprise_handler_
        showEnterpriseWarningDialog:dialog_type
                 organizationDomain:org_domain
                           callback:std::move(on_bypassed_callback)];
  } else {
    if (on_bypassed_callback) {
      std::move(on_bypassed_callback).Run(false);
    }
  }
}

void DataControlsTabHelper::ShowPasteSpinner(const GURL& destination_url) {
  // TODO(crbug.com/564445791): Add sequence checker to ensure state is only
  // updated in main thread.
  //
  // User navigated away before the paste is finished, in this case we should
  // block the paste and not show the spinner overlay because it is no longer a
  // valid paste event.
  if (!web_state_ || !web_state_->IsVisible() ||
      web_state_->GetLastCommittedURL() != destination_url) {
    paste_event_state_ = PasteEventState::kPasteEventStale;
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
      base::BindOnce(&DataControlsTabHelper::OnPasteSpinnerRemoved,
                     weak_factory_.GetWeakPtr()));
  queue->CancelAllRequests();
  cancel_spinner_callback_ = base::BindOnce(&PasteSpinnerCancelHandler::Cancel,
                                            cancel_handler->GetWeakPtr());
  paste_event_state_ = PasteEventState::kDisplayingSpinner;
  queue->AddRequest(std::move(request), std::move(cancel_handler));
}

void DataControlsTabHelper::DismissPasteSpinnerIfPresented() {
  paste_spinner_timer_.Stop();
  if (web_state_ && paste_event_state_ == PasteEventState::kDisplayingSpinner) {
    // This can either come from `PasteIfAllowedByContentAnalysis` because of
    // scan finished or `InvalidateCurrentPaste` because of user actions.
    // Setting the `paste_event_state_` back to `kWaitingScanDecision` as an
    // intermediate state so that paste can go through if it is valid. Or it
    // will be set to `kPasteEventStale` by `InvalidateCurrentPaste` and blocked
    // by subsequent call to `PasteIfAllowedByContentAnalysis`.
    paste_event_state_ = PasteEventState::kWaitingScanDecision;
    if (cancel_spinner_callback_) {
      std::move(cancel_spinner_callback_).Run();
    }
  }
}

void DataControlsTabHelper::OnPasteSpinnerRemoved() {
  cancel_spinner_callback_.Reset();

  // If the spinner is not showing, it was dismissed by ourselves and we do not
  // need to do anything.
  if (paste_event_state_ != PasteEventState::kDisplayingSpinner) {
    return;
  }

  base::UmaHistogramEnumeration(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted);

  // The spinner has already been removed from the overlay queue by another
  // overlay, paste event was interrupted by other activities and should be
  // marked as stale.
  paste_event_state_ = PasteEventState::kPasteEventStale;
}

void DataControlsTabHelper::WasHidden(web::WebState* web_state) {
  // If the tab was hidden, the pastebin/textarea user is trying to paste into
  // should have lost focus, which indicate the user wants to do something else
  // before the paste is finished. In this case, we should invalidate the paste
  // event based and not let the paste go through.
  InvalidateCurrentPaste();
  if (paste_event_state_ == PasteEventState::kPasteEventStale) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kInvalidTabState);
  }
}

void DataControlsTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // If the user started to navigate to a different page, the original
  // pastebin/textarea should be gone and we should invalidate the paste event
  // and not let the paste go through.
  InvalidateCurrentPaste();
  if (paste_event_state_ == PasteEventState::kPasteEventStale) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kNavigatedAway);
  }
}

void DataControlsTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!navigation_context->HasCommitted() ||
      navigation_context->IsSameDocument()) {
    return;
  }

  // Only record `kNavigatedAway` if this committed navigation transitioned the
  // paste into `kPasteEventStale` so navigations already caught by
  // `DidStartNavigation()` are not double-counted.
  bool was_stale = paste_event_state_ == PasteEventState::kPasteEventStale;
  InvalidateCurrentPaste();
  if (!was_stale && paste_event_state_ == PasteEventState::kPasteEventStale) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kNavigatedAway);
  }
}

void DataControlsTabHelper::InvalidateCurrentPaste() {
  if (paste_event_state_ == PasteEventState::kDisplayingWarningDialog) {
    [enterprise_handler_ dismissEnterpriseWarningDialog];
    paste_event_state_ = PasteEventState::kIdle;
  } else if (paste_event_state_ == PasteEventState::kWaitingScanDecision ||
             paste_event_state_ == PasteEventState::kDisplayingSpinner) {
    DismissPasteSpinnerIfPresented();
    paste_event_state_ = PasteEventState::kPasteEventStale;
  }
}

void DataControlsTabHelper::WebStateDestroyed(web::WebState* web_state) {
  InvalidateCurrentPaste();
  web_state_->RemoveObserver(this);
  web_state_ = nullptr;
}

void DataControlsTabHelper::RenderProcessGone(web::WebState* web_state) {
  // Because `PasteSpinnerCancelHandler` replaces
  // `DefaultOverlayRequestCancelHandler`, cancel the spinner and invalidate the
  // paste when the renderer process terminates.
  InvalidateCurrentPaste();
}

void DataControlsTabHelper::ShowRestrictSnackbar(NSString* title) {
  SnackbarMessage* message = [[SnackbarMessage alloc] initWithTitle:title];
  [snackbar_handler_ showSnackbarMessageAfterDismissingKeyboard:message];
}

std::string DataControlsTabHelper::GetManagementDomain(ProfileIOS* profile) {
  if (!profile) {
    return std::string();
  }

  policy::PolicyScope scope = static_cast<policy::PolicyScope>(
      profile->GetPrefs()->GetInteger(kDataControlsRulesScopePref));
  return enterprise::GetManagementDomain(
      scope, IdentityManagerFactory::GetForProfile(profile));
}

void DataControlsTabHelper::OnPasteboardContentChanged() {
  // The pasteboard content is changed, we should invalidate the current paste
  // event and block it.
  InvalidateCurrentPaste();
  if (paste_event_state_ == PasteEventState::kPasteEventStale) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);
  }
}

}  // namespace data_controls
