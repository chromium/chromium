// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/browser_accessibility_manager.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_tree_observer.h"
#include "ui/accessibility/platform/ax_platform_tree_manager.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#if BUILDFLAG(IS_WIN)
#include "ui/accessibility/platform/browser_accessibility_win.h"
#endif
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_common.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/accessibility/platform/test_ax_node_id_delegate.h"
#include "ui/accessibility/platform/test_ax_platform_tree_manager_delegate.h"
#include "ui/accessibility/test_ax_tree_update.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/accessibility/browser_accessibility_android.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#endif

namespace content {

namespace {

struct FiredGeneratedEvent {
  ui::AXEventGenerator::Event event_type;
  ui::AXNodeID node_id;
};

#if !BUILDFLAG(IS_ANDROID)
gfx::AcceleratedWidget MakeAcceleratedWidget(uintptr_t value) {
#if BUILDFLAG(IS_WIN)
  return reinterpret_cast<gfx::AcceleratedWidget>(value);
#else
  return static_cast<gfx::AcceleratedWidget>(value);
#endif
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
void ExpectAndroidPosition(
    const BrowserAccessibilityManagerAndroid::AndroidPosition& position,
    ui::AXNodeID expected_id,
    int expected_offset,
    ExtendedSelectionOffsetType expected_type) {
  ASSERT_NE(nullptr, position.node);
  EXPECT_EQ(expected_id, position.node->GetId());
  EXPECT_EQ(expected_offset, position.offset);
  EXPECT_EQ(expected_type, position.offset_type);
}
#endif  // BUILDFLAG(IS_ANDROID)

class CountingAXTreeObserver : public ui::AXTreeObserver {
 public:
  CountingAXTreeObserver() = default;
  ~CountingAXTreeObserver() override = default;
  CountingAXTreeObserver(const CountingAXTreeObserver&) = delete;
  CountingAXTreeObserver& operator=(const CountingAXTreeObserver&) = delete;

  int reparent_count() { return reparent_count_; }
  int update_count() { return update_count_; }
  int node_count() { return node_count_; }

 private:
  void OnNodeReparented(ui::AXTree* tree, ui::AXNode* node) override {
    ++reparent_count_;
  }

  void OnAtomicUpdateFinished(ui::AXTree* tree,
                              bool root_changed,
                              const std::vector<Change>& changes) override {
    ++update_count_;
    node_count_ += static_cast<int>(changes.size());
  }

  int reparent_count_ = 0;
  int update_count_ = 0;
  int node_count_ = 0;
};

class TestAXPlatformTreeManager : public ui::AXPlatformTreeManager {
 public:
  explicit TestAXPlatformTreeManager(const ui::AXTreeUpdate& initial_tree)
      : ui::AXPlatformTreeManager(std::make_unique<ui::AXTree>(initial_tree)) {}
  ~TestAXPlatformTreeManager() override = default;

  ui::AXPlatformNode* GetPlatformNodeFromTree(
      ui::AXNodeID node_id) const override {
    return nullptr;
  }
  ui::AXPlatformNode* GetPlatformNodeFromTree(
      const ui::AXNode& node) const override {
    return nullptr;
  }
  ui::AXPlatformNodeDelegate* RootDelegate() const override { return nullptr; }
};

ui::BrowserAccessibilityManager* CreateBrowserAccessibilityManager(
    const ui::AXTreeUpdate& initial_tree,
    ui::AXNodeIdDelegate& node_id_delegate,
    ui::AXPlatformTreeManagerDelegate* delegate) {
#if BUILDFLAG(IS_ANDROID)
  return content::BrowserAccessibilityManagerAndroid::Create(
      initial_tree, node_id_delegate, delegate);
#else
  return ui::BrowserAccessibilityManager::Create(initial_tree, node_id_delegate,
                                                 delegate);
#endif
}

// Records the last action passed to `AccessibilityPerformAction()`.
class RecordingAXPlatformTreeManagerDelegate
    : public ui::TestAXPlatformTreeManagerDelegate {
 public:
  void AccessibilityPerformAction(const ui::AXActionData& data) override {
    last_action_data_ = data;
  }

  const std::optional<ui::AXActionData>& last_action_data() const {
    return last_action_data_;
  }

 private:
  std::optional<ui::AXActionData> last_action_data_;
};

class ConfigurableDelegate : public ui::TestAXPlatformTreeManagerDelegate {
 public:
  bool CanFireAccessibilityEvents() const override { return can_fire_events_; }
  bool AccessibilityViewHasFocus() override { return has_focus_; }

  bool can_fire_events_ = true;
  bool has_focus_ = false;
};

class TestBrowserAccessibility : public ui::BrowserAccessibility {
 public:
  explicit TestBrowserAccessibility(ui::AXNode* node)
      : ui::BrowserAccessibility(node) {}
};

class RecordingSourceEventBrowserAccessibilityManager
    : public ui::BrowserAccessibilityManager {
 public:
  static std::unique_ptr<RecordingSourceEventBrowserAccessibilityManager>
  Create(const ui::AXTreeUpdate& initial_tree,
         ui::AXNodeIdDelegate& node_id_delegate,
         ui::AXPlatformTreeManagerDelegate* delegate) {
    auto manager =
        base::WrapUnique(new RecordingSourceEventBrowserAccessibilityManager(
            node_id_delegate, delegate));
    manager->Initialize(initial_tree);
    return manager;
  }

  ~RecordingSourceEventBrowserAccessibilityManager() override = default;

  void FireSourceEvent(ax::mojom::Event event_type,
                       ui::BrowserAccessibility* node,
                       int action_request_id) override {
    source_events_.push_back(event_type);
    ui::BrowserAccessibilityManager::FireSourceEvent(event_type, node,
                                                     action_request_id);
    if (on_source_event_) {
      on_source_event_.Run(event_type);
    }
  }

  void FireFocusEvent(ui::AXNode* node) override {
    ++focus_event_count_;
    ui::BrowserAccessibilityManager::FireFocusEvent(node);
  }

  void SetOnSourceEventCallback(
      base::RepeatingCallback<void(ax::mojom::Event)> callback) {
    on_source_event_ = std::move(callback);
  }

  size_t CountSourceEvent(ax::mojom::Event event_type) const {
    return static_cast<size_t>(std::ranges::count(source_events_, event_type));
  }
  const std::vector<ax::mojom::Event>& source_events() const {
    return source_events_;
  }
  size_t focus_event_count() const { return focus_event_count_; }

 protected:
  std::unique_ptr<ui::BrowserAccessibility> CreateBrowserAccessibility(
      ui::AXNode* node) override {
    return std::make_unique<TestBrowserAccessibility>(node);
  }

 private:
  RecordingSourceEventBrowserAccessibilityManager(
      ui::AXNodeIdDelegate& node_id_delegate,
      ui::AXPlatformTreeManagerDelegate* delegate)
      : ui::BrowserAccessibilityManager(node_id_delegate, delegate) {}

  std::vector<ax::mojom::Event> source_events_;
  size_t focus_event_count_ = 0;
  base::RepeatingCallback<void(ax::mojom::Event)> on_source_event_;
};

ui::AXTreeUpdate MakeDocWithIframes(
    size_t iframe_count,
    ui::AXTreeID parent_tree_id = ui::AXTreeIDUnknown()) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  std::vector<ui::AXNodeData> nodes;
  nodes.reserve(1 + iframe_count);
  for (size_t i = 0; i < iframe_count; ++i) {
    root.child_ids.push_back(static_cast<ui::AXNodeID>(2 + i));
  }
  nodes.push_back(std::move(root));
  for (size_t i = 0; i < iframe_count; ++i) {
    ui::AXNodeData iframe;
    iframe.id = static_cast<ui::AXNodeID>(2 + i);
    iframe.role = ax::mojom::Role::kIframe;
    nodes.push_back(std::move(iframe));
  }
  ui::AXTreeUpdate update;
  update.root_id = 1;
  update.has_tree_data = true;
  update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
  update.tree_data.parent_tree_id = parent_tree_id;
  update.nodes = std::move(nodes);
  return update;
}

void ExposeChildTrees(
    ui::BrowserAccessibilityManager& parent,
    std::initializer_list<std::pair<ui::AXNodeID, ui::AXTreeID>> links) {
  ui::AXTreeUpdate update;
  for (const auto& [host_id, child_tree_id] : links) {
    ui::AXNodeData host;
    host.id = host_id;
    host.role = ax::mojom::Role::kIframe;
    host.AddChildTreeId(child_tree_id);
    update.nodes.push_back(std::move(host));
  }
  ui::AXUpdatesAndEvents bundle;
  bundle.ax_tree_id = parent.GetTreeID();
  bundle.updates.push_back(std::move(update));
  ASSERT_TRUE(parent.OnAccessibilityEvents(bundle));
}

void ExposeChildTree(ui::BrowserAccessibilityManager& parent,
                     ui::AXNodeID host_id,
                     const ui::AXTreeID& child_tree_id) {
  ExposeChildTrees(parent, {{host_id, child_tree_id}});
}

void SendTreeEvents(ui::BrowserAccessibilityManager& manager,
                    std::initializer_list<ax::mojom::Event> events,
                    bool set_loaded = false) {
  ui::AXUpdatesAndEvents bundle;
  bundle.ax_tree_id = manager.GetTreeID();
  if (set_loaded) {
    ui::AXTreeUpdate update;
    update.has_tree_data = true;
    update.tree_data = manager.GetTreeData();
    update.tree_data.loaded = true;
    bundle.updates.push_back(std::move(update));
  }
  for (ax::mojom::Event event : events) {
    bundle.events.emplace_back(1, event);
  }
  ASSERT_TRUE(manager.OnAccessibilityEvents(bundle));
}

}  // anonymous namespace

class BrowserAccessibilityManagerTest : public testing::Test {
 public:
  BrowserAccessibilityManagerTest() = default;

  BrowserAccessibilityManagerTest(const BrowserAccessibilityManagerTest&) =
      delete;
  BrowserAccessibilityManagerTest& operator=(
      const BrowserAccessibilityManagerTest&) = delete;

  ~BrowserAccessibilityManagerTest() override = default;

 protected:
  void SetUp() override;

  std::unique_ptr<ui::TestAXPlatformTreeManagerDelegate>
      test_browser_accessibility_delegate_;
  ui::TestAXNodeIdDelegate node_id_delegate_;
  const content::BrowserTaskEnvironment task_environment_;
};

void BrowserAccessibilityManagerTest::SetUp() {
  testing::Test::SetUp();
  test_browser_accessibility_delegate_ =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
}

TEST_F(BrowserAccessibilityManagerTest, TestErrorOnCreateIsFatal) {
  // Test that BrowserAccessibilityManager raises a fatal error
  // (which will crash the renderer) if the same id is used in
  // two places in the tree.

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(2);
  root.child_ids.push_back(2);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager;
  EXPECT_DEATH_IF_SUPPORTED(
      manager.reset(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root), node_id_delegate_,
          test_browser_accessibility_delegate_.get())),
      "Node 1 has 1 duplicate child ids");
}

TEST_F(BrowserAccessibilityManagerTest, TestErrorOnUpdate) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  ui::AXNodeData node2;
  node2.id = 2;
  root.child_ids.push_back(2);

  ui::AXNodeData node3;
  node3.id = 3;
  root.child_ids.push_back(3);

  ui::AXNodeData node4;
  node4.id = 4;
  node3.child_ids.push_back(4);

  ui::AXNodeData node5;
  node5.id = 5;
  root.child_ids.push_back(5);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, node2, node3, node4, node5),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  // node4 has two child ids now.
  node4.child_ids.push_back(5);
  node4.child_ids.push_back(5);
  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(node4, node5);
  update.tree_data.tree_id = manager->GetTreeID();
  ui::AXUpdatesAndEvents events;
  events.updates = {update};

#if AX_FAIL_FAST_BUILD()
  // Update errors are fatal in AX_FAIL_FAST_BUILD builds.
  EXPECT_DEATH_IF_SUPPORTED(manager->OnAccessibilityEvents(events),
                            "Node 4 has 1 duplicate child ids");
#else
  ASSERT_FALSE(manager->OnAccessibilityEvents(events));
#endif
}

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, BoundsForRange) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("Hello, world.");
  static_text.relative_bounds.bounds = gfx::RectF(100, 100, 29, 18);
  root.child_ids.push_back(2);

  ui::AXNodeData inline_text1;
  inline_text1.id = 3;
  inline_text1.role = ax::mojom::Role::kInlineTextBox;
  inline_text1.SetName("Hello, ");
  inline_text1.relative_bounds.bounds = gfx::RectF(100, 100, 29, 9);
  inline_text1.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets1;
  character_offsets1.push_back(6);   // 0
  character_offsets1.push_back(11);  // 1
  character_offsets1.push_back(16);  // 2
  character_offsets1.push_back(21);  // 3
  character_offsets1.push_back(26);  // 4
  character_offsets1.push_back(29);  // 5
  character_offsets1.push_back(29);  // 6 (note that the space has no width)
  inline_text1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets1);
  static_text.child_ids.push_back(3);

  ui::AXNodeData inline_text2;
  inline_text2.id = 4;
  inline_text2.role = ax::mojom::Role::kInlineTextBox;
  inline_text2.SetName("world.");
  inline_text2.relative_bounds.bounds = gfx::RectF(100, 109, 28, 9);
  inline_text2.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets2;
  character_offsets2.push_back(5);
  character_offsets2.push_back(10);
  character_offsets2.push_back(15);
  character_offsets2.push_back(20);
  character_offsets2.push_back(25);
  character_offsets2.push_back(28);
  inline_text2.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets2);
  static_text.child_ids.push_back(4);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

  EXPECT_EQ(gfx::Rect(100, 100, 6, 9).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 1, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 26, 9).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 5, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 109, 5, 9).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    7, 1, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 109, 25, 9).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    7, 5, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 29, 18).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    5, 3, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 29, 18).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 13, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Note that each child in the parent element is represented by a single
  // embedded object character and not by its text.
  // TODO(nektar): Investigate failure on Linux.
  EXPECT_EQ(gfx::Rect(100, 100, 29, 18).ToString(),
            root_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 13, ui::AXClippingBehavior::kUnclipped)
                .ToString());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

TEST_F(BrowserAccessibilityManagerTest, BoundsForRangeMultiElement) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("ABC");
  static_text.relative_bounds.bounds = gfx::RectF(0, 20, 33, 9);
  root.child_ids.push_back(2);

  ui::AXNodeData inline_text1;
  inline_text1.id = 3;
  inline_text1.role = ax::mojom::Role::kInlineTextBox;
  inline_text1.SetName("ABC");
  inline_text1.relative_bounds.bounds = gfx::RectF(0, 20, 33, 9);
  inline_text1.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets{10, 21, 33};
  inline_text1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets);
  static_text.child_ids.push_back(3);

  ui::AXNodeData static_text2;
  static_text2.id = 4;
  static_text2.role = ax::mojom::Role::kStaticText;
  static_text2.SetName("ABC");
  static_text2.relative_bounds.bounds = gfx::RectF(10, 40, 33, 9);
  root.child_ids.push_back(4);

  ui::AXNodeData inline_text2;
  inline_text2.id = 5;
  inline_text2.role = ax::mojom::Role::kInlineTextBox;
  inline_text2.SetName("ABC");
  inline_text2.relative_bounds.bounds = gfx::RectF(10, 40, 33, 9);
  inline_text2.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  inline_text2.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets);
  static_text2.child_ids.push_back(5);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     static_text2, inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);
  ui::BrowserAccessibility* static_text_accessible2 =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, static_text_accessible);

  // The first line.
  EXPECT_EQ(gfx::Rect(0, 20, 33, 9).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible, 0, *static_text_accessible, 3)
                .ToString());

  // Part of the first line.
  EXPECT_EQ(gfx::Rect(0, 20, 21, 9).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible, 0, *static_text_accessible, 2)
                .ToString());

  // Part of the first line.
  EXPECT_EQ(gfx::Rect(10, 20, 23, 9).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible, 1, *static_text_accessible, 3)
                .ToString());

  // The second line.
  EXPECT_EQ(gfx::Rect(10, 40, 33, 9).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible2, 0, *static_text_accessible2, 3)
                .ToString());

  // All of both lines.
  EXPECT_EQ(gfx::Rect(0, 20, 43, 29).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible, 0, *static_text_accessible2, 3)
                .ToString());

  // Part of both lines.
  EXPECT_EQ(gfx::Rect(10, 20, 23, 29).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible, 2, *static_text_accessible2, 1)
                .ToString());

  // Part of both lines in reverse order.
  EXPECT_EQ(gfx::Rect(10, 20, 23, 29).ToString(),
            manager
                ->GetRootFrameInnerTextRangeBoundsRect(
                    *static_text_accessible2, 1, *static_text_accessible, 2)
                .ToString());
}

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, BoundsForRangeBiDi) {
  // In this example, we assume that the string "123abc" is rendered with
  // "123" going left-to-right and "abc" going right-to-left. In other
  // words, on-screen it would look like "123cba". This is possible to
  // achieve if the source string had unicode control characters
  // to switch directions. This test doesn't worry about how, though - it just
  // tests that if something like that were to occur,
  // GetRootFrameRangeBoundsRect returns the correct bounds for different
  // ranges.

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("123abc");
  static_text.relative_bounds.bounds = gfx::RectF(100, 100, 60, 20);
  root.child_ids.push_back(2);

  ui::AXNodeData inline_text1;
  inline_text1.id = 3;
  inline_text1.role = ax::mojom::Role::kInlineTextBox;
  inline_text1.SetName("123");
  inline_text1.relative_bounds.bounds = gfx::RectF(100, 100, 30, 20);
  inline_text1.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets1;
  character_offsets1.push_back(10);  // 0
  character_offsets1.push_back(20);  // 1
  character_offsets1.push_back(30);  // 2
  inline_text1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets1);
  static_text.child_ids.push_back(3);

  ui::AXNodeData inline_text2;
  inline_text2.id = 4;
  inline_text2.role = ax::mojom::Role::kInlineTextBox;
  inline_text2.SetName("abc");
  inline_text2.relative_bounds.bounds = gfx::RectF(130, 100, 30, 20);
  inline_text2.SetTextDirection(ax::mojom::WritingDirection::kRtl);
  std::vector<int32_t> character_offsets2;
  character_offsets2.push_back(10);
  character_offsets2.push_back(20);
  character_offsets2.push_back(30);
  inline_text2.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets2);
  static_text.child_ids.push_back(4);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

  EXPECT_EQ(gfx::Rect(100, 100, 60, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 6, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 10, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 1, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 30, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 3, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(150, 100, 10, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    3, 1, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(130, 100, 30, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    3, 3, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // This range is only two characters, but because of the direction switch
  // the bounds are as wide as four characters.
  EXPECT_EQ(gfx::Rect(120, 100, 40, 20).ToString(),
            static_text_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    2, 2, ui::AXClippingBehavior::kUnclipped)
                .ToString());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, BoundsForRangeScrolledWindow) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddIntAttribute(ax::mojom::IntAttribute::kScrollX, 25);
  root.AddIntAttribute(ax::mojom::IntAttribute::kScrollY, 50);
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("ABC");
  static_text.relative_bounds.bounds = gfx::RectF(100, 100, 16, 9);
  root.child_ids.push_back(2);

  ui::AXNodeData inline_text;
  inline_text.id = 3;
  inline_text.role = ax::mojom::Role::kInlineTextBox;
  inline_text.SetName("ABC");
  inline_text.relative_bounds.bounds = gfx::RectF(100, 100, 16, 9);
  inline_text.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets1;
  character_offsets1.push_back(6);   // 0
  character_offsets1.push_back(11);  // 1
  character_offsets1.push_back(16);  // 2
  inline_text.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets1);
  static_text.child_ids.push_back(3);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

  if (manager->UseRootScrollOffsetsWhenComputingBounds()) {
    EXPECT_EQ(gfx::Rect(75, 50, 16, 9).ToString(),
              static_text_accessible
                  ->GetRootFrameHypertextRangeBoundsRect(
                      0, 3, ui::AXClippingBehavior::kUnclipped)
                  .ToString());
  } else {
    EXPECT_EQ(gfx::Rect(100, 100, 16, 9).ToString(),
              static_text_accessible
                  ->GetRootFrameHypertextRangeBoundsRect(
                      0, 3, ui::AXClippingBehavior::kUnclipped)
                  .ToString());
  }
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, BoundsForRangeOnParentElement) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(2);
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData div;
  div.id = 2;
  div.role = ax::mojom::Role::kGenericContainer;
  div.relative_bounds.bounds = gfx::RectF(100, 100, 100, 20);
  div.child_ids.push_back(3);
  div.child_ids.push_back(4);
  div.child_ids.push_back(5);

  ui::AXNodeData static_text1;
  static_text1.id = 3;
  static_text1.role = ax::mojom::Role::kStaticText;
  static_text1.SetName("AB");
  static_text1.relative_bounds.bounds = gfx::RectF(100, 100, 40, 20);
  static_text1.child_ids.push_back(6);

  ui::AXNodeData img;
  img.id = 4;
  img.role = ax::mojom::Role::kImage;
  img.SetName("Test image");
  img.relative_bounds.bounds = gfx::RectF(140, 100, 20, 20);

  ui::AXNodeData static_text2;
  static_text2.id = 5;
  static_text2.role = ax::mojom::Role::kStaticText;
  static_text2.SetName("CD");
  static_text2.relative_bounds.bounds = gfx::RectF(160, 100, 40, 20);
  static_text2.child_ids.push_back(7);

  ui::AXNodeData inline_text1;
  inline_text1.id = 6;
  inline_text1.role = ax::mojom::Role::kInlineTextBox;
  inline_text1.SetName("AB");
  inline_text1.relative_bounds.bounds = gfx::RectF(100, 100, 40, 20);
  inline_text1.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets1;
  character_offsets1.push_back(20);  // 0
  character_offsets1.push_back(40);  // 1
  inline_text1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets1);

  ui::AXNodeData inline_text2;
  inline_text2.id = 7;
  inline_text2.role = ax::mojom::Role::kInlineTextBox;
  inline_text2.SetName("CD");
  inline_text2.relative_bounds.bounds = gfx::RectF(160, 100, 40, 20);
  inline_text2.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  std::vector<int32_t> character_offsets2;
  character_offsets2.push_back(20);  // 0
  character_offsets2.push_back(40);  // 1
  inline_text2.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, character_offsets2);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, div, static_text1, img, static_text2,
                                     inline_text1, inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* div_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, div_accessible);

  EXPECT_EQ(gfx::Rect(100, 100, 20, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 1, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 40, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 2, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 80, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 4, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(120, 100, 60, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    1, 3, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(120, 100, 80, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    1, 4, ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 100, 20).ToString(),
            div_accessible
                ->GetRootFrameHypertextRangeBoundsRect(
                    0, 5, ui::AXClippingBehavior::kUnclipped)
                .ToString());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

TEST_F(BrowserAccessibilityManagerTest, TestNextPreviousInTreeOrder) {
  ui::TestAXTreeUpdate update(std::string(R"HTML(
    ++1 kRootWebArea
    ++++2 kUnknown
    ++++3 kUnknown
    ++++++4 kUnknown
    ++++5 kUnknown
  )HTML"));

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_EQ(3U, root_accessible->PlatformChildCount());
  ui::BrowserAccessibility* node2_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, node2_accessible);
  ui::BrowserAccessibility* node3_accessible =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, node3_accessible);
  ASSERT_EQ(1U, node3_accessible->PlatformChildCount());
  ui::BrowserAccessibility* node4_accessible =
      node3_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, node4_accessible);
  ui::BrowserAccessibility* node5_accessible =
      root_accessible->PlatformGetChild(2);
  ASSERT_NE(nullptr, node5_accessible);

  EXPECT_EQ(nullptr, manager->NextInTreeOrder(nullptr));
  EXPECT_EQ(node2_accessible, manager->NextInTreeOrder(root_accessible));
  EXPECT_EQ(node3_accessible, manager->NextInTreeOrder(node2_accessible));
  EXPECT_EQ(node4_accessible, manager->NextInTreeOrder(node3_accessible));
  EXPECT_EQ(node5_accessible, manager->NextInTreeOrder(node4_accessible));
  EXPECT_EQ(nullptr, manager->NextInTreeOrder(node5_accessible));

  EXPECT_EQ(nullptr, manager->PreviousInTreeOrder(nullptr, false));
  EXPECT_EQ(node4_accessible,
            manager->PreviousInTreeOrder(node5_accessible, false));
  EXPECT_EQ(node3_accessible,
            manager->PreviousInTreeOrder(node4_accessible, false));
  EXPECT_EQ(node2_accessible,
            manager->PreviousInTreeOrder(node3_accessible, false));
  EXPECT_EQ(root_accessible,
            manager->PreviousInTreeOrder(node2_accessible, false));
  EXPECT_EQ(nullptr, manager->PreviousInTreeOrder(root_accessible, false));

  EXPECT_EQ(nullptr, manager->PreviousInTreeOrder(nullptr, true));
  EXPECT_EQ(node4_accessible,
            manager->PreviousInTreeOrder(node5_accessible, true));
  EXPECT_EQ(node3_accessible,
            manager->PreviousInTreeOrder(node4_accessible, true));
  EXPECT_EQ(node2_accessible,
            manager->PreviousInTreeOrder(node3_accessible, true));
  EXPECT_EQ(root_accessible,
            manager->PreviousInTreeOrder(node2_accessible, true));
  EXPECT_EQ(node5_accessible,
            manager->PreviousInTreeOrder(root_accessible, true));

  EXPECT_EQ(ax::mojom::TreeOrder::kEqual,
            ui::BrowserAccessibilityManager::CompareNodes(*root_accessible,
                                                          *root_accessible));

  EXPECT_EQ(ax::mojom::TreeOrder::kBefore,
            ui::BrowserAccessibilityManager::CompareNodes(*node2_accessible,
                                                          *node3_accessible));
  EXPECT_EQ(ax::mojom::TreeOrder::kAfter,
            ui::BrowserAccessibilityManager::CompareNodes(*node3_accessible,
                                                          *node2_accessible));

  EXPECT_EQ(ax::mojom::TreeOrder::kBefore,
            ui::BrowserAccessibilityManager::CompareNodes(*node2_accessible,
                                                          *node4_accessible));
  EXPECT_EQ(ax::mojom::TreeOrder::kAfter,
            ui::BrowserAccessibilityManager::CompareNodes(*node4_accessible,
                                                          *node2_accessible));

  EXPECT_EQ(ax::mojom::TreeOrder::kBefore,
            ui::BrowserAccessibilityManager::CompareNodes(*node3_accessible,
                                                          *node4_accessible));
  EXPECT_EQ(ax::mojom::TreeOrder::kAfter,
            ui::BrowserAccessibilityManager::CompareNodes(*node4_accessible,
                                                          *node3_accessible));

  EXPECT_EQ(ax::mojom::TreeOrder::kBefore,
            ui::BrowserAccessibilityManager::CompareNodes(*root_accessible,
                                                          *node2_accessible));
  EXPECT_EQ(ax::mojom::TreeOrder::kAfter,
            ui::BrowserAccessibilityManager::CompareNodes(*node2_accessible,
                                                          *root_accessible));
}

TEST_F(BrowserAccessibilityManagerTest, TestNextNonDescendantInTreeOrder) {
  ui::TestAXTreeUpdate update(std::string(R"HTML(
    ++1 kRootWebArea
    ++++2 kUnknown
    ++++3 kUnknown
    ++++++4 kUnknown
    ++++5 kUnknown
  )HTML"));

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_EQ(3U, root_accessible->PlatformChildCount());
  ui::BrowserAccessibility* node2_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, node2_accessible);
  ui::BrowserAccessibility* node3_accessible =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, node3_accessible);
  ASSERT_EQ(1U, node3_accessible->PlatformChildCount());
  ui::BrowserAccessibility* node4_accessible =
      node3_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, node4_accessible);
  ui::BrowserAccessibility* node5_accessible =
      root_accessible->PlatformGetChild(2);
  ASSERT_NE(nullptr, node5_accessible);

  EXPECT_EQ(nullptr, manager->NextNonDescendantInTreeOrder(nullptr));
  EXPECT_EQ(node2_accessible, manager->NextInTreeOrder(root_accessible));
  EXPECT_EQ(node3_accessible,
            manager->NextNonDescendantInTreeOrder(node2_accessible));
  EXPECT_EQ(node5_accessible,
            manager->NextNonDescendantInTreeOrder(node3_accessible));
  EXPECT_EQ(nullptr, manager->NextNonDescendantInTreeOrder(node5_accessible));
}

TEST_F(BrowserAccessibilityManagerTest, TestNextPreviousTextOnlyObject) {
  ui::TestAXTreeUpdate update(std::string(R"HTML(
    ++1 kRootWebArea
    ++++2 kUnknown
    ++++3 kStaticText
    ++++4 kUnknown
    ++++++5 kStaticText
    ++++++6 kUnknown
    ++++++7 kStaticText
    ++++8 kGenericContainer
    ++++++9 kLineBreak
    ++++++10 kLink
  )HTML"));

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_EQ(4U, root_accessible->PlatformChildCount());
  ui::BrowserAccessibility* node2_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, node2_accessible);
  ui::BrowserAccessibility* text1_accessible =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, text1_accessible);
  ui::BrowserAccessibility* node3_accessible =
      root_accessible->PlatformGetChild(2);
  ASSERT_NE(nullptr, node3_accessible);
  ASSERT_EQ(3U, node3_accessible->PlatformChildCount());
  ui::BrowserAccessibility* text2_accessible =
      node3_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, text2_accessible);
  ui::BrowserAccessibility* node4_accessible =
      node3_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, node4_accessible);
  ui::BrowserAccessibility* text3_accessible =
      node3_accessible->PlatformGetChild(2);
  ASSERT_NE(nullptr, text3_accessible);
  ui::BrowserAccessibility* node5_accessible =
      root_accessible->PlatformGetChild(3);
  ASSERT_NE(nullptr, node5_accessible);
  ASSERT_EQ(2U, node5_accessible->PlatformChildCount());
  ui::BrowserAccessibility* text4_accessible =
      node5_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, text4_accessible);

  EXPECT_EQ(nullptr, manager->NextTextOnlyObject(nullptr));
  EXPECT_EQ(text1_accessible, manager->NextTextOnlyObject(root_accessible));
  EXPECT_EQ(text1_accessible, manager->NextTextOnlyObject(node2_accessible));
  EXPECT_EQ(text2_accessible, manager->NextTextOnlyObject(text1_accessible));
  EXPECT_EQ(text2_accessible, manager->NextTextOnlyObject(node3_accessible));
  EXPECT_EQ(text3_accessible, manager->NextTextOnlyObject(text2_accessible));
  EXPECT_EQ(text3_accessible, manager->NextTextOnlyObject(node4_accessible));
  EXPECT_EQ(text4_accessible, manager->NextTextOnlyObject(text3_accessible));
  EXPECT_EQ(text4_accessible, manager->NextTextOnlyObject(node5_accessible));
  EXPECT_EQ(nullptr, manager->NextTextOnlyObject(text4_accessible));

  EXPECT_EQ(nullptr, manager->PreviousTextOnlyObject(nullptr));
  EXPECT_EQ(text3_accessible,
            manager->PreviousTextOnlyObject(text4_accessible));
  EXPECT_EQ(text3_accessible,
            manager->PreviousTextOnlyObject(node5_accessible));
  EXPECT_EQ(text2_accessible,
            manager->PreviousTextOnlyObject(text3_accessible));
  EXPECT_EQ(text2_accessible,
            manager->PreviousTextOnlyObject(node4_accessible));
  EXPECT_EQ(text1_accessible,
            manager->PreviousTextOnlyObject(text2_accessible));
  EXPECT_EQ(text1_accessible,
            manager->PreviousTextOnlyObject(node3_accessible));
  EXPECT_EQ(nullptr, manager->PreviousTextOnlyObject(node2_accessible));
  EXPECT_EQ(nullptr, manager->PreviousTextOnlyObject(root_accessible));
}

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, TestFindIndicesInCommonParent) {
  ui::TestAXTreeUpdate update(std::string(R"HTML(
    ++1 kRootWebArea
    ++++2 kGenericContainer
    ++++++3 kButton
    ++++++++4 kStaticText name="Button"
    ++++++5 kLineBreak name="\n"
    ++++6 kParagraph
    ++++++7 kStaticText
    ++++++++8 kInlineTextBox name="Hello"
    ++++++++9 kInlineTextBox name="world."
  )HTML"));

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_EQ(2U, root_accessible->PlatformChildCount());
  ui::BrowserAccessibility* div_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, div_accessible);
  ASSERT_EQ(2U, div_accessible->PlatformChildCount());
  ui::BrowserAccessibility* button_accessible =
      div_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, button_accessible);
  ASSERT_EQ(0U, button_accessible->PlatformChildCount());
  ASSERT_EQ(1U, button_accessible->InternalChildCount());

  ui::BrowserAccessibility* button_text_accessible =
      button_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, button_text_accessible);
  ui::BrowserAccessibility* line_break_accessible =
      div_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, line_break_accessible);
  ui::BrowserAccessibility* paragraph_accessible =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, paragraph_accessible);
  ui::BrowserAccessibility* paragraph_text_accessible =
      paragraph_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, paragraph_text_accessible);
  ASSERT_EQ(2U, paragraph_text_accessible->InternalChildCount());
  ui::BrowserAccessibility* paragraph_line1_accessible =
      paragraph_text_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, paragraph_line1_accessible);
  ui::BrowserAccessibility* paragraph_line2_accessible =
      paragraph_text_accessible->InternalGetChild(1);
  ASSERT_NE(nullptr, paragraph_line2_accessible);

  ui::BrowserAccessibility* common_parent = nullptr;
  size_t child_index1, child_index2;
  EXPECT_FALSE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *root_accessible, *root_accessible, &common_parent, &child_index1,
      &child_index2));

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *div_accessible, *paragraph_accessible, &common_parent, &child_index1,
      &child_index2));
  EXPECT_EQ(root_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(1u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *div_accessible, *paragraph_line1_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(root_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(1u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *line_break_accessible, *paragraph_text_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(root_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(1u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *button_text_accessible, *line_break_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(div_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(1u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *paragraph_accessible, *paragraph_line2_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(root_accessible, common_parent);
  EXPECT_EQ(1u, child_index1);
  EXPECT_EQ(1u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *paragraph_text_accessible, *paragraph_line1_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(paragraph_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(0u, child_index2);

  EXPECT_TRUE(ui::BrowserAccessibilityManager::FindIndicesInCommonParent(
      *paragraph_line1_accessible, *paragraph_line2_accessible, &common_parent,
      &child_index1, &child_index2));
  EXPECT_EQ(paragraph_text_accessible, common_parent);
  EXPECT_EQ(0u, child_index1);
  EXPECT_EQ(1u, child_index2);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

// This test depends on hypertext, which is only used on
// Linux and Windows.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityManagerTest, TestGetTextForRange) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  ui::AXNodeData div;
  div.id = 2;
  div.role = ax::mojom::Role::kGenericContainer;
  root.child_ids.push_back(div.id);

  ui::AXNodeData button;
  button.id = 3;
  button.role = ax::mojom::Role::kButton;
  div.child_ids.push_back(button.id);

  ui::AXNodeData button_text;
  button_text.id = 4;
  button_text.role = ax::mojom::Role::kStaticText;
  button_text.SetName("Button");
  button.child_ids.push_back(button_text.id);

  ui::AXNodeData container;
  container.id = 5;
  container.role = ax::mojom::Role::kGenericContainer;
  div.child_ids.push_back(container.id);

  ui::AXNodeData container_text;
  container_text.id = 6;
  container_text.role = ax::mojom::Role::kStaticText;
  container_text.SetName("Text");
  container.child_ids.push_back(container_text.id);

  ui::AXNodeData line_break;
  line_break.id = 7;
  line_break.role = ax::mojom::Role::kLineBreak;
  line_break.SetName("\n");
  div.child_ids.push_back(line_break.id);

  ui::AXNodeData paragraph;
  paragraph.id = 8;
  paragraph.role = ax::mojom::Role::kParagraph;
  root.child_ids.push_back(paragraph.id);

  ui::AXNodeData paragraph_text;
  paragraph_text.id = 9;
  paragraph_text.role = ax::mojom::Role::kStaticText;
  paragraph_text.SetName("Hello world.");
  paragraph.child_ids.push_back(paragraph_text.id);

  ui::AXNodeData paragraph_line1;
  paragraph_line1.id = 10;
  paragraph_line1.role = ax::mojom::Role::kInlineTextBox;
  paragraph_line1.SetName("Hello ");
  paragraph_text.child_ids.push_back(paragraph_line1.id);

  ui::AXNodeData paragraph_line2;
  paragraph_line2.id = 11;
  paragraph_line2.role = ax::mojom::Role::kInlineTextBox;
  paragraph_line2.SetName("world.");
  paragraph_text.child_ids.push_back(paragraph_line2.id);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, div, button, button_text, container,
                                     container_text, line_break, paragraph,
                                     paragraph_text, paragraph_line1,
                                     paragraph_line2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_EQ(2U, root_accessible->PlatformChildCount());
  ui::BrowserAccessibility* div_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, div_accessible);
  ASSERT_EQ(3U, div_accessible->PlatformChildCount());
  ui::BrowserAccessibility* button_accessible =
      div_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, button_accessible);
  ASSERT_EQ(0U, button_accessible->PlatformChildCount());
  ASSERT_EQ(1U, button_accessible->InternalChildCount());

  ui::BrowserAccessibility* button_text_accessible =
      button_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, button_text_accessible);
  ui::BrowserAccessibility* container_accessible =
      div_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, container_accessible);
  ui::BrowserAccessibility* container_text_accessible =
      container_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, container_text_accessible);
  ui::BrowserAccessibility* line_break_accessible =
      div_accessible->PlatformGetChild(2);
  ASSERT_NE(nullptr, line_break_accessible);
  ui::BrowserAccessibility* paragraph_accessible =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, paragraph_accessible);
  ui::BrowserAccessibility* paragraph_text_accessible =
      paragraph_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, paragraph_text_accessible);
  ASSERT_EQ(2U, paragraph_text_accessible->InternalChildCount());
  ui::BrowserAccessibility* paragraph_line1_accessible =
      paragraph_text_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, paragraph_line1_accessible);
  ui::BrowserAccessibility* paragraph_line2_accessible =
      paragraph_text_accessible->InternalGetChild(1);
  ASSERT_NE(nullptr, paragraph_line2_accessible);

  std::vector<const ui::BrowserAccessibility*> text_only_objects =
      ui::BrowserAccessibilityManager::FindTextOnlyObjectsInRange(
          *root_accessible, *root_accessible);

  EXPECT_EQ(3U, text_only_objects.size());
  EXPECT_EQ(container_text_accessible, text_only_objects[0]);
  EXPECT_EQ(line_break_accessible, text_only_objects[1]);
  EXPECT_EQ(paragraph_text_accessible, text_only_objects[2]);

  text_only_objects =
      ui::BrowserAccessibilityManager::FindTextOnlyObjectsInRange(
          *div_accessible, *paragraph_accessible);
  EXPECT_EQ(3U, text_only_objects.size());
  EXPECT_EQ(container_text_accessible, text_only_objects[0]);
  EXPECT_EQ(line_break_accessible, text_only_objects[1]);
  EXPECT_EQ(paragraph_text_accessible, text_only_objects[2]);

  EXPECT_EQ(u"Text\nHello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *root_accessible, 0, *root_accessible, 16));
  EXPECT_EQ(u"xt\nHello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *root_accessible, 2, *root_accessible, 12));
  EXPECT_EQ(u"Text\nHello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *div_accessible, 0, *paragraph_accessible, 12));
  EXPECT_EQ(u"xt\nHello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *div_accessible, 2, *paragraph_accessible, 12));
  EXPECT_EQ(u"Text\n", ui::BrowserAccessibilityManager::GetTextForRange(
                           *div_accessible, 0, *div_accessible, 4));
  EXPECT_EQ(u"Text\n", ui::BrowserAccessibilityManager::GetTextForRange(
                           *button_accessible, 0, *line_break_accessible, 4));

  EXPECT_EQ(u"Hello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *paragraph_accessible, 0, *paragraph_accessible, 12));
  EXPECT_EQ(u"Hello wor",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *paragraph_accessible, 0, *paragraph_accessible, 9));
  EXPECT_EQ(u"Hello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *paragraph_text_accessible, 0, *paragraph_text_accessible, 12));
  EXPECT_EQ(u" world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *paragraph_text_accessible, 5, *paragraph_text_accessible, 12));
  EXPECT_EQ(u"Hello world.",
            ui::BrowserAccessibilityManager::GetTextForRange(
                *paragraph_accessible, 0, *paragraph_text_accessible, 12));
  EXPECT_EQ(u"Hello ", ui::BrowserAccessibilityManager::GetTextForRange(
                           *paragraph_line1_accessible, 0,
                           *paragraph_line1_accessible, 6));
  EXPECT_EQ(u"Hello", ui::BrowserAccessibilityManager::GetTextForRange(
                          *paragraph_line1_accessible, 0,
                          *paragraph_line1_accessible, 5));
  EXPECT_EQ(u"ello ", ui::BrowserAccessibilityManager::GetTextForRange(
                          *paragraph_line1_accessible, 1,
                          *paragraph_line1_accessible, 6));
  EXPECT_EQ(u"world.", ui::BrowserAccessibilityManager::GetTextForRange(
                           *paragraph_line2_accessible, 0,
                           *paragraph_line2_accessible, 6));
  EXPECT_EQ(u"orld", ui::BrowserAccessibilityManager::GetTextForRange(
                         *paragraph_line2_accessible, 1,
                         *paragraph_line2_accessible, 5));
  EXPECT_EQ(u"Hello world.", ui::BrowserAccessibilityManager::GetTextForRange(
                                 *paragraph_line1_accessible, 0,
                                 *paragraph_line2_accessible, 6));
  // Start and end positions could be reversed.
  EXPECT_EQ(u"Hello world.", ui::BrowserAccessibilityManager::GetTextForRange(
                                 *paragraph_line2_accessible, 6,
                                 *paragraph_line1_accessible, 0));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

TEST_F(BrowserAccessibilityManagerTest, DeletingFocusedNodeDoesNotCrash) {
  // Create a really simple tree with one root node and one focused child.
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(2);

  ui::AXNodeData node2;
  node2.id = 2;

  ui::AXTreeUpdate initial_state = MakeAXTreeUpdateForTesting(root, node2);
  initial_state.has_tree_data = true;
  initial_state.tree_data.focus_id = 2;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          initial_state, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  EXPECT_EQ(1, manager->GetBrowserAccessibilityRoot()->GetId());
  ASSERT_NE(nullptr, manager->GetFocus());
  EXPECT_EQ(2, manager->GetFocus()->GetId());

  // Now replace the tree with a new tree consisting of a single root.
  ui::AXNodeData root2;
  root2.id = 3;
  root2.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate update2 = MakeAXTreeUpdateForTesting(root2);
  update2.tree_data.tree_id = initial_state.tree_data.tree_id;
  update2.node_id_to_clear = root.id;
  update2.root_id = root2.id;
  ui::AXUpdatesAndEvents events2;
  events2.updates = {update2};
  ASSERT_TRUE(manager->OnAccessibilityEvents(events2));

  // Make sure that the focused node was updated to the new root and
  // that this doesn't crash.
  EXPECT_EQ(3, manager->GetBrowserAccessibilityRoot()->GetId());
  ASSERT_NE(nullptr, manager->GetFocus());
  EXPECT_EQ(3, manager->GetFocus()->GetId());
}

TEST_F(BrowserAccessibilityManagerTest, DeletingFocusedNodeDoesNotCrash2) {
  // Create a really simple tree with one root node and one focused child.
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(2);
  root.child_ids.push_back(3);
  root.child_ids.push_back(4);

  ui::AXNodeData node2;
  node2.id = 2;

  ui::AXNodeData node3;
  node3.id = 3;

  ui::AXNodeData node4;
  node4.id = 4;

  ui::AXTreeUpdate initial_state =
      MakeAXTreeUpdateForTesting(root, node2, node3, node4);
  initial_state.has_tree_data = true;
  initial_state.tree_data.focus_id = 2;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          initial_state, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  EXPECT_EQ(1, manager->GetBrowserAccessibilityRoot()->GetId());
  ASSERT_NE(nullptr, manager->GetFocus());
  EXPECT_EQ(2, manager->GetFocus()->GetId());

  // Now replace the tree with a new tree consisting of a single root.
  ui::AXNodeData root2;
  root2.id = 3;
  root2.role = ax::mojom::Role::kRootWebArea;

  // Make an update that explicitly clears the previous root.
  ui::AXTreeUpdate update2 = MakeAXTreeUpdateForTesting(root2);
  update2.tree_data.tree_id = initial_state.tree_data.tree_id;
  update2.node_id_to_clear = root.id;
  update2.root_id = root2.id;
  ui::AXUpdatesAndEvents events2;
  events2.updates = {update2};
  ASSERT_TRUE(manager->OnAccessibilityEvents(events2));

  // Make sure that the focused node was updated to the new root and
  // that this doesn't crash.
  EXPECT_EQ(3, manager->GetBrowserAccessibilityRoot()->GetId());
  ASSERT_NE(nullptr, manager->GetFocus());
  EXPECT_EQ(3, manager->GetFocus()->GetId());
}

TEST_F(BrowserAccessibilityManagerTest, TreeUpdatesAreMergedWhenPossible) {
  ui::AXTreeUpdate tree;
  tree.root_id = 1;
  tree.nodes.resize(4);
  tree.nodes[0].id = 1;
  tree.nodes[0].role = ax::mojom::Role::kMenu;
  tree.nodes[0].child_ids = {2, 3, 4};
  tree.nodes[1].id = 2;
  tree.nodes[1].role = ax::mojom::Role::kMenuItem;
  tree.nodes[2].id = 3;
  tree.nodes[2].role = ax::mojom::Role::kMenuItemCheckBox;
  tree.nodes[3].id = 4;
  tree.nodes[3].role = ax::mojom::Role::kMenuItemRadio;

  CountingAXTreeObserver observer;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          tree, node_id_delegate_, test_browser_accessibility_delegate_.get()));
  base::ScopedObservation<ui::AXTree, ui::AXTreeObserver> observation(
      &observer);
  observation.Observe(manager->ax_tree());

  // Update each of the children using separate AXTreeUpdates.
  ui::AXUpdatesAndEvents events;
  events.updates.resize(3);
  for (int i = 0; i < 3; i++) {
    ui::AXTreeUpdate update;
    update.root_id = 1;
    update.nodes.resize(1);
    update.nodes[0].id = 2 + i;
    events.updates[i] = update;
  }
  events.updates[0].nodes[0].role = ax::mojom::Role::kMenuItemCheckBox;
  events.updates[1].nodes[0].role = ax::mojom::Role::kMenuItemRadio;
  events.updates[2].nodes[0].role = ax::mojom::Role::kMenuItem;
  ASSERT_TRUE(manager->OnAccessibilityEvents(events));

  // These should have been merged into a single tree update.
  EXPECT_EQ(1, observer.update_count());

  EXPECT_EQ(ax::mojom::Role::kMenuItemCheckBox,
            manager->GetFromID(2)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kMenuItemRadio, manager->GetFromID(3)->GetRole());
  EXPECT_EQ(ax::mojom::Role::kMenuItem, manager->GetFromID(4)->GetRole());
}

TEST_F(BrowserAccessibilityManagerTest, TestHitTestScaled) {
  // We're creating two linked trees, each of which has two nodes; first create
  // the child tree's nodes & tree-update.
  ui::AXNodeData child_root;
  child_root.id = 1;
  child_root.role = ax::mojom::Role::kRootWebArea;
  child_root.SetName("child_root");
  child_root.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);
  child_root.child_ids = {2};

  ui::AXNodeData child_child;
  child_child.id = 2;
  child_child.role = ax::mojom::Role::kGenericContainer;
  child_child.SetName("child_child");
  child_child.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);

  ui::AXTreeUpdate child_update =
      MakeAXTreeUpdateForTesting(child_root, child_child);

  // Next, create the parent tree's nodes and tree-update, with kChildTreeId
  // pointing to the child tree.
  ui::AXNodeData parent_root;
  parent_root.id = 1;
  parent_root.role = ax::mojom::Role::kRootWebArea;
  parent_root.SetName("parent_root");
  parent_root.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
  parent_root.child_ids = {2, 3};

  ui::AXNodeData parent_child;
  parent_child.id = 2;
  parent_child.role = ax::mojom::Role::kGenericContainer;
  parent_child.SetName("parent_child");
  parent_child.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);

  ui::AXNodeData parent_childtree;
  parent_childtree.id = 3;
  parent_childtree.AddChildTreeId(child_update.tree_data.tree_id);
  parent_childtree.role = ax::mojom::Role::kGenericContainer;
  parent_childtree.SetName("parent_childtree");
  parent_childtree.relative_bounds.bounds = gfx::RectF(100, 100, 100, 100);

  ui::AXTreeUpdate parent_update =
      MakeAXTreeUpdateForTesting(parent_root, parent_child, parent_childtree);

  // Link the child trees to their parent trees.
  child_update.tree_data.parent_tree_id = parent_update.tree_data.tree_id;

  // Create the two managers.
  std::unique_ptr<ui::BrowserAccessibilityManager> parent_manager(
      CreateBrowserAccessibilityManager(parent_update, node_id_delegate_,
                                        nullptr));

  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_update, node_id_delegate_,
                                        nullptr));

  ASSERT_EQ(parent_manager.get(), child_manager->GetManagerForRootFrame());

  // Set scaling factor for testing to be 200%
  parent_manager->UseCustomDeviceScaleFactorForTesting(2.0f);
  child_manager->UseCustomDeviceScaleFactorForTesting(2.0f);

  // Run the hit-test; we should get the same result regardless of whether we
  // start from the parent_manager or the child_manager.
  auto* hittest1 = parent_manager->CachingAsyncHitTest(gfx::Point(75, 75));
  ASSERT_NE(nullptr, hittest1);
  ASSERT_EQ("parent_child",
            hittest1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  auto* hittest2 = child_manager->CachingAsyncHitTest(gfx::Point(75, 75));
  ASSERT_NE(nullptr, hittest2);
  ASSERT_EQ("parent_child",
            hittest2->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(BrowserAccessibilityManagerTest, TestShouldFireEventForNode) {
  ui::TestAXTreeUpdate update(std::string(R"HTML(
    ++1 kRootWebArea
    ++++11 kParagraph
    ++++++111 kStaticText
    ++++++++1111 kInlineTextBox
  )HTML"));

  update.nodes[2].SetName("One two three.");
  update.nodes[3].SetName("One two three.");

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  EXPECT_TRUE(manager->ShouldFireEventForNode(manager->GetFromID(1)));
  EXPECT_TRUE(manager->ShouldFireEventForNode(manager->GetFromID(11)));
  EXPECT_TRUE(manager->ShouldFireEventForNode(manager->GetFromID(111)));
#if BUILDFLAG(IS_ANDROID)
  // On Android, ShouldFireEventForNode walks up the ancestor that's a leaf node
  // node and the event is fired on the updated target.
  EXPECT_TRUE(manager->ShouldFireEventForNode(manager->GetFromID(1111)));
#else
  EXPECT_FALSE(manager->ShouldFireEventForNode(manager->GetFromID(1111)));
#endif
}

// Windows permits events on nodes whose ignored state just changed. Other
// desktop platforms drop this event because the menu is now a child of a leaf.
// Android retargets generated events, so it does not use this exact path.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(BrowserAccessibilityManagerTest, MenuPopupEndWhenMenuBecomesIgnored) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData menu;
  menu.id = 2;
  menu.role = ax::mojom::Role::kMenu;

  ui::AXTreeUpdate initial_tree = MakeAXTreeUpdateForTesting(root, menu);
  test_browser_accessibility_delegate_->accelerated_widget_ =
      MakeAcceleratedWidget(1);
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          initial_tree, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  std::vector<FiredGeneratedEvent> fired_events;
  manager->SetGeneratedEventCallbackForTesting(base::BindLambdaForTesting(
      [&](ui::BrowserAccessibilityManager*,
          ui::AXEventGenerator::Event event_type,
          ui::AXNodeID node_id) {
        fired_events.push_back({event_type, node_id});
      }));

  menu.AddState(ax::mojom::State::kIgnored);
  ui::AXTreeUpdate hide_menu_update = MakeAXTreeUpdateForTesting(root, menu);
  hide_menu_update.tree_data.tree_id = manager->GetTreeID();
  hide_menu_update.tree_data.focused_tree_id = manager->GetTreeID();

  ui::AXUpdatesAndEvents events;
  events.updates = {hide_menu_update};
  ASSERT_TRUE(manager->OnAccessibilityEvents(events));

  const ui::AXNodeID expected_menu_popup_end_node_id = menu.id;

  bool found_menu_popup_end = false;
  for (const FiredGeneratedEvent& event : fired_events) {
    if (event.event_type == ui::AXEventGenerator::Event::MENU_POPUP_END &&
        event.node_id == expected_menu_popup_end_node_id) {
      found_menu_popup_end = true;
    }
  }
  EXPECT_EQ(BUILDFLAG(IS_WIN), found_menu_popup_end);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(BrowserAccessibilityManagerTest, NestedChildRoot) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  ui::AXNodeData popup_button;
  popup_button.id = 2;
  popup_button.role = ax::mojom::Role::kPopUpButton;
  root.child_ids.push_back(2);

  ui::AXNodeData child_tree_root;
  child_tree_root.id = 3;
  child_tree_root.role = ax::mojom::Role::kGroup;
  child_tree_root.AddIntAttribute(ax::mojom::IntAttribute::kPopupForId, 2);
  popup_button.child_ids.push_back(3);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, popup_button, child_tree_root),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ASSERT_NE(manager->GetPopupRoot(), nullptr);
  EXPECT_EQ(manager->GetPopupRoot()->GetId(), 3);

  // Test deleting child root.

  // Now remove the child root from the tree.
  popup_button.child_ids = {};
  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(popup_button);
  update.tree_data.tree_id = manager->GetTreeID();
  ui::AXUpdatesAndEvents events;
  events.updates = {update};
  ASSERT_TRUE(manager->OnAccessibilityEvents(events));

  EXPECT_EQ(manager->GetPopupRoot(), nullptr);
}

TEST_F(BrowserAccessibilityManagerTest, TestApproximateHitTestCache) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.SetName("root");
  root.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
  root.child_ids = {2, 3};

  ui::AXNodeData child1;
  child1.id = 2;
  child1.role = ax::mojom::Role::kGenericContainer;
  child1.SetName("child1");
  child1.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);

  ui::AXNodeData child2;
  child2.id = 3;
  child2.role = ax::mojom::Role::kGenericContainer;
  child2.SetName("child2");
  child2.relative_bounds.bounds = gfx::RectF(50, 50, 50, 50);

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(root, child1, child2);

  // Create manager.
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  manager->BuildAXTreeHitTestCache();

  auto* hittest1 = manager->ApproximateHitTest(gfx::Point(1, 1));
  ASSERT_NE(nullptr, hittest1);
  ASSERT_EQ("child1",
            hittest1->GetStringAttribute(ax::mojom::StringAttribute::kName));

  auto* hittest2 = manager->CachingAsyncHitTest(gfx::Point(75, 75));
  ASSERT_NE(nullptr, hittest2);
  ASSERT_EQ("child2",
            hittest2->GetStringAttribute(ax::mojom::StringAttribute::kName));
}

TEST_F(BrowserAccessibilityManagerTest, TestOnNodeReparented) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  ui::AXNodeData child1;
  child1.role = ax::mojom::Role::kGenericContainer;
  child1.id = 2;

  ui::AXNodeData child2;
  child2.role = ax::mojom::Role::kGenericContainer;
  child2.id = 3;

  root.child_ids = {child1.id, child2.id};

  const ui::AXTreeUpdate update1 =
      MakeAXTreeUpdateForTesting(root, child1, child2);
  CountingAXTreeObserver observer;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update1, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  base::ScopedObservation<ui::AXTree, ui::AXTreeObserver> observation(
      &observer);
  observation.Observe(manager->ax_tree());

  ASSERT_EQ(0, observer.reparent_count());
  ASSERT_EQ(0, observer.node_count());

  // Reparenting a child found in the tree should not crash.
  root.child_ids = {child1.id};
  child1.child_ids = {child2.id};
  ui::AXTreeUpdate update2 = MakeAXTreeUpdateForTesting(root, child1, child2);
  update2.tree_data.tree_id = update1.tree_data.tree_id;
  manager->ax_tree()->Unserialize(update2);
  EXPECT_EQ(1, observer.reparent_count());
  EXPECT_EQ(3, observer.node_count());

  // Reparenting a new child that is not found in the tree should trigger a
  // DCHECK in AX_FAIL_FAST_BUILD builds, otherwise it should not crash.
  ui::AXNode child3(manager->ax_tree(), /* parent */ nullptr, /* id */ 4,
                    /* index_in_parent */ 0u);
#if AX_FAIL_FAST_BUILD()
  EXPECT_DEATH_IF_SUPPORTED(
      manager->OnNodeReparented(manager->ax_tree(), &child3),
      "Missing BrowserAccessibility");
#else
  manager->OnNodeReparented(manager->ax_tree(), &child3);
#endif
  // We avoid checking the observer on purpose, since reparenting a non-existent
  // node should not trigger any tree observers. The node is not in the tree,
  // hence the normal tree update process cannot be followed.
}

class BrowserAccessibilityManagerSelectionTest
    : public BrowserAccessibilityManagerTest,
      public ::testing::WithParamInterface<bool> {
 protected:
  BrowserAccessibilityManagerSelectionTest() {
#if BUILDFLAG(IS_ANDROID)
    scoped_feature_list_.InitWithFeatureState(
        features::kAccessibilitySelectionOffsetTypes,
        IsSelectionOffsetTypesEnabled());
#endif  // BUILDFLAG(IS_ANDROID)
  }

  bool IsSelectionOffsetTypesEnabled() const { return GetParam(); }

#if BUILDFLAG(IS_ANDROID)
  void SetChildSelectionData(ui::AXTreeData* tree_data,
                             ui::AXNodeID anchor_id,
                             int anchor_offset,
                             ui::AXNodeID focus_id,
                             int focus_offset,
                             bool is_backward) const {
    tree_data->sel_is_backward = is_backward;
    tree_data->sel_anchor_object_id = anchor_id;
    tree_data->sel_anchor_offset = anchor_offset;
    tree_data->sel_anchor_affinity = ax::mojom::TextAffinity::kDownstream;
    tree_data->sel_focus_object_id = focus_id;
    tree_data->sel_focus_offset = focus_offset;
    tree_data->sel_focus_affinity = ax::mojom::TextAffinity::kDownstream;
    if (IsSelectionOffsetTypesEnabled()) {
      tree_data->sel_anchor_offset_type = ax::mojom::OffsetType::kChild;
      tree_data->sel_focus_offset_type = ax::mojom::OffsetType::kChild;
    }
  }

  std::unique_ptr<BrowserAccessibilityManagerAndroid>
  CreateAndroidManagerWithChildSelection(
      ui::AXTreeUpdate update,
      ui::AXNodeID anchor_id,
      int anchor_offset,
      ui::AXNodeID focus_id,
      int focus_offset,
      bool is_backward,
      ui::AXPlatformTreeManagerDelegate* delegate = nullptr) {
    SetChildSelectionData(&update.tree_data, anchor_id, anchor_offset, focus_id,
                          focus_offset, is_backward);
    return std::unique_ptr<BrowserAccessibilityManagerAndroid>(
        static_cast<BrowserAccessibilityManagerAndroid*>(
            CreateBrowserAccessibilityManager(
                update, node_id_delegate_,
                delegate ? delegate
                         : test_browser_accessibility_delegate_.get())));
  }
#endif  // BUILDFLAG(IS_ANDROID)

 private:
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
};

#if BUILDFLAG(IS_ANDROID)
INSTANTIATE_TEST_SUITE_P(All,
                         BrowserAccessibilityManagerSelectionTest,
                         ::testing::Bool());
#else
INSTANTIATE_TEST_SUITE_P(All,
                         BrowserAccessibilityManagerSelectionTest,
                         ::testing::Values(false));
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// On Android, the Selection API only allows character offsets
// (`OFFSET_TYPE_TEXT`) on nodes where
// `BrowserAccessibilityAndroid::IsTextSelectable()` is true (text nodes,
// Android TextView candidates, and text fields). For unignored leaf nodes that
// are not text-selectable on Android (such as `kButton` or `kImage`),
// `ConvertChromeSelectionPositionToAndroid` performs an Android-specific
// adjustment: it converts text positions at the start and end of the leaf into
// tree positions (`BEFORE_TEXT` and child index 0 with `anchor_child_count ==
// 0`) and represents them as child-offset positions (`OFFSET_TYPE_CHILD`)
// before and after the node on its unignored parent.
TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeOnNonTextSelectableLeaf) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData button;
  button.id = 2;
  button.role = ax::mojom::Role::kButton;
  button.SetNameFrom(ax::mojom::NameFrom::kValue);
  button.SetName("Submit");

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(root, button);
  update.tree_data.sel_is_backward = false;
  update.tree_data.sel_anchor_object_id = button.id;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_anchor_affinity = ax::mojom::TextAffinity::kDownstream;
  update.tree_data.sel_focus_object_id = button.id;
  update.tree_data.sel_focus_offset = 6;
  update.tree_data.sel_focus_affinity = ax::mojom::TextAffinity::kDownstream;
  if (IsSelectionOffsetTypesEnabled()) {
    update.tree_data.sel_anchor_offset_type = ax::mojom::OffsetType::kText;
    update.tree_data.sel_focus_offset_type = ax::mojom::OffsetType::kText;
  }

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  auto* android_manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(manager.get());

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  EXPECT_EQ(root.id, range->anchor.node->GetId());
  EXPECT_EQ(0, range->anchor.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
            range->anchor.offset_type);

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(root.id, range->focus.node->GetId());
  EXPECT_EQ(1, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
            range->focus.offset_type);
}

// Verifies that tree positions directly on a container with children resolve
// to child-offset positions before the target child when
// `child_index < anchor_child_count` and after the last child when
// `child_index == anchor_child_count`.
TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeOnContainerTreePositions) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData image;
  image.id = 2;
  image.role = ax::mojom::Role::kImage;

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(root, image);
  update.tree_data.sel_is_backward = false;
  update.tree_data.sel_anchor_object_id = root.id;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_anchor_affinity = ax::mojom::TextAffinity::kDownstream;
  update.tree_data.sel_focus_object_id = root.id;
  update.tree_data.sel_focus_offset = 1;
  update.tree_data.sel_focus_affinity = ax::mojom::TextAffinity::kDownstream;
  if (IsSelectionOffsetTypesEnabled()) {
    update.tree_data.sel_anchor_offset_type = ax::mojom::OffsetType::kChild;
    update.tree_data.sel_focus_offset_type = ax::mojom::OffsetType::kChild;
  }

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  auto* android_manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(manager.get());

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  EXPECT_EQ(root.id, range->anchor.node->GetId());
  EXPECT_EQ(0, range->anchor.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
            range->anchor.offset_type);

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(root.id, range->focus.node->GetId());
  EXPECT_EQ(1, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
            range->focus.offset_type);
}

// Verifies that when Blink serializes a tree position (`OffsetType::kChild`) at
// the start or end of a container whose children are all ignored (e.g.
// `<div id="box"><span aria-hidden="true">Hidden</span></div>`), Android
// reports child offsets `0` (before `box`) and `1` (after `box`) on `root`
// rather than converting `box` to a text position or clamping character
// offsets. When `kAccessibilitySelectionOffsetTypes` is disabled, Blink leaves
// the offset types unset (`std::nullopt`) and `GetSelectionRange` falls back to
// legacy behavior (treating `box` as a text position because all of its
// children are ignored). Uses `kGenericContainer`, which has
// `IsTextSelectable() == true` when it has 0 unignored children and therefore
// also exercises `ShouldConvertChromeTreePositionToAndroidTextPosition()`.
TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeOnContainerWithIgnoredChild) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 5};

  ui::AXNodeData box;
  box.id = 2;
  box.role = ax::mojom::Role::kGenericContainer;
  box.child_ids = {3};

  ui::AXNodeData hidden_span;
  hidden_span.id = 3;
  hidden_span.role = ax::mojom::Role::kGenericContainer;
  hidden_span.AddState(ax::mojom::State::kIgnored);
  hidden_span.child_ids = {4};

  ui::AXNodeData hidden_text;
  hidden_text.id = 4;
  hidden_text.role = ax::mojom::Role::kStaticText;
  hidden_text.SetName("Hidden");
  hidden_text.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData paragraph;
  paragraph.id = 5;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {6};

  ui::AXNodeData visible_text;
  visible_text.id = 6;
  visible_text.role = ax::mojom::Role::kStaticText;
  visible_text.SetName("Visible");

  // Case 1: `sel_anchor_offset = 0` (before `hidden_span`, start of `box`).
  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(
      root, box, hidden_span, hidden_text, paragraph, visible_text);
  update.tree_data.sel_is_backward = false;
  update.tree_data.sel_anchor_object_id = box.id;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_anchor_affinity = ax::mojom::TextAffinity::kDownstream;
  update.tree_data.sel_focus_object_id = visible_text.id;
  update.tree_data.sel_focus_offset = 3;
  update.tree_data.sel_focus_affinity = ax::mojom::TextAffinity::kDownstream;
  if (IsSelectionOffsetTypesEnabled()) {
    update.tree_data.sel_anchor_offset_type = ax::mojom::OffsetType::kChild;
    update.tree_data.sel_focus_offset_type = ax::mojom::OffsetType::kText;
  }

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  auto* android_manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(manager.get());

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  if (IsSelectionOffsetTypesEnabled()) {
    EXPECT_EQ(root.id, range->anchor.node->GetId());
    EXPECT_EQ(0, range->anchor.offset);
    EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
              range->anchor.offset_type);
  } else {
    EXPECT_EQ(box.id, range->anchor.node->GetId());
    EXPECT_EQ(0, range->anchor.offset);
    EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
              range->anchor.offset_type);
  }

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(paragraph.id, range->focus.node->GetId());
  EXPECT_EQ(3, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->focus.offset_type);

  // Case 2: `sel_anchor_offset = 1` (after `hidden_span`, end of `box`).
  ui::AXTreeData end_data = manager->GetTreeData();
  end_data.sel_anchor_offset = 1;
  manager->ax_tree()->UpdateDataForTesting(end_data);

  range = android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  if (IsSelectionOffsetTypesEnabled()) {
    EXPECT_EQ(root.id, range->anchor.node->GetId());
    EXPECT_EQ(1, range->anchor.offset);
    EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD,
              range->anchor.offset_type);
  } else {
    EXPECT_EQ(box.id, range->anchor.node->GetId());
    EXPECT_EQ(1, range->anchor.offset);
    EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
              range->anchor.offset_type);
  }

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(paragraph.id, range->focus.node->GetId());
  EXPECT_EQ(3, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->focus.offset_type);
}

// Verifies that selection endpoints on empty text-selectable leaves—both
// directly anchored on `<p id="empty" tabindex="0"></p>` and anchored on the
// childless inner editor `<div>` of an empty `<input>` (`Role::kTextField`)—
// round-trip as text offset 0 (`OFFSET_TYPE_TEXT`) on the platform leaf.
TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeOnEmptyTextSelectableLeaf) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 3, 5};

  ui::AXNodeData empty_paragraph;
  empty_paragraph.id = 2;
  empty_paragraph.role = ax::mojom::Role::kParagraph;
  empty_paragraph.AddState(ax::mojom::State::kFocusable);

  ui::AXNodeData paragraph;
  paragraph.id = 3;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {4};

  ui::AXNodeData text;
  text.id = 4;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Hello");

  ui::AXNodeData text_field;
  text_field.id = 5;
  text_field.role = ax::mojom::Role::kTextField;
  text_field.AddState(ax::mojom::State::kEditable);
  text_field.child_ids = {6};

  ui::AXNodeData inner_editor;
  inner_editor.id = 6;
  inner_editor.role = ax::mojom::Role::kGenericContainer;
  inner_editor.AddState(ax::mojom::State::kEditable);

  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(
      root, empty_paragraph, paragraph, text, text_field, inner_editor);
  update.tree_data.sel_is_backward = false;
  update.tree_data.sel_anchor_object_id = empty_paragraph.id;
  update.tree_data.sel_anchor_offset = 0;
  update.tree_data.sel_anchor_affinity = ax::mojom::TextAffinity::kDownstream;
  update.tree_data.sel_focus_object_id = text.id;
  update.tree_data.sel_focus_offset = 2;
  update.tree_data.sel_focus_affinity = ax::mojom::TextAffinity::kDownstream;
  if (IsSelectionOffsetTypesEnabled()) {
    update.tree_data.sel_anchor_offset_type = ax::mojom::OffsetType::kChild;
    update.tree_data.sel_focus_offset_type = ax::mojom::OffsetType::kText;
  }

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  auto* android_manager =
      static_cast<BrowserAccessibilityManagerAndroid*>(manager.get());

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  EXPECT_EQ(empty_paragraph.id, range->anchor.node->GetId());
  EXPECT_EQ(0, range->anchor.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->anchor.offset_type);

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(paragraph.id, range->focus.node->GetId());
  EXPECT_EQ(2, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->focus.offset_type);

  // Caret on the childless inner editor of an empty `Role::kTextField`
  // (`original_position->GetAnchor() != lowest_platform_ancestor->node()`).
  ui::AXTreeData inner_editor_data = manager->GetTreeData();
  inner_editor_data.sel_anchor_object_id = inner_editor.id;
  inner_editor_data.sel_anchor_offset = 0;
  inner_editor_data.sel_focus_object_id = inner_editor.id;
  inner_editor_data.sel_focus_offset = 0;
  if (IsSelectionOffsetTypesEnabled()) {
    inner_editor_data.sel_anchor_offset_type = ax::mojom::OffsetType::kChild;
    inner_editor_data.sel_focus_offset_type = ax::mojom::OffsetType::kChild;
  }
  manager->ax_tree()->UpdateDataForTesting(inner_editor_data);

  range = android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());

  ASSERT_NE(nullptr, range->anchor.node);
  EXPECT_EQ(text_field.id, range->anchor.node->GetId());
  EXPECT_EQ(0, range->anchor.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->anchor.offset_type);

  ASSERT_NE(nullptr, range->focus.node);
  EXPECT_EQ(text_field.id, range->focus.node->GetId());
  EXPECT_EQ(0, range->focus.offset);
  EXPECT_EQ(ExtendedSelectionOffsetType::OFFSET_TYPE_TEXT,
            range->focus.offset_type);
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeBackwardWithTrailingIgnoredNode) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 4};

  ui::AXNodeData paragraph;
  paragraph.id = 2;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {3};

  ui::AXNodeData text;
  text.id = 3;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Hello");

  ui::AXNodeData trailing_ignored;
  trailing_ignored.id = 4;
  trailing_ignored.role = ax::mojom::Role::kGenericContainer;
  trailing_ignored.AddState(ax::mojom::State::kIgnored);
  trailing_ignored.child_ids = {5};

  ui::AXNodeData trailing_text;
  trailing_text.id = 5;
  trailing_text.role = ax::mojom::Role::kStaticText;
  trailing_text.SetName("Hidden");
  trailing_text.AddState(ax::mojom::State::kIgnored);

  std::unique_ptr<BrowserAccessibilityManagerAndroid> android_manager =
      CreateAndroidManagerWithChildSelection(
          MakeAXTreeUpdateForTesting(root, paragraph, text, trailing_ignored,
                                     trailing_text),
          root.id, 2, root.id, 0, /*is_backward=*/true);

  // Outward adjustment (`kMoveForward`) on `anchor` walks past the trailing
  // ignored node off the end of the document; clamping inward preserves the
  // selection and re-anchors symmetrically onto `root`.
  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);

  // Round-trip reversed Android root child offsets (`child(root, 1)` ->
  // `child(root, 0)`) through `ConvertAndroidSelectionPositionToChrome`.
  auto* android_root = static_cast<BrowserAccessibilityAndroid*>(
      android_manager->GetBrowserAccessibilityRoot());
  ui::BrowserAccessibility::AXPosition chrome_anchor =
      android_manager->ConvertAndroidSelectionPositionToChrome(
          android_root, 1, ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ui::BrowserAccessibility::AXPosition chrome_focus =
      android_manager->ConvertAndroidSelectionPositionToChrome(
          android_root, 0, ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ASSERT_TRUE(chrome_anchor->IsTreePosition());
  EXPECT_EQ(root.id, chrome_anchor->anchor_id());
  EXPECT_EQ(1, chrome_anchor->child_index());
  ASSERT_TRUE(chrome_focus->IsTreePosition());
  EXPECT_EQ(root.id, chrome_focus->anchor_id());
  EXPECT_EQ(0, chrome_focus->child_index());

  ui::AXTreeData round_trip_data = android_manager->GetTreeData();
  SetChildSelectionData(&round_trip_data, chrome_anchor->anchor_id(),
                        chrome_anchor->child_index(), chrome_focus->anchor_id(),
                        chrome_focus->child_index(), /*is_backward=*/true);
  android_manager->ax_tree()->UpdateDataForTesting(round_trip_data);

  range = android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeBackwardWithIgnoredBodyAndNestedContainers) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData ignored_body;
  ignored_body.id = 2;
  ignored_body.role = ax::mojom::Role::kGenericContainer;
  ignored_body.AddState(ax::mojom::State::kIgnored);
  ignored_body.child_ids = {3, 7};

  ui::AXNodeData outer_region;
  outer_region.id = 3;
  outer_region.role = ax::mojom::Role::kRegion;
  outer_region.SetName("Outer");
  outer_region.child_ids = {4};

  ui::AXNodeData inner_region;
  inner_region.id = 4;
  inner_region.role = ax::mojom::Role::kRegion;
  inner_region.SetName("Inner");
  inner_region.child_ids = {5};

  ui::AXNodeData paragraph;
  paragraph.id = 5;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {6};

  ui::AXNodeData text;
  text.id = 6;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Hello");

  ui::AXNodeData trailing_ignored;
  trailing_ignored.id = 7;
  trailing_ignored.role = ax::mojom::Role::kGenericContainer;
  trailing_ignored.AddState(ax::mojom::State::kIgnored);

  std::unique_ptr<BrowserAccessibilityManagerAndroid> android_manager =
      CreateAndroidManagerWithChildSelection(
          MakeAXTreeUpdateForTesting(root, ignored_body, outer_region,
                                     inner_region, paragraph, text,
                                     trailing_ignored),
          ignored_body.id, 2, ignored_body.id, 0, /*is_backward=*/true);

  // Confirm both intermediate containers stay unignored so
  // `TryReanchorToOriginalAnchor()` bypasses its fast-return and climbs
  // multiple levels along the `is_at_end` boundary back to `root`.
  ASSERT_FALSE(android_manager->GetFromID(outer_region.id)->IsIgnored());
  ASSERT_FALSE(android_manager->GetFromID(inner_region.id)->IsIgnored());
  ASSERT_EQ(inner_region.id, android_manager->GetFromID(paragraph.id)
                                 ->node()
                                 ->GetUnignoredParent()
                                 ->id());

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeForwardWithLeadingAndTrailingIgnoredNodes) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 3, 5};

  ui::AXNodeData leading_ignored;
  leading_ignored.id = 2;
  leading_ignored.role = ax::mojom::Role::kGenericContainer;
  leading_ignored.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData paragraph;
  paragraph.id = 3;
  paragraph.role = ax::mojom::Role::kParagraph;
  paragraph.child_ids = {4};

  ui::AXNodeData text;
  text.id = 4;
  text.role = ax::mojom::Role::kStaticText;
  text.SetName("Hello");

  ui::AXNodeData trailing_ignored;
  trailing_ignored.id = 5;
  trailing_ignored.role = ax::mojom::Role::kGenericContainer;
  trailing_ignored.AddState(ax::mojom::State::kIgnored);

  std::unique_ptr<BrowserAccessibilityManagerAndroid> android_manager =
      CreateAndroidManagerWithChildSelection(
          MakeAXTreeUpdateForTesting(root, leading_ignored, paragraph, text,
                                     trailing_ignored),
          root.id, 0, root.id, 3, /*is_backward=*/false);

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      android_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeAllIgnoredDocumentReturnsNullopt) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData ignored_div;
  ignored_div.id = 2;
  ignored_div.role = ax::mojom::Role::kGenericContainer;
  ignored_div.AddState(ax::mojom::State::kIgnored);
  ignored_div.child_ids = {3};

  ui::AXNodeData ignored_text;
  ignored_text.id = 3;
  ignored_text.role = ax::mojom::Role::kStaticText;
  ignored_text.SetName("Hidden");
  ignored_text.AddState(ax::mojom::State::kIgnored);

  std::unique_ptr<BrowserAccessibilityManagerAndroid> android_manager =
      CreateAndroidManagerWithChildSelection(
          MakeAXTreeUpdateForTesting(root, ignored_div, ignored_text),
          ignored_div.id, 1, ignored_div.id, 0, /*is_backward=*/true);

  EXPECT_EQ(std::nullopt, android_manager->GetSelectionRange());

  ui::AXTreeData forward_data = android_manager->GetTreeData();
  SetChildSelectionData(&forward_data, ignored_div.id, 0, ignored_div.id, 1,
                        /*is_backward=*/false);
  android_manager->ax_tree()->UpdateDataForTesting(forward_data);

  EXPECT_EQ(std::nullopt, android_manager->GetSelectionRange());
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeInSubframeWithEdgeIgnoredNodes) {
  ui::AXNodeData child_root;
  child_root.id = 1;
  child_root.role = ax::mojom::Role::kRootWebArea;
  child_root.child_ids = {2, 3, 5};

  ui::AXNodeData child_leading_ignored;
  child_leading_ignored.id = 2;
  child_leading_ignored.role = ax::mojom::Role::kGenericContainer;
  child_leading_ignored.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData child_paragraph;
  child_paragraph.id = 3;
  child_paragraph.role = ax::mojom::Role::kParagraph;
  child_paragraph.child_ids = {4};

  ui::AXNodeData child_text;
  child_text.id = 4;
  child_text.role = ax::mojom::Role::kStaticText;
  child_text.SetName("Inside");

  ui::AXNodeData child_trailing_ignored;
  child_trailing_ignored.id = 5;
  child_trailing_ignored.role = ax::mojom::Role::kGenericContainer;
  child_trailing_ignored.AddState(ax::mojom::State::kIgnored);

  ui::AXTreeUpdate child_update = MakeAXTreeUpdateForTesting(
      child_root, child_leading_ignored, child_paragraph, child_text,
      child_trailing_ignored);

  ui::AXNodeData parent_root;
  parent_root.id = 1;
  parent_root.role = ax::mojom::Role::kRootWebArea;
  parent_root.child_ids = {2, 3, 4};

  ui::AXNodeData parent_before;
  parent_before.id = 2;
  parent_before.role = ax::mojom::Role::kParagraph;
  parent_before.child_ids = {5};

  ui::AXNodeData parent_before_text;
  parent_before_text.id = 5;
  parent_before_text.role = ax::mojom::Role::kStaticText;
  parent_before_text.SetName("Before");

  ui::AXNodeData iframe;
  iframe.id = 3;
  iframe.role = ax::mojom::Role::kIframe;
  iframe.AddChildTreeId(child_update.tree_data.tree_id);

  ui::AXNodeData parent_after;
  parent_after.id = 4;
  parent_after.role = ax::mojom::Role::kParagraph;
  parent_after.child_ids = {6};

  ui::AXNodeData parent_after_text;
  parent_after_text.id = 6;
  parent_after_text.role = ax::mojom::Role::kStaticText;
  parent_after_text.SetName("After");

  ui::AXTreeUpdate parent_update =
      MakeAXTreeUpdateForTesting(parent_root, parent_before, parent_before_text,
                                 iframe, parent_after, parent_after_text);
  child_update.tree_data.parent_tree_id = parent_update.tree_data.tree_id;

  ui::TestAXPlatformTreeManagerDelegate child_delegate;
  child_delegate.is_root_frame_ = false;
  std::unique_ptr<ui::BrowserAccessibilityManager> parent_manager(
      CreateBrowserAccessibilityManager(
          parent_update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  // Backward Select All inside the subframe: `kMoveForward` on `anchor` leaves
  // the subframe into `parent_after`, the parent-climbing loop returns null,
  // and the inward retry keeps the selection active within the subframe.
  std::unique_ptr<BrowserAccessibilityManagerAndroid> child_manager =
      CreateAndroidManagerWithChildSelection(
          child_update, child_root.id, 3, child_root.id, 0,
          /*is_backward=*/true, &child_delegate);

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      child_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, child_root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, child_root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);

  // Forward Select All inside the subframe: `kMoveBackward` on `anchor` leaves
  // the subframe into `parent_before`, climbs to null, and retries inward.
  ui::AXTreeData forward_data = child_manager->GetTreeData();
  SetChildSelectionData(&forward_data, child_root.id, 0, child_root.id, 3,
                        /*is_backward=*/false);
  child_manager->ax_tree()->UpdateDataForTesting(forward_data);

  range = child_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, child_root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, child_root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
}

TEST_P(BrowserAccessibilityManagerSelectionTest,
       GetSelectionRangeLeadingIgnoredNodeBeforeIframeHost) {
  ui::AXNodeData child_root;
  child_root.id = 1;
  child_root.role = ax::mojom::Role::kRootWebArea;
  child_root.child_ids = {2};

  ui::AXNodeData child_paragraph;
  child_paragraph.id = 2;
  child_paragraph.role = ax::mojom::Role::kParagraph;
  child_paragraph.child_ids = {3};

  ui::AXNodeData child_text;
  child_text.id = 3;
  child_text.role = ax::mojom::Role::kStaticText;
  child_text.SetName("Inside");

  ui::AXTreeUpdate child_update =
      MakeAXTreeUpdateForTesting(child_root, child_paragraph, child_text);

  ui::AXNodeData parent_root;
  parent_root.id = 1;
  parent_root.role = ax::mojom::Role::kRootWebArea;
  parent_root.child_ids = {2, 3};

  ui::AXNodeData leading_ignored;
  leading_ignored.id = 2;
  leading_ignored.role = ax::mojom::Role::kGenericContainer;
  leading_ignored.AddState(ax::mojom::State::kIgnored);

  ui::AXNodeData iframe;
  iframe.id = 3;
  iframe.role = ax::mojom::Role::kIframe;
  iframe.AddChildTreeId(child_update.tree_data.tree_id);

  ui::AXTreeUpdate parent_update =
      MakeAXTreeUpdateForTesting(parent_root, leading_ignored, iframe);
  child_update.tree_data.parent_tree_id = parent_update.tree_data.tree_id;

  // Forward Select All when `leading_ignored` precedes an iframe host: the
  // inward `kMoveForward` retry descends into the child tree and climbs back to
  // `TreePosition(iframe, 0)`, which must resolve before `iframe` (offset 0),
  // not after it.
  ui::TestAXPlatformTreeManagerDelegate child_delegate;
  child_delegate.is_root_frame_ = false;
  std::unique_ptr<BrowserAccessibilityManagerAndroid> parent_manager =
      CreateAndroidManagerWithChildSelection(parent_update, parent_root.id, 0,
                                             parent_root.id, 2,
                                             /*is_backward=*/false);
  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_update, node_id_delegate_,
                                        &child_delegate));

  std::optional<BrowserAccessibilityManagerAndroid::SelectionRange> range =
      parent_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, parent_root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, parent_root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);

  // Backward selection hitting `TreePosition(iframe, 0)` on the primary pass
  // also places `focus` before `iframe`.
  ui::AXTreeData backward_data = parent_manager->GetTreeData();
  SetChildSelectionData(&backward_data, parent_root.id, 2, parent_root.id, 0,
                        /*is_backward=*/true);
  parent_manager->ax_tree()->UpdateDataForTesting(backward_data);

  range = parent_manager->GetSelectionRange();
  ASSERT_TRUE(range.has_value());
  ExpectAndroidPosition(range->anchor, parent_root.id, 1,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
  ExpectAndroidPosition(range->focus, parent_root.id, 0,
                        ExtendedSelectionOffsetType::OFFSET_TYPE_CHILD);
}
#endif  // BUILDFLAG(IS_ANDROID)

// Verifies that `SetSelection(AXRange)` sends the kind of each endpoint to the
// renderer in `AXActionData` on Android when
// `kAccessibilitySelectionOffsetTypes` is enabled, leaving offset types unset
// when disabled or on other platforms.
TEST_P(BrowserAccessibilityManagerSelectionTest, SetSelectionSendsOffsetTypes) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2, 3};

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("Hello");

  ui::AXNodeData image;
  image.id = 3;
  image.role = ax::mojom::Role::kImage;

  RecordingAXPlatformTreeManagerDelegate delegate;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, image),
          node_id_delegate_, &delegate));

  const ui::AXNode* root_node = manager->GetFromID(root.id)->node();
  const ui::AXNode* text_node = manager->GetFromID(static_text.id)->node();

  // Anchor: character offset 1 in "Hello". Focus: after the image, i.e. child
  // index 2 in the root.
  manager->SetSelection(ui::BrowserAccessibility::AXRange(
      ui::AXNodePosition::CreateTextPosition(
          *text_node, 1, ax::mojom::TextAffinity::kDownstream),
      ui::AXNodePosition::CreateTreePosition(*root_node, 2)));

  ASSERT_TRUE(delegate.last_action_data().has_value());
  const ui::AXActionData& action_data = *delegate.last_action_data();
  EXPECT_EQ(ax::mojom::Action::kSetSelection, action_data.action);
  EXPECT_EQ(static_text.id, action_data.anchor_node_id);
  EXPECT_EQ(1, action_data.anchor_offset);
  EXPECT_EQ(root.id, action_data.focus_node_id);
  EXPECT_EQ(2, action_data.focus_offset);
  if (IsSelectionOffsetTypesEnabled()) {
    EXPECT_EQ(ax::mojom::OffsetType::kText, action_data.anchor_offset_type);
    EXPECT_EQ(ax::mojom::OffsetType::kChild, action_data.focus_offset_type);
  } else {
    EXPECT_EQ(std::nullopt, action_data.anchor_offset_type);
    EXPECT_EQ(std::nullopt, action_data.focus_offset_type);
  }
}

// Regression test for b/560514888: non-BrowserAccessibilityManager
// AXPlatformTreeManager instances (such as views::AtomicViewAXTreeManager) have
// `is_platform_tree_manager() == true` and are registered in AXTreeManagerMap.
// Ensure BrowserAccessibilityManager never downcasts them via FromID,
// GetFromAXNode, GetParentNodeFromParentTreeAsBrowserAccessibility, or
// GetManagerForRootFrame.
TEST_F(BrowserAccessibilityManagerTest,
       DoesNotDowncastNonBrowserAccessibilityPlatformTreeManager) {
  ui::AXNodeData leaf_child_tree_root;
  leaf_child_tree_root.id = 1;
  leaf_child_tree_root.role = ax::mojom::Role::kRootWebArea;
  TestAXPlatformTreeManager leaf_child_platform_manager(
      MakeAXTreeUpdateForTesting(leaf_child_tree_root));

  ui::AXNodeData menu_child_tree_root;
  menu_child_tree_root.id = 1;
  menu_child_tree_root.role = ax::mojom::Role::kRootWebArea;
  TestAXPlatformTreeManager menu_child_platform_manager(
      MakeAXTreeUpdateForTesting(menu_child_tree_root));

  ui::AXNodeData group_child_tree_root;
  group_child_tree_root.id = 1;
  group_child_tree_root.role = ax::mojom::Role::kRootWebArea;
  TestAXPlatformTreeManager group_child_platform_manager(
      MakeAXTreeUpdateForTesting(group_child_tree_root));

  ui::AXNodeData iframe_child_tree_root;
  iframe_child_tree_root.id = 1;
  iframe_child_tree_root.role = ax::mojom::Role::kRootWebArea;
  TestAXPlatformTreeManager iframe_child_platform_manager(
      MakeAXTreeUpdateForTesting(iframe_child_tree_root));

  ASSERT_TRUE(leaf_child_platform_manager.is_platform_tree_manager());
  ASSERT_EQ(&leaf_child_platform_manager,
            ui::AXTreeManager::FromID(leaf_child_platform_manager.GetTreeID()));
  EXPECT_EQ(nullptr, ui::BrowserAccessibilityManager::FromAXTreeManager(
                         &leaf_child_platform_manager));
  EXPECT_EQ(
      nullptr,
      ui::BrowserAccessibilityManager::FromAXTreeManager(
          static_cast<const ui::AXTreeManager*>(&leaf_child_platform_manager)));
  EXPECT_EQ(nullptr, ui::BrowserAccessibilityManager::FromID(
                         leaf_child_platform_manager.GetTreeID()));

  ui::AXNodeData initial_root;
  initial_root.id = 1;
  initial_root.role = ax::mojom::Role::kRootWebArea;
  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(initial_root), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  EXPECT_EQ(manager.get(),
            ui::BrowserAccessibilityManager::FromAXTreeManager(manager.get()));
  EXPECT_EQ(manager.get(),
            ui::BrowserAccessibilityManager::FromID(manager->GetTreeID()));
  EXPECT_EQ(nullptr,
            manager->GetFromAXNode(leaf_child_platform_manager.GetRoot()));

  // Simulate an incremental renderer update attaching non-BAM
  // AXPlatformTreeManager trees via kChildTreeId on a leaf host role
  // (kTextField, where AXNode::IsLeaf() is true), a menu host role (kMenu), a
  // container host role (kGroup), and an iframe host role (kIframe, which is
  // never a leaf on any platform including Android).
  ui::AXNodeData updated_root = initial_root;
  updated_root.child_ids = {2, 3, 4, 5};

  ui::AXNodeData text_field_host;
  text_field_host.id = 2;
  text_field_host.role = ax::mojom::Role::kTextField;
  text_field_host.AddChildTreeId(leaf_child_platform_manager.GetTreeID());

  ui::AXNodeData menu_host;
  menu_host.id = 3;
  menu_host.role = ax::mojom::Role::kMenu;
  menu_host.AddChildTreeId(menu_child_platform_manager.GetTreeID());

  ui::AXNodeData group_host;
  group_host.id = 4;
  group_host.role = ax::mojom::Role::kGroup;
  group_host.AddChildTreeId(group_child_platform_manager.GetTreeID());

  ui::AXNodeData iframe_host;
  iframe_host.id = 5;
  iframe_host.role = ax::mojom::Role::kIframe;
  iframe_host.AddChildTreeId(iframe_child_platform_manager.GetTreeID());

  ui::AXTreeUpdate incremental_update;
  incremental_update.root_id = updated_root.id;
  incremental_update.nodes = {updated_root, text_field_host, menu_host,
                              group_host, iframe_host};

  ui::AXUpdatesAndEvents events;
  events.ax_tree_id = manager->GetTreeID();
  events.updates.push_back(std::move(incremental_update));
  ASSERT_TRUE(manager->OnAccessibilityEvents(events));

  ui::BrowserAccessibility* text_field_node =
      manager->GetFromID(text_field_host.id);
  ASSERT_NE(nullptr, text_field_node);
  EXPECT_TRUE(text_field_node->IsLeaf());
  EXPECT_EQ(0u, text_field_node->PlatformChildCount());
  EXPECT_EQ(nullptr, text_field_node->PlatformGetFirstChild());

  ui::BrowserAccessibility* menu_node = manager->GetFromID(menu_host.id);
  ASSERT_NE(nullptr, menu_node);
#if BUILDFLAG(IS_ANDROID)
  // On Android, BrowserAccessibilityAndroid::ComputeIsLeaf() treats nodes with
  // zero internal children as leaves via HasOnlyTextChildren().
  EXPECT_TRUE(menu_node->IsLeaf());
#else
  EXPECT_FALSE(menu_node->IsLeaf());
#endif
  EXPECT_EQ(0u, menu_node->PlatformChildCount());
  EXPECT_EQ(nullptr, menu_node->PlatformGetFirstChild());

  ui::BrowserAccessibility* group_node = manager->GetFromID(group_host.id);
  ASSERT_NE(nullptr, group_node);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(group_node->IsLeaf());
#else
  EXPECT_FALSE(group_node->IsLeaf());
#endif
  EXPECT_EQ(0u, group_node->PlatformChildCount());
  EXPECT_EQ(nullptr, group_node->PlatformGetFirstChild());

  ui::BrowserAccessibility* iframe_node = manager->GetFromID(iframe_host.id);
  ASSERT_NE(nullptr, iframe_node);
  EXPECT_FALSE(iframe_node->IsLeaf());
  EXPECT_EQ(0u, iframe_node->PlatformChildCount());
  EXPECT_EQ(nullptr, iframe_node->PlatformGetFirstChild());

  // Also verify child-to-parent resolution when a child tree's parent_tree_id
  // points to a non-BrowserAccessibilityManager AXPlatformTreeManager.
  ui::AXNodeData child_root;
  child_root.id = 1;
  child_root.role = ax::mojom::Role::kRootWebArea;
  ui::AXTreeUpdate child_update = MakeAXTreeUpdateForTesting(child_root);

  ui::AXNodeData parent_platform_root;
  parent_platform_root.id = 1;
  parent_platform_root.role = ax::mojom::Role::kRootWebArea;
  parent_platform_root.child_ids = {2};

  ui::AXNodeData parent_platform_host;
  parent_platform_host.id = 2;
  parent_platform_host.role = ax::mojom::Role::kGroup;
  parent_platform_host.AddChildTreeId(child_update.tree_data.tree_id);

  TestAXPlatformTreeManager parent_platform_manager(
      MakeAXTreeUpdateForTesting(parent_platform_root, parent_platform_host));

  child_update.tree_data.parent_tree_id = parent_platform_manager.GetTreeID();
  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_update, node_id_delegate_,
                                        nullptr));

  EXPECT_EQ(nullptr, child_manager->GetManagerForRootFrame());
  EXPECT_EQ(nullptr,
            child_manager->GetParentNodeFromParentTreeAsBrowserAccessibility());
}

// Exhaustively tests all 5! = 120 arrival orderings of a 3-level tree
// (root -> mid -> leaf) across the Cartesian product of root activation state,
// mid frame mode (web loading / web loaded / ViewsAX), and leaf event batch
// (kLoadComplete only, kLoadStart + kLoadComplete, kLoadStart only, and
// tree_data.loaded without kLoadComplete such as about:blank or PDF).
TEST_F(BrowserAccessibilityManagerTest,
       ExhaustiveThreeLevelTreeConnectionPermutations) {
  enum class MidMode { kWebLoading, kWebLoaded, kViewsAX };
  enum class LeafBatch {
    kLoadCompleteOnly,
    kLoadStartAndComplete,
    kLoadStartOnly,
    kLoadedWithoutEvent,
  };

  for (bool page_initially_blocked : {false, true}) {
    for (MidMode mid_mode :
         {MidMode::kWebLoading, MidMode::kWebLoaded, MidMode::kViewsAX}) {
      for (LeafBatch leaf_batch :
           {LeafBatch::kLoadCompleteOnly, LeafBatch::kLoadStartAndComplete,
            LeafBatch::kLoadStartOnly, LeafBatch::kLoadedWithoutEvent}) {
        std::array<size_t, 5> perm = {0, 1, 2, 3, 4};
        do {
          SCOPED_TRACE(testing::Message()
                       << "page_blocked=" << page_initially_blocked
                       << " mid_mode=" << static_cast<int>(mid_mode)
                       << " leaf_batch=" << static_cast<int>(leaf_batch)
                       << " perm=[" << perm[0] << "," << perm[1] << ","
                       << perm[2] << "," << perm[3] << "," << perm[4] << "]");
          ConfigurableDelegate root_delegate;
          root_delegate.is_root_frame_ = true;
          root_delegate.can_fire_events_ = !page_initially_blocked;

          ConfigurableDelegate mid_delegate;
          mid_delegate.is_root_frame_ = false;
          mid_delegate.is_web_content_source_ = (mid_mode != MidMode::kViewsAX);
          mid_delegate.can_fire_events_ = !page_initially_blocked;

          ConfigurableDelegate leaf_delegate;
          leaf_delegate.is_root_frame_ = false;
          leaf_delegate.can_fire_events_ = !page_initially_blocked;

          bool root_saw_children_changed = false;
          bool mid_saw_children_changed = false;
          auto root_mgr =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
                  &root_delegate);
          auto mid_mgr =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/1, root_mgr->GetTreeID()),
                  node_id_delegate_, &mid_delegate);
          auto leaf_mgr =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/0, mid_mgr->GetTreeID()),
                  node_id_delegate_, &leaf_delegate);

          root_mgr->SetGeneratedEventCallbackForTesting(
              base::BindLambdaForTesting([&](ui::BrowserAccessibilityManager*,
                                             ui::AXEventGenerator::Event type,
                                             ui::AXNodeID id) {
                if (type == ui::AXEventGenerator::Event::CHILDREN_CHANGED &&
                    id == 2) {
                  root_saw_children_changed = true;
                }
              }));
          mid_mgr->SetGeneratedEventCallbackForTesting(
              base::BindLambdaForTesting([&](ui::BrowserAccessibilityManager*,
                                             ui::AXEventGenerator::Event type,
                                             ui::AXNodeID id) {
                if (type == ui::AXEventGenerator::Event::CHILDREN_CHANGED &&
                    id == 2) {
                  mid_saw_children_changed = true;
                }
              }));

          std::array<bool, 5> done = {};
          for (size_t step : perm) {
            SCOPED_TRACE(testing::Message() << "step=" << step);
            switch (step) {
              case 0:  // Page becomes able to fire events (root update only).
                root_delegate.can_fire_events_ = true;
                mid_delegate.can_fire_events_ = true;
                leaf_delegate.can_fire_events_ = true;
                SendTreeEvents(*root_mgr, {});
                break;
              case 1:  // Root exposes mid's kChildTreeId.
                ExposeChildTree(*root_mgr, 2, mid_mgr->GetTreeID());
                break;
              case 2:  // Mid exposes leaf's kChildTreeId.
                ExposeChildTree(*mid_mgr, 2, leaf_mgr->GetTreeID());
                break;
              case 3:  // Mid receives its load batch.
                if (mid_mode == MidMode::kWebLoaded) {
                  SendTreeEvents(*mid_mgr, {ax::mojom::Event::kLoadComplete},
                                 /*set_loaded=*/true);
                } else {
                  SendTreeEvents(*mid_mgr, {},
                                 /*set_loaded=*/mid_mode == MidMode::kViewsAX);
                }
                break;
              case 4:  // Leaf receives its load batch.
                switch (leaf_batch) {
                  case LeafBatch::kLoadCompleteOnly:
                    SendTreeEvents(*leaf_mgr, {ax::mojom::Event::kLoadComplete},
                                   /*set_loaded=*/true);
                    break;
                  case LeafBatch::kLoadStartAndComplete:
                    SendTreeEvents(*leaf_mgr,
                                   {ax::mojom::Event::kLoadStart,
                                    ax::mojom::Event::kLoadComplete},
                                   /*set_loaded=*/true);
                    break;
                  case LeafBatch::kLoadStartOnly:
                    SendTreeEvents(*leaf_mgr, {ax::mojom::Event::kLoadStart},
                                   /*set_loaded=*/false);
                    break;
                  case LeafBatch::kLoadedWithoutEvent:
                    SendTreeEvents(*leaf_mgr, {}, /*set_loaded=*/true);
                    break;
                }
                break;
            }
            done[step] = true;

            const bool page_ready = !page_initially_blocked || done[0];
            const bool mid_reachable = page_ready && done[1];
            const bool leaf_reachable = mid_reachable && done[2];

            const size_t expected_mid_lc =
                (mid_mode == MidMode::kWebLoaded && done[3] && mid_reachable)
                    ? 1u
                    : 0u;
            const bool leaf_sent_lc =
                leaf_batch == LeafBatch::kLoadCompleteOnly ||
                leaf_batch == LeafBatch::kLoadStartAndComplete;
            const size_t expected_leaf_lc =
                (leaf_sent_lc && done[4] && leaf_reachable) ? 1u : 0u;

            ASSERT_EQ(expected_mid_lc, mid_mgr->CountSourceEvent(
                                           ax::mojom::Event::kLoadComplete));
            ASSERT_EQ(expected_leaf_lc, leaf_mgr->CountSourceEvent(
                                            ax::mojom::Event::kLoadComplete));
          }

          EXPECT_TRUE(root_saw_children_changed);
          EXPECT_TRUE(mid_saw_children_changed);

          // Idempotence: subsequent updates must not duplicate kLoadComplete.
          const size_t final_mid_lc =
              mid_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete);
          const size_t final_leaf_lc =
              leaf_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete);
          SendTreeEvents(*root_mgr, {});
          SendTreeEvents(*mid_mgr, {});
          SendTreeEvents(*leaf_mgr, {});
          EXPECT_EQ(final_mid_lc,
                    mid_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
          EXPECT_EQ(final_leaf_lc, leaf_mgr->CountSourceEvent(
                                       ax::mojom::Event::kLoadComplete));
        } while (std::next_permutation(perm.begin(), perm.end()));
      }
    }
  }
}

TEST_F(BrowserAccessibilityManagerTest,
       DeferredLoadCompleteReplaysPostLoadAndLoadStartCancelsDeferral) {
  // Post-load kLoadComplete while temporarily !CanFireEvents() (e.g.
  // NotifyAccessibilityModeChange / Reset / BFCache) replays on a subsequent
  // non-load update once CanFireEvents() returns true.
  {
    ConfigurableDelegate delegate;
    delegate.is_root_frame_ = true;
    auto mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0), node_id_delegate_, &delegate);

    SendTreeEvents(*mgr, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    ASSERT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));

    delegate.can_fire_events_ = false;
    SendTreeEvents(*mgr, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    EXPECT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));

    delegate.can_fire_events_ = true;
    SendTreeEvents(*mgr, {}, /*set_loaded=*/true);
    EXPECT_EQ(2u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
  }

  // A new load's kLoadStart arriving once CanFireEvents() returns true cancels
  // a stale deferred kLoadComplete (matching the !CanFireEvents() path).
  {
    ConfigurableDelegate delegate;
    delegate.is_root_frame_ = true;
    auto mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0), node_id_delegate_, &delegate);

    SendTreeEvents(*mgr, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    ASSERT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));

    delegate.can_fire_events_ = false;
    SendTreeEvents(*mgr, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    EXPECT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));

    delegate.can_fire_events_ = true;
    SendTreeEvents(*mgr, {ax::mojom::Event::kLoadStart}, /*set_loaded=*/false);
    EXPECT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
    EXPECT_EQ(1u, mgr->CountSourceEvent(ax::mojom::Event::kLoadStart));
  }
}

TEST_F(BrowserAccessibilityManagerTest,
       DetachedLoadStartClearsDeferredLoadComplete) {
  ConfigurableDelegate parent_delegate;
  parent_delegate.is_root_frame_ = true;
  ConfigurableDelegate child_delegate;
  child_delegate.is_root_frame_ = false;

  auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
      &parent_delegate);
  auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
      node_id_delegate_, &child_delegate);

  SendTreeEvents(*child_mgr, {ax::mojom::Event::kLoadComplete},
                 /*set_loaded=*/true);
  SendTreeEvents(*child_mgr, {ax::mojom::Event::kLoadStart},
                 /*set_loaded=*/false);
  ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
  EXPECT_EQ(0u, child_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
}

TEST_F(BrowserAccessibilityManagerTest,
       DeferredChildLoadCompleteRoutesFocusThroughRootFrame) {
  ConfigurableDelegate parent_delegate;
  parent_delegate.is_root_frame_ = true;
  parent_delegate.has_focus_ = true;
  ConfigurableDelegate child_delegate;
  child_delegate.is_root_frame_ = false;
  child_delegate.has_focus_ = false;

  auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
      &parent_delegate);
  auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
      node_id_delegate_, &child_delegate);

  SendTreeEvents(*child_mgr, {ax::mojom::Event::kLoadComplete},
                 /*set_loaded=*/true);
  ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
  EXPECT_EQ(1u, child_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
  EXPECT_GE(parent_mgr->focus_event_count(), 1u);
}

TEST_F(BrowserAccessibilityManagerTest,
       ParentDestroyedDuringChildLoadCompleteDispatch) {
  ConfigurableDelegate parent_delegate;
  parent_delegate.is_root_frame_ = true;
  ConfigurableDelegate child_delegate;
  child_delegate.is_root_frame_ = false;

  auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
      &parent_delegate);
  auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
      node_id_delegate_, &child_delegate);

  child_mgr->SetOnSourceEventCallback(
      base::BindLambdaForTesting([&](ax::mojom::Event type) {
        if (type == ax::mojom::Event::kLoadComplete) {
          parent_mgr.reset();
        }
      }));
  SendTreeEvents(*child_mgr, {ax::mojom::Event::kLoadComplete},
                 /*set_loaded=*/true);
  ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
  EXPECT_EQ(nullptr, parent_mgr.get());
  EXPECT_EQ(1u, child_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
}

TEST_F(BrowserAccessibilityManagerTest,
       DetachedRootReplacementClearsDeferredLoadComplete) {
  ConfigurableDelegate parent_delegate;
  parent_delegate.is_root_frame_ = true;
  ConfigurableDelegate child_delegate;
  child_delegate.is_root_frame_ = false;

  auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
      &parent_delegate);
  auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
      MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
      node_id_delegate_, &child_delegate);

  SendTreeEvents(*child_mgr, {ax::mojom::Event::kLoadComplete},
                 /*set_loaded=*/true);

  ui::AXNodeData new_root;
  new_root.id = 99;
  new_root.role = ax::mojom::Role::kRootWebArea;
  ui::AXTreeUpdate root_swap;
  root_swap.node_id_to_clear = 1;
  root_swap.root_id = 99;
  root_swap.nodes = {new_root};
  ui::AXUpdatesAndEvents bundle;
  bundle.ax_tree_id = child_mgr->GetTreeID();
  bundle.updates.push_back(std::move(root_swap));
  ASSERT_TRUE(child_mgr->OnAccessibilityEvents(bundle));

  ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
  EXPECT_EQ(0u, child_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
}

TEST_F(BrowserAccessibilityManagerTest, ChildAndParentDestructionOrderings) {
  // Destroying a connected child notifies its parent host with
  // CHILDREN_CHANGED.
  {
    ConfigurableDelegate parent_delegate;
    parent_delegate.is_root_frame_ = true;
    ConfigurableDelegate child_delegate;
    child_delegate.is_root_frame_ = false;

    size_t host_children_changed = 0;
    auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
        &parent_delegate);
    auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
        node_id_delegate_, &child_delegate);

    parent_mgr->SetGeneratedEventCallbackForTesting(base::BindLambdaForTesting(
        [&](ui::BrowserAccessibilityManager*, ui::AXEventGenerator::Event type,
            ui::AXNodeID id) {
          if (type == ui::AXEventGenerator::Event::CHILDREN_CHANGED &&
              id == 2) {
            ++host_children_changed;
          }
        }));
    ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
    EXPECT_EQ(1u, host_children_changed);
    child_mgr.reset();
    EXPECT_EQ(2u, host_children_changed);
  }
  // Destroying a parent before its child exits cleanly without UAF.
  {
    ConfigurableDelegate parent_delegate;
    parent_delegate.is_root_frame_ = true;
    ConfigurableDelegate child_delegate;
    child_delegate.is_root_frame_ = false;

    auto parent_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
        &parent_delegate);
    auto child_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0, parent_mgr->GetTreeID()),
        node_id_delegate_, &child_delegate);
    ExposeChildTree(*parent_mgr, 2, child_mgr->GetTreeID());
    parent_mgr.reset();
    child_mgr.reset();
  }
}

// Exhaustively tests able -> detached -> re-attached transitions on a 3-level
// tree (root -> mid -> leaf) where `mid` has no updates while detached and
// `leaf` defers `kLoadComplete` during the detached window, verifying that
// re-attaching `root -> mid` (or restoring root readiness without a prior
// blocked root update) cascades down through already-connected `mid` to flush
// `leaf`.
TEST_F(BrowserAccessibilityManagerTest,
       ExhaustiveGrandchildReconnectCascadePermutations) {
  enum class DetachMode { kClearHostChildTreeId, kHideRootWithoutUpdate };
  for (DetachMode detach_mode : {DetachMode::kClearHostChildTreeId,
                                 DetachMode::kHideRootWithoutUpdate}) {
    std::array<size_t, 3> perm = {0, 1, 2};
    do {
      SCOPED_TRACE(testing::Message()
                   << "detach_mode=" << static_cast<int>(detach_mode)
                   << " perm=[" << perm[0] << "," << perm[1] << "," << perm[2]
                   << "]");
      ConfigurableDelegate root_delegate;
      root_delegate.is_root_frame_ = true;
      ConfigurableDelegate mid_delegate;
      mid_delegate.is_root_frame_ = false;
      ConfigurableDelegate leaf_delegate;
      leaf_delegate.is_root_frame_ = false;

      auto root_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
          &root_delegate);
      auto mid_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/1, root_mgr->GetTreeID()),
          node_id_delegate_, &mid_delegate);
      auto leaf_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/0, mid_mgr->GetTreeID()),
          node_id_delegate_, &leaf_delegate);

      // Establish initial fully-connected, able-to-fire 3-level tree.
      ExposeChildTree(*root_mgr, 2, mid_mgr->GetTreeID());
      ExposeChildTree(*mid_mgr, 2, leaf_mgr->GetTreeID());
      ASSERT_EQ(0u,
                leaf_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));

      // Detach or hide the root WITHOUT sending any update to `mid` (or `root`
      // in the hide case), leaving `mid->connected_to_parent_tree_node_ ==
      // true`.
      if (detach_mode == DetachMode::kClearHostChildTreeId) {
        ui::AXNodeData host;
        host.id = 2;
        host.role = ax::mojom::Role::kIframe;
        ui::AXTreeUpdate detach_update;
        detach_update.nodes = {host};
        ui::AXUpdatesAndEvents bundle;
        bundle.ax_tree_id = root_mgr->GetTreeID();
        bundle.updates.push_back(std::move(detach_update));
        ASSERT_TRUE(root_mgr->OnAccessibilityEvents(bundle));
      } else {
        root_delegate.can_fire_events_ = false;
        mid_delegate.can_fire_events_ = false;
        leaf_delegate.can_fire_events_ = false;
      }

      // Permute:
      // 0: `leaf` receives `kLoadComplete` (deferred if still detached/hidden).
      // 1: `root` re-exposes `mid` (or becomes able to fire again and updates).
      // 2: `root` receives an extra idle update.
      std::array<bool, 3> done = {};
      for (size_t step : perm) {
        SCOPED_TRACE(testing::Message() << "step=" << step);
        switch (step) {
          case 0:
            SendTreeEvents(*leaf_mgr, {ax::mojom::Event::kLoadComplete},
                           /*set_loaded=*/true);
            break;
          case 1:
            if (detach_mode == DetachMode::kClearHostChildTreeId) {
              ExposeChildTree(*root_mgr, 2, mid_mgr->GetTreeID());
            } else {
              root_delegate.can_fire_events_ = true;
              mid_delegate.can_fire_events_ = true;
              leaf_delegate.can_fire_events_ = true;
              SendTreeEvents(*root_mgr, {});
            }
            break;
          case 2:
            SendTreeEvents(*root_mgr, {});
            break;
        }
        done[step] = true;

        const size_t expected_leaf_lc = (done[0] && done[1]) ? 1u : 0u;
        ASSERT_EQ(expected_leaf_lc,
                  leaf_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
      }

      // Idempotence check.
      SendTreeEvents(*root_mgr, {});
      SendTreeEvents(*mid_mgr, {});
      SendTreeEvents(*leaf_mgr, {});
      EXPECT_EQ(1u,
                leaf_mgr->CountSourceEvent(ax::mojom::Event::kLoadComplete));
    } while (std::next_permutation(perm.begin(), perm.end()));
  }
}

// Exhaustively tests all 5! = 120 arrival orderings of a parent hosting two
// sibling child trees (root -> {child_a, child_b}) across activation state and
// independent sibling load batches, plus simultaneous single-batch exposure and
// mid-loop sibling destruction re-entrancy.
TEST_F(BrowserAccessibilityManagerTest,
       ExhaustiveTwoSiblingChildTreePermutations) {
  for (bool page_initially_blocked : {false, true}) {
    for (bool child_a_loads : {false, true}) {
      for (bool child_b_loads : {false, true}) {
        std::array<size_t, 5> perm = {0, 1, 2, 3, 4};
        do {
          SCOPED_TRACE(testing::Message()
                       << "page_blocked=" << page_initially_blocked
                       << " a_loads=" << child_a_loads
                       << " b_loads=" << child_b_loads << " perm=[" << perm[0]
                       << "," << perm[1] << "," << perm[2] << "," << perm[3]
                       << "," << perm[4] << "]");
          ConfigurableDelegate root_delegate;
          root_delegate.is_root_frame_ = true;
          root_delegate.can_fire_events_ = !page_initially_blocked;

          ConfigurableDelegate child_a_delegate;
          child_a_delegate.is_root_frame_ = false;
          child_a_delegate.can_fire_events_ = !page_initially_blocked;

          ConfigurableDelegate child_b_delegate;
          child_b_delegate.is_root_frame_ = false;
          child_b_delegate.can_fire_events_ = !page_initially_blocked;

          bool host_a_children_changed = false;
          bool host_b_children_changed = false;
          auto root_mgr =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/2), node_id_delegate_,
                  &root_delegate);
          auto child_a =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
                  node_id_delegate_, &child_a_delegate);
          auto child_b =
              RecordingSourceEventBrowserAccessibilityManager::Create(
                  MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
                  node_id_delegate_, &child_b_delegate);

          root_mgr->SetGeneratedEventCallbackForTesting(
              base::BindLambdaForTesting([&](ui::BrowserAccessibilityManager*,
                                             ui::AXEventGenerator::Event type,
                                             ui::AXNodeID id) {
                if (type == ui::AXEventGenerator::Event::CHILDREN_CHANGED) {
                  if (id == 2) {
                    host_a_children_changed = true;
                  } else if (id == 3) {
                    host_b_children_changed = true;
                  }
                }
              }));

          std::array<bool, 5> done = {};
          for (size_t step : perm) {
            SCOPED_TRACE(testing::Message() << "step=" << step);
            switch (step) {
              case 0:  // Page becomes able to fire events (root update only).
                root_delegate.can_fire_events_ = true;
                child_a_delegate.can_fire_events_ = true;
                child_b_delegate.can_fire_events_ = true;
                SendTreeEvents(*root_mgr, {});
                break;
              case 1:  // Root exposes child_a on host 2.
                ExposeChildTree(*root_mgr, 2, child_a->GetTreeID());
                break;
              case 2:  // Root exposes child_b on host 3.
                ExposeChildTree(*root_mgr, 3, child_b->GetTreeID());
                break;
              case 3:  // child_a receives its load batch.
                SendTreeEvents(*child_a,
                               {child_a_loads ? ax::mojom::Event::kLoadComplete
                                              : ax::mojom::Event::kLoadStart},
                               /*set_loaded=*/child_a_loads);
                break;
              case 4:  // child_b receives its load batch.
                SendTreeEvents(*child_b,
                               {child_b_loads ? ax::mojom::Event::kLoadComplete
                                              : ax::mojom::Event::kLoadStart},
                               /*set_loaded=*/child_b_loads);
                break;
            }
            done[step] = true;

            const bool page_ready = !page_initially_blocked || done[0];
            const size_t expected_a_lc =
                (child_a_loads && done[3] && page_ready && done[1]) ? 1u : 0u;
            const size_t expected_b_lc =
                (child_b_loads && done[4] && page_ready && done[2]) ? 1u : 0u;
            ASSERT_EQ(expected_a_lc, child_a->CountSourceEvent(
                                         ax::mojom::Event::kLoadComplete));
            ASSERT_EQ(expected_b_lc, child_b->CountSourceEvent(
                                         ax::mojom::Event::kLoadComplete));
          }

          EXPECT_TRUE(host_a_children_changed);
          EXPECT_TRUE(host_b_children_changed);

          const size_t final_a_lc =
              child_a->CountSourceEvent(ax::mojom::Event::kLoadComplete);
          const size_t final_b_lc =
              child_b->CountSourceEvent(ax::mojom::Event::kLoadComplete);
          SendTreeEvents(*root_mgr, {});
          SendTreeEvents(*child_a, {});
          SendTreeEvents(*child_b, {});
          EXPECT_EQ(final_a_lc,
                    child_a->CountSourceEvent(ax::mojom::Event::kLoadComplete));
          EXPECT_EQ(final_b_lc,
                    child_b->CountSourceEvent(ax::mojom::Event::kLoadComplete));
        } while (std::next_permutation(perm.begin(), perm.end()));
      }
    }
  }

  // Simultaneous single-batch exposure of both siblings, where the first
  // sibling's kLoadComplete synchronously destroys the second sibling.
  {
    ConfigurableDelegate root_delegate;
    root_delegate.is_root_frame_ = true;
    ConfigurableDelegate child_a_delegate;
    child_a_delegate.is_root_frame_ = false;
    ConfigurableDelegate child_b_delegate;
    child_b_delegate.is_root_frame_ = false;

    size_t total_lc = 0;
    auto root_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/2), node_id_delegate_,
        &root_delegate);
    auto child_a = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
        node_id_delegate_, &child_a_delegate);
    auto child_b = RecordingSourceEventBrowserAccessibilityManager::Create(
        MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
        node_id_delegate_, &child_b_delegate);

    auto destroy_other =
        [&](std::unique_ptr<RecordingSourceEventBrowserAccessibilityManager>*
                other) {
          return base::BindLambdaForTesting([&, other](ax::mojom::Event type) {
            if (type == ax::mojom::Event::kLoadComplete) {
              ++total_lc;
              other->reset();
            }
          });
        };
    child_a->SetOnSourceEventCallback(destroy_other(&child_b));
    child_b->SetOnSourceEventCallback(destroy_other(&child_a));

    SendTreeEvents(*child_a, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    SendTreeEvents(*child_b, {ax::mojom::Event::kLoadComplete},
                   /*set_loaded=*/true);
    ExposeChildTrees(*root_mgr,
                     {{2, child_a->GetTreeID()}, {3, child_b->GetTreeID()}});
    EXPECT_EQ(1u, total_lc);
    EXPECT_TRUE(child_a == nullptr || child_b == nullptr);
  }
}

// Exhaustively tests all 4! = 24 arrival orderings of swapping an iframe host's
// kChildTreeId from child_old to child_new (e.g. iframe.src/srcdoc navigation),
// verifying stale child_tree_id_reverse_map_ pruning, disconnection of
// child_old, and exact kLoadComplete delivery on child_new.
TEST_F(BrowserAccessibilityManagerTest,
       ExhaustiveIframeChildTreeSwapPermutations) {
  for (bool destroy_old_after_swap : {false, true}) {
    std::array<size_t, 4> perm = {0, 1, 2, 3};
    do {
      SCOPED_TRACE(testing::Message()
                   << "destroy_old=" << destroy_old_after_swap << " perm=["
                   << perm[0] << "," << perm[1] << "," << perm[2] << ","
                   << perm[3] << "]");
      ConfigurableDelegate root_delegate;
      root_delegate.is_root_frame_ = true;
      ConfigurableDelegate old_delegate;
      old_delegate.is_root_frame_ = false;
      ConfigurableDelegate new_delegate;
      new_delegate.is_root_frame_ = false;

      auto root_mgr = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/1), node_id_delegate_,
          &root_delegate);
      auto child_old = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
          node_id_delegate_, &old_delegate);
      auto child_new = RecordingSourceEventBrowserAccessibilityManager::Create(
          MakeDocWithIframes(/*iframe_count=*/0, root_mgr->GetTreeID()),
          node_id_delegate_, &new_delegate);
      const ui::AXTreeID old_id = child_old->GetTreeID();
      const ui::AXTreeID new_id = child_new->GetTreeID();

      // Establish initial iframe connection to child_old before the swap.
      ExposeChildTree(*root_mgr, 2, old_id);
      SendTreeEvents(*child_old, {ax::mojom::Event::kLoadComplete},
                     /*set_loaded=*/true);
      ASSERT_EQ(1u,
                child_old->CountSourceEvent(ax::mojom::Event::kLoadComplete));

      // Permute the 4 post-navigation events:
      // 0: parent swaps host 2 from child_old -> child_new.
      // 1: child_new sends kLoadComplete.
      // 2: child_old receives a trailing update (or is destroyed).
      // 3: parent receives an extra idle update.
      std::array<bool, 4> done = {};
      for (size_t step : perm) {
        SCOPED_TRACE(testing::Message() << "step=" << step);
        switch (step) {
          case 0:
            ExposeChildTree(*root_mgr, 2, new_id);
            EXPECT_FALSE(
                root_mgr->ax_tree()->child_tree_id_reverse_map().contains(
                    old_id));
            EXPECT_TRUE(
                root_mgr->ax_tree()->child_tree_id_reverse_map().contains(
                    new_id));
            if (destroy_old_after_swap) {
              child_old.reset();
            }
            break;
          case 1:
            SendTreeEvents(*child_new, {ax::mojom::Event::kLoadComplete},
                           /*set_loaded=*/true);
            break;
          case 2:
            if (child_old) {
              SendTreeEvents(*child_old, {});
            }
            break;
          case 3:
            SendTreeEvents(*root_mgr, {});
            break;
        }
        done[step] = true;

        const size_t expected_new_lc = (done[0] && done[1]) ? 1u : 0u;
        ASSERT_EQ(expected_new_lc,
                  child_new->CountSourceEvent(ax::mojom::Event::kLoadComplete));
        if (child_old) {
          ASSERT_EQ(
              1u, child_old->CountSourceEvent(ax::mojom::Event::kLoadComplete));
        }
      }
    } while (std::next_permutation(perm.begin(), perm.end()));
  }
}

}  // namespace content
