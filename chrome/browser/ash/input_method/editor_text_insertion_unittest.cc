// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/editor_text_insertion.h"

#include <memory>
#include <string>

#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/mock_ime_input_context_handler.h"
#include "ui/base/ime/fake_text_input_client.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/mock_input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"

namespace ash::input_method {
namespace {

using CommitResult = EditorTextInsertion::CommitResult;
using InsertionStrategy = EditorTextInsertion::InsertionStrategy;

// A MockIMEInputContextHandler that exposes an input method, so that the
// focused text input client can be queried.
class FakeInputContextHandler : public MockIMEInputContextHandler {
 public:
  // `input_method` must outlive `this`.
  explicit FakeInputContextHandler(ui::InputMethod* input_method)
      : input_method_(CHECK_DEREF(input_method)) {}

  ui::InputMethod* GetInputMethod() override { return &input_method_.get(); }

 private:
  const raw_ref<ui::InputMethod> input_method_;
};

class EditorTextInsertionTest : public testing::Test {
 public:
  void SetUp() override {
    IMEBridge::Get()->SetInputContextHandler(&input_context_handler_);
  }

  void TearDown() override {
    input_method_.SetFocusedTextInputClient(nullptr);
    IMEBridge::Get()->SetInputContextHandler(nullptr);
  }

  void Focus(ui::TextInputClient* client) {
    input_method_.SetFocusedTextInputClient(client);
  }

  std::unique_ptr<EditorTextInsertion> CreateInsertion(
      ui::TextInputClient* target) {
    return std::make_unique<EditorTextInsertion>(
        "hello", InsertionStrategy::kInsertAsMultipleParagraphs,
        target->AsWeakPtr());
  }

  int commit_count() const {
    return input_context_handler_.commit_text_call_count();
  }

  const std::u16string& last_commit_text() const {
    return input_context_handler_.last_commit_text();
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

 private:
  ui::MockInputMethod input_method_{/*ime_key_event_dispatcher=*/nullptr};
  FakeInputContextHandler input_context_handler_{&input_method_};
};

TEST_F(EditorTextInsertionTest, CommitsWhenFocusReturnsToTarget) {
  for (ui::TextInputType type :
       {ui::TEXT_INPUT_TYPE_TEXT, ui::TEXT_INPUT_TYPE_TEXT_AREA,
        ui::TEXT_INPUT_TYPE_CONTENT_EDITABLE}) {
    SCOPED_TRACE(type);
    ui::FakeTextInputClient target(type);
    std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);
    const int count_before = commit_count();

    Focus(&target);

    EXPECT_EQ(insertion->Commit(), CommitResult::kCommitted);
    EXPECT_EQ(commit_count(), count_before + 1);
    EXPECT_EQ(last_commit_text(), u"hello");
    Focus(nullptr);
  }
}

// The type is compared by group: another editable type is accepted.
TEST_F(EditorTextInsertionTest, CommitsWhenTargetTypeChangesWithinGroup) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

  target.set_text_input_type(ui::TEXT_INPUT_TYPE_CONTENT_EDITABLE);
  Focus(&target);

  EXPECT_EQ(insertion->Commit(), CommitResult::kCommitted);
  EXPECT_EQ(commit_count(), 1);
}

TEST_F(EditorTextInsertionTest, KeepsWaitingWhileNoClientIsFocused) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

  Focus(nullptr);
  EXPECT_EQ(insertion->Commit(), CommitResult::kPending);

  Focus(&target);
  EXPECT_EQ(insertion->Commit(), CommitResult::kCommitted);
  EXPECT_EQ(commit_count(), 1);
}

// E.g. Sheets focuses a TEXT_INPUT_TYPE_NONE client before the real field
// (b/193191845).
TEST_F(EditorTextInsertionTest, KeepsWaitingWhileTypeNoneClientIsFocused) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  ui::FakeTextInputClient none_client(ui::TEXT_INPUT_TYPE_NONE);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

  Focus(&none_client);
  EXPECT_EQ(insertion->Commit(), CommitResult::kPending);

  Focus(&target);
  EXPECT_EQ(insertion->Commit(), CommitResult::kCommitted);
  EXPECT_EQ(commit_count(), 1);
}

TEST_F(EditorTextInsertionTest, CancelsWhenAnotherClientIsFocused) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  ui::FakeTextInputClient other(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

  Focus(&other);
  EXPECT_EQ(insertion->Commit(), CommitResult::kCancelled);

  // Going back to the target does not revive the insertion.
  Focus(&target);
  EXPECT_EQ(insertion->Commit(), CommitResult::kCancelled);
  EXPECT_EQ(commit_count(), 0);
}

TEST_F(EditorTextInsertionTest, CancelsWhenTargetHasDisallowedType) {
  for (ui::TextInputType type :
       {ui::TEXT_INPUT_TYPE_PASSWORD, ui::TEXT_INPUT_TYPE_URL,
        ui::TEXT_INPUT_TYPE_SEARCH}) {
    SCOPED_TRACE(type);
    ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
    std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

    target.set_text_input_type(type);
    Focus(&target);

    EXPECT_EQ(insertion->Commit(), CommitResult::kCancelled);
    EXPECT_EQ(commit_count(), 0);
    Focus(nullptr);
  }
}

TEST_F(EditorTextInsertionTest, CancelsWhenTargetIsGone) {
  auto target =
      std::make_unique<ui::FakeTextInputClient>(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion =
      CreateInsertion(target.get());
  target.reset();

  ui::FakeTextInputClient other(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  Focus(&other);

  EXPECT_EQ(insertion->Commit(), CommitResult::kCancelled);
  EXPECT_EQ(commit_count(), 0);
}

TEST_F(EditorTextInsertionTest, DoesNotCommitAfterTimeout) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);

  // Longer than the insertion timeout (1 second).
  task_environment_.FastForwardBy(base::Seconds(2));
  Focus(&target);

  EXPECT_EQ(insertion->Commit(), CommitResult::kTimedOut);
  EXPECT_EQ(commit_count(), 0);
}

TEST_F(EditorTextInsertionTest, CommitsAtMostOnce) {
  ui::FakeTextInputClient target(ui::TEXT_INPUT_TYPE_TEXT_AREA);
  std::unique_ptr<EditorTextInsertion> insertion = CreateInsertion(&target);
  Focus(&target);
  ASSERT_EQ(insertion->Commit(), CommitResult::kCommitted);

  EXPECT_EQ(insertion->Commit(), CommitResult::kCommitted);

  EXPECT_EQ(commit_count(), 1);
}

}  // namespace
}  // namespace ash::input_method
