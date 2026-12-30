// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_view.h"

#include <stddef.h>

#include <array>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/test_omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/test_omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/test_omnibox_view.h"
#include "chrome/common/chrome_features.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/paint_vector_icon.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/omnibox/browser/vector_icons.h"  // nogncheck
#include "components/vector_icons/vector_icons.h"     // nogncheck
#endif

using base::ASCIIToUTF16;
using testing::_;
using testing::DoAll;
using testing::Return;
using testing::SaveArg;
using testing::SaveArgPointee;

namespace {

class MockTestOmniboxView : public TestOmniboxView {
 public:
  using TestOmniboxView::TestOmniboxView;
  MOCK_METHOD(void, EmphasizeURLComponents, (), (override));
};

class OmniboxViewTest : public testing::Test {
 public:
  OmniboxViewTest()
      : bookmark_model_(bookmarks::TestBookmarkClient::CreateModel()) {
    // Register the preference needed by `OmniboxEditModel`.
    pref_service_ = std::make_unique<TestingPrefServiceSimple>();
    pref_service_->registry()->RegisterBooleanPref(
        omnibox::kShowAiModeOmniboxButton, true);

    // Create the controller and the view and wire them together.
    auto omnibox_client = std::make_unique<TestOmniboxClient>();
    omnibox_client_ = omnibox_client.get();
    EXPECT_CALL(*client(), GetBookmarkModel())
        .WillRepeatedly(Return(bookmark_model_.get()));
    omnibox_controller_ =
        std::make_unique<OmniboxController>(std::move(omnibox_client));
    omnibox_controller_->SetEditModelForTesting(
        std::make_unique<TestOmniboxEditModel>(
            omnibox_controller_.get(),
            /*pref_service=*/pref_service_.get()));
    view_ = std::make_unique<testing::NiceMock<MockTestOmniboxView>>(
        omnibox_controller_.get());
  }

  MockTestOmniboxView* view() { return view_.get(); }

  TestOmniboxEditModel* model() {
    return static_cast<TestOmniboxEditModel*>(
        omnibox_controller_->edit_model());
  }

  OmniboxController* controller() { return omnibox_controller_.get(); }

  TestOmniboxClient* client() { return omnibox_client_; }

  bookmarks::BookmarkModel* bookmark_model() { return bookmark_model_.get(); }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestingPrefServiceSimple> pref_service_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<testing::NiceMock<MockTestOmniboxView>> view_;
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model_;
  raw_ptr<TestOmniboxClient> omnibox_client_;
};

class OmniboxViewPopupTest : public testing::Test {
 public:
  OmniboxViewPopupTest() {
    // Register the preference needed by `OmniboxEditModel`.
    pref_service_ = std::make_unique<TestingPrefServiceSimple>();
    pref_service_->registry()->RegisterBooleanPref(
        omnibox::kShowAiModeOmniboxButton, true);

    // Create the controller and the view and wire them together.
    auto omnibox_client = std::make_unique<TestOmniboxClient>();
    omnibox_client_ = omnibox_client.get();
    omnibox_controller_ =
        std::make_unique<OmniboxController>(std::move(omnibox_client));
    omnibox_controller_->SetEditModelForTesting(
        std::make_unique<TestOmniboxEditModel>(omnibox_controller_.get(),
                                               pref_service_.get()));
    view_ = std::make_unique<TestOmniboxView>(omnibox_controller_.get());

    model()->set_popup_view(&popup_view_);
    omnibox_controller_->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kClassic);
  }

  TestOmniboxView* view() { return view_.get(); }

  OmniboxController* controller() { return omnibox_controller_.get(); }

  TestOmniboxEditModel* model() {
    return static_cast<TestOmniboxEditModel*>(
        omnibox_controller_->edit_model());
  }

  TestOmniboxClient* client() { return omnibox_client_; }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestingPrefServiceSimple> pref_service_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<TestOmniboxView> view_;
  raw_ptr<TestOmniboxClient> omnibox_client_;
  TestOmniboxPopupView popup_view_;
};
}  // namespace

#if !BUILDFLAG(IS_ANDROID)
// Tests GetIcon returns the default search icon when the match is a search
// query.
TEST_F(OmniboxViewTest, DISABLED_GetIcon_Default) {
  ui::ImageModel expected_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSearchIcon
          : vector_icons::kSearchChromeRefreshOldIcon,
      gfx::kPlaceholderColor, gfx::kFaviconSize);

  ui::ImageModel icon = view()->GetIcon(
      gfx::kFaviconSize, gfx::kPlaceholderColor, gfx::kPlaceholderColor,
      gfx::kPlaceholderColor, gfx::kPlaceholderColor, base::DoNothing(), false);

  EXPECT_EQ(expected_icon, icon);
}

// Tests GetIcon returns the bookmark icon when the match is bookmarked.
TEST_F(OmniboxViewTest, DISABLED_GetIcon_BookmarkIcon) {
  const GURL kUrl("https://bookmarks.com");

  AutocompleteMatch match;
  match.destination_url = kUrl;
  model()->SetCurrentMatchForTest(match);

  bookmark_model()->AddURL(bookmark_model()->bookmark_bar_node(), 0,
                           u"a bookmark", kUrl);

  ui::ImageModel expected_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? omnibox::kStarIcon
          : omnibox::kBookmarkChromeRefreshOldIcon,
      gfx::kPlaceholderColor, gfx::kFaviconSize);

  ui::ImageModel icon = view()->GetIcon(
      gfx::kFaviconSize, gfx::kPlaceholderColor, gfx::kPlaceholderColor,
      gfx::kPlaceholderColor, gfx::kPlaceholderColor, base::DoNothing(), false);

  EXPECT_EQ(expected_icon, icon);
}

// Tests GetIcon returns the keyword search provider favicon when the match is a
// non-Google search query.
TEST_F(OmniboxViewTest, GetIcon_NonGoogleKeywordSearch) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  gfx::Image expected_image =
      gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _))
      .WillOnce(Return(expected_image));

  TemplateURLData data;
  data.SetKeyword(u"foo");
  data.SetURL("https://foo.com");
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.keyword = u"foo";
  model()->SetCurrentMatchForTest(match);

  ui::ImageModel image = view()->GetIcon(
      gfx::kFaviconSize, gfx::kPlaceholderColor, gfx::kPlaceholderColor,
      gfx::kPlaceholderColor, gfx::kPlaceholderColor, base::DoNothing(), false);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.GetImage().ToSkBitmap()->getColor(0, 0));
}

// Tests GetIcon returns the website's favicon when the match is a website.
TEST_F(OmniboxViewTest, GetIcon_Favicon) {
  const GURL kUrl("https://woahDude.com");

  GURL page_url;
  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _))
      .WillOnce(DoAll(SaveArg<0>(&page_url), Return(gfx::Image())));

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kUrlWhatYouTyped;
  match.destination_url = kUrl;
  model()->SetCurrentMatchForTest(match);

  view()->GetIcon(gfx::kFaviconSize, gfx::kPlaceholderColor,
                  gfx::kPlaceholderColor, gfx::kPlaceholderColor,
                  gfx::kPlaceholderColor, base::DoNothing(), false);

  EXPECT_EQ(page_url, kUrl);
}

// Tests GetIcon returns the colored Gemini icon for the @gemini starter pack
// on branded builds when both agent flags are enabled, and falls back to the
// vector icon otherwise.
TEST_F(OmniboxViewTest, GetIcon_GeminiStarterPack) {
  TemplateURLService* turl_service =
      controller()->client()->GetTemplateURLService();
  for (auto& data : template_url_starter_pack_data::GetStarterPackEngines()) {
    turl_service->Add(std::make_unique<TemplateURL>(std::move(*data)));
  }

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);

  auto make_starter_pack_match = [](const std::u16string& keyword) {
    AutocompleteMatch match(nullptr, 1460, false,
                            omnibox::AutocompleteMatchType::kStarterPack);
    match.keyword = keyword;
    match.associated_keyword = keyword;
    return match;
  };
  const AutocompleteMatch gemini_match = make_starter_pack_match(u"@gemini");
  const AutocompleteMatch aimode_match = make_starter_pack_match(u"@aimode");
  AutocompleteMatch unassociated_gemini_match = gemini_match;
  unassociated_gemini_match.associated_keyword.clear();

  constexpr SkColor kBrightVectorColor = SK_ColorBLUE;
  auto get_icon = [&](const AutocompleteMatch& match, bool dark_mode) {
    model()->SetCurrentMatchForTest(match);
    return view()->GetIcon(gfx::kFaviconSize, gfx::kPlaceholderColor,
                           gfx::kPlaceholderColor, kBrightVectorColor,
                           gfx::kPlaceholderColor, base::DoNothing(),
                           dark_mode);
  };
  const ui::ImageModel expected_gemini_vector_icon =
      ui::ImageModel::FromVectorIcon(omnibox::kSparkIcon, kBrightVectorColor,
                                     gfx::kFaviconSize);

  {
    base::test::ScopedFeatureList both_enabled;
    both_enabled.InitWithFeatures(
        {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
    gfx::Image helper_icon = OmniboxEditModel::GetGeminiStarterPackIcon();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    ASSERT_FALSE(helper_icon.IsEmpty());
    EXPECT_EQ(helper_icon.Size(), gfx::Size(128, 128));
    for (bool dark_mode : {false, true}) {
      SCOPED_TRACE(dark_mode);
      ui::ImageModel icon = get_icon(gemini_match, dark_mode);
      ASSERT_TRUE(icon.IsImage());
      EXPECT_TRUE(gfx::test::AreImagesEqual(icon.GetImage(), helper_icon));
    }
#else
    EXPECT_TRUE(helper_icon.IsEmpty());
    EXPECT_EQ(get_icon(gemini_match, /*dark_mode=*/false),
              expected_gemini_vector_icon);
#endif
    EXPECT_TRUE(get_icon(aimode_match, /*dark_mode=*/false).IsVectorIcon());
    EXPECT_TRUE(get_icon(unassociated_gemini_match, /*dark_mode=*/false)
                    .IsVectorIcon());
  }

  {
    base::test::ScopedFeatureList omnibox_flag_disabled;
    omnibox_flag_disabled.InitWithFeatures(
        {features::kAgents}, {omnibox::kFeaturedAgentExtensionSearch});
    EXPECT_EQ(get_icon(gemini_match, /*dark_mode=*/false),
              expected_gemini_vector_icon);
  }

  {
    base::test::ScopedFeatureList agents_flag_disabled;
    agents_flag_disabled.InitWithFeatures(
        {omnibox::kFeaturedAgentExtensionSearch}, {features::kAgents});
    EXPECT_EQ(get_icon(gemini_match, /*dark_mode=*/false),
              expected_gemini_vector_icon);
  }
}

// Tests GetIcon returns the extension icon for a valid featured agent extension
// match and falls back to the vector icon when the icon is empty, the match is
// stale, the extension is disabled, or the feature flag is off.
TEST_F(OmniboxViewTest, GetIcon_FeaturedAgentExtension) {
  constexpr char kExtensionId[] = "ext_agent";
  constexpr char kExtensionUrl[] =
      "chrome-extension://ext_agent/?q={searchTerms}";

  TemplateURLService* turl_service = client()->GetTemplateURLService();
  turl_service->Load();
  turl_service->RegisterExtensionControlledTURL(
      kExtensionId, "My Agent", "@agent", kExtensionUrl,
      base::Time::FromSecondsSinceUnixEpoch(100),
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/true);
  const TemplateURL* agent_turl =
      turl_service->GetTemplateURLForKeyword(u"@agent");
  ASSERT_NE(agent_turl, nullptr);

  auto* provider_client = static_cast<FakeAutocompleteProviderClient*>(
      controller()->autocomplete_controller()->autocomplete_provider_client());
  provider_client->set_enabled_agent_extensions({kExtensionId});

  AutocompleteProvider* featured_search_provider = nullptr;
  for (const auto& provider :
       controller()->autocomplete_controller()->providers()) {
    if (provider->type() == AutocompleteProvider::Type::kFeaturedSearch) {
      featured_search_provider = provider.get();
      break;
    }
  }
  ASSERT_NE(featured_search_provider, nullptr);

  AutocompleteMatch agent_match(
      featured_search_provider, 1466, false,
      omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch);
  agent_match.keyword = u"@agent";
  agent_match.associated_keyword = u"@agent";
  agent_match.destination_url = GURL(kExtensionUrl);

  AutocompleteMatch stale_match = agent_match;
  stale_match.destination_url =
      GURL("chrome-extension://other_ext/?q={searchTerms}");

  constexpr SkColor kVectorColor = SK_ColorGREEN;
  const ui::ImageModel expected_vector_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? omnibox::kPublicIcon
                                        : omnibox::kPageChromeRefreshOldIcon,
      kVectorColor, gfx::kFaviconSize);
  const gfx::Image expected_image =
      gfx::test::CreateImage(gfx::kFaviconSize, gfx::kFaviconSize, SK_ColorRED);

  auto get_icon = [&](const AutocompleteMatch& match) {
    model()->SetCurrentMatchForTest(match);
    return view()->GetIcon(gfx::kFaviconSize, gfx::kPlaceholderColor,
                           kVectorColor, gfx::kPlaceholderColor,
                           gfx::kPlaceholderColor, base::DoNothing(),
                           /*dark_mode=*/false);
  };

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);
  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);
  EXPECT_CALL(*client(), GetExtensionIcon(_)).Times(0);
  EXPECT_CALL(*client(), GetExtensionIcon(agent_turl))
      .WillOnce(Return(expected_image))
      .WillOnce(Return(gfx::Image()));

  {
    base::test::ScopedFeatureList feature_enabled(
        omnibox::kFeaturedAgentExtensionSearch);

    ui::ImageModel icon = get_icon(agent_match);
    ASSERT_TRUE(icon.IsImage());
    EXPECT_TRUE(gfx::test::AreImagesEqual(icon.GetImage(), expected_image));

    // Empty extension icon falls back to the vector icon.
    EXPECT_EQ(get_icon(agent_match), expected_vector_icon);

    // Stale match (keyword now resolves to a different extension URL).
    EXPECT_EQ(get_icon(stale_match), expected_vector_icon);

    // Extension disabled or no longer eligible as an agent.
    provider_client->set_enabled_agent_extensions({});
    EXPECT_EQ(get_icon(agent_match), expected_vector_icon);
    provider_client->set_enabled_agent_extensions({kExtensionId});
  }

  {
    base::test::ScopedFeatureList feature_disabled;
    feature_disabled.InitAndDisableFeature(
        omnibox::kFeaturedAgentExtensionSearch);
    EXPECT_EQ(get_icon(agent_match), expected_vector_icon);
  }
}

// Tests GetIcon returns the search aggregator's favicon by bitmap when the
// match is a non-Google search query with search aggregator keyword.
TEST_F(OmniboxViewPopupTest, GetIcon_SearchAggregatorKeywordSearch) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);
  gfx::Image expected_image =
      gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

  EXPECT_CALL(*client(), GetFaviconForKeywordSearchProvider(_, _)).Times(0);

  TemplateURLData data;
  data.SetKeyword(u"foo");
  data.SetURL("https://foo.com");
  data.favicon_url = GURL("https://foo.com/icon.png");
  data.policy_origin = TemplateURLData::PolicyOrigin::kSearchAggregator;
  TemplateURL* turl = controller()->client()->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(turl);

  // Sets the icon bitmap for search aggregator.
  model()->SetIconBitmap(GURL("https://foo.com/icon.png"), bitmap);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.keyword = u"foo";
  model()->SetCurrentMatchForTest(match);

  ui::ImageModel image = view()->GetIcon(
      gfx::kFaviconSize, gfx::kPlaceholderColor, gfx::kPlaceholderColor,
      gfx::kPlaceholderColor, gfx::kPlaceholderColor, base::DoNothing(), false);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.GetImage().ToSkBitmap()->getColor(0, 0));
}

// Tests GetIcon returns the website's favicon when the match is a website.
TEST_F(OmniboxViewPopupTest, GetIcon_IconUrl) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorRED);

  EXPECT_CALL(*client(), GetFaviconForPageUrl(_, _)).Times(0);

  // Creates a set of matches.
  ACMatches matches;
  AutocompleteMatch match(nullptr, 1000, false,
                          omnibox::AutocompleteMatchType::kNavsuggest);
  match.icon_url = GURL("https://example.com/icon.png");
  matches.push_back(match);
  AutocompleteResult* result =
      &controller()->autocomplete_controller()->published_result_;
  result->AppendMatches(matches);
  model()->SetCurrentMatchForTest(match);

  // Sets the icon bitmap for search aggregator match.
  model()->SetIconBitmap(GURL("https://example.com/icon.png"), bitmap);

  ui::ImageModel image = view()->GetIcon(
      gfx::kFaviconSize, gfx::kPlaceholderColor, gfx::kPlaceholderColor,
      gfx::kPlaceholderColor, gfx::kPlaceholderColor, base::DoNothing(), false);
  gfx::test::CheckColors(bitmap.getColor(0, 0),
                         image.GetImage().ToSkBitmap()->getColor(0, 0));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests GetStateChanges correctly determines if text was deleted.
TEST_F(OmniboxViewTest, GetStateChanges_DeletedText) {
  {
    // Continuing autocompletion
    auto state_before =
        TestOmniboxView::CreateState("google.com", 10, 3);  // goo[gle.com]
    auto state_after = TestOmniboxView::CreateState("goog", 4, 4);  // goog|
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_FALSE(state_changes.just_deleted_text);
  }
  {
    // Typing not the autocompletion
    auto state_before =
        TestOmniboxView::CreateState("google.com", 1, 10);  // g[oogle.com]
    auto state_after = TestOmniboxView::CreateState("gi", 2, 2);  // gi|
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_FALSE(state_changes.just_deleted_text);
  }
  {
    // Deleting autocompletion
    auto state_before =
        TestOmniboxView::CreateState("google.com", 1, 10);       // g[oogle.com]
    auto state_after = TestOmniboxView::CreateState("g", 1, 1);  // g|
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_TRUE(state_changes.just_deleted_text);
  }
  {
    // Inserting
    auto state_before =
        TestOmniboxView::CreateState("goole.com", 3, 3);  // goo|le.com
    auto state_after =
        TestOmniboxView::CreateState("google.com", 4, 4);  // goog|le.com
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_FALSE(state_changes.just_deleted_text);
  }
  {
    // Deleting
    auto state_before =
        TestOmniboxView::CreateState("googgle.com", 5, 5);  // googg|le.com
    auto state_after =
        TestOmniboxView::CreateState("google.com", 4, 4);  // goog|le.com
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_TRUE(state_changes.just_deleted_text);
  }
  {
    // Replacing
    auto state_before =
        TestOmniboxView::CreateState("goojle.com", 3, 4);  // goo[j]le.com
    auto state_after =
        TestOmniboxView::CreateState("google.com", 4, 4);  // goog|le.com
    auto state_changes =
        TestOmniboxView::GetStateChanges(state_before, state_after);
    EXPECT_FALSE(state_changes.just_deleted_text);
  }
}

// Tests `RevertAll()` does not invoke `TextChanged()` a second time when
// `kOmniboxSkipRedundantLocationBarUpdates` is enabled.
TEST_F(OmniboxViewTest, RevertAllSkipsDuplicateTextChanged) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        omnibox::kOmniboxSkipRedundantLocationBarUpdates);
    EXPECT_CALL(*view(), EmphasizeURLComponents()).Times(1);
    view()->RevertAll();
    testing::Mock::VerifyAndClearExpectations(view());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        omnibox::kOmniboxSkipRedundantLocationBarUpdates);
    EXPECT_CALL(*view(), EmphasizeURLComponents()).Times(2);
    view()->RevertAll();
    testing::Mock::VerifyAndClearExpectations(view());
  }
}
