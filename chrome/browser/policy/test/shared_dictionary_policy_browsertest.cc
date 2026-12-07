// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/extras/shared_dictionary/shared_dictionary_usage_info.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "url/gurl.h"

namespace policy {

class SharedDictionaryPolicyTest : public PolicyTest {
 public:
  SharedDictionaryPolicyTest() {}
  ~SharedDictionaryPolicyTest() override = default;

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  void SetCompressionDictionaryTransportPolicy(bool enabled) {
    PolicyMap policies;
    policies.Set(key::kCompressionDictionaryTransportEnabled,
                 POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                 base::Value(enabled), nullptr);
    UpdateProviderPolicy(policies);
  }

  void RunRegisterDictionaryTest(bool expect_success) {
    // The CompressionDictionaryTransportEnabled policy doesn't support dynamic
    // refresh. So we are using an off-the-record profile, whose network context
    // is created after the policy is set.
    Profile* otr_profile =
        chrome_test_utils::GetProfile(this)->GetPrimaryOTRProfile(
            /*create_if_needed=*/true);
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(otr_profile));
    ASSERT_TRUE(content::NavigateToURL(
        web_contents.get(),
        embedded_test_server()->GetURL("/shared_dictionary/blank.html")));
    EXPECT_EQ("This is a test dictionary.\n",
              EvalJs(web_contents.get(),
                     content::JsReplace(R"(
  (async () => {
    return await (await fetch($1)).text();
  })()
           )",
                                        embedded_test_server()->GetURL(
                                            "/shared_dictionary/test.dict")))
                  .ExtractString());
    EXPECT_EQ(expect_success,
              !GetSharedDictionaryUsageInfo(web_contents.get()).empty());
  }

 private:
  std::vector<net::SharedDictionaryUsageInfo> GetSharedDictionaryUsageInfo(
      content::WebContents* web_contents) {
    base::test::TestFuture<const std::vector<net::SharedDictionaryUsageInfo>&>
        result;
    web_contents->GetBrowserContext()
        ->GetDefaultStoragePartition()
        ->GetNetworkContext()
        ->GetSharedDictionaryUsageInfo(result.GetCallback());
    return result.Get();
  }
};

IN_PROC_BROWSER_TEST_F(SharedDictionaryPolicyTest,
                       CompressionDictionaryTransportDefault) {
  RunRegisterDictionaryTest(/*expect_success=*/true);
}

IN_PROC_BROWSER_TEST_F(SharedDictionaryPolicyTest,
                       CompressionDictionaryTransportEnabled) {
  SetCompressionDictionaryTransportPolicy(true);
  RunRegisterDictionaryTest(/*expect_success=*/true);
}

IN_PROC_BROWSER_TEST_F(SharedDictionaryPolicyTest,
                       CompressionDictionaryTransportDisabled) {
  SetCompressionDictionaryTransportPolicy(false);
  RunRegisterDictionaryTest(/*expect_success=*/false);
}

}  // namespace policy
