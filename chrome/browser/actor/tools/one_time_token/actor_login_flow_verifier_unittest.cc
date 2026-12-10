// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/one_time_token/actor_login_flow_verifier.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/strings/to_string.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_login_context.h"
#include "chrome/test/base/testing_profile.h"
#include "components/affiliations/core/browser/domain_matching/domain_relation_checker.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

class ActorLoginFlowVerifierTest : public testing::Test {
 public:
  ActorLoginFlowVerifierTest() : ActorLoginFlowVerifierTest(true) {}
  ~ActorLoginFlowVerifierTest() override = default;

  void SetUp() override {
    profile_ = TestingProfile::Builder().Build();
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents_, GURL("https://example.com"));
    verifier_ =
        std::make_unique<ActorLoginFlowVerifier>(fake_affiliation_service_);
  }

  content::RenderFrameHost* main_rfh() {
    return web_contents_->GetPrimaryMainFrame();
  }

  base::OnceCallback<std::optional<autofill::ActorLoginContext>()>
  MakeConsumeContextCallback(
      std::optional<autofill::ActorLoginContext> context) {
    return base::BindOnce(
        [](std::optional<autofill::ActorLoginContext> ctx) { return ctx; },
        std::move(context));
  }

  // Runs the verifier for a login that was filled into a same-site subframe
  // (`login.example.com`) of the main frame (`portal.example.com`). The OTP
  // form is in that subframe if `otp_in_login_subframe` is true, and in the
  // main frame otherwise.
  ActorLoginFlowVerifier::Result VerifySubframeLoginFlow(
      bool should_use_strong_matching,
      bool otp_in_login_subframe) {
    const url::Origin main_origin =
        url::Origin::Create(GURL("https://portal.example.com"));
    const url::Origin login_iframe_origin =
        url::Origin::Create(GURL("https://login.example.com"));
    const content::FrameTreeNodeId main_frame_id =
        main_rfh()->GetFrameTreeNodeId();
    const content::FrameTreeNodeId login_iframe_id(101);
    base::flat_map<content::FrameTreeNodeId, int> navigations_per_frame = {
        {main_frame_id, 0}};
    if (otp_in_login_subframe) {
      navigations_per_frame.insert({login_iframe_id, 1});
    }
    autofill::ActorLoginContext context(main_origin, login_iframe_origin,
                                        should_use_strong_matching,
                                        std::move(navigations_per_frame));

    base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
    verifier_->VerifyIsActorLoginFlow(
        otp_in_login_subframe ? login_iframe_id : main_frame_id,
        /*otp_frame_origin=*/
        otp_in_login_subframe ? login_iframe_origin : main_origin,
        /*main_frame_origin=*/main_origin, /*context_origin=*/main_origin,
        login_iframe_origin, should_use_strong_matching,
        MakeConsumeContextCallback(std::move(context)), future.GetCallback());
    return future.Get();
  }

 protected:
  explicit ActorLoginFlowVerifierTest(bool verify_login_form_origin) {
    feature_list_.InitWithFeatureState(kActorOtpVerifyLoginFormOrigin,
                                       verify_login_form_origin);
  }

  // Declared before `task_environment_` so that it outlives the threads.
  base::test::ScopedFeatureList feature_list_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  affiliations::FakeAffiliationService fake_affiliation_service_;
  std::unique_ptr<ActorLoginFlowVerifier> verifier_;
};

// Runs the tests with `kActorOtpVerifyLoginFormOrigin` disabled.
class ActorLoginFlowVerifierFlagDisabledTest
    : public ActorLoginFlowVerifierTest {
 public:
  ActorLoginFlowVerifierFlagDisabledTest()
      : ActorLoginFlowVerifierTest(false) {}
};

TEST_F(ActorLoginFlowVerifierTest, NullContext_ReturnsNoActorLoginContext) {
  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), std::nullopt, std::nullopt,
      /*should_use_strong_matching=*/false,
      MakeConsumeContextCallback(std::nullopt), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kNoActorLoginContext);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       NullLoginFormOrigin_ReturnsNoActorLoginContext) {
  // The context is valid, so only the missing `login_form_origin` can cause
  // `kNoActorLoginContext`.
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), std::nullopt,
      /*should_use_strong_matching=*/false,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kNoActorLoginContext);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

// With the kill switch disabled, a missing `login_form_origin` is ignored and
// the OTP frame is checked against the main frame origin (the old behavior).
TEST_F(ActorLoginFlowVerifierFlagDisabledTest,
       NullLoginFormOrigin_FlagDisabled_ReturnsExactAllowed) {
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), std::nullopt,
      /*should_use_strong_matching=*/false,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kExactMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       NullContextAfterCheck_ReturnsNoActorLoginContext) {
  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      MakeConsumeContextCallback(std::nullopt), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kNoActorLoginContext);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       FrameNotInContext_ReturnsFrameNotInLoginContext) {
  autofill::ActorLoginContext context(main_rfh()->GetLastCommittedOrigin(),
                                      main_rfh()->GetLastCommittedOrigin(),
                                      /*should_use_strong_matching=*/false,
                                      /*navigations_per_frame=*/{});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kFrameNotInLoginContext);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       TooManyNavigations_ReturnsAllFramesHaveTooManyNavigations) {
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 2}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kAllFramesHaveTooManyNavigations);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest, SameOrigin_ReturnsExactMatchAllowed) {
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kExactMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest, OtpFrameOriginMismatch_ReturnsNoMatch) {
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://other-domain.com")),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kNoMatch);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       AffiliatedOrigin_ReturnsAffiliatedMatchAllowed) {
  affiliations::AffiliatedFacets group = {
      affiliations::Facet(
          affiliations::FacetURI::FromCanonicalSpec("https://example.com")),
      affiliations::Facet(
          affiliations::FacetURI::FromCanonicalSpec("https://affiliated.com"))};
  fake_affiliation_service_.AddAffiliationGroup(group);
  autofill::ActorLoginContext context(
      url::Origin::Create(GURL("https://affiliated.com")),
      url::Origin::Create(GURL("https://affiliated.com")),
      /*should_use_strong_matching=*/true,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(), main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kAffiliatedMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       PslMatch_WeakMatchingAllowed_ReturnsPslMatchAllowed) {
  autofill::ActorLoginContext context(
      url::Origin::Create(GURL("https://b.example.com")),
      url::Origin::Create(GURL("https://b.example.com")),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://a.example.com")),
      url::Origin::Create(GURL("https://b.example.com")), context_origin,
      login_form_origin, should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kPslMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       PslMatch_StrongMatchingRequired_ReturnsPslMatchDisallowed) {
  autofill::ActorLoginContext context(
      url::Origin::Create(GURL("https://b.example.com")),
      url::Origin::Create(GURL("https://b.example.com")),
      /*should_use_strong_matching=*/true,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://a.example.com")),
      url::Origin::Create(GURL("https://b.example.com")), context_origin,
      login_form_origin, should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(), ActorLoginFlowVerifier::Result::kPslMatchDisallowed);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       GroupedOrigin_ReturnsGroupedOrOtherMismatch) {
  affiliations::GroupedFacets group;
  // push_back is preferred over emplace_back: https://abseil.io/tips/112
  group.facets.push_back(affiliations::Facet(
      affiliations::FacetURI::FromCanonicalSpec("https://example.com")));
  group.facets.push_back(affiliations::Facet(
      affiliations::FacetURI::FromCanonicalSpec("https://grouped.com")));
  fake_affiliation_service_.AddGroupedFacets(group);
  autofill::ActorLoginContext context(
      main_rfh()->GetLastCommittedOrigin(),
      main_rfh()->GetLastCommittedOrigin(),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://grouped.com")),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kGroupedOrOtherMismatch);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       MainFramePslMatch_ReturnsMainFrameOriginMismatch) {
  autofill::ActorLoginContext context(
      url::Origin::Create(GURL("https://b.example.com")),
      url::Origin::Create(GURL("https://b.example.com")),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://b.example.com")),
      url::Origin::Create(GURL("https://a.example.com")), context_origin,
      login_form_origin, should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kMainFrameOriginMismatch);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

TEST_F(ActorLoginFlowVerifierTest,
       MainFrameGroupedOrigin_ReturnsMainFrameOriginMismatch) {
  affiliations::GroupedFacets group;
  group.facets.emplace_back(
      affiliations::FacetURI::FromCanonicalSpec("https://example.com"));
  group.facets.emplace_back(
      affiliations::FacetURI::FromCanonicalSpec("https://grouped.com"));
  fake_affiliation_service_.AddGroupedFacets(group);
  autofill::ActorLoginContext context(
      url::Origin::Create(GURL("https://grouped.com")),
      url::Origin::Create(GURL("https://grouped.com")),
      /*should_use_strong_matching=*/false,
      /*navigations_per_frame=*/{{main_rfh()->GetFrameTreeNodeId(), 1}});
  url::Origin context_origin = context.origin;
  url::Origin login_form_origin = context.login_form_origin;
  bool should_use_strong_matching = context.should_use_strong_matching;

  base::test::TestFuture<ActorLoginFlowVerifier::Result> future;
  verifier_->VerifyIsActorLoginFlow(
      main_rfh()->GetFrameTreeNodeId(),
      url::Origin::Create(GURL("https://grouped.com")),
      main_rfh()->GetLastCommittedOrigin(), context_origin, login_form_origin,
      should_use_strong_matching,
      MakeConsumeContextCallback(std::move(context)), future.GetCallback());

  EXPECT_EQ(future.Get(),
            ActorLoginFlowVerifier::Result::kMainFrameOriginMismatch);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(future.Get()));
}

// With the kill switch disabled, the OTP frame is checked against the main
// frame origin where the login started (the old behavior), so a main-frame OTP
// is an exact match even though the credential was filled into a PSL-matched
// subframe.
TEST_F(
    ActorLoginFlowVerifierFlagDisabledTest,
    SubframeLoginStrongMatching_WeakMatchNotAllowed_FlagDisabled_MainFrameOtpExactMatch_ReturnsExactAllowed) {
  const ActorLoginFlowVerifier::Result result = VerifySubframeLoginFlow(
      /*should_use_strong_matching=*/true, /*otp_in_login_subframe=*/false);

  EXPECT_EQ(result, ActorLoginFlowVerifier::Result::kExactMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(result));
}

TEST_F(
    ActorLoginFlowVerifierTest,
    SubframeLoginStrongMatching_WeakMatchNotAllowed_MainFrameOtpPslMatch_ReturnsPslDisallowed) {
  const ActorLoginFlowVerifier::Result result = VerifySubframeLoginFlow(
      /*should_use_strong_matching=*/true, /*otp_in_login_subframe=*/false);

  EXPECT_EQ(result, ActorLoginFlowVerifier::Result::kPslMatchDisallowed);
  EXPECT_FALSE(ActorLoginFlowVerifier::IsSuccess(result));
}

TEST_F(
    ActorLoginFlowVerifierTest,
    SubframeLoginWeakMatching_WeakMatchAllowed_MainFrameOtpPslMatch_ReturnsPslAllowed) {
  const ActorLoginFlowVerifier::Result result = VerifySubframeLoginFlow(
      /*should_use_strong_matching=*/false, /*otp_in_login_subframe=*/false);

  EXPECT_EQ(result, ActorLoginFlowVerifier::Result::kPslMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(result));
}

TEST_F(
    ActorLoginFlowVerifierTest,
    SubframeLoginStrongMatching_WeakMatchNotAllowed_SubframeOtpExactMatch_ReturnsExactAllowed) {
  const ActorLoginFlowVerifier::Result result = VerifySubframeLoginFlow(
      /*should_use_strong_matching=*/true, /*otp_in_login_subframe=*/true);

  EXPECT_EQ(result, ActorLoginFlowVerifier::Result::kExactMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(result));
}

TEST_F(
    ActorLoginFlowVerifierTest,
    SubframeLoginStrongMatching_WeakMatchNotAllowed_MainFrameOtpAffiliated_ReturnsAffiliatedAllowed) {
  fake_affiliation_service_.AddAffiliationGroup({
      affiliations::Facet(affiliations::FacetURI::FromCanonicalSpec(
          "https://portal.example.com")),
      affiliations::Facet(affiliations::FacetURI::FromCanonicalSpec(
          "https://login.example.com")),
  });

  const ActorLoginFlowVerifier::Result result = VerifySubframeLoginFlow(
      /*should_use_strong_matching=*/true, /*otp_in_login_subframe=*/false);

  EXPECT_EQ(result, ActorLoginFlowVerifier::Result::kAffiliatedMatchAllowed);
  EXPECT_TRUE(ActorLoginFlowVerifier::IsSuccess(result));
}

TEST(ActorLoginFlowVerifierResultTest, StreamOutput) {
  using Result = ActorLoginFlowVerifier::Result;
  EXPECT_EQ(base::ToString(Result::kExactMatchAllowed), "ExactMatchAllowed");
  EXPECT_EQ(base::ToString(Result::kAffiliatedMatchAllowed),
            "AffiliatedMatchAllowed");
  EXPECT_EQ(base::ToString(Result::kPslMatchAllowed), "PslMatchAllowed");
  EXPECT_EQ(base::ToString(Result::kNoActorLoginContext),
            "NoActorLoginContext");
  EXPECT_EQ(base::ToString(Result::kFrameNotInLoginContext),
            "FrameNotInLoginContext");
  EXPECT_EQ(base::ToString(Result::kAllFramesHaveTooManyNavigations),
            "AllFramesHaveTooManyNavigations");
  EXPECT_EQ(base::ToString(Result::kNoMatch), "NoMatch");
  EXPECT_EQ(base::ToString(Result::kPslMatchDisallowed), "PslMatchDisallowed");
  EXPECT_EQ(base::ToString(Result::kGroupedOrOtherMismatch),
            "GroupedOrOtherMismatch");
  EXPECT_EQ(base::ToString(Result::kMainFrameOriginMismatch),
            "MainFrameOriginMismatch");
}

}  // namespace actor
