// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_TEXT_INSERTION_H_
#define CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_TEXT_INSERTION_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"

namespace ui {
class TextInputClient;
}  // namespace ui

namespace ash {
namespace input_method {

class EditorTextInsertion {
 public:
  enum class InsertionStrategy {
    kInsertAsMultipleParagraphs,
    kInsertAsASingleParagraph,
  };

  enum class CommitResult {
    // The text was committed into the target.
    kCommitted,
    // Focus is in a transient state (no client, or a TEXT_INPUT_TYPE_NONE
    // client). The insertion keeps waiting until the timeout.
    kPending,
    // Focus moved to another text input client, or the target has an input
    // type the editor does not operate on (e.g. password). The insertion is
    // cancelled.
    kCancelled,
    // The insertion timed out.
    kTimedOut,
  };

  // `target` is the text input client the editor was triggered for. The text
  // is committed only if focus returns to it. If it does not within a short
  // timeout, the insertion times out.
  EditorTextInsertion(const std::string& text,
                      InsertionStrategy strategy,
                      base::WeakPtr<ui::TextInputClient> target);
  ~EditorTextInsertion();

  // Attempts to commit the pending text into `target`. The result tells
  // whether the text was committed, may be committed later (kPending), or will
  // never be committed (kCancelled or kTimedOut). The text is committed at
  // most once.
  CommitResult Commit();

  // Returns the length of the text to be inserted with this operation.
  int GetTextLength();

 private:
  enum State {
    kPending,
    kCommitted,
    kTimedOut,
    kCancelled,
  };

  // Invoked after the text insertion timeout has elapsed. The pending text can
  // no longer be committed after this.
  void OnInsertionTimeout();

  const std::string pending_text_;
  State state_;
  const InsertionStrategy strategy_;
  const base::WeakPtr<ui::TextInputClient> target_;
  base::OneShotTimer text_insertion_timeout_;
  base::WeakPtrFactory<EditorTextInsertion> weak_ptr_factory_{this};
};

}  // namespace input_method
}  // namespace ash

#endif  // CHROME_BROWSER_ASH_INPUT_METHOD_EDITOR_TEXT_INSERTION_H_
