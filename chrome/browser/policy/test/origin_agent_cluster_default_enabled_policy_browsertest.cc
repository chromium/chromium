// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/values.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace policy {

class OriginAgentClusterDefaultEnabledPolicyTest
    : public PolicyTest,
      public testing::WithParamInterface<PolicyTest::BooleanPolicy> {
 protected:
  BooleanPolicy policy_state() const { return GetParam(); }

  // PolicyTest:
  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    if (policy_state() == BooleanPolicy::kNotConfigured) {
      return;
    }
    PolicyMap policies;
    SetPolicy(&policies, key::kOriginAgentClusterDefaultEnabled,
              base::Value(policy_state() == BooleanPolicy::kTrue));
    UpdateProviderPolicy(policies);
  }

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
    ASSERT_TRUE(https_server_.Start());
  }

  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

// Origin-keyed agent clusters ignore `document.domain` assignments. Disabling
// the policy restores site-keyed clusters, where the assignment works.
IN_PROC_BROWSER_TEST_P(OriginAgentClusterDefaultEnabledPolicyTest,
                       DocumentDomainSettable) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  const GURL url = https_server_.GetURL("sub.a.test", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(contents, url));
  EXPECT_EQ(content::EvalJs(contents,
                            "document.domain = 'a.test';"
                            "document.domain === 'a.test';"),
            policy_state() == BooleanPolicy::kFalse);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    OriginAgentClusterDefaultEnabledPolicyTest,
    testing::Values(PolicyTest::BooleanPolicy::kNotConfigured,
                    PolicyTest::BooleanPolicy::kFalse,
                    PolicyTest::BooleanPolicy::kTrue),
    [](const testing::TestParamInfo<PolicyTest::BooleanPolicy>& info) {
      switch (info.param) {
        case PolicyTest::BooleanPolicy::kNotConfigured:
          return "NotConfigured";
        case PolicyTest::BooleanPolicy::kFalse:
          return "Disabled";
        case PolicyTest::BooleanPolicy::kTrue:
          return "Enabled";
      }
    });

}  // namespace policy
