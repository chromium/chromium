// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/loader/referrer_utils.h"

#include <array>
#include <set>
#include <string>
#include <utility>

#include "net/url_request/url_request_job.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace blink {
namespace {

constexpr std::array<network::mojom::ReferrerPolicy, 8> kAllPolicies = {
    network::mojom::ReferrerPolicy::kAlways,
    network::mojom::ReferrerPolicy::kNoReferrerWhenDowngrade,
    network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin,
    network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin,
    network::mojom::ReferrerPolicy::kOrigin,
    network::mojom::ReferrerPolicy::kSameOrigin,
    network::mojom::ReferrerPolicy::kStrictOrigin,
    network::mojom::ReferrerPolicy::kNever,
};

struct ReferrerTestCase {
  const char* description;
  const char* referrer;
  const char* destination;
};

constexpr ReferrerTestCase kReferrerTestCases[] = {
    {"same-origin", "https://a.example/path?query", "https://a.example/target"},
    {"cross-origin", "https://a.example/path?query",
     "https://b.example/target"},
    {"secure to insecure", "https://a.example/path?query",
     "http://b.example/target"},
    {"insecure same-origin", "http://a.example/path?query",
     "http://a.example/target"},
    {"insecure cross-origin", "http://a.example/path?query",
     "http://b.example/target"},
};

// Computes the referrer URL string (`""`, `"https://a.example/"`, or
// `"https://a.example/path?query"`) actually sent for `test_case` under
// `policy`.
std::string ComputeReferrer(network::mojom::ReferrerPolicy policy,
                            const ReferrerTestCase& test_case) {
  return net::URLRequestJob::ComputeReferrerForPolicy(
             network::ReferrerPolicyForUrlRequest(policy),
             GURL(test_case.referrer), GURL(test_case.destination))
      .spec();
}

TEST(DefaultNetReferrerPolicyTest, IsCorrect) {
  EXPECT_EQ(blink::ReferrerUtils::GetDefaultNetReferrerPolicy(),
            net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN);
}

// The restricted policy never reveals more than either input in the actual
// referrer computation: the referrer string sent under `restricted_policy`
// (`""`, `"https://a.example/"`, or `"https://a.example/path?query"`) is a
// prefix of the referrer string sent under `a` and of that sent under `b`.
TEST(ReferrerUtilsTest, RestrictReferrerPolicyDoesNotRevealMore) {
  for (network::mojom::ReferrerPolicy a : kAllPolicies) {
    for (network::mojom::ReferrerPolicy b : kAllPolicies) {
      const network::mojom::ReferrerPolicy restricted_policy =
          ReferrerUtils::RestrictReferrerPolicy(a, b);
      for (const ReferrerTestCase& test_case : kReferrerTestCases) {
        SCOPED_TRACE(testing::Message()
                     << "a=" << a << " b=" << b
                     << " restricted_policy=" << restricted_policy
                     << " test_case=" << test_case.description);
        const std::string restricted_referrer =
            ComputeReferrer(restricted_policy, test_case);
        EXPECT_THAT(ComputeReferrer(a, test_case),
                    ::testing::StartsWith(restricted_referrer));
        EXPECT_THAT(ComputeReferrer(b, test_case),
                    ::testing::StartsWith(restricted_referrer));
      }
    }
  }
}

// The following three tests and `RestrictReferrerPolicyMatchesHasseDiagram`
// together check that `RestrictReferrerPolicy()` is the meet of the order drawn
// in the Hasse diagram in the implementation comment of
// `RestrictReferrerPolicy()` in `referrer_utils.cc`.

TEST(ReferrerUtilsTest, RestrictReferrerPolicyIsCommutative) {
  for (network::mojom::ReferrerPolicy a : kAllPolicies) {
    for (network::mojom::ReferrerPolicy b : kAllPolicies) {
      SCOPED_TRACE(testing::Message() << "a=" << a << " b=" << b);
      EXPECT_EQ(ReferrerUtils::RestrictReferrerPolicy(a, b),
                ReferrerUtils::RestrictReferrerPolicy(b, a));
    }
  }
}

TEST(ReferrerUtilsTest, RestrictReferrerPolicyIsAssociative) {
  for (network::mojom::ReferrerPolicy a : kAllPolicies) {
    for (network::mojom::ReferrerPolicy b : kAllPolicies) {
      for (network::mojom::ReferrerPolicy c : kAllPolicies) {
        SCOPED_TRACE(testing::Message()
                     << "a=" << a << " b=" << b << " c=" << c);
        EXPECT_EQ(ReferrerUtils::RestrictReferrerPolicy(
                      ReferrerUtils::RestrictReferrerPolicy(a, b), c),
                  ReferrerUtils::RestrictReferrerPolicy(
                      a, ReferrerUtils::RestrictReferrerPolicy(b, c)));
      }
    }
  }
}

TEST(ReferrerUtilsTest, RestrictReferrerPolicyIsIdempotent) {
  for (network::mojom::ReferrerPolicy a : kAllPolicies) {
    SCOPED_TRACE(testing::Message() << "a=" << a);
    EXPECT_EQ(a, ReferrerUtils::RestrictReferrerPolicy(a, a));
  }
}

// `p <= q` in the order whose meet is `RestrictReferrerPolicy()`.
bool IsAtMost(network::mojom::ReferrerPolicy p,
              network::mojom::ReferrerPolicy q) {
  return ReferrerUtils::RestrictReferrerPolicy(p, q) == p;
}

// Removing the transitive relations from `IsAtMost()` leaves exactly the lines
// of the Hasse diagram in the implementation comment of
// `RestrictReferrerPolicy()`.
TEST(ReferrerUtilsTest, RestrictReferrerPolicyMatchesHasseDiagram) {
  using enum network::mojom::ReferrerPolicy;
  // {upper, lower} for each line of the Hasse diagram.
  const std::set<
      std::pair<network::mojom::ReferrerPolicy, network::mojom::ReferrerPolicy>>
      kExpectedLines = {
          {kAlways, kNoReferrerWhenDowngrade},
          {kAlways, kOriginWhenCrossOrigin},
          {kNoReferrerWhenDowngrade, kStrictOriginWhenCrossOrigin},
          {kOriginWhenCrossOrigin, kStrictOriginWhenCrossOrigin},
          {kOriginWhenCrossOrigin, kOrigin},
          {kStrictOriginWhenCrossOrigin, kSameOrigin},
          {kStrictOriginWhenCrossOrigin, kStrictOrigin},
          {kOrigin, kStrictOrigin},
          {kSameOrigin, kNever},
          {kStrictOrigin, kNever},
      };

  std::set<
      std::pair<network::mojom::ReferrerPolicy, network::mojom::ReferrerPolicy>>
      lines;
  for (network::mojom::ReferrerPolicy upper : kAllPolicies) {
    for (network::mojom::ReferrerPolicy lower : kAllPolicies) {
      if (lower == upper || !IsAtMost(lower, upper)) {
        continue;
      }
      bool is_transitive = false;
      for (network::mojom::ReferrerPolicy middle : kAllPolicies) {
        if (middle != lower && middle != upper && IsAtMost(lower, middle) &&
            IsAtMost(middle, upper)) {
          is_transitive = true;
        }
      }
      if (!is_transitive) {
        lines.emplace(upper, lower);
      }
    }
  }
  EXPECT_EQ(kExpectedLines, lines);
}

TEST(ReferrerUtilsTest, RestrictReferrerPolicyResolvesDefault) {
  const network::mojom::ReferrerPolicy default_policy =
      ReferrerUtils::MojoReferrerPolicyResolveDefault(
          network::mojom::ReferrerPolicy::kDefault);
  ASSERT_NE(network::mojom::ReferrerPolicy::kDefault, default_policy);
  for (network::mojom::ReferrerPolicy other : kAllPolicies) {
    SCOPED_TRACE(testing::Message() << "other=" << other);
    EXPECT_EQ(ReferrerUtils::RestrictReferrerPolicy(default_policy, other),
              ReferrerUtils::RestrictReferrerPolicy(
                  network::mojom::ReferrerPolicy::kDefault, other));
    EXPECT_EQ(ReferrerUtils::RestrictReferrerPolicy(other, default_policy),
              ReferrerUtils::RestrictReferrerPolicy(
                  other, network::mojom::ReferrerPolicy::kDefault));
  }
  EXPECT_EQ(default_policy, ReferrerUtils::RestrictReferrerPolicy(
                                network::mojom::ReferrerPolicy::kDefault,
                                network::mojom::ReferrerPolicy::kDefault));
}

}  // namespace
}  // namespace blink
