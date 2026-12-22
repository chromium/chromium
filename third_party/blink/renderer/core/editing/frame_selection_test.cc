// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/frame_selection.h"

#include <memory>
#include <optional>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/web/web_range.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer_access_policy.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/frame_caret.h"
#include "third_party/blink/renderer/core/editing/iterators/text_iterator.h"
#include "third_party/blink/renderer/core/editing/selection_controller.h"
#include "third_party/blink/renderer/core/editing/selection_modifier.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_position.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/core/page/context_menu_controller.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_recorder.h"
#include "third_party/blink/renderer/platform/testing/fake_display_item_client.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"

namespace blink {

using testing::IsNull;

class FrameSelectionTest : public EditingTestBase {
 public:
  FrameSelectionTest()
      : root_paint_property_client_(
            MakeGarbageCollected<FakeDisplayItemClient>("root")),
        root_paint_chunk_id_(root_paint_property_client_->Id(),
                             DisplayItem::kUninitializedType) {}
  Persistent<FakeDisplayItemClient> root_paint_property_client_;
  PaintChunk::Id root_paint_chunk_id_;

 protected:
  VisibleSelection VisibleSelectionInDomTree() const {
    return Selection().ComputeVisibleSelectionInDomTree();
  }
  VisibleSelectionInFlatTree GetVisibleSelectionInFlatTree() const {
    return Selection().ComputeVisibleSelectionInFlatTree();
  }

  Text* AppendTextNode(const String& data);

  PositionWithAffinity CaretPosition() const {
    return Selection().frame_caret_->CaretPosition();
  }

  Page& GetPage() const { return GetDummyPageHolder().GetPage(); }

  // Returns if a word is is selected.
  bool SelectWordAroundPosition(const Position&);

  // Returns whether the selection was accomplished.
  bool SelectWordAroundCaret();

  // Returns whether the selection was accomplished.
  bool SelectSentenceAroundCaret();

  // Places the caret on the |text| at |selection_index|.
  void ResetAndPlaceCaret(Text* text, size_t selection_index) {
    ASSERT_LE(selection_index,
              static_cast<size_t>(std::numeric_limits<int>::max()));
    Selection().SetSelection(
        SelectionInDomTree::Builder()
            .Collapse(Position(text, static_cast<int>(selection_index)))
            .Build(),
        SetSelectionOptions());
  }

  // Returns whether a context menu is being displayed.
  bool HasContextMenu() {
    return GetDocument()
        .GetPage()
        ->GetContextMenuController()
        .ContextMenuNodeForFrame(GetDocument().GetFrame());
  }

  void MoveRangeSelectionInternal(const Position& base,
                                  const Position& extent,
                                  TextGranularity granularity) {
    Selection().MoveRangeSelectionInternal(
        SelectionInDomTree::Builder().SetBaseAndExtent(base, extent).Build(),
        granularity);
  }

 private:
  Persistent<Text> text_node_;
};

Text* FrameSelectionTest::AppendTextNode(const String& data) {
  Text* text = GetDocument().createTextNode(data);
  GetDocument().body()->AppendChild(text);
  return text;
}

bool FrameSelectionTest::SelectWordAroundPosition(const Position& position) {
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(position).Build(),
      SetSelectionOptions());
  return Selection().SelectWordAroundCaret();
}

bool FrameSelectionTest::SelectWordAroundCaret() {
  return Selection().SelectAroundCaret(TextGranularity::kWord,
                                       HandleVisibility::kNotVisible,
                                       ContextMenuVisibility::kNotVisible);
}

bool FrameSelectionTest::SelectSentenceAroundCaret() {
  return Selection().SelectAroundCaret(TextGranularity::kSentence,
                                       HandleVisibility::kNotVisible,
                                       ContextMenuVisibility::kNotVisible);
}

TEST_F(FrameSelectionTest, FirstEphemeralRangeOf) {
  SetBodyContent("<div id=sample>0123456789</div>abc");
  Element* const sample = GetElementById("sample");
  Node* const text = sample->firstChild();
  Selection().SetSelection(SelectionInDomTree::Builder()
                               .SetBaseAndExtent(EphemeralRange(
                                   Position(text, 3), Position(text, 6)))
                               .Build(),
                           SetSelectionOptions());
  sample->setAttribute(html_names::kStyleAttr, AtomicString("display:none"));
  // Move |VisibleSelection| before "abc".
  UpdateAllLifecyclePhasesForTest();
  const EphemeralRange& range =
      FirstEphemeralRangeOf(Selection().ComputeVisibleSelectionInDomTree());
  EXPECT_EQ(Position(sample->nextSibling(), 0), range.StartPosition())
      << "firstRange() should return current selection value";
  EXPECT_EQ(Position(sample->nextSibling(), 0), range.EndPosition());
}

TEST_F(FrameSelectionTest, SetValidSelection) {
  Text* text = AppendTextNode("Hello, World!");
  UpdateAllLifecyclePhasesForTest();
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(text, 0), Position(text, 5))
          .Build(),
      SetSelectionOptions());
  EXPECT_FALSE(Selection().ComputeVisibleSelectionInDomTree().IsNone());
}

#define EXPECT_EQ_SELECTED_TEXT(text) \
  EXPECT_EQ(text, Selection().SelectedText().Utf8())

TEST_F(FrameSelectionTest, SelectWordAroundCaret) {
  // "Foo Bar  Baz,"
  Text* text = AppendTextNode("Foo Bar&nbsp;&nbsp;Baz,");
  UpdateAllLifecyclePhasesForTest();

  // "Fo|o Bar  Baz,"
  EXPECT_TRUE(SelectWordAroundPosition(Position(text, 2)));
  EXPECT_EQ_SELECTED_TEXT("Foo");
  // "Foo| Bar  Baz,"
  EXPECT_TRUE(SelectWordAroundPosition(Position(text, 3)));
  EXPECT_EQ_SELECTED_TEXT("Foo");
  // "Foo Bar | Baz,"
  EXPECT_FALSE(SelectWordAroundPosition(Position(text, 13)));
  // "Foo Bar  Baz|,"
  EXPECT_TRUE(SelectWordAroundPosition(Position(text, 22)));
  EXPECT_EQ_SELECTED_TEXT("Baz");
}

// crbug.com/657996
TEST_F(FrameSelectionTest, SelectWordAroundCaret2) {
  SetBodyContent(
      "<p style='width:70px; font-size:14px'>foo bar<em>+</em> baz</p>");
  // "foo bar
  //  b|az"
  Node* const baz = GetDocument().body()->firstChild()->lastChild();
  EXPECT_TRUE(SelectWordAroundPosition(Position(baz, 2)));
  EXPECT_EQ_SELECTED_TEXT("baz");
}

TEST_F(FrameSelectionTest, SelectAroundCaret_Word) {
  Text* text = AppendTextNode("This is a sentence.");
  UpdateAllLifecyclePhasesForTest();

  // Beginning of text: |This is a sentence.
  ResetAndPlaceCaret(text, strlen(""));
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("This");

  // Beginning of a word: This |is a sentence.
  ResetAndPlaceCaret(text, strlen("This "));
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("is");

  // Somewhere in a word: This is a s|entence.
  ResetAndPlaceCaret(text, strlen("This is a s"));
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("sentence");

  // End a word: This| is a sentence.
  ResetAndPlaceCaret(text, strlen("This"));
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("This");

  // End a word with punctuation: This is a sentence|.
  ResetAndPlaceCaret(text, strlen("This is a sentence"));
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("sentence");

  // End a word after punctuation: This is a sentence.|
  ResetAndPlaceCaret(text, strlen("This is a sentence."));
  EXPECT_FALSE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("");

  // Beginning of a symbol: Some emojis |😀 🍀.
  text = AppendTextNode(String::FromUtf8("Some emojis 😀 🍀."));
  UpdateAllLifecyclePhasesForTest();
  ResetAndPlaceCaret(text, String::FromUtf8("Some emojis ").length());
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT(" 😀");

  // End of a symbol: Some emojis 😀| 🍀.
  ResetAndPlaceCaret(text, String::FromUtf8("Some emojis 😀").length());
  EXPECT_TRUE(SelectWordAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("😀");
}

TEST_F(FrameSelectionTest, SelectAroundCaret_Sentence) {
  Text* text = AppendTextNode(
      "This is the first sentence. This is the second sentence. This is the "
      "last sentence.");
  UpdateAllLifecyclePhasesForTest();

  // This is the first sentence. Th|is is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence. Th"));
  EXPECT_TRUE(SelectSentenceAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("This is the second sentence.");

  // This is the first sentence|. This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence"));
  EXPECT_TRUE(SelectSentenceAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("This is the first sentence.");

  // This is the first sentence.| This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence."));
  EXPECT_TRUE(SelectSentenceAroundCaret());
  EXPECT_EQ_SELECTED_TEXT(
      "This is the first sentence. This is the second sentence.");

  // This is the first sentence. |This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence. "));
  EXPECT_TRUE(SelectSentenceAroundCaret());
  EXPECT_EQ_SELECTED_TEXT(
      "This is the first sentence. This is the second sentence.");

  // This is the first sentence. T|his is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence. T"));
  EXPECT_TRUE(SelectSentenceAroundCaret());
  EXPECT_EQ_SELECTED_TEXT("This is the second sentence.");
}

TEST_F(FrameSelectionTest, SelectAroundCaret_ShouldShowHandle) {
  Text* text = AppendTextNode("This is a sentence.");
  int selection_index = 12;  // This is a se|ntence.
  UpdateAllLifecyclePhasesForTest();

  // Test that handles are never visible if the the handle_visibility param is
  // set to not visible, regardless of the other params.
  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kSentence, HandleVisibility::kNotVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(Selection().IsHandleVisible());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kWord, HandleVisibility::kNotVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(Selection().IsHandleVisible());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kSentence,
                                            HandleVisibility::kNotVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_FALSE(Selection().IsHandleVisible());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kWord,
                                            HandleVisibility::kNotVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_FALSE(Selection().IsHandleVisible());

  // Make sure handles are always visible when the handle_visiblity param is
  // set to visible, regardless of the other parameters.
  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kSentence, HandleVisibility::kVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_TRUE(Selection().IsHandleVisible());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kWord, HandleVisibility::kVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_TRUE(Selection().IsHandleVisible());
}

TEST_F(FrameSelectionTest, SelectAroundCaret_ShouldShowContextMenu) {
  Text* text = AppendTextNode("This is a sentence.");
  int selection_index = 12;  // This is a se|ntence.
  UpdateAllLifecyclePhasesForTest();

  // Test that the context menu is never visible if the context_menu_visibility
  // param is set to not visible, regardless of the other params.
  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kSentence, HandleVisibility::kNotVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kSentence, HandleVisibility::kVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kWord, HandleVisibility::kNotVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(
      TextGranularity::kWord, HandleVisibility::kVisible,
      ContextMenuVisibility::kNotVisible));
  EXPECT_FALSE(HasContextMenu());

  // Make sure the context menu is always visible when the
  // context_menu_visibility param is set to visible, regardless of the other
  // parameters.
  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kSentence,
                                            HandleVisibility::kNotVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_TRUE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kSentence,
                                            HandleVisibility::kVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_TRUE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kWord,
                                            HandleVisibility::kNotVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_TRUE(HasContextMenu());

  ResetAndPlaceCaret(text, selection_index);
  EXPECT_TRUE(Selection().SelectAroundCaret(TextGranularity::kWord,
                                            HandleVisibility::kVisible,
                                            ContextMenuVisibility::kVisible));
  EXPECT_TRUE(HasContextMenu());
}

TEST_F(FrameSelectionTest, GetSelectionRangeAroundCaret_Word) {
  Text* text = AppendTextNode("This is a sentence.");
  UpdateAllLifecyclePhasesForTest();

  // Beginning of a text: |This is a sentence.
  ResetAndPlaceCaret(text, strlen(""));
  EphemeralRange range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("This", PlainText(range));

  // Beginning of a word: This |is a sentence.
  ResetAndPlaceCaret(text, strlen("This "));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("is", PlainText(range));

  // Somewhere in a word: This is a s|entence.
  ResetAndPlaceCaret(text, strlen("This is a s"));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("sentence", PlainText(range));

  // End a word: This| is a sentence.
  ResetAndPlaceCaret(text, strlen("This"));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("This", PlainText(range));

  // End a word before punctuation: This is a sentence|.
  ResetAndPlaceCaret(text, strlen("This is a sentence"));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("sentence", PlainText(range));

  // End of text after punctuation (no selection): This is a sentence.|
  ResetAndPlaceCaret(text, strlen("This is a sentence."));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("", PlainText(range));

  // End of text without punctuation: This is a sentence|
  ResetAndPlaceCaret(text, strlen("This is a sentence"));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("sentence", PlainText(range));

  // After punctuation before whitespace (no selection): A word.| Another.
  text = AppendTextNode("A word. Another.");
  UpdateAllLifecyclePhasesForTest();
  ResetAndPlaceCaret(text, strlen("A word."));
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ("", PlainText(range));

  // Beginning of a symbol: Some emojis |😀 🍀.
  text = AppendTextNode(String::FromUtf8("Some emojis 😀 🍀."));
  UpdateAllLifecyclePhasesForTest();
  ResetAndPlaceCaret(text, String::FromUtf8("Some emojis ").length());
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ(String::FromUtf8(" 😀"), PlainText(range));

  // End of a symbol: Some emojis 😀| 🍀.
  ResetAndPlaceCaret(text, String::FromUtf8("Some emojis 😀").length());
  range = Selection().GetWordSelectionRangeAroundCaret();
  EXPECT_EQ(String::FromUtf8("😀"), PlainText(range));
}

TEST_F(FrameSelectionTest, GetSelectionRangeAroundCaret_Sentence) {
  Text* text = AppendTextNode(
      "This is the first sentence. This is the second sentence. This is the "
      "last sentence.");
  UpdateAllLifecyclePhasesForTest();

  // |This is the first sentence. This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen(""));
  EphemeralRange range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the first sentence.", PlainText(range));

  // This is the first sentence|. This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence"));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the first sentence.", PlainText(range));

  // TODO(crbug.com/1273856): This should only select one sentence.
  // This is the first sentence.| This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence."));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the first sentence. This is the second sentence.",
            PlainText(range));

  // TODO(crbug.com/1273856): This should only select one sentence.
  // This is the first sentence. |This is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence. "));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the first sentence. This is the second sentence.",
            PlainText(range));

  // This is the first sentence. Th|is is the second sentence. This is the last
  // sentence.
  ResetAndPlaceCaret(text, strlen("This is the first sentence. Th"));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the second sentence.", PlainText(range));

  // This is the first sentence. This is the second sentence. This is the last
  // sentence|.
  ResetAndPlaceCaret(text,
                     strlen("This is the first sentence. This is the second "
                            "sentence. This is the last sentence"));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the last sentence.", PlainText(range));

  // This is the first sentence. This is the second sentence. This is the last
  // sentence.|
  ResetAndPlaceCaret(text,
                     strlen("This is the first sentence. This is the second "
                            "sentence. This is the last sentence."));
  range = Selection().GetSelectionRangeAroundCaretForTesting(
      TextGranularity::kSentence);
  EXPECT_EQ("This is the last sentence.", PlainText(range));
}

TEST_F(FrameSelectionTest, ModifyExtendWithFlatTree) {
  SetBodyContent("<span id=host></span>one");
  SetShadowContent("two<slot></slot>", "host");
  Element* host = GetElementById("host");
  Node* const two = FlatTreeTraversal::FirstChild(*host);
  // Select "two" for selection in DOM tree
  // Select "twoone" for selection in Flat tree
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .Collapse(ToPositionInDomTree(PositionInFlatTree(host, 0)))
          .Extend(
              ToPositionInDomTree(PositionInFlatTree(GetDocument().body(), 2)))
          .Build(),
      SetSelectionOptions());
  Selection().Modify(SelectionModifyAlteration::kExtend,
                     SelectionModifyDirection::kForward, TextGranularity::kWord,
                     SetSelectionBy::kSystem);
  EXPECT_EQ(Position(two, 0), VisibleSelectionInDomTree().Start());
  EXPECT_EQ(Position(two, 3), VisibleSelectionInDomTree().End());
  EXPECT_EQ(PositionInFlatTree(two, 0),
            GetVisibleSelectionInFlatTree().Start());
  EXPECT_EQ(PositionInFlatTree(two, 3), GetVisibleSelectionInFlatTree().End());
}

TEST_F(FrameSelectionTest, ModifyWithUserTriggered) {
  SetBodyContent("<div id=sample>abc</div>");
  Element* sample = GetElementById("sample");
  const Position end_of_text(sample->firstChild(), 3);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(end_of_text).Build(),
      SetSelectionOptions());

  EXPECT_FALSE(Selection().Modify(
      SelectionModifyAlteration::kMove, SelectionModifyDirection::kForward,
      TextGranularity::kCharacter, SetSelectionBy::kSystem))
      << "Selection.modify() returns false for non-user-triggered call when "
         "selection isn't modified.";
  EXPECT_EQ(end_of_text, Selection().ComputeVisibleSelectionInDomTree().Start())
      << "Selection isn't modified";

  EXPECT_TRUE(Selection().Modify(
      SelectionModifyAlteration::kMove, SelectionModifyDirection::kForward,
      TextGranularity::kCharacter, SetSelectionBy::kUser))
      << "Selection.modify() returns true for user-triggered call";
  EXPECT_EQ(end_of_text, Selection().ComputeVisibleSelectionInDomTree().Start())
      << "Selection isn't modified";
}

TEST_F(FrameSelectionTest, MoveRangeSelectionTest) {
  // "Foo Bar Baz,"
  Text* text = AppendTextNode("Foo Bar Baz,");
  UpdateAllLifecyclePhasesForTest();

  // Itinitializes with "Foo B|a>r Baz," (| means start and > means end).
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(text, 5), Position(text, 6))
          .Build(),
      SetSelectionOptions());
  EXPECT_EQ_SELECTED_TEXT("a");

  // "Foo B|ar B>az," with the Character granularity.
  MoveRangeSelectionInternal(Position(text, 5), Position(text, 9),
                             TextGranularity::kCharacter);
  EXPECT_EQ_SELECTED_TEXT("ar B");
  // "Foo B|ar B>az," with the Word granularity.
  MoveRangeSelectionInternal(Position(text, 5), Position(text, 9),
                             TextGranularity::kWord);
  EXPECT_EQ_SELECTED_TEXT("Bar Baz");
  // "Fo<o B|ar Baz," with the Character granularity.
  MoveRangeSelectionInternal(Position(text, 5), Position(text, 2),
                             TextGranularity::kCharacter);
  EXPECT_EQ_SELECTED_TEXT("o B");
  // "Fo<o B|ar Baz," with the Word granularity.
  MoveRangeSelectionInternal(Position(text, 5), Position(text, 2),
                             TextGranularity::kWord);
  EXPECT_EQ_SELECTED_TEXT("Foo Bar");
}

TEST_F(FrameSelectionTest, MoveRangeSelectionNoLiveness) {
  SetBodyContent("<span id=sample>xyz</span>");
  Element* const sample = GetElementById("sample");
  // Select as: <span id=sample>^xyz|</span>
  MoveRangeSelectionInternal(Position(sample->firstChild(), 1),
                             Position(sample->firstChild(), 1),
                             TextGranularity::kWord);
  EXPECT_EQ("xyz", Selection().SelectedText());
  sample->insertBefore(Text::Create(GetDocument(), "abc"),
                       sample->firstChild());
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  const VisibleSelection& selection =
      Selection().ComputeVisibleSelectionInDomTree();
  // Inserting "abc" before "xyz" should not affect to selection.
  EXPECT_EQ(Position(sample->lastChild(), 0), selection.Start());
  EXPECT_EQ(Position(sample->lastChild(), 3), selection.End());
  EXPECT_EQ("xyz", Selection().SelectedText());
  EXPECT_EQ("abcxyz", sample->innerText());
}

// For http://crbug.com/695317
TEST_F(FrameSelectionTest, SelectAllWithInputElement) {
  SetBodyContent("<input>123");
  Element* const input = QuerySelector("input");
  Node* const last_child = GetDocument().body()->lastChild();
  Selection().SelectAll();
  const SelectionInDomTree& result_in_dom_tree =
      Selection().ComputeVisibleSelectionInDomTree().AsSelection();
  const SelectionInFlatTree& result_in_flat_tree =
      Selection().ComputeVisibleSelectionInFlatTree().AsSelection();
  EXPECT_EQ(SelectionInDomTree::Builder(result_in_dom_tree)
                .Collapse(Position::BeforeNode(*input))
                .Extend(Position(last_child, 3))
                .Build(),
            result_in_dom_tree);
  EXPECT_EQ(SelectionInFlatTree::Builder(result_in_flat_tree)
                .Collapse(PositionInFlatTree::BeforeNode(*input))
                .Extend(PositionInFlatTree(last_child, 3))
                .Build(),
            result_in_flat_tree);
}

TEST_F(FrameSelectionTest, SelectAllWithUnselectableRoot) {
  Element* select = GetDocument().CreateRawElement(html_names::kSelectTag);
  GetDocument().ReplaceChild(select, GetDocument().documentElement());
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  Selection().SelectAll();
  EXPECT_TRUE(Selection().ComputeVisibleSelectionInDomTree().IsNone())
      << "Nothing should be selected if the "
         "content of the documentElement is not "
         "selctable.";
}

TEST_F(FrameSelectionTest, SelectAllPreservesHandle) {
  SetBodyContent("<div id=sample>abc</div>");
  Element* sample = GetElementById("sample");
  const Position end_of_text(sample->firstChild(), 3);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(end_of_text).Build(),
      SetSelectionOptions());
  EXPECT_FALSE(Selection().IsHandleVisible());
  Selection().SelectAll();
  EXPECT_FALSE(Selection().IsHandleVisible())
      << "If handles weren't present before "
         "selectAll. Then they shouldn't be present "
         "after it.";

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(end_of_text).Build(),
      SetSelectionOptions::Builder()
          .SetShouldCloseTyping(true)
          .SetShouldClearTypingStyle(true)
          .SetShouldShowHandle(true)
          .Build());
  EXPECT_TRUE(Selection().IsHandleVisible());
  Selection().SelectAll();
  EXPECT_TRUE(Selection().IsHandleVisible())
      << "If handles were present before "
         "selectAll. Then they should be present "
         "after it.";
}

TEST_F(FrameSelectionTest, BoldCommandPreservesHandle) {
  SetBodyContent("<div id=sample contenteditable>abc</div>");
  Element* sample = GetElementById("sample");
  const Position end_of_text(sample->firstChild(), 3);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(end_of_text).Build(),
      SetSelectionOptions());
  EXPECT_FALSE(Selection().IsHandleVisible());
  Selection().SelectAll();
  GetDocument().execCommand("bold", false, "", ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(Selection().IsHandleVisible())
      << "If handles weren't present before "
         "bold command. Then they shouldn't "
         "be present after it.";

  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(end_of_text).Build(),
      SetSelectionOptions::Builder()
          .SetShouldCloseTyping(true)
          .SetShouldClearTypingStyle(true)
          .SetShouldShowHandle(true)
          .Build());
  EXPECT_TRUE(Selection().IsHandleVisible());
  Selection().SelectAll();
  GetDocument().execCommand("bold", false, "", ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(Selection().IsHandleVisible())
      << "If handles were present before "
         "bold command. Then they should "
         "be present after it.";
}

TEST_F(FrameSelectionTest, SelectionOnRangeHidesHandles) {
  Text* text = AppendTextNode("Hello, World!");
  UpdateAllLifecyclePhasesForTest();
  Selection().SetSelection(SelectionInDomTree::Builder()
                               .SetBaseAndExtent(EphemeralRange(
                                   Position(text, 0), Position(text, 12)))
                               .Build(),
                           SetSelectionOptions());

  EXPECT_FALSE(Selection().IsHandleVisible())
      << "After SetSelection on Range, handles shouldn't be present.";

  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(text, 0), Position(text, 5))
          .Build(),
      SetSelectionOptions::Builder()
          .SetShouldCloseTyping(true)
          .SetShouldClearTypingStyle(true)
          .SetShouldShowHandle(true)
          .Build());

  Selection().SetSelection(SelectionInDomTree::Builder()
                               .SetBaseAndExtent(EphemeralRange(
                                   Position(text, 0), Position(text, 12)))
                               .Build(),
                           SetSelectionOptions());

  EXPECT_FALSE(Selection().IsHandleVisible())
      << "After SetSelection on Range, handles shouldn't be present.";
}

// Regression test for crbug.com/702756
// Test case excerpted from editing/undo/redo_correct_selection.html
TEST_F(FrameSelectionTest, SelectInvalidPositionInFlatTreeDoesntCrash) {
  SetBodyContent("foo<option><select></select></option>");
  Element* body = GetDocument().body();
  Element* select = QuerySelector("select");
  Node* foo = body->firstChild();
  Selection().SetSelection(SelectionInDomTree::Builder()
                               .Collapse(Position(body, 0))
                               // SELECT@AfterAnchor is invalid in flat tree.
                               .Extend(Position::AfterNode(*select))
                               .Build(),
                           SetSelectionOptions());
  // Should not crash inside.
  const VisibleSelectionInFlatTree& selection =
      Selection().ComputeVisibleSelectionInFlatTree();

  // This only records the current behavior. It might be changed in the future.
  EXPECT_EQ(PositionInFlatTree(foo, 0), selection.Anchor());
  EXPECT_NE(PositionInFlatTree(foo, 0), selection.Focus());
}

TEST_F(FrameSelectionTest, CaretInShadowTree) {
  SetBodyContent("<p id=host></p>bar");
  ShadowRoot* shadow_root =
      SetShadowContent("<div contenteditable id='ce'>foo</div>", "host");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = shadow_root->getElementById(AtomicString("ce"));
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  ce->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Caret is now hidden.
}

TEST_F(FrameSelectionTest, CaretInTextControl) {
  SetBodyContent("<input id='field'>");  // <input> hosts a shadow tree.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  field->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Caret is now hidden.
}

TEST_F(FrameSelectionTest, SelectionInReadonlyTextControl) {
  SetBodyContent("<input id='field' readonly value='click me'>");
  auto* const field = To<HTMLInputElement>(GetElementById("field"));

  field->Focus();
  field->select();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  field->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, SelectionInUnfocusedReadonlyTextControl) {
  // Mimics a double-click landing inside a `pointer-events: none` readonly
  // input: the selection is placed inside the control's inner editor without
  // the control ever being focused. The control does not own the selection
  // (its cached range is empty), so the selection stays visible.
  SetBodyContent(
      "<input id='field' readonly value='hello world' "
      "style='pointer-events:none'>");
  auto* const field = To<HTMLInputElement>(GetElementById("field"));
  Element* const inner = field->InnerEditorElement();
  ASSERT_TRUE(inner);

  Selection().SetSelection(
      SelectionInDomTree::Builder().SelectAllChildren(*inner).Build(),
      SetSelectionOptions());

  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_EQ(nullptr, GetDocument().FocusedElement());
  EXPECT_EQ(0u, field->selectionStart());
  EXPECT_EQ(0u, field->selectionEnd());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, SelectionOutsideTextControlKeepsFocus) {
  SetBodyContent("<div id='text'>hello</div><input id='field' readonly>");
  Element* const text = GetElementById("text");
  Selection().SetSelection(
      SelectionInDomTree::Builder().SelectAllChildren(*text).Build(),
      SetSelectionOptions());

  // A selection that is not inside any text control keeps being painted when
  // no element is focused.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, RangeInShadowTree) {
  SetBodyContent("<p id='host'></p>");
  ShadowRoot* shadow_root = SetShadowContent("hey", "host");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Node* text_node = shadow_root->firstChild();
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(text_node, 0), Position(text_node, 3))
          .Build(),
      SetSelectionOptions());
  EXPECT_EQ_SELECTED_TEXT("hey");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  GetDocument().body()->Focus();  // Move focus to document body.
  EXPECT_EQ_SELECTED_TEXT("hey");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, RangeInTextControl) {
  SetBodyContent("<input id='field' value='hola'>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  field->blur();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

// crbug.com/692898
TEST_F(FrameSelectionTest, FocusingLinkHidesCaretInTextControl) {
  SetBodyContent(
      "<input id='field'>"
      "<a href='www' id='alink'>link</a>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

// crbug.com/692898
TEST_F(FrameSelectionTest, FocusingLinkHidesRangeInTextControl) {
  SetBodyContent(
      "<input id='field' value='hola'>"
      "<a href='www' id='alink'>link</a>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, FocusingButtonHidesRangeInReadOnlyTextControl) {
  SetBodyContent(
      "<textarea readonly>Berlin</textarea>"
      "<input type='submit' value='Submit'>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const textarea = QuerySelector("textarea");
  textarea->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const submit = QuerySelector("input");
  submit->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, FocusingButtonHidesRangeInDisabledTextControl) {
  SetBodyContent(
      "<textarea disabled>Berlin</textarea>"
      "<input type='submit' value='Submit'>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const textarea = QuerySelector("textarea");
  textarea->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());

  // We use a double click to create the selection [Berlin].
  // FrameSelection::SelectAll (= textarea.select() in JavaScript) would have
  // been shorter, but currently that doesn't work on a *disabled* text control.
  const gfx::Rect elem_bounds = textarea->BoundsInWidget();
  WebMouseEvent double_click(WebMouseEvent::Type::kMouseDown, 0,
                             WebInputEvent::GetStaticTimeStampForTests());
  double_click.SetPositionInWidget(elem_bounds.x(), elem_bounds.y());
  double_click.SetPositionInScreen(elem_bounds.x(), elem_bounds.y());
  double_click.button = WebMouseEvent::Button::kLeft;
  double_click.click_count = 2;
  double_click.SetFrameScale(1);

  GetFrame().GetEventHandler().HandleMousePressEvent(double_click);
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const submit = QuerySelector("input");
  submit->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

// crbug.com/713051
TEST_F(FrameSelectionTest, FocusingNonEditableParentHidesCaretInTextControl) {
  SetBodyContent(
      "<div tabindex='-1' id='parent'>"
      "  <input id='field'>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  // Here the selection belongs to <input>'s shadow tree and that tree has a
  // non-editable parent that is focused.
  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Focus is outside <input>
                                        // so caret should not be visible.

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Caret is still hidden.
}

// crbug.com/713051
TEST_F(FrameSelectionTest, FocusingNonEditableParentHidesRangeInTextControl) {
  SetBodyContent(
      "<div tabindex='-1' id='parent'>"
      "  <input id='field' value='hola'>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const field = GetElementById("field");
  field->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  // Here the selection belongs to <input>'s shadow tree and that tree has a
  // non-editable parent that is focused.
  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Focus is outside <input>
                                        // so range should not be visible.

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Range is still hidden.
}

TEST_F(FrameSelectionTest, CaretInEditableDiv) {
  SetBodyContent("<div contenteditable id='ce'>blabla</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  ce->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Caret is now hidden.
}

TEST_F(FrameSelectionTest, RangeInEditableDiv) {
  SetBodyContent("<div contenteditable id='ce'>blabla</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  ce->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Range is still visible.
}

TEST_F(FrameSelectionTest, RangeInEditableDivInShadowTree) {
  SetBodyContent("<p id='host'></p>");
  ShadowRoot* shadow_root =
      SetShadowContent("<div id='ce' contenteditable>foo</div>", "host");

  Element* const ce = shadow_root->getElementById(AtomicString("ce"));
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  ce->blur();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Range is still visible.
}

TEST_F(FrameSelectionTest, FocusingLinkHidesCaretInContentEditable) {
  SetBodyContent(
      "<div contenteditable id='ce'>blabla</div>"
      "<a href='www' id='alink'>link</a>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, FocusingLinkKeepsRangeInContentEditable) {
  SetBodyContent(
      "<div contenteditable id='ce'>blabla</div>"
      "<a href='www' id='alink'>link</a>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());
}

TEST_F(FrameSelectionTest, FocusingEditableParentKeepsEditableCaret) {
  SetBodyContent(
      "<div contenteditable tabindex='-1' id='parent'>"
      "<div contenteditable id='ce'>blabla</div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  // TODO(editing-dev): Blink should be able to focus the inner <div>.
  //  Element* const ce = GetElementById("ce");
  //  ce->Focus();
  //  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  //  EXPECT_FALSE(Selection().IsHidden());

  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Focus is within editing boundary,
                                         // caret should be visible.

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Focus is outside editing boundary
                                        // so caret should be hidden.
}

TEST_F(FrameSelectionTest, FocusingEditableParentKeepsEditableRange) {
  SetBodyContent(
      "<div contenteditable tabindex='-1' id='parent'>"
      "<div contenteditable id='ce'>blabla</div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  // TODO(editing-dev): Blink should be able to focus the inner <div>.
  //  Element* const ce = GetElementById("ce");
  //  ce->Focus();
  //  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  //  EXPECT_FALSE(Selection().IsHidden());

  //  Selection().SelectAll();
  //  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  //  EXPECT_FALSE(Selection().IsHidden());

  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Focus is within editing boundary,
                                         // range should be visible.

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Focus is outside editing boundary
                                         // but range should still be visible.
}

TEST_F(FrameSelectionTest, FocusingNonEditableParentHidesEditableCaret) {
  SetBodyContent(
      "<div tabindex='-1' id='parent'>"
      "<div contenteditable id='ce'>blabla</div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  // Here the selection belongs to <div>'s shadow tree and that tree has a
  // non-editable parent that is focused.
  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Focus is outside editing boundary
                                        // so caret should be hidden.

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());  // Caret is still hidden.
}

TEST_F(FrameSelectionTest, FocusingNonEditableParentKeepsEditableRange) {
  SetBodyContent(
      "<div tabindex='-1' id='parent'>"
      "<div contenteditable id='ce'>blabla</div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const ce = GetElementById("ce");
  ce->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Selection().SelectAll();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  // Here the selection belongs to <div>'s shadow tree and that tree has a
  // non-editable parent that is focused.
  Element* const parent = GetElementById("parent");
  parent->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Focus is outside editing boundary
                                         // but range should still be visible.

  parent->blur();  // Move focus to document body.
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Range is still visible.
}

// crbug.com/707143
TEST_F(FrameSelectionTest, RangeContainsFocus) {
  SetBodyContent(
      "<div>"
      "  <div>"
      "    <span id='start'>start</span>"
      "  </div>"
      "  <a href='www' id='alink'>link</a>"
      "  <div>line 1</div>"
      "  <div>line 2</div>"
      "  <div>line 3</div>"
      "  <div>line 4</div>"
      "  <span id='end'>end</span>"
      "  <div></div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const start = GetElementById("start");
  Element* const end = GetElementById("end");
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(start, 0), Position(end, 1))
          .Build(),
      SetSelectionOptions());
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Range still visible.
}

// crbug.com/707143
TEST_F(FrameSelectionTest, RangeOutsideFocus) {
  // Here the selection sits on a sub tree that hasn't the focused element.
  // This test case is the reason why we separate FrameSelection::HasFocus() and
  // FrameSelection::IsHidden(). Even when the selection's DOM nodes are
  // completely disconnected from the focused node, we still want the selection
  // to be visible (not hidden).
  SetBodyContent(
      "<a href='www' id='alink'>link</a>"
      "<div>"
      "  <div>"
      "    <span id='start'>start</span>"
      "  </div>"
      "  <div>line 1</div>"
      "  <div>line 2</div>"
      "  <div>line 3</div>"
      "  <div>line 4</div>"
      "  <span id='end'>end</span>"
      "  <div></div>"
      "</div>");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_TRUE(Selection().IsHidden());

  Element* const start = GetElementById("start");
  Element* const end = GetElementById("end");
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(start, 0), Position(end, 1))
          .Build(),
      SetSelectionOptions());
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_TRUE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());

  Element* const alink = GetElementById("alink");
  alink->Focus();
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsRange());
  EXPECT_FALSE(Selection().SelectionHasFocus());
  EXPECT_FALSE(Selection().IsHidden());  // Range still visible.
}

// crbug.com/725457
TEST_F(FrameSelectionTest, InconsistentVisibleSelectionNoCrash) {
  SetBodyContent("foo<div id=host><span id=anchor>bar</span></div>baz");
  SetShadowContent("shadow", "host");

  Element* anchor = GetElementById("anchor");

  // |start| and |end| are valid Positions in DOM tree, but do not participate
  // in flat tree. They should be canonicalized to null VisiblePositions, but
  // are currently not. See crbug.com/729636 for details.
  const Position& start = Position::BeforeNode(*anchor);
  const Position& end = Position::AfterNode(*anchor);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(start).Extend(end).Build(),
      SetSelectionOptions());

  // Shouldn't crash inside.
  EXPECT_FALSE(Selection().SelectionHasFocus());
}

TEST_F(FrameSelectionTest, SelectionBounds) {
  SetBodyContent(
      "<style>"
      "  * { margin: 0; } "
      "  html, body { height: 2000px; }"
      "  div {"
      "    width: 20px;"
      "    height: 1000px;"
      "    font-size: 30px;"
      "    overflow: hidden;"
      "    margin-top: 2px;"
      "  }"
      "</style>"
      "<div>"
      "  a<br>b<br>c<br>d<br>e<br>f<br>g<br>h<br>i<br>j<br>k<br>l<br>m<br>n<br>"
      "  a<br>b<br>c<br>d<br>e<br>f<br>g<br>h<br>i<br>j<br>k<br>l<br>m<br>n<br>"
      "  a<br>b<br>c<br>d<br>e<br>f<br>g<br>h<br>i<br>j<br>k<br>l<br>m<br>n<br>"
      "</div>");
  Selection().SelectAll();

  const int node_width = 20;
  const int node_height = 1000;
  const int node_margin_top = 2;
  // The top of the node should be visible but the bottom should be outside
  // by the viewport. The unclipped selection bounds should not be clipped.
  EXPECT_EQ(PhysicalRect(0, node_margin_top, node_width, node_height),
            Selection().AbsoluteUnclippedBounds());

  // Scroll 500px down so the top of the node is outside the viewport and the
  // bottom is visible. The unclipped selection bounds should not be clipped.
  const int scroll_offset = 500;
  LocalFrameView* frame_view = GetDocument().View();
  frame_view->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, scroll_offset), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);
  EXPECT_EQ(PhysicalRect(0, node_margin_top, node_width, node_height),
            frame_view->FrameToDocument(Selection().AbsoluteUnclippedBounds()));

  // Adjust the page scale factor which changes the selection bounds as seen
  // through the viewport. The unclipped selection bounds should not be clipped.
  const int page_scale_factor = 2;
  GetPage().SetPageScaleFactor(page_scale_factor);
  EXPECT_EQ(PhysicalRect(0, node_margin_top, node_width, node_height),
            frame_view->FrameToDocument(Selection().AbsoluteUnclippedBounds()));
}

TEST_F(FrameSelectionTest, AbosluteSelectionBoundsAfterScroll) {
  SetBodyContent(
      "<style>"
      "  html, body { height: 2000px; }"
      "</style>"
      "<div style='height:1000px;'>"
      "  <p style='margin-top:100px; font-size:30px'>text</p>"
      "</div>");
  Selection().SelectAll();

  gfx::Rect initial_anchor, initial_focus;
  Selection().ComputeAbsoluteBounds(initial_anchor, initial_focus);

  // Scroll 50px down.
  const int scroll_offset = 50;
  GetDocument().View()->LayoutViewport()->SetScrollOffset(
      ScrollOffset(0, scroll_offset), mojom::blink::ScrollType::kProgrammatic,
      cc::ScrollSourceType::kNone);

  // Check absolute selection bounds are updated.
  gfx::Rect anchor_after_scroll, focus_after_scroll;
  Selection().ComputeAbsoluteBounds(anchor_after_scroll, focus_after_scroll);
  EXPECT_EQ(anchor_after_scroll,
            initial_anchor - gfx::Vector2d(0, scroll_offset));
  EXPECT_EQ(focus_after_scroll,
            initial_focus - gfx::Vector2d(0, scroll_offset));
}

TEST_F(FrameSelectionTest, SelectionContainsBidiBoundary) {
  InsertStyleElement("div{font:10px/10px Ahem}");
  // Rendered as abcFED
  Selection().SetSelection(
      SetSelectionTextToBody("<div dir=ltr>^abc<bdo dir=trl>DEF|</bdo></div>"),
      SetSelectionOptions());

  // Check the right half of 'c'
  const PhysicalOffset c_right(35, 13);
  EXPECT_TRUE(Selection().Contains(c_right));

  // Check the left half of "F"
  const PhysicalOffset f_left(45, 13);
  EXPECT_TRUE(Selection().Contains(f_left));
}

// This is a regression test for https://crbug.com/927394 where 'copy' operation
// stopped copying content from inside text controls.
// Note that this is a non-standard behavior.
TEST_F(FrameSelectionTest, SelectedTextForClipboardEntersTextControls) {
  Selection().SetSelection(
      SetSelectionTextToBody("^foo<input value=\"bar\">baz|"),
      SetSelectionOptions());
  EXPECT_EQ("foo\nbar\nbaz", Selection().SelectedTextForClipboard());
}

class FrameSelectionAutofillPreviewTest
    : public FrameSelectionTest,
      public testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FrameSelectionAutofillPreviewTest,
                         testing::Bool());

TEST_P(FrameSelectionAutofillPreviewTest,
       ClipboardAndDragExcludeSelectAutofillPreview) {
  Selection().SetSelection(
      SetSelectionTextToBody(
          "<div contenteditable style='user-select: text !important; "
          "-webkit-user-modify: read-write !important'>"
          "<div>^before</div><input id='input' value='accepted'>"
          "<select id='select'><option value='1'>One</option>"
          "<option value='2'>Two</option></select><div>after|</div></div>"),
      SetSelectionOptions());
  auto* select = To<HTMLSelectElement>(GetElementById("select"));
  if (GetParam()) {
    select->setAttribute(html_names::kSizeAttr, AtomicString("2"));
  }
  auto* input = To<HTMLInputElement>(GetElementById("input"));
  input->SetAutofillState(WebAutofillState::kAutofilled);
  UpdateAllLifecyclePhasesForTest();
  const String clipboard_text = Selection().SelectedTextForClipboard();
  ASSERT_TRUE(clipboard_text.contains("before"));
  ASSERT_TRUE(clipboard_text.contains("accepted"));
  ASSERT_TRUE(clipboard_text.contains("One"));
  ASSERT_TRUE(clipboard_text.contains("after"));
  DataTransfer* data_transfer = DataTransfer::Create(
      DataTransfer::kDragAndDrop, DataTransferAccessPolicy::kWritable,
      DataObject::Create());
  data_transfer->WriteSelection(Selection());
  const String drag_text = data_transfer->getData("text/plain");

  select->SetSuggestedValue("2");
  ASSERT_TRUE(select->IsPreviewed());
  ASSERT_EQ("1", select->Value());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  Element* popover = select->GetAutofillPreviewElement();
  ASSERT_TRUE(popover);
  ASSERT_TRUE(popover->GetLayoutObject());
  ASSERT_EQ("Two", popover->textContent());

  EXPECT_EQ(clipboard_text, Selection().SelectedTextForClipboard());
  data_transfer->WriteSelection(Selection());
  EXPECT_EQ(drag_text, data_transfer->getData("text/plain"));
}

// Parameterized on whether date/time inputs use the multiple fields UI or the
// chooser-only UI. Both render a previewed value as text in the UA shadow tree.
class FrameSelectionTemporalAutofillPreviewTest
    : public FrameSelectionTest,
      public testing::WithParamInterface<bool> {
 public:
  FrameSelectionTemporalAutofillPreviewTest()
      : multiple_fields_ui_(GetParam()) {}

 private:
  ScopedInputMultipleFieldsUIForTest multiple_fields_ui_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         FrameSelectionTemporalAutofillPreviewTest,
                         testing::Bool());

TEST_P(FrameSelectionTemporalAutofillPreviewTest,
       ClipboardAndDragExcludeTemporalInputAutofillPreview) {
  // Author styles must not be able to make the preview selectable again.
  InsertStyleElement(
      "input::-webkit-datetime-edit,"
      "input::-webkit-datetime-edit-fields-wrapper,"
      "input::-webkit-datetime-edit-day-field,"
      "input::-webkit-datetime-edit-month-field,"
      "input::-webkit-datetime-edit-year-field,"
      "input::-webkit-datetime-edit-text,"
      "input::-webkit-date-and-time-value {"
      "  user-select: text !important;"
      "  -webkit-user-modify: read-write !important;"
      "}");
  Selection().SetSelection(
      SetSelectionTextToBody(
          "<div contenteditable style='user-select: text !important; "
          "-webkit-user-modify: read-write !important'>"
          "<div>^before</div><input id='accepted' type='month' value='2030-01'>"
          "<input id='month' type='month'><input id='date' type='date'>"
          "<div>after|</div></div>"),
      SetSelectionOptions());
  To<HTMLInputElement>(GetElementById("accepted"))
      ->SetAutofillState(WebAutofillState::kAutofilled);
  auto* month = To<HTMLInputElement>(GetElementById("month"));
  auto* date = To<HTMLInputElement>(GetElementById("date"));
  month->SetSuggestedValue("2038-09");
  date->SetSuggestedValue("2039-10-17");
  ASSERT_TRUE(month->IsPreviewed());
  ASSERT_TRUE(date->IsPreviewed());
  ASSERT_TRUE(month->Value().empty());
  ASSERT_TRUE(date->Value().empty());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(month->UserAgentShadowRoot()->textContent().contains("2038"));
  ASSERT_TRUE(date->UserAgentShadowRoot()->textContent().contains("2039"));

  const String clipboard_text = Selection().SelectedTextForClipboard();
  EXPECT_TRUE(clipboard_text.contains("before"));
  EXPECT_TRUE(clipboard_text.contains("2030"));
  EXPECT_TRUE(clipboard_text.contains("after"));
  EXPECT_FALSE(clipboard_text.contains("2038"));
  EXPECT_FALSE(clipboard_text.contains("2039"));

  DataTransfer* data_transfer = DataTransfer::Create(
      DataTransfer::kDragAndDrop, DataTransferAccessPolicy::kWritable,
      DataObject::Create());
  data_transfer->WriteSelection(Selection());
  const String drag_text = data_transfer->getData("text/plain");
  EXPECT_TRUE(drag_text.contains("2030"));
  EXPECT_FALSE(drag_text.contains("2038"));
  EXPECT_FALSE(drag_text.contains("2039"));
}

TEST_F(FrameSelectionTest, HasVisibleText) {
  Selection().SetSelection(
      SetSelectionTextToBody("<div contenteditable>^foo|</div>"),
      SetSelectionOptions());
  EXPECT_FALSE(VisibleSelectionInDomTree().IsNone());
  EXPECT_TRUE(Selection().HasVisibleText());
  EXPECT_EQ_SELECTED_TEXT("foo");
}

TEST_F(FrameSelectionTest, HasVisibleTextWithInput) {
  // File
  Selection().SetSelection(SetSelectionTextToBody("^<input type=file>|"),
                           SetSelectionOptions());
  EXPECT_FALSE(VisibleSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().HasVisibleText());
  // Checkbox
  Selection().SetSelection(SetSelectionTextToBody("^<input type=checkbox>|"),
                           SetSelectionOptions());
  EXPECT_FALSE(VisibleSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().HasVisibleText());
  // Radio
  Selection().SetSelection(SetSelectionTextToBody("^<input type=radio>|"),
                           SetSelectionOptions());
  EXPECT_FALSE(VisibleSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().HasVisibleText());
  // Date
  Selection().SetSelection(SetSelectionTextToBody("^<input type=date>|"),
                           SetSelectionOptions());
  EXPECT_FALSE(VisibleSelectionInDomTree().IsNone());
  EXPECT_FALSE(Selection().HasVisibleText());
}

TEST_F(FrameSelectionTest, HasVisibleTextInShadowTree) {
  SetBodyContent("<p id='host'></p>");
  ShadowRoot* shadow_root = SetShadowContent("foo", "host");
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsNone());

  Node* text_node = shadow_root->firstChild();
  Selection().SetSelection(
      SelectionInDomTree::Builder()
          .SetBaseAndExtent(Position(text_node, 0), Position(text_node, 3))
          .Build(),
      SetSelectionOptions());
  EXPECT_FALSE(Selection().GetSelectionInDomTree().IsNone());
  EXPECT_TRUE(Selection().HasVisibleText());
  EXPECT_EQ_SELECTED_TEXT("foo");
}

// For https://crbug.com/1177295
TEST_F(FrameSelectionTest, PositionDisconnectedInFlatTree) {
  SetBodyContent("<div id=host>x</div>y");
  SetShadowContent("", "host");
  Element* host = GetElementById("host");
  Node* text = host->firstChild();
  Position positions[] = {
      Position::BeforeNode(*host),         Position::FirstPositionInNode(*host),
      Position::LastPositionInNode(*host), Position::AfterNode(*host),
      Position::BeforeNode(*text),         Position::FirstPositionInNode(*text),
      Position::LastPositionInNode(*text), Position::AfterNode(*text)};
  for (const Position& base : positions) {
    EXPECT_TRUE(base.IsConnected());
    bool flat_base_is_connected = ToPositionInFlatTree(base).IsConnected();
    EXPECT_EQ(base.AnchorNode() == host, flat_base_is_connected);
    for (const Position& extent : positions) {
      const SelectionInDomTree& selection =
          SelectionInDomTree::Builder().SetBaseAndExtent(base, extent).Build();
      Selection().SetSelection(selection, SetSelectionOptions());
      EXPECT_TRUE(extent.IsConnected());
      bool flat_extent_is_connected =
          ToPositionInFlatTree(selection.Focus()).IsConnected();
      EXPECT_EQ(flat_base_is_connected || flat_extent_is_connected
                    ? "<div id=\"host\"></div>|y"
                    : "<div id=\"host\"></div>y",
                GetSelectionTextInFlatTreeFromBody(
                    GetVisibleSelectionInFlatTree().AsSelection()));
    }
  }
}

TEST_F(FrameSelectionTest, PaintCaretRecordsSelectionWithNoSelectionHandles) {
  Text* text = AppendTextNode("Hello, World!");
  UpdateAllLifecyclePhasesForTest();

  GetDocument().body()->setContentEditable("true", ASSERT_NO_EXCEPTION);
  GetDocument().body()->Focus();
  EXPECT_TRUE(GetDocument().body()->IsFocused());

  Selection().SetCaretEnabled(true);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(text, 0)).Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(Selection().ComputeVisibleSelectionInDomTree().IsCaret());
  EXPECT_TRUE(Selection().ShouldPaintCaret(
      *To<LayoutBlock>(GetDocument().body()->GetLayoutObject())));

  PaintController paint_controller;
  {
    GraphicsContext context(paint_controller);
    paint_controller.UpdateCurrentPaintChunkProperties(
        root_paint_chunk_id_, *root_paint_property_client_,
        PropertyTreeState::Root());
    Selection().PaintCaret(context, PhysicalOffset());
  }
  auto& paint_artifact = paint_controller.CommitNewDisplayItems();

  const PaintChunk& chunk = paint_artifact.GetPaintChunks()[0];
  EXPECT_THAT(chunk.layer_selection_data, Not(IsNull()));
  LayerSelectionData* selection_data = chunk.layer_selection_data;
  EXPECT_TRUE(selection_data->start.has_value());
  EXPECT_EQ(gfx::SelectionBound::HIDDEN, selection_data->start->type);
  EXPECT_TRUE(selection_data->end.has_value());
  EXPECT_EQ(gfx::SelectionBound::HIDDEN, selection_data->end->type);
}

// crbug.com/570740320
TEST_F(FrameSelectionTest, PaintCaretDoesNotUpdateStyleAndLayout) {
  Text* text = AppendTextNode("Hello, World!");
  UpdateAllLifecyclePhasesForTest();

  GetDocument().body()->setContentEditable("true", ASSERT_NO_EXCEPTION);
  GetDocument().body()->Focus();
  Selection().SetCaretEnabled(true);
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(text, 0)).Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(Selection().ShouldPaintCaret(
      *To<LayoutBlock>(GetDocument().body()->GetLayoutObject())));

  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kColor, "red");
  ASSERT_TRUE(GetDocument().NeedsLayoutTreeUpdate());

  PaintController paint_controller;
  {
    GraphicsContext context(paint_controller);
    paint_controller.UpdateCurrentPaintChunkProperties(
        root_paint_chunk_id_, *root_paint_property_client_,
        PropertyTreeState::Root());
    Selection().PaintCaret(context, PhysicalOffset());
  }
  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
}

// ===========================================================================
// Bidi state persistence in FrameSelection::Modify()
// Tests the affinity override branch that adjusts selection affinity
// based on bidi level transitions for correct caret rendering at bidi
// boundaries.
// ===========================================================================

class FrameSelectionBidiTest : public FrameSelectionTest {
 protected:
  FrameSelectionBidiTest() = default;

 private:
  ScopedBidiCaretAffinityForTest scoped_bidi_caret_affinity_{true};
  ScopedBidiVisualOrderCaretMovementForTest scoped_feature_{true};
};

TEST_F(FrameSelectionBidiTest, ModifyOverridesAffinityAtBidiBoundary) {
  // Tests the branch in FrameSelection::Modify() that overrides affinity
  // based on bidi level transitions. The code under test:
  //   - Level transition (entering/exiting bidi run) → kDownstream
  //   - Same level, LTR (even) → kUpstream
  //   - Same level, RTL (odd) → kDownstream
  //
  // Hebrew text followed by "abc" in an LTR paragraph.
  // Visual order: [ג ב א] [a b c]
  // Moving right from the start visually traverses through the RTL run
  // then into the LTR run, crossing a bidi boundary.
  SetBodyContent(
      "<p>"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג (Hebrew, RTL)
      "abc</p>");
  Node* text_node = GetDocument().body()->firstChild()->firstChild();
  Selection().SetSelection(
      SelectionInDomTree::Builder().Collapse(Position(text_node, 0)).Build(),
      SetSelectionOptions());
  UpdateAllLifecyclePhasesForTest();

  // Move right through the text, recording bidi levels and affinities.
  // We expect to find both same-level moves and a level transition.
  bool found_same_level_move = false;
  bool found_level_transition = false;
  std::optional<UBiDiLevel> prev_level;

  for (int i = 0; i < 10; ++i) {
    Selection().Modify(SelectionModifyAlteration::kMove,
                       SelectionModifyDirection::kRight,
                       TextGranularity::kCharacter, SetSelectionBy::kUser);
    auto level = Selection().CaretBidiLevel();
    if (!level.has_value()) {
      prev_level = level;
      continue;
    }

    TextAffinity affinity = Selection().GetSelectionInDomTree().Affinity();
    if (prev_level.has_value() && *level == *prev_level) {
      // Same level: LTR (even) → kUpstream, RTL (odd) → kDownstream.
      found_same_level_move = true;
      if (!(*level & 1)) {
        EXPECT_EQ(TextAffinity::kUpstream, affinity)
            << "Same LTR level should use kUpstream";
      } else {
        EXPECT_EQ(TextAffinity::kDownstream, affinity)
            << "Same RTL level should use kDownstream";
      }
    } else if (prev_level.has_value()) {
      // Level changed: expect kDownstream.
      found_level_transition = true;
      EXPECT_EQ(TextAffinity::kDownstream, affinity)
          << "Level transition should use kDownstream";
    }
    prev_level = level;
  }
  EXPECT_TRUE(found_same_level_move || found_level_transition)
      << "Should have observed at least one bidi-aware affinity override";
}

// A user selection of the range that script selected is not a script
// selection, even though the selection doesn't change.
TEST_F(FrameSelectionTest, UserSelectionOfScriptSelectedRange) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyContent("<div id=d contenteditable>hello</div>");
  ClassicScript::CreateUnspecifiedScript(
      "d.focus(); getSelection().selectAllChildren(d);")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(Selection().IsSetByScript());
  const SelectionInDomTree script_selection =
      Selection().GetSelectionInDomTree();

  // Outside script, e.g. `WebLocalFrameImpl::SelectRange()`.
  Selection().SetSelection(script_selection,
                           SetSelectionOptions::Builder()
                               .SetIsDirectional(Selection().IsDirectional())
                               .Build());
  EXPECT_EQ(script_selection, Selection().GetSelectionInDomTree());
  EXPECT_FALSE(Selection().IsSetByScript());
}

TEST_F(FrameSelectionTest, ScriptSelectionWithKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kPrimarySelectionIgnoresScript);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyContent("<div id=d contenteditable>hello</div>");
  ClassicScript::CreateUnspecifiedScript(
      "d.focus(); getSelection().selectAllChildren(d);")
      ->RunScript(GetDocument().domWindow());
  EXPECT_FALSE(Selection().IsSetByScript());
}

TEST_F(FrameSelectionTest, FocusedOrActiveStateChangedAfterContextDestroyed) {
  Selection().SetFrameIsFocused(true);
  Selection().ContextDestroyed();
  EXPECT_FALSE(Selection().IsAvailable());
  Selection().SetFrameIsFocused(false);
  Selection().PageActivationChanged();
}

}  // namespace blink
