// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_

#import <string>
#import <string_view>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "components/enterprise/data_controls/core/browser/verdict.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_content_analysis_controller.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager_observer.h"
#import "ios/chrome/browser/enterprise/data_controls/utils/clipboard_utils.h"
#import "ios/chrome/browser/enterprise/enterprise_dialog/model/warning_dialog.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "url/gurl.h"

enum class EnterprisePasteProtectionInvalidatedType;
@protocol SnackbarCommands;

namespace web {
class WebState;
}

namespace data_controls {

// Manages Enterprise Data Control policies for the associated tab. These
// policies determine whether certain user actions, like clipboard operations
// (copying, pasting), are permitted. Such restrictions only apply to managed
// profiles; for all other profiles, these actions are unrestricted.
class DataControlsTabHelper
    : public web::WebStateObserver,
      public web::WebStateUserData<DataControlsTabHelper>,
      public DataControlsPasteboardManagerObserver {
 public:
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

  // Returns true if clipboard data controls are enabled.
  bool IsClipboardDataControlsEnabled() const;

  // Blocks the paste if the action outcome of Data Controls is Block, or the
  // user decides to cancel on Warn. Otherwise, delegates to
  // `paste_analysis_controller_` if Bulk Data Entry content analysis is
  // enabled for either profile.
  void PasteIfAllowedByDataControls(
      const GURL& destination_url,
      const GURL& source_url,
      base::WeakPtr<ProfileIOS> destination_profile,
      base::WeakPtr<ProfileIOS> source_profile,
      const ui::ClipboardMetadata& metadata,
      Verdict verdict,
      base::OnceCallback<void(bool)> callback,
      bool bypassed);

  // Finalizes the copy action invoking `callback`.
  void FinishCopy(const GURL& source_url,
                  base::WeakPtr<ProfileIOS> source_profile,
                  const ui::ClipboardMetadata& metadata,
                  CopyPolicyVerdicts verdicts,
                  base::OnceCallback<void(bool)> callback,
                  bool bypassed);

  // Restores the pasteboard item to pasteboard if needed and then finalizes the
  // paste action invoking `callback`.
  void FinishPaste(base::OnceCallback<void(bool)> callback, bool allowed);

  // Finalizes the share action invoking the callback.
  void FinishShare(const GURL& source_url,
                   Verdict verdict,
                   base::OnceCallback<void(bool)> callback,
                   bool bypassed);

  // Finalizes the search with action invoking `callback`.
  void FinishSearchWith(const GURL& source_url,
                        base::WeakPtr<ProfileIOS> source_profile,
                        const ui::ClipboardMetadata& metadata,
                        Verdict verdict,
                        base::OnceCallback<void(bool)> callback,
                        bool bypassed);

  // Displays a warning dialog associated with a user's action (e.g., copy,
  // paste, search with).
  void ShowWarningDialog(enterprise::DialogType dialog_type,
                         std::string_view org_domain,
                         base::OnceCallback<void(bool)> on_bypassed_callback);

  // Shows a snackbar message informing the user that an action was blocked by
  // policy.
  void ShowRestrictSnackbar(NSString* title);

  // Invalidates any active paste warning dialog or content analysis scan,
  // recording `reason` if a content analysis scan was active.
  void InvalidateCurrentPaste(EnterprisePasteProtectionInvalidatedType reason);

  // Returns the management domain for `profile`.
  std::string GetManagementDomain(ProfileIOS* profile);

  // Unowned pointer to the `WebState` owning `this`. `web_state_` will always
  // outlive `this`.
  raw_ptr<web::WebState> web_state_;

  // The enterprise command handler.
  __weak id<EnterpriseCommands> enterprise_handler_ = nil;

  // The snackbar command handler.
  __weak id<SnackbarCommands> snackbar_handler_ = nil;

  // Whether a Data Controls warning dialog is currently shown for a paste
  // action.
  bool displaying_data_controls_paste_warning_ = false;

  // Orchestrates Bulk Data Entry cloud content analysis for paste actions.
  enterprise_connectors::PasteContentAnalysisController
      paste_analysis_controller_;

  base::ScopedObservation<DataControlsPasteboardManager,
                          DataControlsPasteboardManagerObserver>
      scoped_observation_{this};
  base::WeakPtrFactory<DataControlsTabHelper> weak_factory_{this};
};

}  // namespace data_controls

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_DATA_CONTROLS_MODEL_DATA_CONTROLS_TAB_HELPER_H_
