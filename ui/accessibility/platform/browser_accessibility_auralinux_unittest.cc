// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/browser_accessibility_auralinux.h"

#include <atk/atk.h>

#include <memory>
#include <string>
#include <vector>

#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/accessibility/platform/ax_platform_for_test.h"
#include "ui/accessibility/platform/ax_platform_node_auralinux.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/accessibility/platform/browser_accessibility_manager_auralinux.h"
#include "ui/accessibility/platform/test_ax_node_id_delegate.h"
#include "ui/accessibility/platform/test_ax_platform_tree_manager_delegate.h"
#include "ui/accessibility/test_ax_tree_update.h"

namespace ui {

class BrowserAccessibilityAuraLinuxTest : public ::testing::Test {
 public:
  BrowserAccessibilityAuraLinuxTest();

  BrowserAccessibilityAuraLinuxTest(const BrowserAccessibilityAuraLinuxTest&) =
      delete;
  BrowserAccessibilityAuraLinuxTest& operator=(
      const BrowserAccessibilityAuraLinuxTest&) = delete;

  ~BrowserAccessibilityAuraLinuxTest() override;

 protected:
  class SelectionDelegate : public TestAXPlatformTreeManagerDelegate {
   public:
    void AccessibilityPerformAction(const AXActionData& action) override {
      last_action = action;
    }
    AXActionData last_action;
  };

  std::unique_ptr<TestAXPlatformTreeManagerDelegate>
      test_browser_accessibility_delegate_;
  TestAXNodeIdDelegate node_id_delegate_;

 private:
  ScopedAXModeSetter ax_mode_setter;
  void SetUp() override;

   base::test::SingleThreadTaskEnvironment task_environment_;
};

BrowserAccessibilityAuraLinuxTest::BrowserAccessibilityAuraLinuxTest()
    : ax_mode_setter(kAXModeComplete) {}

BrowserAccessibilityAuraLinuxTest::~BrowserAccessibilityAuraLinuxTest() =
    default;

void BrowserAccessibilityAuraLinuxTest::SetUp() {
  test_browser_accessibility_delegate_ =
      std::make_unique<TestAXPlatformTreeManagerDelegate>();
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TestSimpleAtkText) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kStaticText;
  root_data.SetName("\xE2\x98\xBA Multiple Words");

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root_data), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AXPlatformNodeAuraLinux* root_obj =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot())
          ->GetNode();
  AtkObject* root_atk_object(root_obj->GetNativeViewAccessible());
  ASSERT_TRUE(ATK_IS_OBJECT(root_atk_object));
  ASSERT_TRUE(ATK_IS_TEXT(root_atk_object));
  g_object_ref(root_atk_object);

  AtkText* atk_text = ATK_TEXT(root_atk_object);

  auto verify_atk_text_contents = [&](const char* expected_text,
                                      int start_offset, int end_offset) {
    gchar* text = atk_text_get_text(atk_text, start_offset, end_offset);
    EXPECT_STREQ(expected_text, text);
    g_free(text);
  };

  verify_atk_text_contents("\xE2\x98\xBA Multiple Words", 0, -1);
  verify_atk_text_contents("Multiple Words", 2, -1);
  verify_atk_text_contents("\xE2\x98\xBA", 0, 1);

  EXPECT_EQ(16, atk_text_get_character_count(atk_text));

  g_object_unref(root_atk_object);

  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TestCompositeAtkText) {
  const std::string text1_name = "One two three.";
  const std::string text2_name = " Four five six.";
  const int text_name_len = text1_name.length() + text2_name.length();

  AXNodeData text1;
  text1.id = 11;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName(text1_name);

  AXNodeData text2;
  text2.id = 12;
  text2.role = ax::mojom::Role::kStaticText;
  text2.SetName(text2_name);

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(text1.id);
  root.child_ids.push_back(text2.id);

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root, text1, text2), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AXPlatformNodeAuraLinux* root_obj =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot())
          ->GetNode();
  AtkObject* root_atk_object(root_obj->GetNativeViewAccessible());

  ASSERT_TRUE(ATK_IS_OBJECT(root_atk_object));
  ASSERT_TRUE(ATK_IS_TEXT(root_atk_object));
  g_object_ref(root_atk_object);
  AtkText* atk_text = ATK_TEXT(root_atk_object);

  EXPECT_EQ(text_name_len, atk_text_get_character_count(atk_text));

  gchar* text = atk_text_get_text(atk_text, 0, -1);
  EXPECT_STREQ((text1_name + text2_name).c_str(), text);
  g_free(text);

  ASSERT_TRUE(ATK_IS_HYPERTEXT(root_atk_object));
  AtkHypertext* atk_hypertext = ATK_HYPERTEXT(root_atk_object);

  // There should be no hyperlinks in the node and trying to get one should
  // always return -1.
  EXPECT_EQ(0, atk_hypertext_get_n_links(atk_hypertext));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 0));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, -1));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 1));

  g_object_unref(root_atk_object);

  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TestComplexHypertext) {
  const std::string text1_name = "One two three.";
  const std::string combo_box_name = "City:";
  const std::string combo_box_value = "Happyland";
  const std::string text2_name = " Four five six.";
  const std::string check_box_name = "I agree";
  const std::string check_box_value = "Checked";
  const std::string radio_button_text_name = "Red";
  const std::string link_text_name = "Blue";
  // Each control (combo / check box, radio button and link) will be represented
  // by an embedded object character.
  const std::u16string string16_embed(
      1, AXPlatformNodeAuraLinux::kEmbeddedCharacter);
  const std::string embed = base::UTF16ToUTF8(string16_embed);
  const std::string root_hypertext =
      text1_name + embed + text2_name + embed + embed + embed;

  AXNodeData text1;
  text1.id = 11;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName(text1_name);

  AXNodeData combo_box;
  combo_box.id = 12;
  combo_box.role = ax::mojom::Role::kTextFieldWithComboBox;
  combo_box.AddState(ax::mojom::State::kEditable);
  combo_box.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "input");
  combo_box.AddStringAttribute(ax::mojom::StringAttribute::kInputType, "text");
  combo_box.SetName(combo_box_name);
  combo_box.SetValue(combo_box_value);

  AXNodeData text2;
  text2.id = 13;
  text2.role = ax::mojom::Role::kStaticText;
  text2.SetName(text2_name);

  AXNodeData check_box;
  check_box.id = 14;
  check_box.role = ax::mojom::Role::kCheckBox;
  check_box.SetCheckedState(ax::mojom::CheckedState::kTrue);
  check_box.SetName(check_box_name);
  // ARIA checkbox where the name is derived from its inner text.
  check_box.SetNameFrom(ax::mojom::NameFrom::kContents);
  check_box.SetValue(check_box_value);

  AXNodeData radio_button, radio_button_text;
  radio_button.id = 15;
  radio_button_text.id = 17;
  radio_button.role = ax::mojom::Role::kRadioButton;
  radio_button.SetName(radio_button_text_name);
  radio_button.SetNameFrom(ax::mojom::NameFrom::kContents);
  // Even though text is being appended as a child the radio button will be
  // be treated as a leaf because of AXNode::IsLeaf().
  radio_button_text.role = ax::mojom::Role::kStaticText;
  radio_button_text.SetName(radio_button_text_name);
  radio_button.child_ids.push_back(radio_button_text.id);

  AXNodeData link, link_text;
  link.id = 16;
  link_text.id = 18;
  link.role = ax::mojom::Role::kLink;
  link_text.role = ax::mojom::Role::kStaticText;
  link_text.SetName(link_text_name);
  link.child_ids.push_back(link_text.id);

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {text1.id,     combo_box.id,    text2.id,
                    check_box.id, radio_button.id, link.id};

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root, text1, combo_box, text2, check_box,
                                     radio_button, radio_button_text, link,
                                     link_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXPlatformNodeAuraLinux* root_obj =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot())
          ->GetNode();
  AtkObject* root_atk_object(root_obj->GetNativeViewAccessible());

  ASSERT_TRUE(ATK_IS_OBJECT(root_atk_object));
  ASSERT_TRUE(ATK_IS_TEXT(root_atk_object));
  g_object_ref(root_atk_object);
  AtkText* atk_text = ATK_TEXT(root_atk_object);

  EXPECT_EQ(g_utf8_strlen(root_hypertext.c_str(), -1),
            atk_text_get_character_count(atk_text));

  gchar* text = atk_text_get_text(atk_text, 0, -1);
  EXPECT_STREQ(root_hypertext.c_str(), text);
  g_free(text);

  ASSERT_TRUE(ATK_IS_HYPERTEXT(root_atk_object));
  AtkHypertext* atk_hypertext = ATK_HYPERTEXT(root_atk_object);

  EXPECT_EQ(4, atk_hypertext_get_n_links(atk_hypertext));

  auto verify_atk_link_text = [&](const char* expected_text, int link_index,
                                  int expected_start_index) {
    AtkHyperlink* link = atk_hypertext_get_link(atk_hypertext, link_index);
    ASSERT_NE(nullptr, link);
    ASSERT_TRUE(ATK_IS_HYPERLINK(link));

    AtkObject* link_object = atk_hyperlink_get_object(link, 0);
    ASSERT_NE(link_object, nullptr);
    ASSERT_TRUE(ATK_IS_HYPERLINK_IMPL(link_object));

    AtkHyperlink* link_from_object =
        atk_hyperlink_impl_get_hyperlink(ATK_HYPERLINK_IMPL(link_object));
    ASSERT_EQ(link_from_object, link);
    g_object_unref(link_from_object);

    ASSERT_EQ(atk_hyperlink_get_start_index(link), expected_start_index);
    ASSERT_EQ(atk_hyperlink_get_end_index(link), expected_start_index + 1);

    AtkObject* object = atk_hyperlink_get_object(link, 0);
    ASSERT_TRUE(ATK_IS_TEXT(object));

    char* text = atk_text_get_text(ATK_TEXT(object), 0, -1);
    EXPECT_STREQ(expected_text, text);
    g_free(text);
  };

  AtkHyperlink* combo_box_link = atk_hypertext_get_link(atk_hypertext, 0);
  ASSERT_NE(nullptr, combo_box_link);
  ASSERT_TRUE(ATK_IS_HYPERLINK(combo_box_link));

  // Get the text of the combo box. It should be its value.
  verify_atk_link_text(combo_box_value.c_str(), 0, 14);

  // Get the text of the check box. It should be its name.
  verify_atk_link_text(check_box_name.c_str(), 1, 30);

  // Get the text of the radio button.
  verify_atk_link_text(radio_button_text_name.c_str(), 2, 31);

  // Get the text of the link.
  verify_atk_link_text(link_text_name.c_str(), 3, 32);

  // Now test that all the object indices map back to the correct link indices.
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, -1));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 0));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 1));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 5));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 13));
  EXPECT_EQ(0, atk_hypertext_get_link_index(atk_hypertext, 14));
  EXPECT_EQ(1, atk_hypertext_get_link_index(atk_hypertext, 30));
  EXPECT_EQ(2, atk_hypertext_get_link_index(atk_hypertext, 31));
  EXPECT_EQ(3, atk_hypertext_get_link_index(atk_hypertext, 32));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 33));
  EXPECT_EQ(-1, atk_hypertext_get_link_index(atk_hypertext, 34));

  g_object_unref(root_atk_object);

  text1.SetName(text1_name + text1_name);
  AXUpdatesAndEvents event_bundle;
  event_bundle.updates.resize(1);
  event_bundle.updates[0].nodes.push_back(text1);
  event_bundle.updates[0].nodes.push_back(root);
  ASSERT_TRUE(manager->OnAccessibilityEvents(event_bundle));

  // The hypertext offsets should reflect the new length of the static text.
  verify_atk_link_text(combo_box_value.c_str(), 0, 28);
  verify_atk_link_text(check_box_name.c_str(), 1, 44);
  verify_atk_link_text(radio_button_text_name.c_str(), 2, 45);
  verify_atk_link_text(link_text_name.c_str(), 3, 46);

  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TestTextAttributesInButtons) {
  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddState(ax::mojom::State::kFocusable);

  AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;
  button.AddStringAttribute(ax::mojom::StringAttribute::kFontFamily, "Times");
  root.child_ids.push_back(button.id);

  AXNodeData text;
  text.id = 3;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("OK");
  button.child_ids.push_back(text.id);

  AXNodeData empty_button;
  empty_button.id = 4;
  empty_button.role = ax::mojom::Role::kButton;
  empty_button.AddStringAttribute(ax::mojom::StringAttribute::kFontFamily,
                                  "Times");
  root.child_ids.push_back(empty_button.id);

  AXTreeUpdate update =
      MakeAXTreeUpdateForTesting(root, button, text, empty_button);
  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAuraLinux* ax_root =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());

  BrowserAccessibilityAuraLinux* ax_button =
      ToBrowserAccessibilityAuraLinux(ax_root->PlatformGetChild(0));
  AtkObject* atk_button = ax_button->GetNode()->GetNativeViewAccessible();

  int start_offset, end_offset;
  AtkAttributeSet* attributes = atk_text_get_run_attributes(
      ATK_TEXT(atk_button), 0, &start_offset, &end_offset);
  ASSERT_EQ(1U, g_slist_length(attributes));
  atk_attribute_set_free(attributes);

  BrowserAccessibilityAuraLinux* ax_empty_button =
      ToBrowserAccessibilityAuraLinux(ax_root->PlatformGetChild(1));
  AtkObject* atk_empty_button =
      ax_empty_button->GetNode()->GetNativeViewAccessible();
  attributes = atk_text_get_run_attributes(ATK_TEXT(atk_empty_button), 0,
                                           &start_offset, &end_offset);
  ASSERT_EQ(1U, g_slist_length(attributes));
  atk_attribute_set_free(attributes);
}

TEST_F(BrowserAccessibilityAuraLinuxTest, DocumentTextSelectionsInLeafButton) {
  SelectionDelegate selection_delegate;

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 4};

  AXNodeData paragraph;
  paragraph.id = 2;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {3};

  AXNodeData before;
  before.id = 3;
  before.role = ax::mojom::Role::kStaticText;
  before.SetName("Before");

  AXNodeData button;
  button.id = 4;
  button.role = ax::mojom::Role::kButton;
  button.child_ids = {5};

  AXNodeData text;
  text.id = 5;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("S😀ve");

  const struct {
    AXNodeID start_id;
    int start_offset;
    int end_offset;
    int expected_end_offset;
  } cases[] = {
      {before.id, 0, 0, 0}, {before.id, 0, 3, 2}, {text.id, 0, 5, 4},
      {text.id, 1, 3, 2},   {button.id, 0, 0, 0},
  };
  for (const auto& test : cases) {
    for (bool backward : {false, true}) {
      SCOPED_TRACE(testing::Message()
                   << "start=" << test.start_id << ":" << test.start_offset
                   << " end=" << test.end_offset << " backward=" << backward);
      AXTreeUpdate update =
          MakeAXTreeUpdateForTesting(root, paragraph, before, button, text);
      update.has_tree_data = true;
      update.tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
      update.tree_data.sel_is_backward = backward;
      update.tree_data.sel_anchor_object_id =
          backward ? text.id : test.start_id;
      update.tree_data.sel_anchor_offset =
          backward ? test.end_offset : test.start_offset;
      update.tree_data.sel_focus_object_id = backward ? test.start_id : text.id;
      update.tree_data.sel_focus_offset =
          backward ? test.start_offset : test.end_offset;
      std::unique_ptr<BrowserAccessibilityManager> manager(
          BrowserAccessibilityManager::Create(update, node_id_delegate_,
                                              &selection_delegate));
      auto* document = ToBrowserAccessibilityAuraLinux(
                           manager->GetBrowserAccessibilityRoot())
                           ->GetNode();
      auto* button_node =
          ToBrowserAccessibilityAuraLinux(manager->GetFromID(button.id))
              ->GetNode();
      AtkObject* atk_button = button_node->GetNativeViewAccessible();
      ASSERT_TRUE(ATK_IS_TEXT(atk_button));
      ASSERT_TRUE(button_node->IsLeaf());
      ASSERT_EQ(0, atk_object_get_n_accessible_children(atk_button));
      ASSERT_EQ(4, atk_text_get_character_count(ATK_TEXT(atk_button)));

      GArray* selections = document->GetDocumentTextSelections();
      ASSERT_TRUE(selections);
      if (test.start_id != before.id && test.start_offset == test.end_offset) {
        EXPECT_EQ(0u, selections->len);
      } else {
        ASSERT_EQ(1u, selections->len);
        const auto& selection =
            *reinterpret_cast<const AtkTextSelectionCompat*>(selections->data);
        AtkObject* expected_start =
            test.start_id == text.id
                ? atk_button
                : manager->GetFromID(paragraph.id)->GetNativeViewAccessible();
        EXPECT_EQ(expected_start, selection.start_object);
        EXPECT_EQ(test.start_offset, selection.start_offset);
        EXPECT_EQ(atk_button, selection.end_object);
        EXPECT_EQ(test.expected_end_offset, selection.end_offset);
        EXPECT_EQ(backward, selection.start_is_active);

        ASSERT_TRUE(document->SetDocumentTextSelections(selections));
        EXPECT_EQ(ax::mojom::Action::kSetSelection,
                  selection_delegate.last_action.action);
        EXPECT_EQ(update.tree_data.sel_anchor_object_id,
                  selection_delegate.last_action.anchor_node_id);
        EXPECT_EQ(update.tree_data.sel_anchor_offset,
                  selection_delegate.last_action.anchor_offset);
        EXPECT_EQ(update.tree_data.sel_focus_object_id,
                  selection_delegate.last_action.focus_node_id);
        EXPECT_EQ(update.tree_data.sel_focus_offset,
                  selection_delegate.last_action.focus_offset);
      }
      g_array_free(selections, true);
    }
  }
}

TEST_F(BrowserAccessibilityAuraLinuxTest, DocumentTextSelectionsAtImage) {
  SelectionDelegate selection_delegate;

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  AXNodeData paragraph;
  paragraph.id = 2;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {3, 4, 5};

  AXNodeData before;
  before.id = 3;
  before.role = ax::mojom::Role::kStaticText;
  before.SetName("A😀");

  AXNodeData image;
  image.id = 4;
  image.role = ax::mojom::Role::kImage;
  image.SetName("Image");

  AXNodeData after;
  after.id = 5;
  after.role = ax::mojom::Role::kStaticText;
  after.SetName("After");

  const struct {
    AXNodeID start_id;
    int start_offset;
    int end_offset;
    int expected_start_offset;
    int expected_end_offset;
  } cases[] = {
      {before.id, 0, 0, 0, 2},
      {before.id, 0, 1, 0, 3},
      {image.id, 0, 1, 2, 3},
      {before.id, 3, 0, 2, 2},
  };
  for (const auto& test : cases) {
    for (bool backward : {false, true}) {
      SCOPED_TRACE(testing::Message()
                   << "start=" << test.start_id << ":" << test.start_offset
                   << " end=" << test.end_offset << " backward=" << backward);
      AXTreeUpdate update =
          MakeAXTreeUpdateForTesting(root, paragraph, before, image, after);
      update.has_tree_data = true;
      update.tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
      update.tree_data.sel_is_backward = backward;
      update.tree_data.sel_anchor_object_id =
          backward ? image.id : test.start_id;
      update.tree_data.sel_anchor_offset =
          backward ? test.end_offset : test.start_offset;
      update.tree_data.sel_focus_object_id =
          backward ? test.start_id : image.id;
      update.tree_data.sel_focus_offset =
          backward ? test.start_offset : test.end_offset;
      std::unique_ptr<BrowserAccessibilityManager> manager(
          BrowserAccessibilityManager::Create(update, node_id_delegate_,
                                              &selection_delegate));
      auto* document = ToBrowserAccessibilityAuraLinux(
                           manager->GetBrowserAccessibilityRoot())
                           ->GetNode();
      AtkObject* atk_paragraph =
          manager->GetFromID(paragraph.id)->GetNativeViewAccessible();
      EXPECT_FALSE(
          ATK_IS_TEXT(manager->GetFromID(image.id)->GetNativeViewAccessible()));

      GArray* selections = document->GetDocumentTextSelections();
      ASSERT_TRUE(selections);
      if (test.expected_start_offset == test.expected_end_offset) {
        EXPECT_EQ(0u, selections->len);
      } else {
        ASSERT_EQ(1u, selections->len);
        const auto& selection =
            *reinterpret_cast<const AtkTextSelectionCompat*>(selections->data);
        EXPECT_EQ(atk_paragraph, selection.start_object);
        EXPECT_EQ(test.expected_start_offset, selection.start_offset);
        EXPECT_EQ(atk_paragraph, selection.end_object);
        EXPECT_EQ(test.expected_end_offset, selection.end_offset);
        EXPECT_EQ(backward, selection.start_is_active);
        ASSERT_TRUE(document->SetDocumentTextSelections(selections));
        if (test.end_offset == 1) {
          const auto& action = selection_delegate.last_action;
          EXPECT_EQ(paragraph.id,
                    backward ? action.anchor_node_id : action.focus_node_id);
          EXPECT_EQ(2, backward ? action.anchor_offset : action.focus_offset);
        }
      }
      g_array_free(selections, true);
    }
  }
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       SetDocumentTextSelectionsAtImageWithIgnoredNodes) {
  const struct {
    const char* tree;
    int start_offset;
    AXNodeID end_id;
    int end_offset;
    AXNodeID expected_start_id;
    int expected_start_offset;
    AXNodeID expected_end_id;
    int expected_end_offset;
  } cases[] = {
      {R"(
        ++1 kRootWebArea
        ++++2 kParagraph
        ++++++3 kImage
        ++++++4 kStaticText name="After"
      )",
       0, 2, 1, 2, 0, 2, 1},
      {R"(
        ++1 kRootWebArea
        ++++2 kParagraph
        ++++++5 kGenericContainer state=kIgnored
        ++++++3 kImage
        ++++++4 kStaticText name="After"
      )",
       0, 2, 1, 2, 1, 2, 2},
      {R"(
        ++1 kRootWebArea
        ++++2 kParagraph
        ++++++5 kGenericContainer state=kIgnored
        ++++++++6 kStaticText name="A"
        ++++++++7 kStaticText name="B"
        ++++++3 kImage
        ++++++4 kStaticText name="After"
      )",
       2, 2, 3, 7, 1, 2, 2},
      {R"(
        ++1 kRootWebArea
        ++++2 kParagraph
        ++++++5 kGenericContainer state=kIgnored
        ++++++++8 kGenericContainer state=kIgnored
        ++++++++3 kImage
        ++++++4 kStaticText name="After"
      )",
       0, 2, 1, 5, 1, 2, 1},
      // Starting after the image also checks the position comparison.
      {R"(
        ++1 kRootWebArea
        ++++2 kParagraph
        ++++++5 kGenericContainer state=kIgnored
        ++++++++6 kStaticText name="A"
        ++++++++7 kStaticText name="B"
        ++++++3 kImage
        ++++++4 kStaticText name="After"
      )",
       3, 4, 2, 2, 2, 4, 2},
  };
  for (const auto& test : cases) {
    for (bool backward : {false, true}) {
      SCOPED_TRACE(testing::Message() << test.tree << " backward=" << backward);
      SelectionDelegate selection_delegate;
      TestAXTreeUpdate update(test.tree);
      update.has_tree_data = true;
      update.tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
      std::unique_ptr<BrowserAccessibilityManager> manager(
          BrowserAccessibilityManager::Create(update, node_id_delegate_,
                                              &selection_delegate));
      auto* document = ToBrowserAccessibilityAuraLinux(
                           manager->GetBrowserAccessibilityRoot())
                           ->GetNode();
      AtkObject* paragraph = manager->GetFromID(2)->GetNativeViewAccessible();
      AtkTextSelectionCompat selection = {
          .start_object = paragraph,
          .start_offset = test.start_offset,
          .end_object =
              manager->GetFromID(test.end_id)->GetNativeViewAccessible(),
          .end_offset = test.end_offset,
          .start_is_active = backward,
      };
      GArray* selections = g_array_new(false, true, sizeof(selection));
      g_array_append_val(selections, selection);
      bool success = document->SetDocumentTextSelections(selections);
      g_array_free(selections, true);
      ASSERT_TRUE(success);

      // Check the endpoints sent to Blink, after the browser's child-index
      // conversion.
      const auto& action = selection_delegate.last_action;
      EXPECT_EQ(test.expected_start_id,
                backward ? action.focus_node_id : action.anchor_node_id);
      EXPECT_EQ(test.expected_start_offset,
                backward ? action.focus_offset : action.anchor_offset);
      EXPECT_EQ(test.expected_end_id,
                backward ? action.anchor_node_id : action.focus_node_id);
      EXPECT_EQ(test.expected_end_offset,
                backward ? action.anchor_offset : action.focus_offset);
    }
  }
}

TEST_F(BrowserAccessibilityAuraLinuxTest, DocumentTextSelectionsInSvg) {
  SelectionDelegate selection_delegate;

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 3, 7};

  AXNodeData before;
  before.id = 2;
  before.role = ax::mojom::Role::kStaticText;
  before.SetName("A😀");

  AXNodeData svg;
  svg.id = 3;
  svg.role = ax::mojom::Role::kSvgRoot;
  svg.child_ids = {4, 5, 6};

  AXNodeData first_image;
  first_image.id = 4;
  first_image.role = ax::mojom::Role::kImage;

  AXNodeData text_container;
  text_container.id = 5;
  text_container.role = ax::mojom::Role::kGenericContainer;
  text_container.child_ids = {8};

  AXNodeData last_image;
  last_image.id = 6;
  last_image.role = ax::mojom::Role::kImage;

  AXNodeData after;
  after.id = 7;
  after.role = ax::mojom::Role::kStaticText;
  after.SetName("After");

  AXNodeData svg_text;
  svg_text.id = 8;
  svg_text.role = ax::mojom::Role::kStaticText;
  svg_text.SetName("middle");

  const struct {
    AXNodeID start_id;
    int start_offset;
    AXNodeID end_id;
    int end_offset;
    int expected_start_offset;
    int expected_end_offset;
  } cases[] = {
      {before.id, 0, first_image.id, 0, 0, 2},
      {before.id, 0, last_image.id, 1, 0, 3},
      {last_image.id, 1, after.id, 5, 3, 8},
      {svg.id, 1, after.id, 5, 3, 8},
      {before.id, 0, svg.id, 2, 0, 2},
      {svg.id, 1, svg.id, 2, -1, -1},
      {before.id, 3, svg.id, 2, -1, -1},
      {svg.id, 1, svg_text.id, 3, -1, -1},
      {before.id, 0, svg_text.id, 3, 0, 3},
      {svg_text.id, 3, after.id, 5, 3, 8},
  };
  for (const auto& test : cases) {
    for (bool backward : {false, true}) {
      SCOPED_TRACE(testing::Message()
                   << "start=" << test.start_id << ":" << test.start_offset
                   << " end=" << test.end_id << ":" << test.end_offset
                   << " backward=" << backward);
      AXTreeUpdate update = MakeAXTreeUpdateForTesting(
          root, before, svg, first_image, text_container, last_image, after,
          svg_text);
      update.has_tree_data = true;
      update.tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
      update.tree_data.sel_is_backward = backward;
      update.tree_data.sel_anchor_object_id =
          backward ? test.end_id : test.start_id;
      update.tree_data.sel_anchor_offset =
          backward ? test.end_offset : test.start_offset;
      update.tree_data.sel_focus_object_id =
          backward ? test.start_id : test.end_id;
      update.tree_data.sel_focus_offset =
          backward ? test.start_offset : test.end_offset;
      std::unique_ptr<BrowserAccessibilityManager> manager(
          BrowserAccessibilityManager::Create(update, node_id_delegate_,
                                              &selection_delegate));
      auto* document = ToBrowserAccessibilityAuraLinux(
                           manager->GetBrowserAccessibilityRoot())
                           ->GetNode();
      EXPECT_FALSE(
          ATK_IS_TEXT(manager->GetFromID(svg.id)->GetNativeViewAccessible()));
      GArray* selections = document->GetDocumentTextSelections();
      if (test.expected_start_offset < 0) {
        EXPECT_EQ(0u, selections->len);
      } else {
        ASSERT_EQ(1u, selections->len);
        const auto& selection =
            *reinterpret_cast<const AtkTextSelectionCompat*>(selections->data);
        AtkObject* atk_text_container =
            manager->GetFromID(text_container.id)->GetNativeViewAccessible();
        EXPECT_EQ(test.start_id == svg_text.id
                      ? atk_text_container
                      : document->GetNativeViewAccessible(),
                  selection.start_object);
        EXPECT_EQ(test.end_id == svg_text.id
                      ? atk_text_container
                      : document->GetNativeViewAccessible(),
                  selection.end_object);
        EXPECT_EQ(test.expected_start_offset, selection.start_offset);
        EXPECT_EQ(test.expected_end_offset, selection.end_offset);
        EXPECT_EQ(backward, selection.start_is_active);
        ASSERT_TRUE(document->SetDocumentTextSelections(selections));
        if (test.start_id == svg_text.id || test.end_id == svg_text.id) {
          const auto& action = selection_delegate.last_action;
          EXPECT_EQ(update.tree_data.sel_anchor_object_id,
                    action.anchor_node_id);
          EXPECT_EQ(update.tree_data.sel_anchor_offset, action.anchor_offset);
          EXPECT_EQ(update.tree_data.sel_focus_object_id, action.focus_node_id);
          EXPECT_EQ(update.tree_data.sel_focus_offset, action.focus_offset);
        }
        if (test.end_id == last_image.id) {
          const auto& action = selection_delegate.last_action;
          EXPECT_EQ(svg.id,
                    backward ? action.anchor_node_id : action.focus_node_id);
          EXPECT_EQ(3, backward ? action.anchor_offset : action.focus_offset);
        }
      }
      g_array_free(selections, true);
    }
  }
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       TestTextAttributesInContentEditables) {
  auto has_attribute = [](AtkAttributeSet* attributes,
                          AtkTextAttribute text_attribute,
                          std::optional<const char*> expected_value) {
    const char* name = atk_text_attribute_get_name(text_attribute);
    while (attributes) {
      const AtkAttribute* attribute =
          static_cast<AtkAttribute*>(attributes->data);
      if (!g_strcmp0(attribute->name, name)) {
        if (!expected_value.has_value())
          return true;
        if (!g_strcmp0(attribute->value, *expected_value))
          return true;
      }
      attributes = g_slist_next(attributes);
    }
    return false;
  };

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddState(ax::mojom::State::kFocusable);

  AXNodeData div_editable;
  div_editable.id = 2;
  div_editable.role = ax::mojom::Role::kGenericContainer;
  div_editable.AddState(ax::mojom::State::kEditable);
  div_editable.AddState(ax::mojom::State::kFocusable);
  div_editable.AddStringAttribute(ax::mojom::StringAttribute::kFontFamily,
                                  "Helvetica");

  AXNodeData text_before;
  text_before.id = 3;
  text_before.role = ax::mojom::Role::kStaticText;
  text_before.AddState(ax::mojom::State::kEditable);
  text_before.SetName("Before ");
  text_before.AddTextStyle(ax::mojom::TextStyle::kBold);
  text_before.AddTextStyle(ax::mojom::TextStyle::kItalic);

  AXNodeData link;
  link.id = 4;
  link.role = ax::mojom::Role::kLink;
  link.AddState(ax::mojom::State::kEditable);
  link.AddState(ax::mojom::State::kFocusable);
  link.AddState(ax::mojom::State::kLinked);
  link.SetName("lnk");
  link.SetNameFrom(ax::mojom::NameFrom::kContents);
  link.AddTextStyle(ax::mojom::TextStyle::kUnderline);

  AXNodeData link_text;
  link_text.id = 5;
  link_text.role = ax::mojom::Role::kStaticText;
  link_text.AddState(ax::mojom::State::kEditable);
  link_text.AddState(ax::mojom::State::kFocusable);
  link_text.AddState(ax::mojom::State::kLinked);
  link_text.SetName("lnk");
  link_text.AddTextStyle(ax::mojom::TextStyle::kUnderline);
  link_text.AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "fr");

  // The name "lnk" is misspelled.
  std::vector<int32_t> marker_types{
      static_cast<int32_t>(ax::mojom::MarkerType::kSpelling)};
  std::vector<int32_t> highlight_types{
      static_cast<int32_t>(ax::mojom::HighlightType::kNone)};
  std::vector<int32_t> marker_starts{0};
  std::vector<int32_t> marker_ends{3};
  link_text.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes,
                                marker_types);
  link_text.AddIntListAttribute(ax::mojom::IntListAttribute::kHighlightTypes,
                                highlight_types);
  link_text.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts,
                                marker_starts);
  link_text.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds,
                                marker_ends);

  AXNodeData text_after;
  text_after.id = 6;
  text_after.role = ax::mojom::Role::kStaticText;
  text_after.AddState(ax::mojom::State::kEditable);
  text_after.SetName(" after.");
  // Leave text style as normal.

  root.child_ids.push_back(div_editable.id);
  div_editable.child_ids = {text_before.id, link.id, text_after.id};
  link.child_ids.push_back(link_text.id);

  AXTreeUpdate update = MakeAXTreeUpdateForTesting(
      root, div_editable, text_before, link, link_text, text_after);

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ASSERT_NE(nullptr, manager->GetBrowserAccessibilityRoot());
  BrowserAccessibilityAuraLinux* ax_root =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  ASSERT_NE(nullptr, ax_root);
  ASSERT_EQ(1U, ax_root->PlatformChildCount());

  BrowserAccessibilityAuraLinux* ax_div =
      ToBrowserAccessibilityAuraLinux(ax_root->PlatformGetChild(0));
  ASSERT_NE(nullptr, ax_div);
  ASSERT_EQ(3U, ax_div->PlatformChildCount());

  BrowserAccessibilityAuraLinux* ax_before =
      ToBrowserAccessibilityAuraLinux(ax_div->PlatformGetChild(0));
  ASSERT_NE(nullptr, ax_before);
  BrowserAccessibilityAuraLinux* ax_link =
      ToBrowserAccessibilityAuraLinux(ax_div->PlatformGetChild(1));
  ASSERT_NE(nullptr, ax_link);
  ASSERT_EQ(1U, ax_link->PlatformChildCount());
  BrowserAccessibilityAuraLinux* ax_after =
      ToBrowserAccessibilityAuraLinux(ax_div->PlatformGetChild(2));
  ASSERT_NE(nullptr, ax_after);

  BrowserAccessibilityAuraLinux* ax_link_text =
      ToBrowserAccessibilityAuraLinux(ax_link->PlatformGetChild(0));
  ASSERT_NE(nullptr, ax_link_text);

  AtkObject* root_atk_object = ax_root->GetNode()->GetNativeViewAccessible();
  AtkObject* ax_div_atk_object = ax_div->GetNode()->GetNativeViewAccessible();

  ASSERT_EQ(1, atk_text_get_character_count(ATK_TEXT(root_atk_object)));
  ASSERT_EQ(15, atk_text_get_character_count(ATK_TEXT(ax_div_atk_object)));

  // Test the style of the root.
  int start_offset, end_offset;
  AtkAttributeSet* attributes = atk_text_get_run_attributes(
      ATK_TEXT(root_atk_object), 0, &start_offset, &end_offset);

  ASSERT_EQ(0, start_offset);
  ASSERT_EQ(1, end_offset);

  ASSERT_TRUE(
      has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
  atk_attribute_set_free(attributes);

  // Test the style of text_before.
  for (int offset = 0; offset < 7; ++offset) {
    start_offset = end_offset = -1;
    attributes = atk_text_get_run_attributes(
        ATK_TEXT(ax_div_atk_object), offset, &start_offset, &end_offset);

    EXPECT_EQ(0, start_offset);
    EXPECT_EQ(7, end_offset);

    ASSERT_TRUE(
        has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_WEIGHT, "700"));
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_STYLE, "italic"));

    atk_attribute_set_free(attributes);
  }

  // Test the style of the link.
  AtkObject* ax_link_text_atk_object =
      ax_link_text->GetNode()->GetNativeViewAccessible();
  for (int offset = 0; offset < 3; offset++) {
    start_offset = end_offset = -1;
    attributes = atk_text_get_run_attributes(
        ATK_TEXT(ax_link_text_atk_object), offset, &start_offset, &end_offset);

    EXPECT_EQ(0, start_offset);
    EXPECT_EQ(3, end_offset);

    ASSERT_TRUE(
        has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
    ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_WEIGHT, std::nullopt));
    ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_STYLE, std::nullopt));
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_UNDERLINE, "single"));
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_LANGUAGE, "fr"));

    // For compatibility with Firefox, spelling attributes should also be
    // propagated to the parent of static text leaves.
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_UNDERLINE, "error"));
    ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_INVALID, "spelling"));

    atk_attribute_set_free(attributes);
  }

  // Test the style of text_after.
  for (int offset = 8; offset < 15; ++offset) {
    start_offset = end_offset = -1;
    attributes = atk_text_get_run_attributes(
        ATK_TEXT(ax_div_atk_object), offset, &start_offset, &end_offset);
    EXPECT_EQ(8, start_offset);
    EXPECT_EQ(15, end_offset);

    ASSERT_TRUE(
        has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
    ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_WEIGHT, std::nullopt));
    ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_STYLE, std::nullopt));
    ASSERT_FALSE(
        has_attribute(attributes, ATK_TEXT_ATTR_UNDERLINE, std::nullopt));
    ASSERT_FALSE(
        has_attribute(attributes, ATK_TEXT_ATTR_INVALID, std::nullopt));

    atk_attribute_set_free(attributes);
  }

  // Test the style of the static text nodes.
  AtkObject* ax_before_atk_object =
      ax_before->GetNode()->GetNativeViewAccessible();
  start_offset = end_offset = -1;
  attributes = atk_text_get_run_attributes(ATK_TEXT(ax_before_atk_object), 6,
                                           &start_offset, &end_offset);
  EXPECT_EQ(0, start_offset);
  EXPECT_EQ(7, end_offset);
  ASSERT_TRUE(
      has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
  ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_WEIGHT, "700"));
  ASSERT_TRUE(has_attribute(attributes, ATK_TEXT_ATTR_STYLE, "italic"));
  ASSERT_FALSE(
      has_attribute(attributes, ATK_TEXT_ATTR_UNDERLINE, std::nullopt));
  ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_INVALID, std::nullopt));
  atk_attribute_set_free(attributes);

  AtkObject* ax_after_atk_object =
      ax_after->GetNode()->GetNativeViewAccessible();
  attributes = atk_text_get_run_attributes(ATK_TEXT(ax_after_atk_object), 6,
                                           &start_offset, &end_offset);
  EXPECT_EQ(0, start_offset);
  EXPECT_EQ(7, end_offset);
  ASSERT_TRUE(
      has_attribute(attributes, ATK_TEXT_ATTR_FAMILY_NAME, "Helvetica"));
  ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_WEIGHT, std::nullopt));
  ASSERT_FALSE(has_attribute(attributes, ATK_TEXT_ATTR_STYLE, "italic"));
  ASSERT_FALSE(
      has_attribute(attributes, ATK_TEXT_ATTR_UNDERLINE, std::nullopt));
  atk_attribute_set_free(attributes);

  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       TestAtkObjectsNotDeletedDuringTreeUpdate) {
  AXNodeData container;
  container.id = 4;
  container.role = ax::mojom::Role::kGenericContainer;

  AXNodeData combo_box;
  combo_box.id = 6;
  combo_box.role = ax::mojom::Role::kComboBoxSelect;
  combo_box.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "select");
  combo_box.AddState(ax::mojom::State::kCollapsed);
  combo_box.SetValue("1");
  container.child_ids.push_back(combo_box.id);

  AXNodeData menu_list;
  menu_list.id = 8;
  menu_list.role = ax::mojom::Role::kMenuListPopup;
  menu_list.AddState(ax::mojom::State::kInvisible);
  combo_box.child_ids.push_back(menu_list.id);

  AXNodeData menu_option_1;
  menu_option_1.id = 9;
  menu_option_1.role = ax::mojom::Role::kMenuListOption;
  menu_option_1.SetName("1");
  menu_list.child_ids.push_back(menu_option_1.id);

  AXNodeData menu_option_2;
  menu_option_2.id = 10;
  menu_option_2.role = ax::mojom::Role::kMenuListOption;
  menu_option_2.SetName("2");
  menu_option_2.AddState(ax::mojom::State::kInvisible);
  menu_list.child_ids.push_back(menu_option_2.id);

  AXNodeData root;
  root.id = 2;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(container.id);

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root, container, combo_box, menu_list,
                                     menu_option_1, menu_option_2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXPlatformNodeAuraLinux* combo_box_node =
      ToBrowserAccessibilityAuraLinux(manager->GetFromID(combo_box.id))
          ->GetNode();
  ASSERT_FALSE(combo_box_node->IsChildOfLeaf());
  AtkObject* original_atk_object = combo_box_node->GetNativeViewAccessible();
  g_object_ref(original_atk_object);

  // The interface mask is only dependent on IsChildOfLeaf. Create an update
  // which won't modify this.
  container.SetName("container");
  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  AXTreeUpdate container_update = MakeAXTreeUpdateForTesting(container);
  container_update.tree_data.tree_id = tree->GetAXTreeID();
  ASSERT_TRUE(tree->Unserialize(container_update));
  ASSERT_FALSE(combo_box_node->IsChildOfLeaf());
  ASSERT_EQ(original_atk_object, combo_box_node->GetNativeViewAccessible());

  g_object_unref(original_atk_object);
  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       TestExistingMisspellingsInSimpleTextFields) {
  std::string value1("Testing .");
  // The word "helo" is misspelled.
  std::string value2("Helo there.");

  int value1_length = value1.length();
  int value2_length = value2.length();
  int combo_box_value_length = value1_length + value2_length;

  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddState(ax::mojom::State::kFocusable);

  AXNodeData combo_box;
  combo_box.id = 2;
  combo_box.role = ax::mojom::Role::kTextFieldWithComboBox;
  combo_box.AddState(ax::mojom::State::kEditable);
  combo_box.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "input");
  combo_box.AddStringAttribute(ax::mojom::StringAttribute::kInputType, "text");
  combo_box.AddState(ax::mojom::State::kFocusable);
  combo_box.SetValue(value1 + value2);

  AXNodeData combo_box_div;
  combo_box_div.id = 3;
  combo_box_div.role = ax::mojom::Role::kGenericContainer;
  combo_box_div.AddState(ax::mojom::State::kEditable);

  AXNodeData static_text1;
  static_text1.id = 4;
  static_text1.role = ax::mojom::Role::kStaticText;
  static_text1.AddState(ax::mojom::State::kEditable);
  static_text1.SetName(value1);

  AXNodeData static_text2;
  static_text2.id = 5;
  static_text2.role = ax::mojom::Role::kStaticText;
  static_text2.AddState(ax::mojom::State::kEditable);
  static_text2.SetName(value2);

  std::vector<int32_t> marker_types;
  marker_types.push_back(
      static_cast<int32_t>(ax::mojom::MarkerType::kSpelling));
  std::vector<int32_t> highlight_types;
  highlight_types.push_back(
      static_cast<int32_t>(ax::mojom::HighlightType::kNone));
  std::vector<int32_t> marker_starts;
  marker_starts.push_back(0);
  std::vector<int32_t> marker_ends;
  marker_ends.push_back(4);
  static_text2.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerTypes,
                                   marker_types);
  static_text2.AddIntListAttribute(ax::mojom::IntListAttribute::kHighlightTypes,
                                   highlight_types);
  static_text2.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts,
                                   marker_starts);
  static_text2.AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds,
                                   marker_ends);

  root.child_ids.push_back(combo_box.id);
  combo_box.child_ids.push_back(combo_box_div.id);
  combo_box_div.child_ids.push_back(static_text1.id);
  combo_box_div.child_ids.push_back(static_text2.id);

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root, combo_box, combo_box_div,
                                     static_text1, static_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ASSERT_NE(nullptr, manager->GetBrowserAccessibilityRoot());
  BrowserAccessibilityAuraLinux* ax_root =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  ASSERT_NE(nullptr, ax_root);
  ASSERT_EQ(1U, ax_root->PlatformChildCount());

  BrowserAccessibilityAuraLinux* ax_combo_box =
      ToBrowserAccessibilityAuraLinux(ax_root->PlatformGetChild(0));
  ASSERT_NE(nullptr, ax_combo_box);

  AtkText* combo_box_text =
      ATK_TEXT(ax_combo_box->GetNode()->GetNativeViewAccessible());
  int start_offset, end_offset;

  auto contains_spelling_attribute = [](AtkAttributeSet* attributes) {
    const char* invalid_str =
        atk_text_attribute_get_name(ATK_TEXT_ATTR_INVALID);
    while (attributes) {
      AtkAttribute* attribute = static_cast<AtkAttribute*>(attributes->data);
      if (!g_strcmp0(attribute->name, invalid_str) &&
          !g_strcmp0(attribute->value, "spelling"))
        return true;
      attributes = g_slist_next(attributes);
    }

    return false;
  };

  // Ensure that the first part of the value is not marked misspelled.
  for (int offset = 0; offset < value1_length; ++offset) {
    AtkAttributeSet* attributes = atk_text_get_run_attributes(
        combo_box_text, offset, &start_offset, &end_offset);
    EXPECT_FALSE(contains_spelling_attribute(attributes));
    EXPECT_EQ(0, start_offset);
    EXPECT_EQ(value1_length, end_offset);
    atk_attribute_set_free(attributes);
  }

  // Ensure that "helo" is marked misspelled.
  for (int offset = value1_length; offset < value1_length + 4; ++offset) {
    AtkAttributeSet* attributes = atk_text_get_run_attributes(
        combo_box_text, offset, &start_offset, &end_offset);
    EXPECT_EQ(value1_length, start_offset);
    EXPECT_EQ(value1_length + 4, end_offset);
    EXPECT_TRUE(contains_spelling_attribute(attributes));
    atk_attribute_set_free(attributes);
  }

  // Ensure that the last part of the value is not marked misspelled.
  for (int offset = value1_length + 4; offset < combo_box_value_length;
       ++offset) {
    AtkAttributeSet* attributes = atk_text_get_run_attributes(
        combo_box_text, offset, &start_offset, &end_offset);
    EXPECT_FALSE(contains_spelling_attribute(attributes));
    EXPECT_EQ(value1_length + 4, start_offset);
    EXPECT_EQ(combo_box_value_length, end_offset);
    atk_attribute_set_free(attributes);
  }

  manager.reset();
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TextAtkStaticTextChange) {
  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddState(ax::mojom::State::kFocusable);

  AXNodeData div_editable;
  div_editable.id = 2;
  div_editable.role = ax::mojom::Role::kGenericContainer;

  AXNodeData text;
  text.id = 3;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Text1 ");

  root.child_ids.push_back(div_editable.id);
  div_editable.child_ids.push_back(text.id);

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root, div_editable, text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  text.SetName("Text2");
  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  AXTreeUpdate text_update = MakeAXTreeUpdateForTesting(text);
  text_update.tree_data.tree_id = manager->GetTreeID();
  ASSERT_TRUE(tree->Unserialize(text_update));

  // The change to the static text node should have triggered an update of the
  // containing div's hypertext.
  AXPlatformNodeAuraLinux* div_node =
      ToBrowserAccessibilityAuraLinux(manager->GetFromID(div_editable.id))
          ->GetNode();
  EXPECT_STREQ(base::UTF16ToUTF8(div_node->GetHypertext()).c_str(), "Text2");
}

TEST_F(BrowserAccessibilityAuraLinuxTest, TestAtkTextGetOffesetAtPoint) {
  AXNodeData static_text1;
  static_text1.id = 1;
  static_text1.role = ax::mojom::Role::kStaticText;
  static_text1.SetName("Hello");
  static_text1.child_ids = {2};

  AXNodeData inline_box1;
  inline_box1.id = 2;
  inline_box1.role = ax::mojom::Role::kInlineTextBox;
  inline_box1.SetName("Hello");
  inline_box1.relative_bounds.bounds = gfx::RectF(0, 50, 25, 30);
  std::vector<int32_t> character_offsets1;
  // The width of each character is 5px.
  character_offsets1.push_back(5);
  character_offsets1.push_back(10);
  character_offsets1.push_back(15);
  character_offsets1.push_back(20);
  character_offsets1.push_back(25);
  inline_box1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets1);
  inline_box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                  std::vector<int32_t>{0});
  inline_box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds,
                                  std::vector<int32_t>{5});

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(static_text1, inline_box1),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ASSERT_NE(nullptr, manager->GetBrowserAccessibilityRoot());
  BrowserAccessibilityAuraLinux* ax_root =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  ASSERT_NE(nullptr, ax_root);

  AtkObject* root_atk_object = ax_root->GetNode()->GetNativeViewAccessible();
  g_object_ref(root_atk_object);
  AtkText* atk_text = ATK_TEXT(root_atk_object);
  ASSERT_TRUE(ATK_IS_TEXT(atk_text));

  int x, y, width, height;
  char* text = atk_text_get_text(atk_text, 0, -1);
  int root_text_length = g_utf8_strlen(text, -1);
  g_free(text);
  for (int offset = 0; offset < root_text_length; offset++) {
    atk_text_get_character_extents(atk_text, offset, &x, &y, &width, &height,
                                   ATK_XY_SCREEN);
    int result = atk_text_get_offset_at_point(atk_text, x, y, ATK_XY_SCREEN);
    ASSERT_EQ(offset, result);
  }
  g_object_unref(root_atk_object);
  manager.reset();
}

class TestBrowserAccessibilityManagerAuraLinux
    : public BrowserAccessibilityManagerAuraLinux {
 public:
  TestBrowserAccessibilityManagerAuraLinux(
      const AXTreeUpdate& initial_tree,
      AXNodeIdDelegate& node_id_delegate,
      TestAXPlatformTreeManagerDelegate* delegate)
      : BrowserAccessibilityManagerAuraLinux(initial_tree,
                                             node_id_delegate,
                                             delegate) {}

  // Override so this test runs normally no matter the linux version in the
  // test environment.
  bool ShouldExposeExtraAnnouncementNodes() const override { return true; }
};

TEST_F(BrowserAccessibilityAuraLinuxTest, CreateExtraAnnouncementNodes) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kGenericContainer;
  root_data.child_ids = {2};

  AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
          MakeAXTreeUpdateForTesting(root_data, button), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  tree->CreateExtraAnnouncementNodes();
  ASSERT_TRUE(tree->extra_announcement_nodes());
  EXPECT_EQ(2, tree->extra_announcement_nodes()->Count());

  BrowserAccessibilityAuraLinux* root_node =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  EXPECT_EQ(3U, root_node->PlatformChildCount());

  // Only the root node should have the extra announcement nodes as children.
  BrowserAccessibilityAuraLinux* button_node =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetChild(0));
  EXPECT_EQ(0U, button_node->PlatformChildCount());
}

TEST_F(BrowserAccessibilityAuraLinuxTest, GetExtraAnnouncementNodes) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kGenericContainer;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
          MakeAXTreeUpdateForTesting(root_data), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  tree->CreateExtraAnnouncementNodes();
  ASSERT_TRUE(tree->extra_announcement_nodes());
  EXPECT_EQ(2, tree->extra_announcement_nodes()->Count());

  BrowserAccessibility* root_node = manager->GetBrowserAccessibilityRoot();
  EXPECT_EQ(2U, root_node->PlatformChildCount());

  BrowserAccessibility* assertive_node = root_node->GetExtraAnnouncementNode(
      ax::mojom::AriaNotificationPriority::kHigh);
  EXPECT_EQ(assertive_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "assertive");

  BrowserAccessibility* polite_node = root_node->GetExtraAnnouncementNode(
      ax::mojom::AriaNotificationPriority::kNormal);
  EXPECT_EQ(polite_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "polite");
}

TEST_F(BrowserAccessibilityAuraLinuxTest, PlatformGetChild) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kGenericContainer;
  root_data.child_ids = {2};

  AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
          MakeAXTreeUpdateForTesting(root_data, button), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  tree->CreateExtraAnnouncementNodes();
  ASSERT_TRUE(tree->extra_announcement_nodes());
  EXPECT_EQ(2, tree->extra_announcement_nodes()->Count());

  BrowserAccessibilityAuraLinux* root_node =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  EXPECT_EQ(3U, root_node->PlatformChildCount());

  BrowserAccessibilityAuraLinux* button_node =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetChild(0));
  EXPECT_EQ(button_node->GetData().id, 2);
  EXPECT_EQ(button_node->GetData().role, ax::mojom::Role::kButton);

  BrowserAccessibilityAuraLinux* assertive_node =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetChild(1));
  EXPECT_EQ(assertive_node->GetData().id, -1);
  EXPECT_EQ(assertive_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "assertive");

  BrowserAccessibilityAuraLinux* polite_node =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetChild(2));
  EXPECT_EQ(polite_node->GetData().id, -2);
  EXPECT_EQ(polite_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "polite");

  EXPECT_EQ(nullptr, root_node->PlatformGetChild(3));
}

TEST_F(BrowserAccessibilityAuraLinuxTest, PlatformGetLastChild) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kGenericContainer;
  root_data.child_ids = {2};

  AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
          MakeAXTreeUpdateForTesting(root_data, button), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAuraLinux* root_node =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  EXPECT_EQ(1U, root_node->PlatformChildCount());

  BrowserAccessibilityAuraLinux* last_child =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetLastChild());
  EXPECT_EQ(last_child->GetData().id, 2);
  EXPECT_EQ(last_child->GetData().role, ax::mojom::Role::kButton);

  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  tree->CreateExtraAnnouncementNodes();
  ASSERT_TRUE(tree->extra_announcement_nodes());
  EXPECT_EQ(2, tree->extra_announcement_nodes()->Count());
  EXPECT_EQ(3U, root_node->PlatformChildCount());

  last_child =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetLastChild());
  EXPECT_EQ(last_child->GetData().id, -2);
  EXPECT_EQ(last_child->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "polite");
}

TEST_F(BrowserAccessibilityAuraLinuxTest, PlatformGetSiblings) {
  AXNodeData root_data;
  root_data.id = 1;
  root_data.role = ax::mojom::Role::kGenericContainer;
  root_data.child_ids = {2};

  AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
          MakeAXTreeUpdateForTesting(root_data, button), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAuraLinux* root_node =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot());
  EXPECT_EQ(1U, root_node->PlatformChildCount());

  BrowserAccessibilityAuraLinux* button_node =
      ToBrowserAccessibilityAuraLinux(root_node->PlatformGetChild(0));
  EXPECT_EQ(button_node->GetData().id, 2);
  EXPECT_EQ(button_node->GetData().role, ax::mojom::Role::kButton);
  EXPECT_EQ(nullptr, button_node->PlatformGetNextSibling());
  EXPECT_EQ(nullptr, button_node->PlatformGetPreviousSibling());

  AXTree* tree = const_cast<AXTree*>(manager->ax_tree());
  tree->CreateExtraAnnouncementNodes();
  ASSERT_TRUE(tree->extra_announcement_nodes());
  EXPECT_EQ(2, tree->extra_announcement_nodes()->Count());
  EXPECT_EQ(3U, root_node->PlatformChildCount());

  BrowserAccessibilityAuraLinux* assertive_node =
      ToBrowserAccessibilityAuraLinux(button_node->PlatformGetNextSibling());
  ASSERT_NE(nullptr, assertive_node);
  EXPECT_EQ(assertive_node->GetData().id, -1);
  EXPECT_EQ(assertive_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "assertive");
  EXPECT_EQ(button_node, assertive_node->PlatformGetPreviousSibling());

  BrowserAccessibilityAuraLinux* polite_node =
      ToBrowserAccessibilityAuraLinux(assertive_node->PlatformGetNextSibling());
  ASSERT_NE(nullptr, polite_node);
  EXPECT_EQ(polite_node->GetData().id, -2);
  EXPECT_EQ(polite_node->GetData().GetStringAttribute(
                ax::mojom::StringAttribute::kContainerLiveStatus),
            "polite");
  EXPECT_EQ(assertive_node, polite_node->PlatformGetPreviousSibling());

  EXPECT_EQ(nullptr, polite_node->PlatformGetNextSibling());
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       ExtraAnnouncementNodesClearedOnRootSwap) {
  AXNodeData root1;
  root1.id = 1;
  root1.role = ax::mojom::Role::kRootWebArea;
  root1.child_ids = {2};

  AXNodeData child1;
  child1.id = 2;
  child1.role = ax::mojom::Role::kButton;

  auto manager = std::make_unique<TestBrowserAccessibilityManagerAuraLinux>(
      MakeAXTreeUpdateForTesting(root1, child1), node_id_delegate_,
      test_browser_accessibility_delegate_.get());

  BrowserAccessibility* initial_root = manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, initial_root);

  manager->FireAriaNotificationEvent(
      initial_root, "initial_notice",
      ax::mojom::AriaNotificationPriority::kHigh,
      ax::mojom::AriaNotificationInterrupt::kNone, "");
  ASSERT_TRUE(manager->TreeHasExtraAnnouncementNodes());
  const AXNodeID initial_assertive_id =
      initial_root
          ->GetExtraAnnouncementNode(ax::mojom::AriaNotificationPriority::kHigh)
          ->GetId();

  // Replace the tree root in-place via OnAccessibilityEvents without
  // node_id_to_clear.
  AXNodeData root2;
  root2.id = 3;
  root2.role = ax::mojom::Role::kRootWebArea;
  root2.child_ids = {4};

  AXNodeData child2;
  child2.id = 4;
  child2.role = ax::mojom::Role::kParagraph;

  AXTreeUpdate root_swap_update;
  root_swap_update.root_id = root2.id;
  root_swap_update.nodes = {root2, child2};

  AXUpdatesAndEvents root_swap_events;
  root_swap_events.updates = {root_swap_update};
  ASSERT_TRUE(manager->OnAccessibilityEvents(root_swap_events));
  EXPECT_FALSE(manager->TreeHasExtraAnnouncementNodes());
  EXPECT_EQ(nullptr, manager->GetFromID(initial_assertive_id));

  BrowserAccessibility* new_root = manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, new_root);
  EXPECT_EQ(root2.id, new_root->GetId());
  EXPECT_EQ(1U, new_root->PlatformChildCount());

  // Fire an ARIA notification on the child element in the new document and
  // exercise OnSubtreeCreated() directly so the ATK < 2.50 path is tested
  // regardless of the host ATK version.
  BrowserAccessibility* child2_wrapper = manager->GetFromID(child2.id);
  ASSERT_NE(nullptr, child2_wrapper);
  manager->FireAriaNotificationEvent(
      child2_wrapper, "updated_notice",
      ax::mojom::AriaNotificationPriority::kHigh,
      ax::mojom::AriaNotificationInterrupt::kNone, "");
  ASSERT_TRUE(manager->TreeHasExtraAnnouncementNodes());

  BrowserAccessibility* new_assertive =
      child2_wrapper->GetExtraAnnouncementNode(
          ax::mojom::AriaNotificationPriority::kHigh);
  ASSERT_NE(nullptr, new_assertive);
  EXPECT_EQ(new_root, new_assertive->PlatformGetParent());

  ToBrowserAccessibilityAuraLinux(new_assertive)->GetNode()->OnSubtreeCreated();
  EXPECT_NE(
      nullptr,
      ToBrowserAccessibilityAuraLinux(new_assertive)->GetNode()->GetParent());
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       NativeAdaptedWebContentsDoesNotEscalateAXMode) {
  AXPlatformForTest& platform = AXPlatformForTest::GetInstance();

  for (bool is_native_adapted : {false, true}) {
    SCOPED_TRACE(is_native_adapted);
    test_browser_accessibility_delegate_->AccessibilitySetAXMode(
        is_native_adapted ? ui::AXMode::kNativeAdaptedWebContents
                          : ui::AXMode());

    AXNodeData root;
    root.id = 1;
    root.role = is_native_adapted ? ax::mojom::Role::kGenericContainer
                                  : ax::mojom::Role::kRootWebArea;
    root.child_ids = {2, 3};

    AXNodeData text_field;
    text_field.id = 2;
    text_field.role = ax::mojom::Role::kTextField;
    text_field.AddState(ax::mojom::State::kEditable);
    text_field.SetValue("Hello");
    text_field.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                                  "input");
    text_field.AddStringAttribute(ax::mojom::StringAttribute::kInputType,
                                  "text");
    text_field.AddIntListAttribute(ax::mojom::IntListAttribute::kLabelledbyIds,
                                   {3});

    AXNodeData label;
    label.id = 3;
    label.role = ax::mojom::Role::kLabelText;
    label.SetName("Label");

    std::unique_ptr<BrowserAccessibilityManager> manager(
        BrowserAccessibilityManager::Create(
            MakeAXTreeUpdateForTesting(root, text_field, label),
            node_id_delegate_, test_browser_accessibility_delegate_.get()));

    BrowserAccessibility* text_field_acc = manager->GetFromID(text_field.id);
    ASSERT_NE(nullptr, text_field_acc);
    EXPECT_TRUE(text_field_acc->IsWebContent());
    EXPECT_EQ(is_native_adapted, text_field_acc->IsNativeAdaptedWebContents());

    AtkObject* atk_object = ToBrowserAccessibilityAuraLinux(text_field_acc)
                                ->GetNode()
                                ->GetNativeViewAccessible();
    ASSERT_TRUE(ATK_IS_OBJECT(atk_object));
    ASSERT_TRUE(ATK_IS_TEXT(atk_object));

    const int web_delta = is_native_adapted ? 0 : 1;
    int expected_extended =
        platform.extended_properties_used_in_web_content_count();
    int expected_inline =
        platform.inline_text_boxes_used_in_web_content_count();

    AtkAttributeSet* attributes = atk_object_get_attributes(atk_object);
    EXPECT_NE(nullptr, attributes);
    atk_attribute_set_free(attributes);
    expected_extended += web_delta;
    EXPECT_EQ(expected_extended,
              platform.extended_properties_used_in_web_content_count());

    AtkRelationSet* relations = atk_object_ref_relation_set(atk_object);
    ASSERT_NE(nullptr, relations);
    EXPECT_GT(atk_relation_set_get_n_relations(relations), 0);
    g_object_unref(relations);
    expected_extended += web_delta;
    EXPECT_EQ(expected_extended,
              platform.extended_properties_used_in_web_content_count());

    int start_offset = -1;
    int end_offset = -1;
    gchar* text = atk_text_get_string_at_offset(ATK_TEXT(atk_object), 0,
                                                ATK_TEXT_GRANULARITY_LINE,
                                                &start_offset, &end_offset);
    EXPECT_STREQ("Hello", text);
    g_free(text);
    expected_inline += web_delta;
    EXPECT_EQ(expected_inline,
              platform.inline_text_boxes_used_in_web_content_count());
  }
}

TEST_F(BrowserAccessibilityAuraLinuxTest,
       DetachedAtkObjectDoesNotEscalateAXMode) {
  AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  std::unique_ptr<BrowserAccessibilityManager> manager(
      BrowserAccessibilityManager::Create(
          MakeAXTreeUpdateForTesting(root), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  AtkObject* atk_object =
      ToBrowserAccessibilityAuraLinux(manager->GetBrowserAccessibilityRoot())
          ->GetNode()
          ->GetNativeViewAccessible();
  ASSERT_TRUE(ATK_IS_OBJECT(atk_object));
  g_object_ref(atk_object);

  AXPlatformForTest& platform = AXPlatformForTest::GetInstance();
  const int expected_extended =
      platform.extended_properties_used_in_web_content_count();
  manager.reset();
  EXPECT_EQ(nullptr, atk_object_get_attributes(atk_object));
  AtkRelationSet* relations = atk_object_ref_relation_set(atk_object);
  ASSERT_NE(nullptr, relations);
  g_object_unref(relations);
  EXPECT_EQ(expected_extended,
            platform.extended_properties_used_in_web_content_count());
  g_object_unref(atk_object);
}

}  // namespace ui
