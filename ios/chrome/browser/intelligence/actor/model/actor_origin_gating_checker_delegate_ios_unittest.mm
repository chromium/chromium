// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_origin_gating_checker_delegate_ios.h"

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/actor/core/actor_switches.h"
#import "components/optimization_guide/core/hints/mock_optimization_guide_decider.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/optimization_guide/core/hints/optimization_metadata.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/origin_gating/core/decision.h"
#import "components/origin_gating/core/gateable_event.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {
namespace {

using DecisionWithMetadata =
    origin_gating::OriginGatingChecker::Delegate::DecisionWithMetadata;
using NoVerdictResult =
    origin_gating::OriginGatingChecker::Delegate::NoVerdictResult;

constexpr std::string_view kSameOriginUrl1 = "https://example.com/path1";
constexpr std::string_view kSameOriginUrl2 = "https://example.com/path2";
constexpr std::string_view kCrossOriginUrl = "https://other.com/path";

// Runs `OnNoVerdict()` for a blocklisted page action on `delegate`, resolves
// the resulting user prompt with `decision`, and returns the verdict.
NoVerdictResult RunBlocklistedPageActionNoVerdict(
    ActorOriginGatingCheckerDelegateIOS& delegate,
    base::test::
        TestFuture<url::Origin, bool, UserConfirmationDialogDecisionCallback>&
            user_prompt_future,
    UserConfirmationDialogDecision decision,
    PageActionGatingContext* context) {
  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      context,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL(kCrossOriginUrl),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      /*requires_user_confirmation=*/true, future.GetCallback());
  auto [prompted_origin, for_blocklisted_origin, decision_callback] =
      user_prompt_future.Take();
  EXPECT_TRUE(for_blocklisted_origin);
  std::move(decision_callback).Run(decision);
  return future.Get();
}

class ActorOriginGatingCheckerDelegateIOSTest : public PlatformTest {
 protected:
  // Returns a delegate backed by `mock_decider_` with hints marked as loaded.
  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS>
  CreateDelegateWithMockDecider() {
    return std::make_unique<ActorOriginGatingCheckerDelegateIOS>(
        null_policy_checker_.GetWeakPtr(), &mock_decider_,
        base::BindRepeating([]() { return true; }),
        /*confirm_navigation_callback=*/base::NullCallback(),
        /*user_confirmation_callback=*/base::NullCallback());
  }

  // Expects a single async `CanApplyOptimization()` query for `url` and
  // resolves it with `decision`.
  void ExpectOptimizationDecision(
      const GURL& url,
      optimization_guide::OptimizationGuideDecision decision) {
    EXPECT_CALL(
        mock_decider_,
        CanApplyOptimization(
            url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
            testing::An<
                optimization_guide::OptimizationGuideDecisionCallback>()))
        .WillOnce(
            [decision](const GURL&, optimization_guide::proto::OptimizationType,
                       optimization_guide::OptimizationGuideDecisionCallback
                           callback) {
              std::move(callback).Run(
                  decision, optimization_guide::OptimizationMetadata());
            });
  }

  // Stubs `mock_decider_` to return `decision` for `kCrossOriginUrl`, and
  // returns a delegate backed by `mock_decider_` with hints marked as loaded.
  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS>
  CreateDelegateWithOptimizationDecision(
      optimization_guide::OptimizationGuideDecision decision) {
    ExpectOptimizationDecision(GURL(kCrossOriginUrl), decision);
    return CreateDelegateWithMockDecider();
  }

  base::test::TaskEnvironment task_environment_;
  NullEnterprisePolicyChecker null_policy_checker_;
  testing::StrictMock<optimization_guide::MockOptimizationGuideDecider>
      mock_decider_;
  ActorOriginGatingCheckerDelegateIOS delegate_{
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      /*user_confirmation_callback=*/base::NullCallback()};
};

// Tests that navigation requests never require user confirmation and
// short-circuit without querying Optimization Guide.
TEST_F(
    ActorOriginGatingCheckerDelegateIOSTest,
    DoesOriginRequireUserConfirmation_NavigationRequests_NeverRequiresConfirmation) {
  EXPECT_CALL(
      mock_decider_,
      CanApplyOptimization(
          testing::_, testing::_,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
      CreateDelegateWithMockDecider();

  base::test::TestFuture<bool> future;
  delegate->DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      future.GetCallback());

  EXPECT_FALSE(future.Get());
}

// Tests that page actions fail open (do not require user confirmation) when no
// Optimization Guide decider is available.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_PageActionsWithoutDecider_FailsOpen) {
  base::test::TestFuture<bool> future;
  delegate_.DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL(kCrossOriginUrl),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      future.GetCallback());

  EXPECT_FALSE(future.Get());
}

// Tests that same-origin navigation responses fail open (do not require user
// confirmation) when no Optimization Guide decider is available.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_SameOriginWithoutDecider_FailsOpen) {
  base::test::TestFuture<bool> future;
  delegate_.DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kSameOriginUrl2)}),
      future.GetCallback());
  EXPECT_FALSE(future.Get());
}

// Tests that cross-origin navigation responses fail open (do not require user
// confirmation) when no Optimization Guide decider is available.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_CrossOriginWithoutDecider_FailsOpen) {
  base::test::TestFuture<bool> future;
  delegate_.DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      future.GetCallback());
  EXPECT_FALSE(future.Get());
}

// Tests that `DoesOriginRequireUserConfirmation()` fails open without querying
// Optimization Guide when the hints component has not loaded yet.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_HintsComponentNotLoaded_FailsOpen) {
  EXPECT_CALL(
      mock_decider_,
      CanApplyOptimization(
          testing::_, testing::_,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(), &mock_decider_,
      base::BindRepeating([]() { return false; }),
      /*confirm_navigation_callback=*/base::NullCallback(),
      /*user_confirmation_callback=*/base::NullCallback());

  base::test::TestFuture<bool> future;
  delegate.DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      future.GetCallback());

  EXPECT_FALSE(future.Get());
}

// Tests that `DoesOriginRequireUserConfirmation()` returns true for a
// navigation response when Optimization Guide flags the URL as sensitive
// (`kFalse`).
TEST_F(
    ActorOriginGatingCheckerDelegateIOSTest,
    DoesOriginRequireUserConfirmation_SensitiveNavigationResponse_RequiresConfirmation) {
  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
      CreateDelegateWithOptimizationDecision(
          optimization_guide::OptimizationGuideDecision::kFalse);

  base::test::TestFuture<bool> future;
  delegate->DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      future.GetCallback());

  EXPECT_TRUE(future.Get());
}

// Tests that `DoesOriginRequireUserConfirmation()` returns true for a page
// action when Optimization Guide flags the URL as sensitive (`kFalse`).
TEST_F(
    ActorOriginGatingCheckerDelegateIOSTest,
    DoesOriginRequireUserConfirmation_SensitivePageAction_RequiresConfirmation) {
  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
      CreateDelegateWithOptimizationDecision(
          optimization_guide::OptimizationGuideDecision::kFalse);

  base::test::TestFuture<bool> future;
  delegate->DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL(kCrossOriginUrl),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      future.GetCallback());

  EXPECT_TRUE(future.Get());
}

// Tests that `DoesOriginRequireUserConfirmation()` returns false when
// Optimization Guide returns `kTrue` or `kUnknown`.
TEST_F(
    ActorOriginGatingCheckerDelegateIOSTest,
    DoesOriginRequireUserConfirmation_OptimizationGuideTrueOrUnknown_ReturnsFalse) {
  for (const auto decision :
       {optimization_guide::OptimizationGuideDecision::kTrue,
        optimization_guide::OptimizationGuideDecision::kUnknown}) {
    SCOPED_TRACE(static_cast<int>(decision));
    std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
        CreateDelegateWithOptimizationDecision(decision);

    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSameOriginUrl1),
            .destination = GURL(kCrossOriginUrl)}),
        future.GetCallback());
    EXPECT_FALSE(future.Get());
    testing::Mock::VerifyAndClearExpectations(&mock_decider_);
  }
}

// Tests that multi-entry `--actor-sensitive-sites` short-circuits matching
// sites (including subdomains) without querying Optimization Guide, never
// prompts for navigation requests, and falls back to Optimization Guide for
// unlisted and opaque/hostless URLs.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_CommandLineSwitch_MatchesSite) {
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kActorSensitiveSites, "about:blank, https://first.example.com, "
                                      ", https://sensitive.example.com");

  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
      CreateDelegateWithMockDecider();

  // Navigation requests never prompt and do not query Optimization Guide, even
  // for a sensitive site.
  {
    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
            .source = GURL(kSameOriginUrl1),
            .destination = GURL("https://sub.sensitive.example.com/login")}),
        future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // First listed site short-circuits without querying Optimization Guide.
  {
    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSameOriginUrl1),
            .destination = GURL("https://first.example.com/account")}),
        future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  // Second listed site (different subdomain) short-circuits without querying
  // Optimization Guide.
  {
    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSameOriginUrl1),
            .destination = GURL("https://sub.sensitive.example.com/login")}),
        future.GetCallback());
    EXPECT_TRUE(future.Get());
  }

  // Unlisted site falls back to Optimization Guide.
  {
    ExpectOptimizationDecision(
        GURL(kCrossOriginUrl),
        optimization_guide::OptimizationGuideDecision::kFalse);
    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSameOriginUrl1),
            .destination = GURL(kCrossOriginUrl)}),
        future.GetCallback());
    EXPECT_TRUE(future.Get());
    testing::Mock::VerifyAndClearExpectations(&mock_decider_);
  }

  // Opaque/hostless URLs do not match `--actor-sensitive-sites` and fall back
  // to Optimization Guide.
  for (const std::string_view opaque_url :
       {"about:blank", "data:text/html,hello"}) {
    SCOPED_TRACE(opaque_url);
    const GURL destination(opaque_url);
    ExpectOptimizationDecision(
        destination, optimization_guide::OptimizationGuideDecision::kUnknown);
    base::test::TestFuture<bool> future;
    delegate->DoesOriginRequireUserConfirmation(
        /*context=*/nullptr,
        origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
            .source = GURL(kSameOriginUrl1), .destination = destination}),
        future.GetCallback());
    EXPECT_FALSE(future.Get());
    testing::Mock::VerifyAndClearExpectations(&mock_decider_);
  }
}

// Tests that localhost URLs short-circuit to requiring confirmation without
// querying Optimization Guide.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       DoesOriginRequireUserConfirmation_Localhost_RequiresConfirmation) {
  EXPECT_CALL(
      mock_decider_,
      CanApplyOptimization(
          testing::_, testing::_,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  std::unique_ptr<ActorOriginGatingCheckerDelegateIOS> delegate =
      CreateDelegateWithMockDecider();

  base::test::TestFuture<bool> future;
  delegate->DoesOriginRequireUserConfirmation(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL("http://localhost:8080/page")}),
      future.GetCallback());
  EXPECT_TRUE(future.Get());
}

// Tests that evaluating enterprise policy with `NullEnterprisePolicyChecker`
// returns `kNoDecision` and bypasses cache.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       EvaluateEnterprisePolicyNullPolicyCheckerReturnsNoDecision) {
  base::test::TestFuture<DecisionWithMetadata> future;
  delegate_.EvaluateEnterprisePolicy(GURL(kSameOriginUrl1),
                                     future.GetCallback());

  const DecisionWithMetadata result = future.Get();
  EXPECT_EQ(result.decision, origin_gating::Decision::kNoDecision);
  EXPECT_TRUE(result.bypass_cache);
}

// Tests that evaluating enterprise policy with a null `WeakPtr` fails closed
// and bypasses cache.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       EvaluateEnterprisePolicyNullWeakPtrFailsClosed) {
  ActorOriginGatingCheckerDelegateIOS delegate_without_policy(
      /*policy_checker=*/nullptr, /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      /*user_confirmation_callback=*/base::NullCallback());

  base::test::TestFuture<DecisionWithMetadata> future;
  delegate_without_policy.EvaluateEnterprisePolicy(GURL(kSameOriginUrl1),
                                                   future.GetCallback());

  const DecisionWithMetadata result = future.Get();
  EXPECT_EQ(result.decision, origin_gating::Decision::kBlocked);
  EXPECT_TRUE(result.bypass_cache);
}

// Tests that evaluating enterprise policy after the policy checker is destroyed
// fails closed and bypasses cache.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       EvaluateEnterprisePolicyDestroyedCheckerFailsClosed) {
  auto policy_checker = std::make_unique<NullEnterprisePolicyChecker>();
  ActorOriginGatingCheckerDelegateIOS delegate(
      policy_checker->GetWeakPtr(), /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      /*user_confirmation_callback=*/base::NullCallback());

  policy_checker.reset();

  base::test::TestFuture<DecisionWithMetadata> future;
  delegate.EvaluateEnterprisePolicy(GURL(kSameOriginUrl1),
                                    future.GetCallback());

  const DecisionWithMetadata result = future.Get();
  EXPECT_EQ(result.decision, origin_gating::Decision::kBlocked);
  EXPECT_TRUE(result.bypass_cache);
}

// Tests that evaluating enterprise policy with an active policy checker maps
// `kNotBlocked`, `kExplicitlyAllowed`, and `kExplicitlyBlocked` to the
// corresponding `origin_gating::Decision` values and bypasses cache.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       EvaluateEnterprisePolicyWithPolicyCheckerMapsDecisions) {
  FakeEnterprisePolicyChecker policy_checker;
  policy_checker.SetDecisionForUrl(
      GURL("https://allowed.example.com"),
      EnterprisePolicyUrlBlockReason::kExplicitlyAllowed);
  policy_checker.SetDecisionForUrl(
      GURL("https://blocked.example.com"),
      EnterprisePolicyUrlBlockReason::kExplicitlyBlocked);
  ActorOriginGatingCheckerDelegateIOS delegate_with_policy(
      policy_checker.GetWeakPtr(), /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      /*user_confirmation_callback=*/base::NullCallback());

  // 1. Unlisted URL -> kNoDecision.
  {
    base::test::TestFuture<DecisionWithMetadata> future;
    delegate_with_policy.EvaluateEnterprisePolicy(
        GURL("https://unlisted.example.com"), future.GetCallback());
    const DecisionWithMetadata result = future.Get();
    EXPECT_EQ(result.decision, origin_gating::Decision::kNoDecision);
    EXPECT_TRUE(result.bypass_cache);
  }

  // 2. Allowlisted URL -> kAllowed.
  {
    base::test::TestFuture<DecisionWithMetadata> future;
    delegate_with_policy.EvaluateEnterprisePolicy(
        GURL("https://allowed.example.com"), future.GetCallback());
    const DecisionWithMetadata result = future.Get();
    EXPECT_EQ(result.decision, origin_gating::Decision::kAllowed);
    EXPECT_TRUE(result.bypass_cache);
  }

  // 3. Blocklisted URL -> kBlocked.
  {
    base::test::TestFuture<DecisionWithMetadata> future;
    delegate_with_policy.EvaluateEnterprisePolicy(
        GURL("https://blocked.example.com"), future.GetCallback());
    const DecisionWithMetadata result = future.Get();
    EXPECT_EQ(result.decision, origin_gating::Decision::kBlocked);
    EXPECT_TRUE(result.bypass_cache);
  }
}

// Tests that `OnNoVerdict()` for navigation requests fails open and bypasses
// the cache.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ForNavigationRequests_FailsOpenAndBypassesCache) {
  base::test::TestFuture<NoVerdictResult> future;
  delegate_.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/true, future.GetCallback());

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_TRUE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` blocks execution without invoking the navigation
// confirmation callback when user confirmation is required.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationRequired_BlocksExecution) {
  bool callback_called = false;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      base::BindRepeating(
          [](bool* out_called, const url::Origin& origin,
             NavigationConfirmationDecisionCallback callback) {
            *out_called = true;
            std::move(callback).Run(/*permission_granted=*/true);
          },
          &callback_called),
      /*user_confirmation_callback=*/base::NullCallback());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/true, future.GetCallback());

  const NoVerdictResult result = future.Get();
  EXPECT_FALSE(callback_called);
  EXPECT_FALSE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` blocks uncached navigation responses even when
// user confirmation is not required.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_NavigationResponseWithoutConfirmation_BlocksExecution) {
  base::test::TestFuture<NoVerdictResult> future;
  delegate_.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/false, future.GetCallback());

  const NoVerdictResult result = future.Get();
  EXPECT_FALSE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` allows page actions when user confirmation is not
// required and seeds `OriginGatingCache` (`bypass_cache` is false).
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_PageActionWithoutConfirmation_AllowsAndSeedsCache) {
  base::test::TestFuture<NoVerdictResult> future;
  delegate_.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::PageActionEvent{
          .destination = GURL(kSameOriginUrl1),
          .tool = origin_gating::ClientTool(ToolType::kClick)}),
      /*requires_user_confirmation=*/false, future.GetCallback());

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` allows execution when the navigation confirmation
// callback approves an uncached cross-origin navigation response.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationApprovedByCritic_AllowsExecution) {
  base::test::TestFuture<url::Origin, NavigationConfirmationDecisionCallback>
      confirmation_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      confirmation_future.GetRepeatingCallback<
          const url::Origin&, NavigationConfirmationDecisionCallback>(),
      /*user_confirmation_callback=*/base::NullCallback());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/false, future.GetCallback());

  auto [confirmed_origin, decision_callback] = confirmation_future.Take();
  EXPECT_EQ(confirmed_origin, url::Origin::Create(GURL(kCrossOriginUrl)));
  std::move(decision_callback).Run(/*permission_granted=*/true);

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` blocks execution when the navigation confirmation
// callback rejects an uncached cross-origin navigation response.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationRejectedByCritic_BlocksExecution) {
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      base::BindRepeating([](const url::Origin& origin,
                             NavigationConfirmationDecisionCallback callback) {
        std::move(callback).Run(/*permission_granted=*/false);
      }),
      /*user_confirmation_callback=*/base::NullCallback());
  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/false, future.GetCallback());
  const NoVerdictResult result = future.Get();
  EXPECT_FALSE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` prompts the user when `requires_user_confirmation`
// is true and sets `did_prompt_user = true` when approved.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationRequired_PromptsUserAndAllowsWhenApproved) {
  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/true, future.GetCallback());

  auto [prompted_origin, for_blocklisted_origin, decision_callback] =
      user_prompt_future.Take();
  EXPECT_EQ(prompted_origin, url::Origin::Create(GURL(kCrossOriginUrl)));
  EXPECT_TRUE(for_blocklisted_origin);
  EXPECT_FALSE(future.IsReady());

  std::move(decision_callback)
      .Run(UserConfirmationDialogDecision::kApprovedByUser);

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_TRUE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` blocks execution and sets `did_prompt_user = true`
// when the user declines the confirmation prompt.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationRequired_PromptsUserAndBlocksWhenDeclined) {
  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/true, future.GetCallback());

  auto [prompted_origin, for_blocklisted_origin, decision_callback] =
      user_prompt_future.Take();
  EXPECT_EQ(prompted_origin, url::Origin::Create(GURL(kCrossOriginUrl)));
  EXPECT_TRUE(for_blocklisted_origin);
  EXPECT_FALSE(future.IsReady());

  std::move(decision_callback).Run(UserConfirmationDialogDecision::kDenied);

  const NoVerdictResult result = future.Get();
  EXPECT_FALSE(result.is_allowed);
  EXPECT_TRUE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` prompts the user for uncached navigation
// responses when `kActorOriginGatingPromptUserForNavigationToNewOriginsParam`
// is enabled, bypassing the Origin Critic callback.
TEST_F(
    ActorOriginGatingCheckerDelegateIOSTest,
    OnNoVerdict_NavigationResponseWithPromptFeatureParam_PromptsUserDirectly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kActorOriginGating,
      {{kActorOriginGatingPromptUserForNavigationToNewOriginsParam, "true"}});

  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      base::BindRepeating(
          [](const url::Origin& origin,
             NavigationConfirmationDecisionCallback callback) { FAIL(); }),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/false, future.GetCallback());

  auto [prompted_origin, for_blocklisted_origin, decision_callback] =
      user_prompt_future.Take();
  EXPECT_EQ(prompted_origin, url::Origin::Create(GURL(kCrossOriginUrl)));
  EXPECT_FALSE(for_blocklisted_origin);

  std::move(decision_callback)
      .Run(UserConfirmationDialogDecision::kApprovedByUser);

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_TRUE(result.did_prompt_user);
  EXPECT_FALSE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` allows execution with `did_prompt_user = false`
// and `bypass_cache = true` when a pre-approved sensitive site is
// auto-approved, avoiding site-wide `kCacheWithUserConfirmation` caching.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdict_ConfirmationRequired_AutoApprovedBypassesCache) {
  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  base::test::TestFuture<NoVerdictResult> future;
  delegate.OnNoVerdict(
      /*context=*/nullptr,
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = GURL(kSameOriginUrl1),
          .destination = GURL(kCrossOriginUrl)}),
      /*requires_user_confirmation=*/true, future.GetCallback());

  auto [prompted_origin, for_blocklisted_origin, decision_callback] =
      user_prompt_future.Take();
  EXPECT_EQ(prompted_origin, url::Origin::Create(GURL(kCrossOriginUrl)));
  EXPECT_TRUE(for_blocklisted_origin);
  EXPECT_FALSE(future.IsReady());

  std::move(decision_callback)
      .Run(UserConfirmationDialogDecision::kAutoApproved);

  const NoVerdictResult result = future.Get();
  EXPECT_TRUE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_TRUE(result.bypass_cache);
}

// Tests that `OnNoVerdict()` for page actions sets `did_prompt_user` on
// `PageActionGatingContext` only when the user interactively approves, and
// leaves it false on `kAutoApproved` and `kDenied`.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       OnNoVerdictPageActionTracksInteractivePromptOnContext) {
  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(),
      /*optimization_guide_decider=*/nullptr,
      /*is_hints_component_loaded_callback=*/base::NullCallback(),
      /*confirm_navigation_callback=*/base::NullCallback(),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  {
    PageActionGatingContext context(/*web_state=*/nullptr);
    NoVerdictResult result = RunBlocklistedPageActionNoVerdict(
        delegate, user_prompt_future,
        UserConfirmationDialogDecision::kApprovedByUser, &context);
    EXPECT_TRUE(result.is_allowed);
    EXPECT_TRUE(context.did_prompt_user);
  }
  {
    PageActionGatingContext context(/*web_state=*/nullptr);
    NoVerdictResult result = RunBlocklistedPageActionNoVerdict(
        delegate, user_prompt_future,
        UserConfirmationDialogDecision::kAutoApproved, &context);
    EXPECT_TRUE(result.is_allowed);
    EXPECT_FALSE(context.did_prompt_user);
  }
  {
    PageActionGatingContext context(/*web_state=*/nullptr);
    NoVerdictResult result = RunBlocklistedPageActionNoVerdict(
        delegate, user_prompt_future, UserConfirmationDialogDecision::kDenied,
        &context);
    EXPECT_FALSE(result.is_allowed);
    EXPECT_FALSE(context.did_prompt_user);
  }
}

// Tests that a cancelled `PageActionGatingContext` skips confirmation lookup
// and fails closed in `OnNoVerdict()` without prompting or caching.
TEST_F(ActorOriginGatingCheckerDelegateIOSTest,
       CancelledPageActionContextFailsClosedWithoutPromptOrCaching) {
  EXPECT_CALL(
      mock_decider_,
      CanApplyOptimization(
          testing::_, testing::_,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  base::test::TestFuture<url::Origin, bool,
                         UserConfirmationDialogDecisionCallback>
      user_prompt_future;
  ActorOriginGatingCheckerDelegateIOS delegate(
      null_policy_checker_.GetWeakPtr(), &mock_decider_,
      base::BindRepeating([]() { return true; }),
      /*confirm_navigation_callback=*/base::NullCallback(),
      user_prompt_future.GetRepeatingCallback<
          const url::Origin&, bool, UserConfirmationDialogDecisionCallback>());

  PageActionGatingContext context(/*web_state=*/nullptr);
  context.is_cancelled = true;

  const origin_gating::GateableEvent event(origin_gating::PageActionEvent{
      .destination = GURL(kCrossOriginUrl),
      .tool = origin_gating::ClientTool(ToolType::kClick)});

  base::test::TestFuture<bool> requires_confirm_future;
  delegate.DoesOriginRequireUserConfirmation(
      &context, event, requires_confirm_future.GetCallback());
  EXPECT_FALSE(requires_confirm_future.Get());

  base::test::TestFuture<NoVerdictResult> no_verdict_future;
  delegate.OnNoVerdict(&context, event, /*requires_user_confirmation=*/true,
                       no_verdict_future.GetCallback());
  const NoVerdictResult result = no_verdict_future.Get();
  EXPECT_FALSE(result.is_allowed);
  EXPECT_FALSE(result.did_prompt_user);
  EXPECT_TRUE(result.bypass_cache);
  EXPECT_FALSE(user_prompt_future.IsReady());
}

}  // namespace
}  // namespace actor
