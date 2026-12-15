// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_UI_FEEDBACK_TRACKER_H_
#define CHROME_BROWSER_UI_WEBID_UI_FEEDBACK_TRACKER_H_

#include <cstddef>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/segmentation_platform/public/trigger.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/browser/webid/identity_request_dialog_controller.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"

namespace content {
class WebContents;
}

namespace optimization_guide {
class OptimizationGuideDecider;
}

namespace segmentation_platform {
class SegmentationPlatformService;
struct ClassificationResult;
}  // namespace segmentation_platform

namespace webid {

class FedCmClickthroughRateMetadata;

// Composed helper owned by `IdentityDialogController` that handles Chrome-level
// UX feedback and ML signals: Segmentation Platform UI volume recommendations
// (with Optimization Guide CTR hints) and FedCM HaTS surveys.
class UiFeedbackTracker : public content::WebContentsObserver {
 public:
  // This enum describes the user action taken when the UI shown uses
  // segmentation platform's UI volume recommendation and is used for
  // histograms. Do not remove or modify existing values, but you may add new
  // values at the end.
  // LINT.IfChange(UserAction)
  enum class UserAction {
    // kSuccess = 0,  // Deprecated.
    kIgnored = 1,
    kClosed = 2,
    kSuccess = 3,
    kMaxValue = kSuccess
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/blink/enums.xml:FedCmUserAction)

  using PassiveDialogVolume =
      content::IdentityRequestDialogController::PassiveDialogVolume;
  using GetPassiveDialogVolumeCallback =
      content::IdentityRequestDialogController::GetPassiveDialogVolumeCallback;
  using DismissReason = content::IdentityRequestDialogController::DismissReason;

  UiFeedbackTracker(content::WebContents* rp_web_contents,
                    segmentation_platform::SegmentationPlatformService* service,
                    optimization_guide::OptimizationGuideDecider* decider);
  UiFeedbackTracker(const UiFeedbackTracker&) = delete;
  UiFeedbackTracker& operator=(const UiFeedbackTracker&) = delete;
  ~UiFeedbackTracker() override;

  // Resolves `cb` with the passive-mode UI volume recommendation from
  // Segmentation Platform (running immediately if already available, or once
  // the in-flight request completes).
  void GetPassiveDialogVolume(GetPassiveDialogVolumeCallback cb);
  // Returns the cached passive-mode UI volume recommendation, or `kDefault` if
  // the segmentation request is still in flight or disabled.
  PassiveDialogVolume GetPassiveDialogVolume() const;

  // Records the RP mode of the dialog currently being shown.
  void SetRpMode(blink::mojom::RpMode rp_mode) { rp_mode_ = rp_mode; }

  // Records that the non-actionable loading dialog was shown.
  void OnLoadingShown();
  // Records whether the verifying dialog represents an auto-reauthn flow.
  void OnVerifyingDialogStarted(bool is_auto_reauthn);
  // Records that the account chooser was invoked. `account_already_selected` is
  // true when `OnAccountSelected()` already ran synchronously during `Show()`,
  // so the estimated login state should not overwrite the selected state.
  // `can_show_ui` indicates whether the UI is currently visible (not suppressed
  // by an actor task).
  void OnAccountsShown(
      const std::vector<scoped_refptr<content::IdentityRequestAccount>>&
          accounts,
      bool account_already_selected,
      bool can_show_ui);
  // Records that an actionable dialog was invoked. `can_show_ui` indicates
  // whether the UI is currently visible (not suppressed by an actor task).
  void OnUiInvoked(bool can_show_ui);
  // Records that a modal dialog (e.g. login or continuation popup) was shown.
  void OnModalDialogShown();
  // Called whenever the actor UI blocker reports that UI can be shown (may be
  // called repeatedly on actor task state updates even when `can_show_ui` was
  // already true). Marks previously invoked UI as shown.
  void OnCanShowUiBecameTrue();

  // Records that the user selected an account with `login_state`, updating
  // HaTS survey metadata and collecting segmentation training data.
  void OnAccountSelected(
      content::IdentityRequestAccount::LoginState login_state);
  // Records dialog dismissal for segmentation training data and HaTS surveys.
  // `is_account_selection` is true only when dismissing an account chooser
  // before an account was selected.
  void OnDismissed(DismissReason dismiss_reason, bool is_account_selection);

  // content::WebContentsObserver:
  void OnFedCmFederatedLogin(bool success) override;

 private:
  // Requests a UI volume recommendation from `segmentation_platform_service_`.
  void RequestUiVolumeRecommendation();

  void OnRequestUiVolumeRecommendationResultReceived(
      const segmentation_platform::ClassificationResult&
          ui_volume_recommendation);

  // Records the action the user has taken on the UI shown when a UI volume
  // recommendation from `segmentation_platform_service_` is used.
  void CollectTrainingData(UserAction user_action);

  // Gets the clickthrough rate on the RP aggregated across all users.
  FedCmClickthroughRateMetadata GetFedCmClickthroughRateMetadata();

  // Account chooser data for HaTS surveys.
  struct AccountChooserSurveyData {
    content::IdentityRequestAccount::LoginState
        login_state;  // Estimate until selection.
    size_t num_accounts_shown = 0;
  };

  // The RP mode of the most recently shown dialog.
  blink::mojom::RpMode rp_mode_ = blink::mojom::RpMode::kPassive;
  // Whether we invoked any show methods. UI may be invoked but not shown in
  // cases such as an active actor task.
  bool did_invoke_show_ui_ = false;
  // Whether we show any FedCM UI or not. Excludes the loading dialog since that
  // one is not something that modifies user state or is actionable by the user.
  bool did_show_ui_ = false;
  // Whether the loading dialog was shown to the user.
  bool did_show_loading_ui_ = false;
  // Whether the user experienced auto-reauthn (verifying dialog in passive
  // mode or loading dialog in active mode), used for HaTS surveys.
  bool is_auto_reauthn_ = false;
  // Account chooser data for HaTS surveys; std::nullopt if no chooser was shown
  // or after dismissal/login.
  std::optional<AccountChooserSurveyData> chooser_survey_data_;

  // UI volume recommendation for passive mode; std::nullopt while the
  // segmentation request is in flight.
  std::optional<PassiveDialogVolume> passive_dialog_volume_;
  // Pending callback waiting for `passive_dialog_volume_` to resolve.
  GetPassiveDialogVolumeCallback passive_dialog_volume_callback_;

  // Request ID associated with a `GetClassificationResult` call to
  // `segmentation_platform_service_`. This is nullopt when the
  // `GetClassificationResult` call has not returned a result yet.
  std::optional<segmentation_platform::TrainingRequestId> training_request_id_;

  // Service which returns a recommendation for UI volume.
  raw_ptr<segmentation_platform::SegmentationPlatformService>
      segmentation_platform_service_{nullptr};

  // Optimization guide decider for information about URLs that have recently
  // been navigated to. e.g. Aggregated FedCM clickthrough rate.
  raw_ptr<optimization_guide::OptimizationGuideDecider>
      optimization_guide_decider_{nullptr};

  base::WeakPtrFactory<UiFeedbackTracker> weak_ptr_factory_{this};
};

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_UI_FEEDBACK_TRACKER_H_
