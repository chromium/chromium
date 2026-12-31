// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_event_bridge.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom-shared.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"
#include "chrome/browser/ui/performance_controls/tab_resource_usage_tab_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/browser_event_bridge.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/event_transformation.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/mojo_tree_builder.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_apis/tab_strip/events/event.h"
#include "components/browser_apis/tab_strip/events/event_observer.h"
#include "components/browser_apis/tab_strip/tab_strip_api_data_model.mojom.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/browser_apis/tab_strip/types/path.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/contextual_tasks/public/features.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace tabs_api {
namespace {

class RecordingEventObserver : public events::EventObserver {
 public:
  RecordingEventObserver() = default;
  ~RecordingEventObserver() override = default;

  void OnEvent(events::Event event) override {
    ++on_event_call_count_;
    RecordEvent(std::move(event));
  }

  void OnEvents(std::vector<events::Event> events) override {
    ++on_events_call_count_;
    std::vector<events::Event> batch_copy;
    batch_copy.reserve(events.size());
    for (auto& event : events) {
      batch_copy.push_back(std::visit(
          [](const auto& e) -> events::Event { return e.Clone(); }, event));
      RecordEvent(std::move(event));
    }
    event_batches_.push_back(std::move(batch_copy));
  }

  void Clear() {
    on_event_call_count_ = 0;
    on_events_call_count_ = 0;
    event_batches_.clear();
    tab_changes_.clear();
    tab_strip_changes_.clear();
    tab_strip_change_seqs_.clear();
    collection_created_events_.clear();
    closed_node_ids_.clear();
    nodes_closed_events_.clear();
    node_moved_events_.clear();
    event_seq_ = 0;
    first_nodes_closed_seq_.reset();
    last_nodes_closed_seq_.reset();
  }

  const mojom::TabChange* FindTabChange(tabs::TabHandle handle) const {
    const NodeId expected = NodeId::FromTabHandle(handle);
    const mojom::TabChange* result = nullptr;
    for (const auto& change : tab_changes_) {
      if (change->data.id == expected) {
        result = change.get();
      }
    }
    return result;
  }

  size_t on_event_call_count() const { return on_event_call_count_; }
  size_t on_events_call_count() const { return on_events_call_count_; }
  const std::vector<std::vector<events::Event>>& event_batches() const {
    return event_batches_;
  }
  const std::vector<mojom::TabChangePtr>& tab_changes() const {
    return tab_changes_;
  }
  const std::vector<mojom::TabStripPtr>& tab_strip_changes() const {
    return tab_strip_changes_;
  }
  const std::vector<size_t>& tab_strip_change_seqs() const {
    return tab_strip_change_seqs_;
  }
  std::optional<size_t> first_nodes_closed_seq() const {
    return first_nodes_closed_seq_;
  }
  std::optional<size_t> last_nodes_closed_seq() const {
    return last_nodes_closed_seq_;
  }
  const std::vector<mojom::OnCollectionCreatedEventPtr>&
  collection_created_events() const {
    return collection_created_events_;
  }
  const std::vector<NodeId>& closed_node_ids() const {
    return closed_node_ids_;
  }
  const std::vector<mojom::OnNodesClosedEventPtr>& nodes_closed_events() const {
    return nodes_closed_events_;
  }
  const std::vector<mojom::OnNodeMovedEventPtr>& node_moved_events() const {
    return node_moved_events_;
  }

 private:
  void RecordEvent(events::Event event) {
    const size_t seq = event_seq_++;
    if (auto* data_changed =
            std::get_if<mojom::OnDataChangedEventPtr>(&event)) {
      if ((*data_changed)->is_tab()) {
        tab_changes_.push_back((*data_changed)->get_tab().Clone());
      } else if ((*data_changed)->is_tab_strip()) {
        tab_strip_changes_.push_back(
            (*data_changed)->get_tab_strip()->data.Clone());
        tab_strip_change_seqs_.push_back(seq);
      }
    } else if (auto* collection_created =
                   std::get_if<mojom::OnCollectionCreatedEventPtr>(&event)) {
      collection_created_events_.push_back(std::move(*collection_created));
    } else if (auto* nodes_closed =
                   std::get_if<mojom::OnNodesClosedEventPtr>(&event)) {
      if (!first_nodes_closed_seq_.has_value()) {
        first_nodes_closed_seq_ = seq;
      }
      last_nodes_closed_seq_ = seq;
      for (const auto& closed_node : (*nodes_closed)->closed_nodes) {
        closed_node_ids_.push_back(closed_node->id);
      }
      nodes_closed_events_.push_back(std::move(*nodes_closed));
    } else if (auto* node_moved =
                   std::get_if<mojom::OnNodeMovedEventPtr>(&event)) {
      node_moved_events_.push_back(std::move(*node_moved));
    }
  }

 public:
  template <typename Predicate>
  const mojom::TabChange* FindTabChangeMatching(tabs::TabHandle handle,
                                                Predicate predicate) const {
    const NodeId expected = NodeId::FromTabHandle(handle);
    const mojom::TabChange* result = nullptr;
    for (const auto& change : tab_changes_) {
      if (change->data.id == expected && predicate(*change)) {
        result = change.get();
      }
    }
    return result;
  }

 private:
  size_t on_event_call_count_ = 0;
  size_t on_events_call_count_ = 0;
  size_t event_seq_ = 0;
  std::optional<size_t> first_nodes_closed_seq_;
  std::optional<size_t> last_nodes_closed_seq_;
  std::vector<std::vector<events::Event>> event_batches_;
  std::vector<mojom::TabChangePtr> tab_changes_;
  std::vector<mojom::TabStripPtr> tab_strip_changes_;
  std::vector<size_t> tab_strip_change_seqs_;
  std::vector<mojom::OnCollectionCreatedEventPtr> collection_created_events_;
  std::vector<NodeId> closed_node_ids_;
  std::vector<mojom::OnNodesClosedEventPtr> nodes_closed_events_;
  std::vector<mojom::OnNodeMovedEventPtr> node_moved_events_;
};

struct AttachedTabHelpers {
  std::unique_ptr<TabUIHelper> ui_helper;
  std::unique_ptr<tabs::TabAlertController> alert_controller;
  std::unique_ptr<TabResourceUsageTabHelper> resource_usage_helper;
};

// Destroys test tab helpers on kRemoved before TabStripModel destroys TabModel
// (mirroring TabFeatures teardown so UnownedUserDataHost is empty on dtor).
class RemovedTabHelperCleaner : public TabStripModelObserver {
 public:
  explicit RemovedTabHelperCleaner(
      std::map<tabs::TabHandle, AttachedTabHelpers>& helpers)
      : helpers_(helpers) {}

  void OnTabStripModelChanged(TabStripModel*,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange&) override {
    if (change.type() == TabStripModelChange::Type::kRemoved) {
      for (const auto& contents : change.GetRemove()->contents) {
        helpers_->erase(contents.tab->GetHandle());
      }
    }
  }

 private:
  raw_ref<std::map<tabs::TabHandle, AttachedTabHelpers>> helpers_;
};

class TabStripModelEventBridgeTest : public testing::Test {
 public:
  TabStripModelEventBridgeTest() = default;
  ~TabStripModelEventBridgeTest() override = default;

  void SetUp() override {
    model_ = std::make_unique<TabStripModel>(&delegate_, &profile_);
    adapter_ = std::make_unique<TabStripModelAdapterImpl>(model_.get(), "1");
    bridge_ =
        std::make_unique<tab_strip_model::TabStripModelEventBridge>(*adapter_);
    bridge_->AddObserver(&observer_);
  }

  void TearDown() override {
    bridge_->RemoveObserver(&observer_);
    bridge_.reset();
    adapter_.reset();
    tab_helpers_.clear();
    if (model_) {
      model_->CloseAllTabs();
      model_.reset();
    }
  }

  tabs::TabHandle AppendTab(TabStripModel* target_model,
                            bool foreground = true) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    favicon::ContentFaviconDriver::CreateForWebContents(web_contents.get(),
                                                        nullptr);

    auto tab_model =
        std::make_unique<tabs::TabModel>(std::move(web_contents), target_model);
    tabs::TabInterface* tab = tab_model.get();
    const tabs::TabHandle handle = tab->GetHandle();

    AttachedTabHelpers helpers;
    helpers.ui_helper = std::make_unique<TabUIHelper>(*tab);
    helpers.alert_controller = std::make_unique<tabs::TabAlertController>(*tab);
    helpers.resource_usage_helper =
        std::make_unique<TabResourceUsageTabHelper>(*tab);
    tab_helpers_.emplace(handle, std::move(helpers));

    target_model->AppendTab(std::move(tab_model), foreground);
    return handle;
  }

  tabs::TabHandle AppendTab(bool foreground = true) {
    return AppendTab(model_.get(), foreground);
  }

  void CloseTabAt(int index) {
    const tabs::TabHandle handle = model_->GetTabAtIndex(index)->GetHandle();
    tab_helpers_.erase(handle);
    model_->CloseWebContentsAt(index, TabCloseTypes::CLOSE_NONE);
  }

  struct SplitSetup {
    split_tabs::SplitTabId id;
    tabs::TabCollectionHandle handle;
  };

  SplitSetup CreateSplit(TabStripModel* target_model, int other_index) {
    const split_tabs::SplitTabId split_id = target_model->AddToNewSplit(
        {other_index}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kToolbarButton);
    return {split_id,
            target_model->GetSplitData(split_id)->GetCollectionHandle()};
  }

  SplitSetup CreateSplit(int other_index) {
    return CreateSplit(model_.get(), other_index);
  }

  bool IsTabStripClosing() const {
    auto topology = adapter_->GetTabStripTopology(model_->Root()->GetHandle());
    return topology->children[0]->data->get_tab_strip()->is_closing;
  }

  void ExpectClosedNodes(
      const RecordingEventObserver& observer,
      const absl::flat_hash_map<NodeId, mojom::NodeCloseReason>& expected) {
    absl::flat_hash_set<NodeId> seen_ids;
    for (const auto& event : observer.nodes_closed_events()) {
      EXPECT_FALSE(event->closed_nodes.empty());
      for (const auto& node : event->closed_nodes) {
        auto it = expected.find(node->id);
        ASSERT_NE(it, expected.end())
            << "Unexpected closed node " << node->id.Id();
        EXPECT_EQ(node->reason, it->second)
            << "Wrong close reason for node " << node->id.Id();
        EXPECT_TRUE(seen_ids.insert(node->id).second)
            << "Duplicate close event for node " << node->id.Id();
      }
    }
    EXPECT_EQ(seen_ids.size(), expected.size());
  }

  void CloseAllTabsForModel(TabStripModel* target_model) {
    for (int i = 0; i < target_model->count(); ++i) {
      tab_helpers_.erase(target_model->GetTabAtIndex(i)->GetHandle());
    }
    target_model->CloseAllTabs();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_enabler_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  TestingProfile profile_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> model_;
  std::unique_ptr<TabStripModelAdapterImpl> adapter_;
  std::unique_ptr<tab_strip_model::TabStripModelEventBridge> bridge_;
  RecordingEventObserver observer_;
  std::map<tabs::TabHandle, AttachedTabHelpers> tab_helpers_;
};

TEST_F(TabStripModelEventBridgeTest, ShiftExtendEmitsSymmetricSelectionEvents) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t3 = AppendTab(/*foreground=*/false);
  ASSERT_EQ(model_->active_index(), 0);

  observer_.Clear();
  model_->ExtendSelectionTo(2);

  // Expanding selection from {t0} to {t0, t1, t2} (active: t0 -> t2) must emit
  // updates for t0 (deactivated), t1 (newly selected), and t2 (newly active
  // and selected), but not untouched t3.
  EXPECT_EQ(observer_.tab_changes().size(), 3u);

  const mojom::TabChange* change0 = observer_.FindTabChange(t0);
  ASSERT_NE(change0, nullptr);
  EXPECT_FALSE(change0->data.is_active);
  EXPECT_TRUE(change0->data.is_selected);
  EXPECT_TRUE(change0->mask->is_active);
  EXPECT_FALSE(change0->mask->is_selected);

  const mojom::TabChange* change1 = observer_.FindTabChange(t1);
  ASSERT_NE(change1, nullptr);
  EXPECT_FALSE(change1->data.is_active);
  EXPECT_TRUE(change1->data.is_selected);
  EXPECT_FALSE(change1->mask->is_active);
  EXPECT_TRUE(change1->mask->is_selected);

  const mojom::TabChange* change2 = observer_.FindTabChange(t2);
  ASSERT_NE(change2, nullptr);
  EXPECT_TRUE(change2->data.is_active);
  EXPECT_TRUE(change2->data.is_selected);
  EXPECT_TRUE(change2->mask->is_active);
  EXPECT_TRUE(change2->mask->is_selected);

  EXPECT_EQ(observer_.FindTabChange(t3), nullptr);

  // Shrinking selection from {t0, t1, t2} to {t0, t1} (active: t2 -> t1) must
  // emit updates for t1 (newly active) and t2 (deactivated and deselected).
  observer_.Clear();
  model_->ExtendSelectionTo(1);

  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  EXPECT_EQ(observer_.FindTabChange(t0), nullptr);
  EXPECT_EQ(observer_.FindTabChange(t3), nullptr);

  const mojom::TabChange* shrink1 = observer_.FindTabChange(t1);
  ASSERT_NE(shrink1, nullptr);
  EXPECT_TRUE(shrink1->data.is_active);
  EXPECT_TRUE(shrink1->data.is_selected);
  EXPECT_TRUE(shrink1->mask->is_active);
  EXPECT_FALSE(shrink1->mask->is_selected);

  const mojom::TabChange* shrink2 = observer_.FindTabChange(t2);
  ASSERT_NE(shrink2, nullptr);
  EXPECT_FALSE(shrink2->data.is_active);
  EXPECT_FALSE(shrink2->data.is_selected);
  EXPECT_TRUE(shrink2->mask->is_active);
  EXPECT_TRUE(shrink2->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest, CtrlToggleSelectAndDeselectEmitsEvents) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);

  // Ctrl-select t2 -> selected = {t0, t2}, active = t2.
  observer_.Clear();
  model_->SelectTabAt(2);

  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  const mojom::TabChange* select_t0 = observer_.FindTabChange(t0);
  ASSERT_NE(select_t0, nullptr);
  EXPECT_FALSE(select_t0->data.is_active);
  EXPECT_TRUE(select_t0->data.is_selected);
  EXPECT_TRUE(select_t0->mask->is_active);

  const mojom::TabChange* select_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(select_t2, nullptr);
  EXPECT_TRUE(select_t2->data.is_active);
  EXPECT_TRUE(select_t2->data.is_selected);
  EXPECT_TRUE(select_t2->mask->is_active);
  EXPECT_TRUE(select_t2->mask->is_selected);
  EXPECT_EQ(observer_.FindTabChange(t1), nullptr);

  // Ctrl-select t1 -> selected = {t0, t1, t2}, active = t1, anchor = t1.
  observer_.Clear();
  model_->SelectTabAt(1);
  ASSERT_NE(observer_.FindTabChange(t1), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t1)->data.is_selected);
  EXPECT_TRUE(observer_.FindTabChange(t1)->mask->is_selected);

  // Ctrl-deselect non-active, non-anchor t2 -> only t2 changes.
  observer_.Clear();
  model_->DeselectTabAt(2);

  EXPECT_EQ(observer_.tab_changes().size(), 1u);
  const mojom::TabChange* deselect_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(deselect_t2, nullptr);
  EXPECT_FALSE(deselect_t2->data.is_active);
  EXPECT_FALSE(deselect_t2->data.is_selected);
  EXPECT_FALSE(deselect_t2->mask->is_active);
  EXPECT_TRUE(deselect_t2->mask->is_selected);

  // Ctrl-deselect active t1 -> selected = {t0}, active = t0.
  observer_.Clear();
  model_->DeselectTabAt(1);

  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  const mojom::TabChange* reactivated_t0 = observer_.FindTabChange(t0);
  ASSERT_NE(reactivated_t0, nullptr);
  EXPECT_TRUE(reactivated_t0->data.is_active);
  EXPECT_TRUE(reactivated_t0->data.is_selected);
  EXPECT_TRUE(reactivated_t0->mask->is_active);

  const mojom::TabChange* deselect_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(deselect_t1, nullptr);
  EXPECT_FALSE(deselect_t1->data.is_active);
  EXPECT_FALSE(deselect_t1->data.is_selected);
  EXPECT_TRUE(deselect_t1->mask->is_active);
  EXPECT_TRUE(deselect_t1->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest, SplitTabCreateAndActivationFanOut) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  ASSERT_EQ(model_->active_index(), 1);

  // Creating Split(t1, t2) while t1 is active selects t2 without changing t1's
  // foreground, active, or selected state, so only t2 emits a TabChange event.
  observer_.Clear();
  model_->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                        split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(observer_.tab_changes().size(), 1u);
  EXPECT_EQ(observer_.FindTabChange(t1), nullptr);

  const mojom::TabChange* split_create_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(split_create_t2, nullptr);
  EXPECT_FALSE(split_create_t2->data.is_active);
  EXPECT_TRUE(split_create_t2->data.is_selected);
  EXPECT_FALSE(split_create_t2->mask->is_active);
  EXPECT_TRUE(split_create_t2->mask->is_selected);

  // Switching away from Split(t1, t2) to t0 must deselect both split tabs in
  // a single batch.
  observer_.Clear();
  model_->ActivateTabAt(0);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 1u);
  EXPECT_EQ(observer_.tab_changes().size(), 3u);
  const mojom::TabChange* leave_t0 = observer_.FindTabChange(t0);
  ASSERT_NE(leave_t0, nullptr);
  EXPECT_TRUE(leave_t0->data.is_active);
  EXPECT_TRUE(leave_t0->data.is_selected);

  const mojom::TabChange* leave_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(leave_t1, nullptr);
  EXPECT_FALSE(leave_t1->data.is_active);
  EXPECT_FALSE(leave_t1->data.is_selected);
  EXPECT_TRUE(leave_t1->mask->is_active);
  EXPECT_TRUE(leave_t1->mask->is_selected);

  const mojom::TabChange* leave_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(leave_t2, nullptr);
  EXPECT_FALSE(leave_t2->data.is_active);
  EXPECT_FALSE(leave_t2->data.is_selected);
  EXPECT_FALSE(leave_t2->mask->is_active);
  EXPECT_TRUE(leave_t2->mask->is_selected);

  // Switching back into Split(t1, t2) by activating t1 must emit
  // is_selected = true for sibling tab t2 while keeping is_active = false on
  // t2.
  observer_.Clear();
  model_->ActivateTabAt(1);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 1u);
  EXPECT_EQ(observer_.tab_changes().size(), 3u);
  const mojom::TabChange* enter_t0 = observer_.FindTabChange(t0);
  ASSERT_NE(enter_t0, nullptr);
  EXPECT_FALSE(enter_t0->data.is_active);
  EXPECT_FALSE(enter_t0->data.is_selected);

  const mojom::TabChange* enter_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(enter_t1, nullptr);
  EXPECT_TRUE(enter_t1->data.is_active);
  EXPECT_TRUE(enter_t1->data.is_selected);
  EXPECT_TRUE(enter_t1->mask->is_active);
  EXPECT_TRUE(enter_t1->mask->is_selected);

  const mojom::TabChange* enter_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(enter_t2, nullptr);
  EXPECT_FALSE(enter_t2->data.is_active);
  EXPECT_TRUE(enter_t2->data.is_selected);
  EXPECT_FALSE(enter_t2->mask->is_active);
  EXPECT_TRUE(enter_t2->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest,
       SplitTabActivePaneSwitchNotifiesBothPanes) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  model_->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                        split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Switching focused tab within Split(t1, t2) flips is_active from t1 to t2
  // in one batch.
  observer_.Clear();
  model_->ActivateTabAt(2);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 1u);
  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  const mojom::TabChange* swap_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(swap_t1, nullptr);
  EXPECT_FALSE(swap_t1->data.is_active);
  EXPECT_TRUE(swap_t1->data.is_selected);
  EXPECT_TRUE(swap_t1->mask->is_active);
  EXPECT_FALSE(swap_t1->mask->is_selected);

  const mojom::TabChange* swap_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(swap_t2, nullptr);
  EXPECT_TRUE(swap_t2->data.is_active);
  EXPECT_TRUE(swap_t2->data.is_selected);
  EXPECT_TRUE(swap_t2->mask->is_active);
  EXPECT_FALSE(swap_t2->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest,
       SplitTabCtrlToggleSelectAndDeselectFanOut) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  model_->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                        split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Ctrl-toggle selecting Split(t1, t2) while t0 is active must emit
  // is_selected = true for both split tabs.
  model_->ActivateTabAt(0);
  observer_.Clear();
  model_->SelectTabAt(1);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 1u);
  EXPECT_EQ(observer_.tab_changes().size(), 3u);
  const mojom::TabChange* ctrl_sel_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(ctrl_sel_t1, nullptr);
  EXPECT_TRUE(ctrl_sel_t1->data.is_active);
  EXPECT_TRUE(ctrl_sel_t1->data.is_selected);
  EXPECT_TRUE(ctrl_sel_t1->mask->is_selected);

  const mojom::TabChange* ctrl_sel_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(ctrl_sel_t2, nullptr);
  EXPECT_FALSE(ctrl_sel_t2->data.is_active);
  EXPECT_TRUE(ctrl_sel_t2->data.is_selected);
  EXPECT_TRUE(ctrl_sel_t2->mask->is_selected);

  // Ctrl-toggle deselecting Split(t1, t2) must emit is_selected = false for
  // both split tabs.
  observer_.Clear();
  model_->DeselectTabAt(1);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 1u);
  EXPECT_EQ(observer_.tab_changes().size(), 3u);
  const mojom::TabChange* ctrl_desel_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(ctrl_desel_t1, nullptr);
  EXPECT_FALSE(ctrl_desel_t1->data.is_active);
  EXPECT_FALSE(ctrl_desel_t1->data.is_selected);
  EXPECT_TRUE(ctrl_desel_t1->mask->is_selected);

  const mojom::TabChange* ctrl_desel_t2 = observer_.FindTabChange(t2);
  ASSERT_NE(ctrl_desel_t2, nullptr);
  EXPECT_FALSE(ctrl_desel_t2->data.is_active);
  EXPECT_FALSE(ctrl_desel_t2->data.is_selected);
  EXPECT_TRUE(ctrl_desel_t2->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest, SelectionChangesDuringTabRemoval) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);

  // Case 1: Removing sole active tab t0 at index 0 shifts t1 into index 0 and
  // makes t1 newly active and selected. Handle-based diffing across `old_state`
  // and `new_state` must report mask->is_selected = true for t1.
  observer_.Clear();
  CloseTabAt(0);

  ASSERT_EQ(observer_.closed_node_ids().size(), 1u);
  EXPECT_EQ(observer_.closed_node_ids()[0], NodeId::FromTabHandle(t0));
  EXPECT_EQ(observer_.FindTabChange(t0), nullptr);

  const mojom::TabChange* promoted_t1 = observer_.FindTabChange(t1);
  ASSERT_NE(promoted_t1, nullptr);
  EXPECT_TRUE(promoted_t1->data.is_active);
  EXPECT_TRUE(promoted_t1->data.is_selected);
  EXPECT_TRUE(promoted_t1->mask->is_active);
  EXPECT_TRUE(promoted_t1->mask->is_selected);
  EXPECT_EQ(observer_.FindTabChange(t2), nullptr);

  // Case 2: Multi-select {t1, t3} (skipping t2) with t1 active, then remove
  // t1. TabStripModel keeps t3 selected and promotes it to active while t2
  // shifts into index 0 (unselected). Must notify t3 without emitting a
  // spurious event for shifted unselected t2.
  const tabs::TabHandle t3 = AppendTab(/*foreground=*/false);
  ui::ListSelectionModel multi_selection;
  multi_selection.AddIndexToSelection(0);  // t1
  multi_selection.AddIndexToSelection(2);  // t3
  multi_selection.set_active(0);
  multi_selection.set_anchor(0);
  model_->SetSelectionFromModel(multi_selection);

  observer_.Clear();
  CloseTabAt(0);  // Removes t1.

  ASSERT_EQ(observer_.closed_node_ids().size(), 1u);
  EXPECT_EQ(observer_.closed_node_ids()[0], NodeId::FromTabHandle(t1));
  EXPECT_EQ(observer_.FindTabChange(t1), nullptr);
  EXPECT_EQ(observer_.FindTabChange(t2), nullptr);

  const mojom::TabChange* promoted_t3 = observer_.FindTabChange(t3);
  ASSERT_NE(promoted_t3, nullptr);
  EXPECT_TRUE(promoted_t3->data.is_active);
  EXPECT_TRUE(promoted_t3->data.is_selected);
  EXPECT_TRUE(promoted_t3->mask->is_active);
  EXPECT_FALSE(promoted_t3->mask->is_selected);
}

TEST_F(TabStripModelEventBridgeTest,
       RemovingUnselectedTabBeforeSelectedDoesNotEmitSpuriousSelectionEvents) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  ASSERT_EQ(model_->active_index(), 1);

  // Closing unselected t0 shifts t1 from index 1 to 0, but no tab's selection
  // or activation state actually changes.
  observer_.Clear();
  CloseTabAt(0);

  ASSERT_EQ(observer_.closed_node_ids().size(), 1u);
  EXPECT_EQ(observer_.closed_node_ids()[0], NodeId::FromTabHandle(t0));
  EXPECT_TRUE(observer_.tab_changes().empty());
  EXPECT_TRUE(t1.Get()->IsActivated());
  EXPECT_TRUE(t1.Get()->IsSelected());
  EXPECT_FALSE(t2.Get()->IsSelected());
}

TEST_F(TabStripModelEventBridgeTest,
       AnchorOnlyChangeDoesNotEmitTabChangeEvent) {
  AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  AppendTab(/*foreground=*/false);

  ui::ListSelectionModel initial;
  initial.AddIndexRangeToSelection(0, 2);
  initial.set_active(0);
  initial.set_anchor(0);
  model_->SetSelectionFromModel(initial);

  // Move only the anchor from t0 to t2 while keeping selected = {t0, t1, t2}
  // and active = t0 unchanged. Neither mojom::Tab nor TabFieldMask exposes
  // anchor state, so no TabChange events should be emitted.
  observer_.Clear();
  ui::ListSelectionModel anchor_moved = initial;
  anchor_moved.set_anchor(2);
  model_->SetSelectionFromModel(anchor_moved);

  EXPECT_TRUE(observer_.tab_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       DetachedTabGroupInsertionEmitsDirectSubtreeWithoutWindowWrapper) {
  // Set up a source TabStripModel containing a tab group to detach.
  TestTabStripModelDelegate source_delegate;
  auto source_model =
      std::make_unique<TabStripModel>(&source_delegate, &profile_);
  base::ScopedClosureRunner cleanup_source(base::BindOnce(
      &TabStripModelEventBridgeTest::CloseAllTabsForModel,
      base::Unretained(this), base::Unretained(source_model.get())));
  AppendTab(source_model.get(), /*foreground=*/true);
  const tabs::TabHandle g0 =
      AppendTab(source_model.get(), /*foreground=*/false);
  const tabs::TabHandle g1 =
      AppendTab(source_model.get(), /*foreground=*/false);
  const tab_groups::TabGroupId group_id = source_model->AddToNewGroup({1, 2});
  const tabs::TabCollectionHandle group_handle =
      source_model->group_model()->GetTabGroup(group_id)->GetCollectionHandle();

  // Destination model already has one tab.
  AppendTab(/*foreground=*/true);
  observer_.Clear();

  std::unique_ptr<DetachedTabCollection> detached_group =
      source_model->DetachTabGroupForInsertion(group_id);
  model_->InsertDetachedTabGroupAt(std::move(detached_group), /*index=*/1);

  ASSERT_EQ(observer_.collection_created_events().size(), 1u);
  const mojom::OnCollectionCreatedEventPtr& event =
      observer_.collection_created_events()[0];
  EXPECT_EQ(event->position.index(), 1u);
  EXPECT_EQ(
      event->position.path().components().back(),
      NodeId::FromTabCollectionHandle(model_->GetUnpinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting())));

  // Must be rooted directly at the TabGroup collection, NOT wrapped in a
  // spurious Data::Window container.
  ASSERT_TRUE(event->collection);
  ASSERT_TRUE(event->collection->data);
  EXPECT_FALSE(event->collection->data->is_window());
  ASSERT_TRUE(event->collection->data->is_tab_group());
  EXPECT_EQ(event->collection->data->get_tab_group()->id,
            NodeId::FromTabCollectionHandle(group_handle));

  ASSERT_EQ(event->collection->children.size(), 2u);
  ASSERT_TRUE(event->collection->children[0]->data->is_tab());
  EXPECT_EQ(event->collection->children[0]->data->get_tab().id,
            NodeId::FromTabHandle(g0));
  ASSERT_TRUE(event->collection->children[1]->data->is_tab());
  EXPECT_EQ(event->collection->children[1]->data->get_tab().id,
            NodeId::FromTabHandle(g1));
}

TEST_F(TabStripModelEventBridgeTest,
       DetachedSplitTabInsertionEmitsDirectSubtreeWithoutWindowWrapper) {
  TestTabStripModelDelegate source_delegate;
  auto source_model =
      std::make_unique<TabStripModel>(&source_delegate, &profile_);
  base::ScopedClosureRunner cleanup_source(base::BindOnce(
      &TabStripModelEventBridgeTest::CloseAllTabsForModel,
      base::Unretained(this), base::Unretained(source_model.get())));
  AppendTab(source_model.get(), /*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(source_model.get(), /*foreground=*/true);
  const tabs::TabHandle s1 =
      AppendTab(source_model.get(), /*foreground=*/false);
  const split_tabs::SplitTabId split_id = source_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  const tabs::TabCollectionHandle split_handle =
      source_model->GetSplitData(split_id)->GetCollectionHandle();

  AppendTab(/*foreground=*/true);
  observer_.Clear();

  std::unique_ptr<DetachedTabCollection> detached_split =
      source_model->DetachSplitTabForInsertion(split_id);
  model_->InsertDetachedSplitTabAt(std::move(detached_split), /*index=*/1,
                                   /*pinned=*/false, std::nullopt);

  ASSERT_EQ(observer_.collection_created_events().size(), 1u);
  const mojom::OnCollectionCreatedEventPtr& event =
      observer_.collection_created_events()[0];
  ASSERT_TRUE(event->collection);
  ASSERT_TRUE(event->collection->data);
  EXPECT_FALSE(event->collection->data->is_window());
  ASSERT_TRUE(event->collection->data->is_split_tab());
  EXPECT_EQ(event->collection->data->get_split_tab()->id,
            NodeId::FromTabCollectionHandle(split_handle));

  ASSERT_EQ(event->collection->children.size(), 2u);
  ASSERT_TRUE(event->collection->children[0]->data->is_tab());
  EXPECT_EQ(event->collection->children[0]->data->get_tab().id,
            NodeId::FromTabHandle(s0));
  ASSERT_TRUE(event->collection->children[1]->data->is_tab());
  EXPECT_EQ(event->collection->children[1]->data->get_tab().id,
            NodeId::FromTabHandle(s1));
}

TEST_F(TabStripModelEventBridgeTest, MojoTreeBuilderBuildVsBuildSubtree) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle g0 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle g1 = AppendTab(/*foreground=*/false);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({1, 2});
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();

  MojoTreeBuilder builder(model_.get(), "42");

  // Build(root) wraps the TabStrip root in a Data::Window container.
  mojom::ContainerPtr full_tree = builder.Build(model_->Root()->GetHandle());
  ASSERT_TRUE(full_tree->data->is_window());
  EXPECT_EQ(full_tree->data->get_window()->id, NodeId::FromWindowId("42"));
  ASSERT_EQ(full_tree->children.size(), 1u);
  EXPECT_TRUE(full_tree->children[0]->data->is_tab_strip());

  // BuildSubtree(group_handle) returns the TabGroup container directly without
  // a Data::Window wrapper.
  mojom::ContainerPtr subtree = builder.BuildSubtree(group_handle);
  EXPECT_FALSE(subtree->data->is_window());
  ASSERT_TRUE(subtree->data->is_tab_group());
  EXPECT_EQ(subtree->data->get_tab_group()->id,
            NodeId::FromTabCollectionHandle(group_handle));
  ASSERT_EQ(subtree->children.size(), 2u);
  EXPECT_EQ(subtree->children[0]->data->get_tab().id,
            NodeId::FromTabHandle(g0));
  EXPECT_EQ(subtree->children[1]->data->get_tab().id,
            NodeId::FromTabHandle(g1));

  // TabStripModelAdapterImpl::GetTabStripTopology wraps the root
  // TabStripCollection in Data::Window; GetCollectionSubtree returns child
  // collections directly.
  mojom::ContainerPtr adapter_root =
      adapter_->GetTabStripTopology(model_->Root()->GetHandle());
  ASSERT_TRUE(adapter_root->data->is_window());
  ASSERT_EQ(adapter_root->children.size(), 1u);
  EXPECT_TRUE(adapter_root->children[0]->data->is_tab_strip());

  mojom::ContainerPtr adapter_group =
      adapter_->GetCollectionSubtree(group_handle);
  EXPECT_FALSE(adapter_group->data->is_window());
  ASSERT_TRUE(adapter_group->data->is_tab_group());
  EXPECT_EQ(adapter_group->children.size(), 2u);
}

TEST_F(TabStripModelEventBridgeTest,
       CloseTabEmitsClosedReasonWithoutEmptyEvents) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  observer_.Clear();

  CloseTabAt(0);

  ExpectClosedNodes(observer_, {{NodeId::FromTabHandle(t0),
                                 mojom::NodeCloseReason::kClosed}});
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest, DetachTabEmitsDetachedReason) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  observer_.Clear();

  std::unique_ptr<tabs::TabModel> detached =
      model_->DetachTabAtForInsertion(/*index=*/1);
  tab_helpers_.erase(t1);

  ExpectClosedNodes(observer_, {{NodeId::FromTabHandle(t1),
                                 mojom::NodeCloseReason::kDetached}});
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       CloseTabGroupEmitsClosedReasonWithoutDuplicatesOrEmptyEvents) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  AppendTab(/*foreground=*/false);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1, 2});
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();
  observer_.Clear();

  tab_helpers_.erase(t0);
  tab_helpers_.erase(t1);
  tab_helpers_.erase(t2);
  model_->CloseAllTabsInGroup(group_id);

  ExpectClosedNodes(
      observer_,
      {{NodeId::FromTabCollectionHandle(group_handle),
        mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t0), mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t1), mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t2), mojom::NodeCloseReason::kClosed}});
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       DetachTabGroupEmitsDetachedReasonWithoutDuplicates) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle g0 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle g1 = AppendTab(/*foreground=*/false);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({1, 2});
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();
  observer_.Clear();

  std::unique_ptr<DetachedTabCollection> detached =
      model_->DetachTabGroupForInsertion(group_id);
  tab_helpers_.erase(g0);
  tab_helpers_.erase(g1);

  ExpectClosedNodes(
      observer_,
      {{NodeId::FromTabCollectionHandle(group_handle),
        mojom::NodeCloseReason::kDetached},
       {NodeId::FromTabHandle(g0), mojom::NodeCloseReason::kDetached},
       {NodeId::FromTabHandle(g1), mojom::NodeCloseReason::kDetached}});
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       DetachSplitTabEmitsDetachedReasonAndDoesNotLeakUnsplitTracking) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  const SplitSetup split = CreateSplit(/*other_index=*/2);
  observer_.Clear();

  std::unique_ptr<DetachedTabCollection> detached =
      model_->DetachSplitTabForInsertion(split.id);
  tab_helpers_.erase(s0);
  tab_helpers_.erase(s1);

  EXPECT_TRUE(observer_.node_moved_events().empty());
  ExpectClosedNodes(
      observer_,
      {{NodeId::FromTabCollectionHandle(split.handle),
        mojom::NodeCloseReason::kDetached},
       {NodeId::FromTabHandle(s0), mojom::NodeCloseReason::kDetached},
       {NodeId::FromTabHandle(s1), mojom::NodeCloseReason::kDetached}});
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest, CloseAllTabsEmitsTabStripClosingState) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle t2 = AppendTab(/*foreground=*/false);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1});
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();
  observer_.Clear();

  CloseAllTabsForModel(model_.get());

  ASSERT_EQ(observer_.tab_strip_changes().size(), 2u);
  EXPECT_TRUE(observer_.tab_strip_changes()[0]->is_closing);
  EXPECT_FALSE(observer_.tab_strip_changes()[1]->is_closing);
  ASSERT_TRUE(observer_.first_nodes_closed_seq().has_value());
  ASSERT_TRUE(observer_.last_nodes_closed_seq().has_value());
  EXPECT_LT(observer_.tab_strip_change_seqs()[0],
            *observer_.first_nodes_closed_seq());
  EXPECT_GT(observer_.tab_strip_change_seqs()[1],
            *observer_.last_nodes_closed_seq());
  EXPECT_FALSE(IsTabStripClosing());
  ExpectClosedNodes(
      observer_,
      {{NodeId::FromTabCollectionHandle(group_handle),
        mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t0), mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t1), mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(t2), mojom::NodeCloseReason::kClosed}});
}

TEST_F(TabStripModelEventBridgeTest,
       ClosingOneTabOfTwoTabSplitBatchesMoveAndRemovals) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  const SplitSetup split = CreateSplit(/*other_index=*/2);
  const Path expected_from_path = adapter_->GetPathForCollection(split.handle);
  ASSERT_GT(expected_from_path.components().size(), 2u);
  observer_.Clear();

  CloseTabAt(1);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  ASSERT_EQ(observer_.on_events_call_count(), 1u);
  ASSERT_EQ(observer_.event_batches().size(), 1u);
  const auto& batch = observer_.event_batches()[0];

  std::optional<size_t> first_move_index;
  std::optional<size_t> split_close_index;
  std::optional<size_t> tab_close_index;
  bool saw_surviving_tab_unsplit_move = false;
  for (size_t i = 0; i < batch.size(); ++i) {
    if (const auto* move = std::get_if<mojom::OnNodeMovedEventPtr>(&batch[i])) {
      if (!first_move_index) {
        first_move_index = i;
      }
      EXPECT_EQ((*move)->from.path(), expected_from_path);
      if ((*move)->id == NodeId::FromTabHandle(s1)) {
        saw_surviving_tab_unsplit_move = true;
      }
    } else if (const auto* closed =
                   std::get_if<mojom::OnNodesClosedEventPtr>(&batch[i])) {
      for (const auto& node : (*closed)->closed_nodes) {
        EXPECT_EQ(node->reason, mojom::NodeCloseReason::kClosed);
        if (node->id == NodeId::FromTabCollectionHandle(split.handle)) {
          split_close_index = i;
        } else if (node->id == NodeId::FromTabHandle(s0)) {
          tab_close_index = i;
        }
      }
    }
  }
  EXPECT_TRUE(saw_surviving_tab_unsplit_move);
  ASSERT_TRUE(first_move_index.has_value());
  ASSERT_TRUE(split_close_index.has_value());
  ASSERT_TRUE(tab_close_index.has_value());
  EXPECT_LT(*first_move_index, *split_close_index);
  EXPECT_LT(*split_close_index, *tab_close_index);

  // Subsequent regular moves must emit immediately via OnEvent.
  observer_.Clear();
  model_->MoveWebContentsAt(/*index=*/1, /*to_position=*/0,
                            /*select_after_move=*/false);
  EXPECT_EQ(observer_.on_events_call_count(), 0u);
  EXPECT_EQ(observer_.on_event_call_count(), 1u);
  ASSERT_EQ(observer_.node_moved_events().size(), 1u);
  EXPECT_EQ(observer_.node_moved_events()[0]->id, NodeId::FromTabHandle(s1));
}

TEST_F(TabStripModelEventBridgeTest,
       DetachingOneTabOfTwoTabSplitBatchesMoveAndDetaches) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  const SplitSetup split = CreateSplit(/*other_index=*/2);
  const Path expected_from_path = adapter_->GetPathForCollection(split.handle);
  observer_.Clear();

  std::unique_ptr<tabs::TabModel> detached = model_->DetachTabAtForInsertion(1);
  ASSERT_TRUE(detached);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  ASSERT_EQ(observer_.on_events_call_count(), 1u);

  bool saw_surviving_move = false;
  for (const auto& move_event : observer_.node_moved_events()) {
    EXPECT_EQ(move_event->from.path(), expected_from_path);
    if (move_event->id == NodeId::FromTabHandle(s1)) {
      saw_surviving_move = true;
    }
  }
  EXPECT_TRUE(saw_surviving_move);

  // Detaching one tab removes the 2-tab split collection (kClosed) while the
  // detached tab itself is marked kDetached.
  ExpectClosedNodes(observer_, {{NodeId::FromTabCollectionHandle(split.handle),
                                 mojom::NodeCloseReason::kClosed},
                                {NodeId::FromTabHandle(s0),
                                 mojom::NodeCloseReason::kDetached}});

  tab_helpers_.erase(s0);
  detached.reset();

  // Subsequent regular move must not remain buffered.
  observer_.Clear();
  model_->MoveWebContentsAt(/*index=*/1, /*to_position=*/0,
                            /*select_after_move=*/false);
  EXPECT_EQ(observer_.on_events_call_count(), 0u);
  EXPECT_EQ(observer_.on_event_call_count(), 1u);
}

TEST_F(TabStripModelEventBridgeTest,
       ClosingGroupedTwoTabSplitBatchesMoveSplitGroupAndTabs) {
  AppendTab(/*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({1, 2});
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();
  const SplitSetup split = CreateSplit(/*other_index=*/2);
  observer_.Clear();

  RemovedTabHelperCleaner cleaner(tab_helpers_);
  model_->AddObserver(&cleaner);
  model_->CloseAllTabsInGroup(group_id);
  model_->RemoveObserver(&cleaner);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  ASSERT_EQ(observer_.on_events_call_count(), 1u);
  ExpectClosedNodes(
      observer_,
      {{NodeId::FromTabCollectionHandle(split.handle),
        mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabCollectionHandle(group_handle),
        mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(s0), mojom::NodeCloseReason::kClosed},
       {NodeId::FromTabHandle(s1), mojom::NodeCloseReason::kClosed}});
}

TEST_F(TabStripModelEventBridgeTest,
       ClosingOneTabOfSplitInsideGroupPreservesGroupInSingleBatch) {
  AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  model_->AddToNewGroup({1, 2, 3});
  const SplitSetup split = CreateSplit(/*other_index=*/3);
  observer_.Clear();

  CloseTabAt(2);

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  ASSERT_EQ(observer_.on_events_call_count(), 1u);
  ExpectClosedNodes(observer_, {{NodeId::FromTabCollectionHandle(split.handle),
                                 mojom::NodeCloseReason::kClosed},
                                {NodeId::FromTabHandle(s0),
                                 mojom::NodeCloseReason::kClosed}});
}

TEST_F(TabStripModelEventBridgeTest,
       ExplicitUnsplitEmitsUnbatchedMovesWithoutTabRemoval) {
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  const SplitSetup split = CreateSplit(/*other_index=*/1);
  observer_.Clear();

  model_->RemoveSplit(split.id);

  EXPECT_EQ(observer_.on_events_call_count(), 0u);
  EXPECT_GT(observer_.on_event_call_count(), 0u);
  ASSERT_EQ(observer_.node_moved_events().size(), 2u);
  for (const auto& move_event : observer_.node_moved_events()) {
    EXPECT_TRUE(move_event->id == NodeId::FromTabHandle(s0) ||
                move_event->id == NodeId::FromTabHandle(s1));
  }
  ExpectClosedNodes(observer_, {{NodeId::FromTabCollectionHandle(split.handle),
                                 mojom::NodeCloseReason::kClosed}});
}

TEST_F(TabStripModelEventBridgeTest,
       UnloadListenerBlockingCloseDoesNotBufferOrEmitEvents) {
  class UnloadBlockingDelegate : public TestTabStripModelDelegate {
   public:
    void set_block_close(bool block_close) { block_close_ = block_close; }
    bool RunUnloadListenerBeforeClosing(content::WebContents*) override {
      return block_close_;
    }

   private:
    bool block_close_ = true;
  };

  UnloadBlockingDelegate blocking_delegate;
  auto blocking_model =
      std::make_unique<TabStripModel>(&blocking_delegate, &profile_);
  auto blocking_adapter =
      std::make_unique<TabStripModelAdapterImpl>(blocking_model.get(), "2");
  auto blocking_bridge =
      std::make_unique<tab_strip_model::TabStripModelEventBridge>(
          *blocking_adapter);
  RecordingEventObserver blocking_observer;
  blocking_bridge->AddObserver(&blocking_observer);

  AppendTab(blocking_model.get(), /*foreground=*/true);
  AppendTab(blocking_model.get(), /*foreground=*/true);
  AppendTab(blocking_model.get(), /*foreground=*/false);
  CreateSplit(blocking_model.get(), /*other_index=*/2);
  blocking_observer.Clear();

  // Blocked by unload listener: no OnTabWillBeRemoved, no buffered events.
  blocking_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(blocking_observer.on_event_call_count(), 0u);
  EXPECT_EQ(blocking_observer.on_events_call_count(), 0u);

  // Subsequent regular move emits immediately via OnEvent.
  blocking_model->MoveWebContentsAt(/*index=*/0, /*to_position=*/2,
                                    /*select_after_move=*/false);
  EXPECT_EQ(blocking_observer.on_events_call_count(), 0u);
  EXPECT_EQ(blocking_observer.on_event_call_count(), 1u);

  // Clean up remaining tabs with close blocking disabled.
  blocking_delegate.set_block_close(false);
  blocking_observer.Clear();
  RemovedTabHelperCleaner cleaner(tab_helpers_);
  blocking_model->AddObserver(&cleaner);
  blocking_model->CloseAllTabs();
  blocking_model->RemoveObserver(&cleaner);
  EXPECT_EQ(blocking_observer.on_events_call_count(), 1u);
  EXPECT_EQ(blocking_model->count(), 0);
  blocking_bridge->RemoveObserver(&blocking_observer);
}

TEST_F(TabStripModelEventBridgeTest,
       DestroyingBridgeMidSplitRemovalDoesNotEmitBufferedEvents) {
  AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  CreateSplit(/*other_index=*/2);
  observer_.Clear();

  // Enter buffered mode, queue an event into `pending_events_`, and destroy
  // the bridge before kRemoved arrives.
  bridge_->OnTabWillBeRemoved(model_->GetTabAtIndex(1)->GetHandle());
  bridge_->OnTabBlockedStateChanged(model_->GetTabAtIndex(0)->GetHandle());
  bridge_.reset();

  EXPECT_EQ(observer_.on_event_call_count(), 0u);
  EXPECT_EQ(observer_.on_events_call_count(), 0u);

  // Re-create bridge so TearDown()'s RemoveObserver() succeeds cleanly.
  bridge_ =
      std::make_unique<tab_strip_model::TabStripModelEventBridge>(*adapter_);
  bridge_->AddObserver(&observer_);
}

TEST_F(TabStripModelEventBridgeTest,
       CanceledCloseAllResetsTabStripClosingState) {
  AppendTab(/*foreground=*/true);
  AppendTab(/*foreground=*/false);
  observer_.Clear();

  bridge_->WillCloseAllTabs(model_.get());
  EXPECT_TRUE(IsTabStripClosing());

  bridge_->CloseAllTabsStopped(model_.get(),
                               TabStripModelObserver::kCloseAllCanceled);
  EXPECT_FALSE(IsTabStripClosing());
  ASSERT_EQ(observer_.tab_strip_changes().size(), 2u);
  EXPECT_TRUE(observer_.tab_strip_changes()[0]->is_closing);
  EXPECT_FALSE(observer_.tab_strip_changes()[1]->is_closing);

  observer_.Clear();
  CloseTabAt(1);
  EXPECT_TRUE(observer_.tab_strip_changes().empty());
}

namespace {

const Tab* FindTabInContainer(const mojom::Container& container,
                              tabs::TabHandle handle) {
  if (container.data && container.data->is_tab() &&
      container.data->get_tab().id == NodeId::FromTabHandle(handle)) {
    return &container.data->get_tab();
  }
  for (const auto& child : container.children) {
    if (const Tab* found = FindTabInContainer(*child, handle)) {
      return found;
    }
  }
  return nullptr;
}

class ConfigurableWebAppDelegate : public TestTabStripModelDelegate {
 public:
  void set_is_for_web_app(bool is_for_web_app) {
    is_for_web_app_ = is_for_web_app;
  }
  void set_is_tab_closable(bool is_tab_closable) {
    is_tab_closable_ = is_tab_closable;
  }

  bool IsForWebApp() override { return is_for_web_app_; }
  bool IsTabClosable(const tabs::TabInterface* tab) const override {
    return is_tab_closable_;
  }

 private:
  bool is_for_web_app_ = false;
  bool is_tab_closable_ = true;
};

class FakeActiveTaskContextProvider
    : public contextual_tasks::ActiveTaskContextProvider {
 public:
  ~FakeActiveTaskContextProvider() override {
    for (auto& observer : observers_) {
      observer.OnActiveTaskContextProviderDestroyed();
    }
  }

  void AddObserver(Observer* observer) override {
    observers_.AddObserver(observer);
  }
  void RemoveObserver(Observer* observer) override {
    observers_.RemoveObserver(observer);
  }
  void SetContextualTasksPanelController(
      contextual_tasks::ContextualTasksPanelController*) override {}
  void AddLocalTabUnderline(tabs::TabHandle, content::WebContents*) override {}
  void RemoveLocalTabUnderline(tabs::TabHandle,
                               content::WebContents*) override {}
  void ClearAllLocalTabUnderlines() override {}
  void RefreshContext() override {}

  void NotifyContextTabsChanged(const std::set<tabs::TabHandle>& tabs) {
    for (auto& observer : observers_) {
      observer.OnContextTabsChanged(tabs);
    }
  }

 private:
  base::ObserverList<Observer> observers_;
};

}  // namespace

TEST_F(TabStripModelEventBridgeTest, SplitTabTopologyTracksSingleActiveTab) {
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle s1 = AppendTab(/*foreground=*/false);
  model_->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                        split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ(model_->active_index(), 1);

  mojom::ContainerPtr tree =
      adapter_->GetTabStripTopology(model_->Root()->GetHandle());
  ASSERT_TRUE(tree);

  const Tab* tab0 = FindTabInContainer(*tree, t0);
  const Tab* split0 = FindTabInContainer(*tree, s0);
  const Tab* split1 = FindTabInContainer(*tree, s1);
  ASSERT_NE(tab0, nullptr);
  ASSERT_NE(split0, nullptr);
  ASSERT_NE(split1, nullptr);

  EXPECT_FALSE(tab0->is_active);
  EXPECT_TRUE(split0->is_active);
  EXPECT_FALSE(split1->is_active);
}

TEST_F(TabStripModelEventBridgeTest,
       ExtendedTabFieldsPinnedHomeCrashAttentionThrobberAndDsf) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(testing::Return(BrowserWindowInterface::Type::TYPE_APP));

  ConfigurableWebAppDelegate web_app_delegate;
  web_app_delegate.set_is_for_web_app(true);
  web_app_delegate.SetBrowserWindowInterface(&bwi);

  auto web_app_model =
      std::make_unique<TabStripModel>(&web_app_delegate, &profile_);
  ON_CALL(bwi, GetTabStripModel())
      .WillByDefault(testing::Return(web_app_model.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(web_app_model.get()));
  base::ScopedClosureRunner cleanup(base::BindOnce(
      &TabStripModelEventBridgeTest::CloseAllTabsForModel,
      base::Unretained(this), base::Unretained(web_app_model.get())));

  TabStripModelAdapterImpl web_app_adapter(web_app_model.get(), "99", &bwi);
  // Empty TabStripModel must resolve ColorProvider without CHECK failure.
  EXPECT_NO_FATAL_FAILURE((void)web_app_adapter.GetColorProvider());

  const tabs::TabHandle home_handle =
      AppendTab(web_app_model.get(), /*foreground=*/true);
  const tabs::TabHandle second_handle =
      AppendTab(web_app_model.get(), /*foreground=*/false);
  web_app_model->SetTabPinned(0, true);

  tabs::TabInterface* home_tab = home_handle.Get();
  tabs::TabInterface* second_tab = second_handle.Get();
  ASSERT_NE(home_tab, nullptr);
  ASSERT_NE(second_tab, nullptr);

  content::WebContentsTester::For(home_tab->GetContents())
      ->SetTitle(u"Home App");
  content::WebContentsTester::For(second_tab->GetContents())
      ->SetTitle(u"Second Tab");
  TabUIHelper::From(second_tab)->SetNeedsAttention(true);
  TabUIHelper::From(second_tab)->SetCreatedBySessionRestore(true);
  content::WebContentsTester::For(second_tab->GetContents())
      ->SetIsCrashed(base::TERMINATION_STATUS_PROCESS_CRASHED, 1);

  const ui::ColorProvider& provider = web_app_adapter.GetColorProvider();
  Tab home_mojo = converters::BuildMojoTab(
      home_tab, provider, web_app_adapter.GetTabStates(home_handle),
      /*device_scale_factor=*/2.0f);
  EXPECT_FALSE(home_mojo.is_detachable);
  EXPECT_FALSE(home_mojo.can_close);
  EXPECT_FALSE(home_mojo.is_crashed);
  EXPECT_FALSE(home_mojo.crashed_favicon.has_value());
  EXPECT_EQ(home_mojo.favicon_kind, FaviconKind::kDefault);
  EXPECT_FALSE(home_mojo.accessible_name.empty());
  EXPECT_EQ(home_mojo.accessible_name,
            tabs::GetAccessibleTabLabel(home_tab, /*is_for_tab=*/true));
  // 2x DSF rasterization of the 16 DIP default favicon produces 32px output.
  ASSERT_FALSE(home_mojo.favicon.isNull());
  EXPECT_EQ(home_mojo.favicon.bitmap()->width(), 32);

  Tab second_mojo = converters::BuildMojoTab(
      second_tab, provider, web_app_adapter.GetTabStates(second_handle),
      /*device_scale_factor=*/1.0f);
  EXPECT_TRUE(second_mojo.is_detachable);
  EXPECT_TRUE(second_mojo.can_close);
  EXPECT_TRUE(second_mojo.needs_attention);
  EXPECT_TRUE(second_mojo.should_hide_throbber);
  EXPECT_TRUE(second_mojo.is_crashed);
  EXPECT_TRUE(second_mojo.crashed_favicon.has_value());
  EXPECT_EQ(second_mojo.accessible_name,
            tabs::GetAccessibleTabLabel(second_tab, /*is_for_tab=*/true));
}

TEST_F(TabStripModelEventBridgeTest,
       DiscardWebContentsReplacementEmitsDiscardStatusAndMemorySavings) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(
          testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(testing::Return(model_.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(model_.get()));
  delegate_.SetBrowserWindowInterface(&bwi);
  base::ScopedClosureRunner clear_bwi(
      base::BindOnce(&TestTabStripModelDelegate::SetBrowserWindowInterface,
                     base::Unretained(&delegate_), nullptr));

  AppendTab(/*foreground=*/true);
  const tabs::TabHandle target_handle = AppendTab(/*foreground=*/false);
  observer_.Clear();

  // Case 1: PROACTIVE discard replacement without a ContentFaviconDriver on
  // the replacement WebContents.
  auto proactive_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(proactive_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/"));
  content::WebContentsTester::For(proactive_contents.get())
      ->SetTitle(u"Discarded Tab");
  proactive_contents->SetWasDiscarded(true);
  constexpr base::ByteSize kSavings = base::MiB(128);
  performance_manager::user_tuning::UserPerformanceTuningManager::
      PreDiscardResourceUsage::CreateForWebContents(
          proactive_contents.get(), kSavings,
          ::mojom::LifecycleUnitDiscardReason::PROACTIVE);

  model_->DiscardWebContents(model_->GetWebContentsAt(1),
                             std::move(proactive_contents));

  const mojom::TabChange* proactive_change =
      observer_.FindTabChange(target_handle);
  ASSERT_NE(proactive_change, nullptr);
  EXPECT_TRUE(proactive_change->mask->should_show_discard_status);
  EXPECT_TRUE(proactive_change->mask->accessible_name);
  EXPECT_TRUE(proactive_change->data.should_show_discard_status);
  EXPECT_EQ(
      proactive_change->data.accessible_name,
      tabs::GetAccessibleTabLabel(target_handle.Get(), /*is_for_tab=*/true));

  // Case 2: URGENT discard sets should_show_discard_status = false (only
  // PROACTIVE | SUGGESTED show ring).
  observer_.Clear();
  auto urgent_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(urgent_contents.get())
      ->SetLastCommittedURL(GURL("https://example.com/urgent"));
  urgent_contents->SetWasDiscarded(true);
  performance_manager::user_tuning::UserPerformanceTuningManager::
      PreDiscardResourceUsage::CreateForWebContents(
          urgent_contents.get(), base::MiB(64),
          ::mojom::LifecycleUnitDiscardReason::URGENT);

  model_->DiscardWebContents(model_->GetWebContentsAt(1),
                             std::move(urgent_contents));

  const mojom::TabChange* urgent_change =
      observer_.FindTabChange(target_handle);
  ASSERT_NE(urgent_change, nullptr);
  EXPECT_FALSE(urgent_change->data.should_show_discard_status);
}

TEST_F(TabStripModelEventBridgeTest, NullTabHandlesReturnNullptr) {
  EXPECT_FALSE(
      events::ToEvent(*adapter_, tabs::TabHandle::Null(), TabChangeType::kAll));
  EXPECT_FALSE(events::ToTabReplacedEvent(*adapter_, tabs::TabHandle::Null()));
  EXPECT_FALSE(
      events::ToBlockedStateChangedEvent(*adapter_, tabs::TabHandle::Null()));
  EXPECT_FALSE(
      events::ToCanCloseChangedEvent(*adapter_, tabs::TabHandle::Null()));
}

TEST_F(TabStripModelEventBridgeTest,
       DiscardWebContentsWithTabDataObserverEmitsSingleTabChange) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(
          testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(testing::Return(model_.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(model_.get()));
  delegate_.SetBrowserWindowInterface(&bwi);
  base::ScopedClosureRunner clear_bwi(
      base::BindOnce(&TestTabStripModelDelegate::SetBrowserWindowInterface,
                     base::Unretained(&delegate_), nullptr));

  AppendTab(/*foreground=*/true);
  const tabs::TabHandle target_handle = AppendTab(/*foreground=*/false);
  tabs::TabInterface* tab = target_handle.Get();
  observer_.Clear();

  auto replacement =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(replacement.get())
      ->SetLastCommittedURL(GURL("https://example.com/"));
  replacement->SetWasDiscarded(true);
  performance_manager::user_tuning::UserPerformanceTuningManager::
      PreDiscardResourceUsage::CreateForWebContents(
          replacement.get(), base::MiB(128),
          ::mojom::LifecycleUnitDiscardReason::PROACTIVE);

  model_->DiscardWebContents(model_->GetWebContentsAt(1),
                             std::move(replacement));
  model_->GetWebContentsAt(1)->NotifyWasDiscarded();

  ASSERT_EQ(observer_.tab_changes().size(), 1u);
  const mojom::TabChange* discard_change =
      observer_.FindTabChange(target_handle);
  ASSERT_NE(discard_change, nullptr);
  EXPECT_TRUE(discard_change->mask->should_show_discard_status);
  EXPECT_TRUE(discard_change->mask->network_state);
  EXPECT_TRUE(discard_change->data.should_show_discard_status);

  // Subsequent TabDataObserver kAll updates must not be suppressed.
  observer_.Clear();
  TabUIHelper::From(tab)->SetNeedsAttention(true);
  const mojom::TabChange* attention_change =
      observer_.FindTabChange(target_handle);
  ASSERT_NE(attention_change, nullptr);
  EXPECT_TRUE(attention_change->data.needs_attention);
}

TEST_F(TabStripModelEventBridgeTest,
       TabDataObserverAlertResourceUsageEmitEvents) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(
          testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(testing::Return(model_.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(model_.get()));
  delegate_.SetBrowserWindowInterface(&bwi);
  base::ScopedClosureRunner clear_bwi(
      base::BindOnce(&TestTabStripModelDelegate::SetBrowserWindowInterface,
                     base::Unretained(&delegate_), nullptr));

  const tabs::TabHandle handle = AppendTab(/*foreground=*/true);
  tabs::TabInterface* tab = handle.Get();
  content::WebContentsTester::For(tab->GetContents())->SetTitle(u"Live Tab");
  TabResourceUsageTabHelper* resource_helper =
      TabResourceUsageTabHelper::From(tab);

  // 1. TabUIHelper change (needs_attention) propagates via TabDataObserver.
  observer_.Clear();
  TabUIHelper::From(tab)->SetNeedsAttention(true);
  const mojom::TabChange* attention_change = observer_.FindTabChange(handle);
  ASSERT_NE(attention_change, nullptr);
  EXPECT_TRUE(attention_change->data.needs_attention);
  EXPECT_TRUE(attention_change->mask->needs_attention);
  EXPECT_FALSE(attention_change->mask->network_state);

  // 1b. Network state changes set mask->network_state once under
  // TabDataObserver, without setting it again on subsequent unrelated updates.
  observer_.Clear();
  auto loading_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/loading"), tab->GetContents());
  loading_nav->Start();
  TabUIHelper::From(tab)->SetNeedsAttention(false);
  const mojom::TabChange* loading_change = observer_.FindTabChange(handle);
  ASSERT_NE(loading_change, nullptr);
  EXPECT_TRUE(loading_change->mask->network_state);
  EXPECT_EQ(loading_change->data.network_state,
            tabs::TabNetworkState::kWaiting);

  observer_.Clear();
  TabUIHelper::From(tab)->SetNeedsAttention(true);
  const mojom::TabChange* steady_loading_change =
      observer_.FindTabChange(handle);
  ASSERT_NE(steady_loading_change, nullptr);
  EXPECT_FALSE(steady_loading_change->mask->network_state);
  loading_nav->Commit();

  // 2. TabAlertController update emits alert_states + updated accessible_name
  // without duplicating when TabDataObserver also fires.
  observer_.Clear();
  tabs::TabAlertController::From(tab)->MediaPictureInPictureChanged(true);
  EXPECT_EQ(observer_.tab_changes().size(), 1u);
  const mojom::TabChange* alert_change = observer_.FindTabChange(handle);
  ASSERT_NE(alert_change, nullptr);
  EXPECT_TRUE(alert_change->mask->alert_states);
  EXPECT_TRUE(alert_change->mask->accessible_name);
  ASSERT_EQ(alert_change->data.alert_states.size(), 1u);
  EXPECT_EQ(alert_change->data.alert_states[0], tabs::TabAlert::kPipPlaying);
  EXPECT_EQ(alert_change->data.accessible_name,
            tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true));

  // 2b. Removing a lower-priority alert while VR stays top-priority must still
  // emit an alert_states update via AddActiveAlertsChangedCallback.
  tabs::TabAlertController::From(tab)->OnIsContentDisplayedInHeadsetChanged(
      true);
  observer_.Clear();
  tabs::TabAlertController::From(tab)->MediaPictureInPictureChanged(false);
  EXPECT_EQ(observer_.tab_changes().size(), 1u);
  const mojom::TabChange* lower_alert_change = observer_.FindTabChange(handle);
  ASSERT_NE(lower_alert_change, nullptr);
  EXPECT_TRUE(lower_alert_change->mask->alert_states);
  ASSERT_EQ(lower_alert_change->data.alert_states.size(), 1u);
  EXPECT_EQ(lower_alert_change->data.alert_states[0],
            tabs::TabAlert::kVrPresentingInHeadset);

  // 2c. OnTabChanged and OnTabBlockedStateChanged are deduplicated when
  // TabDataObserver is attached.
  observer_.Clear();
  bridge_->OnTabChanged(handle, TabChangeType::kAll);
  bridge_->OnTabBlockedStateChanged(handle);
  EXPECT_EQ(observer_.tab_changes().size(), 0u);

  // 2d. Stale TabHandles return nullptr instead of leaving mask null.
  EXPECT_FALSE(
      events::ToAlertStateChangedEvent(*adapter_, tabs::TabHandle::Null()));

  // 3. Resource usage update emits kResourceUsageOnly (accessible_name only)
  // when the accessible label changes, and suppresses no-op updates when the
  // formatted label is unchanged.
  observer_.Clear();
  resource_helper->SetMemoryUsage(TabResourceUsage::kHighMemoryUsageThreshold +
                                  base::MiB(32));
  const mojom::TabChange* memory_change = observer_.FindTabChange(handle);
  ASSERT_NE(memory_change, nullptr);
  EXPECT_TRUE(memory_change->mask->accessible_name);
  EXPECT_FALSE(memory_change->mask->title);
  EXPECT_EQ(memory_change->data.accessible_name,
            tabs::GetAccessibleTabLabel(tab, /*is_for_tab=*/true));

  // A subsequent update with a tiny delta that produces the same formatted
  // accessible label must be suppressed rather than triggering redundant
  // favicon serialization.
  observer_.Clear();
  resource_helper->SetMemoryUsage(TabResourceUsage::kHighMemoryUsageThreshold +
                                  base::MiB(32) + base::KiB(1));
  EXPECT_TRUE(observer_.tab_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       BrowserEventBridgeRefreshesFaviconsOnWindowActivation) {
  ui::UnownedUserDataHost host;
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(host));
  ON_CALL(std::as_const(bwi), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(host));
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  BrowserWindowThemeObserver theme_observer(&bwi);

  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> inactive_callbacks;
  ON_CALL(bwi, RegisterDidBecomeActive(testing::_))
      .WillByDefault([&](BrowserWindowInterface::DidBecomeActiveCallback cb) {
        return active_callbacks.Add(std::move(cb));
      });
  ON_CALL(bwi, RegisterDidBecomeInactive(testing::_))
      .WillByDefault([&](BrowserWindowInterface::DidBecomeInactiveCallback cb) {
        return inactive_callbacks.Add(std::move(cb));
      });

  tab_strip_model::BrowserEventBridge browser_bridge(bwi, *bridge_);
  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  const tabs::TabHandle site_tab = AppendTab(/*foreground=*/false);
  content::WebContents* site_wc = site_tab.Get()->GetContents();
  content::WebContentsTester::For(site_wc)->NavigateAndCommit(
      GURL("https://example.com/"));
  content::NavigationEntry* entry =
      site_wc->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorBLUE);
  entry->GetFavicon().valid = true;
  entry->GetFavicon().url = GURL("https://example.com/favicon.ico");
  entry->GetFavicon().image = gfx::Image::CreateFrom1xBitmap(bitmap);

  observer_.Clear();
  active_callbacks.Notify(&bwi);
  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  ASSERT_NE(observer_.FindTabChange(t0), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t0)->mask->favicon);
  ASSERT_NE(observer_.FindTabChange(t1), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t1)->mask->favicon);
  EXPECT_EQ(observer_.FindTabChange(site_tab), nullptr);

  observer_.Clear();
  inactive_callbacks.Notify(&bwi);
  EXPECT_EQ(observer_.tab_changes().size(), 2u);
  ASSERT_NE(observer_.FindTabChange(t0), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t0)->mask->favicon);
  ASSERT_NE(observer_.FindTabChange(t1), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t1)->mask->favicon);
  EXPECT_EQ(observer_.FindTabChange(site_tab), nullptr);

  observer_.Clear();
  theme_observer.NotifyThemeChanged(BrowserThemeChangeType::kBrowserTheme);
  EXPECT_EQ(observer_.tab_changes().size(), 3u);
  ASSERT_NE(observer_.FindTabChange(t0), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t0)->mask->favicon);
  ASSERT_NE(observer_.FindTabChange(t1), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(t1)->mask->favicon);
  ASSERT_NE(observer_.FindTabChange(site_tab), nullptr);
  EXPECT_TRUE(observer_.FindTabChange(site_tab)->mask->favicon);
}

TEST_F(TabStripModelEventBridgeTest,
       GlicTabUnderlineControllerUpdatesUnderlineState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(contextual_tasks::kContextualTasks);

  ui::UnownedUserDataHost host;
  FakeActiveTaskContextProvider context_provider;
  ui::ScopedUnownedUserData<contextual_tasks::ActiveTaskContextProvider>
      provider_registration(host, context_provider);

  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(host));
  ON_CALL(std::as_const(bwi), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(host));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(testing::Return(model_.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(model_.get()));
  delegate_.SetBrowserWindowInterface(&bwi);
  base::ScopedClosureRunner clear_bwi(
      base::BindOnce(&TestTabStripModelDelegate::SetBrowserWindowInterface,
                     base::Unretained(&delegate_), nullptr));

  const tabs::TabHandle handle = AppendTab(/*foreground=*/true);
  EXPECT_FALSE(
      events::ToUnderlineStateChangedEvent(*adapter_, tabs::TabHandle::Null()));
  EXPECT_TRUE(converters::IsTabUnderlineEligible(handle.Get()));
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kHidden);

  glic::TabUnderlineController::UiDelegate* ui_delegate =
      bridge_->GetTabUnderlineUiDelegateForTesting(handle);
  ASSERT_NE(ui_delegate, nullptr);

  auto flush_tasks = []() {
    base::RunLoop loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, loop.QuitClosure());
    loop.Run();
  };

  // StopShowing(), StartRampingDown(), and ResetAnimationCycle() while hidden
  // are no-ops.
  observer_.Clear();
  ui_delegate->StopShowing();
  ui_delegate->StartRampingDown();
  ui_delegate->ResetAnimationCycle();
  flush_tasks();
  EXPECT_TRUE(observer_.tab_changes().empty());

  observer_.Clear();
  context_provider.NotifyContextTabsChanged({handle});
  const mojom::TabChange* show_change = observer_.FindTabChange(handle);
  ASSERT_NE(show_change, nullptr);
  EXPECT_TRUE(show_change->mask->glic_underline);
  EXPECT_EQ(show_change->data.glic_underline.phase,
            TabUnderlinePhase::kShowing);
  EXPECT_EQ(show_change->data.glic_underline.cycle_seq, 1u);

  // Discarding the tab replaces its WebContents while keeping the same
  // TabHandle; underline state and controller must remain intact.
  auto replacement =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  model_->DiscardWebContents(model_->GetWebContentsAt(0),
                             std::move(replacement));
  EXPECT_EQ(bridge_->GetTabUnderlineUiDelegateForTesting(handle), ui_delegate);
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kShowing);
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).cycle_seq, 1u);

  // While FlushPendingStop() is deferred, IsShowing() is already false, but
  // GetTabUnderlineState() stays kShowing until the event fires.
  observer_.Clear();
  context_provider.NotifyContextTabsChanged({});
  EXPECT_FALSE(ui_delegate->IsShowing());
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kShowing);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer_.FindTabChange(handle) != nullptr; }));
  const mojom::TabChange* hide_change = observer_.FindTabChange(handle);
  ASSERT_NE(hide_change, nullptr);
  EXPECT_TRUE(hide_change->mask->glic_underline);
  EXPECT_EQ(hide_change->data.glic_underline.phase, TabUnderlinePhase::kHidden);

  // Verify StartRampingDown() leaves `kShowing` immediately so IsShowing()
  // returns false, snapshots report kRampingDown, and subsequent user input /
  // ResetAnimationCycle() cannot resurrect the underline.
  observer_.Clear();
  ui_delegate->Show();
  ASSERT_TRUE(ui_delegate->IsShowing());
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kShowing);
  const uint32_t seq_after_show =
      bridge_->GetTabUnderlineState(handle).cycle_seq;

  observer_.Clear();
  ui_delegate->StartRampingDown();
  const mojom::TabChange* ramp_change = observer_.FindTabChange(handle);
  ASSERT_NE(ramp_change, nullptr);
  EXPECT_TRUE(ramp_change->mask->glic_underline);
  EXPECT_EQ(ramp_change->data.glic_underline.phase,
            TabUnderlinePhase::kRampingDown);
  EXPECT_EQ(ramp_change->data.glic_underline.cycle_seq, seq_after_show);
  EXPECT_FALSE(ui_delegate->IsShowing());
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kRampingDown);

  // A duplicate StartRampingDown() or ResetAnimationCycle() while ramping down
  // must be a no-op and must not resurrect the underline.
  observer_.Clear();
  ui_delegate->StartRampingDown();
  ui_delegate->ResetAnimationCycle();
  EXPECT_TRUE(observer_.tab_changes().empty());
  EXPECT_FALSE(ui_delegate->IsShowing());
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).phase,
            TabUnderlinePhase::kRampingDown);
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).cycle_seq, seq_after_show);

  // StopShowing() while ramping down transitions to kHidden.
  observer_.Clear();
  ui_delegate->StopShowing();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer_.FindTabChange(handle) != nullptr; }));
  EXPECT_EQ(observer_.FindTabChange(handle)->data.glic_underline.phase,
            TabUnderlinePhase::kHidden);

  // Re-showing starts a new cycle, and ResetAnimationCycle() while showing
  // advances cycle_seq without leaving kShowing.
  observer_.Clear();
  ui_delegate->Show();
  EXPECT_TRUE(ui_delegate->IsShowing());
  EXPECT_EQ(bridge_->GetTabUnderlineState(handle).cycle_seq,
            seq_after_show + 1);
  observer_.Clear();
  ui_delegate->ResetAnimationCycle();
  const mojom::TabChange* reset_change = observer_.FindTabChange(handle);
  ASSERT_NE(reset_change, nullptr);
  EXPECT_EQ(reset_change->data.glic_underline.phase,
            TabUnderlinePhase::kShowing);
  EXPECT_EQ(reset_change->data.glic_underline.cycle_seq, seq_after_show + 2);

  // StopShowing() immediately followed by Show() (as in
  // TabUnderlineController::ShowAndAnimateUnderline()) must coalesce into a
  // single showing event without emitting a transient hidden state.
  observer_.Clear();
  ui_delegate->StopShowing();
  ui_delegate->Show();
  // Drain the current task queue to verify no delayed stop event fires.
  flush_tasks();
  ASSERT_EQ(observer_.tab_changes().size(), 1u);
  EXPECT_EQ(observer_.tab_changes()[0]->data.glic_underline.phase,
            TabUnderlinePhase::kShowing);
  EXPECT_EQ(observer_.tab_changes()[0]->data.glic_underline.cycle_seq,
            seq_after_show + 3);

  // Close the tab while FlushPendingStop() is pending; no stray event fires.
  observer_.Clear();
  ui_delegate->StopShowing();
  CloseTabAt(0);
  flush_tasks();
  EXPECT_TRUE(observer_.tab_changes().empty());
}

TEST_F(TabStripModelEventBridgeTest,
       AccessibleNameUpdatesOnGroupRenameSplitLayoutAndMoves) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(
          testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(testing::Return(model_.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(model_.get()));
  delegate_.SetBrowserWindowInterface(&bwi);
  base::ScopedClosureRunner clear_bwi(
      base::BindOnce(&TestTabStripModelDelegate::SetBrowserWindowInterface,
                     base::Unretained(&delegate_), nullptr));

  const tabs::TabHandle t0 = AppendTab(/*foreground=*/true);
  const tabs::TabHandle t1 = AppendTab(/*foreground=*/false);
  content::WebContentsTester::For(t0.Get()->GetContents())->SetTitle(u"Alpha");
  content::WebContentsTester::For(t1.Get()->GetContents())->SetTitle(u"Beta");

  auto is_ax_change = [](const mojom::TabChange& change) {
    return change.mask && change.mask->accessible_name;
  };

  // 1. Adding t0 to a new group emits an accessible_name update.
  observer_.Clear();
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({0});
  const mojom::TabChange* grouped_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  ASSERT_NE(grouped_t0, nullptr);
  EXPECT_EQ(grouped_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));

  // 2. Renaming the group emits an accessible_name update for member tabs.
  observer_.Clear();
  model_->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Work", tab_groups::TabGroupColorId::kBlue));
  const mojom::TabChange* renamed_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  ASSERT_NE(renamed_t0, nullptr);
  EXPECT_EQ(renamed_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));
  EXPECT_NE(renamed_t0->data.accessible_name.find(u"Work"),
            std::u16string::npos);

  // Changing only the group color leaves accessible_name unchanged -> no
  // redundant TabChange emitted.
  observer_.Clear();
  model_->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Work", tab_groups::TabGroupColorId::kRed));
  EXPECT_TRUE(observer_.tab_changes().empty());

  // 3. Removing t0 from the group emits an accessible_name update.
  observer_.Clear();
  model_->RemoveFromGroup({0});
  const mojom::TabChange* ungrouped_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  ASSERT_NE(ungrouped_t0, nullptr);
  EXPECT_EQ(ungrouped_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));
  EXPECT_EQ(ungrouped_t0->data.accessible_name.find(u"Work"),
            std::u16string::npos);

  // 4. Adding t0 and t1 to a split emits accessible_name updates for both tabs.
  observer_.Clear();
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  const mojom::TabChange* split_add_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  const mojom::TabChange* split_add_t1 =
      observer_.FindTabChangeMatching(t1, is_ax_change);
  ASSERT_NE(split_add_t0, nullptr);
  ASSERT_NE(split_add_t1, nullptr);
  const std::u16string side_by_side_t0 =
      tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true);
  const std::u16string side_by_side_t1 =
      tabs::GetAccessibleTabLabel(t1.Get(), /*is_for_tab=*/true);
  EXPECT_EQ(split_add_t0->data.accessible_name, side_by_side_t0);
  EXPECT_EQ(split_add_t1->data.accessible_name, side_by_side_t1);

  // 5. Reversing tabs within the split updates BOTH tabs' accessible_name.
  observer_.Clear();
  model_->ReverseTabsInSplit(split_id);
  const mojom::TabChange* reversed_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  const mojom::TabChange* reversed_t1 =
      observer_.FindTabChangeMatching(t1, is_ax_change);
  ASSERT_NE(reversed_t0, nullptr);
  ASSERT_NE(reversed_t1, nullptr);
  EXPECT_EQ(reversed_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));
  EXPECT_EQ(reversed_t1->data.accessible_name,
            tabs::GetAccessibleTabLabel(t1.Get(), /*is_for_tab=*/true));
  EXPECT_NE(reversed_t0->data.accessible_name, side_by_side_t0);
  EXPECT_NE(reversed_t1->data.accessible_name, side_by_side_t1);

  // 6. Updating only split ratio does NOT change accessible_name -> no
  // redundant TabChange emitted.
  observer_.Clear();
  model_->UpdateSplitRatio(split_id, 0.35);
  EXPECT_TRUE(observer_.tab_changes().empty());

  // 7. Toggling split layout kSideBySide -> kStacked emits accessible_name
  // updates for both tabs.
  observer_.Clear();
  model_->UpdateSplitLayout(split_id, split_tabs::SplitTabLayout::kStacked);
  const mojom::TabChange* stacked_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  const mojom::TabChange* stacked_t1 =
      observer_.FindTabChangeMatching(t1, is_ax_change);
  ASSERT_NE(stacked_t0, nullptr);
  ASSERT_NE(stacked_t1, nullptr);
  EXPECT_EQ(stacked_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));
  EXPECT_EQ(stacked_t1->data.accessible_name,
            tabs::GetAccessibleTabLabel(t1.Get(), /*is_for_tab=*/true));

  // 8. Unsplitting emits accessible_name updates clearing split formatting.
  observer_.Clear();
  model_->RemoveSplit(split_id);
  const mojom::TabChange* unsplit_t0 =
      observer_.FindTabChangeMatching(t0, is_ax_change);
  const mojom::TabChange* unsplit_t1 =
      observer_.FindTabChangeMatching(t1, is_ax_change);
  ASSERT_NE(unsplit_t0, nullptr);
  ASSERT_NE(unsplit_t1, nullptr);
  EXPECT_EQ(unsplit_t0->data.accessible_name,
            tabs::GetAccessibleTabLabel(t0.Get(), /*is_for_tab=*/true));
  EXPECT_EQ(unsplit_t1->data.accessible_name,
            tabs::GetAccessibleTabLabel(t1.Get(), /*is_for_tab=*/true));
}

TEST_F(TabStripModelEventBridgeTest,
       PinnedHomeTabEmitsCanCloseOnTabCountOneTwoTransition) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  ON_CALL(bwi, GetProfile()).WillByDefault(testing::Return(&profile_));
  ON_CALL(std::as_const(bwi), GetProfile())
      .WillByDefault(testing::Return(&profile_));
  ON_CALL(bwi, GetType())
      .WillByDefault(testing::Return(BrowserWindowInterface::Type::TYPE_APP));

  ConfigurableWebAppDelegate web_app_delegate;
  web_app_delegate.set_is_for_web_app(true);
  web_app_delegate.SetBrowserWindowInterface(&bwi);

  auto web_app_model =
      std::make_unique<TabStripModel>(&web_app_delegate, &profile_);
  ON_CALL(bwi, GetTabStripModel())
      .WillByDefault(testing::Return(web_app_model.get()));
  ON_CALL(std::as_const(bwi), GetTabStripModel())
      .WillByDefault(testing::Return(web_app_model.get()));

  TabStripModelAdapterImpl web_app_adapter(web_app_model.get(), "77", &bwi);
  auto web_app_bridge =
      std::make_unique<tab_strip_model::TabStripModelEventBridge>(
          web_app_adapter);
  RecordingEventObserver web_app_observer;
  web_app_bridge->AddObserver(&web_app_observer);
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](RecordingEventObserver* obs,
         std::unique_ptr<tab_strip_model::TabStripModelEventBridge>* br,
         TabStripModelEventBridgeTest* fixture, TabStripModel* m) {
        (*br)->RemoveObserver(obs);
        br->reset();
        fixture->CloseAllTabsForModel(m);
      },
      &web_app_observer, &web_app_bridge, this, web_app_model.get()));

  const tabs::TabHandle home =
      AppendTab(web_app_model.get(), /*foreground=*/true);
  web_app_model->SetTabPinned(0, true);
  EXPECT_TRUE(web_app_adapter.GetTabStates(home).can_close);

  auto is_can_close_change = [](const mojom::TabChange& change) {
    return change.mask && change.mask->can_close;
  };

  // Opening a 2nd tab (count 1 -> 2) flips home tab can_close -> false.
  web_app_observer.Clear();
  AppendTab(web_app_model.get(), /*foreground=*/true);
  const mojom::TabChange* non_closable =
      web_app_observer.FindTabChangeMatching(home, is_can_close_change);
  ASSERT_NE(non_closable, nullptr);
  EXPECT_FALSE(non_closable->data.can_close);

  // Opening a 3rd tab (count 2 -> 3) does NOT change home tab can_close.
  web_app_observer.Clear();
  AppendTab(web_app_model.get(), /*foreground=*/false);
  EXPECT_EQ(web_app_observer.FindTabChangeMatching(home, is_can_close_change),
            nullptr);

  // Closing the 3rd tab (count 3 -> 2) does NOT change home tab can_close.
  web_app_observer.Clear();
  tab_helpers_.erase(web_app_model->GetTabAtIndex(2)->GetHandle());
  web_app_model->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(web_app_observer.FindTabChangeMatching(home, is_can_close_change),
            nullptr);

  // Closing the 2nd tab (count 2 -> 1) flips home tab can_close -> true.
  web_app_observer.Clear();
  tab_helpers_.erase(web_app_model->GetTabAtIndex(1)->GetHandle());
  web_app_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  const mojom::TabChange* closable_again =
      web_app_observer.FindTabChangeMatching(home, is_can_close_change);
  ASSERT_NE(closable_again, nullptr);
  EXPECT_TRUE(closable_again->data.can_close);

  // After a canceled/blocked close-all (which leaves
  // TabStripModel::closing_all() permanently true), closing down to the pinned
  // home tab must still emit can_close -> true.
  AppendTab(web_app_model.get(), /*foreground=*/true);
  web_app_delegate.set_is_tab_closable(false);
  web_app_model->CloseAllTabs();
  web_app_delegate.set_is_tab_closable(true);
  web_app_bridge->WillCloseAllTabs(web_app_model.get());
  web_app_bridge->CloseAllTabsStopped(web_app_model.get(),
                                      TabStripModelObserver::kCloseAllCanceled);
  EXPECT_TRUE(web_app_model->closing_all());
  EXPECT_FALSE(web_app_adapter.IsClosingAll());

  web_app_observer.Clear();
  tab_helpers_.erase(web_app_model->GetTabAtIndex(1)->GetHandle());
  web_app_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  const mojom::TabChange* closable_after_cancel =
      web_app_observer.FindTabChangeMatching(home, is_can_close_change);
  ASSERT_NE(closable_after_cancel, nullptr);
  EXPECT_TRUE(closable_after_cancel->data.can_close);

  // If close-all removes tab 1 while IsClosingAll() is true and is then
  // canceled leaving the pinned home tab alone, CloseAllTabsStopped() must
  // emit can_close -> true alongside is_closing -> false.
  AppendTab(web_app_model.get(), /*foreground=*/true);
  web_app_observer.Clear();
  web_app_bridge->WillCloseAllTabs(web_app_model.get());
  tab_helpers_.erase(web_app_model->GetTabAtIndex(1)->GetHandle());
  web_app_model->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(web_app_observer.FindTabChangeMatching(home, is_can_close_change),
            nullptr);

  web_app_bridge->CloseAllTabsStopped(web_app_model.get(),
                                      TabStripModelObserver::kCloseAllCanceled);
  const mojom::TabChange* closable_on_cancel =
      web_app_observer.FindTabChangeMatching(home, is_can_close_change);
  ASSERT_NE(closable_on_cancel, nullptr);
  EXPECT_TRUE(closable_on_cancel->data.can_close);
}

}  // namespace
}  // namespace tabs_api
