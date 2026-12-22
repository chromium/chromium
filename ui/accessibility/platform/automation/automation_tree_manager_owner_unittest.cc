// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/platform/automation/automation_tree_manager_owner.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "gin/array_buffer.h"
#include "gin/public/context_holder.h"
#include "gin/public/isolate_holder.h"
#include "gin/v8_initializer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/platform/automation/automation_api_util.h"
#include "ui/accessibility/platform/automation/automation_v8_bindings.h"
#include "ui/accessibility/platform/automation/automation_v8_router.h"
#include "ui/accessibility/test_ax_tree_update.h"
#include "ui/gfx/geometry/rect.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-template.h"

namespace ui {

// Tests will be run against this class which overrides
// AutomationTreeManagerOwner.
class FakeAutomationTreeManagerOwner : public AutomationTreeManagerOwner {
 public:
  FakeAutomationTreeManagerOwner() = default;
  FakeAutomationTreeManagerOwner(const FakeAutomationTreeManagerOwner&) =
      delete;
  FakeAutomationTreeManagerOwner& operator=(
      const FakeAutomationTreeManagerOwner&) = delete;
  ~FakeAutomationTreeManagerOwner() override = default;

  // AutomationTreeManagerOwner:
  AutomationV8Bindings* GetAutomationV8Bindings() const override {
    return automation_v8_bindings_;
  }

  void NotifyTreeEventListenersChanged() override {}

  // For testing:
  void SetAutomationV8Bindings(AutomationV8Bindings* bindings) {
    automation_v8_bindings_ = bindings;
  }

 private:
  raw_ptr<AutomationV8Bindings> automation_v8_bindings_ = nullptr;
};

// A skeleton AutomationV8Router implementation for use by a test.
// Starts V8 when constructed. Does not construct a context and will
// fail the test if GetContext() is called.
class FakeAutomationV8Router : public AutomationV8Router {
 public:
  using TreeChangeCallback =
      base::RepeatingCallback<void(int observer_id,
                                   const AXTreeID& tree_id,
                                   int node_id,
                                   std::string_view change_type)>;

  FakeAutomationV8Router() {
    if (!gin::IsolateHolder::Initialized()) {
#ifdef V8_USE_EXTERNAL_STARTUP_DATA
      gin::V8Initializer::LoadV8Snapshot();
#endif
      gin::IsolateHolder::Initialize(
          gin::IsolateHolder::kNonStrictMode,
          gin::ArrayBufferAllocator::SharedInstance());
    }
    isolate_holder_ = std::make_unique<gin::IsolateHolder>(
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        gin::IsolateHolder::kSingleThread,
        gin::IsolateHolder::IsolateType::kUtility);
  }
  FakeAutomationV8Router(const FakeAutomationV8Router&) = delete;
  FakeAutomationV8Router& operator=(const FakeAutomationV8Router&) = delete;
  ~FakeAutomationV8Router() override = default;

  // AutomationV8Router:
  void ThrowInvalidArgumentsException(bool is_fatal = true) const override {}

  v8::Isolate* GetIsolate() const override {
    return isolate_holder_->isolate();
  }

  v8::Local<v8::Context> GetContext() const override {
    DCHECK(context_holder_) << "V8 context was not initialized for this test.";
    return context_holder_->context();
  }

  void StartCachingAccessibilityTrees() override {}

  void StopCachingAccessibilityTrees() override {}

  TreeChangeObserverFilter ParseTreeChangeObserverFilter(
      const std::string& filter) const override {
    return TreeChangeObserverFilter::kAllTreeChanges;
  }

  std::string GetMarkerTypeString(ax::mojom::MarkerType type) const override {
    return ToString(type);
  }

  std::string GetFocusedStateString() const override { return "focused"; }

  std::string GetOffscreenStateString() const override { return "offscreen"; }

  std::string GetLocalizedStringForImageAnnotationStatus(
      ax::mojom::ImageAnnotationStatus status) const override {
    return ToString(status);
  }

  std::string GetTreeChangeTypeString(
      ax::mojom::Mutation change_type) const override {
    return ToString(change_type);
  }

  std::string GetEventTypeString(
      const std::tuple<ax::mojom::Event, AXEventGenerator::Event>& event_type)
      const override {
    std::string first = ToString(std::get<0>(event_type));
    std::string second = ToString(std::get<1>(event_type));
    return first + " " + second;
  }

  void RouteHandlerFunction(const std::string& name,
                            scoped_refptr<V8HandlerFunctionWrapper>
                                handler_function_wrapper) override {}

  void DispatchEvent(const std::string& event_name,
                     const base::ListValue& event_args) const override {
    if (!notify_event_ && !notify_tree_destroyed_ &&
        !notify_get_text_location_ && !notify_tree_change_) {
      return;
    }

    if (notify_event_ &&
        event_name == "automationInternal.onAccessibilityEvent") {
      const base::DictValue* dict = event_args[0].GetIfDict();
      ASSERT_TRUE(dict);
      ASSERT_OK_AND_ASSIGN(std::string_view event_type_string,
                           dict->FindStr("eventType"));
      notify_event_.Run(event_type_string);
    }

    if (notify_tree_destroyed_ &&
        event_name == "automationInternal.onAccessibilityTreeDestroyed") {
      ASSERT_OK_AND_ASSIGN(std::string_view tree_id_str,
                           event_args[0].GetIfStr());
      notify_tree_destroyed_.Run(AXTreeID::FromString(tree_id_str));
    }

    if (notify_get_text_location_ &&
        event_name == "automationInternal.onGetTextLocationResult") {
      const base::DictValue* params = event_args[0].GetIfDict();
      ASSERT_TRUE(params);
      AXActionData data;
      ASSERT_OK_AND_ASSIGN(std::string_view tree_id, params->FindStr("treeID"));
      data.target_tree_id = AXTreeID::FromString(tree_id);
      std::optional<int> node_id = params->FindInt("nodeID");
      ASSERT_TRUE(node_id);
      data.target_node_id = *node_id;
      std::optional<int> request_id = params->FindInt("requestID");
      ASSERT_TRUE(request_id);
      data.request_id = *request_id;

      std::optional<int> x = params->FindInt("left");
      ASSERT_TRUE(x);
      std::optional<int> y = params->FindInt("top");
      ASSERT_TRUE(y);
      std::optional<int> width = params->FindInt("width");
      ASSERT_TRUE(width);
      std::optional<int> height = params->FindInt("height");
      ASSERT_TRUE(height);

      std::optional<gfx::Rect> rect = gfx::Rect();
      rect->SetRect(*x, *y, *width, *height);

      notify_get_text_location_.Run(data, rect);
    }

    if (notify_tree_change_ &&
        event_name == "automationInternal.onTreeChange") {
      ASSERT_EQ(4U, event_args.size());
      std::optional<int> observer_id = event_args[0].GetIfInt();
      ASSERT_TRUE(observer_id);
      ASSERT_OK_AND_ASSIGN(std::string_view tree_id_str,
                           event_args[1].GetIfStr());
      std::optional<int> node_id = event_args[2].GetIfInt();
      ASSERT_TRUE(node_id);
      ASSERT_OK_AND_ASSIGN(std::string_view change_type,
                           event_args[3].GetIfStr());
      notify_tree_change_.Run(*observer_id, AXTreeID::FromString(tree_id_str),
                              *node_id, change_type);
    }
  }

  // For tests.
  void AddEventCallback(
      base::RepeatingCallback<void(std::string_view)> callback) {
    notify_event_ = std::move(callback);
  }

  // For tests.
  void AddTreeDestroyedCallback(
      base::RepeatingCallback<void(const AXTreeID&)> callback) {
    notify_tree_destroyed_ = std::move(callback);
  }

  // For tests.
  void AddGetTextLocationResultCallback(
      base::RepeatingCallback<void(const AXActionData&,
                                   const std::optional<gfx::Rect>&)> callback) {
    notify_get_text_location_ = std::move(callback);
  }

  // For tests.
  void AddTreeChangeCallback(TreeChangeCallback callback) {
    notify_tree_change_ = std::move(callback);
  }

 private:
  std::unique_ptr<gin::IsolateHolder> isolate_holder_;
  std::unique_ptr<gin::ContextHolder> context_holder_;
  base::RepeatingCallback<void(std::string_view)> notify_event_;
  base::RepeatingCallback<void(const AXTreeID&)> notify_tree_destroyed_;
  base::RepeatingCallback<void(const AXActionData&,
                               const std::optional<gfx::Rect>&)>
      notify_get_text_location_;
  TreeChangeCallback notify_tree_change_;
};

// Tests for AutomationTreeManagerOwner.
class AutomationTreeManagerOwnerTest : public testing::Test {
 public:
  AutomationTreeManagerOwnerTest() = default;
  AutomationTreeManagerOwnerTest(const AutomationTreeManagerOwnerTest&) =
      delete;
  AutomationTreeManagerOwnerTest& operator=(
      const AutomationTreeManagerOwnerTest&) = delete;
  ~AutomationTreeManagerOwnerTest() override = default;

  void SetUp() override {
    tree_manager_owner_ = std::make_unique<FakeAutomationTreeManagerOwner>();
    router_ = std::make_unique<FakeAutomationV8Router>();
    bindings_ = std::make_unique<AutomationV8Bindings>(
        tree_manager_owner_.get(), router_.get());
    tree_manager_owner_->SetAutomationV8Bindings(bindings_.get());
  }

  void TearDown() override {
    tree_manager_owner_->SetAutomationV8Bindings(nullptr);
  }

 protected:
  std::map<AXTreeID, std::unique_ptr<AutomationAXTreeWrapper>>&
  GetTreeIDToTreeMap() {
    return tree_manager_owner_->tree_id_to_tree_wrapper_map_;
  }

  void SendAccessibilityEvents(const AXTreeID& tree_id,
                               const std::vector<AXTreeUpdate>& updates,
                               const gfx::Point& mouse_location,
                               const std::vector<AXEvent>& events) {
    tree_manager_owner_->DispatchAccessibilityEvents(tree_id, updates,
                                                     mouse_location, events);
  }

  void SendOnTreeDestroyedEvent(const AXTreeID& tree_id) {
    tree_manager_owner_->DispatchTreeDestroyedEvent(tree_id);
  }

  void SendGetTextLocationResult(const AXActionData& data,
                                 const std::optional<gfx::Rect>& rect) {
#if BUILDFLAG(IS_CHROMEOS)
    tree_manager_owner_->DispatchGetTextLocationResult(data, rect);
#else
    GTEST_FAIL();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  bool CallGetFocusInternal(AutomationAXTreeWrapper* top_wrapper,
                            AutomationAXTreeWrapper** focused_wrapper,
                            AXNode** focused_node) {
    return tree_manager_owner_->GetFocusInternal(top_wrapper, focused_wrapper,
                                                 focused_node);
  }

  gfx::Rect CallComputeGlobalNodeBounds(AutomationAXTreeWrapper* wrapper,
                                        AXNode* node) {
    return tree_manager_owner_->ComputeGlobalNodeBounds(wrapper, node);
  }

  std::vector<AXNode*> CallGetRootsOfChildTree(AXNode* node) {
    return tree_manager_owner_->GetRootsOfChildTree(node);
  }

  void AddEventCallback(
      base::RepeatingCallback<void(std::string_view)> callback) {
    router_->AddEventCallback(std::move(callback));
  }

  void AddTreeDestroyedCallback(
      base::RepeatingCallback<void(const AXTreeID&)> callback) {
    router_->AddTreeDestroyedCallback(std::move(callback));
  }

  void AddGetTextLocationResultCallback(
      base::RepeatingCallback<void(const AXActionData&,
                                   const std::optional<gfx::Rect>&)> callback) {
    router_->AddGetTextLocationResultCallback(std::move(callback));
  }

  void AddTreeChangeCallback(
      FakeAutomationV8Router::TreeChangeCallback callback) {
    router_->AddTreeChangeCallback(std::move(callback));
  }

  void AddTreeChangeObserver(int observer_id, TreeChangeObserverFilter filter) {
    tree_manager_owner_->AddTreeChangeObserver(observer_id, filter);
  }

  void RemoveTreeChangeObserver(int observer_id) {
    tree_manager_owner_->RemoveTreeChangeObserver(observer_id);
  }

  bool SendTreeChangeEvent(ax::mojom::Mutation change_type,
                           AXTree* tree,
                           AXNode* node) {
    return tree_manager_owner_->SendTreeChangeEvent(change_type, tree, node);
  }

  static constexpr AXNodeID kRootNodeId = 1;
  static constexpr AXNodeID kButtonNodeId = 2;

  // Creates a two-node tree with root `kRootNodeId` (`kRootWebArea`) and child
  // `kButtonNodeId` (`kButton`).
  AXTreeID CreateSimpleTreeWithButton() {
    AXTreeID tree_id = AXTreeID::CreateNewAXTreeID();
    std::vector<AXTreeUpdate> updates(1);
    AXTreeUpdate& tree_update = updates[0];
    tree_update.has_tree_data = true;
    tree_update.root_id = kRootNodeId;
    tree_update.tree_data.tree_id = tree_id;
    AXNodeData& root = tree_update.nodes.emplace_back();
    root.id = kRootNodeId;
    root.role = ax::mojom::Role::kRootWebArea;
    root.child_ids = {kButtonNodeId};
    AXNodeData& button = tree_update.nodes.emplace_back();
    button.id = kButtonNodeId;
    button.role = ax::mojom::Role::kButton;
    SendAccessibilityEvents(tree_id, updates, gfx::Point(), {});
    return tree_id;
  }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<FakeAutomationTreeManagerOwner> tree_manager_owner_;
  std::unique_ptr<FakeAutomationV8Router> router_;
  std::unique_ptr<AutomationV8Bindings> bindings_;
};

TEST_F(AutomationTreeManagerOwnerTest, JoinsWordsUnlessListsAreSupplied) {
  base::test::ScopedFeatureList feature_list(
      ::features::kAccessibilityBrowserContextualWordBoundaries);
  using Lists = ax::mojom::IntListAttribute;
  for (bool supply_lists : {false, true}) {
    SCOPED_TRACE(supply_lists);
    TestAXTreeUpdate update(R"(
      ++1 kRootWebArea
      ++++2 kStaticText name="hel"
      ++++++3 kInlineTextBox name="hel"
      ++++4 kStaticText name="lo!"
      ++++++5 kInlineTextBox name="lo!"
    )");
    if (supply_lists) {
      update.nodes[2].AddIntListAttribute(Lists::kWordStarts, {0});
      update.nodes[2].AddIntListAttribute(Lists::kWordEnds, {3});
      update.nodes[4].AddIntListAttribute(Lists::kWordStarts, {0});
      update.nodes[4].AddIntListAttribute(Lists::kWordEnds, {2});
    }
    const AXTreeID& tree_id = update.tree_data.tree_id;
    SendAccessibilityEvents(tree_id, {update}, gfx::Point(), {});
    auto* wrapper = GetTreeIDToTreeMap()[tree_id].get();
    ASSERT_TRUE(wrapper);
    const AXNode* box = wrapper->GetNode(5);
    ASSERT_TRUE(box);
    if (!supply_lists &&
        ::features::IsAccessibilityBrowserContextualWordBoundariesEnabled()) {
      // "hello" ends here, but only the punctuation starts here.
      EXPECT_THAT(box->GetIntListAttribute(Lists::kWordStarts),
                  testing::ElementsAre(2));
      EXPECT_THAT(box->GetIntListAttribute(Lists::kWordEnds),
                  testing::ElementsAre(2, 3));
    } else {
      EXPECT_THAT(box->GetIntListAttribute(Lists::kWordStarts),
                  testing::ElementsAre(0));
      EXPECT_THAT(box->GetIntListAttribute(Lists::kWordEnds),
                  testing::ElementsAre(2));
    }
  }
}

TEST_F(AutomationTreeManagerOwnerTest, GetDesktop) {
  EXPECT_TRUE(GetTreeIDToTreeMap().empty());

  std::vector<AXTreeUpdate> updates;
  updates.emplace_back();
  auto& tree_update = updates.back();
  auto& tree_data = tree_update.tree_data;
  tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
  tree_update.root_id = 1;
  tree_update.nodes.emplace_back();
  auto& node_data = tree_update.nodes.back();
  node_data.role = ax::mojom::Role::kDesktop;
  node_data.id = 1;
  std::vector<AXEvent> events;
  SendAccessibilityEvents(tree_data.tree_id, updates, gfx::Point(), events);

  ASSERT_EQ(1U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* desktop = GetTreeIDToTreeMap().begin()->second.get();
  ASSERT_TRUE(desktop);
  EXPECT_TRUE(desktop->IsDesktopTree());
}

TEST_F(AutomationTreeManagerOwnerTest, GetFocusOneTree) {
  // A desktop tree with focus on a button.
  std::vector<AXTreeUpdate> updates;
  updates.emplace_back();
  auto& tree_update = updates.back();
  tree_update.has_tree_data = true;
  tree_update.root_id = 1;
  auto& tree_data = tree_update.tree_data;
  tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
  tree_data.focus_id = 2;
  tree_update.nodes.emplace_back();
  auto& node_data1 = tree_update.nodes.back();
  node_data1.id = 1;
  node_data1.role = ax::mojom::Role::kDesktop;
  node_data1.child_ids.push_back(2);
  tree_update.nodes.emplace_back();
  auto& node_data2 = tree_update.nodes.back();
  node_data2.id = 2;
  node_data2.role = ax::mojom::Role::kButton;
  std::vector<AXEvent> events;
  SendAccessibilityEvents(tree_data.tree_id, updates, gfx::Point(), events);

  ASSERT_EQ(1U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* desktop = GetTreeIDToTreeMap().begin()->second.get();
  ASSERT_TRUE(desktop);

  AutomationAXTreeWrapper* focused_wrapper = nullptr;
  AXNode* focused_node = nullptr;
  CallGetFocusInternal(desktop, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(desktop, focused_wrapper);
  EXPECT_EQ(ax::mojom::Role::kButton, focused_node->GetRole());

  // Push an update where we change the focus.
  focused_wrapper = nullptr;
  focused_node = nullptr;
  tree_data.focus_id = 1;
  SendAccessibilityEvents(tree_data.tree_id, updates, gfx::Point(), events);
  CallGetFocusInternal(desktop, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(desktop, focused_wrapper);
  EXPECT_EQ(ax::mojom::Role::kDesktop, focused_node->GetRole());

  // Push an update where we change the focus to nothing.
  focused_wrapper = nullptr;
  focused_node = nullptr;
  tree_data.focus_id = 100;
  SendAccessibilityEvents(tree_data.tree_id, updates, gfx::Point(), events);
  CallGetFocusInternal(desktop, &focused_wrapper, &focused_node);
  ASSERT_FALSE(focused_wrapper);
  ASSERT_FALSE(focused_node);
}

TEST_F(AutomationTreeManagerOwnerTest,
       GetFocusMultipleTreesChildTreeConstruction) {
  // Three trees each with a button and link.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 3; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;

    // This is a point of inconsistency as the mojo representation allows
    // updates from multiple trees.
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_data.focus_id = 2;
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role = ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    node_data1.child_ids.push_back(3);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    tree_update.nodes.emplace_back();
    auto& node_data3 = tree_update.nodes.back();
    node_data3.id = 3;
    node_data3.role = ax::mojom::Role::kLink;
  }

  // Link up the trees so that the first is a parent of the other two using
  // child tree id.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  AXTreeID tree_2_id = updates_list[2][0].tree_data.tree_id;
  updates_list[0][0].nodes[1].AddChildTreeId(tree_1_id);
  updates_list[0][0].nodes[2].AddChildTreeId(tree_2_id);

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(3U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);
  AutomationAXTreeWrapper* wrapper_1 = GetTreeIDToTreeMap()[tree_1_id].get();
  ASSERT_TRUE(wrapper_1);
  AutomationAXTreeWrapper* wrapper_2 = GetTreeIDToTreeMap()[tree_2_id].get();
  ASSERT_TRUE(wrapper_2);

  AutomationAXTreeWrapper* focused_wrapper = nullptr;
  AXNode* focused_node = nullptr;
  CallGetFocusInternal(wrapper_0, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(wrapper_1, focused_wrapper);
  EXPECT_EQ(tree_1_id, focused_node->tree()->GetAXTreeID());
  EXPECT_EQ(ax::mojom::Role::kButton, focused_node->GetRole());

  // Push an update where we change the focus.
  focused_wrapper = nullptr;
  focused_node = nullptr;

  // The link in wrapper 0 which has a child tree id pointing to wrapper 2.
  updates_list[0][0].tree_data.focus_id = 3;
  SendAccessibilityEvents(updates_list[0][0].tree_data.tree_id, updates_list[0],
                          gfx::Point(), empty_events);
  CallGetFocusInternal(wrapper_0, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(wrapper_2, focused_wrapper);
  EXPECT_EQ(tree_2_id, focused_node->tree()->GetAXTreeID());
  EXPECT_EQ(ax::mojom::Role::kButton, focused_node->GetRole());
}

TEST_F(AutomationTreeManagerOwnerTest, GetFocusMultipleTreesAppIdConstruction) {
  // Three trees each with a button and link.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 3; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;

    // This is a point of inconsistency as the mojo representation allows
    // updates from ultiple trees.
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_data.focus_id = 2;
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role = ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    node_data1.child_ids.push_back(3);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    tree_update.nodes.emplace_back();
    auto& node_data3 = tree_update.nodes.back();
    node_data3.id = 3;
    node_data3.role = ax::mojom::Role::kLink;
  }

  // Link up the trees so that the first is a parent of the other two using app
  // ids.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  AXTreeID tree_2_id = updates_list[2][0].tree_data.tree_id;
  auto& wrapper0_button_data = updates_list[0][0].nodes[1];
  auto& wrapper0_link_data = updates_list[0][0].nodes[2];
  auto& wrapper1_link_data = updates_list[1][0].nodes[2];
  auto& wrapper2_button_data = updates_list[2][0].nodes[1];

  // This construction requires the hosting and client nodes annotate with the
  // same app id.
  wrapper0_button_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app1");
  wrapper1_link_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                        "app1");
  wrapper0_link_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app2");
  wrapper2_button_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                          "app2");

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(3U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);
  AutomationAXTreeWrapper* wrapper_1 = GetTreeIDToTreeMap()[tree_1_id].get();
  ASSERT_TRUE(wrapper_1);
  AutomationAXTreeWrapper* wrapper_2 = GetTreeIDToTreeMap()[tree_2_id].get();
  ASSERT_TRUE(wrapper_2);

  AutomationAXTreeWrapper* focused_wrapper = nullptr;
  AXNode* focused_node = nullptr;
  CallGetFocusInternal(wrapper_0, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(wrapper_1, focused_wrapper);
  EXPECT_EQ(tree_1_id, focused_node->tree()->GetAXTreeID());

  // This is an interesting inconsistency as this node is technically not in the
  // app (which starts at the link in wrapper 1).
  EXPECT_EQ(ax::mojom::Role::kButton, focused_node->GetRole());

  // Push an update where we change the focus.
  focused_wrapper = nullptr;
  focused_node = nullptr;

  // The link in wrapper 0 which has a child tree id pointing to wrapper 2.
  updates_list[0][0].tree_data.focus_id = 3;
  SendAccessibilityEvents(updates_list[0][0].tree_data.tree_id, updates_list[0],
                          gfx::Point(), empty_events);
  CallGetFocusInternal(wrapper_0, &focused_wrapper, &focused_node);
  ASSERT_TRUE(focused_wrapper);
  ASSERT_TRUE(focused_node);
  EXPECT_EQ(wrapper_2, focused_wrapper);
  EXPECT_EQ(tree_2_id, focused_node->tree()->GetAXTreeID());
  EXPECT_EQ(ax::mojom::Role::kButton, focused_node->GetRole());
}

TEST_F(AutomationTreeManagerOwnerTest, GetBoundsAppIdConstruction) {
  // two trees each with a button.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 2; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role =
        i == 0 ? ax::mojom::Role::kDesktop : ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    // The rootWebArea enforces kClipsChildren, so ensure the root bounds
    // are large enough to contain the child button.
    node_data1.relative_bounds.bounds = gfx::RectF(100, 100, 200, 200);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    node_data2.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
  }

  // Link up the trees by app id.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  auto& wrapper0_button_data = updates_list[0][0].nodes[1];
  auto& wrapper1_button_data = updates_list[1][0].nodes[1];

  // This construction requires the hosting and client nodes annotate with the
  // same app id.
  wrapper0_button_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app1");
  wrapper1_button_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                          "app1");

  wrapper0_button_data.AddFloatAttribute(
      ax::mojom::FloatAttribute::kChildTreeScale, 2.0);

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(2U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);
  AutomationAXTreeWrapper* wrapper_1 = GetTreeIDToTreeMap()[tree_1_id].get();
  ASSERT_TRUE(wrapper_1);

  AXNode* wrapper1_button = wrapper_1->ax_tree()->GetFromId(2);
  ASSERT_TRUE(wrapper1_button);

  // The button in wrapper 1 is scaled by .5 (200 * .5). It's root is also
  // scaled (100 * .5). In wrapper 0, it is *not* offset by the tree's root
  // bounds.
  EXPECT_EQ(gfx::Rect(50, 50, 100, 100),
            CallComputeGlobalNodeBounds(wrapper_1, wrapper1_button));
}

TEST_F(AutomationTreeManagerOwnerTest, GetBoundsNestedAppIdConstruction) {
  // two trees each with a button and a client node.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 2; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role =
        i == 0 ? ax::mojom::Role::kDesktop : ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    node_data1.child_ids.push_back(3);
    node_data1.relative_bounds.bounds = gfx::RectF(100, 100, 200, 200);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    node_data2.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
    tree_update.nodes.emplace_back();
    auto& node_data3 = tree_update.nodes.back();
    node_data3.id = 3;
    node_data3.role = ax::mojom::Role::kClient;
    node_data3.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
  }

  // Link up the trees by app id. One button -> child button; client -> child
  // root.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  auto& wrapper0_button_data = updates_list[0][0].nodes[1];
  auto& wrapper0_client_data = updates_list[0][0].nodes[2];
  auto& wrapper1_root_data = updates_list[1][0].nodes[0];
  auto& wrapper1_button_data = updates_list[1][0].nodes[1];

  // This construction requires the hosting and client nodes annotate with the
  // same app id.
  wrapper0_button_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app1");
  wrapper1_button_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                          "app1");

  wrapper0_button_data.AddFloatAttribute(
      ax::mojom::FloatAttribute::kChildTreeScale, 2.0);

  // Adding this app id should not impact the above bounds computation.
  wrapper0_client_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app2");
  wrapper1_root_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                        "app2");

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(2U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);
  AutomationAXTreeWrapper* wrapper_1 = GetTreeIDToTreeMap()[tree_1_id].get();
  ASSERT_TRUE(wrapper_1);

  AXNode* wrapper1_button = wrapper_1->ax_tree()->GetFromId(2);
  ASSERT_TRUE(wrapper1_button);

  // The button in wrapper 1 is scaled by .5 (200 * .5). It's root is also
  // scaled (100 * .5). In wrapper 0, it is *not* offset by the tree's root
  // bounds.
  EXPECT_EQ(gfx::Rect(50, 50, 100, 100),
            CallComputeGlobalNodeBounds(wrapper_1, wrapper1_button));

  AXNode* wrapper1_root = wrapper_1->ax_tree()->GetFromId(1);
  ASSERT_TRUE(wrapper1_root);

  // Similar to the button, but not scaled. This does not cross an app id
  // boundary, so is also offset by the parent tree's root (100 + 100).
  EXPECT_EQ(gfx::Rect(200, 200, 200, 200),
            CallComputeGlobalNodeBounds(wrapper_1, wrapper1_root));
}

TEST_F(AutomationTreeManagerOwnerTest, IgnoredAncestorTrees) {
  // Three trees each with a button and link.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 3; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;

    // This is a point of inconsistency as the mojo representation allows
    // updates from multiple trees.
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_data.focus_id = 2;
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role = ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    node_data1.child_ids.push_back(3);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    tree_update.nodes.emplace_back();
    auto& node_data3 = tree_update.nodes.back();
    node_data3.id = 3;
    node_data3.role = ax::mojom::Role::kLink;
  }

  // Link up the trees so that the first is a parent of the second and the
  // second a parent of the third.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  AXTreeID tree_2_id = updates_list[2][0].tree_data.tree_id;
  updates_list[0][0].nodes[1].AddChildTreeId(tree_1_id);

  // Make the hosting node ignored.
  updates_list[0][0].nodes[1].AddState(ax::mojom::State::kInvisible);

  updates_list[1][0].nodes[1].AddChildTreeId(tree_2_id);

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(3U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);
  AutomationAXTreeWrapper* wrapper_1 = GetTreeIDToTreeMap()[tree_1_id].get();
  ASSERT_TRUE(wrapper_1);
  AutomationAXTreeWrapper* wrapper_2 = GetTreeIDToTreeMap()[tree_2_id].get();
  ASSERT_TRUE(wrapper_2);

  // The root tree isn't ignored.
  EXPECT_FALSE(wrapper_0->IsTreeIgnored());

  // However, since the hosting node in |wrapper_0| is ignored, both of the
  // descendant trees should be ignored.
  EXPECT_TRUE(wrapper_1->IsTreeIgnored());
  EXPECT_TRUE(wrapper_2->IsTreeIgnored());

  // No longer invisible.
  AXNode* button = wrapper_0->ax_tree()->GetFromId(2);
  AXNodeData data = button->TakeData();
  data.RemoveState(ax::mojom::State::kInvisible);
  button->SetData(data);

  EXPECT_FALSE(wrapper_0->IsTreeIgnored());
  EXPECT_FALSE(wrapper_1->IsTreeIgnored());
  EXPECT_FALSE(wrapper_2->IsTreeIgnored());
}

TEST_F(AutomationTreeManagerOwnerTest, GetMultipleChildRootsAppIdConstruction) {
  // Two trees each with a button and a client node.
  std::vector<std::vector<AXTreeUpdate>> updates_list;
  for (int i = 0; i < 2; i++) {
    std::vector<AXTreeUpdate>& updates = updates_list.emplace_back();
    updates.emplace_back();
    auto& tree_update = updates.back();
    tree_update.has_tree_data = true;
    tree_update.root_id = 1;
    auto& tree_data = tree_update.tree_data;
    tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
    tree_update.nodes.emplace_back();
    auto& node_data1 = tree_update.nodes.back();
    node_data1.id = 1;
    node_data1.role =
        i == 0 ? ax::mojom::Role::kDesktop : ax::mojom::Role::kRootWebArea;
    node_data1.child_ids.push_back(2);
    node_data1.child_ids.push_back(3);
    node_data1.relative_bounds.bounds = gfx::RectF(100, 100, 100, 100);
    tree_update.nodes.emplace_back();
    auto& node_data2 = tree_update.nodes.back();
    node_data2.id = 2;
    node_data2.role = ax::mojom::Role::kButton;
    node_data2.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
    tree_update.nodes.emplace_back();
    auto& node_data3 = tree_update.nodes.back();
    node_data3.id = 3;
    node_data3.role = ax::mojom::Role::kClient;
    node_data3.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);
  }

  // Link up the trees by using one app id. Tree 0's client has two children
  // from tree 1.
  AXTreeID tree_0_id = updates_list[0][0].tree_data.tree_id;
  AXTreeID tree_1_id = updates_list[1][0].tree_data.tree_id;
  auto& wrapper0_client_data = updates_list[0][0].nodes[2];
  auto& wrapper1_button_data = updates_list[1][0].nodes[1];
  auto& wrapper1_client_data = updates_list[1][0].nodes[2];

  // This construction requires the hosting and client nodes annotate with the
  // same app id.
  wrapper0_client_data.AddStringAttribute(
      ax::mojom::StringAttribute::kChildTreeNodeAppId, "app1");
  wrapper1_button_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                          "app1");
  wrapper1_client_data.AddStringAttribute(ax::mojom::StringAttribute::kAppId,
                                          "app1");

  std::vector<AXEvent> empty_events;
  for (auto& updates : updates_list) {
    SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                            empty_events);
  }

  ASSERT_EQ(2U, GetTreeIDToTreeMap().size());

  AutomationAXTreeWrapper* wrapper_0 = GetTreeIDToTreeMap()[tree_0_id].get();
  ASSERT_TRUE(wrapper_0);

  AXNode* wrapper0_client = wrapper_0->ax_tree()->GetFromId(3);
  ASSERT_TRUE(wrapper0_client);

  std::vector<AXNode*> child_roots = CallGetRootsOfChildTree(wrapper0_client);
  EXPECT_EQ(2U, child_roots.size());
  EXPECT_EQ(tree_1_id, child_roots[0]->tree()->GetAXTreeID());
  EXPECT_EQ(tree_1_id, child_roots[1]->tree()->GetAXTreeID());

  std::vector<AXNodeID> child_root_node_ids;
  std::ranges::transform(child_roots, std::back_inserter(child_root_node_ids),
                         [](AXNode* node) { return node->id(); });
  EXPECT_THAT(child_root_node_ids, testing::UnorderedElementsAre(2, 3));
}

TEST_F(AutomationTreeManagerOwnerTest, FireEventsWithListeners) {
  // A simple tree.
  std::vector<AXTreeUpdate> updates;
  updates.emplace_back();
  auto& tree_update = updates.back();
  tree_update.has_tree_data = true;
  tree_update.root_id = 1;
  auto& tree_data = tree_update.tree_data;
  tree_data.tree_id = AXTreeID::CreateNewAXTreeID();
  tree_update.nodes.emplace_back();
  auto& node_data1 = tree_update.nodes.back();
  node_data1.id = 1;
  node_data1.role = ax::mojom::Role::kRootWebArea;
  node_data1.child_ids.push_back(2);
  node_data1.relative_bounds.bounds = gfx::RectF(100, 100, 100, 100);
  tree_update.nodes.emplace_back();
  auto& node_data2 = tree_update.nodes.back();
  node_data2.id = 2;
  node_data2.role = ax::mojom::Role::kButton;
  node_data2.relative_bounds.bounds = gfx::RectF(0, 0, 200, 200);

  // Add a hook for events from automation.
  // Event names are the concatenation of the ax::mojom::Event string and the
  // generated event string.
  std::vector<std::string> events;
  AddEventCallback(base::BindLambdaForTesting(
      [&](std::string_view event) { events.emplace_back(event); }));

  std::vector<AXEvent> ax_events;
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  // We aren't listening for any events yet, but we should still get one that
  // gets fired on initial tree creation.
  ASSERT_EQ(1U, events.size());
  EXPECT_EQ("none none", events[0]);
  events.clear();

  // Remove the root node data and don't update tree data.
  tree_update.nodes.erase(tree_update.nodes.begin());
  tree_update.has_tree_data = false;

  // Trigger a role change.
  tree_update.nodes[0].role = ax::mojom::Role::kSwitch;
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  // There should be no events since there are no listeners and this isn't the
  // initial tree.
  ASSERT_TRUE(events.empty());

  // Add a role change listener and do trigger the role change again.
  auto* wrapper = GetTreeIDToTreeMap()[tree_data.tree_id].get();
  auto* tree = wrapper->ax_tree();
  // The button is id 2.
  std::tuple<ax::mojom::Event, AXEventGenerator::Event> event_type(
      ax::mojom::Event::kNone, AXEventGenerator::Event::ROLE_CHANGED);
  wrapper->EventListenerAdded(event_type, tree->GetFromId(2));
  EXPECT_EQ(1U, wrapper->EventListenerCount());
  EXPECT_TRUE(wrapper->HasEventListener(event_type, tree->GetFromId(2)));
  tree_update.nodes[0].role = ax::mojom::Role::kButton;
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  // We should now have exactly one event.
  ASSERT_EQ(1U, events.size());
  EXPECT_EQ("none roleChanged", events[0]);
  events.clear();

  // Now, remove the listener and do the same as above.
  wrapper->EventListenerRemoved(event_type, tree->GetFromId(2));
  // We have to add another listener to ensure we don't shut down (no event
  // listeners means this renderer closes).
  wrapper->EventListenerAdded(
      std::tuple<ax::mojom::Event, AXEventGenerator::Event>(
          ax::mojom::Event::kLoadComplete, AXEventGenerator::Event::NONE),
      tree->GetFromId(1));
  tree_update.nodes[0].role = ax::mojom::Role::kSwitch;
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  // We should have no events.
  ASSERT_TRUE(events.empty());

  // Finally, let's fire a non-generated event on the button, but add the
  // listener on the root. This will test both non-generated events and
  // respecting event listeners on ancestors of the target.

  // First, fire the event without the click listener.
  tree_update.nodes.clear();
  ax_events.emplace_back();
  auto& event = ax_events.back();
  event.event_type = ax::mojom::Event::kClicked;
  event.id = 2;
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  // No event.
  ASSERT_TRUE(events.empty());

  // Now, add the click listener to the root, and fire the click event on the
  // button.
  wrapper->EventListenerAdded(
      std::tuple<ax::mojom::Event, AXEventGenerator::Event>(
          ax::mojom::Event::kClicked, AXEventGenerator::Event::NONE),
      tree->GetFromId(1));
  SendAccessibilityEvents(updates[0].tree_data.tree_id, updates, gfx::Point(),
                          ax_events);

  ASSERT_EQ(1U, events.size());
  EXPECT_EQ("clicked none", events[0]);

#if BUILDFLAG(IS_CHROMEOS)
  // Verify that the manager forwards the text location.
  bool text_location_sent = false;
  AddGetTextLocationResultCallback(base::BindLambdaForTesting(
      [&](const AXActionData& data, const std::optional<gfx::Rect>& rect) {
        text_location_sent = true;
      }));

  AXActionData action_data;
  action_data.target_tree_id = updates[0].tree_data.tree_id;
  action_data.target_node_id = 1;
  action_data.request_id = 1;
  std::optional<gfx::Rect> rect = gfx::Rect();
  rect->SetRect(2, 2, 4, 4);
  SendGetTextLocationResult(action_data, rect);

  EXPECT_TRUE(text_location_sent);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Finally, check if sending an event to delete the tree correctly notify
  // listeners.
  bool tree_destroyed = false;
  AddTreeDestroyedCallback(base::BindLambdaForTesting(
      [&](const AXTreeID& tree_id) { tree_destroyed = true; }));

  SendOnTreeDestroyedEvent(updates[0].tree_data.tree_id);

  EXPECT_TRUE(tree_destroyed);
}

TEST_F(AutomationTreeManagerOwnerTest, UnserializeFailureClearsCachedTree) {
  EXPECT_TRUE(GetTreeIDToTreeMap().empty());

  const AXTreeID tree_id = AXTreeID::CreateNewAXTreeID();
  const int valid_node_id = 1;
  const int invalid_node_id = 2;

  std::vector<AXTreeUpdate> updates;
  updates.emplace_back();
  auto& tree_update = updates.back();
  auto& tree_data = tree_update.tree_data;
  tree_data.tree_id = tree_id;
  tree_update.has_tree_data = true;
  tree_update.root_id = valid_node_id;
  tree_update.nodes.emplace_back();
  auto& node_data = tree_update.nodes.back();
  node_data.role = ax::mojom::Role::kDesktop;
  node_data.id = valid_node_id;
  std::vector<AXEvent> events;
  SendAccessibilityEvents(tree_id, updates, gfx::Point(), events);

  ASSERT_EQ(1U, GetTreeIDToTreeMap().size());

  updates.clear();
  updates.emplace_back();
  auto& bad_update = updates.back();
  bad_update.has_tree_data = true;
  bad_update.tree_data.tree_id = tree_id;
  bad_update.root_id = valid_node_id;
  bad_update.nodes.emplace_back();
  auto& bad_node_data = bad_update.nodes.back();
  bad_node_data.id = valid_node_id;
  // Adds a non-existent node id.
  bad_node_data.child_ids.push_back(invalid_node_id);

#if AX_FAIL_FAST_BUILD()
  EXPECT_DEATH_IF_SUPPORTED(
      SendAccessibilityEvents(tree_id, updates, gfx::Point(), events), "");
#else
  SendAccessibilityEvents(tree_id, updates, gfx::Point(), events);
  EXPECT_TRUE(GetTreeIDToTreeMap().empty());
#endif
}

TEST_F(AutomationTreeManagerOwnerTest,
       SendTreeChangeEventRemoveActiveAndEarlierObservers) {
  const AXTreeID tree_id = CreateSimpleTreeWithButton();
  AutomationAXTreeWrapper* wrapper = GetTreeIDToTreeMap()[tree_id].get();
  ASSERT_TRUE(wrapper);
  AXTree* tree = wrapper->ax_tree();
  AXNode* button = tree->GetFromId(kButtonNodeId);
  ASSERT_TRUE(button);

  AddTreeChangeObserver(1, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(2, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(3, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(4, TreeChangeObserverFilter::kAllTreeChanges);

  std::vector<int> notified_observers;
  AddTreeChangeCallback(base::BindLambdaForTesting(
      [&](int observer_id, const AXTreeID& dispatched_tree_id, int node_id,
          std::string_view change_type) {
        EXPECT_EQ(tree_id, dispatched_tree_id);
        EXPECT_EQ(kButtonNodeId, node_id);
        EXPECT_EQ("nodeChanged", change_type);
        notified_observers.push_back(observer_id);
        if (observer_id == 2) {
          // Remove both an already-notified observer (`1`) and the currently
          // firing observer (`2`). Remaining observers (`3` and `4`) must not
          // be skipped due to vector left-shifts.
          RemoveTreeChangeObserver(1);
          RemoveTreeChangeObserver(2);
        }
      }));

  EXPECT_TRUE(
      SendTreeChangeEvent(ax::mojom::Mutation::kNodeChanged, tree, button));
  EXPECT_THAT(notified_observers, testing::ElementsAre(1, 2, 3, 4));

  notified_observers.clear();
  EXPECT_TRUE(
      SendTreeChangeEvent(ax::mojom::Mutation::kNodeChanged, tree, button));
  EXPECT_THAT(notified_observers, testing::ElementsAre(3, 4));
}

TEST_F(AutomationTreeManagerOwnerTest,
       SendTreeChangeEventReEntrantAdditionDefersToNextDispatch) {
  const AXTreeID tree_id = CreateSimpleTreeWithButton();
  AutomationAXTreeWrapper* wrapper = GetTreeIDToTreeMap()[tree_id].get();
  ASSERT_TRUE(wrapper);
  AXTree* tree = wrapper->ax_tree();
  AXNode* button = tree->GetFromId(kButtonNodeId);
  ASSERT_TRUE(button);

  AddTreeChangeObserver(1, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(2, TreeChangeObserverFilter::kAllTreeChanges);

  bool allow_reentrant_additions = true;
  int next_dynamic_id = 100;
  std::vector<int> notified_observers;
  AddTreeChangeCallback(base::BindLambdaForTesting(
      [&](int observer_id, const AXTreeID& dispatched_tree_id, int node_id,
          std::string_view change_type) {
        notified_observers.push_back(observer_id);
        if (!allow_reentrant_additions) {
          return;
        }
        // Append enough observers to force multiple `std::vector` buffer
        // reallocations, and also add on any dynamically added observer to
        // ensure an in-flight dispatch cannot loop unboundedly.
        const int count_to_add = (observer_id == 1) ? 32 : 1;
        for (int i = 0; i < count_to_add; ++i) {
          AddTreeChangeObserver(next_dynamic_id++,
                                TreeChangeObserverFilter::kAllTreeChanges);
        }
      }));

  EXPECT_TRUE(
      SendTreeChangeEvent(ax::mojom::Mutation::kNodeChanged, tree, button));
  EXPECT_THAT(notified_observers, testing::ElementsAre(1, 2));
  EXPECT_EQ(133, next_dynamic_id);

  allow_reentrant_additions = false;
  notified_observers.clear();
  EXPECT_TRUE(
      SendTreeChangeEvent(ax::mojom::Mutation::kNodeChanged, tree, button));
  ASSERT_EQ(35U, notified_observers.size());
  EXPECT_EQ(1, notified_observers[0]);
  EXPECT_EQ(2, notified_observers[1]);
  EXPECT_EQ(100, notified_observers[2]);
  EXPECT_EQ(132, notified_observers.back());
}

TEST_F(AutomationTreeManagerOwnerTest,
       SendTreeChangeEventDuringUnserializeReEntrantMutation) {
  const AXTreeID tree_id = CreateSimpleTreeWithButton();

  AddTreeChangeObserver(1, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(2, TreeChangeObserverFilter::kAllTreeChanges);
  AddTreeChangeObserver(3, TreeChangeObserverFilter::kAllTreeChanges);

  bool mutated = false;
  std::vector<std::tuple<int, int, std::string>> delivered_events;
  AddTreeChangeCallback(base::BindLambdaForTesting(
      [&](int observer_id, const AXTreeID& dispatched_tree_id, int node_id,
          std::string_view change_type) {
        EXPECT_EQ(tree_id, dispatched_tree_id);
        delivered_events.emplace_back(observer_id, node_id, change_type);
        if (observer_id == 1 && !mutated) {
          mutated = true;
          RemoveTreeChangeObserver(1);
          RemoveTreeChangeObserver(2);
          AddTreeChangeObserver(4, TreeChangeObserverFilter::kAllTreeChanges);
        }
      }));

  std::vector<AXTreeUpdate> updates(1);
  updates[0].root_id = kRootNodeId;
  AXNodeData& updated_button = updates[0].nodes.emplace_back();
  updated_button.id = kButtonNodeId;
  updated_button.role = ax::mojom::Role::kSwitch;
  SendAccessibilityEvents(tree_id, updates, gfx::Point(), {});

  EXPECT_THAT(delivered_events,
              testing::ElementsAre(
                  std::tuple(1, kButtonNodeId, std::string("nodeChanged")),
                  std::tuple(3, kButtonNodeId, std::string("nodeChanged")),
                  std::tuple(3, kRootNodeId, std::string("subtreeUpdateEnd")),
                  std::tuple(4, kRootNodeId, std::string("subtreeUpdateEnd"))));
}

TEST_F(AutomationTreeManagerOwnerTest,
       AddTreeChangeObserverRejectsDuplicateId) {
  AddTreeChangeObserver(1, TreeChangeObserverFilter::kAllTreeChanges);
  EXPECT_CHECK_DEATH(AddTreeChangeObserver(
      1, TreeChangeObserverFilter::kLiveRegionTreeChanges));
}

}  // namespace ui
