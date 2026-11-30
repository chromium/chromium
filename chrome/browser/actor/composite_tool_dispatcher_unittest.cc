// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/composite_tool_dispatcher.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/test/gtest_util.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {

namespace {

constexpr char kCompositeToolName[] = "TestCompositeTool";

class TestCompositeDispatcher : public CompositeToolDispatcher {
 public:
  using SequenceBuilder =
      base::OnceCallback<StepGenerators(TestCompositeDispatcher*)>;

  explicit TestCompositeDispatcher(SequenceBuilder builder)
      : CompositeToolDispatcher(kCompositeToolName),
        builder_(std::move(builder)) {}
  ~TestCompositeDispatcher() override = default;

  using CompositeToolDispatcher::AdoptedResult;
  using CompositeToolDispatcher::GetMergedResult;
  using CompositeToolDispatcher::SkipStep;

  int get_tool_sequence_calls() const { return get_tool_sequence_calls_; }

 protected:
  // CompositeToolDispatcher:
  StepGenerators GetToolSequence() override {
    ++get_tool_sequence_calls_;
    return std::move(builder_).Run(this);
  }

 private:
  SequenceBuilder builder_;
  int get_tool_sequence_calls_ = 0;
};

ToolResultWithLatencyInfo MakeToolResult(
    base::TimeTicks start,
    base::TimeTicks end,
    mojom::ActionResultPtr action_result,
    std::string_view tool_name,
    std::vector<InterceptedJavaScriptDialog> dialogs = {}) {
  return ToolResultWithLatencyInfo(start, end, std::move(action_result),
                                   tool_name, std::move(dialogs));
}

ToolResultWithLatencyInfo MakeToolResult(
    mojom::ActionResultPtr action_result,
    std::string_view tool_name,
    std::vector<InterceptedJavaScriptDialog> dialogs = {}) {
  return MakeToolResult(base::TimeTicks() + base::Seconds(1),
                        base::TimeTicks() + base::Seconds(2),
                        std::move(action_result), tool_name,
                        std::move(dialogs));
}

// Verifies that GetToolSequence() is not called during construction, is called
// on the first GetNext(), and is not called again on subsequent GetNext()
// calls.
TEST(CompositeToolDispatcherTest, InitializeToolSequenceInFirstGetNext) {
  MockToolDelegate delegate;
  TestCompositeDispatcher dispatcher(
      base::BindOnce([](TestCompositeDispatcher* self) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                }),
            base::BindOnce(
                [](TestCompositeDispatcher* self, ToolDelegate&,
                   const ToolResultWithLatencyInfo*)
                    -> CompositeToolDispatcher::StepResult {
                  return self->GetMergedResult();
                },
                base::Unretained(self)));
      }));

  EXPECT_EQ(dispatcher.get_tool_sequence_calls(), 0);

  auto step1 = dispatcher.GetNext(delegate);
  EXPECT_EQ(dispatcher.get_tool_sequence_calls(), 1);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step1));
  dispatcher.OnToolCompleted(MakeToolResult(MakeOkResult(), "SubTool1"));

  auto step2 = dispatcher.GetNext(delegate);
  EXPECT_EQ(dispatcher.get_tool_sequence_calls(), 1);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(step2));
  EXPECT_TRUE(std::get<ToolResultWithLatencyInfo>(step2).tool_result.Ok());
}

// Verifies that each follow-up step receives the unmerged result of the
// immediately preceding tool, and that GetMergedResult() combines latency,
// dialogs, and adopts the composite tool name.
TEST(CompositeToolDispatcherTest, MultiStepSequenceAndMergedResult) {
  MockToolDelegate delegate;
  const base::TimeTicks t0 = base::TimeTicks() + base::Seconds(10);
  const base::TimeTicks t1 = base::TimeTicks() + base::Seconds(11);
  const base::TimeTicks t2 = base::TimeTicks() + base::Seconds(12);
  const base::TimeTicks t3 = base::TimeTicks() + base::Seconds(15);

  const InterceptedJavaScriptDialog dialog1{JavaScriptDialogType::kAlert,
                                            "first"};
  const InterceptedJavaScriptDialog dialog2{JavaScriptDialogType::kConfirm,
                                            "second"};

  std::string step2_seen_tool_name;
  std::string step3_seen_tool_name;
  size_t step3_seen_dialog_count = 0;

  TestCompositeDispatcher dispatcher(base::BindOnce(
      [](std::string* step2_seen_tool_name, std::string* step3_seen_tool_name,
         size_t* step3_seen_dialog_count, TestCompositeDispatcher* self) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                }),
            base::BindOnce(
                [](std::string* seen_name, ToolDelegate&,
                   const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  CHECK(prev_result);
                  *seen_name = prev_result->tool_name;
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                },
                step2_seen_tool_name),
            base::BindOnce(
                [](TestCompositeDispatcher* self, std::string* seen_name,
                   size_t* seen_dialogs, ToolDelegate&,
                   const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  CHECK(prev_result);
                  *seen_name = prev_result->tool_name;
                  *seen_dialogs = prev_result->javascript_dialogs.size();
                  return self->GetMergedResult();
                },
                base::Unretained(self), step3_seen_tool_name,
                step3_seen_dialog_count));
      },
      &step2_seen_tool_name, &step3_seen_tool_name, &step3_seen_dialog_count));

  // Step 1: returns first ToolRequest.
  auto step1 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step1));
  dispatcher.OnToolCompleted(
      MakeToolResult(t0, t1, MakeOkResult(), "SubTool1", {dialog1}));

  // Step 2: receives unmerged SubTool1 result, returns second ToolRequest.
  auto step2 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step2));
  EXPECT_EQ(step2_seen_tool_name, "SubTool1");
  dispatcher.OnToolCompleted(
      MakeToolResult(t2, t3, MakeOkResult(), "SubTool2", {dialog2}));

  // Step 3: receives unmerged SubTool2 result, returns merged result.
  auto step3 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(step3));
  EXPECT_EQ(step3_seen_tool_name, "SubTool2");
  EXPECT_EQ(step3_seen_dialog_count, 1u);

  const auto& merged = std::get<ToolResultWithLatencyInfo>(step3);
  EXPECT_EQ(merged.tool_name, kCompositeToolName);
  EXPECT_TRUE(merged.tool_result.Ok());
  EXPECT_EQ(merged.start_time, t0);
  EXPECT_EQ(merged.end_time, t3);
  ASSERT_EQ(merged.javascript_dialogs.size(), 2u);
  EXPECT_EQ(merged.javascript_dialogs[0], dialog1);
  EXPECT_EQ(merged.javascript_dialogs[1], dialog2);
}

// Verifies that returning a ToolResultWithLatencyInfo from an intermediate step
// terminates the sequence without invoking later steps, and that
// AdoptedResult() replaces the subtool's name with the composite tool's name
// while preserving the error details.
TEST(CompositeToolDispatcherTest, EarlyTerminationAndAdoptedResult) {
  MockToolDelegate delegate;
  bool step3_called = false;

  TestCompositeDispatcher dispatcher(base::BindOnce(
      [](bool* step3_called, TestCompositeDispatcher* self) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  // Because this is a unit test the tool is never run; the
                  // result comes from the manual OnToolCompleted() call below.
                  return std::make_unique<FakeToolRequest>(ToolResult::Error(
                      ToolError(mojom::ActionResultCode::kTabWentAway)));
                }),
            base::BindOnce(
                [](TestCompositeDispatcher* self, ToolDelegate&,
                   const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  CHECK(prev_result);
                  if (!prev_result->tool_result.Ok()) {
                    return self->AdoptedResult(*prev_result);
                  }
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                },
                base::Unretained(self)),
            base::BindOnce(
                [](TestCompositeDispatcher* self, bool* step3_called,
                   ToolDelegate&, const ToolResultWithLatencyInfo*)
                    -> CompositeToolDispatcher::StepResult {
                  *step3_called = true;
                  return self->GetMergedResult();
                },
                base::Unretained(self), step3_called));
      },
      &step3_called));

  auto step1 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step1));
  dispatcher.OnToolCompleted(MakeToolResult(
      MakeResult(mojom::ActionResultCode::kTabWentAway,
                 /*requires_page_stabilization=*/false, "step 1 failed"),
      "SubTool1"));

  auto step2 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(step2));
  EXPECT_FALSE(step3_called);

  const auto& result = std::get<ToolResultWithLatencyInfo>(step2);
  EXPECT_EQ(result.tool_name, kCompositeToolName);
  EXPECT_FALSE(result.tool_result.Ok());
  EXPECT_EQ(result.tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(result.tool_result.deprecated_action_result()->message,
            "step 1 failed");
}

// Verifies that returning a ToolRequest from the final step (which is required
// to return a ToolResultWithLatencyInfo) fails a CHECK in GetNext().
TEST(CompositeToolDispatcherTest, FinalStepReturningToolRequestCrashes) {
  MockToolDelegate delegate;
  TestCompositeDispatcher dispatcher(
      base::BindOnce([](TestCompositeDispatcher*) {
        return CompositeToolDispatcher::DefineToolSequence(base::BindOnce(
            [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
              return std::make_unique<FakeToolRequest>(ToolResult::Success());
            }));
      }));

  EXPECT_CHECK_DEATH((void)dispatcher.GetNext(delegate));
}

// Verifies that returning SkipStep() from the first step immediately invokes
// the second step with nullptr as its previous result and returns its action.
TEST(CompositeToolDispatcherTest, SkipFirstStep) {
  MockToolDelegate delegate;
  bool step2_called = false;
  bool step2_saw_null_prev_result = false;

  TestCompositeDispatcher dispatcher(base::BindOnce(
      [](bool* step2_called, bool* step2_saw_null_prev_result,
         TestCompositeDispatcher* self) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  return TestCompositeDispatcher::SkipStep();
                }),
            base::BindOnce(
                [](bool* step2_called, bool* step2_saw_null_prev_result,
                   ToolDelegate&, const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  *step2_called = true;
                  *step2_saw_null_prev_result = (prev_result == nullptr);
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                },
                step2_called, step2_saw_null_prev_result),
            base::BindOnce(
                [](TestCompositeDispatcher* self, ToolDelegate&,
                   const ToolResultWithLatencyInfo*)
                    -> CompositeToolDispatcher::StepResult {
                  return self->GetMergedResult();
                },
                base::Unretained(self)));
      },
      &step2_called, &step2_saw_null_prev_result));

  auto step = dispatcher.GetNext(delegate);
  EXPECT_TRUE(step2_called);
  EXPECT_TRUE(step2_saw_null_prev_result);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step));

  dispatcher.OnToolCompleted(MakeToolResult(MakeOkResult(), "SubTool2"));

  auto final_step = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(final_step));
  const auto& result = std::get<ToolResultWithLatencyInfo>(final_step);
  EXPECT_EQ(result.tool_name, kCompositeToolName);
  EXPECT_TRUE(result.tool_result.Ok());
}

// Verifies that returning SkipStep() from an intermediate step preserves the
// preceding completed tool's result for the next step.
TEST(CompositeToolDispatcherTest, SkipIntermediateStepPreservesPrevResult) {
  MockToolDelegate delegate;
  std::string step3_seen_tool_name;

  TestCompositeDispatcher dispatcher(base::BindOnce(
      [](std::string* step3_seen_tool_name, TestCompositeDispatcher* self) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                }),
            base::BindOnce(
                [](ToolDelegate&, const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  CHECK(prev_result);
                  return TestCompositeDispatcher::SkipStep();
                }),
            base::BindOnce(
                [](TestCompositeDispatcher* self, std::string* seen_name,
                   ToolDelegate&, const ToolResultWithLatencyInfo* prev_result)
                    -> CompositeToolDispatcher::StepResult {
                  CHECK(prev_result);
                  *seen_name = prev_result->tool_name;
                  return self->GetMergedResult();
                },
                base::Unretained(self), step3_seen_tool_name));
      },
      &step3_seen_tool_name));

  auto step1 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step1));
  dispatcher.OnToolCompleted(MakeToolResult(MakeOkResult(), "SubTool1"));

  auto final_step = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(final_step));
  EXPECT_EQ(step3_seen_tool_name, "SubTool1");
  const auto& result = std::get<ToolResultWithLatencyInfo>(final_step);
  EXPECT_EQ(result.tool_name, kCompositeToolName);
  EXPECT_TRUE(result.tool_result.Ok());
}

// Verifies that returning SkipStep() from the final step fails a CHECK.
TEST(CompositeToolDispatcherTest, SkipFinalStepCrashes) {
  MockToolDelegate delegate;
  TestCompositeDispatcher dispatcher(
      base::BindOnce([](TestCompositeDispatcher*) {
        return CompositeToolDispatcher::DefineToolSequence(
            base::BindOnce(
                [](ToolDelegate&) -> CompositeToolDispatcher::StepResult {
                  return std::make_unique<FakeToolRequest>(
                      ToolResult::Success());
                }),
            base::BindOnce([](ToolDelegate&, const ToolResultWithLatencyInfo*)
                               -> CompositeToolDispatcher::StepResult {
              return TestCompositeDispatcher::SkipStep();
            }));
      }));

  auto step1 = dispatcher.GetNext(delegate);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(step1));
  dispatcher.OnToolCompleted(MakeToolResult(MakeOkResult(), "SubTool1"));

  EXPECT_CHECK_DEATH(dispatcher.GetNext(delegate));
}

}  // namespace

}  // namespace actor
