// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ORIGIN_GATING_CHECKER_DELEGATE_IOS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ORIGIN_GATING_CHECKER_DELEGATE_IOS_H_

#import <optional>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/origin_gating/core/client_tool.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_eligibility_utils.h"

namespace optimization_guide {
class OptimizationGuideDecider;
}  // namespace optimization_guide

namespace web {
class WebState;
}  // namespace web

namespace actor {

// Context passed to `OriginGatingChecker::ComputeGatingDecision` for
// `GateableEvent::kPageAction` checks so tab-specific predicates and
// confirmation handling can inspect the target `WebState` and record
// per-evaluation gating state.
struct PageActionGatingContext : public origin_gating::GatingDecisionContext {
  explicit PageActionGatingContext(base::WeakPtr<web::WebState> web_state);
  ~PageActionGatingContext() override;

  base::WeakPtr<web::WebState> web_state;
  // Snapshot captured when page-content eligibility was evaluated so state
  // changes during async gating or confirmation prompts can be detected.
  std::optional<PageContextEligibilitySnapshot> eligibility_snapshot;
  // True when an interactive user confirmation prompt was approved during
  // this gating evaluation (not set for synchronous `kAutoApproved` sites).
  bool did_prompt_user = false;
  // Set by `ActorEngine::CancelOngoingAndPendingActions()` so remaining
  // async predicates and `OnNoVerdict()` fail closed without prompting or
  // seeding `OriginGatingCache`.
  bool is_cancelled = false;
  base::WeakPtrFactory<PageActionGatingContext> weak_ptr_factory{this};
};

// Custom predicates used by the Actor service origin gating checker.
enum class ActorCustomPredicate {
  // Blocks navigation responses with dangerous MIME types (e.g., JSON, XML,
  // JavaScript, CSV/TSV).
  kDangerousMimeType,
  // Blocks navigation requests and page actions when Safe Browsing is disabled
  // in profile prefs.
  kSafeBrowsing,
  // Evaluates navigation responses and page actions against the Actor Safety
  // List component data.
  kSafetyList,
  // Blocks page actions on tabs currently showing a security interstitial or
  // network error page.
  kTabErrorDocument,
  // Blocks navigations and page actions on provider-designated protected URLs
  // or tabs with protected subframes.
  kProtectedUrl,
  // Blocks page actions when any frame in the tab signals detachment or fails
  // native page-context eligibility for the active account.
  kProtectedPageContent,
};

class EnterprisePolicyChecker;

// iOS implementation of OriginGatingChecker::Delegate.
class ActorOriginGatingCheckerDelegateIOS
    : public origin_gating::OriginGatingChecker::Delegate {
 public:
  // Callback reporting whether the Optimization Hints component has finished
  // loading.
  using IsHintsComponentLoadedCallback = base::RepeatingCallback<bool()>;

  // Constructs a delegate with `policy_checker` (failing closed when null or
  // invalidated), optional `optimization_guide_decider`, a callback checking
  // whether the Optimization Hints component is loaded, and callbacks for
  // navigation/user confirmation.
  ActorOriginGatingCheckerDelegateIOS(
      base::WeakPtr<EnterprisePolicyChecker> policy_checker,
      optimization_guide::OptimizationGuideDecider* optimization_guide_decider,
      IsHintsComponentLoadedCallback is_hints_component_loaded_callback,
      NavigationConfirmationCallback confirm_navigation_callback,
      UserConfirmationDialogCallback user_confirmation_callback);
  ~ActorOriginGatingCheckerDelegateIOS() override;

  ActorOriginGatingCheckerDelegateIOS(
      const ActorOriginGatingCheckerDelegateIOS&) = delete;
  ActorOriginGatingCheckerDelegateIOS& operator=(
      const ActorOriginGatingCheckerDelegateIOS&) = delete;

  // Returns a weak pointer to this delegate.
  base::WeakPtr<ActorOriginGatingCheckerDelegateIOS> GetWeakPtr();

  // Overrides the callback reporting whether the Optimization Hints component
  // is loaded.
  void SetIsHintsComponentLoadedCallbackForTesting(
      IsHintsComponentLoadedCallback callback);

  // OriginGatingChecker::Delegate overrides:
  void DoesOriginRequireUserConfirmation(
      origin_gating::GatingDecisionContext* context,
      const origin_gating::GateableEvent& event,
      DoesOriginRequireUserConfirmationCallback callback) const override;
  void EvaluateEnterprisePolicy(
      const GURL& destination,
      EvaluateEnterprisePolicyCallback callback) const override;
  void OnNoVerdict(origin_gating::GatingDecisionContext* context,
                   const origin_gating::GateableEvent& event,
                   bool requires_user_confirmation,
                   base::OnceCallback<void(NoVerdictResult)> callback) override;

 private:
  // Requests explicit user confirmation for navigating to or acting on
  // `destination_origin` and resolves `callback` once the user responds.
  // `for_blocklisted_origin` is true when triggered by the sensitive-site
  // blocklist rather than a general new-origin prompt.
  // `page_action_context` is non-null only for page-action checks, where
  // interactive approval sets `did_prompt_user = true`.
  void RequestUserConfirmation(
      const url::Origin& destination_origin,
      bool for_blocklisted_origin,
      base::WeakPtr<PageActionGatingContext> page_action_context,
      base::OnceCallback<void(NoVerdictResult)> callback);

  // Handles the user's decision from the confirmation prompt.
  void OnUserConfirmationDecision(
      base::WeakPtr<PageActionGatingContext> page_action_context,
      base::OnceCallback<void(NoVerdictResult)> callback,
      UserConfirmationDialogDecision decision);

  // Handles the result of querying the Origin Critic model for an out-of-turn
  // cross-origin navigation.
  void OnNavigationConfirmationDecision(
      base::OnceCallback<void(NoVerdictResult)> callback,
      bool permission_granted);

  // Policy checker evaluating enterprise URL rules for this task. Fails closed
  // when null or invalidated.
  base::WeakPtr<EnterprisePolicyChecker> policy_checker_;

  // Decider used to check whether a destination URL is on the sensitive-site
  // blocklist (`GLIC_ACTION_PAGE_BLOCK`). May be null when Optimization Guide
  // is unavailable (e.g. in tests or when hints are disabled).
  raw_ptr<optimization_guide::OptimizationGuideDecider>
      optimization_guide_decider_ = nullptr;

  // Callback reporting whether the Optimization Hints component is loaded. May
  // be null in tests without a decider, in which case hints are treated as not
  // loaded (failing open).
  IsHintsComponentLoadedCallback is_hints_component_loaded_callback_;

  // Callback to ask the owning task whether an out-of-turn cross-origin
  // navigation is aligned with the task.
  NavigationConfirmationCallback confirm_navigation_callback_;

  // Callback to prompt the user for confirmation via the task's intervention
  // delegate.
  UserConfirmationDialogCallback user_confirmation_callback_;

  base::WeakPtrFactory<ActorOriginGatingCheckerDelegateIOS> weak_ptr_factory_{
      this};
};
}  // namespace actor

template <>
inline const origin_gating::CustomPredicateDomain origin_gating::
    CustomPredicateDomain::kInstance<actor::ActorCustomPredicate> = {};

template <>
inline const origin_gating::ToolDomain
    origin_gating::ToolDomain::kInstance<actor::ToolType> = {};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_ORIGIN_GATING_CHECKER_DELEGATE_IOS_H_
