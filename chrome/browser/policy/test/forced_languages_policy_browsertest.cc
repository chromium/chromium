// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace policy {

namespace {

constexpr char kAcceptLanguagePath[] = "/accept_language";

bool StartsWithLanguages(const std::vector<std::string>& actual,
                         const std::vector<std::string>& prefix) {
  if (actual.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (actual[i] != prefix[i]) {
      return false;
    }
  }
  return true;
}

}  // namespace

// Verifies that `ForcedLanguages` updates both HTTP `Accept-Language` headers
// and Blink `navigator.languages` on Desktop and Android.
class ForcedLanguagesPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    // `base::Unretained` is safe because `BrowserTestBase::TearDown()` stops
    // `embedded_test_server()` before the test fixture is destroyed.
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ForcedLanguagesPolicyTest::HandleAcceptLanguage,
                            base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  content::WebContents* GetWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  std::string FetchAcceptLanguageHeader() {
    chrome_test_utils::GetProfile(this)
        ->GetDefaultStoragePartition()
        ->FlushNetworkInterfaceForTesting();
    const GURL url = embedded_test_server()->GetURL(base::StrCat(
        {kAcceptLanguagePath, "?", base::NumberToString(++next_request_id_)}));
    return content::EvalJs(
               GetWebContents(),
               content::JsReplace("fetch($1).then(r => r.text())", url))
        .ExtractString();
  }

  std::vector<std::string> GetNavigatorLanguages() {
    base::Value result =
        content::EvalJs(GetWebContents(), "Array.from(navigator.languages)")
            .TakeValue();
    std::vector<std::string> languages;
    if (const base::ListValue* list = result.GetIfList()) {
      for (const base::Value& entry : *list) {
        if (std::optional<std::string_view> lang = entry.GetIfStr()) {
          languages.emplace_back(*lang);
        }
      }
    }
    return languages;
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleAcceptLanguage(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != kAcceptLanguagePath) {
      return nullptr;
    }
    std::string header;
    if (auto it = request.headers.find("Accept-Language");
        it != request.headers.end()) {
      header = it->second;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->AddCustomHeader("Cache-Control", "no-store");
    response->set_content_type("text/plain");
    response->set_content(header);
    return response;
  }

  int next_request_id_ = 0;
};

IN_PROC_BROWSER_TEST_F(ForcedLanguagesPolicyTest,
                       AcceptLanguageAndNavigatorLanguages) {
  ASSERT_TRUE(content::NavigateToURL(
      GetWebContents(), embedded_test_server()->GetURL("/title1.html")));

  const std::string initial_header = FetchAcceptLanguageHeader();
  const std::vector<std::string> initial_languages = GetNavigatorLanguages();
  EXPECT_FALSE(initial_languages.empty());

  // Set ForcedLanguages to ["fr-FR", "ja"]. HTTP Accept-Language expands region
  // tags ("fr-FR,fr;q=0.9,ja;q=0.8..."), whereas navigator.languages does not.
  {
    PolicyMap policies;
    base::ListValue forced;
    forced.Append("fr-FR");
    forced.Append("ja");
    SetPolicy(&policies, key::kForcedLanguages, base::Value(std::move(forced)));
    UpdateProviderPolicy(policies);
  }
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return StartsWithLanguages(GetNavigatorLanguages(), {"fr-FR", "ja"});
  }));
  EXPECT_THAT(FetchAcceptLanguageHeader(),
              testing::StartsWith("fr-FR,fr;q=0.9,ja;q=0.8"));

  // Dynamic refresh updates both navigator.languages and HTTP Accept-Language.
  {
    PolicyMap policies;
    base::ListValue forced;
    forced.Append("de");
    forced.Append("es-MX");
    SetPolicy(&policies, key::kForcedLanguages, base::Value(std::move(forced)));
    UpdateProviderPolicy(policies);
  }
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return StartsWithLanguages(GetNavigatorLanguages(), {"de", "es-MX"});
  }));
  EXPECT_THAT(FetchAcceptLanguageHeader(),
              testing::StartsWith("de,es-MX;q=0.9,es;q=0.8"));

  // Non-string list entries are rejected by SCHEMA_STRICT without applying "it"
  // or crashing; since the provider policy is replaced with an invalid value,
  // active preferences revert to the user-selected baseline.
  {
    PolicyMap policies;
    base::ListValue invalid_forced;
    invalid_forced.Append(123);
    invalid_forced.Append("it");
    SetPolicy(&policies, key::kForcedLanguages,
              base::Value(std::move(invalid_forced)));
    UpdateProviderPolicy(policies);
  }
  ASSERT_TRUE(base::test::RunUntil([this, &initial_languages]() {
    return GetNavigatorLanguages() == initial_languages;
  }));
  EXPECT_EQ(FetchAcceptLanguageHeader(), initial_header);

  // Re-applying a valid policy after an invalid one works, and clearing
  // ForcedLanguages restores initial user-selected languages.
  {
    PolicyMap policies;
    base::ListValue forced;
    forced.Append("es");
    SetPolicy(&policies, key::kForcedLanguages, base::Value(std::move(forced)));
    UpdateProviderPolicy(policies);
  }
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return StartsWithLanguages(GetNavigatorLanguages(), {"es"});
  }));
  EXPECT_THAT(FetchAcceptLanguageHeader(), testing::StartsWith("es"));

  UpdateProviderPolicy(PolicyMap());
  ASSERT_TRUE(base::test::RunUntil([this, &initial_languages]() {
    return GetNavigatorLanguages() == initial_languages;
  }));
  EXPECT_EQ(FetchAcceptLanguageHeader(), initial_header);
}

}  // namespace policy
