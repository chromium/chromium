// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ENTERPRISE_POLICY_CHECKER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ENTERPRISE_POLICY_CHECKER_H_

#import "base/callback_list.h"
#import "base/functional/callback_forward.h"
#import "base/memory/weak_ptr.h"

class GURL;

namespace actor {

// Outcome of evaluating a URL against an Actor enterprise policy checker.
enum class EnterprisePolicyUrlBlockReason {
  // The URL is not matched by enterprise allow/block lists and the default
  // policy allows actuation; defer to downstream checks (e.g. safety list).
  kNotBlocked,
  // The URL is explicitly on the enterprise allowlist.
  kExplicitlyAllowed,
  // The URL is explicitly on the enterprise blocklist, or the default policy
  // disables actuation and the URL is not on the allowlist.
  kExplicitlyBlocked,
};

// Provider-agnostic interface for evaluating per-task enterprise and account
// web-actuation policy. Callers pass a `base::WeakPtr<EnterprisePolicyChecker>`
// in `ActorTaskOptions` to `ActorService::CreateTask()`; `ActorService` and
// URL origin gating fail closed whenever the pointer is null or invalidated.
// Must be created, used, and destroyed on `ActorService`'s sequence. Owners
// should notify subscribers that actuation is disabled (or stop active tasks)
// before destroying the checker; destroying it while a task is active causes
// subsequent checks to fail closed without stopping the task.
class EnterprisePolicyChecker {
 public:
  using CanActOnWebChangedCallback = base::RepeatingCallback<void(bool)>;
  using CanActOnWebChangedCallbackList =
      base::RepeatingCallbackList<void(bool)>;

  virtual ~EnterprisePolicyChecker() = default;

  // Returns whether actuation on the web is allowed in general for this caller.
  virtual bool CanActOnWeb() const = 0;

  // Evaluates whether actuation is allowed or blocked on `url`.
  virtual EnterprisePolicyUrlBlockReason Evaluate(const GURL& url) const = 0;

  // Registers `callback` to receive the current `CanActOnWeb()` value whenever
  // a policy update may have changed it. Subscribers must tolerate receiving
  // the same value as before.
  virtual base::CallbackListSubscription AddCanActOnWebChangedCallback(
      CanActOnWebChangedCallback callback) = 0;

  // Returns a weak pointer to this checker.
  virtual base::WeakPtr<EnterprisePolicyChecker> GetWeakPtr() = 0;
};

// Explicit opt-out implementation of `EnterprisePolicyChecker` that allows web
// actuation on all URLs and never emits policy-change notifications. Intended
// for non-enterprise callers (e.g. prototyping tools and tests).
class NullEnterprisePolicyChecker final : public EnterprisePolicyChecker {
 public:
  NullEnterprisePolicyChecker();
  ~NullEnterprisePolicyChecker() override;

  NullEnterprisePolicyChecker(const NullEnterprisePolicyChecker&) = delete;
  NullEnterprisePolicyChecker& operator=(const NullEnterprisePolicyChecker&) =
      delete;

  // EnterprisePolicyChecker:
  bool CanActOnWeb() const override;
  EnterprisePolicyUrlBlockReason Evaluate(const GURL& url) const override;
  base::CallbackListSubscription AddCanActOnWebChangedCallback(
      CanActOnWebChangedCallback callback) override;
  base::WeakPtr<EnterprisePolicyChecker> GetWeakPtr() override;

 private:
  base::WeakPtrFactory<NullEnterprisePolicyChecker> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ENTERPRISE_POLICY_CHECKER_H_
