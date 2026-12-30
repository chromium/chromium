// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_generator.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind_internal.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_metrics.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_mojo_test_utils.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/fake_tab_id_generator.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/ntp_prefetch_action_chips_coordinator.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/remote_suggestions_service_simple.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/in_memory_url_index.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search/ntp_features.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/suggest_inventory.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {
using ::action_chips::ActionChipsRequestStatus;
using ::action_chips::RemoteSuggestionsServiceSimple;
using ::action_chips::mojom::ActionChip;
using ::action_chips::mojom::ActionChipPtr;
using ::action_chips::mojom::CreateFormattedString;
using ::action_chips::mojom::CreateSuggestTemplateInfo;
using ::action_chips::mojom::TabInfo;
using ::action_chips::mojom::TabInfoPtr;
using ::suggest_template_info::mojom::IconType;
using ::suggest_template_info::mojom::SuggestTemplateInfoPtr;
using ::sync_preferences::TestingPrefServiceSyncable;
using ::tabs::TabInterface;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Matcher;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::TypedEq;
using ::testing::WithArg;

using enum omnibox::ToolMode;

struct CreateSuggestionOptions {
  std::optional<omnibox::GroupId> group_id;
  int32_t icon_type = omnibox::SuggestTemplateInfo::ICON_TYPE_UNSPECIFIED;
  std::vector<int> subtypes;
  std::string match_contents;
  std::string annotation;
  std::string primary_a11y_text;
  std::string secondary_a11y_text;
  std::u16string suggestion;
  omnibox::SuggestType suggest_type = omnibox::SuggestType::TYPE_FUSEBOX_ACTION;
  omnibox::ToolMode preselected_tool = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  omnibox::SuggestInventory preferred_inventory =
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT;
  omnibox::SuggestTemplateInfo_FuseboxAction_QueryActionOverride
      query_action_override =
          omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_DEFAULT;
  omnibox::SuggestTemplateInfo_FuseboxAction_SearchboxOverride
      searchbox_override = omnibox::SuggestTemplateInfo_FuseboxAction::
          SEARCHBOX_OVERRIDE_UNSPECIFIED;
};

SearchSuggestionParser::SuggestResult CreateSuggestion(
    const CreateSuggestionOptions& options) {
  SearchSuggestionParser::SuggestResult result(
      options.suggestion, omnibox::AutocompleteMatchType::kSearchSuggest,
      options.suggest_type, options.subtypes,
      base::UTF8ToUTF16(options.match_contents),
      /*match_contents_prefix=*/u"", base::UTF8ToUTF16(options.annotation),
      /*deletion_url=*/"",
      /*from_keyword=*/false, omnibox::NavigationalIntent::NAV_INTENT_NONE,
      /*relevance=*/100, /*relevance_from_server=*/true,
      /*should_prefetch=*/false,
      /*should_prerender=*/false, /*input_text=*/u"");
  if (options.group_id.has_value()) {
    result.set_suggestion_group_id(options.group_id.value());

    omnibox::SuggestTemplateInfo suggest_template_info;
    suggest_template_info.set_type_icon(
        static_cast<omnibox::SuggestTemplateInfo::IconType>(options.icon_type));
    *suggest_template_info.mutable_primary_text()->mutable_text() =
        options.match_contents;
    if (!options.primary_a11y_text.empty()) {
      *suggest_template_info.mutable_primary_text()->mutable_a11y_text() =
          options.primary_a11y_text;
    }
    *suggest_template_info.mutable_secondary_text()->mutable_text() =
        options.annotation;
    if (!options.secondary_a11y_text.empty()) {
      *suggest_template_info.mutable_secondary_text()->mutable_a11y_text() =
          options.secondary_a11y_text;
    }
    if (options.preselected_tool != omnibox::ToolMode::TOOL_MODE_UNSPECIFIED) {
      suggest_template_info.mutable_fusebox_action()->set_preselected_tool(
          options.preselected_tool);
    }
    if (options.preferred_inventory !=
        omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT) {
      suggest_template_info.mutable_fusebox_action()->set_preferred_inventory(
          options.preferred_inventory);
    }
    if (options.query_action_override !=
        omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_DEFAULT) {
      suggest_template_info.mutable_fusebox_action()->set_query_action_override(
          options.query_action_override);
    }
    if (options.searchbox_override !=
        omnibox::SuggestTemplateInfo_FuseboxAction::
            SEARCHBOX_OVERRIDE_UNSPECIFIED) {
      suggest_template_info.mutable_fusebox_action()->set_searchbox_override(
          options.searchbox_override);
    }
    result.SetSuggestTemplateInfo(std::move(suggest_template_info));
  }
  return result;
}

ActionChipPtr CreateActionChip(
    const std::string& suggestion,
    SuggestTemplateInfoPtr suggest_template_info,
    fusebox_action::mojom::FuseboxActionPtr fusebox_action,
    TabInfoPtr tab) {
  auto chip = ActionChip::New();
  chip->suggestion = suggestion;
  chip->suggest_template_info = std::move(suggest_template_info);
  chip->suggest_template_info->fusebox_action = std::move(fusebox_action);
  chip->tab = std::move(tab);
  return chip;
}

class MockRemoteSuggestionsServiceSimple
    : public RemoteSuggestionsServiceSimple {
 public:
  MockRemoteSuggestionsServiceSimple() = default;
  ~MockRemoteSuggestionsServiceSimple() override = default;

  MOCK_METHOD(
      std::unique_ptr<network::SimpleURLLoader>,
      GetActionChipSuggestions,
      (base::optional_ref<const std::u16string> title,
       base::optional_ref<const GURL> url,
       base::span<const omnibox::ToolKey> allowed_tools,
       base::span<const omnibox::InputType> allowed_inputs,
       base::optional_ref<const omnibox::PageVertical> page_vertical,
       base::OnceCallback<
           void(RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
           callback),
      (override));
};

int32_t GetTabHandleId(const tabs::TabInterface* tab) {
  return FakeTabIdGenerator::Get()->GenerateTabHandleId(tab);
}

TabInfoPtr CreateTabInfo(const tabs::TabInterface* tab) {
  if (tab == nullptr) {
    return nullptr;
  }
  return TabInfo::New(GetTabHandleId(tab),
                      base::UTF16ToUTF8(tab->GetContents()->GetTitle()),
                      tab->GetContents()->GetLastCommittedURL(),
                      base::Time::FromMillisecondsSinceUnixEpoch(0));
}

ActionChipPtr CreateStaticRecentTabChip(TabInfoPtr tab) {
  const std::string title = "Ask about previous tab";
  // Clone tab title before move.
  const std::string subtitle = tab->title;
  auto action = fusebox_action::mojom::FuseboxAction::New();
  action->query_action_override =
      fusebox_action::mojom::QueryActionOverride::kPaste;
  action->searchbox_override =
      fusebox_action::mojom::SearchboxOverride::kComposebox;
  return CreateActionChip("",
                          CreateSuggestTemplateInfo(
                              IconType::kFavicon, CreateFormattedString(title),
                              CreateFormattedString(subtitle)),
                          std::move(action), std::move(tab));
}

const ActionChipPtr& GetStaticImageGenerationChip() {
  static const base::NoDestructor<ActionChipPtr> kInstance([]() {
    auto action = fusebox_action::mojom::FuseboxAction::New();
    action->preselected_tool = omnibox::TOOL_MODE_IMAGE_GEN;
    action->query_action_override =
        fusebox_action::mojom::QueryActionOverride::kPaste;
    action->searchbox_override =
        fusebox_action::mojom::SearchboxOverride::kComposebox;
    return CreateActionChip(
        /*suggestion=*/"",
        CreateSuggestTemplateInfo(
            IconType::kBanana, CreateFormattedString("Create images"),
            CreateFormattedString("Add an image and reimagine it")),
        std::move(action), /*tab=*/nullptr);
  }());
  return *kInstance;
}

const ActionChipPtr& GetStaticCanvasChip() {
  static const base::NoDestructor<ActionChipPtr> kInstance([]() {
    auto action = fusebox_action::mojom::FuseboxAction::New();
    action->preselected_tool = omnibox::TOOL_MODE_CANVAS;
    action->query_action_override =
        fusebox_action::mojom::QueryActionOverride::kPaste;
    action->searchbox_override =
        fusebox_action::mojom::SearchboxOverride::kComposebox;
    return CreateActionChip(
        /*suggestion=*/"",
        CreateSuggestTemplateInfo(
            IconType::kDraftSpark,
            CreateFormattedString(
                l10n_util::GetStringUTF8(IDS_NTP_ACTION_CHIP_CANVAS_HEADING)),
            CreateFormattedString(
                l10n_util::GetStringUTF8(IDS_NTP_ACTION_CHIP_CANVAS_BODY))),
        std::move(action), /*tab=*/nullptr);
  }());
  return *kInstance;
}

const ActionChipPtr& GetStaticStarterChip() {
  static const base::NoDestructor<ActionChipPtr> kInstance([]() {
    auto action = fusebox_action::mojom::FuseboxAction::New();
    action->preferred_inventory =
        omnibox::SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS;
    action->query_action_override =
        fusebox_action::mojom::QueryActionOverride::kPaste;
    action->searchbox_override =
        fusebox_action::mojom::SearchboxOverride::kComposebox;
    return CreateActionChip(
        /*suggestion=*/"",
        CreateSuggestTemplateInfo(
            IconType::kSearchLoopWithSparkle,
            CreateFormattedString(
                l10n_util::GetStringUTF8(IDS_NTP_ACTION_CHIP_STARTER_HEADING)),
            CreateFormattedString(
                l10n_util::GetStringUTF8(IDS_NTP_ACTION_CHIP_STARTER_BODY))),
        std::move(action), /*tab=*/nullptr);
  }());
  return *kInstance;
}

MATCHER(BrainstormChip, "") {
  return arg && arg->suggest_template_info &&
         arg->suggest_template_info->type_icon == IconType::kLightbulb &&
         arg->suggest_template_info->primary_text &&
         arg->suggest_template_info->primary_text->text ==
             l10n_util::GetStringUTF16(
                 IDS_NTP_ACTION_CHIP_BRAINSTORM_HEADING) &&
         arg->suggest_template_info->fusebox_action &&
         arg->suggest_template_info->fusebox_action->preferred_inventory ==
             omnibox::SuggestInventory::SUGGEST_INVENTORY_BRAINSTORM &&
         arg->suggest_template_info->fusebox_action->query_action_override ==
             fusebox_action::mojom::QueryActionOverride::kPaste &&
         arg->suggest_template_info->fusebox_action->searchbox_override ==
             fusebox_action::mojom::SearchboxOverride::kComposebox;
}

MATCHER(LearnChip, "") {
  return arg && arg->suggest_template_info &&
         arg->suggest_template_info->type_icon == IconType::kSchool &&
         arg->suggest_template_info->primary_text &&
         arg->suggest_template_info->primary_text->text ==
             l10n_util::GetStringUTF16(
                 IDS_NTP_ACTION_CHIP_HELP_ME_LEARN_HEADING) &&
         arg->suggest_template_info->fusebox_action &&
         arg->suggest_template_info->fusebox_action->preferred_inventory ==
             omnibox::SuggestInventory::SUGGEST_INVENTORY_HELP_ME_LEARN &&
         arg->suggest_template_info->fusebox_action->query_action_override ==
             fusebox_action::mojom::QueryActionOverride::kPaste &&
         arg->suggest_template_info->fusebox_action->searchbox_override ==
             fusebox_action::mojom::SearchboxOverride::kComposebox;
}

MATCHER(WriteChip, "") {
  return arg && arg->suggest_template_info &&
         arg->suggest_template_info->type_icon == IconType::kInkPen &&
         arg->suggest_template_info->primary_text &&
         arg->suggest_template_info->primary_text->text ==
             l10n_util::GetStringUTF16(
                 IDS_NTP_ACTION_CHIP_WRITE_EDIT_HEADING) &&
         arg->suggest_template_info->fusebox_action &&
         arg->suggest_template_info->fusebox_action->preferred_inventory ==
             omnibox::SuggestInventory::SUGGEST_INVENTORY_WRITE_OR_EDIT &&
         arg->suggest_template_info->fusebox_action->query_action_override ==
             fusebox_action::mojom::QueryActionOverride::kPaste &&
         arg->suggest_template_info->fusebox_action->searchbox_override ==
             fusebox_action::mojom::SearchboxOverride::kComposebox;
}

// A container to store WebContents and its dependency.
// The main usage is to populate TabInterface.
class TabFixture {
 public:
  TabFixture(const GURL& url, const std::u16string& title) {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    profile_ = profile_builder.Build();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester* tester =
        content::WebContentsTester::For(web_contents_.get());
    tester->NavigateAndCommit(url);
    tester->SetTitle(title);
    tester->SetLastActiveTime(base::Time::FromMillisecondsSinceUnixEpoch(0));

    ON_CALL(mock_tab_, GetContents())
        .WillByDefault(Return(web_contents_.get()));
  }

  tabs::MockTabInterface& mock_tab() { return mock_tab_; }

 private:
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  tabs::MockTabInterface mock_tab_;
};

// The fixture to initialize the environment. The fields in this class
// usually do not have to be touched in each test case.
class EnvironmentFixture {
 public:
  explicit EnvironmentFixture(
      std::string locale = "en-US",
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : env_(time_source), scoped_locale_(std::move(locale)) {}

  void FastForwardBy(base::TimeDelta delta) { env_.FastForwardBy(delta); }

 private:
  content::BrowserTaskEnvironment env_;
  content::RenderViewHostTestEnabler rvh_test_enabler;
  ScopedBrowserLocale scoped_locale_;
};

// A fixture to set up the unit under test.
class GeneratorFixture {
 public:
  explicit GeneratorFixture(content::WebContents* web_contents = nullptr) {
    auto client = std::make_unique<FakeAutocompleteProviderClient>();
    fake_client_ = client.get();
    auto service = std::make_unique<MockRemoteSuggestionsServiceSimple>();
    mock_service_ = service.get();

    // Preferences are read at object initialization and thus must be set up
    // before the eligibility service is instantiated.
    AimEligibilityService::RegisterProfilePrefs(pref_service_.registry());

    mock_aim_eligibility_service_ = std::make_unique<MockAimEligibilityService>(
        pref_service_, nullptr, nullptr, nullptr,
        AimEligibilityService::Configuration{});

    generator_ = std::make_unique<ActionChipsGeneratorImpl>(
        FakeTabIdGenerator::Get(), mock_aim_eligibility_service_.get(),
        std::move(client), std::move(service), web_contents);

    ON_CALL(*fake_client_, IsPersonalizedUrlDataCollectionActive())
        .WillByDefault(Return(true));
    ON_CALL(*mock_aim_eligibility_service_, IsDeepSearchEligible())
        .WillByDefault(Return(false));

    set_searchbox_config({TOOL_MODE_DEEP_SEARCH, TOOL_MODE_IMAGE_GEN});
  }

  // This method is created to make it easy to pass `const
  // MockTabInterface*`.
  void GenerateActionChips(const tabs::TabInterface* tab,
                           base::RunLoop& run_loop,
                           std::vector<ActionChipPtr>& actual) {
    GenerateActionChips(base::optional_ref(tab), run_loop, actual);
  }

  void GenerateActionChips(base::optional_ref<const tabs::TabInterface> tab,
                           base::RunLoop& run_loop,
                           std::vector<ActionChipPtr>& actual) {
    generator_->GenerateActionChips(
        tab, base::BindLambdaForTesting(
                 [&run_loop, &actual](std::vector<ActionChipPtr> chips) {
                   actual = std::move(chips);
                   run_loop.Quit();
                 }));
  }

  ActionChipsGeneratorImpl& generator() { return *generator_; }

  FakeAutocompleteProviderClient& fake_client() { return *fake_client_; }

  MockRemoteSuggestionsServiceSimple& mock_service() { return *mock_service_; }

  MockAimEligibilityService& mock_aim_eligibility_service() {
    return *mock_aim_eligibility_service_;
  }

  void set_searchbox_config(base::span<const omnibox::ToolKey> allowed_tools) {
    mock_aim_eligibility_service_->config().clear_tool_configs();
    for (const auto tool : allowed_tools) {
      mock_aim_eligibility_service_->config().add_tool_configs()->set_tool_key(
          tool);
    }
  }

 private:
  TestingPrefServiceSyncable pref_service_;
  std::unique_ptr<MockAimEligibilityService> mock_aim_eligibility_service_;
  std::unique_ptr<ActionChipsGeneratorImpl> generator_;
  raw_ptr<FakeAutocompleteProviderClient> fake_client_ = nullptr;
  raw_ptr<MockRemoteSuggestionsServiceSimple> mock_service_ = nullptr;
};

TEST(ActionChipGeneratorTest,
     GenerateStaticChipsWhenNtpNextShowStaticTextParamIsTrue) {
  EnvironmentFixture env;
  const GURL page_url("https://google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "true"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest, GenerateFallbackChips) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(false));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpScaledActionChips,
        {{ntp_features::kNtpScaledActionChipsShowFallback.name, "true"}}}},
      {});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest,
     GenerateFallbackChipsForScaledChipsSmallOnlyGeneratesScaledChips) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCanvasEligible())
      .WillRepeatedly(Return(true));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpScaledActionChips,
        {{ntp_features::kNtpScaledActionChipsShowFallback.name, "true"}}},
       {ntp_features::kNtpScaledActionChipsSmall,
        {{ntp_features::kNtpMaxSmallChips.name, "5"}}},
       {ntp_features::kNtpNextCanvasChip, {}}},
      {});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  // Only the 3 scaled chips are generated.
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest,
     GenerateStaticChipsWithoutCanvasChipWhenCanvasFlagDisabled) {
  EnvironmentFixture env;
  const GURL page_url("https://google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(true));
  // IsCanvasEligible should NOT be called because the flag is disabled.
  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCanvasEligible())
      .Times(0);

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "true"},
         {ntp_features::kNtpNextShowStaticRecentTabChipParam.name, "true"}}}},
      {ntp_features::kNtpNextCanvasChip, ntp_features::kNtpScaledActionChips,
       ntp_features::kNtpScaledActionChipsSmall});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  ActionChipPtr most_recent_tab_chip =
      CreateStaticRecentTabChip(CreateTabInfo(&tab_fixture.mock_tab()));

  // Order: RecentTab, Starter, CreateImage. Canvas absent.
  EXPECT_THAT(actual,
              ElementsAre(Eq(std::cref(most_recent_tab_chip)),
                          Eq(std::cref(GetStaticStarterChip())),
                          Eq(std::cref(GetStaticImageGenerationChip()))));
}

struct StaticChipsGenerationWithAimEligibilityTestCase {
  // Whether the most recent tab exists.
  bool tab_exists = false;
  // Whether the user is eligible for image creation.
  bool is_create_images_eligible = false;
  // Whether the user is eligible for canvas.
  bool is_canvas_eligible = false;
  using TupleT = std::tuple<bool, bool, bool>;
  explicit StaticChipsGenerationWithAimEligibilityTestCase(TupleT tuple)
      : tab_exists(get<0>(tuple)),
        is_create_images_eligible(get<1>(tuple)),
        is_canvas_eligible(get<2>(tuple)) {}
};

using ActionChipGeneratorStaticChipsGenerationWithAimEligibilityTest =
    testing::TestWithParam<StaticChipsGenerationWithAimEligibilityTestCase>;
INSTANTIATE_TEST_SUITE_P(
    ActionChipGeneratorTests,
    ActionChipGeneratorStaticChipsGenerationWithAimEligibilityTest,
    ::testing::ConvertGenerator<
        StaticChipsGenerationWithAimEligibilityTestCase::TupleT>(
        testing::Combine(testing::Bool(),
                         testing::Bool(),
                         testing::Bool())),
    [](const testing::TestParamInfo<
        StaticChipsGenerationWithAimEligibilityTestCase>& param_info) {
      const StaticChipsGenerationWithAimEligibilityTestCase& param =
          param_info.param;
      std::string test_name;
      if (!param.is_create_images_eligible && !param.is_canvas_eligible) {
        test_name = "NoEligibility";
      } else {
        test_name = "EligibilityFor";
        if (param.is_create_images_eligible) {
          test_name += "ImageCreation";
        }
        if (param.is_canvas_eligible) {
          test_name += "Canvas";
        }
      }

      if (param.tab_exists) {
        test_name += "AndTabExists";
      }
      return test_name;
    });

TEST_P(ActionChipGeneratorStaticChipsGenerationWithAimEligibilityTest,
       GenerateStaticChipsWhenNtpNextShowStaticTextParamIsTrue) {
  EnvironmentFixture env;
  std::optional<TabFixture> tab_fixture;
  if (GetParam().tab_exists) {
    tab_fixture.emplace(GURL("https://google.com/"), u"Google");
  }
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsDeepSearchEligible())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(GetParam().is_create_images_eligible));
  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCanvasEligible())
      .WillRepeatedly(Return(GetParam().is_canvas_eligible));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "true"}}},
       {ntp_features::kNtpNextCanvasChip, {}}},
      {ntp_features::kNtpScaledActionChips,
       ntp_features::kNtpScaledActionChipsSmall});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  TabInterface* tab =
      tab_fixture.has_value() ? &tab_fixture->mock_tab() : nullptr;
  generator_fixture.GenerateActionChips(tab, run_loop, actual);
  run_loop.Run();

  std::vector<Matcher<ActionChipPtr>> expected;
  if (GetParam().is_create_images_eligible) {
    expected.push_back(Eq(std::cref(GetStaticStarterChip())));
    expected.push_back(Eq(std::cref(GetStaticImageGenerationChip())));
  }
  if (GetParam().is_canvas_eligible) {
    expected.push_back(Eq(std::cref(GetStaticCanvasChip())));
  }
  EXPECT_THAT(actual, ElementsAreArray(expected));
}

TEST(ActionChipGeneratorTest,
     CallsSuggestionsEndpointWithoutTabInformationWhenHistorySyncIsOptOut) {
  EnvironmentFixture env;
  const GURL page_url("https://google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;
  EXPECT_CALL(generator_fixture.fake_client(),
              IsPersonalizedUrlDataCollectionActive())
      .WillOnce(Return(false));

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _, _, _))
      .Times(1)
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(
                base::unexpected(RemoteSuggestionsServiceSimple::Error{
                    RemoteSuggestionsServiceSimple::ParseError{
                        .parse_failure_reason = RemoteSuggestionsServiceSimple::
                            ParseFailureReason::kResponseEmpty}}));
            return nullptr;
          }));
  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest, SteadyStateWithNewEndpoint) {
  EnvironmentFixture env;
  base::HistogramTester histogram_tester;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  const std::string recent_tab_title = "Ask about previous tab";
  const std::string recent_tab_subtitle = "Subtitle for steady recent tab";
  const std::u16string recent_tab_suggestion =
      u"Suggestion for steady recent tab";
  const std::string deep_search_title = "Research a topic";
  const std::string deep_search_subtitle = "Subtitle for steady deep search";
  const std::u16string deep_search_suggestion =
      u"Suggestion for steady deep search";
  const std::string image_gen_title = "Create image";
  const std::string image_gen_subtitle = "Subtitle for steady image gen";
  const std::u16string image_gen_suggestion =
      u"Suggestion for steady image gen";

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url),
                               ElementsAre(omnibox::TOOL_MODE_DEEP_SEARCH,
                                           omnibox::TOOL_MODE_IMAGE_GEN),
                               _, Eq(std::nullopt), _))
      .WillOnce(WithArg<5>([&](base::OnceCallback<void(
                                   RemoteSuggestionsServiceSimple::
                                       ActionChipSuggestionsResult&&)>
                                   callback) {
        std::move(callback).Run(SearchSuggestionParser::SuggestResults{
            CreateSuggestion(
                {.group_id = omnibox::GROUP_AI_MODE_CONTEXTUAL_SEARCH_ACTION,
                 .icon_type = omnibox::SuggestTemplateInfo::FAVICON,
                 .match_contents = recent_tab_title,
                 .annotation = recent_tab_subtitle,
                 .suggestion = recent_tab_suggestion}),
            CreateSuggestion(
                {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                 .icon_type =
                     omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
                 .match_contents = deep_search_title,
                 .annotation = deep_search_subtitle,
                 .suggestion = deep_search_suggestion,
                 .preselected_tool = omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH}),
            CreateSuggestion(
                {.group_id = omnibox::GROUP_AI_MODE_CREATE_IMAGE_ACTION,
                 .icon_type = omnibox::SuggestTemplateInfo::BANANA,
                 .match_contents = image_gen_title,
                 .annotation = image_gen_subtitle,
                 .suggestion = image_gen_suggestion,
                 .preselected_tool = omnibox::ToolMode::TOOL_MODE_IMAGE_GEN})});
        return nullptr;
      }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  TabInfoPtr tab_info = CreateTabInfo(&tab_fixture.mock_tab());
  ActionChipPtr chip0 = CreateActionChip(
      base::UTF16ToUTF8(recent_tab_suggestion),
      CreateSuggestTemplateInfo(IconType::kFavicon,
                                CreateFormattedString(recent_tab_title),
                                CreateFormattedString(recent_tab_subtitle)),
      /*fusebox_action=*/nullptr, tab_info->Clone());

  auto ds_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  ds_fusebox_action->preselected_tool = omnibox::TOOL_MODE_DEEP_SEARCH;
  ActionChipPtr chip1 = CreateActionChip(
      base::UTF16ToUTF8(deep_search_suggestion),
      CreateSuggestTemplateInfo(IconType::kGlobeWithSearchLoop,
                                CreateFormattedString(deep_search_title),
                                CreateFormattedString(deep_search_subtitle)),
      std::move(ds_fusebox_action), nullptr);

  auto img_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  img_fusebox_action->preselected_tool = omnibox::TOOL_MODE_IMAGE_GEN;
  ActionChipPtr chip2 = CreateActionChip(
      base::UTF16ToUTF8(image_gen_suggestion),
      CreateSuggestTemplateInfo(IconType::kBanana,
                                CreateFormattedString(image_gen_title),
                                CreateFormattedString(image_gen_subtitle)),
      std::move(img_fusebox_action), nullptr);

  EXPECT_THAT(actual, ElementsAre(Eq(std::cref(chip0)), Eq(std::cref(chip1)),
                                  Eq(std::cref(chip2))));
  ASSERT_EQ(actual.size(), 3u);
  ASSERT_TRUE(actual[1]->suggest_template_info->fusebox_action);
  EXPECT_FALSE(
      actual[1]->suggest_template_info->fusebox_action->searchbox_override);
  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.RequestStatus",
                                      ActionChipsRequestStatus::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.SuggestionCount",
                                      3, 1);
  histogram_tester.ExpectTotalCount("NewTabPage.ActionChips.RequestLatency", 1);
  histogram_tester.ExpectTotalCount(
      "NewTabPage.ActionChips.RequestLatency.Success", 1);
}

TEST(ActionChipGeneratorTest, SteadyStateWithNewEndpointAndNoTab) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  const std::string deep_search_title = "Research a topic";
  const std::string deep_search_subtitle = "Subtitle for deep search";
  const std::u16string deep_search_suggestion = u"Interior design courses";
  const std::string image_gen_title = "Create image";
  const std::string image_gen_subtitle = "Subtitle for image gen";
  const std::u16string image_gen_suggestion = u"Show me a city skyline";

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt),
                               ElementsAre(omnibox::TOOL_MODE_DEEP_SEARCH,
                                           omnibox::TOOL_MODE_IMAGE_GEN),
                               _, Eq(std::nullopt), _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            std::move(callback).Run(SearchSuggestionParser::SuggestResults{
                CreateSuggestion(
                    {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                     .icon_type =
                         omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
                     .match_contents = deep_search_title,
                     .annotation = deep_search_subtitle,
                     .suggestion = deep_search_suggestion,
                     .preselected_tool =
                         omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH}),
                CreateSuggestion(
                    {.group_id = omnibox::GROUP_AI_MODE_CREATE_IMAGE_ACTION,
                     .icon_type = omnibox::SuggestTemplateInfo::BANANA,
                     .match_contents = image_gen_title,
                     .annotation = image_gen_subtitle,
                     .suggestion = image_gen_suggestion,
                     .preselected_tool =
                         omnibox::ToolMode::TOOL_MODE_IMAGE_GEN})});
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  auto ds_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  ds_fusebox_action->preselected_tool = omnibox::TOOL_MODE_DEEP_SEARCH;
  ActionChipPtr chip0 = CreateActionChip(
      base::UTF16ToUTF8(deep_search_suggestion),
      CreateSuggestTemplateInfo(IconType::kGlobeWithSearchLoop,
                                CreateFormattedString(deep_search_title),
                                CreateFormattedString(deep_search_subtitle)),
      std::move(ds_fusebox_action), nullptr);

  auto img_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  img_fusebox_action->preselected_tool = omnibox::TOOL_MODE_IMAGE_GEN;
  ActionChipPtr chip1 = CreateActionChip(
      base::UTF16ToUTF8(image_gen_suggestion),
      CreateSuggestTemplateInfo(IconType::kBanana,
                                CreateFormattedString(image_gen_title),
                                CreateFormattedString(image_gen_subtitle)),
      std::move(img_fusebox_action), nullptr);

  std::vector<Matcher<const ActionChipPtr&>> expected;
  expected.push_back(Eq(std::cref(chip0)));
  expected.push_back(Eq(std::cref(chip1)));

  EXPECT_THAT(actual, ElementsAreArray(expected));
}

TEST(ActionChipGeneratorTest, NewEndpointFailureFallsBackToStaticChips) {
  EnvironmentFixture env;
  base::HistogramTester histogram_tester;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(
                base::unexpected(RemoteSuggestionsServiceSimple::NetworkError{
                    .net_error = net::ERR_TIMED_OUT}));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));

  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.RequestStatus",
                                      ActionChipsRequestStatus::kNetworkError,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "NewTabPage.ActionChips.RequestStatus.NetworkError",
      std::abs(net::ERR_TIMED_OUT), 1);
  histogram_tester.ExpectTotalCount("NewTabPage.ActionChips.RequestLatency", 1);
  histogram_tester.ExpectTotalCount(
      "NewTabPage.ActionChips.RequestLatency.NetworkError", 1);
}

TEST(ActionChipGeneratorTest,
     NewEndpointFailureFallsBackToStaticChipsWithCanvasChip) {
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");

  EnvironmentFixture env;
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCanvasEligible())
      .WillRepeatedly(Return(true));

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(
                base::unexpected(RemoteSuggestionsServiceSimple::NetworkError{
                    .net_error = net::ERR_TIMED_OUT}));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}}},
       {ntp_features::kNtpNextCanvasChip, {}}},
      /*disabled_features=*/{ntp_features::kNtpScaledActionChips,
                             ntp_features::kNtpScaledActionChipsSmall});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  EXPECT_THAT(actual, ElementsAre(Eq(std::cref(GetStaticStarterChip())),
                                  Eq(std::cref(GetStaticImageGenerationChip())),
                                  Eq(std::cref(GetStaticCanvasChip()))));
}

TEST(ActionChipGeneratorTest, NewEndpointOptOutReturnsEndpointChips) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  const std::string conversation_starter_title = "Do more with AI Mode";
  const std::string conversation_starter_subtitle = "Create, plan, summarize";
  const std::string conversation_starter_suggestion = "";
  const std::string deep_search_title = "Research a topic";
  const std::string deep_search_subtitle = "Subtitle for deep search";
  const std::string deep_search_suggestion = "Interior design courses";
  const std::string image_gen_title = "Create image";
  const std::string image_gen_subtitle = "Subtitle for image gen";
  const std::string image_gen_suggestion = "Show me a city skyline";

  EXPECT_CALL(generator_fixture.fake_client(),
              IsPersonalizedUrlDataCollectionActive())
      .WillOnce(Return(false));

  // Should call remote service with nullopt title and URL.
  EXPECT_CALL(generator_fixture.mock_service(),
              GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _,
                                       Eq(std::nullopt), _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            std::move(callback).Run(SearchSuggestionParser::SuggestResults{
                CreateSuggestion(
                    {.group_id = omnibox::GROUP_STEADY_STATE_ACTION,
                     .icon_type =
                         omnibox::SuggestTemplateInfo::SEARCH_LOOP_WITH_SPARKLE,
                     .match_contents = conversation_starter_title,
                     .annotation = conversation_starter_subtitle,
                     .suggestion =
                         base::UTF8ToUTF16(conversation_starter_suggestion),
                     .preferred_inventory = omnibox::SuggestInventory::
                         SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS}),
                CreateSuggestion(
                    {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                     .icon_type =
                         omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
                     .match_contents = deep_search_title,
                     .annotation = deep_search_subtitle,
                     .suggestion = base::UTF8ToUTF16(deep_search_suggestion),
                     .preselected_tool =
                         omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH}),
                CreateSuggestion(
                    {.group_id = omnibox::GROUP_AI_MODE_CREATE_IMAGE_ACTION,
                     .icon_type = omnibox::SuggestTemplateInfo::BANANA,
                     .match_contents = image_gen_title,
                     .annotation = image_gen_subtitle,
                     .suggestion = base::UTF8ToUTF16(image_gen_suggestion),
                     .preselected_tool =
                         omnibox::ToolMode::TOOL_MODE_IMAGE_GEN})});
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  // Expect endpoint chips.
  auto starter_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  starter_fusebox_action->preferred_inventory =
      omnibox::SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS;
  ActionChipPtr chip0 = CreateActionChip(
      conversation_starter_suggestion,
      CreateSuggestTemplateInfo(
          IconType::kSearchLoopWithSparkle,
          CreateFormattedString(conversation_starter_title),
          CreateFormattedString(conversation_starter_subtitle)),
      std::move(starter_fusebox_action), nullptr);

  auto ds_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  ds_fusebox_action->preselected_tool = omnibox::TOOL_MODE_DEEP_SEARCH;
  ActionChipPtr chip1 = CreateActionChip(
      deep_search_suggestion,
      CreateSuggestTemplateInfo(IconType::kGlobeWithSearchLoop,
                                CreateFormattedString(deep_search_title),
                                CreateFormattedString(deep_search_subtitle)),
      std::move(ds_fusebox_action), nullptr);

  auto img_fusebox_action = fusebox_action::mojom::FuseboxAction::New();
  img_fusebox_action->preselected_tool = omnibox::TOOL_MODE_IMAGE_GEN;
  ActionChipPtr chip2 = CreateActionChip(
      image_gen_suggestion,
      CreateSuggestTemplateInfo(IconType::kBanana,
                                CreateFormattedString(image_gen_title),
                                CreateFormattedString(image_gen_subtitle)),
      std::move(img_fusebox_action), nullptr);
  EXPECT_THAT(actual, ElementsAre(Eq(std::cref(chip0)), Eq(std::cref(chip1)),
                                  Eq(std::cref(chip2))));
}

TEST(ActionChipGeneratorTest, NewEndpointOptOutFallsBackToStaticOnFailure) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.fake_client(),
              IsPersonalizedUrlDataCollectionActive())
      .WillOnce(Return(false));

  // Should call remote service with nullopt title and URL, and fail.
  EXPECT_CALL(generator_fixture.mock_service(),
              GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _,
                                       Eq(std::nullopt), _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(
                base::unexpected(RemoteSuggestionsServiceSimple::NetworkError{
                    .net_error = net::ERR_TIMED_OUT}));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  // Expect static chips (without recent tab chip because opted out).
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

std::vector<ActionChipPtr> GenerateActionChipsForEmptyRemoteResponse(
    const std::vector<base::test::FeatureRefAndParams>& enabled_features = {},
    const std::vector<base::test::FeatureRef>& disabled_features = {},
    std::string locale = "en-US") {
  EnvironmentFixture env(std::move(locale));
  base::HistogramTester histogram_tester;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(SearchSuggestionParser::SuggestResults{});
            return nullptr;
          }));

  std::vector<base::test::FeatureRefAndParams> features_to_enable = {
      {ntp_features::kNtpNextFeatures,
       {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}}}};
  for (const auto& feature : enabled_features) {
    features_to_enable.push_back(feature);
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(features_to_enable,
                                             disabled_features);

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.RequestStatus",
                                      ActionChipsRequestStatus::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.SuggestionCount",
                                      0, 1);
  return actual;
}

TEST(ActionChipGeneratorTest, NewEndpointEmptyResponseFallsBackToStaticChips) {
  // Scaled generators (default): Brainstorm, Learn, Write.
  EXPECT_THAT(GenerateActionChipsForEmptyRemoteResponse(),
              ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest,
     NewEndpointEmptyResponseFallsBackToStaticChipsWithoutScaledChips) {
  // Pre-scaled generators (scaled chips disabled): Starter, Create Images.
  EXPECT_THAT(
      GenerateActionChipsForEmptyRemoteResponse(
          /*enabled_features=*/{}, {ntp_features::kNtpScaledActionChips,
                                    ntp_features::kNtpScaledActionChipsSmall}),
      ElementsAre(Eq(std::cref(GetStaticStarterChip())),
                  Eq(std::cref(GetStaticImageGenerationChip()))));
}

TEST(ActionChipGeneratorTest,
     NewEndpointEmptyResponseFallsBackToStaticChipsByLocale) {
  // Default en-GB uses scaled generators.
  EXPECT_THAT(
      GenerateActionChipsForEmptyRemoteResponse(/*enabled_features=*/{},
                                                /*disabled_features=*/{},
                                                /*locale=*/"en-GB"),
      ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));

  // Non-en-US/en-GB defaults to pre-scaled generators.
  EXPECT_THAT(
      GenerateActionChipsForEmptyRemoteResponse(/*enabled_features=*/{},
                                                /*disabled_features=*/{},
                                                /*locale=*/"fr"),
      ElementsAre(Eq(std::cref(GetStaticStarterChip())),
                  Eq(std::cref(GetStaticImageGenerationChip()))));

  // Explicit enable override works in non-en-US/en-GB locales.
  EXPECT_THAT(
      GenerateActionChipsForEmptyRemoteResponse(
          /*enabled_features=*/{{ntp_features::kNtpScaledActionChips, {}}},
          /*disabled_features=*/{},
          /*locale=*/"fr"),
      ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest, NewEndpointParseErrorFallsBackToStaticChips) {
  EnvironmentFixture env;
  base::HistogramTester histogram_tester;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(
                base::unexpected(RemoteSuggestionsServiceSimple::ParseError{
                    .parse_failure_reason = RemoteSuggestionsServiceSimple::
                        ParseFailureReason::kMalformedJson}));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));

  histogram_tester.ExpectUniqueSample("NewTabPage.ActionChips.RequestStatus",
                                      ActionChipsRequestStatus::kParseError, 1);
  histogram_tester.ExpectUniqueSample(
      "NewTabPage.ActionChips.RequestStatus.ParseError",
      RemoteSuggestionsServiceSimple::ParseFailureReason::kMalformedJson, 1);
}

TEST(ActionChipGeneratorTest, NewEndpointPartialEligibilityPassesCorrectTools) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  // Only Deep Search is eligible.
  generator_fixture.set_searchbox_config({TOOL_MODE_DEEP_SEARCH});

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url),
                               // Expect ONLY Deep Search tool mode.
                               ElementsAre(omnibox::TOOL_MODE_DEEP_SEARCH), _,
                               Eq(std::nullopt), _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(SearchSuggestionParser::SuggestResults{});
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();
}

TEST(ActionChipGeneratorTest, NewEndpointPassesUnknownNumericToolKeys) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  constexpr omnibox::ToolKey kUnknownToolKey = 999;
  generator_fixture.set_searchbox_config(
      {TOOL_MODE_DEEP_SEARCH, kUnknownToolKey});

  EXPECT_CALL(generator_fixture.mock_service(),
              GetActionChipSuggestions(
                  Eq(page_title), Eq(page_url),
                  ElementsAre(omnibox::TOOL_MODE_DEEP_SEARCH, kUnknownToolKey),
                  _, Eq(std::nullopt), _))
      .WillOnce(WithArg<5>(
          [](base::OnceCallback<void(
                 RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&&)>
                 callback) {
            std::move(callback).Run(SearchSuggestionParser::SuggestResults{});
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();
}

TEST(ActionChipGeneratorTest, NewEndpointFiltersInvalidSuggestions) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>([&](base::OnceCallback<void(
                                   RemoteSuggestionsServiceSimple::
                                       ActionChipSuggestionsResult&&)>
                                   callback) {
        SearchSuggestionParser::SuggestResults results;

        // Valid suggestion.
        results.push_back(CreateSuggestion(
            {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
             .icon_type = omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
             .match_contents = "Valid Title",
             .annotation = "Valid Annotation",
             .primary_a11y_text = "Primary A11y Text",
             .secondary_a11y_text = "Secondary A11y Text"}));

        // Invalid suggestion: SuggestType != TYPE_FUSEBOX_ACTION.
        SearchSuggestionParser::SuggestResult no_fusebox_result =
            CreateSuggestion(
                {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                 .match_contents = "Title",
                 .annotation = "Annotation",
                 .suggest_type = omnibox::SuggestType::TYPE_QUERY});
        omnibox::SuggestTemplateInfo valid_icon_info;
        valid_icon_info.set_type_icon(omnibox::SuggestTemplateInfo::FAVICON);
        no_fusebox_result.SetSuggestTemplateInfo(valid_icon_info);
        results.push_back(std::move(no_fusebox_result));

        // Invalid suggestion: Missing SuggestTemplateInfo.
        SearchSuggestionParser::SuggestResult no_template_info_result =
            CreateSuggestion(
                {.icon_type = omnibox::SuggestTemplateInfo::FAVICON,
                 .match_contents = "Title",
                 .annotation = "Annotation"});
        no_template_info_result.set_suggestion_group_id(
            omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION);
        results.push_back(std::move(no_template_info_result));

        // Invalid suggestion: Unspecified IconType.
        results.push_back(CreateSuggestion(
            {.group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
             .icon_type = omnibox::SuggestTemplateInfo::ICON_TYPE_UNSPECIFIED,
             .match_contents = "Title",
             .annotation = "Annotation"}));

        std::move(callback).Run(std::move(results));
        return nullptr;
      }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  ActionChipPtr valid_chip = ActionChip::New();
  valid_chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kGlobeWithSearchLoop,
      CreateFormattedString("Valid Title", "Primary A11y Text"),
      CreateFormattedString("Valid Annotation", "Secondary A11y Text"));
  valid_chip->suggest_template_info->fusebox_action = nullptr;

  // Expect only the valid chip.
  EXPECT_THAT(actual, ElementsAre(Eq(std::cref(valid_chip))));
}

TEST(ActionChipGeneratorTest, StaticChipsParamTakesPrecedenceOverNewEndpoint) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Google");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  // Even though new endpoint is enabled, we should NOT call the service.
  EXPECT_CALL(generator_fixture.mock_service(), GetActionChipSuggestions)
      .Times(0);

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "true"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  // Expect static chips.
  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest,
     NoRecentTabChipWhenNtpNextShowStaticRecentTabChipParamIsFalse) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Some Title");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "true"},
         {ntp_features::kNtpNextShowStaticRecentTabChipParam.name, "false"}}}},
      {ntp_features::kNtpNextCanvasChip});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  EXPECT_THAT(actual, ElementsAre(BrainstormChip(), LearnChip(), WriteChip()));
}

TEST(ActionChipGeneratorTest, GenerateDynamicChipsWithSmallActionChipsEnabled) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  // Create mock response of 7 chips.
  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _, _, _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            SearchSuggestionParser::SuggestResults suggestions;
            for (int i = 1; i <= 7; ++i) {
              suggestions.push_back(CreateSuggestion({
                  .group_id = omnibox::GROUP_AI_MODE_CREATE_IMAGE_ACTION,
                  .icon_type = omnibox::SuggestTemplateInfo::BANANA,
                  .match_contents = base::StringPrintf("small chip %d", i),
                  .annotation = "",
                  .suggestion =
                      base::ASCIIToUTF16(base::StringPrintf("Query %d", i)),
                  .preselected_tool = omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
              }));
            }
            std::move(callback).Run(std::move(suggestions));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}}},
       {ntp_features::kNtpScaledActionChipsSmall, {}}},
      {});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  // Capped at 6 by default kNtpMaxSmallChips limit.
  EXPECT_EQ(actual.size(), 6u);
}

TEST(ActionChipGeneratorTest, GenerateDynamicChipsMaxCountDependsOnLocale) {
  auto run_with_locale = [](std::string locale, bool override_enable_small) {
    EnvironmentFixture env(std::move(locale));
    GeneratorFixture generator_fixture;

    EXPECT_CALL(generator_fixture.mock_service(),
                GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _,
                                         _, _, _))
        .WillOnce(WithArg<5>(
            [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                            ActionChipSuggestionsResult&&)>
                    callback) {
              SearchSuggestionParser::SuggestResults suggestions;
              for (int i = 1; i <= 7; ++i) {
                suggestions.push_back(CreateSuggestion({
                    .group_id = omnibox::GROUP_AI_MODE_CREATE_IMAGE_ACTION,
                    .icon_type = omnibox::SuggestTemplateInfo::BANANA,
                    .match_contents = base::StringPrintf("chip %d", i),
                    .annotation = "",
                    .suggestion =
                        base::ASCIIToUTF16(base::StringPrintf("Query %d", i)),
                    .preselected_tool = omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                }));
              }
              std::move(callback).Run(std::move(suggestions));
              return nullptr;
            }));

    std::vector<base::test::FeatureRefAndParams> enabled = {
        {ntp_features::kNtpNextFeatures,
         {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}}}};
    if (override_enable_small) {
      enabled.push_back({ntp_features::kNtpScaledActionChipsSmall, {}});
    }
    base::test::ScopedFeatureList list;
    list.InitWithFeaturesAndParameters(enabled, {});

    base::RunLoop run_loop;
    std::vector<ActionChipPtr> actual;
    generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
    run_loop.Run();
    return actual.size();
  };

  EXPECT_EQ(run_with_locale("en-US", /*override_enable_small=*/false), 6u);
  EXPECT_EQ(run_with_locale("en-GB", /*override_enable_small=*/false), 6u);
  EXPECT_EQ(run_with_locale("fr", /*override_enable_small=*/false), 3u);
  EXPECT_EQ(run_with_locale("fr", /*override_enable_small=*/true), 6u);
}

TEST(ActionChipGeneratorTest, ParsesAimActionCorrectly) {
  EnvironmentFixture env;
  const GURL page_url("https://www.google.com/");
  const std::u16string page_title(u"Some Title");
  TabFixture tab_fixture(page_url, page_title);
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(page_title), Eq(page_url), _, _, _, _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            std::move(callback).Run(
                SearchSuggestionParser::SuggestResults{CreateSuggestion(
                    {.group_id =
                         omnibox::GROUP_AI_MODE_CONTEXTUAL_SEARCH_ACTION,
                     .icon_type = omnibox::SuggestTemplateInfo::FAVICON,
                     .match_contents = "aim action",
                     .annotation = "aim action subtitle",
                     .suggestion = u"aim action suggestion",
                     .query_action_override = omnibox::
                         SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_PASTE,
                     .searchbox_override =
                         omnibox::SuggestTemplateInfo_FuseboxAction::
                             SEARCHBOX_OVERRIDE_COMPOSEBOX})});
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(&tab_fixture.mock_tab(), run_loop,
                                        actual);
  run_loop.Run();

  ASSERT_EQ(actual.size(), 1u);
  ASSERT_TRUE(actual[0]->suggest_template_info);
  ASSERT_TRUE(actual[0]->suggest_template_info->fusebox_action);
  EXPECT_EQ(
      actual[0]->suggest_template_info->fusebox_action->query_action_override,
      fusebox_action::mojom::QueryActionOverride::kPaste);
  EXPECT_EQ(
      actual[0]->suggest_template_info->fusebox_action->searchbox_override,
      fusebox_action::mojom::SearchboxOverride::kComposebox);
}

TEST(ActionChipGeneratorTest, NewEndpointMissingSecondaryTextIsNull) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _, _, _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            SearchSuggestionParser::SuggestResult suggestion =
                CreateSuggestion({.match_contents = "Deep Search"});
            suggestion.set_suggestion_group_id(
                omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION);
            // The template has no secondary text.
            omnibox::SuggestTemplateInfo suggest_template_info;
            suggest_template_info.set_type_icon(
                omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP);
            suggest_template_info.mutable_primary_text()->set_text(
                "Deep Search");
            suggestion.SetSuggestTemplateInfo(suggest_template_info);
            SearchSuggestionParser::SuggestResults results;
            results.push_back(std::move(suggestion));
            std::move(callback).Run(std::move(results));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  // The missing secondary text stays null.
  ASSERT_EQ(actual.size(), 1u);
  ASSERT_TRUE(actual[0]->suggest_template_info);
  EXPECT_FALSE(actual[0]->suggest_template_info->secondary_text);
}

TEST(ActionChipGeneratorTest, NewEndpointEmptySecondaryTextIsNull) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  EXPECT_CALL(
      generator_fixture.mock_service(),
      GetActionChipSuggestions(Eq(std::nullopt), Eq(std::nullopt), _, _, _, _))
      .WillOnce(WithArg<5>(
          [&](base::OnceCallback<void(RemoteSuggestionsServiceSimple::
                                          ActionChipSuggestionsResult&&)>
                  callback) {
            SearchSuggestionParser::SuggestResult suggestion =
                CreateSuggestion({.match_contents = "Deep Search"});
            suggestion.set_suggestion_group_id(
                omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION);
            // The template has a secondary text with no text and no a11y text.
            omnibox::SuggestTemplateInfo suggest_template_info;
            suggest_template_info.set_type_icon(
                omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP);
            suggest_template_info.mutable_primary_text()->set_text(
                "Deep Search");
            suggest_template_info.mutable_secondary_text()->set_text("");
            suggestion.SetSuggestTemplateInfo(suggest_template_info);
            SearchSuggestionParser::SuggestResults results;
            results.push_back(std::move(suggestion));
            std::move(callback).Run(std::move(results));
            return nullptr;
          }));

  base::test::ScopedFeatureList list;
  list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpNextFeatures,
      {{ntp_features::kNtpNextShowStaticTextParam.name, "false"}});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  // The empty secondary text is dropped.
  ASSERT_EQ(actual.size(), 1u);
  ASSERT_TRUE(actual[0]->suggest_template_info);
  EXPECT_FALSE(actual[0]->suggest_template_info->secondary_text);
}

TEST(ActionChipsGeneratorTest, SteadyStateFallbackChipsHavePreferredInventory) {
  EnvironmentFixture env;
  GeneratorFixture generator_fixture;

  EXPECT_CALL(generator_fixture.mock_aim_eligibility_service(),
              IsCreateImagesEligible())
      .WillRepeatedly(Return(false));

  base::test::ScopedFeatureList list;
  list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpScaledActionChips,
        {{ntp_features::kNtpScaledActionChipsShowFallback.name, "true"}}}},
      {ntp_features::kNtpNextCanvasChip, ntp_features::kNtpStarterChip});

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  // Brainstorm chip.
  EXPECT_TRUE(actual[0]->suggestion.empty());
  EXPECT_EQ(actual[0]->suggest_template_info->type_icon, IconType::kLightbulb);
  ASSERT_TRUE(actual[0]->suggest_template_info->fusebox_action);
  EXPECT_EQ(
      actual[0]->suggest_template_info->fusebox_action->preferred_inventory,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_BRAINSTORM);

  // Help me learn chip.
  EXPECT_TRUE(actual[1]->suggestion.empty());
  EXPECT_EQ(actual[1]->suggest_template_info->type_icon, IconType::kSchool);
  ASSERT_TRUE(actual[1]->suggest_template_info->fusebox_action);
  EXPECT_EQ(
      actual[1]->suggest_template_info->fusebox_action->preferred_inventory,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_HELP_ME_LEARN);

  // Write or edit chip.
  EXPECT_TRUE(actual[2]->suggestion.empty());
  EXPECT_EQ(actual[2]->suggest_template_info->type_icon, IconType::kInkPen);
  ASSERT_TRUE(actual[2]->suggest_template_info->fusebox_action);
  EXPECT_EQ(
      actual[2]->suggest_template_info->fusebox_action->preferred_inventory,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_WRITE_OR_EDIT);
}

class FakePrefetchCoordinator
    : public action_chips::NtpPrefetchActionChipsCoordinator {
 public:
  static FakePrefetchCoordinator& Attach(content::WebContents* web_contents) {
    auto coordinator =
        base::WrapUnique(new FakePrefetchCoordinator(web_contents));
    auto* raw_ptr = coordinator.get();
    web_contents->SetUserData(UserDataKey(), std::move(coordinator));
    return *raw_ptr;
  }

  void set_can_use_combined_prefetch(bool value) {
    can_use_combined_prefetch_ = value;
  }

 protected:
  explicit FakePrefetchCoordinator(content::WebContents* web_contents)
      : action_chips::NtpPrefetchActionChipsCoordinator(web_contents) {}

  bool CanUseCombinedPrefetch() const override {
    return can_use_combined_prefetch_;
  }
  GURL GetCurrentRecentTabUrl() const override { return GURL(); }
  bool StartPrefetch() override { return true; }

 private:
  bool can_use_combined_prefetch_ = true;
};

SearchSuggestionParser::SuggestResults MakePrefetchedActionChipResults() {
  return {CreateSuggestion({
      .group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
      .icon_type = omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
      .match_contents = "Prefetched Chip",
      .suggestion = u"prefetched query",
  })};
}

class ActionChipsGeneratorPrefetchTest : public testing::Test {
 public:
  ActionChipsGeneratorPrefetchTest()
      : env_("en-US", base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        web_contents_(
            content::WebContentsTester::CreateTestWebContents(&profile_,
                                                              nullptr)),
        coordinator_(FakePrefetchCoordinator::Attach(web_contents_.get())),
        generator_fixture_(web_contents_.get()) {}

 protected:
  base::test::ScopedFeatureList features_{
      omnibox::kZeroSuggestPrefetchActionChips};
  EnvironmentFixture env_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  const raw_ref<FakePrefetchCoordinator> coordinator_;
  GeneratorFixture generator_fixture_;
};

TEST_F(ActionChipsGeneratorPrefetchTest,
       UsesPrefetchedChipsWhenCoordinatorIsReady) {
  coordinator_->OnDidFinishLoad();
  coordinator_->OnChipsResultsReceived(MakePrefetchedActionChipResults());

  EXPECT_CALL(generator_fixture_.mock_service(),
              GetActionChipSuggestions(_, _, _, _, _, _))
      .Times(0);

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture_.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  ASSERT_EQ(actual.size(), 1u);
  EXPECT_EQ(actual[0]->suggestion, "prefetched query");
}

TEST_F(ActionChipsGeneratorPrefetchTest,
       WaitsForInFlightPrefetchAndDeliversChipsBeforeTimeout) {
  coordinator_->OnDidFinishLoad();

  EXPECT_CALL(generator_fixture_.mock_service(),
              GetActionChipSuggestions(_, _, _, _, _, _))
      .Times(0);

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture_.GenerateActionChips(std::nullopt, run_loop, actual);

  // Advance partway through the timeout window; chips should not be delivered
  // yet.
  env_.FastForwardBy(action_chips::GetActionChipsSuggestTimeout() / 2);
  EXPECT_TRUE(actual.empty());

  coordinator_->OnChipsResultsReceived(MakePrefetchedActionChipResults());
  run_loop.Run();

  ASSERT_EQ(actual.size(), 1u);
  EXPECT_EQ(actual[0]->suggestion, "prefetched query");
}

TEST_F(ActionChipsGeneratorPrefetchTest,
       FallsBackToDirectRequestWhenInFlightPrefetchFails) {
  coordinator_->OnDidFinishLoad();

  EXPECT_CALL(generator_fixture_.mock_service(),
              GetActionChipSuggestions(_, _, _, _, _, _))
      .WillOnce([](auto, auto, auto, auto, auto, auto callback) {
        std::move(callback).Run(SearchSuggestionParser::SuggestResults{
            CreateSuggestion({
                .group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                .icon_type =
                    omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
                .match_contents = "Direct Chip",
                .suggestion = u"direct query",
            }),
        });
        return nullptr;
      });

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture_.GenerateActionChips(std::nullopt, run_loop, actual);

  coordinator_->OnPrefetchSkippedOrFailed();
  run_loop.Run();

  ASSERT_EQ(actual.size(), 1u);
  EXPECT_EQ(actual[0]->suggestion, "direct query");
}

TEST_F(ActionChipsGeneratorPrefetchTest,
       FallsBackToSteadyStateChipsOnTimeoutAndIgnoresLateResponse) {
  coordinator_->OnDidFinishLoad();

  EXPECT_CALL(generator_fixture_.mock_service(),
              GetActionChipSuggestions(_, _, _, _, _, _))
      .Times(0);

  int callback_count = 0;
  std::vector<ActionChipPtr> actual;
  base::RunLoop run_loop;
  generator_fixture_.generator().GenerateActionChips(
      std::nullopt,
      base::BindLambdaForTesting([&](std::vector<ActionChipPtr> chips) {
        ++callback_count;
        actual = std::move(chips);
        run_loop.Quit();
      }));

  env_.FastForwardBy(action_chips::GetActionChipsSuggestTimeout());
  run_loop.Run();
  EXPECT_EQ(callback_count, 1);
  ASSERT_FALSE(actual.empty());

  // A late coordinator response after timeout must be ignored (no crash or
  // second callback invocation).
  coordinator_->OnChipsResultsReceived(MakePrefetchedActionChipResults());
  EXPECT_EQ(callback_count, 1);
  EXPECT_NE(actual[0]->suggestion, "prefetched query");
}

TEST_F(ActionChipsGeneratorPrefetchTest,
       FallsBackImmediatelyToDirectRequestWhenCoordinatorReturnsFalse) {
  coordinator_->set_can_use_combined_prefetch(false);

  EXPECT_CALL(generator_fixture_.mock_service(),
              GetActionChipSuggestions(_, _, _, _, _, _))
      .WillOnce([](auto, auto, auto, auto, auto, auto callback) {
        std::move(callback).Run(SearchSuggestionParser::SuggestResults{
            CreateSuggestion({
                .group_id = omnibox::GROUP_AI_MODE_DEEP_SEARCH_ACTION,
                .icon_type =
                    omnibox::SuggestTemplateInfo::GLOBE_WITH_SEARCH_LOOP,
                .match_contents = "Direct Chip",
                .suggestion = u"direct query",
            }),
        });
        return nullptr;
      });

  base::RunLoop run_loop;
  std::vector<ActionChipPtr> actual;
  generator_fixture_.GenerateActionChips(std::nullopt, run_loop, actual);
  run_loop.Run();

  ASSERT_EQ(actual.size(), 1u);
  EXPECT_EQ(actual[0]->suggestion, "direct query");
}
}  // namespace
