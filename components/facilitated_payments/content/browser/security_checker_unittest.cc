// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/facilitated_payments/content/browser/security_checker.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/http/http_response_headers.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace payments::facilitated {
namespace {

using network::mojom::PermissionsPolicyFeature;

scoped_refptr<net::HttpResponseHeaders> CreateCspHeaders(
    std::string_view csp_value) {
  auto headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\r\n");
  headers->AddHeader("Content-Security-Policy", csp_value);
  return headers;
}

net::SSLInfo CreateValidSslInfo() {
  net::SSLInfo ssl_info;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  return ssl_info;
}

network::ParsedPermissionsPolicy CreatePaymentAllowPolicy(
    bool matches_all_origins,
    bool matches_opaque_src) {
  return {network::ParsedPermissionsPolicyDeclaration(
      PermissionsPolicyFeature::kPayment, /*allowed_origins=*/{},
      /*self_if_matches=*/std::nullopt, matches_all_origins,
      matches_opaque_src)};
}

class SecurityCheckerTest : public content::RenderViewHostTestHarness {
 protected:
  content::RenderFrameHost* NavigateMainFrame(
      const GURL& url,
      scoped_refptr<net::HttpResponseHeaders> headers = nullptr) {
    auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    if (url.SchemeIsCryptographic()) {
      simulator->SetSSLInfo(CreateValidSslInfo());
    }
    if (headers) {
      simulator->SetResponseHeaders(std::move(headers));
    }
    simulator->Commit();
    return simulator->GetFinalRenderFrameHost();
  }

  content::RenderFrameHost* AppendAndNavigateChild(
      content::RenderFrameHost* parent,
      const GURL& url,
      const network::ParsedPermissionsPolicy& policy,
      scoped_refptr<net::HttpResponseHeaders> headers = nullptr) {
    content::RenderFrameHost* child =
        content::RenderFrameHostTester::For(parent)->AppendChildWithPolicy(
            "child", policy);
    auto simulator =
        content::NavigationSimulator::CreateRendererInitiated(url, child);
    if (url.SchemeIsCryptographic()) {
      simulator->SetSSLInfo(CreateValidSslInfo());
    }
    if (headers) {
      simulator->SetResponseHeaders(std::move(headers));
    }
    simulator->Commit();
    return simulator->GetFinalRenderFrameHost();
  }

  SecurityChecker security_checker_;
};

TEST_F(SecurityCheckerTest, HttpsMainFrame_Allowed) {
  content::RenderFrameHost* rfh =
      NavigateMainFrame(GURL("https://merchant.example/checkout"));
  ASSERT_FALSE(rfh->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(rfh->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_TRUE(security_checker_.IsSecureForPaymentLinkHandling(*rfh));
}

TEST_F(SecurityCheckerTest, SandboxedHttpsMainFrame_Rejected) {
  const GURL url("https://merchant.example/ugc.html");
  content::RenderFrameHost* rfh =
      NavigateMainFrame(url, CreateCspHeaders("sandbox allow-scripts"));
  ASSERT_EQ(rfh->GetLastCommittedURL(), url);
  ASSERT_TRUE(rfh->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(rfh->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_FALSE(security_checker_.IsSecureForPaymentLinkHandling(*rfh));
}

TEST_F(SecurityCheckerTest, HttpsSubframeWithPaymentPolicy_Allowed) {
  content::RenderFrameHost* main_frame =
      NavigateMainFrame(GURL("https://merchant.example/checkout"));
  content::RenderFrameHost* subframe = AppendAndNavigateChild(
      main_frame, GURL("https://psp.example/widget.html"),
      CreatePaymentAllowPolicy(/*matches_all_origins=*/true,
                               /*matches_opaque_src=*/false));
  ASSERT_FALSE(subframe->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(subframe->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_TRUE(security_checker_.IsSecureForPaymentLinkHandling(*subframe));
}

TEST_F(SecurityCheckerTest, SandboxedHttpsSubframeWithPaymentPolicy_Rejected) {
  content::RenderFrameHost* main_frame =
      NavigateMainFrame(GURL("https://attacker.example/embed.html"));
  const GURL subframe_url("https://psp.example/widget.html");
  content::RenderFrameHost* subframe = AppendAndNavigateChild(
      main_frame, subframe_url,
      CreatePaymentAllowPolicy(/*matches_all_origins=*/false,
                               /*matches_opaque_src=*/true),
      CreateCspHeaders("sandbox allow-scripts"));
  ASSERT_EQ(subframe->GetLastCommittedURL(), subframe_url);
  ASSERT_TRUE(subframe->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(subframe->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_FALSE(security_checker_.IsSecureForPaymentLinkHandling(*subframe));
}

TEST_F(SecurityCheckerTest, HttpsSubframeInSandboxedMainFrame_Rejected) {
  content::RenderFrameHost* main_frame =
      NavigateMainFrame(GURL("https://merchant.example/ugc.html"),
                        CreateCspHeaders("sandbox allow-scripts"));
  ASSERT_TRUE(main_frame->GetLastCommittedOrigin().opaque());
  content::RenderFrameHost* subframe = AppendAndNavigateChild(
      main_frame, GURL("https://psp.example/widget.html"),
      CreatePaymentAllowPolicy(/*matches_all_origins=*/true,
                               /*matches_opaque_src=*/true));
  ASSERT_TRUE(subframe->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_FALSE(security_checker_.IsSecureForPaymentLinkHandling(*subframe));
}

TEST_F(SecurityCheckerTest, HttpsSubframeInUntrustworthyMainFrame_Rejected) {
  content::RenderFrameHost* main_frame =
      NavigateMainFrame(GURL("http://merchant.example/checkout"));
  content::RenderFrameHost* subframe = AppendAndNavigateChild(
      main_frame, GURL("https://psp.example/widget.html"),
      CreatePaymentAllowPolicy(/*matches_all_origins=*/true,
                               /*matches_opaque_src=*/false));
  ASSERT_FALSE(subframe->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(subframe->IsFeatureEnabled(PermissionsPolicyFeature::kPayment));

  EXPECT_FALSE(security_checker_.IsSecureForPaymentLinkHandling(*subframe));
}

}  // namespace
}  // namespace payments::facilitated
