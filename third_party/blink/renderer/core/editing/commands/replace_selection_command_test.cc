// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/commands/replace_selection_command.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/web/web_view_client.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/position.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

namespace {

class MutateTextOnBlurListener final : public NativeEventListener {
 public:
  MutateTextOnBlurListener(Text* text_node,
                           const String& new_data,
                           bool remove_node = false)
      : text_node_(text_node), new_data_(new_data), remove_node_(remove_node) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (invoked_ || !text_node_) {
      return;
    }
    invoked_ = true;
    if (remove_node_) {
      text_node_->remove();
    } else {
      text_node_->setData(new_data_);
    }
  }

  bool invoked() const { return invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(text_node_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Text> text_node_;
  String new_data_;
  bool remove_node_ = false;
  bool invoked_ = false;
};

}  // namespace

class ReplaceSelectionCommandTest : public EditingTestBase {};

// This is a regression test for https://crbug.com/619131
TEST_F(ReplaceSelectionCommandTest, pastingEmptySpan) {
  GetDocument().setDesignMode("on");
  SetBodyContent("foo");

  LocalFrame* frame = GetDocument().GetFrame();
  frame->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(GetDocument().body(), 0))
          .Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->AppendChild(GetDocument().CreateRawElement(html_names::kSpanTag));

  // |options| are taken from |Editor::replaceSelectionWithFragment()| with
  // |selectReplacement| and |smartReplace|.
  ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment |
      ReplaceSelectionCommand::kSelectReplacement |
      ReplaceSelectionCommand::kSmartReplace;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command->Apply()) << "the replace command should have succeeded";
  EXPECT_EQ("foo", GetDocument().body()->GetInnerHTMLString())
      << "no DOM tree mutation";
}

// This is a regression test for https://crbug.com/668808
TEST_F(ReplaceSelectionCommandTest, pasteSpanInText) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  GetDocument().setDesignMode("on");
  SetBodyContent("<b>text</b>");

  Element* b_element = QuerySelector("b");
  LocalFrame* frame = GetDocument().GetFrame();
  frame->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(b_element->firstChild(), 1))
          .Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML("<span><div>bar</div></span>", b_element,
                      /*registry*/ nullptr);

  ReplaceSelectionCommand::CommandOptions options = 0;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command->Apply()) << "the replace command should have succeeded";
  EXPECT_EQ("<b>t</b>bar<b>ext</b>", GetDocument().body()->GetInnerHTMLString())
      << "'bar' should have been inserted";
}


// This is a regression test for https://crbug.com/781282
TEST_F(ReplaceSelectionCommandTest, TrailingNonVisibleTextCrash) {
  GetDocument().setDesignMode("on");
  Selection().SetSelection(SetSelectionTextToBody("<div>^foo|</div>"),
                           SetSelectionOptions());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML("<div>bar</div> ", QuerySelector("div"),
                      /*registry*/ nullptr);
  ReplaceSelectionCommand::CommandOptions options = 0;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  // Crash should not occur on applying ReplaceSelectionCommand
  EXPECT_FALSE(command->Apply());
  EXPECT_EQ("<div>bar</div>|<br>", GetSelectionTextFromBody());
}

// This is a regression test for https://crbug.com/796840
TEST_F(ReplaceSelectionCommandTest, CrashWithNoSelection) {
  GetDocument().setDesignMode("on");
  SetBodyContent("<div></div>");
  ReplaceSelectionCommand::CommandOptions options = 0;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), nullptr, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  // Crash should not occur on applying ReplaceSelectionCommand
  EXPECT_FALSE(command->Apply());
  EXPECT_EQ("<div></div>", GetSelectionTextFromBody());
}

// http://crbug.com/877127
TEST_F(ReplaceSelectionCommandTest, SmartPlainTextPaste) {
  // After typing "abc", Enter, "def".
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>abc<div>def</div>|</div>"),
      SetSelectionOptions());
  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), "XYZ"));
  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment |
      ReplaceSelectionCommand::kMatchStyle |
      ReplaceSelectionCommand::kSmartReplace;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  // Smart paste inserts a space before pasted text.
  EXPECT_EQ("<div contenteditable>abc<div>def XYZ|</div></div>",
            GetSelectionTextFromBody());
}

// http://crbug.com/1155687
TEST_F(ReplaceSelectionCommandTest, TableAndImages) {
  GetDocument().setDesignMode("on");
  SetBodyContent("<table>&#x20;<tbody></tbody>&#x20;</table>");
  Element* tbody = QuerySelector("tbody");
  tbody->AppendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(tbody, 1)).Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->AppendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, ReplaceSelectionCommand::kPreventNesting,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  // Should not crash
  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<table> <tbody><img><img>|</tbody> </table>",
            GetSelectionTextFromBody());
}

// https://crbug.com/1186610
TEST_F(ReplaceSelectionCommandTest, InsertImageAfterEmptyBlockInInline) {
  GetDocument().setDesignMode("on");
  Selection().SetSelection(SetSelectionTextToBody("<span><div></div>|a</span>"),
                           SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, ReplaceSelectionCommand::kPreventNesting,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  // Should not crash
  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<span><div></div></span><img>|<span>a</span>",
            GetSelectionTextFromBody());
}

// https://crbug.com/1173134
TEST_F(ReplaceSelectionCommandTest, InsertImageAfterWhiteSpace) {
  GetDocument().setDesignMode("on");
  Selection().SetSelection(
      SetSelectionTextToBody(
          "<button><div></div><svg></svg>&#x20;|</button>x<input>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, ReplaceSelectionCommand::kPreventNesting,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  // Should not crash
  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<button><div></div><svg></svg></button><img>|x<input>",
            GetSelectionTextFromBody());
}

// https://crbug.com/1246674
TEST_F(ReplaceSelectionCommandTest, InsertImageInNonEditableBlock1) {
  GetDocument().setDesignMode("on");
  Selection().SetSelection(
      SetSelectionTextToBody(
          "<div contenteditable=\"false\"><span contenteditable>"
          "a|b</span></div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, ReplaceSelectionCommand::kPreventNesting,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  // Should not crash
  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(
      "<div contenteditable=\"false\"><span contenteditable>"
      "a<img>|b</span></div>",
      GetSelectionTextFromBody());
}

// https://crbug.com/1246674
TEST_F(ReplaceSelectionCommandTest, InsertImageInNonEditableBlock2) {
  GetDocument().setDesignMode("on");
  Selection().SetSelection(
      SetSelectionTextToBody("<strong xml:space><div contenteditable=\"false\">"
                             "<span contenteditable><div>a|b</div></span>"
                             "</div></strong>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(GetDocument().CreateRawElement(html_names::kImgTag));
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, ReplaceSelectionCommand::kPreventNesting,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  // Should not crash
  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(
      "<strong xml:space><div contenteditable=\"false\">"
      "<span contenteditable><div>a<img>|b</div></span>"
      "</div></strong>",
      GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, InsertLineFeedsToTextArea) {
  SetBodyContent("<textarea></textarea>");
  Element* field = QuerySelector("textarea");
  field->Focus();
  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), "\nfoo\n"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(
      "<textarea><div><br>foo|<br>"
      "<br id=\"textarea-placeholder-break\">"
      "</div></textarea>",
      GetSelectionTextInFlatTreeFromBody(
          Selection().ComputeVisibleSelectionInFlatTree().AsSelection()));
}

TEST_F(ReplaceSelectionCommandTest, TrivialFragmentTextDataForInputEvent) {
  SetBodyContent("<textarea></textarea>");
  Element* textarea = QuerySelector("textarea");
  textarea->Focus();

  // Create a fragment with span wrapper around text content
  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  Element* span = GetDocument().CreateRawElement(html_names::kSpanTag);
  span->appendChild(Text::Create(GetDocument(), "test content"));
  fragment.appendChild(span);

  // Use insertFromDrop input type to test the TextDataForInputEvent
  // functionality
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromDrop);

  // Apply the command
  EXPECT_TRUE(command.Apply()) << "ReplaceSelectionCommand should succeed";

  // After Apply(), verify TextDataForInputEvent returns the correct text.
  String result = command.TextDataForInputEvent();
  EXPECT_EQ("test content", result) << "TextDataForInputEvent should return "
                                       "the correct trivial text after Apply";
}

// This is a regression test for https://crbug.com/41024699
// Tests that execCommand('insertHTML') with an empty inline element inserts
// content at the caret position inside the nested block, not outside it.
TEST_F(ReplaceSelectionCommandTest,
       InsertHTMLEmptyInlineInNestedBlock_EmptySpan) {
  Document& doc = GetDocument();
  doc.setDesignMode("on");
  SetBodyContent("<div id='outer'><div id='inner'>text</div></div>");

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(inner->firstChild());

  // Place the caret in the middle of "text" (between "te" and "xt").
  doc.GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 2))
          .Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = doc.createDocumentFragment();
  Element* span = doc.CreateRawElement(html_names::kSpanTag);
  span->setAttribute(html_names::kClassAttr, AtomicString("new"));
  fragment->AppendChild(span);

  ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      doc, fragment, options, EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command->Apply()) << "the replace command should have succeeded";

  // The empty span should be inserted at the caret position inside the inner
  // div, not outside of it.
  EXPECT_EQ(
      "<div id=\"outer\"><div id=\"inner\">te"
      "<span class=\"new\"></span>xt</div></div>",
      doc.body()->GetInnerHTMLString());
}

// This is a regression test for https://crbug.com/41024699
// Tests the same bug with a void element (<img>).
TEST_F(ReplaceSelectionCommandTest,
       InsertHTMLEmptyInlineInNestedBlock_ImgElement) {
  Document& doc = GetDocument();
  doc.setDesignMode("on");
  SetBodyContent("<div id='outer'><div id='inner'>text</div></div>");

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(inner->firstChild());

  // Place the caret in the middle of "text" (between "te" and "xt").
  doc.GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 2))
          .Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = doc.createDocumentFragment();
  fragment->AppendChild(doc.CreateRawElement(html_names::kImgTag));

  ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      doc, fragment, options, EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command->Apply()) << "the replace command should have succeeded";

  // The <img> should be inserted at the caret position inside the inner div.
  EXPECT_EQ("<div id=\"outer\"><div id=\"inner\">te<img>xt</div></div>",
            doc.body()->GetInnerHTMLString());
}

// This is a regression test for https://crbug.com/41024699
// Tests that block-level content still triggers paragraph splitting (regression
// guard).
TEST_F(ReplaceSelectionCommandTest,
       InsertHTMLBlockContentInNestedBlock_StillSplits) {
  Document& doc = GetDocument();
  doc.setDesignMode("on");
  SetBodyContent("<div id='outer'><div id='inner'>text</div></div>");

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(inner->firstChild());

  // Place the caret in the middle of "text" (between "te" and "xt").
  doc.GetFrame()->Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(Position(inner->firstChild(), 2))
          .Build(),
      SetSelectionOptions());

  DocumentFragment* fragment = doc.createDocumentFragment();
  fragment->ParseHTML("<div>bar</div>", inner, /*registry*/ nullptr);

  ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto* command = MakeGarbageCollected<ReplaceSelectionCommand>(
      doc, fragment, options, EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command->Apply()) << "the replace command should have succeeded";

  // Block content should still be handled by the paragraph splitting logic.
  // The inserted <div>bar</div> should NOT be nested inside the inner div.
  // The block-level <div> gets unwrapped by
  // MakeInsertedContentRoundTrippableWithHTMLTreeBuilder, so "bar" ends up as
  // inline text merged into the existing content.
  EXPECT_EQ("<div id=\"outer\"><div id=\"inner\">tebarxt</div></div>",
            doc.body()->GetInnerHTMLString());
}

TEST_F(ReplaceSelectionCommandTest,
       NormalizeNbspSkippedForInsertReplacementText) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertReplacementText);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>Hello\u00A0World|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspSkippedForInsertHTML) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  Element* span = GetDocument().CreateRawElement(html_names::kSpanTag);
  span->setAttribute(html_names::kIdAttr, AtomicString("inserted"));
  span->appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));
  fragment.appendChild(span);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kNone);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(String(u"Hello\u00A0World"),
            GetElementById("inserted")->textContent());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspInMiddleOfText) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>Hello World|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspLeadingPreserved) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"\u00A0Hello"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>\u00A0Hello|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspTrailingPreserved) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>Hello\u00A0|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest,
       NormalizeNbspTrailingBoundaryInMergedTextNode) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>hello |world</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"hello\u00A0"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>hello hello |world</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspAtInsertedRangeBoundaries) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>foo|bar</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  Element* span = GetDocument().CreateRawElement(html_names::kSpanTag);
  span->setAttribute(html_names::kClassAttr, AtomicString("inserted"));
  span->appendChild(Text::Create(GetDocument(), u"\u00A0baz\u00A0"));
  fragment.appendChild(span);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(
      "<div contenteditable>foo<span class=\"inserted\"> baz |</span>"
      "bar</div>",
      GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspDoesNotTouchExistingText) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>A\u00A0B|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), "X"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable>A\u00A0BX|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspCrossNodeBoundaries) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Some\u00A0"));
  Element* span_a = GetDocument().CreateRawElement(html_names::kSpanTag);
  span_a->setAttribute(html_names::kClassAttr, AtomicString("a"));
  span_a->appendChild(Text::Create(GetDocument(), "cats"));
  fragment.appendChild(span_a);
  fragment.appendChild(Text::Create(GetDocument(), u"\u00A0and\u00A0"));
  Element* span_b = GetDocument().CreateRawElement(html_names::kSpanTag);
  span_b->setAttribute(html_names::kClassAttr, AtomicString("b"));
  span_b->appendChild(Text::Create(GetDocument(), "dogs"));
  fragment.appendChild(span_b);
  fragment.appendChild(Text::Create(GetDocument(), u"\u00A0for\u00A0you"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(
      "<div contenteditable>Some <span class=\"a\">cats</span>"
      " and <span class=\"b\">dogs</span> for you|</div>",
      GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspSkippedForPlaintextOnly) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable=\"plaintext-only\">|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable=\"plaintext-only\">Hello\u00A0World|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest,
       NormalizeNbspSkippedForPlaintextOnlyFromHTML) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable=\"plaintext-only\">|</div>"),
      SetSelectionOptions());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  Element* span = GetDocument().CreateRawElement(html_names::kSpanTag);
  span->appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));
  fragment.appendChild(span);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ("<div contenteditable=\"plaintext-only\">Hello\u00A0World|</div>",
            GetSelectionTextFromBody());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspSkippedForInput) {
  SetBodyContent("<input>");
  auto* input = ToTextControl(QuerySelector("input"));
  input->Focus();

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(String(u"Hello\u00A0World"), input->InnerEditorValue());
}

TEST_F(ReplaceSelectionCommandTest, NormalizeNbspSkippedForTextarea) {
  SetBodyContent("<textarea></textarea>");
  auto* textarea = ToTextControl(QuerySelector("textarea"));
  textarea->Focus();

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), u"Hello\u00A0World"));

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /* options */ 0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertFromPaste);

  EXPECT_TRUE(command.Apply());
  EXPECT_EQ(String(u"Hello\u00A0World"), textarea->InnerEditorValue());
}

TEST_F(ReplaceSelectionCommandTest,
       TrivialReplaceWithParkableTextMutatedDuringBlur) {
  ScopedAvoidSynchronousBlurOnFieldsetChangeForTest avoid_sync_blur(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent(
      "<fieldset id='fs' contenteditable>"
      "<legend><button id='btn'></button></legend>hello</fieldset>");
  Element* fieldset = GetElementById("fs");
  Element* button = GetElementById("btn");
  ASSERT_TRUE(fieldset);
  ASSERT_TRUE(button);
  auto* target_text = To<Text>(fieldset->lastChild());

  Selection().SetSelection(SelectionInDomTree::Builder()
                               .Collapse(Position(target_text, 0))
                               .Extend(Position(target_text, 5))
                               .Build(),
                           SetSelectionOptions());

  button->Focus();
  button->SetBooleanAttribute(html_names::kDisabledAttr, true);
  ASSERT_EQ(button, GetDocument().FocusedElement());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  Text* replacement_text = Text::Create(GetDocument(), "replacement text");
  replacement_text->MakeParkable();
  fragment.appendChild(replacement_text);

  auto* listener = MakeGarbageCollected<MutateTextOnBlurListener>(
      replacement_text, "modified data");
  button->addEventListener(event_type_names::kBlur, listener, false);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /*options=*/0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_TRUE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  EXPECT_EQ("replacement text", target_text->data());
  EXPECT_EQ(Position(target_text, 16),
            Selection().GetSelectionInDomTree().Focus());
}

TEST_F(ReplaceSelectionCommandTest,
       TrivialReplaceWithTargetTextShortenedDuringBlur) {
  ScopedAvoidSynchronousBlurOnFieldsetChangeForTest avoid_sync_blur(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent(
      "<fieldset id='fs' contenteditable>"
      "<legend><button id='btn'></button></legend>hello</fieldset>");
  Element* fieldset = GetElementById("fs");
  Element* button = GetElementById("btn");
  ASSERT_TRUE(fieldset);
  ASSERT_TRUE(button);
  auto* target_text = To<Text>(fieldset->lastChild());

  Selection().SetSelection(SelectionInDomTree::Builder()
                               .Collapse(Position(target_text, 3))
                               .Extend(Position(target_text, 5))
                               .Build(),
                           SetSelectionOptions());

  button->Focus();
  button->SetBooleanAttribute(html_names::kDisabledAttr, true);
  ASSERT_EQ(button, GetDocument().FocusedElement());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), "replacement text"));

  auto* listener =
      MakeGarbageCollected<MutateTextOnBlurListener>(target_text, "ab");
  button->addEventListener(event_type_names::kBlur, listener, false);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, ReplaceSelectionCommand::kSelectReplacement,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  EXPECT_EQ("ab", target_text->data());
  EXPECT_EQ(Position(target_text, 0),
            Selection().GetSelectionInDomTree().Anchor());
  EXPECT_EQ(Position(target_text, 0),
            Selection().GetSelectionInDomTree().Focus());
}

TEST_F(ReplaceSelectionCommandTest,
       TrivialReplaceWithTargetTextRemovedDuringBlur) {
  ScopedAvoidSynchronousBlurOnFieldsetChangeForTest avoid_sync_blur(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  SetBodyContent(
      "<fieldset id='fs' contenteditable>"
      "<legend><button id='btn'></button></legend>hello</fieldset>");
  Element* fieldset = GetElementById("fs");
  Element* button = GetElementById("btn");
  ASSERT_TRUE(fieldset);
  ASSERT_TRUE(button);
  auto* target_text = To<Text>(fieldset->lastChild());

  Selection().SetSelection(SelectionInDomTree::Builder()
                               .Collapse(Position(target_text, 0))
                               .Extend(Position(target_text, 5))
                               .Build(),
                           SetSelectionOptions());

  button->Focus();
  button->SetBooleanAttribute(html_names::kDisabledAttr, true);
  ASSERT_EQ(button, GetDocument().FocusedElement());

  DocumentFragment& fragment = *GetDocument().createDocumentFragment();
  fragment.appendChild(Text::Create(GetDocument(), "replacement text"));

  auto* listener = MakeGarbageCollected<MutateTextOnBlurListener>(
      target_text, g_empty_string, /*remove_node=*/true);
  button->addEventListener(event_type_names::kBlur, listener, false);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &fragment, /*options=*/0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  EXPECT_FALSE(target_text->isConnected());
}

namespace {

class MoveQueriedElementToContainerOnBlurListener final
    : public NativeEventListener {
 public:
  MoveQueriedElementToContainerOnBlurListener(ContainerNode* search_root,
                                              const AtomicString& selector,
                                              ContainerNode* destination)
      : search_root_(search_root),
        selector_(selector),
        destination_(destination) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (invoked_ || !search_root_ || !destination_) {
      return;
    }
    invoked_ = true;
    if (Element* element = search_root_->QuerySelector(selector_)) {
      destination_->AppendChild(element);
    }
  }

  bool invoked() const { return invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(search_root_);
    visitor->Trace(destination_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<ContainerNode> search_root_;
  AtomicString selector_;
  Member<ContainerNode> destination_;
  bool invoked_ = false;
};

class RemoveQueriedElementOnBlurListener final : public NativeEventListener {
 public:
  RemoveQueriedElementOnBlurListener(ContainerNode* search_root,
                                     const AtomicString& selector)
      : search_root_(search_root), selector_(selector) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (invoked_ || !search_root_) {
      return;
    }
    invoked_ = true;
    if (Element* element = search_root_->QuerySelector(selector_)) {
      element->remove();
    }
  }

  bool invoked() const { return invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(search_root_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<ContainerNode> search_root_;
  AtomicString selector_;
  bool invoked_ = false;
};

class ShutdownDocumentOnBlurListener final : public NativeEventListener {
 public:
  explicit ShutdownDocumentOnBlurListener(Document* document)
      : document_(document) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (invoked_ || !document_) {
      return;
    }
    invoked_ = true;
    document_->Shutdown();
  }

  bool invoked() const { return invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(document_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Document> document_;
  bool invoked_ = false;
};

class FocusInsertedAndAttachBlurListener final : public NativeEventListener {
 public:
  FocusInsertedAndAttachBlurListener(ContainerNode* editor,
                                     EventListener* inner_blur_listener)
      : editor_(editor), inner_blur_listener_(inner_blur_listener) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (invoked_ || !editor_ || !inner_blur_listener_) {
      return;
    }
    invoked_ = true;
    if (Element* b = editor_->QuerySelector(AtomicString("b"))) {
      b->Focus();
      b->addEventListener(event_type_names::kBlur, inner_blur_listener_, false);
    }
  }

  bool invoked() const { return invoked_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(editor_);
    visitor->Trace(inner_blur_listener_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<ContainerNode> editor_;
  Member<EventListener> inner_blur_listener_;
  bool invoked_ = false;
};

}  // namespace

TEST_F(ReplaceSelectionCommandTest,
       InsertedStyledElementMovedToAnotherDocumentDuringEndBrBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  auto other_page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));

  SetBodyContent(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  Element* editor = GetElementById("editor");
  Element* br = GetElementById("br");
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, GetDocument().FocusedElement());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML("<abbr id='inserted' style='color: red;'>text</abbr>",
                      editor, /*registry=*/nullptr);

  auto* listener =
      MakeGarbageCollected<MoveQueriedElementToContainerOnBlurListener>(
          editor, AtomicString("abbr"), other_page->GetDocument().body());
  br->addEventListener(event_type_names::kBlur, listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  Element* moved =
      other_page->GetDocument().getElementById(AtomicString("inserted"));
  ASSERT_TRUE(moved);
  EXPECT_EQ(&other_page->GetDocument(), &moved->GetDocument());
}

TEST_F(ReplaceSelectionCommandTest,
       ReplacementSpanMovedToAnotherDocumentDuringStyleRemovalBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  auto other_page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));

  SetBodyContent(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  Element* editor = GetElementById("editor");
  Element* br = GetElementById("br");
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, GetDocument().FocusedElement());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML(
      "<b id='inserted' tabindex='0' style='font-weight: normal; color: red;'>"
      "text</b>",
      editor, /*registry=*/nullptr);

  auto* span_blur_listener =
      MakeGarbageCollected<MoveQueriedElementToContainerOnBlurListener>(
          editor, AtomicString("span"), other_page->GetDocument().body());
  auto* br_blur_listener =
      MakeGarbageCollected<FocusInsertedAndAttachBlurListener>(
          editor, span_blur_listener);
  br->addEventListener(event_type_names::kBlur, br_blur_listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(br_blur_listener->invoked());
  EXPECT_TRUE(span_blur_listener->invoked());
  Element* moved =
      other_page->GetDocument().getElementById(AtomicString("inserted"));
  ASSERT_TRUE(moved);
  EXPECT_EQ(&other_page->GetDocument(), &moved->GetDocument());
}

TEST_F(ReplaceSelectionCommandTest,
       ReplacementSpanRemovedDuringStyleRemovalBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  SetBodyContent(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  Element* editor = GetElementById("editor");
  Element* br = GetElementById("br");
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, GetDocument().FocusedElement());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML(
      "<b id='inserted' tabindex='0' style='font-weight: normal; color: red;'>"
      "text</b>",
      editor, /*registry=*/nullptr);

  auto* span_blur_listener =
      MakeGarbageCollected<RemoveQueriedElementOnBlurListener>(
          editor, AtomicString("span"));
  auto* br_blur_listener =
      MakeGarbageCollected<FocusInsertedAndAttachBlurListener>(
          editor, span_blur_listener);
  br->addEventListener(event_type_names::kBlur, br_blur_listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(br_blur_listener->invoked());
  EXPECT_TRUE(span_blur_listener->invoked());
  EXPECT_FALSE(editor->QuerySelector(AtomicString("span")));
}

TEST_F(ReplaceSelectionCommandTest, CommandDocumentShutdownDuringEndBrBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  auto target_page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& target_document = target_page->GetDocument();
  target_page->GetPage().GetFocusController().SetActive(true);
  target_page->GetPage().GetFocusController().SetFocused(true);

  target_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  target_document.UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  Element* editor = target_document.getElementById(AtomicString("editor"));
  Element* br = target_document.getElementById(AtomicString("br"));
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  target_page->GetFrame().Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, target_document.FocusedElement());

  DocumentFragment* fragment = target_document.createDocumentFragment();
  fragment->ParseHTML("<abbr id='inserted' style='color: red;'>text</abbr>",
                      editor, /*registry=*/nullptr);

  auto* listener =
      MakeGarbageCollected<ShutdownDocumentOnBlurListener>(&target_document);
  br->addEventListener(event_type_names::kBlur, listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      target_document, fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  EXPECT_FALSE(target_document.IsActive());
}

TEST_F(ReplaceSelectionCommandTest,
       InsertedBlockMovedIntoOtherDocumentParagraphDuringEndBrBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);
  auto other_page = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& other_document = other_page->GetDocument();
  other_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<div contenteditable><p id='dest_p'>before</p></div>");
  Element* dest_p = other_document.getElementById(AtomicString("dest_p"));
  ASSERT_TRUE(dest_p);

  SetBodyContent(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  Element* editor = GetElementById("editor");
  Element* br = GetElementById("br");
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, GetDocument().FocusedElement());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML("<div id='inserted'>text</div>", editor,
                      /*registry=*/nullptr);

  auto* listener =
      MakeGarbageCollected<MoveQueriedElementToContainerOnBlurListener>(
          editor, AtomicString("#inserted"), dest_p);
  br->addEventListener(event_type_names::kBlur, listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  Element* moved = other_document.getElementById(AtomicString("inserted"));
  ASSERT_TRUE(moved);
  EXPECT_EQ(&other_document, &moved->GetDocument());
  EXPECT_EQ(dest_p, moved->parentNode());
}

TEST_F(ReplaceSelectionCommandTest,
       FirstInsertedNodeRemovedInMultiNodeFragmentDuringEndBrBlur) {
  ScopedOmitBlurEventOnElementRemovalForTest omit_blur_on_removal(false);
  GetPage().GetFocusController().SetActive(true);
  GetPage().GetFocusController().SetFocused(true);

  SetBodyContent(
      "<div id='editor' contenteditable style='display: inline-block'>"
      "<br id='br' tabindex='0'></div>");
  Element* editor = GetElementById("editor");
  Element* br = GetElementById("br");
  ASSERT_TRUE(editor);
  ASSERT_TRUE(br);

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(editor, 0)).Build(),
      SetSelectionOptions());
  br->Focus();
  ASSERT_EQ(br, GetDocument().FocusedElement());

  DocumentFragment* fragment = GetDocument().createDocumentFragment();
  fragment->ParseHTML(
      "<span id='first'>first</span>"
      "<span id='second' style='color: red;'>second</span>",
      editor, /*registry=*/nullptr);

  auto* listener = MakeGarbageCollected<RemoveQueriedElementOnBlurListener>(
      editor, AtomicString("#first"));
  br->addEventListener(event_type_names::kBlur, listener, false);

  const ReplaceSelectionCommand::CommandOptions options =
      ReplaceSelectionCommand::kPreventNesting |
      ReplaceSelectionCommand::kSanitizeFragment;
  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), fragment, options,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);

  EXPECT_FALSE(command.Apply());
  EXPECT_TRUE(listener->invoked());
  EXPECT_FALSE(GetElementById("first"));
}

namespace {

class AutoResizeCallbackWebViewClient final : public WebViewClient {
 public:
  void SetDidAutoResizeCallback(base::RepeatingClosure callback) {
    callback_ = std::move(callback);
  }

  void DidAutoResize(const gfx::Size&) override {
    if (callback_) {
      callback_.Run();
    }
  }

 private:
  base::RepeatingClosure callback_;
};

}  // namespace

// Before inserting the text, Blink updates the iframe's styles and layout to
// see whether the destination span uses white-space: pre. The resize callback
// changes the source text during that update. The command should still insert
// the original "replacement text".
TEST_F(ReplaceSelectionCommandTest,
       TrivialReplaceWithParkableTextMutatedDuringTabSpanStyleUpdate) {
  AutoResizeCallbackWebViewClient web_view_client;
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view = web_view_helper.Initialize(nullptr, &web_view_client);
  Document& main_document =
      *web_view->MainFrameImpl()->GetFrame()->GetDocument();
  main_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<iframe id='child' style='width: 10px; height: 10px; border: 0'>"
      "</iframe>");
  main_document.UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  auto* iframe = To<HTMLIFrameElement>(
      main_document.getElementById(AtomicString("child")));
  ASSERT_TRUE(iframe);
  auto* child_frame = To<LocalFrame>(iframe->ContentFrame());
  ASSERT_TRUE(child_frame);
  Document& child_document = *child_frame->GetDocument();
  child_document.body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>@media (min-width: 1px) {} #tab { white-space: pre-wrap; }"
      "</style>"
      "<div contenteditable><span id='tab'>a&#9;b</span></div>");
  child_document.UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  Element* tab_span = child_document.getElementById(AtomicString("tab"));
  ASSERT_TRUE(tab_span);
  auto* target_text = To<Text>(tab_span->firstChild());
  ASSERT_TRUE(target_text);

  child_frame->Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(target_text, 1)).Build(),
      SetSelectionOptions());

  DocumentFragment& fragment = *child_document.createDocumentFragment();
  Text* replacement_text = Text::Create(child_document, "replacement text");
  replacement_text->MakeParkable();
  fragment.appendChild(replacement_text);

  auto& command = *MakeGarbageCollected<ReplaceSelectionCommand>(
      child_document, &fragment, /*options=*/0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho,
      InputEvent::InputType::kInsertReplacementText);

  HeapVector<Member<Text>> clobber_nodes;
  int layout_count = 0;
  int min_size = 100;
  web_view->EnableAutoResizeMode(gfx::Size(min_size, min_size),
                                 gfx::Size(800, 800));
  web_view_client.SetDidAutoResizeCallback(base::BindLambdaForTesting([&]() {
    ++layout_count;
    if (layout_count < 8) {
      min_size += 10;
      web_view->EnableAutoResizeMode(gfx::Size(min_size, min_size),
                                     gfx::Size(800, 800));
    } else if (layout_count == 8) {
      replacement_text->setData("modified data");
      for (int i = 0; i < 64; ++i) {
        Text* filler = Text::Create(child_document, "clobbered text!!");
        filler->MakeParkable();
        clobber_nodes.push_back(filler);
      }
    }
  }));

  EXPECT_TRUE(command.Apply());
  EXPECT_GE(layout_count, 8);
  EXPECT_EQ("areplacement text\tb", target_text->data());
}

// https://crbug.com/593140829
TEST_F(ReplaceSelectionCommandTest,
       FragmentNodesDoNotEnterTextControlUserAgentShadowTree) {
  SetBodyContent("<textarea></textarea><input>");
  auto* textarea = ToTextControl(QuerySelector("textarea"));
  auto* input = ToTextControl(QuerySelector("input"));

  // Non-plain-text fragment must not connect caller-supplied nodes into
  // <textarea>'s shadow tree during test rendering.
  textarea->Focus();
  DocumentFragment& html_fragment = *GetDocument().createDocumentFragment();
  Element* span = GetDocument().CreateRawElement(html_names::kSpanTag);
  span->appendChild(Text::Create(GetDocument(), "hello"));
  Element* hidden = GetDocument().CreateRawElement(html_names::kSpanTag);
  hidden->setAttribute(html_names::kStyleAttr, AtomicString("display:none"));
  hidden->appendChild(Text::Create(GetDocument(), "omitted"));
  html_fragment.appendChild(span);
  html_fragment.appendChild(hidden);

  auto& textarea_cmd = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &html_fragment, /*options=*/0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);
  EXPECT_TRUE(textarea_cmd.Apply());
  EXPECT_EQ("hello", textarea->InnerEditorValue());
  EXPECT_FALSE(span->IsInShadowTree());
  EXPECT_EQ(&html_fragment, &span->TreeRoot());

  // Multi-Text-node plain-text fragment must not insert caller-retained Text
  // nodes into <input>'s UA shadow root.
  input->Focus();
  DocumentFragment& text_fragment = *GetDocument().createDocumentFragment();
  Text* retained_text = Text::Create(GetDocument(), "x");
  text_fragment.appendChild(retained_text);
  text_fragment.appendChild(Text::Create(GetDocument(), "y"));

  auto& input_cmd = *MakeGarbageCollected<ReplaceSelectionCommand>(
      GetDocument(), &text_fragment, /*options=*/0,
      EditCommand::PasswordEchoBehavior::kDoNotEcho);
  EXPECT_TRUE(input_cmd.Apply());
  EXPECT_EQ("xy", input->InnerEditorValue());
  EXPECT_FALSE(retained_text->IsInShadowTree());
  EXPECT_FALSE(retained_text->isConnected());
}

}  // namespace blink
