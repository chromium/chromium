// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/features.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/data_transfer_policy/data_transfer_policy_controller.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/skia_util.h"
#include "url/gurl.h"
#if defined(TOOLKIT_VIEWS)
#include "ui/views/layout/layout_provider.h"
#endif

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
#include "base/run_loop.h"
#include "chrome/browser/enterprise/connectors/analysis/copy_warning_delegate_tracker.h"
#endif

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/files_request_handler.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#endif

namespace enterprise_data_protection {

namespace {

class PolicyControllerTest : public ui::DataTransferPolicyController {
 public:
  PolicyControllerTest() = default;
  ~PolicyControllerTest() override = default;

  MOCK_METHOD3(IsClipboardReadAllowed,
               bool(base::optional_ref<const ui::DataTransferEndpoint> data_src,
                    base::optional_ref<const ui::DataTransferEndpoint> data_dst,
                    const std::optional<size_t> size));

  MOCK_METHOD5(
      PasteIfAllowed,
      void(base::optional_ref<const ui::DataTransferEndpoint> data_src,
           base::optional_ref<const ui::DataTransferEndpoint> data_dst,
           std::variant<size_t, std::vector<base::FilePath>> pasted_content,
           content::RenderFrameHost* rfh,
           base::OnceCallback<void(bool)> callback));

  MOCK_METHOD4(DropIfAllowed,
               void(std::optional<ui::DataTransferEndpoint> data_src,
                    std::optional<ui::DataTransferEndpoint> data_dst,
                    std::optional<std::vector<ui::FileInfo>> filenames,
                    base::OnceClosure drop_cb));
};

ui::ClipboardMetadata CopyMetadata() {
  return {.size = 123, .format_type = ui::ClipboardFormatType::PlainTextType()};
}

content::ClipboardPasteData MakeClipboardPasteData(
    std::string text,
    std::string image,
    std::vector<base::FilePath> file_paths) {
  content::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = base::UTF8ToUTF16(text);
  clipboard_paste_data.png = std::vector<uint8_t>(image.begin(), image.end());
  clipboard_paste_data.file_paths = std::move(file_paths);
  return clipboard_paste_data;
}

class DataProtectionClipboardTest : public testing::Test {
 public:
  DataProtectionClipboardTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    EXPECT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test-user");
  }

  void SetUp() override {
    ui::TestClipboard::CreateForCurrentThread();
    // Flush any pending staged data left in `LastReplacedClipboardDataObserver`
    // by a prior test that did not commit a clipboard write.
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    data_controls::GetLastReplacedClipboardData() = {};
  }

  void TearDown() override {
#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::FilesRequestHandler::ResetFactoryForTesting();
    enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
#endif
    // Prevent unconsumed staged data from leaking into fixtures in other files
    // sharing the `unit_tests` process.
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    data_controls::GetLastReplacedClipboardData() = {};
  }

  content::WebContents* contents() {
    if (!web_contents_) {
      content::WebContents::CreateParams params(profile_);
      web_contents_ = content::WebContents::Create(params);
    }
    return web_contents_.get();
  }

  content::BrowserContext* browser_context() {
    return contents()->GetBrowserContext();
  }

  content::ClipboardEndpoint SourceEndpoint() {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(GURL("https://source.com")),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }),
        *contents()->GetPrimaryMainFrame());
  }

  content::ClipboardEndpoint NoBrowserContextSourceEndpoint() {
    return content::ClipboardEndpoint::ForOutsideChrome(
        ui::DataTransferEndpoint(GURL("https://source.com")));
  }

  content::ClipboardEndpoint DestinationEndpoint() {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(GURL("https://destination.com")),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }),
        *contents()->GetPrimaryMainFrame());
  }

  // A tab in a different profile than `contents()`.
  content::WebContents* other_profile_contents() {
    if (!other_profile_web_contents_) {
      content::WebContents::CreateParams params(
          profile_manager_.CreateTestingProfile("other-test-user"));
      other_profile_web_contents_ = content::WebContents::Create(params);
    }
    return other_profile_web_contents_.get();
  }

  content::ClipboardEndpoint OtherProfileDestinationEndpoint() {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(GURL("https://destination.com")),
        base::BindLambdaForTesting(
            [this]() { return other_profile_contents()->GetBrowserContext(); }),
        *other_profile_contents()->GetPrimaryMainFrame());
  }

  // Tracks `text` as having been replaced in the OS clipboard with
  // `restriction_level` for the current clipboard sequence number, as a copy
  // from a tab of `profile_` would, and returns the metadata of a paste of it.
  ui::ClipboardMetadata TrackReplacedClipboardText(
      std::u16string text,
      data_controls::CopyRestrictionLevel restriction_level) {
    content::ClipboardPasteData data;
    data.text = std::move(text);
    data_controls::LastReplacedClipboardDataObserver::GetInstance()
        ->AddDataToNextSeqno(std::move(data), restriction_level);
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    return {.size = 1234,
            .format_type = ui::ClipboardFormatType::PlainTextType(),
            .seqno = data_controls::GetLastReplacedClipboardData().seqno};
  }

  content::ClipboardEndpoint CopyEndpoint(GURL url) {
    return content::ClipboardEndpoint::ForFrame(
        ui::DataTransferEndpoint(std::move(url)),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }),
        *contents()->GetPrimaryMainFrame());
  }

  void ExpectDragAllowed(
      base::FunctionRef<void(content::DropData&)> setup_func) {
    content::DropData drop_data;
    setup_func(drop_data);
    EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));
  }

  content::ClipboardEndpoint ServiceWorkerEndpoint(GURL url) {
    return content::ClipboardEndpoint::ForServiceWorker(
        ui::DataTransferEndpoint(std::move(url)),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }));
  }

  // An endpoint with a BrowserContext but no tab that is NOT a service worker,
  // e.g. a tab that has yet to load. Policy checks stay skipped for these.
  content::ClipboardEndpoint NotLoadedTabEndpoint(GURL url) {
    return content::ClipboardEndpoint::ForUnloadedTab(
        ui::DataTransferEndpoint(std::move(url)),
        base::BindLambdaForTesting(
            [this]() { return contents()->GetBrowserContext(); }));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::WebContents> other_profile_web_contents_;
  base::test::ScopedFeatureList scoped_features_;
#if defined(TOOLKIT_VIEWS)
  std::unique_ptr<views::LayoutProvider> layout_provider_ =
      std::make_unique<views::LayoutProvider>();
#endif
};

using DataProtectionPasteIfAllowedByPolicyTest = DataProtectionClipboardTest;

using DataProtectionIsClipboardCopyAllowedByPolicyTest =
    DataProtectionClipboardTest;

class DataProtectionClipboardDistilledURLTest
    : public DataProtectionClipboardTest {
 public:
  void SetUp() override {
    DataProtectionClipboardTest::SetUp();
    scoped_features_.InitWithFeatures(
        {data_controls::kDataControlsSearchWith,
         enterprise_connectors::kContentAnalysisClipboardCopy},
        {});
    test_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);

    const GURL article_url("https://source.com/article.html");
    const GURL distiller_url =
        web_distiller::url_utils::GetDistillerViewUrlFromUrl(
            web_distiller::kWebDistillerScheme, article_url, "title");

    content::WebContentsTester::For(test_web_contents_.get())
        ->NavigateAndCommit(distiller_url);
  }

  void SetBlockCopyingFromSourceURLRule(bool machine_scope = true) {
    data_controls::SetDataControls(profile_->GetPrefs(),
                                   {
                                       R"({
        "sources": {
          "urls": ["source.com"]
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
    })"},
                                   machine_scope);
  }

  void SetWarnCopyingFromSourceURLRule() {
    data_controls::SetDataControls(profile_->GetPrefs(), {
                                                             R"({
        "sources": {
          "urls": ["source.com"]
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ]
      })"});
  }

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> test_web_contents_;
};

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
// Adds two iframes, focuses the second and returns an endpoint for the first.
content::ClipboardEndpoint InitiatingFrameEndpointWithSiblingFocused(
    content::WebContents* web_contents) {
  content::WebContentsTester::For(web_contents)
      ->NavigateAndCommit(GURL("https://main.com"));
  auto* main_frame =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame());
  content::RenderFrameHost* initiating_frame =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://initiating.com"),
          main_frame->AppendChild("initiating"));
  content::RenderFrameHost* sibling_frame =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://sibling.com"), main_frame->AppendChild("sibling"));
  content::FocusWebContentsOnFrame(web_contents, sibling_frame);

  return content::CreateClipboardEndpoint(*initiating_frame);
}

// Stores the frame URL chain of each request in `chain`. Reset the factory
// before `chain` goes out of scope.
void SetFrameUrlChainCapturingFactory(
    google::protobuf::RepeatedPtrField<std::string>& chain) {
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [&chain](
              content::WebContents* web_contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point) {
            auto delegate = enterprise_connectors::test::
                FakeContentAnalysisDelegate::Create(
                    base::DoNothing(),
                    base::BindRepeating(
                        [](const std::string&, const base::FilePath&) {
                          return enterprise_connectors::test::
                              FakeContentAnalysisDelegate::SuccessfulResponse(
                                  {"dlp"});
                        }),
                    "dm_token", web_contents, std::move(data),
                    std::move(callback), access_point);
            chain = delegate->frame_url_chain();
            return delegate;
          }));
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

}  // namespace

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       DataTransferPolicyController_NoController) {
  // Without a controller set up, the paste should be allowed through.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = DestinationEndpoint();
  ui::ClipboardMetadata metadata = {.size = 1234};
  EXPECT_FALSE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());
  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest, CachedPasteSource) {
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto cached_source = CacheFullPasteSource(source);
  auto destination = DestinationEndpoint();
  ui::ClipboardMetadata metadata = {.size = 1234};
  EXPECT_FALSE(
      IsPastePolicyCheckRequired(cached_source, destination, metadata));
  PasteIfAllowedByPolicy(cached_source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());
  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");
}

// The DataTransferPolicyController is not relevant / supported by Clank, and
// is thus disabled.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       DataTransferPolicyController_Allowed) {
  PolicyControllerTest policy_controller;
  EXPECT_CALL(policy_controller, PasteIfAllowed)
      .WillOnce(
          [](base::optional_ref<const ui::DataTransferEndpoint> data_src,
             base::optional_ref<const ui::DataTransferEndpoint> data_dst,
             std::variant<size_t, std::vector<base::FilePath>> pasted_content,
             content::RenderFrameHost* rfh,
             base::OnceCallback<void(bool)> callback) {
            std::move(callback).Run(true);
          });

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = DestinationEndpoint();
  ui::ClipboardMetadata metadata = {.size = 1234};
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  testing::Mock::VerifyAndClearExpectations(&policy_controller);
  auto paste_data = future.Get();
  EXPECT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"text");
  EXPECT_EQ(std::string(paste_data->png.begin(), paste_data->png.end()),
            "image");
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       DataTransferPolicyController_Blocked) {
  PolicyControllerTest policy_controller;
  EXPECT_CALL(policy_controller, PasteIfAllowed)
      .WillOnce(
          [](base::optional_ref<const ui::DataTransferEndpoint> data_src,
             base::optional_ref<const ui::DataTransferEndpoint> data_dst,
             std::variant<size_t, std::vector<base::FilePath>> pasted_content,
             content::RenderFrameHost* rfh,
             base::OnceCallback<void(bool)> callback) {
            std::move(callback).Run(false);
          });

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = DestinationEndpoint();
  ui::ClipboardMetadata metadata = {.size = 1234};
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  testing::Mock::VerifyAndClearExpectations(&policy_controller);
  EXPECT_FALSE(future.Get());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       DestinationWithoutWebContents_Disallowed) {
  // Destinations without a WebContents cannot have Data Controls paste rules
  // evaluated or user warnings shown, so pasting is always disallowed
  // regardless of policy rules.
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
        "destinations": {
          "urls": ["destination.com"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "ALLOW"}
        ]
    })"});

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = content::ClipboardEndpoint::ForUnloadedTab(
      ui::DataTransferEndpoint(GURL("https://destination.com")),
      base::BindRepeating(
          [](Profile* profile) -> content::BrowserContext* { return profile; },
          base::Unretained(profile_)));
  ui::ClipboardMetadata metadata = {.size = 1234};
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         future.GetCallback());

  EXPECT_FALSE(future.Get());
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       KeptInManagedProfile_PasteInSourceProfile) {
  ui::ClipboardMetadata metadata = TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedProfile);

  // Pasting in the profile the data was copied from restores it.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = DestinationEndpoint();
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("placeholder", "", {}),
                         future.GetCallback());
  auto paste_data = future.Get();
  ASSERT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"kept");
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       KeptInManagedProfile_PasteInOtherProfile) {
  ui::ClipboardMetadata metadata = TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedProfile);

  // Another profile is outside of the boundary the data was kept in, so it
  // gets what the OS clipboard holds instead.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = OtherProfileDestinationEndpoint();
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("placeholder", "", {}),
                         future.GetCallback());
  auto paste_data = future.Get();
  ASSERT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"placeholder");

  // The same tab still gets the original data.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);
  EXPECT_EQ(same_tab_data.text, u"kept");
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       KeptInManagedBrowser_PasteInOtherProfile) {
  ui::ClipboardMetadata metadata = TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);

  // Data kept in the whole browser is restored in any of its profiles.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  auto source = SourceEndpoint();
  auto destination = OtherProfileDestinationEndpoint();
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, metadata));
  PasteIfAllowedByPolicy(source, destination, metadata,
                         MakeClipboardPasteData("placeholder", "", {}),
                         future.GetCallback());
  auto paste_data = future.Get();
  ASSERT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"kept");
}

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       BlockedCopy_PasteAfterSourceTabClosed) {
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  base::ScopedClosureRunner reset_dm_token(base::BindOnce([]() {
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  }));
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY,
      R"({
        "service_provider": "google",
        "enable": [{"url_list": ["*"], "tags": ["dlp"]}],
        "block_until_verdict": 1,
        "minimum_data_size": 1
      })");
  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));

  ui::ClipboardMetadata metadata = TrackReplacedClipboardText(
      u"blocked", data_controls::CopyRestrictionLevel::kBlocked);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  PasteIfAllowedByPolicy(
      NoBrowserContextSourceEndpoint(), DestinationEndpoint(), metadata,
      MakeClipboardPasteData("placeholder", "", {}), future.GetCallback());
  auto paste_data = future.Get();
  ASSERT_TRUE(paste_data);
  EXPECT_EQ(paste_data->text, u"placeholder");
  EXPECT_EQ(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            0);
}

TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       PasteFrameUrlChainUsesInitiatingFrame) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList bulk_data_entry_feature{
      enterprise_connectors::kEnableBulkDataEntryAndroid};
#endif  // BUILDFLAG(IS_ANDROID)
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  content::RenderViewHostTestEnabler rvh_enabler;
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain;
  SetFrameUrlChainCapturingFactory(frame_url_chain);

  base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
  PasteIfAllowedByPolicy(
      NoBrowserContextSourceEndpoint(),
      InitiatingFrameEndpointWithSiblingFocused(web_contents.get()),
      {.size = 100}, MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());
  EXPECT_TRUE(future.Wait());
  enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();

  ASSERT_EQ(frame_url_chain.size(), 1);
  EXPECT_EQ(frame_url_chain[0], "https://initiating.com/");
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
TEST_F(DataProtectionPasteIfAllowedByPolicyTest,
       AccessPointMatchesDragAndDrop) {
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  constexpr char kPolicy[] = R"(
      {
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["dlp"]
          }
        ],
        "block_until_verdict": 1
      })";
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY, kPolicy);
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED, kPolicy);

  std::optional<enterprise_connectors::DeepScanAccessPoint>
      captured_access_point;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [&captured_access_point](
              content::WebContents* contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point) {
            captured_access_point = access_point;
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                Create(base::DoNothing(),
                       base::BindRepeating([](const std::string&,
                                              const base::FilePath&) {
                         return enterprise_connectors::test::
                             FakeContentAnalysisDelegate::SuccessfulResponse(
                                 {"dlp"});
                       }),
                       "dm_token", contents, std::move(data),
                       std::move(callback), access_point);
          }));

  auto run_paste = [&](ui::ClipboardMetadata metadata,
                       content::ClipboardPasteData data) {
    captured_access_point.reset();
    base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
    PasteIfAllowedByPolicy(NoBrowserContextSourceEndpoint(),
                           DestinationEndpoint(), metadata, std::move(data),
                           future.GetCallback());
    EXPECT_TRUE(future.Wait());
    return captured_access_point;
  };

  EXPECT_EQ(run_paste({.size = 100, .is_drag_and_drop = false},
                      MakeClipboardPasteData(std::string(100, 'a'), "", {})),
            enterprise_connectors::DeepScanAccessPoint::PASTE);
  EXPECT_EQ(run_paste({.size = 100, .is_drag_and_drop = true},
                      MakeClipboardPasteData(std::string(100, 'a'), "", {})),
            enterprise_connectors::DeepScanAccessPoint::DRAG_AND_DROP);
  EXPECT_EQ(
      run_paste({.format_type = ui::ClipboardFormatType::FilenamesType(),
                 .is_drag_and_drop = false},
                MakeClipboardPasteData(
                    "", "", {base::FilePath(FILE_PATH_LITERAL("file.txt"))})),
      enterprise_connectors::DeepScanAccessPoint::PASTE);
  EXPECT_EQ(
      run_paste({.format_type = ui::ClipboardFormatType::FilenamesType(),
                 .is_drag_and_drop = true},
                MakeClipboardPasteData(
                    "", "", {base::FilePath(FILE_PATH_LITERAL("file.txt"))})),
      enterprise_connectors::DeepScanAccessPoint::DRAG_AND_DROP);

  enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
TEST_F(DataProtectionPasteIfAllowedByPolicyTest, BulkDataEntry) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList bulk_data_entry_feature{
      enterprise_connectors::kEnableBulkDataEntryAndroid};
#endif  // BUILDFLAG(IS_ANDROID)
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  constexpr char kPolicyJson[] = R"(
      {
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["dlp"]
          }
        ],
        "block_until_verdict": 1
      })";
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::BULK_DATA_ENTRY, kPolicyJson);
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::FILE_ATTACHED, kPolicyJson);

  bool scan_triggered = false;
  bool block_scan = true;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [&](content::WebContents* web_contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point) {
            scan_triggered = true;
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                Create(
                    base::DoNothing(),
                    base::BindLambdaForTesting([&](const std::string&,
                                                   const base::FilePath&) {
                      if (block_scan) {
                        return enterprise_connectors::test::
                            FakeContentAnalysisDelegate::DlpResponse(
                                enterprise_connectors::ContentAnalysisResponse::
                                    Result::SUCCESS,
                                "dlp",
                                enterprise_connectors::ContentAnalysisResponse::
                                    Result::TriggeredRule::BLOCK);
                      }
                      return enterprise_connectors::test::
                          FakeContentAnalysisDelegate::SuccessfulResponse(
                              {"dlp"});
                    }),
                    "dm_token", web_contents, std::move(data),
                    std::move(callback), access_point);
          }));

  auto source = NoBrowserContextSourceEndpoint();
  auto destination = DestinationEndpoint();
  ui::ClipboardMetadata text_metadata = {
      .size = 100, .format_type = ui::ClipboardFormatType::PlainTextType()};
  ui::ClipboardMetadata files_metadata = {
      .size = 100, .format_type = ui::ClipboardFormatType::FilenamesType()};
  ui::ClipboardMetadata drag_metadata = {
      .size = 100,
      .format_type = ui::ClipboardFormatType::PlainTextType(),
      .is_drag_and_drop = true};

  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, text_metadata));
#if BUILDFLAG(IS_ANDROID)
  // File paste and drag-and-drop remain unsupported on Android.
  EXPECT_FALSE(IsPastePolicyCheckRequired(source, destination, files_metadata));
  EXPECT_FALSE(IsPastePolicyCheckRequired(source, destination, drag_metadata));
#else
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, files_metadata));
  EXPECT_TRUE(IsPastePolicyCheckRequired(source, destination, drag_metadata));
#endif  // BUILDFLAG(IS_ANDROID)

  {
    base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
    PasteIfAllowedByPolicy(
        source, destination, drag_metadata,
        MakeClipboardPasteData(std::string(100, 'a'), "", {}),
        future.GetCallback());
#if BUILDFLAG(IS_ANDROID)
    auto paste_data = future.Get();
    ASSERT_TRUE(paste_data);
    EXPECT_EQ(paste_data->text, std::u16string(100, u'a'));
    EXPECT_FALSE(scan_triggered);
#else
    EXPECT_FALSE(future.Get());
    EXPECT_TRUE(scan_triggered);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  scan_triggered = false;
  {
    base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
    PasteIfAllowedByPolicy(
        source, destination, text_metadata,
        MakeClipboardPasteData(std::string(100, 'a'), "", {}),
        future.GetCallback());
    EXPECT_FALSE(future.Get());
    EXPECT_TRUE(scan_triggered);
  }

  scan_triggered = false;
  block_scan = false;
  {
    base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
    PasteIfAllowedByPolicy(
        source, destination, text_metadata,
        MakeClipboardPasteData(std::string(100, 'a'), "", {}),
        future.GetCallback());
    auto paste_data = future.Get();
    ASSERT_TRUE(paste_data);
    EXPECT_EQ(paste_data->text, std::u16string(100, u'a'));
    EXPECT_TRUE(scan_triggered);
  }

  enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest, Default) {
  auto source = CopyEndpoint(GURL("https://source.com"));
  auto metadata = CopyMetadata();
  EXPECT_FALSE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());
  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest, NoEndpoint) {
  auto source = content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
  auto metadata = CopyMetadata();
  EXPECT_FALSE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());
  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest, StringReplacement) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  ui::ClipboardMetadata metadata = CopyMetadata();
  metadata.seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
      ui::ClipboardBuffer::kCopyPaste);
  auto source = CopyEndpoint(GURL("https://source.com"));
  auto copy_metadata = CopyMetadata();
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, copy_metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;
  IsClipboardCopyAllowedByPolicy(source, copy_metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 copy_future.GetCallback());
  auto data = copy_future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement);
  EXPECT_EQ(*replacement,
            u"Pasting this content here is blocked by your administrator.");

  // This triggers the clipboard observer started by the
  // `IsClipboardCopyAllowedByPolicy` calls so that they're aware of the new
  // seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the rule only applied to copying to the OS clipboard, pasting should
  // still be allowed and use cached data.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      first_paste_future;
  auto paste_source = SourceEndpoint();
  auto paste_destination = DestinationEndpoint();
  EXPECT_TRUE(
      IsPastePolicyCheckRequired(paste_source, paste_destination, metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, metadata,
                         MakeClipboardPasteData("to be", "replaced", {}),
                         first_paste_future.GetCallback());

  auto first_paste_data = first_paste_future.Get();
  EXPECT_TRUE(first_paste_data);
  EXPECT_EQ(first_paste_data->text, u"foo");
  EXPECT_TRUE(first_paste_data->png.empty());

  // Same-tab replacement should also work when the same seqno that was replaced
  // is used.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);
  EXPECT_EQ(same_tab_data.text, u"foo");
  EXPECT_TRUE(same_tab_data.png.empty());

  // Pasting again with a new seqno implies new data in the clipboard from
  // outside of Chrome, so it should be let through without replacement when it
  // triggers no rule.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      second_paste_future;
  ui::ClipboardMetadata new_metadata;
  EXPECT_FALSE(IsPastePolicyCheckRequired(paste_source, paste_destination,
                                          new_metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, new_metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         second_paste_future.GetCallback());

  auto second_paste_data = second_paste_future.Get();
  EXPECT_TRUE(second_paste_data);
  EXPECT_EQ(second_paste_data->text, u"text");
  EXPECT_EQ(
      std::string(second_paste_data->png.begin(), second_paste_data->png.end()),
      "image");

  // Same-tab replacement should also do nothing with that new seqno.
  same_tab_data = {};
  ReplaceSameTabClipboardDataIfRequiredByPolicy(new_metadata.seqno,
                                                same_tab_data);
  EXPECT_TRUE(same_tab_data.empty());
}

// A copy kept in managed Chrome by a Data Controls rule is tracked with the
// scope of the rule's policy: the whole browser for a machine-level policy,
// and only the profile the copy was made from for a profile-level one, which
// decides whether other profiles get the data back when pasting it.
class DataProtectionDataControlsReplacementScopeTest
    : public DataProtectionClipboardTest {
 public:
  // Copies text from a `profile_` tab with a rule keeping it in managed Chrome
  // set at the given scope, and returns the metadata of a paste of it.
  ui::ClipboardMetadata CopyWithOsClipboardBlockRule(bool machine_scope) {
    data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"]
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"},
                                   machine_scope);

    base::test::TestFuture<const ui::ClipboardFormatType&,
                           const content::ClipboardPasteData&,
                           std::optional<std::u16string>>
        copy_future;
    IsClipboardCopyAllowedByPolicy(
        CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
        MakeClipboardPasteData("kept", "", {}), copy_future.GetCallback());
    EXPECT_TRUE(copy_future.Get<std::optional<std::u16string>>());

    // Ties the kept data to the sequence number of the replacement.
    ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    return {.size = 1234,
            .format_type = ui::ClipboardFormatType::PlainTextType(),
            .seqno = data_controls::GetLastReplacedClipboardData().seqno};
  }

  std::u16string PasteInOtherProfile(const ui::ClipboardMetadata& metadata) {
    base::test::TestFuture<std::optional<content::ClipboardPasteData>> future;
    PasteIfAllowedByPolicy(
        SourceEndpoint(), OtherProfileDestinationEndpoint(), metadata,
        MakeClipboardPasteData("placeholder", "", {}), future.GetCallback());
    return future.Get().value_or(content::ClipboardPasteData()).text;
  }
};

TEST_F(DataProtectionDataControlsReplacementScopeTest, MachineLevelRule) {
  ui::ClipboardMetadata metadata =
      CopyWithOsClipboardBlockRule(/*machine_scope=*/true);
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  EXPECT_EQ(PasteInOtherProfile(metadata), u"kept");
}

TEST_F(DataProtectionDataControlsReplacementScopeTest, ProfileLevelRule) {
  ui::ClipboardMetadata metadata =
      CopyWithOsClipboardBlockRule(/*machine_scope=*/false);
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedProfile);
  EXPECT_EQ(PasteInOtherProfile(metadata), u"placeholder");
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       StringReplacement_NoBrowserContextSource) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  ui::ClipboardMetadata metadata = CopyMetadata();
  metadata.seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
      ui::ClipboardBuffer::kCopyPaste);
  auto source = CopyEndpoint(GURL("https://source.com"));
  auto copy_metadata = CopyMetadata();
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, copy_metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;
  IsClipboardCopyAllowedByPolicy(source, copy_metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 copy_future.GetCallback());
  auto data = copy_future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement);
  EXPECT_EQ(*replacement,
            u"Pasting this content here is blocked by your administrator.");

  // This triggers the clipboard observer started by the
  // `IsClipboardCopyAllowedByPolicy` calls so that they're aware of the new
  // seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the source endpoint is missing (eg. since the profile was closed),
  // the data isn't allowed to be replaced back.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      first_paste_future;
  auto first_paste_source = NoBrowserContextSourceEndpoint();
  auto first_paste_destination = DestinationEndpoint();
  EXPECT_FALSE(IsPastePolicyCheckRequired(first_paste_source,
                                          first_paste_destination, metadata));
  PasteIfAllowedByPolicy(first_paste_source, first_paste_destination, metadata,
                         MakeClipboardPasteData("to be", "kept", {}),
                         first_paste_future.GetCallback());

  auto first_paste_data = first_paste_future.Get();
  EXPECT_TRUE(first_paste_data);
  EXPECT_EQ(first_paste_data->text, u"to be");
  EXPECT_EQ(
      std::string(first_paste_data->png.begin(), first_paste_data->png.end()),
      "kept");

  // Same-tab replacement should still be allow to be replaced as it happened in
  // a known browser context.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);
  EXPECT_EQ(same_tab_data.text, u"foo");

  // Pasting again with a new seqno implies new data in the clipboard from
  // outside of Chrome, so it should be let through without replacement when it
  // triggers no rule.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      second_paste_future;
  ui::ClipboardMetadata new_metadata;
  auto second_paste_source = SourceEndpoint();
  auto second_paste_destination = DestinationEndpoint();
  EXPECT_FALSE(IsPastePolicyCheckRequired(
      second_paste_source, second_paste_destination, new_metadata));
  PasteIfAllowedByPolicy(second_paste_source, second_paste_destination,
                         new_metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         second_paste_future.GetCallback());

  auto second_paste_data = second_paste_future.Get();
  EXPECT_TRUE(second_paste_data);
  EXPECT_EQ(second_paste_data->text, u"text");
  EXPECT_EQ(
      std::string(second_paste_data->png.begin(), second_paste_data->png.end()),
      "image");

  // Same-tab replacement should still do nothing since the data wasn't
  // replaced.
  same_tab_data = {};
  ReplaceSameTabClipboardDataIfRequiredByPolicy(new_metadata.seqno,
                                                same_tab_data);
  EXPECT_TRUE(same_tab_data.empty());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CustomDataReplacement) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  ui::ClipboardMetadata metadata = CopyMetadata();
  metadata.seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
      ui::ClipboardBuffer::kCopyPaste);
  metadata.format_type = ui::ClipboardFormatType::WebCustomFormatMap();

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;

  // `WebCustomFormatMap` passes empty `ClipboardPasteData` because the real
  // data is passed as an opaque `BigBuffer`. We invoke policy checks using
  // empty object sizes or metadata overrides instead.
  content::ClipboardPasteData empty_custom_data;

  auto source = CopyEndpoint(GURL("https://source.com"));
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, metadata));

  IsClipboardCopyAllowedByPolicy(source, metadata, std::move(empty_custom_data),
                                 copy_future.GetCallback());

  auto data = copy_future.Get<content::ClipboardPasteData>();
  EXPECT_TRUE(data.custom_data.empty());

  auto replacement = copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement);
  EXPECT_EQ(*replacement,
            u"Pasting this content here is blocked by your administrator.");

  // This triggers the clipboard observer started by the
  // `IsClipboardCopyAllowedByPolicy` calls so that they're aware of the new
  // seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the rule only applied to copying to the OS clipboard, pasting should
  // still be allowed and use cached data.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      first_paste_future;
  auto paste_source = SourceEndpoint();
  auto paste_destination = DestinationEndpoint();
  EXPECT_TRUE(
      IsPastePolicyCheckRequired(paste_source, paste_destination, metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, metadata,
                         content::ClipboardPasteData(),
                         first_paste_future.GetCallback());

  auto first_paste_data = first_paste_future.Get();
  EXPECT_TRUE(first_paste_data);
  EXPECT_TRUE(first_paste_data->empty());

  // Same-tab replacement does not apply to `WebCustomFormatMap` because the
  // policy engine receives and caches empty object, not opaque `BigBuffer`.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);
  EXPECT_TRUE(same_tab_data.custom_data.empty());

  // Pasting again with a new seqno means new data in the clipboard from
  // outside of Chrome, so it should be let through without replacement when it
  // triggers no rule.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      second_paste_future;
  ui::ClipboardMetadata new_metadata;
  EXPECT_FALSE(IsPastePolicyCheckRequired(paste_source, paste_destination,
                                          new_metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, new_metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         second_paste_future.GetCallback());

  auto new_data = second_paste_future.Get();
  EXPECT_TRUE(new_data);
  EXPECT_TRUE(new_data->custom_data.empty());
  EXPECT_EQ(new_data->text, u"text");
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       EmptyFormatsReplacement_MultiFormat) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  auto source = CopyEndpoint(GURL("https://source.com"));

  ui::ClipboardMetadata custom_metadata = CopyMetadata();
  custom_metadata.format_type = ui::ClipboardFormatType::WebCustomFormatMap();
  ui::ClipboardMetadata text_metadata = CopyMetadata();
  ui::ClipboardMetadata html_metadata = CopyMetadata();
  html_metadata.format_type = ui::ClipboardFormatType::HtmlType();

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      custom_future;
  IsClipboardCopyAllowedByPolicy(source, custom_metadata,
                                 content::ClipboardPasteData(),
                                 custom_future.GetCallback());
  auto custom_replacement = custom_future.Get<std::optional<std::u16string>>();
  ASSERT_TRUE(custom_replacement);
  EXPECT_EQ(*custom_replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      text_future;
  IsClipboardCopyAllowedByPolicy(source, text_metadata,
                                 content::ClipboardPasteData(),
                                 text_future.GetCallback());
  auto text_replacement = text_future.Get<std::optional<std::u16string>>();
  ASSERT_TRUE(text_replacement);
  EXPECT_EQ(*text_replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));

  content::ClipboardPasteData html_data;
  html_data.html = u"<p>foo</p>";
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      html_future;
  IsClipboardCopyAllowedByPolicy(source, html_metadata, std::move(html_data),
                                 html_future.GetCallback());
  auto html_replacement = html_future.Get<std::optional<std::u16string>>();
  ASSERT_TRUE(html_replacement);
  EXPECT_EQ(*html_replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));

  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kNone);
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().seqno,
            ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                ui::ClipboardBuffer::kCopyPaste));
  EXPECT_EQ(
      data_controls::GetLastReplacedClipboardData().clipboard_paste_data.html,
      u"<p>foo</p>");
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      second_custom_future_1;
  IsClipboardCopyAllowedByPolicy(source, custom_metadata,
                                 content::ClipboardPasteData(),
                                 second_custom_future_1.GetCallback());
  ASSERT_TRUE(second_custom_future_1.Get<std::optional<std::u16string>>());

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      second_custom_future_2;
  IsClipboardCopyAllowedByPolicy(source, custom_metadata,
                                 content::ClipboardPasteData(),
                                 second_custom_future_2.GetCallback());
  ASSERT_TRUE(second_custom_future_2.Get<std::optional<std::u16string>>());

  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  EXPECT_TRUE(data_controls::GetLastReplacedClipboardData()
                  .clipboard_paste_data.empty());
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kNone);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       StringReplacement_MultiType) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  ui::ClipboardMetadata text_metadata = CopyMetadata();
  text_metadata.seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
      ui::ClipboardBuffer::kCopyPaste);
  text_metadata.format_type = ui::ClipboardFormatType::PlainTextType();

  ui::ClipboardMetadata image_metadata = text_metadata;
  image_metadata.format_type = ui::ClipboardFormatType::PngType();

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      text_copy_future;
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      image_copy_future;

  auto source = CopyEndpoint(GURL("https://source.com"));
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, text_metadata));
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, image_metadata));

  IsClipboardCopyAllowedByPolicy(source, text_metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 text_copy_future.GetCallback());
  IsClipboardCopyAllowedByPolicy(source, image_metadata,
                                 MakeClipboardPasteData("", "bar", {}),
                                 image_copy_future.GetCallback());

  auto text_data = text_copy_future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(text_data.text, u"foo");
  auto image_data = image_copy_future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(std::string(image_data.png.begin(), image_data.png.end()), "bar");

  auto text_replacement = text_copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(text_replacement);
  EXPECT_EQ(*text_replacement,
            u"Pasting this content here is blocked by your administrator.");
  auto image_replacement =
      image_copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(image_replacement);
  EXPECT_EQ(*image_replacement,
            u"Pasting this content here is blocked by your administrator.");

  // This triggers the clipboard observer started by the
  // `IsClipboardCopyAllowedByPolicy` calls so that they're aware of the new
  // seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the rule only applied to copying to the OS clipboard, pasting should
  // still be allowed and use cached data.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      first_text_paste_future;
  auto paste_source = SourceEndpoint();
  auto paste_destination = DestinationEndpoint();
  EXPECT_TRUE(IsPastePolicyCheckRequired(paste_source, paste_destination,
                                         text_metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, text_metadata,
                         MakeClipboardPasteData("to be", "replaced", {}),
                         first_text_paste_future.GetCallback());

  auto first_paste_data = first_text_paste_future.Get();
  EXPECT_TRUE(first_paste_data);
  EXPECT_EQ(first_paste_data->text, u"foo");
  EXPECT_EQ(
      std::string(first_paste_data->png.begin(), first_paste_data->png.end()),
      "bar");

  // Same-tab replacement should use the cached data as well.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(text_metadata.seqno,
                                                same_tab_data);
  EXPECT_EQ(same_tab_data.text, u"foo");
  EXPECT_EQ(std::string(same_tab_data.png.begin(), same_tab_data.png.end()),
            "bar");

  // Pasting again with a new seqno implies new data in the clipboard from
  // outside of Chrome, so it should be let through without replacement when it
  // triggers no rule.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      second_paste_future;
  ui::ClipboardMetadata new_metadata;
  EXPECT_FALSE(IsPastePolicyCheckRequired(paste_source, paste_destination,
                                          new_metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, new_metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         second_paste_future.GetCallback());

  auto second_paste_data = second_paste_future.Get();
  EXPECT_TRUE(second_paste_data);
  EXPECT_EQ(second_paste_data->text, u"text");
  EXPECT_EQ(
      std::string(second_paste_data->png.begin(), second_paste_data->png.end()),
      "image");

  // Same-tab replacement should do nothing with the new seqno as no replacement
  // was performed.
  same_tab_data = {};
  ReplaceSameTabClipboardDataIfRequiredByPolicy(new_metadata.seqno,
                                                same_tab_data);
  EXPECT_TRUE(same_tab_data.empty());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest, NoStringReplacement) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  auto source = CopyEndpoint(GURL("https://random.com"));
  ui::ClipboardMetadata metadata = CopyMetadata();
  EXPECT_FALSE(IsCopyPolicyCheckRequired(source, metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  auto data = future.Get<content::ClipboardPasteData>();
  EXPECT_EQ(data.text, u"foo");

  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_FALSE(replacement);

  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);
  EXPECT_TRUE(same_tab_data.empty());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest, BitmapReplacement) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  ui::ClipboardMetadata metadata = CopyMetadata();
  metadata.seqno = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
      ui::ClipboardBuffer::kCopyPaste);

  const SkBitmap kBitmap = gfx::test::CreateBitmap(3, 2);
  content::ClipboardPasteData bitmap_data;
  bitmap_data.bitmap = kBitmap;

  auto source = CopyEndpoint(GURL("https://source.com"));
  auto copy_metadata = CopyMetadata();
  EXPECT_TRUE(IsCopyPolicyCheckRequired(source, copy_metadata));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      copy_future;
  IsClipboardCopyAllowedByPolicy(source, copy_metadata, bitmap_data,
                                 copy_future.GetCallback());
  auto data = copy_future.Get<content::ClipboardPasteData>();
  EXPECT_TRUE(gfx::BitmapsAreEqual(kBitmap, data.bitmap));

  auto replacement = copy_future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement);
  EXPECT_EQ(*replacement,
            u"Pasting this content here is blocked by your administrator.");

  // This triggers the clipboard observer started by the
  // `IsClipboardCopyAllowedByPolicy` calls so that they're aware of the new
  // seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Since the rule only applied to copying to the OS clipboard, pasting should
  // still be allowed and use cached data.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      first_paste_future;
  auto paste_source = SourceEndpoint();
  auto paste_destination = DestinationEndpoint();
  EXPECT_TRUE(
      IsPastePolicyCheckRequired(paste_source, paste_destination, metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, metadata,
                         MakeClipboardPasteData("to be", "replaced", {}),
                         first_paste_future.GetCallback());

  auto first_paste_data = first_paste_future.Get();
  EXPECT_TRUE(first_paste_data);
  EXPECT_TRUE(first_paste_data->text.empty());
  EXPECT_TRUE(first_paste_data->html.empty());

  // The pasted bitmap should be in the PNG field instead of the bitmap one.
  SkBitmap pasted_bitmap = gfx::PNGCodec::Decode(first_paste_data->png);
  ASSERT_FALSE(pasted_bitmap.isNull());
  EXPECT_TRUE(gfx::BitmapsAreEqual(kBitmap, pasted_bitmap));
  EXPECT_TRUE(first_paste_data->bitmap.empty());

  // Same-tab replacement should apply to the cached bitmap as well.
  content::ClipboardPasteData same_tab_data;
  ReplaceSameTabClipboardDataIfRequiredByPolicy(metadata.seqno, same_tab_data);

  pasted_bitmap = gfx::PNGCodec::Decode(same_tab_data.png);
  ASSERT_FALSE(pasted_bitmap.isNull());
  EXPECT_TRUE(gfx::BitmapsAreEqual(kBitmap, pasted_bitmap));
  EXPECT_TRUE(same_tab_data.bitmap.empty());

  // Pasting again with a new seqno implies new data in the clipboard from
  // outside of Chrome, so it should be let through without replacement when it
  // triggers no rule.
  base::test::TestFuture<std::optional<content::ClipboardPasteData>>
      second_paste_future;
  ui::ClipboardMetadata new_metadata;
  EXPECT_FALSE(IsPastePolicyCheckRequired(paste_source, paste_destination,
                                          new_metadata));
  PasteIfAllowedByPolicy(paste_source, paste_destination, new_metadata,
                         MakeClipboardPasteData("text", "image", {}),
                         second_paste_future.GetCallback());

  auto second_paste_data = second_paste_future.Get();
  EXPECT_TRUE(second_paste_data);
  EXPECT_EQ(second_paste_data->text, u"text");
  EXPECT_EQ(
      std::string(second_paste_data->png.begin(), second_paste_data->png.end()),
      "image");

  // Same-tab replacement should do nothing with the new seqno as no replacement
  // was performed.
  same_tab_data = {};
  ReplaceSameTabClipboardDataIfRequiredByPolicy(new_metadata.seqno,
                                                same_tab_data);
  EXPECT_TRUE(same_tab_data.empty());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CopyAction_ServiceWorker_Blocked) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  auto source = ServiceWorkerEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata metadata = {.size = 1234};
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());
  auto replacement = future.Get<std::optional<std::u16string>>();
  ASSERT_TRUE(replacement);
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CopyAction_ServiceWorker_SourceBlock_EmptyWrite) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  auto source = ServiceWorkerEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata metadata = {.size = 1234};
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  // A source-only block writes nothing. There is no tab to show the block
  // dialog in, so the copy is simply refused.
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get<content::ClipboardPasteData>().text.empty());
  EXPECT_FALSE(future.Get<std::optional<std::u16string>>());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CopyAction_ServiceWorker_Warn_RejectedWithoutBypass) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "WARN"}
                    ]
                  })"});

  auto source = ServiceWorkerEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata metadata = {.size = 1234};
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  // A worker has no tab to host the warning dialog, so the warning resolves
  // as not bypassed rather than waiting on a user who cannot be asked.
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get<content::ClipboardPasteData>().text.empty());
  EXPECT_FALSE(future.Get<std::optional<std::u16string>>());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CopyAction_ServiceWorker_NoRule_Allowed) {
  auto source = ServiceWorkerEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata metadata = {.size = 1234};
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<content::ClipboardPasteData>().text, u"foo");
  EXPECT_FALSE(future.Get<std::optional<std::u16string>>());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByPolicyTest,
       CopyAction_NotLoadedTabSource_StillSkipped) {
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  auto source = NotLoadedTabEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata metadata = {.size = 1234};
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(source, metadata,
                                 MakeClipboardPasteData("foo", "", {}),
                                 future.GetCallback());

  // Only service workers opt back in. An endpoint without a tab that is not a
  // worker keeps being skipped, as it was before.
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<content::ClipboardPasteData>().text, u"foo");
  EXPECT_FALSE(future.Get<std::optional<std::u16string>>());
}

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
namespace {

// A clipboard that holds back a text write, and so its change notification,
// until `FlushPendingWrite()`. Stands in for the Windows and Mac clipboards,
// which notify `ui::ClipboardMonitor` asynchronously once it has an observer.
class DeferredNotificationClipboard : public ui::TestClipboard {
 public:
  bool has_pending_write() const { return pending_text_.has_value(); }

  void FlushPendingWrite() {
    ASSERT_TRUE(has_pending_write());
    ui::TestClipboard::WriteText(*std::exchange(pending_text_, std::nullopt));
  }

  // ui::TestClipboard:
  void WriteText(std::string_view text) override {
    pending_text_ = std::string(text);
  }

 private:
  std::optional<std::string> pending_text_;
};

DeferredNotificationClipboard& UseDeferredNotificationClipboard() {
  ui::Clipboard::DestroyClipboardForCurrentThread();
  auto clipboard = std::make_unique<DeferredNotificationClipboard>();
  DeferredNotificationClipboard& clipboard_ref = *clipboard;
  ui::Clipboard::SetClipboardForCurrentThread(std::move(clipboard));
  return clipboard_ref;
}

}  // namespace

class DataProtectionIsClipboardCopyAllowedByContentAnalysisTest
    : public DataProtectionClipboardTest {
 public:
  void SetUp() override {
    DataProtectionClipboardTest::SetUp();
    scoped_features_.InitWithFeatures(
        {enterprise_connectors::kContentAnalysisClipboardCopy}, {});
    policy::SetDMTokenForTesting(
        policy::DMToken::CreateValidToken("dm_token"));
  }
};

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest, CopyContentAnalysis) {
  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}), future.GetCallback());
  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_EQ(future.Get<1>().text, std::u16string(100, 'a'));
  auto replacement = future.Get<2>();
  EXPECT_FALSE(replacement.has_value());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest, CopyContentAnalysisBlocked) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(
                    enterprise_connectors::ContentAnalysisResponse::Result::
                        SUCCESS,
                    "dlp",
                    enterprise_connectors::ContentAnalysisResponse::Result::
                        TriggeredRule::BLOCK);
          }),
          "dm_token"));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}), future.GetCallback());

  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(future.Get<1>().text.empty());
  auto replacement = future.Get<2>();
  // Verify that the copy was blocked.
  EXPECT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

// `contents()` isn't in a browser window, so it can't show the copy warning
// toast. The warned copy should be blocked rather than wait on the user.
TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysisWarned_BlockedWithoutToast) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(
                    enterprise_connectors::ContentAnalysisResponse::Result::
                        SUCCESS,
                    "dlp",
                    enterprise_connectors::ContentAnalysisResponse::Result::
                        TriggeredRule::WARN);
          }),
          "dm_token"));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}), future.GetCallback());

  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(future.Get<1>().text.empty());
  auto replacement = future.Get<2>();
  // Verify that the copy was blocked.
  EXPECT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_BLOCKED_MESSAGE));
  // Nothing is left waiting on the user.
  EXPECT_FALSE(enterprise_connectors::CopyWarningDelegateTracker::GetDelegate(
      contents()));
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kBlocked);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest, CopyContentAnalysisKeptInManagedChrome) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::KEEP_IN_MANAGED_CHROME);
          }),
          "dm_token"));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}), future.GetCallback());

  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(future.Get<1>().text.empty());
  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());
  EXPECT_EQ(
      *replacement,
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  // The policy applies to the whole browser, so the data isn't confined to the
  // profile it was copied from.
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysisKeptInManagedChrome_ProfileLevelPolicy) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  // Scans made for a policy applied at the profile level, as opposed to the
  // browser level, are flagged as such in their settings.
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [](content::WebContents* web_contents,
             enterprise_connectors::ContentAnalysisDelegate::Data data,
             enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                 callback,
             enterprise_connectors::DeepScanAccessPoint access_point) {
            data.settings.per_profile = true;
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                Create(base::DoNothing(),
                       base::BindRepeating([](const std::string&,
                                              const base::FilePath&) {
                         return enterprise_connectors::test::
                             FakeContentAnalysisDelegate::DlpResponse(
                                 enterprise_connectors::
                                     ContentAnalysisResponse::Result::SUCCESS,
                                 "dlp",
                                 enterprise_connectors::
                                     ContentAnalysisResponse::Result::
                                         TriggeredRule::KEEP_IN_MANAGED_CHROME);
                       }),
                       "dm_token", web_contents, std::move(data),
                       std::move(callback), access_point);
          }));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(future.Get<1>().text.empty());
  auto replacement = future.Get<2>();
  EXPECT_TRUE(replacement.has_value());
  EXPECT_EQ(
      *replacement,
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  // Other profiles are outside of what a profile-level policy manages, so the
  // data is kept in the profile it was copied from.
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedProfile);
  enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyScanningMessage) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "dm_token"));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  // Read the clipboard before the scan finishes.
  base::test::TestFuture<std::u16string> clipboard_future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      clipboard_future.GetCallback());
  EXPECT_EQ(clipboard_future.Get(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_SCANNING_MESSAGE));

  // Wait for the scan to finish.
  EXPECT_TRUE(future.Wait());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       AuditOnlyCopyDoesNotStageOngoingScan) {
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"prior clipboard");
  }
  const ui::ClipboardSequenceNumberToken initial_seqno =
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste);

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 0
        })");

  enterprise_connectors::test::FakeContentAnalysisDelegate::
      ResetStaticDialogFlagsAndTotalRequestsCount();
  base::test::TestFuture<void> delegate_deleted;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          delegate_deleted.GetRepeatingCallback(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      CopyEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  // Audit-only scans allow the copy synchronously without writing a scanning
  // placeholder to the OS clipboard or staging an ongoing-scan restriction.
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_EQ(future.Get<1>().text, std::u16string(100, 'a'));
  EXPECT_FALSE(future.Get<2>().has_value());
  EXPECT_EQ(ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                ui::ClipboardBuffer::kCopyPaste),
            initial_seqno);

  base::test::TestFuture<std::u16string> clipboard_future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      clipboard_future.GetCallback());
  EXPECT_EQ(clipboard_future.Get(), u"prior clipboard");

  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kNone);
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kNone);
  EXPECT_EQ(enterprise_connectors::test::FakeContentAnalysisDelegate::
                GetTotalAnalysisRequestsCount(),
            1);

  EXPECT_TRUE(delegate_deleted.Wait());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysis_ServiceWorker_BlockUntilVerdict_FailsClosed) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      ServiceWorkerEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  // A worker has no tab to scan from or to show a verdict in, so a policy that
  // waits for the verdict refuses the copy outright instead of letting
  // unscanned data through.
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(future.Get<1>().text.empty());
  EXPECT_FALSE(future.Get<2>().has_value());

  // No scan was started, so the "scanning" placeholder was never written.
  base::test::TestFuture<std::u16string> clipboard_future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      clipboard_future.GetCallback());
  EXPECT_TRUE(clipboard_future.Get().empty());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysis_ServiceWorker_AuditOnly_Allowed) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 0
        })");

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      ServiceWorkerEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  // An audit-only policy never gates the copy on the verdict, so the copy is
  // let through rather than refused.
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_EQ(future.Get<1>().text, std::u16string(100, 'a'));
  EXPECT_FALSE(future.Get<2>().has_value());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysis_ServiceWorker_UrlNotCovered_Allowed) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["other.com"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      ServiceWorkerEndpoint(GURL("https://source.com")), CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());

  // The policy doesn't cover the worker's URL, so there is nothing to fail
  // closed on.
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_EQ(future.Get<1>().text, std::u16string(100, 'a'));
  EXPECT_FALSE(future.Get<2>().has_value());
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyFrameUrlChainUsesInitiatingFrame) {
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  content::RenderViewHostTestEnabler rvh_enabler;
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain;
  SetFrameUrlChainCapturingFactory(frame_url_chain);

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(
      InitiatingFrameEndpointWithSiblingFocused(web_contents.get()),
      CopyMetadata(), MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      future.GetCallback());
  EXPECT_TRUE(future.Wait());
  enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();

  ASSERT_EQ(frame_url_chain.size(), 1);
  EXPECT_EQ(frame_url_chain[0], "https://initiating.com/");
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysis_EmptyFormatBeforeClipboardChange) {
  DeferredNotificationClipboard& clipboard = UseDeferredNotificationClipboard();
  base::ScopedClosureRunner restore_clipboard(
      base::BindOnce([] { ui::TestClipboard::CreateForCurrentThread(); }));
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::KEEP_IN_MANAGED_CHROME);
          }),
          "dm_token"));
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));

  auto source = CopyEndpoint(GURL("https://source.com"));
  ui::ClipboardMetadata custom_metadata = CopyMetadata();
  custom_metadata.format_type = ui::ClipboardFormatType::WebCustomFormatMap();

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      custom_future;
  IsClipboardCopyAllowedByPolicy(source, custom_metadata,
                                 content::ClipboardPasteData(),
                                 custom_future.GetCallback());
  EXPECT_EQ(custom_future.Get<0>(),
            ui::ClipboardFormatType::WebCustomFormatMap());
  EXPECT_TRUE(custom_future.Get<1>().empty());
  EXPECT_FALSE(custom_future.Get<2>().has_value());
  EXPECT_TRUE(clipboard.has_pending_write());
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kOngoingScan);

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      text_future;
  IsClipboardCopyAllowedByPolicy(
      source, CopyMetadata(),
      MakeClipboardPasteData(std::string(100, 'a'), "", {}),
      text_future.GetCallback());
  EXPECT_EQ(text_future.Get<0>(), ui::ClipboardFormatType::PlainTextType());
  EXPECT_TRUE(text_future.Get<1>().text.empty());
  std::optional<std::u16string> replacement = text_future.Get<2>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(
      *replacement,
      l10n_util::GetStringUTF16(
          IDS_ENTERPRISE_CONTENT_ANALYSIS_COPY_KEPT_IN_MANAGED_CHROME_MESSAGE));

  ASSERT_NO_FATAL_FAILURE(clipboard.FlushPendingWrite());
  EXPECT_EQ(
      data_controls::GetLastReplacedClipboardData().clipboard_paste_data.text,
      std::u16string(100, 'a'));
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().seqno,
            ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                ui::ClipboardBuffer::kCopyPaste));
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kNone);
}

TEST_F(DataProtectionIsClipboardCopyAllowedByContentAnalysisTest,
       CopyContentAnalysisWithDataControlsReplacement_EmptyFormat) {
  DeferredNotificationClipboard& clipboard = UseDeferredNotificationClipboard();
  base::ScopedClosureRunner restore_clipboard(
      base::BindOnce([] { ui::TestClipboard::CreateForCurrentThread(); }));
  data_controls::SetDataControls(profile_->GetPrefs(), {
                                                           R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "os_clipboard": true
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(),
      enterprise_connectors::AnalysisConnector::DATA_COPIED,
      R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1
        })");
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "dlp",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::KEEP_IN_MANAGED_CHROME);
          }),
          "dm_token"));
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));

  ui::ClipboardMetadata custom_metadata = CopyMetadata();
  custom_metadata.format_type = ui::ClipboardFormatType::WebCustomFormatMap();

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(CopyEndpoint(GURL("https://source.com")),
                                 custom_metadata, content::ClipboardPasteData(),
                                 future.GetCallback());
  auto replacement = future.Get<std::optional<std::u16string>>();
  ASSERT_TRUE(replacement.has_value());
  EXPECT_EQ(*replacement,
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);

  ASSERT_NO_FATAL_FAILURE(clipboard.FlushPendingWrite());
  EXPECT_TRUE(data_controls::GetLastReplacedClipboardData()
                  .clipboard_paste_data.empty());
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().seqno,
            ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
                ui::ClipboardBuffer::kCopyPaste));
  EXPECT_EQ(data_controls::LastReplacedClipboardDataObserver::GetInstance()
                ->pending_restriction_level(),
            data_controls::CopyRestrictionLevel::kNone);
}

#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

TEST_F(DataProtectionClipboardTest, DragAllowed_NoRule) {
  ExpectDragAllowed([](content::DropData& data) { data.text = u"allowed"; });
}

TEST_F(DataProtectionClipboardTest, DragAllowed_HTMLOnly) {
  ExpectDragAllowed([](content::DropData& data) { data.html = u"<p>html only</p>"; });
}

TEST_F(DataProtectionClipboardTest, DragAllowed_FileContents) {
  ExpectDragAllowed([](content::DropData& data) { data.file_contents = {1, 2, 3, 4}; });
}

TEST_F(DataProtectionClipboardTest, DragAllowed_UrlInfos) {
  ExpectDragAllowed([](content::DropData& data) {
    data.url_infos.push_back(
        ui::ClipboardUrlInfo(GURL("https://example.com"), u"title"));
  });
}

TEST_F(DataProtectionClipboardTest, DragAllowed_CustomData) {
  ExpectDragAllowed([](content::DropData& data) { data.custom_data[u"type"] = u"data"; });
}

TEST_F(DataProtectionClipboardTest, DragAllowed_FileSystemFiles) {
  ExpectDragAllowed([](content::DropData& data) {
    content::DropData::FileSystemFileInfo file_info;
    file_info.size = 100;
    data.file_system_files.push_back(file_info);
  });
}

TEST_F(DataProtectionClipboardTest, DragBlocked_SizeLowerThan) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_lower_than": 100
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data;
  drop_data.text = u"short";  // 10 bytes < 100
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));

  content::DropData drop_data_allowed;
  drop_data_allowed.text =
      u"this is a very long text that definitely exceeds one hundred bytes in length";
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardTest, DragBlocked_SizeHigherThan) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 10
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data_blocked;
  drop_data_blocked.text = u"long text longer than ten bytes";  // > 10 bytes
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_blocked));

  content::DropData drop_data_allowed;
  drop_data_allowed.text = u"hi";  // 4 bytes < 10
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardTest, DragBlocked_CustomDataSize) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 10
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  {
    content::DropData drop_data_allowed;
    drop_data_allowed.custom_data[u"type"] = u"a";  // 8 + 2 bytes <= 10
    EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
  }

  {
    content::DropData drop_data;
    drop_data.custom_data[u"long custom type over 10 bytes"] = u"a";
    EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));
  }
}

TEST_F(DataProtectionClipboardTest, DragBlocked_HTMLOnlySize) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 10
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data;
  drop_data.html = u"<p>HTML payload over 10 bytes</p>";
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));

  content::DropData drop_data_allowed;
  drop_data_allowed.html = u"hi";  // 4 bytes < 10
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardTest, DragBlocked_FileContentsSize) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 5
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data;
  drop_data.file_contents = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));

  content::DropData drop_data_allowed;
  drop_data_allowed.file_contents = {1, 2, 3};  // 3 bytes < 5
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardTest, DragBlocked_UrlInfosSize) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 20
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data;
  drop_data.url_infos.push_back(
      ui::ClipboardUrlInfo(GURL("https://verylongexampledomain.com"), u"title"));
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));

  content::DropData drop_data_allowed;
  drop_data_allowed.url_infos.push_back(
      ui::ClipboardUrlInfo(GURL("http://example.com"), u""));  // 19 bytes <= 20
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardTest, DragBlocked_FileSystemFilesSize) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);

  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 50
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  content::DropData drop_data;
  content::DropData::FileSystemFileInfo file_info;
  file_info.size = 500;
  drop_data.file_system_files.push_back(file_info);
  EXPECT_FALSE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data));

  content::DropData drop_data_allowed;
  content::DropData::FileSystemFileInfo file_info_allowed;
  file_info_allowed.size = 10;
  drop_data_allowed.file_system_files.push_back(file_info_allowed);
  EXPECT_TRUE(IsDragAllowedByPolicy(SourceEndpoint(), drop_data_allowed));
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       CanPopulateFindBarFromSelection_Allowed) {
  EXPECT_TRUE(CanPopulateFindBarFromSelection(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       ReplaceCopyFromFindBar_Allowed) {
  std::u16string copy_replacement;
  EXPECT_FALSE(ReplaceCopyFromFindBar(u"text", test_web_contents_.get(),
                                      &copy_replacement));
  EXPECT_TRUE(copy_replacement.empty());
}

TEST_F(DataProtectionClipboardDistilledURLTest, ReplacePasteToFindBar_Allowed) {
  base::test::TestFuture<std::optional<std::u16string>> replace_paste_future;
  ReplacePasteToFindBar(test_web_contents_.get(),
                        replace_paste_future.GetCallback());
  EXPECT_FALSE(replace_paste_future.Get());
}

TEST_F(DataProtectionClipboardDistilledURLTest, IsSearchWithAllowed_Allowed) {
  EXPECT_TRUE(IsSearchWithAllowed(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest, ShouldAllowSearchWith_Allowed) {
  base::test::TestFuture<void> should_allow_search_future;
  ShouldAllowSearchWith(test_web_contents_.get(), 10,
                        should_allow_search_future.GetCallback());
  EXPECT_TRUE(should_allow_search_future.Wait());
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       CanPopulateFindBarFromSelection_Block) {
  SetBlockCopyingFromSourceURLRule();
  EXPECT_FALSE(CanPopulateFindBarFromSelection(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       CanPopulateFindBarFromSelection_Warn) {
  SetWarnCopyingFromSourceURLRule();
  EXPECT_TRUE(CanPopulateFindBarFromSelection(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest, ReplaceCopyFromFindBar_Block) {
  SetBlockCopyingFromSourceURLRule();
  std::u16string copy_replacement;
  EXPECT_TRUE(ReplaceCopyFromFindBar(u"text", test_web_contents_.get(),
                                     &copy_replacement));
  EXPECT_FALSE(copy_replacement.empty());

  // The rule's policy applies to the whole browser, so that is where the copy
  // is kept.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  EXPECT_EQ(
      data_controls::GetLastReplacedClipboardData().clipboard_paste_data.text,
      u"text");
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       ReplaceCopyFromFindBar_BlockByProfileLevelRule) {
  SetBlockCopyingFromSourceURLRule(/*machine_scope=*/false);
  std::u16string copy_replacement;
  EXPECT_TRUE(ReplaceCopyFromFindBar(u"text", test_web_contents_.get(),
                                     &copy_replacement));
  EXPECT_FALSE(copy_replacement.empty());

  // The rule's policy only applies to the profile the copy was made from, so
  // the copy is kept in that profile alone.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  EXPECT_EQ(data_controls::GetLastReplacedClipboardData().restriction_level,
            data_controls::CopyRestrictionLevel::kKeptInManagedProfile);
}

TEST_F(DataProtectionClipboardDistilledURLTest, ReplaceCopyFromFindBar_Warn) {
  SetWarnCopyingFromSourceURLRule();
  std::u16string copy_replacement;
  EXPECT_FALSE(ReplaceCopyFromFindBar(u"text", test_web_contents_.get(),
                                      &copy_replacement));
  EXPECT_TRUE(copy_replacement.empty());
}

TEST_F(DataProtectionClipboardDistilledURLTest, IsSearchWithAllowed_Block) {
  SetBlockCopyingFromSourceURLRule();
  EXPECT_FALSE(IsSearchWithAllowed(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest, IsSearchWithAllowed_Warn) {
  SetWarnCopyingFromSourceURLRule();
  EXPECT_TRUE(IsSearchWithAllowed(test_web_contents_.get()));
}

TEST_F(DataProtectionClipboardDistilledURLTest, ShouldAllowSearchWith_Block) {
  SetBlockCopyingFromSourceURLRule();
  base::test::TestFuture<void> should_allow_search_future;
  ShouldAllowSearchWith(test_web_contents_.get(), 10,
                        should_allow_search_future.GetCallback());
  EXPECT_FALSE(should_allow_search_future.IsReady());
}

TEST_F(DataProtectionClipboardDistilledURLTest,
       ShouldAllowSearchWith_BlockedOnlyAboveSizeThreshold) {
  base::test::ScopedFeatureList size_features;
  size_features.InitAndEnableFeature(
      data_controls::kDataControlsUrlRegexAndSizeAttributes);
  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"],
          "size_higher_than": 50
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  base::test::TestFuture<void> small_selection_future;
  ShouldAllowSearchWith(test_web_contents_.get(), 10,
                        small_selection_future.GetCallback());
  EXPECT_TRUE(small_selection_future.IsReady());

  base::test::TestFuture<void> large_selection_future;
  ShouldAllowSearchWith(test_web_contents_.get(), 100,
                        large_selection_future.GetCallback());
  EXPECT_FALSE(large_selection_future.IsReady());
}

TEST_F(DataProtectionClipboardDistilledURLTest, CopyTextToClipboard_Allowed) {
  ui::Clipboard::GetForCurrentThread()->Clear(ui::ClipboardBuffer::kCopyPaste);
  base::test::TestFuture<bool> copied_future;
  CopyTextToClipboard(*test_web_contents_->GetPrimaryMainFrame(), u"test text",
                      copied_future.GetCallback());
  EXPECT_TRUE(copied_future.Get());

  base::test::TestFuture<std::u16string> future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      future.GetCallback());
  EXPECT_EQ(future.Get(), u"test text");
}

TEST_F(DataProtectionClipboardDistilledURLTest, CopyTextToClipboard_Block) {
  SetBlockCopyingFromSourceURLRule();
  ui::Clipboard::GetForCurrentThread()->Clear(ui::ClipboardBuffer::kCopyPaste);
  base::test::TestFuture<bool> copied_future;
  CopyTextToClipboard(*test_web_contents_->GetPrimaryMainFrame(), u"test text",
                      copied_future.GetCallback());
  EXPECT_FALSE(copied_future.Get());

  base::test::TestFuture<std::u16string> future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      future.GetCallback());
  EXPECT_EQ(future.Get(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));
}

TEST_F(DataProtectionClipboardDistilledURLTest, CopyImageToClipboard_Allowed) {
  ui::Clipboard::GetForCurrentThread()->Clear(ui::ClipboardBuffer::kCopyPaste);
  const SkBitmap bitmap = gfx::test::CreateBitmap(3, 2);
  CopyImageToClipboard(*test_web_contents_->GetPrimaryMainFrame(), bitmap);

  base::test::TestFuture<const std::vector<uint8_t>&> future;
  ui::Clipboard::GetForCurrentThread()->ReadPng(ui::ClipboardBuffer::kCopyPaste,
                                                /*data_dst=*/std::nullopt,
                                                future.GetCallback());
  SkBitmap pasted_bitmap = gfx::PNGCodec::Decode(future.Get());
  ASSERT_FALSE(pasted_bitmap.isNull());
  EXPECT_TRUE(gfx::BitmapsAreEqual(bitmap, pasted_bitmap));
}

TEST_F(DataProtectionClipboardDistilledURLTest, CopyImageToClipboard_Block) {
  SetBlockCopyingFromSourceURLRule();
  ui::Clipboard::GetForCurrentThread()->Clear(ui::ClipboardBuffer::kCopyPaste);
  const SkBitmap bitmap = gfx::test::CreateBitmap(3, 2);
  CopyImageToClipboard(*test_web_contents_->GetPrimaryMainFrame(), bitmap);

  base::test::TestFuture<std::u16string> text_future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      text_future.GetCallback());
  EXPECT_EQ(text_future.Get(),
            l10n_util::GetStringUTF16(
                IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE));

  base::test::TestFuture<const std::vector<uint8_t>&> png_future;
  ui::Clipboard::GetForCurrentThread()->ReadPng(ui::ClipboardBuffer::kCopyPaste,
                                                /*data_dst=*/std::nullopt,
                                                png_future.GetCallback());
  EXPECT_TRUE(png_future.Get().empty());
}

TEST_F(DataProtectionClipboardTest, PrepopulateFindBarTextAllowed) {
  data_controls::SetDataControls(profile_->GetPrefs(), {R"({
                    "sources": {
                      "urls": ["source.com"]
                    },
                    "destinations": {
                      "urls": ["blocked.com"]
                    },
                    "restrictions": [
                      {"class": "CLIPBOARD", "level": "BLOCK"}
                    ]
                  })"});

  content::ClipboardEndpoint source = CopyEndpoint(GURL("https://source.com"));
  content::ClipboardEndpoint destination_allowed =
      CopyEndpoint(GURL("https://allowed.com"));
  content::ClipboardEndpoint destination_blocked =
      CopyEndpoint(GURL("https://blocked.com"));

  EXPECT_TRUE(PrepopulateFindBarTextAllowed(source, destination_allowed));
  EXPECT_FALSE(PrepopulateFindBarTextAllowed(source, destination_blocked));
}

namespace {

// A clipboard whose `ReadData()` is held until `ResumeReadData()`, as the
// Windows and X11 clipboards answer it asynchronously. This lets a test change
// the destination of a find bar paste while the clipboard's source is read.
class DeferredReadDataClipboard : public ui::TestClipboard {
 public:
  void ReadData(const ui::ClipboardFormatType& format,
                const std::optional<ui::DataTransferEndpoint>& data_dst,
                ReadDataCallback callback) const override {
    ASSERT_FALSE(has_pending_read());
    pending_format_ = format;
    pending_data_dst_ = data_dst;
    pending_callback_ = std::move(callback);
  }

  bool has_pending_read() const { return !pending_callback_.is_null(); }

  void ResumeReadData() {
    ASSERT_TRUE(has_pending_read());
    ui::TestClipboard::ReadData(std::exchange(pending_format_, {}),
                                std::exchange(pending_data_dst_, std::nullopt),
                                std::move(pending_callback_));
  }

 private:
  mutable ui::ClipboardFormatType pending_format_;
  mutable std::optional<ui::DataTransferEndpoint> pending_data_dst_;
  mutable ReadDataCallback pending_callback_;
};

// Tests for `ReplacePasteToFindBar()` with data tracked as replaced in the OS
// clipboard by a copy made from `source_page_`.
class DataProtectionClipboardFindBarTest : public DataProtectionClipboardTest {
 public:
  void SetUp() override {
    DataProtectionClipboardTest::SetUp();
    source_page_ =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
    content::WebContentsTester::For(source_page_.get())
        ->NavigateAndCommit(GURL("https://source.com"));
    other_profile_page_ = content::WebContentsTester::CreateTestWebContents(
        profile_manager_.CreateTestingProfile("find-bar-other-user"), nullptr);
    content::WebContentsTester::For(other_profile_page_.get())
        ->NavigateAndCommit(GURL("https://other.com"));
  }

  void TearDown() override {
    // Frees the default test clipboard from `SetUp()`, or one installed by
    // `UseDeferredReadDataClipboard()` and any read it still holds, so that
    // neither the clipboard nor a pending read outlives the test.
    ui::Clipboard::DestroyClipboardForCurrentThread();
    DataProtectionClipboardTest::TearDown();
  }

  // Replaces the clipboard with one that holds `ReadData()`. Call this before
  // writing to the clipboard, as its data doesn't carry over.
  DeferredReadDataClipboard& UseDeferredReadDataClipboard() {
    ui::Clipboard::DestroyClipboardForCurrentThread();
    auto clipboard = std::make_unique<DeferredReadDataClipboard>();
    DeferredReadDataClipboard& clipboard_ref = *clipboard;
    ui::Clipboard::SetClipboardForCurrentThread(std::move(clipboard));
    return clipboard_ref;
  }

  // Puts `text` in the OS clipboard as a copy from `source_page_` would, so
  // that the source of the clipboard resolves to that page.
  void WriteClipboardTextFromSourcePage(std::u16string text) {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste,
                                     std::make_unique<ui::DataTransferEndpoint>(
                                         source_page_->GetLastCommittedURL()));
    content::AddSourceDataToClipboardWriter(
        writer, *source_page_->GetPrimaryMainFrame());
    writer.WriteText(std::move(text));
  }

  std::optional<std::u16string> ReplacePasteToFindBarOf(
      content::WebContents* web_contents) {
    base::test::TestFuture<std::optional<std::u16string>> future;
    ReplacePasteToFindBar(web_contents, future.GetCallback());
    return future.Get();
  }

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> source_page_;
  std::unique_ptr<content::WebContents> other_profile_page_;
};

}  // namespace

TEST_F(DataProtectionClipboardFindBarTest, NoReplacedData) {
  WriteClipboardTextFromSourcePage(u"text");
  EXPECT_FALSE(ReplacePasteToFindBarOf(source_page_.get()));
  EXPECT_FALSE(ReplacePasteToFindBarOf(other_profile_page_.get()));
}

TEST_F(DataProtectionClipboardFindBarTest, KeptInManagedBrowser) {
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);

  // Data kept in the whole browser is restored in the find bar of any profile.
  EXPECT_EQ(ReplacePasteToFindBarOf(source_page_.get()), u"kept");
  EXPECT_EQ(ReplacePasteToFindBarOf(other_profile_page_.get()), u"kept");
}

TEST_F(DataProtectionClipboardFindBarTest, KeptInManagedProfile) {
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedProfile);

  // Data kept in the profile it was copied from is only restored in the find
  // bar of that profile.
  EXPECT_EQ(ReplacePasteToFindBarOf(source_page_.get()), u"kept");
  EXPECT_FALSE(ReplacePasteToFindBarOf(other_profile_page_.get()));
}

TEST_F(DataProtectionClipboardFindBarTest, Blocked) {
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(u"blocked",
                             data_controls::CopyRestrictionLevel::kBlocked);

  // Blocked data is never restored in the find bar, even for the page it was
  // copied from, as it could then be copied back out of the find bar.
  EXPECT_FALSE(ReplacePasteToFindBarOf(source_page_.get()));
  EXPECT_FALSE(ReplacePasteToFindBarOf(other_profile_page_.get()));
}

TEST_F(DataProtectionClipboardFindBarTest, OngoingScan) {
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(u"scanning",
                             data_controls::CopyRestrictionLevel::kOngoingScan);

  EXPECT_FALSE(ReplacePasteToFindBarOf(source_page_.get()));
  EXPECT_FALSE(ReplacePasteToFindBarOf(other_profile_page_.get()));
}

TEST_F(DataProtectionClipboardFindBarTest, DestinationAliveAfterClipboardRead) {
  DeferredReadDataClipboard& clipboard = UseDeferredReadDataClipboard();
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);

  base::test::TestFuture<std::optional<std::u16string>> future;
  ReplacePasteToFindBar(source_page_.get(), future.GetCallback());
  ASSERT_TRUE(clipboard.has_pending_read());
  EXPECT_FALSE(future.IsReady());

  clipboard.ResumeReadData();
  EXPECT_EQ(future.Get(), u"kept");
}

TEST_F(DataProtectionClipboardFindBarTest,
       DestinationTabClosedDuringClipboardRead) {
  DeferredReadDataClipboard& clipboard = UseDeferredReadDataClipboard();
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  std::unique_ptr<content::WebContents> destination =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContentsTester::For(destination.get())
      ->NavigateAndCommit(GURL("https://destination.com"));

  base::test::TestFuture<std::optional<std::u16string>> future;
  ReplacePasteToFindBar(destination.get(), future.GetCallback());
  ASSERT_TRUE(clipboard.has_pending_read());

  destination.reset();
  clipboard.ResumeReadData();

  // The find bar's tab is gone, so the replaced data isn't restored.
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get());
}

TEST_F(DataProtectionClipboardFindBarTest,
       DestinationFrameReplacedDuringClipboardRead) {
  DeferredReadDataClipboard& clipboard = UseDeferredReadDataClipboard();
  WriteClipboardTextFromSourcePage(u"placeholder");
  TrackReplacedClipboardText(
      u"kept", data_controls::CopyRestrictionLevel::kKeptInManagedBrowser);
  std::unique_ptr<content::WebContents> destination =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  // A page kept in the back/forward cache keeps its frame alive.
  content::DisableBackForwardCacheForTesting(
      destination.get(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  content::WebContentsTester::For(destination.get())
      ->NavigateAndCommit(GURL("https://destination.com"));
  const content::GlobalRenderFrameHostId initial_frame_id =
      destination->GetPrimaryMainFrame()->GetGlobalId();

  base::test::TestFuture<std::optional<std::u16string>> future;
  ReplacePasteToFindBar(destination.get(), future.GetCallback());
  ASSERT_TRUE(clipboard.has_pending_read());

  content::WebContentsTester::For(destination.get())
      ->NavigateAndCommit(GURL("https://other-destination.com"));
  // The tab is still open, but the frame the paste was made into is gone.
  ASSERT_FALSE(content::RenderFrameHost::FromID(initial_frame_id));
  clipboard.ResumeReadData();

  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get());
}

class DataProtectionClipboardInitialEmptyDocumentPopupTest
    : public DataProtectionClipboardTest {
 public:
  void SetUp() override {
    DataProtectionClipboardTest::SetUp();
    scoped_features_.InitWithFeatures(
        {data_controls::kDataControlsSearchWith,
         enterprise_connectors::kContentAnalysisClipboardCopy},
        {});
    opener_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
    content::WebContentsTester::For(opener_web_contents_.get())
        ->NavigateAndCommit(GURL("https://source.com/page.html"));

    popup_web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_, opener_web_contents_->GetSiteInstance());
    auto simulator = content::NavigationSimulator::CreateRendererInitiated(
        GURL(url::kAboutBlankURL), popup_web_contents_->GetPrimaryMainFrame());
    simulator->SetInitiatorFrame(opener_web_contents_->GetPrimaryMainFrame());
    simulator->Commit();

    ASSERT_TRUE(popup_web_contents_->GetLastCommittedURL().IsAboutBlank());
    ASSERT_EQ(
        popup_web_contents_->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
        url::Origin::Create(GURL("https://source.com")));
  }

  void SetBlockCopyingFromSourceURLRule() {
    data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["source.com"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
    })"});
  }

  void SetBlockCopyingFromWildcardURLRule() {
    data_controls::SetDataControls(profile_->GetPrefs(), {R"({
        "sources": {
          "urls": ["*"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
    })"});
  }

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> opener_web_contents_;
  std::unique_ptr<content::WebContents> popup_web_contents_;
};

TEST_F(DataProtectionClipboardInitialEmptyDocumentPopupTest,
       CopyBlockedBySourceURLRule) {
  SetBlockCopyingFromSourceURLRule();

  auto endpoint = content::CreateClipboardEndpoint(
      *popup_web_contents_->GetPrimaryMainFrame());
  ASSERT_TRUE(endpoint.data_transfer_endpoint());
  ASSERT_TRUE(endpoint.data_transfer_endpoint()->GetURL());
  EXPECT_EQ(*endpoint.data_transfer_endpoint()->GetURL(),
            GURL("https://source.com/"));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(endpoint, CopyMetadata(),
                                 MakeClipboardPasteData("confidential", "", {}),
                                 future.GetCallback());
  auto data = future.Get<1>();
  EXPECT_TRUE(data.empty());
  EXPECT_FALSE(IsClipboardCopyAllowedByPolicyForUI(popup_web_contents_.get()));
  EXPECT_FALSE(IsSearchWithAllowed(popup_web_contents_.get()));
  EXPECT_FALSE(CanPopulateFindBarFromSelection(popup_web_contents_.get()));
}

TEST_F(DataProtectionClipboardInitialEmptyDocumentPopupTest,
       CopyBlockedByWildcardURLRuleOnUncommittedTabWithoutOpener) {
  SetBlockCopyingFromWildcardURLRule();

  std::unique_ptr<content::WebContents> uncommitted_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  ASSERT_TRUE(uncommitted_web_contents->GetLastCommittedURL().is_empty());
  ASSERT_TRUE(uncommitted_web_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());

  auto endpoint = content::CreateClipboardEndpoint(
      *uncommitted_web_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(endpoint.data_transfer_endpoint());
  ASSERT_TRUE(endpoint.data_transfer_endpoint()->GetURL());
  EXPECT_EQ(*endpoint.data_transfer_endpoint()->GetURL(),
            GURL(url::kAboutBlankURL));

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;
  IsClipboardCopyAllowedByPolicy(endpoint, CopyMetadata(),
                                 MakeClipboardPasteData("confidential", "", {}),
                                 future.GetCallback());
  auto data = future.Get<1>();
  EXPECT_TRUE(data.empty());
  EXPECT_FALSE(
      IsClipboardCopyAllowedByPolicyForUI(uncommitted_web_contents.get()));
  EXPECT_FALSE(IsSearchWithAllowed(uncommitted_web_contents.get()));
}

}  // namespace enterprise_data_protection
