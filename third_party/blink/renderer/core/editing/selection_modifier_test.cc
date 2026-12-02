// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/selection_modifier.h"

#include "third_party/blink/renderer/core/editing/editing_behavior.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_position.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class SelectionModifierTest : public EditingTestBase {
 protected:
  std::string MoveBackwardByLine(SelectionModifier& modifier) {
    modifier.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kBackward,
                    TextGranularity::kLine);
    return GetSelectionTextFromBody(modifier.Selection().AsSelection());
  }

  std::string MoveForwardByLine(SelectionModifier& modifier) {
    modifier.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kForward, TextGranularity::kLine);
    return GetSelectionTextFromBody(modifier.Selection().AsSelection());
  }
};

TEST_F(SelectionModifierTest, ExtendForwardByWordNone) {
  SetBodyContent("abc");
  SelectionModifier modifier(GetFrame(), SelectionInDomTree());
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kForward, TextGranularity::kWord);
  // We should not crash here. See http://crbug.com/832061
  EXPECT_EQ(SelectionInDomTree(), modifier.Selection().AsSelection());
}

TEST_F(SelectionModifierTest, MoveForwardByWordNone) {
  SetBodyContent("abc");
  SelectionModifier modifier(GetFrame(), SelectionInDomTree());
  modifier.Modify(SelectionModifyAlteration::kMove,
                  SelectionModifyDirection::kForward, TextGranularity::kWord);
  // We should not crash here. See http://crbug.com/832061
  EXPECT_EQ(SelectionInDomTree(), modifier.Selection().AsSelection());
}

// http://crbug.com/1300781
TEST_F(SelectionModifierTest, MoveByLineBlockInInline) {
  LoadAhem();
  InsertStyleElement(
      "div {"
      "font: 10px/20px Ahem;"
      "padding: 10px;"
      "writing-mode: horizontal-tb;"
      "}"
      "b { background: orange; }");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<div>ab|c<b><p>ABC</p><p>DEF</p>def</b></div>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<div>abc<b><p>AB|C</p><p>DEF</p>def</b></div>",
            MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc<b><p>ABC</p><p>DE|F</p>def</b></div>",
            MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc<b><p>ABC</p><p>DEF</p>de|f</b></div>",
            MoveForwardByLine(modifier));

  EXPECT_EQ("<div>abc<b><p>ABC</p><p>DE|F</p>def</b></div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>abc<b><p>AB|C</p><p>DEF</p>def</b></div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>ab|c<b><p>ABC</p><p>DEF</p>def</b></div>",
            MoveBackwardByLine(modifier));
}

TEST_F(SelectionModifierTest, MoveByLineHorizontal) {
  LoadAhem();
  InsertStyleElement(
      "p {"
      "font: 10px/20px Ahem;"
      "padding: 10px;"
      "writing-mode: horizontal-tb;"
      "}");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p>ab|c<br>d<br><br>ghi</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>abc<br>d|<br><br>ghi</p>", MoveForwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d<br>|<br>ghi</p>", MoveForwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d<br><br>gh|i</p>", MoveForwardByLine(modifier));

  EXPECT_EQ("<p>abc<br>d<br>|<br>ghi</p>", MoveBackwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d|<br><br>ghi</p>", MoveBackwardByLine(modifier));
  EXPECT_EQ("<p>ab|c<br>d<br><br>ghi</p>", MoveBackwardByLine(modifier));
}

TEST_F(SelectionModifierTest, MoveByLineMultiColumnSingleText) {
  LoadAhem();
  InsertStyleElement(
      "div { font: 10px/15px Ahem; column-count: 3; width: 20ch; }");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<div>|abc def ghi jkl mno pqr</div>");
  // This HTML is rendered as:
  //    abc ghi mno
  //    def jkl pqr
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<div>abc |def ghi jkl mno pqr</div>", MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc def |ghi jkl mno pqr</div>", MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc def ghi |jkl mno pqr</div>", MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc def ghi jkl |mno pqr</div>", MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc def ghi jkl mno |pqr</div>", MoveForwardByLine(modifier));
  EXPECT_EQ("<div>abc def ghi jkl mno pqr|</div>", MoveForwardByLine(modifier));

  EXPECT_EQ("<div>abc def ghi jkl |mno pqr</div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>abc def ghi |jkl mno pqr</div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>abc def |ghi jkl mno pqr</div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>abc |def ghi jkl mno pqr</div>",
            MoveBackwardByLine(modifier));
  EXPECT_EQ("<div>|abc def ghi jkl mno pqr</div>",
            MoveBackwardByLine(modifier));
}

TEST_F(SelectionModifierTest, MoveByLineVertical) {
  LoadAhem();
  InsertStyleElement(
      "p {"
      "font: 10px/20px Ahem;"
      "padding: 10px;"
      "writing-mode: vertical-rl;"
      "}");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p>ab|c<br>d<br><br>ghi</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>abc<br>d|<br><br>ghi</p>", MoveForwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d<br>|<br>ghi</p>", MoveForwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d<br><br>gh|i</p>", MoveForwardByLine(modifier));

  EXPECT_EQ("<p>abc<br>d<br>|<br>ghi</p>", MoveBackwardByLine(modifier));
  EXPECT_EQ("<p>abc<br>d|<br><br>ghi</p>", MoveBackwardByLine(modifier));
  EXPECT_EQ("<p>ab|c<br>d<br><br>ghi</p>", MoveBackwardByLine(modifier));
}

TEST_F(SelectionModifierTest, PreviousLineWithDisplayNone) {
  InsertStyleElement("body{font-family: monospace}");
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<div contenteditable>"
      "<div>foo bar</div>"
      "<div>foo <b style=\"display:none\">qux</b> bar baz|</div>"
      "</div>");
  SelectionModifier modifier(GetFrame(), selection);
  modifier.Modify(SelectionModifyAlteration::kMove,
                  SelectionModifyDirection::kBackward, TextGranularity::kLine);
  EXPECT_EQ(
      "<div contenteditable>"
      "<div>foo bar|</div>"
      "<div>foo <b style=\"display:none\">qux</b> bar baz</div>"
      "</div>",
      GetSelectionTextFromBody(modifier.Selection().AsSelection()));
}

// For http://crbug.com/1104582
TEST_F(SelectionModifierTest, PreviousSentenceWithNull) {
  InsertStyleElement("b {display:inline-block}");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<b><b><a>|</a></b></b>");
  SelectionModifier modifier(GetFrame(), selection);
  // We call |PreviousSentence()| with null-position.
  EXPECT_FALSE(modifier.Modify(SelectionModifyAlteration::kMove,
                               SelectionModifyDirection::kBackward,
                               TextGranularity::kSentence));
}

// For http://crbug.com/1100971
TEST_F(SelectionModifierTest, StartOfSentenceWithNull) {
  InsertStyleElement("b {display:inline-block}");
  const SelectionInDomTree selection =
      SetSelectionTextToBody("|<b><b><a></a></b></b>");
  SelectionModifier modifier(GetFrame(), selection);
  // We call |StartOfSentence()| with null-position.
  EXPECT_FALSE(modifier.Modify(SelectionModifyAlteration::kMove,
                               SelectionModifyDirection::kBackward,
                               TextGranularity::kSentenceBoundary));
}

// Test that selection extension works correctly when a line contains only a
// pseudo-element (like ::after with display:inline-block). Such lines should
// be skipped in line navigation because pseudo-elements don't have DOM nodes
// for caret positioning.
TEST_F(SelectionModifierTest, ExtendByLineWithInlineBlockPseudoAfterBr) {
  LoadAhem();
  InsertStyleElement(
      "body { font: 10px/20px Ahem; }"
      ".after::after { content: ''; display: inline-block; }");
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<div class='after'>first|<br></div>"
      "<div>second</div>");
  SelectionModifier modifier(GetFrame(), selection);

  // Extending forward by line should skip the pseudo-element-only line
  // and land in the next div with actual content.
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kForward, TextGranularity::kLine);

  // The selection should extend to the second div, not go in reverse
  // direction or stay in place.
  const SelectionInDomTree result = modifier.Selection().AsSelection();
  EXPECT_FALSE(result.IsNone());
  EXPECT_TRUE(result.IsRange());

  // The selection should extend forward (anchor before focus in DOM order)
  EXPECT_TRUE(result.Anchor() < result.Focus() ||
              result.Anchor() == result.Focus())
      << "Selection should extend forward, not backward. "
      << "Anchor: " << result.Anchor() << ", Focus: " << result.Focus();
}

TEST_F(SelectionModifierTest, MoveCaretWithShadow) {
  const char* body_content =
      "a a"
      "<div id='host'>"
      "<span slot='e'>e e</span>"
      "<span slot='c'>c c</span>"
      "</div>"
      "f f";
  const char* shadow_content =
      "b b"
      "<slot name='c'></slot>"
      "d d"
      "<slot name='e'></slot>";
  LoadAhem();
  InsertStyleElement("body {font-family: Ahem}");
  SetBodyContent(body_content);
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(shadow_content);
  UpdateAllLifecyclePhasesForTest();

  Element* body = GetDocument().body();
  Node* a = body->childNodes()->item(0);
  Node* b = shadow_root.childNodes()->item(0);
  Node* c = host->QuerySelector(AtomicString("[slot=c]"))->firstChild();
  Node* d = shadow_root.childNodes()->item(2);
  Node* e = host->QuerySelector(AtomicString("[slot=e]"))->firstChild();
  Node* f = body->childNodes()->item(2);

  auto makeSelection = [&](Position position) {
    return SelectionInDomTree::Builder().Collapse(position).Build();
  };
  SelectionModifyAlteration move = SelectionModifyAlteration::kMove;
  SelectionModifyDirection direction;
  TextGranularity granularity;

  {
    // Test moving forward, character by character.
    direction = SelectionModifyDirection::kForward;
    granularity = TextGranularity::kCharacter;
    SelectionModifier modifier(GetFrame(), makeSelection(Position(body, 0)));
    EXPECT_EQ(Position(a, 0), modifier.Selection().Anchor());
    for (Node* node : {a, b, c, d, e, f}) {
      if (node == b || node == f) {
        modifier.Modify(move, direction, granularity);
        EXPECT_EQ(node == b ? Position::BeforeNode(*node) : Position(node, 0),
                  modifier.Selection().Anchor());
      }
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, 1), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, 2), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, 3), modifier.Selection().Anchor());
    }
  }
  {
    // Test moving backward, character by character.
    direction = SelectionModifyDirection::kBackward;
    granularity = TextGranularity::kCharacter;
    SelectionModifier modifier(GetFrame(), makeSelection(Position(body, 3)));
    for (Node* node : {f, e, d, c, b, a}) {
      EXPECT_EQ(Position(node, 3), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, 2), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, 1), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      if (node == f || node == b) {
        EXPECT_EQ(node == b ? Position::BeforeNode(*node) : Position(node, 0),
                  modifier.Selection().Anchor());
        modifier.Modify(move, direction, granularity);
      }
    }
    EXPECT_EQ(Position(a, 0), modifier.Selection().Anchor());
  }
  {
    // Test moving forward, word by word.
    direction = SelectionModifyDirection::kForward;
    granularity = TextGranularity::kWord;
    bool skip_space =
        GetFrame().GetEditor().Behavior().ShouldSkipSpaceWhenMovingRight();
    SelectionModifier modifier(GetFrame(), makeSelection(Position(body, 0)));
    EXPECT_EQ(Position(a, 0), modifier.Selection().Anchor());
    for (Node* node : {a, b, c, d, e, f}) {
      if (node == b || node == f) {
        modifier.Modify(move, direction, granularity);
        EXPECT_EQ(node == b ? Position::BeforeNode(*node) : Position(node, 0),
                  modifier.Selection().Anchor());
      }
      modifier.Modify(move, direction, granularity);
      EXPECT_EQ(Position(node, skip_space ? 2 : 1),
                modifier.Selection().Anchor());
      if (node == a || node == e || node == f) {
        modifier.Modify(move, direction, granularity);
        EXPECT_EQ(Position(node, 3), modifier.Selection().Anchor());
      }
    }
  }
  {
    // Test moving backward, word by word.
    direction = SelectionModifyDirection::kBackward;
    granularity = TextGranularity::kWord;
    SelectionModifier modifier(GetFrame(), makeSelection(Position(body, 3)));
    for (Node* node : {f, e, d, c, b, a}) {
      if (node == f || node == e || node == a) {
        EXPECT_EQ(Position(node, 3), modifier.Selection().Anchor());
        modifier.Modify(move, direction, granularity);
      }
      EXPECT_EQ(Position(node, 2), modifier.Selection().Anchor());
      modifier.Modify(move, direction, granularity);
      if (node == f || node == b) {
        EXPECT_EQ(node == b ? Position::BeforeNode(*node) : Position(node, 0),
                  modifier.Selection().Anchor());
        modifier.Modify(move, direction, granularity);
      }
    }
    EXPECT_EQ(Position(a, 0), modifier.Selection().Anchor());
  }

  // Place the contents into different lines
  InsertStyleElement("span {display: block}");
  UpdateAllLifecyclePhasesForTest();

  {
    // Test moving forward, line by line.
    direction = SelectionModifyDirection::kForward;
    granularity = TextGranularity::kLine;
    for (int i = 0; i <= 3; ++i) {
      SelectionModifier modifier(GetFrame(), makeSelection(Position(a, i)));
      for (Node* node : {a, b, c, d, e, f}) {
        EXPECT_EQ(i == 0 && node == b ? Position::BeforeNode(*node)
                                      : Position(node, i),
                  modifier.Selection().Anchor());
        modifier.Modify(move, direction, granularity);
      }
      EXPECT_EQ(Position(f, 3), modifier.Selection().Anchor());
    }
  }
  {
    // Test moving backward, line by line.
    direction = SelectionModifyDirection::kBackward;
    granularity = TextGranularity::kLine;
    for (int i = 0; i <= 3; ++i) {
      SelectionModifier modifier(GetFrame(), makeSelection(Position(f, i)));
      for (Node* node : {f, e, d, c, b, a}) {
        EXPECT_EQ(i == 0 && node == b ? Position::BeforeNode(*node)
                                      : Position(node, i),
                  modifier.Selection().Anchor());
        modifier.Modify(move, direction, granularity);
      }
      EXPECT_EQ(Position(a, 0), modifier.Selection().Anchor());
    }
  }
}

// For https://crbug.com/1155342 and https://crbug.com/1155309
TEST_F(SelectionModifierTest, PreviousParagraphOfObject) {
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<object>|</object>");
  SelectionModifier modifier(GetFrame(), selection);
  modifier.Modify(SelectionModifyAlteration::kMove,
                  SelectionModifyDirection::kBackward,
                  TextGranularity::kParagraph);
  EXPECT_EQ("|<object></object>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()));
}

// For https://crbug.com/1177295
TEST_F(SelectionModifierTest, PositionDisconnectedInFlatTree1) {
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<div id=a><div id=b><div id=c>^x|</div></div></div>");
  SetShadowContent("", "a");
  SetShadowContent("", "b");
  SetShadowContent("", "c");
  SelectionModifier modifier(GetFrame(), selection);
  modifier.Modify(SelectionModifyAlteration::kMove,
                  SelectionModifyDirection::kBackward,
                  TextGranularity::kParagraph);
  EXPECT_EQ("<div id=\"a\"><div id=\"b\"><div id=\"c\">x</div></div></div>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()));
}

// For https://crbug.com/1177295
TEST_F(SelectionModifierTest, PositionDisconnectedInFlatTree2) {
  SetBodyContent("<div id=host>x</div>y");
  SetShadowContent("", "host");
  Element* host = GetElementById("host");
  Node* text = host->firstChild();
  Position positions[] = {
      Position::BeforeNode(*host),         Position::FirstPositionInNode(*host),
      Position::LastPositionInNode(*host), Position::AfterNode(*host),
      Position::BeforeNode(*text),         Position::FirstPositionInNode(*text),
      Position::LastPositionInNode(*text), Position::AfterNode(*text)};
  for (const Position& anchor : positions) {
    EXPECT_TRUE(anchor.IsConnected());
    bool flat_anchor_is_connected = ToPositionInFlatTree(anchor).IsConnected();
    EXPECT_EQ(anchor.AnchorNode() == host, flat_anchor_is_connected);
    for (const Position& focus : positions) {
      const SelectionInDomTree& selection =
          SelectionInDomTree::Builder().SetBaseAndExtent(anchor, focus).Build();
      Selection().SetSelection(selection, SetSelectionOptions());
      SelectionModifier modifier(GetFrame(), selection);
      modifier.Modify(SelectionModifyAlteration::kExtend,
                      SelectionModifyDirection::kForward,
                      TextGranularity::kParagraph);
      EXPECT_TRUE(focus.IsConnected());
      bool flat_focus_is_connected =
          ToPositionInFlatTree(selection.Focus()).IsConnected();
      EXPECT_EQ(flat_anchor_is_connected || flat_focus_is_connected
                    ? "<div id=\"host\">x</div>^y|"
                    : "<div id=\"host\">x</div>y",
                GetSelectionTextFromBody(modifier.Selection().AsSelection()));
    }
  }
}

// For https://crbug.com/1312704
TEST_F(SelectionModifierTest, OptgroupAndTable) {
  InsertStyleElement(
      "optgroup, table { display: inline-table; }"
      "table { appearance:button; }");
  SelectionModifier modifier(
      GetFrame(), SetSelectionTextToBody(
                      "<optgroup>^</optgroup>|<table><td></td></table>"));
  EXPECT_TRUE(modifier.Modify(SelectionModifyAlteration::kExtend,
                              SelectionModifyDirection::kForward,
                              TextGranularity::kLine));

  const SelectionInDomTree& selection = modifier.Selection().AsSelection();
  EXPECT_EQ(
      "<optgroup></optgroup><table><tbody><tr><td></td></tr></tbody></table>",
      GetSelectionTextFromBody(selection));

  HTMLOptGroupElement* optgroup =
      To<HTMLOptGroupElement>(QuerySelector("optgroup"));
  ShadowRoot* shadow_root = optgroup->GetShadowRoot();
  HTMLDivElement* label = &optgroup->OptGroupLabelElement();
  EXPECT_EQ(Position(label, 0), selection.Anchor());
  EXPECT_EQ(Position(shadow_root, 1), selection.Focus());
}

// See https://crbug.com/40980028 — verify consecutive
// Shift+Up operations each make progress through soft-wrapped text.
TEST_F(SelectionModifierTest, ExtendBackwardByLineThreeLinesSoftWrap) {
  LoadAhem();
  InsertStyleElement(
      "p {"
      "font: 10px/10px Ahem;"
      "width: 100px;"
      "word-wrap: break-word;"
      "}");
  // 30 chars with 10 chars per line = 3 visual lines.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable>aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa|</p>");
  SelectionModifier modifier(GetFrame(), selection);
  modifier.SetSelectionIsDirectional(true);

  // First Shift+Up: focus moves from offset 30 to offset 20 (end of line 2).
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kBackward, TextGranularity::kLine);
  EXPECT_EQ("<p contenteditable>aaaaaaaaaaaaaaaaaaaa|aaaaaaaaaa^</p>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()))
      << "First Shift+Up should move focus to end of line 2.";

  // Second Shift+Up: focus moves from offset 20 to offset 10 (end of line 1).
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kBackward, TextGranularity::kLine);
  EXPECT_EQ("<p contenteditable>aaaaaaaaaa|aaaaaaaaaaaaaaaaaaaa^</p>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()))
      << "Second Shift+Up should move focus to end of line 1.";
}

// See https://crbug.com/40980028 — forward (Shift+Down)
// direction through soft-wrapped lines.
TEST_F(SelectionModifierTest, ExtendForwardByLineThroughSoftWrap) {
  LoadAhem();
  InsertStyleElement(
      "p {"
      "font: 10px/10px Ahem;"
      "width: 100px;"
      "word-wrap: break-word;"
      "}");
  // 30 chars with 10 chars per line = 3 visual lines.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable>|aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</p>");
  SelectionModifier modifier(GetFrame(), selection);
  modifier.SetSelectionIsDirectional(true);

  // First Shift+Down: focus moves from offset 0 to offset 10 (start of line 2).
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kForward, TextGranularity::kLine);
  EXPECT_EQ("<p contenteditable>^aaaaaaaaaa|aaaaaaaaaaaaaaaaaaaa</p>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()))
      << "First Shift+Down should move focus to start of line 2.";

  // Second Shift+Down: focus moves from offset 10 to offset 20 (start of line
  // 3).
  modifier.Modify(SelectionModifyAlteration::kExtend,
                  SelectionModifyDirection::kForward, TextGranularity::kLine);
  EXPECT_EQ("<p contenteditable>^aaaaaaaaaaaaaaaaaaaa|aaaaaaaaaa</p>",
            GetSelectionTextFromBody(modifier.Selection().AsSelection()))
      << "Second Shift+Down should move focus to start of line 3.";
}

TEST_F(SelectionModifierTest, EditableVideo) {
  const SelectionInDomTree selection =
      SetSelectionTextToBody("a^<video contenteditable> </video>|");
  GetFrame().GetSettings()->SetEditingBehaviorType(
      mojom::EditingBehavior::kEditingUnixBehavior);
  for (SelectionModifyDirection direction :
       {SelectionModifyDirection::kBackward, SelectionModifyDirection::kForward,
        SelectionModifyDirection::kLeft, SelectionModifyDirection::kRight}) {
    for (TextGranularity granularity :
         {TextGranularity::kCharacter, TextGranularity::kWord,
          TextGranularity::kSentence, TextGranularity::kLine,
          TextGranularity::kParagraph, TextGranularity::kSentenceBoundary,
          TextGranularity::kLineBoundary, TextGranularity::kParagraphBoundary,
          TextGranularity::kDocumentBoundary}) {
      SelectionModifier modifier(GetFrame(), selection);
      // We should not crash here. See http://crbug.com/1376218
      modifier.Modify(SelectionModifyAlteration::kMove, direction, granularity);
      EXPECT_EQ("a|<video contenteditable> </video>",
                GetSelectionTextFromBody(modifier.Selection().AsSelection()))
          << "Direction " << (int)direction << ", granularity "
          << (int)granularity;
      ;
    }
  }
}

// Regression test for crbug.com/589812279: vertical line navigation should not
// anchor the caret at a pseudo-element (e.g. ::before/::after with
// display:inline-block) when the line also contains real DOM content.
TEST_F(SelectionModifierTest, MoveByLineSkipsInlineBlockPseudoElement) {
  LoadAhem();
  InsertStyleElement(
      "body { font: 10px/20px Ahem; }"
      ".before::before { content: ''; display: inline-block; width: 60px; "
      "height: 10px; }"
      ".after::after { content: ''; display: inline-block; width: 60px; "
      "height: 10px; }");

  // Forward line move into a line starting with ::before.
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div>|aaa</div>"
        "<div class='before'>bbb</div>");
    SelectionModifier modifier(GetFrame(), selection);
    EXPECT_TRUE(modifier.Modify(SelectionModifyAlteration::kMove,
                                SelectionModifyDirection::kForward,
                                TextGranularity::kLine));
    const SelectionInDomTree result = modifier.Selection().AsSelection();
    EXPECT_FALSE(result.Anchor().AnchorNode()->IsPseudoElement());
    EXPECT_EQ("<div>aaa</div><div class=\"before\">|bbb</div>",
              GetSelectionTextFromBody(result));
  }

  // Backward line move into a line starting with ::before.
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div class='before'>aaa</div>"
        "<div>|bbb</div>");
    SelectionModifier modifier(GetFrame(), selection);
    EXPECT_TRUE(modifier.Modify(SelectionModifyAlteration::kMove,
                                SelectionModifyDirection::kBackward,
                                TextGranularity::kLine));
    const SelectionInDomTree result = modifier.Selection().AsSelection();
    EXPECT_FALSE(result.Anchor().AnchorNode()->IsPseudoElement());
    EXPECT_EQ("<div class=\"before\">|aaa</div><div>bbb</div>",
              GetSelectionTextFromBody(result));
  }

  // Forward line move into a line ending with ::after.
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div>aaaaaaa|a</div>"
        "<div class='after'>b</div>");
    SelectionModifier modifier(GetFrame(), selection);
    EXPECT_TRUE(modifier.Modify(SelectionModifyAlteration::kMove,
                                SelectionModifyDirection::kForward,
                                TextGranularity::kLine));
    const SelectionInDomTree result = modifier.Selection().AsSelection();
    EXPECT_FALSE(result.Anchor().AnchorNode()->IsPseudoElement());
    EXPECT_EQ("<div>aaaaaaaa</div><div class=\"after\">b|</div>",
              GetSelectionTextFromBody(result));
  }
}

// https://crbug.com/590772371
TEST_F(SelectionModifierTest, LineBoundaryPlaintextOppositeDirection) {
  // LTR plaintext line inside dir="rtl".
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc| def</p></div>");
    SelectionModifier move_left(GetFrame(), selection);
    move_left.Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">|abc def</p></div>",
        GetSelectionTextFromBody(move_left.Selection().AsSelection()));

    SelectionModifier move_right(GetFrame(), selection);
    move_right.Modify(SelectionModifyAlteration::kMove,
                      SelectionModifyDirection::kRight,
                      TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc def|</p></div>",
        GetSelectionTextFromBody(move_right.Selection().AsSelection()));

    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">|abc^ def</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));

    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc^ def|</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // RTL plaintext line inside dir="ltr".
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"ltr\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "\xD7\x90\xD7\x91\xD7\x92| \xD7\x93\xD7\x94\xD7\x95</p></div>");
    SelectionModifier move_left(GetFrame(), selection);
    move_left.Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"ltr\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95|</p></div>",
        GetSelectionTextFromBody(move_left.Selection().AsSelection()));

    SelectionModifier move_right(GetFrame(), selection);
    move_right.Modify(SelectionModifyAlteration::kMove,
                      SelectionModifyDirection::kRight,
                      TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"ltr\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "|\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95</p></div>",
        GetSelectionTextFromBody(move_right.Selection().AsSelection()));

    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"ltr\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "\xD7\x90\xD7\x91\xD7\x92^ \xD7\x93\xD7\x94\xD7\x95|</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));

    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"ltr\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "|\xD7\x90\xD7\x91\xD7\x92^ \xD7\x93\xD7\x94\xD7\x95</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // Without unicode-bidi: plaintext, base direction stays dir="rtl".
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\"><p>abc| def</p></div>");
    SelectionModifier move_left(GetFrame(), selection);
    move_left.Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary);
    EXPECT_EQ("<div contenteditable dir=\"rtl\"><p>abc def|</p></div>",
              GetSelectionTextFromBody(move_left.Selection().AsSelection()));
  }

  // Kill switch disabled preserves legacy enclosing-block behavior.
  {
    ScopedSelectionLineBoundaryUsesLineDirectionForTest disabled(false);
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc| def</p></div>");
    SelectionModifier move_left(GetFrame(), selection);
    move_left.Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc def|</p></div>",
        GetSelectionTextFromBody(move_left.Selection().AsSelection()));

    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc^ def|</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));
  }
}

// https://crbug.com/590772371
TEST_F(SelectionModifierTest, LineBoundaryInlineRtlEditingHost) {
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<div dir=\"rtl\"><span contenteditable>"
      "\xD7\x90\xD7\x91\xD7\x92| \xD7\x93\xD7\x94\xD7\x95</span></div>");
  SelectionModifier move_left(GetFrame(), selection);
  move_left.Modify(SelectionModifyAlteration::kMove,
                   SelectionModifyDirection::kLeft,
                   TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div dir=\"rtl\"><span contenteditable>"
      "\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95|</span></div>",
      GetSelectionTextFromBody(move_left.Selection().AsSelection()));

  SelectionModifier move_right(GetFrame(), selection);
  move_right.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kRight,
                    TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div dir=\"rtl\"><span contenteditable>"
      "|\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95</span></div>",
      GetSelectionTextFromBody(move_right.Selection().AsSelection()));
}

// https://crbug.com/590772371
TEST_F(SelectionModifierTest, LineBoundaryTextareaDirAutoSecondParagraph) {
  SetBodyContent(
      "<textarea dir=\"auto\">"
      "\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95\n"
      "abc def</textarea>");
  auto* textarea = To<HTMLTextAreaElement>(QuerySelector("textarea"));
  textarea->Focus();
  // Line 1 is 7 UTF-16 code units + '\n' = offset 8; offset 11 is "abc| def".
  textarea->SetSelectionRange(11, 11);
  Selection().Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary, SetSelectionBy::kUser);
  EXPECT_EQ(8u, textarea->selectionStart());
  EXPECT_EQ(8u, textarea->selectionEnd());

  textarea->SetSelectionRange(11, 11);
  Selection().Modify(SelectionModifyAlteration::kMove,
                     SelectionModifyDirection::kRight,
                     TextGranularity::kLineBoundary, SetSelectionBy::kUser);
  EXPECT_EQ(15u, textarea->selectionStart());
  EXPECT_EQ(15u, textarea->selectionEnd());

  textarea->SetSelectionRange(11, 11);
  Selection().Modify(SelectionModifyAlteration::kExtend,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary, SetSelectionBy::kUser);
  EXPECT_EQ(8u, textarea->selectionStart());
  EXPECT_EQ(11u, textarea->selectionEnd());

  textarea->SetSelectionRange(11, 11);
  Selection().Modify(SelectionModifyAlteration::kExtend,
                     SelectionModifyDirection::kRight,
                     TextGranularity::kLineBoundary, SetSelectionBy::kUser);
  EXPECT_EQ(11u, textarea->selectionStart());
  EXPECT_EQ(15u, textarea->selectionEnd());
}

// https://crbug.com/590772371
TEST_F(SelectionModifierTest, LineBoundaryPlaintextMacGrowSelection) {
  GetFrame().GetSettings()->SetEditingBehaviorType(
      mojom::EditingBehavior::kEditingMacBehavior);
  // Forward range in an LTR plaintext line inside dir="rtl".
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc ^def| ghi</p></div>");
    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.SetSelectionIsDirectional(true);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">^abc def| ghi</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));

    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.SetSelectionIsDirectional(true);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc ^def ghi|</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // Backward range in an LTR plaintext line inside dir="rtl".
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc |def^ ghi</p></div>");
    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.SetSelectionIsDirectional(true);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">|abc def^ ghi</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));

    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.SetSelectionIsDirectional(true);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc |def ghi^</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // Non-directional range (default macOS state after mouse/double-click).
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc ^def| ghi</p></div>");
    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">|abc def^ ghi</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));

    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">abc ^def ghi|</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // Non-directional range whose endpoint text directions differ from the line
  // base direction (embedded RTL run inside LTR plaintext line).
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "abc ^\xD7\x90\xD7\x91\xD7\x92 def| ghi</p></div>");
    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "abc ^\xD7\x90\xD7\x91\xD7\x92 def ghi|</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));

    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "|abc \xD7\x90\xD7\x91\xD7\x92 def^ ghi</p></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));
  }

  // Non-directional range spanning only an embedded RTL run inside LTR
  // plaintext line.
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "abc ^\xD7\x90\xD7\x91\xD7\x92| ghi</p></div>");
    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div contenteditable dir=\"rtl\">"
        "<p style=\"unicode-bidi: plaintext\">"
        "abc ^\xD7\x90\xD7\x91\xD7\x92 ghi|</p></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));
  }

  // Non-directional mixed-run range inside an inline RTL editing host where
  // DirectionOfEnclosingBlockOf() stops at the inline host.
  {
    const SelectionInDomTree selection = SetSelectionTextToBody(
        "<div dir=\"rtl\"><span contenteditable>"
        "^\xD7\x90\xD7\x91\xD7\x92 abc| \xD7\x93\xD7\x94\xD7\x95"
        "</span></div>");
    SelectionModifier extend_right(GetFrame(), selection);
    extend_right.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kRight,
                        TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div dir=\"rtl\"><span contenteditable>"
        "|\xD7\x90\xD7\x91\xD7\x92 abc^ \xD7\x93\xD7\x94\xD7\x95"
        "</span></div>",
        GetSelectionTextFromBody(extend_right.Selection().AsSelection()));

    SelectionModifier extend_left(GetFrame(), selection);
    extend_left.Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kLineBoundary);
    EXPECT_EQ(
        "<div dir=\"rtl\"><span contenteditable>"
        "^\xD7\x90\xD7\x91\xD7\x92 abc \xD7\x93\xD7\x94\xD7\x95|"
        "</span></div>",
        GetSelectionTextFromBody(extend_left.Selection().AsSelection()));
  }
}

// https://crbug.com/590772371
TEST_F(SelectionModifierTest, LineBoundaryBlockAnchoredBeforeAtomicInlineFlex) {
  SetBodyContent(
      "<div id=\"editable\" contenteditable style=\"unicode-bidi: plaintext\">"
      "<wbr><span style=\"display:inline-flex\" contenteditable=\"false\">1"
      "</span>"
      "<span style=\"display:inline-flex\" contenteditable=\"false\">2</span>"
      "\xD7\x90\xD7\x91\xD7\x92</div>");
  const Element& editable = *GetElementById("editable");
  const Position before_wbr = Position::BeforeNode(*editable.firstChild());
  const SelectionInDomTree selection =
      SelectionInDomTree::Builder().Collapse(before_wbr).Build();

  // Outer plaintext line resolves RTL (first strong char is Hebrew), so Left
  // goes to the visual left end (after Hebrew text) and Right stays at start.
  SelectionModifier move_left(GetFrame(), selection);
  move_left.Modify(SelectionModifyAlteration::kMove,
                   SelectionModifyDirection::kLeft,
                   TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div contenteditable id=\"editable\" style=\"unicode-bidi: plaintext\">"
      "<wbr><span contenteditable=\"false\" style=\"display:inline-flex\">1"
      "</span>"
      "<span contenteditable=\"false\" style=\"display:inline-flex\">2</span>"
      "\xD7\x90\xD7\x91\xD7\x92|</div>",
      GetSelectionTextFromBody(move_left.Selection().AsSelection()));

  SelectionModifier move_right(GetFrame(), selection);
  move_right.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kRight,
                    TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div contenteditable id=\"editable\" style=\"unicode-bidi: plaintext\">"
      "|<wbr><span contenteditable=\"false\" style=\"display:inline-flex\">1"
      "</span>"
      "<span contenteditable=\"false\" style=\"display:inline-flex\">2</span>"
      "\xD7\x90\xD7\x91\xD7\x92</div>",
      GetSelectionTextFromBody(move_right.Selection().AsSelection()));

  SelectionModifier extend_left(GetFrame(), selection);
  extend_left.Modify(SelectionModifyAlteration::kExtend,
                     SelectionModifyDirection::kLeft,
                     TextGranularity::kLineBoundary);
  SelectionModifier extend_forward(GetFrame(), selection);
  extend_forward.Modify(SelectionModifyAlteration::kExtend,
                        SelectionModifyDirection::kForward,
                        TextGranularity::kLineBoundary);
  EXPECT_EQ(GetSelectionTextFromBody(extend_forward.Selection().AsSelection()),
            GetSelectionTextFromBody(extend_left.Selection().AsSelection()));
  EXPECT_EQ(move_left.Selection().Focus(), extend_left.Selection().Focus());

  // Mirror: dir="rtl" container with RTL inner inline-flex spans and LTR outer
  // plaintext line (first strong char is 'a'). Both CSS dir and inner boxes are
  // RTL, so only the outer line resolves LTR.
  SetBodyContent(
      "<div id=\"editable_ltr\" contenteditable dir=\"rtl\" "
      "style=\"unicode-bidi: plaintext\">"
      "<wbr><span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x90</span>"
      "<span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x91</span>abc</div>");
  const Element& editable_ltr = *GetElementById("editable_ltr");
  const SelectionInDomTree ltr_selection =
      SelectionInDomTree::Builder()
          .Collapse(Position::BeforeNode(*editable_ltr.firstChild()))
          .Build();
  SelectionModifier ltr_right(GetFrame(), ltr_selection);
  ltr_right.Modify(SelectionModifyAlteration::kMove,
                   SelectionModifyDirection::kRight,
                   TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div contenteditable dir=\"rtl\" id=\"editable_ltr\" "
      "style=\"unicode-bidi: plaintext\">"
      "<wbr><span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x90</span>"
      "<span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x91</span>abc|</div>",
      GetSelectionTextFromBody(ltr_right.Selection().AsSelection()));

  SelectionModifier ltr_left(GetFrame(), ltr_selection);
  ltr_left.Modify(SelectionModifyAlteration::kMove,
                  SelectionModifyDirection::kLeft,
                  TextGranularity::kLineBoundary);
  EXPECT_EQ(
      "<div contenteditable dir=\"rtl\" id=\"editable_ltr\" "
      "style=\"unicode-bidi: plaintext\">"
      "|<wbr><span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x90</span>"
      "<span contenteditable=\"false\" style=\"display:inline-flex\">"
      "\xD7\x91</span>abc</div>",
      GetSelectionTextFromBody(ltr_left.Selection().AsSelection()));
}

}  // namespace blink
