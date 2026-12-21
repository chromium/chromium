// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_FEATURES_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_FEATURES_H_

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace enterprise_connectors {

// Controls whether the iFrame parent url chain initiated from the active frame
// will be attached to DLP scan requests.
BASE_DECLARE_FEATURE(kEnterpriseIframeDlpRulesSupport);

// Controls whether resumable upload is enabled on consumer scans.
BASE_DECLARE_FEATURE(kEnableResumableUploadOnConsumerScan);

// Controls whether hash of resumable uploads is uploaded in the final call for
// large files.
BASE_DECLARE_FEATURE(kContentHashInFileUploadFinalCall);

// Controls the new upload, download, and print size limit for content analysis.
BASE_DECLARE_FEATURE(kEnableNewUploadSizeLimit);

// Controls the maximum file size for content analysis in MB.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxContentAnalysisFileSizeMB);

// The default maximum number of concurrent active requests. This is used to
// limit the number of requests that are actively being uploaded. This is set to
// default of 30 because it was determined to be a good value through
// experiments. See http://crbug.com/444472089.
inline constexpr int kDefaultMaxParallelActiveRequests = 30;

// Controls whether encrypted file upload is enabled.
BASE_DECLARE_FEATURE(kEnableEncryptedFileUpload);

BASE_DECLARE_FEATURE(kDlpScanPastedImages);

// Controls enabling bulk data entry support in Glic actuation logic.
BASE_DECLARE_FEATURE(kGlicBulkDataEntrySupport);

#if BUILDFLAG(IS_ANDROID)
// Controls whether pasted text is scanned by enterprise content analysis on
// Android when the OnBulkDataEntryEnterpriseConnector policy is set.
BASE_DECLARE_FEATURE(kEnableBulkDataEntryAndroid);

// Controls whether files attached to web pages (file picker, drag-and-drop)
// are scanned by enterprise content analysis on Clank.
BASE_DECLARE_FEATURE(kEnableFileAttachedEnterpriseScanOnClank);

// Controls whether the cancel button is shown on the pending content analysis
// dialog on Android.
BASE_DECLARE_FEATURE(kEnablePendingDialogCancelButtonAndroid);
#endif

// Controls whether cancellation of uploads is enabled for content analysis.
BASE_DECLARE_FEATURE(kEnableCancelUploadOnContentAnalysis);

// Controls whether a user cancelling a content analysis scan immediately stops
// in-progress file opening and hashing, instead of only stopping it when the
// request handler is torn down. The teardown path blocks the UI thread inside
// base::JobHandle::Cancel() until in-progress reads finish; signalling
// cancellation at click time lets those workers unwind on their own so nothing
// has to wait.
BASE_DECLARE_FEATURE(kNonBlockingFileOpeningJobCancel);

// Controls whether the audit-only network request connector policy will be
// applied if set.
BASE_DECLARE_FEATURE(kEnableAuditOnlyNetworkRequestConnector);

// Controls whether copy to clipboard is enabled for content analysis.
BASE_DECLARE_FEATURE(kContentAnalysisClipboardCopy);

// Controls whether enterprise security events carry `Event.initiator`
// identifying the Chrome extension that actuated the reported action (extension
// actor attribution). See crbug.com/554183135.
BASE_DECLARE_FEATURE(kEnterpriseExtensionActorAttribution);

// Controls whether enterprise security events carry `Event.initiator`
// identifying the local OS process tree of an external Chrome DevTools
// Protocol (CDP) automation actor. See crbug.com/575478024.
BASE_DECLARE_FEATURE(kEventReportingCdpAttribution);

// Maximum number of concurrent or recently-detached external CDP actors
// tracked per tab.
BASE_DECLARE_FEATURE_PARAM(int, kCdpAttributionMaxActorsPerTab);

// Command-inactivity TTL retention window for external CDP actors on a tab.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kCdpAttributionActorIdleTtl);

// Maximum number of concurrent pending OS process tree extraction tasks before
// new attachment extractions are shed.
BASE_DECLARE_FEATURE_PARAM(int, kCdpAttributionMaxPendingExtractions);

// Controls whether enterprise security events carry `Event.initiator`
// identifying the in-browser AI agent (Gemini in Chrome) whose task was
// controlling the tab when the reported action happened (in-browser agent
// attribution). See crbug.com/570683671.
BASE_DECLARE_FEATURE(kEnterpriseGlicActorAttribution);

// Controls whether agent critical actions recorded by Critical Action History
// are reported as enterprise security events.
BASE_DECLARE_FEATURE(kEnterpriseCriticalActionReporting);

// Controls UI improvements for admin-defined custom messages shown on
// enterprise warn and block dialogs and pages, such as keeping the buttons
// visible when the message is long and showing the company logo.
BASE_DECLARE_FEATURE(kEnterpriseCustomMessageImprovements);

// Controls whether the active content area account of a Google web page is
// taken from the page's `og-profile-acct` meta tag for content analysis
// requests, Data Controls and their reporting events, instead of being inferred
// from the tab URL and the Gaia cookie jar. When disabled, or when the meta tag
// is missing or invalid, the URL-based heuristic is used.
BASE_DECLARE_FEATURE(kEnterpriseActiveAccountMetaTag);

// Controls whether cloud content scanning uploaders release memory-mapped
// upload files on a blocking worker before invoking completion and verdict
// callbacks. On Windows, callbacks wait for the blocking unmap to finish; on
// other platforms, unmapping runs asynchronously without delaying callbacks.
BASE_DECLARE_FEATURE(kUnmapUploadFileBeforeCompletionCallback);

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_FEATURES_H_
