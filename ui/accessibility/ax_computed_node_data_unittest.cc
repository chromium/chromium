// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_computed_node_data.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_position.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_data.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_observer.h"
#include "ui/accessibility/ax_word_boundary_cache.h"
#include "ui/accessibility/test_single_ax_tree_manager.h"

namespace ui {

namespace {

class AXComputedNodeDataTest : public ::testing::Test,
                               public TestSingleAXTreeManager {
 public:
  AXComputedNodeDataTest();
  ~AXComputedNodeDataTest() override;
  AXComputedNodeDataTest(const AXComputedNodeDataTest& other) = delete;
  AXComputedNodeDataTest& operator=(const AXComputedNodeDataTest& other) =
      delete;

  void SetUp() override;

 protected:
  // Numbers at the end of variable names indicate their position under the
  // root.
  AXNodeData root_;
  AXNodeData paragraph_0_;
  AXNodeData static_text_0_0_ignored_;
  AXNodeData paragraph_1_ignored_;
  AXNodeData static_text_1_0_;
  AXNodeData paragraph_2_ignored_;
  AXNodeData link_2_0_ignored_;
  AXNodeData static_text_2_0_0_;
  AXNodeData static_text_2_0_1_;

  raw_ptr<AXNode> root_node_;
};

AXComputedNodeDataTest::AXComputedNodeDataTest() = default;
AXComputedNodeDataTest::~AXComputedNodeDataTest() = default;

void AXComputedNodeDataTest::SetUp() {
  // ++kRootWebArea contenteditable
  // ++++kParagraph
  // ++++++kStaticText IGNORED "i"
  // ++++kParagraph IGNORED
  // ++++++kStaticText "t_1"
  // ++++kParagraph IGNORED
  // ++++++kLink IGNORED
  // ++++++++kStaticText "s+t++2...0.  0"
  // ++++++++kStaticText "s t\n2\r0\r\n1"

  root_.id = 1;
  paragraph_0_.id = 2;
  static_text_0_0_ignored_.id = 3;
  paragraph_1_ignored_.id = 4;
  static_text_1_0_.id = 5;
  paragraph_2_ignored_.id = 6;
  link_2_0_ignored_.id = 7;
  static_text_2_0_0_.id = 8;
  static_text_2_0_1_.id = 9;

  root_.role = ax::mojom::Role::kRootWebArea;
  root_.AddBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot,
                         true);
  root_.child_ids = {paragraph_0_.id, paragraph_1_ignored_.id,
                     paragraph_2_ignored_.id};

  paragraph_0_.role = ax::mojom::Role::kParagraph;
  paragraph_0_.AddBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject,
                                true);
  paragraph_0_.child_ids = {static_text_0_0_ignored_.id};

  static_text_0_0_ignored_.role = ax::mojom::Role::kStaticText;
  static_text_0_0_ignored_.AddState(ax::mojom::State::kIgnored);
  // Ignored text should not appear anywhere and should not be used to separate
  // words.
  static_text_0_0_ignored_.SetName("i");

  paragraph_1_ignored_.role = ax::mojom::Role::kParagraph;
  paragraph_1_ignored_.AddState(ax::mojom::State::kIgnored);
  paragraph_1_ignored_.AddBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject, true);
  paragraph_1_ignored_.child_ids = {static_text_1_0_.id};

  static_text_1_0_.role = ax::mojom::Role::kStaticText;
  // An underscore should separate words.
  static_text_1_0_.SetName("t_1");

  paragraph_2_ignored_.role = ax::mojom::Role::kParagraph;
  paragraph_2_ignored_.AddState(ax::mojom::State::kIgnored);
  paragraph_2_ignored_.AddBoolAttribute(
      ax::mojom::BoolAttribute::kIsLineBreakingObject, true);
  paragraph_2_ignored_.child_ids = {link_2_0_ignored_.id};

  link_2_0_ignored_.role = ax::mojom::Role::kLink;
  link_2_0_ignored_.AddState(ax::mojom::State::kLinked);
  link_2_0_ignored_.AddState(ax::mojom::State::kIgnored);
  link_2_0_ignored_.child_ids = {static_text_2_0_0_.id, static_text_2_0_1_.id};

  static_text_2_0_0_.role = ax::mojom::Role::kStaticText;
  // A series of punctuation marks, or a stretch of whitespace should separate
  // words.
  static_text_2_0_0_.SetName("s+t++2...0.  0");

  static_text_2_0_1_.role = ax::mojom::Role::kStaticText;
  // Both a carage return as well as a line break should separate lines, but not
  // a space character.
  static_text_2_0_1_.SetName("s t\n2\r0\r\n1");

  AXTreeUpdate initial_state;
  initial_state.root_id = root_.id;
  initial_state.nodes = {root_,
                         paragraph_0_,
                         static_text_0_0_ignored_,
                         paragraph_1_ignored_,
                         static_text_1_0_,
                         paragraph_2_ignored_,
                         link_2_0_ignored_,
                         static_text_2_0_0_,
                         static_text_2_0_1_};
  initial_state.has_tree_data = true;

  AXTreeData tree_data;
  tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
  tree_data.title = "Application";
  initial_state.tree_data = tree_data;

  auto tree = std::make_unique<AXTree>();
  ASSERT_TRUE(tree->Unserialize(initial_state)) << tree->error();
  root_node_ = tree->root();
  ASSERT_EQ(root_.id, root_node_->id());

  // `SetTree` is defined in our `TestSingleAXTreeManager` superclass and it
  // passes ownership of the created AXTree to the manager.
  SetTree(std::move(tree));
}

}  // namespace

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::SizeIs;
using ::testing::StrEq;

TEST_F(AXComputedNodeDataTest, UnignoredValues) {
  const AXNode* paragraph_0_node = root_node_->GetChildAtIndex(0);
  const AXNode* static_text_0_0_ignored_node =
      paragraph_0_node->GetChildAtIndex(0);
  const AXNode* paragraph_1_ignored_node = root_node_->GetChildAtIndex(1);
  const AXNode* static_text_1_0_node =
      paragraph_1_ignored_node->GetChildAtIndex(0);
  const AXNode* paragraph_2_ignored_node = root_node_->GetChildAtIndex(2);
  const AXNode* link_2_0_ignored_node =
      paragraph_2_ignored_node->GetChildAtIndex(0);
  const AXNode* static_text_2_0_0_node =
      link_2_0_ignored_node->GetChildAtIndex(0);
  const AXNode* static_text_2_0_1_node =
      link_2_0_ignored_node->GetChildAtIndex(1);

  // Perform the checks twice to ensure that caching returns the same values.
  for (int i = 0; i < 2; ++i) {
    EXPECT_EQ(
        0,
        root_node_->GetComputedNodeData().GetOrComputeUnignoredIndexInParent());
    EXPECT_EQ(0, paragraph_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredIndexInParent());
    EXPECT_EQ(1, static_text_1_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredIndexInParent());
    EXPECT_EQ(2, static_text_2_0_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredIndexInParent());
    EXPECT_EQ(3, static_text_2_0_1_node->GetComputedNodeData()
                     .GetOrComputeUnignoredIndexInParent());

    EXPECT_EQ(
        kInvalidAXNodeID,
        root_node_->GetComputedNodeData().GetOrComputeUnignoredParentID());
    EXPECT_EQ(nullptr,
              root_node_->GetComputedNodeData().GetOrComputeUnignoredParent());
    EXPECT_FALSE(root_node_->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), paragraph_0_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(
        root_node_,
        paragraph_0_node->GetComputedNodeData().GetOrComputeUnignoredParent());
    EXPECT_FALSE(paragraph_0_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(paragraph_0_node->id(),
              static_text_0_0_ignored_node->GetComputedNodeData()
                  .GetOrComputeUnignoredParentID());
    EXPECT_EQ(paragraph_0_node,
              static_text_0_0_ignored_node->GetComputedNodeData()
                  .GetOrComputeUnignoredParent());
    EXPECT_TRUE(static_text_0_0_ignored_node->GetComputedNodeData()
                    .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), paragraph_1_ignored_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, paragraph_1_ignored_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(paragraph_1_ignored_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), static_text_1_0_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, static_text_1_0_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(static_text_1_0_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), paragraph_2_ignored_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, paragraph_2_ignored_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(paragraph_2_ignored_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), link_2_0_ignored_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, link_2_0_ignored_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(link_2_0_ignored_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), static_text_2_0_0_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, static_text_2_0_0_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(static_text_2_0_0_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());
    EXPECT_EQ(root_node_->id(), static_text_2_0_1_node->GetComputedNodeData()
                                    .GetOrComputeUnignoredParentID());
    EXPECT_EQ(root_node_, static_text_2_0_1_node->GetComputedNodeData()
                              .GetOrComputeUnignoredParent());
    EXPECT_FALSE(static_text_2_0_1_node->GetComputedNodeData()
                     .GetOrComputeIsDescendantOfPlatformLeaf());

    EXPECT_EQ(
        4, root_node_->GetComputedNodeData().GetOrComputeUnignoredChildCount());
    EXPECT_EQ(0, paragraph_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredChildCount());
    EXPECT_EQ(0, static_text_1_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredChildCount());
    EXPECT_EQ(0, static_text_2_0_0_node->GetComputedNodeData()
                     .GetOrComputeUnignoredChildCount());
    EXPECT_EQ(0, static_text_2_0_1_node->GetComputedNodeData()
                     .GetOrComputeUnignoredChildCount());
    EXPECT_THAT(
        root_node_->GetComputedNodeData().GetOrComputeUnignoredChildIDs(),
        ElementsAre(paragraph_0_.id, static_text_1_0_.id, static_text_2_0_0_.id,
                    static_text_2_0_1_.id));
  }
}

TEST_F(AXComputedNodeDataTest, CanComputeAttribute) {
  EXPECT_TRUE(root_node_->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue));
  EXPECT_FALSE(root_node_->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(root_node_->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kWordStarts));
  EXPECT_FALSE(root_node_->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));

  AXNode* paragraph_0_node = root_node_->GetChildAtIndex(0);
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue));
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(paragraph_0_node->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kWordStarts));
  EXPECT_FALSE(paragraph_0_node->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));

  // By removing the `ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot`
  // attribute, the root is no longer a content editable.
  root_.RemoveBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot);
  root_.AddIntListAttribute(ax::mojom::IntListAttribute::kLabelledbyIds,
                            {static_text_0_0_ignored_.id});
  paragraph_0_.AddStringAttribute(ax::mojom::StringAttribute::kValue,
                                  "New: \nvalue.");
  paragraph_0_.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "p");
  paragraph_0_.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                   {0, 4});

  AXTreeUpdate tree_update;
  tree_update.root_id = root_.id;
  tree_update.nodes = {root_, paragraph_0_};

  ASSERT_TRUE(GetTree()->Unserialize(tree_update));
  root_node_ = GetTree()->root();
  ASSERT_EQ(root_.id, root_node_->id());

  // Computing the value attribute is only supported on non-atomic text fields.
  EXPECT_FALSE(root_node_->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue));
  EXPECT_FALSE(root_node_->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(root_node_->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kWordStarts));
  EXPECT_TRUE(root_node_->HasIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));
  EXPECT_FALSE(root_node_->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));

  paragraph_0_node = root_node_->GetChildAtIndex(0);
  // However, for maximum flexibility, if the value attribute is already present
  // in the node's data we should use it without checking if the role supports
  // it.
  EXPECT_TRUE(
      paragraph_0_node->HasStringAttribute(ax::mojom::StringAttribute::kValue));
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue));
  EXPECT_TRUE(paragraph_0_node->HasStringAttribute(
      ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kHtmlTag));
  EXPECT_TRUE(paragraph_0_node->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kWordStarts));
  EXPECT_FALSE(paragraph_0_node->CanComputeIntListAttribute(
      ax::mojom::IntListAttribute::kLabelledbyIds));
}

TEST_F(AXComputedNodeDataTest, ComputeAttribute) {
  // Embedded object behavior is dependant on platform. We manually set it to a
  // specific value so that test results are consistent across platforms.
  ScopedAXEmbeddedObjectBehaviorSetter embedded_object_behaviour(
      AXEmbeddedObjectBehavior::kSuppressCharacter);

  // Line breaks should be inserted between each paragraph to mirror how HTML's
  // "textContent" works.
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttributeUTF8(
                  ax::mojom::StringAttribute::kValue),
              StrEq("\nt_1\ns+t++2...0.  0s t\n2\r0\r\n1"));

  // Boundaries are delimited by a vertical bar, '|'.
  // Words: "|t|_|1s|+|t|++|2|...|0|.  |0s| |t|\n|2|\r|0|\r\n|1|".
  int32_t word_starts[] = {0, 5, 8, 12, 16, 19, 21, 23, 26};
  int32_t word_ends[] = {4, 6, 9, 13, 18, 20, 22, 24, 27};
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordStarts),
              ElementsAreArray(word_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordEnds),
              ElementsAreArray(word_ends));

  // Lines: "|t_1s+t++2...0.  0s t|\n|2|\r|0|\r\n|1|".
  int32_t line_starts[] = {0, 21, 23, 26};
  int32_t line_ends[] = {21, 23, 26, 27};
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineStarts),
              ElementsAreArray(line_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineEnds),
              ElementsAreArray(line_ends));

  // Sentences: "|t_1s+t++2...0.|  |0s t|\n|2|\r|0|\r\n|1|".
  int32_t sentence_starts[] = {0, 21, 23, 26};
  int32_t sentence_ends[] = {21, 23, 26, 27};
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceStarts),
              ElementsAreArray(sentence_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceEnds),
              ElementsAreArray(sentence_ends));

  AXNode* paragraph_0_node = root_node_->GetChildAtIndex(0);
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue))
      << "The static text child should be ignored.";

  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordStarts),
              SizeIs(0));
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordEnds),
              SizeIs(0));
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineStarts),
              SizeIs(0));
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineEnds),
              SizeIs(0));
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceStarts),
              SizeIs(0));
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceEnds),
              SizeIs(0));

  // By removing the `ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot`
  // attribute, the root is no longer a content editable.
  root_.RemoveBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot);
  paragraph_0_.AddStringAttribute(ax::mojom::StringAttribute::kValue,
                                  "New: \nvalue.");
  // Word starts/ends are intentionally set to the wrong values to ensure that
  // `AXNodeData` takes priority over `AXComputedNodeData` if present.
  std::vector<int32_t> wrong_word_starts = {1, 5};
  std::vector<int32_t> wrong_word_ends = {6, 8};
  paragraph_0_.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                   wrong_word_starts);
  paragraph_0_.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds,
                                   wrong_word_ends);

  AXTreeUpdate tree_update;
  tree_update.root_id = root_.id;
  tree_update.nodes = {root_, paragraph_0_};

  ASSERT_TRUE(GetTree()->Unserialize(tree_update));
  root_node_ = GetTree()->root();
  ASSERT_EQ(root_.id, root_node_->id());

  EXPECT_FALSE(
      root_node_->CanComputeStringAttribute(ax::mojom::StringAttribute::kValue))
      << "Computing the value attribute is only supported on non-atomic text "
         "fields.";

  // No change to the various boundaries should have been observed since the
  // root's text content hasn't changed.
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordStarts),
              ElementsAreArray(word_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kWordEnds),
              ElementsAreArray(word_ends));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineStarts),
              ElementsAreArray(line_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kLineEnds),
              ElementsAreArray(line_ends));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceStarts),
              ElementsAreArray(sentence_starts));
  EXPECT_THAT(root_node_->GetComputedNodeData().ComputeAttribute(
                  ax::mojom::IntListAttribute::kSentenceEnds),
              ElementsAreArray(sentence_ends));

  paragraph_0_node = root_node_->GetChildAtIndex(0);
  EXPECT_FALSE(paragraph_0_node->CanComputeStringAttribute(
      ax::mojom::StringAttribute::kValue));
  EXPECT_THAT(
      paragraph_0_node->GetStringAttribute(ax::mojom::StringAttribute::kValue),
      StrEq("New: \nvalue."))
      << "For maximum flexibility, if the value attribute is already present "
         "in the node's data we should use it without checking if the role "
         "supports it.";

  // Word starts/ends are intentionally set to the wrong values in `AXNodeData`.
  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kWordStarts),
              ElementsAreArray(wrong_word_starts))
      << "`AXNodeData` should take priority over `AXComputedNodeData`, if "
         "present.";

  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kWordEnds),
              ElementsAreArray(wrong_word_ends))
      << "`AXNodeData` should take priority over `AXComputedNodeData`, if "
         "present.";

  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kLineStarts),
              ElementsAre());
  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kLineEnds),
              ElementsAre());
  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kSentenceStarts),
              ElementsAre());
  EXPECT_THAT(paragraph_0_node->GetIntListAttribute(
                  ax::mojom::IntListAttribute::kSentenceEnds),
              ElementsAre());
}

TEST_F(AXComputedNodeDataTest, GetOrComputeTextContent) {
  // Embedded object behavior is dependant on platform. We manually set it to a
  // specific value so that test results are consistent across platforms.
  ScopedAXEmbeddedObjectBehaviorSetter embedded_object_behaviour(
      AXEmbeddedObjectBehavior::kSuppressCharacter);

  EXPECT_THAT(root_node_->GetComputedNodeData()
                  .GetOrComputeTextContentWithParagraphBreaksUTF8(),
              StrEq("\nt_1\ns+t++2...0.  0s t\n2\r0\r\n1"));
  EXPECT_THAT(root_node_->GetComputedNodeData().GetOrComputeTextContentUTF8(),
              StrEq("t_1s+t++2...0.  0s t\n2\r0\r\n1"));
  EXPECT_EQ(
      root_node_->GetComputedNodeData().GetOrComputeTextContentLengthUTF8(),
      27);

  // Paragraph_0's text is ignored. Ignored text should not be visible.
  const AXNode* paragraph_0_node = root_node_->GetChildAtIndex(0);
  EXPECT_THAT(paragraph_0_node->GetComputedNodeData()
                  .GetOrComputeTextContentWithParagraphBreaksUTF8(),
              StrEq(""));
  EXPECT_THAT(
      paragraph_0_node->GetComputedNodeData().GetOrComputeTextContentUTF8(),
      StrEq(""));
  EXPECT_EQ(paragraph_0_node->GetComputedNodeData()
                .GetOrComputeTextContentLengthUTF8(),
            0);

  // The two incarnations of the "TextContent" methods should behave identically
  // when line breaks are manually inserted via e.g. a <br> element in HTML, as
  // this case demonstrates.
  const AXNode* paragraph_2_ignored_node = root_node_->GetChildAtIndex(2);
  EXPECT_THAT(paragraph_2_ignored_node->GetComputedNodeData()
                  .GetOrComputeTextContentWithParagraphBreaksUTF8(),
              StrEq("s+t++2...0.  0s t\n2\r0\r\n1"));
  EXPECT_THAT(paragraph_2_ignored_node->GetComputedNodeData()
                  .GetOrComputeTextContentUTF8(),
              StrEq("s+t++2...0.  0s t\n2\r0\r\n1"));
  EXPECT_EQ(paragraph_2_ignored_node->GetComputedNodeData()
                .GetOrComputeTextContentLengthUTF8(),
            24);
}

namespace {

using Role = ax::mojom::Role;
using Lists = ax::mojom::IntListAttribute;

AXNodeData Node(AXNodeID id,
                Role role,
                std::vector<AXNodeID> children = {},
                std::string_view name = {}) {
  AXNodeData n;
  n.id = id;
  n.role = role;
  n.child_ids = std::move(children);
  if (!name.empty()) {
    n.SetName(std::string(name));
  }
  return n;
}

void AppendTextAndBox(AXTreeUpdate& update,
                      AXNodeID text_id,
                      AXNodeID box_id,
                      std::string_view text) {
  update.nodes.push_back(Node(text_id, Role::kStaticText, {box_id}, text));
  update.nodes.push_back(Node(box_id, Role::kInlineTextBox, {}, text));
}

AXTreeUpdate SplitWord(std::string_view second = "lo") {
  AXTreeUpdate update;
  update.root_id = 1;
  update.nodes = {Node(1, Role::kRootWebArea, {2, 4})};
  AppendTextAndBox(update, 2, 3, "hel");
  AppendTextAndBox(update, 4, 5, second);
  return update;
}

AXNodeData Paragraph(AXNodeID id, std::vector<AXNodeID> children) {
  auto paragraph = Node(id, Role::kParagraph, std::move(children));
  paragraph.AddBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject,
                             true);
  return paragraph;
}

AXTreeUpdate TwoWordScopes() {
  AXTreeUpdate update = SplitWord();
  update.nodes.front().child_ids = {6, 7};
  update.nodes.insert(update.nodes.begin() + 1, Paragraph(6, {2, 4}));
  update.nodes.push_back(Paragraph(7, {8}));
  AppendTextAndBox(update, 8, 9, "world");
  return update;
}

bool UpdateNode(AXTree& tree, const AXNodeData& node) {
  AXTreeUpdate update;
  update.nodes.push_back(node);
  return tree.Unserialize(update);
}

void ExpectWords(const AXTree& tree,
                 AXNodeID id,
                 std::vector<int32_t> starts,
                 std::vector<int32_t> ends) {
  SCOPED_TRACE(id);
  const AXNode* box = tree.GetFromId(id);
  ASSERT_TRUE(box);
  EXPECT_THAT(box->GetIntListAttribute(Lists::kWordStarts),
              testing::ElementsAreArray(starts));
  EXPECT_THAT(box->GetIntListAttribute(Lists::kWordEnds),
              testing::ElementsAreArray(ends));
}

}  // namespace

class AXBrowserWordTest : public testing::Test, public TestSingleAXTreeManager {
 protected:
  AXTree& InitBlinkTree(AXTreeUpdate update) {
    AXTree& tree = *Init(std::move(update));
    tree.SetBlinkWordBoundarySource(true);
    return tree;
  }

  static bool HasCachedScope(const AXTree& tree, AXNodeID id) {
    const AXNode* root = tree.GetFromId(id);
    if (!root) {
      return false;
    }
    const auto& cache = root->GetComputedNodeData().word_boundary_cache_;
    return cache &&
           cache->generation() == tree.GetWordBoundaryCacheGeneration();
  }

  // Check movement in both directions across SplitWord's "hel" and "lo".
  void ExpectWordNavigation(bool joined) const {
    const AXMovementOptions options{
        AXBoundaryBehavior::kCrossBoundary,
        AXBoundaryDetection::kDontCheckInitialPosition};
    auto left = CreateTextPosition(3, 0, ax::mojom::TextAffinity::kDownstream);
    auto right = CreateTextPosition(5, 2, ax::mojom::TextAffinity::kDownstream);
    auto end = left->CreateNextWordEndPosition(options);
    auto start = right->CreatePreviousWordStartPosition(options);
    EXPECT_EQ(joined ? 5 : 3, end->anchor_id());
    EXPECT_EQ(joined ? 2 : 3, end->text_offset());
    EXPECT_EQ(joined ? 3 : 5, start->anchor_id());
    EXPECT_EQ(0, start->text_offset());
  }

  void SetUp() override {
    if (!features::IsAccessibilityBrowserContextualWordBoundariesEnabled()) {
      GTEST_SKIP() << "Contextual offsets are desktop-only.";
    }
  }

 private:
  base::test::ScopedFeatureList flag_{
      features::kAccessibilityBrowserContextualWordBoundaries};
};

TEST_F(AXBrowserWordTest, PartialWordListsBlockJoinsFromBothSides) {
  for (Lists attr : {Lists::kWordStarts, Lists::kWordEnds}) {
    SCOPED_TRACE(attr);
    for (const auto& supplied :
         {std::vector<int32_t>{}, std::vector<int32_t>{2}}) {
      SCOPED_TRACE(testing::PrintToString(supplied));
      AXTreeUpdate update = SplitWord("lo---wor");
      update.nodes.back().AddIntListAttribute(attr, supplied);
      update.nodes.front().child_ids.push_back(6);
      AppendTextAndBox(update, 6, 7, "ld");
      AXTree& tree = InitBlinkTree(std::move(update));

      // Query one neighbor before the mixed box and one after. The missing
      // list uses ICU, which doesn't count the punctuation as a word.
      ExpectWords(tree, 3, {0}, {3});
      if (attr == Lists::kWordStarts) {
        ExpectWords(tree, 5, supplied, {2, 8});
      } else {
        ExpectWords(tree, 5, {0, 5}, supplied);
      }
      ExpectWords(tree, 7, {0}, {2});
    }
  }
}

TEST_F(AXBrowserWordTest, ParentOnlyRenameUpdatesNavigableWordEnd) {
  struct Observer : AXTreeObserver {
    void OnAtomicUpdateStarting(AXTree* tree,
                                const absl::flat_hash_set<AXNodeID>&,
                                const absl::flat_hash_set<AXNodeID>&) override {
      // Warm the child's caches at the last point the old tree is visible.
      const AXNode* box = tree->GetFromId(2);
      ASSERT_TRUE(box);
      EXPECT_EQ(u"go", box->GetTextContentUTF16());
      EXPECT_EQ(2, box->GetTextContentLengthUTF16());
      ExpectWords(*tree, 2, {0}, {2});
      started = true;
    }
    void OnAtomicUpdateFinished(AXTree* tree,
                                bool,
                                const std::vector<Change>&) override {
      const AXNode* box = tree->GetFromId(2);
      ASSERT_TRUE(box);
      EXPECT_EQ(u"today", box->GetTextContentUTF16());
      EXPECT_EQ(5, box->GetTextContentLengthUTF16());
      ExpectWords(*tree, 2, {0}, {5});
      finished = true;
    }
    bool started = false;
    bool finished = false;
  };

  auto box = Node(2, Role::kInlineTextBox);
  box.SetNameFrom(ax::mojom::NameFrom::kContents);
  for (bool opt_in_before_edit : {false, true}) {
    SCOPED_TRACE(opt_in_before_edit);
    AXTree& tree = *Init(Node(1, Role::kStaticText, {2}, "go"), box);
    tree.SetBlinkWordBoundarySource(opt_in_before_edit);
    Observer observer;
    tree.AddObserver(&observer);
    const bool updated =
        UpdateNode(tree, Node(1, Role::kStaticText, {2}, "today"));
    tree.RemoveObserver(&observer);
    ASSERT_TRUE(updated) << tree.error();
    EXPECT_TRUE(observer.started);
    EXPECT_TRUE(observer.finished);

    tree.SetBlinkWordBoundarySource(true);
    auto start = CreateTextPosition(2, 0, ax::mojom::TextAffinity::kDownstream);
    auto end = start->CreateNextWordEndPosition(
        {AXBoundaryBehavior::kStopAtAnchorBoundary,
         AXBoundaryDetection::kDontCheckInitialPosition});
    ASSERT_FALSE(end->IsNullPosition());
    EXPECT_EQ(5, end->text_offset());
    EXPECT_TRUE(end->AtEndOfWord());

    // The word count can also change without changing the length.
    ASSERT_TRUE(UpdateNode(tree, Node(1, Role::kStaticText, {2}, "to go")));
    EXPECT_EQ(u"to go", tree.GetFromId(2)->GetTextContentUTF16());
    ExpectWords(tree, 2, {0, 3}, {2, 5});
  }
}

TEST_F(AXBrowserWordTest, RetainedBoxLosesAndRegainsInheritedText) {
  auto box = Node(2, Role::kInlineTextBox);
  box.SetNameFrom(ax::mojom::NameFrom::kContents);
  AXTreeUpdate add_sibling;
  add_sibling.nodes = {Node(1, Role::kStaticText, {2, 3}),
                       Node(3, Role::kInlineTextBox)};
  AXTreeUpdate change_role;
  change_role.nodes = {Node(1, Role::kGenericContainer, {2})};

  for (const auto& edit : {add_sibling, change_role}) {
    SCOPED_TRACE(edit.ToString());
    AXTree& tree = *Init(Node(1, Role::kStaticText, {2}, "go"), box);
    const AXNode* child = tree.GetFromId(2);
    ASSERT_TRUE(child);
    EXPECT_EQ("go", child->GetNameUTF8());
    EXPECT_EQ(2, child->GetTextContentLengthUTF16());
    ExpectWords(tree, 2, {0}, {2});

    // The parent loses its name without resending box 2. The box must
    // discard both its inherited text and its local ICU offsets.
    ASSERT_TRUE(tree.Unserialize(edit)) << tree.error();
    ASSERT_EQ(child, tree.GetFromId(2));
    EXPECT_TRUE(child->GetTextContentUTF8().empty());
    EXPECT_EQ(0, child->GetTextContentLengthUTF16());
    ExpectWords(tree, 2, {}, {});

    ASSERT_TRUE(UpdateNode(tree, Node(1, Role::kStaticText, {2}, "today")));
    ASSERT_EQ(child, tree.GetFromId(2));
    EXPECT_EQ("today", child->GetNameUTF8());
    EXPECT_EQ(5, child->GetTextContentLengthUTF16());
    ExpectWords(tree, 2, {0}, {5});
  }
}

TEST_F(AXBrowserWordTest, ParentOnlyEditUpdatesNeighboringWordOffsets) {
  AXTreeUpdate update = SplitWord();
  // Box 5 inherits "lo" from StaticText 4. Warm its node-local ICU cache.
  update.nodes.back().RemoveStringAttribute(ax::mojom::StringAttribute::kName);
  AXTree tree(update);
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {0}, {2});
  tree.SetBlinkWordBoundarySource(true);
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 5, {}, {2});

  // "hel" + "lo" becomes "hel" + " lo". Neither inline box is in the update.
  ASSERT_TRUE(UpdateNode(tree, Node(4, Role::kStaticText, {5}, " lo")));
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {1}, {3});

  tree.SetBlinkWordBoundarySource(false);
  ExpectWords(tree, 5, {1}, {3});
}

TEST_F(AXBrowserWordTest, SharedRunsFollowScopeRootLifetime) {
  AXTree& tree = InitBlinkTree(TwoWordScopes());
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 9, {0}, {5});
  EXPECT_TRUE(HasCachedScope(tree, 6));
  EXPECT_FALSE(HasCachedScope(tree, 3));

  // The paragraph's own ICU offsets and its boxes' unpaired offsets coexist.
  ExpectWords(tree, 6, {0}, {5});
  tree.GetFromId(3)->ClearComputedNodeData();
  EXPECT_TRUE(HasCachedScope(tree, 6));
  ExpectWords(tree, 5, {}, {2});

  tree.GetFromId(6)->ClearComputedNodeData();
  EXPECT_FALSE(HasCachedScope(tree, 6));
  EXPECT_TRUE(HasCachedScope(tree, 7));
  ExpectWords(tree, 5, {}, {2});
  EXPECT_TRUE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {});
}

TEST_F(AXBrowserWordTest, EditsAndBoxReplacementKeepOtherScopesWarm) {
  AXTree& tree = InitBlinkTree(TwoWordScopes());
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 9, {0}, {5});

  AXTreeData selection = tree.data();
  selection.sel_anchor_object_id = 2;
  selection.sel_focus_object_id = 2;
  selection.sel_anchor_offset = 1;
  selection.sel_focus_offset = 1;
  tree.UpdateDataForTesting(selection);
  EXPECT_TRUE(HasCachedScope(tree, 6));
  EXPECT_TRUE(HasCachedScope(tree, 7));

  // Edit "lo" in place, replace the box, then reuse its original ID.
  for (AXNodeID id : {5, 10, 5}) {
    SCOPED_TRACE(id);
    const char* text = id == 5 ? " lo" : "lo";
    AXTreeUpdate edit;
    AppendTextAndBox(edit, 4, id, text);
    ASSERT_TRUE(tree.Unserialize(edit));
    EXPECT_FALSE(HasCachedScope(tree, 6));
    EXPECT_TRUE(HasCachedScope(tree, 7));
    if (id == 5) {
      ExpectWords(tree, 3, {0}, {3});
      ExpectWords(tree, id, {1}, {3});
    } else {
      ExpectWords(tree, 3, {0}, {});
      ExpectWords(tree, id, {}, {2});
    }
    EXPECT_TRUE(HasCachedScope(tree, 6));
  }

  ASSERT_TRUE(UpdateNode(tree, Node(1, Role::kRootWebArea, {6})));
  EXPECT_TRUE(HasCachedScope(tree, 6));
}

TEST_F(AXBrowserWordTest, TreeContextChangesInvalidateUneditedScopes) {
  AXTree& tree = InitBlinkTree(TwoWordScopes());
  auto warm = [&] {
    ExpectWords(tree, 9, {0}, {5});
    EXPECT_TRUE(HasCachedScope(tree, 7));
  };
  warm();
  ExpectWords(tree, 3, {0}, {});
  AXTreeData focus = tree.data();
  focus.focus_id = 2;
  tree.UpdateDataForTesting(focus);

  // Refreshing paragraph 6 must not mark paragraph 7's old runs clean.
  EXPECT_FALSE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {});
  EXPECT_TRUE(HasCachedScope(tree, 6));
  EXPECT_FALSE(HasCachedScope(tree, 7));

  warm();
  tree.NotifyChildTreeConnectionChanged(tree.GetFromId(6), nullptr);
  EXPECT_FALSE(HasCachedScope(tree, 7));

  warm();
  ExpectWords(tree, 3, {0}, {});
  tree.SetBlinkWordBoundarySource(false);
  ExpectWords(tree, 3, {0}, {3});
  tree.SetBlinkWordBoundarySource(true);
  EXPECT_FALSE(HasCachedScope(tree, 7));
  ExpectWords(tree, 3, {0}, {});

  warm();
  // Move "lo" out of paragraph 6 without clearing the tree.
  AXTreeUpdate move;
  move.nodes = {Paragraph(6, {2}), Node(1, Role::kRootWebArea, {6, 4, 7})};
  AppendTextAndBox(move, 4, 5, "lo");
  ASSERT_TRUE(tree.Unserialize(move)) << tree.error();
  EXPECT_FALSE(HasCachedScope(tree, 7));
  ExpectWords(tree, 3, {0}, {3});

  warm();
  AXTreeUpdate clear;
  clear.node_id_to_clear = 6;
  clear.nodes = {Paragraph(6, {})};
  ASSERT_TRUE(tree.Unserialize(clear)) << tree.error();
  EXPECT_FALSE(HasCachedScope(tree, 7));
}

TEST_F(AXBrowserWordTest, AncestorChangesCannotReuseTheWrongWordMode) {
  AXTreeUpdate update = SplitWord();
  update.nodes.front().child_ids = {7};
  update.nodes.insert(
      update.nodes.begin() + 1,
      {Node(7, Role::kGenericContainer, {6}), Paragraph(6, {2, 4})});
  AXTree& tree = InitBlinkTree(std::move(update));
  ExpectWords(tree, 3, {0}, {});

  // Nested text forces local answers without evicting the paragraph's run.
  ASSERT_TRUE(UpdateNode(tree, Node(7, Role::kStaticText, {6})));
  EXPECT_TRUE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {0}, {2});

  // A meter limits traversal between its children, not inside the paragraph.
  ASSERT_TRUE(UpdateNode(tree, Node(7, Role::kMeter, {6})));
  ASSERT_TRUE(AXNodePosition::IsLeafNodeForTreePosition(*tree.GetFromId(7)));
  EXPECT_TRUE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 5, {}, {2});
  ExpectWordNavigation(/*joined=*/true);

  AXTreeUpdate edit;
  AppendTextAndBox(edit, 4, 5, " lo");
  ASSERT_TRUE(tree.Unserialize(edit));
  EXPECT_FALSE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {3});

  ASSERT_TRUE(UpdateNode(tree, Node(7, Role::kGenericContainer, {6})));
  EXPECT_TRUE(HasCachedScope(tree, 6));
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {1}, {3});
}

TEST_F(AXBrowserWordTest, NonTextLeafLimitsTraversalBetweenItsChildren) {
  AXTreeUpdate update = SplitWord();
  update.nodes.front().child_ids = {6, 8};
  update.nodes.insert(update.nodes.begin() + 1,
                      Node(6, Role::kGenericContainer, {2, 4}));
  AppendTextAndBox(update, 8, 9, "world");

  // Query either child or the text outside the meter first.
  for (AXNodeID first : {3, 5, 9}) {
    SCOPED_TRACE(first);
    AXTree& tree = InitBlinkTree(update);
    ExpectWords(tree, 3, {0}, {});

    auto meter = Node(6, Role::kMeter, {2, 4});
    ASSERT_TRUE(UpdateNode(tree, meter));
    ASSERT_TRUE(AXNodePosition::IsLeafNodeForTreePosition(*tree.GetFromId(6)));
    tree.GetFromId(first)->GetIntListAttribute(Lists::kWordStarts);
    ExpectWords(tree, 3, {0}, {3});
    ExpectWords(tree, 5, {0}, {2});
    ExpectWords(tree, 9, {0}, {5});
    ExpectWordNavigation(/*joined=*/false);

    // Giving the meter navigable text allows "hello", but not "helloworld".
    meter.SetName("hello");
    meter.SetNameFrom(ax::mojom::NameFrom::kContents);
    ASSERT_TRUE(UpdateNode(tree, meter));
    ASSERT_FALSE(AXNodePosition::IsLeafNodeForTreePosition(*tree.GetFromId(6)));
    tree.GetFromId(first)->GetIntListAttribute(Lists::kWordStarts);
    ExpectWords(tree, 3, {0}, {});
    ExpectWords(tree, 5, {}, {2});
    ExpectWords(tree, 9, {0}, {5});
    ExpectWordNavigation(/*joined=*/true);

    ASSERT_TRUE(UpdateNode(tree, update.nodes[1]));
    ExpectWords(tree, 3, {0}, {});
    ExpectWords(tree, 5, {}, {});
    ExpectWords(tree, 9, {}, {5});
  }
}

TEST_F(AXBrowserWordTest, NavigationLimitDoesNotChangeTheCacheOwner) {
  AXTreeUpdate update = SplitWord();
  update.nodes.front().child_ids = {6};
  update.nodes.insert(update.nodes.begin() + 1,
                      {Node(6, Role::kMeter, {7, 8}),
                       Node(7, Role::kGenericContainer, {2, 4})});
  AppendTextAndBox(update, 8, 9, "world");
  AXTree& tree = InitBlinkTree(std::move(update));

  // "hel" and "lo" share one child of the meter. "world" is in another.
  ExpectWords(tree, 5, {}, {2});
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 9, {0}, {5});
  EXPECT_TRUE(HasCachedScope(tree, 6));
  EXPECT_FALSE(HasCachedScope(tree, 7));
}

TEST_F(AXBrowserWordTest, BarriersPartitionRatherThanRejectTheParagraph) {
  for (Role role :
       {Role::kImage, Role::kGraphicsSymbol, Role::kDocCover, Role::kMeter,
        Role::kRuby, Role::kListMarker, Role::kIframe, Role::kButton}) {
    SCOPED_TRACE(role);
    AXTreeUpdate u = SplitWord();
    u.nodes[0].child_ids = {2, 4, 6, 7, 9};
    u.nodes.push_back(Node(6, role, {11}));
    u.nodes.push_back(Node(11, Role::kStaticText, {}, "marker"));
    AppendTextAndBox(u, 7, 8, "wor");
    AppendTextAndBox(u, 9, 10, "ld");
    AXTree& tree = InitBlinkTree(std::move(u));
    ExpectWords(tree, 10, {}, {2});
    ExpectWords(tree, 3, {0}, {});
    ExpectWords(tree, 5, {}, {2});
    ExpectWords(tree, 8, {0}, {});
  }
}

TEST_F(AXBrowserWordTest, WordSpansStayValidAsMoreHardLinesAreCached) {
  constexpr int kLines = 64;
  AXTreeUpdate u;
  u.root_id = 1;
  u.nodes = {Node(1, Role::kTextField, {2}), Node(2, Role::kStaticText)};
  for (int line = 0; line < kLines; ++line) {
    const AXNodeID id = 3 + line * 3;
    u.nodes[1].child_ids.insert(u.nodes[1].child_ids.end(),
                                {id, id + 1, id + 2});
    u.nodes.push_back(Node(id, Role::kInlineTextBox, {}, "ca"));
    u.nodes.push_back(Node(id + 1, Role::kInlineTextBox, {}, "fe"));
    u.nodes.push_back(Node(id + 2, Role::kInlineTextBox, {}, "\n"));
    u.nodes.back().AddBoolAttribute(
        ax::mojom::BoolAttribute::kIsLineBreakingObject, true);
    u.nodes.back().AddState(ax::mojom::State::kIgnored);
  }
  AXTree& tree = InitBlinkTree(std::move(u));
  const auto held = tree.GetFromId(4)->GetIntListAttribute(Lists::kWordEnds);
  for (int line = 1; line < kLines; ++line) {
    ExpectWords(tree, 3 + 3 * line, {0}, {});
    ExpectWords(tree, 4 + 3 * line, {}, {2});
  }
  EXPECT_THAT(held, testing::ElementsAre(2));
}

TEST_F(AXBrowserWordTest, HiddenTextOrUnknownChildCannotJoinStaticText) {
  auto hidden = Node(4, Role::kInlineTextBox, {}, "x");
  hidden.AddState(ax::mojom::State::kIgnored);
  for (const auto& barrier : {hidden, Node(4, Role::kGenericContainer)}) {
    SCOPED_TRACE(barrier.role);
    AXTreeUpdate u;
    u.root_id = 1;
    u.nodes = {Node(1, Role::kRootWebArea, {2}),
               Node(2, Role::kStaticText, {3, 4, 5}, "hello"),
               Node(3, Role::kInlineTextBox, {}, "hel"), barrier,
               Node(5, Role::kInlineTextBox, {}, "lo")};
    AXTree& tree = InitBlinkTree(std::move(u));
    ExpectWords(tree, 3, {0}, {3});
    ExpectWords(tree, 5, {0}, {2});
  }
}

TEST_F(AXBrowserWordTest, EmbeddedProducerDoesNotAcquireBlinkSemantics) {
  AXTreeUpdate u = SplitWord("---");
  u.nodes[0].child_ids = {6};
  u.nodes.insert(u.nodes.begin() + 1, Node(6, Role::kEmbeddedObject, {2, 4}));
  AXTree& tree = InitBlinkTree(std::move(u));
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {}, {});
}

TEST_F(AXBrowserWordTest, DifferentDirectionsAreNotOneRun) {
  AXTreeUpdate u = SplitWord();
  u.nodes[2].SetTextDirection(ax::mojom::WritingDirection::kRtl);
  u.nodes[4].SetTextDirection(ax::mojom::WritingDirection::kLtr);
  AXTree& tree = InitBlinkTree(u);
  ExpectWords(tree, 5, {0}, {2});
  ExpectWords(tree, 3, {0}, {3});
  u.nodes[4].SetTextDirection(ax::mojom::WritingDirection::kRtl);
  ASSERT_TRUE(UpdateNode(tree, u.nodes[4]));
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 5, {}, {2});
}

TEST_F(AXBrowserWordTest, DeepWrappersAndReusedIdsDoNotKeepOldRuns) {
  AXTreeUpdate u = SplitWord();
  std::vector<AXNodeData> wrappers;
  for (int id = 10; id < 510; ++id) {
    wrappers.push_back(Node(id, Role::kGenericContainer, {id + 1}));
  }
  wrappers.back().child_ids = u.nodes.front().child_ids;
  u.nodes.front().child_ids = {10};
  u.nodes.insert(u.nodes.begin() + 1, wrappers.begin(), wrappers.end());
  AXTree& tree = InitBlinkTree(std::move(u));
  ExpectWords(tree, 3, {0}, {});
  ExpectWords(tree, 5, {}, {2});
  AXTreeUpdate replacement = SplitWord(" lo");
  replacement.node_id_to_clear = 1;
  ASSERT_TRUE(tree.Unserialize(replacement));
  ExpectWords(tree, 3, {0}, {3});
  ExpectWords(tree, 5, {1}, {3});
}

TEST_F(AXBrowserWordTest, EmptyIsNotAnInferredMultiBoxName) {
  AXTreeUpdate u;
  u.root_id = 1;
  u.nodes = {Node(1, Role::kRootWebArea, {2}),
             Node(2, Role::kStaticText, {3, 4}, "parent"),
             Node(3, Role::kInlineTextBox), Node(4, Role::kInlineTextBox)};
  u.nodes[2].SetNameExplicitlyEmpty();
  u.nodes[3].SetNameFrom(ax::mojom::NameFrom::kContents);
  AXTree& tree = InitBlinkTree(std::move(u));
  ExpectWords(tree, 3, {}, {});
  ExpectWords(tree, 4, {}, {});
}

}  // namespace ui
