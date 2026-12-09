// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/commands/insert_line_break_command.h"

#include "third_party/blink/renderer/core/editing/editing_style.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"

namespace blink {

class InsertLineBreakCommandTest : public EditingTestBase {};

TEST_F(InsertLineBreakCommandTest, InsertToTextArea) {
  SetBodyContent("<textarea>foobar</textarea>");
  auto* field = To<TextControlElement>(QuerySelector("textarea"));
  field->setSelectionEnd(3);
  field->setSelectionStart(3);
  field->Focus();

  auto& command = *MakeGarbageCollected<InsertLineBreakCommand>(GetDocument());

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<textarea><div>foo<br>|bar</div></textarea>",
            GetSelectionTextInFlatTreeFromBody(
                Selection().ComputeVisibleSelectionInFlatTree().AsSelection()));
}

TEST_F(InsertLineBreakCommandTest, TypingStyleIgnoredInTextArea) {
  SetBodyContent("<textarea>foobar</textarea>");
  auto* field = To<TextControlElement>(QuerySelector("textarea"));
  field->Focus();
  field->setSelectionStart(3);
  field->setSelectionEnd(3);

  auto* typing_style = MakeGarbageCollected<EditingStyle>(
      CSSPropertyID::kBackgroundColor, "rgb(1, 2, 3)",
      SecureContextMode::kInsecureContext);
  GetDocument().GetFrame()->GetEditor().SetTypingStyle(typing_style);

  auto& command = *MakeGarbageCollected<InsertLineBreakCommand>(GetDocument());
  EXPECT_TRUE(command.Apply());
  EXPECT_FALSE(
      field->InnerEditorElement()->QuerySelector(AtomicString("span")));
  EXPECT_EQ("<textarea><div>foo<br>|bar</div></textarea>",
            GetSelectionTextInFlatTreeFromBody(
                Selection().ComputeVisibleSelectionInFlatTree().AsSelection()));

  field->setSelectionStart(7);
  field->setSelectionEnd(7);
  GetDocument().GetFrame()->GetEditor().SetTypingStyle(typing_style);

  auto& end_command =
      *MakeGarbageCollected<InsertLineBreakCommand>(GetDocument());
  EXPECT_TRUE(end_command.Apply());
  EXPECT_FALSE(
      field->InnerEditorElement()->QuerySelector(AtomicString("span")));
  EXPECT_EQ("foo\nbar\n", field->InnerEditorValue());
}

}  // namespace blink
