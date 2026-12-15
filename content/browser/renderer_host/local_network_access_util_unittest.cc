// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/local_network_access_util.h"

#include <array>
#include <ostream>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/command_line.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/common/features.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/cross_origin_embedder_policy.mojom.h"
#include "services/network/public/mojom/document_isolation_policy.mojom.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {
namespace {

using AddressSpace = network::mojom::IPAddressSpace;
using RequestContext = LocalNetworkAccessRequestContext;
using Policy = network::mojom::LocalNetworkAccessRequestPolicy;

using ::testing::ElementsAreArray;

// Self-descriptive constants for `is_web_secure_context`.
constexpr bool kNonSecure = false;
constexpr bool kSecure = true;

// Input arguments to `DeriveLocalNetworkAccessRequestPolicy()`.
struct DerivePolicyInput {
  bool is_web_secure_context;
  AddressSpace address_space;
  RequestContext request_context;
};

std::string_view RequestContextToStringPiece(RequestContext request_context) {
  switch (request_context) {
    case RequestContext::kSubresource:
      return "subresource";
    case RequestContext::kWorker:
      return "worker";
    case RequestContext::kMainFrameNavigation:
      return "main-frame-navigation";
    case RequestContext::kSubframeNavigation:
      return "subframe-navigation";
    case RequestContext::kFencedFrameNavigation:
      return "fenced-frame-navigation";
    case RequestContext::kNoStatePrefetch:
      return "no-state-prefetch";
    case RequestContext::kNavigationalPreloading:
      return "navigational-preloading";
  }
}

// For ease of debugging.
std::ostream& operator<<(std::ostream& out, const DerivePolicyInput& input) {
  return out << "{ " << input.address_space << ", "
             << (input.is_web_secure_context ? "secure" : "non-secure") << ", "
             << ", " << RequestContextToStringPiece(input.request_context)
             << " }";
}

Policy DerivePolicy(DerivePolicyInput input) {
  return DeriveLocalNetworkAccessRequestPolicy(
      input.address_space, input.is_web_secure_context, input.request_context);
}

// Maps inputs to their default output (all feature flags left untouched).
// NOTE: This is a vector of pairs so that iteration occurs in the same order
// as construction to allow easier maintenance (and we only ever iterate through
// all entries in the tests.)
std::vector<std::pair<DerivePolicyInput, Policy>> DefaultPolicyMap() {
  return {
      //
      // `RequestContext::kSubresource`
      //
      {
          {kNonSecure, AddressSpace::kUnknown, RequestContext::kSubresource},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kSubresource},
          Policy::kWarn,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kSubresource},
          Policy::kWarn,
      },
      {
          {kNonSecure, AddressSpace::kLoopback, RequestContext::kSubresource},
          Policy::kWarn,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kSubresource},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kSubresource},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kSubresource},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kSubresource},
          Policy::kAllow,
      },
      //
      // `RequestContext::kWorker`
      //
      {
          {kNonSecure, AddressSpace::kUnknown, RequestContext::kWorker},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kWorker},
          Policy::kWarn,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kWorker},
          Policy::kWarn,
      },
      {
          {kNonSecure, AddressSpace::kLoopback, RequestContext::kWorker},
          Policy::kWarn,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kWorker},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kWorker},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kWorker},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kWorker},
          Policy::kAllow,
      },
      //
      // `RequestContext::kMainFrameNavigation`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      //
      // `RequestContext::kNoStatePrefetch`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kNoStatePrefetch},
          Policy::kAllow,
      },
      //
      // `RequestContext::kNavigationalPreloading`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kNavigationalPreloading},
          Policy::kAllow,
      },
  };
}

// Maps inputs to their output when LocalNetworkAccessChecks is enabled.
std::vector<std::pair<DerivePolicyInput, Policy>> LNAPolicyMap() {
  return {
      //
      // `RequestContext::kSubresource`
      //
      {
          {kNonSecure, AddressSpace::kUnknown, RequestContext::kSubresource},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kSubresource},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kSubresource},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback, RequestContext::kSubresource},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kSubresource},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kSubresource},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kSubresource},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kSubresource},
          Policy::kPermissionBlock,
      },
      //
      // `RequestContext::kWorker`
      //
      {
          {kNonSecure, AddressSpace::kUnknown, RequestContext::kWorker},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kWorker},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kWorker},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback, RequestContext::kWorker},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kWorker},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kWorker},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kWorker},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kWorker},
          Policy::kPermissionBlock,
      },
      //
      // `RequestContext::kMainFrameNavigation`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kPublic,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kMainFrameNavigation},
          Policy::kAllow,
      },
      //
      // `RequestContext::kSubframeNavigation`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kSubframeNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kSubframeNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kSubframeNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kSubframeNavigation},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kSubframeNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kSubframeNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kSubframeNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kSubframeNavigation},
          Policy::kPermissionBlock,
      },
      //
      // `RequestContext::kFencedFrameNavigation`
      //
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kFencedFrameNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kFencedFrameNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kFencedFrameNavigation},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kFencedFrameNavigation},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kFencedFrameNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kPublic,
           RequestContext::kFencedFrameNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLocal,
           RequestContext::kFencedFrameNavigation},
          Policy::kPermissionBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kFencedFrameNavigation},
          Policy::kPermissionBlock,
      },
      //
      // `RequestContext::kNoStatePrefetch`
      //
      // Requests made on behalf of a no-state prefetch have no visible
      // document, so there is no surface for a permission prompt; they are
      // blocked outright, regardless of the secure context bit.
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kPublic, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kLocal, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback, RequestContext::kNoStatePrefetch},
          Policy::kBlock,
      },
      //
      // `RequestContext::kNavigationalPreloading`
      //
      // Navigational preloading fetches a document that the user has not
      // navigated to yet, so there is no surface for a permission prompt.
      // Requests are blocked outright, regardless of the secure context bit.
      {
          {kNonSecure, AddressSpace::kUnknown,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kPublic,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLocal,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kNonSecure, AddressSpace::kLoopback,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kUnknown,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kPublic,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kLocal,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
      {
          {kSecure, AddressSpace::kLoopback,
           RequestContext::kNavigationalPreloading},
          Policy::kBlock,
      },
  };
}

std::vector<std::pair<DerivePolicyInput, Policy>> AllAllowMap() {
  std::vector<std::pair<DerivePolicyInput, Policy>> result = DefaultPolicyMap();
  for (auto& entry : result) {
    entry.second = Policy::kAllow;
  }
  return result;
}

// Runs `DerivePolicy()` on each DerivePolicyInput and compares the result to
// the expected value.
void TestPolicyMap(
    const std::vector<std::pair<DerivePolicyInput, Policy>>& expected) {
  for (const auto& [input, policy] : expected) {
    EXPECT_EQ(DerivePolicy(input), policy) << input;
  }
}

TEST(LocalNetworkAccessUtilTest, DerivePolicyLocalNetworkAccessDiabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      network::features::kLocalNetworkAccessChecks);
  TestPolicyMap(DefaultPolicyMap());
}

TEST(LocalNetworkAccessUtilTest, DerivePolicyDisableWebSecurity) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableWebSecurity);

  TestPolicyMap(AllAllowMap());
}

// Test the configuration in LNA blocking mode.
TEST(LocalNetworkAccessUtilTest, DerivePolicyLocalNetworkAccess) {
  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params["LocalNetworkAccessChecksWarn"] = "false";
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kLocalNetworkAccessChecks, params);

  std::vector<std::pair<DerivePolicyInput, Policy>> expected = LNAPolicyMap();
  TestPolicyMap(expected);
}

// Test the configuration in LNA blocking mode with the navigational preloading
// kill switch disabled.
TEST(LocalNetworkAccessUtilTest,
     DerivePolicyLocalNetworkAccessNavigationalPreloadingDisabled) {
  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params["LocalNetworkAccessChecksWarn"] = "false";
  feature_list.InitWithFeaturesAndParameters(
      {{network::features::kLocalNetworkAccessChecks, params}},
      {features::kLocalNetworkAccessForNavigationalPreloading});

  std::vector<std::pair<DerivePolicyInput, Policy>> expected = LNAPolicyMap();
  for (auto& entry : expected) {
    if (entry.first.request_context ==
        RequestContext::kNavigationalPreloading) {
      entry.second = Policy::kAllow;
    }
  }
  TestPolicyMap(expected);
}

// Navigational preloading fetches a document for a future main frame
// navigation, so like other navigations, the initiator's COEP and
// Document-Isolation-Policy do not apply to it.
TEST(LocalNetworkAccessUtilTest,
     DeriveClientSecurityStateForNavigationalPreloading) {
  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params["LocalNetworkAccessChecksWarn"] = "false";
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kLocalNetworkAccessChecks, params);

  PolicyContainerPolicies policies;
  policies.is_web_secure_context = true;
  policies.ip_address_space = AddressSpace::kPublic;
  policies.cross_origin_embedder_policy.value =
      network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;
  policies.document_isolation_policy.value =
      network::mojom::DocumentIsolationPolicyValue::kIsolateAndRequireCorp;

  network::mojom::ClientSecurityStatePtr client_security_state =
      DeriveClientSecurityStateForRendererInitiatedNavigation(
          policies, RequestContext::kNavigationalPreloading);

  EXPECT_TRUE(client_security_state->is_web_secure_context);
  EXPECT_EQ(client_security_state->ip_address_space, AddressSpace::kPublic);
  EXPECT_EQ(client_security_state->local_network_access_request_policy,
            Policy::kBlock);
  EXPECT_EQ(client_security_state->cross_origin_embedder_policy.value,
            network::mojom::CrossOriginEmbedderPolicyValue::kNone);
  EXPECT_EQ(client_security_state->document_isolation_policy.value,
            network::mojom::DocumentIsolationPolicyValue::kNone);
}

// Trusted UI schemes are manually classified as `loopback`, since their
// contents ship with the browser. chrome-untrusted:// hosts untrustworthy
// content in an ordinary renderer, so it gets no special classification and
// stays `unknown`, which is treated as `public` by request checks.
TEST(LocalNetworkAccessUtilTest, CalculateIPAddressSpaceSpecialSchemes) {
  EXPECT_EQ(CalculateIPAddressSpace(GURL("chrome://example"),
                                    /*response_head=*/nullptr,
                                    /*client=*/nullptr),
            AddressSpace::kLoopback);
  EXPECT_EQ(CalculateIPAddressSpace(GURL("devtools://example"),
                                    /*response_head=*/nullptr,
                                    /*client=*/nullptr),
            AddressSpace::kLoopback);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(CalculateIPAddressSpace(GURL("externalfile://example"),
                                    /*response_head=*/nullptr,
                                    /*client=*/nullptr),
            AddressSpace::kLoopback);
#endif
  EXPECT_EQ(CalculateIPAddressSpace(GURL("chrome-untrusted://example"),
                                    /*response_head=*/nullptr,
                                    /*client=*/nullptr),
            AddressSpace::kUnknown);
}

// Test the configuration in LNA warning-only mode.
TEST(LocalNetworkAccessUtilTest, DerivePolicyLocalNetworkAccessWarn) {
  base::test::ScopedFeatureList feature_list;
  base::FieldTrialParams params;
  params["LocalNetworkAccessChecksWarn"] = "true";
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kLocalNetworkAccessChecks, params);

  // Warning-only LNA should just be the LNA policy map but k*Block
  // is downgraded to kPermissionWarn. No-state prefetch and navigational
  // preloading requests have no surface on which to show a warning or a
  // prompt, so they stay blocked.
  std::vector<std::pair<DerivePolicyInput, Policy>> expected = LNAPolicyMap();
  for (auto& entry : expected) {
    if (entry.first.request_context == RequestContext::kNoStatePrefetch ||
        entry.first.request_context ==
            RequestContext::kNavigationalPreloading) {
      continue;
    }
    if (entry.second == Policy::kPermissionBlock) {
      entry.second = Policy::kPermissionWarn;
    } else if (entry.second == Policy::kBlock) {
      entry.second = Policy::kPermissionWarn;
    }
  }
  TestPolicyMap(expected);
}

}  // namespace
}  // namespace content
