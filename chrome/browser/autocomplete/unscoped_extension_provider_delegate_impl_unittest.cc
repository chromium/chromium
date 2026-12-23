// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/unscoped_extension_provider_delegate_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_provider_listener.h"
#include "components/omnibox/browser/extension_suggestion.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/unscoped_extension_provider.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace {

constexpr char kExtensionId[] = "abcdefghijklmnopabcdefghijklmnop";

class UnscopedExtensionProviderDelegateImplTest
    : public testing::Test,
      public AutocompleteProviderListener {
 protected:
  // AutocompleteProviderListener:
  void OnProviderUpdate(bool updated_matches,
                        const AutocompleteProvider* provider) override {}

  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    search_engines_test_environment_.template_url_service()->Load();
    search_engines_test_environment_.template_url_service()
        ->RegisterExtensionControlledTURL(
            kExtensionId, "Test Extension", "ext",
            "https://example.com/search?q={searchTerms}", base::Time::Now(),
            /*unscoped_mode_allowed=*/true);
    client_.set_template_url_service(
        search_engines_test_environment_.template_url_service());
    provider_ = base::MakeRefCounted<UnscopedExtensionProvider>(&client_, this);
    delegate_ = std::make_unique<UnscopedExtensionProviderDelegateImpl>(
        profile_.get(), provider_.get());
  }

  void TearDown() override {
    delegate_.reset();
    provider_.reset();
    profile_.reset();
  }

  AutocompleteMatch SendSingleSuggestionWithIconUrl(
      std::optional<std::string> icon_url) {
    provider_->set_done(false);
    std::vector<ExtensionSuggestion> suggestions;
    suggestions.emplace_back(
        /*content=*/"suggestion content",
        /*description=*/"suggestion description",
        /*deletable=*/false,
        ACMatchClassifications{{0, ACMatchClassification::NONE}},
        /*actions=*/std::nullopt, std::move(icon_url));
    delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                         kExtensionId);
    EXPECT_EQ(1u, provider_->matches()->size());
    return provider_->matches()->at(0);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  MockAutocompleteProviderClient client_;
  scoped_refptr<UnscopedExtensionProvider> provider_;
  std::unique_ptr<UnscopedExtensionProviderDelegateImpl> delegate_;
};

TEST_F(UnscopedExtensionProviderDelegateImplTest, IconUrlHttpAllowed) {
  const std::string kHttpIconUrl = "http://example.com/icon.png";
  AutocompleteMatch match = SendSingleSuggestionWithIconUrl(kHttpIconUrl);
  EXPECT_EQ(GURL(kHttpIconUrl), match.image_url);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest, IconUrlHttpsAllowed) {
  const std::string kHttpsIconUrl = "https://example.com/icon.png";
  AutocompleteMatch match = SendSingleSuggestionWithIconUrl(kHttpsIconUrl);
  EXPECT_EQ(GURL(kHttpsIconUrl), match.image_url);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest, IconUrlNonHttpIgnored) {
  const std::string kDataIconUrl =
      "data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC"
      "9zdmciPjwvc3ZnPg==";
  AutocompleteMatch match = SendSingleSuggestionWithIconUrl(kDataIconUrl);
  EXPECT_TRUE(match.image_url.is_empty());
}

}  // namespace
