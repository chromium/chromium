// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_handler.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/hash/hash.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_generator.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_mojo_test_utils.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/fake_tab_id_generator.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/tab_id_generator.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/pref_names.h"
#include "components/omnibox/browser/fusebox_action.mojom.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {
using ::action_chips::mojom::ActionChip;
using ::action_chips::mojom::ActionChipPtr;
using ::action_chips::mojom::CreateFormattedString;
using ::action_chips::mojom::CreateSuggestTemplateInfo;
using ::action_chips::mojom::Page;
using ::action_chips::mojom::TabInfo;
using ::action_chips::mojom::TabInfoPtr;
using ::base::Bucket;
using ::base::BucketsAreArray;
using ::suggest_template_info::mojom::IconType;
using ::testing::_;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Invoke;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::ReturnRef;

class MockPage : public Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              OnActionChipsChanged,
              (std::vector<ActionChipPtr> action_chips),
              (override));

  mojo::Receiver<Page> receiver_{this};
};

class TestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
      /*navigation_handle_callback*/) override {
    last_open_url_params_ = std::make_unique<content::OpenURLParams>(params);
    return source;
  }

  const content::OpenURLParams* last_open_url_params() const {
    return last_open_url_params_.get();
  }

 private:
  std::unique_ptr<content::OpenURLParams> last_open_url_params_;
};

class MockActionChipsGenerator : public ActionChipsGenerator {
 public:
  MockActionChipsGenerator() = default;
  ~MockActionChipsGenerator() override = default;

  MOCK_METHOD(void,
              GenerateActionChips,
              (base::optional_ref<const tabs::TabInterface> tab,
               base::OnceCallback<void(std::vector<ActionChipPtr>)> callback),
              (override));
};

class FakeActionChipsHandler : public ActionChipsHandler {
 public:
  FakeActionChipsHandler(
      mojo::PendingReceiver<action_chips::mojom::ActionChipsHandler>
          pending_receiver,
      mojo::PendingRemote<Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents,
      std::unique_ptr<ActionChipsGenerator> action_chips_generator)
      : ActionChipsHandler(std::move(pending_receiver),
                           std::move(pending_page),
                           profile,
                           web_contents,
                           std::move(action_chips_generator),
                           base::NullCallback()) {}
};

struct TabInfoFields {
  int32_t tab_id = 0;
  std::string title;
  GURL url;
  base::Time last_active_time = base::Time::FromSecondsSinceUnixEpoch(0);
};

struct ActionChipFields {
  std::string suggestion;
  IconType icon_type = IconType::kIconTypeUnspecified;
  std::string primary_text;
  std::string secondary_text;
  std::optional<TabInfoFields> tab;
};

base::Time GetTimeAt(const size_t index) {
  return base::Time::FromMillisecondsSinceUnixEpoch(0) +
         base::Seconds(index + 1);
}

ActionChipPtr MakeActionChip(const ActionChipFields& fields) {
  TabInfoPtr tab;
  if (fields.tab.has_value()) {
    const TabInfoFields& tab_fields = *fields.tab;
    tab = TabInfo::New(tab_fields.tab_id, tab_fields.title, tab_fields.url,
                       tab_fields.last_active_time);
  }
  return ActionChip::New(
      fields.suggestion,
      CreateSuggestTemplateInfo(fields.icon_type,
                                CreateFormattedString(fields.primary_text),
                                CreateFormattedString(fields.secondary_text)),
      std::move(tab));
}

ActionChipFields CreateStaticRecentTabChip(const TabInfoFields tab) {
  return {.suggestion = "",
          .icon_type = IconType::kFavicon,
          .primary_text = tab.title,
          .secondary_text = "Ask about this tab",
          .tab = std::move(tab)};
}

ActionChipFields CreateStaticDeepSearchChip() {
  return {.suggestion = "",
          .icon_type = IconType::kGlobeWithSearchLoop,
          .primary_text = "Research a topic",
          .secondary_text = "Dive deep into something new"};
}

ActionChipFields CreateStaticImageGenerationChip() {
  return {.suggestion = "",
          .icon_type = IconType::kBanana,
          .primary_text = "Create image",
          .secondary_text = "Add an image and reimagine it"};
}

void CallWithStaticChips(
    base::optional_ref<const tabs::TabInterface> tab,
    base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
  std::vector<ActionChipPtr> chips;
  if (tab.has_value()) {
    content::WebContents& contents = *tab->GetContents();
    chips.push_back(MakeActionChip(CreateStaticRecentTabChip(
        {.title = base::UTF16ToUTF8(contents.GetTitle()),
         .url = contents.GetLastCommittedURL(),
         .last_active_time = contents.GetLastActiveTime()})));
  }
  chips.push_back(MakeActionChip(CreateStaticDeepSearchChip()));
  chips.push_back(MakeActionChip(CreateStaticImageGenerationChip()));
  std::move(callback).Run(std::move(chips));
}

class TabStripModelFixture {
 public:
  explicit TabStripModelFixture(Profile* profile) : profile_(profile) {
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&delegate_, profile_.get());
    ON_CALL(browser_window_interface_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(browser_window_interface_, GetUnownedUserDataHost)
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    delegate_.SetBrowserWindowInterface(&browser_window_interface_);
  }

  content::WebContents* AddTab(const GURL& url, const std::u16string& title) {
    auto contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester* tester =
        content::WebContentsTester::For(contents.get());
    tester->NavigateAndCommit(url);
    tester->SetTitle(title);
    tester->SetLastActiveTime(IncrementTimeAndGet());
    content::WebContents* raw_ptr = contents.get();
    tab_strip_model_->AppendWebContents(std::move(contents), true);
    return raw_ptr;
  }
  content::WebContents* AddNtp(Profile* profile) {
    std::unique_ptr<content::WebContents> ntp =
        content::WebContentsTester::CreateTestWebContents(profile, nullptr);
    content::WebContents* ptr = ntp.get();
    tab_strip_model_->AppendWebContents(std::move(ntp),
                                        /*foreground=*/true);
    return ptr;
  }

  std::unique_ptr<content::WebContents> DiscardWebContents(
      content::WebContents* contents,
      std::unique_ptr<content::WebContents> new_contents) {
    return tab_strip_model_->DiscardWebContents(contents,
                                                std::move(new_contents));
  }

  void Activate(int index) { tab_strip_model_->ActivateTabAt(index); }

  testing::NiceMock<MockBrowserWindowInterface>* browser_window_interface() {
    return &browser_window_interface_;
  }

 private:
  base::Time IncrementTimeAndGet() {
    time_ += base::Seconds(1);
    return time_;
  }

  base::Time time_ = base::Time::FromMillisecondsSinceUnixEpoch(0);
  raw_ptr<Profile> profile_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  ui::UnownedUserDataHost user_data_host_;
};

class ActionChipsHandlerTest : public testing::Test {
 public:
  ActionChipsHandlerTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                              ntp_features::kNtpScaledActionChips},
        /*disabled_features=*/{});
  }
  void SetUp() override {
    testing::Test::SetUp();

    ASSERT_TRUE(profile_dir_.CreateUniqueTempDir());

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    profile_builder.AddTestingFactory(
        AimEligibilityServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto* profile = Profile::FromBrowserContext(context);
          return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
              *profile->GetPrefs(),
              TemplateURLServiceFactory::GetForProfile(profile),
              /*url_loader_factory=*/nullptr,
              /*identity_manager=*/nullptr);
        }));
    profile_builder.SetPath(profile_dir_.GetPath());
    profile_ = profile_builder.Build();
    mock_aim_service_ =
        static_cast<testing::NiceMock<MockAimEligibilityService>*>(
            AimEligibilityServiceFactory::GetForProfile(profile_.get()));

    profile_->GetPrefs()->SetBoolean(prefs::kNtpToolChipsVisible, true);

    tab_strip_model_fixture_ =
        std::make_unique<TabStripModelFixture>(profile_.get());
    content::WebContents* ntp =
        tab_strip_model_fixture_->AddNtp(profile_.get());

    webui::SetBrowserWindowInterface(
        ntp, tab_strip_model_fixture_->browser_window_interface());
    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(ntp);

    auto mock_action_chips_generator =
        std::make_unique<MockActionChipsGenerator>();
    mock_action_chips_generator_ = mock_action_chips_generator.get();
    handler_ = std::make_unique<FakeActionChipsHandler>(
        mojo::PendingReceiver<action_chips::mojom::ActionChipsHandler>(),
        page_.BindAndGetRemote(), profile_.get(), web_ui_->GetWebContents(),
        std::move(mock_action_chips_generator));
    ON_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
        .WillByDefault(&CallWithStaticChips);
  }

  FakeActionChipsHandler& handler() { return *handler_; }

 protected:
  content::WebContents* web_contents() { return web_ui_->GetWebContents(); }
  void AddTab(const GURL& url, const std::u16string& title) {
    tab_strip_model_fixture_->AddTab(url, title);
  }
  void SetTabUrl(int index, const GURL& url) {
    content::WebContents* contents =
        tab_strip_model_fixture_->browser_window_interface()
            ->GetTabStripModel()
            ->GetWebContentsAt(index);
    content::WebContentsTester::For(contents)->SetLastCommittedURL(url);
  }
  testing::NiceMock<MockPage> page_;

  base::HistogramTester histogram_tester_;

 protected:
  base::ScopedTempDir profile_dir_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  // tab_strip_model_fixture_ depends on profile_.
  std::unique_ptr<TabStripModelFixture> tab_strip_model_fixture_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::TestWebUI> web_ui_;
  std::unique_ptr<FakeActionChipsHandler> handler_;
  raw_ptr<MockActionChipsGenerator> mock_action_chips_generator_ = nullptr;
  raw_ptr<testing::NiceMock<MockAimEligibilityService>> mock_aim_service_ =
      nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;

  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
};

struct UrlAndTitle {
  std::string url;
  std::string title;
};

struct TabSelectionTestCase {
  std::string test_name;
  std::vector<UrlAndTitle> tabs;
  std::vector<ActionChipFields> expected_chips;
  size_t expected_call_count;
};

class ActionChipsHandlerTabSelectionTest
    : public ActionChipsHandlerTest,
      public testing::WithParamInterface<TabSelectionTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    TabSelectionTests,
    ActionChipsHandlerTabSelectionTest,
    testing::ValuesIn({
        TabSelectionTestCase{
            .test_name = "TwoChipsWhenNoTabIsOpen",
            .tabs = {},
            .expected_chips = {CreateStaticDeepSearchChip(),
                               CreateStaticImageGenerationChip()},
            .expected_call_count = 1,
        },
        TabSelectionTestCase{
            .test_name = "ThreeChipsWhenAnOpenTabExists",
            .tabs = {{.url = "https://www.example.com",
                      .title = "Example Tab"}},
            .expected_chips = {CreateStaticRecentTabChip({
                                   .title = "Example Tab",
                                   .url = GURL("https://www.example.com"),
                                   .last_active_time = GetTimeAt(0),
                               }),
                               CreateStaticDeepSearchChip(),
                               CreateStaticImageGenerationChip()},
            .expected_call_count = 2,
        },
        TabSelectionTestCase{
            .test_name = "ThreeChipsUsingMostRecentTab",
            .tabs = {{.url = "https://www.example.com", .title = "Example Tab"},
                     {.url = "https://www.foo.com", .title = "Foo Tab"}},
            .expected_chips = {CreateStaticRecentTabChip({
                                   .title = "Foo Tab",
                                   .url = GURL("https://www.foo.com"),
                                   .last_active_time = GetTimeAt(1),
                               }),
                               CreateStaticDeepSearchChip(),
                               CreateStaticImageGenerationChip()},
            .expected_call_count = 2,
        },
        TabSelectionTestCase{
            .test_name = "MostRecentTabIgnoringChromeUrls",
            .tabs = {{.url = "chrome://version", .title = "Version"},
                     // Note: Google homepage is not a SRP, so it's not ignored.
                     {.url = "https://www.google.com", .title = "Google"},
                     {.url = "chrome://blank", .title = "Blank"}},
            .expected_chips = {CreateStaticRecentTabChip({
                                   .title = "Google",
                                   .url = GURL("https://www.google.com"),
                                   .last_active_time = GetTimeAt(1),
                               }),
                               CreateStaticDeepSearchChip(),
                               CreateStaticImageGenerationChip()},
            .expected_call_count = 2,
        },
        TabSelectionTestCase{
            .test_name = "IgnoresAllInvalidTabs",
            .tabs =
                {
                    {.url = "https://www.google.com/search?q=test",
                     .title = "Google SRP"},
                    {.url = "invalidUrl", .title = "Invalid URL"},
                    {.url = "about:blank", .title = "About Blank"},
                    {.url = "chrome://version",
                     .title = "Chrome Internal Page"},
                    {.url = "chrome-untrusted://terminal",
                     .title = "Untrusted Internal Page"},
                },
            .expected_chips = {CreateStaticDeepSearchChip(),
                               CreateStaticImageGenerationChip()},
            // Throttled because the "most recent" URL remains empty.
            .expected_call_count = 1,
        },
    }),
    [](const testing::TestParamInfo<TabSelectionTestCase>& param_info) {
      return param_info.param.test_name;
    });

TEST_P(ActionChipsHandlerTabSelectionTest,
       StartActionChipsRetrievalNotifiesUiWithStaticChipsBasedOnMostRecentTab) {
  // Arrange
  std::vector<ActionChipPtr> actual_chips;
  base::RunLoop run_loop;
  std::unordered_map<IconType, int32_t> expected_chip_counts;
  const size_t expected_call_count = GetParam().expected_call_count;

  size_t total_call_count = 0;
  EXPECT_CALL(page_, OnActionChipsChanged(_))
      .Times(expected_call_count)
      .WillRepeatedly(
          [expected_call_count, &total_call_count, &actual_chips, &run_loop,
           &expected_chip_counts](std::vector<ActionChipPtr> action_chips) {
            for (const ActionChipPtr& chip : action_chips) {
              expected_chip_counts[chip->suggest_template_info->type_icon]++;
            }
            total_call_count += 1;
            if (total_call_count == expected_call_count) {
              actual_chips = std::move(action_chips);
              run_loop.Quit();
            }
          });

  // Simulate the first request from the UI.
  handler().StartActionChipsRetrieval();

  // Act
  for (const auto& [url, title] : GetParam().tabs) {
    AddTab(GURL(url), base::UTF8ToUTF16(title));
  }
  // Put the tab into the foreground so the retrieval is triggered when one or
  // more tabs are added.
  tab_strip_model_fixture_->Activate(/*index=*/0);

  run_loop.Run();

  // Assert
  std::vector<ActionChipPtr> expected;
  for (const ActionChipFields& chip : GetParam().expected_chips) {
    expected.push_back(MakeActionChip(chip));
  }
  std::vector<Matcher<ActionChipPtr>> matchers;
  std::transform(expected.begin(), expected.end(), std::back_inserter(matchers),
                 [](const ActionChipPtr& chip) { return Eq(std::cref(chip)); });

  std::vector<Bucket> expected_buckets;
  for (const auto& [type, count] : expected_chip_counts) {
    expected_buckets.push_back(Bucket(static_cast<int>(type), count));
  }

  EXPECT_THAT(actual_chips, ElementsAreArray(matchers));
  EXPECT_THAT(histogram_tester_.GetAllSamples("NewTabPage.ActionChips.Shown2"),
              BucketsAreArray(expected_buckets));
  histogram_tester_.ExpectTotalCount(
      "NewTabPage.ActionChips.Handler.ActionChipsRetrievalLatency",
      expected_call_count);
}

TEST_F(
    ActionChipsHandlerTest,
    StartActionChipsRetrievalRecordsAnyShownTrueWhenMultipleChipsAreReturned) {
  // Arrange
  std::vector<ActionChipPtr> actual_chips;
  base::RunLoop run_loop;
  EXPECT_CALL(page_, OnActionChipsChanged(_))
      .WillOnce(
          [&actual_chips, &run_loop](std::vector<ActionChipPtr> action_chips) {
            actual_chips = std::move(action_chips);
            run_loop.Quit();
          });
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(MakeActionChipsVector(
          ActionChip::New(
              "suggention1",
              CreateSuggestTemplateInfo(IconType::kIconTypeUnspecified,
                                        CreateFormattedString("title1"),
                                        CreateFormattedString("subtitle1")),
              /*tab=*/nullptr),
          ActionChip::New(
              "suggention2",
              CreateSuggestTemplateInfo(IconType::kIconTypeUnspecified,
                                        CreateFormattedString("title2"),
                                        CreateFormattedString("subtitle2")),
              /*tab=*/nullptr))));

  // Act
  handler().StartActionChipsRetrieval();
  run_loop.Run();

  // Assert
  histogram_tester_.ExpectUniqueSample("NewTabPage.ActionChips.AnyShown", true,
                                       1);
}

TEST_F(ActionChipsHandlerTest,
       StartActionChipsRetrievalRecordsAnyShownFalseWhenNoChipIsReturned) {
  // Arrange
  std::vector<ActionChipPtr> actual_chips;
  base::RunLoop run_loop;
  EXPECT_CALL(page_, OnActionChipsChanged(_))
      .WillOnce(
          [&actual_chips, &run_loop](std::vector<ActionChipPtr> action_chips) {
            actual_chips = std::move(action_chips);
            run_loop.Quit();
          });
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(std::vector<ActionChipPtr>()));

  // Act
  handler().StartActionChipsRetrieval();
  run_loop.Run();

  // Assert
  histogram_tester_.ExpectUniqueSample("NewTabPage.ActionChips.AnyShown", false,
                                       1);
}

TEST_F(ActionChipsHandlerTest,
       StartActionChipsRetrievalRecordsAnyShownMetricOnlyOnce) {
  auto create_chips = []() {
    return MakeActionChipsVector(
        ActionChip::New(
            "suggestion1",
            CreateSuggestTemplateInfo(IconType::kIconTypeUnspecified,
                                      CreateFormattedString("title1"),
                                      CreateFormattedString("subtitle1")),
            /*tab=*/nullptr),
        ActionChip::New(
            "suggestion2",
            CreateSuggestTemplateInfo(IconType::kIconTypeUnspecified,
                                      CreateFormattedString("title2"),
                                      CreateFormattedString("subtitle2")),
            /*tab=*/nullptr));
  };

  // 1. First retrieval.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(page_, OnActionChipsChanged(_))
        .WillOnce([&run_loop](std::vector<ActionChipPtr> action_chips) {
          run_loop.Quit();
        });
    EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(create_chips()));

    handler().StartActionChipsRetrieval();
    run_loop.Run();
  }

  // Verify it is recorded.
  histogram_tester_.ExpectUniqueSample("NewTabPage.ActionChips.AnyShown", true,
                                       1);
  testing::Mock::VerifyAndClearExpectations(&page_);
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // 2. Simulate tab update.
  {
    base::RunLoop run_loop;
    EXPECT_CALL(page_, OnActionChipsChanged(_))
        .WillOnce([&run_loop](std::vector<ActionChipPtr> action_chips) {
          run_loop.Quit();
        });

    // Trigger a change to bypass the URL throttling.
    AddTab(GURL("https://www.example.com"), u"Example Tab");

    EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
        .WillOnce(base::test::RunOnceCallback<1>(create_chips()));

    handler().StartActionChipsRetrieval();
    run_loop.Run();
  }

  // Verify that the total count is still 1.
  histogram_tester_.ExpectUniqueSample("NewTabPage.ActionChips.AnyShown", true,
                                       1);
}

TEST_F(ActionChipsHandlerTest,
       StartActionChipsRetrievalSendsAnEmptyListWhenThereAreLessThanTwoChips) {
  std::vector<ActionChipPtr> actual_chips;
  base::RunLoop run_loop;
  EXPECT_CALL(page_, OnActionChipsChanged(_))
      .WillOnce(
          [&actual_chips, &run_loop](std::vector<ActionChipPtr> action_chips) {
            actual_chips = std::move(action_chips);
            run_loop.Quit();
          });
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(
          MakeActionChipsVector(MakeActionChip(CreateStaticDeepSearchChip()))));
  handler().StartActionChipsRetrieval();
  run_loop.Run();
  EXPECT_THAT(actual_chips, IsEmpty());
}

TEST_F(ActionChipsHandlerTest, DiscardWebContentsDoesNotCrash) {
  // Discard the NTP. This would trigger a crash in
  // ActionChipsHandler::OnTabStripModelChanged if the kReplaced event is not
  // handled correctly, because the old_contents (which is the one handler is
  // watching) loses its UserData during discard.
  content::WebContents* ntp = web_ui_->GetWebContents();
  std::unique_ptr<content::WebContents> discarded_contents =
      tab_strip_model_fixture_->DiscardWebContents(
          ntp, content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                                 nullptr));
  EXPECT_THAT(discarded_contents.get(), Eq(ntp));

  // The handler holds a raw_ptr to the discarded WebContents. Destroy it before
  // the WebContents goes away to avoid a dangling pointer.
  mock_action_chips_generator_ = nullptr;
  handler_.reset();
}

TEST_F(ActionChipsHandlerTest,
       RetrievalIsThrottledWhenMostRecentTabUrlHasNotChanged) {
  // 1. Initial mount call (no tabs, URL is empty). Triggers retrieval.
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(1);
  handler().StartActionChipsRetrieval();
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // 2. Add an ignored tab (index 1) and switch back to NTP (index 0).
  // Observer refresh sees the same empty URL and is throttled.
  AddTab(GURL("about:blank"), u"Blank");
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(0);
  tab_strip_model_fixture_->Activate(/*index=*/0);
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // 3. Add a valid tab (index 2, "https://example.com") and activate NTP.
  // Most recent URL changed, so observer refresh triggers retrieval.
  AddTab(GURL("https://example.com"), u"Example");
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(1);
  tab_strip_model_fixture_->Activate(/*index=*/0);
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // 4. Switch away and back to NTP with the same tab URL. Throttled.
  tab_strip_model_fixture_->Activate(/*index=*/2);
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(0);
  tab_strip_model_fixture_->Activate(/*index=*/0);
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // 5. Navigate the tab to a new URL and activate NTP. Triggers retrieval.
  SetTabUrl(2, GURL("https://example.org"));
  tab_strip_model_fixture_->Activate(/*index=*/2);
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(1);
  tab_strip_model_fixture_->Activate(/*index=*/0);
}

TEST_F(ActionChipsHandlerTest, ContextSharingDisabled) {
  // Arrange
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  // Add a tab that would normally become the recent tab chip.
  AddTab(GURL("https://www.example.com"), u"Example Tab");
  tab_strip_model_fixture_->Activate(/*index=*/0);
  page_.FlushForTesting();

  std::vector<ActionChipPtr> actual_chips;
  base::RunLoop run_loop;
  EXPECT_CALL(page_, OnActionChipsChanged(_))
      .WillOnce(
          [&actual_chips, &run_loop](std::vector<ActionChipPtr> action_chips) {
            actual_chips = std::move(action_chips);
            run_loop.Quit();
          });

  // Act
  handler().StartActionChipsRetrieval();
  run_loop.Run();

  // Assert
  // Expect only the tool chips, no recent tab chip.
  auto expected =
      MakeActionChipsVector(MakeActionChip(CreateStaticDeepSearchChip()),
                            MakeActionChip(CreateStaticImageGenerationChip()));

  std::vector<Matcher<ActionChipPtr>> matchers;
  std::transform(expected.begin(), expected.end(), std::back_inserter(matchers),
                 [](const ActionChipPtr& chip) { return Eq(std::cref(chip)); });

  EXPECT_THAT(actual_chips, ElementsAreArray(matchers));
}

TEST_F(ActionChipsHandlerTest, ActionChipVisbilityChanged) {
  // Set visibility to false, and this causes no call to OnActionChipsChanged.
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(0);
  profile_->GetPrefs()->SetBoolean(prefs::kNtpToolChipsVisible, false);
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Ensure `OnActionChipsChanged` is called when visibility changes to true.
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(1);
  profile_->GetPrefs()->SetBoolean(prefs::kNtpToolChipsVisible, true);
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
}

TEST_F(ActionChipsHandlerTest, DoesNotRetrieveOrRecordMetricsWhenIneligible) {
  base::OnceCallback<void(std::vector<ActionChipPtr>)> in_flight_callback;
  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(
          [&in_flight_callback](
              base::optional_ref<const tabs::TabInterface>,
              base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
            in_flight_callback = std::move(callback);
          });
  handler().StartActionChipsRetrieval();
  ASSERT_TRUE(in_flight_callback);
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  // Profile loses eligibility at runtime.
  ON_CALL(*mock_aim_service_, IsAimEligible()).WillByDefault(Return(false));
  ON_CALL(*mock_aim_service_, IsFuseboxEligible()).WillByDefault(Return(false));

  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .Times(0);
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(0);

  // In-flight callback from before becoming ineligible is dropped without
  // recording metrics.
  std::move(in_flight_callback)
      .Run(MakeActionChipsVector(
          MakeActionChip(CreateStaticDeepSearchChip()),
          MakeActionChip(CreateStaticImageGenerationChip())));

  // Subsequent Mojo calls and tab-strip refreshes are also suppressed.
  handler().StartActionChipsRetrieval();
  AddTab(GURL("https://www.example.com"), u"Example Tab");
  tab_strip_model_fixture_->Activate(/*index=*/0);
  page_.FlushForTesting();

  histogram_tester_.ExpectTotalCount("NewTabPage.ActionChips.Shown2", 0);
  histogram_tester_.ExpectTotalCount("NewTabPage.ActionChips.AnyShown", 0);
  histogram_tester_.ExpectTotalCount(
      "NewTabPage.ActionChips.Handler.ActionChipsRetrievalLatency", 0);
}

TEST_F(ActionChipsHandlerTest,
       MojoStartActionChipsRetrievalBypassesUrlThrottleOnRemount) {
  AddTab(GURL("https://www.example.com"), u"Example Tab");

  // 1. An observer refresh (`OnTabStripModelChanged`) caches the current tab
  // URL.
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(1);
  tab_strip_model_fixture_->Activate(/*index=*/0);
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  // 2. A subsequent mount/remount Mojo `StartActionChipsRetrieval()` call from
  // `connectedCallback()` for the same URL is not throttled.
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(1);
  handler().StartActionChipsRetrieval();
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  // 3. Repeated Mojo remount calls for the same URL still receive chips.
  EXPECT_CALL(page_, OnActionChipsChanged(_)).Times(1);
  handler().StartActionChipsRetrieval();
  page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);
}

TEST_F(ActionChipsHandlerTest, SetActionChipsVisibility) {
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kNtpToolChipsVisible));
  handler().SetActionChipsVisibility(false);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(prefs::kNtpToolChipsVisible));
  handler().SetActionChipsVisibility(true);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kNtpToolChipsVisible));
}

TEST_F(ActionChipsHandlerTest, NullBrowserWindowInterface) {
  // Replace the real browser_window_interface with a null one.
  webui::SetBrowserWindowInterface(web_contents(), nullptr);

  auto mock_action_chips_generator =
      std::make_unique<MockActionChipsGenerator>();
  // Re-create the handler this time with no browser_window_interface.
  // This should not crash.
  auto handler_without_bwi = std::make_unique<FakeActionChipsHandler>(
      mojo::PendingReceiver<action_chips::mojom::ActionChipsHandler>(),
      mojo::PendingRemote<Page>(), profile_.get(), web_ui_->GetWebContents(),
      std::move(mock_action_chips_generator));
}

TEST_F(ActionChipsHandlerTest,
       SwitchBrowserWindowInterfaceTriggersRetrievalWithoutTab) {
  TabStripModelFixture second_tab_strip_fixture(profile_.get());

  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(
          [](base::optional_ref<const tabs::TabInterface> tab,
             base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
            EXPECT_FALSE(tab.has_value());
            std::move(callback).Run({});
          });

  webui::SetBrowserWindowInterface(
      web_contents(), second_tab_strip_fixture.browser_window_interface());

  EXPECT_EQ(1, TabStripModelObserver::CountObservedModels(&handler()));
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  EXPECT_CALL(*mock_action_chips_generator_, GenerateActionChips(_, _))
      .WillOnce(
          [](base::optional_ref<const tabs::TabInterface> tab,
             base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
            ASSERT_TRUE(tab.has_value());
            EXPECT_EQ(GURL("https://www.example.com"),
                      tab->GetContents()->GetLastCommittedURL());
            std::move(callback).Run({});
          });
  second_tab_strip_fixture.AddTab(GURL("https://www.example.com"), u"Example");
  testing::Mock::VerifyAndClearExpectations(mock_action_chips_generator_);

  webui::SetBrowserWindowInterface(web_contents(), nullptr);
}

TEST_F(ActionChipsHandlerTest, NavigateToAimOpensCorrectUrl) {
  TestWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_.get());
  TemplateURLData data;
  data.SetShortName(u"google");
  data.SetKeyword(u"google");
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL* turl =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(turl);

  handler().NavigateToAim("test query", 0,
                          searchbox::mojom::ActionModifiers::New());

  ASSERT_TRUE(delegate.last_open_url_params());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            delegate.last_open_url_params()->disposition);
  EXPECT_TRUE(
      ui::PageTransitionCoreTypeIs(delegate.last_open_url_params()->transition,
                                   ui::PAGE_TRANSITION_GENERATED));

  const GURL& opened_url = delegate.last_open_url_params()->url;
  EXPECT_TRUE(opened_url.is_valid());
  EXPECT_THAT(opened_url.query(),
              testing::HasSubstr("source=chrome.crn.ntpac"));
  EXPECT_THAT(opened_url.query(), testing::HasSubstr("test+query"));
  EXPECT_THAT(opened_url.query(), testing::HasSubstr("aep=198"));

  web_contents()->SetDelegate(nullptr);
}

TEST_F(ActionChipsHandlerTest, NavigateToAimWithDisposition) {
  TestWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile_.get());
  TemplateURLData data;
  data.SetShortName(u"foo.com");
  data.SetURL("http://foo.com/url?bar={searchTerms}");
  TemplateURL* turl =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(turl);

  // Simulate a middle click.
  handler().NavigateToAim("test query", 1,
                          searchbox::mojom::ActionModifiers::New());

  ASSERT_TRUE(delegate.last_open_url_params());
  // A middle click without modifiers maps to NEW_BACKGROUND_TAB.
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
            delegate.last_open_url_params()->disposition);

  web_contents()->SetDelegate(nullptr);
}

}  // namespace
