// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_MODEL_PASTE_CONTENT_ANALYSIS_CONTROLLER_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_MODEL_PASTE_CONTENT_ANALYSIS_CONTROLLER_H_

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>

#import "base/containers/flat_map.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "components/enterprise/common/proto/connectors.pb.h"
#import "components/enterprise/connectors/core/analysis_settings.h"

@protocol EnterpriseCommands;
enum class EnterprisePasteProtectionInvalidatedType;
class GURL;
class ProfileIOS;
@protocol SnackbarCommands;

namespace web {
class WebState;
}

namespace enterprise_connectors {

class PasteboardContentHandlerIOS;
struct PasteboardInfo;
struct RequestHandlerResult;

// TODO(crbug.com/564445791): Add sequence checker to ensure state is only
// updated in main thread.
//
// Orchestrates Bulk Data Entry cloud content analysis for paste actions on a
// single `WebState`. Manages blocking and audit-only pasteboard scans, the
// delayed spinning overlay, warning dialogs, and invalidation when the tab or
// pasteboard changes mid-scan.
class PasteContentAnalysisController {
 public:
  // Callback receiving pasteboard text and image content, or `std::nullopt` if
  // the content size exceeds the processing limit.
  using PasteboardContentCallback =
      base::OnceCallback<void(std::optional<PasteboardInfo>)>;

  // Callback invoked to asynchronously retrieve the pasteboard text and image
  // content.
  using GetPasteboardContentCallback =
      base::RepeatingCallback<void(PasteboardContentCallback)>;

  // Max number of simultaneous non-blocking scan requests.
  static constexpr size_t kMaxAuditPasteEvents = 100;

  // Delay before showing the spinning overlay for paste analysis.
  static constexpr base::TimeDelta kSpinnerOverlayDelay =
      base::Milliseconds(500);

  PasteContentAnalysisController(
      web::WebState* web_state,
      GetPasteboardContentCallback get_pasteboard_content_callback);
  PasteContentAnalysisController(const PasteContentAnalysisController&) =
      delete;
  PasteContentAnalysisController& operator=(
      const PasteContentAnalysisController&) = delete;
  ~PasteContentAnalysisController();

  // Sets the command handler for Enterprise dialogs.
  void SetEnterpriseDialogHandler(id<EnterpriseCommands> handler);

  // Sets the handler used to display paste-blocked snackbar notifications.
  void SetSnackbarHandler(id<SnackbarCommands> snackbar_handler);

  // Returns true if the Bulk Data Entry connector is enabled for either
  // `source_profile` or `destination_profile`.
  static bool IsEnabledForProfiles(ProfileIOS* source_profile,
                                   ProfileIOS* destination_profile);

  // Evaluates whether a paste to `destination_url` is allowed by Bulk Data
  // Entry content analysis. Invokes `callback` with true if the paste may
  // proceed, or false if blocked. Must not be called while
  // `HasActiveBlockingPaste()` is true.
  void PasteIfAllowedByContentAnalysis(
      const GURL& destination_url,
      ProfileIOS* source_profile,
      ProfileIOS* destination_profile,
      ContentMetaData::CopiedTextSource copied_source,
      base::OnceCallback<void(bool)> callback);

  // Returns true if a blocking content analysis paste is currently in progress.
  bool HasActiveBlockingPaste() const;

  // Invalidates the current blocking paste event, if any, dismissing an active
  // warning dialog or spinner, marking an in-flight scan as stale, and
  // recording `reason` once to
  // `Enterprise.IOS.PasteProtection.ScanTriggered.PasteInvalidated` when
  // transitioning an active scan to stale.
  void InvalidateCurrentPaste(EnterprisePasteProtectionInvalidatedType reason);

  // Invalidates any active blocking paste (dismissing warning dialogs or
  // spinners, stopping the spinner timer, and recording `kInvalidTabState` if a
  // scan was active), and clears the reference to the owning `WebState`.
  void OnWebStateDestroyed();

 private:
  // Tracks the state of the current blocking paste analysis for this tab.
  enum class PasteAnalysisState {
    // No ongoing blocking paste analysis.
    kIdle,
    // Waiting for the user to make a decision on the content analysis warning
    // dialog.
    kDisplayingWarningDialog,
    // Reading the pasteboard content or waiting for the scan result from
    // WebProtect.
    kWaitingScanDecision,
    // Displaying the spinner while waiting for the scan decision.
    kDisplayingSpinner,
    // The paste was invalidated (pasteboard changed, tab hidden, navigation, or
    // spinner interrupted) before the scan finished. The current paste will be
    // blocked when the in-flight pasteboard read or scan completes.
    kPasteEventStale,
  };

  // Retrieves the pasteboard content and starts the analysis. For non-blocking
  // scans, dispatches the async pasteboard read before invoking `callback` to
  // allow the paste immediately (unless `kMaxAuditPasteEvents` is reached, in
  // which case the paste is blocked).
  void StartAnalysis(const GURL& destination_url,
                     ProfileIOS* profile,
                     ContentMetaData::CopiedTextSource copied_source,
                     base::OnceCallback<void(bool)> callback);

  // Creates a `PasteboardContentHandlerIOS` configured for `destination_url`.
  std::unique_ptr<PasteboardContentHandlerIOS> CreateContentHandler(
      const GURL& destination_url,
      ProfileIOS* profile,
      std::optional<AnalysisSettings> settings,
      ContentMetaData::CopiedTextSource copied_source,
      PasteboardInfo pasteboard_info,
      base::OnceCallback<void(RequestHandlerResult)> result_callback);

  // Runs blocking pasted content analysis using `PasteboardContentHandlerIOS`.
  void RunBlockingPastedContentAnalysis(
      const GURL& destination_url,
      base::WeakPtr<ProfileIOS> profile,
      std::optional<AnalysisSettings> settings,
      ContentMetaData::CopiedTextSource copied_source,
      base::OnceCallback<void(bool)> callback,
      std::optional<PasteboardInfo> pasteboard_info);

  // Runs non-blocking pasted content analysis and ignores the scan result.
  void RunNonBlockingPastedContentAnalysis(
      const GURL& destination_url,
      base::WeakPtr<ProfileIOS> profile,
      std::optional<AnalysisSettings> settings,
      ContentMetaData::CopiedTextSource copied_source,
      std::optional<PasteboardInfo> pasteboard_info);

  // Handles the result of a blocking content analysis scan.
  void OnBlockingAnalysisResult(base::OnceCallback<void(bool)> callback,
                                RequestHandlerResult result);

  // Handles the user's decision from a content analysis warning dialog.
  void OnWarningDialogDecision(base::OnceCallback<void(bool)> callback,
                               bool bypassed);

  // Cleans up blocking analysis state and invokes `callback` with `allowed`.
  void FinishAnalysis(base::OnceCallback<void(bool)> callback, bool allowed);

  // Releases the handler stored in `audit_paste_events_` at `index`.
  void OnReceiveAuditOnlyPasteResult(size_t index, RequestHandlerResult result);

  // Shows the loading spinner overlay if blocking analysis exceeds
  // `kSpinnerOverlayDelay`.
  void ShowPasteSpinner(const GURL& destination_url);

  // Dismisses the spinner overlay if presented and stops the delay timer.
  void DismissPasteSpinnerIfPresented();

  // Called synchronously when the paste spinner leaves the overlay queue.
  // Clears `cancel_spinner_callback_` and invalidates the paste if the spinner
  // was removed externally.
  void OnPasteSpinnerRemoved();

  // Unowned `WebState` associated with the tab helper that owns `this`.
  // Cleared in `OnWebStateDestroyed()`.
  raw_ptr<web::WebState> web_state_;

  // Callback used to read pasteboard content for scanning.
  GetPasteboardContentCallback get_pasteboard_content_callback_;

  // The enterprise dialog command handler.
  __weak id<EnterpriseCommands> enterprise_dialog_handler_ = nil;

  // The snackbar command handler.
  __weak id<SnackbarCommands> snackbar_handler_ = nil;

  // Handler for the active blocking pasteboard content analysis.
  std::unique_ptr<PasteboardContentHandlerIOS> pasteboard_content_handler_;

  // Timer used to show a spinner if content analysis takes longer than the
  // `kSpinnerOverlayDelay`.
  base::OneShotTimer paste_spinner_timer_;

  // Cancels the currently queued paste spinner overlay request, if any.
  base::OnceClosure cancel_spinner_callback_;

  // Monotonically increasing key for `audit_paste_events_`.
  size_t audit_paste_event_index_ = 0;

  // Active handlers for non-blocking pasteboard scan requests.
  base::flat_map<size_t, std::unique_ptr<PasteboardContentHandlerIOS>>
      audit_paste_events_;

  PasteAnalysisState state_ = PasteAnalysisState::kIdle;

  base::WeakPtrFactory<PasteContentAnalysisController> weak_factory_{this};
};

}  // namespace enterprise_connectors

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_MODEL_PASTE_CONTENT_ANALYSIS_CONTROLLER_H_
