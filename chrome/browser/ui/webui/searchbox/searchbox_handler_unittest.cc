// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/test_omnibox_view.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_omnibox_client.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/pref_names.h"
#include "components/omnibox/browser/actions/tab_switch_action.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/fake_autocomplete_provider.h"
#include "components/omnibox/browser/fusebox_action.mojom.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/suggest_template_info.mojom.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/variations_ids_provider.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui_data_source.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/common/extension_features.h"
#include "lens_searchbox_handler.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "realbox_handler.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"

// Exclude desktop-only headers for WebuiOmniboxHandler and
// OmniboxComposeboxHandler, which are dedicated to the desktop Omnibox Popup
// and not compiled on Android.
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/searchbox/omnibox_composebox_handler.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/common/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "ui/gfx/range/range.h"
#endif

namespace {
class RealboxHandlerPublic : public RealboxHandler {
 public:
  using RealboxHandler::RealboxHandler;
  using SearchboxHandler::autocomplete_controller;
  using SearchboxHandler::autocomplete_controller_observation_;
  using SearchboxHandler::client;
  using SearchboxHandler::omnibox_controller;
  using SearchboxHandler::OpenMatch;
  using SearchboxHandler::SetAutocompleteControllerForTesting;
#if BUILDFLAG(IS_ANDROID)
  using ContextualSearchboxHandler::drive_upload_click_callback_;
  using ContextualSearchboxHandler::GetValidInputState;
  using ContextualSearchboxHandler::input_state_model_;
  using ContextualSearchboxHandler::ProcessPickedDriveFiles;
  using ContextualSearchboxHandler::ShowDrivePicker;
  using ContextualSearchboxHandler::UpdateDrivePickerAvailability;
#endif
};

class LensSearchboxHandlerPublic : public LensSearchboxHandler {
 public:
  using LensSearchboxHandler::LensSearchboxHandler;
  using SearchboxHandler::autocomplete_controller_observation_;
  using SearchboxHandler::client;
  using SearchboxHandler::omnibox_controller;
  using SearchboxHandler::OpenMatch;
  using SearchboxHandler::SetAutocompleteControllerForTesting;
};
}  // namespace

class SearchboxHandlerTest : public ::testing::Test {
 public:
  SearchboxHandlerTest() = default;

  SearchboxHandlerTest(const SearchboxHandlerTest&) = delete;
  SearchboxHandlerTest& operator=(const SearchboxHandlerTest&) = delete;
  ~SearchboxHandlerTest() override = default;

  content::TestWebUIDataSource* source() { return source_.get(); }
  TestingProfile* profile() { return profile_.get(); }

 protected:
  testing::NiceMock<MockSearchboxPage> page_;
  raw_ptr<testing::NiceMock<MockAutocompleteController>>
      autocomplete_controller_;
  raw_ptr<testing::NiceMock<MockOmniboxEditModel>> omnibox_edit_model_;

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<content::TestWebUIDataSource> source_;
  std::unique_ptr<TestingProfile> profile_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};

  void SetUp() override {
    source_ = content::TestWebUIDataSource::Create("test-data-source");

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory());
    profile_builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    profile_ = profile_builder.Build();

    ASSERT_EQ(
        variations::VariationsIdsProvider::ForceIdsResult::SUCCESS,
        variations::VariationsIdsProvider::GetInstance()
            ->ForceVariationIdsForTesting(
                /*variation_ids=*/{"100"}, /*command_line_variation_ids=*/""));
  }

  void TearDown() override {
    omnibox_edit_model_ = nullptr;
    autocomplete_controller_ = nullptr;
  }

  std::vector<searchbox::mojom::InputKeywordModelPtr>
  FetchAvailableKeywordModels() {
    testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
    ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
    BrowserWindowFeatures browser_window_features;
    SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                    browser_window_features,
                                    unowned_user_data_host);
#else
    ON_CALL(browser_window_interface, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(browser_window_interface, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
    auto web_contents = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    webui::SetBrowserWindowInterface(web_contents.get(),
                                     &browser_window_interface);

    std::vector<searchbox::mojom::InputKeywordModelPtr> models;
    testing::NiceMock<MockSearchboxPage> page;
    EXPECT_CALL(page, SetAvailableKeywordModels(testing::_, testing::_))
        .WillOnce(
            [&](std::vector<searchbox::mojom::InputKeywordModelPtr> sent_models,
                const std::string&) { models = std::move(sent_models); });

    auto handler = std::make_unique<RealboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page.BindAndGetRemote(), profile(), web_contents.get(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
    page.FlushForTesting();
    return models;
  }
};

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictSetsDragAndDrop) {
  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_FALSE(*strings.FindBool("composeboxContextDragAndDropEnabled"));

  base::DictValue strings_with_drag = SearchboxHandler::GetWebUIDataSourceDict(
      profile(), {.session_allows_drag_and_drop = true});
  EXPECT_TRUE(
      *strings_with_drag.FindBool("composeboxContextDragAndDropEnabled"));
}

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictSetsVoiceWaiting) {
  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_NE(nullptr, strings.Find("voiceWaiting"));
}

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictSetsTabsHeaderEnabled) {
  {
    base::test::ScopedFeatureList scoped_feature_list(
        omnibox::kContextManagementInComposebox);
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_TRUE(*strings.FindBool("composeboxTabsHeaderEnabled"));
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kContextManagementInComposebox,
        {{"enable_tabs_header", "false"}});
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_FALSE(*strings.FindBool("composeboxTabsHeaderEnabled"));
    EXPECT_TRUE(*strings.FindBool("ShowContextMenuHeaders"));
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        omnibox::kContextManagementInComposebox);
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_TRUE(*strings.FindBool("composeboxTabsHeaderEnabled"));
  }
}

TEST_F(SearchboxHandlerTest,
       GetWebUIDataSourceDictVoiceSearchCoherenceKeepLegacyUi) {
  {
    base::test::ScopedFeatureList scoped_feature_list(
        omnibox::kVoiceSearchCoherenceSearchbox);
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_TRUE(
        *strings.FindBool("voiceSearchCoherenceAnySearchboxExperimentEnabled"));
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kVoiceSearchCoherenceSearchbox,
        {{"VoiceSearchCoherenceRealboxKeepLegacyUi", "true"}});
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_FALSE(
        *strings.FindBool("voiceSearchCoherenceAnySearchboxExperimentEnabled"));
  }
}

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictKeywordSpaceTriggering) {
  profile()->GetPrefs()->SetBoolean(omnibox::kKeywordSpaceTriggeringEnabled,
                                    false);
  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_FALSE(*strings.FindBool("keywordSpaceTriggeringEnabled"));

  profile()->GetPrefs()->SetBoolean(omnibox::kKeywordSpaceTriggeringEnabled,
                                    true);
  strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_TRUE(*strings.FindBool("keywordSpaceTriggeringEnabled"));
}

TEST_F(SearchboxHandlerTest,
       GetWebUIDataSourceDictHasProfileIndependentAndDependentValues) {
  base::DictValue independent_strings =
      SearchboxHandler::GetProfileIndependentWebUIDataSourceDict({});
  base::DictValue dependent_strings =
      SearchboxHandler::GetProfileDependentWebUIDataSourceDict(profile(), {});
  EXPECT_TRUE(independent_strings.contains("searchBoxHint"));
  const std::string* srp_placeholder =
      independent_strings.FindString("searchboxSrpComposePlaceholder");
  ASSERT_NE(srp_placeholder, nullptr);
  EXPECT_EQ(*srp_placeholder,
            l10n_util::GetStringUTF8(
                IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_ASK_GOOGLE));
  EXPECT_TRUE(dependent_strings.contains("keywordSpaceTriggeringEnabled"));

  // Each value is in exactly one of them.
  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_EQ(strings.size(),
            independent_strings.size() + dependent_strings.size());
  for (const auto item : strings) {
    EXPECT_NE(independent_strings.contains(item.first),
              dependent_strings.contains(item.first))
        << item.first;
  }
}

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictComposeboxFileMaxCount) {
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto* prof = Profile::FromBrowserContext(context);
        return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
            *prof->GetPrefs(), nullptr, nullptr, nullptr);
      }));

  auto* service = static_cast<MockAimEligibilityService*>(
      AimEligibilityServiceFactory::GetForProfile(profile()));
  ASSERT_TRUE(service);

  auto* rule_set = service->config().mutable_rule_set();
  auto* image_rule = rule_set->add_input_type_rules();
  image_rule->set_input_type(omnibox::INPUT_TYPE_LENS_IMAGE);
  auto* file_rule = rule_set->add_input_type_rules();
  file_rule->set_input_type(omnibox::INPUT_TYPE_LENS_FILE);

  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_EQ(omnibox::kDefaultMaxTotalInputs,
            strings.FindInt("composeboxFileMaxCount"));
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF8(IDS_NTP_COMPOSE_MAX_IMAGES_REACHED_ERROR,
                                      omnibox::kDefaultMaxTotalInputs),
      *strings.FindString("maxImagesReachedError"));
  EXPECT_EQ(
      l10n_util::GetPluralStringFUTF8(IDS_NTP_COMPOSE_MAX_PDFS_REACHED_ERROR,
                                      omnibox::kDefaultMaxTotalInputs),
      *strings.FindString("maxPdfsReachedError"));

  rule_set->set_max_total_inputs(5);
  image_rule->set_max_instance(3);
  strings = SearchboxHandler::GetWebUIDataSourceDict(profile());
  EXPECT_EQ(5, strings.FindInt("composeboxFileMaxCount"));
  EXPECT_EQ(l10n_util::GetPluralStringFUTF8(
                IDS_NTP_COMPOSE_MAX_IMAGES_REACHED_ERROR, 3),
            *strings.FindString("maxImagesReachedError"));
  EXPECT_EQ(l10n_util::GetPluralStringFUTF8(
                IDS_NTP_COMPOSE_MAX_PDFS_REACHED_ERROR, 5),
            *strings.FindString("maxPdfsReachedError"));

  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(profile(), {});
}

TEST_F(SearchboxHandlerTest, KeywordSpaceTriggeringDynamicPrefChange) {
  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features;
  SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                  browser_window_features,
                                  unowned_user_data_host);
#else
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
  webui::SetBrowserWindowInterface(web_contents.get(),
                                   &browser_window_interface);

  EXPECT_CALL(page_, SetKeywordSpaceTriggeringEnabled(true));
  auto handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page_.BindAndGetRemote(), profile(), web_contents.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));
  page_.FlushForTesting();

  EXPECT_CALL(page_, SetKeywordSpaceTriggeringEnabled(false));
  profile()->GetPrefs()->SetBoolean(omnibox::kKeywordSpaceTriggeringEnabled,
                                    false);
  page_.FlushForTesting();

  EXPECT_CALL(page_, SetKeywordSpaceTriggeringEnabled(true));
  profile()->GetPrefs()->SetBoolean(omnibox::kKeywordSpaceTriggeringEnabled,
                                    true);
  page_.FlushForTesting();
}

TEST_F(SearchboxHandlerTest, OnSpeechAudioLevelChangedForwardsToPage) {
  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features;
  SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                  browser_window_features,
                                  unowned_user_data_host);
#else
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
  webui::SetBrowserWindowInterface(web_contents.get(),
                                   &browser_window_interface);

  auto handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page_.BindAndGetRemote(), profile(), web_contents.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));
  page_.FlushForTesting();

  auto* observer =
      speech::SpeechAudioLevelObserver::FromWebContents(web_contents.get());
  ASSERT_NE(nullptr, observer);

  EXPECT_CALL(page_,
              OnSpeechAudioLevelChanged(testing::FloatNear(0.65f, 1e-4f)));
  observer->NotifySpeechAudioLevelChanged(0.65f);
  page_.FlushForTesting();

  EXPECT_CALL(page_,
              OnSpeechAudioLevelChanged(testing::FloatNear(0.0f, 1e-4f)));
  observer->NotifySpeechAudioLevelChanged(0.0f);
  page_.FlushForTesting();
}

TEST_F(SearchboxHandlerTest, AvailableKeywordModels) {
  auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();

  // Add an active prepopulated engine.
  TemplateURLData active_data;
  active_data.SetShortName(u"Google");
  active_data.SetKeyword(u"google.com");
  active_data.SetURL("https://www.google.com/search?q={searchTerms}");
  active_data.prepopulate_id = 1;
  template_url_service->Add(std::make_unique<TemplateURL>(active_data));

  // Add a custom inactive engine (prepopulate_id == 0, is_active == kFalse).
  TemplateURLData inactive_data;
  inactive_data.SetShortName(u"Inactive");
  inactive_data.SetKeyword(u"inactive.com");
  inactive_data.SetURL("https://inactive.com/search?q={searchTerms}");
  inactive_data.is_active = TemplateURLData::ActiveStatus::kFalse;
  TemplateURL* inactive_engine =
      template_url_service->Add(std::make_unique<TemplateURL>(inactive_data));

  // Add an engine without search terms replacement.
  TemplateURLData no_replacement_data;
  no_replacement_data.SetShortName(u"NoReplacement");
  no_replacement_data.SetKeyword(u"noreplace.com");
  no_replacement_data.SetURL("https://noreplace.com/search");
  no_replacement_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  template_url_service->Add(std::make_unique<TemplateURL>(no_replacement_data));

  // Add an engine with duplicate keyword differing only by case (GOOGLE.COM).
  TemplateURLData duplicate_case_data;
  duplicate_case_data.SetShortName(u"Google Upper");
  duplicate_case_data.SetKeyword(u"GOOGLE.COM");
  duplicate_case_data.SetURL("https://www.google.com/search?q={searchTerms}");
  duplicate_case_data.prepopulate_id = 2;
  template_url_service->Add(std::make_unique<TemplateURL>(duplicate_case_data));

  // Add a starter pack engine (@gemini).
  TemplateURLData gemini_data;
  gemini_data.SetShortName(u"Gemini");
  gemini_data.SetKeyword(u"@gemini");
  gemini_data.SetURL("https://gemini.google.com/prompt?q={searchTerms}");
  gemini_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kGemini);
  gemini_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  template_url_service->Add(std::make_unique<TemplateURL>(gemini_data));

  // Add a starter pack bookmarks engine.
  TemplateURLData bookmarks_data;
  bookmarks_data.SetShortName(u"Bookmarks");
  bookmarks_data.SetKeyword(u"@bookmarks");
  bookmarks_data.SetURL("chrome://bookmarks/?q={searchTerms}");
  bookmarks_data.starter_pack_id = static_cast<int>(
      template_url_starter_pack_data::StarterPackId::kBookmarks);
  bookmarks_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  template_url_service->Add(std::make_unique<TemplateURL>(bookmarks_data));

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features;
  SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                  browser_window_features,
                                  unowned_user_data_host);
#else
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
  webui::SetBrowserWindowInterface(web_contents.get(),
                                   &browser_window_interface);

  std::vector<searchbox::mojom::InputKeywordModelPtr> initial_models;
  EXPECT_CALL(page_, SetAvailableKeywordModels(_, _))
      .WillOnce([&](std::vector<searchbox::mojom::InputKeywordModelPtr> models,
                    const std::string& default_search_provider_keyword) {
        initial_models = std::move(models);
      });

  auto handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page_.BindAndGetRemote(), profile(), web_contents.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));
  page_.FlushForTesting();

  auto has_keyword =
      [](const std::vector<searchbox::mojom::InputKeywordModelPtr>& list,
         const std::string& kw) {
        return std::ranges::any_of(
            list, [&](const auto& m) { return m->keyword == kw; });
      };
  auto count_keywords =
      [](const std::vector<searchbox::mojom::InputKeywordModelPtr>& list,
         const std::string& kw) {
        return std::ranges::count_if(list, [&](const auto& m) {
          return base::EqualsCaseInsensitiveASCII(m->keyword, kw);
        });
      };
  auto get_keyword_model =
      [](const std::vector<searchbox::mojom::InputKeywordModelPtr>& list,
         const std::string& kw) -> const searchbox::mojom::InputKeywordModel* {
    auto it = std::ranges::find_if(
        list, [&](const auto& m) { return m->keyword == kw; });
    return it != list.end() ? it->get() : nullptr;
  };

  // Initial models should contain google.com, but NOT inactive.com or
  // noreplace.com, and duplicate case keywords should be deduplicated to 1.
  EXPECT_TRUE(has_keyword(initial_models, "google.com"));
  EXPECT_EQ(count_keywords(initial_models, "google.com"), 1);
  EXPECT_FALSE(has_keyword(initial_models, "inactive.com"));
  EXPECT_FALSE(has_keyword(initial_models, "noreplace.com"));

  const auto* google_model = get_keyword_model(initial_models, "google.com");
  ASSERT_TRUE(google_model);
  EXPECT_TRUE(google_model->placeholder.empty());
  EXPECT_EQ(google_model->icon_path, "");

  const auto* bookmarks_model = get_keyword_model(initial_models, "@bookmarks");
  ASSERT_TRUE(bookmarks_model);
  EXPECT_FALSE(bookmarks_model->placeholder.empty());

  const auto* gemini_model = get_keyword_model(initial_models, "@gemini");
  ASSERT_TRUE(gemini_model);
  EXPECT_EQ(gemini_model->icon_path,
            features::IsWebUIRoundedIconsEnabled()
                ? "//resources/cr_components/searchbox/icons/spark.svg"
                : "//resources/cr_components/searchbox/icons/spark_old.svg");

  // Now activate the inactive engine via TemplateURLService.
  std::vector<searchbox::mojom::InputKeywordModelPtr> updated_models;
  EXPECT_CALL(page_, SetAvailableKeywordModels(_, _))
      .WillOnce([&](std::vector<searchbox::mojom::InputKeywordModelPtr> models,
                    const std::string& default_search_provider_keyword) {
        updated_models = std::move(models);
      });

  template_url_service->SetIsActiveTemplateURL(inactive_engine, true);
  page_.FlushForTesting();

  // Updated models should now contain inactive.com!
  EXPECT_TRUE(has_keyword(updated_models, "inactive.com"));

  // Now deactivate the engine again.
  std::vector<searchbox::mojom::InputKeywordModelPtr> deactivated_models;
  EXPECT_CALL(page_, SetAvailableKeywordModels(_, _))
      .WillOnce([&](std::vector<searchbox::mojom::InputKeywordModelPtr> models,
                    const std::string& default_search_provider_keyword) {
        deactivated_models = std::move(models);
      });

  template_url_service->SetIsActiveTemplateURL(inactive_engine, false);
  page_.FlushForTesting();

  // Deactivated models should no longer contain inactive.com!
  EXPECT_FALSE(has_keyword(deactivated_models, "inactive.com"));
}

TEST_F(SearchboxHandlerTest,
       AvailableKeywordModelsOmitsKeywordWhenWinningEngineIsDeactivated) {
  auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();

  // Add a deactivated built-in starter pack, plus an active omnibox extension
  // claiming the same keyword. Starter packs outrank extensions regardless of
  // `is_active`, so the deactivated starter pack remains the resolved engine.
  TemplateURLData gemini_data;
  gemini_data.SetShortName(u"Gemini");
  gemini_data.SetKeyword(u"@gemini");
  gemini_data.SetURL("https://gemini.google.com/prompt?q={searchTerms}");
  gemini_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kGemini);
  gemini_data.is_active = TemplateURLData::ActiveStatus::kFalse;
  TemplateURL* deactivated_starter_pack =
      template_url_service->Add(std::make_unique<TemplateURL>(gemini_data));

  template_url_service->RegisterExtensionControlledTURL(
      "ext_id", "Conflicting Extension", "@gemini",
      "chrome-extension://ext_id/?q={searchTerms}", base::Time(),
      /*unscoped_mode_allowed=*/false);

  ASSERT_TRUE(deactivated_starter_pack);
  ASSERT_EQ(template_url_service->GetTemplateURLForKeyword(u"@gemini"),
            deactivated_starter_pack);
  ASSERT_FALSE(deactivated_starter_pack->CanBeUsedForKeywordMatching(
      /*is_off_the_record=*/false));

  const std::vector<searchbox::mojom::InputKeywordModelPtr> models =
      FetchAvailableKeywordModels();
  EXPECT_FALSE(std::ranges::any_of(
      models, [](const auto& m) { return m->keyword == "@gemini"; }));
}

TEST_F(SearchboxHandlerTest,
       AvailableKeywordModelsUsesWinningEngineOnConflict) {
  auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();

  // Add an earlier prepopulated engine, then a higher-priority featured policy
  // engine sharing the same keyword. Both remain in `GetTemplateURLs()`, and
  // `GetTemplateURLForKeyword()` resolves to the featured policy engine.
  TemplateURLData shadowed_data;
  shadowed_data.SetShortName(u"Shadowed");
  shadowed_data.SetKeyword(u"conflict.com");
  shadowed_data.SetURL("https://shadowed.example/?q={searchTerms}");
  shadowed_data.prepopulate_id = 1;
  shadowed_data.safe_for_autoreplace = true;
  template_url_service->Add(std::make_unique<TemplateURL>(shadowed_data));

  TemplateURLData winning_data;
  winning_data.SetShortName(u"Winning Policy");
  winning_data.SetKeyword(u"conflict.com");
  winning_data.SetURL("https://winning.example/?q={searchTerms}");
  winning_data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
  winning_data.featured_by_policy = true;
  winning_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  winning_data.safe_for_autoreplace = false;
  TemplateURL* winning_turl =
      template_url_service->Add(std::make_unique<TemplateURL>(winning_data));
  ASSERT_TRUE(winning_turl);
  ASSERT_EQ(template_url_service->GetTemplateURLForKeyword(u"conflict.com"),
            winning_turl);

  const std::vector<searchbox::mojom::InputKeywordModelPtr> models =
      FetchAvailableKeywordModels();
  EXPECT_EQ(
      std::ranges::count_if(
          models, [](const auto& m) { return m->keyword == "conflict.com"; }),
      1);
  auto it = std::ranges::find_if(
      models, [](const auto& m) { return m->keyword == "conflict.com"; });
  ASSERT_NE(it, models.end());
  EXPECT_EQ((*it)->type, searchbox::mojom::KeywordType::kInstant);
  EXPECT_EQ((*it)->display_text, "Search Winning Policy");
  EXPECT_EQ(
      (*it)->icon_path,
      features::IsWebUIRoundedIconsEnabled()
          ? "//resources/cr_components/searchbox/icons/page_cr23.svg"
          : "//resources/cr_components/searchbox/icons/page_cr23_old.svg");
  EXPECT_EQ((*it)->placeholder, "");
}

TEST_F(SearchboxHandlerTest, CreateInputKeywordModelWithCustomIcon) {
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitWithFeatures(
      {}, {features::kAgents, omnibox::kFeaturedAgentExtensionSearch});

  TemplateURLData data;
  data.SetShortName(u"Gemini");
  data.SetKeyword(u"@gemini");
  data.SetURL("https://gemini.google.com/prompt?q={searchTerms}");
  data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kGemini);
  TemplateURL turl(data);

  auto model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"@gemini", &turl,
      /*client=*/nullptr);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->type, searchbox::mojom::KeywordType::kInKeyword);
  EXPECT_EQ(model->keyword, "@gemini");
  EXPECT_EQ(model->display_text, "Ask Gemini");
  EXPECT_EQ(model->icon_path,
            features::IsWebUIRoundedIconsEnabled()
                ? "//resources/cr_components/searchbox/icons/spark.svg"
                : "//resources/cr_components/searchbox/icons/spark_old.svg");
  EXPECT_EQ(model->placeholder, "Enter a question");
}

TEST_F(SearchboxHandlerTest, CreateInputKeywordModelWithDefaultSearchIcon) {
  TemplateURLData data;
  data.SetShortName(u"Google");
  data.SetKeyword(u"google.com");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL turl(data);

  auto model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kChip, u"google.com", &turl,
      /*client=*/nullptr);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->type, searchbox::mojom::KeywordType::kChip);
  EXPECT_EQ(model->keyword, "google.com");
  EXPECT_EQ(model->display_text, "Search Google");
  EXPECT_EQ(model->icon_path, "");
  EXPECT_EQ(model->placeholder, "");
}

TEST_F(SearchboxHandlerTest,
       CreateInputKeywordModelFallsBackToRawKeywordWhenEngineMissing) {
  auto model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"removed.example", nullptr,
      /*client=*/nullptr);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->type, searchbox::mojom::KeywordType::kInKeyword);
  EXPECT_EQ(model->keyword, "removed.example");
  EXPECT_EQ(model->display_text, "removed.example");
  EXPECT_EQ(model->icon_path, "");
  EXPECT_EQ(model->placeholder, "");
}

TEST_F(SearchboxHandlerTest, CreateInputKeywordModelWithAgentExtensionIcon) {
  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  TemplateURLData agent_data;
  agent_data.SetShortName(u"Agent");
  agent_data.SetKeyword(u"agent");
  agent_data.SetURL("chrome-extension://ext_agent/?q={searchTerms}");
  TemplateURL agent_turl(agent_data, TemplateURL::OMNIBOX_API_EXTENSION,
                         "ext_agent", install_time, false,
                         /*is_agent_extension=*/true);

  TemplateURLData plain_data;
  plain_data.SetShortName(u"Plain");
  plain_data.SetKeyword(u"plain");
  plain_data.SetURL("chrome-extension://ext_plain/?q={searchTerms}");
  TemplateURL plain_turl(plain_data, TemplateURL::OMNIBOX_API_EXTENSION,
                         "ext_plain", install_time, false,
                         /*is_agent_extension=*/false);

  TestOmniboxClient client;

  {
    base::test::ScopedFeatureList disabled_features;
    disabled_features.InitAndDisableFeature(
        omnibox::kFeaturedAgentExtensionSearch);
    EXPECT_CALL(client, GetExtensionIcon(testing::_)).Times(0);
    auto model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"agent", &agent_turl,
        &client);
    ASSERT_TRUE(model);
    EXPECT_EQ(model->icon_path, "");
    testing::Mock::VerifyAndClearExpectations(&client);
  }

  base::test::ScopedFeatureList enabled_features(
      omnibox::kFeaturedAgentExtensionSearch);

  EXPECT_CALL(client, GetExtensionIcon(&agent_turl))
      .WillOnce(
          testing::Return(gfx::test::CreateImage(16, 16, SK_ColorYELLOW)));
  auto model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"agent", &agent_turl,
      &client);
  ASSERT_TRUE(model);
  EXPECT_TRUE(model->icon_path.starts_with("data:image/png;base64,"));
  testing::Mock::VerifyAndClearExpectations(&client);

  // Empty icon and null client fall back to the default (empty) icon path.
  EXPECT_CALL(client, GetExtensionIcon(&agent_turl))
      .WillOnce(testing::Return(gfx::Image()));
  model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"agent", &agent_turl,
      &client);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->icon_path, "");

  model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"agent", &agent_turl,
      /*client=*/nullptr);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->icon_path, "");
  testing::Mock::VerifyAndClearExpectations(&client);

  // Non-agent omnibox extensions keep the default search icon.
  EXPECT_CALL(client, GetExtensionIcon(testing::_)).Times(0);
  model = SearchboxHandler::CreateInputKeywordModel(
      searchbox::mojom::KeywordType::kInKeyword, u"plain", &plain_turl,
      &client);
  ASSERT_TRUE(model);
  EXPECT_EQ(model->icon_path, "");
}

TEST_F(SearchboxHandlerTest, CreateInputKeywordModelWithGeminiStarterPackIcon) {
  TemplateURLData gemini_data;
  gemini_data.SetShortName(u"Gemini");
  gemini_data.SetKeyword(u"@gemini");
  gemini_data.SetURL("https://gemini.google.com/prompt?q={searchTerms}");
  gemini_data.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kGemini);
  TemplateURL gemini_turl(gemini_data);

  TemplateURLData bookmarks_data;
  bookmarks_data.SetShortName(u"Bookmarks");
  bookmarks_data.SetKeyword(u"@bookmarks");
  bookmarks_data.SetURL("chrome://bookmarks/?q={searchTerms}");
  bookmarks_data.starter_pack_id = static_cast<int>(
      template_url_starter_pack_data::StarterPackId::kBookmarks);
  TemplateURL bookmarks_turl(bookmarks_data);

  const std::string expected_spark_icon =
      features::IsWebUIRoundedIconsEnabled()
          ? "//resources/cr_components/searchbox/icons/spark.svg"
          : "//resources/cr_components/searchbox/icons/spark_old.svg";

  {
    base::test::ScopedFeatureList both_enabled;
    both_enabled.InitWithFeatures(
        {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
    auto model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"@gemini", &gemini_turl,
        /*client=*/nullptr);
    ASSERT_TRUE(model);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_ANDROID)
    constexpr std::string_view kPngDataUrlPrefix = "data:image/png;base64,";
    ASSERT_TRUE(model->icon_path.starts_with(kPngDataUrlPrefix));
    std::optional<std::vector<uint8_t>> png_bytes = base::Base64Decode(
        std::string_view(model->icon_path).substr(kPngDataUrlPrefix.size()));
    ASSERT_TRUE(png_bytes.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(*png_bytes);
    ASSERT_FALSE(decoded.isNull());
    EXPECT_EQ(decoded.width(), 40);
    EXPECT_EQ(decoded.height(), 40);

    auto repeated_model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"@gemini", &gemini_turl,
        /*client=*/nullptr);
    ASSERT_TRUE(repeated_model);
    EXPECT_EQ(repeated_model->icon_path, model->icon_path);
#else
    EXPECT_EQ(model->icon_path, expected_spark_icon);
#endif

    // Other starter packs keep their vector icon.
    auto bookmarks_model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"@bookmarks",
        &bookmarks_turl, /*client=*/nullptr);
    ASSERT_TRUE(bookmarks_model);
    EXPECT_FALSE(bookmarks_model->icon_path.empty());
    EXPECT_FALSE(bookmarks_model->icon_path.starts_with("data:"));
  }

  // Toggling either flag off after enabling must still fall back to the vector
  // icon despite the cached data URL.
  {
    base::test::ScopedFeatureList omnibox_flag_disabled;
    omnibox_flag_disabled.InitWithFeatures(
        {features::kAgents}, {omnibox::kFeaturedAgentExtensionSearch});
    auto model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"@gemini", &gemini_turl,
        /*client=*/nullptr);
    ASSERT_TRUE(model);
    EXPECT_EQ(model->icon_path, expected_spark_icon);
  }

  {
    base::test::ScopedFeatureList agents_flag_disabled;
    agents_flag_disabled.InitWithFeatures(
        {omnibox::kFeaturedAgentExtensionSearch}, {features::kAgents});
    auto model = SearchboxHandler::CreateInputKeywordModel(
        searchbox::mojom::KeywordType::kInKeyword, u"@gemini", &gemini_turl,
        /*client=*/nullptr);
    ASSERT_TRUE(model);
    EXPECT_EQ(model->icon_path, expected_spark_icon);
  }
}

TEST_F(SearchboxHandlerTest, GetWebUIDataSourceDictLensSearchHint) {
  // 1. Default state: flag disabled.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        omnibox::kWebUIOmniboxAskGAboutThisPage);
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_EQ(base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                  IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_CONTEXTUAL)),
              *strings.FindString("lensSearchHint"));
  }

  // 2. Flag enabled, but param disabled.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kWebUIOmniboxAskGAboutThisPage,
        {{"Omnibox_AskGLensSearchHintText", "false"}});
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_EQ(base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                  IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_CONTEXTUAL)),
              *strings.FindString("lensSearchHint"));
  }

  // 3. Flag enabled AND param enabled.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kWebUIOmniboxAskGAboutThisPage,
        {{"Omnibox_AskGLensSearchHintText", "true"}});
    base::DictValue strings =
        SearchboxHandler::GetWebUIDataSourceDict(profile());
    EXPECT_EQ(base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                  IDS_TIPS_NOTIFICATIONS_GOOGLE_LENS_TITLE)),
              *strings.FindString("lensSearchHint"));
  }
}

TEST_F(SearchboxHandlerTest, QuestionMarkKeywordInput) {
  content::RenderViewHostTestEnabler test_render_host_factories;
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features;
  SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                  browser_window_features,
                                  unowned_user_data_host);
#else
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
  webui::SetBrowserWindowInterface(web_contents.get(),
                                   &browser_window_interface);

  auto handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page_.BindAndGetRemote(), profile(), web_contents.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));

  // Stop observing the AutocompleteController instance which will be destroyed.
  handler->autocomplete_controller_observation_.Reset();
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  auto* mock_autocomplete_controller = autocomplete_controller.get();
  handler->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler->omnibox_controller());
  auto* mock_omnibox_edit_model = omnibox_edit_model.get();
  handler->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();
  TemplateURLData data;
  data.SetShortName(u"Google");
  data.SetKeyword(u"google.com");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  std::u16string input_text;
  EXPECT_CALL(*mock_omnibox_edit_model, SetUserText(_))
      .Times(1)
      .WillOnce(SaveArg<0>(&input_text));

  AutocompleteInput input;
  EXPECT_CALL(*mock_autocomplete_controller, Start(_))
      .Times(1)
      .WillOnce(SaveArg<0>(&input));

  handler->QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"", /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"google.com",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_TRUE(input.in_keyword_mode());
  EXPECT_TRUE(input.allow_exact_keyword_match());

  testing::Mock::VerifyAndClearExpectations(mock_omnibox_edit_model);
  testing::Mock::VerifyAndClearExpectations(mock_autocomplete_controller);

  handler.reset();
}

TEST_F(SearchboxHandlerTest, QueryAutocomplete_IsOnFocusDoesNotSetUserText) {
  content::RenderViewHostTestEnabler test_render_host_factories;
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost unowned_user_data_host;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features;
  SetupMockBrowserWindowInterface(browser_window_interface, profile(),
                                  browser_window_features,
                                  unowned_user_data_host);
#else
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile()));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(unowned_user_data_host));
#endif
  webui::SetBrowserWindowInterface(web_contents.get(),
                                   &browser_window_interface);

  auto handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      page_.BindAndGetRemote(), profile(), web_contents.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));

  handler->autocomplete_controller_observation_.Reset();
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  handler->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler->omnibox_controller());
  auto* mock_omnibox_edit_model = omnibox_edit_model.get();
  handler->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  // When `is_on_focus` is true, SetUserText should NOT be called.
  EXPECT_CALL(*mock_omnibox_edit_model, SetUserText(_)).Times(0);

  handler->QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"", /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/true, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  testing::Mock::VerifyAndClearExpectations(mock_omnibox_edit_model);

  // When `is_on_focus` is false (user input), SetUserText SHOULD be called.
  EXPECT_CALL(*mock_omnibox_edit_model, SetUserText(std::u16string(u"test")))
      .Times(1);

  handler->QueryAutocomplete(
      1, /*tab_id=*/std::nullopt, u"test",
      /*prevent_inline_autocomplete=*/false, 4,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  testing::Mock::VerifyAndClearExpectations(mock_omnibox_edit_model);

  handler.reset();
}

class RealboxHandlerTest : public SearchboxHandlerTest {
 public:
  RealboxHandlerTest() = default;

  RealboxHandlerTest(const RealboxHandlerTest&) = delete;
  RealboxHandlerTest& operator=(const RealboxHandlerTest&) = delete;
  ~RealboxHandlerTest() override = default;

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<RealboxHandlerPublic> handler_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowFeatures browser_window_features_;
#endif
  ui::UnownedUserDataHost unowned_user_data_host_;

  void SetUp() override {
    SearchboxHandlerTest::SetUp();

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

#if !BUILDFLAG(IS_ANDROID)
    SetupMockBrowserWindowInterface(browser_window_interface_, profile(),
                                    browser_window_features_,
                                    unowned_user_data_host_);
    webui::SetBrowserWindowInterface(web_contents_.get(),
                                     &browser_window_interface_);
#else
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));
    webui::SetBrowserWindowInterface(web_contents_.get(),
                                     &browser_window_interface_);
#endif

    handler_ = std::make_unique<RealboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(), profile(), web_contents_.get(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
  }

  void TearDown() override {
    webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
    SearchboxHandlerTest::TearDown();
    handler_.reset();
  }
};

TEST_F(RealboxHandlerTest, RealboxLensVariationsContainsVariations) {
  base::DictValue strings = SearchboxHandler::GetWebUIDataSourceDict(profile());

  EXPECT_EQ("CGQ", *strings.FindString("searchboxLensVariations"));
}

namespace {
class MockSearchboxHandlerDelegate : public SearchboxHandler::Delegate {
 public:
  MOCK_METHOD(void,
              OnEmbeddedPermissionDialogChanged,
              (bool is_showing, const gfx::Size& prompt_size),
              (override));
  MOCK_METHOD(OmniboxController*, GetOmniboxController, (), (override));
};
}  // namespace

TEST_F(RealboxHandlerTest, OnPermissionPromptChanged) {
  MockSearchboxHandlerDelegate delegate;
  handler_->set_delegate(&delegate);

  // Case: is_showing=true, non-zero size (adds buffer)
  {
    EXPECT_CALL(page_,
                OnPermissionPromptChanged(true, gfx::Size(100 + 40, 200 + 40)));
    EXPECT_CALL(delegate, OnEmbeddedPermissionDialogChanged(
                              true, gfx::Size(100 + 40, 200 + 40)));
    handler_->OnPermissionPromptChanged(true, gfx::Size(100, 200));
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Case: is_showing=true, zero size (does not add buffer)
  {
    EXPECT_CALL(page_, OnPermissionPromptChanged(true, gfx::Size(0, 0)));
    EXPECT_CALL(delegate,
                OnEmbeddedPermissionDialogChanged(true, gfx::Size(0, 0)));
    handler_->OnPermissionPromptChanged(true, gfx::Size(0, 0));
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Case: is_showing=false, non-zero size (does not add buffer, size is 0, 0)
  {
    EXPECT_CALL(page_, OnPermissionPromptChanged(false, gfx::Size(0, 0)));
    EXPECT_CALL(delegate,
                OnEmbeddedPermissionDialogChanged(false, gfx::Size(0, 0)));
    handler_->OnPermissionPromptChanged(false, gfx::Size(100, 200));
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Case: is_showing=false, zero size (does not add buffer, size is 0, 0)
  {
    EXPECT_CALL(page_, OnPermissionPromptChanged(false, gfx::Size(0, 0)));
    EXPECT_CALL(delegate,
                OnEmbeddedPermissionDialogChanged(false, gfx::Size(0, 0)));
    handler_->OnPermissionPromptChanged(false, gfx::Size(0, 0));
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }
}

TEST_F(RealboxHandlerTest,
       UnboundPageDoesNotCrashOnPermissionPromptNotification) {
  MockSearchboxHandlerDelegate delegate;
  RealboxHandlerPublic unbound_handler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      mojo::PendingRemote<searchbox::mojom::Page>(), profile(),
      web_contents_.get(),
      base::BindLambdaForTesting(
          []() -> contextual_search::ContextualSearchSessionHandle* {
            return nullptr;
          }));
  unbound_handler.set_delegate(&delegate);

  EXPECT_CALL(delegate,
              OnEmbeddedPermissionDialogChanged(true, gfx::Size(140, 240)));
  unbound_handler.OnPermissionPromptChanged(true, gfx::Size(100, 200));

  EXPECT_CALL(delegate,
              OnEmbeddedPermissionDialogChanged(false, gfx::Size(0, 0)));
  unbound_handler.OnPermissionPromptChanged(false, gfx::Size(0, 0));
}

TEST_F(RealboxHandlerTest, PromptShowingScopeCombinesOverlappingSources) {
  auto* observer = permissions::PermissionPromptObserver::FromWebContents(
      web_contents_.get());
  ASSERT_NE(nullptr, observer);

  EXPECT_CALL(page_, OnPermissionPromptChanged(true, gfx::Size(0, 0))).Times(1);
  observer->NotifyPermissionPromptChanged(true, gfx::Size());
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Starting a prompt-showing scope (such as an Android OS permission reprompt)
  // while a prompt is already showing does not emit a duplicate notification,
  // and closing the initial prompt keeps `is_showing` true until the scope
  // finishes.
  EXPECT_CALL(page_, OnPermissionPromptChanged(testing::_, testing::_))
      .Times(0);
  base::ScopedClosureRunner prompt_showing_scope =
      observer->CreatePromptShowingScope();
  observer->NotifyPermissionPromptChanged(false, gfx::Size());
  page_.FlushForTesting();
  EXPECT_TRUE(observer->is_showing());
  testing::Mock::VerifyAndClearExpectations(&page_);

  EXPECT_CALL(page_, OnPermissionPromptChanged(false, gfx::Size(0, 0)))
      .Times(1);
  prompt_showing_scope.RunAndReset();
  page_.FlushForTesting();
  EXPECT_FALSE(observer->is_showing());
}

TEST_F(RealboxHandlerTest, GetDriveDisclaimerStatus) {
  base::test::TestFuture<searchbox::mojom::DriveDisclaimerStatus> future;
  handler_->GetDriveDisclaimerStatus(future.GetCallback());
  EXPECT_EQ(searchbox::mojom::DriveDisclaimerStatus::kRestricted,
            future.Take());
}

TEST_F(RealboxHandlerTest, OnDriveUploadClicked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler_->OnDriveUploadClicked(future.GetCallback());
  auto response = future.Take();
  EXPECT_TRUE(response);
}

#if BUILDFLAG(IS_ANDROID)
namespace {
struct AndroidDriveTestContext {
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      session_handle;
  raw_ptr<testing::NiceMock<
      contextual_search::MockContextualSearchContextController>>
      controller;
  testing::NiceMock<MockSearchboxPage> page;
  std::unique_ptr<RealboxHandlerPublic> handler;
};

std::unique_ptr<AndroidDriveTestContext> CreateAndroidDriveTestContext(
    Profile* profile,
    content::WebContents* web_contents) {
  auto ctx = std::make_unique<AndroidDriveTestContext>();
  auto mock_controller = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchContextController>>();
  ctx->controller = mock_controller.get();
  ctx->session_handle =
      ContextualSearchServiceFactory::GetForProfile(profile)
          ->CreateSessionForTesting(std::move(mock_controller),
                                    /*metrics_recorder=*/nullptr);
  ctx->handler = std::make_unique<RealboxHandlerPublic>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      ctx->page.BindAndGetRemote(), profile, web_contents,
      base::BindLambdaForTesting(
          [session = ctx->session_handle.get()]() { return session; }));
  ctx->handler->GetValidInputState();
  return ctx;
}
}  // namespace

TEST_F(RealboxHandlerTest, ShowDrivePicker_NullWindowAndStaleCallback) {
  using DisclaimerStatus =
      drive_picker::DriveDisclaimerController::DisclaimerStatus;

  // Null `WindowAndroid` (default in unit tests) replies with an empty
  // response.
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler_->drive_upload_click_callback_ = future.GetCallback();
  handler_->ShowDrivePicker(DisclaimerStatus::kAccepted);
  auto response = future.Take();
  ASSERT_TRUE(response);
  EXPECT_TRUE(response->files.empty());
  EXPECT_FALSE(handler_->IsDriveUploadPending());

  // A stale callback arriving after cleanup is ignored safely.
  handler_->ShowDrivePicker(DisclaimerStatus::kAccepted);
  EXPECT_FALSE(handler_->IsDriveUploadPending());
}

TEST_F(RealboxHandlerTest, ProcessPickedDriveFiles_IconsLimitAndEmptyId) {
  auto ctx = CreateAndroidDriveTestContext(profile(), web_contents_.get());
  ctx->session_handle->CheckSearchContentSharingSettings(profile()->GetPrefs());
  omnibox::InputState state;
  state.max_total_inputs = 3;
  ctx->handler->input_state_model_->set_state_for_testing(state);

  using DriveUploadParams =
      contextual_search::ContextualSearchSessionHandle::DriveUploadParams;
  std::vector<DriveUploadParams> files;
  files.push_back(
      {.drive_id = "", .mime_type = "text/plain", .file_name = "empty"});
  files.push_back(
      {.drive_id = "bad id", .mime_type = "text/plain", .file_name = "bad"});
  files.push_back(
      {.drive_id = "id_empty_mime", .mime_type = "", .file_name = "nomime"});
  files.push_back({.drive_id = "id_bad_mime",
                   .mime_type = "not a mime\n",
                   .file_name = "badmime"});
  files.push_back({.drive_id = "id_invis_name",
                   .mime_type = "text/plain",
                   .file_name = "\u200B\u202E"});
  files.push_back({.drive_id = "id1",
                   .resource_key = "bad key",
                   .mime_type = " application/pdf\n",
                   .file_name = "d\u200Boc\u202E.pdf"});
  files.push_back({.drive_id = "id2",
                   .resource_key = "valid_key-1",
                   .mime_type = "text/..",
                   .file_name = "dotdot"});
  files.push_back(
      {.drive_id = "id3", .mime_type = "text/plain#frag", .file_name = "frag"});
  files.push_back(
      {.drive_id = "id4", .mime_type = "text/plain", .file_name = "extra"});

  std::vector<std::unique_ptr<lens::ContextualInputData>> uploaded;
  EXPECT_CALL(*ctx->controller, StartFileUploadFlow)
      .Times(3)
      .WillRepeatedly([&](const base::UnguessableToken&,
                          std::unique_ptr<lens::ContextualInputData> data,
                          std::optional<lens::ImageEncodingOptions>) {
        uploaded.push_back(std::move(data));
      });
  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  ctx->handler->drive_upload_click_callback_ = future.GetCallback();
  ctx->handler->ProcessPickedDriveFiles(files);

  auto response = future.Take();
  ASSERT_TRUE(response);
  ASSERT_EQ(uploaded.size(), 3u);
  EXPECT_EQ(uploaded[0]->file_name, "doc.pdf");
  EXPECT_EQ(uploaded[0]->mime_type_string, "application/pdf");
  EXPECT_EQ(uploaded[0]->resource_key, std::nullopt);
  EXPECT_EQ(uploaded[1]->resource_key, "valid_key-1");

  ASSERT_EQ(response->files.size(), 3u);
  EXPECT_EQ(response->files[0]->file_name, "doc.pdf");
  EXPECT_EQ(response->files[0]->mime_type, "application/pdf");
  EXPECT_EQ(response->files[0]->icon_url,
            GURL("https://drive-thirdparty.googleusercontent.com/32/type/"
                 "application/pdf"));
  EXPECT_EQ(response->files[1]->icon_url, std::nullopt);
  EXPECT_EQ(response->files[2]->icon_url, std::nullopt);
  EXPECT_EQ(response->error,
            searchbox::mojom::DriveUploadError::kMaxFilesExceeded);
}

TEST_F(RealboxHandlerTest, UpdateDrivePickerAvailability) {
  // Null `input_state_model_` is handled safely.
  handler_->UpdateDrivePickerAvailability();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  auto ctx = CreateAndroidDriveTestContext(profile(), web_contents_.get());
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_input_types(omnibox::INPUT_TYPE_DRIVE);
  config.add_input_type_configs()->set_input_type(omnibox::INPUT_TYPE_DRIVE);
  ctx->handler->input_state_model_->UpdateConfig(config);
  ctx->handler->input_state_model_->SetIdentityState(
      /*is_signed_in=*/true, /*browser_identity_matches_aim_identity=*/true);
  ctx->handler->input_state_model_->SetDrivePickerAvailable(true);
  EXPECT_TRUE(std::ranges::contains(
      ctx->handler->input_state_model_->GetInputState().allowed_input_types,
      omnibox::INPUT_TYPE_DRIVE));

  // Default test `DriveFilePickerClient::isAvailable()` returns false.
  ctx->handler->UpdateDrivePickerAvailability();
  EXPECT_FALSE(std::ranges::contains(
      ctx->handler->input_state_model_->GetInputState().allowed_input_types,
      omnibox::INPUT_TYPE_DRIVE));
}

TEST_F(SearchboxHandlerTest, GeminiStarterPackIconEmptyOnAndroid) {
  base::test::ScopedFeatureList both_enabled;
  both_enabled.InitWithFeatures(
      {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
  EXPECT_TRUE(OmniboxEditModel::GetGeminiStarterPackIcon().IsEmpty());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(RealboxHandlerTest, AutocompleteController_Start) {
  // Stop observing the AutocompleteController instance which will be destroyed.
  handler_->autocomplete_controller_observation_.Reset();
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  autocomplete_controller_ = autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));
  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler_->omnibox_controller());
  omnibox_edit_model_ = omnibox_edit_model.get();
  handler_->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  {
    SCOPED_TRACE("Empty input");

    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_)).Times(0);

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"", /*prevent_inline_autocomplete=*/false,
        0, omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/true, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input.text(), u"");
    EXPECT_EQ(input.focus_type(), metrics::OmniboxFocusType::INTERACTION_FOCUS);
    EXPECT_EQ(input.current_url().spec(), "");
    EXPECT_EQ(input.current_page_classification(),
              metrics::OmniboxEventProto::NTP_REALBOX);
    EXPECT_FALSE(input.lens_overlay_suggest_inputs().has_value());

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
  }
  {
    SCOPED_TRACE("Non-empty input");

    std::u16string input_text;
    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input_text));

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"a", /*prevent_inline_autocomplete=*/false,
        0, omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input_text, u"a");
    EXPECT_EQ(input.text(), u"a");
    EXPECT_EQ(input.focus_type(),
              metrics::OmniboxFocusType::INTERACTION_DEFAULT);
    EXPECT_EQ(input.current_url().spec(), "");
    EXPECT_EQ(input.current_page_classification(),
              metrics::OmniboxEventProto::NTP_REALBOX);
    EXPECT_FALSE(input.lens_overlay_suggest_inputs().has_value());

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
  }
}

TEST_F(RealboxHandlerTest, AutocompleteController_StartWithSuggestInventory) {
  // Stop observing the AutocompleteController instance which will be destroyed.
  handler_->autocomplete_controller_observation_.Reset();
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  autocomplete_controller_ = autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));
  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler_->omnibox_controller());
  omnibox_edit_model_ = omnibox_edit_model.get();
  handler_->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  {
    std::u16string input_text;
    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input_text));

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"a", /*prevent_inline_autocomplete=*/false,
        0, omnibox::SuggestInventory::SUGGEST_INVENTORY_TRAVEL,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input_text, u"a");
    EXPECT_EQ(input.text(), u"a");
    EXPECT_EQ(input.focus_type(),
              metrics::OmniboxFocusType::INTERACTION_DEFAULT);
    EXPECT_EQ(input.current_url().spec(), "");
    EXPECT_EQ(input.current_page_classification(),
              metrics::OmniboxEventProto::NTP_REALBOX);
    EXPECT_EQ(input.suggest_inventory(),
              omnibox::SuggestInventory::SUGGEST_INVENTORY_TRAVEL);

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
  }
}

TEST_F(RealboxHandlerTest, InputMethodTest) {
  // Stop observing the `AutocompleteController` instance which will be
  // destroyed.
  handler_->autocomplete_controller_observation_.Reset();
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  autocomplete_controller_ = autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));
  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler_->omnibox_controller());
  omnibox_edit_model_ = omnibox_edit_model.get();
  handler_->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  {
    SCOPED_TRACE("With smart compose input method");
    std::u16string input_text;
    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input_text));

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"test query",
        /*prevent_inline_autocomplete=*/false, 10,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_TRAVEL,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kSmartCompose);

    EXPECT_EQ(input_text, u"test query");
    EXPECT_EQ(input.text(), u"test query");
    EXPECT_EQ(input.input_method(),
              omnibox::metrics::ChromeSearchboxStats::SMART_COMPOSE);

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
  }

  {
    SCOPED_TRACE("Default input method");
    std::u16string input_text;
    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input_text));

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"another query",
        /*prevent_inline_autocomplete=*/false, 13,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_TRAVEL,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input_text, u"another query");
    EXPECT_EQ(input.text(), u"another query");
    EXPECT_EQ(input.input_method(),
              omnibox::metrics::ChromeSearchboxStats::KEYBOARD);

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
  }
}

TEST_F(RealboxHandlerTest,
       GetCyclingPlaceholderConfig_NoAimEligibilityServiceReturnsEmpty) {
  base::test::TestFuture<searchbox::mojom::PlaceholderConfigPtr> future;
  handler_->GetCyclingPlaceholderConfig(future.GetCallback());
  auto config = future.Take();

  ASSERT_EQ(config->texts.size(), 0u);
  ASSERT_EQ(config->change_text_animation_interval.InMilliseconds(), 2000u);
  ASSERT_EQ(config->fade_text_animation_duration.InMilliseconds(), 250u);
}

namespace {
std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  auto service = std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *profile->GetPrefs(),
      /*template_url_service=*/nullptr,
      /*url_loader_factory=*/nullptr,
      /*identity_manager=*/nullptr, AimEligibilityService::Configuration{});
  return service;
}
}  // namespace

class SearchboxHandlerAimEligibilityTest : public RealboxHandlerTest {
 public:
  SearchboxHandlerAimEligibilityTest() = default;
  ~SearchboxHandlerAimEligibilityTest() override = default;

 protected:
  raw_ptr<testing::NiceMock<MockAimEligibilityService>>
      mock_aim_eligibility_service_ = nullptr;

  void SetUp() override {
    SearchboxHandlerTest::SetUp();

    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating(&BuildMockAimEligibilityService));

    mock_aim_eligibility_service_ =
        static_cast<testing::NiceMock<MockAimEligibilityService>*>(
            AimEligibilityServiceFactory::GetForProfile(profile()));

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    handler_ = std::make_unique<RealboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(), profile(), web_contents_.get(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
  }

  void TearDown() override {
    mock_aim_eligibility_service_ = nullptr;
    RealboxHandlerTest::TearDown();
  }
};

TEST_F(SearchboxHandlerAimEligibilityTest,
       GetCyclingPlaceholderConfig_AimEligibleReturnsEvergreenPlaceholders) {
  ON_CALL(*mock_aim_eligibility_service_, IsAimEligible())
      .WillByDefault(testing::Return(true));

  base::test::TestFuture<searchbox::mojom::PlaceholderConfigPtr> future;
  handler_->GetCyclingPlaceholderConfig(future.GetCallback());
  auto result = future.Take();

  ASSERT_EQ(result->texts.size(), 4u);
  EXPECT_EQ(result->texts[0], u"Ask Google");
  EXPECT_EQ(result->texts[1], u"Research a topic");
  EXPECT_EQ(result->texts[2], u"Learn a new skill");
  EXPECT_EQ(result->texts[3], u"Get advice");
}

TEST_F(SearchboxHandlerAimEligibilityTest,
       GetCyclingPlaceholderConfig_NotAimEligibleReturnsEmpty) {
  // Explicit: the mock's constructor defaults IsAimEligible() to true.
  ON_CALL(*mock_aim_eligibility_service_, IsAimEligible())
      .WillByDefault(testing::Return(false));

  base::test::TestFuture<searchbox::mojom::PlaceholderConfigPtr> future;
  handler_->GetCyclingPlaceholderConfig(future.GetCallback());
  auto result = future.Take();

  ASSERT_EQ(result->texts.size(), 0u);
}

TEST_F(RealboxHandlerTest, AddFileContext) {
  const auto token = base::UnguessableToken::Create();
  const std::string image_data_url = "data:image/png;base64,sometestdata";
  const bool is_deletable = true;

  // SelectedFileInfoPtr is a move-only type, so capture it in the lambda.
  searchbox::mojom::SelectedFileInfoPtr captured_file_info;
  EXPECT_CALL(page_, AddFileContext(token, testing::_))
      .Times(1)
      .WillOnce([&](const base::UnguessableToken&,
                    searchbox::mojom::SelectedFileInfoPtr info) {
        captured_file_info = std::move(info);
      });

  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "Visual Selection";
  file_info->mime_type = "image/png";
  file_info->image_data_url = image_data_url;
  file_info->is_deletable = is_deletable;
  handler_->SearchboxHandler::AddFileContextFromBrowser(token,
                                                        file_info.Clone());
  page_.FlushForTesting();

  ASSERT_TRUE(captured_file_info);
  ASSERT_EQ(captured_file_info->file_name, file_info->file_name);
  ASSERT_EQ(captured_file_info->mime_type, file_info->mime_type);
  ASSERT_EQ(captured_file_info->image_data_url, file_info->image_data_url);
  ASSERT_EQ(captured_file_info->is_deletable, file_info->is_deletable);
}

TEST_F(RealboxHandlerTest, ForceShowSecondaryTextNeverEnabledForRealbox) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGShowFirstDescription", "true"}});

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);

  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kSearchSuggest);
  match.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  match.description = u"Description 1";

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->published_result_.AppendMatches({match});

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  searchbox::mojom::AutocompleteResultPtr received_result;
  EXPECT_CALL(page_, AutocompleteResultChanged)
      .WillOnce(
          [&received_result](searchbox::mojom::AutocompleteResultPtr result) {
            received_result = std::move(result);
          });

  handler_->OnResultChanged(handler_->autocomplete_controller(), false);
  page_.FlushForTesting();

  ASSERT_TRUE(received_result);
  ASSERT_EQ(1u, received_result->matches.size());
  EXPECT_TRUE(
      received_result->matches[0]->show_secondary_text_only_on_selection);
}

class LensSearchboxHandlerTest : public SearchboxHandlerTest {
 public:
  LensSearchboxHandlerTest() = default;

  LensSearchboxHandlerTest(const LensSearchboxHandlerTest&) = delete;
  LensSearchboxHandlerTest& operator=(const LensSearchboxHandlerTest&) = delete;
  ~LensSearchboxHandlerTest() override = default;

 protected:
  std::unique_ptr<testing::NiceMock<MockLensSearchboxClient>>
      lens_searchbox_client_;
  std::unique_ptr<LensSearchboxHandlerPublic> handler_;

 private:
  void SetUp() override {
    SearchboxHandlerTest::SetUp();

    // Set a mock LensSearchboxClient.
    lens_searchbox_client_ =
        std::make_unique<testing::NiceMock<MockLensSearchboxClient>>();

    handler_ = std::make_unique<LensSearchboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(), profile(),
        /*web_contents=*/nullptr, lens_searchbox_client_.get());
  }
};

TEST_F(LensSearchboxHandlerTest, GetInputStateReturnsDefault) {
  base::test::TestFuture<const omnibox::InputState&> future;
  static_cast<searchbox::mojom::PageHandler*>(handler_.get())
      ->GetInputState(future.GetCallback());
  const omnibox::InputState& state = future.Get();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(state.allowed_input_types.empty());
}

TEST_F(LensSearchboxHandlerTest, Lens_AutocompleteController_Start) {
  // Stop observing the AutocompleteController instance which will be destroyed.
  handler_->autocomplete_controller_observation_.Reset();
  // Set a mock AutocompleteController.
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  autocomplete_controller_ = autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));
  // Set a mock OmniboxEditModel.
  auto omnibox_edit_model =
      std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
          handler_->omnibox_controller());
  omnibox_edit_model_ = omnibox_edit_model.get();
  handler_->omnibox_controller()->SetEditModelForTesting(
      std::move(omnibox_edit_model));

  {
    SCOPED_TRACE("Empty input");

    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_)).Times(0);

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    EXPECT_CALL(*lens_searchbox_client_, GetPageClassification())
        .Times(1)
        .WillOnce(Return(metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX));

    GURL page_url("https://example.com");
    EXPECT_CALL(*lens_searchbox_client_, GetPageURL())
        .Times(1)
        .WillOnce(ReturnRef(page_url));

    lens::proto::LensOverlaySuggestInputs suggest_inputs;
    suggest_inputs.set_encoded_image_signals("xyz");
    suggest_inputs.set_encoded_request_id("abc");
    suggest_inputs.set_search_session_id("123");
    suggest_inputs.set_encoded_visual_search_interaction_log_data("321");
    EXPECT_CALL(*lens_searchbox_client_, GetLensSuggestInputs())
        .WillRepeatedly(Return(suggest_inputs));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"", /*prevent_inline_autocomplete=*/false,
        0, omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/true, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input.text(), u"");
    EXPECT_EQ(input.focus_type(), metrics::OmniboxFocusType::INTERACTION_FOCUS);
    EXPECT_EQ(input.current_url(), page_url);
    EXPECT_EQ(input.current_page_classification(),
              metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX);
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_image_signals(),
              suggest_inputs.encoded_image_signals());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_request_id(),
              suggest_inputs.encoded_request_id());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->search_session_id(),
              suggest_inputs.search_session_id());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()
                  ->encoded_visual_search_interaction_log_data(),
              suggest_inputs.encoded_visual_search_interaction_log_data());

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
    testing::Mock::VerifyAndClearExpectations(lens_searchbox_client_.get());
  }
  {
    SCOPED_TRACE("Non-empty input");

    std::u16string input_text;
    EXPECT_CALL(*omnibox_edit_model_, SetUserText(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input_text));

    AutocompleteInput input;
    EXPECT_CALL(*autocomplete_controller_, Start(_))
        .Times(1)
        .WillOnce(SaveArg<0>(&input));

    EXPECT_CALL(*lens_searchbox_client_, GetPageClassification())
        .Times(1)
        .WillOnce(Return(metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX));

    GURL page_url("https://example.com");
    EXPECT_CALL(*lens_searchbox_client_, GetPageURL())
        .Times(1)
        .WillOnce(ReturnRef(page_url));

    lens::proto::LensOverlaySuggestInputs suggest_inputs;
    suggest_inputs.set_encoded_image_signals("xyz");
    suggest_inputs.set_encoded_request_id("abc");
    suggest_inputs.set_search_session_id("123");
    suggest_inputs.set_encoded_visual_search_interaction_log_data("321");
    EXPECT_CALL(*lens_searchbox_client_, GetLensSuggestInputs())
        .WillRepeatedly(Return(suggest_inputs));

    handler_->QueryAutocomplete(
        0, /*tab_id=*/std::nullopt, u"a",
        /*prevent_inline_autocomplete=*/false, 0,
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);

    EXPECT_EQ(input_text, u"a");
    EXPECT_EQ(input.text(), u"a");
    EXPECT_EQ(input.focus_type(),
              metrics::OmniboxFocusType::INTERACTION_DEFAULT);
    EXPECT_EQ(input.current_url(), page_url);
    EXPECT_EQ(input.current_page_classification(),
              metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX);
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_image_signals(),
              suggest_inputs.encoded_image_signals());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->encoded_request_id(),
              suggest_inputs.encoded_request_id());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()->search_session_id(),
              suggest_inputs.search_session_id());
    EXPECT_EQ(input.lens_overlay_suggest_inputs()
                  ->encoded_visual_search_interaction_log_data(),
              suggest_inputs.encoded_visual_search_interaction_log_data());

    testing::Mock::VerifyAndClearExpectations(omnibox_edit_model_);
    testing::Mock::VerifyAndClearExpectations(autocomplete_controller_);
    testing::Mock::VerifyAndClearExpectations(lens_searchbox_client_.get());
  }
  {
    SCOPED_TRACE("Icon override");

    const char search_icon[] =
        "//resources/cr_components/searchbox/icons/search_spark.svg";
    const std::string& svg_name = handler_->AutocompleteIconToResourceName(
        features::IsRoundedIconsEnabled()
            ? omnibox::kSubdirectoryArrowRightIcon
            : omnibox::kSubdirectoryArrowRightOldIcon);

    EXPECT_EQ(svg_name, search_icon);
  }
}

TEST_F(LensSearchboxHandlerTest, PopupSelectionReportsBadMessageAndDoesNotDelete) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kWebUISearchboxWithoutModelController);

  auto run_and_verify_rejected =
      [&](base::OnceCallback<void(searchbox::mojom::PageHandler*, uint32_t)>
              call) {
        mojo::Remote<searchbox::mojom::PageHandler> remote;
        testing::NiceMock<MockSearchboxPage> mock_page;
        auto handler = std::make_unique<LensSearchboxHandlerPublic>(
            remote.BindNewPipeAndPassReceiver(), mock_page.BindAndGetRemote(),
            profile(), /*web_contents=*/nullptr, lens_searchbox_client_.get());

        auto provider = base::MakeRefCounted<FakeAutocompleteProvider>(
            AutocompleteProvider::Type::kSearch);
        AutocompleteMatch match(provider.get(), 1000, /*deletable=*/true,
                                omnibox::AutocompleteMatchType::kSearchHistory);
        match.destination_url = GURL("https://www.google.com/search?q=sample");
        match.contents = u"sample";
        match.fill_into_edit = u"sample";
        match.actions.push_back(
            base::MakeRefCounted<TabSwitchAction>(match.destination_url));
        ASSERT_TRUE(match.SupportsDeletion());
        provider->matches_.push_back(match);

        auto fake_controller =
            std::make_unique<FakeAutocompleteController>(&task_environment_);
        fake_controller->providers_.push_back(provider);
        fake_controller->internal_result_.AppendMatches({match});
        fake_controller->published_result_.AppendMatches({match});
        const uint32_t seq_id = fake_controller->result().sequence_id();
        handler->autocomplete_controller_observation_.Reset();
        handler->SetAutocompleteControllerForTesting(std::move(fake_controller));

        mojo::test::BadMessageObserver bad_message_observer;
        std::move(call).Run(remote.get(), seq_id);
        EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
        EXPECT_EQ(provider->matches_.size(), 1u);
        EXPECT_EQ(
            handler->omnibox_controller()->edit_model()->GetPopupSelection(),
            OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch));
      };

  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t) {
        handler->SetPopupSelection(searchbox::mojom::OmniboxPopupSelection::New(
            0,
            searchbox::mojom::SelectionLineState::
                kFocusedButtonRemoveSuggestion,
            0));
      }));
  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t seq_id) {
        handler->OpenPopupSelection(
            seq_id,
            searchbox::mojom::OmniboxPopupSelection::New(
                0,
                searchbox::mojom::SelectionLineState::
                    kFocusedButtonRemoveSuggestion,
                0),
            searchbox::mojom::ActionModifiers::New());
      }));
  run_and_verify_rejected(base::BindOnce(
      [](searchbox::mojom::PageHandler* handler, uint32_t seq_id) {
        handler->OpenPopupSelectionWithDisposition(
            seq_id,
            searchbox::mojom::OmniboxPopupSelection::New(
                0, searchbox::mojom::SelectionLineState::kFocusedButtonAction,
                0),
            ui::mojom::WindowOpenDisposition::kCurrentTab);
      }));
}

// WebuiOmniboxHandler is dedicated to the desktop Omnibox Popup and out of
// scope for Android WebUI NTP.
#if !BUILDFLAG(IS_ANDROID)
namespace {
class FakeOmniboxPopupView : public OmniboxPopupView {
 public:
  using OmniboxPopupView::OmniboxPopupView;
  bool IsOpen() const override { return false; }
  void InvalidateLine(size_t line) override {}
  void UpdatePopupAppearance() override {}
  void ProvideButtonFocusHint(size_t line) override {}
  void OnDragCanceled() override {}
  void GetPopupAccessibleNodeData(ui::AXNodeData* node_data) const override {}
  bool IsSelectionPopupControlled() const override { return false; }
};
}  // namespace

class WebuiOmniboxHandlerPublic : public WebuiOmniboxHandler {
 public:
  using SearchboxHandler::autocomplete_controller;
  using SearchboxHandler::autocomplete_controller_observation_;
  using SearchboxHandler::client;
  using SearchboxHandler::CreateAutocompleteMatch;
  using SearchboxHandler::CreateAutocompleteMatches;
  using SearchboxHandler::GetInput;
  using SearchboxHandler::GetMatchWithUrl;
  using SearchboxHandler::GetSnapshot;
  using SearchboxHandler::omnibox_controller;
  using SearchboxHandler::OpenMatch;
  using SearchboxHandler::SetAutocompleteControllerForTesting;
  using WebuiOmniboxHandler::WebuiOmniboxHandler;
};

class WebuiOmniboxHandlerTest : public SearchboxHandlerTest {
 public:
  WebuiOmniboxHandlerTest() = default;

  WebuiOmniboxHandlerTest(const WebuiOmniboxHandlerTest&) = delete;
  WebuiOmniboxHandlerTest& operator=(const WebuiOmniboxHandlerTest&) = delete;
  ~WebuiOmniboxHandlerTest() override = default;

 protected:
  void SetUp() override {
    SearchboxHandlerTest::SetUp();

    omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

    popup_view_ =
        std::make_unique<FakeOmniboxPopupView>(omnibox_controller_.get());
    omnibox_controller_->edit_model()->set_popup_view(popup_view_.get());

    test_omnibox_view_ =
        std::make_unique<TestOmniboxView>(omnibox_controller_.get());

    EXPECT_CALL(page_, AutocompleteResultChanged(testing::_)).Times(1);

    handler_ = std::make_unique<WebuiOmniboxHandlerPublic>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(),
        /*metrics_reporter=*/nullptr, omnibox_controller_.get(), profile(),
        web_contents_.get(),
        base::BindLambdaForTesting(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }));
  }

  void TearDown() override {
    handler_.reset();
    omnibox_controller_->edit_model()->set_popup_view(nullptr);
    popup_view_.reset();
    SearchboxHandlerTest::TearDown();
  }

  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<OmniboxPopupUI> omnibox_popup_ui_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<FakeOmniboxPopupView> popup_view_;
  std::unique_ptr<TestOmniboxView> test_omnibox_view_;
  std::unique_ptr<WebuiOmniboxHandlerPublic> handler_;
};

TEST_F(WebuiOmniboxHandlerTest, WebuiOmniboxUpdatesSelection) {
  searchbox::mojom::OmniboxPopupSelectionPtr old_selection;
  searchbox::mojom::OmniboxPopupSelectionPtr selection;
  EXPECT_CALL(page_, UpdateSelection)
      .Times(4)
      .WillRepeatedly([&old_selection, &selection](
                          searchbox::mojom::OmniboxPopupSelectionPtr arg0,
                          searchbox::mojom::OmniboxPopupSelectionPtr arg1) {
        old_selection = std::move(arg0);
        selection = std::move(arg1);
      });

  handler_->OnSelectionChanged(
      OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
      OmniboxPopupSelection(0, OmniboxPopupSelection::LineState::kNormal));
  page_.FlushForTesting();
  EXPECT_EQ(0, selection->line);
  EXPECT_EQ(searchbox::mojom::SelectionLineState::kNormal, selection->state);

  handler_->OnSelectionChanged(
      OmniboxPopupSelection(0, OmniboxPopupSelection::LineState::kNormal),
      OmniboxPopupSelection(1, OmniboxPopupSelection::LineState::kKeywordMode));
  page_.FlushForTesting();
  EXPECT_EQ(1, selection->line);
  EXPECT_EQ(searchbox::mojom::SelectionLineState::kKeywordMode,
            selection->state);

  handler_->OnSelectionChanged(
      OmniboxPopupSelection(2, OmniboxPopupSelection::LineState::kNormal),
      OmniboxPopupSelection(
          2, OmniboxPopupSelection::LineState::kFocusedButtonAction, 4));
  page_.FlushForTesting();
  EXPECT_EQ(2, selection->line);
  EXPECT_EQ(4, selection->action_index);
  EXPECT_EQ(searchbox::mojom::SelectionLineState::kFocusedButtonAction,
            selection->state);

  handler_->OnSelectionChanged(
      OmniboxPopupSelection(
          3, OmniboxPopupSelection::LineState::kFocusedButtonAction, 4),
      OmniboxPopupSelection(
          3, OmniboxPopupSelection::LineState::kFocusedButtonRemoveSuggestion));
  page_.FlushForTesting();
  EXPECT_EQ(3, selection->line);
  EXPECT_EQ(
      searchbox::mojom::SelectionLineState::kFocusedButtonRemoveSuggestion,
      selection->state);
}

TEST_F(WebuiOmniboxHandlerTest, SetPopupSelection_IgnoresOutOfBounds) {
  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match1(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match1.destination_url = GURL("https://example1.com");
  AutocompleteMatch match2(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match2.destination_url = GURL("https://example2.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches(
      {match1, match2});
  fake_autocomplete_controller->published_result_.AppendMatches(
      {match1, match2});
  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  omnibox_controller_->edit_model()->SetPopupSelection(
      OmniboxPopupSelection(0, OmniboxPopupSelection::LineState::kNormal));
  EXPECT_EQ(0U, omnibox_controller_->edit_model()->GetPopupSelection().line);

  // Calling SetPopupSelection with an out-of-bounds index should be ignored.
  auto selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = 5;
  selection->state = searchbox::mojom::SelectionLineState::kNormal;
  selection->action_index = 0;
  handler_->SetPopupSelection(std::move(selection));
  EXPECT_EQ(0U, omnibox_controller_->edit_model()->GetPopupSelection().line);

  // Calling SetPopupSelection with kKeywordMode when associated_keyword is
  // empty should be ignored instead of hitting a DCHECK.
  selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = 0;
  selection->state = searchbox::mojom::SelectionLineState::kKeywordMode;
  selection->action_index = 0;
  handler_->SetPopupSelection(std::move(selection));
  EXPECT_EQ(OmniboxPopupSelection::LineState::kNormal,
            omnibox_controller_->edit_model()->GetPopupSelection().state);

  // Calling SetPopupSelection with a valid index should succeed.
  selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = 1;
  selection->state = searchbox::mojom::SelectionLineState::kNormal;
  selection->action_index = 0;
  handler_->SetPopupSelection(std::move(selection));
  EXPECT_EQ(1U, omnibox_controller_->edit_model()->GetPopupSelection().line);
}

// Verifies that the WebUI moving its selection off the matches, e.g. to the
// "+" button, clears the inline autocompletion in the edit model, so that
// blurring doesn't accept it, but keeps keyword mode.
TEST_F(WebuiOmniboxHandlerTest,
       SetPopupSelection_NoMatchClearsInlineAutocompletionAndKeepsKeyword) {
  auto provider = base::MakeRefCounted<FakeAutocompleteProvider>(
      AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://example.com");
  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  OmniboxEditModel* edit_model = omnibox_controller_->edit_model();
  edit_model->SetUserText(u"exa");
  edit_model->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                                 u"mple.com", u"keyword", std::u16string(),
                                 KeywordState::kKeyword, std::u16string(), {});
  ASSERT_TRUE(edit_model->is_keyword_selected());

  auto selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = static_cast<uint8_t>(OmniboxPopupSelection::kNoMatch);
  selection->state = searchbox::mojom::SelectionLineState::kNormal;
  selection->action_index = 0;
  handler_->SetPopupSelection(std::move(selection));

  EXPECT_TRUE(edit_model->is_keyword_selected());
  edit_model->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"exa", edit_model->user_text());
}

// Verifies that the WebUI resetting its selection because the results have no
// matches (e.g. after a window move stops autocomplete) keeps the inline
// autocompletion, which the WebUI keeps showing.
TEST_F(WebuiOmniboxHandlerTest,
       SetPopupSelection_NoMatchWithoutResultsKeepsInlineAutocompletion) {
  OmniboxEditModel* edit_model = omnibox_controller_->edit_model();
  edit_model->SetUserText(u"exa");
  edit_model->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                                 u"mple.com", std::u16string(),
                                 std::u16string(), KeywordState::kNone,
                                 std::u16string(), {});

  auto selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = static_cast<uint8_t>(OmniboxPopupSelection::kNoMatch);
  selection->state = searchbox::mojom::SelectionLineState::kNormal;
  selection->action_index = 0;
  handler_->SetPopupSelection(std::move(selection));

  edit_model->AcceptInlineAutocompletionAsUserText();
  EXPECT_EQ(u"example.com", edit_model->user_text());
}

TEST_F(WebuiOmniboxHandlerTest, OnActiveTabChanged_SavesAndRestoresState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::internal::kWebUIOmniboxFullPopup);
  tabs::MockTabInterface tab1;
  tabs::MockTabInterface tab2;
  auto web_contents1 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  auto web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  ON_CALL(tab1, GetContents())
      .WillByDefault(testing::Return(web_contents1.get()));
  ON_CALL(tab2, GetContents())
      .WillByDefault(testing::Return(web_contents2.get()));

  // Set up initial state in model.
  omnibox_controller_->edit_model()->SetUserText(u"test1");
  // Call OnActiveTabChanged to set active tab to tab1.
  MockTabListInterface tab_list;
  handler_->OnActiveTabChanged(tab_list, &tab1);
  // Now change text in model and view to simulate user input in tab1.
  omnibox_controller_->edit_model()->SetUserText(u"test1_modified");
  test_omnibox_view_->SetWindowTextAndCaretPos(u"test1_modified", 0, false,
                                               false);
  // Call OnActiveTabChanged to switch to tab2. This should save state for tab1.
  handler_->OnActiveTabChanged(tab_list, &tab2);
  // Now switch back to tab1. This should restore state.
  handler_->OnActiveTabChanged(tab_list, &tab1);

  // Verify model text was restored.
  EXPECT_EQ(u"test1_modified", omnibox_controller_->edit_model()->user_text());
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_ContextualSearchIconOverride) {
  AutocompleteMatch match;
  match.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match.destination_url = GURL("https://example.com");

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());

  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_EQ(mojom_match.value()->icon_path,
            searchbox_internal::kReplyRotated180IconResourceName);
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_FeaturedEnterpriseSearchIconUrl) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  TemplateURLService* turl_service =
      omnibox_controller_->client()->GetTemplateURLService();
  ASSERT_TRUE(turl_service);

  // Featured enterprise search engine with a valid HTTPS favicon URL populates
  // `mojom_match->icon_url`.
  {
    TemplateURLData data;
    data.SetShortName(u"Wiki");
    data.SetKeyword(u"@wiki");
    data.SetURL("https://wiki.example.com/search?q={searchTerms}");
    data.favicon_url = GURL("https://wiki.example.com/favicon.ico");
    data.featured_by_policy = true;
    data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
    turl_service->Add(std::make_unique<TemplateURL>(data));

    AutocompleteMatch match;
    match.type = omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch;
    match.destination_url = GURL("https://wiki.example.com");
    match.keyword = u"@wiki";

    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(), turl_service);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(mojom_match.value()->icon_url,
              GURL("https://wiki.example.com/favicon.ico"));
  }

  // Featured enterprise search engine with a non-HTTP/HTTPS favicon URL (such
  // as a data: URI) clears any pre-populated `match.icon_url` rather than
  // forwarding it (e.g., as set by FeaturedSearchProvider for search
  // aggregators).
  {
    TemplateURLData data;
    data.SetShortName(u"Docs");
    data.SetKeyword(u"@docs");
    data.SetURL("https://docs.example.com/search?q={searchTerms}");
    data.favicon_url = GURL(
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJ"
        "AAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    data.featured_by_policy = true;
    data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
    turl_service->Add(std::make_unique<TemplateURL>(data));

    AutocompleteMatch match;
    match.type = omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch;
    match.destination_url = GURL("https://docs.example.com");
    match.keyword = u"@docs";
    match.icon_url = data.favicon_url;

    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(), turl_service);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
  }
}

TEST_F(
    WebuiOmniboxHandlerTest,
    CreateAutocompleteMatch_ContextualSearchIconOverride_AskGSwapSuggestionIconEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGSwapSuggestionIcon", "true"}});

  AutocompleteMatch match;
  match.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match.destination_url = GURL("https://example.com");

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());

  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_EQ(mojom_match.value()->icon_path,
            searchbox_internal::kSearchSparkIconResourceName);
}

TEST_F(
    WebuiOmniboxHandlerTest,
    CreateAutocompleteMatch_ContextualSearchIconOverride_AskGSwapIconEnabledOnly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGSwapIcon", "true"}});

  AutocompleteMatch match;
  match.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match.destination_url = GURL("https://example.com");

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());

  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_EQ(mojom_match.value()->icon_path,
            searchbox_internal::kReplyRotated180IconResourceName);
}

TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatch_PromptSuggestionIcon) {
  AutocompleteMatch match;
  match.destination_url = GURL("https://example.com");
  omnibox::SuggestTemplateInfo suggest_template;
  suggest_template.set_type_icon(
      omnibox::SuggestTemplateInfo::PROMPT_SUGGESTION);
  match.suggest_template = suggest_template;

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());

  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_EQ(mojom_match.value()->icon_path,
            "//resources/cr_components/searchbox/icons/prompt_suggestion.svg");
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_SidePanelDescriptionIcon) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGSuggestionSidePanelDescription", "true"}});
  auto* provider_client = static_cast<MockAutocompleteProviderClient*>(
      handler_->autocomplete_controller()->autocomplete_provider_client());

  AutocompleteMatch match;
  match.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  match.description = u"Opens in side panel";
  match.destination_url = GURL("https://example.com");

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  auto get_description_icon_path = [&] {
    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    return mojom_match.value()->description_icon_path;
  };

  // No icon when the AskG action won't open the side panel.
  EXPECT_CALL(*provider_client, ShouldOpenCoBrowsePanel())
      .WillRepeatedly(testing::Return(false));
  EXPECT_EQ(get_description_icon_path(), "");

  // The icon follows the contextual tasks side panel alignment. A left-aligned
  // panel uses dock_to_right, and a right-aligned panel uses dock_to_left.
  EXPECT_CALL(*provider_client, ShouldOpenCoBrowsePanel())
      .WillRepeatedly(testing::Return(true));
  PrefService* pref_service = profile()->GetPrefs();
  const std::string contextual_tasks_key =
      SidePanelEntryIdToString(SidePanelEntryId::kContextualTasks);
  {
    ScopedDictPrefUpdate update(pref_service,
                                prefs::kSidePanelAlignmentOverrides);
    update->Set(contextual_tasks_key, false);
  }
  EXPECT_EQ(get_description_icon_path(),
            searchbox_internal::kDockToRightIconResourceName);

  {
    ScopedDictPrefUpdate update(pref_service,
                                prefs::kSidePanelAlignmentOverrides);
    update->Set(contextual_tasks_key, true);
  }
  EXPECT_EQ(get_description_icon_path(),
            searchbox_internal::kDockToLeftIconResourceName);

  // Without a per-entry override, the global side panel alignment is used.
  {
    ScopedDictPrefUpdate update(pref_service,
                                prefs::kSidePanelAlignmentOverrides);
    update->Remove(contextual_tasks_key);
  }
  pref_service->SetBoolean(prefs::kSidePanelHorizontalAlignment, true);
  EXPECT_EQ(get_description_icon_path(),
            searchbox_internal::kDockToLeftIconResourceName);
  pref_service->SetBoolean(prefs::kSidePanelHorizontalAlignment, false);
  EXPECT_EQ(get_description_icon_path(),
            searchbox_internal::kDockToRightIconResourceName);
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_PopulatesFuseboxAction) {
  AutocompleteMatch match;
  match.destination_url = GURL("https://example.com");

  omnibox::SuggestTemplateInfo suggest_template;
  auto* fusebox_action = suggest_template.mutable_fusebox_action();
  fusebox_action->set_preselected_tool(omnibox::TOOL_MODE_DEEP_SEARCH);
  fusebox_action->set_preferred_inventory(
      omnibox::SUGGEST_INVENTORY_BRAINSTORM);
  fusebox_action->set_query_action_override(
      omnibox::SuggestTemplateInfo::FuseboxAction::QUERY_ACTION_PASTE);
  fusebox_action->set_searchbox_override(
      omnibox::SuggestTemplateInfo::FuseboxAction::
          SEARCHBOX_OVERRIDE_COMPOSEBOX);
  match.suggest_template = suggest_template;

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_match = handler_->CreateAutocompleteMatch(
      match, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());

  ASSERT_TRUE(mojom_match.has_value());
  ASSERT_TRUE(mojom_match.value()->suggest_template);
  const fusebox_action::mojom::FuseboxActionPtr& action =
      mojom_match.value()->suggest_template->fusebox_action;
  ASSERT_TRUE(action);
  EXPECT_EQ(action->preselected_tool, omnibox::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(action->preferred_inventory, omnibox::SUGGEST_INVENTORY_BRAINSTORM);
  EXPECT_EQ(action->query_action_override,
            fusebox_action::mojom::QueryActionOverride::kPaste);
  EXPECT_EQ(action->searchbox_override,
            fusebox_action::mojom::SearchboxOverride::kComposebox);
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_SecondaryTextPlacement) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  // Suggestion without secondary_text_placement and without image leaves the
  // placement unspecified, i.e. the default single-line layout.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(
        mojom_match.value()->suggest_template->secondary_text_placement,
        suggest_template_info::mojom::SecondaryTextPlacement::kUnspecified);
  }

  // Suggestion with secondary_text_placement = BELOW_PRIMARY_TEXT is forwarded
  // as is.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    omnibox::SuggestTemplateInfo suggest_template;
    suggest_template.set_secondary_text_placement(
        omnibox::SuggestTemplateInfo::BELOW_PRIMARY_TEXT);
    match.suggest_template = suggest_template;

    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(mojom_match.value()->suggest_template->secondary_text_placement,
              suggest_template_info::mojom::SecondaryTextPlacement::
                  kBelowPrimaryText);
  }

  // Suggestion with secondary_text_placement = IN_FRONT_OF_PRIMARY_TEXT is
  // forwarded as is, even if it has an image.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    match.image_url = GURL("https://example.com/image.png");
    omnibox::SuggestTemplateInfo suggest_template;
    suggest_template.set_secondary_text_placement(
        omnibox::SuggestTemplateInfo::IN_FRONT_OF_PRIMARY_TEXT);
    match.suggest_template = suggest_template;

    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(mojom_match.value()->suggest_template->secondary_text_placement,
              suggest_template_info::mojom::SecondaryTextPlacement::
                  kInFrontOfPrimaryText);
  }

  // Suggestion with secondary_text_placement =
  // SECONDARY_TEXT_PLACEMENT_UNSPECIFIED falls back to the synthesized
  // placement (e.g. BELOW_PRIMARY_TEXT if it has an image).
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    match.image_url = GURL("https://example.com/image.png");
    omnibox::SuggestTemplateInfo suggest_template;
    suggest_template.set_secondary_text_placement(
        omnibox::SuggestTemplateInfo::SECONDARY_TEXT_PLACEMENT_UNSPECIFIED);
    match.suggest_template = suggest_template;

    auto mojom_match = handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(mojom_match.value()->suggest_template->secondary_text_placement,
              suggest_template_info::mojom::SecondaryTextPlacement::
                  kBelowPrimaryText);
  }
}

TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatch_SecondaryTextIsUrl) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  auto create_mojom_match = [&](const AutocompleteMatch& match) {
    return handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
  };

  // A page title followed by its URL. The contents and description are
  // swapped, so the URL in the contents is the secondary text.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    match.contents = u"example.com";
    match.contents_class = {{0, ACMatchClassification::URL}};
    match.description = u"Example Title";
    match.description_class = {{0, ACMatchClassification::NONE}};
    match.swap_contents_and_description = true;
    auto mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_TRUE(mojom_match.value()->secondary_text_is_url);
  }

  // A URL without a title is the primary text.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    match.contents = u"example.com";
    match.contents_class = {{0, ACMatchClassification::URL}};
    auto mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_FALSE(mojom_match.value()->secondary_text_is_url);
  }

  // A search suggestion with a dimmed description.
  {
    AutocompleteMatch match(nullptr, 1000, false,
                            omnibox::AutocompleteMatchType::kSearchSuggest);
    match.destination_url = GURL("https://example.com");
    match.contents = u"example";
    match.contents_class = {{0, ACMatchClassification::NONE}};
    match.description = u"Example description";
    match.description_class = {{0, ACMatchClassification::DIM}};
    auto mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_FALSE(mojom_match.value()->secondary_text_is_url);
  }
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatch_FeaturedAgentExtensionIcon) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  TemplateURLService* turl_service = client->GetTemplateURLService();
  turl_service->Load();
  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  turl_service->RegisterExtensionControlledTURL(
      "ext_agent", "Agent Ext", "myagent",
      "chrome-extension://ext_agent/?q={searchTerms}", install_time,
      /*unscoped_mode_allowed=*/false);

  auto create_mojom_match = [&](const AutocompleteMatch& match) {
    return handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(), turl_service);
  };

  AutocompleteMatch agent_match(
      nullptr, 1465, false,
      omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch);
  agent_match.keyword = u"myagent";
  agent_match.destination_url =
      GURL("chrome-extension://ext_agent/?q={searchTerms}");

  // Non-empty extension icon populates a PNG data URL.
  EXPECT_CALL(*client, GetExtensionIcon(testing::_))
      .WillOnce(
          testing::Return(gfx::test::CreateImage(16, 16, SK_ColorYELLOW)));
  auto mojom_match = create_mojom_match(agent_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.SchemeIs("data"));
  EXPECT_TRUE(mojom_match.value()->icon_url.spec().starts_with(
      "data:image/png;base64,"));

  // Empty extension icon leaves icon_url empty.
  EXPECT_CALL(*client, GetExtensionIcon(testing::_))
      .WillOnce(testing::Return(gfx::Image()));
  mojom_match = create_mojom_match(agent_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());

  // Stale match whose keyword is now owned by a non-extension TemplateURL must
  // not call GetExtensionIcon().
  turl_service->RemoveExtensionControlledTURL(
      "ext_agent", TemplateURL::OMNIBOX_API_EXTENSION);
  TemplateURLData normal_data;
  normal_data.SetShortName(u"Other");
  normal_data.SetKeyword(u"myagent");
  normal_data.SetURL("https://other.example.com/?q={searchTerms}");
  turl_service->Add(std::make_unique<TemplateURL>(normal_data));
  EXPECT_CALL(*client, GetExtensionIcon(testing::_)).Times(0);
  mojom_match = create_mojom_match(agent_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
}

TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatch_ExtensionKeywordIcon) {
  constexpr char kPlainExtId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  constexpr char kPlainTemplateUrl[] =
      "chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/?q={searchTerms}";
  constexpr char kPlainQueryUrl[] =
      "chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/?q=hi";
  constexpr char kAgentExtId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  constexpr char kAgentTemplateUrl[] =
      "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/?q={searchTerms}";
  constexpr char kAgentQueryUrl[] =
      "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/?q=hi";
  constexpr char kOtherExtId[] = "cccccccccccccccccccccccccccccccc";
  constexpr char kOtherTemplateUrl[] =
      "chrome-extension://cccccccccccccccccccccccccccccccc/?q={searchTerms}";

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  TemplateURLService* turl_service = client->GetTemplateURLService();
  turl_service->Load();
  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  turl_service->RegisterExtensionControlledTURL(
      kPlainExtId, "Plain Ext", "plain", kPlainTemplateUrl, install_time,
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/false);
  // Registering a bare keyword with is_agent_extension=true adds both the bare
  // non-agent entry ("myagent") and the scoped agent entry ("@myagent").
  turl_service->RegisterExtensionControlledTURL(
      kAgentExtId, "Agent Ext", "myagent", kAgentTemplateUrl, install_time,
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/true);
  const TemplateURL* plain_turl =
      turl_service->GetTemplateURLForKeyword(u"plain");
  const TemplateURL* agent_turl =
      turl_service->GetTemplateURLForKeyword(u"@myagent");
  const TemplateURL* bare_turl =
      turl_service->GetTemplateURLForKeyword(u"myagent");
  ASSERT_TRUE(plain_turl);
  ASSERT_FALSE(plain_turl->is_agent_extension());
  ASSERT_TRUE(agent_turl);
  ASSERT_TRUE(agent_turl->is_agent_extension());
  ASSERT_TRUE(bare_turl);
  ASSERT_FALSE(bare_turl->is_agent_extension());

  auto make_keyword_match = [](const std::u16string& keyword,
                               const GURL& destination_url) {
    AutocompleteMatch match(nullptr, 1500, false,
                            omnibox::AutocompleteMatchType::kSearchOtherEngine);
    match.keyword = keyword;
    match.from_keyword = true;
    match.destination_url = destination_url;
    return match;
  };
  auto create_mojom_match = [&](const AutocompleteMatch& match) {
    return handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(), turl_service);
  };

  // All omnibox API extension keyword-mode rows (non-agent, bare companion, and
  // scoped agent; substituted query URL and empty-input template URL) populate
  // a PNG data URL regardless of kFeaturedAgentExtensionSearch.
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitAndDisableFeature(
      omnibox::kFeaturedAgentExtensionSearch);
  {
    struct {
      std::u16string keyword;
      GURL url;
      raw_ptr<const TemplateURL> expected_turl;
    } const test_cases[] = {
        {u"plain", GURL(kPlainQueryUrl), plain_turl},
        {u"plain", GURL(kPlainTemplateUrl), plain_turl},
        {u"myagent", GURL(kAgentQueryUrl), bare_turl},
        {u"@myagent", GURL(kAgentQueryUrl), agent_turl},
        {u"@myagent", GURL(kAgentTemplateUrl), agent_turl},
    };
    for (const auto& test_case : test_cases) {
      EXPECT_CALL(*client, GetExtensionIcon(test_case.expected_turl.get()))
          .WillOnce(
              testing::Return(gfx::test::CreateImage(16, 16, SK_ColorYELLOW)));
      auto mojom_match = create_mojom_match(
          make_keyword_match(test_case.keyword, test_case.url));
      ASSERT_TRUE(mojom_match.has_value());
      EXPECT_TRUE(mojom_match.value()->icon_url.SchemeIs("data"));
      EXPECT_TRUE(mojom_match.value()->icon_url.spec().starts_with(
          "data:image/png;base64,"));
      testing::Mock::VerifyAndClearExpectations(client);
    }
  }

  const AutocompleteMatch plain_match =
      make_keyword_match(u"plain", GURL(kPlainQueryUrl));

  // Empty extension icon leaves icon_url empty.
  EXPECT_CALL(*client, GetExtensionIcon(plain_turl))
      .WillOnce(testing::Return(gfx::Image()));
  auto mojom_match = create_mojom_match(plain_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
  testing::Mock::VerifyAndClearExpectations(client);

  // An explicit match.icon_url is preserved without fetching the extension
  // icon.
  AutocompleteMatch explicit_icon_match = plain_match;
  explicit_icon_match.icon_url = GURL("https://example.com/icon.png");
  EXPECT_CALL(*client, GetExtensionIcon(testing::_)).Times(0);
  mojom_match = create_mojom_match(explicit_icon_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_EQ(mojom_match.value()->icon_url, explicit_icon_match.icon_url);
  testing::Mock::VerifyAndClearExpectations(client);

  // Non-keyword (unscoped), non-kSearchOtherEngine, and invalid-URL matches do
  // not fetch the extension icon.
  AutocompleteMatch unscoped_match = plain_match;
  unscoped_match.from_keyword = false;
  AutocompleteMatch history_keyword_match = plain_match;
  history_keyword_match.type = omnibox::AutocompleteMatchType::kHistoryKeyword;
  for (const AutocompleteMatch& match :
       {unscoped_match, history_keyword_match,
        make_keyword_match(u"plain", GURL())}) {
    EXPECT_CALL(*client, GetExtensionIcon(testing::_)).Times(0);
    mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
    testing::Mock::VerifyAndClearExpectations(client);
  }

  // Stale match whose keyword is now owned by a different extension must not
  // show the replacement extension's icon.
  turl_service->RemoveExtensionControlledTURL(
      kPlainExtId, TemplateURL::OMNIBOX_API_EXTENSION);
  turl_service->RegisterExtensionControlledTURL(
      kOtherExtId, "Other Ext", "plain", kOtherTemplateUrl, install_time,
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/false);
  ASSERT_TRUE(turl_service->GetTemplateURLForKeyword(u"plain"));
  EXPECT_CALL(*client, GetExtensionIcon(testing::_)).Times(0);
  mojom_match = create_mojom_match(plain_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
  testing::Mock::VerifyAndClearExpectations(client);

  // Stale match whose keyword is now owned by a non-extension TemplateURL must
  // not call GetExtensionIcon().
  turl_service->RemoveExtensionControlledTURL(
      kOtherExtId, TemplateURL::OMNIBOX_API_EXTENSION);
  TemplateURLData normal_data;
  normal_data.SetShortName(u"Other");
  normal_data.SetKeyword(u"plain");
  normal_data.SetURL("https://other.example.com/?q={searchTerms}");
  turl_service->Add(std::make_unique<TemplateURL>(normal_data));
  EXPECT_CALL(*client, GetExtensionIcon(testing::_)).Times(0);
  mojom_match = create_mojom_match(plain_match);
  ASSERT_TRUE(mojom_match.has_value());
  EXPECT_TRUE(mojom_match.value()->icon_url.is_empty());
  testing::Mock::VerifyAndClearExpectations(client);
}

TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatch_GeminiStarterPackIcon) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  TemplateURLService* turl_service =
      omnibox_controller_->client()->GetTemplateURLService();
  turl_service->Load();
  for (auto& data : template_url_starter_pack_data::GetStarterPackEngines()) {
    turl_service->Add(std::make_unique<TemplateURL>(std::move(*data)));
  }

  auto create_starter_pack_match = [&](const std::u16string& keyword) {
    AutocompleteMatch match(nullptr, 1460, false,
                            omnibox::AutocompleteMatchType::kStarterPack);
    match.keyword = keyword;
    match.associated_keyword = keyword;
    return handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(), turl_service);
  };

  {
    base::test::ScopedFeatureList both_enabled;
    both_enabled.InitWithFeatures(
        {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
    auto gemini_match = create_starter_pack_match(u"@gemini");
    ASSERT_TRUE(gemini_match.has_value());
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    EXPECT_TRUE(gemini_match.value()->icon_url.SchemeIs("data"));
    EXPECT_TRUE(gemini_match.value()->icon_url.spec().starts_with(
        "data:image/png;base64,"));
    auto repeated_match = create_starter_pack_match(u"@gemini");
    ASSERT_TRUE(repeated_match.has_value());
    EXPECT_EQ(repeated_match.value()->icon_url, gemini_match.value()->icon_url);
#else
    EXPECT_TRUE(gemini_match.value()->icon_url.is_empty());
#endif
    auto aimode_match = create_starter_pack_match(u"@aimode");
    ASSERT_TRUE(aimode_match.has_value());
    EXPECT_TRUE(aimode_match.value()->icon_url.is_empty());
  }

  // Toggling either flag off after enabling must still leave icon_url empty
  // despite the cached data URL.
  {
    base::test::ScopedFeatureList omnibox_flag_disabled;
    omnibox_flag_disabled.InitWithFeatures(
        {features::kAgents}, {omnibox::kFeaturedAgentExtensionSearch});
    auto gemini_match = create_starter_pack_match(u"@gemini");
    ASSERT_TRUE(gemini_match.has_value());
    EXPECT_TRUE(gemini_match.value()->icon_url.is_empty());
  }

  {
    base::test::ScopedFeatureList agents_flag_disabled;
    agents_flag_disabled.InitWithFeatures(
        {omnibox::kFeaturedAgentExtensionSearch}, {features::kAgents});
    auto gemini_match = create_starter_pack_match(u"@gemini");
    ASSERT_TRUE(gemini_match.has_value());
    EXPECT_TRUE(gemini_match.value()->icon_url.is_empty());
  }
}

// The WebUI omnibox shows the additional text after the input text and inline
// autocompletion, like the native omnibox's additional text label, so it must
// be formatted the same way.
TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatch_AdditionalText) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();
  auto create_mojom_match = [&](const AutocompleteMatch& match) {
    return handler_->CreateAutocompleteMatch(
        match, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
  };

  // A match rich autocompleting its title, e.g. "king" -> "King Arthur -
  // Wikipedia", has its URL as additional text.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://en.wikipedia.org/wiki/King_Arthur");
    match.fill_into_edit = u"en.wikipedia.org/wiki/King_Arthur";
    match.allowed_to_be_default_match = true;
    match.inline_autocompletion = u" Arthur - Wikipedia";
    match.additional_text = u"en.wikipedia.org/wiki/King_Arthur";
    auto mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_EQ(u" Arthur - Wikipedia",
              mojom_match.value()->inline_autocompletion);
    EXPECT_EQ(u" - en.wikipedia.org/wiki/King_Arthur",
              mojom_match.value()->additional_text);
    EXPECT_EQ(omnibox::FormatAdditionalText(match.additional_text),
              mojom_match.value()->additional_text);
  }

  // Matches without additional text have none.
  {
    AutocompleteMatch match;
    match.destination_url = GURL("https://example.com");
    match.fill_into_edit = u"example.com";
    auto mojom_match = create_mojom_match(match);
    ASSERT_TRUE(mojom_match.has_value());
    EXPECT_TRUE(mojom_match.value()->additional_text.empty());
  }
}

// The WebUI a11y labels must match those announced by the classic omnibox
// (see `OmniboxEditModel::GetPopupAccessibilityLabelForCurrentSelection()`):
// narrate `fill_into_edit`, include "n of m", and don't duplicate the
// description.
TEST_F(WebuiOmniboxHandlerTest, CreateAutocompleteMatches_A11yLabels) {
  AutocompleteMatch match1(nullptr, 1000, false,
                           omnibox::AutocompleteMatchType::kHistoryUrl);
  match1.destination_url = GURL("https://example.com");
  match1.fill_into_edit = u"example.com";
  match1.contents = u"contents";
  match1.description = u"Example";
  AutocompleteMatch match2(nullptr, 900, true,
                           omnibox::AutocompleteMatchType::kHistoryUrl);
  match2.destination_url = GURL("https://foo.com");
  match2.fill_into_edit = u"foo.com";
  match2.contents = u"contents";
  match2.description = u"Foo";
  AutocompleteResult result;
  result.AppendMatches({match1, match2});

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_matches = handler_->CreateAutocompleteMatches(
      result, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());
  ASSERT_EQ(2u, mojom_matches.size());

  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_ACC_AUTOCOMPLETE_N_OF_M,
                l10n_util::GetStringFUTF16(IDS_ACC_AUTOCOMPLETE_HISTORY,
                                           u"example.com", u"Example"),
                u"1", u"2"),
            mojom_matches[0]->a11y_label);

  // `match2` is deletable, so its label has the remove suggestion suffix, and
  // the remove button label omits the position.
  std::u16string base_label = l10n_util::GetStringFUTF16(
      IDS_ACC_AUTOCOMPLETE_HISTORY, u"foo.com", u"Foo");
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_ACC_AUTOCOMPLETE_N_OF_M,
                l10n_util::FormatString(
                    l10n_util::GetStringUTF16(IDS_ACC_REMOVE_SUGGESTION_SUFFIX),
                    {base_label}, nullptr),
                u"2", u"2"),
            mojom_matches[1]->a11y_label);
  EXPECT_EQ(
      l10n_util::FormatString(
          l10n_util::GetStringUTF16(IDS_ACC_REMOVE_SUGGESTION_FOCUSED_PREFIX),
          {base_label}, nullptr),
      mojom_matches[1]->remove_button_a11y_label);
}

// If the server sent accessibility text for the primary text, it's narrated
// instead of `fill_into_edit`, as long as `contents` is still that text.
TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatches_A11yLabelsUseServerA11yText) {
  omnibox::SuggestTemplateInfo suggest_template;
  suggest_template.mutable_primary_text()->set_text("Create image");
  suggest_template.mutable_primary_text()->set_a11y_text(
      "Create an image with AI");
  AutocompleteMatch match1(nullptr, 1000, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match1.destination_url = GURL("https://www.google.com/search?q=cat");
  match1.fill_into_edit = u"cat";
  match1.contents = u"Create image";
  match1.suggest_template = suggest_template;
  AutocompleteMatch match2 = match1;
  match2.destination_url = GURL("https://www.google.com/search?q=dog");
  match2.fill_into_edit = u"dog";
  match2.contents = u"dog";
  AutocompleteResult result;
  result.AppendMatches({match1, match2});

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  auto mojom_matches = handler_->CreateAutocompleteMatches(
      result, bookmark_model, omnibox::GroupConfigMap(),
      omnibox_controller_->client()->GetTemplateURLService());
  ASSERT_EQ(2u, mojom_matches.size());

  EXPECT_EQ(
      l10n_util::GetStringFUTF16(
          IDS_ACC_AUTOCOMPLETE_N_OF_M,
          l10n_util::GetStringFUTF16(IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH,
                                     u"Create an image with AI"),
          u"1", u"2"),
      mojom_matches[0]->a11y_label);
  // `match2`'s contents differ from the server's primary text.
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_ACC_AUTOCOMPLETE_N_OF_M,
                l10n_util::GetStringFUTF16(
                    IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH, u"dog"),
                u"2", u"2"),
            mojom_matches[1]->a11y_label);
}

TEST_F(WebuiOmniboxHandlerTest,
       CreateAutocompleteMatches_PopulatesUrlEmphasis) {
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmark_model->LoadEmptyForTest();

  // Search match should deemphasize nothing, and non-default URL match should
  // compute emphasis on fill_into_edit.
  {
    AutocompleteMatch search_match;
    search_match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
    search_match.destination_url = GURL("https://www.google.com/search?q=test");
    search_match.fill_into_edit = u"test";

    AutocompleteMatch url_match;
    url_match.type = omnibox::AutocompleteMatchType::kUrlWhatYouTyped;
    url_match.destination_url = GURL("https://example.com/path");
    url_match.fill_into_edit = u"https://example.com/path";

    AutocompleteResult result;
    result.AppendMatches({search_match, url_match});

    auto mojom_matches = handler_->CreateAutocompleteMatches(
        result, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_EQ(2u, mojom_matches.size());

    ASSERT_TRUE(mojom_matches[0]->url_emphasis);
    EXPECT_EQ(mojom_matches[0]->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kNothing);

    ASSERT_TRUE(mojom_matches[1]->url_emphasis);
    EXPECT_EQ(mojom_matches[1]->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_EQ(mojom_matches[1]->url_emphasis->scheme_range, gfx::Range(0, 5));
    EXPECT_EQ(mojom_matches[1]->url_emphasis->host_range, gfx::Range(8, 19));
    EXPECT_FALSE(mojom_matches[1]->url_emphasis->scheme_strike_through);
    EXPECT_FALSE(mojom_matches[1]->url_emphasis->scheme_dangerous);
  }

  // Default URL match with inline autocompletion should compute emphasis on
  // input.text() + match.inline_autocompletion rather than fill_into_edit.
  {
    auto fake_autocomplete_controller =
        std::make_unique<FakeAutocompleteController>(&task_environment_);
    fake_autocomplete_controller->input_ =
        FakeAutocompleteController::CreateInput(u"example");
    handler_->autocomplete_controller_observation_.Reset();
    handler_->SetAutocompleteControllerForTesting(
        std::move(fake_autocomplete_controller));

    AutocompleteMatch match;
    match.type = omnibox::AutocompleteMatchType::kHistoryUrl;
    match.allowed_to_be_default_match = true;
    match.destination_url = GURL("https://example.com/path");
    match.fill_into_edit = u"https://example.com/path";
    match.inline_autocompletion = u".com/path";
    AutocompleteResult result;
    result.AppendMatches({match});

    auto mojom_matches = handler_->CreateAutocompleteMatches(
        result, bookmark_model, omnibox::GroupConfigMap(),
        omnibox_controller_->client()->GetTemplateURLService());
    ASSERT_EQ(1u, mojom_matches.size());
    ASSERT_TRUE(mojom_matches[0]->url_emphasis);
    EXPECT_EQ(mojom_matches[0]->url_emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_EQ(mojom_matches[0]->url_emphasis->scheme_range, std::nullopt);
    EXPECT_EQ(mojom_matches[0]->url_emphasis->host_range, gfx::Range(0, 11));
  }
}

TEST_F(WebuiOmniboxHandlerTest, ComputeUrlEmphasis_SchemelessInput) {
  const auto* client = omnibox_controller_->client();

  // Inputs without an explicit scheme must not have their entire text treated
  // as the scheme. In particular, text that happens to spell a special scheme
  // name must still be emphasized by host.
  for (std::u16string_view text :
       {u"example.com", u"data", u"chrome-extension"}) {
    SCOPED_TRACE(base::UTF16ToUTF8(text));
    auto emphasis = SearchboxHandler::ComputeUrlEmphasis(
        std::u16string(text), /*text_is_url=*/true,
        /*include_security_style=*/false, client);
    ASSERT_TRUE(emphasis);
    EXPECT_TRUE(emphasis->text_is_url);
    EXPECT_EQ(emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_EQ(emphasis->scheme_range, std::nullopt);
    EXPECT_EQ(emphasis->host_range, gfx::Range(0, text.size()));
  }

  // An explicit data: scheme should still emphasize only the scheme.
  {
    auto emphasis = SearchboxHandler::ComputeUrlEmphasis(
        u"data:text/plain,hello", /*text_is_url=*/true,
        /*include_security_style=*/false, client);
    ASSERT_TRUE(emphasis);
    EXPECT_EQ(emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButScheme);
    EXPECT_EQ(emphasis->scheme_range, gfx::Range(0, 4));
  }
}

TEST_F(WebuiOmniboxHandlerTest, ComputeUrlEmphasis_InnerUrlComponents) {
  const auto* client = omnibox_controller_->client();

  // For view-source: and blob: URLs, the scheme and host ranges refer to the
  // inner URL, so the scheme range does not start at 0.
  {
    auto emphasis = SearchboxHandler::ComputeUrlEmphasis(
        u"view-source:https://example.com/path", /*text_is_url=*/true,
        /*include_security_style=*/false, client);
    ASSERT_TRUE(emphasis);
    EXPECT_EQ(emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_EQ(emphasis->scheme_range, gfx::Range(12, 17));
    EXPECT_EQ(emphasis->host_range, gfx::Range(20, 31));
  }
  {
    auto emphasis = SearchboxHandler::ComputeUrlEmphasis(
        u"blob:https://example.com/uuid", /*text_is_url=*/true,
        /*include_security_style=*/false, client);
    ASSERT_TRUE(emphasis);
    EXPECT_EQ(emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButHost);
    EXPECT_EQ(emphasis->scheme_range, gfx::Range(5, 10));
    EXPECT_EQ(emphasis->host_range, gfx::Range(13, 24));
  }
  // An inner data: URL emphasizes only the inner "data" scheme.
  {
    auto emphasis = SearchboxHandler::ComputeUrlEmphasis(
        u"view-source:data:text/html,hi", /*text_is_url=*/true,
        /*include_security_style=*/false, client);
    ASSERT_TRUE(emphasis);
    EXPECT_EQ(emphasis->deemphasis_mode,
              searchbox::mojom::UrlDeemphasisMode::kAllButScheme);
    EXPECT_EQ(emphasis->scheme_range, gfx::Range(12, 16));
    EXPECT_EQ(emphasis->host_range, std::nullopt);
  }
}

TEST_F(WebuiOmniboxHandlerTest, OpenAutocompleteMatch_KeyboardModifiers) {
  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://example.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           _, _, ui::mojom::WindowOpenDisposition::kNewWindow,
                           _, _, _, _, _, _, _, _))
      .Times(1);

  auto modifiers = searchbox::mojom::ActionModifiers::New();
  modifiers->shift_key = true;
  handler_->OpenAutocompleteMatch(
      handler_->autocomplete_controller()->result().sequence_id(), 0,
      GURL("https://example.com"), /*are_matches_showing=*/false,
      /*mouse_button=*/0, std::move(modifiers),
      /*via_keyboard=*/true);
}

TEST_F(WebuiOmniboxHandlerTest, OpenAutocompleteMatch_HistoricalSnapshot) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match1(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match1.destination_url = GURL("https://snapshot-match.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match1});
  fake_autocomplete_controller->published_result_.AppendMatches({match1});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"snapshot input");
  uint32_t seq1 = controller_ptr->result().sequence_id();
  // Send match1 to the page so it is recorded in
  // autocomplete_result_snapshots_.
  handler_->OnResultChanged(controller_ptr, true);

  // Verify that the snapshot captured the input.
  ASSERT_NE(handler_->GetInput(seq1), nullptr);
  EXPECT_EQ(handler_->GetInput(seq1)->text(), u"snapshot input");
  ASSERT_NE(handler_->GetSnapshot(seq1), nullptr);
  EXPECT_EQ(handler_->GetSnapshot(seq1)->input.text(), u"snapshot input");
  EXPECT_EQ(handler_->GetSnapshot(seq1)->result.size(), 1u);
  EXPECT_EQ(handler_->GetSnapshot(seq1)->result.match_at(0).destination_url,
            GURL("https://snapshot-match.com"));

  // Now mutate the controller's active result and input (simulating an
  // asynchronous update after snapshot was sent to the renderer).
  AutocompleteMatch match2(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match2.destination_url = GURL("https://newer-match.com");
  controller_ptr->internal_result_.Reset();
  controller_ptr->internal_result_.AppendMatches({match2});
  controller_ptr->internal_result_.sequence_id_ = seq1 + 1;
  controller_ptr->published_result_.Reset();
  controller_ptr->published_result_.AppendMatches({match2});
  controller_ptr->published_result_.sequence_id_ = seq1 + 1;
  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"newer input");

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("https://snapshot-match.com"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, std::u16string(u"snapshot input"), _, _))
      .Times(1);

  base::HistogramTester histogram_tester;
  auto modifiers = searchbox::mojom::ActionModifiers::New();
  // Activating the historical match at index 0 should succeed using the
  // snapshot matching seq1.
  handler_->OpenAutocompleteMatch(seq1, 0, GURL("https://snapshot-match.com"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kMatchActivationStatusHistogram,
      SearchboxHandler::MatchActivationStatus::kSnapshotMatch, 1);
  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kSnapshotMatchSequenceDistanceHistogram, 1, 1);
}

TEST_F(WebuiOmniboxHandlerTest,
       OpenAutocompleteMatch_HistoricalSnapshotEvictedDuringOpen) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match1(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match1.destination_url = GURL("https://snapshot-match.test");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match1});
  fake_autocomplete_controller->published_result_.AppendMatches({match1});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"snapshot-match.test");
  controller_ptr->input_.set_added_default_scheme_to_typed_url(true);
  const uint32_t seq1 = controller_ptr->result().sequence_id();
  handler_->OnResultChanged(controller_ptr, true);
  ASSERT_NE(handler_->GetSnapshot(seq1), nullptr);

  // Advance the controller to a newer result so `OpenAutocompleteMatch()` takes
  // the historical snapshot path for `seq1`.
  AutocompleteMatch match2(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match2.destination_url = GURL("https://newer-match.test");
  controller_ptr->internal_result_ = AutocompleteResult();
  controller_ptr->internal_result_.AppendMatches({match2});
  controller_ptr->published_result_ = AutocompleteResult();
  controller_ptr->published_result_.AppendMatches({match2});
  ASSERT_NE(controller_ptr->result().sequence_id(), seq1);
  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"newer-match.test");

  // Simulate `OnResultChanged()` firing mid-`OpenMatch()` (e.g., triggered by
  // `Revert()` stopping autocomplete). Inserting more than the cache size of
  // newer results forces `autocomplete_result_snapshots_` to reallocate and
  // evict `seq1` before `OnAutocompleteAccept()` reads from the snapshot's
  // `AutocompleteInput`.
  bool evicted_during_open = false;
  const int num_eviction_updates =
      omnibox::kWebUIOmniboxFullPopupSnapshotCacheSize.Get() + 1;
  base::CallbackListSubscription subscription =
      OmniboxEventGlobalTracker::GetInstance()->RegisterCallback(
          base::BindLambdaForTesting([&](OmniboxLog* log) {
            for (int i = 0; i < num_eviction_updates; ++i) {
              controller_ptr->published_result_ = AutocompleteResult();
              handler_->OnResultChanged(controller_ptr, true);
            }
            evicted_during_open = handler_->GetSnapshot(seq1) == nullptr;
            // Dereference `log->result` (a `raw_ref` into `snapshot->result`)
            // after eviction to verify the ref-counted snapshot stays valid.
            ASSERT_EQ(log->result->size(), 1u);
            EXPECT_EQ(log->result->match_at(0).destination_url,
                      GURL("https://snapshot-match.test"));
          }));

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("https://snapshot-match.test"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _,
                           omnibox::AutocompleteMatchType::kUrlWhatYouTyped, _,
                           /*destination_url_entered_without_scheme=*/true,
                           /*destination_url_entered_with_http_scheme=*/false,
                           std::u16string(u"snapshot-match.test"), _, _))
      .Times(1);

  auto modifiers = searchbox::mojom::ActionModifiers::New();
  handler_->OpenAutocompleteMatch(seq1, 0, GURL("https://snapshot-match.test"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  EXPECT_TRUE(evicted_during_open);
}

TEST_F(WebuiOmniboxHandlerTest, OnControllerDestroying_ClearsSnapshots) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  // Do in a scope to avoid a dangling AutocompleteMatch::provider.
  {
    scoped_refptr<FakeAutocompleteProvider> provider =
        new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
    AutocompleteMatch match(provider.get(), 1000, false,
                            omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
    match.destination_url = GURL("https://snapshot-match.test");
    fake_autocomplete_controller->providers_.push_back(std::move(provider));
    fake_autocomplete_controller->internal_result_.AppendMatches({match});
    fake_autocomplete_controller->published_result_.AppendMatches({match});
  }

  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));
  handler_->autocomplete_controller_observation_.Observe(controller_ptr);

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"snapshot-match.test");
  const uint32_t seq1 = controller_ptr->result().sequence_id();
  handler_->OnResultChanged(controller_ptr, true);
  ASSERT_NE(handler_->GetSnapshot(seq1), nullptr);

  // Destroying the observed AutocompleteController must clear snapshots before
  // its providers are destroyed so AutocompleteMatch::provider cannot dangle.
  handler_->SetAutocompleteControllerForTesting(nullptr);
  EXPECT_EQ(handler_->GetSnapshot(seq1), nullptr);
  EXPECT_FALSE(handler_->autocomplete_controller_observation_.IsObserving());
}

TEST_F(WebuiOmniboxHandlerTest, OpenAutocompleteMatch_LiveResultMatch) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://live-match.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"live input");
  handler_->OnResultChanged(controller_ptr, true);
  const uint32_t seq = controller_ptr->result().sequence_id();

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("https://live-match.com"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, _, _, _))
      .Times(1);

  base::HistogramTester histogram_tester;
  auto modifiers = searchbox::mojom::ActionModifiers::New();
  handler_->OpenAutocompleteMatch(seq, 0, GURL("https://live-match.com"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kMatchActivationStatusHistogram,
      SearchboxHandler::MatchActivationStatus::kLiveResultMatch, 1);
  histogram_tester.ExpectTotalCount(
      SearchboxHandler::kSnapshotMatchSequenceDistanceHistogram, 0);
}

TEST_F(WebuiOmniboxHandlerTest,
       OpenAutocompleteMatch_SnapshotNotFoundOrEvicted) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://live-match.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"live input");
  handler_->OnResultChanged(controller_ptr, true);
  const uint32_t live_seq = controller_ptr->result().sequence_id();

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept).Times(0);

  base::HistogramTester histogram_tester;
  auto modifiers = searchbox::mojom::ActionModifiers::New();
  // Request with a stale sequence ID that was never snapshotted (or evicted).
  handler_->OpenAutocompleteMatch(live_seq - 99, 0,
                                  GURL("https://live-match.com"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kMatchActivationStatusHistogram,
      SearchboxHandler::MatchActivationStatus::kSnapshotNotFoundOrEvicted, 1);
  histogram_tester.ExpectTotalCount(
      SearchboxHandler::kSnapshotMatchSequenceDistanceHistogram, 0);
}

TEST_F(WebuiOmniboxHandlerTest, OpenAutocompleteMatch_UrlMismatch) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://expected-match.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"live input");
  handler_->OnResultChanged(controller_ptr, true);
  const uint32_t live_seq = controller_ptr->result().sequence_id();

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept).Times(0);

  base::HistogramTester histogram_tester;
  auto modifiers = searchbox::mojom::ActionModifiers::New();
  // Provide a different URL than the match's destination URL.
  handler_->OpenAutocompleteMatch(live_seq, 0,
                                  GURL("https://different-url.com"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kMatchActivationStatusHistogram,
      SearchboxHandler::MatchActivationStatus::kUrlMismatch, 1);
  histogram_tester.ExpectTotalCount(
      SearchboxHandler::kSnapshotMatchSequenceDistanceHistogram, 0);
}

TEST_F(WebuiOmniboxHandlerTest, OpenAutocompleteMatch_IndexOutOfBounds) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
  EXPECT_CALL(page_, AutocompleteResultChanged(testing::_))
      .Times(testing::AnyNumber());

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);
  AutocompleteMatch match(provider.get(), 1000, false,
                          omnibox::AutocompleteMatchType::kUrlWhatYouTyped);
  match.destination_url = GURL("https://expected-match.com");

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->internal_result_.AppendMatches({match});
  fake_autocomplete_controller->published_result_.AppendMatches({match});
  handler_->autocomplete_controller_observation_.Reset();
  auto* controller_ptr = fake_autocomplete_controller.get();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  controller_ptr->input_ =
      FakeAutocompleteController::CreateInput(u"live input");
  handler_->OnResultChanged(controller_ptr, true);
  const uint32_t live_seq = controller_ptr->result().sequence_id();

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept).Times(0);

  base::HistogramTester histogram_tester;
  auto modifiers = searchbox::mojom::ActionModifiers::New();
  // Request index 10 when only 1 match exists at index 0.
  handler_->OpenAutocompleteMatch(live_seq, 10,
                                  GURL("https://expected-match.com"),
                                  /*are_matches_showing=*/false,
                                  /*mouse_button=*/0, std::move(modifiers),
                                  /*via_keyboard=*/true);

  histogram_tester.ExpectUniqueSample(
      SearchboxHandler::kMatchActivationStatusHistogram,
      SearchboxHandler::MatchActivationStatus::kIndexOutOfBounds, 1);
  histogram_tester.ExpectTotalCount(
      SearchboxHandler::kSnapshotMatchSequenceDistanceHistogram, 0);
}

TEST_F(WebuiOmniboxHandlerTest, OpenPopupSelection_CtrlEnterWithNoMatch) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  test_omnibox_view_->SetUserText(u"google");
  omnibox_controller_->edit_model()->StartAutocomplete(false);

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("http://www.google.com/"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, _, _, _))
      .Times(1);

  auto selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = static_cast<uint8_t>(OmniboxPopupSelection::kNoMatch);
  selection->state = searchbox::mojom::SelectionLineState::kCtrlEnter;
  selection->action_index = 0;

  handler_->OpenPopupSelectionWithDisposition(
      omnibox_controller_->autocomplete_controller()->result().sequence_id(),
      std::move(selection), ui::mojom::WindowOpenDisposition::kCurrentTab);
}

TEST_F(WebuiOmniboxHandlerTest, OpenPopupSelection_CtrlEnterWithMatch) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  test_omnibox_view_->SetUserText(u"google");
  omnibox_controller_->edit_model()->StartAutocomplete(false);

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           GURL("http://www.google.com/"), _,
                           ui::mojom::WindowOpenDisposition::kCurrentTab, _, _,
                           _, _, _, _, _, _))
      .Times(1);

  // When dropdown is showing suggestions, line 0 is selected.
  auto selection = searchbox::mojom::OmniboxPopupSelection::New();
  selection->line = 0;
  selection->state = searchbox::mojom::SelectionLineState::kCtrlEnter;
  selection->action_index = 0;

  handler_->OpenPopupSelectionWithDisposition(
      omnibox_controller_->autocomplete_controller()->result().sequence_id(),
      std::move(selection), ui::mojom::WindowOpenDisposition::kCurrentTab);
}

TEST_F(WebuiOmniboxHandlerTest, OpenPopupSelection_RespectsModifiers) {
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  test_omnibox_view_->SetUserText(u"google");
  omnibox_controller_->edit_model()->StartAutocomplete(false);

  TestOmniboxClient* client =
      static_cast<TestOmniboxClient*>(omnibox_controller_->client());

  auto make_selection = []() {
    auto selection = searchbox::mojom::OmniboxPopupSelection::New();
    selection->line = 0;
    selection->state = searchbox::mojom::SelectionLineState::kNormal;
    selection->action_index = 0;
    return selection;
  };
  const uint32_t seq_id =
      omnibox_controller_->autocomplete_controller()->result().sequence_id();

  // Shift+Enter -> `kNewWindow`.
  EXPECT_CALL(*client, OnAutocompleteAccept(
                           _, _, ui::mojom::WindowOpenDisposition::kNewWindow,
                           _, _, _, _, _, _, _, _))
      .Times(1);
  handler_->OpenPopupSelection(
      seq_id, make_selection(),
      searchbox::mojom::ActionModifiers::New(
          /*alt_key=*/false, /*ctrl_key=*/false, /*meta_key=*/false,
          /*shift_key=*/true));
  testing::Mock::VerifyAndClearExpectations(client);

  // Alt+Enter -> `kNewForegroundTab`.
  EXPECT_CALL(*client,
              OnAutocompleteAccept(
                  _, _, ui::mojom::WindowOpenDisposition::kNewForegroundTab, _,
                  _, _, _, _, _, _, _))
      .Times(1);
  handler_->OpenPopupSelection(
      seq_id, make_selection(),
      searchbox::mojom::ActionModifiers::New(
          /*alt_key=*/true, /*ctrl_key=*/false, /*meta_key=*/false,
          /*shift_key=*/false));
  testing::Mock::VerifyAndClearExpectations(client);

  // Alt+Shift+Enter -> `kNewBackgroundTab`.
  EXPECT_CALL(*client,
              OnAutocompleteAccept(
                  _, _, ui::mojom::WindowOpenDisposition::kNewBackgroundTab, _,
                  _, _, _, _, _, _, _))
      .Times(1);
  handler_->OpenPopupSelection(
      seq_id, make_selection(),
      searchbox::mojom::ActionModifiers::New(
          /*alt_key=*/true, /*ctrl_key=*/false, /*meta_key=*/false,
          /*shift_key=*/true));
}

TEST_F(WebuiOmniboxHandlerTest, OpenLensSearch) {
  // Set a mock AutocompleteController.
  auto mock_client = std::make_unique<MockAutocompleteProviderClient>();
  auto* mock_client_ptr = mock_client.get();
  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::move(mock_client), 0);

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  // Enable kAskGLensChipRoute to trigger OpenLensOverlay path.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGLensChipRoute", "true"}});

  EXPECT_CALL(*mock_client_ptr,
              OpenLensOverlay(
                  true, lens::LensOverlayInvocationSource::kOmniboxPopupButton))
      .Times(1);

  omnibox_controller_->edit_model()->SetUserText(u"query in progress");
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());

  handler_->OpenLensSearch();

  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());
}

TEST_F(WebuiOmniboxHandlerTest,
       OnStart_LensSearchEligibilityComposeboxBlocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGComposeBox", "true"}});

  auto mock_client = std::make_unique<MockAutocompleteProviderClient>();
  auto* mock_client_ptr = mock_client.get();
  EXPECT_CALL(*mock_client_ptr, IsLensEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*mock_client_ptr, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));

  auto autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::move(mock_client), 0);

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  AutocompleteInput input(std::u16string(), metrics::OmniboxEventProto::OTHER,
                          ChromeAutocompleteSchemeClassifier(profile()));
  input.set_current_url(GURL("https://example.com"));

  // When composebox is blocked, Lens search is ineligible (suppressed).
  EXPECT_CALL(*mock_client_ptr, ShouldOpenComposeboxForAskG())
      .WillOnce(testing::Return(false));
  EXPECT_CALL(page_, UpdateLensSearchEligibility(false)).Times(1);
  handler_->OnStart(handler_->autocomplete_controller(), input);
  task_environment_.RunUntilIdle();

  // When composebox is not blocked, Lens search is eligible.
  EXPECT_CALL(*mock_client_ptr, ShouldOpenComposeboxForAskG())
      .WillOnce(testing::Return(true));
  EXPECT_CALL(page_, UpdateLensSearchEligibility(true)).Times(1);
  handler_->OnStart(handler_->autocomplete_controller(), input);
  task_environment_.RunUntilIdle();
}

TEST_F(WebuiOmniboxHandlerTest, OpenMatchResumesNavigationWhenDialogAccepted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      extensions_features::kSearchEngineExplicitChoiceDialog);
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  AutocompleteMatch match(nullptr, 500, false,
                          omnibox::AutocompleteMatchType::kSearchSuggest);
  match.destination_url = GURL("https://www.example.com/?q=foo");
  match.keyword = u"example";
  EXPECT_CALL(*client, ShowConfirmationDialogIfDefaultSearchExtensionControlled(
                           testing::Field(&AutocompleteMatch::destination_url,
                                          match.destination_url),
                           testing::_))
      .WillOnce([](const AutocompleteMatch&,
                   base::OnceCallback<void(
                       OmniboxClient::ExtensionControlledDialogResult)> cb) {
        std::move(cb).Run(
            OmniboxClient::ExtensionControlledDialogResult::kAccept);
        return true;
      })
      .WillRepeatedly(testing::Return(false));

  // The withheld navigation must proceed after the user accepts.
  EXPECT_CALL(*client, OnAutocompleteAccept(match.destination_url, testing::_,
                                            testing::_, testing::_, testing::_,
                                            testing::_, testing::_, testing::_,
                                            testing::_, testing::_, testing::_))
      .Times(1);
  handler_->OpenMatch(
      OmniboxPopupSelection(0), match,
      ui::mojom::WindowOpenDisposition::kCurrentTab, base::TimeTicks::Now(),
      searchbox::MakeAutocompleteSnapshot(handler_->autocomplete_controller()));
}

TEST_F(WebuiOmniboxHandlerTest, OpenMatchDropsNavigationWhenDialogCancelled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      extensions_features::kSearchEngineExplicitChoiceDialog);
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  AutocompleteMatch match(nullptr, 500, false,
                          omnibox::AutocompleteMatchType::kSearchSuggest);
  match.destination_url = GURL("https://www.example.com/?q=foo");
  match.keyword = u"example";
  EXPECT_CALL(*client, ShowConfirmationDialogIfDefaultSearchExtensionControlled(
                           testing::Field(&AutocompleteMatch::destination_url,
                                          match.destination_url),
                           testing::_))
      .WillOnce([](const AutocompleteMatch&,
                   base::OnceCallback<void(
                       OmniboxClient::ExtensionControlledDialogResult)> cb) {
        std::move(cb).Run(
            OmniboxClient::ExtensionControlledDialogResult::kCancel);
        return true;
      });
  EXPECT_CALL(*client, OnAutocompleteAccept(testing::_, testing::_, testing::_,
                                            testing::_, testing::_, testing::_,
                                            testing::_, testing::_, testing::_,
                                            testing::_, testing::_))
      .Times(0);

  handler_->OpenMatch(
      OmniboxPopupSelection(0), match,
      ui::mojom::WindowOpenDisposition::kCurrentTab, base::TimeTicks::Now(),
      searchbox::MakeAutocompleteSnapshot(handler_->autocomplete_controller()));
}

TEST_F(WebuiOmniboxHandlerTest,
       OpenMatchSkipsConfirmationDialogForActionSelection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      extensions_features::kSearchEngineExplicitChoiceDialog);
  auto* client = static_cast<TestOmniboxClient*>(omnibox_controller_->client());
  AutocompleteMatch match(nullptr, 500, false,
                          omnibox::AutocompleteMatchType::kSearchSuggest);
  match.destination_url = GURL("https://www.example.com/?q=foo");
  match.keyword = u"example";
  match.actions.push_back(
      base::MakeRefCounted<TabSwitchAction>(GURL("https://chromium.org/")));

  EXPECT_CALL(*client, ShowConfirmationDialogIfDefaultSearchExtensionControlled(
                           testing::_, testing::_))
      .Times(0);

  handler_->OpenMatch(
      OmniboxPopupSelection(
          0, OmniboxPopupSelection::LineState::kFocusedButtonAction, 0),
      match, ui::mojom::WindowOpenDisposition::kCurrentTab,
      base::TimeTicks::Now(),
      searchbox::MakeAutocompleteSnapshot(handler_->autocomplete_controller()));
}

TEST_F(WebuiOmniboxHandlerTest,
       ForceShowSecondaryTextForFirstContextualMatch_HeaderEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGShowFirstDescription", "true"}});

  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);

  AutocompleteMatch match1(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match1.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match1.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  match1.description = u"Description 1";

  AutocompleteMatch match2(provider.get(), 900, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match2.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match2.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  match2.description = u"Description 2";

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  fake_autocomplete_controller->published_result_.AppendMatches(
      {match1, match2});

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  searchbox::mojom::AutocompleteResultPtr received_result;
  EXPECT_CALL(page_, AutocompleteResultChanged)
      .WillOnce(
          [&received_result](searchbox::mojom::AutocompleteResultPtr result) {
            received_result = std::move(result);
          });

  handler_->OnResultChanged(handler_->autocomplete_controller(), false);
  page_.FlushForTesting();

  ASSERT_TRUE(received_result);
  ASSERT_EQ(2u, received_result->matches.size());
  EXPECT_FALSE(
      received_result->matches[0]->show_secondary_text_only_on_selection);
  EXPECT_TRUE(
      received_result->matches[1]->show_secondary_text_only_on_selection);
}

TEST_F(WebuiOmniboxHandlerTest,
       ForceShowSecondaryTextForFirstContextualMatch_HeaderNotEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGShowFirstDescription", "true"}});

  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);

  AutocompleteMatch match1(provider.get(), 1000, false,
                           omnibox::AutocompleteMatchType::kSearchSuggest);
  match1.suggestion_group_id = omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH;
  match1.subtypes.insert(omnibox::SuggestSubtype::SUBTYPE_CONTEXTUAL_SEARCH);
  match1.description = u"Description 1";

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);

  // Populate header for the group to make it not empty
  omnibox::GroupConfigMap groups_map;
  groups_map[omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH].set_header_text(
      "Contextual Header");
  fake_autocomplete_controller->published_result_.MergeSuggestionGroupsMap(
      groups_map);
  fake_autocomplete_controller->published_result_.AppendMatches({match1});

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  searchbox::mojom::AutocompleteResultPtr received_result;
  EXPECT_CALL(page_, AutocompleteResultChanged)
      .WillOnce(
          [&received_result](searchbox::mojom::AutocompleteResultPtr result) {
            received_result = std::move(result);
          });

  handler_->OnResultChanged(handler_->autocomplete_controller(), false);
  page_.FlushForTesting();

  ASSERT_TRUE(received_result);
  ASSERT_EQ(1u, received_result->matches.size());
  EXPECT_TRUE(
      received_result->matches[0]->show_secondary_text_only_on_selection);
}

// Verifies that `show_aim_activity_link` is set on the result only when a
// match belongs to the MIA recommendations group.
TEST_F(WebuiOmniboxHandlerTest, ShowAimActivityLink) {
  scoped_refptr<FakeAutocompleteProvider> provider =
      new FakeAutocompleteProvider(AutocompleteProvider::Type::kSearch);

  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  fake_autocomplete_controller->providers_.push_back(provider);
  auto* controller_ptr = fake_autocomplete_controller.get();

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  for (const bool has_mia_match : {false, true}) {
    SCOPED_TRACE(has_mia_match);
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);

    AutocompleteMatch match1(provider.get(), 1000, false,
                             omnibox::AutocompleteMatchType::kSearchSuggest);
    match1.contents = u"query 1";
    AutocompleteMatch match2(provider.get(), 900, false,
                             omnibox::AutocompleteMatchType::kSearchSuggest);
    match2.contents = u"query 2";
    if (has_mia_match) {
      match2.suggestion_group_id = omnibox::GROUP_MIA_RECOMMENDATIONS;
    }

    controller_ptr->published_result_.Reset();
    controller_ptr->published_result_.AppendMatches({match1, match2});

    searchbox::mojom::AutocompleteResultPtr received_result;
    EXPECT_CALL(page_, AutocompleteResultChanged)
        .WillOnce(
            [&received_result](searchbox::mojom::AutocompleteResultPtr result) {
              received_result = std::move(result);
            });

    handler_->OnResultChanged(handler_->autocomplete_controller(), false);
    page_.FlushForTesting();

    ASSERT_TRUE(received_result);
    EXPECT_EQ(has_mia_match, received_result->show_aim_activity_link);
  }
}

// Verifies that the result sent to the page has `show_popup_without_matches`.
TEST_F(WebuiOmniboxHandlerTest, ShowPopupWithoutMatches) {
  auto fake_autocomplete_controller =
      std::make_unique<FakeAutocompleteController>(&task_environment_);
  auto* controller_ptr = fake_autocomplete_controller.get();

  handler_->autocomplete_controller_observation_.Reset();
  handler_->SetAutocompleteControllerForTesting(
      std::move(fake_autocomplete_controller));

  for (const bool show_without_matches : {false, true}) {
    SCOPED_TRACE(show_without_matches);
    page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);

    controller_ptr->published_result_.Reset();
    controller_ptr->published_result_.set_show_popup_without_matches(
        show_without_matches);

    searchbox::mojom::AutocompleteResultPtr received_result;
    EXPECT_CALL(page_, AutocompleteResultChanged)
        .WillOnce(
            [&received_result](searchbox::mojom::AutocompleteResultPtr result) {
              received_result = std::move(result);
            });

    handler_->OnResultChanged(handler_->autocomplete_controller(), false);
    page_.FlushForTesting();

    ASSERT_TRUE(received_result);
    EXPECT_TRUE(received_result->matches.empty());
    EXPECT_EQ(show_without_matches,
              received_result->show_popup_without_matches);
  }
}

namespace {

class MockActiveTaskContextProvider
    : public contextual_tasks::ActiveTaskContextProvider {
 public:
  MockActiveTaskContextProvider() = default;
  ~MockActiveTaskContextProvider() override = default;

  MOCK_METHOD(void, AddObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer * observer), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (contextual_tasks::ContextualTasksPanelController * controller),
              (override));
  MOCK_METHOD(void,
              AddLocalTabUnderline,
              (tabs::TabHandle tab_handle,
               content::WebContents* source_web_contents),
              (override));
  MOCK_METHOD(void,
              RemoveLocalTabUnderline,
              (tabs::TabHandle tab_handle,
               content::WebContents* source_web_contents),
              (override));
  MOCK_METHOD(void, ClearAllLocalTabUnderlines, (), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
};

// A `tabs::MockTabInterface` bundled with the per-tab state that
// `WebuiOmniboxHandler` reads, so a test can declare each tab it needs in one
// statement.
struct ScopedMockTab {
  enum class Parts {
    // A WebContents and a TabUIHelper.
    kAll,
    // A WebContents only.
    kNoTabUiHelper,
    // Neither a WebContents nor a TabUIHelper.
    kNoContents,
  };

  // `window` is null for a tab that is not attached to any browser window.
  ScopedMockTab(Profile* profile,
                BrowserWindowInterface* window,
                Parts parts = Parts::kAll) {
    if (parts != Parts::kNoContents) {
      contents =
          content::WebContentsTester::CreateTestWebContents(profile, nullptr);
    }
    SetupMockTabInterface(tab, contents.get(), profile, window,
                          &user_data_host);
    if (parts == Parts::kAll) {
      tab_ui_helper.emplace(tab);
    }
  }

  int32_t id() const { return tab.GetHandle().raw_value(); }

  ui::UnownedUserDataHost user_data_host;
  tabs::MockTabInterface tab;
  std::unique_ptr<content::WebContents> contents;
  std::optional<TabUIHelper> tab_ui_helper;
};

}  // namespace

class WebuiOmniboxHandlerTabScopingTest : public WebuiOmniboxHandlerTest {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        omnibox::internal::kWebUIOmniboxFullPopup);
    WebuiOmniboxHandlerTest::SetUp();

    browser_window_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    SetupMockBrowserWindowInterface(
        *browser_window_interface_, profile(), browser_window_features_,
        unowned_user_data_host_, &mock_active_tab_, web_contents_.get());

    tab_list_ = std::make_unique<testing::NiceMock<MockTabListInterface>>();
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            unowned_user_data_host_, *tab_list_);
    SetupMockTabListInterface(*tab_list_, &mock_active_tab_);
    SetupMockTabInterface(mock_active_tab_, web_contents_.get(), profile(),
                          browser_window_interface_.get(),
                          &active_tab_user_data_host_);

    auto mock_autocomplete_controller =
        std::make_unique<testing::NiceMock<MockAutocompleteController>>(
            std::make_unique<MockAutocompleteProviderClient>(), 0);
    mock_autocomplete_controller_ = mock_autocomplete_controller.get();
    handler_->autocomplete_controller_observation_.Reset();
    handler_->SetAutocompleteControllerForTesting(
        std::move(mock_autocomplete_controller));
  }

  void TearDown() override {
    mock_autocomplete_controller_ = nullptr;
    if (web_contents_) {
      webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
    }
    tab_list_registration_.reset();
    tab_list_.reset();
    browser_window_interface_.reset();
    WebuiOmniboxHandlerTest::TearDown();
  }

  std::unique_ptr<content::WebContents> CreateBackgroundTab(
      tabs::MockTabInterface& mock_tab) {
    auto web_contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    SetupMockTabInterface(mock_tab, web_contents.get(), profile(),
                          browser_window_interface_.get());
    return web_contents;
  }

  // Sends the `QueryAutocomplete()` IPC the popup sends when the user types
  // `text` while `tab_id` is the tab the popup believes it is showing for.
  void QueryAutocompleteForTab(int32_t tab_id, const std::u16string& text) {
    handler_->QueryAutocomplete(
        /*query_id=*/1, tab_id, text, /*prevent_inline_autocomplete=*/false,
        /*cursor_position=*/text.size(),
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
        /*is_on_focus=*/false, /*keyword=*/"",
        searchbox::mojom::InputMethod::kKeyboard);
  }

  std::optional<std::u16string> GetSavedDraftText(
      content::WebContents* contents) {
    auto* state = static_cast<OmniboxState*>(
        contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
    if (!state) {
      return std::nullopt;
    }
    return state->model_state->user_text;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>>
      browser_window_interface_;
  BrowserWindowFeatures browser_window_features_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  ui::UnownedUserDataHost active_tab_user_data_host_;
  std::unique_ptr<testing::NiceMock<MockTabListInterface>> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  tabs::MockTabInterface mock_active_tab_;
  raw_ptr<MockAutocompleteController> mock_autocomplete_controller_ = nullptr;
};

TEST_F(WebuiOmniboxHandlerTabScopingTest, QueryAutocomplete_ActiveTabMatches) {
  int32_t active_tab_id = mock_active_tab_.GetHandle().raw_value();
  AutocompleteInput input;
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_))
      .Times(1)
      .WillOnce(testing::SaveArg<0>(&input));

  handler_->QueryAutocomplete(
      1, active_tab_id, u"active search query",
      /*prevent_inline_autocomplete=*/false, 19,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_EQ(input.text(), u"active search query");
  EXPECT_EQ(test_omnibox_view_->GetText(), u"active search query");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       QueryAutocomplete_NulloptTabId_AcceptedAsActiveTab) {
  AutocompleteInput input;
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_))
      .Times(1)
      .WillOnce(testing::SaveArg<0>(&input));

  handler_->QueryAutocomplete(
      2, /*tab_id=*/std::nullopt, u"nullopt tab query",
      /*prevent_inline_autocomplete=*/false, 17,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_EQ(input.text(), u"nullopt tab query");
  EXPECT_EQ(test_omnibox_view_->GetText(), u"nullopt tab query");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       QueryAutocomplete_StartsAutocompleteWhenFullPopupDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::internal::kWebUIOmniboxFullPopup);

  test_omnibox_view_->SetWindowTextAndCaretPos(u"foreground untouched", 20,
                                               /*update_popup=*/false,
                                               /*notify_text_changed=*/false);

  // Explicit `tab_id` IPCs from an untrusted renderer must be ignored cleanly
  // (rather than triggering a browser `DCHECK`) when full popup is disabled.
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_)).Times(0);
  handler_->QueryAutocomplete(
      3, mock_active_tab_.GetHandle().raw_value(), u"unexpected tab id",
      /*prevent_inline_autocomplete=*/false, 17,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);
  EXPECT_EQ(test_omnibox_view_->GetText(), u"foreground untouched");
  testing::Mock::VerifyAndClearExpectations(mock_autocomplete_controller_);

  AutocompleteInput input;
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_))
      .Times(1)
      .WillOnce(testing::SaveArg<0>(&input));

  handler_->QueryAutocomplete(
      4, /*tab_id=*/std::nullopt, u"non full popup query",
      /*prevent_inline_autocomplete=*/false, 20,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  EXPECT_EQ(input.text(), u"non full popup query");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       QueryAutocomplete_BackgroundTabMismatched) {
  tabs::MockTabInterface mock_background_tab;
  auto background_web_contents = CreateBackgroundTab(mock_background_tab);
  OmniboxViewViews::SetUserTextForTab(background_web_contents.get(),
                                      u"old background query");

  int32_t background_tab_id = mock_background_tab.GetHandle().raw_value();

  // Active foreground `AutocompleteController` should not be started.
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_)).Times(0);

  // Initialize `TestOmniboxView` with active foreground text.
  test_omnibox_view_->SetWindowTextAndCaretPos(u"foreground text", 15,
                                               /*update_popup=*/false,
                                               /*notify_text_changed=*/false);
  handler_->QueryAutocomplete(
      42, background_tab_id, u"new background query",
      /*prevent_inline_autocomplete=*/false, /*cursor_position=*/4,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);

  // Background tab state and mid-string caret position should be updated.
  auto* background_state = static_cast<OmniboxState*>(
      background_web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(background_state);
  EXPECT_EQ(background_state->model_state->user_text, u"new background query");
  EXPECT_TRUE(background_state->model_state->user_input_in_progress);
  EXPECT_EQ(background_state->selection, gfx::Range(4, 4));

  // Foreground view text should remain untouched.
  EXPECT_EQ(test_omnibox_view_->GetText(), u"foreground text");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest, QueryAutocomplete_InvalidTabHandle) {
  EXPECT_CALL(*mock_autocomplete_controller_, Start(_)).Times(0);

  // Initialize `TestOmniboxView` with active foreground text.
  test_omnibox_view_->SetWindowTextAndCaretPos(u"foreground untouched", 20,
                                               /*update_popup=*/false,
                                               /*notify_text_changed=*/false);

  // Pass an invalid tab ID (e.g. 999999) that cannot be resolved via TabHandle.
  int32_t invalid_tab_id = 999999;
  handler_->QueryAutocomplete(
      99, invalid_tab_id, u"stale tab query",
      /*prevent_inline_autocomplete=*/false, 15,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false,
      /*keyword=*/"", searchbox::mojom::InputMethod::kKeyboard);

  // Foreground view remains untouched.
  EXPECT_EQ(test_omnibox_view_->GetText(), u"foreground untouched");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       QueryAutocomplete_CrossProfileAndDetachedWindowIgnored) {
  test_omnibox_view_->SetWindowTextAndCaretPos(u"foreground untouched", 20,
                                               /*update_popup=*/false,
                                               /*notify_text_changed=*/false);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(otr_profile, profile());
  TestingProfile other_profile;
  testing::NiceMock<MockBrowserWindowInterface> otr_window;
  testing::NiceMock<MockBrowserWindowInterface> other_profile_window;

  ScopedMockTab otr_tab(otr_profile, &otr_window);
  ScopedMockTab detached_otr_tab(otr_profile, /*window=*/nullptr);
  ScopedMockTab other_profile_tab(&other_profile, &other_profile_window);
  ScopedMockTab detached_same_profile_tab(profile(), /*window=*/nullptr);
  ScopedMockTab same_window_tab(profile(), browser_window_interface_.get());

  const std::vector<ScopedMockTab*> foreign_or_detached_tabs = {
      &otr_tab, &detached_otr_tab, &other_profile_tab,
      &detached_same_profile_tab};
  std::vector<ScopedMockTab*> all_tabs = foreign_or_detached_tabs;
  all_tabs.push_back(&same_window_tab);
  const std::u16string initial_draft = u"initial draft";
  for (ScopedMockTab* tab : all_tabs) {
    OmniboxViewViews::SetUserTextForTab(tab->contents.get(), initial_draft);
  }

  EXPECT_CALL(*mock_autocomplete_controller_, Start(_)).Times(0);

  // While the popup is attached to its window, tabs from other profiles and
  // tabs that are not attached to any window are ignored.
  for (ScopedMockTab* tab : foreign_or_detached_tabs) {
    QueryAutocompleteForTab(tab->id(), u"modified query");
  }

  // When the popup has no window (`current_window == nullptr`), every tab is
  // ignored, including same-profile ones: the popup's null window must not
  // match a detached tab's null window.
  webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
  for (ScopedMockTab* tab : all_tabs) {
    QueryAutocompleteForTab(tab->id(), u"modified while detached");
  }

  for (ScopedMockTab* tab : all_tabs) {
    EXPECT_EQ(GetSavedDraftText(tab->contents.get()), initial_draft);
  }
  EXPECT_EQ(test_omnibox_view_->GetText(), u"foreground untouched");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       QueryAutocomplete_SameProfileDifferentWindowAndNullContentsIgnored) {
  test_omnibox_view_->SetWindowTextAndCaretPos(u"foreground untouched", 20,
                                               /*update_popup=*/false,
                                               /*notify_text_changed=*/false);

  testing::NiceMock<MockBrowserWindowInterface> other_window;
  ScopedMockTab other_window_tab(profile(), &other_window);
  OmniboxViewViews::SetUserTextForTab(other_window_tab.contents.get(),
                                      u"other window draft");
  ScopedMockTab null_contents_tab(profile(), browser_window_interface_.get(),
                                  ScopedMockTab::Parts::kNoContents);

  EXPECT_CALL(*mock_autocomplete_controller_, Start(_)).Times(0);
  QueryAutocompleteForTab(other_window_tab.id(), u"attempted overwrite");
  QueryAutocompleteForTab(null_contents_tab.id(), u"attempted overwrite");

  EXPECT_EQ(GetSavedDraftText(other_window_tab.contents.get()),
            u"other window draft");
  EXPECT_EQ(test_omnibox_view_->GetText(), u"foreground untouched");
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       OnFocusChanged_IgnoredWhenPopupStateNone) {
  ASSERT_EQ(omnibox_controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
  ASSERT_FALSE(omnibox_controller_->edit_model()->has_focus());

  // Background focus events when popup state is kNone should be ignored.
  handler_->OnFocusChanged(/*focused=*/true);
  EXPECT_FALSE(omnibox_controller_->edit_model()->has_focus());

  // When popup state is kFull, focus events should be accepted.
  omnibox_controller_->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kFull);
  handler_->OnFocusChanged(/*focused=*/true);
  EXPECT_TRUE(omnibox_controller_->edit_model()->has_focus());
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       AddTabContext_CurrentTabChipSetsInvocationSource) {
  SearchboxContextData searchbox_context_data(unowned_user_data_host_);
  TabUIHelper tab_ui_helper(mock_active_tab_);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  const int32_t tab_id = mock_active_tab_.GetHandle().raw_value();
  handler_->AddTabContext(
      tab_id, /*delay_upload=*/false,
      searchbox::mojom::TabAttachmentSource::kCurrentTabChip,
      future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  auto context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(context);
  EXPECT_EQ(context->invocation_source,
            lens::LensOverlayInvocationSource::kOmniboxPageAction);
  ASSERT_EQ(context->file_infos.size(), 1u);
  ASSERT_TRUE(context->file_infos[0]->is_tab_attachment());
  EXPECT_EQ(context->file_infos[0]->get_tab_attachment()->tab_id, tab_id);
  EXPECT_EQ(context->file_infos[0]->get_tab_attachment()->source,
            searchbox::mojom::TabAttachmentSource::kCurrentTabChip);
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       AddTabContext_ContextMenuDoesNotSetInvocationSource) {
  SearchboxContextData searchbox_context_data(unowned_user_data_host_);
  TabUIHelper tab_ui_helper(mock_active_tab_);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  const int32_t tab_id = mock_active_tab_.GetHandle().raw_value();
  handler_->AddTabContext(tab_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          future.GetCallback());

  ASSERT_TRUE(future.Get().has_value());
  auto context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(context);
  EXPECT_FALSE(context->invocation_source.has_value());
  ASSERT_EQ(context->file_infos.size(), 1u);
  ASSERT_TRUE(context->file_infos[0]->is_tab_attachment());
  EXPECT_EQ(context->file_infos[0]->get_tab_attachment()->tab_id, tab_id);
  EXPECT_EQ(context->file_infos[0]->get_tab_attachment()->source,
            searchbox::mojom::TabAttachmentSource::kContextMenu);
}

TEST_F(WebuiOmniboxHandlerTabScopingTest,
       AddTabContext_RejectsInvalidCrossProfileDetachedAndIncompleteTabs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  SearchboxContextData searchbox_context_data(unowned_user_data_host_);
  testing::StrictMock<MockActiveTaskContextProvider> mock_context_provider;
  ui::ScopedUnownedUserData<contextual_tasks::ActiveTaskContextProvider>
      context_provider_registration(unowned_user_data_host_,
                                    mock_context_provider);
  TabUIHelper active_tab_ui_helper(mock_active_tab_);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  TestingProfile other_profile;
  testing::NiceMock<MockBrowserWindowInterface> otr_window;
  testing::NiceMock<MockBrowserWindowInterface> other_profile_window;
  testing::NiceMock<MockBrowserWindowInterface> other_same_profile_window;
  BrowserWindowInterface* const own_window = browser_window_interface_.get();

  ScopedMockTab otr_tab(otr_profile, &otr_window);
  ScopedMockTab other_profile_tab(&other_profile, &other_profile_window);
  ScopedMockTab other_window_tab(profile(), &other_same_profile_window);
  ScopedMockTab detached_tab(profile(), /*window=*/nullptr);
  ScopedMockTab null_contents_tab(profile(), own_window,
                                  ScopedMockTab::Parts::kNoContents);
  ScopedMockTab missing_helper_tab(profile(), own_window,
                                   ScopedMockTab::Parts::kNoTabUiHelper);

  auto expect_rejected = [&](std::string_view label, int32_t candidate_tab_id) {
    SCOPED_TRACE(label);
    const std::vector<int32_t> selected_before = handler_->GetSelectedTabIds();
    base::test::TestFuture<base::expected<
        base::UnguessableToken, contextual_search::ContextUploadErrorType>>
        future;
    handler_->AddTabContext(candidate_tab_id, /*delay_upload=*/false,
                            searchbox::mojom::TabAttachmentSource::kContextMenu,
                            future.GetCallback());
    auto result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(
        result.error(),
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
    EXPECT_FALSE(searchbox_context_data.TakePendingContext());
    EXPECT_EQ(handler_->GetSelectedTabIds(), selected_before);
  };

  expect_rejected("unallocated", 999999);
  expect_rejected("otr", otr_tab.id());
  expect_rejected("other_profile", other_profile_tab.id());
  expect_rejected("other_window", other_window_tab.id());
  expect_rejected("detached_same_profile", detached_tab.id());
  expect_rejected("null_contents", null_contents_tab.id());
  expect_rejected("missing_tab_ui_helper", missing_helper_tab.id());

  // Positive control: while attached, the same-window valid tab succeeds and
  // registers exactly one local tab underline.
  const int32_t valid_id = mock_active_tab_.GetHandle().raw_value();
  EXPECT_CALL(
      mock_context_provider,
      AddLocalTabUnderline(tabs::TabHandle(valid_id), web_contents_.get()))
      .Times(1);
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      ok_future;
  handler_->AddTabContext(valid_id, /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kContextMenu,
                          ok_future.GetCallback());
  ASSERT_TRUE(ok_future.Get().has_value());
  testing::Mock::VerifyAndClearExpectations(&mock_context_provider);
  auto context = searchbox_context_data.TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);
  EXPECT_THAT(handler_->GetSelectedTabIds(), testing::ElementsAre(valid_id));

  // Reject both an attached same-profile tab and a detached same-profile tab
  // when the popup has no window (`current_window == nullptr`), preserving
  // existing selected tabs and avoiding a `nullptr == nullptr` match.
  webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
  expect_rejected("detached_popup_valid_tab", valid_id);
  expect_rejected("detached_popup_and_detached_tab", detached_tab.id());
  EXPECT_THAT(handler_->GetSelectedTabIds(), testing::ElementsAre(valid_id));

  // Reattach the window so destroying the handler cleans up the window's local
  // tab underline.
  webui::SetBrowserWindowInterface(web_contents_.get(),
                                   browser_window_interface_.get());
  EXPECT_CALL(
      mock_context_provider,
      RemoveLocalTabUnderline(tabs::TabHandle(valid_id), web_contents_.get()))
      .Times(1);
  mock_autocomplete_controller_ = nullptr;
  handler_.reset();
  testing::Mock::VerifyAndClearExpectations(&mock_context_provider);
}

#endif

namespace {
class DeletingWebContentsDelegate : public content::WebContentsDelegate {
 public:
  DeletingWebContentsDelegate() = default;
  ~DeletingWebContentsDelegate() override = default;

  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)> callback) override {
    if (on_open_url_callback_) {
      std::move(on_open_url_callback_).Run();
    }
    return nullptr;
  }

  void set_on_open_url_callback(base::OnceClosure callback) {
    on_open_url_callback_ = std::move(callback);
  }

 private:
  base::OnceClosure on_open_url_callback_;
};

// A concrete implementation of SearchboxOmniboxClient for testing.
// SearchboxOmniboxClient is abstract because it does not implement
// GetPageClassification().
class TestSearchboxOmniboxClient : public SearchboxOmniboxClient {
 public:
  using SearchboxOmniboxClient::SearchboxOmniboxClient;
  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override {
    return metrics::OmniboxEventProto::NTP_REALBOX;
  }
};

// Runs `on_open_url` on the single expected `OpenURLFromTab()` call and
// verifies no legacy `navigation_handle_callback` is attached.
class OpenURLFromTabCallbackDelegate : public content::WebContentsDelegate {
 public:
  explicit OpenURLFromTabCallbackDelegate(
      base::OnceCallback<void(const content::OpenURLParams&)> on_open_url)
      : on_open_url_(std::move(on_open_url)) {}

  ~OpenURLFromTabCallbackDelegate() override {
    // Fails if `OpenURLFromTab()` was never called.
    EXPECT_TRUE(on_open_url_.is_null());
  }

  bool was_called() const { return on_open_url_.is_null(); }

  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    EXPECT_TRUE(navigation_handle_callback.is_null());
    std::move(on_open_url_).Run(params);
    return nullptr;
  }

 private:
  base::OnceCallback<void(const content::OpenURLParams&)> on_open_url_;
};

class TaggedSearchboxOmniboxClient : public TestSearchboxOmniboxClient {
 public:
  using TestSearchboxOmniboxClient::TestSearchboxOmniboxClient;

 protected:
  std::optional<page_load_metrics::NavigationInitiator> GetNavigationInitiator()
      const override {
    return chrome_navigation_initiator::kNewTabPageRealbox;
  }
};
}  // namespace

// Tests the navigation logic within SearchboxOmniboxClient. Navigating the tab
// that hosts a WebUI searchbox can destroy the searchbox's client before
// `WebContents::OpenURL()` returns, e.g. when the tab's renderer has crashed.
// `DeletingWebContentsDelegate` stands in for that: it destroys the client as
// soon as the navigation reaches the delegate, so the client must have returned
// by then.
class SearchboxOmniboxClientNavigationTest : public SearchboxHandlerTest {
 public:
  SearchboxOmniboxClientNavigationTest() = default;
  ~SearchboxOmniboxClientNavigationTest() override = default;

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> web_contents_;
  DeletingWebContentsDelegate delegate_;
  std::unique_ptr<TestSearchboxOmniboxClient> client_;

  void SetUp() override {
    SearchboxHandlerTest::SetUp();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    web_contents_->SetDelegate(&delegate_);
    client_ = std::make_unique<TestSearchboxOmniboxClient>(profile(),
                                                           web_contents_.get());
    delegate_.set_on_open_url_callback(
        base::BindLambdaForTesting([&]() { client_.reset(); }));
  }
};

TEST_F(SearchboxOmniboxClientNavigationTest,
       OnAutocompleteAccept_HandleSynchronousClientDestruction) {
  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.destination_url = GURL("https://google.com");

  client_->OnAutocompleteAccept(
      match.destination_url, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_TYPED,
      match.type, base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false,
      /*text=*/u"google", match, /*alternative_nav_match=*/AutocompleteMatch());
  // The navigation has not started, so the client is still there.
  EXPECT_TRUE(client_);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !client_; }));
}

TEST_F(SearchboxOmniboxClientNavigationTest,
       OpenUrl_HandleSynchronousClientDestruction) {
  client_->OpenUrl(GURL("https://google.com"),
                   ui::mojom::WindowOpenDisposition::kCurrentTab);
  // The navigation has not started, so the client is still there.
  EXPECT_TRUE(client_);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !client_; }));
}

// Verifies `OnAutocompleteAccept()` leaves `navigation_ui_data` null when the
// client returns no `NavigationInitiator`.
TEST_F(SearchboxOmniboxClientNavigationTest,
       OnAutocompleteAcceptWithoutInitiatorLeavesNavigationUIDataNull) {
  OpenURLFromTabCallbackDelegate delegate(
      base::BindLambdaForTesting([](const content::OpenURLParams& params) {
        EXPECT_FALSE(params.navigation_ui_data);
      }));
  web_contents_->SetDelegate(&delegate);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.destination_url = GURL("https://www.google.com/search?q=test");

  TestSearchboxOmniboxClient client(profile(), web_contents_.get());
  client.OnAutocompleteAccept(
      match.destination_url, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED, match.type, base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false,
      /*text=*/u"test", match, /*alternative_nav_match=*/AutocompleteMatch());
  EXPECT_TRUE(base::test::RunUntil([&]() { return delegate.was_called(); }));
  web_contents_->SetDelegate(nullptr);
}

// Verifies `OnAutocompleteAccept()` attaches the client's
// `NavigationInitiator` upfront.
TEST_F(SearchboxOmniboxClientNavigationTest,
       OnAutocompleteAcceptAttachesNavigationUIDataWithInitiator) {
  OpenURLFromTabCallbackDelegate delegate(
      base::BindLambdaForTesting([](const content::OpenURLParams& params) {
        const auto* chrome_ui_data = static_cast<const ChromeNavigationUIData*>(
            params.navigation_ui_data.get());
        ASSERT_TRUE(chrome_ui_data);
        EXPECT_EQ(chrome_navigation_initiator::kNewTabPageRealbox,
                  chrome_ui_data->navigation_initiator());
      }));
  web_contents_->SetDelegate(&delegate);

  AutocompleteMatch match;
  match.type = omnibox::AutocompleteMatchType::kSearchWhatYouTyped;
  match.destination_url = GURL("https://www.google.com/search?q=test");

  TaggedSearchboxOmniboxClient client(profile(), web_contents_.get());
  client.OnAutocompleteAccept(
      match.destination_url, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED, match.type, base::TimeTicks::Now(),
      /*destination_url_entered_without_scheme=*/false,
      /*destination_url_entered_with_http_scheme=*/false,
      /*text=*/u"test", match, /*alternative_nav_match=*/AutocompleteMatch());
  EXPECT_TRUE(base::test::RunUntil([&]() { return delegate.was_called(); }));
  web_contents_->SetDelegate(nullptr);
}

// Verifies `OpenUrl()` attaches the client's `NavigationInitiator` upfront.
TEST_F(SearchboxOmniboxClientNavigationTest,
       OpenUrlAttachesNavigationUIDataWithInitiator) {
  OpenURLFromTabCallbackDelegate delegate(
      base::BindLambdaForTesting([](const content::OpenURLParams& params) {
        const auto* chrome_ui_data = static_cast<const ChromeNavigationUIData*>(
            params.navigation_ui_data.get());
        ASSERT_TRUE(chrome_ui_data);
        EXPECT_EQ(chrome_navigation_initiator::kNewTabPageRealbox,
                  chrome_ui_data->navigation_initiator());
      }));
  web_contents_->SetDelegate(&delegate);

  TaggedSearchboxOmniboxClient client(profile(), web_contents_.get());
  client.OpenUrl(GURL("https://www.google.com/search?q=test"),
                 ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_TRUE(base::test::RunUntil([&]() { return delegate.was_called(); }));
  web_contents_->SetDelegate(nullptr);
}

// OmniboxComposeboxHandler is dedicated to the desktop Omnibox Popup and out of
// scope for Android WebUI NTP.
#if !BUILDFLAG(IS_ANDROID)

class MockContextualTasksUiService
    : public contextual_tasks::ContextualTasksUiService {
 public:
  explicit MockContextualTasksUiService(
      Profile* profile,
      std::unique_ptr<contextual_tasks::ContextualTasksEligibilityManager>
          eligibility_manager = nullptr)
      : ContextualTasksUiService(
            profile,
            /*delegate=*/nullptr,
            /*contextual_tasks_service=*/nullptr,
            /*identity_manager=*/nullptr,
            /*aim_eligibility_service=*/nullptr,
            eligibility_manager
                ? std::move(eligibility_manager)
                : std::make_unique<
                      contextual_tasks::ContextualTasksEligibilityManager>(
                      profile ? profile->GetPrefs() : nullptr,
                      /*identity_manager=*/nullptr,
                      /*aim_eligibility_service=*/nullptr),
            /*cookie_synchronizer=*/nullptr) {}
  ~MockContextualTasksUiService() override = default;

  MOCK_METHOD(void,
              StartTaskUiInSidePanelImpl,
              (BrowserWindowInterface * browser_window_interface,
               tabs::TabInterface* tab_interface,
               const GURL& url,
               std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                   session_handle,
               contextual_tasks::StartTaskUiOptions options),
              (override));
};

class MockLensSearchController : public LensSearchController {
 public:
  explicit MockLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~MockLensSearchController() override = default;

  MOCK_METHOD(void,
              IssueContextualSearchRequest,
              (lens::LensOverlayInvocationSource invocation_source,
               const GURL& destination_url,
               omnibox::AutocompleteMatchType match_type,
               bool is_zero_prefix_suggestion,
               bool grant_session_permission),
              (override));
};

class TestLensOverlayEntryPointController
    : public lens::LensOverlayEntryPointController {
 public:
  explicit TestLensOverlayEntryPointController(
      BrowserWindowInterface* browser_window_interface)
      : LensOverlayEntryPointController(browser_window_interface) {}
  ~TestLensOverlayEntryPointController() override = default;

  bool IsEnabled() const override { return is_enabled_; }
  void set_is_enabled(bool is_enabled) { is_enabled_ = is_enabled; }

 private:
  bool is_enabled_ = true;
};

class OmniboxComposeboxHandlerTest : public SearchboxHandlerTest {
 public:
  OmniboxComposeboxHandlerTest() = default;
  ~OmniboxComposeboxHandlerTest() override = default;

  void OpenUrl(GURL url, ui::mojom::WindowOpenDisposition disposition) {
    handler_->ProcessContextAndOpenUrl(url, disposition);
  }

  void SetUp() override {
    SearchboxHandlerTest::SetUp();

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

    SetupMockBrowserWindowInterface(
        browser_window_interface_, profile(), browser_window_features_,
        unowned_user_data_host_, &mock_tab_, web_contents_.get());

    tab_list_ = std::make_unique<testing::NiceMock<MockTabListInterface>>();
    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            unowned_user_data_host_, *tab_list_);

    SetupMockTabListInterface(*tab_list_, &mock_tab_);
    SetupMockTabInterface(mock_tab_, web_contents_.get(), profile(),
                          &browser_window_interface_,
                          &mock_tab_user_data_host_);
    lens_search_controller_ =
        std::make_unique<testing::NiceMock<MockLensSearchController>>(
            &mock_tab_);

    auto mock_context_controller = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchContextController>>();
    auto* service = ContextualSearchServiceFactory::GetForProfile(profile());
    session_handle_ = service->CreateSessionForTesting(
        std::move(mock_context_controller), /*metrics_recorder=*/nullptr);
    auto client = std::make_unique<TestOmniboxClient>();
    omnibox_controller_ =
        std::make_unique<OmniboxController>(std::move(client), std::nullopt);
    test_omnibox_view_ =
        std::make_unique<TestOmniboxView>(omnibox_controller_.get());

    OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents_.get());
    OmniboxPopupWebContentsHelper::FromWebContents(web_contents_.get())
        ->set_omnibox_controller(omnibox_controller_.get());

    handler_ = std::make_unique<OmniboxComposeboxHandler>(
        mojo::PendingReceiver<composebox::mojom::PageHandler>(),
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        searchbox_page_.BindAndGetRemote(), profile(), web_contents_.get(),
        base::BindLambdaForTesting(
            [this]() -> contextual_search::ContextualSearchSessionHandle* {
              return session_handle_.get();
            }),
        base::BindLambdaForTesting([]() {}));

    handler_->set_delegate(&mock_delegate_);
  }

  void TearDown() override {
    handler_.reset();
    if (web_contents_) {
      if (auto* helper = OmniboxPopupWebContentsHelper::FromWebContents(
              web_contents_.get())) {
        helper->set_omnibox_controller(nullptr);
      }
    }
    test_omnibox_view_.reset();
    omnibox_controller_.reset();
    session_handle_.reset();
    lens_search_controller_.reset();
    tab_list_registration_.reset();
    tab_list_.reset();
    web_contents_.reset();
    SearchboxHandlerTest::TearDown();
  }

 protected:
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  BrowserWindowFeatures browser_window_features_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  ui::UnownedUserDataHost mock_tab_user_data_host_;
  std::unique_ptr<testing::NiceMock<MockTabListInterface>> tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<testing::NiceMock<MockLensSearchController>>
      lens_search_controller_;
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> web_contents_;
  testing::NiceMock<MockSearchboxPage> searchbox_page_;
  testing::NiceMock<MockSearchboxHandlerDelegate> mock_delegate_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      session_handle_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<TestOmniboxView> test_omnibox_view_;
  std::unique_ptr<OmniboxComposeboxHandler> handler_;

  std::unique_ptr<OmniboxComposeboxHandler> CreateHandler(
      MockSearchboxPage& page) {
    return std::make_unique<OmniboxComposeboxHandler>(
        mojo::PendingReceiver<composebox::mojom::PageHandler>(),
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page.BindAndGetRemote(), profile(), web_contents_.get(),
        base::BindLambdaForTesting(
            [this]() -> contextual_search::ContextualSearchSessionHandle* {
              return session_handle_.get();
            }),
        base::BindLambdaForTesting([]() {}));
  }
};

TEST_F(OmniboxComposeboxHandlerTest, OpenUrl_StopsAutocomplete) {
  auto mock_autocomplete_controller =
      std::make_unique<testing::NiceMock<MockAutocompleteController>>(
          std::make_unique<MockAutocompleteProviderClient>(), 0);
  omnibox_controller_->SetAutocompleteControllerForTesting(
      std::move(mock_autocomplete_controller));

  EXPECT_CALL(mock_delegate_, GetOmniboxController())
      .WillRepeatedly(testing::Return(omnibox_controller_.get()));

  OpenUrl(GURL("https://example.com"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);

  EXPECT_TRUE(omnibox_controller_->autocomplete_controller()->done());
}

TEST_F(OmniboxComposeboxHandlerTest, ContentSharingPolicy) {
  handler_.reset();
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  testing::NiceMock<MockSearchboxPage> local_searchbox_page;

  EXPECT_CALL(local_searchbox_page, UpdateContentSharingPolicy(true)).Times(1);

  auto local_handler = CreateHandler(local_searchbox_page);

  task_environment_.RunUntilIdle();

  // Now change pref to false.
  EXPECT_CALL(local_searchbox_page, UpdateContentSharingPolicy(false)).Times(1);
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  task_environment_.RunUntilIdle();

  // Change pref back to true.
  EXPECT_CALL(local_searchbox_page, UpdateContentSharingPolicy(true)).Times(1);
  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  task_environment_.RunUntilIdle();
}

TEST_F(OmniboxComposeboxHandlerTest, OpenLensSearch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kWebUIOmniboxAskGAboutThisPage,
      {{"Omnibox_AskGLensChipRoute", "true"}});

  auto client = std::make_unique<MockAutocompleteProviderClient>();
  auto* client_ptr = client.get();
  EXPECT_CALL(*client_ptr,
              OpenLensOverlay(
                  true, lens::LensOverlayInvocationSource::kOmniboxPopupButton))
      .Times(1);

  auto autocomplete_controller = std::make_unique<AutocompleteController>(
      std::move(client), AutocompleteControllerConfig{});
  omnibox_controller_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  omnibox_controller_->edit_model()->SetUserText(u"query in progress");
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());

  handler_->OpenLensSearch();

  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());
}

TEST_F(OmniboxComposeboxHandlerTest, LensSearchEligibility) {
  handler_.reset();

  auto client = std::make_unique<MockAutocompleteProviderClient>();
  auto* client_ptr = client.get();
  EXPECT_CALL(*client_ptr, IsLensEnabled())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_ptr, AreLensEntrypointsVisible())
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*client_ptr, GetPrefs())
      .WillRepeatedly(testing::Return(profile()->GetPrefs()));

  auto autocomplete_controller = std::make_unique<AutocompleteController>(
      std::move(client), AutocompleteControllerConfig{});
  omnibox_controller_->SetAutocompleteControllerForTesting(
      std::move(autocomplete_controller));

  omnibox_controller_->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kAim);

  auto run_test_case =
      [&](const GURL& url,
          metrics::OmniboxEventProto::PageClassification classification,
          bool expected_eligible) {
        testing::NiceMock<MockSearchboxPage> local_searchbox_page;

        auto* test_client =
            static_cast<TestOmniboxClient*>(omnibox_controller_->client());
        test_client->SetURL(url);
        test_client->location_bar_model()->set_page_classification(
            classification);

        EXPECT_CALL(local_searchbox_page,
                    UpdateLensSearchEligibility(expected_eligible))
            .Times(1);

        auto local_handler = CreateHandler(local_searchbox_page);

        task_environment_.RunUntilIdle();
      };

  run_test_case(GURL("https://foo.com"), metrics::OmniboxEventProto::OTHER,
                true);
  run_test_case(GURL("chrome://newtab"), metrics::OmniboxEventProto::NTP,
                false);
  run_test_case(GURL("chrome://settings"), metrics::OmniboxEventProto::OTHER,
                false);
}
TEST_F(OmniboxComposeboxHandlerTest,
       ProcessContextAndOpenUrl_SingleActiveTabHandoffToSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    Profile::FromBrowserContext(context));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());

  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = active_tab_token;
  file_info.tab_session_id = active_tab_id;

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&file_info));

  session_handle_->SetSubmittedContextTokens({active_tab_token});
  EXPECT_EQ(session_handle_->GetSubmittedContextTokens().size(), 1u);
  EXPECT_TRUE(session_handle_->IsTabInContext(active_tab_id));

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      passed_session_handle;
  EXPECT_CALL(*mock_ui_service,
              StartTaskUiInSidePanelImpl(&browser_window_interface_, &mock_tab_,
                                         testing::_, testing::_, testing::_))
      .WillOnce(
          [&](BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            passed_session_handle = std::move(handle);
          });

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);

  ASSERT_TRUE(passed_session_handle);
  EXPECT_THAT(passed_session_handle->GetSubmittedContextTokens(),
              testing::ElementsAre(active_tab_token));
  EXPECT_TRUE(session_handle_->GetSubmittedContextTokens().empty());
}

// Same setup as `ProcessContextAndOpenUrl_SingleActiveTabHandoffToSidePanel`,
// where the URL opens in the side panel; with dynamic AIM fulfillment, a
// Search results page URL (no `udm=50` or `nem`) doesn't.
TEST_F(OmniboxComposeboxHandlerTest,
       ProcessContextAndOpenUrl_SrpUrlDoesNotOpenInSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);
  handler_->EnableDynamicAimFulfillment();

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    Profile::FromBrowserContext(context));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = active_tab_token;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());
  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&file_info));
  session_handle_->SetSubmittedContextTokens({active_tab_token});

  EXPECT_CALL(*mock_ui_service, StartTaskUiInSidePanelImpl).Times(0);

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_TRUE(session_handle_->GetSubmittedContextTokens().empty());
}

TEST_F(OmniboxComposeboxHandlerTest,
       ProcessContextAndOpenUrl_OmniboxPageActionSetsEntryPoint206) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    Profile::FromBrowserContext(context));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());

  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = active_tab_token;
  file_info.tab_session_id = active_tab_id;

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&file_info));

  session_handle_->SetSubmittedContextTokens({active_tab_token});
  session_handle_->set_invocation_source(
      lens::LensOverlayInvocationSource::kOmniboxPageAction);

  omnibox::ChromeAimEntryPoint passed_entry_point =
      omnibox::UNKNOWN_AIM_ENTRY_POINT;
  EXPECT_CALL(*mock_ui_service,
              StartTaskUiInSidePanelImpl(&browser_window_interface_, &mock_tab_,
                                         testing::_, testing::_, testing::_))
      .WillOnce(
          [&](BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>,
              contextual_tasks::StartTaskUiOptions options) {
            passed_entry_point = options.entry_point;
          });

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);

  EXPECT_EQ(
      omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH,
      passed_entry_point);
}

TEST_F(OmniboxComposeboxHandlerTest,
       ProcessContextAndOpenUrl_MultiTabWithActiveTabOpensSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    Profile::FromBrowserContext(context));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());

  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  base::UnguessableToken second_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info_1;
  file_info_1.file_token = active_tab_token;
  file_info_1.tab_session_id = active_tab_id;

  contextual_search::FileInfo file_info_2;
  file_info_2.file_token = second_tab_token;
  file_info_2.tab_session_id = SessionID::FromSerializedValue(999);

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&file_info_1));
  EXPECT_CALL(*mock_controller, GetFileInfo(second_tab_token))
      .WillRepeatedly(testing::Return(&file_info_2));

  session_handle_->SetSubmittedContextTokens(
      {active_tab_token, second_tab_token});
  EXPECT_EQ(session_handle_->GetSubmittedContextTokens().size(), 2u);
  EXPECT_TRUE(session_handle_->IsTabInContext(active_tab_id));

  // Submitting the active tab alongside another tab must still hand off to the
  // Contextual Tasks side panel, with every submitted tab preserved.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      passed_session_handle;
  EXPECT_CALL(*mock_ui_service,
              StartTaskUiInSidePanelImpl(&browser_window_interface_, &mock_tab_,
                                         testing::_, testing::_, testing::_))
      .WillOnce(
          [&](BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            passed_session_handle = std::move(handle);
          });

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);

  ASSERT_TRUE(passed_session_handle);
  EXPECT_THAT(
      passed_session_handle->GetSubmittedContextTokens(),
      testing::UnorderedElementsAre(active_tab_token, second_tab_token));
  EXPECT_TRUE(session_handle_->GetSubmittedContextTokens().empty());
}

TEST_F(
    OmniboxComposeboxHandlerTest,
    ProcessContextAndOpenUrl_MultiTabWithoutActiveTabDoesNotBypassToSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    Profile::FromBrowserContext(context));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  base::UnguessableToken first_tab_token = base::UnguessableToken::Create();
  base::UnguessableToken second_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info_1;
  file_info_1.file_token = first_tab_token;
  file_info_1.tab_session_id = SessionID::FromSerializedValue(998);

  contextual_search::FileInfo file_info_2;
  file_info_2.file_token = second_tab_token;
  file_info_2.tab_session_id = SessionID::FromSerializedValue(999);

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(first_tab_token))
      .WillRepeatedly(testing::Return(&file_info_1));
  EXPECT_CALL(*mock_controller, GetFileInfo(second_tab_token))
      .WillRepeatedly(testing::Return(&file_info_2));

  session_handle_->SetSubmittedContextTokens(
      {first_tab_token, second_tab_token});
  EXPECT_EQ(session_handle_->GetSubmittedContextTokens().size(), 2u);

  // The active tab is not part of the submitted context, so
  // StartContextualAimQueryInSidePanel returns false and
  // ProcessContextAndOpenUrl must NOT call StartTaskUiInSidePanelImpl directly.
  EXPECT_CALL(*mock_ui_service,
              StartTaskUiInSidePanelImpl(testing::_, testing::_, testing::_,
                                         testing::_, testing::_))
      .Times(0);

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);
}

TEST_F(OmniboxComposeboxHandlerTest,
       StartContextualAimQueryInSidePanel_SignedOutUnificationOpensSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  testing::NiceMock<MockAimEligibilityService> mock_aim_eligibility_service(
      *profile()->GetPrefs(), nullptr, nullptr, nullptr);
  ON_CALL(mock_aim_eligibility_service, IsAimEligible())
      .WillByDefault(testing::Return(true));

  auto* mock_ui_service = static_cast<MockContextualTasksUiService*>(
      contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindLambdaForTesting([&](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
                auto* prof = Profile::FromBrowserContext(context);
                auto eligibility_manager = std::make_unique<
                    contextual_tasks::ContextualTasksEligibilityManager>(
                    prof->GetPrefs(), /*identity_manager=*/nullptr,
                    &mock_aim_eligibility_service);
                return std::make_unique<
                    testing::NiceMock<MockContextualTasksUiService>>(
                    prof, std::move(eligibility_manager));
              })));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());

  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = active_tab_token;
  file_info.tab_session_id = active_tab_id;

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&file_info));

  session_handle_->SetSubmittedContextTokens({active_tab_token});

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      passed_session_handle;
  EXPECT_CALL(*mock_ui_service,
              StartTaskUiInSidePanelImpl(&browser_window_interface_, &mock_tab_,
                                         testing::_, testing::_, testing::_))
      .WillOnce(
          [&](BrowserWindowInterface*, tabs::TabInterface*, const GURL&,
              std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
                  handle,
              contextual_tasks::StartTaskUiOptions options) {
            passed_session_handle = std::move(handle);
          });

  OpenUrl(GURL("https://www.google.com/search?q=test"),
          ui::mojom::WindowOpenDisposition::kCurrentTab);

  ASSERT_TRUE(passed_session_handle);
  EXPECT_THAT(passed_session_handle->GetSubmittedContextTokens(),
              testing::ElementsAre(active_tab_token));

  contextual_tasks::ContextualTasksUiServiceFactory::GetInstance()
      ->SetTestingFactory(profile(), {});
}

TEST_F(
    OmniboxComposeboxHandlerTest,
    StartContextualAimQueryInSidePanel_ReturnsFalseForInvalidOrIneligibleInputs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  // 1. Null session handle returns false.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle> null_handle;
  EXPECT_FALSE(lens_search_controller_->StartContextualAimQueryInSidePanel(
      GURL("https://www.google.com/search?q=test"), null_handle,
      omnibox::UNKNOWN_AIM_ENTRY_POINT));

  // 2. No tabs attached returns false and leaves session_handle_ intact.
  session_handle_->SetSubmittedContextTokens({});
  EXPECT_FALSE(lens_search_controller_->StartContextualAimQueryInSidePanel(
      GURL("https://www.google.com/search?q=test"), session_handle_,
      omnibox::UNKNOWN_AIM_ENTRY_POINT));
  EXPECT_TRUE(session_handle_);

  // 3. Single non-active tab attached returns false and leaves session_handle_
  // intact.
  base::UnguessableToken other_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = other_tab_token;
  file_info.tab_session_id = SessionID::FromSerializedValue(999);

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(other_tab_token))
      .WillRepeatedly(testing::Return(&file_info));
  session_handle_->SetSubmittedContextTokens({other_tab_token});

  EXPECT_FALSE(lens_search_controller_->StartContextualAimQueryInSidePanel(
      GURL("https://www.google.com/search?q=test"), session_handle_,
      omnibox::UNKNOWN_AIM_ENTRY_POINT));
  EXPECT_TRUE(session_handle_);
}

TEST_F(
    OmniboxComposeboxHandlerTest,
    StartContextualAimQueryInSidePanel_FallbackToIssueContextualSearchRequest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {omnibox::kContextManagementInComposebox},
      /*disabled_features=*/{
          contextual_tasks::kContextualTasks,
          contextual_tasks::kContextualTasksSidePanel,
          contextual_tasks::kContextualTasksRearchitecture,
          contextual_tasks::kContextualTasksSidePanelRearchitecture,
          contextual_tasks::kContextualTasksForceEntryPointEligibility});

  TestLensOverlayEntryPointController entry_point_controller(
      &browser_window_interface_);

  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        auto* prof = Profile::FromBrowserContext(context);
        auto service =
            std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                *prof->GetPrefs(), nullptr, nullptr, nullptr);
        ON_CALL(*service, IsAimEligible()).WillByDefault(testing::Return(true));
        ON_CALL(*service, IsCsbEligible()).WillByDefault(testing::Return(true));
        return service;
      }));

  sessions::SessionTabHelper::CreateForWebContents(
      web_contents_.get(), base::BindRepeating([](content::WebContents*) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents_.get());

  base::UnguessableToken active_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo active_file_info;
  active_file_info.file_token = active_tab_token;
  active_file_info.tab_session_id = active_tab_id;

  base::UnguessableToken second_tab_token = base::UnguessableToken::Create();
  contextual_search::FileInfo second_file_info;
  second_file_info.file_token = second_tab_token;
  second_file_info.tab_session_id =
      SessionID::FromSerializedValue(active_tab_id.id() + 1);

  auto* mock_controller =
      static_cast<contextual_search::MockContextualSearchContextController*>(
          session_handle_->GetController());
  EXPECT_CALL(*mock_controller, GetFileInfo(active_tab_token))
      .WillRepeatedly(testing::Return(&active_file_info));
  EXPECT_CALL(*mock_controller, GetFileInfo(second_tab_token))
      .WillRepeatedly(testing::Return(&second_file_info));

  // Multiple tokens are not supported by the legacy Lens side panel fallback.
  session_handle_->SetSubmittedContextTokens(
      {active_tab_token, second_tab_token});
  EXPECT_CALL(*lens_search_controller_,
              IssueContextualSearchRequest(testing::_, testing::_, testing::_,
                                           testing::_, testing::_))
      .Times(0);
  EXPECT_FALSE(lens_search_controller_->StartContextualAimQueryInSidePanel(
      GURL("https://www.google.com/search?q=test"), session_handle_,
      omnibox::UNKNOWN_AIM_ENTRY_POINT));
  EXPECT_TRUE(session_handle_);

  // A single active-tab token falls back to IssueContextualSearchRequest and
  // resets session_handle_.
  session_handle_->SetSubmittedContextTokens({active_tab_token});
  GURL target_url("https://www.google.com/search?q=test");
  EXPECT_CALL(
      *lens_search_controller_,
      IssueContextualSearchRequest(
          lens::LensOverlayInvocationSource::kOmniboxContextualQuery,
          target_url, omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
          /*is_zero_prefix_suggestion=*/false,
          /*grant_session_permission=*/false))
      .Times(1);
  EXPECT_TRUE(lens_search_controller_->StartContextualAimQueryInSidePanel(
      target_url, session_handle_, omnibox::UNKNOWN_AIM_ENTRY_POINT));
  EXPECT_FALSE(session_handle_);

  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(profile(), {});
}
#endif
