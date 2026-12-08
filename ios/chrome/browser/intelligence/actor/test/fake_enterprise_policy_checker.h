// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ENTERPRISE_POLICY_CHECKER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ENTERPRISE_POLICY_CHECKER_H_

#import <map>

#import "base/callback_list.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "url/gurl.h"

namespace actor {

// Fake `EnterprisePolicyChecker` with configurable `CanActOnWeb()` state,
// change notifications, and default/per-URL evaluation results.
class FakeEnterprisePolicyChecker final : public EnterprisePolicyChecker {
 public:
  explicit FakeEnterprisePolicyChecker(bool can_act_on_web = true);
  ~FakeEnterprisePolicyChecker() override;

  FakeEnterprisePolicyChecker(const FakeEnterprisePolicyChecker&) = delete;
  FakeEnterprisePolicyChecker& operator=(const FakeEnterprisePolicyChecker&) =
      delete;

  // Updates `CanActOnWeb()` and notifies subscribers if the value changed.
  void SetCanActOnWeb(bool can_act_on_web);

  // Sets the default `Evaluate()` result for URLs without an explicit per-URL
  // decision.
  void SetDefaultUrlBlockReason(EnterprisePolicyUrlBlockReason reason);

  // Sets the `Evaluate()` result for `url`.
  void SetDecisionForUrl(const GURL& url,
                         EnterprisePolicyUrlBlockReason reason);

  // EnterprisePolicyChecker:
  bool CanActOnWeb() const override;
  EnterprisePolicyUrlBlockReason Evaluate(const GURL& url) const override;
  base::CallbackListSubscription AddCanActOnWebChangedCallback(
      CanActOnWebChangedCallback callback) override;
  base::WeakPtr<EnterprisePolicyChecker> GetWeakPtr() override;

 private:
  CanActOnWebChangedCallbackList callbacks_;
  std::map<GURL, EnterprisePolicyUrlBlockReason> url_decisions_;
  EnterprisePolicyUrlBlockReason default_url_block_reason_ =
      EnterprisePolicyUrlBlockReason::kNotBlocked;
  bool can_act_on_web_ = true;
  base::WeakPtrFactory<FakeEnterprisePolicyChecker> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ENTERPRISE_POLICY_CHECKER_H_
