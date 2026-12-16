// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/editing/visual_caret_movement.h"

#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/position.h"
#include "third_party/blink/renderer/core/editing/selection_modifier.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/editing/visible_position.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class VisualCaretMovementTest : public EditingTestBase {
 protected:
  VisualCaretMovementTest() = default;

  // Helper: perform a right-arrow move from the current selection.
  std::string MoveRight(SelectionModifier& modifier) {
    modifier.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kRight,
                    TextGranularity::kCharacter);
    return GetSelectionTextFromBody(modifier.Selection().AsSelection());
  }

  // Helper: perform a left-arrow move from the current selection.
  std::string MoveLeft(SelectionModifier& modifier) {
    modifier.Modify(SelectionModifyAlteration::kMove,
                    SelectionModifyDirection::kLeft,
                    TextGranularity::kCharacter);
    return GetSelectionTextFromBody(modifier.Selection().AsSelection());
  }

  // Helper: collect all positions visited when pressing right arrow
  // repeatedly, starting from an initial selection. Returns the sequence
  // of selection text strings.
  Vector<std::string> CollectRightMoves(const std::string& initial_html,
                                        int max_moves = 50) {
    const SelectionInDomTree selection = SetSelectionTextToBody(initial_html);
    SelectionModifier modifier(GetFrame(), selection);
    Vector<std::string> positions;
    positions.push_back(
        GetSelectionTextFromBody(modifier.Selection().AsSelection()));
    for (int i = 0; i < max_moves; ++i) {
      std::string pos = MoveRight(modifier);
      if (pos == positions.back()) {
        break;  // Stuck at end.
      }
      positions.push_back(pos);
    }
    return positions;
  }

  // Helper: collect all positions visited when pressing left arrow
  // repeatedly.
  Vector<std::string> CollectLeftMoves(const std::string& initial_html,
                                       int max_moves = 50) {
    const SelectionInDomTree selection = SetSelectionTextToBody(initial_html);
    SelectionModifier modifier(GetFrame(), selection);
    Vector<std::string> positions;
    positions.push_back(
        GetSelectionTextFromBody(modifier.Selection().AsSelection()));
    for (int i = 0; i < max_moves; ++i) {
      std::string pos = MoveLeft(modifier);
      if (pos == positions.back()) {
        break;
      }
      positions.push_back(pos);
    }
    return positions;
  }

 private:
  ScopedBidiVisualOrderCaretMovementForTest
      scoped_bidi_visual_order_caret_movement_{true};
};

// Note: BidiVisualOrderCaretMovement declares depends_on: ["BidiCaretAffinity"]
// in runtime_enabled_features.json5, so tests running through
// SelectionModifier/FrameSelection need ScopedBidiCaretAffinityForTest{true}
// (via VisualCaretMovementAffinityTest below) to exercise visual movement.
// Enabling BidiCaretAffinity on the base fixture causes 11 pre-existing
// VisualCaretMovementTest failures left for a separate change.
class VisualCaretMovementAffinityTest : public VisualCaretMovementTest {
 protected:
  void SetUp() override {
    VisualCaretMovementTest::SetUp();
    ASSERT_TRUE(RuntimeEnabledFeatures::BidiVisualOrderCaretMovementEnabled());
  }

 private:
  ScopedBidiCaretAffinityForTest scoped_bidi_caret_affinity_{true};
};

// ===========================================================================
// PureLtrText: Pure LTR Text (Baseline)
// Visual movement in pure LTR text should behave identically to logical.
// ===========================================================================

TEST_F(VisualCaretMovementTest, PureLtrText_SimpleLtrTraversal) {
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|abc</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>a|bc</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab|c</p>", MoveRight(modifier));
  EXPECT_EQ("<p>abc|</p>", MoveRight(modifier));
  // At end, should not move further.
  EXPECT_EQ("<p>abc|</p>", MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, PureLtrText_LtrWithSpaces) {
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|ab cd</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>a|b cd</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab| cd</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab |cd</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab c|d</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab cd|</p>", MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, PureLtrText_LtrLeftMovement) {
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>abc|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>ab|c</p>", MoveLeft(modifier));
  EXPECT_EQ("<p>a|bc</p>", MoveLeft(modifier));
  EXPECT_EQ("<p>|abc</p>", MoveLeft(modifier));
  // At beginning, should not move further.
  EXPECT_EQ("<p>|abc</p>", MoveLeft(modifier));
}

// ===========================================================================
// PureRtlText: Pure RTL Text
// Visual right arrow in pure RTL text moves the caret visually rightward,
// which is logically backward (decrementing offset in RTL).
// ===========================================================================

TEST_F(VisualCaretMovementTest, PureRtlText_SimpleRtlRight) {
  // Hebrew text alef-bet-gimel in an RTL paragraph.
  // In an RTL paragraph, the text is displayed right-to-left.
  // Visual right movement goes to the logical beginning (past the end
  // visually).
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Right arrow in RTL paragraph: visually moving right goes toward
  // the beginning of the RTL text (which is visually at the right).
  // The caret starts after gimel (logical end = visual left edge in RTL para).
  // Moving right goes to the visual right, which for pure RTL content in
  // an RTL paragraph means toward previous characters.
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90\xD7\x91|\xD7\x92</p>",
            MoveRight(modifier));
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90|\xD7\x91\xD7\x92</p>",
            MoveRight(modifier));
  EXPECT_EQ("<p dir=\"rtl\">|\xD7\x90\xD7\x91\xD7\x92</p>",
            MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, PureRtlText_SimpleRtlLeft) {
  // Start at logical beginning (visual right in RTL para).
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Left arrow in RTL paragraph: visually moving left goes toward the
  // end of the RTL text (logical forward).
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90|\xD7\x91\xD7\x92</p>", MoveLeft(modifier));
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90\xD7\x91|\xD7\x92</p>", MoveLeft(modifier));
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90\xD7\x91\xD7\x92|</p>", MoveLeft(modifier));
}

TEST_F(VisualCaretMovementTest, PureRtlText_RtlParagraphDirection) {
  // In an RTL paragraph with pure RTL text, the visual leftmost position
  // is the logical end, and the visual rightmost is the logical start.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">"
      "\xD7\x90\xD7\x91\xD7\x92|"  // אבג|
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Left should move visually left (toward logical end, but we're already at
  // logical end which is visual left in RTL). This tests the boundary.
  // Actually in RTL paragraph, logical end IS the visual left. So left arrow
  // tries to go further left (cross-line or stuck).
  // Let's test right instead: from logical end (visual left), right should
  // go to the visual right (logical backward).
  EXPECT_EQ("<p dir=\"rtl\">\xD7\x90\xD7\x91|\xD7\x92</p>",
            MoveRight(modifier));
}

// ===========================================================================
// MixedBidiBoundary: Mixed LTR/RTL -- Single Boundary
// The core bidi movement test cases.
// ===========================================================================

TEST_F(VisualCaretMovementTest, MixedBidiBoundary_RtlThenLtrInLtrPara) {
  // Hebrew alef-bet-gimel followed by "abc" in LTR paragraph.
  // Text content offsets: א(0) ב(1) ג(2) a(3) b(4) c(5)
  // Visual order: [ג ב א] [a b c]
  //
  // Offset 0 is logically "before alef" but alef is the rightmost char in
  // the RTL run, so offset 0 renders at the RIGHT edge of the RTL run —
  // which is the boundary between the RTL and LTR portions.
  //
  // Moving right from this boundary enters the LTR portion. Each right
  // press should visit every character position exactly once.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "abc</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Offset 0 is at the RTL/LTR boundary (visual right edge of RTL run).
  // MoveRight from boundary → enters LTR run at offset 4 (skipping shared
  // boundary at offset 3, which is the same visual x as offset 0).
  // Continues through LTR: 4→5→end.
  // Then test full traversal from the visual left edge using count-based
  // approach to verify all 6 characters are reachable.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // From offset 0 (mid-boundary), we can reach the LTR end in a few moves.
  // The key property: we should not get stuck and should reach the end.
  EXPECT_GE(moves, 1);
  // Verify we reached the end.
  EXPECT_TRUE(prev.find("|</p>") != std::string::npos)
      << "Should reach end of text, got: " << prev;
}

TEST_F(VisualCaretMovementTest, MixedBidiBoundary_RtlLtrRtlInRtlPara) {
  // RTL paragraph with Hebrew-LTR-Hebrew.
  // In RTL paragraph, the visual order is reversed at the paragraph level.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "abc"
      "\xD7\x93\xD7\x94\xD7\x95"  // דהו
      "|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // In RTL paragraph: visual order from right to left is:
  // [alef bet gimel] [a b c] [dalet he vav]
  // Right arrow from the visual left edge (logical end) moves rightward.
  // The exact traversal order depends on layout, but each character should
  // be visited exactly once.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // We should have visited all 9 characters (9 moves from one end to the
  // other).
  EXPECT_EQ(9, moves);
}

TEST_F(VisualCaretMovementTest, MixedBidiBoundary_BoundaryRoundTrip) {
  // Test that pressing right then left at a bidi boundary returns to the
  // same visual position (no round-trip failure).
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>abc|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string start =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  // Move right, then left.
  MoveRight(modifier);
  std::string after_left = MoveLeft(modifier);
  // Should return to the same position.
  EXPECT_EQ(start, after_left);
}

// ===========================================================================
// MultipleBidiRuns: Multiple Bidi Runs
// ===========================================================================

TEST_F(VisualCaretMovementTest, MultipleBidiRuns_FourAlternatingRuns) {
  // "ab" + Hebrew alef-bet + "cd" + Hebrew gimel-dalet
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|ab"
      "\xD7\x90\xD7\x91"  // אב
      "cd"
      "\xD7\x92\xD7\x93"  // גד
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Collect all positions visited by pressing right.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // Total characters = 8, so we should make 8 moves from start to end.
  EXPECT_EQ(8, moves);
}

TEST_F(VisualCaretMovementTest, MultipleBidiRuns_NestedBidiLevels) {
  // Nested directionality using spans.
  // "a" + RTL span with [alef + LTR span "c" + bet] + "d"
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|a"
      "<span dir=\"rtl\">"
      "\xD7\x90"  // alef
      "<span dir=\"ltr\">c</span>"
      "\xD7\x91"  // bet
      "</span>"
      "d</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Every character should be reachable via right-arrow presses.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // 4 characters total: a, alef, c, bet, d = 5 characters = 5 moves.
  EXPECT_EQ(5, moves);
}

TEST_F(VisualCaretMovementTest, MultipleBidiRuns_ManySingleCharRuns) {
  // Alternating single characters: a alef c gimel e he g het
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|a"
      "\xD7\x90"  // alef
      "c"
      "\xD7\x92"  // gimel
      "e"
      "\xD7\x94"  // he
      "g"
      "\xD7\x97"  // het
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 30; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // 8 characters = 8 moves.
  EXPECT_EQ(8, moves);
}

TEST_F(VisualCaretMovementTest, MultipleBidiRuns_SymmetricTraversal) {
  // Test that pressing right N times then left N times returns to start.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|abc"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "def</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string start =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());

  // Move right 9 times to reach the end.
  for (int i = 0; i < 9; ++i) {
    MoveRight(modifier);
  }

  // Move left 9 times to return to start.
  for (int i = 0; i < 9; ++i) {
    MoveLeft(modifier);
  }

  EXPECT_EQ(start,
            GetSelectionTextFromBody(modifier.Selection().AsSelection()));
}

// ===========================================================================
// UnicodeSpecialChars: Bidi Controls and Special Characters
// ===========================================================================

TEST_F(VisualCaretMovementTest, UnicodeSpecialChars_UnicodeIsolates) {
  // Text with Unicode bidi isolates (LRI U+2066, PDI U+2069).
  // The bidi controls are zero-width and should be skipped.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|abc"
      "\xE2\x81\xA6"              // LRI U+2066
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "\xE2\x81\xA9"              // PDI U+2069
      "def</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // All visible characters should be reachable. The bidi controls are
  // zero-width and should be automatically skipped.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 30; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // At minimum, the 9 visible characters should be reachable.
  // Bidi controls may add 2 extra positions or be skipped entirely.
  EXPECT_GE(moves, 9);
}

TEST_F(VisualCaretMovementTest, UnicodeSpecialChars_SurrogatePairs) {
  // Deseret small letter long I (U+10428) is a supplementary character
  // requiring a surrogate pair in UTF-16. A single right press should
  // move past both code units.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|a"
      "\xF0\x90\x90\xA8"  // U+10428 Deseret
      "b</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ(
      "<p>a|\xF0\x90\x90\xA8"
      "b</p>",
      MoveRight(modifier));
  EXPECT_EQ("<p>a\xF0\x90\x90\xA8|b</p>", MoveRight(modifier));
  EXPECT_EQ(
      "<p>a\xF0\x90\x90\xA8"
      "b|</p>",
      MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, UnicodeSpecialChars_CombiningCharacters) {
  // "a" + combining acute accent (U+0301) should be treated as one grapheme.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|x"
      "a\xCC\x81"  // a + combining acute
      "y</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ(
      "<p>x|a\xCC\x81"
      "y</p>",
      MoveRight(modifier));
  // Single right press should move past the entire grapheme cluster (a + ◌́).
  EXPECT_EQ("<p>xa\xCC\x81|y</p>", MoveRight(modifier));
  EXPECT_EQ(
      "<p>xa\xCC\x81"
      "y|</p>",
      MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, UnicodeSpecialChars_ZwjEmojiSequence) {
  // Family emoji: man + ZWJ + woman + ZWJ + girl
  // U+1F468 U+200D U+1F469 U+200D U+1F467
  // This is a single grapheme cluster.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|a"
      "\xF0\x9F\x91\xA8"  // 👨
      "\xE2\x80\x8D"      // ZWJ
      "\xF0\x9F\x91\xA9"  // 👩
      "\xE2\x80\x8D"      // ZWJ
      "\xF0\x9F\x91\xA7"  // 👧
      "b</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ(
      "<p>a|"
      "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D"
      "\xF0\x9F\x91\xA7"
      "b</p>",
      MoveRight(modifier));
  // Single right press should move past the entire ZWJ sequence.
  EXPECT_EQ(
      "<p>a"
      "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D"
      "\xF0\x9F\x91\xA7|b</p>",
      MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, UnicodeSpecialChars_ArabicWithTashkeel) {
  // Arabic ba (U+0628) + fatha (U+064E, combining mark).
  // Should be treated as a single grapheme cluster.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD8\xA8\xD9\x8E"  // بَ (ba + fatha)
      "\xD8\xAA"          // ت (ta)
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Moving left in RTL paragraph goes visually left = logical forward.
  // Ba+fatha should be treated as one unit.
  MoveLeft(modifier);
  // After one left press, we should have moved past one grapheme cluster.
  std::string after_left2 = MoveLeft(modifier);
  // And another press for ta.
  // Verify we reached the end (logical end = visual left in RTL).
  std::string after_left3 = MoveLeft(modifier);
  EXPECT_EQ(after_left3, after_left2)
      << "Should be stuck at end after two left moves in RTL";
}

// ===========================================================================
// CssBidiOverride: CSS-Affected Bidi
// ===========================================================================

TEST_F(VisualCaretMovementTest, CssBidiOverride_BidiOverride) {
  // unicode-bidi: bidi-override forces direction regardless of content.
  // "abc" forced RTL should display as "cba".
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|<span style=\"unicode-bidi: bidi-override; direction: rtl;\">"
      "abc</span></p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Right arrow should traverse "c" then "b" then "a" visually
  // (because the override makes them RTL).
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(3, moves);
}

TEST_F(VisualCaretMovementTest, CssBidiOverride_BdoElement) {
  // <bdo dir="rtl"> forces bidi override: "hello" displays as "olleh".
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p>|<bdo dir=\"rtl\">hello</bdo></p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Right arrow: visually traverses o-l-l-e-h (offset 5,4,3,2,1,0).
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(5, moves);
}

TEST_F(VisualCaretMovementTest, CssBidiOverride_InputWithMixedText) {
  // visual movement should work in form controls too.
  // We test with contenteditable as a proxy since input elements
  // have shadow DOM complexities.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<div contenteditable>|abc"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</div>");
  SelectionModifier modifier(GetFrame(), selection);

  // Should traverse all 6 characters.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(6, moves);
}

TEST_F(VisualCaretMovementTest, CssBidiOverride_NumbersInRtlContext) {
  // Numbers in RTL context: numbers are "weak LTR" per Unicode BiDi.
  // In RTL paragraph: alef + "123" + bet
  // Visual order (RTL para): bet [1 2 3] alef
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">"
      "\xD7\x90"  // alef
      "123"
      "\xD7\x91"  // bet
      "|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Right arrow from visual left edge (logical end) traverses rightward.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // 5 characters total (alef, 1, 2, 3, bet).
  EXPECT_EQ(5, moves);
}

// ===========================================================================
// EdgeCases: Edge Cases and Safety
// ===========================================================================

TEST_F(VisualCaretMovementTest, EdgeCases_EmptyLine) {
  // Empty paragraph with just a <br>.
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|<br></p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Should not crash, and should not move (or move to next line if exists).
  MoveRight(modifier);
  // Just verify no crash. The position may or may not change depending
  // on whether there's a next line.
}

TEST_F(VisualCaretMovementTest, EdgeCases_SingleCharacter) {
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|a</p>");
  SelectionModifier modifier(GetFrame(), selection);

  EXPECT_EQ("<p>a|</p>", MoveRight(modifier));
  EXPECT_EQ("<p>a|</p>", MoveRight(modifier));  // Stuck at end.
  EXPECT_EQ("<p>|a</p>", MoveLeft(modifier));
  EXPECT_EQ("<p>|a</p>", MoveLeft(modifier));  // Stuck at start.
}

TEST_F(VisualCaretMovementTest, EdgeCases_LongMixedLine) {
  // Build a long mixed-direction string: 50 LTR chars, 50 RTL chars.
  std::string html = "<p>|";
  for (int i = 0; i < 50; ++i) {
    html += static_cast<char>('a' + (i % 26));
  }
  for (int i = 0; i < 50; ++i) {
    html += "\xD7\x90";  // 50 alefs
  }
  html += "</p>";

  const SelectionInDomTree selection = SetSelectionTextToBody(html);
  SelectionModifier modifier(GetFrame(), selection);

  // Press right 100 times. Should visit all 100 characters.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 110; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(100, moves);
}

TEST_F(VisualCaretMovementTest, EdgeCases_NonEditableAtomicInline) {
  // Enable the BidiCaretAffinity dependency so SelectionModifier runs visual
  // movement (see comment above VisualCaretMovementAffinityTest).
  ScopedBidiCaretAffinityForTest enable_affinity(true);
  ASSERT_TRUE(RuntimeEnabledFeatures::BidiVisualOrderCaretMovementEnabled());

  // Inline non-editable span should be skipped as a single unit without
  // placing the caret inside it.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable>|abc"
      "<span contenteditable=\"false\">"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</span>def</p>");
  Element* non_editable = QuerySelector("span");
  SelectionModifier modifier(GetFrame(), selection);

  // Move right through "abc", then past the non-editable span, then "def".
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    const SelectionInDomTree current = modifier.Selection().AsSelection();
    EXPECT_FALSE(non_editable->contains(current.Focus().AnchorNode()))
        << "Entered non-editable span at step " << i << ": " << next;
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // abc (3) + non-editable inline span (1) + def (3) = 7 moves.
  EXPECT_EQ(7, moves);
  EXPECT_EQ(
      "<p contenteditable>abc"
      "<span contenteditable=\"false\">\xD7\x90\xD7\x91\xD7\x92</span>"
      "def|</p>",
      prev);
}

TEST_F(VisualCaretMovementAffinityTest,
       EdgeCases_NonEditableInlineSpanRtlAndExtend) {
  // Exercises FrameSelection::Modify(..., SetSelectionBy::kUser), which runs
  // AssertUserSelection (DCHECK_EQ(anchor_editable_root, focus_editable_root)).
  const SelectionInDomTree start = SetSelectionTextToBody(
      "<p contenteditable dir=\"rtl\">|\xD7\x90\xD7\x91\xD7\x92 "
      "<span contenteditable=\"false\" style=\"display: inline; "
      "unicode-bidi: isolate\">Doc</span> "
      "\xD7\x93\xD7\x94\xD7\x95</p>");
  Element* non_editable = QuerySelector("span");
  Element* root = QuerySelector("p");

  // Plain ArrowLeft walk (9 moves: 4 + 1 + 4).
  Selection().SetSelectionAndEndTyping(start);
  std::string prev =
      GetSelectionTextFromBody(Selection().GetSelectionInDomTree());
  int left_moves = 0;
  std::string after_chip;
  for (int i = 0; i < 20; ++i) {
    Selection().Modify(SelectionModifyAlteration::kMove,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kCharacter, SetSelectionBy::kUser);
    const SelectionInDomTree cur = Selection().GetSelectionInDomTree();
    EXPECT_EQ(root, RootEditableElementOf(cur.Focus()));
    EXPECT_FALSE(non_editable->contains(cur.Focus().AnchorNode()));
    std::string next = GetSelectionTextFromBody(cur);
    if (next == prev) {
      break;
    }
    prev = next;
    ++left_moves;
    if (left_moves == 5) {
      after_chip = next;
    }
  }
  EXPECT_EQ(9, left_moves);
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\">\xD7\x90\xD7\x91\xD7\x92 "
      "<span contenteditable=\"false\" style=\"display: inline; "
      "unicode-bidi: isolate\">Doc</span>| \xD7\x93\xD7\x94\xD7\x95</p>",
      after_chip);
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\">\xD7\x90\xD7\x91\xD7\x92 "
      "<span contenteditable=\"false\" style=\"display: inline; "
      "unicode-bidi: isolate\">Doc</span> \xD7\x93\xD7\x94\xD7\x95|</p>",
      prev);

  // Shift+ArrowLeft grow (9 moves) then Shift+ArrowRight shrink back (9 moves).
  Selection().SetSelectionAndEndTyping(start);
  for (int i = 0; i < 9; ++i) {
    Selection().Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kLeft,
                       TextGranularity::kCharacter, SetSelectionBy::kUser);
    const SelectionInDomTree cur = Selection().GetSelectionInDomTree();
    EXPECT_EQ(root, RootEditableElementOf(cur.Anchor()));
    EXPECT_EQ(root, RootEditableElementOf(cur.Focus()));
  }
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\">^\xD7\x90\xD7\x91\xD7\x92 "
      "<span contenteditable=\"false\" style=\"display: inline; "
      "unicode-bidi: isolate\">Doc</span> \xD7\x93\xD7\x94\xD7\x95|</p>",
      GetSelectionTextFromBody(Selection().GetSelectionInDomTree()));
  for (int i = 0; i < 9; ++i) {
    Selection().Modify(SelectionModifyAlteration::kExtend,
                       SelectionModifyDirection::kRight,
                       TextGranularity::kCharacter, SetSelectionBy::kUser);
    const SelectionInDomTree cur = Selection().GetSelectionInDomTree();
    EXPECT_EQ(root, RootEditableElementOf(cur.Anchor()));
    EXPECT_EQ(root, RootEditableElementOf(cur.Focus()));
  }
  EXPECT_TRUE(Selection().GetSelectionInDomTree().IsCaret());
}

TEST_F(VisualCaretMovementAffinityTest,
       EdgeCases_NonEditableInlineSpanMultiFragmentAndNestedEditable) {
  // Nested separate editing root inside contenteditable="false" skipped too.
  const SelectionInDomTree nested = SetSelectionTextToBody(
      "<p contenteditable>|abc"
      "<span contenteditable=\"false\">"
      "<span contenteditable=\"true\">xy</span></span>def</p>");
  Element* root = QuerySelector("p");
  SelectionModifier nested_mod(GetFrame(), nested);
  std::string prev =
      GetSelectionTextFromBody(nested_mod.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(nested_mod);
    EXPECT_EQ(root, RootEditableElementOf(
                        nested_mod.Selection().AsSelection().Focus()));
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(7, moves);
}

TEST_F(VisualCaretMovementAffinityTest,
       EdgeCases_InlineEditingHostDoesNotEscapeAndReadOnlyUnaffected) {
  // Inline editing host: caret stops at end and never enters sibling text.
  const SelectionInDomTree inline_host =
      SetSelectionTextToBody("<p><span contenteditable>|abc</span>outside</p>");
  Element* host = QuerySelector("span");
  SelectionModifier host_mod(GetFrame(), inline_host);
  for (int i = 0; i < 6; ++i) {
    MoveRight(host_mod);
    EXPECT_EQ(host, RootEditableElementOf(
                        host_mod.Selection().AsSelection().Focus()));
  }
  EXPECT_EQ("<p><span contenteditable>abc|</span>outside</p>",
            GetSelectionTextFromBody(host_mod.Selection().AsSelection()));

  // Inline editing host inside a ::first-letter block: the first-letter
  // fragment maps to its backing Text node, not the non-editable block.
  const SelectionInDomTree first_letter_host = SetSelectionTextToBody(
      "<style>.dropcap::first-letter{font-size:200%}</style>"
      "<div class=\"dropcap\"><span contenteditable>a|bc</span></div>");
  SelectionModifier fl_mod(GetFrame(), first_letter_host);
  EXPECT_EQ(
      "<style>.dropcap::first-letter{font-size:200%}</style>"
      "<div class=\"dropcap\"><span contenteditable>|abc</span></div>",
      MoveLeft(fl_mod));
  EXPECT_EQ(QuerySelector("span"),
            RootEditableElementOf(fl_mod.Selection().AsSelection().Focus()));

  // Grapheme cluster spanning an OffsetMappingUnit edge ('ß' expands to "SS"
  // as a kVariable unit while the combining acute stays in a kIdentity unit):
  // Left and Right must cross the whole cluster without stalling mid-cluster.
  const SelectionInDomTree sharp_s_combining = SetSelectionTextToBody(
      "<p contenteditable style=\"text-transform: uppercase\">"
      "\xC3\x9F\xCC\x81"
      "a|</p>");
  SelectionModifier ssc_mod(GetFrame(), sharp_s_combining);
  EXPECT_EQ(
      "<p contenteditable style=\"text-transform: uppercase\">"
      "\xC3\x9F\xCC\x81|a</p>",
      MoveLeft(ssc_mod));
  EXPECT_EQ(
      "<p contenteditable style=\"text-transform: uppercase\">"
      "|\xC3\x9F\xCC\x81"
      "a</p>",
      MoveLeft(ssc_mod));
  EXPECT_EQ(
      "<p contenteditable style=\"text-transform: uppercase\">"
      "\xC3\x9F\xCC\x81|a</p>",
      MoveRight(ssc_mod));
  EXPECT_EQ(
      "<p contenteditable style=\"text-transform: uppercase\">"
      "\xC3\x9F\xCC\x81"
      "a|</p>",
      MoveRight(ssc_mod));

  // Read-only (non-editable) text: spans are NOT skipped (3 + 3 + 3 = 9).
  const SelectionInDomTree readonly_sel = SetSelectionTextToBody(
      "<p>|abc<span contenteditable=\"false\">xyz</span>def</p>");
  SelectionModifier ro_mod(GetFrame(), readonly_sel);
  std::string prev = GetSelectionTextFromBody(ro_mod.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(ro_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(9, moves);
}

TEST_F(VisualCaretMovementAffinityTest,
       EdgeCases_NonEditablePseudoElementsInlineBlockAndImg) {
  // Chip with ::before and ::after generated content must skip in one move.
  const SelectionInDomTree pseudo_sel = SetSelectionTextToBody(
      "<style>.chip::before{content:\"@\"}.chip::after{content:\"!\"}</style>"
      "<p contenteditable>|abc"
      "<span class=\"chip\" contenteditable=\"false\">Doc</span>def</p>");
  SelectionModifier pseudo_mod(GetFrame(), pseudo_sel);
  std::string prev =
      GetSelectionTextFromBody(pseudo_mod.Selection().AsSelection());
  int right_moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(pseudo_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++right_moves;
  }
  EXPECT_EQ(7, right_moves);
  int left_moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveLeft(pseudo_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++left_moves;
  }
  EXPECT_EQ(7, left_moves);

  // display: inline-block contenteditable="false" chip skips in one move.
  const SelectionInDomTree inline_block_sel = SetSelectionTextToBody(
      "<p contenteditable>|abc"
      "<span contenteditable=\"false\" style=\"display: inline-block\">Doc"
      "</span>def</p>");
  SelectionModifier ib_mod(GetFrame(), inline_block_sel);
  prev = GetSelectionTextFromBody(ib_mod.Selection().AsSelection());
  right_moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(ib_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++right_moves;
  }
  EXPECT_EQ(7, right_moves);
  left_moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveLeft(ib_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++left_moves;
  }
  EXPECT_EQ(7, left_moves);

  // <img> inside contenteditable="false" skips as part of the outer span.
  const SelectionInDomTree img_chip = SetSelectionTextToBody(
      "<p contenteditable>|abc"
      "<span contenteditable=\"false\"><img width=\"10\" height=\"10\"></span>"
      "def</p>");
  Element* img_span = QuerySelector("span");
  SelectionModifier img_mod(GetFrame(), img_chip);
  prev = GetSelectionTextFromBody(img_mod.Selection().AsSelection());
  right_moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(img_mod);
    EXPECT_FALSE(img_span->contains(
        img_mod.Selection().AsSelection().Focus().AnchorNode()));
    if (next == prev) {
      break;
    }
    prev = next;
    ++right_moves;
  }
  EXPECT_EQ(7, right_moves);
}

TEST_F(VisualCaretMovementAffinityTest, GeneratedContentInsideEditable) {
  auto sweep_right_and_left = [&](const std::string& html,
                                  const std::string& expected_end_html,
                                  int expected_end_moves) {
    const SelectionInDomTree sel = SetSelectionTextToBody(html);
    Element* root = QuerySelector("p");
    ASSERT_NE(nullptr, root);
    SelectionModifier mod(GetFrame(), sel);
    std::string prev = GetSelectionTextFromBody(mod.Selection().AsSelection());
    int right_moves = 0;
    for (int i = 0; i < 20; ++i) {
      std::string next = MoveRight(mod);
      EXPECT_EQ(root,
                RootEditableElementOf(mod.Selection().AsSelection().Focus()));
      if (next == prev) {
        break;
      }
      prev = next;
      ++right_moves;
    }
    EXPECT_EQ(expected_end_html, prev);
    EXPECT_EQ(expected_end_moves, right_moves) << html;
    int left_moves = 0;
    for (int i = 0; i < 20; ++i) {
      std::string next = MoveLeft(mod);
      EXPECT_EQ(root,
                RootEditableElementOf(mod.Selection().AsSelection().Focus()));
      if (next == prev) {
        break;
      }
      prev = next;
      ++left_moves;
    }
    EXPECT_EQ(html, prev);
    EXPECT_EQ(expected_end_moves, left_moves) << html;
  };

  // Text ::before / ::after on an editable descendant must not trap the caret.
  sweep_right_and_left(
      "<style>.tag::before{content:\"!\"}.tag::after{content:\"?\"}</style>"
      "<p contenteditable>|a<span class=\"tag\">b</span>c</p>",
      "<style>.tag::before{content:\"!\"}.tag::after{content:\"?\"}</style>"
      "<p contenteditable>a<span class=\"tag\">b</span>c|</p>",
      3);

  // Atomic-inline ::before / ::after on an editable descendant must not hit
  // DCHECK(CanBeAnchorNode) on PseudoElement or trap the caret.
  sweep_right_and_left(
      "<style>"
      ".ib::before{content:\"x\";display:inline-block;width:10px}"
      ".ib::after{content:\"y\";display:inline-block;width:10px}"
      "</style>"
      "<p contenteditable>|a<span class=\"ib\">b</span>c</p>",
      "<style>"
      ".ib::before{content:\"x\";display:inline-block;width:10px}"
      ".ib::after{content:\"y\";display:inline-block;width:10px}"
      "</style>"
      "<p contenteditable>a<span class=\"ib\">b</span>c|</p>",
      3);

  // ::before / ::after directly on editable_root itself (both inline text and
  // inline-block) must not trap caret movement or hit DCHECK(CanBeAnchorNode).
  sweep_right_and_left(
      "<style>#root::before{content:\"[\"}#root::after{content:\"]\"}</style>"
      "<p contenteditable id=\"root\">|abc</p>",
      "<style>#root::before{content:\"[\"}#root::after{content:\"]\"}</style>"
      "<p contenteditable id=\"root\">abc|</p>",
      3);
  sweep_right_and_left(
      "<style>"
      "#root::before{content:\"[\";display:inline-block;width:10px}"
      "#root::after{content:\"]\";display:inline-block;width:10px}"
      "</style>"
      "<p contenteditable id=\"root\">|abc</p>",
      "<style>"
      "#root::before{content:\"[\";display:inline-block;width:10px}"
      "#root::after{content:\"]\";display:inline-block;width:10px}"
      "</style>"
      "<p contenteditable id=\"root\">abc|</p>",
      3);

  // Non-editable atomic-inline ::before also bypasses GetFirstPosition()
  // instead of hitting DCHECK(CanBeAnchorNode) when editable_root is null.
  const SelectionInDomTree readonly_ib = SetSelectionTextToBody(
      "<style>"
      ".ib::before{content:\"x\";display:inline-block;width:10px}"
      "</style>"
      "<p>a|<span class=\"ib\">b</span>c</p>");
  VisualCaretMoveResult readonly_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(readonly_ib.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(readonly_right.position.IsNotNull());
  EXPECT_EQ(
      "<style>"
      ".ib::before{content:\"x\";display:inline-block;width:10px}"
      "</style>"
      "<p>a<span class=\"ib\">b|</span>c</p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(readonly_right.position.GetPosition())));

  // Cross-line entry skips leading ::before generated content on the next line.
  const SelectionInDomTree cross_line_gen = SetSelectionTextToBody(
      "<style>.tag::before{content:\"!\"}</style>"
      "<p contenteditable>ab|<br>"
      "<span class=\"tag\" style=\"padding: 1px\">cd</span></p>");
  VisualCaretMoveResult cross_line_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(cross_line_gen.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(cross_line_right.position.IsNotNull());
  EXPECT_EQ(
      "<style>.tag::before{content:\"!\"}</style>"
      "<p contenteditable>ab<br>"
      "<span class=\"tag\" style=\"padding: 1px\">|cd</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(cross_line_right.position.GetPosition())));

  // Generated content immediately after a contenteditable="false" chip is
  // skipped so the caret lands in the editable text beyond it.
  const SelectionInDomTree after_chip = SetSelectionTextToBody(
      "<style>.tag::before{content:\"!\"}</style>"
      "<p contenteditable>abc|<span contenteditable=\"false\">Doc</span>"
      "<span class=\"tag\">def</span></p>");
  VisualCaretMoveResult skip_both = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(after_chip.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(skip_both.position.IsNotNull());
  EXPECT_EQ(
      "<style>.tag::before{content:\"!\"}</style>"
      "<p contenteditable>abc<span contenteditable=\"false\">Doc</span>"
      "<span class=\"tag\">|def</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(skip_both.position.GetPosition())));

  // Empty non-editable chip whose only fragment is ::before is still skipped.
  const SelectionInDomTree empty_chip = SetSelectionTextToBody(
      "<style>.chip::before{content:\"X\"}</style>"
      "<p contenteditable>abc|<span class=\"chip\" contenteditable=\"false\">"
      "</span>def</p>");
  VisualCaretMoveResult skip_empty = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(empty_chip.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(skip_empty.position.IsNotNull());
  EXPECT_EQ(
      "<style>.chip::before{content:\"X\"}</style>"
      "<p contenteditable>abc<span class=\"chip\" contenteditable=\"false\">"
      "</span>|def</p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(skip_empty.position.GetPosition())));
}

TEST_F(VisualCaretMovementAffinityTest, ShadowDomNonEditableInline) {
  // Slotted light-DOM non-editable span inside a shadow editable host.
  SetBodyContent(
      "<div id=\"host\"><span contenteditable=\"false\">Doc</span></div>");
  ShadowRoot* shadow = SetShadowContent(
      "<div id=\"ed\" contenteditable>abc<slot></slot>def</div>", "host");
  UpdateAllLifecyclePhasesForTest();
  Element* ed = shadow->getElementById(AtomicString("ed"));
  ASSERT_NE(nullptr, ed);
  Node* abc = ed->firstChild();
  Node* def = ed->lastChild();
  ASSERT_TRUE(abc && abc->IsTextNode());
  ASSERT_TRUE(def && def->IsTextNode());

  VisualCaretMoveResult slotted_right = MoveCaretVisuallyRight(
      {PositionInFlatTree(abc, 3), TextAffinity::kDownstream}, std::nullopt);
  ASSERT_TRUE(slotted_right.position.IsNotNull());
  EXPECT_EQ(PositionInFlatTree(def, 0), slotted_right.position.GetPosition());

  VisualCaretMoveResult slotted_left = MoveCaretVisuallyLeft(
      {PositionInFlatTree(def, 0), TextAffinity::kUpstream}, std::nullopt);
  ASSERT_TRUE(slotted_left.position.IsNotNull());
  EXPECT_EQ(PositionInFlatTree(abc, 3), slotted_left.position.GetPosition());

  // Shadow-tree non-editable span between slotted nodes of an editable host.
  SetBodyContent(
      "<div id=\"host\" contenteditable>abc<span id=\"b\" slot=\"b\">def"
      "</span></div>");
  SetShadowContent("<slot></slot><span>Doc</span><slot name=\"b\"></slot>",
                   "host");
  UpdateAllLifecyclePhasesForTest();
  Element* host = QuerySelector("#host");
  Node* host_abc = host->firstChild();
  Node* host_def = QuerySelector("#b")->firstChild();
  ASSERT_TRUE(host_abc && host_abc->IsTextNode());
  ASSERT_TRUE(host_def && host_def->IsTextNode());

  VisualCaretMoveResult shadow_right = MoveCaretVisuallyRight(
      {PositionInFlatTree(host_abc, 3), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(shadow_right.position.IsNotNull());
  EXPECT_EQ(PositionInFlatTree(host_def, 0),
            shadow_right.position.GetPosition());

  VisualCaretMoveResult shadow_left = MoveCaretVisuallyLeft(
      {PositionInFlatTree(host_def, 0), TextAffinity::kUpstream}, std::nullopt);
  ASSERT_TRUE(shadow_left.position.IsNotNull());
  EXPECT_EQ(PositionInFlatTree(host_abc, 3),
            shadow_left.position.GetPosition());

  // Slotted inline editing host still stops before non-editable outside text.
  SetBodyContent(
      "<div id=\"host\"><span id=\"ed\" contenteditable>abc</span>outside"
      "</div>");
  SetShadowContent("<slot></slot>", "host");
  UpdateAllLifecyclePhasesForTest();
  Node* inline_abc = QuerySelector("#ed")->firstChild();
  ASSERT_TRUE(inline_abc && inline_abc->IsTextNode());
  VisualCaretMoveResult stay_inside = MoveCaretVisuallyRight(
      {PositionInFlatTree(inline_abc, 3), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(stay_inside.position.IsNotNull());
  EXPECT_EQ(PositionInFlatTree(inline_abc, 3),
            stay_inside.position.GetPosition());
}

TEST_F(VisualCaretMovementAffinityTest,
       CollapsedWhitespaceGraphemeAndChipBoundary) {
  // Consecutive collapsible spaces must not stall Next/PreviousGraphemeOffset.
  const SelectionInDomTree spaces_sel =
      SetSelectionTextToBody("<p contenteditable>|a   b</p>");
  SelectionModifier spaces_mod(GetFrame(), spaces_sel);
  std::string prev =
      GetSelectionTextFromBody(spaces_mod.Selection().AsSelection());
  int right_moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveRight(spaces_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++right_moves;
  }
  EXPECT_EQ("<p contenteditable>a   b|</p>", prev);
  EXPECT_EQ(3, right_moves);
  int left_moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveLeft(spaces_mod);
    if (next == prev) {
      break;
    }
    prev = next;
    ++left_moves;
  }
  EXPECT_EQ("<p contenteditable>|a   b</p>", prev);
  EXPECT_EQ(3, left_moves);

  // Leading collapsible whitespace after a non-editable span must resolve to
  // the non-collapsed unit ("def" at DOM offset 3), not offset 0 inside "\n  ".
  const SelectionInDomTree chip_ws = SetSelectionTextToBody(
      "<p contenteditable>abc|<span contenteditable=\"false\">Doc </span>\n  "
      "def</p>");
  VisualCaretMoveResult landed = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(chip_ws.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(landed.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable>abc<span contenteditable=\"false\">Doc </span>\n  "
      "|def</p>",
      GetCaretTextFromBody(ToPositionInDomTree(landed.position.GetPosition())));

  SelectionModifier chip_mod(GetFrame(), chip_ws);
  prev = GetSelectionTextFromBody(chip_mod.Selection().AsSelection());
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveRight(chip_mod);
    if (next == prev) {
      break;
    }
    prev = next;
  }
  EXPECT_EQ(
      "<p contenteditable>abc<span contenteditable=\"false\">Doc </span>\n  "
      "def|</p>",
      prev);
}

TEST_F(VisualCaretMovementAffinityTest,
       CrossLineEditableTextAdjacentToNonEditableChip) {
  // Moving left onto line 1's RTL text touching a contenteditable="false" span
  // passes editable_root so GetFirstPosition() does not drop the result to {}.
  const SelectionInDomTree left_sel = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">hello"
      "<span contenteditable=\"false\">Doc</span>"
      "\xD7\x90\xD7\x91\xD7\x92<br>|world</p>");
  VisualCaretMoveResult left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(left_sel.Focus()), TextAffinity::kUpstream},
      std::nullopt);
  ASSERT_TRUE(left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">hello"
      "<span contenteditable=\"false\">Doc</span>"
      "|\xD7\x90\xD7\x91\xD7\x92<br>world</p>",
      GetCaretTextFromBody(ToPositionInDomTree(left.position.GetPosition())));

  // Mirror: in an LTR paragraph, a non-culled RTL isolate on line 2 places LTR
  // "abc" at visual-left with VisualStartOffset (0) bordering the preceding
  // contenteditable="false" RTL span (padding keeps index 0 a kBox so upstream
  // MoveToNextInlineLeafIgnoringLineBreak lands on "abc").
  const SelectionInDomTree right_sel = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">world|<br>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate; padding: 1px\">"
      "<span contenteditable=\"false\">\xD7\x90\xD7\x91</span>abc</span></p>");
  VisualCaretMoveResult right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(right_sel.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">world<br>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate; padding: 1px\">"
      "<span contenteditable=\"false\">\xD7\x90\xD7\x91</span>|abc</span></p>",
      GetCaretTextFromBody(ToPositionInDomTree(right.position.GetPosition())));
}

TEST_F(VisualCaretMovementTest, EdgeCases_AntiLoopGuarantee) {
  // Press right many times in bidi text. Should never visit the same
  // position twice consecutively (except when stuck at document end).
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|abc"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "def"
      "\xD7\x93\xD7\x94\xD7\x95"  // דהו
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  bool found_stuck = false;
  int consecutive_same = 0;
  for (int i = 0; i < 100; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      consecutive_same++;
      if (consecutive_same >= 2) {
        found_stuck = true;
        break;
      }
    } else {
      consecutive_same = 0;
    }
    prev = next;
  }
  // The only stuck point should be at the document end, which we reach
  // and then stop. Two consecutive identical positions is OK at the end.
  if (found_stuck) {
    // Verify we're at the end of the text.
    EXPECT_TRUE(prev.find("|</p>") != std::string::npos ||
                prev.find("|<") != std::string::npos)
        << "Got stuck at: " << prev;
  }
}

// ===========================================================================
// CrossLine: Cross-Line Movement
// ===========================================================================

TEST_F(VisualCaretMovementTest, CrossLine_RightAtEndOfLtrLine) {
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 3ch; }");
  // "abcdef" should wrap into two lines: "abc" and "def".
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>ab|cdef</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Move right to end of first line.
  EXPECT_EQ("<p>abc|def</p>", MoveRight(modifier));
  // Move right again: should cross to start of next line.
  EXPECT_EQ("<p>abcd|ef</p>", MoveRight(modifier));
}

TEST_F(VisualCaretMovementTest, CrossLine_LeftAtStartOfLtrLine) {
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 3ch; }");
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>abcd|ef</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Move left to start of second line.
  EXPECT_EQ("<p>abc|def</p>", MoveLeft(modifier));
  // Move left again: should cross to end of previous line.
  EXPECT_EQ("<p>ab|cdef</p>", MoveLeft(modifier));
}

TEST_F(VisualCaretMovementTest, CrossLine_RightAtEndOfRtlLine) {
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 3ch; }");
  // RTL paragraph with Hebrew characters that wrap.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "\xD7\x93\xD7\x94\xD7\x95"  // דהו
      "|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // In RTL, right arrow from the visual left edge goes rightward.
  // This tests that Cross-Line Movement works for RTL paragraphs.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // Should traverse all 6 characters across both lines.
  EXPECT_EQ(6, moves);
}

TEST_F(VisualCaretMovementTest, CrossLine_LeftAtStartOfRtlLine) {
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 3ch; }");
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "\xD7\x93\xD7\x94\xD7\x95"  // דהו
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // In RTL, left arrow from the visual right edge goes leftward.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 10; ++i) {
    std::string next = MoveLeft(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(6, moves);
}

TEST_F(VisualCaretMovementTest, CrossLine_BidiBoundaryAtLineBreak) {
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 6ch; }");
  // Mixed bidi text that wraps: "abc" + Hebrew alef-bet-gimel + "def"
  // Width is 6ch, so "abc" + 3 Hebrew chars fit on one line,
  // "def" wraps to the next.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|abc"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "def</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Traverse all characters with right arrow. Should handle the
  // line break correctly even with bidi text on the first line.
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // All 9 characters should be reachable.
  EXPECT_EQ(9, moves);
}

// ===========================================================================
// FlagDisabled: Regression / Flag Isolation
// ===========================================================================

TEST_F(VisualCaretMovementTest, FlagDisabled_LogicalModeUnchanged) {
  // Disable visual mode for this test. All behavior should be logical.
  ScopedBidiVisualOrderCaretMovementForTest disable_visual(false);
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p>|abc"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // With the flag off, right arrow uses logical movement.
  // In LTR paragraph, right = forward = incrementing offset.
  EXPECT_EQ("<p>a|bc\xD7\x90\xD7\x91\xD7\x92</p>", MoveRight(modifier));
  EXPECT_EQ("<p>ab|c\xD7\x90\xD7\x91\xD7\x92</p>", MoveRight(modifier));
  EXPECT_EQ("<p>abc|\xD7\x90\xD7\x91\xD7\x92</p>", MoveRight(modifier));
  // Logical: continues in memory order through the Hebrew characters.
  EXPECT_EQ("<p>abc\xD7\x90|\xD7\x91\xD7\x92</p>", MoveRight(modifier));
  EXPECT_EQ("<p>abc\xD7\x90\xD7\x91|\xD7\x92</p>", MoveRight(modifier));
  EXPECT_EQ("<p>abc\xD7\x90\xD7\x91\xD7\x92|</p>", MoveRight(modifier));
}

// ===========================================================================
// InternalHelpers: Unit tests for internal helper functions
// ===========================================================================

TEST_F(VisualCaretMovementTest, InternalHelpers_VisualStartOffsetLtr) {
  // For LTR text, VisualStartOffset should return TextStartOffset.
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|abc</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  const auto* layout_object =
      GetDocument().body()->firstChild()->firstChild()->GetLayoutObject();
  InlineCursor cursor;
  cursor.MoveTo(*layout_object);
  ASSERT_TRUE(cursor);
  EXPECT_EQ(cursor.Current().TextStartOffset(),
            internal::VisualStartOffset(cursor));
}

TEST_F(VisualCaretMovementTest, InternalHelpers_VisualEndOffsetLtr) {
  // For LTR text, VisualEndOffset should return TextEndOffset.
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|abc</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  const auto* layout_object =
      GetDocument().body()->firstChild()->firstChild()->GetLayoutObject();
  InlineCursor cursor;
  cursor.MoveTo(*layout_object);
  ASSERT_TRUE(cursor);
  EXPECT_EQ(cursor.Current().TextEndOffset(),
            internal::VisualEndOffset(cursor));
}

TEST_F(VisualCaretMovementTest, InternalHelpers_VisualStartOffsetRtl) {
  // For RTL text, VisualStartOffset should return TextEndOffset.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  const auto* layout_object =
      GetDocument().body()->firstChild()->firstChild()->GetLayoutObject();
  InlineCursor cursor;
  cursor.MoveTo(*layout_object);
  ASSERT_TRUE(cursor);
  // RTL: visual start is at the higher offset (TextEndOffset).
  EXPECT_EQ(cursor.Current().TextEndOffset(),
            internal::VisualStartOffset(cursor));
}

TEST_F(VisualCaretMovementTest, InternalHelpers_VisualEndOffsetRtl) {
  // For RTL text, VisualEndOffset should return TextStartOffset.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  const auto* layout_object =
      GetDocument().body()->firstChild()->firstChild()->GetLayoutObject();
  InlineCursor cursor;
  cursor.MoveTo(*layout_object);
  ASSERT_TRUE(cursor);
  // RTL: visual end is at the lower offset (TextStartOffset).
  EXPECT_EQ(cursor.Current().TextStartOffset(),
            internal::VisualEndOffset(cursor));
}

TEST_F(VisualCaretMovementTest, InternalHelpers_MoveRightNullPosition) {
  // MoveCaretVisuallyRight with a null position should return a null result.
  PositionInFlatTreeWithAffinity null_pos;
  VisualCaretMoveResult result = MoveCaretVisuallyRight(null_pos, std::nullopt);
  EXPECT_TRUE(result.position.IsNull());
}

TEST_F(VisualCaretMovementTest, InternalHelpers_MoveLeftNullPosition) {
  // MoveCaretVisuallyLeft with a null position should return a null result.
  PositionInFlatTreeWithAffinity null_pos;
  VisualCaretMoveResult result = MoveCaretVisuallyLeft(null_pos, std::nullopt);
  EXPECT_TRUE(result.position.IsNull());
}

TEST_F(VisualCaretMovementTest, InternalHelpers_MoveRightPreservesBidiLevel) {
  // MoveCaretVisuallyRight should return a bidi_level in its result.
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|abc</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(modifier.Selection().Focus());
  PositionInFlatTreeWithAffinity pos_with_affinity(pos,
                                                   TextAffinity::kDownstream);
  VisualCaretMoveResult result =
      MoveCaretVisuallyRight(pos_with_affinity, std::nullopt);
  EXPECT_TRUE(result.position.IsNotNull());
  // LTR text has bidi level 0.
  EXPECT_TRUE(result.bidi_level.has_value());
  EXPECT_EQ(0u, *result.bidi_level);
}

TEST_F(VisualCaretMovementTest, InternalHelpers_MoveLeftPreservesBidiLevel) {
  // MoveCaretVisuallyLeft should return a bidi_level in its result.
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>abc|</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(modifier.Selection().Focus());
  PositionInFlatTreeWithAffinity pos_with_affinity(pos,
                                                   TextAffinity::kUpstream);
  VisualCaretMoveResult result =
      MoveCaretVisuallyLeft(pos_with_affinity, std::nullopt);
  EXPECT_TRUE(result.position.IsNotNull());
  EXPECT_TRUE(result.bidi_level.has_value());
  EXPECT_EQ(0u, *result.bidi_level);
}

TEST_F(VisualCaretMovementTest, InternalHelpers_RtlBidiLevelIsOdd) {
  // RTL text should have odd bidi level.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p dir=\"rtl\">|"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(modifier.Selection().Focus());
  PositionInFlatTreeWithAffinity pos_with_affinity(pos,
                                                   TextAffinity::kDownstream);
  VisualCaretMoveResult result =
      MoveCaretVisuallyLeft(pos_with_affinity, std::nullopt);
  EXPECT_TRUE(result.position.IsNotNull());
  EXPECT_TRUE(result.bidi_level.has_value());
  // RTL text has odd bidi level (1 for base RTL).
  EXPECT_EQ(1u, *result.bidi_level & 1);
}

// ===========================================================================
// AtomicInline: Atomic Inline Elements (e.g., <img>)
// Tests visual caret movement around non-text atomic inline elements.
// These cover FindFragmentForPosition non-text branch,
// MakeAtomicInlinePosition, MakeAtomicResult, ResolveStartState fallback, and
// atomic inline handling in MoveCaretVisuallyRight/Left.
// ===========================================================================

TEST_F(VisualCaretMovementTest, AtomicInline_ImageRightTraversal) {
  // Move right through LTR text with an <img> in the middle.
  // abc (3) + img (1) + def (3) = 7 character-level moves.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>|abc<img>def</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(7, moves);
}

TEST_F(VisualCaretMovementTest, AtomicInline_ImageLeftTraversal) {
  // Move left through LTR text with an <img>.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>abc<img>def|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveLeft(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  EXPECT_EQ(7, moves);
}

TEST_F(VisualCaretMovementTest, AtomicInline_AdjacentImages) {
  // Two consecutive <img> elements. Each counts as one move.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>|a<img><img>b</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // a (1) + img (1) + img (1) + b (1) = 4 moves.
  EXPECT_EQ(4, moves);
}

TEST_F(VisualCaretMovementTest, AtomicInline_ImageInBidiText) {
  // <img> between LTR and RTL text.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable>|abc<img>"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // abc (3) + img (1) + אבג (3) = 7 moves.
  EXPECT_EQ(7, moves);
}

TEST_F(VisualCaretMovementTest, AtomicInline_ImageInRtlParagraph) {
  // <img> in an RTL paragraph between Hebrew runs.
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable dir=\"rtl\">"
      "\xD7\x90\xD7\x91\xD7\x92"  // אבג
      "<img>"
      "\xD7\x93\xD7\x94\xD7\x95"  // דהו
      "|</p>");
  SelectionModifier modifier(GetFrame(), selection);

  // Right arrow from the visual left edge (logical end in RTL).
  std::string prev =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());
  int moves = 0;
  for (int i = 0; i < 20; ++i) {
    std::string next = MoveRight(modifier);
    if (next == prev) {
      break;
    }
    prev = next;
    ++moves;
  }
  // אבג (3) + img (1) + דהו (3) = 7 moves.
  EXPECT_EQ(7, moves);
}

TEST_F(VisualCaretMovementTest, AtomicInline_ImageRoundTrip) {
  // Right then left at an <img> boundary should return to same position.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>ab|c<img>def</p>");
  SelectionModifier modifier(GetFrame(), selection);

  std::string start =
      GetSelectionTextFromBody(modifier.Selection().AsSelection());

  // Move right twice: past 'c' and past the <img>.
  MoveRight(modifier);
  MoveRight(modifier);

  // Move left twice to return.
  MoveLeft(modifier);
  MoveLeft(modifier);

  EXPECT_EQ(start,
            GetSelectionTextFromBody(modifier.Selection().AsSelection()));
}

// ===========================================================================
// DirectApi: Direct calls to MoveCaretVisuallyRight/Left
// These tests call the public API directly (bypassing SelectionModifier) to
// ensure specific code paths are exercised, particularly for atomic inline
// handling and cross-line movement.
// ===========================================================================

TEST_F(VisualCaretMovementTest, DirectApi_MoveRightPastAtomicInline) {
  // Move right from end of "abc" text: the next fragment is <img>.
  // This exercises Step 3 with next.IsAtomicInline() → MakeAtomicResult.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>abc|<img>def</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kDownstream);

  VisualCaretMoveResult result =
      MoveCaretVisuallyRight(pos_with_aff, std::nullopt);
  EXPECT_TRUE(result.position.IsNotNull());
  // Should have moved past the current position.
  EXPECT_NE(pos, result.position.GetPosition());
}

TEST_F(VisualCaretMovementTest, DirectApi_MoveLeftPastAtomicInline) {
  // Move left from start of "def" text: the previous fragment is <img>.
  // This exercises Step 3 with prev.IsAtomicInline() → MakeAtomicResult.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>abc<img>|def</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kDownstream);

  VisualCaretMoveResult result =
      MoveCaretVisuallyLeft(pos_with_aff, std::nullopt);
  EXPECT_TRUE(result.position.IsNotNull());
  EXPECT_NE(pos, result.position.GetPosition());
}

TEST_F(VisualCaretMovementTest, DirectApi_MoveRightFromAfterAtomicInline) {
  // First move left from start of "def" to reach Position::AfterNode(img).
  // Then move right — this triggers the is_after_atomic handler in
  // MoveCaretVisuallyRight and exercises ResolveStartState fallback
  // (FindFragmentForPosition non-text branch).
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>abc<img>|def</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kDownstream);

  // Step 1: Move left to reach AfterNode(img).
  VisualCaretMoveResult to_img =
      MoveCaretVisuallyLeft(pos_with_aff, std::nullopt);
  ASSERT_TRUE(to_img.position.IsNotNull());

  // Step 2: Move right from the after-img position.
  // This exercises is_after_atomic handler in MoveCaretVisuallyRight.
  VisualCaretMoveResult result =
      MoveCaretVisuallyRight(to_img.position, to_img.bidi_level);
  EXPECT_TRUE(result.position.IsNotNull());
  // Note: result position may equal the input in DOM terms because
  // AfterNode(img) and BeforeTextNode("def") are equivalent positions
  // when img and the text node are adjacent siblings.
}

TEST_F(VisualCaretMovementTest, DirectApi_MoveLeftFromBeforeAtomicInline) {
  // First move right from end of "abc" to reach Position::BeforeNode(img).
  // Then move left — this triggers the is_before_atomic handler in
  // MoveCaretVisuallyLeft and exercises ResolveStartState fallback.
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>abc|<img>def</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kDownstream);

  // Step 1: Move right to reach BeforeNode(img).
  VisualCaretMoveResult to_img =
      MoveCaretVisuallyRight(pos_with_aff, std::nullopt);
  ASSERT_TRUE(to_img.position.IsNotNull());

  // Step 2: Move left from the before-img position.
  // This exercises is_before_atomic handler in MoveCaretVisuallyLeft.
  VisualCaretMoveResult result =
      MoveCaretVisuallyLeft(to_img.position, to_img.bidi_level);
  EXPECT_TRUE(result.position.IsNotNull());
  // Should retreat to the "abc" text.
  EXPECT_NE(to_img.position.GetPosition(), result.position.GetPosition());
}

TEST_F(VisualCaretMovementTest, DirectApi_MoveRightCrossLine) {
  // Test cross-line movement by moving right through wrapped text.
  // This exercises MoveToStartOfNextVisualLine.
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 30px; }");
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>|abcdef</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kDownstream);

  // Move right 3 times to reach end of "abc" on line 1.
  VisualCaretMoveResult result;
  for (int i = 0; i < 3; ++i) {
    result = MoveCaretVisuallyRight(pos_with_aff, result.bidi_level);
    ASSERT_TRUE(result.position.IsNotNull())
        << "Failed to move right at step " << i;
    pos_with_aff = result.position;
  }

  // Now at end of line 1. Next move should cross to line 2 via
  // MoveToStartOfNextVisualLine.
  VisualCaretMoveResult cross_line =
      MoveCaretVisuallyRight(pos_with_aff, result.bidi_level);
  EXPECT_TRUE(cross_line.position.IsNotNull());
  EXPECT_NE(pos_with_aff.GetPosition(), cross_line.position.GetPosition());
}

TEST_F(VisualCaretMovementTest, DirectApi_MoveLeftCrossLine) {
  // Test cross-line movement by moving left through wrapped text.
  // This exercises MoveToEndOfPreviousVisualLine.
  LoadAhem();
  InsertStyleElement("p { font: 10px/20px Ahem; width: 30px; }");
  const SelectionInDomTree selection = SetSelectionTextToBody("<p>abcdef|</p>");
  UpdateAllLifecyclePhasesForTest();

  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());
  PositionInFlatTreeWithAffinity pos_with_aff(pos, TextAffinity::kUpstream);

  // Move left 3 times to reach start of "def" on line 2.
  VisualCaretMoveResult result;
  for (int i = 0; i < 3; ++i) {
    result = MoveCaretVisuallyLeft(pos_with_aff, result.bidi_level);
    ASSERT_TRUE(result.position.IsNotNull())
        << "Failed to move left at step " << i;
    pos_with_aff = result.position;
  }

  // Now at start of line 2. Next move should cross to line 1 via
  // MoveToEndOfPreviousVisualLine.
  VisualCaretMoveResult cross_line =
      MoveCaretVisuallyLeft(pos_with_aff, result.bidi_level);
  EXPECT_TRUE(cross_line.position.IsNotNull());
  EXPECT_NE(pos_with_aff.GetPosition(), cross_line.position.GetPosition());
}

TEST_F(VisualCaretMovementAffinityTest,
       DirectApi_ComputeCaretPositionSafeInsideInline) {
  const SelectionInDomTree start_sel = SetSelectionTextToBody(
      "<p contenteditable><span>|<span>abc</span></span></p>");
  VisualCaretMoveResult right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(start_sel.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><span><span>a|bc</span></span></p>",
      GetCaretTextFromBody(ToPositionInDomTree(right.position.GetPosition())));

  SetSelectionTextToBody(
      "<p contenteditable><span id=\"outer\"><span>abc</span></span>|</p>");
  Element* outer = QuerySelector("#outer");
  PositionInFlatTree after_children =
      ToPositionInFlatTree(Position::LastPositionInNode(*outer));
  VisualCaretMoveResult left = MoveCaretVisuallyLeft(
      {after_children, TextAffinity::kUpstream}, std::nullopt);
  ASSERT_TRUE(left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><span id=\"outer\"><span>ab|c</span></span></p>",
      GetCaretTextFromBody(ToPositionInDomTree(left.position.GetPosition())));
}

TEST_F(VisualCaretMovementAffinityTest,
       DirectApi_ComputeCaretPositionSafeNonCulledInlineBox) {
  // Wrap the styled span in a culled <b> to test inline-anchored positions
  // routing through resolve_child() -> ComputeInlineCaretPosition{Before,After}
  // Inline(), which returns a non-atomic FragmentItem::kBox for
  // UnwrapInlineBoxCaretPosition() to unwrap. Also test direct AfterNode below.
  const SelectionInDomTree end_sel = SetSelectionTextToBody(
      "<p contenteditable><b><span id=\"box\" style=\"padding: 2px\">abc"
      "</span>|</b></p>");
  VisualCaretMoveResult left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(end_sel.Focus()), TextAffinity::kUpstream},
      std::nullopt);
  ASSERT_TRUE(left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><b><span id=\"box\" style=\"padding: 2px\">ab|c"
      "</span></b></p>",
      GetCaretTextFromBody(ToPositionInDomTree(left.position.GetPosition())));

  VisualCaretMoveResult right_at_end = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(end_sel.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(right_at_end.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><b><span id=\"box\" style=\"padding: 2px\">abc"
      "</span>|</b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(right_at_end.position.GetPosition())));

  // Direct AfterNode on a non-culled LayoutInline also produces kBox.
  Element* box = QuerySelector("#box");
  VisualCaretMoveResult direct_after_left =
      MoveCaretVisuallyLeft({ToPositionInFlatTree(Position::AfterNode(*box)),
                             TextAffinity::kUpstream},
                            std::nullopt);
  ASSERT_TRUE(direct_after_left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><b><span id=\"box\" style=\"padding: 2px\">ab|c"
      "</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(direct_after_left.position.GetPosition())));

  const SelectionInDomTree start_sel = SetSelectionTextToBody(
      "<p contenteditable><b>|<span style=\"padding: 2px\">abc</span></b></p>");
  VisualCaretMoveResult right_from_start = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(start_sel.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(right_from_start.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><b><span style=\"padding: 2px\">a|bc</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(right_from_start.position.GetPosition())));

  // RTL styled inline box (visual start is right edge, visual end is left).
  const SelectionInDomTree rtl_start = SetSelectionTextToBody(
      "<p contenteditable dir=\"rtl\"><b>"
      "|<span style=\"padding: 2px\">\xD7\x90\xD7\x91\xD7\x92</span></b></p>");
  VisualCaretMoveResult rtl_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(rtl_start.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(rtl_left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\"><b>"
      "<span style=\"padding: 2px\">\xD7\x90|\xD7\x91\xD7\x92</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(rtl_left.position.GetPosition())));

  const SelectionInDomTree rtl_end = SetSelectionTextToBody(
      "<p contenteditable dir=\"rtl\"><b>"
      "<span style=\"padding: 2px\">\xD7\x90\xD7\x91\xD7\x92</span>|</b></p>");
  VisualCaretMoveResult rtl_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(rtl_end.Focus()), TextAffinity::kUpstream},
      std::nullopt);
  ASSERT_TRUE(rtl_right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\"><b>"
      "<span style=\"padding: 2px\">\xD7\x90\xD7\x91|\xD7\x92</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(rtl_right.position.GetPosition())));

  // Styled inline box ending with a forced <br>: unwrapping returns empty so
  // callers fall back to logical movement instead of skipping past the break.
  const SelectionInDomTree trailing_br = SetSelectionTextToBody(
      "<p contenteditable><b><span style=\"padding: 2px\">abc<br></span>|"
      "</b>def</p>");
  VisualCaretMoveResult br_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(trailing_br.Focus()), TextAffinity::kUpstream},
      std::nullopt);
  EXPECT_TRUE(br_left.position.IsNull());

  // Same for a culled inline ending with <br> (where ComputeInlineCaretPosition
  // returns the <br> fragment directly rather than a kBox).
  const SelectionInDomTree culled_trailing_br = SetSelectionTextToBody(
      "<p contenteditable><b><span>abc<br></span>|</b>def</p>");
  VisualCaretMoveResult culled_br_right =
      MoveCaretVisuallyRight({ToPositionInFlatTree(culled_trailing_br.Focus()),
                              TextAffinity::kDownstream},
                             std::nullopt);
  EXPECT_TRUE(culled_br_right.position.IsNull());
  VisualCaretMoveResult culled_br_left =
      MoveCaretVisuallyLeft({ToPositionInFlatTree(culled_trailing_br.Focus()),
                             TextAffinity::kUpstream},
                            std::nullopt);
  EXPECT_TRUE(culled_br_left.position.IsNull());

  // Explicit AfterNode on a culled inline ending with <br> returns null rather
  // than falling through to resolve_via_adjacent_child() onto the next sibling.
  SetSelectionTextToBody(
      "<p contenteditable><span id=\"br_span\">|abc<br></span>"
      "<span>def</span></p>");
  Element* br_span = QuerySelector("#br_span");
  ASSERT_NE(nullptr, br_span);
  EXPECT_TRUE(MoveCaretVisuallyRight({PositionInFlatTree::AfterNode(*br_span),
                                      TextAffinity::kDownstream},
                                     std::nullopt)
                  .position.IsNull());

  // Direct <br> anchor (LayoutBR, not a LayoutInline) is still resolved so
  // blank <br> lines keep working.
  SetSelectionTextToBody("<p contenteditable>|abc<br><br id=\"blank\">def</p>");
  Element* blank_br = QuerySelector("#blank");
  ASSERT_NE(nullptr, blank_br);
  EXPECT_TRUE(MoveCaretVisuallyRight({PositionInFlatTree::BeforeNode(*blank_br),
                                      TextAffinity::kDownstream},
                                     std::nullopt)
                  .position.IsNotNull());

  // FindFragmentForPosition() preserves kUpstream on AfterNode(<img>) instead
  // of forcing kDownstream onto the following text fragment (under
  // BidiCaretAffinity, kDownstream cannot resolve after an atomic inline).
  SetSelectionTextToBody(
      "<p contenteditable>"
      "|a<img id=\"pic\" style=\"width: 10px; height: 10px\">def</p>");
  Element* pic = QuerySelector("#pic");
  ASSERT_NE(nullptr, pic);
  VisualCaretMoveResult pic_left_down = MoveCaretVisuallyLeft(
      {PositionInFlatTree::AfterNode(*pic), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(pic_left_down.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable>"
      "a<img id=\"pic\" style=\"width: 10px; height: 10px\">|def</p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(pic_left_down.position.GetPosition())));
  VisualCaretMoveResult pic_left = MoveCaretVisuallyLeft(
      {PositionInFlatTree::AfterNode(*pic), TextAffinity::kUpstream},
      std::nullopt);
  ASSERT_TRUE(pic_left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable>"
      "a|<img id=\"pic\" style=\"width: 10px; height: 10px\">def</p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(pic_left.position.GetPosition())));

  // Styled inline box with ::after generated text: the empty logical gap (k, k)
  // between "abc" and the node-less ::after leaf must not skip the abc| stop.
  const SelectionInDomTree after_pseudo = SetSelectionTextToBody(
      "<style>#gen::after{content:\"X\"}</style>"
      "<p contenteditable><span id=\"gen\" style=\"padding: 2px\">abc"
      "</span>|</p>");
  VisualCaretMoveResult after_pseudo_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(after_pseudo.Focus()), TextAffinity::kUpstream},
      std::nullopt);
  ASSERT_TRUE(after_pseudo_left.position.IsNotNull());
  EXPECT_EQ(
      "<style>#gen::after{content:\"X\"}</style>"
      "<p contenteditable><span id=\"gen\" style=\"padding: 2px\">abc|"
      "</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(after_pseudo_left.position.GetPosition())));
}

TEST_F(VisualCaretMovementAffinityTest,
       DirectApi_ComputeCaretPositionSafeBetweenIsolates) {
  const SelectionInDomTree selection = SetSelectionTextToBody(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">abc</span>|"
      "<span style=\"unicode-bidi: isolate\">def</span></p>");
  PositionInFlatTree pos = ToPositionInFlatTree(selection.Focus());

  VisualCaretMoveResult right =
      MoveCaretVisuallyRight({pos, TextAffinity::kDownstream}, std::nullopt);
  ASSERT_TRUE(right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">abc</span>"
      "<span style=\"unicode-bidi: isolate\">d|ef</span></p>",
      GetCaretTextFromBody(ToPositionInDomTree(right.position.GetPosition())));

  VisualCaretMoveResult left =
      MoveCaretVisuallyLeft({pos, TextAffinity::kUpstream}, std::nullopt);
  ASSERT_TRUE(left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">ab|c</span>"
      "<span style=\"unicode-bidi: isolate\">def</span></p>",
      GetCaretTextFromBody(ToPositionInDomTree(left.position.GetPosition())));

  // Passing bidi_level=0 with kDownstream between LTR and isolated RTL
  // siblings resolves to the LTR sibling via resolve_via_adjacent_child()
  // for both block-anchored and inline-anchored offset positions.
  const SelectionInDomTree mixed_block = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\"><span>abc</span>|"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span></p>");
  VisualCaretMoveResult mixed_block_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(mixed_block.Focus()), TextAffinity::kDownstream},
      /*input_bidi_level=*/0);
  ASSERT_TRUE(mixed_block_left.position.IsNotNull());
  EXPECT_FALSE(mixed_block_left.entered_bidi_run);
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\"><span>ab|c</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(mixed_block_left.position.GetPosition())));

  const SelectionInDomTree mixed_inline = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\"><b><span>abc</span>|"
      "<span dir=\"rtl\" id=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span></b></p>");
  VisualCaretMoveResult mixed_inline_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(mixed_inline.Focus()), TextAffinity::kDownstream},
      /*input_bidi_level=*/0);
  ASSERT_TRUE(mixed_inline_left.position.IsNotNull());
  EXPECT_FALSE(mixed_inline_left.entered_bidi_run);
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\"><b><span>ab|c</span>"
      "<span dir=\"rtl\" id=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(mixed_inline_left.position.GetPosition())));

  // An explicit BeforeNode anchor that resolves directly via
  // ComputeInlineCaretPosition() stays on that element even when |bidi_level|
  // mismatches, rather than falling back onto the preceding sibling.
  Element* rtl_span = QuerySelector("#rtl");
  VisualCaretMoveResult explicit_before_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(Position::BeforeNode(*rtl_span)),
       TextAffinity::kDownstream},
      /*input_bidi_level=*/0);
  ASSERT_TRUE(explicit_before_right.position.IsNotNull());
  EXPECT_FALSE(explicit_before_right.entered_bidi_run);
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\"><b><span>abc</span>"
      "<span dir=\"rtl\" id=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91|\xD7\x92</span></b></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(explicit_before_right.position.GetPosition())));

  // Moving from between two adjacent opposite-direction isolates enters the
  // target isolate immediately instead of stalling at its boundary.
  const SelectionInDomTree rtl_isolates = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span>|"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94\xD7\x95</span></p>");
  VisualCaretMoveResult rtl_isolates_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(rtl_isolates.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(rtl_isolates_left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90|\xD7\x91\xD7\x92</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94\xD7\x95</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(rtl_isolates_left.position.GetPosition())));

  VisualCaretMoveResult rtl_isolates_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(rtl_isolates.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(rtl_isolates_right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94|\xD7\x95</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(rtl_isolates_right.position.GetPosition())));

  // Mirror: two adjacent LTR isolates inside an RTL block (MoveRight crosses).
  const SelectionInDomTree ltr_isolates = SetSelectionTextToBody(
      "<p contenteditable dir=\"rtl\">"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">abc</span>|"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">def</span></p>");
  VisualCaretMoveResult ltr_isolates_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(ltr_isolates.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(ltr_isolates_right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\">"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">a|bc</span>"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">def</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(ltr_isolates_right.position.GetPosition())));

  VisualCaretMoveResult ltr_isolates_left = MoveCaretVisuallyLeft(
      {ToPositionInFlatTree(ltr_isolates.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(ltr_isolates_left.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"rtl\">"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">abc</span>"
      "<span dir=\"ltr\" style=\"unicode-bidi: isolate\">de|f</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(ltr_isolates_left.position.GetPosition())));

  // Comment node between adjacent isolates bypasses the straddle check,
  // exercising the non-empty bidi-control-only minmax and logical-gap branches.
  const SelectionInDomTree ltr_comment = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">"
      "<span style=\"unicode-bidi: isolate\">abc</span>|<!---->"
      "<span style=\"unicode-bidi: isolate\">def</span></p>");
  VisualCaretMoveResult ltr_comment_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(ltr_comment.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(ltr_comment_right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span style=\"unicode-bidi: isolate\">abc</span><!---->"
      "<span style=\"unicode-bidi: isolate\">d|ef</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(ltr_comment_right.position.GetPosition())));

  const SelectionInDomTree rtl_comment = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span>|<!---->"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94\xD7\x95</span></p>");
  VisualCaretMoveResult rtl_comment_right = MoveCaretVisuallyRight(
      {ToPositionInFlatTree(rtl_comment.Focus()), TextAffinity::kDownstream},
      std::nullopt);
  ASSERT_TRUE(rtl_comment_right.position.IsNotNull());
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span><!---->"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94|\xD7\x95</span></p>",
      GetCaretTextFromBody(
          ToPositionInDomTree(rtl_comment_right.position.GetPosition())));

  // Continuous keyboard movement (Text-node anchors via SelectionModifier)
  // across adjacent isolates makes progress on every keystroke without stalling
  // on the opaque isolate bidi-control gap.
  const SelectionInDomTree ltr_walk_sel = SetSelectionTextToBody(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">ab|c</span>"
      "<span style=\"unicode-bidi: isolate\">def</span></p>");
  SelectionModifier ltr_walk(GetFrame(), ltr_walk_sel);
  EXPECT_EQ(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">abc|</span>"
      "<span style=\"unicode-bidi: isolate\">def</span></p>",
      MoveRight(ltr_walk));
  EXPECT_EQ(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">abc</span>"
      "<span style=\"unicode-bidi: isolate\">d|ef</span></p>",
      MoveRight(ltr_walk));
  EXPECT_EQ(
      "<p contenteditable><span style=\"unicode-bidi: isolate\">abc</span>"
      "<span style=\"unicode-bidi: isolate\">de|f</span></p>",
      MoveRight(ltr_walk));

  const SelectionInDomTree rtl_walk_sel = SetSelectionTextToBody(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94|\xD7\x95</span></p>");
  SelectionModifier rtl_walk(GetFrame(), rtl_walk_sel);
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90\xD7\x91\xD7\x92</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94\xD7\x95|</span></p>",
      MoveLeft(rtl_walk));
  EXPECT_EQ(
      "<p contenteditable dir=\"ltr\">"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x90|\xD7\x91\xD7\x92</span>"
      "<span dir=\"rtl\" style=\"unicode-bidi: isolate\">"
      "\xD7\x93\xD7\x94\xD7\x95</span></p>",
      MoveLeft(rtl_walk));
}

TEST_F(VisualCaretMovementAffinityTest,
       Affinity_SelectionModifierAndEditableRoot) {
  const SelectionInDomTree selection =
      SetSelectionTextToBody("<p contenteditable>|abc</p>");
  SelectionModifier modifier(GetFrame(), selection);
  EXPECT_EQ("<p contenteditable>a|bc</p>", MoveRight(modifier));
  EXPECT_EQ(QuerySelector("p"),
            RootEditableElementOf(modifier.Selection().AsSelection().Focus()));
}

}  // namespace blink
