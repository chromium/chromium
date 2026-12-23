// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_origin_gating_checker_delegate_ios.h"

#import <algorithm>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/command_line.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/strings/string_split.h"
#import "components/actor/core/actor_switches.h"
#import "components/optimization_guide/core/hints/optimization_guide_decider.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/optimization_guide/core/hints/optimization_metadata.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/origin_gating/core/decision.h"
#import "components/origin_gating/core/gateable_event.h"
#import "components/origin_gating/core/gating_decision.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "net/base/schemeful_site.h"
#import "net/base/url_util.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {

namespace {
// Returns true if `url`'s site matches an entry passed via
// `--actor-sensitive-sites`.
bool IsUrlSensitiveFromCommandLine(const GURL& url) {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (!command_line->HasSwitch(switches::kActorSensitiveSites)) {
    return false;
  }

  const net::SchemefulSite target_site(url);
  if (target_site.opaque()) {
    return false;
  }

  return std::ranges::any_of(
      base::SplitStringPiece(
          command_line->GetSwitchValueASCII(switches::kActorSensitiveSites),
          ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY),
      [&](std::string_view entry) {
        return target_site == net::SchemefulSite(GURL(entry));
      });
}
}  // namespace

PageActionGatingContext::PageActionGatingContext(
    base::WeakPtr<web::WebState> web_state)
    : web_state(std::move(web_state)) {}
PageActionGatingContext::~PageActionGatingContext() = default;

ActorOriginGatingCheckerDelegateIOS::ActorOriginGatingCheckerDelegateIOS(
    base::WeakPtr<EnterprisePolicyChecker> policy_checker,
    optimization_guide::OptimizationGuideDecider* optimization_guide_decider,
    IsHintsComponentLoadedCallback is_hints_component_loaded_callback,
    NavigationConfirmationCallback confirm_navigation_callback,
    UserConfirmationDialogCallback user_confirmation_callback)
    : policy_checker_(std::move(policy_checker)),
      optimization_guide_decider_(optimization_guide_decider),
      is_hints_component_loaded_callback_(
          std::move(is_hints_component_loaded_callback)),
      confirm_navigation_callback_(std::move(confirm_navigation_callback)),
      user_confirmation_callback_(std::move(user_confirmation_callback)) {}

ActorOriginGatingCheckerDelegateIOS::~ActorOriginGatingCheckerDelegateIOS() =
    default;

base::WeakPtr<ActorOriginGatingCheckerDelegateIOS>
ActorOriginGatingCheckerDelegateIOS::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void ActorOriginGatingCheckerDelegateIOS::
    SetIsHintsComponentLoadedCallbackForTesting(
        IsHintsComponentLoadedCallback callback) {
  is_hints_component_loaded_callback_ = std::move(callback);
}

void ActorOriginGatingCheckerDelegateIOS::DoesOriginRequireUserConfirmation(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    DoesOriginRequireUserConfirmationCallback callback) const {
  // Navigation requests never prompt the user; responses and page actions do.
  if (event.is_navigation_request()) {
    std::move(callback).Run(/*requires_user_confirmation=*/false);
    return;
  }

  if (event.is_page_action() && context &&
      static_cast<const PageActionGatingContext*>(context)->is_cancelled) {
    std::move(callback).Run(/*requires_user_confirmation=*/false);
    return;
  }

  const GURL& destination = event.destination();

  if (net::IsLocalhost(destination) ||
      IsUrlSensitiveFromCommandLine(destination)) {
    std::move(callback).Run(/*requires_user_confirmation=*/true);
    return;
  }

  // Fail open when Optimization Guide is unavailable or the hints component
  // has not finished downloading yet (e.g. fresh install).
  if (!optimization_guide_decider_ || !is_hints_component_loaded_callback_ ||
      !is_hints_component_loaded_callback_.Run()) {
    std::move(callback).Run(/*requires_user_confirmation=*/false);
    return;
  }

  optimization_guide_decider_->CanApplyOptimization(
      destination, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
      base::BindOnce([](optimization_guide::OptimizationGuideDecision decision,
                        const optimization_guide::OptimizationMetadata&) {
        // Only an explicit `kFalse` marks the URL as sensitive; `kTrue` and
        // `kUnknown` fail open.
        return decision ==
               optimization_guide::OptimizationGuideDecision::kFalse;
      }).Then(std::move(callback)));
}

void ActorOriginGatingCheckerDelegateIOS::EvaluateEnterprisePolicy(
    const GURL& destination,
    EvaluateEnterprisePolicyCallback callback) const {
  if (!policy_checker_) {
    std::move(callback).Run(DecisionWithMetadata{
        .decision = origin_gating::Decision::kBlocked, .bypass_cache = true});
    return;
  }

  origin_gating::Decision decision = origin_gating::Decision::kNoDecision;
  switch (policy_checker_->Evaluate(destination)) {
    case EnterprisePolicyUrlBlockReason::kNotBlocked:
      decision = origin_gating::Decision::kNoDecision;
      break;
    case EnterprisePolicyUrlBlockReason::kExplicitlyAllowed:
      decision = origin_gating::Decision::kAllowed;
      break;
    case EnterprisePolicyUrlBlockReason::kExplicitlyBlocked:
      decision = origin_gating::Decision::kBlocked;
      break;
  }

  std::move(callback).Run(
      DecisionWithMetadata{.decision = decision, .bypass_cache = true});
}

void ActorOriginGatingCheckerDelegateIOS::OnNoVerdict(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    bool requires_user_confirmation,
    base::OnceCallback<void(NoVerdictResult)> callback) {
  // Parity with Desktop: Navigation requests fail open so the response can be
  // inspected.
  // (https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/actor/execution_engine.cc;l=1018;drc=5302cb43248b6963cf081a371207f808e73c3d77)
  if (event.is_navigation_request()) {
    std::move(callback).Run(
        {.is_allowed = true, .did_prompt_user = false, .bypass_cache = true});
    return;
  }

  if (event.is_page_action() && context &&
      static_cast<const PageActionGatingContext*>(context)->is_cancelled) {
    std::move(callback).Run(
        {.is_allowed = false, .did_prompt_user = false, .bypass_cache = true});
    return;
  }

  const url::Origin destination_origin =
      url::Origin::Create(event.destination());

  if (requires_user_confirmation) {
    base::WeakPtr<PageActionGatingContext> page_action_context =
        (event.is_page_action() && context)
            ? static_cast<PageActionGatingContext*>(context)
                  ->weak_ptr_factory.GetWeakPtr()
            : nullptr;
    RequestUserConfirmation(destination_origin, /*for_blocklisted_origin=*/true,
                            std::move(page_action_context),
                            std::move(callback));
    return;
  }

  // Allow page actions on non-blocked origins so `OriginGatingChecker` seeds
  // the current tab's origin into `OriginGatingCache`.
  if (event.is_page_action()) {
    std::move(callback).Run(
        {.is_allowed = true, .did_prompt_user = false, .bypass_cache = false});
    return;
  }

  CHECK(event.is_navigation_response());
  if (destination_origin.opaque()) {
    std::move(callback).Run(
        {.is_allowed = false, .did_prompt_user = false, .bypass_cache = false});
    return;
  }

  // Check preconditions before evaluating the feature parameter.
  if (user_confirmation_callback_ &&
      ShouldPromptUserForActorNavigationToNewOrigins()) {
    RequestUserConfirmation(destination_origin,
                            /*for_blocklisted_origin=*/false,
                            /*page_action_context=*/nullptr,
                            std::move(callback));
    return;
  }

  if (confirm_navigation_callback_) {
    confirm_navigation_callback_.Run(
        destination_origin,
        base::BindOnce(&ActorOriginGatingCheckerDelegateIOS::
                           OnNavigationConfirmationDecision,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  // Uncached cross-origin navigation responses fail closed when no confirmation
  // callback is registered.
  std::move(callback).Run(
      {.is_allowed = false, .did_prompt_user = false, .bypass_cache = false});
}

void ActorOriginGatingCheckerDelegateIOS::RequestUserConfirmation(
    const url::Origin& destination_origin,
    bool for_blocklisted_origin,
    base::WeakPtr<PageActionGatingContext> page_action_context,
    base::OnceCallback<void(NoVerdictResult)> callback) {
  if (!user_confirmation_callback_ || destination_origin.opaque()) {
    std::move(callback).Run(
        {.is_allowed = false, .did_prompt_user = false, .bypass_cache = false});
    return;
  }

  user_confirmation_callback_.Run(
      destination_origin, for_blocklisted_origin,
      base::BindOnce(
          &ActorOriginGatingCheckerDelegateIOS::OnUserConfirmationDecision,
          weak_ptr_factory_.GetWeakPtr(), std::move(page_action_context),
          std::move(callback)));
}

void ActorOriginGatingCheckerDelegateIOS::OnUserConfirmationDecision(
    base::WeakPtr<PageActionGatingContext> page_action_context,
    base::OnceCallback<void(NoVerdictResult)> callback,
    UserConfirmationDialogDecision decision) {
  if (page_action_context && page_action_context->is_cancelled) {
    std::move(callback).Run(
        {.is_allowed = false, .did_prompt_user = false, .bypass_cache = true});
    return;
  }
  switch (decision) {
    case UserConfirmationDialogDecision::kDenied:
      std::move(callback).Run({.is_allowed = false,
                               .did_prompt_user = true,
                               .bypass_cache = false});
      return;
    case UserConfirmationDialogDecision::kApprovedByUser:
      if (page_action_context) {
        page_action_context->did_prompt_user = true;
      }
      // `did_prompt_user = true` causes
      // `OriginGatingChecker::OnNoVerdictAnswer` to cache approved origins
      // under `DecisionSource::kCacheWithUserConfirmation`.
      std::move(callback).Run(
          {.is_allowed = true, .did_prompt_user = true, .bypass_cache = false});
      return;
    case UserConfirmationDialogDecision::kAutoApproved:
      // Bypass `kCacheWithUserConfirmation`, which caches by eTLD+1 and would
      // otherwise widen a subdomain-scoped `HostSuffix` to sibling origins.
      // TODO(crbug.com/587946751): Move pre-approved sensitive-site handling
      // into `EvaluateSensitiveUrl()` after crrev.com/c/9020425 lands so
      // uncached redirects also flow through Origin Critic.
      std::move(callback).Run(
          {.is_allowed = true, .did_prompt_user = false, .bypass_cache = true});
      return;
  }
}

void ActorOriginGatingCheckerDelegateIOS::OnNavigationConfirmationDecision(
    base::OnceCallback<void(NoVerdictResult)> callback,
    bool permission_granted) {
  std::move(callback).Run({.is_allowed = permission_granted,
                           .did_prompt_user = false,
                           .bypass_cache = false});
}
}  // namespace actor
