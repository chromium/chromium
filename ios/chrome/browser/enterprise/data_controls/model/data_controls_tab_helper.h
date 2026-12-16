// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_

#import "base/containers/flat_map.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/timer/timer.h"
#import "components/enterprise/common/proto/connectors.pb.h"
#import "components/enterprise/connectors/core/analysis_settings.h"
#import "components/enterprise/data_controls/core/browser/verdict.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager_observer.h"
#import "ios/chrome/browser/enterprise/data_controls/utils/clipboard_utils.h"
#import "ios/chrome/browser/enterprise/enterprise_dialog/model/warning_dialog.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "url/gurl.h"

@protocol SnackbarCommands;

namespace enterprise_connectors {
class PasteboardContentHandlerIOS;
struct PasteboardInfo;
struct RequestHandlerResult;
}

namespace web {
class WebState;
}

namespace data_controls {

class DataControlsPasteboardManager;

// Manages Enterprise Data Control policies for the associated tab. These
// policies determine whether certain user actions, like clipboard operations
// (copying, pasting), are permitted. Such restrictions only apply to managed
// profiles; for all other profiles, these actions are unrestricted.
class DataControlsTabHelper
    : public web::WebStateObserver,
      public web::WebStateUserData<DataControlsTabHelper>,
      public DataControlsPasteboardManagerObserver {
 public:
  // Max number for simultaneous non-blocking scan requests.
  static constexpr size_t kMaxAuditPasteEvents = 100;

  // Delay before showing the spinning overlay for paste analysis.
  static constexpr base::TimeDelta kSpinnerOverlayDelay =
      base::Milliseconds(500);

  DataControlsTabHelper(const DataControlsTabHelper&) = delete;
  DataControlsTabHelper& operator=(const DataControlsTabHelper&) = delete;
  ~DataControlsTabHelper() override;

  // Determines if copying should be allowed.
  void ShouldAllowCopy(base::OnceCallback<void(bool)> callback);

  // Determines if pasting should be allowed.
  void ShouldAllowPaste(base::OnceCallback<void(bool)> callback);

  // Determines if cutting should be allowed.
  void ShouldAllowCut(base::OnceCallback<void(bool)> callback);

  // Determines if sharing should be allowed.
  bool ShouldAllowShare();

  // Returns true if the Search With data controls feature is enabled.
  static bool IsSearchWithFeatureEnabled();

  // Determines if the "Search With [Default Search Engine]" action is allowed
  // for the current tab (source URL) by enterprise policies. This is a
  // synchronous check used during context menu construction to decide if the
  // context menu should include this item.
  bool IsSearchWithAllowed();

  // Determines if the "Search With [Default Search Engine]" action should be
  // executed for the current tab (source URL) by enterprise policies. Checks
  // the policy's verdict and manages the action: allows, reports, or shows a
  // warning dialog and executes the search asynchronously only if the user
  // explicitly proceeds.
  void ShouldAllowSearchWith(size_t text_length,
                             base::OnceCallback<void(bool)> callback);

  // Sets the command handler for Enterprise.
  void SetEnterpriseCommandsHandler(id<EnterpriseCommands> handler);

  // Sets the snackbar handler.
  void SetSnackbarHandler(id<SnackbarCommands> snackbar_handler);

  // Called after the clipboard has been read from.
  void DidFinishClipboardRead();

  // DataControlsPasteboardManagerObserver override: Called when the pasteboard
  // content is changed.
  void OnPasteboardContentChanged() override;

  // Mark the current blocking paste as invalid and change the
  // `paste_event_state_` accordingly.
  void InvalidateCurrentPaste();

  // web::WebStateObserver:
  void WasHidden(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;
  void RenderProcessGone(web::WebState* web_state) override;
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;

 private:
  friend class web::WebStateUserData<DataControlsTabHelper>;
  explicit DataControlsTabHelper(web::WebState* web_state);

  // An enum class that keeps track of the state of the current paste event for
  // each tab.
  enum class PasteEventState {
    // No ongoing paste event.
    kIdle,
    // Waiting for users to make a decision from Warning Dialog.
    kDisplayingWarningDialog,
    // Reading the pasteboard content or waiting for the scan result from
    // WebProtect.
    kWaitingScanDecision,
    // Displaying the spinner, this means that we are still waiting for scan
    // decision.
    kDisplayingSpinner,
    // The paste was invalidated (pasteboard changed, tab hidden, navigation, or
    // spinner interrupted) before the scan finished. The current paste will be
    // blocked when the in-flight pasteboard read or scan completes.
    kPasteEventStale,
  };

  // Returns true if clipboard data controls are enabled.
  bool IsClipboardDataControlsEnabled() const;

  // Block the paste if the action outcome of Data Controls is Block, or the
  // user decides to cancel on Warn. Otherwise, start a Pasted Content Analysis
  // if it is enabled for either the source profile or destination profile.
  void PasteIfAllowedByDataControls(
      const GURL& destination_url,
      const GURL& source_url,
      base::WeakPtr<ProfileIOS> destination_profile,
      base::WeakPtr<ProfileIOS> source_profile,
      const ui::ClipboardMetadata& metadata,
      Verdict verdict,
      base::OnceCallback<void(bool)> callback,
      bool bypassed);

  // Allow the paste immediately if it is a non-blocking scan, then try to get
  // the pasteboard content and start the analysis.
  void PasteIfNonBlockingAnalysis(const GURL& destination_url,
                                  const GURL& source_url,
                                  base::WeakPtr<ProfileIOS> profile,
                                  base::WeakPtr<ProfileIOS> source_profile,
                                  base::WeakPtr<ProfileIOS> destination_profile,
                                  base::OnceCallback<void(bool)> callback);

  // Allow or block the paste or show a warning dialog based on the `result`.
  void PasteIfAllowedByContentAnalysis(
      base::OnceCallback<void(bool)> callback,
      enterprise_connectors::RequestHandlerResult result);

  // Run the pasted content analysis using the `PastedContentHandlerIOS` with
  // the info from the parameters. A callback to
  // `PasteIfAllowedByContentAnalysis` will be created and the scan result will
  // be provided by the handler.
  void RunBlockingPastedContentAnalysis(
      const GURL& destination_url,
      base::WeakPtr<ProfileIOS> profile,
      std::optional<enterprise_connectors::AnalysisSettings> settings,
      enterprise_connectors::ContentMetaData::CopiedTextSource copied_source,
      base::OnceCallback<void(bool)> callback,
      std::optional<enterprise_connectors::PasteboardInfo> pasteboard_info);

  // Run the non-blocking version of the Content Analysis. A callback to
  // `OnReceiveAuditOnlyPasteResult` will be created and scan result will be
  // ignored.
  void RunNonBlockingPastedContentAnalysis(
      const GURL& destination_url,
      base::WeakPtr<ProfileIOS> profile,
      std::optional<enterprise_connectors::AnalysisSettings> settings,
      enterprise_connectors::ContentMetaData::CopiedTextSource copied_source,
      std::optional<enterprise_connectors::PasteboardInfo> pasteboard_info);

  // Finalizes the copy action invoking the callback.
  void FinishCopy(const GURL& source_url,
                  base::WeakPtr<ProfileIOS> source_profile,
                  const ui::ClipboardMetadata& metadata,
                  CopyPolicyVerdicts verdicts,
                  base::OnceCallback<void(bool)> callback,
                  bool bypassed);

  // Restores the pasteboard item to pasteboard if needed and then finalizes the
  // paste action invoking the callback and resets `paste_event_state_` to
  // `kIdle`.
  void FinishPaste(base::OnceCallback<void(bool)> callback,
                   bool verdict_or_scan_success,
                   bool analysis_warn_bypassed);

  // Finalizes the share action invoking the callback.
  void FinishShare(const GURL& source_url,
                   Verdict verdict,
                   base::OnceCallback<void(bool)> callback,
                   bool bypassed);

  // Finalizes the search with action invoking the callback.
  void FinishSearchWith(const GURL& source_url,
                        base::WeakPtr<ProfileIOS> source_profile,
                        const ui::ClipboardMetadata& metadata,
                        Verdict verdict,
                        base::OnceCallback<void(bool)> callback,
                        bool bypassed);

  // Displays a warning dialog associated with a user's action (e.g., copy,
  // paste, share).
  void ShowWarningDialog(enterprise::DialogType dialog_type,
                         std::string_view org_domain,
                         base::OnceCallback<void(bool)> on_bypassed_callback);

  // Shows the loading spinner overlay for Pasteboard Content Analysis. This
  // should only be called if `wait_until_verdict` is true in `AnalysisSetting`.
  void ShowPasteSpinner(const GURL& destination_url);

  // Dismisses the spinner overlay for Pasteboard Content Analysis if
  // presented, and stops the delay timer.
  void DismissPasteSpinnerIfPresented();

  // Called synchronously when the paste spinner leaves the overlay queue.
  // Clears `cancel_spinner_callback_` and invalidates the paste if the spinner
  // was removed externally.
  void OnPasteSpinnerRemoved();

  // Shows a snackbar message to inform the user that an action was blocked by
  // policy or content analysis.
  void ShowRestrictSnackbar(NSString* title);

  // Returns the management domain for the given `profile`.
  std::string GetManagementDomain(ProfileIOS* profile);

  // Releases the handler stored in the map `audit_paste_events_` at key
  // `index`.
  void OnReceiveAuditOnlyPasteResult(
      size_t index,
      enterprise_connectors::RequestHandlerResult result);

  // Unowned pointer to the WebState owning `this`. `web_state_` will always
  // outlive `this`.
  raw_ptr<web::WebState> web_state_;

  // The enterprise command handler.
  __weak id<EnterpriseCommands> enterprise_handler_ = nil;

  // The snackbar command handler.
  __weak id<SnackbarCommands> snackbar_handler_ = nil;

  // The handler for pasteboard content analysis.
  std::unique_ptr<enterprise_connectors::PasteboardContentHandlerIOS>
      pasteboard_content_handler_;

  // Timer used to show a spinner if content analysis takes too long.
  base::OneShotTimer paste_spinner_timer_;

  // Cancels the currently queued paste spinner overlay request, if any.
  base::OnceClosure cancel_spinner_callback_;

  // The index we used as the key of the `audit_paste_events_`, increments by
  // one as each new request comes in.
  size_t audit_paste_event_index_ = 0;

  // A map to keep track of the `PasteboardContentHandlerIOS` for handling
  // non-blocking pasteboard scan requests.
  base::flat_map<
      // The index as the key for the map.
      size_t,
      // The handler responsible for sending the non-blocking scan request and
      // receiving the result.
      std::unique_ptr<enterprise_connectors::PasteboardContentHandlerIOS>>
      audit_paste_events_;

  PasteEventState paste_event_state_ = PasteEventState::kIdle;

  base::ScopedObservation<DataControlsPasteboardManager,
                          DataControlsPasteboardManagerObserver>
      scoped_observation_{this};
  base::WeakPtrFactory<DataControlsTabHelper> weak_factory_{this};
};

}  // namespace data_controls

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_
