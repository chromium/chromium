// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/unscoped_extension_provider_delegate_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "chrome/common/extensions/api/omnibox.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_action_concepts.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_provider_listener.h"
#include "components/omnibox/browser/extension_suggestion.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/suggestion_group_util.h"
#include "components/omnibox/browser/test_scheme_classifier.h"
#include "components/omnibox/browser/unscoped_extension_provider.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/test_event_router.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace {

constexpr char kExtensionId[] = "abcdefghijklmnopabcdefghijklmnop";
constexpr char kSecondExtensionId[] = "ponmlkjihgfedcbaponmlkjihgfedcba";

// Matches `kUnscopedExtensionRelevance` in
// `unscoped_extension_provider_delegate_impl.cc`.
constexpr int kExpectedTypedRelevance = 2000;

ExtensionSuggestion MakeSuggestion(
    std::string content = "suggestion content",
    std::string description = "suggestion description",
    bool deletable = false,
    ACMatchClassifications classifications = {{0, ACMatchClassification::NONE}},
    std::optional<std::vector<ExtensionSuggestion::Action>> actions =
        std::nullopt,
    std::optional<std::string> icon_url = std::nullopt) {
  return ExtensionSuggestion(std::move(content), std::move(description),
                             deletable, std::move(classifications),
                             std::move(actions), std::move(icon_url));
}

class UnscopedExtensionProviderDelegateImplTest
    : public testing::Test,
      public AutocompleteProviderListener {
 protected:
  // AutocompleteProviderListener:
  void OnProviderUpdate(bool updated_matches,
                        const AutocompleteProvider* provider) override {
    provider_update_count_++;
    last_updated_matches_ = updated_matches;
  }

  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    event_router_ = extensions::CreateAndUseTestEventRouter(profile_.get());
    render_process_host_ =
        std::make_unique<content::MockRenderProcessHost>(profile_.get());
    template_url_service()->Load();
    RegisterExtensionTemplateUrl(kExtensionId, "Test Extension", "ext",
                                 "https://example.com/search?q={searchTerms}");
    client_.set_template_url_service(template_url_service());
    provider_ = base::MakeRefCounted<UnscopedExtensionProvider>(&client_, this);
    delegate_ = std::make_unique<UnscopedExtensionProviderDelegateImpl>(
        profile_.get(), provider_.get());
  }

  void TearDown() override {
    delegate_.reset();
    provider_.reset();
    render_process_host_.reset();
    event_router_ = nullptr;
    profile_.reset();
  }

  TemplateURLService* template_url_service() {
    return search_engines_test_environment_.template_url_service();
  }

  void RegisterExtensionTemplateUrl(const std::string& extension_id,
                                    const std::string& name,
                                    const std::string& keyword,
                                    const std::string& template_url) {
    template_url_service()->RegisterExtensionControlledTURL(
        extension_id, name, keyword, template_url, base::Time::Now(),
        /*unscoped_mode_allowed=*/true);
  }

  void EnableExtension(const std::string& extension_id,
                       const std::string& name = "Test Extension") {
    scoped_refptr<const extensions::Extension> extension =
        extensions::ExtensionBuilder(name).SetID(extension_id).Build();
    extensions::ExtensionRegistry::Get(profile_.get())->AddEnabled(extension);
  }

  void AddListener(const std::string& extension_id,
                   const std::string& event_name) {
    event_router_->AddEventListenerForTesting(
        event_name, render_process_host_.get(), extension_id);
  }

  AutocompleteInput MakeInput(const std::u16string& text,
                              bool zero_suggest = false) {
    AutocompleteInput input(text, metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    if (zero_suggest) {
      input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    }
    return input;
  }

  AutocompleteMatch SendSingleSuggestionWithIconUrl(
      std::optional<std::string> icon_url) {
    provider_->set_done(false);
    std::vector<ExtensionSuggestion> suggestions;
    suggestions.push_back(
        MakeSuggestion("suggestion content", "suggestion description",
                       /*deletable=*/false, {{0, ACMatchClassification::NONE}},
                       /*actions=*/std::nullopt, std::move(icon_url)));
    delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                         kExtensionId);
    EXPECT_EQ(1u, provider_->matches()->size());
    return provider_->matches()->at(0);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<extensions::TestEventRouter> event_router_ = nullptr;
  std::unique_ptr<content::MockRenderProcessHost> render_process_host_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  MockAutocompleteProviderClient client_;
  scoped_refptr<UnscopedExtensionProvider> provider_;
  std::unique_ptr<UnscopedExtensionProviderDelegateImpl> delegate_;
  int provider_update_count_ = 0;
  bool last_updated_matches_ = false;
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

TEST_F(UnscopedExtensionProviderDelegateImplTest, IconUrlAbsentIgnored) {
  AutocompleteMatch match = SendSingleSuggestionWithIconUrl(std::nullopt);
  EXPECT_TRUE(match.image_url.is_empty());
}

TEST_F(UnscopedExtensionProviderDelegateImplTest, IconUrlInvalidIgnored) {
  AutocompleteMatch match = SendSingleSuggestionWithIconUrl("not a valid url");
  EXPECT_TRUE(match.image_url.is_empty());
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       StartIgnoresDisabledExtensions) {
  delegate_->Start(MakeInput(u"query"), /*minimal_changes=*/false,
                   {kExtensionId});
  EXPECT_TRUE(provider_->done());
  EXPECT_EQ(0, event_router_->GetEventCount(
                   extensions::api::omnibox::OnInputChanged::kEventName));
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       StartDispatchesAndSetsTypedRelevance) {
  EnableExtension(kExtensionId);
  AddListener(kExtensionId,
              extensions::api::omnibox::OnInputChanged::kEventName);

  delegate_->Start(MakeInput(u"query"), /*minimal_changes=*/false,
                   {kExtensionId});
  EXPECT_FALSE(provider_->done());
  EXPECT_EQ(1, event_router_->GetEventCount(
                   extensions::api::omnibox::OnInputChanged::kEventName));

  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("first", "first desc"));
  suggestions.push_back(MakeSuggestion("second", "second desc"));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);

  ASSERT_EQ(2u, provider_->matches()->size());
  EXPECT_EQ(kExpectedTypedRelevance, provider_->matches()->at(0).relevance);
  EXPECT_EQ(kExpectedTypedRelevance - 1, provider_->matches()->at(1).relevance);
  EXPECT_TRUE(provider_->done());
  EXPECT_EQ(1, provider_update_count_);
  EXPECT_TRUE(last_updated_matches_);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       StartSetsZeroSuggestRelevance) {
  EnableExtension(kExtensionId);
  AddListener(kExtensionId,
              extensions::api::omnibox::OnInputChanged::kEventName);

  delegate_->Start(MakeInput(u"", /*zero_suggest=*/true),
                   /*minimal_changes=*/false, {kExtensionId});
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("zps1", "desc1"));
  suggestions.push_back(MakeSuggestion("zps2", "desc2"));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);

  ASSERT_EQ(2u, provider_->matches()->size());
  EXPECT_EQ(omnibox::kUnscopedExtensionZeroSuggestRelevance,
            provider_->matches()->at(0).relevance);
  EXPECT_EQ(omnibox::kUnscopedExtensionZeroSuggestRelevance - 1,
            provider_->matches()->at(1).relevance);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       DiscardsStaleDoneAndEmptySuggestions) {
  provider_->set_done(false);

  // Stale request ID.
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("a", "b"));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/99,
                                       kExtensionId);
  EXPECT_TRUE(provider_->matches()->empty());
  EXPECT_EQ(0, provider_update_count_);

  // Empty suggestions vector.
  delegate_->OnOmniboxSuggestionsReady({}, /*request_id=*/0, kExtensionId);
  EXPECT_TRUE(provider_->matches()->empty());
  EXPECT_TRUE(provider_->suggestion_groups_map().empty());
  EXPECT_EQ(0, provider_update_count_);

  // Provider already done.
  provider_->set_done(true);
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);
  EXPECT_TRUE(provider_->matches()->empty());
  EXPECT_EQ(0, provider_update_count_);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       DiscardsDuplicateExtensionResponseAndAssignsGroups) {
  EnableExtension(kExtensionId);
  EnableExtension(kSecondExtensionId, "Second Extension");
  RegisterExtensionTemplateUrl(
      kSecondExtensionId, "Second Extension", "ext2",
      "https://second.example.com/search?q={searchTerms}");
  delegate_->Start(MakeInput(u"query"), /*minimal_changes=*/false,
                   {kExtensionId, kSecondExtensionId});

  std::vector<ExtensionSuggestion> first;
  first.push_back(MakeSuggestion("one", "desc one"));
  delegate_->OnOmniboxSuggestionsReady(first, /*request_id=*/0, kExtensionId);
  EXPECT_FALSE(provider_->done());
  EXPECT_EQ(1, provider_update_count_);

  // A second response from the same extension in the same request is ignored.
  std::vector<ExtensionSuggestion> duplicate;
  duplicate.push_back(MakeSuggestion("dup", "desc dup"));
  delegate_->OnOmniboxSuggestionsReady(duplicate, /*request_id=*/0,
                                       kExtensionId);
  EXPECT_FALSE(provider_->done());
  EXPECT_EQ(1, provider_update_count_);
  EXPECT_EQ(1u, provider_->matches()->size());

  // Response from the second extension gets its own group/section and finishes.
  std::vector<ExtensionSuggestion> second;
  second.push_back(MakeSuggestion("two", "desc two"));
  delegate_->OnOmniboxSuggestionsReady(second, /*request_id=*/0,
                                       kSecondExtensionId);
  EXPECT_TRUE(provider_->done());
  EXPECT_EQ(2, provider_update_count_);

  ASSERT_EQ(2u, provider_->matches()->size());
  EXPECT_EQ(u"one", provider_->matches()->at(0).fill_into_edit);
  EXPECT_EQ(omnibox::GROUP_UNSCOPED_EXTENSION_1,
            provider_->matches()->at(0).suggestion_group_id);
  EXPECT_EQ(u"two", provider_->matches()->at(1).fill_into_edit);
  EXPECT_EQ(omnibox::GROUP_UNSCOPED_EXTENSION_2,
            provider_->matches()->at(1).suggestion_group_id);

  const omnibox::GroupConfigMap& groups = provider_->suggestion_groups_map();
  ASSERT_TRUE(groups.contains(omnibox::GROUP_UNSCOPED_EXTENSION_1));
  ASSERT_TRUE(groups.contains(omnibox::GROUP_UNSCOPED_EXTENSION_2));
  EXPECT_EQ(omnibox::SECTION_UNSCOPED_EXTENSION_1,
            groups.at(omnibox::GROUP_UNSCOPED_EXTENSION_1).section());
  EXPECT_EQ("ext",
            groups.at(omnibox::GROUP_UNSCOPED_EXTENSION_1).header_text());
  EXPECT_EQ(omnibox::SECTION_UNSCOPED_EXTENSION_2,
            groups.at(omnibox::GROUP_UNSCOPED_EXTENSION_2).section());
  EXPECT_EQ("ext2",
            groups.at(omnibox::GROUP_UNSCOPED_EXTENSION_2).header_text());
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       CapsSuggestionsAtMaxPerExtension) {
  EnableExtension(kExtensionId);
  EnableExtension(kSecondExtensionId, "Second Extension");
  RegisterExtensionTemplateUrl(
      kSecondExtensionId, "Second Extension", "ext2",
      "https://second.example.com/search?q={searchTerms}");
  delegate_->Start(MakeInput(u"query"), /*minimal_changes=*/false,
                   {kExtensionId, kSecondExtensionId});
  std::vector<ExtensionSuggestion> suggestions;
  for (int i = 0; i < 6; ++i) {
    suggestions.push_back(MakeSuggestion("item " + base::NumberToString(i),
                                         "desc " + base::NumberToString(i)));
  }
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);

  ASSERT_EQ(4u, provider_->matches()->size());
  EXPECT_EQ(u"item 0", provider_->matches()->at(0).fill_into_edit);
  EXPECT_EQ(u"item 3", provider_->matches()->at(3).fill_into_edit);

  // A second extension's suggestions are still appended after the first hits
  // the per-extension cap.
  std::vector<ExtensionSuggestion> second;
  second.push_back(MakeSuggestion("second ext", "second desc"));
  delegate_->OnOmniboxSuggestionsReady(second, /*request_id=*/0,
                                       kSecondExtensionId);

  ASSERT_EQ(5u, provider_->matches()->size());
  EXPECT_EQ(u"second ext", provider_->matches()->at(4).fill_into_edit);
  EXPECT_EQ(kExpectedTypedRelevance - 4, provider_->matches()->at(4).relevance);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       StopInvalidatesRequestAndClearsStateWhenRequested) {
  EnableExtension(kExtensionId);
  AddListener(kExtensionId,
              extensions::api::omnibox::OnInputChanged::kEventName);

  delegate_->Start(MakeInput(u"first"), /*minimal_changes=*/false,
                   {kExtensionId});
  delegate_->Stop(/*clear_cached_results=*/false);
  EXPECT_TRUE(provider_->done());

  // Request ID 0 is now stale even if the provider is marked not done.
  provider_->set_done(false);
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("stale", "desc"));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);
  EXPECT_TRUE(provider_->matches()->empty());

  // Request ID 1 is accepted.
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/1,
                                       kExtensionId);
  ASSERT_EQ(1u, provider_->matches()->size());

  // Clearing cached results resets group/match state so Start() can run again.
  delegate_->Stop(/*clear_cached_results=*/true);
  provider_->matches()->clear();
  delegate_->Start(MakeInput(u"second"), /*minimal_changes=*/false,
                   {kExtensionId});
  EXPECT_FALSE(provider_->done());
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/2,
                                       kExtensionId);
  ASSERT_EQ(1u, provider_->matches()->size());
  EXPECT_EQ(omnibox::GROUP_UNSCOPED_EXTENSION_1,
            provider_->matches()->at(0).suggestion_group_id);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       OnOmniboxInputEnteredStopsAndClears) {
  EnableExtension(kExtensionId);
  AddListener(kExtensionId,
              extensions::api::omnibox::OnInputChanged::kEventName);

  delegate_->Start(MakeInput(u"query"), /*minimal_changes=*/false,
                   {kExtensionId});
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("initial", "desc"));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);
  ASSERT_EQ(1u, provider_->matches()->size());

  delegate_->OnOmniboxInputEntered();
  EXPECT_TRUE(provider_->done());

  provider_->matches()->clear();
  provider_->set_done(false);
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);
  EXPECT_TRUE(provider_->matches()->empty());

  // Subsequent Start() succeeds because cached state was cleared.
  delegate_->Start(MakeInput(u"next"), /*minimal_changes=*/false,
                   {kExtensionId});
  EXPECT_FALSE(provider_->done());
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       CreateAutocompleteMatchPopulatesFields) {
  provider_->set_done(false);
  ACMatchClassifications classifications = {
      {0, ACMatchClassification::MATCH},
      {4, ACMatchClassification::NONE},
  };
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("   hello world  ", "line1\nline2",
                                       /*deletable=*/true, classifications));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);

  ASSERT_EQ(1u, provider_->matches()->size());
  const AutocompleteMatch& match = provider_->matches()->at(0);
  EXPECT_EQ(provider_.get(), match.provider);
  EXPECT_TRUE(match.deletable);
  EXPECT_EQ(omnibox::AutocompleteMatchType::kSearchOtherEngine, match.type);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(match.transition,
                                           ui::PAGE_TRANSITION_GENERATED));
  EXPECT_EQ(u"hello world", match.fill_into_edit);
  EXPECT_EQ(u"line1line2", match.contents);
  EXPECT_EQ(classifications, match.contents_class);
  EXPECT_EQ(u"ext", match.keyword);
  EXPECT_EQ(GURL("https://example.com/search?q=+++hello+world++"),
            match.destination_url);
  EXPECT_EQ(omnibox::GROUP_UNSCOPED_EXTENSION_1, match.suggestion_group_id);
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       DeleteSuggestionDispatchesOnlyWhenEnabled) {
  const TemplateURL* turl = template_url_service()->FindTemplateURLForExtension(
      kExtensionId, TemplateURL::OMNIBOX_API_EXTENSION);
  ASSERT_TRUE(turl);

  delegate_->DeleteSuggestion(turl, u"remove me");
  EXPECT_EQ(0, event_router_->GetEventCount(
                   extensions::api::omnibox::OnDeleteSuggestion::kEventName));

  EnableExtension(kExtensionId);
  delegate_->DeleteSuggestion(turl, u"remove me");
  EXPECT_EQ(1, event_router_->GetEventCount(
                   extensions::api::omnibox::OnDeleteSuggestion::kEventName));
}

TEST_F(UnscopedExtensionProviderDelegateImplTest,
       ActionAttachedAndExecutedOnlyWhenEnabled) {
  RegisterExtensionTemplateUrl(
      kSecondExtensionId, "Second Extension", "ext2",
      "https://second.example.com/search?q={searchTerms}");
  AddListener(kExtensionId,
              extensions::api::omnibox::OnActionExecuted::kEventName);
  provider_->set_done(false);

  std::vector<ExtensionSuggestion::Action> actions;
  actions.emplace_back("open_action", "Open", "Open item", gfx::Image());
  std::vector<ExtensionSuggestion> suggestions;
  suggestions.push_back(MakeSuggestion("content", "desc", /*deletable=*/false,
                                       {{0, ACMatchClassification::NONE}},
                                       std::move(actions)));
  delegate_->OnOmniboxSuggestionsReady(suggestions, /*request_id=*/0,
                                       kExtensionId);

  ASSERT_EQ(1u, provider_->matches()->size());
  ASSERT_EQ(1u, provider_->matches()->at(0).actions.size());
  scoped_refptr<OmniboxAction> action = provider_->matches()->at(0).actions[0];
  EXPECT_EQ(OmniboxActionId::EXTENSION_ACTION, action->ActionId());
  EXPECT_EQ(u"Open", action->GetLabelStrings().hint);
  EXPECT_EQ(u"Open item", action->GetLabelStrings().suggestion_contents);

  OmniboxAction::ExecutionContext context(
      client_, base::DoNothing(), base::TimeTicks(),
      ui::mojom::WindowOpenDisposition::kCurrentTab);

  // Disabled extension: no event dispatched, provider remains not done.
  action->Execute(context);
  EXPECT_EQ(0, event_router_->GetEventCount(
                   extensions::api::omnibox::OnActionExecuted::kEventName));
  EXPECT_FALSE(provider_->done());

  // Enabled extension: event dispatched and delegate stops/clears.
  EnableExtension(kExtensionId);
  action->Execute(context);
  EXPECT_EQ(1, event_router_->GetEventCount(
                   extensions::api::omnibox::OnActionExecuted::kEventName));
  EXPECT_TRUE(provider_->done());
}

}  // namespace
