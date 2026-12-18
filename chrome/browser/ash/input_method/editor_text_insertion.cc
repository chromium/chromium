// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/editor_text_insertion.h"

#include <utility>

#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ash/input_method/editor_switch.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/text_input_target.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"

namespace ash {
namespace input_method {
namespace {

constexpr base::TimeDelta kInsertionTimeout = base::Seconds(1);

void ConcatenateParagraphs(std::string_view text, std::string* output) {
  std::string final_string;
  if (base::ReplaceChars(text, "\n", "", &final_string)) {
    *output = final_string;
    return;
  }
  *output = text;
}

}  // namespace

EditorTextInsertion::EditorTextInsertion(
    const std::string& text,
    EditorTextInsertion::InsertionStrategy strategy,
    base::WeakPtr<ui::TextInputClient> target)
    : pending_text_(text),
      state_(State::kPending),
      strategy_(strategy),
      target_(std::move(target)) {
  text_insertion_timeout_.Start(
      FROM_HERE, kInsertionTimeout,
      base::BindOnce(&EditorTextInsertion::OnInsertionTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
}

EditorTextInsertion::~EditorTextInsertion() = default;

EditorTextInsertion::CommitResult EditorTextInsertion::Commit() {
  switch (state_) {
    case State::kPending:
      break;
    case State::kCommitted:
      // Do not insert the text again.
      return CommitResult::kCommitted;
    case State::kTimedOut:
      return CommitResult::kTimedOut;
    case State::kCancelled:
      return CommitResult::kCancelled;
  }

  TextInputTarget* input = IMEBridge::Get()->GetInputContextHandler();
  if (!input) {
    return CommitResult::kPending;
  }

  ui::InputMethod* input_method = input->GetInputMethod();
  ui::TextInputClient* client =
      input_method ? input_method->GetTextInputClient() : nullptr;
  if (!client || client->GetTextInputType() == ui::TEXT_INPUT_TYPE_NONE) {
    // Transient state while focus moves back. Keep waiting.
    return CommitResult::kPending;
  }
  // Only the target's current input type matters, not the type at trigger
  // time: a page may move focus to another editable element (in the same
  // client) of a different type, which is fine. What matters is not to insert
  // into e.g. password or URL fields.
  if (client != target_.get() ||
      !IsInputTypeAllowedForEditor(client->GetTextInputType())) {
    // Focus went to another client, or the target is no longer of a type the
    // editor operates on. Do not insert; cancel instead.
    state_ = State::kCancelled;
    text_insertion_timeout_.Stop();
    return CommitResult::kCancelled;
  }
  state_ = State::kCommitted;
  text_insertion_timeout_.Stop();

  switch (strategy_) {
    case InsertionStrategy::kInsertAsMultipleParagraphs:
      input->CommitText(
          base::UTF8ToUTF16(pending_text_),
          ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      break;

    case InsertionStrategy::kInsertAsASingleParagraph:
      std::string concatenated_text;
      ConcatenateParagraphs(pending_text_, &concatenated_text);
      input->CommitText(
          base::UTF8ToUTF16(concatenated_text),
          ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      break;
  }

  return CommitResult::kCommitted;
}

int EditorTextInsertion::GetTextLength() {
  return pending_text_.size();
}

void EditorTextInsertion::OnInsertionTimeout() {
  state_ = State::kTimedOut;
}

}  // namespace input_method
}  // namespace ash
