// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_script_tool_rejection_handler.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/gurl.h"

namespace glic {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Return;
using ::testing::SizeIs;

struct RecordedRejectionIssue {
  std::string reason;
  std::string frame_id;
  std::vector<std::string> tool_names;

  bool operator==(const RecordedRejectionIssue&) const = default;
};

class WebMCPRejectionIssueCollector
    : public content::TestDevToolsProtocolClient {
 public:
  explicit WebMCPRejectionIssueCollector(content::WebContents* web_contents) {
    AttachToWebContents(web_contents);
    // Audits.enable returns FallThrough; use Async since there is no renderer.
    SendCommandAsync("Audits.enable");
  }

  explicit WebMCPRejectionIssueCollector(content::RenderFrameHost* rfh) {
    AttachToFrameTreeHost(rfh);
    SendCommandAsync("Audits.enable");
  }

  ~WebMCPRejectionIssueCollector() override { DetachProtocolClient(); }

  const std::vector<RecordedRejectionIssue>& issues() const { return issues_; }
  void ClearIssues() { issues_.clear(); }

 private:
  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {
    std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
        base::as_string_view(message), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    if (!parsed || parsed->FindStr("method") != "Audits.issueAdded") {
      return;
    }
    const base::DictValue* params = parsed->FindDict("params");
    if (!params || params->FindStrByDottedPath("issue.code") !=
                       "WebMCPToolRejectionIssue") {
      return;
    }
    const base::DictValue* details = params->FindDictByDottedPath(
        "issue.details.webMCPToolRejectionIssueDetails");
    if (!details) {
      return;
    }
    std::optional<std::string_view> reason = details->FindStr("reason");
    std::optional<std::string_view> frame_id = details->FindStr("frameId");
    const base::ListValue* names_list = details->FindList("toolNames");
    if (!reason || !frame_id || !names_list) {
      return;
    }
    std::vector<std::string> tool_names;
    tool_names.reserve(names_list->size());
    for (const base::Value& value : *names_list) {
      if (std::optional<std::string_view> name = value.GetIfStr()) {
        tool_names.emplace_back(*name);
      }
    }
    issues_.push_back(
        RecordedRejectionIssue{.reason = std::string(*reason),
                               .frame_id = std::string(*frame_id),
                               .tool_names = std::move(tool_names)});
  }

  std::vector<RecordedRejectionIssue> issues_;
};

class GlicScriptToolRejectionHandlerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  GlicScriptToolRejectionHandlerTest() {
    features_.InitAndEnableFeature(features::kGlicReportScriptToolRejections);
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com/"));
    ON_CALL(mock_tab_, GetContents()).WillByDefault(Return(web_contents()));
  }

 protected:
  int32_t tab_id() const { return mock_tab_.GetHandle().raw_value(); }

  base::UnguessableToken EnsureDocumentToken(content::RenderFrameHost* rfh) {
    return optimization_guide::DocumentIdentifierUserData::
        GetOrCreateForCurrentDocument(rfh)
            ->token();
  }

  mojom::ScriptToolRejectionPtr MakeRejection(
      mojom::ScriptToolRejectionReason reason,
      content::RenderFrameHost* rfh,
      std::vector<std::string> tool_names) {
    auto doc = mojom::ScriptToolRejectionDocument::New(
        tab_id(), EnsureDocumentToken(rfh), std::move(tool_names));
    std::vector<mojom::ScriptToolRejectionDocumentPtr> docs;
    docs.push_back(std::move(doc));
    return mojom::ScriptToolRejection::New(reason, std::move(docs));
  }

  tabs::MockTabInterface mock_tab_;

 private:
  base::test::ScopedFeatureList features_;
};

TEST_F(GlicScriptToolRejectionHandlerTest, ReportsOnlyForPrimaryPageFrames) {
  content::RenderFrameHost* same_origin_subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("same");
  same_origin_subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://example.com/same"), same_origin_subframe);

  content::RenderFrameHost* cross_origin_subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("cross");
  cross_origin_subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://other.example/cross"), cross_origin_subframe);

  std::unique_ptr<content::WebContents> inner_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(inner_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/inner"));
  content::RenderFrameHost* inner_rfh = inner_contents->GetPrimaryMainFrame();
  content::WebContents* inner_contents_ptr = inner_contents.get();
  content::RenderFrameHost* guest_placeholder =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("guest");
  web_contents()->AttachInnerWebContents(std::move(inner_contents),
                                         guest_placeholder,
                                         /*is_full_page=*/false);
  ASSERT_NE(inner_rfh->GetMainFrame(), main_rfh());

  WebMCPRejectionIssueCollector page_issues(web_contents());
  WebMCPRejectionIssueCollector cross_origin_issues(cross_origin_subframe);
  WebMCPRejectionIssueCollector inner_issues(inner_contents_ptr);

  std::vector<mojom::ScriptToolRejectionPtr> disallowed;
  disallowed.push_back(
      MakeRejection(mojom::ScriptToolRejectionReason::kSecurity, inner_rfh,
                    {"innerWebContentsTool"}));
  ReportScriptToolRejections(*profile(), disallowed);

  EXPECT_THAT(page_issues.issues(), IsEmpty());
  EXPECT_THAT(cross_origin_issues.issues(), IsEmpty());
  EXPECT_THAT(inner_issues.issues(), IsEmpty());

  std::vector<mojom::ScriptToolRejectionPtr> same_origin;
  same_origin.push_back(
      MakeRejection(mojom::ScriptToolRejectionReason::kSecurity,
                    same_origin_subframe, {"sameOriginTool"}));
  ReportScriptToolRejections(*profile(), same_origin);

  EXPECT_THAT(
      page_issues.issues(),
      ElementsAre(RecordedRejectionIssue{
          .reason = "Security",
          .frame_id = same_origin_subframe->GetDevToolsFrameToken().ToString(),
          .tool_names = {"sameOriginTool"}}));
  EXPECT_THAT(inner_issues.issues(), IsEmpty());

  // Clear before reporting `cross_origin_subframe` so non-site-isolated builds
  // (where `cross_origin_issues` aliases `page_issues`) see only the
  // cross-origin issue below.
  cross_origin_issues.ClearIssues();
  std::vector<mojom::ScriptToolRejectionPtr> cross_origin;
  cross_origin.push_back(
      MakeRejection(mojom::ScriptToolRejectionReason::kSecurity,
                    cross_origin_subframe, {"crossOriginTool"}));
  ReportScriptToolRejections(*profile(), cross_origin);

  EXPECT_THAT(
      cross_origin_issues.issues(),
      ElementsAre(RecordedRejectionIssue{
          .reason = "Security",
          .frame_id = cross_origin_subframe->GetDevToolsFrameToken().ToString(),
          .tool_names = {"crossOriginTool"}}));
  EXPECT_THAT(inner_issues.issues(), IsEmpty());
}

TEST_F(GlicScriptToolRejectionHandlerTest, CapsToolNameList) {
  WebMCPRejectionIssueCollector page_issues(web_contents());

  std::vector<std::string> tool_names;
  for (int i = 0; i < 65; ++i) {
    tool_names.push_back(base::StrCat({"tool_", base::NumberToString(i)}));
  }

  std::vector<mojom::ScriptToolRejectionPtr> rejections;
  rejections.push_back(MakeRejection(mojom::ScriptToolRejectionReason::kQuality,
                                     main_rfh(), std::move(tool_names)));
  ReportScriptToolRejections(*profile(), rejections);

  ASSERT_THAT(page_issues.issues(), SizeIs(1u));
  EXPECT_EQ(page_issues.issues()[0].reason, "Quality");
  EXPECT_THAT(page_issues.issues()[0].tool_names, SizeIs(64u));
  EXPECT_EQ(page_issues.issues()[0].tool_names.back(), "tool_63");
}

TEST_F(GlicScriptToolRejectionHandlerTest, PerDocumentCapAndNavigationReset) {
  WebMCPRejectionIssueCollector page_issues(web_contents());

  std::vector<mojom::ScriptToolRejectionPtr> rejections;
  for (int i = 0; i < 18; ++i) {
    rejections.push_back(
        MakeRejection(mojom::ScriptToolRejectionReason::kSecurity, main_rfh(),
                      {base::StrCat({"tool_", base::NumberToString(i)})}));
  }
  ReportScriptToolRejections(*profile(), rejections);
  EXPECT_THAT(page_issues.issues(), SizeIs(16u));

  // Navigating to a new document resets per-document deduplication and cap.
  NavigateAndCommit(GURL("https://example.com/next"));
  page_issues.ClearIssues();

  std::vector<mojom::ScriptToolRejectionPtr> after_nav;
  after_nav.push_back(MakeRejection(mojom::ScriptToolRejectionReason::kSecurity,
                                    main_rfh(), {"tool_0"}));
  ReportScriptToolRejections(*profile(), after_nav);

  EXPECT_THAT(page_issues.issues(),
              ElementsAre(RecordedRejectionIssue{
                  .reason = "Security",
                  .frame_id = main_rfh()->GetDevToolsFrameToken().ToString(),
                  .tool_names = {"tool_0"}}));
}

TEST_F(GlicScriptToolRejectionHandlerTest, IgnoresCrossProfileTab) {
  WebMCPRejectionIssueCollector page_issues(web_contents());
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  std::vector<mojom::ScriptToolRejectionPtr> rejections;
  rejections.push_back(MakeRejection(
      mojom::ScriptToolRejectionReason::kSecurity, main_rfh(), {"bookFlight"}));

  ReportScriptToolRejections(*otr_profile, rejections);
  EXPECT_THAT(page_issues.issues(), IsEmpty());

  ReportScriptToolRejections(*profile(), rejections);
  EXPECT_THAT(page_issues.issues(),
              ElementsAre(RecordedRejectionIssue{
                  .reason = "Security",
                  .frame_id = main_rfh()->GetDevToolsFrameToken().ToString(),
                  .tool_names = {"bookFlight"}}));
}

TEST_F(GlicScriptToolRejectionHandlerTest, CapsEntriesPerCall) {
  WebMCPRejectionIssueCollector page_issues(web_contents());

  // 32 empty outer rejections before a valid one must hit kMaxEntriesPerCall.
  std::vector<mojom::ScriptToolRejectionPtr> capped_rejections;
  for (int i = 0; i < 32; ++i) {
    capped_rejections.push_back(mojom::ScriptToolRejection::New(
        mojom::ScriptToolRejectionReason::kSecurity,
        std::vector<mojom::ScriptToolRejectionDocumentPtr>{}));
  }
  capped_rejections.push_back(
      MakeRejection(mojom::ScriptToolRejectionReason::kSecurity, main_rfh(),
                    {"droppedAfterRejectionCap"}));
  ReportScriptToolRejections(*profile(), capped_rejections);
  EXPECT_THAT(page_issues.issues(), IsEmpty());

  // 32 ignored documents before a valid one must hit kMaxEntriesPerCall.
  std::vector<mojom::ScriptToolRejectionDocumentPtr> capped_docs;
  for (int i = 0; i < 32; ++i) {
    capped_docs.push_back(mojom::ScriptToolRejectionDocument::New(
        std::nullopt, EnsureDocumentToken(main_rfh()),
        std::vector<std::string>{"missingTabId"}));
  }
  capped_docs.push_back(mojom::ScriptToolRejectionDocument::New(
      tab_id(), EnsureDocumentToken(main_rfh()),
      std::vector<std::string>{"droppedAfterDocumentCap"}));
  std::vector<mojom::ScriptToolRejectionPtr> capped_doc_rejections;
  capped_doc_rejections.push_back(mojom::ScriptToolRejection::New(
      mojom::ScriptToolRejectionReason::kSecurity, std::move(capped_docs)));
  ReportScriptToolRejections(*profile(), capped_doc_rejections);
  EXPECT_THAT(page_issues.issues(), IsEmpty());
}

class GlicScriptToolRejectionHandlerWebMCPDisabledTest
    : public GlicScriptToolRejectionHandlerTest {
 public:
  GlicScriptToolRejectionHandlerWebMCPDisabledTest() {
    features_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{blink::features::kWebMCP,
                               blink::features::kWebMCPv2});
  }

 private:
  base::test::ScopedFeatureList features_;
};

TEST_F(GlicScriptToolRejectionHandlerWebMCPDisabledTest,
       DisabledWhenWebMCPFeatureDisabled) {
  WebMCPRejectionIssueCollector page_issues(web_contents());

  std::vector<mojom::ScriptToolRejectionPtr> rejections;
  rejections.push_back(MakeRejection(
      mojom::ScriptToolRejectionReason::kSecurity, main_rfh(), {"bookFlight"}));
  ReportScriptToolRejections(*profile(), rejections);

  EXPECT_THAT(page_issues.issues(), IsEmpty());
}

class GlicScriptToolRejectionHandlerFeatureDisabledTest
    : public GlicScriptToolRejectionHandlerTest {
 public:
  GlicScriptToolRejectionHandlerFeatureDisabledTest() {
    features_.InitAndDisableFeature(features::kGlicReportScriptToolRejections);
  }

 private:
  base::test::ScopedFeatureList features_;
};

TEST_F(GlicScriptToolRejectionHandlerFeatureDisabledTest,
       DisabledWhenFeatureDisabled) {
  WebMCPRejectionIssueCollector page_issues(web_contents());

  std::vector<mojom::ScriptToolRejectionPtr> rejections;
  rejections.push_back(MakeRejection(
      mojom::ScriptToolRejectionReason::kSecurity, main_rfh(), {"bookFlight"}));
  ReportScriptToolRejections(*profile(), rejections);

  EXPECT_THAT(page_issues.issues(), IsEmpty());
}

}  // namespace
}  // namespace glic
