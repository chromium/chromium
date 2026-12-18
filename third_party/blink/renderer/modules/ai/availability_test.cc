// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/availability.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

TEST(AvailabilityTest, HandleModelAvailabilityCheckResultNullExecutionContext) {
  EXPECT_EQ(
      HandleModelAvailabilityCheckResult(
          /*execution_context=*/nullptr,
          AIMetrics::AISessionType::kLanguageModel,
          mojom::blink::ModelAvailabilityCheckResult::kUnavailableUnknown),
      Availability::kUnavailable);
}

TEST(AvailabilityTest, MeteredNetworkReturnsUnavailableAndLogsConsoleWarning) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  EXPECT_EQ(
      HandleModelAvailabilityCheckResult(
          scope.GetExecutionContext(), AIMetrics::AISessionType::kLanguageModel,
          mojom::blink::ModelAvailabilityCheckResult::
              kUnavailableMeteredNetwork),
      Availability::kUnavailable);

  const ConsoleMessageStorage& message_storage =
      scope.GetPage().GetConsoleMessageStorage();
  ASSERT_EQ(message_storage.size(), 1u);
  const auto* message = message_storage.at(0);
  EXPECT_EQ(message->GetLevel(), mojom::blink::ConsoleMessageLevel::kWarning);
  EXPECT_EQ(message->Message(),
            "The on-device model is not available because the device is on a "
            "metered network connection.");

  const auto& issues = scope.GetPage().GetInspectorIssueStorage();
  ASSERT_EQ(issues.size(), 1u);
  auto* details =
      issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
  ASSERT_TRUE(details);
  EXPECT_EQ(details->getApi(),
            protocol::Audits::BuiltInAIApiEnum::LanguageModel);
  EXPECT_EQ(
      details->getReason(),
      protocol::Audits::BuiltInAIIssueReasonEnum::MeteredConnectionBlocked);
}

}  // namespace blink
