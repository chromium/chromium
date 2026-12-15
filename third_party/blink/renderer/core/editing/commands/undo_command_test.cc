// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/functional/callback.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/editing/commands/edit_command.h"
#include "third_party/blink/renderer/core/editing/commands/typing_command.h"
#include "third_party/blink/renderer/core/editing/commands/undo_stack.h"
#include "third_party/blink/renderer/core/editing/commands/undo_step.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/position.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

class CallbackEventListener final : public NativeEventListener {
 public:
  explicit CallbackEventListener(base::RepeatingClosure callback)
      : callback_(std::move(callback)) {}

  void Invoke(ExecutionContext*, Event*) override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

class ReentrantReapplyCommand final : public SimpleEditCommand {
 public:
  ReentrantReapplyCommand(Document& document, base::RepeatingClosure on_reapply)
      : SimpleEditCommand(document), on_reapply_(std::move(on_reapply)) {}

  void DoApply(EditingState*) override {}
  void DoUnapply() override {}
  void DoReapply() override { on_reapply_.Run(); }
  String ToString() const override { return "ReentrantReapplyCommand"; }

 private:
  base::RepeatingClosure on_reapply_;
};

}  // namespace

class UndoCommandTest : public EditingTestBase {
 protected:
  void SetPageActive() {
    // To dispatch "focus" event, we should do below.
    GetPage().GetFocusController().SetActive(true);
    GetPage().GetFocusController().SetFocused(true);
    Selection().SetFrameIsFocused(true);
  }
};

// http://crbug.com/1378068
TEST_F(UndoCommandTest, RedoWithDomChanges) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  auto* const sample_html = R"HTML(
    <div contenteditable id="sample1">One|</div>
    <div contenteditable id="sample2">Two</div>
    )HTML";

  SetPageActive();
  Selection().SetSelection(SetSelectionTextToBody(sample_html),
                           SetSelectionOptions());

  auto* const script_text = R"SCRIPT(
    const sample1 = document.getElementById('sample1');
    const sample2 = document.getElementById('sample2');
    sample1.addEventListener('focus', () => sample1.append('1'));
    sample2.addEventListener('focus', () => sample2.append('2'));
    [...document.scripts].forEach(x => x.remove());
    )SCRIPT";
  auto& script_element =
      *GetDocument().CreateRawElement(html_names::kScriptTag);
  script_element.SetInnerHTMLWithoutTrustedTypes(script_text);
  GetDocument().body()->AppendChild(&script_element);
  UpdateAllLifecyclePhasesForTest();

  GetDocument().execCommand("insertText", false, "ABC", ASSERT_NO_EXCEPTION);
  GetDocument().execCommand("undo", false, "", ASSERT_NO_EXCEPTION);

  GetElementById("sample2")->Focus();
  GetDocument().execCommand("redo", false, "", ASSERT_NO_EXCEPTION);

  auto* const expectation = R"HTML(
    <div contenteditable id="sample1">OneABC|1</div>
    <div contenteditable id="sample2">Two2</div>
    )HTML";
  EXPECT_EQ(expectation, GetSelectionTextFromBody());
}

// http://crbug.com/1378068
TEST_F(UndoCommandTest, UndoWithDomChanges) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  auto* const sample_html = R"HTML(
    <div contenteditable id="sample1">One|</div>
    <div contenteditable id="sample2">Two</div>
    )HTML";

  SetPageActive();
  Selection().SetSelection(SetSelectionTextToBody(sample_html),
                           SetSelectionOptions());

  auto* const script_text = R"SCRIPT(
    const sample1 = document.getElementById('sample1');
    const sample2 = document.getElementById('sample2');
    sample1.addEventListener('focus', () => sample1.append('1'));
    sample2.addEventListener('focus', () => sample2.append('2'));
    [...document.scripts].forEach(x => x.remove());
    )SCRIPT";
  auto& script_element =
      *GetDocument().CreateRawElement(html_names::kScriptTag);
  script_element.SetInnerHTMLWithoutTrustedTypes(script_text);
  GetDocument().body()->AppendChild(&script_element);
  UpdateAllLifecyclePhasesForTest();

  GetDocument().execCommand("insertText", false, "ABC", ASSERT_NO_EXCEPTION);

  GetElementById("sample2")->Focus();
  GetDocument().execCommand("undo", false, "", ASSERT_NO_EXCEPTION);

  auto* const expectation = R"HTML(
    <div contenteditable id="sample1">One|1</div>
    <div contenteditable id="sample2">Two2</div>
    )HTML";
  EXPECT_EQ(expectation, GetSelectionTextFromBody());
}

// https://crbug.com/595953139
TEST_F(UndoCommandTest, RejectsReentrantEditingDuringReapply) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable id=\"target\">One|</div>"),
      SetSelectionOptions());

  Editor& editor = GetFrame().GetEditor();
  EXPECT_FALSE(editor.IsEditingInProgress());

  // Open a TypingCommand so its UndoStep stays attached to LastEditCommand().
  TypingCommand::InsertText(GetDocument(), "A", 0,
                            EditCommand::PasswordEchoBehavior::kDoNotEcho);
  ASSERT_NE(editor.LastEditCommand(), nullptr);
  UndoStep* step = editor.LastEditCommand()->GetUndoStep();
  ASSERT_NE(step, nullptr);

  bool saw_editing_in_progress = false;
  bool exec_command_result = true;
  bool insert_paragraph_result = true;
  bool second_command_ran = false;

  step->Append(MakeGarbageCollected<ReentrantReapplyCommand>(
      GetDocument(),
      blink::BindRepeating(
          [](Document* document, Editor* editor, bool* saw_editing_in_progress,
             bool* exec_command_result, bool* insert_paragraph_result) {
            *saw_editing_in_progress = editor->IsEditingInProgress();
            *insert_paragraph_result =
                TypingCommand::InsertParagraphSeparator(*document);
            *exec_command_result = document->execCommand(
                "insertText", false, "B", ASSERT_NO_EXCEPTION);
            editor->Undo();
            editor->Redo();
          },
          WrapWeakPersistent(&GetDocument()), WrapWeakPersistent(&editor),
          Unretained(&saw_editing_in_progress),
          Unretained(&exec_command_result),
          Unretained(&insert_paragraph_result))));
  step->Append(MakeGarbageCollected<ReentrantReapplyCommand>(
      GetDocument(), blink::BindRepeating([](bool* ran) { *ran = true; },
                                          Unretained(&second_command_ran))));

  editor.GetUndoStack().RegisterRedoStep(step);
  editor.Redo();

  EXPECT_TRUE(saw_editing_in_progress);
  EXPECT_FALSE(insert_paragraph_result);
  EXPECT_FALSE(exec_command_result);
  EXPECT_TRUE(second_command_ran);
  EXPECT_FALSE(editor.IsEditingInProgress());
  EXPECT_EQ("OneAA", GetElementById("target")->textContent());
}

// https://crbug.com/595953139
TEST_F(UndoCommandTest,
       RejectsReentrantUndoDuringFocusHandlerInAppliedEditing) {
  SetPageActive();
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable id=\"sample1\">One|</div>"
                             "<div contenteditable id=\"sample2\">Two</div>"),
      SetSelectionOptions());

  Editor& editor = GetFrame().GetEditor();
  GetElementById("sample2")->Focus();

  bool saw_editing_in_progress = false;
  bool exec_command_result = true;
  GetElementById("sample1")->addEventListener(
      event_type_names::kFocus,
      MakeGarbageCollected<CallbackEventListener>(blink::BindRepeating(
          [](Document* document, Editor* editor, bool* saw_editing_in_progress,
             bool* exec_command_result) {
            *saw_editing_in_progress = editor->IsEditingInProgress();
            editor->Undo();
            *exec_command_result = document->execCommand(
                "insertText", false, "Z", ASSERT_NO_EXCEPTION);
          },
          WrapWeakPersistent(&GetDocument()), WrapWeakPersistent(&editor),
          Unretained(&saw_editing_in_progress),
          Unretained(&exec_command_result))));

  // InsertText changes selection back to sample1 inside AppliedEditing(),
  // triggering synchronous focus on sample1.
  EditingState editing_state;
  TypingCommand::InsertText(
      GetDocument(), "X",
      SelectionInDomTree::Builder()
          .Collapse(Position(GetElementById("sample1")->firstChild(), 3))
          .Build(),
      0, &editing_state, EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_TRUE(saw_editing_in_progress);
  EXPECT_FALSE(exec_command_result);
  EXPECT_FALSE(editor.IsEditingInProgress());
  EXPECT_EQ("OneX", GetElementById("sample1")->textContent());
  EXPECT_FALSE(editor.CanRedo());
}

TEST_F(UndoCommandTest, AllowsExecCommandInInputEventHandler) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable id=\"target\">One|</div>"),
      SetSelectionOptions());

  Editor& editor = GetFrame().GetEditor();
  bool listener_ran = false;
  bool saw_editing_in_progress = true;
  bool exec_command_result = false;

  GetElementById("target")->addEventListener(
      event_type_names::kInput,
      MakeGarbageCollected<CallbackEventListener>(blink::BindRepeating(
          [](Document* document, Editor* editor, bool* listener_ran,
             bool* saw_editing_in_progress, bool* exec_command_result) {
            if (*listener_ran) {
              return;
            }
            *listener_ran = true;
            *saw_editing_in_progress = editor->IsEditingInProgress();
            *exec_command_result = document->execCommand(
                "insertText", false, "Y", ASSERT_NO_EXCEPTION);
          },
          WrapWeakPersistent(&GetDocument()), WrapWeakPersistent(&editor),
          Unretained(&listener_ran), Unretained(&saw_editing_in_progress),
          Unretained(&exec_command_result))));

  TypingCommand::InsertText(GetDocument(), "X", 0,
                            EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(listener_ran);
  EXPECT_FALSE(saw_editing_in_progress);
  EXPECT_TRUE(exec_command_result);
  EXPECT_FALSE(editor.IsEditingInProgress());
  EXPECT_EQ("OneXY", GetElementById("target")->textContent());
}

// https://crbug.com/595953139
TEST_F(UndoCommandTest, UndoStepAppendChecksDuringReapplyIteration) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable id=\"target\">One|</div>"),
      SetSelectionOptions());

  TypingCommand::InsertText(GetDocument(), "A", 0,
                            EditCommand::PasswordEchoBehavior::kDoNotEcho);
  UndoStep* step = GetFrame().GetEditor().LastEditCommand()->GetUndoStep();
  ASSERT_NE(step, nullptr);

  step->Append(MakeGarbageCollected<ReentrantReapplyCommand>(
      GetDocument(),
      blink::BindRepeating(
          [](Document* document, UndoStep* step) {
            step->Append(MakeGarbageCollected<ReentrantReapplyCommand>(
                *document, base::DoNothing()));
          },
          WrapWeakPersistent(&GetDocument()), WrapWeakPersistent(step))));

  EXPECT_DEATH_IF_SUPPORTED(step->Reapply(), "");
}

}  // namespace blink
