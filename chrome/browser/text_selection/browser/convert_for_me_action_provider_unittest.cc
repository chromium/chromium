// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/convert_for_me_action_provider.h"

#include <stdint.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "url/gurl.h"

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/views/layout/layout_provider.h"
#endif

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS) && \
    BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/files_request_handler.h"
#include "chrome/browser/enterprise/connectors/analysis/page_print_request_handler.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/policy/core/common/cloud/dm_token.h"
#endif

namespace text_selection {
namespace {

using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

base::Time MakeUtcTime(int year, int month, int day, int hour, int minute) {
  base::Time::Exploded exploded = {};
  exploded.year = year;
  exploded.month = month;
  exploded.day_of_month = day;
  exploded.hour = hour;
  exploded.minute = minute;
  base::Time time;
  CHECK(base::Time::FromUTCExploded(exploded, &time));
  return time;
}

class PrivacyRecordingTestClipboard : public ui::TestClipboard {
 public:
  void WritePortableAndPlatformRepresentations(
      ui::ClipboardBuffer buffer,
      const ObjectMap& objects,
      const std::vector<RawData>& raw_objects,
      std::vector<ui::Clipboard::PlatformRepresentation>
          platform_representations,
      std::unique_ptr<ui::DataTransferEndpoint> data_src,
      uint32_t privacy_types) override {
    last_privacy_types_ = privacy_types;
    ++write_count_;
    ui::TestClipboard::WritePortableAndPlatformRepresentations(
        buffer, objects, raw_objects, std::move(platform_representations),
        std::move(data_src), privacy_types);
  }

  uint32_t last_privacy_types() const { return last_privacy_types_; }
  int write_count() const { return write_count_; }

 private:
  uint32_t last_privacy_types_ = ui::Clipboard::PrivacyTypes::kNone;
  int write_count_ = 0;
};

// Initialized before `ChromeRenderViewHostTestHarness` constructs
// `content::BrowserTaskEnvironment` (and destroyed after it) to avoid TSan
// races with ThreadPool reads of `base::FeatureList`.
class ScopedFeatureListHolder {
 protected:
  explicit ScopedFeatureListHolder(
      const std::vector<base::test::FeatureRef>& enabled_features) {
    scoped_feature_list_.InitWithFeatures(enabled_features, {});
  }

 private:
  content::test::ScopedPrerenderFeatureList prerender_feature_list_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ConvertForMeActionProviderTest : public ScopedFeatureListHolder,
                                       public ChromeRenderViewHostTestHarness {
 public:
  explicit ConvertForMeActionProviderTest(
      const std::vector<base::test::FeatureRef>& enabled_features =
          {features::kTextSelectionActions})
      : ScopedFeatureListHolder(enabled_features) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    auto clipboard = std::make_unique<PrivacyRecordingTestClipboard>();
    test_clipboard_ = clipboard.get();
    ui::Clipboard::SetClipboardForCurrentThread(std::move(clipboard));
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    data_controls::GetLastReplacedClipboardData() = {};
#endif
  }

  void TearDown() override {
    ChromeRenderViewHostTestHarness::TearDown();
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    data_controls::GetLastReplacedClipboardData() = {};
#endif
    test_clipboard_ = nullptr;
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

 protected:
  std::unique_ptr<tabs::MockTabInterface> MakeTab(
      Profile* tab_profile,
      content::WebContents* contents = nullptr) {
    auto tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*tab, GetProfile()).WillByDefault(Return(tab_profile));
    ON_CALL(*tab, GetContents())
        .WillByDefault(Return(contents ? contents : web_contents()));
    return tab;
  }

  PrivacyRecordingTestClipboard* test_clipboard() { return test_clipboard_; }

  std::u16string ReadClipboardText() const {
    return ui::clipboard_test_util::ReadText(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /*data_dst=*/nullptr);
  }

  content::ClipboardEndpoint GetSourceClipboardEndpoint() const {
    base::test::TestFuture<content::ClipboardEndpoint> source_future;
    content::GetSourceClipboardEndpoint(/*data_dst=*/nullptr,
                                        ui::ClipboardBuffer::kCopyPaste,
                                        source_future.GetCallback());
    return source_future.Get();
  }

 private:
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  views::LayoutProvider layout_provider_;
#endif
  raw_ptr<PrivacyRecordingTestClipboard> test_clipboard_ = nullptr;
};

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS) && \
    BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
class ConvertForMeActionProviderContentAnalysisTest
    : public ConvertForMeActionProviderTest {
 public:
  ConvertForMeActionProviderContentAnalysisTest()
      : ConvertForMeActionProviderTest(
            {features::kTextSelectionActions,
             enterprise_connectors::kContentAnalysisClipboardCopy}) {}

  void SetUp() override {
    ConvertForMeActionProviderTest::SetUp();
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
    enterprise_connectors::test::SetAnalysisConnector(
        profile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::DATA_COPIED,
        R"({
          "service_provider": "google",
          "enable": [{"url_list": ["*"], "tags": ["dlp"]}],
          "block_until_verdict": 1,
          "minimum_data_size": 1
        })");
  }

  void TearDown() override {
    ConvertForMeActionProviderTest::TearDown();
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
    enterprise_connectors::FilesRequestHandler::ResetFactoryForTesting();
    enterprise_connectors::PagePrintRequestHandler::ResetFactoryForTesting();
    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  }

 protected:
  static enterprise_connectors::test::FakeContentAnalysisDelegate::
      StatusCallback
      MakeAllowStatus() {
    return base::BindRepeating([](const std::string&, const base::FilePath&) {
      return enterprise_connectors::test::FakeContentAnalysisDelegate::
          SuccessfulResponse({"dlp"});
    });
  }

  static enterprise_connectors::test::FakeContentAnalysisDelegate::
      StatusCallback
      MakeBlockStatus() {
    return base::BindRepeating([](const std::string&, const base::FilePath&) {
      return enterprise_connectors::test::FakeContentAnalysisDelegate::
          DlpResponse(
              enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS,
              "dlp",
              enterprise_connectors::ContentAnalysisResponse::Result::
                  TriggeredRule::BLOCK);
    });
  }

  std::u16string RunAsyncScanOnFrame(
      ConvertForMeActionProvider& provider,
      tabs::MockTabInterface& tab,
      const ClassifiedSelection& selection,
      enterprise_connectors::test::FakeContentAnalysisDelegate::StatusCallback
          status_callback,
      content::RenderFrameHost* target_frame,
      base::OnceClosure while_pending) {
    base::test::TestFuture<void> scan_completed;
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            scan_completed.GetRepeatingCallback(), std::move(status_callback),
            "dm_token"));

    provider.ExecuteAction(tab, *target_frame, selection);
    const std::u16string scanning_placeholder = ReadClipboardText();
    EXPECT_FALSE(scan_completed.IsReady());
    EXPECT_FALSE(scanning_placeholder.empty());
    EXPECT_NE(scanning_placeholder, u"6:00\u202FAM PST");
    if (while_pending) {
      std::move(while_pending).Run();
    }

    EXPECT_TRUE(scan_completed.Wait());
    return scanning_placeholder;
  }

  std::u16string RunAsyncScan(
      ConvertForMeActionProvider& provider,
      tabs::MockTabInterface& tab,
      const ClassifiedSelection& selection,
      enterprise_connectors::test::FakeContentAnalysisDelegate::StatusCallback
          status_callback,
      const GURL& subframe_url,
      const char* subframe_name,
      bool detach_before_verdict,
      content::RenderFrameHost** out_subframe = nullptr) {
    content::RenderFrameHost* subframe =
        content::NavigationSimulator::NavigateAndCommitFromDocument(
            subframe_url, content::RenderFrameHostTester::For(main_rfh())
                              ->AppendChild(subframe_name));
    EXPECT_NE(subframe, nullptr);
    if (!subframe) {
      return {};
    }
    if (out_subframe) {
      *out_subframe = subframe;
    }
    base::OnceClosure while_pending;
    if (detach_before_verdict) {
      while_pending = base::BindOnce(
          [](content::RenderFrameHost* frame) {
            content::RenderFrameHostTester::For(frame)->Detach();
          },
          subframe);
    }
    return RunAsyncScanOnFrame(provider, tab, selection,
                               std::move(status_callback), subframe,
                               std::move(while_pending));
  }
};
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS) &&
        // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

TEST_F(ConvertForMeActionProviderTest,
       FormatsForeignTimezoneForWinterSummerDstAndLeapDay) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());

  EXPECT_THAT(provider.GetEligibleCategories(*tab),
              UnorderedElementsAre(SelectionCategory::kForeignTimezone));

  // Winter PST (UTC-8): 2026-01-15 14:00:00Z -> 6:00 AM PST (ICU emits U+202F
  // narrow no-break space before AM/PM in en_US).
  const ClassifiedSelection winter(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});
  std::optional<SelectionAction> winter_action =
      provider.BuildAction(*tab, winter);
  ASSERT_TRUE(winter_action.has_value());
  EXPECT_EQ(winter_action->pill_label, u"6:00\u202FAM PST \u00B7 Copy");
  EXPECT_EQ(winter_action->menu_label, u"Copy 6:00\u202FAM PST");
  EXPECT_EQ(winter_action->accessible_name, u"Copy 6:00\u202FAM PST");
  EXPECT_EQ(&winter_action->provider.get(), &provider);

  // Summer PDT (UTC-7): 2026-07-15 14:00:00Z -> 7:00 AM PDT.
  const ClassifiedSelection summer(
      u"4:00 PM CEST", ForeignTimezoneData{MakeUtcTime(2026, 7, 15, 14, 0), 0});
  std::optional<SelectionAction> summer_action =
      provider.BuildAction(*tab, summer);
  ASSERT_TRUE(summer_action.has_value());
  EXPECT_EQ(summer_action->pill_label, u"7:00\u202FAM PDT \u00B7 Copy");
  EXPECT_EQ(summer_action->menu_label, u"Copy 7:00\u202FAM PDT");

  // Leap day (2024-02-29): accepted and converted accurately.
  std::optional<SelectionAction> leap_action = provider.BuildAction(
      *tab, ClassifiedSelection(
                u"3:00 PM CET",
                ForeignTimezoneData{MakeUtcTime(2024, 2, 29, 14, 0), 0}));
  ASSERT_TRUE(leap_action.has_value());
  EXPECT_EQ(leap_action->pill_label, u"6:00\u202FAM PST \u00B7 Copy");

  // DST fall-back repeated hour (2026-11-01): 08:30Z is 1:30 AM PDT while
  // 09:30Z is 1:30 AM PST.
  std::optional<SelectionAction> pre_fallback = provider.BuildAction(
      *tab, ClassifiedSelection(
                u"08:30 UTC",
                ForeignTimezoneData{MakeUtcTime(2026, 11, 1, 8, 30), 0}));
  ASSERT_TRUE(pre_fallback.has_value());
  EXPECT_EQ(pre_fallback->pill_label, u"1:30\u202FAM PDT \u00B7 Copy");

  std::optional<SelectionAction> post_fallback = provider.BuildAction(
      *tab, ClassifiedSelection(
                u"09:30 UTC",
                ForeignTimezoneData{MakeUtcTime(2026, 11, 1, 9, 30), 0}));
  ASSERT_TRUE(post_fallback.has_value());
  EXPECT_EQ(post_fallback->pill_label, u"1:30\u202FAM PST \u00B7 Copy");

  // East Coast EST (UTC-5): 2026-01-15 14:00:00Z -> 9:00 AM EST.
  {
    base::test::ScopedRestoreDefaultTimezone ny_tz("America/New_York");
    std::optional<SelectionAction> ny_action =
        provider.BuildAction(*tab, winter);
    ASSERT_TRUE(ny_action.has_value());
    EXPECT_EQ(ny_action->pill_label, u"9:00\u202FAM EST \u00B7 Copy");
  }

  // 24-hour locale (`de_DE` in `Europe/Berlin`, CET = UTC+1): 14:00Z -> 15:00.
  {
    base::i18n::ScopedDefaultIcuLocale de_locale(
        base::i18n::GetKnownLanguageTag("de-DE"));
    base::test::ScopedRestoreDefaultTimezone berlin_tz("Europe/Berlin");
    std::optional<SelectionAction> de_action =
        provider.BuildAction(*tab, winter);
    ASSERT_TRUE(de_action.has_value());
    EXPECT_TRUE(de_action->pill_label.starts_with(u"15:00 "));
    EXPECT_TRUE(de_action->pill_label.ends_with(u" \u00B7 Copy"));
  }
}

TEST_F(ConvertForMeActionProviderTest,
       FormatsForeignTimezoneDayRolloverSuffixes) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  NavigateAndCommit(GURL("https://example.com/schedule"));

  struct RolloverCase {
    std::string_view name;
    const char* local_timezone;
    base::Time utc_time;
    int local_day_offset;
    std::u16string_view expected_display;
    std::u16string_view expected_accessible;
    std::u16string_view expected_clipboard;
    bool verify_clipboard;
  };

  const RolloverCase cases[] = {
      {"same_day", "America/Los_Angeles", MakeUtcTime(2026, 1, 15, 14, 0), 0,
       u"6:00\u202FAM PST", u"6:00\u202FAM PST", u"6:00\u202FAM PST",
       /*verify_clipboard=*/false},
      {"previous_day", "America/Los_Angeles", MakeUtcTime(2026, 1, 15, 1, 0),
       -1, u"5:00\u202FPM PST (-1d)", u"5:00\u202FPM PST, previous day",
       u"5:00\u202FPM PST", /*verify_clipboard=*/true},
      {"next_day", "Europe/London", MakeUtcTime(2026, 1, 16, 7, 0), 1,
       u"7:00\u202FAM GMT+0 (+1d)", u"7:00\u202FAM GMT+0, next day",
       u"7:00\u202FAM GMT+0", /*verify_clipboard=*/true},
      {"idl_minus_two_days", "America/Los_Angeles",
       MakeUtcTime(2026, 1, 15, 1, 0), -2, u"5:00\u202FPM PST (-2d)",
       u"5:00\u202FPM PST, 2 days earlier", u"5:00\u202FPM PST",
       /*verify_clipboard=*/true},
      {"idl_plus_two_days", "Europe/London", MakeUtcTime(2026, 1, 16, 7, 0), 2,
       u"7:00\u202FAM GMT+0 (+2d)", u"7:00\u202FAM GMT+0, 2 days later",
       u"7:00\u202FAM GMT+0", /*verify_clipboard=*/true},
  };

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());

  for (const RolloverCase& tc : cases) {
    SCOPED_TRACE(tc.name);
    base::test::ScopedRestoreDefaultTimezone scoped_tz(tc.local_timezone);

    const ClassifiedSelection selection(
        u"10:00 AM JST", ForeignTimezoneData{tc.utc_time, tc.local_day_offset});
    std::optional<SelectionAction> action =
        provider.BuildAction(*tab, selection);
    ASSERT_TRUE(action.has_value());

    EXPECT_EQ(action->pill_label,
              base::StrCat({tc.expected_display, u" \u00B7 Copy"}));
    EXPECT_EQ(action->menu_label,
              base::StrCat({u"Copy ", tc.expected_display}));
    EXPECT_EQ(action->accessible_name,
              base::StrCat({u"Copy ", tc.expected_accessible}));

    if (tc.verify_clipboard) {
      {
        ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
        writer.WriteText(u"sentinel");
      }
      provider.ExecuteAction(*tab, *main_rfh(), selection);
      ASSERT_TRUE(base::test::RunUntil(
          [&]() { return ReadClipboardText() == tc.expected_clipboard; }));
    }
  }
}

TEST_F(ConvertForMeActionProviderTest,
       RejectsInvalidPayloadsAndUnsupportedCategories) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> regular_tab = MakeTab(profile());

  // Null/infinite UTC timestamps and out-of-range local day offsets fail
  // closed instead of fabricating a local time or wrong calendar date.
  const base::Time valid_utc = MakeUtcTime(2026, 1, 15, 14, 0);
  const ForeignTimezoneData invalid_payloads[] = {
      ForeignTimezoneData{},
      ForeignTimezoneData{base::Time::Min(), 0},
      ForeignTimezoneData{base::Time::Max(), 0},
      ForeignTimezoneData{valid_utc, -3},
      ForeignTimezoneData{valid_utc, 3},
      ForeignTimezoneData{valid_utc, std::numeric_limits<int>::min()},
      ForeignTimezoneData{valid_utc, std::numeric_limits<int>::max()},
  };
  for (const ForeignTimezoneData& payload : invalid_payloads) {
    EXPECT_EQ(provider.BuildAction(
                  *regular_tab, ClassifiedSelection(u"3:00 PM CET", payload)),
              std::nullopt);
  }

  // Unsupported categories yield nullopt.
  EXPECT_EQ(provider.BuildAction(
                *regular_tab,
                ClassifiedSelection(u"180°C", MeasurementUnitData{u"356°F"})),
            std::nullopt);
  EXPECT_EQ(provider.BuildAction(
                *regular_tab, ClassifiedSelection(
                                  u"1600 Amphitheatre Pkwy",
                                  StreetAddressData{"1600 Amphitheatre Pkwy"})),
            std::nullopt);

  // Incognito profiles remain eligible for pure on-device conversions.
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<tabs::MockTabInterface> otr_tab = MakeTab(otr_profile);
  EXPECT_THAT(provider.GetEligibleCategories(*otr_tab),
              UnorderedElementsAre(SelectionCategory::kForeignTimezone));
  EXPECT_TRUE(
      provider
          .BuildAction(*otr_tab, ClassifiedSelection(
                                     u"3:00 PM CET",
                                     ForeignTimezoneData{
                                         MakeUtcTime(2026, 1, 15, 14, 0), 0}))
          .has_value());
}

TEST(ConvertForMeActionProviderFlagTest,
     EmptyCategoriesWhenForeignTimezoneParamDisabled) {
  base::test::ScopedFeatureList disable_param;
  disable_param.InitAndEnableFeatureWithParameters(
      features::kTextSelectionActions,
      {{features::kEnableForeignTimezone.name, "false"}});
  ConvertForMeActionProvider provider;
  tabs::MockTabInterface tab;
  EXPECT_THAT(provider.GetEligibleCategories(tab), IsEmpty());
}

TEST(ConvertForMeActionProviderFlagTest,
     EmptyCategoriesWhenMasterFeatureDisabled) {
  base::test::ScopedFeatureList disable_master;
  disable_master.InitAndDisableFeature(features::kTextSelectionActions);
  ConvertForMeActionProvider provider;
  tabs::MockTabInterface tab;
  EXPECT_THAT(provider.GetEligibleCategories(tab), IsEmpty());
}

TEST_F(ConvertForMeActionProviderTest,
       ExecuteActionCopiesConvertedTimeWithFrameSourceAttribution) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  const GURL page_url("https://example.com/schedule");
  NavigateAndCommit(page_url);

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  provider.ExecuteAction(*tab, *main_rfh(), selection);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"6:00\u202FAM PST"; }));
  EXPECT_EQ(test_clipboard()->last_privacy_types(),
            static_cast<uint32_t>(ui::Clipboard::PrivacyTypes::kNone));

  const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
  EXPECT_EQ(source.browser_context(), profile());
  EXPECT_EQ(source.render_frame_host(), web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(source.data_transfer_endpoint().has_value());
  ASSERT_TRUE(source.data_transfer_endpoint()->IsUrlType());
  EXPECT_EQ(*source.data_transfer_endpoint()->GetURL(), page_url);
  EXPECT_FALSE(source.data_transfer_endpoint()->off_the_record());
}

TEST_F(ConvertForMeActionProviderTest,
       ExecuteActionMarksIncognitoClipboardAsOffTheRecord) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  const GURL page_url("https://private.example/schedule");
  content::WebContentsTester::For(otr_contents.get())
      ->NavigateAndCommit(page_url);

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> otr_tab =
      MakeTab(otr_profile, otr_contents.get());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  provider.ExecuteAction(*otr_tab, *otr_contents->GetPrimaryMainFrame(),
                         selection);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"6:00\u202FAM PST"; }));

  const uint32_t expected_privacy =
      ui::Clipboard::PrivacyTypes::kNoLocalClipboardHistory |
      ui::Clipboard::PrivacyTypes::kNoCloudClipboard;
  EXPECT_EQ(test_clipboard()->last_privacy_types() & expected_privacy,
            expected_privacy);

  const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
  EXPECT_EQ(source.browser_context(), otr_profile);
  ASSERT_TRUE(source.data_transfer_endpoint().has_value());
  EXPECT_TRUE(source.data_transfer_endpoint()->off_the_record());
}

TEST_F(ConvertForMeActionProviderTest,
       ExecuteActionAttributesCrossOriginSubframe) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  const GURL main_url("https://outer.example/page");
  const GURL iframe_url("https://iframe.example/widget");
  NavigateAndCommit(main_url);
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          iframe_url, content::RenderFrameHostTester::For(main_rfh())
                          ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  provider.ExecuteAction(*tab, *subframe, selection);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"6:00\u202FAM PST"; }));

  const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
  EXPECT_EQ(source.render_frame_host(), subframe);
  ASSERT_TRUE(source.data_transfer_endpoint().has_value());
  ASSERT_TRUE(source.data_transfer_endpoint()->IsUrlType());
  EXPECT_EQ(*source.data_transfer_endpoint()->GetURL(), main_url);
}

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
TEST_F(ConvertForMeActionProviderTest,
       ExecuteActionRespectsEnterpriseDataControlsBlockWarnAndReplacement) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  NavigateAndCommit(GURL("https://blocked.example/schedule"));
  data_controls::SetDataControls(profile()->GetPrefs(), {R"({
        "sources": {
          "urls": ["blocked.example"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"prior clipboard value");
  }

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  // Source-only BLOCK leaves the existing OS clipboard untouched rather than
  // overwriting it with empty text.
  const int writes_before_block = test_clipboard()->write_count();
  provider.ExecuteAction(*tab, *main_rfh(), selection);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(test_clipboard()->write_count(), writes_before_block);
  EXPECT_EQ(ReadClipboardText(), u"prior clipboard value");

  // Source-only WARN without a `WebContentsModalDialogManager` (non-bypassed)
  // also leaves the existing OS clipboard untouched.
  // TODO(b/592313595): Add a `browser_tests` case covering interactive WARN
  // bypass combined with `block_until_verdict: 1` (via
  // `DesktopDataControlsDialogTestHelper`) and stale-clipboard gating when
  // unifying with `enterprise_data_protection::CopyTextToClipboard()`.
  data_controls::SetDataControls(profile()->GetPrefs(), {R"({
        "sources": {
          "urls": ["blocked.example"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ]
      })"});
  provider.ExecuteAction(*tab, *main_rfh(), selection);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(test_clipboard()->write_count(), writes_before_block);
  EXPECT_EQ(ReadClipboardText(), u"prior clipboard value");

  // OS-clipboard BLOCK writes the policy replacement warning to the OS
  // clipboard while preserving the converted value in
  // `LastReplacedClipboardData` for managed Chrome-to-Chrome paste.
  data_controls::SetDataControls(profile()->GetPrefs(), {R"({
        "sources": {
          "urls": ["blocked.example"]
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  provider.ExecuteAction(*tab, *main_rfh(), selection);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() != u"prior clipboard value"; }));
  const std::u16string os_clipboard_text = ReadClipboardText();
  EXPECT_FALSE(os_clipboard_text.empty());
  EXPECT_NE(os_clipboard_text, u"6:00\u202FAM PST");
  EXPECT_EQ(
      data_controls::GetLastReplacedClipboardData().clipboard_paste_data.text,
      u"6:00\u202FAM PST");

  // Navigating to an unblocked origin on the same profile allows the copy.
  NavigateAndCommit(GURL("https://allowed.example/schedule"));
  provider.ExecuteAction(*tab, *main_rfh(), selection);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"6:00\u202FAM PST"; }));
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
TEST_F(ConvertForMeActionProviderContentAnalysisTest,
       ExecuteActionAsyncPolicyCheckHandlesActiveAndDetachedFrames) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  const GURL main_url("https://outer.example/page");
  NavigateAndCommit(main_url);
  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  // Active subframe allowed: replaces the scanning placeholder and preserves
  // subframe source attribution.
  {
    content::RenderFrameHost* subframe = nullptr;
    RunAsyncScan(provider, *tab, selection, MakeAllowStatus(),
                 GURL("https://iframe.example/active"), "sub_active_allow",
                 /*detach_before_verdict=*/false, &subframe);
    EXPECT_EQ(ReadClipboardText(), u"6:00\u202FAM PST");
    EXPECT_EQ(GetSourceClipboardEndpoint().render_frame_host(), subframe);
  }

  // Detached subframe allowed: still replaces the scanning placeholder without
  // attributing the detached RFH.
  {
    RunAsyncScan(provider, *tab, selection, MakeAllowStatus(),
                 GURL("https://iframe.example/a"), "sub_allow",
                 /*detach_before_verdict=*/true);
    EXPECT_EQ(ReadClipboardText(), u"6:00\u202FAM PST");

    const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
    EXPECT_EQ(source.render_frame_host(), nullptr);
    ASSERT_TRUE(source.data_transfer_endpoint().has_value());
    ASSERT_TRUE(source.data_transfer_endpoint()->IsUrlType());
    EXPECT_EQ(*source.data_transfer_endpoint()->GetURL(), main_url);
  }

  // Detached subframe blocked with replacement text: flushes replacement text
  // so `LastReplacedClipboardDataObserver` clears staged data.
  {
    const int writes_before = test_clipboard()->write_count();
    const std::u16string scanning_placeholder =
        RunAsyncScan(provider, *tab, selection, MakeBlockStatus(),
                     GURL("https://iframe.example/b"), "sub_block",
                     /*detach_before_verdict=*/true);
    EXPECT_GT(test_clipboard()->write_count(), writes_before + 1);
    const std::u16string blocked_text = ReadClipboardText();
    EXPECT_FALSE(blocked_text.empty());
    EXPECT_NE(blocked_text, scanning_placeholder);
    EXPECT_NE(blocked_text, u"6:00\u202FAM PST");
    EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
              data_controls::CopyRestrictionLevel::kBlocked);

    const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
    EXPECT_EQ(source.render_frame_host(), nullptr);
    ASSERT_TRUE(source.data_transfer_endpoint().has_value());
    ASSERT_TRUE(source.data_transfer_endpoint()->IsUrlType());
    EXPECT_EQ(*source.data_transfer_endpoint()->GetURL(), main_url);
  }
}

TEST_F(ConvertForMeActionProviderContentAnalysisTest,
       ExecuteActionAsyncPolicyCheckPreservesBfcacheAttribution) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("en-US"));
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");

  NavigateAndCommit(GURL("https://outer.example/page"));
  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  const ClassifiedSelection selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  content::RenderFrameHost* original_rfh = main_rfh();
  content::WeakDocumentPtr original_doc = original_rfh->GetWeakDocumentPtr();
  RunAsyncScanOnFrame(
      provider, *tab, selection, MakeAllowStatus(), original_rfh,
      base::BindOnce(
          [](content::WebContents* contents) {
            content::NavigationSimulator::NavigateAndCommitFromBrowser(
                contents, GURL("https://other.example/next"));
          },
          base::Unretained(web_contents())));
  ASSERT_EQ(original_doc.AsRenderFrameHostIfValid(), original_rfh);
  ASSERT_EQ(original_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  EXPECT_EQ(ReadClipboardText(), u"6:00\u202FAM PST");
  const content::ClipboardEndpoint source = GetSourceClipboardEndpoint();
  EXPECT_EQ(source.render_frame_host(), original_rfh);
  EXPECT_EQ(source.browser_context(), profile());
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

TEST_F(ConvertForMeActionProviderTest,
       ExecuteActionIgnoresInvalidPayloadAndInactiveFrame) {
  NavigateAndCommit(GURL("https://example.com/schedule"));

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"existing clipboard text");
  }
  const int writes_before = test_clipboard()->write_count();

  ConvertForMeActionProvider provider;
  std::unique_ptr<tabs::MockTabInterface> tab = MakeTab(profile());
  provider.ExecuteAction(
      *tab, *main_rfh(),
      ClassifiedSelection(u"3:00 PM CET", ForeignTimezoneData{}));
  provider.ExecuteAction(
      *tab, *main_rfh(),
      ClassifiedSelection(u"180°C", MeasurementUnitData{u"356°F"}));

  const ClassifiedSelection valid_selection(
      u"3:00 PM CET", ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14, 0), 0});

  // Null `WebContents` on `source_tab` must not write to the clipboard.
  tabs::MockTabInterface null_contents_tab;
  ON_CALL(null_contents_tab, GetContents()).WillByDefault(Return(nullptr));
  provider.ExecuteAction(null_contents_tab, *main_rfh(), valid_selection);

  // Frame belonging to a different `WebContents` must not write to the
  // clipboard.
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      other_contents.get(), GURL("https://other-tab.example/schedule"));
  provider.ExecuteAction(*tab, *other_contents->GetPrimaryMainFrame(),
                         valid_selection);

  // Inactive / non-primary prerender frames must not write to the clipboard.
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  content::RenderFrameHost* prerender_rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(
              GURL("https://example.com/prerender"));
  ASSERT_NE(prerender_rfh, nullptr);
  ASSERT_FALSE(prerender_rfh->IsActive());
  ASSERT_FALSE(prerender_rfh->GetPage().IsPrimary());
  provider.ExecuteAction(*tab, *prerender_rfh, valid_selection);

  // BFCached (inactive) frames must not initiate a clipboard write.
  if (content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    content::RenderFrameHost* original_rfh = main_rfh();
    const content::WeakDocumentPtr original_doc =
        original_rfh->GetWeakDocumentPtr();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://other.example/schedule"));
    ASSERT_EQ(original_doc.AsRenderFrameHostIfValid(), original_rfh);
    ASSERT_EQ(original_rfh->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kInBackForwardCache);
    provider.ExecuteAction(*tab, *original_rfh, valid_selection);
  }

  EXPECT_EQ(test_clipboard()->write_count(), writes_before);
  EXPECT_EQ(ReadClipboardText(), u"existing clipboard text");
}

}  // namespace
}  // namespace text_selection
