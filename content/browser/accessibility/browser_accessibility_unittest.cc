// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/browser_accessibility.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/accessibility/platform/test_ax_node_id_delegate.h"
#include "ui/accessibility/platform/test_ax_platform_tree_manager_delegate.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/native_ui_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#endif

namespace content {

namespace {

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

gfx::AcceleratedWidget MakeAcceleratedWidget(uintptr_t value) {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
  return reinterpret_cast<gfx::AcceleratedWidget>(value);
#else
  return static_cast<gfx::AcceleratedWidget>(value);
#endif
}

}  // namespace

using RetargetEventType = ui::AXTreeManager::RetargetEventType;

class BrowserAccessibilityTest : public ::testing::Test {
 public:
  BrowserAccessibilityTest();

  BrowserAccessibilityTest(const BrowserAccessibilityTest&) = delete;
  BrowserAccessibilityTest& operator=(const BrowserAccessibilityTest&) = delete;

  ~BrowserAccessibilityTest() override;

 protected:
  std::unique_ptr<ui::TestAXPlatformTreeManagerDelegate>
      test_browser_accessibility_delegate_;
  ui::TestAXNodeIdDelegate node_id_delegate_;

 private:
  void SetUp() override;

  BrowserTaskEnvironment task_environment_;
};

BrowserAccessibilityTest::BrowserAccessibilityTest() {}

BrowserAccessibilityTest::~BrowserAccessibilityTest() = default;

void BrowserAccessibilityTest::SetUp() {
  test_browser_accessibility_delegate_ =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
}

TEST_F(BrowserAccessibilityTest, TestCanFireEvents) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("One two three.");

  ui::AXNodeData para1;
  para1.id = 11;
  para1.role = ax::mojom::Role::kParagraph;
  para1.child_ids.push_back(text1.id);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids.push_back(para1.id);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, para1, text1), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  EXPECT_FALSE(root_obj->IsLeaf());
  EXPECT_TRUE(root_obj->CanFireEvents());

  ui::BrowserAccessibility* para_obj = root_obj->PlatformGetChild(0);
  EXPECT_TRUE(para_obj->CanFireEvents());
#if BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(para_obj->IsLeaf());
#else
  EXPECT_FALSE(para_obj->IsLeaf());
#endif

  ui::BrowserAccessibility* text_obj = manager->GetFromID(111);
  EXPECT_TRUE(text_obj->IsLeaf());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(text_obj->CanFireEvents());
#endif
  ui::BrowserAccessibility* retarget =
      manager->RetargetBrowserAccessibilityForEvents(
          text_obj, RetargetEventType::RetargetEventTypeBlinkHover);
  EXPECT_TRUE(retarget->CanFireEvents());

  manager.reset();
}

TEST_F(BrowserAccessibilityTest, CaretBrowsingVisibleCaretIsWhereSelectionIs) {
  ui::AXNodeData text1;
  text1.id = 111;
  text1.role = ax::mojom::Role::kStaticText;
  text1.SetName("Paragraph one text.");

  ui::AXNodeData para1;
  para1.id = 11;
  para1.role = ax::mojom::Role::kParagraph;
  para1.child_ids.push_back(text1.id);

  ui::AXNodeData text2;
  text2.id = 222;
  text2.role = ax::mojom::Role::kStaticText;
  text2.SetName("Paragraph two text.");

  ui::AXNodeData para2;
  para2.id = 22;
  para2.role = ax::mojom::Role::kParagraph;
  para2.child_ids.push_back(text2.id);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {para1.id, para2.id};

  ui::AXTreeUpdate update =
      MakeAXTreeUpdateForTesting(root, para1, text1, para2, text2);
  // A collapsed selection, i.e. a caret, in the first paragraph.
  update.has_tree_data = true;
  update.tree_data.sel_anchor_object_id = text1.id;
  update.tree_data.sel_anchor_offset = 5;
  update.tree_data.sel_focus_object_id = text1.id;
  update.tree_data.sel_focus_offset = 5;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          update, node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* para1_obj = manager->GetFromID(para1.id);
  ui::BrowserAccessibility* para2_obj = manager->GetFromID(para2.id);
  ASSERT_NE(nullptr, para1_obj);
  ASSERT_NE(nullptr, para2_obj);

  // Without Caret Browsing, a collapsed selection in non-editable content is
  // not visible anywhere.
  EXPECT_FALSE(para1_obj->HasVisibleCaretOrSelection());
  EXPECT_FALSE(para2_obj->HasVisibleCaretOrSelection());

  // With Caret Browsing, it is visible, but only in the paragraph which
  // actually contains it.
  ui::AXPlatform::GetInstance().SetCaretBrowsingState(true);
  EXPECT_TRUE(para1_obj->HasVisibleCaretOrSelection());
  EXPECT_FALSE(para2_obj->HasVisibleCaretOrSelection());
  ui::AXPlatform::GetInstance().SetCaretBrowsingState(false);

  manager.reset();
}

TEST_F(BrowserAccessibilityTest,
       ViewsTreeUsesManagerDelegateForNativeAccessibilityEvents) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityTreeForViews);

  // Use a minimal tree to exercise the event targeting logic.
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;

  // Simulate a non-root manager without a root delegate so the Views tree must
  // fall back to its own delegate for the widget lookup.
  test_browser_accessibility_delegate_->is_root_frame_ = false;
  test_browser_accessibility_delegate_->is_web_content_source_ = false;
  const gfx::AcceleratedWidget expected_widget = MakeAcceleratedWidget(0x1234);
  test_browser_accessibility_delegate_->accelerated_widget_ = expected_widget;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_obj);
  EXPECT_FALSE(root_obj->IsWebContent());

  EXPECT_EQ(expected_widget, root_obj->GetTargetForNativeAccessibilityEvent());
}

TEST_F(BrowserAccessibilityTest,
       ViewsAndWebTreesProduceDistinctAcceleratedWidgets) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityTreeForViews);

  const gfx::AcceleratedWidget views_widget = MakeAcceleratedWidget(0x1111);
  const gfx::AcceleratedWidget web_widget = MakeAcceleratedWidget(0x2222);
  const gfx::AcceleratedWidget inner_delegate_widget =
      MakeAcceleratedWidget(0x3333);

  ui::AXTreeID views_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID web_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID inner_web_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData views_root;
  views_root.id = 1;
  views_root.role = ax::mojom::Role::kWindow;
  views_root.child_ids = {2};

  ui::AXNodeData views_child;
  views_child.id = 2;
  views_child.role = ax::mojom::Role::kClient;
  views_child.AddChildTreeId(web_tree_id);

  ui::AXTreeUpdate views_update =
      MakeAXTreeUpdateForTesting(views_root, views_child);
  views_update.tree_data.tree_id = views_tree_id;
  views_update.root_id = views_root.id;
  views_update.has_tree_data = true;

  ui::AXNodeData web_root;
  web_root.id = 10;
  web_root.role = ax::mojom::Role::kRootWebArea;
  web_root.child_ids = {11};

  ui::AXNodeData web_child_host;
  web_child_host.id = 11;
  web_child_host.role = ax::mojom::Role::kGenericContainer;
  web_child_host.AddChildTreeId(inner_web_tree_id);

  ui::AXTreeUpdate web_update =
      MakeAXTreeUpdateForTesting(web_root, web_child_host);
  web_update.tree_data.tree_id = web_tree_id;
  web_update.root_id = web_root.id;
  web_update.has_tree_data = true;

  ui::AXNodeData inner_web_root;
  inner_web_root.id = 20;
  inner_web_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate inner_web_update =
      MakeAXTreeUpdateForTesting(inner_web_root);
  inner_web_update.tree_data.tree_id = inner_web_tree_id;
  inner_web_update.tree_data.parent_tree_id = web_tree_id;
  inner_web_update.root_id = inner_web_root.id;
  inner_web_update.has_tree_data = true;

  auto views_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  views_delegate->is_root_frame_ = true;
  views_delegate->is_web_content_source_ = false;
  views_delegate->accelerated_widget_ = views_widget;

  auto web_delegate = std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  web_delegate->is_root_frame_ = true;
  web_delegate->is_web_content_source_ = true;
  web_delegate->accelerated_widget_ = web_widget;

  auto inner_web_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  inner_web_delegate->is_root_frame_ = false;
  inner_web_delegate->is_web_content_source_ = true;
  inner_web_delegate->accelerated_widget_ = inner_delegate_widget;

  std::unique_ptr<ui::BrowserAccessibilityManager> views_manager(
      CreateBrowserAccessibilityManager(views_update, node_id_delegate_,
                                        views_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> web_manager(
      CreateBrowserAccessibilityManager(web_update, node_id_delegate_,
                                        web_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> inner_web_manager(
      CreateBrowserAccessibilityManager(inner_web_update, node_id_delegate_,
                                        inner_web_delegate.get()));

  ui::BrowserAccessibility* views_root_obj =
      views_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, views_root_obj);
  ui::BrowserAccessibility* web_root_obj =
      web_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, web_root_obj);
  ui::BrowserAccessibility* inner_web_root_obj =
      inner_web_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, inner_web_root_obj);

  EXPECT_FALSE(views_root_obj->IsWebContent());
  EXPECT_TRUE(web_root_obj->IsWebContent());
  EXPECT_TRUE(inner_web_root_obj->IsWebContent());

  EXPECT_EQ(views_widget,
            views_root_obj->GetTargetForNativeAccessibilityEvent());
  EXPECT_EQ(web_widget, web_root_obj->GetTargetForNativeAccessibilityEvent());
  EXPECT_EQ(web_widget,
            inner_web_root_obj->GetTargetForNativeAccessibilityEvent());
}

TEST_F(BrowserAccessibilityTest,
       GetDelegateForNativeViewUsesRootFrameOnlyForWebContent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityTreeForViews);

  ui::AXTreeID views_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID web_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID inner_web_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData views_root;
  views_root.id = 1;
  views_root.role = ax::mojom::Role::kWindow;

  ui::AXTreeUpdate views_update = MakeAXTreeUpdateForTesting(views_root);
  views_update.tree_data.tree_id = views_tree_id;
  views_update.root_id = views_root.id;
  views_update.has_tree_data = true;

  ui::AXNodeData web_root;
  web_root.id = 10;
  web_root.role = ax::mojom::Role::kRootWebArea;
  web_root.child_ids = {11};

  ui::AXNodeData web_child_host;
  web_child_host.id = 11;
  web_child_host.role = ax::mojom::Role::kGenericContainer;
  web_child_host.AddChildTreeId(inner_web_tree_id);

  ui::AXTreeUpdate web_update =
      MakeAXTreeUpdateForTesting(web_root, web_child_host);
  web_update.tree_data.tree_id = web_tree_id;
  web_update.root_id = web_root.id;
  web_update.has_tree_data = true;

  ui::AXNodeData inner_web_root;
  inner_web_root.id = 20;
  inner_web_root.role = ax::mojom::Role::kRootWebArea;

  ui::AXTreeUpdate inner_web_update =
      MakeAXTreeUpdateForTesting(inner_web_root);
  inner_web_update.tree_data.tree_id = inner_web_tree_id;
  inner_web_update.tree_data.parent_tree_id = web_tree_id;
  inner_web_update.root_id = inner_web_root.id;
  inner_web_update.has_tree_data = true;

  auto views_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  views_delegate->is_root_frame_ = false;
  views_delegate->is_web_content_source_ = false;

  auto web_delegate = std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  web_delegate->is_root_frame_ = true;
  web_delegate->is_web_content_source_ = true;

  auto inner_web_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  inner_web_delegate->is_root_frame_ = false;
  inner_web_delegate->is_web_content_source_ = true;

  std::unique_ptr<ui::BrowserAccessibilityManager> views_manager(
      CreateBrowserAccessibilityManager(views_update, node_id_delegate_,
                                        views_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> web_manager(
      CreateBrowserAccessibilityManager(web_update, node_id_delegate_,
                                        web_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> inner_web_manager(
      CreateBrowserAccessibilityManager(inner_web_update, node_id_delegate_,
                                        inner_web_delegate.get()));

  EXPECT_EQ(views_delegate.get(), views_manager->GetDelegateForNativeView());
  EXPECT_EQ(web_delegate.get(), web_manager->GetDelegateForNativeView());
  EXPECT_EQ(web_delegate.get(), inner_web_manager->GetDelegateForNativeView());
}

TEST_F(BrowserAccessibilityTest, NonWebContentBoundsResolveWithinTheirOwnTree) {
  // A Views tree never reports itself as a root frame, so nothing above it can
  // contribute an offset.
  test_browser_accessibility_delegate_->is_root_frame_ = false;
  test_browser_accessibility_delegate_->is_web_content_source_ = false;
  test_browser_accessibility_delegate_->view_bounds_ =
      gfx::Rect(100, 200, 400, 500);

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kWindow;
  root.relative_bounds.bounds = gfx::RectF(0, 0, 400, 500);
  root.child_ids = {2};

  ui::AXNodeData container;
  container.id = 2;
  container.role = ax::mojom::Role::kGroup;
  container.relative_bounds.bounds = gfx::RectF(10, 20, 200, 300);
  container.child_ids = {3};

  ui::AXNodeData child;
  child.id = 3;
  child.role = ax::mojom::Role::kButton;
  child.relative_bounds.offset_container_id = 2;
  child.relative_bounds.bounds = gfx::RectF(5, 7, 50, 30);

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, container, child), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  EXPECT_EQ(gfx::Rect(15, 27, 50, 30), manager->GetFromID(3)->GetBoundsRect(
                                           ui::AXCoordinateSystem::kRootFrame,
                                           ui::AXClippingBehavior::kUnclipped));
  EXPECT_EQ(
      gfx::Rect(10, 20, 200, 300),
      manager->GetFromID(2)->GetBoundsRect(ui::AXCoordinateSystem::kRootFrame,
                                           ui::AXClippingBehavior::kUnclipped));

  EXPECT_EQ(nullptr, manager->GetDelegateFromRootManager());
  EXPECT_EQ(test_browser_accessibility_delegate_.get(),
            manager->GetDelegateForNativeView());

  const gfx::Vector2d screen_offset =
      manager->GetViewBoundsInScreenCoordinates().OffsetFromOrigin();
  EXPECT_FALSE(screen_offset.IsZero());
  EXPECT_EQ(
      gfx::Rect(15, 27, 50, 30) + screen_offset,
      manager->GetFromID(3)->GetBoundsRect(ui::AXCoordinateSystem::kScreenDIPs,
                                           ui::AXClippingBehavior::kUnclipped));
  EXPECT_EQ(gfx::Rect(15, 27, 50, 30), manager->GetFromID(3)->GetBoundsRect(
                                           ui::AXCoordinateSystem::kFrame,
                                           ui::AXClippingBehavior::kUnclipped));
}

TEST_F(BrowserAccessibilityTest, NonWebContentBoundsDoNotComposeAcrossTrees) {
  const ui::AXTreeID host_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  const ui::AXTreeID hosted_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData host_root;
  host_root.id = 1;
  host_root.role = ax::mojom::Role::kWindow;
  host_root.relative_bounds.bounds = gfx::RectF(0, 0, 400, 500);
  host_root.child_ids = {2};

  ui::AXNodeData host_view;
  host_view.id = 2;
  host_view.role = ax::mojom::Role::kGroup;
  host_view.relative_bounds.bounds = gfx::RectF(50, 60, 100, 100);
  host_view.AddChildTreeId(hosted_tree_id);

  ui::AXTreeUpdate host_update =
      MakeAXTreeUpdateForTesting(host_root, host_view);
  host_update.tree_data.tree_id = host_tree_id;
  host_update.root_id = host_root.id;
  host_update.has_tree_data = true;

  ui::AXNodeData hosted_root;
  hosted_root.id = 10;
  hosted_root.role = ax::mojom::Role::kWindow;
  hosted_root.relative_bounds.bounds = gfx::RectF(0, 0, 200, 150);
  hosted_root.child_ids = {11};

  ui::AXNodeData hosted_child;
  hosted_child.id = 11;
  hosted_child.role = ax::mojom::Role::kButton;
  hosted_child.relative_bounds.bounds = gfx::RectF(5, 7, 40, 30);

  ui::AXTreeUpdate hosted_update =
      MakeAXTreeUpdateForTesting(hosted_root, hosted_child);
  hosted_update.tree_data.tree_id = hosted_tree_id;
  hosted_update.tree_data.parent_tree_id = host_tree_id;
  hosted_update.root_id = hosted_root.id;
  hosted_update.has_tree_data = true;

  auto host_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  host_delegate->is_root_frame_ = false;
  host_delegate->is_web_content_source_ = false;

  auto hosted_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  hosted_delegate->is_root_frame_ = false;
  hosted_delegate->is_web_content_source_ = false;

  std::unique_ptr<ui::BrowserAccessibilityManager> host_manager(
      CreateBrowserAccessibilityManager(host_update, node_id_delegate_,
                                        host_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> hosted_manager(
      CreateBrowserAccessibilityManager(hosted_update, node_id_delegate_,
                                        hosted_delegate.get()));

  ASSERT_NE(nullptr,
            hosted_manager->GetBrowserAccessibilityRoot()->PlatformGetParent());

  EXPECT_EQ(hosted_delegate.get(), hosted_manager->GetDelegateForNativeView());

  EXPECT_EQ(gfx::Rect(5, 7, 40, 30),
            hosted_manager->GetFromID(11)->GetBoundsRect(
                ui::AXCoordinateSystem::kRootFrame,
                ui::AXClippingBehavior::kUnclipped));
}

TEST_F(BrowserAccessibilityTest, WebContentBoundsComposeAcrossTrees) {
  const ui::AXTreeID parent_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  const ui::AXTreeID child_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData parent_root;
  parent_root.id = 1;
  parent_root.role = ax::mojom::Role::kRootWebArea;
  parent_root.relative_bounds.bounds = gfx::RectF(0, 0, 400, 500);
  parent_root.child_ids = {2};

  ui::AXNodeData iframe;
  iframe.id = 2;
  iframe.role = ax::mojom::Role::kIframe;
  iframe.relative_bounds.bounds = gfx::RectF(50, 60, 100, 100);
  iframe.AddChildTreeId(child_tree_id);

  ui::AXTreeUpdate parent_update =
      MakeAXTreeUpdateForTesting(parent_root, iframe);
  parent_update.tree_data.tree_id = parent_tree_id;
  parent_update.root_id = parent_root.id;
  parent_update.has_tree_data = true;

  ui::AXNodeData child_root;
  child_root.id = 10;
  child_root.role = ax::mojom::Role::kRootWebArea;
  child_root.relative_bounds.bounds = gfx::RectF(0, 0, 100, 100);
  child_root.child_ids = {11};

  ui::AXNodeData child_node;
  child_node.id = 11;
  child_node.role = ax::mojom::Role::kButton;
  child_node.relative_bounds.bounds = gfx::RectF(5, 7, 40, 30);

  ui::AXTreeUpdate child_update =
      MakeAXTreeUpdateForTesting(child_root, child_node);
  child_update.tree_data.tree_id = child_tree_id;
  child_update.tree_data.parent_tree_id = parent_tree_id;
  child_update.root_id = child_root.id;
  child_update.has_tree_data = true;

  auto parent_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  parent_delegate->is_root_frame_ = true;

  auto child_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  child_delegate->is_root_frame_ = false;

  std::unique_ptr<ui::BrowserAccessibilityManager> parent_manager(
      CreateBrowserAccessibilityManager(parent_update, node_id_delegate_,
                                        parent_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_update, node_id_delegate_,
                                        child_delegate.get()));

  ASSERT_NE(nullptr,
            child_manager->GetBrowserAccessibilityRoot()->PlatformGetParent());

  EXPECT_EQ(parent_delegate.get(), child_manager->GetDelegateFromRootManager());
  EXPECT_EQ(parent_delegate.get(), child_manager->GetDelegateForNativeView());

  EXPECT_EQ(gfx::Rect(55, 67, 40, 30),
            child_manager->GetFromID(11)->GetBoundsRect(
                ui::AXCoordinateSystem::kRootFrame,
                ui::AXClippingBehavior::kUnclipped));
}

TEST_F(BrowserAccessibilityTest,
       WebContentHostedInViewsIsAnchoredByItsOwnView) {
  const ui::AXTreeID views_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  const ui::AXTreeID web_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData views_root;
  views_root.id = 1;
  views_root.role = ax::mojom::Role::kWindow;
  views_root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);
  views_root.child_ids = {2};

  // Models views::WebView, which points at the primary main frame's tree but
  // never becomes that tree's parent tree.
  ui::AXNodeData web_view;
  web_view.id = 2;
  web_view.role = ax::mojom::Role::kClient;
  web_view.relative_bounds.bounds = gfx::RectF(50, 60, 700, 500);
  web_view.AddChildTreeId(web_tree_id);

  ui::AXTreeUpdate views_update =
      MakeAXTreeUpdateForTesting(views_root, web_view);
  views_update.tree_data.tree_id = views_tree_id;
  views_update.root_id = views_root.id;
  views_update.has_tree_data = true;

  ui::AXNodeData web_root;
  web_root.id = 10;
  web_root.role = ax::mojom::Role::kRootWebArea;
  web_root.relative_bounds.bounds = gfx::RectF(0, 0, 700, 500);
  web_root.child_ids = {11};

  ui::AXNodeData web_node;
  web_node.id = 11;
  web_node.role = ax::mojom::Role::kButton;
  web_node.relative_bounds.bounds = gfx::RectF(5, 7, 40, 30);

  ui::AXTreeUpdate web_update = MakeAXTreeUpdateForTesting(web_root, web_node);
  web_update.tree_data.tree_id = web_tree_id;
  web_update.root_id = web_root.id;
  web_update.has_tree_data = true;

  auto views_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  views_delegate->is_root_frame_ = false;
  views_delegate->is_web_content_source_ = false;
  views_delegate->view_bounds_ = gfx::Rect(100, 200, 800, 600);

  auto web_delegate = std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  web_delegate->is_root_frame_ = true;
  web_delegate->is_web_content_source_ = true;
  web_delegate->view_bounds_ = gfx::Rect(150, 260, 700, 500);

  std::unique_ptr<ui::BrowserAccessibilityManager> views_manager(
      CreateBrowserAccessibilityManager(views_update, node_id_delegate_,
                                        views_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> web_manager(
      CreateBrowserAccessibilityManager(web_update, node_id_delegate_,
                                        web_delegate.get()));

  // A web tree's parent tree is always another web frame's tree, so the walk
  // out of the web tree stops here instead of reaching the hosting Views tree.
  EXPECT_EQ(ui::AXTreeIDUnknown(), web_manager->GetParentTreeID());
  EXPECT_EQ(nullptr,
            web_manager->GetBrowserAccessibilityRoot()->PlatformGetParent());
  EXPECT_EQ(web_manager.get(), web_manager->GetManagerForRootFrame());
  EXPECT_EQ(web_delegate.get(), web_manager->GetDelegateForNativeView());

  EXPECT_EQ(gfx::Rect(5, 7, 40, 30), web_manager->GetFromID(11)->GetBoundsRect(
                                         ui::AXCoordinateSystem::kRootFrame,
                                         ui::AXClippingBehavior::kUnclipped));
  EXPECT_EQ(
      gfx::Rect(5, 7, 40, 30) +
          web_manager->GetViewBoundsInScreenCoordinates().OffsetFromOrigin(),
      web_manager->GetFromID(11)->GetBoundsRect(
          ui::AXCoordinateSystem::kScreenDIPs,
          ui::AXClippingBehavior::kUnclipped));

  EXPECT_EQ(
      gfx::Rect(50, 60, 700, 500) +
          views_manager->GetViewBoundsInScreenCoordinates().OffsetFromOrigin(),
      views_manager->GetFromID(2)->GetBoundsRect(
          ui::AXCoordinateSystem::kScreenDIPs,
          ui::AXClippingBehavior::kUnclipped));
}

TEST_F(BrowserAccessibilityTest, ViewsAXWebBoundsStopAtRootFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAccessibilityTreeForViews);

  const ui::AXTreeID views_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  const ui::AXTreeID web_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXNodeData views_root;
  views_root.id = 1;
  views_root.role = ax::mojom::Role::kWindow;
  views_root.child_ids = {2};

  ui::AXNodeData web_view;
  web_view.id = 2;
  web_view.role = ax::mojom::Role::kClient;
  web_view.relative_bounds.bounds = gfx::RectF(50, 60, 700, 500);
  web_view.AddChildTreeId(web_tree_id);

  ui::AXTreeUpdate views_update =
      MakeAXTreeUpdateForTesting(views_root, web_view);
  views_update.tree_data.tree_id = views_tree_id;
  views_update.root_id = views_root.id;
  views_update.has_tree_data = true;

  ui::AXNodeData web_root;
  web_root.id = 10;
  web_root.role = ax::mojom::Role::kRootWebArea;
  web_root.child_ids = {11};

  ui::AXNodeData web_node;
  web_node.id = 11;
  web_node.role = ax::mojom::Role::kButton;
  web_node.relative_bounds.bounds = gfx::RectF(5, 7, 40, 30);

  ui::AXTreeUpdate web_update = MakeAXTreeUpdateForTesting(web_root, web_node);
  web_update.tree_data.tree_id = web_tree_id;
  web_update.tree_data.parent_tree_id = views_tree_id;
  web_update.root_id = web_root.id;
  web_update.has_tree_data = true;

  auto views_delegate =
      std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  views_delegate->is_root_frame_ = false;
  views_delegate->is_web_content_source_ = false;

  auto web_delegate = std::make_unique<ui::TestAXPlatformTreeManagerDelegate>();
  web_delegate->is_root_frame_ = true;
  web_delegate->view_bounds_ = gfx::Rect(150, 260, 700, 500);

  std::unique_ptr<ui::BrowserAccessibilityManager> views_manager(
      CreateBrowserAccessibilityManager(views_update, node_id_delegate_,
                                        views_delegate.get()));
  std::unique_ptr<ui::BrowserAccessibilityManager> web_manager(
      CreateBrowserAccessibilityManager(web_update, node_id_delegate_,
                                        web_delegate.get()));

  ASSERT_EQ(views_manager->GetFromID(web_view.id),
            web_manager->GetBrowserAccessibilityRoot()->PlatformGetParent());

  EXPECT_EQ(gfx::Rect(5, 7, 40, 30), web_manager->GetFromID(11)->GetBoundsRect(
                                         ui::AXCoordinateSystem::kRootFrame,
                                         ui::AXClippingBehavior::kUnclipped));
  EXPECT_EQ(gfx::Rect(155, 267, 40, 30),
            web_manager->GetFromID(11)->GetBoundsRect(
                ui::AXCoordinateSystem::kScreenDIPs,
                ui::AXClippingBehavior::kUnclipped));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)
TEST_F(BrowserAccessibilityTest, PlatformChildIterator) {
  // (i) => node is ignored
  // Parent Tree
  // 1
  // |__________
  // |     |   |
  // 2(i)  3   4
  // |__________________________________
  // |              |      |           |
  // 5              6      7(i)        8(i)
  // |              |      |________
  // |              |      |       |
  // Child Tree     9(i)   10(i)   11
  //                |      |____
  //                |      |   |
  //                12(i)  13  14
  // Child Tree
  // 1
  // |_________
  // |    |   |
  // 2    3   4
  //      |
  //      5
  ui::AXTreeID parent_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXTreeID child_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  ui::AXTreeUpdate parent_tree_update;
  parent_tree_update.tree_data.tree_id = parent_tree_id;
  parent_tree_update.has_tree_data = true;
  parent_tree_update.root_id = 1;
  parent_tree_update.nodes.resize(14);
  parent_tree_update.nodes[0].id = 1;
  parent_tree_update.nodes[0].child_ids = {2, 3, 4};

  parent_tree_update.nodes[1].id = 2;
  parent_tree_update.nodes[1].child_ids = {5, 6, 7, 8};
  parent_tree_update.nodes[1].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[2].id = 3;
  parent_tree_update.nodes[3].id = 4;

  parent_tree_update.nodes[4].id = 5;
  parent_tree_update.nodes[4].AddChildTreeId(child_tree_id);

  parent_tree_update.nodes[5].id = 6;
  parent_tree_update.nodes[5].child_ids = {9};

  parent_tree_update.nodes[6].id = 7;
  parent_tree_update.nodes[6].child_ids = {10, 11};
  parent_tree_update.nodes[6].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[7].id = 8;
  parent_tree_update.nodes[7].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[8].id = 9;
  parent_tree_update.nodes[8].child_ids = {12};
  parent_tree_update.nodes[8].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[9].id = 10;
  parent_tree_update.nodes[9].child_ids = {13, 14};
  parent_tree_update.nodes[9].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[10].id = 11;

  parent_tree_update.nodes[11].id = 12;
  parent_tree_update.nodes[11].AddState(ax::mojom::State::kIgnored);

  parent_tree_update.nodes[12].id = 13;

  parent_tree_update.nodes[13].id = 14;

  ui::AXTreeUpdate child_tree_update;
  child_tree_update.tree_data.tree_id = child_tree_id;
  child_tree_update.tree_data.parent_tree_id = parent_tree_id;
  child_tree_update.has_tree_data = true;
  child_tree_update.root_id = 1;
  child_tree_update.nodes.resize(5);
  child_tree_update.nodes[0].id = 1;
  child_tree_update.nodes[0].child_ids = {2, 3, 4};

  child_tree_update.nodes[1].id = 2;

  child_tree_update.nodes[2].id = 3;
  child_tree_update.nodes[2].child_ids = {5};

  child_tree_update.nodes[3].id = 4;

  child_tree_update.nodes[4].id = 5;

  std::unique_ptr<ui::BrowserAccessibilityManager> parent_manager(
      CreateBrowserAccessibilityManager(parent_tree_update, node_id_delegate_,
                                        nullptr));

  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_tree_update, node_id_delegate_,
                                        nullptr));

  ui::BrowserAccessibility* root_obj =
      parent_manager->GetBrowserAccessibilityRoot();
  // Test traversal
  // PlatformChildren(root_obj) = {5, 6, 13, 15, 11, 3, 4}
  ui::BrowserAccessibility::PlatformChildIterator platform_iterator =
      root_obj->PlatformChildrenBegin();
  EXPECT_EQ(5, platform_iterator->GetId());
  EXPECT_EQ(nullptr, platform_iterator->PlatformGetPreviousSibling());
  EXPECT_EQ(1u, platform_iterator->PlatformChildCount());

  // Test Child-Tree Traversal
  ui::BrowserAccessibility* child_tree_root =
      platform_iterator->PlatformGetFirstChild();
  EXPECT_EQ(1, child_tree_root->GetId());
  ui::BrowserAccessibility::PlatformChildIterator child_tree_iterator =
      child_tree_root->PlatformChildrenBegin();

  EXPECT_EQ(2, child_tree_iterator->GetId());
  ++child_tree_iterator;
  EXPECT_EQ(3, child_tree_iterator->GetId());
  ++child_tree_iterator;
  EXPECT_EQ(4, child_tree_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(6, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(13, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(14, platform_iterator->GetId());

  --platform_iterator;
  EXPECT_EQ(13, platform_iterator->GetId());

  --platform_iterator;
  EXPECT_EQ(6, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(13, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(14, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(11, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(3, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(4, platform_iterator->GetId());

  ++platform_iterator;
  EXPECT_EQ(root_obj->PlatformChildrenEnd(), platform_iterator);

  // test empty list
  // PlatformChildren(3) = {}
  ui::BrowserAccessibility* node2 = parent_manager->GetFromID(3);
  platform_iterator = node2->PlatformChildrenBegin();
  EXPECT_EQ(node2->PlatformChildrenEnd(), platform_iterator);

  // empty list from ignored node
  // PlatformChildren(8) = {}
  ui::BrowserAccessibility* node8 = parent_manager->GetFromID(8);
  platform_iterator = node8->PlatformChildrenBegin();
  EXPECT_EQ(node8->PlatformChildrenEnd(), platform_iterator);

  // non-empty list from ignored node
  // PlatformChildren(10) = {13, 15}
  ui::BrowserAccessibility* node10 = parent_manager->GetFromID(10);
  platform_iterator = node10->PlatformChildrenBegin();
  EXPECT_EQ(13, platform_iterator->GetId());

  // Two UnignoredChildIterators from the same parent at the same position
  // should be equivalent, even in end position.
  platform_iterator = root_obj->PlatformChildrenBegin();
  ui::BrowserAccessibility::PlatformChildIterator platform_iterator2 =
      root_obj->PlatformChildrenBegin();
  auto end = root_obj->PlatformChildrenEnd();
  while (platform_iterator != end) {
    ASSERT_EQ(platform_iterator, platform_iterator2);
    ++platform_iterator;
    ++platform_iterator2;
  }
  ASSERT_EQ(platform_iterator, platform_iterator2);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(USE_ATK)

TEST_F(BrowserAccessibilityTest, GetInnerTextRangeBoundsRect) {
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
  character_offsets1.push_back(6);
  character_offsets1.push_back(11);
  character_offsets1.push_back(16);
  character_offsets1.push_back(21);
  character_offsets1.push_back(26);
  character_offsets1.push_back(29);
  character_offsets1.push_back(29);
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

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

#if BUILDFLAG(IS_ANDROID)
  // Android disallows getting inner text from root accessibility nodes.
  EXPECT_EQ(gfx::Rect(0, 0, 0, 0).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 1, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#else
  // Validate the bounding box of 'H' from root.
  EXPECT_EQ(gfx::Rect(100, 100, 6, 9).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 1, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#endif

  // Validate the bounding box of 'H' from static text.
  EXPECT_EQ(gfx::Rect(100, 100, 6, 9).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 1, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounding box of 'Hello' from static text.
  EXPECT_EQ(gfx::Rect(100, 100, 26, 9).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 5, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounding box of 'Hello, world.' from static text.
  EXPECT_EQ(gfx::Rect(100, 100, 29, 18).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 13, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

#if BUILDFLAG(IS_ANDROID)
  // Android disallows getting inner text from root accessibility nodes.
  EXPECT_EQ(gfx::Rect(0, 0, 0, 0).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 13, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#else
  // Validate the bounding box of 'Hello, world.' from root.
  EXPECT_EQ(gfx::Rect(100, 100, 29, 18).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 13, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#endif
}

TEST_F(BrowserAccessibilityTest, GetInnerTextRangeBoundsRectPlainTextField) {
  // Text area with 'Hello' text
  // rootWebArea
  // ++textField
  // ++++genericContainer
  // ++++++staticText
  // ++++++++inlineTextBox
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.relative_bounds.bounds = gfx::RectF(0, 0, 800, 600);

  ui::AXNodeData textarea;
  textarea.id = 2;
  textarea.role = ax::mojom::Role::kTextField;
  textarea.SetValue("Hello");
  textarea.relative_bounds.bounds = gfx::RectF(100, 100, 150, 20);
  root.child_ids.push_back(2);

  ui::AXNodeData container;
  container.id = 3;
  container.role = ax::mojom::Role::kGenericContainer;
  container.relative_bounds.bounds = textarea.relative_bounds.bounds;
  textarea.child_ids.push_back(3);

  ui::AXNodeData static_text;
  static_text.id = 4;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("Hello");
  static_text.relative_bounds.bounds = gfx::RectF(100, 100, 50, 10);
  container.child_ids.push_back(4);

  ui::AXNodeData inline_text1;
  inline_text1.id = 5;
  inline_text1.role = ax::mojom::Role::kInlineTextBox;
  inline_text1.SetName("Hello");
  inline_text1.relative_bounds.bounds = gfx::RectF(100, 100, 50, 10);
  inline_text1.AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets, {10, 20, 30, 40, 50});

  inline_text1.SetTextDirection(ax::mojom::WritingDirection::kLtr);
  static_text.child_ids.push_back(5);

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, textarea, container, static_text,
                                     inline_text1),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* textarea_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, textarea_accessible);

  // Validate the bounds of 'ell'.
  EXPECT_EQ(gfx::Rect(110, 100, 30, 10),
            textarea_accessible->GetInnerTextRangeBoundsRect(
                1, 4, ui::AXCoordinateSystem::kRootFrame,
                ui::AXClippingBehavior::kUnclipped));
}

TEST_F(BrowserAccessibilityTest, GetInnerTextRangeBoundsRectMultiElement) {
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

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     static_text2, inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);
  ui::BrowserAccessibility* static_text_accessible2 =
      root_accessible->PlatformGetChild(1);
  ASSERT_NE(nullptr, static_text_accessible);

  // Validate the bounds of 'ABC' on the first line.
  EXPECT_EQ(gfx::Rect(0, 20, 33, 9).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 3, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounds of only 'AB' on the first line.
  EXPECT_EQ(gfx::Rect(0, 20, 21, 9).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 2, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounds of only 'BC' on the first line.
  EXPECT_EQ(gfx::Rect(10, 20, 23, 9).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    1, 3, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounds of 'ABC' on the second line.
  EXPECT_EQ(gfx::Rect(10, 40, 33, 9).ToString(),
            static_text_accessible2
                ->GetInnerTextRangeBoundsRect(
                    0, 3, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

#if BUILDFLAG(IS_ANDROID)
  // Android disallows getting inner text from accessibility root nodes.
  EXPECT_EQ(gfx::Rect(0, 0, 0, 0).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 6, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Android disallows getting inner text from accessibility root nodes.
  EXPECT_EQ(gfx::Rect(0, 0, 0, 0).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    2, 4, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#else
  // Validate the bounds of 'ABCABC' from both lines.
  EXPECT_EQ(gfx::Rect(0, 20, 43, 29).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 6, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // Validate the bounds of 'CA' from both lines.
  EXPECT_EQ(gfx::Rect(10, 20, 23, 29).ToString(),
            root_accessible
                ->GetInnerTextRangeBoundsRect(
                    2, 4, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
#endif
}

TEST_F(BrowserAccessibilityTest, GetInnerTextRangeBoundsRectBiDi) {
  // In this example, we assume that the string "123abc" is rendered with "123"
  // going left-to-right and "abc" going right-to-left. In other words,
  // on-screen it would look like "123cba".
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

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text1,
                                     inline_text2),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

  EXPECT_EQ(gfx::Rect(100, 100, 60, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 6, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 10, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 1, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(100, 100, 30, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    0, 3, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(150, 100, 10, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    3, 4, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  EXPECT_EQ(gfx::Rect(130, 100, 30, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    3, 6, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());

  // This range is only two characters, but because of the direction switch
  // the bounds are as wide as four characters.
  EXPECT_EQ(gfx::Rect(120, 100, 40, 20).ToString(),
            static_text_accessible
                ->GetInnerTextRangeBoundsRect(
                    2, 4, ui::AXCoordinateSystem::kRootFrame,
                    ui::AXClippingBehavior::kUnclipped)
                .ToString());
}

TEST_F(BrowserAccessibilityTest, GetInnerTextRangeBoundsRectScrolledWindow) {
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

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text, inline_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));

  browser_accessibility_manager
      ->SetUseRootScrollOffsetsWhenComputingBoundsForTesting(true);

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ui::BrowserAccessibility* static_text_accessible =
      root_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, static_text_accessible);

  if (browser_accessibility_manager
          ->UseRootScrollOffsetsWhenComputingBounds()) {
    EXPECT_EQ(gfx::Rect(75, 50, 16, 9).ToString(),
              static_text_accessible
                  ->GetInnerTextRangeBoundsRect(
                      0, 3, ui::AXCoordinateSystem::kRootFrame,
                      ui::AXClippingBehavior::kUnclipped)
                  .ToString());
  } else {
    EXPECT_EQ(gfx::Rect(100, 100, 16, 9).ToString(),
              static_text_accessible
                  ->GetInnerTextRangeBoundsRect(
                      0, 3, ui::AXCoordinateSystem::kRootFrame,
                      ui::AXClippingBehavior::kUnclipped)
                  .ToString());
  }
}

TEST_F(BrowserAccessibilityTest, GetAuthorUniqueId) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.AddStringAttribute(ax::mojom::StringAttribute::kHtmlId, "my_html_id");

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  ASSERT_NE(nullptr, browser_accessibility_manager.get());

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);

  ASSERT_EQ(u"my_html_id", root_accessible->GetAuthorUniqueId());
}

TEST_F(BrowserAccessibilityTest, NextWordPositionWithHypertext) {
  // Build a tree simulating an INPUT control with placeholder text.
  ui::AXNodeData root;
  root.id = 1;
  ui::AXNodeData input;
  input.id = 2;
  ui::AXNodeData text_container;
  text_container.id = 3;
  ui::AXNodeData static_text;
  static_text.id = 4;
  ui::AXNodeData inline_text;
  inline_text.id = 5;

  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {input.id};

  input.role = ax::mojom::Role::kTextField;
  input.AddState(ax::mojom::State::kEditable);
  input.SetName("Search the web");
  input.child_ids = {text_container.id};

  text_container.role = ax::mojom::Role::kGenericContainer;
  text_container.child_ids = {static_text.id};

  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("Search the web");
  static_text.child_ids = {inline_text.id};

  inline_text.role = ax::mojom::Role::kInlineTextBox;
  inline_text.SetName("Search the web");
  inline_text.AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                  {0, 7, 11});
  inline_text.AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds,
                                  {6, 10, 14});

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, input, text_container, static_text,
                                     inline_text),
          node_id_delegate_, test_browser_accessibility_delegate_.get()));
  ASSERT_NE(nullptr, browser_accessibility_manager.get());

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  ASSERT_NE(0u, root_accessible->InternalChildCount());
  ui::BrowserAccessibility* input_accessible =
      root_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, input_accessible);

  // Create a text position at offset 0 in the input control
  ui::BrowserAccessibility::AXPosition position =
      input_accessible->CreateTextPositionAt(0);

  // On platforms that expose IA2 or ATK hypertext, moving by word should work
  // the same as if the value of the text field is equal to the placeholder
  // text.
  //
  // This is because visually the placeholder text appears in the text field in
  // the same location as its value, and the user should be able to read it
  // using standard screen reader commands, such as "read current word" and
  // "read current line". Only once the user starts typing should the
  // placeholder disappear.

  ui::BrowserAccessibility::AXPosition next_word_start =
      position->CreateNextWordStartPosition(
          {ui::AXBoundaryBehavior::kCrossBoundary,
           ui::AXBoundaryDetection::kDontCheckInitialPosition});
  if (position->MaxTextOffset() == 0) {
    EXPECT_TRUE(next_word_start->IsNullPosition());
  } else {
    EXPECT_EQ(
        "TextPosition anchor_id=2 text_offset=7 affinity=downstream "
        "annotated_text=Search <t>he web",
        next_word_start->ToString());
  }

  ui::BrowserAccessibility::AXPosition next_word_end =
      position->CreateNextWordEndPosition(
          {ui::AXBoundaryBehavior::kCrossBoundary,
           ui::AXBoundaryDetection::kDontCheckInitialPosition});
  if (position->MaxTextOffset() == 0) {
    EXPECT_TRUE(next_word_end->IsNullPosition());
  } else {
    EXPECT_EQ(
        "TextPosition anchor_id=2 text_offset=6 affinity=downstream "
        "annotated_text=Search< >the web",
        next_word_end->ToString());
  }
}

TEST_F(BrowserAccessibilityTest, GetIndexInParent) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData static_text;
  static_text.id = 2;
  static_text.role = ax::mojom::Role::kStaticText;
  static_text.SetName("ABC");

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, static_text), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  ASSERT_NE(nullptr, browser_accessibility_manager.get());

  ui::BrowserAccessibility* root_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_accessible);
  // Should be nullopt for kRootWebArea since it doesn't have a calculated
  // index.
  EXPECT_FALSE(root_accessible->GetIndexInParent().has_value());
  ui::BrowserAccessibility* child_accessible =
      root_accessible->InternalGetChild(0);
  ASSERT_NE(nullptr, child_accessible);
  // Returns the index calculated in AXNode.
  EXPECT_EQ(0u, child_accessible->GetIndexInParent());
}

TEST_F(BrowserAccessibilityTest, DisconnectedDocumentDoesNotUseNativeParent) {
  class NativeParentDelegate : public ui::TestAXPlatformTreeManagerDelegate {
   public:
    gfx::NativeViewAccessible AccessibilityGetNativeViewAccessible() override {
      ++native_parent_queries;
      return gfx::NativeViewAccessible();
    }

    int native_parent_queries = 0;
  } parent_delegate;

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  ui::AXTreeUpdate parent_update = MakeAXTreeUpdateForTesting(root);
  parent_update.has_tree_data = true;
  parent_update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
  std::unique_ptr<ui::BrowserAccessibilityManager> parent_manager(
      CreateBrowserAccessibilityManager(parent_update, node_id_delegate_,
                                        &parent_delegate));

  // The child tree has a parent_tree_id, but that tree has no iframe node
  // linking back to it.
  ui::AXTreeUpdate child_update = MakeAXTreeUpdateForTesting(root);
  child_update.has_tree_data = true;
  child_update.tree_data.tree_id = ui::AXTreeID::CreateNewAXTreeID();
  child_update.tree_data.parent_tree_id = parent_manager->GetTreeID();
  ui::TestAXPlatformTreeManagerDelegate child_delegate;
  child_delegate.is_root_frame_ = false;
  std::unique_ptr<ui::BrowserAccessibilityManager> child_manager(
      CreateBrowserAccessibilityManager(child_update, node_id_delegate_,
                                        &child_delegate));

  parent_delegate.native_parent_queries = 0;
  EXPECT_EQ(gfx::NativeViewAccessible(),
            child_manager->GetBrowserAccessibilityRoot()->GetParent());
  EXPECT_EQ(0, parent_delegate.native_parent_queries);

  // The top-level document still uses the native-parent delegate.
  parent_manager->GetBrowserAccessibilityRoot()->GetParent();
  EXPECT_EQ(1, parent_delegate.native_parent_queries);
}

TEST_F(BrowserAccessibilityTest, CreatePositionAt) {
  ui::AXNodeData root_1;
  root_1.id = 1;
  root_1.role = ax::mojom::Role::kRootWebArea;
  root_1.child_ids = {2};

  ui::AXNodeData gc_2;
  gc_2.id = 2;
  gc_2.role = ax::mojom::Role::kGenericContainer;
  gc_2.child_ids = {3};

  ui::AXNodeData text_3;
  text_3.id = 3;
  text_3.role = ax::mojom::Role::kStaticText;
  text_3.SetName("text");

  std::unique_ptr<ui::BrowserAccessibilityManager>
      browser_accessibility_manager(CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root_1, gc_2, text_3), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  ASSERT_NE(nullptr, browser_accessibility_manager.get());

  ui::BrowserAccessibility* gc_accessible =
      browser_accessibility_manager->GetBrowserAccessibilityRoot()
          ->PlatformGetChild(0);
  ASSERT_NE(nullptr, gc_accessible);

  ui::BrowserAccessibility::AXPosition pos = gc_accessible->CreatePositionAt(0);
  EXPECT_TRUE(pos->IsTreePosition());

  ASSERT_EQ(1U, gc_accessible->InternalChildCount());
#if BUILDFLAG(IS_ANDROID)
  // On Android, nodes with only static text can drop their children.
  ASSERT_EQ(0U, gc_accessible->PlatformChildCount());
#else
  ASSERT_EQ(1U, gc_accessible->PlatformChildCount());
  ui::BrowserAccessibility* text_accessible =
      gc_accessible->PlatformGetChild(0);
  ASSERT_NE(nullptr, text_accessible);

  pos = text_accessible->CreatePositionAt(0);
  EXPECT_TRUE(pos->IsTextPosition());
#endif  // BUILDFLAG(IS_ANDROID)
}

TEST_F(BrowserAccessibilityTest, NativeAdaptedWebContentsMode) {
  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {2};

  ui::AXNodeData child;
  child.id = 2;
  child.role = ax::mojom::Role::kButton;

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, child), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));

  ui::BrowserAccessibility* root_obj = manager->GetBrowserAccessibilityRoot();
  ASSERT_NE(nullptr, root_obj);
  ui::BrowserAccessibility* child_obj = root_obj->PlatformGetChild(0);
  ASSERT_NE(nullptr, child_obj);

  // By default, no mode is set.
  EXPECT_EQ(ax::mojom::Role::kRootWebArea, root_obj->GetRole());
  EXPECT_TRUE(root_obj->IsPlatformDocument());
  EXPECT_TRUE(root_obj->IsWebContent());
  EXPECT_FALSE(root_obj->IsNativeAdaptedWebContents());
  EXPECT_TRUE(child_obj->IsWebContent());
  EXPECT_FALSE(child_obj->IsNativeAdaptedWebContents());

  // Simulate setting the kNativeAdaptedWebContents mode on the delegate.
  test_browser_accessibility_delegate_->AccessibilitySetAXMode(
      ui::AXMode::kNativeAdaptedWebContents);
  // Simulate Blink serializing the adapted role.
  root.role = ax::mojom::Role::kGenericContainer;
  ui::AXTreeUpdate update = MakeAXTreeUpdateForTesting(root, child);
  update.has_tree_data = true;
  update.tree_data.tree_id = manager->GetTreeID();
  ASSERT_TRUE(manager->ax_tree()->Unserialize(update));

  EXPECT_EQ(ax::mojom::Role::kGenericContainer, root_obj->GetRole());
  EXPECT_TRUE(root_obj->IsPlatformDocument());
  EXPECT_TRUE(root_obj->IsWebContent());
  EXPECT_TRUE(root_obj->IsNativeAdaptedWebContents());
  EXPECT_FALSE(child_obj->IsPlatformDocument());
  EXPECT_TRUE(child_obj->IsWebContent());
  EXPECT_TRUE(child_obj->IsNativeAdaptedWebContents());
}

TEST_F(BrowserAccessibilityTest, TestIsLeafIgnoredButtonWithChildren) {
  ui::AXNodeData child;
  child.id = 12;
  child.role = ax::mojom::Role::kStaticText;
  child.SetName("Click me");

  ui::AXNodeData button;
  button.id = 11;
  button.role = ax::mojom::Role::kButton;
  button.AddState(ax::mojom::State::kIgnored);
  button.child_ids = {child.id};

  ui::AXNodeData root;
  root.id = 1;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {button.id};

  std::unique_ptr<ui::BrowserAccessibilityManager> manager(
      CreateBrowserAccessibilityManager(
          MakeAXTreeUpdateForTesting(root, button, child), node_id_delegate_,
          test_browser_accessibility_delegate_.get()));
  ui::BrowserAccessibility* node = manager->GetFromID(button.id);
  ASSERT_NE(nullptr, node);
  EXPECT_FALSE(node->IsLeaf());
}

}  // namespace content
