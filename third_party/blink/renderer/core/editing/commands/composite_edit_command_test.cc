// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/commands/composite_edit_command.h"

#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/commands/create_link_command.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_position.h"
#include "third_party/blink/renderer/core/editing/visible_units.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/html_br_element.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"

namespace blink {

namespace {

class SampleCommand final : public CompositeEditCommand {
 public:
  SampleCommand(Document&);

  void InsertNodeBefore(Node*,
                        Node* ref_child,
                        EditingState*,
                        ShouldAssumeContentIsAlwaysEditable =
                            ShouldAssumeContentIsAlwaysEditable(false));
  void InsertNodeAfter(Node*, Node*, EditingState*);

  void MoveParagraphContentsToNewBlockIfNecessary(const Position&,
                                                  EditingState*);
  void MoveParagraphs(const VisiblePosition& start_of_paragraph_to_move,
                      const VisiblePosition& end_of_paragraph_to_move,
                      const VisiblePosition& destination,
                      EditingState* editing_state);
  void CleanupAfterDeletion(EditingState*);
  void CleanupAfterDeletion(EditingState*, const Position& destination);

  void PrepareWhitespaceAtPositionForSplit(Position& position);
  void ReplaceCollapsibleWhitespaceWithNonBreakingSpaceIfNeeded(
      const Position&);

  // CompositeEditCommand member implementations
  void DoApply(EditingState*) final {}
  InputEvent::InputType GetInputType() const final {
    return InputEvent::InputType::kNone;
  }
};

SampleCommand::SampleCommand(Document& document)
    : CompositeEditCommand(document) {}

void SampleCommand::InsertNodeBefore(
    Node* insert_child,
    Node* ref_child,
    EditingState* editing_state,
    ShouldAssumeContentIsAlwaysEditable
        should_assume_content_is_always_editable) {
  CompositeEditCommand::InsertNodeBefore(
      insert_child, ref_child, editing_state,
      should_assume_content_is_always_editable);
}

void SampleCommand::InsertNodeAfter(Node* insert_child,
                                    Node* ref_child,
                                    EditingState* editing_state) {
  CompositeEditCommand::InsertNodeAfter(insert_child, ref_child, editing_state);
}

void SampleCommand::MoveParagraphContentsToNewBlockIfNecessary(
    const Position& position,
    EditingState* editing_state) {
  CompositeEditCommand::MoveParagraphContentsToNewBlockIfNecessary(
      position, editing_state);
}

void SampleCommand::MoveParagraphs(
    const VisiblePosition& start_of_paragraph_to_move,
    const VisiblePosition& end_of_paragraph_to_move,
    const VisiblePosition& destination,
    EditingState* editing_state) {
  CompositeEditCommand::MoveParagraphs(start_of_paragraph_to_move,
                                       end_of_paragraph_to_move, destination,
                                       editing_state);
}

void SampleCommand::CleanupAfterDeletion(EditingState* editing_state) {
  CompositeEditCommand::CleanupAfterDeletion(editing_state);
}

void SampleCommand::CleanupAfterDeletion(EditingState* editing_state,
                                         const Position& destination) {
  CompositeEditCommand::CleanupAfterDeletion(editing_state, destination);
}

void SampleCommand::PrepareWhitespaceAtPositionForSplit(Position& position) {
  CompositeEditCommand::PrepareWhitespaceAtPositionForSplit(position);
}

void SampleCommand::ReplaceCollapsibleWhitespaceWithNonBreakingSpaceIfNeeded(
    const Position& position) {
  CompositeEditCommand::
      ReplaceCollapsibleWhitespaceWithNonBreakingSpaceIfNeeded(position);
}

}  // namespace

class CompositeEditCommandTest : public EditingTestBase {};

TEST_F(CompositeEditCommandTest, insertNodeBefore) {
  SetBodyContent("<div contenteditable><b></b></div>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Node* insert_child = GetDocument().createTextNode("foo");
  Element* ref_child = QuerySelector("b");
  Element* div = QuerySelector("div");

  EditingState editing_state;
  sample.InsertNodeBefore(insert_child, ref_child, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("foo<b></b>", div->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, insertNodeBeforeInUneditable) {
  SetBodyContent("<div><b></b></div>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Node* insert_child = GetDocument().createTextNode("foo");
  Element* ref_child = QuerySelector("b");

  EditingState editing_state;
  sample.InsertNodeBefore(insert_child, ref_child, &editing_state);
  EXPECT_TRUE(editing_state.IsAborted());
}

TEST_F(CompositeEditCommandTest, insertNodeBeforeDisconnectedNode) {
  SetBodyContent("<div><b></b></div>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Node* insert_child = GetDocument().createTextNode("foo");
  Element* ref_child = QuerySelector("b");
  Element* div = QuerySelector("div");
  div->remove();

  EditingState editing_state;
  sample.InsertNodeBefore(insert_child, ref_child, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<b></b>", div->GetInnerHTMLString())
      << "InsertNodeBeforeCommand does nothing for disconnected node";
}

TEST_F(CompositeEditCommandTest, insertNodeBeforeWithDirtyLayoutTree) {
  SetBodyContent("<div><b></b></div>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Node* insert_child = GetDocument().createTextNode("foo");
  Element* ref_child = QuerySelector("b");
  Element* div = QuerySelector("div");
  div->setAttribute(html_names::kContenteditableAttr, keywords::kTrue);

  EditingState editing_state;
  sample.InsertNodeBefore(insert_child, ref_child, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("foo<b></b>", div->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest,
       MoveParagraphContentsToNewBlockWithNonEditableStyle) {
  SetBodyContent(
      "<style>div{-webkit-user-modify:read-only;user-select:none;}</style>"
      "foo");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* body = GetDocument().body();
  Node* text = body->lastChild();
  body->setAttribute(html_names::kContenteditableAttr, keywords::kTrue);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EditingState editing_state;
  sample.MoveParagraphContentsToNewBlockIfNecessary(Position(text, 0),
                                                    &editing_state);
  EXPECT_TRUE(editing_state.IsAborted());
  EXPECT_EQ(
      "<div><br></div>"
      "<style>div{-webkit-user-modify:read-only;user-select:none;}</style>"
      "foo",
      body->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest,
       MoveParagraphContentsToNewBlockWithUAShadowDom1) {
  SetBodyContent("<object contenteditable><input></object>");
  base::RunLoop().RunUntilIdle();

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* input = QuerySelector("input");
  Position pos = Position::BeforeNode(*input);
  EditingState editing_state;

  // Should not crash
  sample.MoveParagraphContentsToNewBlockIfNecessary(pos, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<object contenteditable=\"\"><div><input></div></object>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest,
       MoveParagraphContentsToNewBlockWithUAShadowDom2) {
  GetDocument().setDesignMode("on");
  SetBodyContent("<span></span><button><meter></meter></button>");

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* button = QuerySelector("button");
  Position pos = Position(button, 0);
  EditingState editing_state;

  // Should not crash
  sample.MoveParagraphContentsToNewBlockIfNecessary(pos, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<div></div><span></span><button><meter></meter></button>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, InsertNodeOnDisconnectedParent) {
  SetBodyContent("<p><b></b></p>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Node* insert_child = QuerySelector("b");
  Element* ref_child = QuerySelector("p");
  ref_child->remove();
  EditingState editing_state_before;
  // editing state should abort here.
  sample.InsertNodeBefore(insert_child, ref_child, &editing_state_before);
  EXPECT_TRUE(editing_state_before.IsAborted());

  EditingState editing_state_after;
  // editing state should abort here.
  sample.InsertNodeAfter(insert_child, ref_child, &editing_state_after);
  EXPECT_TRUE(editing_state_after.IsAborted());
}

TEST_F(CompositeEditCommandTest, MoveParagraphsWithBr) {
  SetBodyContent("<ol><li><span><br></span></li></ol><br>");

  EditingState editing_state;
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* li = QuerySelector("li");
  Element* br1 = QuerySelector("ol br");
  Element* br2 = QuerySelector("ol + br");
  br1->setTextContent("x");
  UpdateAllLifecyclePhasesForTest();

  // The start precedes the end, but when using MostFor/BackwardCaretPosition
  // to constrain the range, the resulting end would precede the start.
  const VisiblePosition& start = VisiblePosition::FirstPositionInNode(*li);
  const VisiblePosition& end = VisiblePosition::LastPositionInNode(*li);
  const VisiblePosition& destination = VisiblePosition::BeforeNode(*br2);
  EXPECT_EQ(start.DeepEquivalent(), Position::BeforeNode(*br1));
  EXPECT_EQ(end.DeepEquivalent(), Position(br1, 0));
  EXPECT_EQ(destination.DeepEquivalent(), Position::BeforeNode(*br2));
  EXPECT_LT(start.DeepEquivalent(), end.DeepEquivalent());
  EXPECT_GT(MostForwardCaretPosition(start.DeepEquivalent()),
            MostBackwardCaretPosition(end.DeepEquivalent()));

  // Should not crash
  sample.MoveParagraphs(start, end, destination, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<ol><li><span><br></span></li></ol><br>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, MoveParagraphsWithInlineBlocks) {
  InsertStyleElement("span {display: inline-block; width: 0; height: 10px}");
  SetBodyContent("<div><span></span><span></span>&#x20;</div><br>");

  EditingState editing_state;
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* div = QuerySelector("div");
  Element* span1 = QuerySelector("span");
  Element* span2 = QuerySelector("span + span");
  Element* br = QuerySelector("br");

  // The start precedes the end, but when using MostFor/BackwardCaretPosition
  // to constrain the range, the resulting end would precede the start.
  const VisiblePosition& start = VisiblePosition::FirstPositionInNode(*div);
  const VisiblePosition& end = VisiblePosition::LastPositionInNode(*div);
  const VisiblePosition& destination = VisiblePosition::BeforeNode(*br);
  EXPECT_EQ(start.DeepEquivalent(), Position::BeforeNode(*span1));
  EXPECT_EQ(end.DeepEquivalent(), Position::BeforeNode(*span2));
  EXPECT_EQ(destination.DeepEquivalent(), Position::BeforeNode(*br));
  EXPECT_LT(start.DeepEquivalent(), end.DeepEquivalent());
  EXPECT_GT(MostForwardCaretPosition(start.DeepEquivalent()),
            MostBackwardCaretPosition(end.DeepEquivalent()));

  // Should not crash
  sample.MoveParagraphs(start, end, destination, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<div><span></span><span></span> </div><br>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, MoveParagraphsWithTableAndCaption) {
  Document& document = GetDocument();
  document.setDesignMode("on");
  InsertStyleElement(
      "table { writing-mode: vertical-lr; }"
      "caption { appearance: radio; }");
  SetBodyInnerHTML("<table><caption><div><br></div><input></caption></table>");

  EditingState editing_state;
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  Element* br = document.QuerySelector(AtomicString("br"));
  Element* input = document.QuerySelector(AtomicString("input"));

  const VisiblePosition& start = VisiblePosition::FirstPositionInNode(*input);
  const VisiblePosition& end = VisiblePosition::AfterNode(*input);
  const VisiblePosition& destination = VisiblePosition::BeforeNode(*br);
  EXPECT_EQ(start.DeepEquivalent(), Position::BeforeNode(*input));
  EXPECT_EQ(end.DeepEquivalent(), Position::AfterNode(*input));
  EXPECT_EQ(destination.DeepEquivalent(), Position::BeforeNode(*br));

  // Should not crash. See http://crbug.com/1310613
  sample.MoveParagraphs(start, end, destination, &editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<table><caption><div><input></div></caption></table>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest,
       MoveParagraphContentsToNewBlockWithNullVisiblePosition1) {
  EditingState editing_state;
  Document& document = GetDocument();
  Element* body = document.body();
  document.setDesignMode("on");
  SetBodyInnerHTML("<div contenteditable=false><br></div>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());

  // Should not crash. See http://crbug.com/1351899
  sample.MoveParagraphContentsToNewBlockIfNecessary(Position(body, 0),
                                                    &editing_state);
  EXPECT_TRUE(editing_state.IsAborted());
  EXPECT_EQ("<div contenteditable=\"false\"><br></div>",
            body->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest,
       MoveParagraphContentsToNewBlockWithNullVisiblePosition2) {
  EditingState editing_state;
  Document& document = GetDocument();
  Element* body = document.body();
  document.setDesignMode("on");
  InsertStyleElement("div, input {-webkit-user-modify: read-only}");
  SetBodyInnerHTML("<input>");
  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());

  // Should not crash. See http://crbug.com/1351899
  sample.MoveParagraphContentsToNewBlockIfNecessary(Position(body, 0),
                                                    &editing_state);
  EXPECT_TRUE(editing_state.IsAborted());
  EXPECT_EQ("<div><br></div><input>", body->GetInnerHTMLString());
}

// Dom lane preserves the raw position; legacy lane is VP-canonicalized.
TEST_F(CompositeEditCommandTest, DomLaneSeedsFromRawDomSelection) {
  SetBodyContent("<div contenteditable id='ed'>X<br></div>");
  Element* div = GetElementById("ed");
  const Position raw(div, 1);
  Selection().SetSelection(SelectionInDomTree::Builder().Collapse(raw).Build(),
                           SetSelectionOptions());

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  EXPECT_EQ(raw, sample.StartingDomSelection().Anchor());
  EXPECT_NE(raw, sample.StartingSelection().Anchor());
}

TEST_F(CompositeEditCommandTest, CleanupAfterDeletionNullDestinationDomApi) {
  ScopedEditingUseDomPositionApiForTest scoped_dom_position(true);

  SetBodyContent("<div contenteditable><p><br></p>after</div>");
  Element* p = QuerySelector("p");
  HTMLBRElement* br = To<HTMLBRElement>(p->firstChild());

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position::BeforeNode(*br)).Build(),
      SetSelectionOptions());

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  EditingState editing_state;

  // Should not crash and should remove the BR placeholder along with the now
  // empty <p>.
  sample.CleanupAfterDeletion(&editing_state);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ("<div contenteditable=\"\">after</div>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, CleanupAfterDeletionNonNullDestinationDomApi) {
  ScopedEditingUseDomPositionApiForTest scoped_dom_position(true);

  SetBodyContent(
      "<div contenteditable>"
      "<p id='src'><br></p>"
      "<p id='dst'>destination</p>"
      "</div>");
  Element* src = GetElementById("src");
  Element* dst = GetElementById("dst");
  HTMLBRElement* br = To<HTMLBRElement>(src->firstChild());

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position::BeforeNode(*br)).Build(),
      SetSelectionOptions());

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  EditingState editing_state;

  // Destination is the first text position of the second paragraph.
  const Position destination(dst->firstChild(), 0);

  // Should not crash. The source paragraph's BR placeholder and the now
  // empty <p id='src'> should be pruned; the destination paragraph is left
  // intact.
  sample.CleanupAfterDeletion(&editing_state, destination);
  EXPECT_FALSE(editing_state.IsAborted());
  EXPECT_EQ(
      "<div contenteditable=\"\">"
      "<p id=\"dst\">destination</p>"
      "</div>",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(CompositeEditCommandTest, PrepareWhitespaceAtPositionForSplitDomApi) {
  ScopedEditingUseDomPositionApiForTest scoped_dom_position(true);

  SetBodyContent("<div contenteditable>hello world</div>");
  Element* div = QuerySelector("div");
  Text* text = To<Text>(div->firstChild());

  Position pos(text, 5);

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  sample.PrepareWhitespaceAtPositionForSplit(pos);

  text = To<Text>(div->firstChild());
  EXPECT_TRUE(text->data().contains(uchar::kNoBreakSpace));
}

TEST_F(CompositeEditCommandTest,
       ReplaceCollapsibleWhitespacePositionWithWhitespaceDomApi) {
  SetBodyContent("<div contenteditable>hello world</div>");
  Element* div = QuerySelector("div");
  Text* text = To<Text>(div->firstChild());

  // Position right before the space character.
  Position pos(text, 5);

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  sample.ReplaceCollapsibleWhitespaceWithNonBreakingSpaceIfNeeded(pos);

  text = To<Text>(div->firstChild());
  EXPECT_TRUE(text->data().contains(uchar::kNoBreakSpace));
}

TEST_F(CompositeEditCommandTest,
       ReplaceCollapsibleWhitespacePositionNonWhitespaceDomApi) {
  SetBodyContent("<div contenteditable>hello world</div>");
  Element* div = QuerySelector("div");
  Text* text = To<Text>(div->firstChild());

  // Position before a non-whitespace character ('e' at index 1).
  Position pos(text, 1);

  SampleCommand& sample = *MakeGarbageCollected<SampleCommand>(GetDocument());
  sample.ReplaceCollapsibleWhitespaceWithNonBreakingSpaceIfNeeded(pos);

  text = To<Text>(div->firstChild());
  // No replacement should occur; the text remains unchanged.
  EXPECT_FALSE(text->data().contains(uchar::kNoBreakSpace));
}

TEST_F(CompositeEditCommandTest, CreateLinkDisallowedInPlainTextControls) {
  SetBodyContent(
      "<input id='inp' value='hello'>"
      "<textarea id='ta'>world</textarea>"
      "<div id='plain' contenteditable='plaintext-only'>plain</div>"
      "<div id='rich' contenteditable='true'>rich</div>");

  auto* input = To<HTMLInputElement>(GetElementById("inp"));
  Element* input_editor = input->InnerEditorElement();
  input->Focus();
  input->SetSelectionRange(2, 2);
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ(nullptr, input_editor->QuerySelector(AtomicString("a")));
  EXPECT_EQ("hello", input->Value());

  input->select();
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ(nullptr, input_editor->QuerySelector(AtomicString("a")));
  EXPECT_EQ("hello", input->Value());

  auto* textarea = To<HTMLTextAreaElement>(GetElementById("ta"));
  Element* textarea_editor = textarea->InnerEditorElement();
  textarea->Focus();
  textarea->SetSelectionRange(2, 2);
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ(nullptr, textarea_editor->QuerySelector(AtomicString("a")));
  EXPECT_EQ("world", textarea->Value());

  textarea->select();
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ(nullptr, textarea_editor->QuerySelector(AtomicString("a")));
  EXPECT_EQ("world", textarea->Value());

  Element* plain = GetElementById("plain");
  Selection().SetSelection(SelectionInDomTree::Builder()
                               .Collapse(Position(plain->firstChild(), 2))
                               .Build(),
                           SetSelectionOptions());
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ("plain", plain->GetInnerHTMLString());

  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(plain->firstChild(), 0),
                            Position(plain->firstChild(), 5))
          .Build(),
      SetSelectionOptions());
  EXPECT_FALSE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ("plain", plain->GetInnerHTMLString());

  Element* rich = GetElementById("rich");
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(rich->firstChild(), 0),
                            Position(rich->firstChild(), 4))
          .Build(),
      SetSelectionOptions());
  EXPECT_TRUE(
      MakeGarbageCollected<CreateLinkCommand>(GetDocument(), "https://a.test/")
          ->Apply());
  EXPECT_EQ("<a href=\"https://a.test/\">rich</a>", rich->GetInnerHTMLString());
}

}  // namespace blink
