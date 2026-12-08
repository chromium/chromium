// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENTERPRISE_POLICY_CHECKER_IOS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENTERPRISE_POLICY_CHECKER_IOS_H_

#import "base/callback_list.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/policy/core/browser/url_list/url_blocklist_manager.h"
#import "components/prefs/pref_change_registrar.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"

class GURL;
class PrefService;

namespace policy {
class ManagementService;
}  // namespace policy

namespace signin {
class IdentityManager;
}  // namespace signin

namespace actor {

// Evaluates enterprise policies (`GeminiActOnWebSettings`,
// `GeminiActOnWebAllowedForURLs`, and `GeminiActOnWebBlockedForURLs`) for
// Actor tasks on iOS.
class ActorEnterprisePolicyCheckerIOS final : public EnterprisePolicyChecker {
 public:
  // `pref_service`, `management_service` and `identity_manager` must be
  // non-null and outlive this checker.
  ActorEnterprisePolicyCheckerIOS(PrefService* pref_service,
                                  policy::ManagementService* management_service,
                                  signin::IdentityManager* identity_manager);
  ~ActorEnterprisePolicyCheckerIOS() override;

  ActorEnterprisePolicyCheckerIOS(const ActorEnterprisePolicyCheckerIOS&) =
      delete;
  ActorEnterprisePolicyCheckerIOS& operator=(
      const ActorEnterprisePolicyCheckerIOS&) = delete;

  // EnterprisePolicyChecker:
  bool CanActOnWeb() const override;
  EnterprisePolicyUrlBlockReason Evaluate(const GURL& url) const override;
  base::CallbackListSubscription AddCanActOnWebChangedCallback(
      CanActOnWebChangedCallback callback) override;
  base::WeakPtr<EnterprisePolicyChecker> GetWeakPtr() override;

 private:
  // Notifies subscribers with the current value of `CanActOnWeb()`.
  void OnPolicyUpdated();

  // Returns whether `GeminiActOnWebSettings` allows actuation on URLs that are
  // on neither URL list. Enterprise users need an admin to enable the policy
  // unless they are enabled by default.
  bool IsActuationEnabledBySettings() const;

  // Returns whether the profile is managed or its primary account is an
  // enterprise account.
  bool IsEnterpriseManaged() const;

  raw_ptr<PrefService> pref_service_ = nullptr;
  raw_ptr<policy::ManagementService> management_service_ = nullptr;
  raw_ptr<signin::IdentityManager> identity_manager_ = nullptr;
  PrefChangeRegistrar pref_change_registrar_;
  policy::URLBlocklistManager url_blocklist_manager_;
  base::CallbackListSubscription url_blocklist_subscription_;
  CanActOnWebChangedCallbackList can_act_on_web_callbacks_;

  base::WeakPtrFactory<ActorEnterprisePolicyCheckerIOS> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ENTERPRISE_POLICY_CHECKER_IOS_H_
