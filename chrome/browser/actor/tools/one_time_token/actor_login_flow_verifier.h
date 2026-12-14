// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ACTOR_LOGIN_FLOW_VERIFIER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ACTOR_LOGIN_FLOW_VERIFIER_H_

#include <iosfwd>
#include <optional>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_login_context.h"
#include "components/affiliations/core/browser/domain_matching/domain_relation_checker.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "url/origin.h"

namespace affiliations {
class AffiliationService;
}  // namespace affiliations

namespace actor {

// Kill switch for checking the OTP frame origin against the origin of the frame
// where Actor Login filled the password, instead of the main frame origin.
// Enabled by default.
BASE_DECLARE_FEATURE(kActorOtpVerifyLoginFormOrigin);

// Verifies whether an OTP filling attempt corresponds to a valid actor login
// flow.
class ActorLoginFlowVerifier {
 public:
  // LINT.IfChange(ActorLoginFlowVerificationResult)

  // Possible outcomes of VerifyIsActorLoginFlow.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class Result {
    kNoActorLoginContext = 1,
    kFrameNotInLoginContext = 2,
    kAllFramesHaveTooManyNavigations = 3,
    kNoMatch = 4,
    kPslMatchAllowed = 5,
    kPslMatchDisallowed = 6,
    kGroupedOrOtherMismatch = 7,
    kExactMatchAllowed = 8,
    kAffiliatedMatchAllowed = 9,
    kMainFrameOriginMismatch = 10,
    kMaxValue = kMainFrameOriginMismatch,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/one_time_tokens/enums.xml:ActorLoginFlowVerificationResult)

  static constexpr bool IsSuccess(Result result) {
    switch (result) {
      case Result::kExactMatchAllowed:
      case Result::kAffiliatedMatchAllowed:
      case Result::kPslMatchAllowed:
        return true;
      case Result::kNoActorLoginContext:
      case Result::kFrameNotInLoginContext:
      case Result::kAllFramesHaveTooManyNavigations:
      case Result::kNoMatch:
      case Result::kPslMatchDisallowed:
      case Result::kGroupedOrOtherMismatch:
      case Result::kMainFrameOriginMismatch:
        return false;
    }
  }

  explicit ActorLoginFlowVerifier(
      affiliations::AffiliationService& affiliation_service);

  ActorLoginFlowVerifier(const ActorLoginFlowVerifier&) = delete;
  ActorLoginFlowVerifier& operator=(const ActorLoginFlowVerifier&) = delete;

  virtual ~ActorLoginFlowVerifier();

  // Checks if the tool execution corresponds to an actor login's sign in flow.
  // This is used to determine if we can skip the confirmation UI.
  //
  // The verification consists of the following checks:
  // 1. Verify the current main frame origin matches (exact or affiliated) the
  //    main frame origin where the login attempt started (`context_origin`).
  // 2. Verify the target OTP frame origin is related to the filled login form's
  //    origin (`login_form_origin`) via `DomainRelationChecker`, and that the
  //    match strength complies with `should_use_strong_matching` (rejecting
  //    grouped affiliations, and allowing PSL only for weak matching, i.e. when
  //    the credential has no persistent "Always allow" permission and the user
  //    selected it in the credential prompt during this run).
  // 3. Verify the target OTP frame was tracked during the login attempt
  //    (checked via `navigations_per_frame` in `ActorLoginContext`).
  // 4. Verify that no tracked login frames have navigated more than once
  //    (multiple redirects likely exit the sign-in flow).
  virtual void VerifyIsActorLoginFlow(
      content::FrameTreeNodeId otp_frame_id,
      const url::Origin& otp_frame_origin,
      const url::Origin& main_frame_origin,
      std::optional<url::Origin> context_origin,
      std::optional<url::Origin> login_form_origin,
      bool should_use_strong_matching,
      base::OnceCallback<std::optional<autofill::ActorLoginContext>()>
          consume_context_callback,
      base::OnceCallback<void(Result)> callback);

 private:
  void OnMainFrameOriginMatchEvaluated(
      content::FrameTreeNodeId otp_frame_id,
      const url::Origin& otp_frame_origin,
      const url::Origin& context_origin,
      std::optional<url::Origin> login_form_origin,
      bool should_use_strong_matching,
      base::OnceCallback<std::optional<autofill::ActorLoginContext>()>
          consume_context_callback,
      base::OnceCallback<void(Result)> callback,
      std::optional<affiliations::MatchType> match_type);

  void OnOtpFrameOriginMatchEvaluated(
      content::FrameTreeNodeId otp_frame_id,
      bool should_use_strong_matching,
      base::OnceCallback<std::optional<autofill::ActorLoginContext>()>
          consume_context_callback,
      base::OnceCallback<void(Result)> callback,
      std::optional<affiliations::MatchType> match_type);

  affiliations::DomainRelationChecker domain_relation_checker_;
  base::WeakPtrFactory<ActorLoginFlowVerifier> weak_ptr_factory_{this};
};

std::ostream& operator<<(std::ostream& os,
                         ActorLoginFlowVerifier::Result result);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ACTOR_LOGIN_FLOW_VERIFIER_H_
