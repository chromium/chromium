// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_tab_helper.h"

#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/utf_string_conversions.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/enterprise/data_controls/core/browser/features.h"
#import "components/enterprise/data_controls/core/browser/prefs.h"
#import "components/enterprise/data_controls/core/browser/rule.h"
#import "components/policy/core/common/policy_types.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"
#import "ios/chrome/browser/enterprise/common/util.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_metrics.h"
#import "ios/chrome/browser/enterprise/data_controls/utils/ios_clipboard_context.h"
#import "ios/chrome/browser/enterprise/enterprise_dialog/model/warning_dialog.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ui/base/clipboard/clipboard_format_type.h"
#import "ui/base/clipboard/clipboard_metadata.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace data_controls {

DataControlsTabHelper::DataControlsTabHelper(web::WebState* web_state)
    : web_state_(web_state),
      paste_analysis_controller_(
          web_state,
          base::BindRepeating(
              &DataControlsPasteboardManager::GetPasteboardTextAndImage,
              base::Unretained(DataControlsPasteboardManager::GetInstance()))) {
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
  if (displaying_data_controls_paste_warning_) {
    std::move(callback).Run(false);
    return;
  }
  if (paste_analysis_controller_.HasActiveBlockingPaste()) {
    base::UmaHistogramBoolean(
        kIOSPasteProtectionScanTriggeredConsecutivePasteBlockedHistogram, true);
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
      displaying_data_controls_paste_warning_ = true;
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
  displaying_data_controls_paste_warning_ = false;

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
    FinishPaste(std::move(callback), /*allowed=*/false);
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

  // Block the paste if it is not allowed or if `destination_profile` is
  // destroyed.
  if (!allowed || !destination_profile) {
    FinishPaste(std::move(callback), /*allowed=*/false);
    return;
  }

  if (!enterprise_connectors::PasteContentAnalysisController::
          IsEnabledForProfiles(source_profile.get(),
                               destination_profile.get())) {
    FinishPaste(std::move(callback), /*allowed=*/true);
    return;
  }

  enterprise_connectors::ContentMetaData::CopiedTextSource copied_source =
      IOSClipboardContext::GetCopiedTextSource(
          source_url, source_profile.get(), destination_profile.get(),
          enterprise_connectors::kOnBulkDataEntryScopePref);

  paste_analysis_controller_.PasteIfAllowedByContentAnalysis(
      destination_url, source_profile.get(), destination_profile.get(),
      std::move(copied_source),
      base::BindOnce(&DataControlsTabHelper::FinishPaste,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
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
  paste_analysis_controller_.SetEnterpriseDialogHandler(handler);
}

void DataControlsTabHelper::SetSnackbarHandler(
    id<SnackbarCommands> snackbar_handler) {
  snackbar_handler_ = snackbar_handler;
  paste_analysis_controller_.SetSnackbarHandler(snackbar_handler);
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
                                        bool allowed) {
  if (allowed) {
    DataControlsPasteboardManager::GetInstance()
        ->RestoreItemsToGeneralPasteboardIfNeeded(
            base::BindOnce(std::move(callback), allowed));
  } else {
    std::move(callback).Run(false);
  }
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
  } else if (on_bypassed_callback) {
    std::move(on_bypassed_callback).Run(false);
  }
}

void DataControlsTabHelper::WasHidden(web::WebState* web_state) {
  // If the tab was hidden, the input field the user is trying to paste into
  // has lost focus, indicating the user moved on before the paste finished.
  InvalidateCurrentPaste();
  if (paste_analysis_controller_.IsPasteStale()) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kInvalidTabState);
  }
}

void DataControlsTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // If the user started navigating to a different page, the original input
  // target is gone so the pending paste should be invalidated.
  InvalidateCurrentPaste();
  if (paste_analysis_controller_.IsPasteStale()) {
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
  // paste into `IsPasteStale()` so navigations already caught by
  // `DidStartNavigation()` are not double-counted.
  bool was_stale = paste_analysis_controller_.IsPasteStale();
  InvalidateCurrentPaste();
  if (!was_stale && paste_analysis_controller_.IsPasteStale()) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kNavigatedAway);
  }
}

void DataControlsTabHelper::InvalidateCurrentPaste() {
  if (displaying_data_controls_paste_warning_) {
    displaying_data_controls_paste_warning_ = false;
    [enterprise_handler_ dismissEnterpriseWarningDialog];
    return;
  }
  paste_analysis_controller_.InvalidateCurrentPaste();
}

void DataControlsTabHelper::WebStateDestroyed(web::WebState* web_state) {
  InvalidateCurrentPaste();
  paste_analysis_controller_.OnWebStateDestroyed();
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
  // The pasteboard content changed, so any active paste event must be
  // invalidated and blocked.
  InvalidateCurrentPaste();
  if (paste_analysis_controller_.IsPasteStale()) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
        EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);
  }
}

}  // namespace data_controls
