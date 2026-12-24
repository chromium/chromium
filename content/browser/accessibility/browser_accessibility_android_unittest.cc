// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/accessibility/browser_accessibility_android.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#include "content/browser/accessibility/web_contents_accessibility_helper.h"
#include "content/browser/accessibility/web_contents_accessibility_static_tree.h"
#include "content/common/features.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_content_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/android/accessibility_state.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/platform/ax_android_constants.h"
#include "ui/accessibility/platform/ax_style_data.h"
#include "ui/accessibility/platform/ax_unique_id.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/accessibility/platform/test_ax_node_id_delegate.h"
#include "ui/accessibility/platform/test_ax_platform_tree_manager_delegate.h"
#include "ui/strings/grit/auto_image_annotation_strings.h"
#include "ui/strings/grit/ax_strings.h"

namespace content {

namespace {
BrowserAccessibilityManagerAndroid* ToBrowserAccessibilityManagerAndroid(
    ui::BrowserAccessibilityManager* manager) {
  return static_cast<BrowserAccessibilityManagerAndroid*>(manager);
}

// A trivial AXNodeIdDelegate that maintains unique AXNodeIDs in a container.
class UniqueAXNodeIdDelegate : public ui::AXNodeIdDelegate {
 public:
  ui::AXPlatformNodeId GetOrCreateAXNodeUniqueId(
      ui::AXNodeID ax_node_id) override {
    auto [iter, inserted] =
        unique_ids_.try_emplace(ax_node_id, ui::AXUniqueId::CreateInvalid());
    if (inserted) {
      iter->second = ui::AXUniqueId::Create();
    }
    return iter->second;
  }
  void OnAXNodeDeleted(ui::AXNodeID ax_node_id) override {
    unique_ids_.erase(ax_node_id);
  }

 private:
  absl::flat_hash_map<ui::AXNodeID, ui::AXUniqueId> unique_ids_;
};

class FocusedTestDelegate : public ui::TestAXPlatformTreeManagerDelegate {
 public:
  bool AccessibilityViewHasFocus() override { return true; }
};

class RecordingActionDelegate : public ui::TestAXPlatformTreeManagerDelegate {
 public:
  void AccessibilityPerformAction(const ui::AXActionData& data) override {
    actions_.push_back(data);
  }

  const std::vector<ui::AXActionData>& actions() const { return actions_; }
  void clear_actions() { actions_.clear(); }

 private:
  std::vector<ui::AXActionData> actions_;
};

// Helper class for building test AXNodeData.
class TestAXNodeDataBuilder {
 public:
  ui::AXNodeData Build(ax::mojom::Role role) {
    ui::AXNodeData data;
    data.id = next_id_;
    data.role = role;
    ++next_id_;
    return data;
  }

  ui::AXNodeData BuildStaticText(const std::string& name) {
    ui::AXNodeData node_data = Build(ax::mojom::Role::kStaticText);
    node_data.SetName(name);
    return node_data;
  }

  ui::AXNodeData BuildInlineTextBox(const std::string& name) {
    ui::AXNodeData node_data = Build(ax::mojom::Role::kInlineTextBox);
    node_data.SetName(name);
    return node_data;
  }

 private:
  ui::AXNodeID next_id_ = 1;
};

// Iterates through `dependency_chain`. Sets the ui::AXNodeData at index i as a
// child of the ui::AXNodeData at index i-1. A new child is always added at the
// end of the parent node's current children.
void SetChildDependencyChain(
    std::initializer_list<ui::AXNodeData*> dependency_chain) {
  ui::AXNodeData* parent = nullptr;
  for (ui::AXNodeData* child : dependency_chain) {
    if (parent && !std::ranges::contains(parent->child_ids, child->id)) {
      parent->child_ids.push_back(child->id);
    }
    parent = child;
  }
}

void ExpectTextChangeTriple(const BrowserAccessibilityAndroid& node,
                            int expected_from,
                            int expected_added,
                            int expected_removed,
                            const std::u16string& expected_before,
                            const std::u16string& expected_after) {
  const std::u16string before = node.GetTextChangeBeforeText();
  const std::u16string after = node.GetTextContentUTF16();
  const int from = node.GetTextChangeFromIndex();
  const int added = node.GetTextChangeAddedCount();
  const int removed = node.GetTextChangeRemovedCount();

  EXPECT_EQ(expected_before, before);
  EXPECT_EQ(expected_after, after);
  EXPECT_EQ(expected_from, from);
  EXPECT_EQ(expected_added, added);
  EXPECT_EQ(expected_removed, removed);

  // Verify the diff indices stay in bounds and the lengths add up.
  EXPECT_GE(from, 0);
  EXPECT_LE(from, static_cast<int>(before.length()));
  EXPECT_LE(from, static_cast<int>(after.length()));
  EXPECT_GE(added, 0);
  EXPECT_GE(removed, 0);
  EXPECT_LE(from + added, static_cast<int>(after.length()));
  EXPECT_LE(from + removed, static_cast<int>(before.length()));
  EXPECT_EQ(static_cast<int>(before.length()) - removed + added,
            static_cast<int>(after.length()));
}

}  // namespace

using RetargetEventType = ui::AXTreeManager::RetargetEventType;
using ui::AXStyleData;
using RangePairs = AXStyleData::RangePairs;

using ::testing::Eq;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

class MockContentClient : public TestContentClient {
 public:
  std::u16string GetLocalizedString(int message_id) override {
    switch (message_id) {
      case IDS_AX_UNLABELED_IMAGE_ROLE_DESCRIPTION:
        return u"Unlabeled image";
      case IDS_AX_IMAGE_ELIGIBLE_FOR_ANNOTATION_ANDROID:
        return u"This image isn't labeled. Double tap on the more options "
               u"button at the top of the browser to get image descriptions.";
      case IDS_AX_IMAGE_ANNOTATION_PENDING:
        return u"Getting description...";
      case IDS_AX_IMAGE_ANNOTATION_ADULT:
        return u"Appears to contain adult content. No description available.";
      case IDS_AX_IMAGE_ANNOTATION_NO_DESCRIPTION:
        return u"No description available.";
      case IDS_AX_TOGGLE_BUTTON_ON:
        return u"On";
      case IDS_AX_TOGGLE_BUTTON_OFF:
        return u"Off";
      case IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_X_OPTIONS_AVAILABLE:
        return u"$1 options available";
      case IDS_AX_COMBOBOX_EXPANDED_AUTOCOMPLETE_DEFAULT:
        return u"Options available";
      case IDS_AX_COMBOBOX_EXPANDED:
        return u"Expanded";
      case IDS_AX_MULTISELECTABLE_STATE_DESCRIPTION:
        return u"multiselectable, $1 of $2 selected.";
      case IDS_AX_MULTISELECTABLE_STATE_DESCRIPTION_NONE:
        return u"multiselectable, none selected.";
      case IDS_AX_ROLE_BANNER:
        return u"banner";
      case IDS_AX_ROLE_BLOCKQUOTE:
        return u"blockquote";
      case IDS_AX_ROLE_COMPLEMENTARY:
        return u"complementary";
      case IDS_AX_ROLE_CONTENT_INFO:
        return u"content information";
      case IDS_AX_ROLE_FOOTER:
        return u"footer";
      case IDS_AX_ROLE_MAIN_CONTENT:
        return u"main";
      case IDS_AX_ROLE_NAVIGATIONAL_LINK:
        return u"navigation";
      case IDS_AX_ROLE_SEARCH:
        return u"search";
      case IDS_AX_ROLE_NOTE:
        return u"note";
      case IDS_AX_ROLE_REGION:
        return u"region";
      case IDS_AX_ROLE_DESCRIPTION_TERM:
        return u"term";
      default:
        return std::u16string();
    }
  }
};

class TestWebContentsAccessibilityDelegate
    : public WebContentsAccessibilityHelper::Delegate {
 public:
  BrowserAccessibilityManagerAndroid* GetRootBrowserAccessibilityManager()
      const override {
    return nullptr;
  }
  ui::AXMode GetAccessibilityModeForMetrics() const override {
    return ui::AXMode();
  }
  bool IsAXModeChangeAllowed() const override { return false; }
  void OnJavaObjectDeleteEarly() override {}
};

class MockWebContentsAccessibilityHelper
    : public WebContentsAccessibilityHelper {
 public:
  MockWebContentsAccessibilityHelper()
      : WebContentsAccessibilityHelper(DefaultDelegate()) {}
  explicit MockWebContentsAccessibilityHelper(Delegate& delegate)
      : WebContentsAccessibilityHelper(delegate) {}

 private:
  static TestWebContentsAccessibilityDelegate& DefaultDelegate() {
    static base::NoDestructor<TestWebContentsAccessibilityDelegate> instance;
    return *instance;
  }

 public:
  MOCK_METHOD(void,
              HandleWindowContentChange,
              (int32_t unique_id, int32_t subType),
              (override));

  MOCK_METHOD(void, HandlePaneOpened, (int32_t unique_id), (override));
  MOCK_METHOD(void, HandlePaneClosed, (int32_t unique_id), (override));

  MOCK_METHOD(void, HandleNavigate, (int32_t root_id), (override));

  MOCK_METHOD(void,
              HandleContentChanged,
              (int32_t unique_id, bool set_subtree_changed),
              (override));

  MOCK_METHOD(bool,
              IsNodeLikelyKnownByAndroidFrameworkForExperiment,
              (int32_t unique_id),
              (override));

  BrowserAccessibilityAndroid* GetAXFromUniqueIDForTesting(
      int32_t unique_id) const {
    return GetAXFromUniqueID(unique_id);
  }

  void CallBaseHandleNavigate(int32_t root_id) {
    WebContentsAccessibilityHelper::HandleNavigate(root_id);
  }
};

// Static-tree delegate owning a `MockWebContentsAccessibilityHelper` and a root
// manager for unit tests that build a tree from a `ui::AXTreeUpdate`.
class TestStaticTreeDelegate : public TestWebContentsAccessibilityDelegate {
 public:
  explicit TestStaticTreeDelegate(
      const ui::AXTreeUpdate& ax_tree_snapshot,
      ui::AXPlatformTreeManagerDelegate* delegate = nullptr) {
    root_manager_ = std::make_unique<BrowserAccessibilityManagerAndroid>(
        ax_tree_snapshot, wcax_.GetWeakPtr(), node_id_delegate_, delegate);
    root_manager_->BuildAXTreeHitTestCache();
  }

  MockWebContentsAccessibilityHelper& wcax() { return wcax_; }

  BrowserAccessibilityManagerAndroid* GetRootBrowserAccessibilityManager()
      const override {
    return root_manager_.get();
  }

 private:
  UniqueAXNodeIdDelegate node_id_delegate_;
  MockWebContentsAccessibilityHelper wcax_{*this};
  std::unique_ptr<BrowserAccessibilityManagerAndroid> root_manager_;
};

class BrowserAccessibilityAndroidTest : public ::testing::Test {
 public:
  BrowserAccessibilityAndroidTest();

  BrowserAccessibilityAndroidTest(const BrowserAccessibilityAndroidTest&) =
      delete;
  BrowserAccessibilityAndroidTest& operator=(
      const BrowserAccessibilityAndroidTest&) = delete;

  ~BrowserAccessibilityAndroidTest() override;

  std::unique_ptr<ui::BrowserAccessibilityManager> CreateManager(
      const ui::AXTreeUpdate& tree_update) {
    return std::unique_ptr<ui::BrowserAccessibilityManager>(
        BrowserAccessibilityManagerAndroid::Create(
            tree_update, node_id_delegate_,
            test_browser_accessibility_delegate_.get()));
  }

  // Creates a `contenteditable` tree with `initial_text`, applies an update to
  // `updated_text`, and returns the manager owning the node at ID 2.
  std::unique_ptr<ui::BrowserAccessibilityManager>
  CreateContentEditableWithTextUpdate(const std::u16string& initial_text,
                                      const std::u16string& updated_text,
                                      int updated_sel_offset = -1,
                                      int committed_text_length = 0) {
    ui::AXNodeData static_text;
    static_text.id = 3;
    static_text.role = ax::mojom::Role::kStaticText;
    static_text.AddState(ax::mojom::State::kEditable);
    static_text.AddState(ax::mojom::State::kRichlyEditable);
    static_text.SetName(initial_text);

    ui::AXNodeData editable;
    editable.id = 2;
    editable.role = ax::mojom::Role::kGenericContainer;
    editable.AddState(ax::mojom::State::kEditable);
    editable.AddState(ax::mojom::State::kRichlyEditable);
    editable.AddState(ax::mojom::State::kFocusable);
    editable.AddBoolAttribute(ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot,
                              true);
    editable.child_ids = {static_text.id};

    ui::AXNodeData root;
    root.id = 1;
    root.role = ax::mojom::Role::kRootWebArea;
    root.child_ids = {editable.id};

    ui::AXTreeUpdate initial_update =
        MakeAXTreeUpdateForTesting(root, editable, static_text);
    initial_update.has_tree_data = true;
    initial_update.tree_data.focus_id = editable.id;
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateManager(initial_update);

    ui::AXNodeData updated_static_text = static_text;
    updated_static_text.SetName(updated_text);

    ui::AXNodeData updated_editable = editable;
    if (committed_text_length > 0) {
      updated_editable.AddIntAttribute(
          ax::mojom::IntAttribute::kCommittedTextLength, committed_text_length);
    }

    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].nodes = {updated_editable,
                                           updated_static_text};
    if (updated_sel_offset >= 0) {
      updates_and_events.updates[0].has_tree_data = true;
      updates_and_events.updates[0].tree_data = manager->GetTreeData();
      updates_and_events.updates[0].tree_data.sel_anchor_object_id =
          static_text.id;
      updates_and_events.updates[0].tree_data.sel_anchor_offset =
          updated_sel_offset;
      updates_and_events.updates[0].tree_data.sel_focus_object_id =
          static_text.id;
      updates_and_events.updates[0].tree_data.sel_focus_offset =
          updated_sel_offset;
    }
    manager->OnAccessibilityEvents(updates_and_events);
    return manager;
  }

  // Creates an atomic `kTextField` with `initial_value`, applies an update to
  // `updated_value` with `updated_sel_start` and `committed_text_length`, and
  // returns the manager owning the node at ID 2.
  std::unique_ptr<ui::BrowserAccessibilityManager>
  CreateAtomicTextFieldWithUpdate(const std::u16string& initial_value,
                                  const std::u16string& updated_value,
                                  int updated_sel_start,
                                  int committed_text_length) {
    ui::AXNodeData text_field;
    text_field.id = 2;
    text_field.role = ax::mojom::Role::kTextField;
    text_field.AddState(ax::mojom::State::kEditable);
    text_field.AddState(ax::mojom::State::kFocusable);
    text_field.SetValue(initial_value);
    text_field.AddIntAttribute(ax::mojom::IntAttribute::kTextSelStart,
                               static_cast<int>(initial_value.length()));
    text_field.AddIntAttribute(ax::mojom::IntAttribute::kTextSelEnd,
                               static_cast<int>(initial_value.length()));

    ui::AXNodeData root;
    root.id = 1;
    root.role = ax::mojom::Role::kRootWebArea;
    root.child_ids = {text_field.id};

    ui::AXTreeUpdate initial_update =
        MakeAXTreeUpdateForTesting(root, text_field);
    initial_update.has_tree_data = true;
    initial_update.tree_data.focus_id = text_field.id;
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateManager(initial_update);

    ui::AXNodeData updated_field = text_field;
    updated_field.SetValue(updated_value);
    updated_field.AddIntAttribute(ax::mojom::IntAttribute::kTextSelStart,
                                  updated_sel_start);
    updated_field.AddIntAttribute(ax::mojom::IntAttribute::kTextSelEnd,
                                  updated_sel_start);
    if (committed_text_length > 0) {
      updated_field.AddIntAttribute(
          ax::mojom::IntAttribute::kCommittedTextLength, committed_text_length);
    }

    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].nodes = {updated_field};
    manager->OnAccessibilityEvents(updates_and_events);
    return manager;
  }

  // Verifies all four combinations of a className mapping feature and its
  // paired roleDescription deprecation feature for a node with `role`,
  // including preserving an author-specified aria-roledescription.
  void ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role role,
      const base::Feature& map_feature,
      const base::Feature& deprecate_feature,
      const char* expected_class_name,
      const std::u16string& expected_role_description,
      const char* expected_legacy_class_name = ui::kAXViewClassname) {
    ui::AXNodeData target;
    target.id = 2;
    target.role = role;

    ui::AXNodeData custom_target;
    custom_target.id = 3;
    custom_target.role = role;
    custom_target.AddStringAttribute(
        ax::mojom::StringAttribute::kRoleDescription, "custom role");

    ui::AXNodeData root;
    root.id = 1;
    root.role = ax::mojom::Role::kRootWebArea;
    root.child_ids = {target.id, custom_target.id};

    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateManager(MakeAXTreeUpdateForTesting(root, target, custom_target));
    auto* node =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    auto* custom_node =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(3));
    ASSERT_NE(nullptr, node);
    ASSERT_NE(nullptr, custom_node);

    {
      SCOPED_TRACE("Both flags disabled");
      base::test::ScopedFeatureList features;
      features.InitWithFeatures({}, {map_feature, deprecate_feature});
      EXPECT_STREQ(expected_legacy_class_name, node->GetClassName());
      EXPECT_EQ(expected_role_description, node->GetAndroidRoleDescription());
      EXPECT_STREQ(expected_legacy_class_name, custom_node->GetClassName());
      EXPECT_EQ(u"custom role", custom_node->GetAndroidRoleDescription());
    }
    {
      SCOPED_TRACE("Only map feature enabled");
      base::test::ScopedFeatureList features;
      features.InitWithFeatures({map_feature}, {deprecate_feature});
      EXPECT_STREQ(expected_class_name, node->GetClassName());
      EXPECT_EQ(expected_role_description, node->GetAndroidRoleDescription());
      EXPECT_STREQ(expected_class_name, custom_node->GetClassName());
      EXPECT_EQ(u"custom role", custom_node->GetAndroidRoleDescription());
    }
    {
      SCOPED_TRACE("Both flags enabled");
      base::test::ScopedFeatureList features;
      features.InitWithFeatures({map_feature, deprecate_feature}, {});
      EXPECT_STREQ(expected_class_name, node->GetClassName());
      EXPECT_EQ(u"", node->GetAndroidRoleDescription());
      EXPECT_STREQ(expected_class_name, custom_node->GetClassName());
      EXPECT_EQ(u"custom role", custom_node->GetAndroidRoleDescription());
    }
    {
      SCOPED_TRACE("Only deprecate feature enabled");
      base::test::ScopedFeatureList features;
      features.InitWithFeatures({deprecate_feature}, {map_feature});
      EXPECT_STREQ(expected_legacy_class_name, node->GetClassName());
      EXPECT_EQ(expected_role_description, node->GetAndroidRoleDescription());
      EXPECT_STREQ(expected_legacy_class_name, custom_node->GetClassName());
      EXPECT_EQ(u"custom role", custom_node->GetAndroidRoleDescription());
    }
  }

 protected:
  static const ui::AXNodeID ROOT_ID = 100;

  std::unique_ptr<ui::TestAXPlatformTreeManagerDelegate>
      test_browser_accessibility_delegate_;
  ui::TestAXNodeIdDelegate node_id_delegate_;
  TestWebContentsAccessibilityDelegate mock_delegate_;
  MockWebContentsAccessibilityHelper mock_web_contents_accessibility_helper_{
      mock_delegate_};

 private:
  void SetUp() override;
  void TearDown() override;
  MockContentClient client_;

  // This is needed to prevent a DCHECK failure when OnAccessibilityApiUsage
  // is called in BrowserAccessibility::GetRole.
  content::BrowserTaskEnvironment task_environment_;
};

BrowserAccessibilityAndroidTest::BrowserAccessibilityAndroidTest() = default;

BrowserAccessibilityAndroidTest::~BrowserAccessibilityAndroidTest() = default;

void BrowserAccessibilityAndroidTest::SetUp() {
  test_browser_accessibility_delegate_ =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  test_browser_accessibility_delegate_->SetWebContentsAccessibility(
      &mock_web_contents_accessibility_helper_);
  SetContentClient(&client_);
}

void BrowserAccessibilityAndroidTest::TearDown() {
  BrowserAccessibilityAndroid::ResetLeafCache();
}

TEST_F(BrowserAccessibilityAndroidTest, TestRetargetTextOnly) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Hello, world");

  ui::AXNodeData para1;
  para1.id = 11;
  para1.role = ax::mojom::Role::kParagraph;
  para1.child_ids = {text1.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {para1.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, para1, text1), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  EXPECT_FALSE(root_obj->IsLeaf());
  EXPECT_TRUE(root_obj->CanFireEvents());
  ui::BrowserAccessibility* para_obj = root_obj->PlatformGetChild(0);
  EXPECT_TRUE(para_obj->IsLeaf());
  EXPECT_TRUE(para_obj->CanFireEvents());
  ui::BrowserAccessibility* text_obj = manager->GetFromID(111);
  EXPECT_TRUE(text_obj->IsLeaf());
  EXPECT_FALSE(text_obj->CanFireEvents());
  ui::BrowserAccessibility* updated =
      manager->RetargetBrowserAccessibilityForEvents(
          text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  // |updated| should be the paragraph.
  EXPECT_EQ(11, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());
  manager.reset();
}

TEST_F(BrowserAccessibilityAndroidTest, TestRetargetHeading) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;

  ui::AXNodeData heading1;
  heading1.id = 11;
  heading1.role = ax::mojom::Role::kHeading;
  heading1.SetName("heading");
  heading1.child_ids = {text1.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {heading1.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, heading1, text1), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  EXPECT_FALSE(root_obj->IsLeaf());
  EXPECT_TRUE(root_obj->CanFireEvents());
  ui::BrowserAccessibility* heading_obj = root_obj->PlatformGetChild(0);
  EXPECT_TRUE(heading_obj->IsLeaf());
  EXPECT_TRUE(heading_obj->CanFireEvents());
  ui::BrowserAccessibility* text_obj = manager->GetFromID(111);
  EXPECT_TRUE(text_obj->IsLeaf());
  EXPECT_FALSE(text_obj->CanFireEvents());
  ui::BrowserAccessibility* updated =
      manager->RetargetBrowserAccessibilityForEvents(
          text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  // |updated| should be the heading.
  EXPECT_EQ(11, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());
  manager.reset();
}

TEST_F(BrowserAccessibilityAndroidTest, TestRetargetFocusable) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;

  ui::AXNodeData para1;
  para1.id = 11;
  para1.role = ax::mojom::Role::kParagraph;
  para1.AddState(ax::mojom::State::kFocusable);
  para1.SetName("focusable");
  para1.child_ids = {text1.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {para1.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, para1, text1), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  EXPECT_FALSE(root_obj->IsLeaf());
  EXPECT_TRUE(root_obj->CanFireEvents());
  ui::BrowserAccessibility* para_obj = root_obj->PlatformGetChild(0);
  EXPECT_TRUE(para_obj->IsLeaf());
  EXPECT_TRUE(para_obj->CanFireEvents());
  ui::BrowserAccessibility* text_obj = manager->GetFromID(111);
  EXPECT_TRUE(text_obj->IsLeaf());
  EXPECT_FALSE(text_obj->CanFireEvents());
  ui::BrowserAccessibility* updated =
      manager->RetargetBrowserAccessibilityForEvents(
          text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  // |updated| should be the paragraph.
  EXPECT_EQ(11, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());
  manager.reset();
}

TEST_F(BrowserAccessibilityAndroidTest, TestRetargetInputControl) {
  // Build the tree that has a form with input time.
  // +rootWebArea
  // ++genericContainer
  // +++form
  // ++++labelText
  // +++++staticText
  // ++++inputTime
  // +++++genericContainer
  // ++++++staticText
  // ++++button
  // +++++staticText
  ui::AXNodeData label_text;
  label_text.id = 11111;
  label_text.role = ax::mojom::Role::kStaticText;
  label_text.SetName("label");

  ui::AXNodeData label;
  label.id = 1111;
  label.role = ax::mojom::Role::kLabelText;
  label.child_ids = {label_text.id};

  ui::AXNodeData input_text;
  input_text.id = 111211;
  input_text.role = ax::mojom::Role::kStaticText;
  input_text.SetName("input_text");

  ui::AXNodeData input_container;
  input_container.id = 11121;
  input_container.role = ax::mojom::Role::kGenericContainer;
  input_container.child_ids = {input_text.id};

  ui::AXNodeData input_time;
  input_time.id = 1112;
  input_time.role = ax::mojom::Role::kInputTime;
  input_time.AddState(ax::mojom::State::kFocusable);
  input_time.child_ids = {input_container.id};

  ui::AXNodeData button_text;
  button_text.id = 11131;
  button_text.role = ax::mojom::Role::kStaticText;
  button_text.AddState(ax::mojom::State::kFocusable);
  button_text.SetName("button");

  ui::AXNodeData button;
  button.id = 1113;
  button.role = ax::mojom::Role::kButton;
  button.child_ids = {button_text.id};

  ui::AXNodeData form;
  form.id = 111;
  form.role = ax::mojom::Role::kForm;
  form.child_ids = {label.id, input_time.id, button.id};

  ui::AXNodeData container;
  container.id = 11;
  container.role = ax::mojom::Role::kGenericContainer;
  container.child_ids = {form.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container, form, label, label_text,
                                     input_time, input_container, input_text,
                                     button, button_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  EXPECT_FALSE(root_obj->IsLeaf());
  EXPECT_TRUE(root_obj->CanFireEvents());
  ui::BrowserAccessibility* label_obj = manager->GetFromID(label.id);
  EXPECT_TRUE(label_obj->IsLeaf());
  EXPECT_TRUE(label_obj->CanFireEvents());
  ui::BrowserAccessibility* label_text_obj = manager->GetFromID(label_text.id);
  EXPECT_TRUE(label_text_obj->IsLeaf());
  EXPECT_FALSE(label_text_obj->CanFireEvents());
  ui::BrowserAccessibility* updated =
      manager->RetargetBrowserAccessibilityForEvents(
          label_text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  EXPECT_EQ(label.id, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());

  ui::BrowserAccessibility* input_time_obj = manager->GetFromID(input_time.id);
  EXPECT_TRUE(input_time_obj->IsLeaf());
  EXPECT_TRUE(input_time_obj->CanFireEvents());
  ui::BrowserAccessibility* input_time_container_obj =
      manager->GetFromID(input_container.id);
  EXPECT_TRUE(input_time_container_obj->IsLeaf());
  EXPECT_FALSE(input_time_container_obj->CanFireEvents());
  updated = manager->RetargetBrowserAccessibilityForEvents(
      input_time_container_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  EXPECT_EQ(input_time.id, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());
  ui::BrowserAccessibility* input_text_obj = manager->GetFromID(input_text.id);
  EXPECT_TRUE(input_text_obj->IsLeaf());
  EXPECT_FALSE(input_text_obj->CanFireEvents());
  updated = manager->RetargetBrowserAccessibilityForEvents(
      input_text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  EXPECT_EQ(input_time.id, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());

  ui::BrowserAccessibility* button_obj = manager->GetFromID(button.id);
  EXPECT_TRUE(button_obj->IsLeaf());
  EXPECT_TRUE(button_obj->CanFireEvents());
  ui::BrowserAccessibility* button_text_obj =
      manager->GetFromID(button_text.id);
  EXPECT_TRUE(button_text_obj->IsLeaf());
  EXPECT_FALSE(button_text_obj->CanFireEvents());
  updated = manager->RetargetBrowserAccessibilityForEvents(
      button_text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  EXPECT_EQ(button.id, updated->GetId());
  EXPECT_TRUE(updated->CanFireEvents());
  manager.reset();
}

TEST_F(BrowserAccessibilityAndroidTest, TestGetTextContent) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("1Foo");

  ui::AXNodeData text2;
  text2.id = 112;
  text2.role = ax::mojom::Role::kStaticText;
  text2.SetName("2Bar");

  ui::AXNodeData text3;
  text3.id = 113;
  text3.role = ax::mojom::Role::kStaticText;
  text3.SetName("3Baz");

  ui::AXNodeData empty_container;
  empty_container.id = 12;
  empty_container.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData container_para;
  container_para.id = 11;
  container_para.role = ax::mojom::Role::kGenericContainer;
  container_para.child_ids = {text1.id, text2.id, text3.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container_para.id, empty_container.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container_para, empty_container,
                                     text1, text2, text3),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* container_obj = manager->GetFromID(11);
  ui::BrowserAccessibility* empty_obj = manager->GetFromID(12);

  // Default caller gets full text.
  EXPECT_EQ(u"1Foo2Bar3Baz", container_obj->GetTextContentUTF16());

  BrowserAccessibilityAndroid* node =
      static_cast<BrowserAccessibilityAndroid*>(container_obj);
  BrowserAccessibilityAndroid* empty_node =
      static_cast<BrowserAccessibilityAndroid*>(empty_obj);

  // HasTextContent returns true when text is present, false when empty.
  EXPECT_TRUE(node->HasTextContent());
  EXPECT_FALSE(empty_node->HasTextContent());

  // No predicate returns all text.
  EXPECT_EQ(u"1Foo2Bar3Baz", node->GetSubstringTextContentUTF16(std::nullopt));
  // Non-empty predicate terminates after one text node.
  EXPECT_EQ(u"1Foo", node->GetSubstringTextContentUTF16(1));
  // Length of 5 not satisfied by one node.
  EXPECT_EQ(u"1Foo2Bar", node->GetSubstringTextContentUTF16(5));
  // Length of 10 not satisfied by two nodes.
  EXPECT_EQ(u"1Foo2Bar3Baz", node->GetSubstringTextContentUTF16(10));
  manager.reset();
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestImageRoleDescription_UnlabeledImage) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(6);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3, 4, 5, 6};

  // Images with these annotation statuses should report "Unlabeled image"
  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationPending);

  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kImage;
  tree.nodes[3].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationEmpty);

  tree.nodes[4].id = 5;
  tree.nodes[4].role = ax::mojom::Role::kImage;
  tree.nodes[4].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationAdult);

  tree.nodes[5].id = 6;
  tree.nodes[5].role = ax::mojom::Role::kImage;
  tree.nodes[5].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationProcessFailed);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  for (int child_index = 0;
       child_index < static_cast<int>(tree.nodes[0].child_ids.size());
       ++child_index) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(
            manager->GetBrowserAccessibilityRoot()->PlatformGetChild(
                child_index));

    EXPECT_EQ(u"Unlabeled image", child->GetAndroidRoleDescription());
  }
}

TEST_F(BrowserAccessibilityAndroidTest, TestImageRoleDescription_Empty) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(6);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3, 4, 5, 6};

  // Images with these annotation statuses should report nothing.
  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kNone);

  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kImage;
  tree.nodes[3].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kWillNotAnnotateDueToScheme);

  tree.nodes[4].id = 5;
  tree.nodes[4].role = ax::mojom::Role::kImage;
  tree.nodes[4].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kIneligibleForAnnotation);

  tree.nodes[5].id = 6;
  tree.nodes[5].role = ax::mojom::Role::kImage;
  tree.nodes[5].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kSilentlyEligibleForAnnotation);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  for (int child_index = 0;
       child_index < static_cast<int>(tree.nodes[0].child_ids.size());
       ++child_index) {
    BrowserAccessibilityAndroid* child =
        static_cast<BrowserAccessibilityAndroid*>(
            manager->GetBrowserAccessibilityRoot()->PlatformGetChild(
                child_index));

    EXPECT_EQ(std::u16string(), child->GetAndroidRoleDescription());
  }
}

TEST_F(BrowserAccessibilityAndroidTest, TestImageInnerText_Eligible) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(3);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation);
  tree.nodes[1].AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kLtr));

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetName("image_name");
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kEligibleForAnnotation);
  tree.nodes[2].AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<int32_t>(ax::mojom::WritingDirection::kRtl));

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  BrowserAccessibilityAndroid* image_ltr =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  EXPECT_EQ(
      u"This image isn't labeled. Double tap on the more options "
      u"button at the top of the browser to get image descriptions.",
      image_ltr->GetAndroidContentDescription());
  EXPECT_EQ(std::u16string(), image_ltr->GetAndroidSupplementalDescription());
  EXPECT_EQ(std::u16string(), image_ltr->GetTextContentUTF16());
  EXPECT_TRUE(image_ltr->IsInterestingOnAndroid());

  BrowserAccessibilityAndroid* image_rtl =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  EXPECT_EQ(u"image_name", image_rtl->GetAndroidContentDescription());
  EXPECT_EQ(
      u"This image isn't labeled. Double tap on the more options "
      u"button at the top of the browser to get image descriptions.",
      image_rtl->GetAndroidSupplementalDescription());
  EXPECT_EQ(std::u16string(), image_rtl->GetTextContentUTF16());
  EXPECT_TRUE(image_rtl->IsInterestingOnAndroid());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestImageInnerText_PendingAdultOrEmpty) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(5);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3, 4, 5};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationPending);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationEmpty);

  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kImage;
  tree.nodes[3].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationAdult);

  tree.nodes[4].id = 5;
  tree.nodes[4].role = ax::mojom::Role::kImage;
  tree.nodes[4].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationProcessFailed);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  BrowserAccessibilityAndroid* image_pending =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  BrowserAccessibilityAndroid* image_empty =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  BrowserAccessibilityAndroid* image_adult =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(2));

  BrowserAccessibilityAndroid* image_failed =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(3));

  EXPECT_EQ(u"Getting description...",
            image_pending->GetAndroidContentDescription());
  EXPECT_TRUE(image_pending->IsInterestingOnAndroid());
  EXPECT_EQ(u"No description available.",
            image_empty->GetAndroidContentDescription());
  EXPECT_TRUE(image_empty->IsInterestingOnAndroid());
  EXPECT_EQ(u"Appears to contain adult content. No description available.",
            image_adult->GetAndroidContentDescription());
  EXPECT_TRUE(image_adult->IsInterestingOnAndroid());
  EXPECT_EQ(u"No description available.",
            image_failed->GetAndroidContentDescription());
  EXPECT_TRUE(image_failed->IsInterestingOnAndroid());
}

TEST_F(BrowserAccessibilityAndroidTest, TestImageInnerText_Ineligible) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(5);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3, 4, 5};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kNone);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetName("image_name");
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kWillNotAnnotateDueToScheme);

  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kImage;
  tree.nodes[3].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kIneligibleForAnnotation);

  tree.nodes[4].id = 5;
  tree.nodes[4].role = ax::mojom::Role::kImage;
  tree.nodes[4].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kSilentlyEligibleForAnnotation);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  BrowserAccessibilityAndroid* image_none =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  BrowserAccessibilityAndroid* image_scheme =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  BrowserAccessibilityAndroid* image_ineligible =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(2));

  BrowserAccessibilityAndroid* image_silent =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(3));

  EXPECT_EQ(std::u16string(), image_none->GetTextContentUTF16());

  EXPECT_EQ(u"image_name", image_scheme->GetAndroidContentDescription());
  EXPECT_EQ(std::u16string(), image_scheme->GetTextContentUTF16());
  EXPECT_EQ(std::u16string(),
            image_scheme->GetAndroidSupplementalDescription());

  EXPECT_EQ(std::u16string(), image_ineligible->GetTextContentUTF16());
  EXPECT_EQ(std::u16string(), image_silent->GetTextContentUTF16());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestImageInnerText_AnnotationSucceeded) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(3);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].AddStringAttribute(ax::mojom::StringAttribute::kImageAnnotation,
                                   "test_annotation");
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].SetName("image_name");
  tree.nodes[2].AddStringAttribute(ax::mojom::StringAttribute::kImageAnnotation,
                                   "test_annotation");
  tree.nodes[2].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  android_manager->set_allow_image_descriptions_for_testing(true);

  BrowserAccessibilityAndroid* image_succeeded =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  BrowserAccessibilityAndroid* image_succeeded_with_name =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  // contentDescription holds author-provided non-visible alt text, textContent
  // holds visible text, and supplementalDescription holds secondary
  // information. When there is no alt text, the annotation should be promoted
  // to contentDescription as it is the primary label for the node.
  EXPECT_EQ(u"test_annotation",
            image_succeeded->GetAndroidContentDescription());
  EXPECT_EQ(std::u16string(), image_succeeded->GetTextContentUTF16());
  EXPECT_EQ(std::u16string(),
            image_succeeded->GetAndroidSupplementalDescription());
  EXPECT_TRUE(image_succeeded->IsInterestingOnAndroid());

  // When alt text is present, it should be mapped to contentDescription, and
  // the annotation should be mapped to supplementalDescription. Mapping to two
  // separate fields (instead of concatenating the two into one field) allows
  // accessibility services to distinguish between the author intent and
  // generated description.
  EXPECT_EQ(u"image_name",
            image_succeeded_with_name->GetAndroidContentDescription());
  EXPECT_EQ(u"test_annotation",
            image_succeeded_with_name->GetAndroidSupplementalDescription());
  EXPECT_EQ(std::u16string(), image_succeeded_with_name->GetTextContentUTF16());
  EXPECT_TRUE(image_succeeded_with_name->IsInterestingOnAndroid());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestUnlabeledImageIsInterestingOnAndroid) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(3);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3};

  // Node 2: Unlabeled image with an AI annotation.
  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kImage;
  tree.nodes[1].SetImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus::kAnnotationSucceeded);
  tree.nodes[1].AddStringAttribute(
      ax::mojom::StringAttribute::kImageAnnotation,
      "test_annotation");

  // Node 3: Unlabeled image with Image Descriptions disabled, using URL
  // fallback.
  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kImage;
  tree.nodes[2].AddStringAttribute(
      ax::mojom::StringAttribute::kUrl,
      "https://chrome-accessibility.appspot.com/static/test_image.jpg");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());

  BrowserAccessibilityAndroid* image_annotated =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));
  BrowserAccessibilityAndroid* image_fallback =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  // 1. With Image Descriptions ON:
  android_manager->set_allow_image_descriptions_for_testing(true);
  EXPECT_EQ(u"test_annotation",
            image_annotated->GetAndroidContentDescription());
  EXPECT_TRUE(image_annotated->IsInterestingOnAndroid());

  // 2. With Image Descriptions OFF:
  android_manager->set_allow_image_descriptions_for_testing(false);
  EXPECT_EQ(u"test_image", image_fallback->GetTextContentUTF16());
  EXPECT_TRUE(image_fallback->IsInterestingOnAndroid());
}

TEST_F(BrowserAccessibilityAndroidTest, TestCanvasInnerText_Annotation) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(4);
  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2, 3, 4};

  // Case 1: Unnamed canvas.
  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kCanvas;
  tree.nodes[1].SetNameFrom(ax::mojom::NameFrom::kNone);
  tree.nodes[1].AddStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation, "test_annotation");

  // Case 2: Named canvas (from attribute, e.g. aria-label).
  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kCanvas;
  tree.nodes[2].SetName("canvas_name");
  tree.nodes[2].SetNameFrom(ax::mojom::NameFrom::kAttribute);
  tree.nodes[2].AddStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation, "test_annotation");

  // Case 3: Named canvas (from contents).
  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kCanvas;
  tree.nodes[3].SetName("canvas_name");
  tree.nodes[3].SetNameFrom(ax::mojom::NameFrom::kContents);
  tree.nodes[3].AddStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation, "test_annotation");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* canvas_unnamed =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  BrowserAccessibilityAndroid* canvas_named_attribute =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(1));

  BrowserAccessibilityAndroid* canvas_named_contents =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot()->PlatformGetChild(2));

  // Case 1: When there is no name, the canvas annotation is promoted to
  // contentDescription.
  EXPECT_EQ(u"test_annotation", canvas_unnamed->GetAndroidContentDescription());
  EXPECT_EQ(std::u16string(), canvas_unnamed->GetTextContentUTF16());
  EXPECT_EQ(std::u16string(),
            canvas_unnamed->GetAndroidSupplementalDescription());

  // Case 2: When the name is from an attribute (e.g. aria-label), the name
  // should go to contentDescription and the annotation goes to
  // supplementalDescription.
  EXPECT_EQ(u"canvas_name",
            canvas_named_attribute->GetAndroidContentDescription());
  EXPECT_EQ(u"test_annotation",
            canvas_named_attribute->GetAndroidSupplementalDescription());
  EXPECT_EQ(std::u16string(), canvas_named_attribute->GetTextContentUTF16());

  // Case 3: When the name is from contents (e.g. inner text), the name should
  // go to the text (GetTextContentUTF16), and the annotation should go to
  // supplementalDescription.
  EXPECT_EQ(std::u16string(),
            canvas_named_contents->GetAndroidContentDescription());
  EXPECT_EQ(u"canvas_name", canvas_named_contents->GetTextContentUTF16());
  EXPECT_EQ(u"test_annotation",
            canvas_named_contents->GetAndroidSupplementalDescription());
}

TEST_F(BrowserAccessibilityAndroidTest,
       GetAndroidContentDescriptionMathMLMath) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kAccessibilityAndroidMath);

  // rootWebArea
  // ++mathMLMath
  // ++++mathMLRow
  // ++++++mathMLIdentifier
  // ++++++++staticText 'x'
  // ++++++++++inlineTextBox 'x'
  // ++++++mathMLOperator
  // ++++++++staticText '+'
  // ++++++++++inlineTextBox '+'
  // ++++++mathMLFraction
  // ++++++++mathMLNumber
  // ++++++++++staticText '1'
  // ++++++++++++inlineTextBox '1'
  // ++++++++mathMLNumber
  // ++++++++++staticText '2'
  // ++++++++++++inlineTextBox '2'
  TestAXNodeDataBuilder node_builder;
  ui::AXNodeData root = node_builder.Build(ax::mojom::Role::kRootWebArea);
  ui::AXNodeData math = node_builder.Build(ax::mojom::Role::kMathMLMath);
  ui::AXNodeData row = node_builder.Build(ax::mojom::Role::kMathMLRow);
  ui::AXNodeData identifier =
      node_builder.Build(ax::mojom::Role::kMathMLIdentifier);
  ui::AXNodeData identifier_text = node_builder.BuildStaticText("x");
  ui::AXNodeData identifier_box = node_builder.BuildInlineTextBox("x");
  SetChildDependencyChain(
      {&root, &math, &row, &identifier, &identifier_text, &identifier_box});

  ui::AXNodeData op = node_builder.Build(ax::mojom::Role::kMathMLOperator);
  ui::AXNodeData op_text = node_builder.BuildStaticText("+");
  ui::AXNodeData op_box = node_builder.BuildInlineTextBox("+");
  SetChildDependencyChain({&row, &op, &op_text, &op_box});

  ui::AXNodeData fraction =
      node_builder.Build(ax::mojom::Role::kMathMLFraction);
  ui::AXNodeData numerator = node_builder.Build(ax::mojom::Role::kMathMLNumber);
  ui::AXNodeData numerator_text = node_builder.BuildStaticText("1");
  ui::AXNodeData numerator_box = node_builder.BuildInlineTextBox("1");
  SetChildDependencyChain(
      {&row, &fraction, &numerator, &numerator_text, &numerator_box});

  ui::AXNodeData denominator =
      node_builder.Build(ax::mojom::Role::kMathMLNumber);
  ui::AXNodeData denominator_text = node_builder.BuildStaticText("2");
  ui::AXNodeData denominator_box = node_builder.BuildInlineTextBox("2");
  SetChildDependencyChain(
      {&fraction, &denominator, &denominator_text, &denominator_box});

  ui::AXTreeUpdate update;
  update.has_tree_data = true;
  update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
  update.tree_data.focused_tree_id = update.tree_data.tree_id;
  update.tree_data.parent_tree_id = ui::AXTreeIDUnknown();
  update.root_id = root.id;
  update.nodes = {root,
                  math,
                  row,
                  identifier,
                  identifier_text,
                  identifier_box,
                  op,
                  op_text,
                  op_box,
                  fraction,
                  numerator,
                  numerator_text,
                  numerator_box,
                  denominator,
                  denominator_text,
                  denominator_box};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  auto get_text = [&](const ui::AXNodeData& data) {
    return static_cast<BrowserAccessibilityAndroid*>(
               manager->GetFromID(data.id))
        ->GetAndroidContentDescription();
  };

  EXPECT_EQ(u"x + 1 2", get_text(math));
  EXPECT_TRUE(get_text(numerator_text).empty());
}

TEST_F(BrowserAccessibilityAndroidTest,
       GetAndroidContentDescriptionMathMLMath_AriaLabel) {
  for (bool should_enable_supplemental_descriptions : {true, false}) {
    base::test::ScopedFeatureList scoped_feature_list;
    if (should_enable_supplemental_descriptions) {
      scoped_feature_list.InitWithFeatures(
          /*enabled_features=*/
          {features::kAccessibilityAndroidMath,
           features::kAccessibilityPopulateSupplementalDescriptionApi},
          /*disabled_features=*/{});
    } else {
      scoped_feature_list.InitWithFeatures(
          /*enabled_features=*/{features::kAccessibilityAndroidMath},
          /*disabled_features=*/{
              features::kAccessibilityPopulateSupplementalDescriptionApi});
    }

    const std::u16string kMathAriaLabel = u"aria-label text";

    // rootWebArea
    // ++mathMLMath
    // ++++mathMLNumber
    // ++++++staticText '1'
    // ++++++++inlineTextBox '1'
    TestAXNodeDataBuilder node_builder;
    ui::AXNodeData root = node_builder.Build(ax::mojom::Role::kRootWebArea);
    ui::AXNodeData math = node_builder.Build(ax::mojom::Role::kMathMLMath);
    math.SetName(kMathAriaLabel);
    math.SetNameFrom(ax::mojom::NameFrom::kAttribute);
    ui::AXNodeData number = node_builder.Build(ax::mojom::Role::kMathMLNumber);
    ui::AXNodeData text = node_builder.BuildStaticText("1");
    ui::AXNodeData box = node_builder.BuildInlineTextBox("1");
    SetChildDependencyChain({&root, &math, &number, &text, &box});

    ui::AXTreeUpdate update;
    update.has_tree_data = true;
    update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
    update.tree_data.focused_tree_id = update.tree_data.tree_id;
    update.tree_data.parent_tree_id = ui::AXTreeIDUnknown();
    update.root_id = root.id;
    update.nodes = {root, math, number, text, box};

    std::unique_ptr<ui::BrowserAccessibilityManager> manager(
        BrowserAccessibilityManagerAndroid::Create(
            update, node_id_delegate_,
            test_browser_accessibility_delegate_.get()));

    BrowserAccessibilityAndroid* math_node =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(math.id));
    if (should_enable_supplemental_descriptions) {
      ASSERT_EQ(kMathAriaLabel, math_node->GetAndroidSupplementalDescription());
      EXPECT_EQ(u"1", math_node->GetAndroidContentDescription());
    } else {
      ASSERT_EQ(kMathAriaLabel, math_node->GetTextContentUTF16());
      // Should be empty because some screen readers ignore the text content if
      // a content description is provided.
      EXPECT_EQ(u"", math_node->GetAndroidContentDescription());
    }
  }
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_Suggestions) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101};
  last_node->role = ax::mojom::Role::kTextField;
  last_node->SetValue(u"Some very wrrrongly spelled words");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->child_ids = {201, 202, 203};
  last_node->role = ax::mojom::Role::kGenericContainer;

  last_node = &tree.nodes.emplace_back();
  last_node->id = 201;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 202;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("very wrrrongly spelled");
  last_node->AddIntListAttribute(
      ax::mojom::IntListAttribute::kMarkerTypes,
      {static_cast<int>(ax::mojom::MarkerType::kSuggestion)});
  last_node->AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerStarts,
                                 {5});
  last_node->AddIntListAttribute(ax::mojom::IntListAttribute::kMarkerEnds,
                                 {14});

  last_node = &tree.nodes.emplace_back();
  last_node->id = 203;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" words");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some very wrrrongly spelled words"));
  ASSERT_TRUE(style_data.suggestions);
  EXPECT_THAT(*style_data.suggestions,
              UnorderedElementsAre(Pair(u"", RangePairs{{10, 19}})));
}

// TODO: aluh - Enable once link nodes are merged into text content.
TEST_F(BrowserAccessibilityAndroidTest, DISABLED_TextStyling_Links) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("A ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->child_ids = {201};
  last_node->role = ax::mojom::Role::kLink;
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                                "https://www.example.com/");
  last_node->SetName("simple");
  last_node->SetNameFrom(ax::mojom::NameFrom::kContents);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 201;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("simple");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" link");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"A simple link"));
  ASSERT_TRUE(style_data.links);
  EXPECT_THAT(*style_data.links,
              UnorderedElementsAre(
                  Pair(u"https://www.example.com/", RangePairs{{2, 8}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_NestedStyle) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("bold");
  last_node->AddTextStyle(ax::mojom::TextStyle::kBold);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some bold text"));
  ASSERT_TRUE(style_data.text_styles);
  EXPECT_THAT(*style_data.text_styles,
              UnorderedElementsAre(
                  Pair(ax::mojom::TextStyle::kBold, RangePairs{{5, 9}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_MixedStyles) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103, 104, 105};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("bold ");
  last_node->AddTextStyle(ax::mojom::TextStyle::kBold);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("and");
  last_node->AddTextStyle(ax::mojom::TextStyle::kBold);
  last_node->AddTextStyle(ax::mojom::TextStyle::kItalic);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 104;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" italic");
  last_node->AddTextStyle(ax::mojom::TextStyle::kItalic);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 105;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some bold and italic text"));
  ASSERT_TRUE(style_data.text_styles);
  EXPECT_THAT(
      *style_data.text_styles,
      UnorderedElementsAre(
          Pair(ax::mojom::TextStyle::kBold, RangePairs{{5, 10}, {10, 13}}),
          Pair(ax::mojom::TextStyle::kItalic, RangePairs{{10, 13}, {13, 20}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_TextSizes) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103, 104, 105};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("big");
  last_node->AddFloatAttribute(ax::mojom::FloatAttribute::kFontSize, 24.0f);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" and");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 104;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" invisible");
  last_node->AddFloatAttribute(ax::mojom::FloatAttribute::kFontSize, 0.0f);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 105;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some big and invisible text"));
  ASSERT_TRUE(style_data.text_sizes);
  EXPECT_THAT(*style_data.text_sizes,
              UnorderedElementsAre(Pair(24.0f, RangePairs{{5, 8}}),
                                   Pair(0.0f, RangePairs{{12, 22}})));
}

// TODO: aluh - Enable once super/subscript nodes are merged into text content.
TEST_F(BrowserAccessibilityAndroidTest, DISABLED_TextStyling_TextPositions) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 104};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kSuperscript;
  last_node->SetTextPosition(ax::mojom::TextPosition::kSuperscript);
  last_node->child_ids = {103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("superscript");
  last_node->SetTextPosition(ax::mojom::TextPosition::kSuperscript);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 104;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some superscript text"));
  ASSERT_TRUE(style_data.text_positions);
  EXPECT_THAT(*style_data.text_positions,
              UnorderedElementsAre(Pair(ax::mojom::TextPosition::kSuperscript,
                                        RangePairs{{5, 16}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_ForegroundColors) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("red");
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kColor, 0xFFFF0000);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some red text"));
  ASSERT_TRUE(style_data.foreground_colors);
  EXPECT_THAT(
      *style_data.foreground_colors,
      UnorderedElementsAre(Pair(0x00000000, RangePairs{{0, 5}, {8, 13}}),
                           Pair(0xFFFF0000, RangePairs{{5, 8}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_BackgroundColors) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("highlighted");
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kBackgroundColor,
                             0xFF00FF00);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some highlighted text"));
  ASSERT_TRUE(style_data.background_colors);
  EXPECT_THAT(
      *style_data.background_colors,
      UnorderedElementsAre(Pair(0x00000000, RangePairs{{0, 5}, {16, 21}}),
                           Pair(0xFF00FF00, RangePairs{{5, 16}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_BlendedColors) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};
  last_node->role = ax::mojom::Role::kGenericContainer;
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kColor, 0xFFFF0000);
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kBackgroundColor,
                             0xFFFFFF00);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("blended color");
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kColor, 0x55007788);
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kBackgroundColor,
                             0x8800FFFF);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some blended color text"));
  ASSERT_TRUE(style_data.foreground_colors);
  EXPECT_THAT(
      *style_data.foreground_colors,
      UnorderedElementsAre(Pair(0xFFFF0000, RangePairs{{0, 5}, {18, 23}}),
                           Pair(0xFFAA282D, RangePairs{{5, 18}})));
  ASSERT_TRUE(style_data.background_colors);
  EXPECT_THAT(
      *style_data.background_colors,
      UnorderedElementsAre(Pair(0xFFFFFF00, RangePairs{{0, 5}, {18, 23}}),
                           Pair(0xFF77FF88, RangePairs{{5, 18}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_FontFamilies) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kFontFamily,
                                "serif");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("sans serif");
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kFontFamily,
                                "sans-serif");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some sans serif text"));
  ASSERT_TRUE(style_data.font_families);
  EXPECT_THAT(*style_data.font_families,
              UnorderedElementsAre(Pair("serif", RangePairs{{0, 5}, {15, 20}}),
                                   Pair("sans-serif", RangePairs{{5, 15}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_Locales) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "en-US");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("繁體中文");
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "zh-TW");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some 繁體中文 text"));
  ASSERT_TRUE(style_data.locales);
  EXPECT_THAT(*style_data.locales,
              UnorderedElementsAre(Pair("en-US", RangePairs{{0, 5}, {9, 14}}),
                                   Pair("zh-TW", RangePairs{{5, 9}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_ManyAttributes) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("fancy");
  last_node->AddTextStyle(ax::mojom::TextStyle::kBold);
  last_node->AddFloatAttribute(ax::mojom::FloatAttribute::kFontSize, 32.0f);
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kColor, 0xFFFF0000);
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kBackgroundColor,
                             0xFF0000FF);
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kFontFamily,
                                "serif");
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "ja-JP");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some fancy text"));
  ASSERT_TRUE(style_data.text_styles);
  EXPECT_THAT(*style_data.text_styles,
              UnorderedElementsAre(
                  Pair(ax::mojom::TextStyle::kBold, RangePairs{{5, 10}})));
  ASSERT_TRUE(style_data.text_sizes);
  EXPECT_THAT(*style_data.text_sizes,
              UnorderedElementsAre(Pair(32.0f, RangePairs{{5, 10}})));
  ASSERT_TRUE(style_data.foreground_colors);
  EXPECT_THAT(
      *style_data.foreground_colors,
      UnorderedElementsAre(Pair(0x00000000, RangePairs{{0, 5}, {10, 15}}),
                           Pair(0xFFFF0000, RangePairs{{5, 10}})));
  ASSERT_TRUE(style_data.background_colors);
  EXPECT_THAT(
      *style_data.background_colors,
      UnorderedElementsAre(Pair(0x00000000, RangePairs{{0, 5}, {10, 15}}),
                           Pair(0xFF0000FF, RangePairs{{5, 10}})));
  ASSERT_TRUE(style_data.font_families);
  EXPECT_THAT(*style_data.font_families,
              UnorderedElementsAre(Pair("serif", RangePairs{{5, 10}})));
  ASSERT_TRUE(style_data.locales);
  EXPECT_THAT(*style_data.locales,
              UnorderedElementsAre(Pair("ja-JP", RangePairs{{5, 10}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_IgnoreInvalidValues) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("normal");
  last_node->AddIntAttribute(ax::mojom::IntAttribute::kTextStyle, 0);
  last_node->AddFloatAttribute(ax::mojom::FloatAttribute::kFontSize, -1.0);
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kFontFamily, "");
  last_node->AddStringAttribute(ax::mojom::StringAttribute::kLanguage, "");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some normal text"));
  EXPECT_FALSE(style_data.text_styles);
  EXPECT_FALSE(style_data.text_sizes);
  EXPECT_FALSE(style_data.font_families);
  EXPECT_FALSE(style_data.locales);
}

TEST_F(BrowserAccessibilityAndroidTest, TextStyling_EmptyStyledText) {
  ui::AXTreeUpdate tree;
  tree.root_id = ROOT_ID;

  ui::AXNodeData* last_node = &tree.nodes.emplace_back();
  last_node->id = ROOT_ID;
  last_node->child_ids = {101, 102, 103};

  last_node = &tree.nodes.emplace_back();
  last_node->id = 101;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("Some ");

  last_node = &tree.nodes.emplace_back();
  last_node->id = 102;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName("");
  last_node->AddTextStyle(ax::mojom::TextStyle::kBold);

  last_node = &tree.nodes.emplace_back();
  last_node->id = 103;
  last_node->role = ax::mojom::Role::kStaticText;
  last_node->SetName(" text");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  AXStyleData style_data;
  BrowserAccessibilityAndroid* container =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(ROOT_ID));
  EXPECT_THAT(
      container->GetSubstringTextContentUTF16(std::nullopt, &style_data),
      Eq(u"Some  text"));
  ASSERT_TRUE(style_data.text_styles);
  EXPECT_THAT(*style_data.text_styles,
              UnorderedElementsAre(
                  Pair(ax::mojom::TextStyle::kBold, RangePairs{{5, 5}})));
}

TEST_F(BrowserAccessibilityAndroidTest, TestJavaNodeCache_AttributeChange) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(2);
  tree.nodes[0].id = 1;
  tree.nodes[0].role = ax::mojom::Role::kRootWebArea;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kButton;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  auto* root_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(1));
  auto* button_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
  int32_t root_unique_id = root_node->GetUniqueId();
  int32_t button_unique_id = button_node->GetUniqueId();
  const auto& actual = android_manager->nodes_already_cleared_for_test();
  EXPECT_EQ(2, actual.size());
  EXPECT_TRUE(actual.contains(root_unique_id));
  EXPECT_TRUE(actual.contains(button_unique_id));

  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].nodes.resize(1);
  updates_and_events.updates[0].nodes[0].id = 2;
  updates_and_events.updates[0].nodes[0].AddStringAttribute(
      ax::mojom::StringAttribute::kName, "hello");

  manager->OnAccessibilityEvents(updates_and_events);

  EXPECT_EQ(2, actual.size());
  EXPECT_TRUE(actual.contains(root_unique_id));
  EXPECT_TRUE(actual.contains(button_unique_id));
}

// TODO(crbug.com/541249028): Re-enable once flakiness is fixed.
TEST_F(BrowserAccessibilityAndroidTest, DISABLED_TestJavaNodeCache_NodeDeleted) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(2);
  tree.nodes[0].id = 1;
  tree.nodes[0].role = ax::mojom::Role::kRootWebArea;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kButton;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  const auto& actual = android_manager->nodes_already_cleared_for_test();
  EXPECT_EQ(2, actual.size());
  EXPECT_TRUE(actual.contains(1));
  EXPECT_TRUE(actual.contains(2));

  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].nodes.resize(1);
  updates_and_events.updates[0].nodes[0].id = 1;
  updates_and_events.updates[0].nodes[0].role = ax::mojom::Role::kRootWebArea;

  manager->OnAccessibilityEvents(updates_and_events);

  EXPECT_EQ(2, actual.size());
  EXPECT_TRUE(actual.contains(1));
  EXPECT_TRUE(actual.contains(2));
}

TEST_F(BrowserAccessibilityAndroidTest, DISABLED_TestJavaNodeCache_NodeUnignored) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test fails on automotive, see crbug.com/542087826.";
  }
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(3);
  tree.nodes[0].id = 1;
  tree.nodes[0].role = ax::mojom::Role::kRootWebArea;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kButton;
  tree.nodes[1].AddState(ax::mojom::State::kIgnored);
  tree.nodes[1].child_ids = {3};

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kStaticText;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* android_manager =
      ToBrowserAccessibilityManagerAndroid(manager.get());
  const auto& actual = android_manager->nodes_already_cleared_for_test();
  EXPECT_EQ(3, actual.size());
  EXPECT_TRUE(actual.contains(1));
  EXPECT_TRUE(actual.contains(2));
  EXPECT_TRUE(actual.contains(3));

  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].nodes.resize(1);
  updates_and_events.updates[0].nodes[0].id = 2;
  updates_and_events.updates[0].nodes[0].role = ax::mojom::Role::kButton;

  manager->OnAccessibilityEvents(updates_and_events);

  EXPECT_EQ(3, actual.size());
  // From an AXEventGenerator::Event::CHILDREN_CHANGED.
  EXPECT_TRUE(actual.contains(1));
  // From an AXTreeObserver::Change; the only actual tree update.
  EXPECT_TRUE(actual.contains(2));
  // From an AXEventGenerator::Event::PARENT_CHANGED.
  EXPECT_TRUE(actual.contains(3));
}

TEST_F(BrowserAccessibilityAndroidTest, ExplicitlyEmptyName) {
  // Create parent node with the empty name.
  ui::AXNodeData parent_data;
  parent_data.id = 1;
  parent_data.role = ax::mojom::Role::kGenericContainer;
  parent_data.SetNameExplicitlyEmpty();
  parent_data.child_ids = {2};

  // Create a child node with text that should be ignored.
  ui::AXNodeData child_data;
  child_data.id = 2;
  child_data.role = ax::mojom::Role::kStaticText;
  child_data.SetName("This text should be hidden");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(parent_data, child_data),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* parent_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(1));
  ASSERT_NE(nullptr, parent_node);

  EXPECT_EQ(u"", parent_node->GetAndroidContentDescription());
}

TEST_F(BrowserAccessibilityAndroidTest,
       RelatedElementMapsToSupplementalWhenLabeledByDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAccessibilityPopulateSupplementalDescriptionApi},
      /*disabled_features=*/{features::kAccessibilityLabeledBy});

  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(2);

  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kButton;
  tree.nodes[1].SetName("Label Text");
  tree.nodes[1].SetNameFrom(ax::mojom::NameFrom::kRelatedElement);
  tree.nodes[1].AddIntListAttribute(ax::mojom::IntListAttribute::kLabelledbyIds,
                                    {99});

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  EXPECT_EQ(u"Label Text", node->GetAndroidSupplementalDescription());
  EXPECT_TRUE(node->GetTextContentUTF16().empty());
}

TEST_F(BrowserAccessibilityAndroidTest,
       RelatedElementMapsToTextWhenSamsungTalkBackEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAccessibilityPopulateSupplementalDescriptionApi},
      /*disabled_features=*/{features::kAccessibilityLabeledBy});

  ui::ScopedSamsungTalkBackForTesting scoped_samsung_talkback(true);

  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(2);

  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kButton;
  tree.nodes[1].SetName("Label Text");
  tree.nodes[1].SetNameFrom(ax::mojom::NameFrom::kRelatedElement);
  tree.nodes[1].AddIntListAttribute(ax::mojom::IntListAttribute::kLabelledbyIds,
                                    {99});

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  EXPECT_EQ(u"", node->GetAndroidSupplementalDescription());
  EXPECT_EQ(u"Label Text", node->GetTextContentUTF16());
}

TEST_F(BrowserAccessibilityAndroidTest,
       AttributeNameMapsToTextWhenSamsungTalkBackEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityPopulateSupplementalDescriptionApi);

  ui::ScopedSamsungTalkBackForTesting scoped_samsung_talkback(true);

  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(2);

  tree.nodes[0].id = 1;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kGenericContainer;
  tree.nodes[1].SetName("Attribute Name");
  tree.nodes[1].SetNameFrom(ax::mojom::NameFrom::kAttribute);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetBrowserAccessibilityRoot()->PlatformGetChild(0));

  EXPECT_EQ(u"", node->GetAndroidSupplementalDescription());
  EXPECT_EQ(u"Attribute Name", node->GetTextContentUTF16());
}

TEST_F(BrowserAccessibilityAndroidTest, CaptionMapsToLabeledBy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kAccessibilityLabeledBy);

  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(3);

  tree.nodes[0].id = 1;
  tree.nodes[0].role = ax::mojom::Role::kRootWebArea;
  tree.nodes[0].child_ids = {2};

  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kTable;
  tree.nodes[1].child_ids = {3};
  tree.nodes[1].SetName("My Caption");
  tree.nodes[1].SetNameFrom(ax::mojom::NameFrom::kCaption);

  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kCaption;
  tree.nodes[2].SetName("My Caption");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* table_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
  BrowserAccessibilityAndroid* caption_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(3));
  ASSERT_NE(nullptr, table_node);
  ASSERT_NE(nullptr, caption_node);

  std::vector<int> labeled_by_ids = table_node->GetLabelledByAndroidIds();
  ASSERT_EQ(1u, labeled_by_ids.size());
  EXPECT_EQ(caption_node->GetUniqueId(), labeled_by_ids[0]);
}

TEST_F(BrowserAccessibilityAndroidTest, TestGetLineBoundariesWithLineIds) {
  ui::AXNodeData text1;
  text1.id = 11;
  text1.role = ax::mojom::Role::kStaticText;
  text1.child_ids = {111, 112, 113};

  ui::AXNodeData box1;
  box1.id = 111;
  box1.role = ax::mojom::Role::kInlineTextBox;
  box1.SetName("One ");
  box1.AddIntAttribute(ax::mojom::IntAttribute::kNextOnLineId, 112);

  ui::AXNodeData box2;
  box2.id = 112;
  box2.role = ax::mojom::Role::kInlineTextBox;
  box2.SetName("Two");
  box2.AddIntAttribute(ax::mojom::IntAttribute::kPreviousOnLineId, 111);
  // box2 has NO kNextOnLineId, so end of line

  ui::AXNodeData box3;
  box3.id = 113;
  box3.role = ax::mojom::Role::kInlineTextBox;
  box3.SetName("Three");
  // box3 has NO kPreviousOnLineId, so start of new line

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {text1.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, text1, box1, box2, box3),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* text_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(11));

  std::vector<int32_t> starts;
  std::vector<int32_t> ends;
  text_node->GetLineBoundaries(&starts, &ends, 0);

  EXPECT_THAT(starts, ::testing::ElementsAre(0, 7));
  EXPECT_THAT(ends, ::testing::ElementsAre(7, 12));
}

TEST_F(BrowserAccessibilityAndroidTest, TestGetLineBoundariesMissingLineIds) {
  ui::AXNodeData text1;
  text1.id = 11;
  text1.role = ax::mojom::Role::kStaticText;
  text1.child_ids = {111, 112, 113};

  ui::AXNodeData box1;
  box1.id = 111;
  box1.role = ax::mojom::Role::kInlineTextBox;
  box1.SetName("One ");

  ui::AXNodeData box2;
  box2.id = 112;
  box2.role = ax::mojom::Role::kInlineTextBox;
  box2.SetName("Two");

  ui::AXNodeData box3;
  box3.id = 113;
  box3.role = ax::mojom::Role::kInlineTextBox;
  box3.SetName("Three");

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {text1.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, text1, box1, box2, box3),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* text_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(11));

  std::vector<int32_t> starts;
  std::vector<int32_t> ends;
  text_node->GetLineBoundaries(&starts, &ends, 0);

  // When attributes are missing, it will treat each inline text box as on a
  // separate line.
  EXPECT_THAT(starts, ::testing::ElementsAre(0, 4, 7));
  EXPECT_THAT(ends, ::testing::ElementsAre(4, 7, 12));
}

TEST_F(BrowserAccessibilityAndroidTest, GetWordBoundaries) {
  // rootWebArea
  // ++paragraph
  // ++++staticText 'One two '
  // ++++++inlineTextBox 'One two '
  // ++++staticText 'three'
  // ++++++inlineTextBox 'three'
  TestAXNodeDataBuilder node_builder;
  ui::AXNodeData root = node_builder.Build(ax::mojom::Role::kRootWebArea);
  ui::AXNodeData paragraph = node_builder.Build(ax::mojom::Role::kParagraph);
  ui::AXNodeData text1 = node_builder.BuildStaticText("One two ");
  ui::AXNodeData box1 = node_builder.BuildInlineTextBox("One two ");
  box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts, {0, 4});
  box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds, {3, 7});
  ui::AXNodeData text2 = node_builder.BuildStaticText("three");
  ui::AXNodeData box2 = node_builder.BuildInlineTextBox("three");
  box2.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts, {0});
  box2.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds, {5});
  SetChildDependencyChain({&root, &paragraph, &text1, &box1});
  SetChildDependencyChain({&paragraph, &text2, &box2});

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, paragraph, text1, box1, text2, box2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* paragraph_node =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetFromID(paragraph.id));
  ASSERT_EQ(u"One two three", paragraph_node->GetTextContentUTF16());

  {
    std::vector<int32_t> starts;
    std::vector<int32_t> ends;
    paragraph_node->GetWordBoundaries(&starts, &ends, 0);
    EXPECT_THAT(starts, ::testing::ElementsAre(0, 4, 8));
    EXPECT_THAT(ends, ::testing::ElementsAre(3, 7, 13));
  }

  {
    // Check that `offset` parameter is respected.
    std::vector<int32_t> starts;
    std::vector<int32_t> ends;
    paragraph_node->GetWordBoundaries(&starts, &ends, 10);
    EXPECT_THAT(starts, ::testing::ElementsAre(10, 14, 18));
    EXPECT_THAT(ends, ::testing::ElementsAre(13, 17, 23));
  }
}

// Test that the word boundaries of an image's text are offset by the length of
// the text which precedes the image when the parent's text is computed from its
// children.
TEST_F(BrowserAccessibilityAndroidTest,
       GetWordBoundariesImageAfterTextInFocusableContainer) {
  // rootWebArea
  // ++button focusable
  // ++++staticText 'Forecast '
  // ++++++inlineTextBox 'Forecast '
  // ++++image 'chance of meatballs'

  TestAXNodeDataBuilder node_builder;
  ui::AXNodeData root = node_builder.Build(ax::mojom::Role::kRootWebArea);
  ui::AXNodeData button = node_builder.Build(ax::mojom::Role::kButton);
  button.AddState(ax::mojom::State::kFocusable);
  ui::AXNodeData text = node_builder.BuildStaticText("Forecast ");
  ui::AXNodeData box = node_builder.BuildInlineTextBox("Forecast ");
  box.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts, {0});
  box.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds, {8});
  ui::AXNodeData image = node_builder.Build(ax::mojom::Role::kImage);
  // An image's name from the title attribute maps to the Android text
  // property. (An image's alt text maps to the content description.)
  image.SetNameFrom(ax::mojom::NameFrom::kTitle);
  image.SetName("chance of meatballs");
  SetChildDependencyChain({&root, &button, &text, &box});
  SetChildDependencyChain({&button, &image});

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, button, text, box, image),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* button_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(button.id));
  ASSERT_EQ(u"Forecast chance of meatballs",
            button_node->GetTextContentUTF16());

  std::vector<int32_t> starts;
  std::vector<int32_t> ends;
  button_node->GetWordBoundaries(&starts, &ends, 10);

  EXPECT_THAT(starts, ::testing::ElementsAre(10, 19, 26, 29));
  EXPECT_THAT(ends, ::testing::ElementsAre(18, 25, 28, 38));
}

// Test the word boundaries of a focusable container whose text content is
// computed from some - but not all - of its children.
TEST_F(BrowserAccessibilityAndroidTest,
       GetWordBoundariesChildTextNotPartOfParentTextContent) {
  // rootWebArea
  // ++genericContainer focusable
  // ++++staticText 'Forecast '
  // ++++++inlineTextBox 'Forecast '
  // ++++svgRoot
  // ++++++genericContainer
  // ++++++++staticText 'sunny'
  // ++++++++++inlineTextBox 'sunny'
  TestAXNodeDataBuilder node_builder;
  ui::AXNodeData root = node_builder.Build(ax::mojom::Role::kRootWebArea);
  ui::AXNodeData container =
      node_builder.Build(ax::mojom::Role::kGenericContainer);
  container.AddState(ax::mojom::State::kFocusable);

  ui::AXNodeData text1 = node_builder.BuildStaticText("Forecast ");
  ui::AXNodeData box1 = node_builder.BuildInlineTextBox("Forecast ");
  box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts, {0});
  box1.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds, {8});

  ui::AXNodeData svg = node_builder.Build(ax::mojom::Role::kSvgRoot);
  ui::AXNodeData svg_text_container =
      node_builder.Build(ax::mojom::Role::kGenericContainer);
  ui::AXNodeData svg_text = node_builder.BuildStaticText("animation");
  ui::AXNodeData svg_box = node_builder.BuildInlineTextBox("animation");
  svg_box.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts, {0});
  svg_box.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds, {9});

  SetChildDependencyChain({&root, &container, &text1, &box1});
  SetChildDependencyChain(
      {&container, &svg, &svg_text_container, &svg_text, &svg_box});

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container, text1, box1, svg,
                                     svg_text_container, svg_text, svg_box),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* container_node =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetFromID(container.id));
  ASSERT_EQ(u"Forecast ", container_node->GetTextContentUTF16());

  std::vector<int32_t> starts;
  std::vector<int32_t> ends;
  container_node->GetWordBoundaries(&starts, &ends, 10);
  EXPECT_THAT(starts, ::testing::ElementsAre(10));
  EXPECT_THAT(ends, ::testing::ElementsAre(18));
}

TEST_F(BrowserAccessibilityAndroidTest,
       IsFocusableContainerWithCollectionChildren) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Item");

  ui::AXNodeData list_item;
  list_item.id = 11;
  list_item.role = ax::mojom::Role::kListItem;
  list_item.child_ids = {text1.id};

  ui::AXNodeData list;
  list.id = 2;
  list.role = ax::mojom::Role::kList;
  list.child_ids = {list_item.id};

  ui::AXNodeData container;
  container.id = 1;
  container.role = ax::mojom::Role::kGenericContainer;
  container.AddState(ax::mojom::State::kFocusable);
  container.child_ids = {list.id};

  ui::AXNodeData root;
  root.id = 100;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container, list, list_item, text1),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* container_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(1));

  EXPECT_FALSE(container_node->IsFocusable());
}

TEST_F(BrowserAccessibilityAndroidTest, SnapshotIdsDoNotCollideWithLiveTree) {
  UniqueAXNodeIdDelegate live_node_id_delegate;
  ui::AXNodeData live_root;
  live_root.id = 1;
  live_root.role = ax::mojom::Role::kRootWebArea;

  std::unique_ptr<ui::BrowserAccessibilityManager> live_manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(live_root), live_node_id_delegate,
          test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* live_node =
      static_cast<BrowserAccessibilityAndroid*>(
          live_manager->GetBrowserAccessibilityRoot());
  int32_t live_unique_id = live_node->GetUniqueId();

  // Now create snapshot tree using `MockWebContentsAccessibilityHelper` as
  // delegate.
  ui::AXNodeData snapshot_root;
  snapshot_root.id = 1;  // Same Blink ID
  snapshot_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(snapshot_root);
  TestStaticTreeDelegate static_delegate(update);
  MockWebContentsAccessibilityHelper& snapshot_wcax = static_delegate.wcax();

  int32_t snapshot_unique_id = snapshot_wcax.GetRootId();

  // If the fix is active, snapshot_unique_id should be different from
  // live_unique_id.
  EXPECT_NE(live_unique_id, snapshot_unique_id);

  // Also test that lookup works for both, and they don't interfere.
  EXPECT_EQ(live_node,
            BrowserAccessibilityAndroid::GetFromUniqueId(live_unique_id));

  BrowserAccessibilityAndroid* snapshot_node =
      BrowserAccessibilityAndroid::GetFromUniqueId(snapshot_unique_id);
  EXPECT_NE(nullptr, snapshot_node);

  EXPECT_EQ(snapshot_node,
            snapshot_wcax.GetAXFromUniqueIDForTesting(snapshot_unique_id));
  EXPECT_EQ(nullptr, snapshot_wcax.GetAXFromUniqueIDForTesting(live_unique_id));
}

TEST_F(BrowserAccessibilityAndroidTest, TwoSnapshotsDoNotCollide) {
  ui::AXNodeData root1;
  root1.id = 1;
  root1.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate update1 = MakeAXTreeUpdateForTesting(root1);
  TestStaticTreeDelegate delegate1(update1);
  MockWebContentsAccessibilityHelper& wcax1 = delegate1.wcax();
  int32_t unique_id1 = wcax1.GetRootId();

  ui::AXNodeData root2;
  root2.id = 1;  // Same Blink ID
  root2.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate update2 = MakeAXTreeUpdateForTesting(root2);
  TestStaticTreeDelegate delegate2(update2);
  MockWebContentsAccessibilityHelper& wcax2 = delegate2.wcax();
  int32_t unique_id2 = wcax2.GetRootId();

  // They should have different unique IDs.
  EXPECT_NE(unique_id1, unique_id2);

  // Each should only find its own node.
  BrowserAccessibilityAndroid* node1 =
      BrowserAccessibilityAndroid::GetFromUniqueId(unique_id1);
  BrowserAccessibilityAndroid* node2 =
      BrowserAccessibilityAndroid::GetFromUniqueId(unique_id2);
  ASSERT_NE(nullptr, node1);
  ASSERT_NE(nullptr, node2);

  EXPECT_EQ(node1, wcax1.GetAXFromUniqueIDForTesting(unique_id1));
  EXPECT_EQ(nullptr, wcax1.GetAXFromUniqueIDForTesting(unique_id2));

  EXPECT_EQ(node2, wcax2.GetAXFromUniqueIDForTesting(unique_id2));
  EXPECT_EQ(nullptr, wcax2.GetAXFromUniqueIDForTesting(unique_id1));
}

TEST_F(BrowserAccessibilityAndroidTest, StaticTreeIdsDoNotCollideWithLiveTree) {
  UniqueAXNodeIdDelegate live_node_id_delegate;
  ui::AXNodeData live_root;
  live_root.id = 1;
  live_root.role = ax::mojom::Role::kRootWebArea;

  std::unique_ptr<ui::BrowserAccessibilityManager> live_manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(live_root), live_node_id_delegate,
          test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* live_node =
      static_cast<BrowserAccessibilityAndroid*>(
          live_manager->GetBrowserAccessibilityRoot());
  int32_t live_unique_id = live_node->GetUniqueId();

  ui::AXNodeData static_root;
  static_root.id = 1;  // Same Blink ID as `live_root`.
  static_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(static_root);
  WebContentsAccessibilityStaticTree static_tree(&update);

  int32_t static_unique_id = static_tree.helper().GetRootId();
  EXPECT_NE(live_unique_id, static_unique_id);
  EXPECT_EQ(live_node,
            BrowserAccessibilityAndroid::GetFromUniqueId(live_unique_id));

  BrowserAccessibilityAndroid* static_node =
      BrowserAccessibilityAndroid::GetFromUniqueId(static_unique_id);
  EXPECT_NE(nullptr, static_node);
  EXPECT_NE(live_node, static_node);
}

// Test that BrowserAccessibilityAndroid::IsLeaf() returns true for a
// non-atomic-text-field without children.
TEST_F(BrowserAccessibilityAndroidTest,
       TestIsLeafContentEditableWithoutChildren) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityExposeNonAtomicTextFieldChildren);

  int kNonAtomicTextFieldId = 11;

  ui::AXNodeData non_atomic_text_field;
  non_atomic_text_field.id = kNonAtomicTextFieldId;
  non_atomic_text_field.role = ax::mojom::Role::kGenericContainer;
  non_atomic_text_field.AddBoolAttribute(
      ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot, true);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {kNonAtomicTextFieldId};

  // With 0 children, IsLeaf() must return true.
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, non_atomic_text_field),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* node = manager->GetFromID(kNonAtomicTextFieldId);
  EXPECT_TRUE(node->GetData().IsNonAtomicTextField());
  EXPECT_TRUE(node->IsLeaf());
}

void RunIsLeafContentEditableWithChildrenTest(
    BrowserAccessibilityAndroidTest* test,
    bool should_enable_expose_non_atomic_children_feature) {
  base::test::ScopedFeatureList scoped_feature_list;
  if (should_enable_expose_non_atomic_children_feature) {
    scoped_feature_list.InitAndEnableFeature(
        features::kAccessibilityExposeNonAtomicTextFieldChildren);
  } else {
    scoped_feature_list.InitAndDisableFeature(
        features::kAccessibilityExposeNonAtomicTextFieldChildren);
  }

  int kNonAtomicTextFieldId = 11;

  ui::AXNodeData text;
  text.id = 111;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Hello");

  ui::AXNodeData non_atomic_text_field;
  non_atomic_text_field.id = kNonAtomicTextFieldId;
  non_atomic_text_field.role = ax::mojom::Role::kGenericContainer;
  non_atomic_text_field.AddBoolAttribute(
      ax::mojom::BoolAttribute::kNonAtomicTextFieldRoot, true);
  non_atomic_text_field.child_ids = {text.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {kNonAtomicTextFieldId};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager =
      test->CreateManager(
          ui::MakeAXTreeUpdateForTesting(root, non_atomic_text_field, text));

  ui::BrowserAccessibility* node = manager->GetFromID(kNonAtomicTextFieldId);
  EXPECT_TRUE(node->GetData().IsNonAtomicTextField());
  EXPECT_EQ(!should_enable_expose_non_atomic_children_feature, node->IsLeaf());
}

TEST_F(
    BrowserAccessibilityAndroidTest,
    TestIsLeafContentEditableWithChildren_ExposeNonAtomicChildrenFeatureDisabled) {
  RunIsLeafContentEditableWithChildrenTest(
      this, /*should_enable_expose_non_atomic_children_feature=*/false);
}

TEST_F(
    BrowserAccessibilityAndroidTest,
    TestIsLeafContentEditableWithChildren_ExposeNonAtomicChildrenFeatureEnabled) {
  RunIsLeafContentEditableWithChildrenTest(
      this, /*should_enable_expose_non_atomic_children_feature=*/true);
}

// Check that BrowserAccessibilityAndroid::IsLeaf() can be called on an ignored
// node with ignored children.
TEST_F(BrowserAccessibilityAndroidTest, TestIsLeafIgnoredWithChildren) {
  int kParentId = 11;

  ui::AXNodeData child1;
  child1.id = 12;
  child1.role = ax::mojom::Role::kRowGroup;

  ui::AXNodeData child2;
  child2.id = 13;
  child2.role = ax::mojom::Role::kRowGroup;

  ui::AXNodeData parent;
  parent.id = kParentId;
  parent.role = ax::mojom::Role::kRowGroup;
  parent.child_ids = {12, 13};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {kParentId};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, parent, child1, child2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* node = manager->GetFromID(kParentId);
  EXPECT_FALSE(node->IsLeaf());
  EXPECT_TRUE(manager->GetFromID(child1.id)->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest, TestIsNodeLikelyKnownFilter) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAccessibilityRequestScopedContentChangedEvents,
      {{"prevent_window_content_changes_for_nodes_not_likely_in_android",
        "true"}});

  int kKnownNodeId = 11;
  ui::AXNodeData known_node;
  known_node.id = kKnownNodeId;
  known_node.role = ax::mojom::Role::kGenericContainer;

  int kUnknownNodeId = 12;
  ui::AXNodeData unknown_node;
  unknown_node.id = kUnknownNodeId;
  unknown_node.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {kKnownNodeId, kUnknownNodeId};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, known_node, unknown_node),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityManagerAndroid* manager_android =
      ToBrowserAccessibilityManagerAndroid(manager.get());

  ui::BrowserAccessibility* b_known_node = manager->GetFromID(kKnownNodeId);
  ui::BrowserAccessibility* b_unknown_node = manager->GetFromID(kUnknownNodeId);

  // Get the unique IDs used by WebContentsAccessibility.
  int32_t known_unique_id =
      static_cast<BrowserAccessibilityAndroid*>(b_known_node)->GetUniqueId();
  int32_t unknown_unique_id =
      static_cast<BrowserAccessibilityAndroid*>(b_unknown_node)->GetUniqueId();

  // Set up expectations for IsNodeLikelyKnownByAndroidFrameworkForExperiment.
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              IsNodeLikelyKnownByAndroidFrameworkForExperiment(known_unique_id))
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(
      mock_web_contents_accessibility_helper_,
      IsNodeLikelyKnownByAndroidFrameworkForExperiment(unknown_unique_id))
      .WillRepeatedly(testing::Return(false));

  // The known node should trigger a single call to HandleWindowContentChange.
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleWindowContentChange(known_unique_id, testing::_))
      .Times(1);

  // The unknown node should NOT trigger a call to HandleWindowContentChange.
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleWindowContentChange(unknown_unique_id, testing::_))
      .Times(0);

  // Test name changed event on known node
  manager_android->FireGeneratedEvent(ui::AXEventGenerator::Event::NAME_CHANGED,
                                      b_known_node->node());

  // Test name changed event on unknown node
  manager_android->FireGeneratedEvent(ui::AXEventGenerator::Event::NAME_CHANGED,
                                      b_unknown_node->node());
}

TEST_F(BrowserAccessibilityAndroidTest, TestBusyAndDuplicateEventsNotFired) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  // Busy flag events, and events always generated together with another
  // event on the same node.
  for (ui::AXEventGenerator::Event event :
       {ui::AXEventGenerator::Event::ATK_TEXT_OBJECT_ATTRIBUTE_CHANGED,
        ui::AXEventGenerator::Event::WIN_IACCESSIBLE_STATE_CHANGED,
        ui::AXEventGenerator::Event::BUSY_CHANGED,
        ui::AXEventGenerator::Event::LAYOUT_INVALIDATED}) {
    EXPECT_FALSE(manager->ShouldFireGeneratedEvent(event));
  }
  EXPECT_TRUE(manager->ShouldFireGeneratedEvent(
      ui::AXEventGenerator::Event::CHILDREN_CHANGED));
}

TEST_F(BrowserAccessibilityAndroidTest, TestSwitchStateDescription) {
  ui::AXNodeData switch_a;
  switch_a.id = 2;
  switch_a.role = ax::mojom::Role::kSwitch;
  switch_a.SetCheckedState(ax::mojom::CheckedState::kFalse);

  ui::AXNodeData switch_b;
  switch_b.id = 3;
  switch_b.role = ax::mojom::Role::kSwitch;
  switch_b.SetCheckedState(ax::mojom::CheckedState::kTrue);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {switch_a.id, switch_b.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, switch_a, switch_b),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  // Ensure that switches without explicit name, text, or contentDescriptions
  // still get their on/off states appended to stateDescription.
  // TODO(crbug.com/536089300): Consider removing on/off state from
  // stateDescription once Android has announcement parity for all web switches.
  auto* node_a = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(switch_a.id));
  ASSERT_NE(nullptr, node_a);
  EXPECT_EQ(u"Off", node_a->GetAndroidStateDescription());

  auto* node_b = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(switch_b.id));
  ASSERT_NE(nullptr, node_b);
  EXPECT_EQ(u"On", node_b->GetAndroidStateDescription());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestIsLeafFocusableWithNameFromAttributeAndTextChildren) {
  // Test case 1: Focusable container with aria-label (`NameFrom::kAttribute`)
  // and static text child. It should be a leaf node (dropping static text
  // child).
  ui::AXNodeData text1;
  text1.id = 11;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Default Text");

  ui::AXNodeData container1;
  container1.id = 2;
  container1.role = ax::mojom::Role::kGenericContainer;
  container1.AddState(ax::mojom::State::kFocusable);
  container1.SetName("Custom Graph Label");
  container1.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container1.child_ids = {text1.id};

  // Test case 2: Focusable container with aria-label (`NameFrom::kAttribute`)
  // and non-text child (e.g. button). It should NOT be a leaf node.
  ui::AXNodeData button;
  button.id = 12;
  button.role = ax::mojom::Role::kButton;
  button.SetName("Child Button");

  ui::AXNodeData container2;
  container2.id = 3;
  container2.role = ax::mojom::Role::kGenericContainer;
  container2.AddState(ax::mojom::State::kFocusable);
  container2.SetName("Container with Button");
  container2.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container2.child_ids = {button.id};

  // Test case 3: Focusable container without aria-label and only static text
  // child. It should also be a leaf node.
  ui::AXNodeData text3;
  text3.id = 13;
  text3.role = ax::mojom::Role::kStaticText;
  text3.SetName("Only Tabindex Text");

  ui::AXNodeData container3;
  container3.id = 4;
  container3.role = ax::mojom::Role::kGenericContainer;
  container3.AddState(ax::mojom::State::kFocusable);
  container3.child_ids = {text3.id};

  // Test case 4: Focusable list item with aria-label (`NameFrom::kAttribute`)
  // and list marker child. It should NOT be a leaf node (list marker child is
  // not dropped).
  ui::AXNodeData marker4;
  marker4.id = 14;
  marker4.role = ax::mojom::Role::kListMarker;
  marker4.SetName("1. ");

  ui::AXNodeData text4;
  text4.id = 15;
  text4.role = ax::mojom::Role::kStaticText;
  text4.SetName("List item text");

  ui::AXNodeData container4;
  container4.id = 5;
  container4.role = ax::mojom::Role::kListItem;
  container4.AddState(ax::mojom::State::kFocusable);
  container4.SetName("Custom Item Label");
  container4.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container4.child_ids = {marker4.id, text4.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container1.id, container2.id, container3.id,
                    container4.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container1, text1, container2,
                                     button, container3, text3, container4,
                                     marker4, text4),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* node1 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container1.id));
  ASSERT_NE(nullptr, node1);
  EXPECT_TRUE(node1->IsLeaf());
  EXPECT_EQ(0U, node1->PlatformChildCount());

  auto* node2 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container2.id));
  ASSERT_NE(nullptr, node2);
  EXPECT_FALSE(node2->IsLeaf());
  EXPECT_EQ(1U, node2->PlatformChildCount());

  auto* node3 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container3.id));
  ASSERT_NE(nullptr, node3);
  EXPECT_TRUE(node3->IsLeaf());
  EXPECT_EQ(0U, node3->PlatformChildCount());

  auto* node4 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container4.id));
  ASSERT_NE(nullptr, node4);
  EXPECT_FALSE(node4->IsLeaf());
  EXPECT_EQ(2U, node4->PlatformChildCount());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestIsLeafFocusableWithNameFromAttributeAndGenericDescendants) {
  // Case 1: Focusable container with aria-label (`NameFrom::kAttribute`) and
  // nested generic containers wrapping static text. Should be a leaf.
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Find your account");

  ui::AXNodeData inner_span1;
  inner_span1.id = 11;
  inner_span1.role = ax::mojom::Role::kGenericContainer;
  inner_span1.child_ids = {text1.id};

  ui::AXNodeData outer_div1;
  outer_div1.id = 10;
  outer_div1.role = ax::mojom::Role::kGenericContainer;
  outer_div1.child_ids = {inner_span1.id};

  ui::AXNodeData container1;
  container1.id = 2;
  container1.role = ax::mojom::Role::kGenericContainer;
  container1.AddState(ax::mojom::State::kFocusable);
  container1.SetName("Find your account");
  container1.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container1.child_ids = {outer_div1.id};

  // Case 2: Focusable container with aria-label wrapping a generic container
  // that contains an interactive control (button). Should NOT be a leaf.
  ui::AXNodeData button2;
  button2.id = 21;
  button2.role = ax::mojom::Role::kButton;
  button2.SetName("Click");

  ui::AXNodeData div2;
  div2.id = 20;
  div2.role = ax::mojom::Role::kGenericContainer;
  div2.child_ids = {button2.id};

  ui::AXNodeData container2;
  container2.id = 3;
  container2.role = ax::mojom::Role::kGenericContainer;
  container2.AddState(ax::mojom::State::kFocusable);
  container2.SetName("Container with Button");
  container2.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container2.child_ids = {div2.id};

  // Case 3: Focusable container with aria-label wrapping a generic container
  // that contains a link. Should NOT be a leaf.
  ui::AXNodeData link3;
  link3.id = 31;
  link3.role = ax::mojom::Role::kLink;
  link3.SetName("Link");

  ui::AXNodeData div3;
  div3.id = 30;
  div3.role = ax::mojom::Role::kGenericContainer;
  div3.child_ids = {link3.id};

  ui::AXNodeData container3;
  container3.id = 4;
  container3.role = ax::mojom::Role::kGenericContainer;
  container3.AddState(ax::mojom::State::kFocusable);
  container3.SetName("Container with Link");
  container3.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container3.child_ids = {div3.id};

  // Case 4: Focusable container with aria-label wrapping a generic container
  // that contains a heading. Should NOT be a leaf.
  ui::AXNodeData heading4;
  heading4.id = 41;
  heading4.role = ax::mojom::Role::kHeading;
  heading4.SetName("Heading");

  ui::AXNodeData div4;
  div4.id = 40;
  div4.role = ax::mojom::Role::kGenericContainer;
  div4.child_ids = {heading4.id};

  ui::AXNodeData container4;
  container4.id = 5;
  container4.role = ax::mojom::Role::kGenericContainer;
  container4.AddState(ax::mojom::State::kFocusable);
  container4.SetName("Container with Heading");
  container4.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container4.child_ids = {div4.id};

  // Case 5: Focusable container with aria-label wrapping a generic container
  // that contains a table. Should NOT be a leaf.
  ui::AXNodeData table5;
  table5.id = 51;
  table5.role = ax::mojom::Role::kTable;

  ui::AXNodeData div5;
  div5.id = 50;
  div5.role = ax::mojom::Role::kGenericContainer;
  div5.child_ids = {table5.id};

  ui::AXNodeData container5;
  container5.id = 6;
  container5.role = ax::mojom::Role::kGenericContainer;
  container5.AddState(ax::mojom::State::kFocusable);
  container5.SetName("Container with Table");
  container5.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container5.child_ids = {div5.id};

  // Case 6: Focusable container with aria-label wrapping a generic container
  // that contains a focusable element. Should NOT be a leaf.
  ui::AXNodeData focusable_span6;
  focusable_span6.id = 61;
  focusable_span6.role = ax::mojom::Role::kGenericContainer;
  focusable_span6.AddState(ax::mojom::State::kFocusable);

  ui::AXNodeData div6;
  div6.id = 60;
  div6.role = ax::mojom::Role::kGenericContainer;
  div6.child_ids = {focusable_span6.id};

  ui::AXNodeData container6;
  container6.id = 7;
  container6.role = ax::mojom::Role::kGenericContainer;
  container6.AddState(ax::mojom::State::kFocusable);
  container6.SetName("Container with Focusable Child");
  container6.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container6.child_ids = {div6.id};

  // Case 7: Focusable container with aria-label wrapping a generic container
  // that contains an image. Should NOT be a leaf.
  ui::AXNodeData image7;
  image7.id = 71;
  image7.role = ax::mojom::Role::kImage;

  ui::AXNodeData div7;
  div7.id = 70;
  div7.role = ax::mojom::Role::kGenericContainer;
  div7.child_ids = {image7.id};

  ui::AXNodeData container7;
  container7.id = 8;
  container7.role = ax::mojom::Role::kGenericContainer;
  container7.AddState(ax::mojom::State::kFocusable);
  container7.SetName("Container with Image");
  container7.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container7.child_ids = {div7.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container1.id, container2.id, container3.id, container4.id,
                    container5.id, container6.id, container7.id};

  ui::AXTreeUpdate update;
  update.has_tree_data = true;
  update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
  update.tree_data.focused_tree_id = update.tree_data.tree_id;
  update.tree_data.parent_tree_id = ui::AXTreeIDUnknown();
  update.root_id = root.id;
  update.nodes = {
      root, container1,      outer_div1, inner_span1, text1,  container2,
      div2, button2,         container3, div3,        link3,  container4,
      div4, heading4,        container5, div5,        table5, container6,
      div6, focusable_span6, container7, div7,        image7};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  auto* node1 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container1.id));
  ASSERT_NE(nullptr, node1);
  EXPECT_TRUE(node1->HasOnlyTextAndGenericDescendants());
  EXPECT_TRUE(node1->IsLeaf());
  EXPECT_EQ(0U, node1->PlatformChildCount());

  auto* node2 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container2.id));
  ASSERT_NE(nullptr, node2);
  EXPECT_FALSE(node2->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node2->IsLeaf());
  EXPECT_EQ(1U, node2->PlatformChildCount());

  auto* node3 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container3.id));
  ASSERT_NE(nullptr, node3);
  EXPECT_FALSE(node3->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node3->IsLeaf());
  EXPECT_EQ(1U, node3->PlatformChildCount());

  auto* node4 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container4.id));
  ASSERT_NE(nullptr, node4);
  EXPECT_FALSE(node4->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node4->IsLeaf());
  EXPECT_EQ(1U, node4->PlatformChildCount());

  auto* node5 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container5.id));
  ASSERT_NE(nullptr, node5);
  EXPECT_FALSE(node5->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node5->IsLeaf());
  EXPECT_EQ(1U, node5->PlatformChildCount());

  auto* node6 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container6.id));
  ASSERT_NE(nullptr, node6);
  EXPECT_FALSE(node6->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node6->IsLeaf());
  EXPECT_EQ(1U, node6->PlatformChildCount());

  auto* node7 = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container7.id));
  ASSERT_NE(nullptr, node7);
  EXPECT_FALSE(node7->HasOnlyTextAndGenericDescendants());
  EXPECT_FALSE(node7->IsLeaf());
  EXPECT_EQ(1U, node7->PlatformChildCount());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestFocusableGenericContainerWithNameFromNoneNotInteresting) {
  // Case 1: Focusable container with `NameFrom::kNone` and nested generic
  // containers wrapping static text. The container itself has no text content
  // and is not a leaf, so it should not be interesting (avoiding two swipes),
  // while its child text container remains interesting.
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Find your location");

  ui::AXNodeData inner_span1;
  inner_span1.id = 11;
  inner_span1.role = ax::mojom::Role::kGenericContainer;
  inner_span1.child_ids = {text1.id};

  ui::AXNodeData container1;
  container1.id = 2;
  container1.role = ax::mojom::Role::kGenericContainer;
  container1.AddState(ax::mojom::State::kFocusable);
  container1.SetNameFrom(ax::mojom::NameFrom::kNone);
  container1.child_ids = {inner_span1.id};

  // Case 2: Focusable container with explicit name (`NameFrom::kAttribute`).
  // Should remain interesting.
  ui::AXNodeData text2;
  text2.id = 222;
  text2.role = ax::mojom::Role::kStaticText;
  text2.SetName("Child text");

  ui::AXNodeData container2;
  container2.id = 3;
  container2.role = ax::mojom::Role::kGenericContainer;
  container2.AddState(ax::mojom::State::kFocusable);
  container2.SetName("Explicit label");
  container2.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  container2.child_ids = {text2.id};

  // Case 3: Focusable leaf container with `NameFrom::kNone` and no text
  // content (`IsLeaf()` is true). Should remain interesting.
  ui::AXNodeData container3;
  container3.id = 4;
  container3.role = ax::mojom::Role::kGenericContainer;
  container3.AddState(ax::mojom::State::kFocusable);
  container3.SetNameFrom(ax::mojom::NameFrom::kNone);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container1.id, container2.id, container3.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, container1, inner_span1, text1,
                                     container2, text2, container3),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  BrowserAccessibilityAndroid* root_node =
      static_cast<BrowserAccessibilityAndroid*>(
          manager->GetBrowserAccessibilityRoot());

  BrowserAccessibilityAndroid* node1 =
      static_cast<BrowserAccessibilityAndroid*>(root_node->InternalGetChild(0));
  BrowserAccessibilityAndroid* inner1 =
      static_cast<BrowserAccessibilityAndroid*>(node1->InternalGetChild(0));
  BrowserAccessibilityAndroid* node2 =
      static_cast<BrowserAccessibilityAndroid*>(root_node->InternalGetChild(1));
  BrowserAccessibilityAndroid* node3 =
      static_cast<BrowserAccessibilityAndroid*>(root_node->InternalGetChild(2));

  EXPECT_FALSE(node1->IsInterestingOnAndroid());
  EXPECT_TRUE(inner1->IsInterestingOnAndroid());
  EXPECT_TRUE(node2->IsInterestingOnAndroid());
  EXPECT_TRUE(node3->IsLeaf());
  EXPECT_TRUE(node3->IsInterestingOnAndroid());
}
TEST_F(BrowserAccessibilityAndroidTest,
       TestListBoxOptionInterestingWithoutFocusability) {
  ui::AXNodeData option;
  option.id = 2;
  option.role = ax::mojom::Role::kListBoxOption;
  option.SetName("Aspirin 500mg");

  ui::AXNodeData listbox;
  listbox.id = 10;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {option.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, listbox, option), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  auto* option_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option.id));
  ASSERT_NE(nullptr, option_node);
  EXPECT_TRUE(option_node->IsInterestingOnAndroid());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestListBoxOptionComputeIsLeafWithChildren) {
  ui::AXNodeData text_node;
  text_node.id = 3;
  text_node.role = ax::mojom::Role::kStaticText;
  text_node.SetName("Ibuprofen 200mg");

  ui::AXNodeData option;
  option.id = 2;
  option.role = ax::mojom::Role::kListBoxOption;
  option.SetName("Ibuprofen 200mg");
  option.SetNameFrom(ax::mojom::NameFrom::kContents);
  option.child_ids = {text_node.id};

  ui::AXNodeData listbox;
  listbox.id = 10;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {option.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, listbox, option, text_node),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* option_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option.id));
  ASSERT_NE(nullptr, option_node);
  EXPECT_TRUE(option_node->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestComboboxWithAriaControlsToPortalListboxExpandedText) {
  ui::AXNodeData opt1;
  opt1.id = 11;
  opt1.role = ax::mojom::Role::kListBoxOption;
  opt1.SetName("Aspirin 500mg");

  ui::AXNodeData opt2;
  opt2.id = 12;
  opt2.role = ax::mojom::Role::kListBoxOption;
  opt2.SetName("Ibuprofen 200mg");

  ui::AXNodeData opt3;
  opt3.id = 13;
  opt3.role = ax::mojom::Role::kListBoxOption;
  opt3.SetName("Paracetamol 500mg");

  ui::AXNodeData listbox;
  listbox.id = 10;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {opt1.id, opt2.id, opt3.id};
  listbox.AddIntAttribute(ax::mojom::IntAttribute::kSetSize, 3);

  ui::AXNodeData combobox;
  combobox.id = 2;
  combobox.role = ax::mojom::Role::kComboBoxSelect;
  combobox.AddState(ax::mojom::State::kExpanded);
  combobox.AddIntListAttribute(ax::mojom::IntListAttribute::kControlsIds,
                               {listbox.id});

  ui::AXNodeData portal_container;
  portal_container.id = 9;
  portal_container.role = ax::mojom::Role::kGenericContainer;
  portal_container.child_ids = {listbox.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {combobox.id, portal_container.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, combobox, portal_container, listbox,
                                     opt1, opt2, opt3),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* combobox_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(combobox.id));
  ASSERT_NE(nullptr, combobox_node);
  EXPECT_EQ(u"3 options available", combobox_node->GetComboboxExpandedText());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestListBoxOptionWithAttributeNameIsLeaf) {
  ui::AXNodeData text_node;
  text_node.id = 3;
  text_node.role = ax::mojom::Role::kStaticText;
  text_node.SetName("Aspirin 500mg");

  ui::AXNodeData option;
  option.id = 2;
  option.role = ax::mojom::Role::kListBoxOption;
  option.AddState(ax::mojom::State::kFocusable);
  option.SetName("Aspirin 500mg");
  option.SetNameFrom(ax::mojom::NameFrom::kAttribute);
  option.child_ids = {text_node.id};

  ui::AXNodeData listbox;
  listbox.id = 10;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {option.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, listbox, option, text_node),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* option_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option.id));
  ASSERT_NE(nullptr, option_node);
  EXPECT_TRUE(option_node->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestMenuItemCheckBoxAndRadioInterestingAndLeaf) {
  ui::AXNodeData cb_text;
  cb_text.id = 3;
  cb_text.role = ax::mojom::Role::kStaticText;
  cb_text.SetName("Auto Save");

  ui::AXNodeData menu_item_cb;
  menu_item_cb.id = 2;
  menu_item_cb.role = ax::mojom::Role::kMenuItemCheckBox;
  menu_item_cb.SetName("Auto Save");
  menu_item_cb.SetNameFrom(ax::mojom::NameFrom::kContents);
  menu_item_cb.child_ids = {cb_text.id};

  ui::AXNodeData radio_text;
  radio_text.id = 5;
  radio_text.role = ax::mojom::Role::kStaticText;
  radio_text.SetName("Dark Theme");

  ui::AXNodeData menu_item_radio;
  menu_item_radio.id = 4;
  menu_item_radio.role = ax::mojom::Role::kMenuItemRadio;
  menu_item_radio.SetName("Dark Theme");
  menu_item_radio.SetNameFrom(ax::mojom::NameFrom::kContents);
  menu_item_radio.child_ids = {radio_text.id};

  ui::AXNodeData menu;
  menu.id = 10;
  menu.role = ax::mojom::Role::kMenu;
  menu.child_ids = {menu_item_cb.id, menu_item_radio.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {menu.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, menu, menu_item_cb, cb_text,
                                     menu_item_radio, radio_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* cb_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(menu_item_cb.id));
  ASSERT_NE(nullptr, cb_node);
  EXPECT_TRUE(cb_node->IsInterestingOnAndroid());
  EXPECT_TRUE(cb_node->IsLeaf());

  auto* radio_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(menu_item_radio.id));
  ASSERT_NE(nullptr, radio_node);
  EXPECT_TRUE(radio_node->IsInterestingOnAndroid());
  EXPECT_TRUE(radio_node->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest, TestTreeItemInterestingAndLeaf) {
  ui::AXNodeData text_node;
  text_node.id = 3;
  text_node.role = ax::mojom::Role::kStaticText;
  text_node.SetName("Documents");

  ui::AXNodeData tree_item;
  tree_item.id = 2;
  tree_item.role = ax::mojom::Role::kTreeItem;
  tree_item.AddState(ax::mojom::State::kFocusable);
  tree_item.SetName("Documents");
  tree_item.SetNameFrom(ax::mojom::NameFrom::kContents);
  tree_item.child_ids = {text_node.id};

  ui::AXNodeData tree;
  tree.id = 10;
  tree.role = ax::mojom::Role::kTree;
  tree.child_ids = {tree_item.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {tree.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, tree, tree_item, text_node),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* item_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(tree_item.id));
  ASSERT_NE(nullptr, item_node);
  EXPECT_TRUE(item_node->IsInterestingOnAndroid());
  EXPECT_TRUE(item_node->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest, TestIsLeafSliderWithComplexChildren) {
  // `kSlider` nodes should be treated as leaf nodes in Android accessibility,
  // returning `IsLeaf() == true` and `PlatformChildCount() == 0` even when they
  // contain complex child structures (e.g. container, button, static text).
  ui::AXNodeData thumb_button;
  thumb_button.id = 11;
  thumb_button.role = ax::mojom::Role::kButton;
  thumb_button.SetName("Thumb");

  ui::AXNodeData slider_label;
  slider_label.id = 12;
  slider_label.role = ax::mojom::Role::kStaticText;
  slider_label.SetName("50%");

  ui::AXNodeData slider_container;
  slider_container.id = 13;
  slider_container.role = ax::mojom::Role::kGenericContainer;
  slider_container.child_ids = {thumb_button.id, slider_label.id};

  ui::AXNodeData slider;
  slider.id = 2;
  slider.role = ax::mojom::Role::kSlider;
  slider.AddState(ax::mojom::State::kFocusable);
  slider.SetName("Volume");
  slider.child_ids = {slider_container.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {slider.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, slider, slider_container,
                                     thumb_button, slider_label),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  auto* slider_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(slider.id));
  ASSERT_NE(nullptr, slider_node);
  EXPECT_TRUE(slider_node->IsLeaf());
  EXPECT_EQ(0U, slider_node->PlatformChildCount());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestMoveAccessibilityFocusDialogPaneOpened) {
  ui::AXNodeData button_outside;
  button_outside.id = 2;
  button_outside.role = ax::mojom::Role::kButton;
  button_outside.SetName("Outside Button");

  ui::AXNodeData button_inside;
  button_inside.id = 4;
  button_inside.role = ax::mojom::Role::kButton;
  button_inside.SetName("Inside Button");

  ui::AXNodeData dialog_container;
  dialog_container.id = 3;
  dialog_container.role = ax::mojom::Role::kDialog;
  dialog_container.SetName("Dialog Title");
  dialog_container.child_ids = {button_inside.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {button_outside.id, dialog_container.id};

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(
      root, button_outside, dialog_container, button_inside);
  TestStaticTreeDelegate delegate(update);
  MockWebContentsAccessibilityHelper& wcax = delegate.wcax();

  BrowserAccessibilityAndroid* root_node =
      wcax.GetAXFromUniqueIDForTesting(wcax.GetRootId());
  ASSERT_NE(nullptr, root_node);
  ASSERT_EQ(2U, root_node->PlatformChildCount());

  auto* outside_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(0));
  auto* dialog_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(1));
  ASSERT_NE(nullptr, outside_node);
  ASSERT_NE(nullptr, dialog_node);
  ASSERT_EQ(1U, dialog_node->PlatformChildCount());

  auto* inside_node = static_cast<BrowserAccessibilityAndroid*>(
      dialog_node->PlatformGetChild(0));
  ASSERT_NE(nullptr, inside_node);

  int32_t outside_uid = outside_node->GetUniqueId();
  int32_t inside_uid = inside_node->GetUniqueId();
  int32_t dialog_uid = dialog_node->GetUniqueId();

  // Moving accessibility focus into the dialog should trigger
  // `HandlePaneOpened` with the `new_dialog_id` (the dialog container's unique
  // ID), NOT the child node's unique ID.
  EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
  EXPECT_CALL(wcax, HandlePaneOpened(inside_uid)).Times(0);

  wcax.MoveAccessibilityFocus(outside_uid, inside_uid);

  // Moving focus out of the dialog should trigger `HandlePaneClosed` with the
  // dialog container's unique ID.
  EXPECT_CALL(wcax, HandlePaneClosed(dialog_uid)).Times(1);

  wcax.MoveAccessibilityFocus(inside_uid, outside_uid);
}

// Regression test for crbug.com/576311150. TalkBack clears accessibility focus
// and then focuses the same node again when syncing to input focus, which
// should not close and re-open the dialog pane.
TEST_F(BrowserAccessibilityAndroidTest,
       TestMoveAccessibilityFocusDialogClearAndRefocus) {
  ui::AXNodeData button_inside;
  button_inside.id = 3;
  button_inside.role = ax::mojom::Role::kButton;
  button_inside.SetName("Inside Button");

  ui::AXNodeData dialog_container;
  dialog_container.id = 2;
  dialog_container.role = ax::mojom::Role::kDialog;
  dialog_container.SetName("Dialog Title");
  dialog_container.child_ids = {button_inside.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {dialog_container.id};

  ui::AXTreeUpdate update =
      MakeAXTreeUpdateForTesting(root, dialog_container, button_inside);
  TestStaticTreeDelegate delegate(update);
  MockWebContentsAccessibilityHelper& wcax = delegate.wcax();

  BrowserAccessibilityAndroid* root_node =
      wcax.GetAXFromUniqueIDForTesting(wcax.GetRootId());
  ASSERT_NE(nullptr, root_node);
  auto* dialog_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(0));
  ASSERT_NE(nullptr, dialog_node);
  auto* inside_node = static_cast<BrowserAccessibilityAndroid*>(
      dialog_node->PlatformGetChild(0));
  ASSERT_NE(nullptr, inside_node);

  int32_t inside_uid = inside_node->GetUniqueId();
  int32_t dialog_uid = dialog_node->GetUniqueId();

  EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
  EXPECT_CALL(wcax, HandlePaneClosed(testing::_)).Times(0);

  // Focus the button, clear focus, then focus the button again.
  wcax.MoveAccessibilityFocus(ui::kAXAndroidInvalidViewId, inside_uid);
  wcax.MoveAccessibilityFocus(inside_uid, ui::kAXAndroidInvalidViewId);
  wcax.MoveAccessibilityFocus(ui::kAXAndroidInvalidViewId, inside_uid);
}

// Regression test for crbug.com/493881306. Opening a dialog and moving
// accessibility focus inside it must not fire duplicate `HandlePaneOpened()`
// events, while still preserving pane-closed events on exit and avoiding
// spurious pane-closed events when focus moves outside a non-modal dialog.
TEST_F(BrowserAccessibilityAndroidTest, TestDialogPaneOpenedDeduplication) {
  ui::AXNodeData button_outside_1;
  button_outside_1.id = 2;
  button_outside_1.role = ax::mojom::Role::kButton;
  button_outside_1.SetName("Outside Button 1");

  ui::AXNodeData button_outside_2;
  button_outside_2.id = 5;
  button_outside_2.role = ax::mojom::Role::kButton;
  button_outside_2.SetName("Outside Button 2");

  ui::AXNodeData button_inside;
  button_inside.id = 4;
  button_inside.role = ax::mojom::Role::kButton;
  button_inside.SetName("Inside Button");

  ui::AXNodeData dialog_container;
  dialog_container.id = 3;
  dialog_container.role = ax::mojom::Role::kDialog;
  dialog_container.SetName("Dialog Title");
  dialog_container.child_ids = {button_inside.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {button_outside_1.id, button_outside_2.id,
                    dialog_container.id};

  ui::AXTreeUpdate update =
      MakeAXTreeUpdateForTesting(root, button_outside_1, button_outside_2,
                                 dialog_container, button_inside);
  TestStaticTreeDelegate delegate(update);
  MockWebContentsAccessibilityHelper& wcax = delegate.wcax();

  BrowserAccessibilityAndroid* root_node =
      wcax.GetAXFromUniqueIDForTesting(wcax.GetRootId());
  ASSERT_NE(nullptr, root_node);
  ASSERT_EQ(3U, root_node->PlatformChildCount());

  auto* outside_1_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(0));
  auto* outside_2_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(1));
  auto* dialog_node =
      static_cast<BrowserAccessibilityAndroid*>(root_node->PlatformGetChild(2));
  ASSERT_NE(nullptr, outside_1_node);
  ASSERT_NE(nullptr, outside_2_node);
  ASSERT_NE(nullptr, dialog_node);
  auto* inside_node = static_cast<BrowserAccessibilityAndroid*>(
      dialog_node->PlatformGetChild(0));
  ASSERT_NE(nullptr, inside_node);

  int32_t outside_1_uid = outside_1_node->GetUniqueId();
  int32_t outside_2_uid = outside_2_node->GetUniqueId();
  int32_t dialog_uid = dialog_node->GetUniqueId();
  int32_t inside_uid = inside_node->GetUniqueId();

  // Case 1: SUBTREE_CREATED/ALERT announces dialog, then focus moves inside.
  {
    testing::InSequence seq;
    EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
    EXPECT_CALL(wcax, HandlePaneClosed(dialog_uid)).Times(1);
  }
  wcax.HandleDialogPaneOpened(dialog_uid);
  wcax.MoveAccessibilityFocus(outside_1_uid, inside_uid);
  wcax.MoveAccessibilityFocus(inside_uid, outside_1_uid);
  testing::Mock::VerifyAndClearExpectations(&wcax);

  // Case 2: Focus moves inside first, then SUBTREE_CREATED/ALERT fires.
  {
    testing::InSequence seq;
    EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
    EXPECT_CALL(wcax, HandlePaneClosed(dialog_uid)).Times(1);
  }
  wcax.MoveAccessibilityFocus(outside_1_uid, inside_uid);
  wcax.HandleDialogPaneOpened(dialog_uid);
  wcax.MoveAccessibilityFocus(inside_uid, outside_1_uid);
  testing::Mock::VerifyAndClearExpectations(&wcax);

  // Case 3: Non-modal dialog opens, focus moves between outside buttons (no
  // spurious close), then later enters the dialog (announces open).
  {
    testing::InSequence seq;
    EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
    EXPECT_CALL(wcax, HandlePaneOpened(dialog_uid)).Times(1);
  }
  EXPECT_CALL(wcax, HandlePaneClosed(testing::_)).Times(0);
  wcax.HandleDialogPaneOpened(dialog_uid);
  wcax.MoveAccessibilityFocus(outside_1_uid, outside_2_uid);
  wcax.MoveAccessibilityFocus(outside_2_uid, inside_uid);
  testing::Mock::VerifyAndClearExpectations(&wcax);

  // Case 4: A dialog opens, becomes ignored or loses its dialog role while
  // keeping the same unique ID, and then reopens with no focus move in
  // between. Each reopen must still fire `HandlePaneOpened()` once.
  {
    testing::NiceMock<MockWebContentsAccessibilityHelper> live_wcax;
    test_browser_accessibility_delegate_->SetWebContentsAccessibility(
        &live_wcax);

    std::unique_ptr<ui::BrowserAccessibilityManager> manager(CreateManager(
        MakeAXTreeUpdateForTesting(root, button_outside_1, button_outside_2,
                                   dialog_container, button_inside)));
    ASSERT_NE(nullptr, manager.get());
    auto* live_dialog = static_cast<BrowserAccessibilityAndroid*>(
        manager->GetFromID(dialog_container.id));
    ASSERT_NE(nullptr, live_dialog);
    int32_t live_dialog_uid = live_dialog->GetUniqueId();

    EXPECT_CALL(live_wcax, HandlePaneOpened(live_dialog_uid)).Times(1);
    live_wcax.HandleDialogPaneOpened(live_dialog_uid);
    testing::Mock::VerifyAndClearExpectations(&live_wcax);

    // Hide the dialog as ignored, then unignore it with the same unique ID.
    {
      EXPECT_CALL(live_wcax, HandlePaneOpened(testing::_)).Times(0);
      ui::AXNodeData ignored_dialog = dialog_container;
      ignored_dialog.AddState(ax::mojom::State::kIgnored);
      ui::AXUpdatesAndEvents hide_update;
      hide_update.updates.resize(1);
      hide_update.updates[0].nodes = {ignored_dialog};
      manager->OnAccessibilityEvents(hide_update);
      testing::Mock::VerifyAndClearExpectations(&live_wcax);
    }
    {
      EXPECT_CALL(live_wcax, HandlePaneOpened(live_dialog_uid)).Times(1);
      ui::AXUpdatesAndEvents show_update;
      show_update.updates.resize(1);
      show_update.updates[0].nodes = {dialog_container};
      manager->OnAccessibilityEvents(show_update);
      testing::Mock::VerifyAndClearExpectations(&live_wcax);
    }

    // Remove the dialog role, then restore it as an alertdialog with the same
    // unique ID.
    {
      EXPECT_CALL(live_wcax, HandlePaneOpened(testing::_)).Times(0);
      ui::AXNodeData generic_container = dialog_container;
      generic_container.role = ax::mojom::Role::kGenericContainer;
      ui::AXUpdatesAndEvents clear_role_update;
      clear_role_update.updates.resize(1);
      clear_role_update.updates[0].nodes = {generic_container};
      manager->OnAccessibilityEvents(clear_role_update);
      testing::Mock::VerifyAndClearExpectations(&live_wcax);
    }
    {
      EXPECT_CALL(live_wcax, HandlePaneOpened(live_dialog_uid)).Times(1);
      ui::AXNodeData alert_dialog = dialog_container;
      alert_dialog.role = ax::mojom::Role::kAlertDialog;
      ui::AXUpdatesAndEvents restore_role_update;
      restore_role_update.updates.resize(1);
      restore_role_update.updates[0].nodes = {alert_dialog};
      manager->OnAccessibilityEvents(restore_role_update);
      testing::Mock::VerifyAndClearExpectations(&live_wcax);
    }
  }
}

// Regression test for crbug.com/433149078. A multiselectable listbox
// can end up with extra non-selectable children (e.g. <span id="...">)
// in its platform children. Those extra children must not inflate
// the total count in the state description.
TEST_F(BrowserAccessibilityAndroidTest,
       TestMultiselectableStateDescriptionIgnoresNonSelectableChildren) {
  // Three options, only the first of which is selected.
  ui::AXNodeData option1;
  option1.id = 10;
  option1.role = ax::mojom::Role::kListBoxOption;
  option1.SetName("Option 1");
  option1.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, true);

  ui::AXNodeData option2;
  option2.id = 11;
  option2.role = ax::mojom::Role::kListBoxOption;
  option2.SetName("Option 2");
  option2.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, false);

  ui::AXNodeData option3;
  option3.id = 12;
  option3.role = ax::mojom::Role::kListBoxOption;
  option3.SetName("Option 3");
  option3.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, false);

  // The spans are not selectable, so they must not be counted.
  ui::AXNodeData span1;
  span1.id = 20;
  span1.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData span2;
  span2.id = 21;
  span2.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData span3;
  span3.id = 22;
  span3.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData listbox;
  listbox.id = 2;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.AddState(ax::mojom::State::kMultiselectable);
  listbox.SetName("Some options");
  listbox.child_ids = {option1.id, span1.id,   option2.id,
                       span2.id,   option3.id, span3.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager =
      CreateManager(MakeAXTreeUpdateForTesting(root, listbox, option1, span1,
                                               option2, span2, option3, span3));

  auto* listbox_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(listbox.id));
  ASSERT_NE(nullptr, listbox_node);

  // The listbox has 6 platform children, but only 3 of them are options, which
  // is what the set size reflects.
  ASSERT_EQ(6U, listbox_node->PlatformChildCount());
  ASSERT_EQ(3, listbox_node->GetSetSize());
  EXPECT_EQ(u"multiselectable, 1 of 3 selected.",
            listbox_node->GetAndroidStateDescription());
}

// Roles that do not compute a set size (e.g. role="grid", which is neither
// item-like nor set-like, so `AXTree::GetSetSize()` returns std::nullopt) fall
// back to counting platform children, which must also exclude non-selectable
// children.
TEST_F(BrowserAccessibilityAndroidTest,
       TestMultiselectableStateDescriptionGridFallback) {
  // Three rows, the first and last of which are selected.
  ui::AXNodeData row1;
  row1.id = 10;
  row1.role = ax::mojom::Role::kRow;
  row1.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, true);

  ui::AXNodeData row2;
  row2.id = 11;
  row2.role = ax::mojom::Role::kRow;
  row2.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, false);

  ui::AXNodeData row3;
  row3.id = 12;
  row3.role = ax::mojom::Role::kRow;
  row3.AddBoolAttribute(ax::mojom::BoolAttribute::kSelected, true);

  // The generic containers are not selectable, so they must not be counted.
  ui::AXNodeData generic1;
  generic1.id = 20;
  generic1.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData generic2;
  generic2.id = 21;
  generic2.role = ax::mojom::Role::kGenericContainer;

  ui::AXNodeData grid;
  grid.id = 2;
  grid.role = ax::mojom::Role::kGrid;
  grid.AddState(ax::mojom::State::kMultiselectable);
  grid.child_ids = {row1.id, generic1.id, row2.id, generic2.id, row3.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {grid.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager =
      CreateManager(MakeAXTreeUpdateForTesting(root, grid, row1, generic1, row2,
                                               generic2, row3));

  auto* grid_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(grid.id));
  ASSERT_NE(nullptr, grid_node);

  // A grid has no set size, so the state description below cannot come from
  // `GetSetSize()`; it must come from the platform children loop.
  ASSERT_EQ(std::nullopt, grid_node->GetSetSize());

  // The grid has 5 platform children, but only the 3 rows are selectable, so
  // the denominator must be 3 rather than 5.
  ASSERT_EQ(5U, grid_node->PlatformChildCount());
  EXPECT_EQ(u"multiselectable, 2 of 3 selected.",
            grid_node->GetAndroidStateDescription());
}

// The navigate signal resets the accessibility focus on the Java side, so it
// must only be sent when the root of the root frame changes, and not when the
// root of a child frame changes (e.g. when an iframe navigates). A child frame
// root change invalidates the node hosting that frame instead, since that node
// now has a different child.
TEST_F(BrowserAccessibilityAndroidTest, TestNavigateOnlySentForRootFrame) {
  // The child frame's tree, hosted by the |iframe| node of the root frame's
  // tree below.
  ui::AXNodeData child_root;
  child_root.id = 1;
  child_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate child_update = MakeAXTreeUpdateForTesting(child_root);

  ui::AXNodeData iframe;
  iframe.id = 2;
  iframe.role = ax::mojom::Role::kIframe;
  iframe.AddChildTreeId(child_update.tree_data.tree_id);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {iframe.id};

  ui::AXTreeUpdate root_update = MakeAXTreeUpdateForTesting(root, iframe);
  child_update.tree_data.parent_tree_id = root_update.tree_data.tree_id;

  std::unique_ptr<ui::BrowserAccessibilityManager> root_manager(
      BrowserAccessibilityManagerAndroid::Create(
          root_update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  // As in production, the child frame's delegate does not report being a root
  // frame, so its manager reaches the `WebContentsAccessibilityHelper` instance
  // through the root frame's manager.
  ui::TestAXPlatformTreeManagerDelegate child_frame_delegate;
  child_frame_delegate.is_root_frame_ = false;
  child_frame_delegate.SetWebContentsAccessibility(
      &mock_web_contents_accessibility_helper_);

  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      BrowserAccessibilityManagerAndroid::Create(
          child_update, node_id_delegate_, &child_frame_delegate));

  ASSERT_EQ(root_manager.get(), child_manager->GetManagerForRootFrame());
  ASSERT_NE(nullptr,
            child_manager->GetParentNodeFromParentTreeAsBrowserAccessibility());

  // Ignore the signals sent while the trees were being created.
  testing::Mock::VerifyAndClearExpectations(
      &mock_web_contents_accessibility_helper_);

  auto* iframe_node = static_cast<BrowserAccessibilityAndroid*>(
      root_manager->GetFromID(iframe.id));
  ASSERT_NE(nullptr, iframe_node);

  // A root change in the child frame's tree must not send a navigate signal,
  // since the root frame's root is unchanged. The node hosting the child frame
  // is invalidated instead, since it now has a different child.
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleNavigate(testing::_))
      .Times(0);
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleContentChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      mock_web_contents_accessibility_helper_,
      HandleContentChanged(static_cast<int32_t>(iframe_node->GetUniqueId()),
                           /*set_subtree_changed=*/true))
      .Times(testing::AtLeast(1));

  ui::AXNodeData new_child_root;
  new_child_root.id = 10;
  new_child_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate new_child_update;
  new_child_update.root_id = new_child_root.id;
  new_child_update.nodes = {new_child_root};
  ASSERT_TRUE(child_manager->ax_tree()->Unserialize(new_child_update))
      << child_manager->ax_tree()->error();

  testing::Mock::VerifyAndClearExpectations(
      &mock_web_contents_accessibility_helper_);

  // A root change in the root frame's tree sends a navigate signal with the
  // unique id of the new root.
  int32_t navigate_root_id = ui::kInvalidAXNodeID;
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleContentChanged(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(mock_web_contents_accessibility_helper_,
              HandleNavigate(testing::_))
      .WillOnce(testing::SaveArg<0>(&navigate_root_id));

  ui::AXNodeData new_root;
  new_root.id = 20;
  new_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate new_root_update;
  new_root_update.root_id = new_root.id;
  new_root_update.nodes = {new_root};
  ASSERT_TRUE(root_manager->ax_tree()->Unserialize(new_root_update))
      << root_manager->ax_tree()->error();

  auto* new_root_node = static_cast<BrowserAccessibilityAndroid*>(
      root_manager->GetBrowserAccessibilityRoot());
  ASSERT_NE(nullptr, new_root_node);
  EXPECT_EQ(new_root_node->GetUniqueId(), navigate_root_id);
}

// A child frame's tree and the tree containing the node that hosts it may come
// from different renderer processes, so the hosting node can be created before
// the child frame's tree exists. Once the child frame's tree is connected to
// it, the hosting node has a new child, so it must be invalidated to have its
// subtree refetched.
TEST_F(BrowserAccessibilityAndroidTest,
       TestHostInvalidatedWhenChildFrameArrivesAfterHost) {
  ui::AXNodeData child_frame_root;
  child_frame_root.id = 1;
  child_frame_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate child_frame_update =
      MakeAXTreeUpdateForTesting(child_frame_root);

  ui::AXNodeData iframe;
  iframe.id = 2;
  iframe.role = ax::mojom::Role::kIframe;
  iframe.AddChildTreeId(child_frame_update.tree_data.tree_id);

  // Node ids are only unique within a tree, so the root of the hosting tree
  // can reuse the id of the child frame's root.
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {iframe.id};

  ui::AXTreeUpdate host_update = MakeAXTreeUpdateForTesting(root, iframe);
  child_frame_update.tree_data.parent_tree_id = host_update.tree_data.tree_id;

  // The tree containing the hosting node arrives first.
  std::unique_ptr<ui::BrowserAccessibilityManager> root_manager(
      BrowserAccessibilityManagerAndroid::Create(
          host_update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  // The child frame's tree arrives second.
  ui::TestAXPlatformTreeManagerDelegate child_frame_delegate;
  child_frame_delegate.is_root_frame_ = false;
  child_frame_delegate.SetWebContentsAccessibility(
      &mock_web_contents_accessibility_helper_);

  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      BrowserAccessibilityManagerAndroid::Create(
          child_frame_update, node_id_delegate_, &child_frame_delegate));

  auto* iframe_node = static_cast<BrowserAccessibilityAndroid*>(
      root_manager->GetFromID(iframe.id));
  ASSERT_NE(nullptr, iframe_node);
  ASSERT_NE(nullptr,
            child_manager->GetParentNodeFromParentTreeAsBrowserAccessibility());

  testing::Mock::VerifyAndClearExpectations(
      &mock_web_contents_accessibility_helper_);

  // The content of the update does not matter, only that it arrives through
  // OnAccessibilityEvents. The update is only prepared here and sent further
  // below, after the expectations are set up.
  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].nodes.resize(1);
  updates_and_events.updates[0].nodes[0].id = child_frame_root.id;
  updates_and_events.updates[0].nodes[0].role = ax::mojom::Role::kRootWebArea;

  // Connecting the child frame's tree gives the hosting node a new child. That
  // is reported as a CHILDREN_CHANGED event on the hosting node, which reaches
  // Java as a content changed call for that node, with the subtree flag set so
  // that its subtree is refetched and not just the node itself.
  EXPECT_CALL(
      mock_web_contents_accessibility_helper_,
      HandleContentChanged(static_cast<int32_t>(iframe_node->GetUniqueId()),
                           /*set_subtree_changed=*/true))
      .Times(testing::AtLeast(1));

  // The child frame's renderer sends an update. Once it is unserialized,
  // OnAccessibilityEvents calls AttemptParentTreeConnection, which looks for
  // the node hosting this tree in the parent tree. Finding one connects the
  // two trees through NotifyParentHostOfConnectionChange, which is what fires
  // the event expected above.
  child_manager->OnAccessibilityEvents(updates_and_events);
}

// Regression test for crbug.com/535319660. When an editable combobox updates
// its text value and selection in the same atomic update as an
// `aria-activedescendant` change to a valid option, suppress the redundant
// `HandleEditableTextChanged()` and `HandleTextSelectionChanged()` calls so
// TalkBack announces the option cleanly without text-diff or "End of field"
// noise. Editing without an active-descendant change must still emit both.
TEST_F(BrowserAccessibilityAndroidTest,
       TestComboboxActiveDescendantSuppressesRedundantTextEvents) {
  class MockComboBoxWebContentsAccessibility
      : public MockWebContentsAccessibilityHelper {
   public:
    MOCK_METHOD(void,
                HandleActiveDescendantChanged,
                (int32_t unique_id),
                (override));
    MOCK_METHOD(void,
                HandleTextSelectionChanged,
                (int32_t unique_id),
                (override));
    MOCK_METHOD(void,
                HandleEditableTextChanged,
                (int32_t unique_id, int32_t subType),
                (override));
  };

  testing::NiceMock<MockComboBoxWebContentsAccessibility> combobox_wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&combobox_wcax);

  ui::AXNodeData option1;
  option1.id = 4;
  option1.role = ax::mojom::Role::kListBoxOption;
  option1.SetName("Alabama");

  ui::AXNodeData option2;
  option2.id = 5;
  option2.role = ax::mojom::Role::kListBoxOption;
  option2.SetName("Alaska");

  ui::AXNodeData listbox;
  listbox.id = 3;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {option1.id, option2.id};

  ui::AXNodeData combobox;
  combobox.id = 2;
  combobox.role = ax::mojom::Role::kTextFieldWithComboBox;
  combobox.AddState(ax::mojom::State::kEditable);
  combobox.AddState(ax::mojom::State::kFocusable);
  combobox.AddState(ax::mojom::State::kExpanded);
  combobox.SetValue("Alabama");
  combobox.AddIntAttribute(ax::mojom::IntAttribute::kActivedescendantId,
                           option1.id);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {combobox.id, listbox.id};

  ui::AXTreeUpdate initial_update =
      MakeAXTreeUpdateForTesting(root, combobox, listbox, option1, option2);
  initial_update.has_tree_data = true;
  initial_update.tree_data.focus_id = combobox.id;
  initial_update.tree_data.sel_anchor_object_id = combobox.id;
  initial_update.tree_data.sel_anchor_offset = 7;
  initial_update.tree_data.sel_focus_object_id = combobox.id;
  initial_update.tree_data.sel_focus_offset = 7;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(initial_update,
                                                 node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());
  auto* combobox_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(combobox.id));
  ASSERT_NE(nullptr, combobox_node);
  int32_t combobox_uid = combobox_node->GetUniqueId();
  auto* option2_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option2.id));
  ASSERT_NE(nullptr, option2_node);
  int32_t option2_uid = option2_node->GetUniqueId();

  // Case 1: Active descendant changes to `option2` while value and selection
  // also update in the same atomic update -> fire only
  // `HandleActiveDescendantChanged()`.
  {
    EXPECT_CALL(combobox_wcax, HandleActiveDescendantChanged(option2_uid))
        .Times(1);
    EXPECT_CALL(combobox_wcax,
                HandleEditableTextChanged(combobox_uid, testing::_))
        .Times(0);
    EXPECT_CALL(combobox_wcax, HandleTextSelectionChanged(combobox_uid))
        .Times(0);

    ui::AXNodeData updated_combobox = combobox;
    updated_combobox.SetValue("Alaska");
    updated_combobox.AddIntAttribute(
        ax::mojom::IntAttribute::kActivedescendantId, option2.id);

    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].has_tree_data = true;
    updates_and_events.updates[0].tree_data = manager->GetTreeData();
    updates_and_events.updates[0].tree_data.sel_anchor_offset = 6;
    updates_and_events.updates[0].tree_data.sel_focus_offset = 6;
    updates_and_events.updates[0].nodes = {updated_combobox};
    manager->OnAccessibilityEvents(updates_and_events);
    testing::Mock::VerifyAndClearExpectations(&combobox_wcax);
  }

  // Case 2: Value and selection change while active descendant stays unchanged
  // (e.g., user typing/deleting) -> both text and selection events still fire.
  {
    EXPECT_CALL(combobox_wcax, HandleActiveDescendantChanged(testing::_))
        .Times(0);
    EXPECT_CALL(combobox_wcax,
                HandleEditableTextChanged(combobox_uid, testing::_))
        .Times(1);
    EXPECT_CALL(combobox_wcax, HandleTextSelectionChanged(combobox_uid))
        .Times(1);

    ui::AXNodeData updated_combobox = combobox;
    updated_combobox.SetValue("Alask");
    updated_combobox.AddIntAttribute(
        ax::mojom::IntAttribute::kActivedescendantId, option2.id);

    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].has_tree_data = true;
    updates_and_events.updates[0].tree_data = manager->GetTreeData();
    updates_and_events.updates[0].tree_data.sel_anchor_offset = 5;
    updates_and_events.updates[0].tree_data.sel_focus_offset = 5;
    updates_and_events.updates[0].nodes = {updated_combobox};
    manager->OnAccessibilityEvents(updates_and_events);
    testing::Mock::VerifyAndClearExpectations(&combobox_wcax);
  }

  // Case 3: Active descendant is cleared (`kInvalidAXNodeID`) while value and
  // selection change -> both text and selection events still fire, with text
  // emitted before selection.
  {
    testing::InSequence seq;
    EXPECT_CALL(combobox_wcax, HandleActiveDescendantChanged(combobox_uid))
        .Times(1);
    EXPECT_CALL(combobox_wcax,
                HandleEditableTextChanged(combobox_uid, testing::_))
        .Times(1);
    EXPECT_CALL(combobox_wcax, HandleTextSelectionChanged(combobox_uid))
        .Times(1);

    ui::AXNodeData updated_combobox = combobox;
    updated_combobox.SetValue("Alas");
    updated_combobox.RemoveIntAttribute(
        ax::mojom::IntAttribute::kActivedescendantId);

    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].has_tree_data = true;
    updates_and_events.updates[0].tree_data = manager->GetTreeData();
    updates_and_events.updates[0].tree_data.sel_anchor_offset = 4;
    updates_and_events.updates[0].tree_data.sel_focus_offset = 4;
    updates_and_events.updates[0].nodes = {updated_combobox};
    manager->OnAccessibilityEvents(updates_and_events);
    testing::Mock::VerifyAndClearExpectations(&combobox_wcax);
  }
}

namespace {

class MockEventOrderWebContentsAccessibility
    : public MockWebContentsAccessibilityHelper {
 public:
  MOCK_METHOD(void,
              HandleActiveDescendantChanged,
              (int32_t unique_id),
              (override));
  MOCK_METHOD(void,
              HandleEditableTextChanged,
              (int32_t unique_id, int32_t subType),
              (override));
  MOCK_METHOD(void,
              HandleFocusChanged,
              (int32_t unique_id, bool is_root_or_frame_root),
              (override));
  MOCK_METHOD(void,
              HandleTextSelectionChanged,
              (int32_t unique_id),
              (override));
  MOCK_METHOD(void, HandleEndOfTestSignal, (), (override));
};

ui::AXTreeUpdate MakeTextFieldInitialUpdate(ui::AXNodeData& text_field,
                                            bool initially_focused) {
  text_field = ui::AXNodeData();
  text_field.id = 2;
  text_field.role = ax::mojom::Role::kTextField;
  text_field.AddState(ax::mojom::State::kEditable);
  text_field.AddState(ax::mojom::State::kFocusable);
  text_field.SetValue("a");

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {text_field.id};

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(root, text_field);
  update.has_tree_data = true;
  if (initially_focused) {
    update.tree_data.focus_id = text_field.id;
    update.tree_data.sel_anchor_object_id = text_field.id;
    update.tree_data.sel_anchor_offset = 1;
    update.tree_data.sel_focus_object_id = text_field.id;
    update.tree_data.sel_focus_offset = 1;
  } else {
    update.tree_data.focus_id = root.id;
  }
  return update;
}

ui::AXUpdatesAndEvents MakeTextAndSelectionUpdates(
    const ui::AXTreeData& base_tree_data,
    const ui::AXNodeData& text_field,
    std::optional<std::string> new_value,
    int sel_offset,
    bool include_end_of_test) {
  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].has_tree_data = true;
  updates_and_events.updates[0].tree_data = base_tree_data;
  updates_and_events.updates[0].tree_data.sel_anchor_object_id = text_field.id;
  updates_and_events.updates[0].tree_data.sel_anchor_offset = sel_offset;
  updates_and_events.updates[0].tree_data.sel_focus_object_id = text_field.id;
  updates_and_events.updates[0].tree_data.sel_focus_offset = sel_offset;
  if (new_value.has_value()) {
    ui::AXNodeData updated_text_field = text_field;
    updated_text_field.SetValue(*new_value);
    updates_and_events.updates[0].nodes = {updated_text_field};
  }
  if (include_end_of_test) {
    updates_and_events.events.emplace_back(1, ax::mojom::Event::kEndOfTest);
  }
  return updates_and_events;
}

}  // namespace

// Verifies that when `kAccessibilityDeferDocumentSelectionChanged` is enabled
// (default), `HandleEditableTextChanged()` fires before
// `HandleTextSelectionChanged()`, and both fire before
// `HandleEndOfTestSignal()` when present in the same batch.
TEST_F(BrowserAccessibilityAndroidTest,
       TestTextChangedFiresBeforeSelectionChangedAndEndOfTest) {
  testing::NiceMock<MockEventOrderWebContentsAccessibility> text_wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&text_wcax);

  ui::AXNodeData text_field;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeTextFieldInitialUpdate(text_field, /*initially_focused=*/true),
          node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());

  auto* text_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(text_field.id));
  ASSERT_NE(nullptr, text_node);
  int32_t text_uid = text_node->GetUniqueId();

  // Batch 1: Text + selection + `kEndOfTest` in the same update ->
  // `HandleEditableTextChanged`, then `HandleTextSelectionChanged`, then
  // `HandleEndOfTestSignal`.
  {
    testing::InSequence seq;
    EXPECT_CALL(text_wcax, HandleEditableTextChanged(text_uid, testing::_))
        .Times(1);
    EXPECT_CALL(text_wcax, HandleTextSelectionChanged(text_uid)).Times(1);
    EXPECT_CALL(text_wcax, HandleEndOfTestSignal()).Times(1);

    ui::AXUpdatesAndEvents updates_and_events = MakeTextAndSelectionUpdates(
        manager->GetTreeData(), text_field, "ab", /*sel_offset=*/2,
        /*include_end_of_test=*/true);
    manager->OnAccessibilityEvents(updates_and_events);
    testing::Mock::VerifyAndClearExpectations(&text_wcax);
  }

  // Batch 2: Selection-only update without `kEndOfTest` ->
  // `FinalizeAccessibilityEvents()` flushes `HandleTextSelectionChanged()`.
  {
    EXPECT_CALL(text_wcax, HandleEditableTextChanged(testing::_, testing::_))
        .Times(0);
    EXPECT_CALL(text_wcax, HandleTextSelectionChanged(text_uid)).Times(1);

    ui::AXUpdatesAndEvents updates_and_events = MakeTextAndSelectionUpdates(
        manager->GetTreeData(), text_field, std::nullopt, /*sel_offset=*/1,
        /*include_end_of_test=*/false);
    manager->OnAccessibilityEvents(updates_and_events);
    testing::Mock::VerifyAndClearExpectations(&text_wcax);
  }
}

// Verifies that disabling `kAccessibilityDeferDocumentSelectionChanged`
// preserves the legacy `HandleTextSelectionChanged()`-before-
// `HandleEditableTextChanged()` ordering.
TEST_F(BrowserAccessibilityAndroidTest,
       TestTextChangedBeforeSelectionChangedKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAccessibilityDeferDocumentSelectionChanged);

  testing::NiceMock<MockEventOrderWebContentsAccessibility> text_wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&text_wcax);

  ui::AXNodeData text_field;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeTextFieldInitialUpdate(text_field, /*initially_focused=*/true),
          node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());

  auto* text_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(text_field.id));
  ASSERT_NE(nullptr, text_node);
  int32_t text_uid = text_node->GetUniqueId();

  testing::InSequence seq;
  EXPECT_CALL(text_wcax, HandleTextSelectionChanged(text_uid)).Times(1);
  EXPECT_CALL(text_wcax, HandleEditableTextChanged(text_uid, testing::_))
      .Times(1);
  EXPECT_CALL(text_wcax, HandleEndOfTestSignal()).Times(1);

  ui::AXUpdatesAndEvents updates_and_events = MakeTextAndSelectionUpdates(
      manager->GetTreeData(), text_field, "ab", /*sel_offset=*/2,
      /*include_end_of_test=*/true);
  manager->OnAccessibilityEvents(updates_and_events);
  testing::Mock::VerifyAndClearExpectations(&text_wcax);
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestTextChangeNbspNormalizationInContentEditable) {
  struct Case {
    std::u16string before;
    std::u16string after;
    int expected_from;
    int expected_added;
    int expected_removed;
  };
  const Case cases[] = {
      // Typing after a trailing NBSP normalizes NBSP to ASCII space without
      // reporting the space as removed.
      {u"Testing\u00A0", u"Testing T", 8, 1, 0},
      // Backspacing a trailing NBSP still reports the space as removed.
      {u"Testing\u00A0", u"Testing", 7, 0, 1},
      // Inserting a second space after a trailing NBSP reports only the new
      // space as added.
      {u"Testing\u00A0", u"Testing \u00A0", 8, 1, 0},
      // Backspacing after a space turns the remaining trailing space into NBSP
      // without reporting the space as replaced.
      {u"a b", u"a\u00A0", 2, 0, 1},
      // Mid-string insertion before an NBSP that normalizes to ASCII space
      // matches through the suffix as well.
      {u"foo\u00A0bar", u"foox bar", 3, 1, 0},
      // Identical-length NBSP-to-ASCII-space normalization is a zero-delta
      // change.
      {u"a\u00A0", u"a ", 2, 0, 0},
      // Replacing a non-space character with a space still reports a
      // replacement.
      {u"abc", u"a c", 1, 1, 1},
  };

  for (const Case& c : cases) {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateContentEditableWithTextUpdate(c.before, c.after);
    auto* editable =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, editable);
    ExpectTextChangeTriple(*editable, c.expected_from, c.expected_added,
                           c.expected_removed, c.before, c.after);
  }
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestTextChangeImeCommitValidAndNbspPrefix) {
  // Valid CJKV IME commit replaces the full composition span ("はn" -> "はな")
  // rather than a minimal character diff ("n" -> "な").
  {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateAtomicTextFieldWithUpdate(u"ab\u306Fncd", u"ab\u306F\u306Acd",
                                        /*updated_sel_start=*/4,
                                        /*committed_text_length=*/2);
    auto* field =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, field);
    ExpectTextChangeTriple(*field, /*expected_from=*/2, /*expected_added=*/2,
                           /*expected_removed=*/2, u"ab\u306Fncd",
                           u"ab\u306F\u306Acd");
  }

  // Valid IME commit after a trailing NBSP normalized to ASCII space in
  // `contenteditable`.
  {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateContentEditableWithTextUpdate(u"hi\u00A0", u"hi test",
                                            /*updated_sel_offset=*/7,
                                            /*committed_text_length=*/4);
    auto* editable =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, editable);
    ExpectTextChangeTriple(*editable, /*expected_from=*/3, /*expected_added=*/4,
                           /*expected_removed=*/0, u"hi\u00A0", u"hi test");
  }

  // Valid IME commit of unchanged composition text when `old_value_` is empty.
  {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateAtomicTextFieldWithUpdate(u"", u"test",
                                        /*updated_sel_start=*/4,
                                        /*committed_text_length=*/4);
    auto* field =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, field);
    ExpectTextChangeTriple(*field, /*expected_from=*/0, /*expected_added=*/4,
                           /*expected_removed=*/0, u"", u"test");
  }
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestTextChangeCoalescedImeCommitFallsBackConsistently) {
  struct Case {
    std::u16string before;
    std::u16string after;
    int sel_start;
    int committed_len;
    int expected_from;
    int expected_added;
    int expected_removed;
  };
  const Case cases[] = {
      // Earlier keystrokes (" flow") coalesced before a 1-char IME commit (".")
      // would make `old_len - (new_len - committed_len)` negative (-5); fall
      // back to prefix/suffix diffing across all three getters.
      {u"Testing TalkBack compose", u"Testing TalkBack compose flow.", 30, 1,
       24, 6, 0},
      // Coalesced prefix deletion plus trailing commit where
      // `old_len >= new_len - committed_len` still holds, but prefix outside
      // the commit does not match `old_value_`.
      {u"hello world", u"worldab.", 8, 1, 0, 8, 11},
      // Coalesced suffix change outside the committed span.
      {u"abc", u"ab", 1, 1, 2, 0, 1},
      // Selection before `committed_text_length` (including undefined `-1`).
      {u"abc", u"abxy", 1, 3, 2, 2, 1},
      {u"abc", u"abxy", -1, 2, 2, 2, 1},
      // Selection beyond `new_value_.length()`.
      {u"abc", u"abxy", 10, 2, 2, 2, 1},
  };

  for (const Case& c : cases) {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateAtomicTextFieldWithUpdate(c.before, c.after, c.sel_start,
                                        c.committed_len);
    auto* field =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, field);
    ExpectTextChangeTriple(*field, c.expected_from, c.expected_added,
                           c.expected_removed, c.before, c.after);
  }

  // Combined case in `contenteditable`: coalesced commit after trailing NBSP
  // falls back to NBSP-aware prefix/suffix diffing with zero removed count.
  {
    std::unique_ptr<ui::BrowserAccessibilityManager> manager =
        CreateContentEditableWithTextUpdate(u"Testing\u00A0",
                                            u"Testing compose flow.",
                                            /*updated_sel_offset=*/21,
                                            /*committed_text_length=*/1);
    auto* editable =
        static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
    ASSERT_NE(nullptr, editable);
    ExpectTextChangeTriple(*editable, /*expected_from=*/8,
                           /*expected_added=*/13, /*expected_removed=*/0,
                           u"Testing\u00A0", u"Testing compose flow.");
  }
}

// Verifies that when `kAccessibilityDeferDocumentSelectionChanged` is enabled,
// a focus change and selection change in the same update batch emit
// `HandleFocusChanged()` before `HandleTextSelectionChanged()`.
TEST_F(BrowserAccessibilityAndroidTest,
       TestFocusChangedFiresBeforeSelectionChanged) {
  testing::NiceMock<MockEventOrderWebContentsAccessibility> text_wcax;
  FocusedTestDelegate focused_delegate;
  focused_delegate.SetWebContentsAccessibility(&text_wcax);

  ui::AXNodeData text_field;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeTextFieldInitialUpdate(text_field, /*initially_focused=*/false),
          node_id_delegate_, &focused_delegate));
  ASSERT_NE(nullptr, manager.get());

  auto* text_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(text_field.id));
  ASSERT_NE(nullptr, text_node);
  int32_t text_uid = text_node->GetUniqueId();

  testing::InSequence seq;
  EXPECT_CALL(text_wcax, HandleFocusChanged(text_uid, false)).Times(1);
  EXPECT_CALL(text_wcax, HandleTextSelectionChanged(text_uid)).Times(1);

  ui::AXUpdatesAndEvents updates_and_events = MakeTextAndSelectionUpdates(
      manager->GetTreeData(), text_field, std::nullopt, /*sel_offset=*/1,
      /*include_end_of_test=*/false);
  updates_and_events.updates[0].tree_data.focus_id = text_field.id;
  manager->OnAccessibilityEvents(updates_and_events);
  testing::Mock::VerifyAndClearExpectations(&text_wcax);
}

// Verifies that combobox active-descendant suppression still suppresses text
// and selection events when `kAccessibilityDeferDocumentSelectionChanged` is
// disabled, exercising the `event_generator()` fallback loop in
// `IsComboBoxWithActiveDescendantChange()`.
TEST_F(BrowserAccessibilityAndroidTest,
       TestComboBoxActiveDescendantSuppressesSelectionWhenDeferDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAccessibilityDeferDocumentSelectionChanged);

  testing::NiceMock<MockEventOrderWebContentsAccessibility> combobox_wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&combobox_wcax);

  ui::AXNodeData option1;
  option1.id = 4;
  option1.role = ax::mojom::Role::kListBoxOption;
  option1.SetName("Alabama");

  ui::AXNodeData option2;
  option2.id = 5;
  option2.role = ax::mojom::Role::kListBoxOption;
  option2.SetName("Alaska");

  ui::AXNodeData listbox;
  listbox.id = 3;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {option1.id, option2.id};

  ui::AXNodeData combobox;
  combobox.id = 2;
  combobox.role = ax::mojom::Role::kTextFieldWithComboBox;
  combobox.AddState(ax::mojom::State::kEditable);
  combobox.AddState(ax::mojom::State::kFocusable);
  combobox.AddState(ax::mojom::State::kExpanded);
  combobox.SetValue("Alabama");
  combobox.AddIntAttribute(ax::mojom::IntAttribute::kActivedescendantId,
                           option1.id);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {combobox.id, listbox.id};

  ui::AXTreeUpdate initial_update =
      MakeAXTreeUpdateForTesting(root, combobox, listbox, option1, option2);
  initial_update.has_tree_data = true;
  initial_update.tree_data.focus_id = combobox.id;
  initial_update.tree_data.sel_anchor_object_id = combobox.id;
  initial_update.tree_data.sel_anchor_offset = 7;
  initial_update.tree_data.sel_focus_object_id = combobox.id;
  initial_update.tree_data.sel_focus_offset = 7;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(initial_update,
                                                 node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());
  auto* combobox_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(combobox.id));
  ASSERT_NE(nullptr, combobox_node);
  int32_t combobox_uid = combobox_node->GetUniqueId();
  auto* option2_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option2.id));
  ASSERT_NE(nullptr, option2_node);
  int32_t option2_uid = option2_node->GetUniqueId();

  EXPECT_CALL(combobox_wcax, HandleActiveDescendantChanged(option2_uid))
      .Times(1);
  EXPECT_CALL(combobox_wcax,
              HandleEditableTextChanged(combobox_uid, testing::_))
      .Times(0);
  EXPECT_CALL(combobox_wcax, HandleTextSelectionChanged(combobox_uid)).Times(0);

  ui::AXNodeData updated_combobox = combobox;
  updated_combobox.SetValue("Alaska");
  updated_combobox.AddIntAttribute(ax::mojom::IntAttribute::kActivedescendantId,
                                   option2.id);

  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].has_tree_data = true;
  updates_and_events.updates[0].tree_data = manager->GetTreeData();
  updates_and_events.updates[0].tree_data.sel_anchor_offset = 6;
  updates_and_events.updates[0].tree_data.sel_focus_offset = 6;
  updates_and_events.updates[0].nodes = {updated_combobox};
  manager->OnAccessibilityEvents(updates_and_events);
  testing::Mock::VerifyAndClearExpectations(&combobox_wcax);
}

// Verifies that `FireFocusEvent()` skips `HandleFocusChanged()` when the
// focused node is ignored, and still fires it for unignored nodes.
TEST_F(BrowserAccessibilityAndroidTest, TestFireFocusEventSkipsIgnoredNodes) {
  testing::NiceMock<MockEventOrderWebContentsAccessibility> mock_wcax;
  FocusedTestDelegate focused_delegate;
  focused_delegate.SetWebContentsAccessibility(&mock_wcax);

  ui::AXNodeData ignored_video;
  ignored_video.id = 3;
  ignored_video.role = ax::mojom::Role::kVideo;
  ignored_video.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData container;
  container.id = 2;
  container.role = ax::mojom::Role::kGenericContainer;
  container.child_ids = {ignored_video.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {container.id};

  ui::AXTreeUpdate initial_update =
      MakeAXTreeUpdateForTesting(root, container, ignored_video);
  initial_update.has_tree_data = true;
  initial_update.tree_data.focus_id = root.id;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          initial_update, node_id_delegate_, &focused_delegate));
  ASSERT_NE(nullptr, manager.get());

  auto* container_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(container.id));
  ASSERT_NE(nullptr, container_node);
  int32_t container_uid = container_node->GetUniqueId();

  auto focus_node = [&](ui::AXNodeID id) {
    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].has_tree_data = true;
    updates_and_events.updates[0].tree_data = manager->GetTreeData();
    updates_and_events.updates[0].tree_data.focus_id = id;
    manager->OnAccessibilityEvents(updates_and_events);
  };

  // Focusing an ignored node must not call `HandleFocusChanged()`.
  EXPECT_CALL(mock_wcax, HandleFocusChanged(testing::_, testing::_)).Times(0);
  focus_node(ignored_video.id);
  testing::Mock::VerifyAndClearExpectations(&mock_wcax);

  // Focusing an unignored node still calls `HandleFocusChanged()`.
  EXPECT_CALL(mock_wcax, HandleFocusChanged(container_uid, false)).Times(1);
  focus_node(container.id);
  testing::Mock::VerifyAndClearExpectations(&mock_wcax);
}

// Check that `BrowserAccessibilityAndroid::IsLeaf()` can be called on an
// ignored listbox with children without hitting unignored-child DCHECKs.
TEST_F(BrowserAccessibilityAndroidTest, TestIsLeafIgnoredListBoxWithChildren) {
  ui::AXNodeData option;
  option.id = 12;
  option.role = ax::mojom::Role::kListBoxOption;
  option.SetName("Option 1");

  ui::AXNodeData listbox;
  listbox.id = 11;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.AddState(ax::mojom::State::kIgnored);
  listbox.child_ids = {option.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, listbox, option), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* node = manager->GetFromID(listbox.id);
  EXPECT_FALSE(node->IsLeaf());
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkBannerClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kBanner,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXBannerClassname, u"banner");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkContentInfoClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kContentInfo,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXContentInfoClassname, u"content information");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkHeaderClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kHeader,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXBannerClassname, u"banner");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkFooterClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kFooter,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXContentInfoClassname, u"footer");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkComplementaryClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kComplementary,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXComplementaryClassname, u"complementary");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkMainClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kMain,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXMainContentClassname, u"main");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkNavigationClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kNavigation,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXNavigationViewClassname, u"navigation",
      ui::kAXNavigationViewClassname);
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkSearchClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kSearch,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXSearchViewClassname, u"search", ui::kAXSearchViewClassname);
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkNavigationAndSearchContainerTitle) {
  ui::AXNodeData nav;
  nav.id = 2;
  nav.role = ax::mojom::Role::kNavigation;
  nav.SetName("Primary");
  nav.SetNameFrom(ax::mojom::NameFrom::kAttribute);

  ui::AXNodeData search;
  search.id = 3;
  search.role = ax::mojom::Role::kSearch;
  search.SetName("Site search");
  search.SetNameFrom(ax::mojom::NameFrom::kRelatedElement);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {nav.id, search.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager =
      CreateManager(MakeAXTreeUpdateForTesting(root, nav, search));
  auto* nav_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
  auto* search_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(3));
  ASSERT_NE(nullptr, nav_node);
  ASSERT_NE(nullptr, search_node);

  EXPECT_STREQ(ui::kAXNavigationViewClassname, nav_node->GetClassName());
  EXPECT_EQ(u"Primary", nav_node->GetAndroidContainerTitle());
  EXPECT_STREQ(ui::kAXSearchViewClassname, search_node->GetClassName());
  EXPECT_EQ(u"Site search", search_node->GetAndroidContainerTitle());
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkRegionClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kRegion,
      features::kAccessibilityMapToNewLandmarkClassNames,
      features::kAccessibilityDeprecateLandmarkRoleDescriptions,
      ui::kAXRegionClassname, u"region");
}

TEST_F(BrowserAccessibilityAndroidTest,
       LandmarkFormClassNameAndRoleDescription) {
  ui::AXNodeData named_form;
  named_form.id = 2;
  named_form.role = ax::mojom::Role::kForm;
  named_form.SetName("Contact");

  ui::AXNodeData unnamed_form;
  unnamed_form.id = 3;
  unnamed_form.role = ax::mojom::Role::kForm;

  ui::AXNodeData empty_name_form;
  empty_name_form.id = 4;
  empty_name_form.role = ax::mojom::Role::kForm;
  empty_name_form.SetName("");

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {named_form.id, unnamed_form.id, empty_name_form.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager =
      CreateManager(MakeAXTreeUpdateForTesting(root, named_form, unnamed_form,
                                               empty_name_form));
  auto* named_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(2));
  auto* unnamed_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(3));
  auto* empty_name_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(4));
  ASSERT_NE(nullptr, named_node);
  ASSERT_NE(nullptr, unnamed_node);
  ASSERT_NE(nullptr, empty_name_node);

  {
    SCOPED_TRACE("Both flags disabled");
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        {}, {features::kAccessibilityMapToNewLandmarkClassNames,
             features::kAccessibilityDeprecateLandmarkRoleDescriptions});
    EXPECT_STREQ(ui::kAXViewClassname, named_node->GetClassName());
    EXPECT_EQ(u"", named_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, unnamed_node->GetClassName());
    EXPECT_EQ(u"", unnamed_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, empty_name_node->GetClassName());
    EXPECT_EQ(u"", empty_name_node->GetAndroidRoleDescription());
  }
  {
    SCOPED_TRACE("Only map feature enabled");
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        {features::kAccessibilityMapToNewLandmarkClassNames},
        {features::kAccessibilityDeprecateLandmarkRoleDescriptions});
    EXPECT_STREQ(ui::kAXFormClassname, named_node->GetClassName());
    EXPECT_EQ(u"", named_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, unnamed_node->GetClassName());
    EXPECT_EQ(u"", unnamed_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, empty_name_node->GetClassName());
    EXPECT_EQ(u"", empty_name_node->GetAndroidRoleDescription());
  }
  {
    SCOPED_TRACE("Both flags enabled");
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        {features::kAccessibilityMapToNewLandmarkClassNames,
         features::kAccessibilityDeprecateLandmarkRoleDescriptions},
        {});
    EXPECT_STREQ(ui::kAXFormClassname, named_node->GetClassName());
    EXPECT_EQ(u"", named_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, unnamed_node->GetClassName());
    EXPECT_EQ(u"", unnamed_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, empty_name_node->GetClassName());
    EXPECT_EQ(u"", empty_name_node->GetAndroidRoleDescription());
  }
  {
    SCOPED_TRACE("Only deprecate feature enabled");
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        {features::kAccessibilityDeprecateLandmarkRoleDescriptions},
        {features::kAccessibilityMapToNewLandmarkClassNames});
    EXPECT_STREQ(ui::kAXViewClassname, named_node->GetClassName());
    EXPECT_EQ(u"", named_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, unnamed_node->GetClassName());
    EXPECT_EQ(u"", unnamed_node->GetAndroidRoleDescription());
    EXPECT_STREQ(ui::kAXViewClassname, empty_name_node->GetClassName());
    EXPECT_EQ(u"", empty_name_node->GetAndroidRoleDescription());
  }
}

TEST_F(BrowserAccessibilityAndroidTest,
       DocumentStructureNoteClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kNote,
      features::kAccessibilityMapToNewDocumentStructureClassNames,
      features::kAccessibilityDeprecateDocumentStructureRoleDescriptions,
      ui::kAXNoteClassname, u"note");
}

TEST_F(BrowserAccessibilityAndroidTest,
       DocumentStructureTermClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kTerm,
      features::kAccessibilityMapToNewDocumentStructureClassNames,
      features::kAccessibilityDeprecateDocumentStructureRoleDescriptions,
      ui::kAXTermClassname, u"term");
}

TEST_F(BrowserAccessibilityAndroidTest,
       TextFormattingBlockquoteClassNameAndRoleDescription) {
  ExpectClassNameAndRoleDescriptionForFeatureMatrix(
      ax::mojom::Role::kBlockquote,
      features::kAccessibilityMapToNewTextFormattingClassNames,
      features::kAccessibilityDeprecateTextFormattingRoleDescriptions,
      ui::kAXBlockquoteClassname, u"blockquote");
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestHideTooltipFallbackAndLifecycleResets) {
  ui::AXNodeData button1;
  button1.id = 2;
  button1.role = ax::mojom::Role::kButton;

  ui::AXNodeData button2;
  button2.id = 3;
  button2.role = ax::mojom::Role::kButton;

  ui::AXNodeData button3;
  button3.id = 4;
  button3.role = ax::mojom::Role::kButton;

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {button1.id, button2.id, button3.id};

  RecordingActionDelegate delegate;
  TestStaticTreeDelegate static_delegate(
      MakeAXTreeUpdateForTesting(root, button1, button2, button3), &delegate);
  MockWebContentsAccessibilityHelper& wcax = static_delegate.wcax();

  int32_t root_uid = wcax.GetRootId();
  BrowserAccessibilityAndroid* root_node =
      wcax.GetAXFromUniqueIDForTesting(root_uid);
  ASSERT_NE(nullptr, root_node);
  auto get_uid = [&](ui::AXNodeID id) {
    auto* node = static_cast<BrowserAccessibilityAndroid*>(
        root_node->manager()->GetFromID(id));
    EXPECT_NE(nullptr, node);
    return node ? node->GetUniqueId() : ui::kAXAndroidInvalidViewId;
  };
  const int32_t button1_uid = get_uid(button1.id);
  const int32_t button2_uid = get_uid(button2.id);
  const int32_t button3_uid = get_uid(button3.id);

  // Invalid and untracked IDs return false without dispatching actions.
  EXPECT_FALSE(wcax.HideTooltip(ui::kAXAndroidInvalidViewId));
  EXPECT_FALSE(wcax.HideTooltip(999999));
  EXPECT_TRUE(delegate.actions().empty());

  auto remove_child = [&](std::vector<ui::AXNodeID> remaining_ids) {
    ui::AXNodeData updated_root = root;
    updated_root.child_ids = std::move(remaining_ids);
    ui::AXUpdatesAndEvents updates;
    updates.updates.resize(1);
    updates.updates[0].nodes = {updated_root};
    return root_node->manager()->OnAccessibilityEvents(updates);
  };

  // Show tooltip on `button1`, remove `button1`, and confirm `HideTooltip()`
  // falls back to the root node once and clears tracked state.
  ASSERT_TRUE(wcax.ShowTooltip(button1_uid));
  delegate.clear_actions();
  ASSERT_TRUE(remove_child({button2.id, button3.id}));
  ASSERT_EQ(nullptr, wcax.GetAXFromUniqueIDForTesting(button1_uid));
  EXPECT_TRUE(wcax.HideTooltip(button1_uid));
  ASSERT_EQ(1u, delegate.actions().size());
  EXPECT_EQ(ax::mojom::Action::kHideTooltip, delegate.actions()[0].action);
  EXPECT_EQ(root.id, delegate.actions()[0].target_node_id);

  delegate.clear_actions();
  EXPECT_FALSE(wcax.HideTooltip(button1_uid));
  EXPECT_TRUE(delegate.actions().empty());

  // `HandleNavigate()` clears tracked tooltip state.
  ASSERT_TRUE(wcax.ShowTooltip(button2_uid));
  wcax.CallBaseHandleNavigate(root_uid);
  delegate.clear_actions();
  ASSERT_TRUE(remove_child({button3.id}));
  ASSERT_EQ(nullptr, wcax.GetAXFromUniqueIDForTesting(button2_uid));
  EXPECT_FALSE(wcax.HideTooltip(button2_uid));
  EXPECT_TRUE(delegate.actions().empty());

  // `UpdateBrowserAccessibilityManager()` clears tracked tooltip state.
  ASSERT_TRUE(wcax.ShowTooltip(button3_uid));
  wcax.UpdateBrowserAccessibilityManager();
  delegate.clear_actions();
  ASSERT_TRUE(remove_child({}));
  ASSERT_EQ(nullptr, wcax.GetAXFromUniqueIDForTesting(button3_uid));
  EXPECT_FALSE(wcax.HideTooltip(button3_uid));
  EXPECT_TRUE(delegate.actions().empty());
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestCanFireEventsReturnsFalseForIgnoredNodes) {
  testing::NiceMock<MockWebContentsAccessibilityHelper> wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&wcax);

  ui::AXNodeData ignored_menu;
  ignored_menu.id = 2;
  ignored_menu.role = ax::mojom::Role::kMenu;
  ignored_menu.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData button;
  button.id = 3;
  button.role = ax::mojom::Role::kButton;

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {ignored_menu.id, button.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, ignored_menu, button),
          node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());

  ui::BrowserAccessibility* ignored_menu_node =
      manager->GetFromID(ignored_menu.id);
  ASSERT_NE(nullptr, ignored_menu_node);
  ui::BrowserAccessibility* button_node = manager->GetFromID(button.id);
  ASSERT_NE(nullptr, button_node);
  EXPECT_FALSE(ignored_menu_node->CanFireEvents());
  EXPECT_TRUE(button_node->CanFireEvents());

  // Direct `FireGeneratedEvent()` calls (such as `OnNodeWillBeDeleted()` on an
  // ignored menu) bypass `CanFireEvents()` and must safely return early.
  EXPECT_CALL(wcax, HandleContentChanged(testing::_, testing::_)).Times(0);
  manager->FireGeneratedEvent(ui::AXEventGenerator::Event::MENU_POPUP_END,
                              manager->ax_tree()->GetFromId(ignored_menu.id));
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestActiveDescendantChangedFallsBackWhenIgnoredOrInvisible) {
  testing::NiceMock<MockEventOrderWebContentsAccessibility> wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&wcax);

  ui::AXNodeData ignored_option;
  ignored_option.id = 3;
  ignored_option.role = ax::mojom::Role::kListBoxOption;
  ignored_option.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData invisible_option;
  invisible_option.id = 4;
  invisible_option.role = ax::mojom::Role::kListBoxOption;
  invisible_option.AddState(ax::mojom::State::kInvisible);

  ui::AXNodeData listbox;
  listbox.id = 2;
  listbox.role = ax::mojom::Role::kListBox;
  listbox.child_ids = {ignored_option.id, invisible_option.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {listbox.id};

  ui::AXTreeUpdate initial_update = MakeAXTreeUpdateForTesting(
      root, listbox, ignored_option, invisible_option);
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(initial_update,
                                                 node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());
  auto* listbox_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(listbox.id));
  ASSERT_NE(nullptr, listbox_node);
  int32_t listbox_uid = listbox_node->GetUniqueId();

  auto update_active_descendant = [&](ui::AXNodeID active_id,
                                      ui::AXNodeID focus_id) {
    ui::AXNodeData updated = listbox;
    updated.AddIntAttribute(ax::mojom::IntAttribute::kActivedescendantId,
                            active_id);
    ui::AXUpdatesAndEvents updates_and_events;
    updates_and_events.updates.resize(1);
    updates_and_events.updates[0].has_tree_data = true;
    updates_and_events.updates[0].tree_data = manager->GetTreeData();
    updates_and_events.updates[0].tree_data.focus_id = focus_id;
    updates_and_events.updates[0].nodes = {updated};
    return manager->OnAccessibilityEvents(updates_and_events);
  };

  // Ignored active descendant -> falls back to `listbox_uid`.
  EXPECT_CALL(wcax, HandleActiveDescendantChanged(listbox_uid)).Times(1);
  ASSERT_TRUE(update_active_descendant(ignored_option.id, listbox.id));
  testing::Mock::VerifyAndClearExpectations(&wcax);

  // Invisible active descendant -> falls back to `listbox_uid`.
  EXPECT_CALL(wcax, HandleActiveDescendantChanged(listbox_uid)).Times(1);
  ASSERT_TRUE(update_active_descendant(invisible_option.id, listbox.id));
  testing::Mock::VerifyAndClearExpectations(&wcax);

  // Focused-and-ignored active descendant (`IsInvisibleOrIgnored()` returns
  // false for `focus_id`) -> still falls back to `listbox_uid`.
  EXPECT_CALL(wcax, HandleActiveDescendantChanged(listbox_uid)).Times(1);
  ASSERT_TRUE(update_active_descendant(ignored_option.id, ignored_option.id));
  ui::BrowserAccessibility* ignored_node =
      manager->GetFromID(ignored_option.id);
  ASSERT_NE(nullptr, ignored_node);
  EXPECT_TRUE(ignored_node->IsIgnored());
  EXPECT_FALSE(ignored_node->IsInvisibleOrIgnored());
  testing::Mock::VerifyAndClearExpectations(&wcax);
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestActiveDescendantChangedFallsBackForComboBoxSelectLeafChild) {
  testing::NiceMock<MockEventOrderWebContentsAccessibility> wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&wcax);

  ui::AXNodeData option;
  option.id = 4;
  option.role = ax::mojom::Role::kMenuListOption;

  ui::AXNodeData popup;
  popup.id = 3;
  popup.role = ax::mojom::Role::kMenuListPopup;
  popup.child_ids = {option.id};
  popup.AddIntAttribute(ax::mojom::IntAttribute::kActivedescendantId,
                        option.id);

  ui::AXNodeData combobox;
  combobox.id = 2;
  combobox.role = ax::mojom::Role::kComboBoxSelect;
  combobox.child_ids = {popup.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {combobox.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, combobox, popup, option),
          node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());

  auto* combobox_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(combobox.id));
  auto* option_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(option.id));
  ASSERT_NE(nullptr, combobox_node);
  ASSERT_NE(nullptr, option_node);
  ASSERT_TRUE(combobox_node->IsLeaf());
  ASSERT_FALSE(option_node->CanFireEvents());
  ASSERT_EQ(option_node, manager->GetActiveDescendant(combobox_node));

  const int32_t combobox_uid = combobox_node->GetUniqueId();
  EXPECT_CALL(wcax, HandleActiveDescendantChanged(combobox_uid)).Times(1);
  manager->FireGeneratedEvent(
      ui::AXEventGenerator::Event::ACTIVE_DESCENDANT_CHANGED,
      manager->ax_tree()->GetFromId(combobox.id));
}

TEST_F(BrowserAccessibilityAndroidTest,
       TestSortChangedOnlyFiresForTableHeader) {
  class MockSortWebContentsAccessibility
      : public MockWebContentsAccessibilityHelper {
   public:
    MOCK_METHOD(void,
                HandleSortDirectionChanged,
                (int32_t unique_id),
                (override));
  };

  testing::NiceMock<MockSortWebContentsAccessibility> wcax;
  ui::TestAXPlatformTreeManagerDelegate delegate;
  delegate.SetWebContentsAccessibility(&wcax);

  ui::AXNodeData header;
  header.id = 2;
  header.role = ax::mojom::Role::kColumnHeader;

  ui::AXNodeData nested_header;
  nested_header.id = 4;
  nested_header.role = ax::mojom::Role::kColumnHeader;

  ui::AXNodeData button;
  button.id = 3;
  button.role = ax::mojom::Role::kButton;
  button.child_ids = {nested_header.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {header.id, button.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      BrowserAccessibilityManagerAndroid::Create(
          MakeAXTreeUpdateForTesting(root, header, button, nested_header),
          node_id_delegate_, &delegate));
  ASSERT_NE(nullptr, manager.get());
  auto* header_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(header.id));
  auto* button_node =
      static_cast<BrowserAccessibilityAndroid*>(manager->GetFromID(button.id));
  auto* nested_header_node = static_cast<BrowserAccessibilityAndroid*>(
      manager->GetFromID(nested_header.id));
  ASSERT_NE(nullptr, header_node);
  ASSERT_NE(nullptr, button_node);
  ASSERT_NE(nullptr, nested_header_node);
  ASSERT_TRUE(button_node->IsLeaf());

  const int32_t header_uid = header_node->GetUniqueId();
  const int32_t button_uid = button_node->GetUniqueId();
  const int32_t nested_header_uid = nested_header_node->GetUniqueId();
  EXPECT_CALL(wcax, HandleSortDirectionChanged(header_uid)).Times(1);
  EXPECT_CALL(wcax, HandleSortDirectionChanged(button_uid)).Times(0);
  EXPECT_CALL(wcax, HandleSortDirectionChanged(nested_header_uid)).Times(0);

  ui::AXNodeData updated_header = header;
  updated_header.AddIntAttribute(
      ax::mojom::IntAttribute::kSortDirection,
      static_cast<int32_t>(ax::mojom::SortDirection::kAscending));
  ui::AXNodeData updated_nested = nested_header;
  updated_nested.AddIntAttribute(
      ax::mojom::IntAttribute::kSortDirection,
      static_cast<int32_t>(ax::mojom::SortDirection::kAscending));
  ui::AXUpdatesAndEvents updates_and_events;
  updates_and_events.updates.resize(1);
  updates_and_events.updates[0].nodes = {updated_header, updated_nested};
  ASSERT_TRUE(manager->OnAccessibilityEvents(updates_and_events));
}

}  // namespace content
