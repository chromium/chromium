// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_POLICY_CHECKER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_POLICY_CHECKER_H_

#import <optional>

#import "base/callback_list.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/sequence_checker.h"
#import "components/policy/core/browser/url_list/url_blocklist_manager.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"

class GURL;
class PrefService;

namespace policy {
class ManagementService;
}  // namespace policy

// Evaluates user settings (`kIOSBWGPageContentSetting`), account eligibility
// (adult model-execution capability and Gemini Workspace policy), and
// enterprise policies (`GeminiSettings` / `GenAiDefaultSettings`,
// `GeminiActOnWebSettings`, `GeminiActOnWebAllowedForURLs`, and
// `GeminiActOnWebBlockedForURLs`) for Gemini web actuation on iOS.
class GeminiActuationPolicyChecker final
    : public actor::EnterprisePolicyChecker,
      public signin::IdentityManager::Observer {
 public:
  // Result of the async Gemini Workspace policy check for the primary account.
  // The checker starts in `kAllowed` (failing open while the async check is in
  // flight, matching desktop).
  enum class WorkspacePolicyState {
    // Workspace policy allows Gemini for the primary account, or the async
    // check has not resolved yet.
    kAllowed,
    // Workspace policy restricts Gemini for the primary account, blocking
    // actuation even when URLs are enterprise-allowlisted.
    kDisabled,
  };

  // `pref_service` and `management_service` must be non-null and outlive this
  // checker. `identity_manager` must be non-null at construction; if it shuts
  // down earlier, this checker detaches and fails closed.
  GeminiActuationPolicyChecker(PrefService* pref_service,
                               policy::ManagementService* management_service,
                               signin::IdentityManager* identity_manager);
  ~GeminiActuationPolicyChecker() override;

  GeminiActuationPolicyChecker(const GeminiActuationPolicyChecker&) = delete;
  GeminiActuationPolicyChecker& operator=(const GeminiActuationPolicyChecker&) =
      delete;

  // Updates the cached Gemini Workspace policy `state` (starting from
  // `WorkspacePolicyState::kAllowed`) and notifies subscribers if eligibility
  // changed. No-ops when `state` equals the current value. The owner is
  // responsible for resetting this to `WorkspacePolicyState::kAllowed` on
  // account changes.
  void SetWorkspacePolicyState(WorkspacePolicyState state);

  // actor::EnterprisePolicyChecker:
  bool CanActOnWeb() const override;
  actor::EnterprisePolicyUrlBlockReason Evaluate(
      const GURL& url) const override;
  base::CallbackListSubscription AddCanActOnWebChangedCallback(
      CanActOnWebChangedCallback callback) override;
  base::WeakPtr<actor::EnterprisePolicyChecker> GetWeakPtr() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  // Re-evaluates `CanActOnWeb()` and browser-management status, and notifies
  // subscribers if either changed since the last notification.
  void OnEligibilityInputChanged();

  std::optional<AccountInfo> GetPrimaryExtendedAccountInfo() const;

  // Returns whether all non-URL user setting, account, Workspace policy, and
  // Gemini enterprise policy prerequisites allow actuation.
  bool MeetsActuationPrerequisites() const;

  // Returns whether Gemini is allowed by enterprise policy (`GeminiSettings`
  // and `GenAiDefaultSettings`, mapped into `prefs::kGeminiEnabledByPolicy`).
  bool IsGeminiAllowedByPolicy() const;

  // Returns whether the primary signed-in account explicitly grants
  // `can_use_model_execution_features()`. Fails closed when signed out,
  // unknown, or after `IdentityManager` shutdown.
  bool HasAdultCapability() const;

  // Returns whether the browser or profile is enterprise-managed.
  bool IsBrowserManaged() const;

  // Returns whether the primary signed-in account is an enterprise account
  // (managed hosted domain or FlexOrg member). Fails open while the hosted
  // domain and capabilities are unknown, matching desktop.
  bool IsEnterpriseAccount() const;

  // Returns whether `GeminiActOnWebSettings` allows actuation on URLs that are
  // on neither URL list. Unmanaged browsers always return true, matching
  // desktop. Assumes the caller already checked `MeetsActuationPrerequisites()`
  // and the unmanaged-browser enterprise fallback.
  bool IsActuationEnabledBySettings() const;

  raw_ptr<PrefService> pref_service_ = nullptr;
  raw_ptr<policy::ManagementService> management_service_ = nullptr;
  raw_ptr<signin::IdentityManager> identity_manager_ = nullptr;
  PrefChangeRegistrar pref_change_registrar_;
  policy::URLBlocklistManager url_blocklist_manager_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  CanActOnWebChangedCallbackList can_act_on_web_callbacks_;
  // Cached result of the async Gemini Workspace policy check.
  WorkspacePolicyState workspace_policy_state_ = WorkspacePolicyState::kAllowed;
  bool last_notified_can_act_on_web_ = false;
  // Tracked alongside `last_notified_can_act_on_web_` because
  // `ManagementService` exposes no observer for management-state transitions;
  // prevents deduplication from suppressing a notification after an unobserved
  // change in browser management status.
  bool last_notified_is_browser_managed_ = false;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<GeminiActuationPolicyChecker> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_POLICY_CHECKER_H_
