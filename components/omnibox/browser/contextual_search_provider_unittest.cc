// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/contextual_search_provider.h"

#include <memory>
#include <ranges>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_provider_listener.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/test_scheme_classifier.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#endif

class ContextualSearchProviderTest : public testing::Test,
                                     public AutocompleteProviderListener {
 public:
  ContextualSearchProviderTest() = default;
  ContextualSearchProviderTest(const ContextualSearchProviderTest&) = delete;
  ContextualSearchProviderTest& operator=(const ContextualSearchProviderTest&) =
      delete;

  void SetUp() override {
    contextual_search_config_.Get().show_open_lens_action = true;
    client_ = std::make_unique<FakeAutocompleteProviderClient>();
    provider_ = new ContextualSearchProvider(client_.get(), this);
  }

 protected:
  // AutocompleteProviderListener:
  void OnProviderUpdate(bool updated_matches,
                        const AutocompleteProvider* provider) override {}

  base::test::TaskEnvironment task_environment_;
  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::ContextualSearch>
      contextual_search_config_;
  std::unique_ptr<FakeAutocompleteProviderClient> client_;
  scoped_refptr<ContextualSearchProvider> provider_;
};

TEST_F(ContextualSearchProviderTest, LensAdActionConditions) {
  auto has_actions = [this] {
    return std::ranges::any_of(provider_->matches(), [](const auto& match) {
      return !!match.takeover_action;
    });
  };
  EXPECT_CALL(*client_, IsLensEnabled()).WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));

  {
    AutocompleteInput input(u"nonempty input text",
                            metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_DEFAULT);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_FALSE(has_actions());
  }
  {
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_TRUE(has_actions());
  }
  {
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("chrome://flags"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_FALSE(has_actions());
  }
  {
    // Include action for local files.
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("file:///home/me/personal/local/file.pdf"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_TRUE(has_actions());
  }
  {
    // Exclude action from other local schemes.
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("chrome://flags"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_FALSE(has_actions());
  }
  {
    // Lens action missing if Lens is disabled.
    EXPECT_CALL(*client_, IsLensEnabled()).WillOnce(testing::Return(false));
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_FALSE(has_actions());
  }
  {
    // When backspacing to empty input, action should not be shown.
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_DEFAULT);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    EXPECT_FALSE(has_actions());
  }
}

TEST_F(ContextualSearchProviderTest, LensAdActionShownWithoutLensForCoBrowse) {
  auto has_actions = [this] {
    return std::ranges::any_of(provider_->matches(), [](const auto& match) {
      return !!match.takeover_action;
    });
  };
  EXPECT_CALL(*client_, IsLensEnabled()).WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*client_, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*client_, CanOpenCoBrowsePanelWithoutLens())
      .WillRepeatedly(testing::Return(true));

  AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                          TestSchemeClassifier());
  input.set_current_url(GURL("https://example.com"));
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  provider_->Start(input, false);
  EXPECT_TRUE(provider_->done());
  EXPECT_TRUE(has_actions());

  // The action is still restricted to web pages.
  input.set_current_url(GURL("chrome://flags"));
  provider_->Start(input, false);
  EXPECT_TRUE(provider_->done());
  EXPECT_FALSE(has_actions());
}

TEST_F(ContextualSearchProviderTest, LensAdActionFillsEditAndElidesWwwOnly) {
  EXPECT_CALL(*client_, IsLensEnabled()).WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));
  {
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://something.example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    const AutocompleteMatch& match = provider_->matches()[0];
    EXPECT_FALSE(match.fill_into_edit.empty());
    EXPECT_EQ(match.contents, u"something.example.com");
  }
  {
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("https://www.example.com"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    const AutocompleteMatch& match = provider_->matches()[0];
    EXPECT_FALSE(match.fill_into_edit.empty());
    EXPECT_EQ(match.contents, u"example.com");
  }
  {
    AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                            TestSchemeClassifier());
    input.set_current_url(GURL("file:///home/personal/file.pdf"));
    input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    const AutocompleteMatch& match = provider_->matches()[0];
    EXPECT_FALSE(match.fill_into_edit.empty());
    EXPECT_EQ(match.contents, u"");
  }
}

TEST_F(ContextualSearchProviderTest, LensAdActionShowsSidePanelDescription) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGSuggestionSidePanelDescription", "true"}});
  EXPECT_CALL(*client_, IsLensEnabled()).WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));

  AutocompleteInput input(u"", metrics::OmniboxEventProto::OTHER,
                          TestSchemeClassifier());
  input.set_current_url(GURL("https://www.example.com"));
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  auto start_and_get_contents = [&] {
    provider_->Start(input, false);
    EXPECT_TRUE(provider_->done());
    return provider_->matches()[0].contents;
  };

  // The action falls back to the Lens overlay, so the host is shown.
  EXPECT_CALL(*client_, ShouldOpenCoBrowsePanel())
      .WillRepeatedly(testing::Return(false));
  EXPECT_EQ(start_and_get_contents(), u"example.com");

  // The action opens the cobrowse side panel.
  EXPECT_CALL(*client_, ShouldOpenCoBrowsePanel())
      .WillRepeatedly(testing::Return(true));
  EXPECT_EQ(
      start_and_get_contents(),
      l10n_util::GetStringUTF16(IDS_CONTEXTUAL_SEARCH_OPENS_IN_SIDE_PANEL));

  // The action opens the composebox instead of the side panel.
  EXPECT_CALL(*client_, ShouldOpenComposeboxForAskG())
      .WillRepeatedly(testing::Return(true));
  EXPECT_EQ(start_and_get_contents(), u"example.com");
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ContextualSearchProviderTest,
       MobileContextualSuggestionsMvtAblationSkipsWebAction) {
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::android::device_info::set_is_desktop_for_testing(false);

  EXPECT_CALL(*client_, IsLensEnabled()).WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));

  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::MobileContextualSuggestions>
      mobile_contextual;
  mobile_contextual.Get().enabled = true;
  mobile_contextual.Get().arm =
      omnibox_feature_configs::MobileContextualSuggestions::Arm::kMvtAblation;

  AutocompleteInput web_input(u"", metrics::OmniboxEventProto::OTHER,
                              TestSchemeClassifier());
  web_input.set_current_url(GURL("https://www.example.com"));
  web_input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  provider_->Start(web_input, false);
  EXPECT_TRUE(provider_->matches().empty());

  // Android widgets are outside mobile contextual suggestions eligibility.
  AutocompleteInput widget_input(
      u"", metrics::OmniboxEventProto::ANDROID_SHORTCUTS_WIDGET,
      TestSchemeClassifier());
  widget_input.set_current_url(GURL("https://www.example.com"));
  widget_input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  provider_->Start(widget_input, false);
  EXPECT_EQ(provider_->matches().size(), 1u);

  // Non-ablation arms keep generating the Ask shortcut on web.
  mobile_contextual.Get().arm = omnibox_feature_configs::
      MobileContextualSuggestions::Arm::kTitleAskBottom;
  provider_->Start(web_input, false);
  EXPECT_EQ(provider_->matches().size(), 1u);

  // Non-Google DSE bypasses MVT ablation suppression.
  mobile_contextual.Get().arm =
      omnibox_feature_configs::MobileContextualSuggestions::Arm::kMvtAblation;
  TemplateURLService* template_url_service = client_->GetTemplateURLService();
  TemplateURLData data;
  data.SetShortName(u"other");
  data.SetURL("https://www.notgoogle.com/?q={searchTerms}");
  TemplateURL* non_google =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(non_google);
  provider_->Start(web_input, false);
  EXPECT_EQ(provider_->matches().size(), 1u);
}
#endif  // BUILDFLAG(IS_ANDROID)
