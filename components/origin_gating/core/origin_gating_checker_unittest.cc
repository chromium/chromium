// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/origin_gating/core/origin_gating_checker.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gtest_util.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/origin_gating/core/decision.h"
#include "components/origin_gating/core/decision_attribution.h"
#include "components/origin_gating/core/decision_source.h"
#include "components/origin_gating/core/gateable_event.h"
#include "components/origin_gating/core/gating_decision.h"
#include "components/origin_gating/core/origin_gating_cache.h"
#include "components/origin_gating/core/origin_gating_configuration.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

using ::testing::_;
using ::testing::AllOf;
using ::testing::ExplainMatchResult;
using ::testing::Field;
using ::testing::FieldsAre;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::Pointer;
using ::testing::Return;
using ::testing::WithArg;

namespace origin_gating {
namespace {

using DecisionWithMetadata =
    OriginGatingChecker::Delegate::DecisionWithMetadata;
using GatingFuture =
    base::test::TestFuture<std::unique_ptr<GatingDecisionContext>,
                           GatingDecision>;

GateableEvent MakeNavigationResponse(std::string_view source,
                                     std::string_view destination) {
  return GateableEvent(NavigationResponseEvent{
      .source = GURL(source), .destination = GURL(destination)});
}

enum class TestCustomPredicate {
  kCustom1,
  kCustom2,
};

enum class OtherTestCustomPredicate {
  kOtherCustom1,
  kOtherCustom2,
};

MATCHER_P2(GatingDecisionIs, is_allowed, attribution, "") {
  return ExplainMatchResult(
      AllOf(Field("is_allowed", &GatingDecision::is_allowed, is_allowed),
            Field("attribution", &GatingDecision::attribution, attribution)),
      arg, result_listener);
}

enum class CheckerTestTool {
  kClick = 1,
  kNavigate = 2,
};

}  // namespace

template <>
const CustomPredicateDomain
    CustomPredicateDomain::kInstance<TestCustomPredicate>{};

template <>
const CustomPredicateDomain&
    CustomPredicateDomain::kInstance<OtherTestCustomPredicate>{};

template <>
const ToolDomain ToolDomain::kInstance<CheckerTestTool>{};

namespace {

TaskPolicyConfig::Rule ClicksAllowedRule() {
  return TaskPolicyConfig::Rule(
      /*navigation_sources=*/{},
      /*resources=*/{TaskPolicyConfig::Rule::Resource::kSession},
      /*allowed_tools=*/{ClientTool(CheckerTestTool::kClick)});
}

TaskPolicyConfig::Rule NavigationAllowedRule() {
  return TaskPolicyConfig::Rule(
      /*navigation_sources=*/{},
      /*resources=*/{TaskPolicyConfig::Rule::Resource::kSession},
      /*allowed_tools=*/{ClientTool(CheckerTestTool::kNavigate)});
}

class MockDelegate : public OriginGatingChecker::Delegate {
 public:
  MockDelegate() = default;
  ~MockDelegate() override = default;

  MOCK_METHOD(void,
              DoesOriginRequireUserConfirmation,
              (GatingDecisionContext * context,
               const GateableEvent& event,
               DoesOriginRequireUserConfirmationCallback callback),
              (const, override));
  MOCK_METHOD(void,
              EvaluateEnterprisePolicy,
              (const GURL& destination,
               EvaluateEnterprisePolicyCallback callback),
              (const, override));
  MOCK_METHOD(void,
              OnNoVerdict,
              (GatingDecisionContext * context,
               const GateableEvent& event,
               bool requires_user_confirmation,
               base::OnceCallback<void(NoVerdictResult)> callback),
              (override));

  base::WeakPtr<MockDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockDelegate> weak_ptr_factory_{this};
};

struct LifetimeContext : public GatingDecisionContext {
  explicit LifetimeContext(bool* alive) : alive(alive) { *alive = true; }
  ~LifetimeContext() override { *alive = false; }
  raw_ptr<bool> alive;
};

class OriginGatingCheckerTest : public ::testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_;
  NiceMock<MockDelegate> delegate_;

  void SetUpDelegateExpectations(const GateableEvent& event,
                                 bool requires_user_confirmation,
                                 bool is_allowed,
                                 bool did_prompt_user) {
    EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
        .WillOnce(base::test::RunOnceCallback<2>(requires_user_confirmation));

    EXPECT_CALL(delegate_, OnNoVerdict(_, event, requires_user_confirmation, _))
        .WillOnce(base::test::RunOnceCallback<3>(
            OriginGatingChecker::Delegate::NoVerdictResult{
                .is_allowed = is_allowed, .did_prompt_user = did_prompt_user}));
  }

  std::unique_ptr<OriginGatingChecker> CreateChecker(
      std::vector<PredicateConfiguration> predicates,
      OriginGatingConfiguration::CacheScope cache_scope =
          OriginGatingConfiguration::CacheScope::kOrigin) {
    return OriginGatingChecker::CreateForTesting(
        delegate_.GetWeakPtr(),
        OriginGatingConfiguration(std::move(predicates), cache_scope));
  }

  GatingDecision ComputeGatingDecisionAndVerifyAsynchrony(
      OriginGatingChecker& checker,
      std::unique_ptr<GatingDecisionContext> context,
      GateableEvent event) {
    GatingFuture future;
    checker.ComputeGatingDecision(std::move(context), std::move(event),
                                  future.GetCallback());

    EXPECT_FALSE(future.IsReady());
    return future.Get<1>();
  }
};

TEST_F(OriginGatingCheckerTest, FallsBack_Allowed_NoPrompt) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, FallsBack_Allowed_WithPrompt) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/true);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, FallsBack_Blocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, FallsBack_Blocked_WithPrompt) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/true,
                            /*is_allowed=*/false,
                            /*did_prompt_user=*/true);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

class TestGatingContext : public GatingDecisionContext {
 public:
  explicit TestGatingContext(int val) : value(val) {}
  ~TestGatingContext() override = default;
  int value;
};

TEST_F(OriginGatingCheckerTest, PlumbsContext) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  auto context = std::make_unique<TestGatingContext>(42);
  GatingDecisionContext* expected_context_ptr = context.get();

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             expected_context_ptr,
                             GateableEvent(NavigationResponseEvent{
                                 .source = source, .destination = destination}),
                             _))
      .WillOnce(base::test::RunOnceCallback<2>(true));

  EXPECT_CALL(delegate_,
              OnNoVerdict(expected_context_ptr,
                          GateableEvent(NavigationResponseEvent{
                              .source = source, .destination = destination}),
                          /*requires_user_confirmation=*/true, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true, .did_prompt_user = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, std::move(context),
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowSameOrigin_ShortCircuits) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowSameOrigin,
            {GateableEvent::kNavigationRequest,
             GateableEvent::kNavigationResponse}}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com/page1");
  GURL destination("https://example.com/page2");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kAllowSameOrigin));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowSameOrigin_NoDecision_FallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowSameOrigin,
            {GateableEvent::kNavigationRequest,
             GateableEvent::kNavigationResponse}}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_ForbidNonLocalhostIpAddress_Blocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kForbidNonLocalhostIpAddress,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://192.168.1.1/page");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kForbidNonLocalhostIpAddress));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_ForbidNonLocalhostIpAddress_Ipv4LocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kForbidNonLocalhostIpAddress,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://127.0.0.1/page");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_ForbidNonLocalhostIpAddress_Ipv6LocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kForbidNonLocalhostIpAddress,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://[::1]/page");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_ForbidNonLocalhostIpAddress_NoDecision_FallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kForbidNonLocalhostIpAddress,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_HttpsFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_HttpBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kRequireHttpsOrLocalhost));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_DomainLocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://localhost/page");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_Ipv4LocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://127.0.0.1/page");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_Ipv6LocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://[::1]/page");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_NonHttpLocalhostBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("file://localhost/tmp");

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kRequireHttpsOrLocalhost));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrLocalhost_InvalidHttpsUrlBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL invalid_https("https://example.com:9999999");
  ASSERT_FALSE(invalid_https.is_valid());
  ASSERT_TRUE(invalid_https.SchemeIs(url::kHttpsScheme));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = invalid_https})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kRequireHttpsOrLocalhost));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrHttp_HttpsFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrHttp, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrHttp_HttpFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrHttp, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrHttp_NonWebSchemeBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrHttp, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("file:///tmp/file");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kRequireHttpsOrHttp));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_RequireHttpsOrHttp_InvalidHttpUrlBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kRequireHttpsOrHttp, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL invalid_http("http://example.com:9999999");
  ASSERT_FALSE(invalid_http.is_valid());
  ASSERT_TRUE(invalid_http.SchemeIsHTTPOrHTTPS());

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = invalid_http})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kRequireHttpsOrHttp));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowHttpLocalhost_HttpLocalhostAllowed) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowHttpLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://localhost/path");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kAllowHttpLocalhost));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowHttpLocalhost_InvalidHttpLocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowHttpLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL invalid_localhost("http://localhost:9999999");
  ASSERT_FALSE(invalid_localhost.is_valid());
  ASSERT_TRUE(invalid_localhost.SchemeIsHTTPOrHTTPS());

  SetUpDelegateExpectations(
      GateableEvent(NavigationResponseEvent{.source = source,
                                            .destination = invalid_localhost}),
      /*requires_user_confirmation=*/false,
      /*is_allowed=*/false,
      /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{
              .source = source, .destination = invalid_localhost})),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowHttpLocalhost_NonHttpSchemeFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowHttpLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("ws://localhost/path");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowHttpLocalhost_NonLocalhostFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowHttpLocalhost, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("http://foo.com/path");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowAboutBlank_AboutBlankAllowed) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowAboutBlank, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("about:blank");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kAllowAboutBlank));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_AllowAboutBlank_NonBlankFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowAboutBlank, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_NoConfigFallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kBlockByTaskPolicyConfig, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_NavigationAllowed) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowByTaskPolicyConfig, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Configure the slot on the checker.
  checker->task_policy_config_slot().Assign(TaskPolicyConfig(
      {{
          {TaskPolicyConfig::Location(TaskPolicyConfig::Wildcard()),
           NavigationAllowedRule()},
      }},
      ClientTool(CheckerTestTool::kNavigate)));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  // Since it is explicitly allowed, we don't query the delegate for user
  // confirmation or no-verdict (it does not fall back).
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kAllowByTaskPolicyConfig));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_NavigationBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kBlockByTaskPolicyConfig, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Set an empty config which blocks all navigations.
  checker->task_policy_config_slot().Assign(TaskPolicyConfig());

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kBlockByTaskPolicyConfig));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_PageActionAllowed) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kAllowByTaskPolicyConfig, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Configure the slot to allow actuation.
  checker->task_policy_config_slot().Assign(TaskPolicyConfig(
      {{
          {TaskPolicyConfig::Location(TaskPolicyConfig::Wildcard()),
           ClicksAllowedRule()},
      }},
      ClientTool(CheckerTestTool::kNavigate)));

  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  // Use page action event.
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(PageActionEvent{
                      .destination = destination,
                      .tool = ClientTool(CheckerTestTool::kClick)})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kAllowByTaskPolicyConfig));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_PageActionBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kBlockByTaskPolicyConfig, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Set an empty config which blocks all actuations.
  checker->task_policy_config_slot().Assign(TaskPolicyConfig());

  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(PageActionEvent{
                      .destination = destination,
                      .tool = ClientTool(CheckerTestTool::kClick)})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kBlockByTaskPolicyConfig));
}

// TaskPolicyConfig usage doesn't necessarily preclude blockage by other
// predicates, even if the task policy config predicate is listed first in the
// predicate order.
TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_InterleavedPredicates) {
  const GURL kAllowedByConfigAndListSite("https://allowedbyboth.com");
  const GURL kBlockedByConfigAndListSite("https://blockedbyboth.com");
  const GURL kAllowedByConfigIgnoredByListSite("https://allowedbyconfig.com");
  const GURL kBlockedByConfigSite("https://blockedbyconfig.com");
  const GURL kBlockedByListSite("https://blockedbylist.com");

  CustomPredicate custom(
      base::BindLambdaForTesting(
          [&](GatingDecisionContext*, const GateableEvent& event) -> Decision {
            const GURL& destination = event.destination();
            if (destination == kAllowedByConfigAndListSite) {
              return Decision::kAllowed;
            }
            if (destination == kBlockedByConfigSite ||
                destination == kAllowedByConfigIgnoredByListSite) {
              return Decision::kNoDecision;
            }
            if (destination == kBlockedByConfigAndListSite ||
                destination == kBlockedByListSite) {
              return Decision::kBlocked;
            }
            NOTREACHED();
          }),
      TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kBlockByTaskPolicyConfig,
               GateableEventSet::All()},
              {custom, GateableEventSet::All()},
              {DecisionSource::kAllowByTaskPolicyConfig,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  checker->task_policy_config_slot().Assign(TaskPolicyConfig(
      /*location_rules=*/
      {
          // Allowed on the below sites, blocked elsewhere.
          {TaskPolicyConfig::Location(
               net::SchemefulSite(kAllowedByConfigAndListSite)),
           NavigationAllowedRule()},
          {TaskPolicyConfig::Location(
               net::SchemefulSite(kAllowedByConfigIgnoredByListSite)),
           NavigationAllowedRule()},
          {TaskPolicyConfig::Location(net::SchemefulSite(kBlockedByListSite)),
           NavigationAllowedRule()},
      },
      ClientTool(CheckerTestTool::kNavigate)));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(
              NavigationResponseEvent{.source = kBlockedByListSite,
                                      .destination = kBlockedByListSite})),
      GatingDecisionIs(/*is_allowed*/ false, TestCustomPredicate::kCustom1));
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = kBlockedByConfigSite,
                      .destination = kBlockedByConfigSite})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kBlockByTaskPolicyConfig));
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = kAllowedByConfigIgnoredByListSite,
                      .destination = kAllowedByConfigIgnoredByListSite})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kAllowByTaskPolicyConfig));
  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{
              .source = kAllowedByConfigAndListSite,
              .destination = kAllowedByConfigAndListSite})),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom1));
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = kBlockedByConfigAndListSite,
                      .destination = kBlockedByConfigAndListSite})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kBlockByTaskPolicyConfig));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_TaskPolicyConfig_PageActionToolGating) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kBlockByTaskPolicyConfig,
               GateableEventSet::All()},
              {DecisionSource::kAllowByTaskPolicyConfig,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Configure the slot to allow kClick tool only.
  checker->task_policy_config_slot().Assign(TaskPolicyConfig(
      {{
          {TaskPolicyConfig::Location(TaskPolicyConfig::Wildcard()),
           TaskPolicyConfig::Rule(
               /*navigation_sources=*/{},
               /*resources=*/{TaskPolicyConfig::Rule::Resource::kSession},
               /*allowed_tools=*/{ClientTool(CheckerTestTool::kClick)})},
      }},
      ClientTool(CheckerTestTool::kNavigate)));

  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  // Allowed tool: kClick
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(PageActionEvent{
                      .destination = destination,
                      .tool = ClientTool(CheckerTestTool::kClick)})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kAllowByTaskPolicyConfig));

  // Blocked tool: kNavigate
  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(PageActionEvent{
                      .destination = destination,
                      .tool = ClientTool(CheckerTestTool::kNavigate)})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kBlockByTaskPolicyConfig));
}

TEST_F(OriginGatingCheckerTest, BuiltInPredicate_EnterprisePolicy_Allowed) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
           {DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  GateableEvent event(
      NavigationResponseEvent{.source = source, .destination = destination});

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(DecisionWithMetadata{
          .decision = Decision::kAllowed, .bypass_cache = true}));
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kEnterprisePolicy));

  // With bypass_cache set, the allow decision must not be persisted. A
  // subsequent evaluation where enterprise policy makes no decision should miss
  // the cache and fall back to the delegate.
  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          DecisionWithMetadata{.decision = Decision::kNoDecision}));
  SetUpDelegateExpectations(event,
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_EnterprisePolicy_Allowed_PersistsCache) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
           {DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  GateableEvent event(
      NavigationResponseEvent{.source = source, .destination = destination});

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(DecisionWithMetadata{
          .decision = Decision::kAllowed, .bypass_cache = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kEnterprisePolicy));

  // Without bypass_cache, the allow decision must be persisted. A subsequent
  // evaluation where enterprise policy makes no decision should hit the cache.
  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          DecisionWithMetadata{.decision = Decision::kNoDecision}));
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
      .WillOnce(
          base::test::RunOnceCallback<2>(/*requires_user_confirmation=*/false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true,
                       DecisionSource::kCacheWithoutUserConfirmation));
}

TEST_F(
    OriginGatingCheckerTest,
    BuiltInPredicate_EnterprisePolicy_Allowed_DoesNotPersistCacheWithoutCachePredicate) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kEnterprisePolicy, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(DecisionWithMetadata{
          .decision = Decision::kAllowed, .bypass_cache = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kEnterprisePolicy));
  // Without a cache predicate in the configuration, the allow decision must not
  // be persisted to the cache even when bypass_cache is false.
  OriginGatingCache::SizeMetrics metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 0u);
  EXPECT_EQ(metrics.confirmed_list_size, 0u);
}

TEST_F(OriginGatingCheckerTest, BuiltInPredicate_EnterprisePolicy_Blocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kEnterprisePolicy, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          DecisionWithMetadata{.decision = Decision::kBlocked}));
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ false,
                               DecisionSource::kEnterprisePolicy));
}

TEST_F(OriginGatingCheckerTest,
       BuiltInPredicate_EnterprisePolicy_NoDecision_FallsBack) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kEnterprisePolicy, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(destination, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          DecisionWithMetadata{.decision = Decision::kNoDecision}));
  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, AsyncCustomPredicate_Allowed_ShortCircuits) {
  CustomPredicate custom(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent& event,
                             base::OnceCallback<void(Decision)> callback) {
        EXPECT_THAT(event.source(),
                    testing::Pointee(GURL("https://example.com")));
        EXPECT_EQ(event.destination(), GURL("https://foo.com"));
        std::move(callback).Run(Decision::kAllowed);
      }),
      TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom1));
}

TEST_F(OriginGatingCheckerTest,
       CustomPredicate_AttributionDoesNotMatchDifferentEnumTypeWithSameValue) {
  CustomPredicate custom(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&) {
        return Decision::kAllowed;
      }),
      TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GatingDecision decision = ComputeGatingDecisionAndVerifyAsynchrony(
      *checker, nullptr,
      GateableEvent(
          NavigationResponseEvent{.source = GURL("https://example.com"),
                                  .destination = GURL("https://foo.com")}));

  EXPECT_THAT(decision, GatingDecisionIs(/*is_allowed*/ true,
                                         TestCustomPredicate::kCustom1));
  EXPECT_EQ(decision.attribution.CustomPredicateId<TestCustomPredicate>(),
            TestCustomPredicate::kCustom1);

  EXPECT_NE(decision.attribution, OtherTestCustomPredicate::kOtherCustom1);
  EXPECT_CHECK_DEATH(
      decision.attribution.CustomPredicateId<OtherTestCustomPredicate>());
}

TEST_F(OriginGatingCheckerTest,
       AsyncCustomPredicate_NoDecision_FallsBackToDelegate) {
  CustomPredicate custom(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&,
                             base::OnceCallback<void(Decision)> callback) {
        std::move(callback).Run(Decision::kNoDecision);
      }),
      TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, SyncCustomPredicate_Allowed_ShortCircuits) {
  CustomPredicate custom(
      base::BindRepeating(
          [](GatingDecisionContext*, const GateableEvent& event) {
            EXPECT_THAT(event.source(),
                        testing::Pointee(GURL("https://example.com")));
            EXPECT_EQ(event.destination(), GURL("https://foo.com"));
            return Decision::kAllowed;
          }),
      TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom2));
}

TEST_F(OriginGatingCheckerTest,
       SyncCustomPredicate_NoDecision_FallsBackToDelegate) {
  CustomPredicate custom(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&) {
        return Decision::kNoDecision;
      }),
      TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  SetUpDelegateExpectations(GateableEvent(NavigationResponseEvent{
                                .source = source, .destination = destination}),
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/true,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       CacheHit_UserConfirmedOrigin_ShortCircuitsImmediately) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kCacheWithUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  url::Origin destination_origin = url::Origin::Create(destination);

  checker->AllowNavigationTo(destination_origin, /*is_user_confirmed=*/true);

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kCacheWithUserConfirmation));
}

TEST_F(
    OriginGatingCheckerTest,
    CacheHit_UserConfirmedOrigin_SameSiteSubdomain_ShortCircuitsEvenWithOriginScope) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kCacheWithUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://sub.foo.com");
  url::Origin confirmed_origin = url::Origin::Create(GURL("https://foo.com"));

  checker->AllowNavigationTo(confirmed_origin, /*is_user_confirmed=*/true);

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kCacheWithUserConfirmation));
}

TEST_F(OriginGatingCheckerTest,
       CacheMiss_NonConfirmedOrigin_SensitiveDestination_QueriesDelegate) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kCacheWithUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  url::Origin destination_origin = url::Origin::Create(destination);

  checker->AllowNavigationTo(destination_origin, /*is_user_confirmed=*/false);

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(NavigationResponseEvent{
                                 .source = source, .destination = destination}),
                             _))
      .WillOnce(
          base::test::RunOnceCallback<2>(/*requires_user_confirmation=*/true));

  EXPECT_CALL(delegate_,
              OnNoVerdict(_,
                          GateableEvent(NavigationResponseEvent{
                              .source = source, .destination = destination}),
                          /*requires_user_confirmation=*/true, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true, .did_prompt_user = true}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest,
       CacheHit_NonConfirmedOrigin_NonSensitiveDestination_ShortCircuits) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kCacheWithUserConfirmation,
               GateableEventSet::All()},
              {DecisionSource::kCacheWithoutUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  url::Origin destination_origin = url::Origin::Create(destination);

  checker->AllowNavigationTo(destination_origin, /*is_user_confirmed=*/false);

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(NavigationResponseEvent{
                                 .source = source, .destination = destination}),
                             _))
      .WillOnce(
          base::test::RunOnceCallback<2>(/*requires_user_confirmation=*/false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(NavigationResponseEvent{
                      .source = source, .destination = destination})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kCacheWithoutUserConfirmation));
}

TEST_F(OriginGatingCheckerTest,
       CacheWithoutUserConfirmation_PageAction_ShortCircuits) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kCacheWithoutUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL destination("https://foo.com");
  url::Origin destination_origin = url::Origin::Create(destination);

  checker->AllowNavigationTo(destination_origin, /*is_user_confirmed=*/false);

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(PageActionEvent{
                                 .destination = destination,
                                 .tool = ClientTool(CheckerTestTool::kClick)}),
                             _))
      .WillOnce(
          base::test::RunOnceCallback<2>(/*requires_user_confirmation=*/false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(ComputeGatingDecisionAndVerifyAsynchrony(
                  *checker, nullptr,
                  GateableEvent(PageActionEvent{
                      .destination = destination,
                      .tool = ClientTool(CheckerTestTool::kClick)})),
              GatingDecisionIs(/*is_allowed*/ true,
                               DecisionSource::kCacheWithoutUserConfirmation));
}

TEST_F(OriginGatingCheckerTest, PredicateSkipped_WhenEventNotApplicable) {
  // A custom predicate that would allow, but is restricted to kPageAction only.
  CustomPredicate page_action_only(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&,
                             base::OnceCallback<void(Decision)> callback) {
        std::move(callback).Run(Decision::kAllowed);
      }),
      TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {page_action_only, {GateableEvent::kPageAction}},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  // For a navigation-request event the predicate is skipped, so the checker
  // falls back to the delegate.
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(NavigationRequestEvent{
                                 .source = source, .destination = destination}),
                             _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_,
              OnNoVerdict(_,
                          GateableEvent(NavigationRequestEvent{
                              .source = source, .destination = destination}),
                          false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = false, .did_prompt_user = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationRequestEvent{.source = source,
                                               .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, PredicateRuns_WhenEventApplicable) {
  CustomPredicate page_action_only(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&,
                             base::OnceCallback<void(Decision)> callback) {
        std::move(callback).Run(Decision::kAllowed);
      }),
      TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {page_action_only, {GateableEvent::kPageAction}},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(
              PageActionEvent{.destination = destination,
                              .tool = ClientTool(CheckerTestTool::kClick)})),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom2));
}

TEST_F(OriginGatingCheckerTest, EventReachesPredicateAndDelegate) {
  // The custom predicate returns kNoDecision so evaluation reaches the
  // delegate, allowing us to assert the event is threaded through both hops.
  CustomPredicate observing_predicate(
      base::BindRepeating([](GatingDecisionContext*, const GateableEvent&,
                             base::OnceCallback<void(Decision)> callback) {
        std::move(callback).Run(Decision::kNoDecision);
      }),
      TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{observing_predicate, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(PageActionEvent{
                                 .destination = destination,
                                 .tool = ClientTool(CheckerTestTool::kClick)}),
                             _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_,
              OnNoVerdict(_,
                          GateableEvent(PageActionEvent{
                              .destination = destination,
                              .tool = ClientTool(CheckerTestTool::kClick)}),
                          false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true, .did_prompt_user = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(
              PageActionEvent{.destination = destination,
                              .tool = ClientTool(CheckerTestTool::kClick)})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, BypassCache_SuppressesCacheWrite) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  GateableEvent event(
      NavigationResponseEvent{.source = source, .destination = destination});

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, event, false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true,
              .did_prompt_user = false,
              .bypass_cache = true}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
  // The allow decision must not have been persisted. A subsequent evaluation
  // should miss the cache and fall back to the delegate.
  SetUpDelegateExpectations(event,
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, NoBypassCache_PersistsCacheWrite) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  GateableEvent event(
      NavigationResponseEvent{.source = source, .destination = destination});

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, event, false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true,
              .did_prompt_user = false,
              .bypass_cache = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
  // The allow decision must have been persisted. A subsequent evaluation should
  // hit the cache.
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ true,
                       DecisionSource::kCacheWithoutUserConfirmation));
}

TEST_F(OriginGatingCheckerTest,
       NoVerdict_Allowed_DoesNotPersistCacheWithoutCachePredicate) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(
                             _,
                             GateableEvent(NavigationResponseEvent{
                                 .source = source, .destination = destination}),
                             _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_,
              OnNoVerdict(_,
                          GateableEvent(NavigationResponseEvent{
                              .source = source, .destination = destination}),
                          false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = true,
              .did_prompt_user = false,
              .bypass_cache = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          GateableEvent(NavigationResponseEvent{.source = source,
                                                .destination = destination})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
  // Without a cache predicate in the configuration, the allow decision must not
  // be persisted to the cache even when bypass_cache is false.
  OriginGatingCache::SizeMetrics metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 0u);
  EXPECT_EQ(metrics.confirmed_list_size, 0u);
}

TEST_F(OriginGatingCheckerTest,
       AllowNavigationTo_DoesNotPersistCacheWithoutCachePredicate) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {}, OriginGatingConfiguration::CacheScope::kOrigin));

  url::Origin destination_origin = url::Origin::Create(GURL("https://foo.com"));

  checker->AllowNavigationTo(destination_origin, /*is_user_confirmed=*/true);
  OriginGatingCache::SizeMetrics metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 0u);
  EXPECT_EQ(metrics.confirmed_list_size, 0u);

  checker->AllowNavigationTo({destination_origin});
  metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 0u);
  EXPECT_EQ(metrics.confirmed_list_size, 0u);
}

TEST_F(OriginGatingCheckerTest, GetCacheSizeMetrics) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  OriginGatingCache::SizeMetrics metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 0u);
  EXPECT_EQ(metrics.confirmed_list_size, 0u);

  checker->AllowNavigationTo(url::Origin::Create(GURL("https://foo.com")),
                             /*is_user_confirmed=*/true);
  checker->AllowNavigationTo(url::Origin::Create(GURL("https://bar.com")),
                             /*is_user_confirmed=*/false);

  metrics = checker->GetCacheSizeMetrics();
  EXPECT_EQ(metrics.allow_list_size, 2u);
  EXPECT_EQ(metrics.confirmed_list_size, 1u);
}

TEST_F(OriginGatingCheckerTest, BypassCache_IgnoredWhenBlocked) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  GURL source("https://example.com");
  GURL destination("https://foo.com");
  GateableEvent event(
      NavigationResponseEvent{.source = source, .destination = destination});

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, event, _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, event, false, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          OriginGatingChecker::Delegate::NoVerdictResult{
              .is_allowed = false,
              .did_prompt_user = false,
              .bypass_cache = false}));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
  // A blocked decision is never persisted regardless of bypass_cache. A
  // subsequent evaluation should miss the cache and fall back to the delegate.
  SetUpDelegateExpectations(event,
                            /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false,
                            /*did_prompt_user=*/false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
}

TEST_F(OriginGatingCheckerTest, DelegateDestroyedBeforeEvaluation) {
  auto delegate = std::make_unique<NiceMock<MockDelegate>>();
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate->GetWeakPtr(),
      OriginGatingConfiguration(
          {{DecisionSource::kCacheWithoutUserConfirmation,
            GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  // Destroy the delegate before computing decision.
  delegate.reset();

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  // If the delegate was destroyed, the callback is not executed.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest, SyncCustomPredicate_DestroysChecker) {
  std::unique_ptr<OriginGatingChecker> checker;
  bool custom1_called = false;
  bool custom2_called = false;
  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            custom1_called = true;
                            checker.reset();
                            return Decision::kNoDecision;
                          }),
                          TestCustomPredicate::kCustom1);
  CustomPredicate custom2(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            custom2_called = true;
                            return Decision::kAllowed;
                          }),
                          TestCustomPredicate::kCustom2);
  checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {custom1, GateableEventSet::All()},
              {custom2, GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_TRUE(custom1_called);
  EXPECT_FALSE(custom2_called);
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       SyncCustomPredicate_DestroysCheckerAfterDecision) {
  std::unique_ptr<OriginGatingChecker> checker;
  bool custom1_called = false;
  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            custom1_called = true;
                            checker.reset();
                            return Decision::kAllowed;
                          }),
                          TestCustomPredicate::kCustom1);
  checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom1, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_TRUE(custom1_called);
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       SyncCustomPredicate_DestroysDelegateBeforeEnterprisePolicy) {
  auto delegate = std::make_unique<NiceMock<MockDelegate>>();
  bool custom1_called = false;
  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            custom1_called = true;
                            delegate.reset();
                            return Decision::kNoDecision;
                          }),
                          TestCustomPredicate::kCustom1);
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate->GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {custom1, GateableEventSet::All()},
              {DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_TRUE(custom1_called);
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       SyncCustomPredicate_DestroysDelegateAfterDecision) {
  auto delegate = std::make_unique<NiceMock<MockDelegate>>();
  bool custom1_called = false;
  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            custom1_called = true;
                            delegate.reset();
                            return Decision::kAllowed;
                          }),
                          TestCustomPredicate::kCustom1);
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate->GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom1, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_TRUE(custom1_called);
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       AsyncCustomPredicate_SynchronousCallbackDoesNotReenter) {
  bool context_alive = false;
  bool in_custom1 = false;
  bool custom2_called = false;

  CustomPredicate custom1(base::BindLambdaForTesting(
                              [&](GatingDecisionContext*, const GateableEvent&,
                                  base::OnceCallback<void(Decision)> callback) {
                                in_custom1 = true;
                                std::move(callback).Run(Decision::kNoDecision);
                                EXPECT_FALSE(custom2_called);
                                EXPECT_TRUE(context_alive);
                                in_custom1 = false;
                              }),
                          TestCustomPredicate::kCustom1);
  CustomPredicate custom2(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            EXPECT_FALSE(in_custom1);
                            custom2_called = true;
                            return Decision::kAllowed;
                          }),
                          TestCustomPredicate::kCustom2);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {custom1, GateableEventSet::All()},
              {custom2, GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, std::make_unique<LifetimeContext>(&context_alive),
          GateableEvent(NavigationResponseEvent{
              .source = GURL("https://example.com"),
              .destination = GURL("https://destination.com")})),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom2));
  EXPECT_TRUE(custom2_called);
}

TEST_F(OriginGatingCheckerTest,
       DelegateCallbacks_SynchronousInvocationDoesNotReenter) {
  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
              {DecisionSource::kCacheWithoutUserConfirmation,
               GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  bool context_alive = false;
  bool in_delegate_call = false;
  bool does_require_confirmation_called = false;
  bool on_no_verdict_called = false;

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(_, _))
      .WillOnce(
          [&](const GURL&,
              OriginGatingChecker::Delegate::EvaluateEnterprisePolicyCallback
                  callback) {
            EXPECT_FALSE(in_delegate_call);
            in_delegate_call = true;
            std::move(callback).Run(
                {.decision = Decision::kNoDecision, .bypass_cache = false});
            EXPECT_FALSE(does_require_confirmation_called);
            in_delegate_call = false;
          });
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _))
      .WillOnce([&](GatingDecisionContext*, const GateableEvent&,
                    OriginGatingChecker::Delegate::
                        DoesOriginRequireUserConfirmationCallback callback) {
        EXPECT_FALSE(in_delegate_call);
        in_delegate_call = true;
        does_require_confirmation_called = true;
        std::move(callback).Run(/*requires_user_confirmation=*/false);
        EXPECT_FALSE(on_no_verdict_called);
        EXPECT_TRUE(context_alive);
        in_delegate_call = false;
      });
  EXPECT_CALL(delegate_,
              OnNoVerdict(_, _, /*requires_user_confirmation=*/false, _))
      .WillOnce(
          [&](GatingDecisionContext*, const GateableEvent&, bool,
              base::OnceCallback<void(
                  OriginGatingChecker::Delegate::NoVerdictResult)> callback) {
            EXPECT_FALSE(in_delegate_call);
            in_delegate_call = true;
            on_no_verdict_called = true;
            std::move(callback).Run(
                {.is_allowed = true, .did_prompt_user = true});
            EXPECT_EQ(checker->GetCacheSizeMetrics().confirmed_list_size, 0u);
            EXPECT_TRUE(context_alive);
            in_delegate_call = false;
          });

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, std::make_unique<LifetimeContext>(&context_alive),
          GateableEvent(NavigationResponseEvent{
              .source = GURL("https://example.com"),
              .destination = GURL("https://destination.com")})),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kNoVerdict));
  EXPECT_TRUE(does_require_confirmation_called);
  EXPECT_TRUE(on_no_verdict_called);
  EXPECT_EQ(checker->GetCacheSizeMetrics().confirmed_list_size, 1u);
}

TEST_F(OriginGatingCheckerTest,
       ComputeGatingDecision_DoesNotInvokePredicatesOrDelegateSynchronously) {
  bool sync_predicate_called = false;
  bool enterprise_policy_called = false;
  bool does_require_confirmation_called = false;
  bool on_no_verdict_called = false;

  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            sync_predicate_called = true;
                            return Decision::kNoDecision;
                          }),
                          TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {
              {custom1, GateableEventSet::All()},
              {DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
          },
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(_, _))
      .WillOnce(
          [&](const GURL&,
              OriginGatingChecker::Delegate::EvaluateEnterprisePolicyCallback
                  callback) {
            enterprise_policy_called = true;
            std::move(callback).Run(
                {.decision = Decision::kNoDecision, .bypass_cache = false});
          });
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _))
      .WillOnce([&](GatingDecisionContext*, const GateableEvent&,
                    OriginGatingChecker::Delegate::
                        DoesOriginRequireUserConfirmationCallback callback) {
        does_require_confirmation_called = true;
        std::move(callback).Run(/*requires_user_confirmation=*/false);
      });
  EXPECT_CALL(delegate_,
              OnNoVerdict(_, _, /*requires_user_confirmation=*/false, _))
      .WillOnce(
          [&](GatingDecisionContext*, const GateableEvent&, bool,
              base::OnceCallback<void(
                  OriginGatingChecker::Delegate::NoVerdictResult)> callback) {
            on_no_verdict_called = true;
            std::move(callback).Run(
                {.is_allowed = true, .did_prompt_user = false});
          });

  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      nullptr,
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());

  EXPECT_FALSE(sync_predicate_called);
  EXPECT_FALSE(enterprise_policy_called);
  EXPECT_FALSE(does_require_confirmation_called);
  EXPECT_FALSE(on_no_verdict_called);
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(future.Get<1>(), GatingDecisionIs(/*is_allowed*/ true,
                                                DecisionSource::kNoVerdict));
  EXPECT_TRUE(sync_predicate_called);
  EXPECT_TRUE(enterprise_policy_called);
  EXPECT_TRUE(does_require_confirmation_called);
  EXPECT_TRUE(on_no_verdict_called);
}

TEST_F(OriginGatingCheckerTest,
       ComputeGatingDecision_CheckerDestroyedBeforePostedEvaluation) {
  bool sync_predicate_called = false;
  CustomPredicate custom1(base::BindLambdaForTesting([&](GatingDecisionContext*,
                                                         const GateableEvent&) {
                            sync_predicate_called = true;
                            return Decision::kAllowed;
                          }),
                          TestCustomPredicate::kCustom1);

  auto checker = OriginGatingChecker::CreateForTesting(
      delegate_.GetWeakPtr(),
      OriginGatingConfiguration(
          {{custom1, GateableEventSet::All()}},
          OriginGatingConfiguration::CacheScope::kOrigin));

  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation(_, _, _)).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, _, _)).Times(0);

  bool context_alive = false;
  base::test::TestFuture<std::unique_ptr<GatingDecisionContext>, GatingDecision>
      future;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      GateableEvent(NavigationResponseEvent{
          .source = GURL("https://example.com"),
          .destination = GURL("https://destination.com")}),
      future.GetCallback());
  checker.reset();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !context_alive || future.IsReady(); }));
  EXPECT_FALSE(sync_predicate_called);
  EXPECT_FALSE(context_alive);
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       Cancel_DuringAsyncPredicate_DestroysContextAndIgnoresLateCallback) {
  const GateableEvent cancelled_event = MakeNavigationResponse(
      "https://example.com", "https://cancelled.example/");
  const GateableEvent fence_event =
      MakeNavigationResponse("https://example.com", "https://fence.example/");

  base::MockCallback<CustomPredicate::AsyncPredicate> custom1;
  base::MockCallback<CustomPredicate::SyncPredicate> custom2;
  base::test::TestFuture<base::OnceCallback<void(Decision)>> predicate_callback;
  EXPECT_CALL(custom1, Run(_, cancelled_event, _))
      .WillOnce(WithArg<2>(base::test::InvokeFuture(predicate_callback)));
  EXPECT_CALL(custom1, Run(_, fence_event, _))
      .WillOnce(base::test::RunOnceCallback<2>(Decision::kAllowed));
  EXPECT_CALL(custom2, Run).Times(0);
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict).Times(0);

  auto checker = CreateChecker({
      {CustomPredicate(custom1.Get(), TestCustomPredicate::kCustom1),
       GateableEventSet::All()},
      {CustomPredicate(custom2.Get(), TestCustomPredicate::kCustom2),
       GateableEventSet::All()},
  });

  bool context_alive = false;
  GatingFuture cancelled_future;
  base::OnceClosure cancel = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive), cancelled_event,
      cancelled_future.GetCallback());

  auto reply = predicate_callback.Take();
  EXPECT_TRUE(context_alive);

  std::move(cancel).Run();
  EXPECT_FALSE(context_alive);

  // Resolving the cancelled predicate late must neither run subsequent
  // predicates nor invoke the completion callback.
  std::move(reply).Run(Decision::kNoDecision);

  // Run an independent evaluation to completion so any queued continuation from
  // the cancelled evaluation has already executed.
  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, fence_event),
      GatingDecisionIs(/*is_allowed*/ true, TestCustomPredicate::kCustom1));
  EXPECT_FALSE(cancelled_future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       Cancel_DuringEnterprisePolicy_DoesNotCacheAndSuppressesCallback) {
  auto checker = CreateChecker({
      {DecisionSource::kEnterprisePolicy, GateableEventSet::All()},
      {DecisionSource::kCacheWithoutUserConfirmation, GateableEventSet::All()},
  });

  const GateableEvent cancelled_event = MakeNavigationResponse(
      "https://example.com", "https://cancelled.example/");
  const GateableEvent fence_event =
      MakeNavigationResponse("https://example.com", "https://fence.example/");
  base::test::TestFuture<
      OriginGatingChecker::Delegate::EvaluateEnterprisePolicyCallback>
      policy_callback;

  EXPECT_CALL(delegate_,
              EvaluateEnterprisePolicy(cancelled_event.destination(), _))
      .WillOnce(WithArg<1>(base::test::InvokeFuture(policy_callback)));
  EXPECT_CALL(delegate_, EvaluateEnterprisePolicy(fence_event.destination(), _))
      .WillOnce(base::test::RunOnceCallback<1>(DecisionWithMetadata{
          .decision = Decision::kAllowed, .bypass_cache = true}));
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation).Times(0);
  EXPECT_CALL(delegate_, OnNoVerdict).Times(0);

  bool context_alive = false;
  GatingFuture cancelled_future;
  base::OnceClosure cancel = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive), cancelled_event,
      cancelled_future.GetCallback());

  auto reply = policy_callback.Take();
  EXPECT_TRUE(context_alive);

  std::move(cancel).Run();
  EXPECT_FALSE(context_alive);

  std::move(reply).Run({.decision = Decision::kAllowed, .bypass_cache = false});

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, fence_event),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kEnterprisePolicy));
  EXPECT_FALSE(cancelled_future.IsReady());
  EXPECT_EQ(checker->GetCacheSizeMetrics().allow_list_size, 0u);
}

TEST_F(OriginGatingCheckerTest,
       Cancel_DuringDoesOriginRequireUserConfirmation_IgnoresLateCallback) {
  auto checker = CreateChecker({{DecisionSource::kCacheWithoutUserConfirmation,
                                 GateableEventSet::All()}});

  const GateableEvent cancelled_event = MakeNavigationResponse(
      "https://example.com", "https://cancelled.example/");
  const GateableEvent fence_event =
      MakeNavigationResponse("https://example.com", "https://fence.example/");
  base::test::TestFuture<
      OriginGatingChecker::Delegate::DoesOriginRequireUserConfirmationCallback>
      confirm_callback;

  EXPECT_CALL(delegate_,
              DoesOriginRequireUserConfirmation(_, cancelled_event, _))
      .WillOnce(WithArg<2>(base::test::InvokeFuture(confirm_callback)));
  EXPECT_CALL(delegate_, OnNoVerdict(_, cancelled_event, _, _)).Times(0);
  SetUpDelegateExpectations(fence_event, /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false, /*did_prompt_user=*/false);

  bool context_alive = false;
  GatingFuture cancelled_future;
  base::OnceClosure cancel = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive), cancelled_event,
      cancelled_future.GetCallback());

  auto reply = confirm_callback.Take();
  EXPECT_TRUE(context_alive);

  std::move(cancel).Run();
  EXPECT_FALSE(context_alive);

  std::move(reply).Run(false);

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, fence_event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
  EXPECT_FALSE(cancelled_future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       Cancel_DuringOnNoVerdict_DoesNotCacheAndSuppressesCallback) {
  auto checker = CreateChecker(
      {{DecisionSource::kCacheWithUserConfirmation, GateableEventSet::All()}});

  const GateableEvent cancelled_event = MakeNavigationResponse(
      "https://example.com", "https://cancelled.example/");
  const GateableEvent fence_event =
      MakeNavigationResponse("https://example.com", "https://fence.example/");
  base::test::TestFuture<
      base::OnceCallback<void(OriginGatingChecker::Delegate::NoVerdictResult)>>
      no_verdict_callback;

  EXPECT_CALL(delegate_,
              DoesOriginRequireUserConfirmation(_, cancelled_event, _))
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, cancelled_event, false, _))
      .WillOnce(WithArg<3>(base::test::InvokeFuture(no_verdict_callback)));
  SetUpDelegateExpectations(fence_event, /*requires_user_confirmation=*/false,
                            /*is_allowed=*/false, /*did_prompt_user=*/false);

  bool context_alive = false;
  GatingFuture cancelled_future;
  base::OnceClosure cancel = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive), cancelled_event,
      cancelled_future.GetCallback());

  auto reply = no_verdict_callback.Take();
  EXPECT_TRUE(context_alive);

  std::move(cancel).Run();
  EXPECT_FALSE(context_alive);

  std::move(reply).Run({.is_allowed = true, .did_prompt_user = true});

  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(*checker, nullptr, fence_event),
      GatingDecisionIs(/*is_allowed*/ false, DecisionSource::kNoVerdict));
  EXPECT_FALSE(cancelled_future.IsReady());
  EXPECT_EQ(checker->GetCacheSizeMetrics().confirmed_list_size, 0u);
}

TEST_F(OriginGatingCheckerTest,
       Cancel_BeforePostedEvaluationRuns_DestroysContextAndSuppressesCallback) {
  auto checker = CreateChecker({{DecisionSource::kAllowSameOrigin,
                                 {GateableEvent::kNavigationResponse}}});

  bool context_alive = false;
  GatingFuture cancelled_future;
  base::OnceClosure cancel = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      MakeNavigationResponse("https://example.com/a", "https://example.com/b"),
      cancelled_future.GetCallback());

  EXPECT_TRUE(context_alive);
  EXPECT_FALSE(cancelled_future.IsReady());

  std::move(cancel).Run();
  EXPECT_FALSE(context_alive);

  // Run another evaluation to completion as a fence for the cancelled posted
  // evaluation task.
  EXPECT_THAT(
      ComputeGatingDecisionAndVerifyAsynchrony(
          *checker, nullptr,
          MakeNavigationResponse("https://example.com/a",
                                 "https://example.com/c")),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kAllowSameOrigin));
  EXPECT_FALSE(cancelled_future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       Cancel_AfterCompletionOrCheckerDestroyed_IsNoOp) {
  auto checker = CreateChecker({{DecisionSource::kAllowSameOrigin,
                                 {GateableEvent::kNavigationResponse}}});
  const GateableEvent event =
      MakeNavigationResponse("https://example.com/a", "https://example.com/b");

  GatingFuture future;
  base::OnceClosure cancel_after_complete =
      checker->ComputeGatingDecision(nullptr, event, future.GetCallback());
  EXPECT_THAT(
      future.Get<1>(),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kAllowSameOrigin));
  std::move(cancel_after_complete).Run();

  bool context_alive = false;
  GatingFuture destroyed_future;
  base::OnceClosure cancel_after_destroy = checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive), event,
      destroyed_future.GetCallback());
  EXPECT_TRUE(context_alive);

  checker.reset();
  EXPECT_FALSE(context_alive);
  std::move(cancel_after_destroy).Run();
  EXPECT_FALSE(destroyed_future.IsReady());
}

TEST_F(OriginGatingCheckerTest,
       Cancel_ContextDestructorReenteringChecker_IsSafe) {
  struct CallbackOnDestroyContext : public GatingDecisionContext {
    explicit CallbackOnDestroyContext(base::OnceClosure on_destroy)
        : on_destroy(std::move(on_destroy)) {}
    base::ScopedClosureRunner on_destroy;
  };

  auto checker = CreateChecker({{DecisionSource::kAllowSameOrigin,
                                 {GateableEvent::kNavigationResponse}}});
  const GateableEvent event =
      MakeNavigationResponse("https://example.com/a", "https://example.com/b");

  GatingFuture sibling_future;
  base::OnceClosure cancel_sibling = checker->ComputeGatingDecision(
      nullptr, event, sibling_future.GetCallback());

  GatingFuture reentrant_future;
  GatingFuture first_future;
  base::OnceClosure cancel_first = checker->ComputeGatingDecision(
      std::make_unique<CallbackOnDestroyContext>(
          base::BindLambdaForTesting([&]() {
            std::move(cancel_sibling).Run();
            checker->ComputeGatingDecision(
                nullptr,
                MakeNavigationResponse("https://example.com/a",
                                       "https://example.com/c"),
                reentrant_future.GetCallback());
          })),
      event, first_future.GetCallback());

  std::move(cancel_first).Run();

  EXPECT_THAT(
      reentrant_future.Get<1>(),
      GatingDecisionIs(/*is_allowed*/ true, DecisionSource::kAllowSameOrigin));
  EXPECT_FALSE(first_future.IsReady());
  EXPECT_FALSE(sibling_future.IsReady());
}

TEST_F(
    OriginGatingCheckerTest,
    DroppedOnNoVerdictCallback_CleansUpEvaluationAndDropsCompletionCallback) {
  auto checker = CreateChecker({});

  base::test::TestFuture<
      base::OnceCallback<void(OriginGatingChecker::Delegate::NoVerdictResult)>>
      no_verdict_callback;
  EXPECT_CALL(delegate_, DoesOriginRequireUserConfirmation)
      .WillOnce(base::test::RunOnceCallback<2>(false));
  EXPECT_CALL(delegate_, OnNoVerdict(_, _, false, _))
      .WillOnce(WithArg<3>(base::test::InvokeFuture(no_verdict_callback)));

  bool context_alive = false;
  GatingFuture completion_future;
  base::test::TestFuture<void> completion_destroyed;
  checker->ComputeGatingDecision(
      std::make_unique<LifetimeContext>(&context_alive),
      MakeNavigationResponse("https://example.com", "https://foo.com"),
      completion_future.GetCallback().Then(
          base::OnceClosure(base::DoNothingWithBoundArgs(
              base::ScopedClosureRunner(completion_destroyed.GetCallback())))));

  auto reply = no_verdict_callback.Take();
  EXPECT_TRUE(context_alive);
  EXPECT_FALSE(completion_destroyed.IsReady());

  // Dropping the `OnNoVerdict` callback synchronously cleans up the evaluation
  // and drops the completion callback without running it.
  reply.Reset();
  EXPECT_FALSE(context_alive);
  EXPECT_TRUE(completion_destroyed.IsReady());
  EXPECT_FALSE(completion_future.IsReady());
}

}  // namespace
}  // namespace origin_gating
