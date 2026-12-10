// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/containers/to_vector.h"
#include "content/browser/bad_message.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace content {

namespace {

using PolicyEntryPtr = blink::mojom::IsolatedAppPermissionPolicyEntryPtr;
using PermissionsPolicyFeature = network::mojom::PermissionsPolicyFeature;

class MockIsolatedWebAppContentBrowserClient : public ContentBrowserClient {
 public:
  bool ShouldUrlUseApplicationIsolationLevel(BrowserContext* browser_context,
                                             const GURL& url) override {
    return url.host() == "isolated.app";
  }

  void SetIsolatedAppPolicy(std::vector<PolicyEntryPtr> policy) {
    isolated_app_policy_ = std::move(policy);
  }

  bool SupportsBaselinePermissionsPolicyForIsolatedApp() override {
    return true;
  }

  std::vector<PolicyEntryPtr> GetBaselinePermissionsPolicyForIsolatedApp(
      BrowserContext* browser_context,
      const url::Origin& app_origin) override {
    last_baseline_origin_ = app_origin;
    if (app_origin.opaque()) {
      return {};
    }
    return base::ToVector(isolated_app_policy_,
                          [](const auto& entry) { return entry.Clone(); });
  }

  const std::optional<url::Origin>& last_baseline_origin() const {
    return last_baseline_origin_;
  }
  void clear_last_baseline_origin() { last_baseline_origin_.reset(); }

 private:
  std::vector<PolicyEntryPtr> isolated_app_policy_;
  std::optional<url::Origin> last_baseline_origin_;
};

class IsolatedWebAppPermissionsPolicyTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    original_client_ = SetBrowserClientForTesting(&client_);
  }

  void TearDown() override {
    SetBrowserClientForTesting(original_client_);
    RenderViewHostTestHarness::TearDown();
  }

  MockIsolatedWebAppContentBrowserClient& client() { return client_; }

  std::unique_ptr<NavigationSimulator> CreateBrowserInitiatedSimulator(
      const GURL& url) {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(url, web_contents());
    simulator->SetResponseHeaders(GetCoopCoepHeaders());
    return simulator;
  }

  std::unique_ptr<NavigationSimulator> CreateRendererInitiatedSimulator(
      const GURL& url) {
    auto simulator =
        NavigationSimulator::CreateRendererInitiated(url, main_rfh());
    simulator->SetResponseHeaders(GetCoopCoepHeaders());
    return simulator;
  }

  MockRenderProcessHost* GetMockRenderProcessHost() {
    return static_cast<MockRenderProcessHost*>(main_rfh()->GetProcess());
  }

  network::ParsedPermissionsPolicy CreateHeaderPolicy(
      std::initializer_list<PermissionsPolicyFeature> features) {
    return base::ToVector(features, [](PermissionsPolicyFeature feature) {
      return network::ParsedPermissionsPolicyDeclaration(
          feature, /*allowed_origins=*/{}, /*self_if_matches=*/std::nullopt,
          /*matches_all_origins=*/false, /*matches_opaque_src=*/false);
    });
  }

  std::vector<PolicyEntryPtr> CreateBaselinePolicy(
      std::initializer_list<std::string> features) {
    return base::ToVector(features, [](const std::string& feature) {
      return blink::mojom::IsolatedAppPermissionPolicyEntry::New(
          feature, std::vector<std::string>());
    });
  }

 private:
  scoped_refptr<net::HttpResponseHeaders> GetCoopCoepHeaders() {
    auto headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    headers->AddHeader("Cross-Origin-Embedder-Policy", "require-corp");
    headers->AddHeader("Cross-Origin-Opener-Policy", "same-origin");
    return headers;
  }

  MockIsolatedWebAppContentBrowserClient client_;
  raw_ptr<ContentBrowserClient> original_client_;
};

TEST_F(IsolatedWebAppPermissionsPolicyTest, CompromisedRendererDetected) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  EXPECT_TRUE(static_cast<SiteInstanceImpl*>(main_rfh()->GetSiteInstance())
                  ->GetWebExposedIsolationInfo()
                  .is_isolated_application());

  // Set up baseline policy: allow only 'geolocation'.
  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"geolocation"}));

  // Simulate renderer sending 'camera' in headers, which is not in manifest.
  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera}));
  renderer_simulator->Commit();

  EXPECT_EQ(1, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest, ValidRendererPolicyAccepted) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"camera"}));

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera}));
  renderer_simulator->Commit();

  EXPECT_EQ(0, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest, MultiplePolicies_ValidSubset) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"camera", "microphone"}));

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera}));
  renderer_simulator->Commit();

  EXPECT_EQ(0, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest, MultiplePolicies_InvalidSuperset) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"camera"}));

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera,
                          PermissionsPolicyFeature::kMicrophone}));
  renderer_simulator->Commit();

  EXPECT_EQ(1, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest, EmptyRendererPolicyAccepted) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"camera"}));

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader({});
  renderer_simulator->Commit();

  EXPECT_EQ(0, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest,
       MissingManifestPolicyTriggersBadMessage) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera}));
  renderer_simulator->Commit();

  EXPECT_EQ(1, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest,
       EmptyManifestPolicyRejectsAnyRendererPolicy) {
  const GURL kAppUrl("https://isolated.app");
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({}));

  auto renderer_simulator =
      CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  renderer_simulator->SetPermissionsPolicyHeader(
      CreateHeaderPolicy({PermissionsPolicyFeature::kCamera}));
  renderer_simulator->Commit();

  EXPECT_EQ(1, GetMockRenderProcessHost()->bad_msg_count());
}

TEST_F(IsolatedWebAppPermissionsPolicyTest,
       ComputePermissionsPolicyForCommit_RespectsBaselinePolicy) {
  const GURL kAppUrl("https://isolated.app");
  const url::Origin kAppOrigin = url::Origin::Create(kAppUrl);
  const url::Origin kOtherOrigin =
      url::Origin::Create(GURL("https://other.example"));
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  std::vector<PolicyEntryPtr> baseline;
  baseline.push_back(blink::mojom::IsolatedAppPermissionPolicyEntry::New(
      "camera", std::vector<std::string>{}));
  baseline.push_back(blink::mojom::IsolatedAppPermissionPolicyEntry::New(
      "geolocation", std::vector<std::string>{"'self'"}));
  // Duplicate and unknown features should be handled cleanly.
  baseline.push_back(blink::mojom::IsolatedAppPermissionPolicyEntry::New(
      "camera", std::vector<std::string>{"'none'"}));
  baseline.push_back(blink::mojom::IsolatedAppPermissionPolicyEntry::New(
      "unknown-feature-name", std::vector<std::string>{"*"}));
  client().SetIsolatedAppPolicy(std::move(baseline));

  auto simulator = CreateRendererInitiatedSimulator(kAppUrl.Resolve("/foo"));
  simulator->ReadyToCommit();
  auto policy = NavigationRequest::From(simulator->GetNavigationHandle())
                    ->ComputePermissionsPolicyForCommit(kAppOrigin);
  ASSERT_TRUE(policy);
  // Features present in the baseline manifest are conservatively allowed at
  // commit time (without parsing untrusted allowlist strings in the browser).
  EXPECT_TRUE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kCamera, kAppOrigin));
  EXPECT_TRUE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kCamera, kOtherOrigin));
  EXPECT_TRUE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kGeolocation, kAppOrigin));
  // Features omitted from the baseline policy are disabled.
  EXPECT_FALSE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kStorageAccessAPI, kAppOrigin));
  EXPECT_FALSE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kPrivateStateTokenIssuance, kAppOrigin));
  simulator->Commit();
}

TEST_F(IsolatedWebAppPermissionsPolicyTest,
       ComputePermissionsPolicyForCommit_AboutBlankUsesUrlOrigin) {
  const GURL kAppUrl("https://isolated.app");
  const url::Origin kAppOrigin = url::Origin::Create(kAppUrl);
  CreateBrowserInitiatedSimulator(kAppUrl)->Commit();

  client().SetIsolatedAppPolicy(CreateBaselinePolicy({"storage-access"}));

  // Disable proactive BrowsingInstance swap so `about:blank` stays in the
  // isolated-application `SiteInstance` (matching real `isolated-app://` IWAs,
  // whose non-HTTP(S) scheme is ineligible for proactive BFCache swaps).
  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->DisableProactiveBrowsingInstanceSwapForTesting();

  client().clear_last_baseline_origin();
  auto simulator = NavigationSimulator::CreateRendererInitiated(
      GURL(url::kAboutBlankURL), main_rfh());
  simulator->ReadyToCommit();
  NavigationRequest* request =
      NavigationRequest::From(simulator->GetNavigationHandle());
  ASSERT_TRUE(static_cast<SiteInstanceImpl*>(
                  request->GetRenderFrameHost()->GetSiteInstance())
                  ->GetWebExposedIsolationInfo()
                  .is_isolated_application());
  auto policy = request->ComputePermissionsPolicyForCommit(kAppOrigin);
  ASSERT_TRUE(policy);
  ASSERT_TRUE(client().last_baseline_origin().has_value());
  EXPECT_TRUE(client().last_baseline_origin()->opaque());
  EXPECT_FALSE(policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kStorageAccessAPI, kAppOrigin));
  simulator->Commit();
}

TEST_F(IsolatedWebAppPermissionsPolicyTest,
       ComputePermissionsPolicyForCommit_SubframeInheritsParentPolicy) {
  const GURL kAppUrl("https://isolated.app");
  const url::Origin kAppOrigin = url::Origin::Create(kAppUrl);
  const GURL kOtherUrl("https://other.example/subframe");
  const url::Origin kOtherOrigin = url::Origin::Create(kOtherUrl);

  // Baseline manifest lists `camera` and `geolocation` (omits
  // `storage-access`).
  client().SetIsolatedAppPolicy(
      CreateBaselinePolicy({"camera", "geolocation"}));

  // Commit the IWA main frame with a committed header policy that allows
  // `camera` only for `kAppOrigin` and restricts `geolocation` completely
  // (e.g. tightened by an HTTP Permissions-Policy header).
  network::ParsedPermissionsPolicy main_frame_header_policy;
  main_frame_header_policy.emplace_back(
      PermissionsPolicyFeature::kCamera,
      /*allowed_origins=*/std::vector<network::OriginWithPossibleWildcards>{},
      /*self_if_matches=*/kAppOrigin,
      /*matches_all_origins=*/false,
      /*matches_opaque_src=*/false);
  auto main_simulator = CreateBrowserInitiatedSimulator(kAppUrl);
  main_simulator->SetPermissionsPolicyHeader(main_frame_header_policy);
  main_simulator->Commit();
  ASSERT_EQ(0, GetMockRenderProcessHost()->bad_msg_count());

  // Same-origin subframe should inherit the parent's committed policy rather
  // than consulting the IWA baseline policy directly.
  RenderFrameHost* same_origin_subframe =
      RenderFrameHostTester::For(main_rfh())->AppendChild("same_origin_child");
  client().clear_last_baseline_origin();
  auto same_origin_sim = NavigationSimulator::CreateRendererInitiated(
      kAppUrl.Resolve("/subframe"), same_origin_subframe);
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  headers->AddHeader("Cross-Origin-Embedder-Policy", "require-corp");
  same_origin_sim->SetResponseHeaders(headers);
  same_origin_sim->ReadyToCommit();

  auto same_origin_policy =
      NavigationRequest::From(same_origin_sim->GetNavigationHandle())
          ->ComputePermissionsPolicyForCommit(kAppOrigin);
  ASSERT_TRUE(same_origin_policy);
  EXPECT_FALSE(client().last_baseline_origin().has_value());
  EXPECT_TRUE(same_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kCamera, kAppOrigin));
  EXPECT_FALSE(same_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kGeolocation, kAppOrigin));
  EXPECT_FALSE(same_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kStorageAccessAPI, kAppOrigin));
  same_origin_sim->Commit();

  // Cross-origin subframe should likewise inherit the parent's committed
  // policy (so `camera`, restricted to `kAppOrigin` in the parent, is disabled
  // for `kOtherOrigin`, and `geolocation` / `storage-access` remain disabled).
  RenderFrameHost* cross_origin_subframe =
      RenderFrameHostTester::For(main_rfh())->AppendChild("cross_origin_child");
  client().clear_last_baseline_origin();
  auto cross_origin_sim = NavigationSimulator::CreateRendererInitiated(
      kOtherUrl, cross_origin_subframe);
  auto cross_origin_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  cross_origin_headers->AddHeader("Cross-Origin-Embedder-Policy",
                                  "require-corp");
  cross_origin_headers->AddHeader("Cross-Origin-Resource-Policy",
                                  "cross-origin");
  cross_origin_sim->SetResponseHeaders(cross_origin_headers);
  cross_origin_sim->ReadyToCommit();

  auto cross_origin_policy =
      NavigationRequest::From(cross_origin_sim->GetNavigationHandle())
          ->ComputePermissionsPolicyForCommit(kOtherOrigin);
  ASSERT_TRUE(cross_origin_policy);
  EXPECT_FALSE(client().last_baseline_origin().has_value());
  EXPECT_FALSE(cross_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kCamera, kOtherOrigin));
  EXPECT_FALSE(cross_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kGeolocation, kOtherOrigin));
  EXPECT_FALSE(cross_origin_policy->IsFeatureEnabledForOrigin(
      PermissionsPolicyFeature::kStorageAccessAPI, kOtherOrigin));
  cross_origin_sim->Commit();
}

}  // namespace
}  // namespace content
