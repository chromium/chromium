// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"

#include <array>
#include <optional>
#include <string_view>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {
namespace {

namespace Api = protocol::Audits::BuiltInAIApiEnum;
namespace Reason = protocol::Audits::BuiltInAIIssueReasonEnum;

TEST(InspectorAuditsIssueTest, ReportBuiltInAIIssueMapsAllApisAndReasons) {
  test::TaskEnvironment task_environment;
  DummyPageHolder page_holder;
  auto* window = page_holder.GetFrame().DomWindow();
  auto& issues = page_holder.GetPage().GetInspectorIssueStorage();

  {
    using enum BuiltInAIApi;
    constexpr auto kApis =
        std::to_array<std::pair<BuiltInAIApi, std::string_view>>({
            {kTranslator, Api::Translator},
            {kLanguageDetector, Api::LanguageDetector},
            {kLanguageModel, Api::LanguageModel},
            {kSummarizer, Api::Summarizer},
            {kWriter, Api::Writer},
            {kRewriter, Api::Rewriter},
            {kProofreader, Api::Proofreader},
        });
    static_assert(kApis.size() == static_cast<size_t>(kMaxValue) + 1);

    for (const auto& [api, expected_api] : kApis) {
      issues.Clear();
      AuditsIssue::ReportBuiltInAIIssue(
          window, api, BuiltInAIIssueReason::kOffline, g_empty_string,
          g_empty_string, nullptr);
      ASSERT_EQ(issues.size(), 1u);
      auto* issue = issues.at(0);
      EXPECT_EQ(issue->getCode(),
                protocol::Audits::InspectorIssueCodeEnum::BuiltInAIIssue);
      auto* details = issue->getDetails()->getBuiltInAIIssueDetails(nullptr);
      ASSERT_TRUE(details);
      EXPECT_EQ(details->getApi().Utf8(), expected_api);
      EXPECT_EQ(details->getReason(), Reason::Offline);
      EXPECT_FALSE(details->hasSourceLanguage());
      EXPECT_FALSE(details->hasTargetLanguage());
      EXPECT_FALSE(details->hasSourceCodeLocation());
    }
  }

  {
    using enum BuiltInAIIssueReason;
    constexpr auto kReasons =
        std::to_array<std::pair<BuiltInAIIssueReason, std::string_view>>({
            {kUnsupportedLanguage, Reason::UnsupportedLanguage},
            {kUnsupportedDevice, Reason::UnsupportedDevice},
            {kDisallowedByPolicy, Reason::DisallowedByPolicy},
            {kInvalidStoragePartition, Reason::InvalidStoragePartition},
            {kOffline, Reason::Offline},
            {kDataSaverEnabled, Reason::DataSaverEnabled},
            {kMeteredConnectionBlocked, Reason::MeteredConnectionBlocked},
            {kDownloadFailed, Reason::DownloadFailed},
            {kInsufficientDiskSpace, Reason::InsufficientDiskSpace},
            {kLanguagePackLimitExceeded, Reason::LanguagePackLimitExceeded},
            {kServiceLimitExceeded, Reason::ServiceLimitExceeded},
            {kInitializationFailed, Reason::InitializationFailed},
            {kDisabledByUserSetting, Reason::DisabledByUserSetting},
            {kModelNotAvailable, Reason::ModelNotAvailable},
        });
    static_assert(kReasons.size() == static_cast<size_t>(kMaxValue) + 1);

    for (const auto& [reason, expected_reason] : kReasons) {
      issues.Clear();
      AuditsIssue::ReportBuiltInAIIssue(window, BuiltInAIApi::kTranslator,
                                        reason, "en", "ja", nullptr);
      ASSERT_EQ(issues.size(), 1u);
      auto* issue = issues.at(0);
      EXPECT_EQ(issue->getCode(),
                protocol::Audits::InspectorIssueCodeEnum::BuiltInAIIssue);
      auto* details = issue->getDetails()->getBuiltInAIIssueDetails(nullptr);
      ASSERT_TRUE(details);
      EXPECT_EQ(details->getApi(), Api::Translator);
      EXPECT_EQ(details->getReason().Utf8(), expected_reason);
      EXPECT_EQ(details->getSourceLanguage(g_empty_string), "en");
      EXPECT_EQ(details->getTargetLanguage(g_empty_string), "ja");
      EXPECT_FALSE(details->hasSourceCodeLocation());
    }
  }
}

TEST(InspectorAuditsIssueTest, ReportBuiltInAIIssueGuardsAndLocation) {
  test::TaskEnvironment task_environment;
  std::optional<DummyPageHolder> page_holder;
  page_holder.emplace();
  auto* window = page_holder->GetFrame().DomWindow();
  auto& issues = page_holder->GetPage().GetInspectorIssueStorage();

  AuditsIssue::ReportBuiltInAIIssue(nullptr, BuiltInAIApi::kTranslator,
                                    BuiltInAIIssueReason::kOffline, "en", "ja",
                                    nullptr);
  EXPECT_EQ(issues.size(), 0u);

  auto MakeLocation = [](const String& url, unsigned line, unsigned column,
                         int script_id = 0) {
    return MakeGarbageCollected<SourceLocation>(url, String(), line, column,
                                                nullptr, script_id);
  };
  auto* unknown = MakeLocation(String(), 0, 0);
  EXPECT_TRUE(unknown->IsUnknown());
  for (SourceLocation* omitted :
       {static_cast<SourceLocation*>(nullptr), unknown,
        MakeLocation("https://example.com/", 0, 0),
        MakeLocation("https://example.com/", 1, 0),
        MakeLocation("https://example.com/", 0, 1)}) {
    issues.Clear();
    AuditsIssue::ReportBuiltInAIIssue(window, BuiltInAIApi::kTranslator,
                                      BuiltInAIIssueReason::kDownloadFailed,
                                      g_empty_string, g_empty_string, omitted);
    ASSERT_EQ(issues.size(), 1u);
    auto* details =
        issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
    ASSERT_TRUE(details);
    EXPECT_EQ(details->getApi(), Api::Translator);
    EXPECT_EQ(details->getReason(), Reason::DownloadFailed);
    EXPECT_FALSE(details->hasSourceLanguage());
    EXPECT_FALSE(details->hasTargetLanguage());
    EXPECT_FALSE(details->hasSourceCodeLocation());
  }

  issues.Clear();
  AuditsIssue::ReportBuiltInAIIssue(
      window, BuiltInAIApi::kTranslator, BuiltInAIIssueReason::kOffline, "en",
      "ja", MakeLocation("https://example.com/a.js", 3, 5, 42));
  ASSERT_EQ(issues.size(), 1u);
  auto* details = issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
  ASSERT_TRUE(details && details->hasSourceCodeLocation());
  EXPECT_EQ(details->getApi(), Api::Translator);
  EXPECT_EQ(details->getReason(), Reason::Offline);
  EXPECT_EQ(details->getSourceLanguage(g_empty_string), "en");
  EXPECT_EQ(details->getTargetLanguage(g_empty_string), "ja");
  auto* location = details->getSourceCodeLocation(nullptr);
  EXPECT_EQ(location->getUrl(), "https://example.com/a.js");
  EXPECT_EQ(location->getLineNumber(), 2);
  EXPECT_EQ(location->getColumnNumber(), 4);
  EXPECT_EQ(location->getScriptId(g_empty_string), "42");

  Persistent<Page> page = &page_holder->GetPage();
  Persistent<LocalDOMWindow> destroyed_window = window;
  page->GetInspectorIssueStorage().Clear();
  page_holder.reset();
  EXPECT_TRUE(destroyed_window->IsContextDestroyed());
  AuditsIssue::ReportBuiltInAIIssue(destroyed_window, BuiltInAIApi::kTranslator,
                                    BuiltInAIIssueReason::kOffline, "en", "ja",
                                    nullptr);
  EXPECT_EQ(page->GetInspectorIssueStorage().size(), 0u);
}

}  // namespace
}  // namespace blink
