// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/test/scoped_feature_list.h"
#include "chrome/test/payments/payment_request_platform_browsertest_base.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"

namespace payments {
namespace {

class PaymentRequestSecurityPolicyBrowsertest
    : public PaymentRequestPlatformBrowserTestBase {
 protected:
  PaymentRequestSecurityPolicyBrowsertest() = default;
  ~PaymentRequestSecurityPolicyBrowsertest() override = default;

  void CheckCanMakePayment() {
    // The CSP check happens in `new PaymentRequest()`. The test calls
    // canMakePayment() to ensure the promise resolves before metrics are
    // checked.
    ASSERT_EQ("false", content::EvalJs(GetActiveWebContents(),
                                       content::JsReplace(
                                           "checkCanMakePayment($1)",
                                           https_server()->GetURL(
                                               "bobpay.test", "/csp-test"))));
  }
  std::string InstallTestPaymentApp() {
    std::string method;
    InstallPaymentApp("bobpay.test", "/can_make_payment_true_responder.js",
                      &method);
    return method;
  }

  std::string RunPaymentRequestInMainFrame(const std::string& method,
                                           const std::string& js_function) {
    return content::EvalJs(GetActiveWebContents(),
                           content::JsReplace(js_function + "($1)", method))
        .ExtractString();
  }

  std::string RunPaymentRequestInIframe(const std::string& method,
                                        const std::string& sandbox_attr,
                                        const std::string& js_function) {
    NavigateTo("a.com", "/payment_request_csp_sandbox_iframe.html");
    GURL iframe_url =
        https_server()->GetURL("a.com", "/payment_request_csp_allow_all.html");
    EXPECT_TRUE(
        content::ExecJs(GetActiveWebContents(),
                        content::JsReplace("appendIframe($1, $2, 'payment')",
                                           iframe_url, sandbox_attr)));
    return content::EvalJs(content::ChildFrameAt(GetActiveWebContents(), 0),
                           content::JsReplace(js_function + "($1)", method))
        .ExtractString();
  }
};

// Ensure that the PaymentRequestCSPViolation use counter is recorded when CSP
// is bypassed.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest, CSPViolation) {
  NavigateTo("a.com", "/payment_request_csp_violation.html");

  std::string script =
      content::JsReplace("checkCanMakePayment($1)",
                         https_server()->GetURL("bobpay.test", "/csp-test"));
  EXPECT_THAT(
      content::EvalJs(GetActiveWebContents(), script).ExtractString(),
      testing::MatchesRegex("RangeError: Failed to construct 'PaymentRequest': "
                            "https://bobpay.test:\\d+/csp-test payment method "
                            "identifier violates Content Security Policy."));
}

// Ensure that there is no CSP violation with `connect-src *`.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest, CSPAllowAll) {
  NavigateTo("a.com", "/payment_request_csp_allow_all.html");
  CheckCanMakePayment();
}

// Ensure that there is no CSP violation with `connect-src
// https://bobpay.test:*`
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest,
                       CSPAllowSpecific) {
  NavigateTo("a.com", "/payment_request_csp_allow_specific.html");
  CheckCanMakePayment();
}

// Ensure that a top-level page sandboxed via CSP (opaque origin) cannot use
// PaymentRequest, even when a matching payment app is installed.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest,
                       SandboxedTopLevelPageRejected) {
  std::string method = InstallTestPaymentApp();
  NavigateTo("a.com", "/payment_request_csp_sandbox.html");

  EXPECT_EQ("false",
            RunPaymentRequestInMainFrame(method, "checkCanMakePayment"));
  EXPECT_THAT(RunPaymentRequestInMainFrame(method, "showPaymentRequest"),
              testing::AllOf(testing::StartsWith("NotSupportedError:"),
                             testing::HasSubstr(
                                 errors::kProhibitedSandboxOrOpaqueOrigin)));
}

// Ensure that a sandboxed iframe without allow-same-origin (opaque origin)
// cannot use PaymentRequest even when allow="payment" is set.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest,
                       SandboxedIframeRejected) {
  std::string method = InstallTestPaymentApp();

  EXPECT_EQ("false", RunPaymentRequestInIframe(method, "allow-scripts",
                                               "checkCanMakePayment"));
  EXPECT_THAT(
      RunPaymentRequestInIframe(method, "allow-scripts", "showPaymentRequest"),
      testing::AllOf(
          testing::StartsWith("NotSupportedError:"),
          testing::HasSubstr(errors::kProhibitedSandboxOrOpaqueOrigin)));
}

// Ensure that a sandboxed iframe with allow-same-origin (non-opaque origin)
// can still use PaymentRequest when allow="payment" is set.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest,
                       SandboxedIframeWithAllowSameOriginAllowed) {
  std::string method = InstallTestPaymentApp();
  EXPECT_EQ("true",
            RunPaymentRequestInIframe(method, "allow-scripts allow-same-origin",
                                      "checkCanMakePayment"));
}

// Ensure that a normal (non-sandboxed) iframe nested inside a sandboxed iframe
// inherits the opaque origin and cannot use PaymentRequest.
IN_PROC_BROWSER_TEST_F(PaymentRequestSecurityPolicyBrowsertest,
                       SandboxedIframeNestedNormalIframeRejected) {
  std::string method = InstallTestPaymentApp();
  NavigateTo("a.com", "/payment_request_csp_sandbox_iframe.html");
  GURL sandboxed_url = https_server()->GetURL(
      "bobpay.test", "/payment_request_csp_sandbox_iframe.html");
  ASSERT_TRUE(content::ExecJs(
      GetActiveWebContents(),
      content::JsReplace("appendIframe($1, 'allow-scripts', 'payment *')",
                         sandboxed_url)));

  content::RenderFrameHost* sandboxed_frame =
      content::ChildFrameAt(GetActiveWebContents(), 0);
  ASSERT_TRUE(sandboxed_frame);
  GURL nested_normal_url = https_server()->GetURL(
      "bobpay.test", "/payment_request_csp_allow_all.html");
  ASSERT_TRUE(content::ExecJs(
      sandboxed_frame, content::JsReplace("appendIframe($1, '', 'payment *')",
                                          nested_normal_url)));

  content::RenderFrameHost* nested_normal_frame =
      content::ChildFrameAt(sandboxed_frame, 0);
  ASSERT_TRUE(nested_normal_frame);
  ASSERT_TRUE(nested_normal_frame->GetLastCommittedOrigin().opaque());

  EXPECT_EQ("false", content::EvalJs(nested_normal_frame,
                                     content::JsReplace(
                                         "checkCanMakePayment($1)", method)));
  EXPECT_THAT(
      content::EvalJs(nested_normal_frame,
                      content::JsReplace("showPaymentRequest($1)", method))
          .ExtractString(),
      testing::AllOf(
          testing::StartsWith("NotSupportedError:"),
          testing::HasSubstr(errors::kProhibitedSandboxOrOpaqueOrigin)));
}

class PaymentRequestRejectOpaqueOriginsDisabledBrowsertest
    : public PaymentRequestSecurityPolicyBrowsertest {
 private:
  base::test::ScopedFeatureList scoped_features_{
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kPaymentRequestRejectOpaqueOrigins}};
};

// Ensure that disabling the kPaymentRequestRejectOpaqueOrigins killswitch
// restores the previous behavior for opaque origins.
IN_PROC_BROWSER_TEST_F(PaymentRequestRejectOpaqueOriginsDisabledBrowsertest,
                       SandboxedIframeAllowed) {
  std::string method = InstallTestPaymentApp();
  EXPECT_EQ("true", RunPaymentRequestInIframe(method, "allow-scripts",
                                              "checkCanMakePayment"));
}

}  // namespace
}  // namespace payments
