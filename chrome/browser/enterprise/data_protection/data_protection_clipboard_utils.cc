// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <variant>

#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/numerics/safe_math.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/optional_util.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#include "chrome/browser/enterprise/data_controls/chrome_clipboard_context.h"
#include "chrome/browser/enterprise/data_controls/chrome_rules_service.h"
#include "chrome/browser/enterprise/data_controls/data_controls_dialog_factory.h"
#include "chrome/browser/enterprise/data_protection/data_protection_utils.h"
#include "chrome/browser/enterprise/data_protection/paste_allowed_request.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/common/files_scan_data.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/content/clipboard_restriction_service.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/features.h"
#include "components/enterprise/data_controls/core/browser/prefs.h"
#include "components/policy/core/common/policy_types.h"
#include "components/safe_browsing/buildflags.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/disallow_activation_reason.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/drop_data.h"
#include "printing/buildflags/buildflags.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/clipboard/clipboard_util.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/data_transfer_policy/data_transfer_policy_controller.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "components/enterprise/connectors/core/analysis_settings.h"
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/data_controls/android_data_controls_dialog.h"
#include "chrome/browser/enterprise/data_controls/android_data_controls_dialog_factory.h"
#else
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_factory.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/enterprise/connectors/reporting/reporting_event_router_factory.h"
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

namespace enterprise_data_protection {

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class DataControlsDragAndDropVerdict {
  kAllowed = 0,
  kBlocked = 1,
  kWarned = 2,
  kMaxValue = kWarned
};

// Returns an empty URL if `endpoint` doesn't hold a DTE, or a non-URL DTE.
GURL GetUrlFromEndpoint(const content::ClipboardEndpoint& endpoint) {
  if (!endpoint.data_transfer_endpoint() ||
      !endpoint.data_transfer_endpoint()->IsUrlType() ||
      !endpoint.data_transfer_endpoint()->GetURL()) {
    if (endpoint.render_frame_host()) {
      return GetUrlFromRenderFrameHost(endpoint.render_frame_host());
    }
    return GURL();
  }
  return *endpoint.data_transfer_endpoint()->GetURL();
}

bool SkipDataControlOrContentAnalysisChecks(
    const content::ClipboardEndpoint& main_endpoint) {
  // Every lookup past this point needs a BrowserContext. The fetcher returns
  // null once the endpoint's frame, worker or context is gone, even if its tab
  // is still open, e.g. when a subframe is removed.
  if (!main_endpoint.browser_context()) {
    return true;
  }

  // Data Controls and content analysis copy/paste checks require an active tab
  // to be meaningful, so if it's gone they can be skipped.
  // A service worker never has a tab, but the checks still apply to it.
  if (!main_endpoint.web_contents()) {
    return !main_endpoint.is_service_worker();
  }

  return false;
}

// Returns the level a copy kept in managed Chrome is tracked with: "managed
// Chrome" is whatever the policy that kept the copy manages, the whole browser
// for a machine-level policy but only the profile the copy was made from for a
// profile-level one, since other profiles are outside of that organization's
// control.
data_controls::CopyRestrictionLevel KeptInManagedChromeLevel(
    bool profile_level_policy) {
  return profile_level_policy
             ? data_controls::CopyRestrictionLevel::kKeptInManagedProfile
             : data_controls::CopyRestrictionLevel::kKeptInManagedBrowser;
}

// A Data Controls rule's decision to keep a copy in managed Chrome: `message`
// goes to the OS clipboard instead of the copied data, which is tracked at
// `restriction_level` so that it can be restored for pastes inside the boundary
// the rule manages.
struct DataControlsReplacement {
  std::u16string message;
  data_controls::CopyRestrictionLevel restriction_level;
};

// Lets a copy through. When a Data Controls rule keeps the copied data in
// managed Chrome, `data_controls_replacement` holds the message that goes to
// the OS clipboard instead of `data`, and `data` is remembered for the next
// clipboard sequence number so it can be restored for pastes inside Chrome.
void CompleteAllowedCopy(
    const ui::ClipboardFormatType& format_type,
    const content::ClipboardPasteData& data,
    std::optional<DataControlsReplacement> data_controls_replacement,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  std::optional<std::u16string> replacement_message;
  if (data_controls_replacement) {
    data_controls::LastReplacedClipboardDataObserver::GetInstance()
        ->AddDataToNextSeqno(data,
                             data_controls_replacement->restriction_level);
    replacement_message = std::move(data_controls_replacement->message);
  }
  std::move(callback).Run(format_type, data, std::move(replacement_message));
}

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
void HandleFileData(
    content::WebContents* web_contents,
    enterprise_connectors::ContentAnalysisDelegate::Data dialog_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    enterprise_connectors::DeepScanAccessPoint access_point) {
  enterprise_connectors::ContentAnalysisDelegate::CreateForFilesInWebContents(
      web_contents, std::move(dialog_data),
      base::BindOnce(
          [](content::ContentBrowserClient::IsClipboardPasteAllowedCallback
                 callback,
             std::vector<base::FilePath> paths, std::vector<bool> results) {
            std::optional<content::ClipboardPasteData> clipboard_paste_data;
            bool all_blocked =
                std::all_of(results.begin(), results.end(),
                            [](bool allowed) { return !allowed; });
            if (!all_blocked) {
              std::vector<base::FilePath> allowed_paths;
              allowed_paths.reserve(paths.size());
              for (size_t i = 0; i < paths.size(); ++i) {
                if (results[i]) {
                  allowed_paths.emplace_back(std::move(paths[i]));
                }
              }
              clipboard_paste_data = content::ClipboardPasteData();
              clipboard_paste_data->file_paths = std::move(allowed_paths);
            }
            std::move(callback).Run(std::move(clipboard_paste_data));
          },
          std::move(callback)),
      access_point);
}

void HandleStringData(
    content::WebContents* web_contents,
    content::ClipboardPasteData clipboard_paste_data,
    enterprise_connectors::ContentAnalysisDelegate::Data dialog_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    enterprise_connectors::DeepScanAccessPoint access_point) {
  enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
      web_contents, std::move(dialog_data),
      base::BindOnce(
          [](content::ClipboardPasteData clipboard_paste_data,
             content::ContentBrowserClient::IsClipboardPasteAllowedCallback
                 callback,
             const enterprise_connectors::ContentAnalysisDelegate::Data& data,
             enterprise_connectors::ContentAnalysisDelegate::Result& result) {
            // TODO(b/318664590): Since the `data` argument is forwarded to
            // `callback`, changing the type from `const Data&` to just `Data`
            // would avoid a copy.

            bool text_blocked =
                !result.text_results.empty() && !result.text_results[0];

            // Image scan results are ignore for non local scans, unless the
            // kDlpScanPastedImages feature is enabled.
            bool image_blocked = false;
            if (data.settings.cloud_or_local_settings.is_local_analysis() ||
                base::FeatureList::IsEnabled(
                    enterprise_connectors::kDlpScanPastedImages)) {
              image_blocked = (!clipboard_paste_data.png.empty() ||
                               !clipboard_paste_data.bitmap.empty() ||
                               !clipboard_paste_data.svg.empty()) &&
                              !result.image_result;
            }

            if (text_blocked || image_blocked) {
              std::move(callback).Run(std::nullopt);
              return;
            }

            std::move(callback).Run(std::move(clipboard_paste_data));
          },
          std::move(clipboard_paste_data), std::move(callback)),
      access_point);
}

void OnIsClipboardOwnerByContentAnalysis(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    bool is_owner);

void PasteIfAllowedByContentAnalysis(
    content::WebContents* web_contents,
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback) {
  CHECK(web_contents, base::NotFatalUntil::M161);
  CHECK(destination.web_contents(), base::NotFatalUntil::M161);
#if BUILDFLAG(IS_ANDROID)
  if (!base::FeatureList::IsEnabled(
          enterprise_connectors::kEnableBulkDataEntryAndroid)) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  // Always allow if the source of the last clipboard commit was this host.
  destination.web_contents()->GetPrimaryMainFrame()->IsClipboardOwner(
      metadata.seqno,
      base::BindOnce(&OnIsClipboardOwnerByContentAnalysis, source, destination,
                     metadata, std::move(clipboard_paste_data),
                     std::move(callback)));
}

void OnIsClipboardOwnerByContentAnalysis(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    bool is_owner) {
  if (is_owner) {
    ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno,
                                                  clipboard_paste_data);
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }

  Profile* profile = Profile::FromBrowserContext(destination.browser_context());

  // Block pastes if the clipboard data was replaced and the copy is still
  // actively undergoing an asynchronous cloud scan.
  if (metadata.seqno == data_controls::GetLastReplacedClipboardData().seqno &&
      data_controls::GetLastReplacedClipboardData().restriction_level ==
          data_controls::CopyRestrictionLevel::kOngoingScan) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (!profile) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }

  bool is_files =
      metadata.format_type == ui::ClipboardFormatType::FilenamesType();
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/428696170): Enable once file upload and drag-and-drop scans
  // land on Android.
  if (is_files || metadata.is_drag_and_drop) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)
  enterprise_connectors::AnalysisConnector connector =
      is_files ? enterprise_connectors::AnalysisConnector::FILE_ATTACHED
               : enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY;
  enterprise_connectors::ContentAnalysisDelegate::Data dialog_data;

  if (!enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          profile, GetUrlFromEndpoint(destination), &dialog_data, connector)) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }

  dialog_data.reason =
      metadata.is_drag_and_drop
          ? enterprise_connectors::ContentAnalysisRequest::DRAG_AND_DROP
          : enterprise_connectors::ContentAnalysisRequest::CLIPBOARD_PASTE;
  dialog_data.clipboard_source =
      data_controls::ChromeClipboardContext::GetClipboardSource(
          source, destination,
          enterprise_connectors::kOnBulkDataEntryScopePref);
  dialog_data.source_content_area_email = source.active_user;
  if (content::RenderFrameHost* rfh = destination.render_frame_host()) {
    dialog_data.initiating_frame_id = rfh->GetGlobalId();
  }

  enterprise_connectors::DeepScanAccessPoint access_point =
      metadata.is_drag_and_drop
          ? enterprise_connectors::DeepScanAccessPoint::DRAG_AND_DROP
          : enterprise_connectors::DeepScanAccessPoint::PASTE;

  if (is_files) {
    dialog_data.paths = std::move(clipboard_paste_data.file_paths);
    HandleFileData(destination.web_contents(), std::move(dialog_data),
                   std::move(callback), access_point);
  } else {
    dialog_data.AddClipboardData(clipboard_paste_data);
    HandleStringData(destination.web_contents(),
                     std::move(clipboard_paste_data), std::move(dialog_data),
                     std::move(callback), access_point);
  }
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
// `data_controls_replacement` is set when a Data Controls rule keeps the copy
// in managed Chrome; it only applies if the scan doesn't restrict the copy
// further.
void OnCopyDeepScanComplete(
    content::ClipboardPasteData clipboard_paste_data,
    std::optional<DataControlsReplacement> data_controls_replacement,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback,
    ui::ClipboardFormatType format_type,
    base::WeakPtr<content::WebContents> web_contents,
    const enterprise_connectors::ContentAnalysisDelegate::Data& delegate_data,
    enterprise_connectors::ContentAnalysisDelegate::Result& result) {
  bool text_blocked = !result.text_results.empty() && !result.text_results[0];
  bool image_blocked = (!clipboard_paste_data.png.empty() ||
                        !clipboard_paste_data.bitmap.empty() ||
                        !clipboard_paste_data.svg.empty()) &&
                       !result.image_result;

  if (text_blocked || image_blocked) {
    // In copy case, this could be a KeptInManagedChrome result, so we need to
    // check the result type to determine the enforcement level.
    auto* observer =
        data_controls::LastReplacedClipboardDataObserver::GetInstance();
    observer->AddDataToNextSeqno(
        std::move(clipboard_paste_data),
        result.is_kept_in_managed_chrome
            ? KeptInManagedChromeLevel(delegate_data.settings.per_profile)
            : data_controls::CopyRestrictionLevel::kBlocked);
    // Each format of a copy (e.g. its text and its HTML) is scanned by its own
    // delegate and every verdict rewrites the text put on the OS clipboard, so
    // the message has to follow the most restrictive level staged for this
    // copy so far rather than this format's own verdict. Otherwise a
    // kept-in-managed-Chrome verdict arriving after a block would leave the
    // "kept" message next to a blocked restriction level.
    // TODO(crbug.com/575553037) Address the following gaps
    // Toasts still follow the last verdict: in the blocked-then-kept order,
    // the kept verdict shows `"Your organization monitors copying"` over the
    // `"blocked"` toast and an allowed format still reaches the OS clipboard:
    // if the bitmap is allowed and the markup is blocked, the image ends up
    // next to the "blocked" message.
    bool blocked = observer->pending_restriction_level() ==
                   data_controls::CopyRestrictionLevel::kBlocked;
    std::move(callback).Run(
        format_type, content::ClipboardPasteData(),
        l10n_util::GetStringUTF16(
            blocked
                ? IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE
                : IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));
    return;
  }
  // The scan allows the copy, which leaves any Data Controls decision to keep
  // the data in managed Chrome in force.
  CompleteAllowedCopy(format_type, clipboard_paste_data,
                      std::move(data_controls_replacement),
                      std::move(callback));
}

// Returns whether copies from `url` are scanned, filling `data` if so.
bool IsCopyContentAnalysisEnabled(
    Profile* profile,
    const GURL& url,
    enterprise_connectors::ContentAnalysisDelegate::Data* data) {
  return base::FeatureList::IsEnabled(
             enterprise_connectors::kContentAnalysisClipboardCopy) &&
         enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
             profile, url, data,
             enterprise_connectors::AnalysisConnector::DATA_COPIED);
}

// Scans the copy if a content analysis policy applies to it, otherwise lets it
// through. `data_controls_replacement` is set when a Data Controls rule already
// decided to keep the copy in managed Chrome; it is applied whenever the copy
// is let through, scanned or not.
void CopyIfAllowedByContentAnalysis(
    content::WebContents* web_contents,
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    std::optional<DataControlsReplacement> data_controls_replacement,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  // Only a service worker copy legitimately has no tab.
  CHECK(web_contents || source.is_service_worker(), base::NotFatalUntil::M161);
  Profile* profile = Profile::FromBrowserContext(source.browser_context());
  if (!profile) {
    CompleteAllowedCopy(metadata.format_type, data,
                        std::move(data_controls_replacement),
                        std::move(callback));
    return;
  }

  enterprise_connectors::ContentAnalysisDelegate::Data delegate_data;
  if (!IsCopyContentAnalysisEnabled(profile, GetUrlFromEndpoint(source),
                                    &delegate_data)) {
    CompleteAllowedCopy(metadata.format_type, data,
                        std::move(data_controls_replacement),
                        std::move(callback));
    return;
  }

  if (!web_contents) {
    // ContentAnalysisDelegate needs a tab both to scan and to surface a block
    // or warning verdict, so a service worker copy can't be scanned. When the
    // policy gates the copy on the verdict, fail closed rather than let
    // unscanned data through. An audit-only policy never gates the copy, so
    // let it proceed.
    if (delegate_data.settings.block_until_verdict ==
        enterprise_connectors::BlockUntilVerdict::kBlock) {
      std::move(callback).Run(metadata.format_type,
                              content::ClipboardPasteData(),
                              /*replacement_data=*/std::nullopt);
    } else {
      CompleteAllowedCopy(metadata.format_type, data,
                          std::move(data_controls_replacement),
                          std::move(callback));
    }
    return;
  }

  delegate_data.reason =
      enterprise_connectors::ContentAnalysisRequest::CLIPBOARD_COPY;

  delegate_data.clipboard_source =
      data_controls::ChromeClipboardContext::GetClipboardSource(
          source, enterprise_connectors::kOnBulkDataEntryScopePref);
  delegate_data.source_content_area_email =
      enterprise_connectors::ContentAreaUserProvider::GetUser(source);
  delegate_data.AddClipboardData(data);
  if (content::RenderFrameHost* rfh = source.render_frame_host()) {
    delegate_data.initiating_frame_id = rfh->GetGlobalId();
  }

  // Only a scan that holds the copy back needs a placeholder on the OS
  // clipboard and the copied data tracked as being scanned. An audit-only
  // scan lets the copy through before this function returns.
  if (delegate_data.settings.block_until_verdict ==
      enterprise_connectors::BlockUntilVerdict::kBlock) {
    data_controls::LastReplacedClipboardDataObserver::GetInstance()
        ->AddDataToNextSeqno(data,
                             data_controls::CopyRestrictionLevel::kOngoingScan);
    ui::ScopedClipboardWriter scw(
        ui::ClipboardBuffer::kCopyPaste,
        std::make_unique<ui::DataTransferEndpoint>(GetUrlFromEndpoint(source)));
    scw.WriteText(l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_SCANNING_MESSAGE));
  }

  enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
      web_contents, std::move(delegate_data),
      base::BindOnce(&OnCopyDeepScanComplete, data,
                     std::move(data_controls_replacement), std::move(callback),
                     metadata.format_type, web_contents->GetWeakPtr()),
      enterprise_connectors::DeepScanAccessPoint::COPY);
}

#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

data_controls::DataControlsDialogFactory* GetDialogFactory() {
#if BUILDFLAG(IS_ANDROID)
  return data_controls::AndroidDataControlsDialogFactory::GetInstance();
#else
  return data_controls::DesktopDataControlsDialogFactory::GetInstance();
#endif
}

void MaybeReportDataControlsPasteFromGemini(
    content::RenderFrameHost* destination,
    const data_controls::Verdict& verdict,
    int64_t content_size,
    bool bypassed = false) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  auto* router =
      enterprise_connectors::ReportingEventRouterFactory::GetForBrowserContext(
          destination->GetBrowserContext());

  // `router` can be null for incognito browser contexts, so since there's no
  // reporting in that case we just return early.
  if (!router) {
    return;
  }

  std::string email;
  if (auto* profile =
          Profile::FromBrowserContext(destination->GetBrowserContext())) {
    email = enterprise_connectors::ContentAreaUserProvider::GetUser(
        profile, content::WebContents::FromRenderFrameHost(destination),
        GetUrlFromRenderFrameHost(destination));
  }

  router->ReportPasteFromGemini(GetUrlFromRenderFrameHost(destination), email,
                                verdict, content_size, bypassed);
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}

void MaybeReportDataControlsPaste(const FullPasteSource& source,
                                  const content::ClipboardEndpoint& destination,
                                  const ui::ClipboardMetadata& metadata,
                                  const data_controls::Verdict& verdict,
                                  bool bypassed = false) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  auto* router =
      enterprise_connectors::ReportingEventRouterFactory::GetForBrowserContext(
          destination.browser_context());

  // `router` can be null for incognito browser contexts, so since there's no
  // reporting in that case we just return early.
  if (!router) {
    return;
  }

  data_controls::ChromeClipboardContext context(source, destination, metadata);

  if (bypassed) {
    router->ReportPasteWarningBypassed(context, verdict);
  } else {
    router->ReportPaste(context, verdict);
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}

void MaybeReportDataControlsCopy(const content::ClipboardEndpoint& source,
                                 const ui::ClipboardMetadata& metadata,
                                 const data_controls::Verdict& verdict,
                                 bool bypassed = false) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  auto* router =
      enterprise_connectors::ReportingEventRouterFactory::GetForBrowserContext(
          source.browser_context());

  // `router` can be null for incognito browser contexts, so since there's no
  // reporting in that case we just return early.
  if (!router) {
    return;
  }

  data_controls::ChromeClipboardContext context(source, metadata);

  if (bypassed) {
    router->ReportCopyWarningBypassed(context, verdict);
  } else {
    router->ReportCopy(context, verdict);
  }
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)
}

void ReportDragData(const content::ClipboardEndpoint& source,
                    const content::DropData& drop_data,
                    const data_controls::Verdict& verdict) {
  if (drop_data.text) {
    MaybeReportDataControlsCopy(
        source,
        {.size = drop_data.text->size() * sizeof((*drop_data.text)[0]),
         .format_type = ui::ClipboardFormatType::PlainTextType()},
        verdict);
  }
  if (drop_data.html) {
    MaybeReportDataControlsCopy(
        source,
        {.size = drop_data.html->size() * sizeof((*drop_data.html)[0]),
         .format_type = ui::ClipboardFormatType::HtmlType()},
        verdict);
  }
  if (!drop_data.file_contents.empty()) {
    // Map `file_contents` to PNG if the image is accessible,
    // otherwise report it as a generic custom type.
    auto type = drop_data.file_contents_image_accessible
                    ? ui::ClipboardFormatType::PngType()
                    : ui::ClipboardFormatType::DataTransferCustomType();
    MaybeReportDataControlsCopy(
        source, {.size = drop_data.file_contents.size(), .format_type = type},
        verdict);
  }
  if (!drop_data.url_infos.empty()) {
    size_t size = 0;
    for (const auto& url_info : drop_data.url_infos) {
      size += url_info.url.spec().size();
    }
    MaybeReportDataControlsCopy(
        source,
        {.size = size, .format_type = ui::ClipboardFormatType::UrlType()},
        verdict);
  }
  if (!drop_data.custom_data.empty()) {
    size_t size = 0;
    for (const auto& item : drop_data.custom_data) {
      size += item.first.size() * sizeof(item.first[0]) +
              item.second.size() * sizeof(item.second[0]);
    }
    MaybeReportDataControlsCopy(
        source,
        {.size = size,
         .format_type = ui::ClipboardFormatType::DataTransferCustomType()},
        verdict);
  }
  if (!drop_data.file_system_files.empty()) {
    size_t fs_size = 0;
    for (const auto& fs_file : drop_data.file_system_files) {
      fs_size += fs_file.size;
    }
    MaybeReportDataControlsCopy(
        source,
        {.size = fs_size,
         .format_type = ui::ClipboardFormatType::FilenamesType()},
        verdict);
  }
}

size_t GetDropDataSize(const content::DropData& drop_data) {
  // TODO: b/548437360 Unify the calculation of size for Copying on the cloud,
  // locally, and for drag to ensure consistency across all Data Controls
  // evaluations.
  int64_t size = 0;
  if (drop_data.text) {
    size += drop_data.text->size() * sizeof((*drop_data.text)[0]);
  }
  if (drop_data.html) {
    size += drop_data.html->size() * sizeof((*drop_data.html)[0]);
  }
  size += drop_data.file_contents.size() * sizeof(drop_data.file_contents[0]);

  for (const auto& url_info : drop_data.url_infos) {
    size += url_info.url.spec().size() * sizeof(url_info.url.spec()[0]);
    size += url_info.title.size() * sizeof(url_info.title[0]);
  }
  for (const auto& item : drop_data.custom_data) {
    // Custom data types are controlled by the page and written to the drag
    // data alongside their values, so they count towards the size.
    size += item.first.size() * sizeof(item.first[0]);
    size += item.second.size() * sizeof(item.second[0]);
  }
  for (const auto& fs_file : drop_data.file_system_files) {
    size += std::max<int64_t>(0, fs_file.size);
  }
  return base::saturated_cast<size_t>(size);
}

// Returns true if `replaced_data`, which was replaced in the OS clipboard when
// it was copied from `source_browser_context`, may be restored for a paste
// into `destination_browser_context` made outside of the tab it was copied
// from. Callers must have matched `replaced_data.seqno` to the paste's sequence
// number, and `source_browser_context` must still be alive so that the policy
// that replaced the data is known to still apply.
bool CanRestoreReplacedClipboardData(
    const data_controls::LastReplacedClipboardData& replaced_data,
    content::BrowserContext* source_browser_context,
    content::BrowserContext* destination_browser_context) {
  CHECK(source_browser_context);
  switch (replaced_data.restriction_level) {
    case data_controls::CopyRestrictionLevel::kNone:
    case data_controls::CopyRestrictionLevel::kKeptInManagedBrowser:
      return true;
    case data_controls::CopyRestrictionLevel::kOngoingScan:
    case data_controls::CopyRestrictionLevel::kBlocked:
      return false;
    case data_controls::CopyRestrictionLevel::kKeptInManagedProfile:
      // Data kept in managed Chrome by a profile-level policy stays in the
      // profile it was copied from, as other profiles (including that
      // profile's off-the-record ones) are outside of the managed boundary.
      return source_browser_context == destination_browser_context;
  }
}

// Replaces `clipboard_paste_data` with the original clipboard data if it was
// replaced by a warning message. Returns true if the paste should proceed to
// content analysis, or false if content analysis should be skipped and the
// callback run immediately with the current data.
bool ReplaceClipboardDataIfRequired(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData& clipboard_paste_data) {
  // If the data currently being pasted was replaced when it was initially
  // copied from Chrome, replace it back since it hasn't triggered a Data
  // Controls rule when pasting (or the warning rule was bypassed). Only do this
  // if `source` has a known browser context to ensure we're not letting through
  // data that was replaced by policies that are no longer applicable due to the
  // profile being closed.
  const data_controls::LastReplacedClipboardData& replaced_data =
      data_controls::GetLastReplacedClipboardData();
  if (metadata.seqno != replaced_data.seqno) {
    return true;
  }
  // A blocked copy's placeholder should always be pasted as-is without
  // restoring the original data or running paste content analysis, even if
  // the source tab has since been closed.
  if (replaced_data.restriction_level ==
      data_controls::CopyRestrictionLevel::kBlocked) {
    return false;
  }
  if (!source.browser_context) {
    return true;
  }
  if (!CanRestoreReplacedClipboardData(replaced_data,
                                       source.browser_context.get(),
                                       destination.browser_context())) {
    return false;
  }

  clipboard_paste_data = replaced_data.clipboard_paste_data;
  return true;
}

void OnDataControlsPasteWarning(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    data_controls::Verdict verdict,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    bool bypassed) {
  if (!bypassed || SkipDataControlOrContentAnalysisChecks(destination)) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (bypassed && verdict.level() == data_controls::Rule::Level::kWarn) {
    MaybeReportDataControlsPaste(source, destination, metadata, verdict,
                                 /*bypassed=*/true);
  }

  if (!ReplaceClipboardDataIfRequired(source, destination, metadata,
                                      clipboard_paste_data)) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  PasteIfAllowedByContentAnalysis(
      destination.web_contents(), source, destination, metadata,
      std::move(clipboard_paste_data), std::move(callback));
#else
  std::move(callback).Run(std::move(clipboard_paste_data));
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

data_controls::Verdict GetPasteVerdict(
    const BasicPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata) {
  auto verdict = data_controls::ChromeRulesServiceFactory::GetInstance()
                     ->GetForBrowserContext(destination.browser_context())
                     ->GetPasteVerdict(source, destination, metadata);
  if (source.browser_context &&
      source.browser_context.get() != destination.browser_context()) {
    verdict = data_controls::Verdict::MergePasteVerdicts(
        data_controls::ChromeRulesServiceFactory::GetInstance()
            ->GetForBrowserContext(source.browser_context.get())
            ->GetPasteVerdict(source, destination, metadata),
        std::move(verdict));
  }
  return verdict;
}

data_controls::Verdict GetPasteVerdict(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata) {
  return GetPasteVerdict(CacheBasicPasteSource(source), destination, metadata);
}

void PasteIfAllowedByDataControls(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback) {
  CHECK(destination.web_contents(), base::NotFatalUntil::M161);

  auto verdict = GetPasteVerdict(source, destination, metadata);
  auto* factory = GetDialogFactory();
  switch (verdict.level()) {
    case data_controls::Rule::Level::kBlock:
      MaybeReportDataControlsPaste(source, destination, metadata, verdict);
      if (factory) {
        factory->ShowDialogIfNeeded(
            destination.web_contents(),
            data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
      }
      std::move(callback).Run(std::nullopt);
      return;
    case data_controls::Rule::Level::kWarn:
      MaybeReportDataControlsPaste(source, destination, metadata, verdict);
      if (factory) {
        factory->ShowDialogIfNeeded(
            destination.web_contents(),
            data_controls::DataControlsDialog::Type::kClipboardPasteWarn,
            base::BindOnce(&OnDataControlsPasteWarning, source, destination,
                           metadata, std::move(verdict),
                           std::move(clipboard_paste_data),
                           std::move(callback)));
      } else {
        std::move(callback).Run(std::nullopt);
      }
      return;
    case data_controls::Rule::Level::kReport:
      MaybeReportDataControlsPaste(source, destination, metadata, verdict);
      break;
    case data_controls::Rule::Level::kAllow:
    case data_controls::Rule::Level::kNotSet:
      break;
  }

  if (!ReplaceClipboardDataIfRequired(source, destination, metadata,
                                      clipboard_paste_data)) {
    std::move(callback).Run(std::move(clipboard_paste_data));
    return;
  }
#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  PasteIfAllowedByContentAnalysis(
      destination.web_contents(), source, destination, metadata,
      std::move(clipboard_paste_data), std::move(callback));
#else
  std::move(callback).Run(std::move(clipboard_paste_data));
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
void OnDlpRulesCheckDone(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback,
    bool allowed) {
  // If DLP rules blocked the action or if there are no further policy checks
  // required, return null to indicate the pasting is blocked or no longer
  // applicable.
  if (!allowed || SkipDataControlOrContentAnalysisChecks(destination)) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  PasteIfAllowedByDataControls(source, destination, metadata,
                               std::move(clipboard_paste_data),
                               std::move(callback));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Returns the replacement a Data Controls rule makes for a copy from `source`
// to the OS clipboard, if any.
std::optional<DataControlsReplacement> GetCopyToOSClipboardReplacement(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata) {
  auto verdict = data_controls::ChromeRulesServiceFactory::GetInstance()
                     ->GetForBrowserContext(source.browser_context())
                     ->GetCopyToOSClipboardVerdict(GetUrlFromEndpoint(source),
                                                   metadata.size);
  if (verdict.level() != data_controls::Rule::Level::kBlock) {
    return std::nullopt;
  }

  // The triggered rules carry the scope of the DataControlsRules policy they
  // come from.
  bool profile_level_policy = std::ranges::any_of(
      verdict.triggered_rules(),
      [](const auto& rule) { return !rule.first.machine_scope; });
  return DataControlsReplacement{
      .message = l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE),
      .restriction_level = KeptInManagedChromeLevel(profile_level_policy),
  };
}

void IsCopyToOSClipboardRestricted(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
    return;
  }

  std::optional<DataControlsReplacement> data_controls_replacement =
      GetCopyToOSClipboardReplacement(source, metadata);

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
  // A Data Controls rule keeping the data in managed Chrome doesn't exempt the
  // copy from content analysis: the scan can still block it outright, which is
  // more restrictive than the replacement, and audit-only policies still have
  // to report it. The replacement is applied if the scan lets the copy through.
  // `source.web_contents()` is null for a service worker copy, which
  // CopyIfAllowedByContentAnalysis() handles.
  CopyIfAllowedByContentAnalysis(source.web_contents(), source, metadata, data,
                                 std::move(data_controls_replacement),
                                 std::move(callback));
#else
  CompleteAllowedCopy(metadata.format_type, data,
                      std::move(data_controls_replacement),
                      std::move(callback));
#endif
}

void OnDataControlsCopyWarning(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    data_controls::Verdict verdict,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback,
    bool bypassed) {
  // Without its source, e.g. a subframe removed while the warning was shown,
  // the copy can't be checked further, so it's refused even if bypassed.
  if (bypassed && !SkipDataControlOrContentAnalysisChecks(source)) {
    MaybeReportDataControlsCopy(source, metadata, verdict, /*bypassed=*/true);
    IsCopyToOSClipboardRestricted(source, metadata, data, std::move(callback));
    return;
  }

  // Once a pending write has been initiated, something must be written to the
  // clipboard to avoid being stuck in a pending write state, which would
  // prevent future writes to the clipboard. Since copying was not allowed,
  // the callback should be run with empty data instead.
  std::move(callback).Run(metadata.format_type, content::ClipboardPasteData(),
                          /*replacement_data=*/std::nullopt);
}

void IsCopyRestrictedByDialog(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback,
    data_controls::DataControlsDialog::Type block_dialog_type,
    data_controls::DataControlsDialog::Type warn_dialog_type) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
    return;
  }

  auto source_only_verdict =
      data_controls::ChromeRulesServiceFactory::GetInstance()
          ->GetForBrowserContext(source.browser_context())
          ->GetCopyRestrictedBySourceVerdict(GetUrlFromEndpoint(source));

  auto* factory = GetDialogFactory();
  if (source_only_verdict.level() == data_controls::Rule::Level::kBlock) {
    MaybeReportDataControlsCopy(source, metadata, source_only_verdict);
    if (factory && source.web_contents()) {
      factory->ShowDialogIfNeeded(source.web_contents(), block_dialog_type);
    }
    std::move(callback).Run(metadata.format_type, content::ClipboardPasteData(),
                            /*replacement_data=*/std::nullopt);
    return;
  }

  // The "warn" level of copying to the OS clipboard is to show a warning
  // dialog, not to do a string replacement.
  auto os_clipboard_verdict =
      data_controls::ChromeRulesServiceFactory::GetInstance()
          ->GetForBrowserContext(source.browser_context())
          ->GetCopyToOSClipboardVerdict(GetUrlFromEndpoint(source),
                                        metadata.size);

  if (source_only_verdict.level() == data_controls::Rule::Level::kWarn ||
      os_clipboard_verdict.level() == data_controls::Rule::Level::kWarn) {
    auto verdict = data_controls::Verdict::MergeCopyWarningVerdicts(
        std::move(source_only_verdict), std::move(os_clipboard_verdict));
    MaybeReportDataControlsCopy(source, metadata, verdict);
    if (factory && source.web_contents()) {
      factory->ShowDialogIfNeeded(
          source.web_contents(), warn_dialog_type,
          base::BindOnce(&OnDataControlsCopyWarning, source, metadata, data,
                         std::move(verdict), std::move(callback)));
    } else {
      // Without a tab there is nothing to host the warning dialog, so the
      // copy is refused rather than offering a bypass nobody can accept.
      // DesktopDataControlsDialog does the same for a non-tab WebContents.
      std::move(callback).Run(metadata.format_type,
                              content::ClipboardPasteData(),
                              /*replacement_data=*/std::nullopt);
    }
    return;
  }

  if (source_only_verdict.level() == data_controls::Rule::Level::kReport) {
    MaybeReportDataControlsCopy(source, metadata, source_only_verdict);
  }

  IsCopyToOSClipboardRestricted(source, metadata, data, std::move(callback));
}

content::ClipboardEndpoint MakeClipboardEndpoint(
    ui::DataTransferEndpoint dte,
    content::RenderFrameHost* rfh) {
  return content::ClipboardEndpoint::ForFrame(
      dte,
      base::BindRepeating(
          [](content::GlobalRenderFrameHostId rfh_id)
              -> content::BrowserContext* {
            auto* rfh = content::RenderFrameHost::FromID(rfh_id);
            if (!rfh) {
              return nullptr;
            }
            return rfh->GetBrowserContext();
          },
          rfh->GetGlobalId()),
      *rfh);
}

content::ClipboardEndpoint MakeClipboardEndpoint(
    content::RenderFrameHost& rfh) {
  ui::DataTransferEndpoint dte(
      GetUrlFromRenderFrameHost(&rfh),
      {.off_the_record = rfh.GetBrowserContext()->IsOffTheRecord()});
  return MakeClipboardEndpoint(std::move(dte), &rfh);
}

std::optional<content::ClipboardEndpoint> GetValidURLEndpoint(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return std::nullopt;
  }

  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  auto url = GetUrlFromRenderFrameHost(rfh);
  if (!url.is_valid()) {
    return std::nullopt;
  }

  ui::DataTransferEndpoint dte(
      url, {.off_the_record = rfh->GetBrowserContext()->IsOffTheRecord()});

  content::ClipboardEndpoint endpoint = MakeClipboardEndpoint(dte, rfh);

  if (SkipDataControlOrContentAnalysisChecks(endpoint)) {
    return std::nullopt;
  }

  return endpoint;
}

// The endpoint of the page shown in a `WebContents`, and the Data Controls
// verdict for copying from that page to the OS clipboard.
struct PageCopyToOSClipboardResult {
  content::ClipboardEndpoint source;
  data_controls::Verdict verdict;
};

// Returns the verdict for copying `content_size` bytes (`std::nullopt` if
// unknown) from the primary main frame of `web_contents` to the OS clipboard.
// Returns `std::nullopt` if that frame has no valid URL or Data Controls
// checks don't apply to it.
std::optional<PageCopyToOSClipboardResult> GetPageCopyToOSClipboardVerdict(
    content::WebContents* web_contents,
    std::optional<size_t> content_size) {
  std::optional<content::ClipboardEndpoint> source =
      GetValidURLEndpoint(web_contents);
  if (!source) {
    return std::nullopt;
  }

  data_controls::Verdict verdict =
      data_controls::ChromeRulesServiceFactory::GetInstance()
          ->GetForBrowserContext(source->browser_context())
          ->GetCopyToOSClipboardVerdict(GetUrlFromEndpoint(*source),
                                        content_size);
  return PageCopyToOSClipboardResult{.source = std::move(*source),
                                     .verdict = std::move(verdict)};
}

void PasteFromGeminiIfAllowedByContentAnalysis(
    content::RenderFrameHost* destination,
    std::string data,
    base::OnceCallback<void(bool)> callback) {
#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
  if (base::FeatureList::IsEnabled(
          enterprise_connectors::kGlicBulkDataEntrySupport)) {
    Profile* profile =
        Profile::FromBrowserContext(destination->GetBrowserContext());
    enterprise_connectors::ContentAnalysisDelegate::Data dialog_data;
    // TODO(crbug.com/473047343): Add support when glic is targeting an element
    // inside a cross-origin iframe.
    if (profile &&
        enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
            profile, GetUrlFromRenderFrameHost(destination), &dialog_data,
            enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY)) {
      dialog_data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(),
                                    std::move(data));
      dialog_data.reason =
          enterprise_connectors::ContentAnalysisRequest::CLIPBOARD_PASTE;
      dialog_data.initiating_frame_id = destination->GetGlobalId();
      dialog_data.clipboard_source.set_context(
          enterprise_connectors::ContentMetaData::CopiedTextSource::
              GEMINI_IN_CHROME);

      enterprise_connectors::ContentAnalysisDelegate::CreateForWebContents(
          content::WebContents::FromRenderFrameHost(destination),
          std::move(dialog_data),
          base::BindOnce(
              [](base::OnceCallback<void(bool)> cb,
                 const enterprise_connectors::ContentAnalysisDelegate::Data&,
                 enterprise_connectors::ContentAnalysisDelegate::Result&
                     result) {
                // TODO(crbug.com/473047343): Not exposed currently, but we
                // would want to return `kWarned` verdicts at some point.
                bool allowed =
                    result.text_results.empty() || result.text_results[0];
                std::move(cb).Run(allowed);
              },
              std::move(callback)),
          enterprise_connectors::DeepScanAccessPoint::ACTOR);
      return;
    }
  }
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

  std::move(callback).Run(true);
}

}  // namespace

void PasteIfAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback) {
  PasteIfAllowedByPolicy(CacheFullPasteSource(source), destination, metadata,
                         std::move(clipboard_paste_data), std::move(callback));
}

void PasteIfAllowedByPolicy(
    const FullPasteSource& source,
    const content::ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    content::ClipboardPasteData clipboard_paste_data,
    content::ContentBrowserClient::IsClipboardPasteAllowedCallback callback) {
#if BUILDFLAG(IS_ANDROID)
  if (SkipDataControlOrContentAnalysisChecks(destination)) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  // Call PasteIfAllowedByDataControls directly as
  // DataTransferPolicyController::PasteIfAllowed contains logic that isn't
  // relevant to Android.
  PasteIfAllowedByDataControls(source, destination, metadata,
                               std::move(clipboard_paste_data),
                               std::move(callback));
#else
  if (ui::DataTransferPolicyController::HasInstance()) {
    std::variant<size_t, std::vector<base::FilePath>> pasted_content;
    if (clipboard_paste_data.file_paths.empty()) {
      CHECK(metadata.size.has_value(), base::NotFatalUntil::M161);
      pasted_content = *metadata.size;
    } else {
      pasted_content = clipboard_paste_data.file_paths;
    }

    std::optional<ui::DataTransferEndpoint> destination_endpoint;
    if (destination.browser_context() &&
        !destination.browser_context()->IsOffTheRecord()) {
      destination_endpoint = destination.data_transfer_endpoint();
    }

    ui::DataTransferPolicyController::Get()->PasteIfAllowed(
        source.data_transfer_endpoint, destination_endpoint,
        std::move(pasted_content),
        destination.web_contents()
            ? destination.web_contents()->GetPrimaryMainFrame()
            : nullptr,
        base::BindOnce(&OnDlpRulesCheckDone, source, destination, metadata,
                       std::move(clipboard_paste_data), std::move(callback)));
    return;
  }

  OnDlpRulesCheckDone(source, destination, metadata,
                      std::move(clipboard_paste_data), std::move(callback),
                      /*allowed=*/true);
#endif  // BUILDFLAG(IS_ANDROID)
}

bool IsPastePolicyCheckRequired(const content::ClipboardEndpoint& source,
                                const content::ClipboardEndpoint& destination,
                                const ui::ClipboardMetadata& metadata) {
  return IsPastePolicyCheckRequired(CacheBasicPasteSource(source), destination,
                                    metadata);
}

bool IsPastePolicyCheckRequired(const BasicPasteSource& source,
                                const content::ClipboardEndpoint& destination,
                                const ui::ClipboardMetadata& metadata) {
#if !BUILDFLAG(IS_ANDROID)
  if (ui::DataTransferPolicyController::HasInstance()) {
    return true;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  if (GetPasteVerdict(source, destination, metadata).level() !=
      data_controls::Rule::Level::kNotSet) {
    return true;
  }

  if (source.browser_context &&
      metadata.seqno == data_controls::GetLastReplacedClipboardData().seqno) {
    return true;
  }

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  Profile* profile = Profile::FromBrowserContext(destination.browser_context());
  if (profile) {
    bool is_files =
        metadata.format_type == ui::ClipboardFormatType::FilenamesType();
#if BUILDFLAG(IS_ANDROID)
    // TODO(crbug.com/428696170): Enable once file upload and drag-and-drop
    // scans land on Android.
    if (is_files || metadata.is_drag_and_drop) {
      return false;
    }
#endif  // BUILDFLAG(IS_ANDROID)
    enterprise_connectors::AnalysisConnector connector =
        is_files ? enterprise_connectors::AnalysisConnector::FILE_ATTACHED
                 : enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY;
    enterprise_connectors::ContentAnalysisDelegate::Data dialog_data;
    if (enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
            profile, GetUrlFromEndpoint(destination), &dialog_data,
            connector)) {
      return true;
    }
  }
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

  return false;
}

void IsClipboardCopyAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
    return;
  }

  CHECK(source.web_contents() || source.is_service_worker(),
        base::NotFatalUntil::M161);
  CHECK(source.browser_context(), base::NotFatalUntil::M161);

#if !BUILDFLAG(IS_ANDROID)
  // IsUrlAllowedToCopy checks a deprecated CopyPreventionSettings that isn't
  // applicable on Android.
  std::u16string replacement_data;
  ClipboardRestrictionService* service =
      ClipboardRestrictionServiceFactory::GetInstance()->GetForBrowserContext(
          source.browser_context());
  if (!service->IsUrlAllowedToCopy(GetUrlFromEndpoint(source),
                                   metadata.size.value_or(0),
                                   &replacement_data)) {
    std::move(callback).Run(metadata.format_type, data,
                            std::move(replacement_data));
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  IsCopyRestrictedByDialog(
      source, metadata, data, std::move(callback),
      data_controls::DataControlsDialog::Type::kClipboardCopyBlock,
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);
}

bool IsCopyPolicyCheckRequired(const content::ClipboardEndpoint& source,
                               const ui::ClipboardMetadata& metadata) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    return false;
  }
#if !BUILDFLAG(IS_ANDROID)
  // IsUrlAllowedToCopy checks a deprecated CopyPreventionSettings that isn't
  // applicable on Android.
  std::u16string replacement_data;
  ClipboardRestrictionService* service =
      ClipboardRestrictionServiceFactory::GetInstance()->GetForBrowserContext(
          source.browser_context());
  if (!service->IsUrlAllowedToCopy(GetUrlFromEndpoint(source),
                                   metadata.size.value_or(0),
                                   &replacement_data)) {
    return true;
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return data_controls::ChromeRulesServiceFactory::GetInstance()
                 ->GetForBrowserContext(source.browser_context())
                 ->GetCopyRestrictedBySourceVerdict(GetUrlFromEndpoint(source))
                 .level() != data_controls::Rule::Level::kNotSet ||
         data_controls::ChromeRulesServiceFactory::GetInstance()
                 ->GetForBrowserContext(source.browser_context())
                 ->GetCopyToOSClipboardVerdict(GetUrlFromEndpoint(source),
                                               metadata.size)
                 .level() != data_controls::Rule::Level::kNotSet;
}

#if BUILDFLAG(IS_ANDROID)
void IsClipboardShareAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
    return;
  }

  CHECK(source.web_contents() || source.is_service_worker(),
        base::NotFatalUntil::M161);
  CHECK(source.browser_context(), base::NotFatalUntil::M161);

  IsCopyRestrictedByDialog(
      source, metadata, data, std::move(callback),
      data_controls::DataControlsDialog::Type::kClipboardShareBlock,
      data_controls::DataControlsDialog::Type::kClipboardShareWarn);
}

void IsClipboardGenericCopyActionAllowedByPolicy(
    const content::ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const content::ClipboardPasteData& data,
    content::ContentBrowserClient::IsClipboardCopyAllowedCallback callback) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    std::move(callback).Run(metadata.format_type, data, std::nullopt);
    return;
  }

  CHECK(source.web_contents() || source.is_service_worker(),
        base::NotFatalUntil::M161);
  CHECK(source.browser_context(), base::NotFatalUntil::M161);

  IsCopyRestrictedByDialog(
      source, metadata, data, std::move(callback),
      data_controls::DataControlsDialog::Type::kClipboardActionBlock,
      data_controls::DataControlsDialog::Type::kClipboardActionWarn);
}
#endif  // BUILDFLAG(IS_ANDROID)

void ReplaceSameTabClipboardDataIfRequiredByPolicy(
    ui::ClipboardSequenceNumberToken seqno,
    content::ClipboardPasteData& data) {
  if (seqno == data_controls::GetLastReplacedClipboardData().seqno) {
    data = data_controls::GetLastReplacedClipboardData().clipboard_paste_data;
  }
}

bool CanPopulateFindBarFromSelection(content::WebContents* web_contents) {
  std::optional<PageCopyToOSClipboardResult> copy_result =
      GetPageCopyToOSClipboardVerdict(web_contents,
                                      /*content_size=*/std::nullopt);
  return copy_result &&
         copy_result->verdict.level() != data_controls::Rule::Level::kBlock;
}

bool PrepopulateFindBarTextAllowed(
    const content::ClipboardEndpoint& source,
    const content::ClipboardEndpoint& destination) {
  if (!destination.browser_context()) {
    return false;
  }

  auto verdict = GetPasteVerdict(source, destination, /*metadata=*/{});
  return verdict.level() != data_controls::Rule::Level::kBlock &&
         verdict.level() != data_controls::Rule::Level::kWarn;
}

bool IsDragAllowedByPolicy(const content::ClipboardEndpoint& source,
                           const content::DropData& drop_data) {
  if (SkipDataControlOrContentAnalysisChecks(source)) {
    return true;
  }

  // ElapsedTimer is used here to measure the synchronous delay added to the
  // drag operation by the Data Controls policy check.
  base::ElapsedTimer timer;

  auto verdict = data_controls::ChromeRulesServiceFactory::GetInstance()
                     ->GetForBrowserContext(source.browser_context())
                     ->GetCopyToOSClipboardVerdict(GetUrlFromEndpoint(source),
                                                   GetDropDataSize(drop_data));

  if (verdict.level() == data_controls::Rule::Level::kBlock ||
      verdict.level() == data_controls::Rule::Level::kWarn ||
      verdict.level() == data_controls::Rule::Level::kReport) {
    ReportDragData(source, drop_data, verdict);
  }

  bool blocked = verdict.level() == data_controls::Rule::Level::kBlock ||
                 verdict.level() == data_controls::Rule::Level::kWarn;

  if (blocked) {
    auto* factory = GetDialogFactory();
    if (factory && source.web_contents()) {
      factory->ShowDialogIfNeeded(
          source.web_contents(),
          data_controls::DataControlsDialog::Type::kClipboardDragBlock);
    }
  }

  base::UmaHistogramTimes(
      "Enterprise.DataControls.DragAndDrop.EvaluationLatency", timer.Elapsed());

  DataControlsDragAndDropVerdict histogram_verdict;
  switch (verdict.level()) {
    case data_controls::Rule::Level::kBlock:
      histogram_verdict = DataControlsDragAndDropVerdict::kBlocked;
      break;
    case data_controls::Rule::Level::kWarn:
      histogram_verdict = DataControlsDragAndDropVerdict::kWarned;
      break;
    default:
      histogram_verdict = DataControlsDragAndDropVerdict::kAllowed;
      break;
  }
  base::UmaHistogramEnumeration("Enterprise.DataControls.DragAndDrop.Verdict",
                                histogram_verdict);

  return !blocked;
}

bool ReplaceCopyFromFindBar(std::u16string_view selected_text,
                            content::WebContents* web_contents,
                            std::u16string* replacement) {
  CHECK(replacement);
  CHECK(replacement->empty());

  auto source = GetValidURLEndpoint(web_contents);
  if (!source) {
    return false;
  }

  ui::ClipboardMetadata metadata;
  metadata.size = selected_text.size() * sizeof(selected_text[0]);
  std::optional<DataControlsReplacement> data_controls_replacement =
      GetCopyToOSClipboardReplacement(*source, metadata);
  if (!data_controls_replacement) {
    return false;
  }

  // Before returning, we persist the data that would have been copied so it
  // can be potentially replaced again at paste time.
  content::ClipboardPasteData data;
  data.text = selected_text;
  data_controls::LastReplacedClipboardDataObserver::GetInstance()
      ->AddDataToNextSeqno(data, data_controls_replacement->restriction_level);
  *replacement = std::move(data_controls_replacement->message);
  return true;
}

void OnGetSourceClipboardEndpointForFindBar(
    content::ClipboardEndpoint destination,
    base::OnceCallback<void(std::optional<std::u16string>)> callback,
    content::ClipboardEndpoint source);

void ReplacePasteToFindBar(
    content::WebContents* web_contents,
    base::OnceCallback<void(std::optional<std::u16string>)> callback) {
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  CHECK(clipboard);

  auto destination = GetValidURLEndpoint(web_contents);
  if (!destination) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  clipboard->GetSource(
      ui::ClipboardBuffer::kCopyPaste,
      base::BindOnce(
          [](content::ClipboardEndpoint destination,
             base::OnceCallback<void(std::optional<std::u16string>)> callback,
             std::optional<ui::DataTransferEndpoint> source_dte) {
            content::GetSourceClipboardEndpoint(
                base::OptionalToPtr(source_dte),
                ui::ClipboardBuffer::kCopyPaste,
                base::BindOnce(&OnGetSourceClipboardEndpointForFindBar,
                               std::move(destination), std::move(callback)));
          },
          std::move(*destination), std::move(callback)));
}

void OnGetSourceClipboardEndpointForFindBar(
    content::ClipboardEndpoint destination,
    base::OnceCallback<void(std::optional<std::u16string>)> callback,
    content::ClipboardEndpoint source) {
  // The clipboard is read asynchronously, so the find bar's tab may have been
  // closed or navigated to another document since `destination` was checked.
  // Its policies can no longer be evaluated, so replaced data isn't restored.
  if (SkipDataControlOrContentAnalysisChecks(destination)) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  auto verdict = GetPasteVerdict(source, destination, /*metadata=*/{});

  if (verdict.level() == data_controls::Rule::Level::kBlock) {
    // On a blocked verdict, the find bar is not allowed to get replaced data
    // tracked internally by the browser.
    std::move(callback).Run(std::nullopt);
    return;
  }

  const ui::ClipboardSequenceNumberToken& seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);

  // Text in the find bar can be copied back out without going through the
  // policy checks a page copy gets, so even when it searches the tab the data
  // was copied from, the find bar is held to the restrictions of a paste into
  // another tab: text that is blocked, still being scanned, or kept in a
  // different profile is not restored.
  const data_controls::LastReplacedClipboardData& replaced_data =
      data_controls::GetLastReplacedClipboardData();
  if (source.browser_context() && seqno == replaced_data.seqno &&
      CanRestoreReplacedClipboardData(replaced_data, source.browser_context(),
                                      destination.browser_context())) {
    std::move(callback).Run(replaced_data.clipboard_paste_data.text);
    return;
  }

  std::move(callback).Run(std::nullopt);
}

bool IsSearchWithAllowed(content::WebContents* web_contents) {
  if (!base::FeatureList::IsEnabled(data_controls::kDataControlsSearchWith)) {
    return true;
  }

  std::optional<PageCopyToOSClipboardResult> copy_result =
      GetPageCopyToOSClipboardVerdict(web_contents,
                                      /*content_size=*/std::nullopt);
  return !copy_result ||
         copy_result->verdict.level() != data_controls::Rule::Level::kBlock;
}

void ShouldAllowSearchWith(content::WebContents* web_contents,
                           size_t selection_size,
                           base::OnceClosure on_allowed_callback) {
  if (!base::FeatureList::IsEnabled(data_controls::kDataControlsSearchWith)) {
    std::move(on_allowed_callback).Run();
    return;
  }

  std::optional<PageCopyToOSClipboardResult> copy_result =
      GetPageCopyToOSClipboardVerdict(web_contents, selection_size);
  if (!copy_result) {
    std::move(on_allowed_callback).Run();
    return;
  }
  const content::ClipboardEndpoint& source = copy_result->source;
  data_controls::Verdict verdict = std::move(copy_result->verdict);

  base::UmaHistogramEnumeration("Enterprise.DataControls.SearchWith.Verdict",
                                verdict.level());

  ui::ClipboardMetadata metadata{
      .size = selection_size,
      .format_type = ui::ClipboardFormatType::PlainTextType()};

  switch (verdict.level()) {
    case data_controls::Rule::Level::kReport:
      MaybeReportDataControlsCopy(source, metadata, verdict);
      [[fallthrough]];
    case data_controls::Rule::Level::kNotSet:
    case data_controls::Rule::Level::kAllow:
      std::move(on_allowed_callback).Run();
      break;
    case data_controls::Rule::Level::kWarn: {
      auto* factory = GetDialogFactory();
      if (!factory) {
        LOG(ERROR) << "Failed to retrieve dialog factory";
        std::move(on_allowed_callback).Run();
        break;
      }
      factory->ShowDialogIfNeeded(
          web_contents,
          data_controls::DataControlsDialog::Type::kClipboardActionWarn,
          base::BindOnce(
              [](const content::ClipboardEndpoint& source,
                 const ui::ClipboardMetadata& metadata,
                 data_controls::Verdict verdict,
                 base::OnceClosure on_allowed_callback, bool bypassed) {
                if (bypassed) {
                  MaybeReportDataControlsCopy(source, metadata, verdict,
                                              /*bypassed=*/true);
                  std::move(on_allowed_callback).Run();
                } else {
                  MaybeReportDataControlsCopy(source, metadata, verdict,
                                              /*bypassed=*/false);
                }
              },
              source, metadata, std::move(verdict),
              std::move(on_allowed_callback)));
      break;
    }
    case data_controls::Rule::Level::kBlock:
      LOG(ERROR) << "Block verdict for search with should be unreachable";
      break;
  }
}

bool IsClipboardCopyAllowedByPolicyForUI(content::WebContents* web_contents) {
  auto source = GetValidURLEndpoint(web_contents);
  if (!source || SkipDataControlOrContentAnalysisChecks(*source)) {
    return true;
  }

  auto url = GetUrlFromEndpoint(*source);

#if !BUILDFLAG(IS_ANDROID)
  // IsUrlAllowedToCopy checks a deprecated CopyPreventionSettings that isn't
  // applicable on Android.
  ClipboardRestrictionService* restriction_service =
      ClipboardRestrictionServiceFactory::GetInstance()->GetForBrowserContext(
          source->browser_context());
  if (restriction_service &&
      !restriction_service->IsUrlAllowedToCopy(url, /*data_size_in_bytes=*/0,
                                               nullptr)) {
    return false;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  auto* service = data_controls::ChromeRulesServiceFactory::GetInstance()
                      ->GetForBrowserContext(source->browser_context());

  auto source_only_verdict = service->GetCopyRestrictedBySourceVerdict(url);
  if (source_only_verdict.level() == data_controls::Rule::Level::kBlock ||
      source_only_verdict.level() == data_controls::Rule::Level::kWarn) {
    return false;
  }

  auto os_clipboard_verdict = service->GetCopyToOSClipboardVerdict(url);
  if (os_clipboard_verdict.level() == data_controls::Rule::Level::kBlock ||
      os_clipboard_verdict.level() == data_controls::Rule::Level::kWarn) {
    return false;
  }

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
  // A copy that waits for a content analysis verdict isn't made until then, and
  // the scan shows a toast if the copy is blocked, warned, or an allowed image.
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  if (IsCopyContentAnalysisEnabled(
          Profile::FromBrowserContext(source->browser_context()), url, &data) &&
      data.settings.block_until_verdict ==
          enterprise_connectors::BlockUntilVerdict::kBlock) {
    return false;
  }
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

  return true;
}

void CopyTextToClipboard(content::RenderFrameHost& rfh,
                         const std::u16string& text,
                         base::OnceCallback<void(bool copied)> callback) {
  content::ClipboardEndpoint clipboard_endpoint = MakeClipboardEndpoint(rfh);
  auto dte = std::make_unique<ui::DataTransferEndpoint>(
      *clipboard_endpoint.data_transfer_endpoint());

  content::ClipboardPasteData data;
  data.text = text;
  size_t size = data.text.size() * sizeof(data.text[0]);

  IsClipboardCopyAllowedByPolicy(
      std::move(clipboard_endpoint),
      {
          .size = size,
          .format_type = ui::ClipboardFormatType::PlainTextType(),
      },
      std::move(data),
      base::BindOnce(
          [](std::unique_ptr<ui::DataTransferEndpoint> dte,
             base::OnceCallback<void(bool copied)> callback,
             const ui::ClipboardFormatType& data_type,
             const content::ClipboardPasteData& data,
             std::optional<std::u16string> replacement_data) {
            // A copy blocked by policy comes back empty.
            bool copied = !replacement_data && !data.text.empty();
            // The writer commits when it goes out of scope, so `callback` runs
            // once the text is on the clipboard.
            {
              ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste,
                                            std::move(dte));
              if (replacement_data) {
                scw.WriteText(std::move(*replacement_data));
              } else {
                scw.WriteText(data.text);
              }
            }
            std::move(callback).Run(copied);
          },
          std::move(dte), std::move(callback)));
}

void CopyImageToClipboard(content::RenderFrameHost& rfh,
                          const SkBitmap& bitmap) {
  if (rfh.IsInactiveAndDisallowActivation(
          content::DisallowActivationReasonId::kClipboard)) {
    return;
  }
  if (bitmap.drawsNothing()) {
    return;
  }

  content::ClipboardEndpoint clipboard_endpoint = MakeClipboardEndpoint(rfh);
  auto dte = std::make_unique<ui::DataTransferEndpoint>(
      *clipboard_endpoint.data_transfer_endpoint());

  content::ClipboardPasteData paste_data;
  paste_data.bitmap = bitmap;
  content::GlobalRenderFrameHostId rfh_id = rfh.GetGlobalId();

  IsClipboardCopyAllowedByPolicy(
      std::move(clipboard_endpoint),
      {
          .size = bitmap.computeByteSize(),
          .format_type = ui::ClipboardFormatType::BitmapType(),
      },
      std::move(paste_data),
      base::BindOnce(
          [](content::GlobalRenderFrameHostId rfh_id,
             std::unique_ptr<ui::DataTransferEndpoint> dte,
             const ui::ClipboardFormatType& data_type,
             const content::ClipboardPasteData& data,
             std::optional<std::u16string> replacement_data) {
            content::RenderFrameHost* rfh =
                content::RenderFrameHost::FromID(rfh_id);
            if (!rfh || rfh->IsInactiveAndDisallowActivation(
                            content::DisallowActivationReasonId::kClipboard)) {
              return;
            }
            // When policy blocks the copy without replacement warning text,
            // `IsClipboardCopyAllowedByPolicy` passes an empty
            // `ClipboardPasteData`. Return before creating
            // `ScopedClipboardWriter` to avoid overwriting the clipboard.
            if (!replacement_data && data.bitmap.drawsNothing()) {
              return;
            }
            ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste,
                                          std::move(dte));
            content::AddSourceDataToClipboardWriter(scw, *rfh);

            if (replacement_data) {
              scw.WriteText(std::move(*replacement_data));
            } else {
              scw.WriteImage(data.bitmap);
            }
          },
          rfh_id, std::move(dte)));
}

void PasteFromGeminiIfAllowedByPolicy(content::RenderFrameHost* destination,
                                      std::string data,
                                      base::OnceCallback<void(bool)> callback) {
  CHECK(destination);
  if (base::FeatureList::IsEnabled(data_controls::kDataControlsGlic)) {
    auto* rules_service =
        data_controls::ChromeRulesServiceFactory::GetInstance()
            ->GetForBrowserContext(destination->GetBrowserContext());
    if (rules_service) {
      base::ElapsedTimer timer;
      auto verdict = rules_service->GetPasteFromGeminiInChromeVerdict(
          GetUrlFromRenderFrameHost(destination));
      base::UmaHistogramTimes(
          "Enterprise.DataControls.GlicPaste.EvaluationLatency",
          timer.Elapsed());
      base::UmaHistogramEnumeration("Enterprise.DataControls.GlicPaste.Verdict",
                                    verdict.level());

      auto* factory = GetDialogFactory();
      auto* web_contents =
          content::WebContents::FromRenderFrameHost(destination);

      switch (verdict.level()) {
        case data_controls::Rule::Level::kBlock:
          MaybeReportDataControlsPasteFromGemini(destination, verdict,
                                                 data.size());
          if (factory) {
            // TODO(crbug.com/473047343): Add browsertests to validate surfacing
            // works.
            if (web_contents && web_contents->GetDelegate()) {
              web_contents->GetDelegate()->ActivateContents(web_contents);
            }
            factory->ShowDialogIfNeeded(
                web_contents,
                data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
          }
          std::move(callback).Run(false);
          return;
        case data_controls::Rule::Level::kWarn:
          MaybeReportDataControlsPasteFromGemini(destination, verdict,
                                                 data.size());
          if (factory) {
            // TODO(crbug.com/473047343): Add browsertests to validate surfacing
            // works.
            if (web_contents && web_contents->GetDelegate()) {
              web_contents->GetDelegate()->ActivateContents(web_contents);
            }
            factory->ShowDialogIfNeeded(
                web_contents,
                data_controls::DataControlsDialog::Type::kClipboardPasteWarn,
                base::BindOnce(
                    [](content::GlobalRenderFrameHostId rfh_id,
                       std::string content_text, data_controls::Verdict verdict,
                       base::OnceCallback<void(bool)> cb, bool bypassed) {
                      auto* rfh = content::RenderFrameHost::FromID(rfh_id);
                      if (bypassed && rfh) {
                        MaybeReportDataControlsPasteFromGemini(
                            rfh, verdict, content_text.size(),
                            /*bypassed=*/true);
                        PasteFromGeminiIfAllowedByContentAnalysis(
                            rfh, std::move(content_text), std::move(cb));
                      } else {
                        std::move(cb).Run(false);
                      }
                    },
                    destination->GetGlobalId(), std::move(data),
                    std::move(verdict), std::move(callback)));
          } else {
            std::move(callback).Run(false);
          }
          return;
        case data_controls::Rule::Level::kReport:
          MaybeReportDataControlsPasteFromGemini(destination, verdict,
                                                 data.size());
          break;
        case data_controls::Rule::Level::kAllow:
        case data_controls::Rule::Level::kNotSet:
          break;
      }
    }
  }

  PasteFromGeminiIfAllowedByContentAnalysis(destination, std::move(data),
                                            std::move(callback));
}

GURL GetUrlFromRenderFrameHost(content::RenderFrameHost* rfh) {
  if (!rfh) {
    return GURL();
  }
  auto* main_frame = rfh->GetMainFrame();
  auto url = main_frame->GetLastCommittedURL();
  if (!url.is_valid() || url.IsAboutBlank() || url.IsAboutSrcdoc()) {
    auto origin_url = main_frame->GetLastCommittedOrigin()
                          .GetTupleOrPrecursorTupleIfOpaque()
                          .GetURL();
    if (origin_url.is_valid()) {
      url = std::move(origin_url);
    } else if (!url.is_valid()) {
      url = GURL(url::kAboutBlankURL);
    }
  }
  return GetOriginalUrl(url);
}

std::optional<GURL> MaybeOverrideSourceURLForClipboardAccess(
    content::RenderFrameHost* render_frame_host,
    const GURL& original_url) {
  CHECK(render_frame_host, base::NotFatalUntil::M161);
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  if (printing::PrintPreviewDialogController::IsPrintPreviewURL(original_url)) {
    return GetUrlFromRenderFrameHost(
        printing::PrintPreviewDialogController::GetInstance()
            ->GetInitiator(
                content::WebContents::FromRenderFrameHost(render_frame_host))
            ->GetPrimaryMainFrame());
  }
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)
  return GetUrlFromRenderFrameHost(render_frame_host);
}

}  // namespace enterprise_data_protection
