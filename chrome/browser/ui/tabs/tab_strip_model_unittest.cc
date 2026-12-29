// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_model.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_close_types_data.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"
#include "chrome/browser/ui/tabs/tab_strip_model_test_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/tabs/tab_utils.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process_death_test_mixin.h"
#include "chrome/test/base/testing_profile.h"
#include "components/commerce/core/commerce_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/split_tabs/split_update_type.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/mock_base_window.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/auto_reset.h"
#include "chrome/browser/lifetime/browser_shutdown.h"  // nogncheck
#endif                                                 // BUILDFLAG(IS_CHROMEOS)

using content::WebContents;

namespace {

struct ObservedSelectionChange {
  ObservedSelectionChange() = default;
  ObservedSelectionChange(const ObservedSelectionChange& other) = default;
  ~ObservedSelectionChange() = default;

  ObservedSelectionChange& operator=(const ObservedSelectionChange& other) =
      default;

  explicit ObservedSelectionChange(
      const TabStripSelectionChange& selection_change) {
    old_tab = selection_change.old_state.active_tab_handle();
    new_tab = selection_change.new_state.active_tab_handle();
    old_state = selection_change.old_state;
    new_state = selection_change.new_state;
  }

  tabs::TabHandle old_tab = tabs::TabHandle::Null();
  tabs::TabHandle new_tab = tabs::TabHandle::Null();
  tabs::TabStripModelSelectionState old_state;
  tabs::TabStripModelSelectionState new_state;
};

class MockTabStripModelObserver : public TabStripModelObserver {
 public:
  MockTabStripModelObserver() = default;
  MockTabStripModelObserver(const MockTabStripModelObserver&) = delete;
  MockTabStripModelObserver& operator=(const MockTabStripModelObserver&) =
      delete;
  ~MockTabStripModelObserver() override = default;

  enum TabStripModelObserverAction {
    INSERT,
    CLOSE,
    DETACH,
    ACTIVATE,
    DEACTIVATE,
    SELECT,
    MOVE,
    CHANGE,
    PINNED,
    BLOCKED,
    AUDIO,
    REPLACED,
    CLOSE_ALL,
    CLOSE_ALL_CANCELED,
    CLOSE_ALL_COMPLETED,
    GROUP_CHANGED,
  };

  struct State {
    State(WebContents* dst_contents,
          std::optional<size_t> dst_index,
          TabStripModelObserverAction action)
        : dst_contents(reinterpret_cast<uintptr_t>(dst_contents)),
          dst_index(dst_index),
          action(action) {}

    // Stored as addresses since WebContents may be destroyed before assertions.
    uintptr_t src_contents = 0;
    uintptr_t dst_contents;
    std::optional<size_t> src_index;
    std::optional<size_t> dst_index;
    int change_reason = CHANGE_REASON_NONE;
    bool foreground = false;
    TabStripModelObserverAction action;

    std::string ToString() const {
      std::ostringstream oss;
      const auto optional_to_string = [](const auto& opt) {
        return opt.has_value() ? base::NumberToString(opt.value())
                               : std::string("<none>");
      };
      oss << "State change: " << StringifyActionName(action)
          << "\n  Source index: " << optional_to_string(src_index)
          << "\n  Destination index: " << optional_to_string(dst_index)
          << "\n  Source contents: " << src_contents
          << "\n  Destination contents: " << dst_contents
          << "\n  Change reason: " << change_reason
          << "\n  Foreground: " << (foreground ? "yes" : "no");
      return oss.str();
    }

    bool operator==(const State& state) const {
      return src_contents == state.src_contents &&
             dst_contents == state.dst_contents &&
             src_index == state.src_index && dst_index == state.dst_index &&
             change_reason == state.change_reason &&
             foreground == state.foreground && action == state.action;
    }
  };

  int GetStateCount() const { return static_cast<int>(states_.size()); }

  // Returns (by way of parameters) the number of state's with CLOSE_ALL,
  // CLOSE_ALL_CANCELED and CLOSE_ALL_COMPLETED.
  void GetCloseCounts(int* close_all_count,
                      int* close_all_canceled_count,
                      int* close_all_completed_count) {
    *close_all_count = *close_all_canceled_count = *close_all_completed_count =
        0;
    for (int i = 0; i < GetStateCount(); ++i) {
      switch (GetStateAt(i).action) {
        case CLOSE_ALL:
          (*close_all_count)++;
          break;
        case CLOSE_ALL_CANCELED:
          (*close_all_canceled_count)++;
          break;
        case CLOSE_ALL_COMPLETED:
          (*close_all_completed_count)++;
          break;
        default:
          break;
      }
    }
  }

  const State& GetStateAt(int index) const {
    DCHECK(index >= 0 && index < GetStateCount());
    return states_[index];
  }

  void ExpectStateEquals(int index, const State& state) {
    EXPECT_TRUE(GetStateAt(index) == state)
        << "Got " << GetStateAt(index).ToString() << "\nExpected "
        << state.ToString();
  }

  void PushInsertState(WebContents* contents, int index, bool foreground) {
    State s(contents, index, INSERT);
    s.foreground = foreground;
    states_.push_back(s);
  }

  void PushActivateState(WebContents* old_contents,
                         WebContents* new_contents,
                         std::optional<size_t> index,
                         int reason) {
    State s(new_contents, index, ACTIVATE);
    s.src_contents = reinterpret_cast<uintptr_t>(old_contents);
    s.change_reason = reason;
    states_.push_back(s);
  }

  void PushDeactivateState(WebContents* contents,
                           std::optional<size_t> old_active_index) {
    states_.emplace_back(contents, old_active_index, DEACTIVATE);
  }

  void PushSelectState(content::WebContents* new_contents,
                       std::optional<size_t> old_active_index,
                       std::optional<size_t> new_active_index) {
    State s(new_contents, new_active_index, SELECT);
    s.src_index = old_active_index;
    states_.push_back(s);
  }

  void PushMoveState(WebContents* contents, int from_index, int to_index) {
    const auto tab_index_to_selection_model_index =
        [](int tab_index) -> std::optional<size_t> {
      if (tab_index == TabStripModel::kNoTab) {
        return std::nullopt;
      }
      DCHECK_GE(tab_index, 0);
      return static_cast<size_t>(tab_index);
    };
    State s(contents, tab_index_to_selection_model_index(to_index), MOVE);
    s.src_index = tab_index_to_selection_model_index(from_index);
    states_.push_back(s);
  }

  void PushCloseState(WebContents* contents, int index) {
    states_.emplace_back(contents, index, CLOSE);
  }

  void PushDetachState(WebContents* contents, int index, bool was_active) {
    states_.emplace_back(contents, index, DETACH);
  }

  void PushReplaceState(WebContents* old_contents,
                        WebContents* new_contents,
                        int index) {
    State s(new_contents, index, REPLACED);
    s.src_contents = reinterpret_cast<uintptr_t>(old_contents);
    states_.push_back(s);
  }

  struct TabGroupUpdate {
    int contents_update_count = 0;
    int visuals_update_count = 0;
  };

  const std::map<tab_groups::TabGroupId, TabGroupUpdate>& group_updates()
      const {
    return group_updates_;
  }

  const TabGroupUpdate group_update(tab_groups::TabGroupId group) {
    return group_updates_[group];
  }

  // TabStripModelObserver overrides:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    latest_selection_change_ = ObservedSelectionChange(selection);
    WebContents* const old_contents =
        change.type() == TabStripModelChange::kReplaced
            ? change.GetReplace()->old_contents.get()
            : (selection.old_state.active_tab()
                   ? selection.old_state.active_tab()->GetContents()
                   : nullptr);
    WebContents* const new_contents =
        selection.new_state.active_tab()
            ? selection.new_state.active_tab()->GetContents()
            : nullptr;
    switch (change.type()) {
      case TabStripModelChange::kInserted: {
        for (const auto& contents : change.GetInsert()->contents) {
          EXPECT_EQ(contents.handle, contents.tab->GetHandle());
          PushInsertState(contents.contents, contents.index,
                          new_contents == contents.contents);
        }
        break;
      }
      case TabStripModelChange::kRemoved: {
        for (const auto& contents : change.GetRemove()->contents) {
          EXPECT_EQ(contents.handle, contents.tab->GetHandle());
          switch (contents.remove_reason) {
            case TabRemovedReason::kDeleted:
            case TabRemovedReason::kInsertedIntoSidePanel:
              PushCloseState(contents.contents, contents.index);
              break;
            case TabRemovedReason::kInsertedIntoOtherTabStrip:
              break;
          }
          PushDetachState(contents.contents, contents.index,
                          old_contents == contents.contents);
        }
        break;
      }
      case TabStripModelChange::kReplaced: {
        auto* replace = change.GetReplace();
        EXPECT_EQ(replace->handle, replace->tab->GetHandle());
        PushReplaceState(replace->old_contents, replace->new_contents,
                         replace->index);
        break;
      }
      case TabStripModelChange::kMoved: {
        auto* move = change.GetMove();
        EXPECT_EQ(move->handle, move->tab->GetHandle());
        PushMoveState(move->contents, move->from_index, move->to_index);
        break;
      }
      case TabStripModelChange::kSelectionOnly:
        break;
    }

    std::optional<size_t> old_active_index;
    const tabs::TabHandle old_active_handle =
        selection.old_state.active_tab_handle();
    if (old_active_handle != tabs::TabHandle::Null()) {
      int idx = tab_strip_model->GetIndexOfTab(old_active_handle);
      if (change.type() == TabStripModelChange::kRemoved) {
        if (idx == TabStripModel::kNoTab) {
          for (const auto& removed : change.GetRemove()->contents) {
            if (removed.tab->GetHandle() == old_active_handle) {
              old_active_index = static_cast<size_t>(removed.index);
              break;
            }
          }
        } else {
          std::vector<int> removed_indices;
          for (const auto& removed : change.GetRemove()->contents) {
            removed_indices.push_back(removed.index);
          }
          std::ranges::sort(removed_indices);
          for (int removed_idx : removed_indices) {
            if (removed_idx <= idx) {
              ++idx;
            }
          }
          old_active_index = static_cast<size_t>(idx);
        }
      } else if (idx != TabStripModel::kNoTab) {
        if (change.type() == TabStripModelChange::kMoved) {
          const auto* move = change.GetMove();
          if (idx == move->to_index) {
            idx = move->from_index;
          } else if (move->from_index < move->to_index &&
                     idx >= move->from_index && idx < move->to_index) {
            ++idx;
          } else if (move->to_index < move->from_index &&
                     idx > move->to_index && idx <= move->from_index) {
            --idx;
          }
        }
        old_active_index = static_cast<size_t>(idx);
      }
    }

    std::optional<size_t> new_active_index;
    const tabs::TabHandle new_active_handle =
        selection.new_state.active_tab_handle();
    if (new_active_handle != tabs::TabHandle::Null()) {
      const int idx = tab_strip_model->GetIndexOfTab(new_active_handle);
      if (idx != TabStripModel::kNoTab) {
        new_active_index = static_cast<size_t>(idx);
      }
    }

    if (selection.active_tab_changed()) {
      if (old_contents && selection.selection_changed()) {
        PushDeactivateState(old_contents, old_active_index);
      }

      PushActivateState(old_contents, new_contents, new_active_index,
                        selection.reason);
    }

    if (selection.selection_changed()) {
      PushSelectState(new_contents, old_active_index, new_active_index);
    }
  }

  void TabGroupedStateChanged(TabStripModel* tab_strip_model,
                              std::optional<tab_groups::TabGroupId> old_group,
                              std::optional<tab_groups::TabGroupId> new_group,
                              tabs::TabHandle tab) override {
    if (old_group.has_value()) {
      group_updates_[old_group.value()].contents_update_count++;
    }

    if (new_group.has_value()) {
      group_updates_[new_group.value()].contents_update_count++;
    }
  }

  void OnTabGroupChanged(const TabGroupChange& change) override {
    switch (change.type) {
      case TabGroupChange::kCreated: {
        group_updates_[change.group] = TabGroupUpdate();
        break;
      }
      case TabGroupChange::kEditorOpened: {
        break;
      }
      case TabGroupChange::kVisualsChanged: {
        group_updates_[change.group].visuals_update_count++;
        break;
      }
      case TabGroupChange::kMoved: {
        break;
      }
      case TabGroupChange::kClosed: {
        group_updates_.erase(change.group);
        break;
      }
    }
  }

  MOCK_METHOD(void,
              OnTabGroupFocusChanged,
              (std::optional<tab_groups::TabGroupId> new_focused_group_id,
               std::optional<tab_groups::TabGroupId> old_focused_group_id),
              (override));
  MOCK_METHOD(void,
              OnTabGroupAdded,
              (const tab_groups::TabGroupId& group_id),
              (override));

  ObservedSelectionChange GetLatestSelectionChange() {
    return latest_selection_change_;
  }

  void OnTabChanged(tabs::TabHandle tab, TabChangeType change_type) override {
    states_.emplace_back(tab.Get()->GetContents(), std::nullopt, CHANGE);
  }

  void OnTabPinnedStateChanged(tabs::TabHandle tab) override {
    states_.emplace_back(tab.Get()->GetContents(), std::nullopt, PINNED);
  }

  void OnTabBlockedStateChanged(tabs::TabHandle tab) override {
    states_.emplace_back(tab.Get()->GetContents(), std::nullopt, BLOCKED);
  }

  void OnTabAudioChanged(tabs::TabInterface* tab) override {
    states_.emplace_back(tab->GetContents(), std::nullopt, AUDIO);
  }

  void WillCloseAllTabs(TabStripModel* tab_strip_model) override {
    states_.emplace_back(nullptr, std::nullopt, CLOSE_ALL);
  }

  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override {
    if (reason == kCloseAllCanceled) {
      states_.emplace_back(nullptr, std::nullopt, CLOSE_ALL_CANCELED);
    } else if (reason == kCloseAllCompleted) {
      states_.emplace_back(nullptr, std::nullopt, CLOSE_ALL_COMPLETED);
    }
  }

  void ClearStates() {
    states_.clear();
    group_updates_.clear();
  }

 private:
  static std::string_view StringifyActionName(
      TabStripModelObserverAction action) {
    using enum TabStripModelObserverAction;
    constexpr auto kObserverActionNames =
        base::MakeFixedFlatMap<TabStripModelObserverAction, std::string_view>({
            {INSERT, "INSERT"},
            {CLOSE, "CLOSE"},
            {DETACH, "DETACH"},
            {ACTIVATE, "ACTIVATE"},
            {DEACTIVATE, "DEACTIVATE"},
            {SELECT, "SELECT"},
            {MOVE, "MOVE"},
            {CHANGE, "CHANGE"},
            {PINNED, "PINNED"},
            {BLOCKED, "BLOCKED"},
            {AUDIO, "AUDIO"},
            {REPLACED, "REPLACED"},
            {CLOSE_ALL, "CLOSE_ALL"},
            {CLOSE_ALL_CANCELED, "CLOSE_ALL_CANCELED"},
            {CLOSE_ALL_COMPLETED, "CLOSE_ALL_COMPLETED"},
            {GROUP_CHANGED, "GROUP_CHANGED"},
        });
    const auto iter = kObserverActionNames.find(action);
    if (iter != kObserverActionNames.end()) {
      return iter->second;
    }

    NOTREACHED() << "bogus `TabStripModelObserverAction`: " << action;
  }

  std::vector<State> states_;
  ObservedSelectionChange latest_selection_change_;
  std::map<tab_groups::TabGroupId, TabGroupUpdate> group_updates_;
};

class FallbackTabTestDelegate : public TestTabStripModelDelegate {
 public:
  struct AddTabCall {
    GURL url;
    int index;
    bool foreground;
    std::optional<tab_groups::TabGroupId> group;
    bool pinned;
    std::optional<tab_groups::TabGroupId> focused_group_at_call_time;
  };

  void AddTabAt(const GURL& url,
                int index,
                bool foreground,
                std::optional<tab_groups::TabGroupId> group,
                bool pinned) override {
    AddTabCall call;
    call.url = url;
    call.index = index;
    call.foreground = foreground;
    call.group = group;
    call.pinned = pinned;
    if (tabstrip_) {
      call.focused_group_at_call_time = tabstrip_->GetFocusedGroup();
      if (insert_tab_on_add_) {
        tabstrip_->AppendWebContents(
            content::WebContentsTester::CreateTestWebContents(profile_,
                                                              nullptr),
            foreground);
      }
      if (ungroup_on_add_) {
        std::vector<int> indices;
        for (int i = 0; i < tabstrip_->count(); ++i) {
          if (tabstrip_->GetTabGroupForTab(i).has_value()) {
            indices.push_back(i);
          }
        }
        tabstrip_->RemoveFromGroup(indices);
      }
    }
    calls_.push_back(std::move(call));
  }

  void set_tabstrip(TabStripModel* tabstrip, Profile* profile) {
    tabstrip_ = tabstrip;
    profile_ = profile;
  }

  void set_insert_tab_on_add(bool insert) { insert_tab_on_add_ = insert; }
  void set_ungroup_on_add(bool ungroup) { ungroup_on_add_ = ungroup; }

  const std::vector<AddTabCall>& calls() const { return calls_; }

 private:
  std::vector<AddTabCall> calls_;
  bool insert_tab_on_add_ = false;
  bool ungroup_on_add_ = false;
  raw_ptr<TabStripModel> tabstrip_ = nullptr;
  raw_ptr<Profile> profile_ = nullptr;
};

}  // namespace

class TabStripModelTest : public testing::Test {
 public:
  TabStripModelTest() : profile_(new TestingProfile) {}
  TabStripModelTest(const TabStripModelTest&) = delete;
  TabStripModelTest& operator=(const TabStripModelTest&) = delete;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures({features::kTabGroupsFocusing}, {});

    tabstrip_ = std::make_unique<TabStripModel>(delegate(), profile());
    tabstrip()->AddObserver(observer());
    ASSERT_TRUE(tabstrip()->empty());
  }

  TabStripModel* tabstrip() { return tabstrip_.get(); }

  TestingProfile* profile() { return profile_.get(); }

  TestTabStripModelDelegate* delegate() { return &delegate_; }

  MockTabStripModelObserver* observer() { return &observer_; }

  base::test::ScopedFeatureList* scoped_feature_list() {
    return &scoped_feature_list_;
  }

  std::unique_ptr<WebContents> CreateWebContents() {
    return content::WebContentsTester::CreateTestWebContents(profile(),
                                                             nullptr);
  }

  std::unique_ptr<WebContents> CreateWebContentsWithSharedRPH(
      WebContents* web_contents) {
    WebContents::CreateParams create_params(
        profile(), web_contents->GetPrimaryMainFrame()->GetSiteInstance());
    std::unique_ptr<WebContents> retval = WebContents::Create(create_params);
    EXPECT_EQ(retval->GetPrimaryMainFrame()->GetProcess(),
              web_contents->GetPrimaryMainFrame()->GetProcess());
    return retval;
  }

  std::unique_ptr<WebContents> CreateWebContentsWithID(int id) {
    std::unique_ptr<WebContents> contents = CreateWebContents();
    SetID(contents.get(), id);
    return contents;
  }

  void PrepareTabs(TabStripModel* model, int tab_count) {
    for (int i = 0; i < tab_count; ++i) {
      model->AppendWebContents(CreateWebContentsWithID(i), true);
    }
  }

  void PrepareTabstripForSelectionTest(TabStripModel* model,
                                       int tab_count,
                                       int pinned_count,
                                       const std::vector<int> selected_tabs) {
    ::PrepareTabstripForSelectionTest(
        base::BindOnce(&TabStripModelTest::PrepareTabs, base::Unretained(this),
                       model),
        model, tab_count, pinned_count, selected_tabs);
  }

  void ExpectSelectionIsExactly(TabStripModel* tabstrip,
                                std::vector<int> selected) {
    for (const int i : selected) {
      EXPECT_TRUE(
          tabstrip_->selection_model().GetListSelectionModel().IsSelected(i));
    }
    EXPECT_EQ(tabstrip_->selection_model().GetListSelectionModel().size(),
              selected.size());
  }

  bool HasTabSwitchStartTimeAtIndex(int index) {
    return !content::WebContentsTester::For(tabstrip()->GetWebContentsAt(index))
                ->GetTabSwitchStartTime()
                .is_null();
  }

  struct MockCallbackOwner {
    base::MockRepeatingCallback<void(tabs::TabInterface*)> callback;
  };

  base::CallbackListSubscription ExpectWillDeactivateCallbackCount(int index,
                                                                   int count) {
    callbacks_.push_back(std::make_unique<MockCallbackOwner>());
    EXPECT_CALL(callbacks_.back()->callback, Run).Times(count);
    return tabstrip()->GetTabAtIndex(index)->RegisterWillDeactivate(
        callbacks_.back()->callback.Get());
  }

  base::CallbackListSubscription ExpectWillBecomeHiddenCallbackCount(
      int index,
      int count) {
    callbacks_.push_back(std::make_unique<MockCallbackOwner>());
    EXPECT_CALL(callbacks_.back()->callback, Run).Times(count);
    return tabstrip()->GetTabAtIndex(index)->RegisterWillBecomeHidden(
        callbacks_.back()->callback.Get());
  }

  void VerifyAndClearCallbacks() {
    for (const auto& callback_owner : callbacks_) {
      testing::Mock::VerifyAndClearExpectations(&callback_owner->callback);
    }
  }

 private:
  std::vector<std::unique_ptr<MockCallbackOwner>> callbacks_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  const std::unique_ptr<TestingProfile> profile_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  TestTabStripModelDelegate delegate_;
  MockTabStripModelObserver observer_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TabStripModel> tabstrip_ = nullptr;
};

TEST_F(TabStripModelTest, TestBasicAPI) {
  using State = MockTabStripModelObserver::State;

  std::unique_ptr<WebContents> contents1 = CreateWebContentsWithID(1);
  WebContents* raw_contents1 = contents1.get();

  // Note! The ordering of these tests is important, each subsequent test
  // builds on the state established in the previous. This is important if you
  // ever insert tests rather than append.

  // Test AppendWebContents, ContainsIndex
  {
    EXPECT_FALSE(tabstrip()->ContainsIndex(0));
    tabstrip()->AppendWebContents(std::move(contents1), true);
    EXPECT_TRUE(tabstrip()->ContainsIndex(0));
    EXPECT_EQ(1, tabstrip()->count());
    EXPECT_EQ(3, observer()->GetStateCount());
    State s1(raw_contents1, 0, MockTabStripModelObserver::INSERT);
    s1.foreground = true;
    observer()->ExpectStateEquals(0, s1);
    State s2(raw_contents1, 0, MockTabStripModelObserver::ACTIVATE);
    observer()->ExpectStateEquals(1, s2);
    State s3(raw_contents1, 0, MockTabStripModelObserver::SELECT);
    s3.src_index = std::nullopt;
    observer()->ExpectStateEquals(2, s3);
    observer()->ClearStates();
  }
  EXPECT_EQ("1", GetTabStripStateString(tabstrip()));

  // Test InsertWebContentsAt, foreground tab.
  std::unique_ptr<WebContents> contents2 = CreateWebContentsWithID(2);
  content::WebContents* raw_contents2 = contents2.get();
  {
    tabstrip()->InsertWebContentsAt(1, std::move(contents2),
                                    AddTabTypes::ADD_ACTIVE);

    EXPECT_EQ(2, tabstrip()->count());
    EXPECT_EQ(4, observer()->GetStateCount());
    State s1(raw_contents2, 1, MockTabStripModelObserver::INSERT);
    s1.foreground = true;
    observer()->ExpectStateEquals(0, s1);
    State s2(raw_contents1, 0, MockTabStripModelObserver::DEACTIVATE);
    observer()->ExpectStateEquals(1, s2);
    State s3(raw_contents2, 1, MockTabStripModelObserver::ACTIVATE);
    s3.src_contents = reinterpret_cast<uintptr_t>(raw_contents1);
    observer()->ExpectStateEquals(2, s3);
    State s4(raw_contents2, 1, MockTabStripModelObserver::SELECT);
    s4.src_index = 0;
    observer()->ExpectStateEquals(3, s4);
    observer()->ClearStates();
  }
  EXPECT_EQ("1 2", GetTabStripStateString(tabstrip()));

  // Test InsertWebContentsAt, background tab.
  std::unique_ptr<WebContents> contents3 = CreateWebContentsWithID(3);
  WebContents* raw_contents3 = contents3.get();
  {
    tabstrip()->InsertWebContentsAt(2, std::move(contents3),
                                    AddTabTypes::ADD_NONE);

    EXPECT_EQ(3, tabstrip()->count());
    EXPECT_EQ(1, observer()->GetStateCount());
    State s1(raw_contents3, 2, MockTabStripModelObserver::INSERT);
    s1.foreground = false;
    observer()->ExpectStateEquals(0, s1);
    observer()->ClearStates();
  }
  EXPECT_EQ("1 2 3", GetTabStripStateString(tabstrip()));

  // Test ActivateTabAt
  {
    tabstrip()->ActivateTabAt(
        2, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    EXPECT_EQ(3, observer()->GetStateCount());
    State s1(raw_contents2, 1, MockTabStripModelObserver::DEACTIVATE);
    observer()->ExpectStateEquals(0, s1);
    State s2(raw_contents3, 2, MockTabStripModelObserver::ACTIVATE);
    s2.src_contents = reinterpret_cast<uintptr_t>(raw_contents2);
    s2.change_reason = TabStripModelObserver::CHANGE_REASON_USER_GESTURE;
    observer()->ExpectStateEquals(1, s2);
    State s3(raw_contents3, 2, MockTabStripModelObserver::SELECT);
    s3.src_index = 1;
    observer()->ExpectStateEquals(2, s3);
    observer()->ClearStates();
  }
  EXPECT_EQ("1 2 3", GetTabStripStateString(tabstrip()));

  // Test DetachAndDeleteWebContentsAt
  {
    // add a background tab to detach
    std::unique_ptr<WebContents> contents4 = CreateWebContentsWithID(4);
    WebContents* raw_contents4 = contents4.get();
    tabstrip()->InsertWebContentsAt(3, std::move(contents4),
                                    AddTabTypes::ADD_NONE);
    // detach and delete the tab
    tabstrip()->DetachAndDeleteWebContentsAt(3);

    EXPECT_EQ(3, observer()->GetStateCount());
    State s1(raw_contents4, 3, MockTabStripModelObserver::INSERT);
    observer()->ExpectStateEquals(0, s1);
    State s2(raw_contents4, 3, MockTabStripModelObserver::CLOSE);
    observer()->ExpectStateEquals(1, s2);
    State s3(raw_contents4, 3, MockTabStripModelObserver::DETACH);
    observer()->ExpectStateEquals(2, s3);
    observer()->ClearStates();
  }
  EXPECT_EQ("1 2 3", GetTabStripStateString(tabstrip()));

  // Test CloseWebContentsAt
  {
    int previous_tab_count = tabstrip()->count();
    tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
    EXPECT_EQ(previous_tab_count - 1, tabstrip()->count());

    EXPECT_EQ(5, observer()->GetStateCount());
    State s1(raw_contents3, 2, MockTabStripModelObserver::CLOSE);
    observer()->ExpectStateEquals(0, s1);
    State s2(raw_contents3, 2, MockTabStripModelObserver::DETACH);
    observer()->ExpectStateEquals(1, s2);
    State s3(raw_contents3, 2, MockTabStripModelObserver::DEACTIVATE);
    observer()->ExpectStateEquals(2, s3);
    State s4(raw_contents2, 1, MockTabStripModelObserver::ACTIVATE);
    s4.src_contents = reinterpret_cast<uintptr_t>(raw_contents3);
    s4.change_reason = TabStripModelObserver::CHANGE_REASON_NONE;
    observer()->ExpectStateEquals(3, s4);
    State s5(raw_contents2, 1, MockTabStripModelObserver::SELECT);
    s5.src_index = 2;
    observer()->ExpectStateEquals(4, s5);
    observer()->ClearStates();
  }
  EXPECT_EQ("1 2", GetTabStripStateString(tabstrip()));

  // Test MoveWebContentsAt, select_after_move == true
  {
    tabstrip()->MoveWebContentsAt(1, 0, true);

    EXPECT_EQ(1, observer()->GetStateCount());
    State s1(raw_contents2, 0, MockTabStripModelObserver::MOVE);
    s1.src_index = 1;
    observer()->ExpectStateEquals(0, s1);
    EXPECT_EQ(0, tabstrip()->active_index());
    observer()->ClearStates();
  }
  EXPECT_EQ("2 1", GetTabStripStateString(tabstrip()));

  // Test MoveWebContentsAt, select_after_move == false
  {
    tabstrip()->MoveWebContentsAt(1, 0, false);
    EXPECT_EQ(1, observer()->GetStateCount());
    State s1(raw_contents1, 0, MockTabStripModelObserver::MOVE);
    s1.src_index = 1;
    observer()->ExpectStateEquals(0, s1);
    EXPECT_EQ(1, tabstrip()->active_index());

    tabstrip()->MoveWebContentsAt(0, 1, false);
    observer()->ClearStates();
  }
  EXPECT_EQ("2 1", GetTabStripStateString(tabstrip()));

  // Test Getters
  {
    EXPECT_EQ(raw_contents2, tabstrip()->GetActiveWebContents());
    EXPECT_EQ(raw_contents2, tabstrip()->GetWebContentsAt(0));
    EXPECT_EQ(raw_contents1, tabstrip()->GetWebContentsAt(1));
    EXPECT_EQ(0, tabstrip()->GetIndexOfWebContents(raw_contents2));
    EXPECT_EQ(1, tabstrip()->GetIndexOfWebContents(raw_contents1));
  }

  // Test UpdateWebContentsState
  {
    tabstrip()->UpdateWebContentsState(raw_contents2, TabChangeType::kAll);
    EXPECT_EQ(1, observer()->GetStateCount());
    State s1(raw_contents2, std::nullopt, MockTabStripModelObserver::CHANGE);
    observer()->ExpectStateEquals(0, s1);
    observer()->ClearStates();
  }

  // Test NotifyTabAudioChanged
  {
    tabstrip()->NotifyTabAudioChanged(tabstrip()->GetTabAtIndex(0));
    EXPECT_EQ(1, observer()->GetStateCount());
    State s1(raw_contents2, std::nullopt, MockTabStripModelObserver::AUDIO);
    observer()->ExpectStateEquals(0, s1);
    observer()->ClearStates();
  }

  // Test SelectNextTab, SelectPreviousTab, SelectLastTab
  {
    // Make sure the second of the two tabs is selected first...
    tabstrip()->ActivateTabAt(
        1, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    tabstrip()->SelectPreviousTab();
    EXPECT_EQ(0, tabstrip()->active_index());
    tabstrip()->SelectLastTab();
    EXPECT_EQ(1, tabstrip()->active_index());
    tabstrip()->SelectNextTab();
    EXPECT_EQ(0, tabstrip()->active_index());
  }

  // Test CloseSelectedTabs
  {
    tabstrip()->CloseSelectedTabs();
    // `CloseSelectedTabs` calls CloseWebContentsAt, we already tested that, now
    // just verify that the count and selected index have changed
    // appropriately...
    EXPECT_EQ(1, tabstrip()->count());
    EXPECT_EQ(0, tabstrip()->active_index());
  }

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();

  int close_all_count = 0, close_all_canceled_count = 0,
      close_all_completed_count = 0;
  observer()->GetCloseCounts(&close_all_count, &close_all_canceled_count,
                             &close_all_completed_count);
  EXPECT_EQ(1, close_all_count);
  EXPECT_EQ(0, close_all_canceled_count);
  EXPECT_EQ(1, close_all_completed_count);

  // TabStripModel should now be empty.
  EXPECT_TRUE(tabstrip()->empty());

  // Opener methods are tested below...

  tabstrip()->RemoveObserver(observer());
}

TEST_F(TabStripModelTest, TestTabHandlesStaticTabstrip) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  const tabs::TabHandle handle1 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);
  const tabs::TabHandle handle2 = tabstrip()->GetTabAtIndex(1)->GetHandle();

  EXPECT_EQ(0, tabstrip()->GetIndexOfTab(handle1.Get()));
  EXPECT_EQ(handle1, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(1, tabstrip()->GetIndexOfTab(handle2.Get()));
  EXPECT_EQ(handle2, tabstrip()->GetTabAtIndex(1)->GetHandle());
}

TEST_F(TabStripModelTest, TestTabHandlesMovingTabInSameTabstrip) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  const tabs::TabHandle handle1 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);
  const tabs::TabHandle handle2 = tabstrip()->GetTabAtIndex(1)->GetHandle();

  tabstrip()->MoveWebContentsAt(0, 1, false);

  EXPECT_EQ(0, tabstrip()->GetIndexOfTab(handle2.Get()));
  EXPECT_EQ(handle2, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(1, tabstrip()->GetIndexOfTab(handle1.Get()));
  EXPECT_EQ(handle1, tabstrip()->GetTabAtIndex(1)->GetHandle());
}

TEST_F(TabStripModelTest, TestTabHandlesTabClosed) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  const tabs::TabHandle handle = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);

  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(TabStripModel::kNoTab, tabstrip()->GetIndexOfTab(handle.Get()));
  EXPECT_EQ(nullptr, handle.Get());
}

TEST_F(TabStripModelTest, TestTabHandlesOutOfBounds) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);

  EXPECT_EQ(TabStripModel::kNoTab, tabstrip()->GetIndexOfTab(nullptr));
  EXPECT_DEATH_IF_SUPPORTED(tabstrip()->GetTabAtIndex(2)->GetHandle(), "");
  EXPECT_DEATH_IF_SUPPORTED(tabstrip()->GetTabAtIndex(-1)->GetHandle(), "");
}

TEST_F(TabStripModelTest, TestTabHandlesAcrossModels) {
  MockBrowserWindowInterface bwi;
  delegate()->SetBrowserWindowInterface(&bwi);
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(::testing::Return(tabstrip()));

  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  const tabs::TabHandle handle = tabstrip()->GetTabAtIndex(0)->GetHandle();
  content::WebContents* raw_contents = handle.Get()->GetContents();
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);
  tabs::TabInterface* const opener = tabstrip()->GetTabAtIndex(1);

  ASSERT_EQ(0, tabstrip()->GetIndexOfTab(handle.Get()));
  ASSERT_EQ(handle, tabstrip()->GetTabAtIndex(0)->GetHandle());
  ASSERT_EQ(tabstrip(),
            handle.Get()->GetBrowserWindowInterface()->GetTabStripModel());

  tabstrip()->SetOpenerOfTabAt(0, opener);
  ASSERT_NE(nullptr, tabstrip()->GetOpenerOfTabAt(0));
  ASSERT_EQ(opener, tabstrip()->GetOpenerOfTabAt(0));
  tabstrip()->SetTabPinned(0, true);
  ASSERT_EQ(true, handle.Get()->IsPinned());
  tabstrip()->SetTabBlocked(0, true);
  ASSERT_EQ(true, tabstrip()->IsTabBlocked(0));

  // Detach the tab, and the TabModel should continue to exist, but its state
  // should get mostly reset.

  std::unique_ptr<tabs::TabModel> owned_tab =
      tabstrip()->DetachTabAtForInsertion(0);
  EXPECT_EQ(owned_tab.get(), handle.Get());
  // Tabs not in a tabstrip are not supported - this should CHECK.
  EXPECT_DEATH_IF_SUPPORTED(handle.Get()->GetBrowserWindowInterface(), "");

  EXPECT_EQ(raw_contents, handle.Get()->GetContents());
  EXPECT_EQ(nullptr, owned_tab.get()->opener());
  EXPECT_EQ(false, owned_tab.get()->reset_opener_on_active_tab_change());
  EXPECT_EQ(false, handle.Get()->IsPinned());
  EXPECT_EQ(false, owned_tab.get()->IsBlocked());

  // Add it back into the tabstrip()->

  tabstrip()->InsertDetachedTabAt(0, std::move(owned_tab),
                                  AddTabTypes::ADD_NONE);
  EXPECT_EQ(tabstrip(),
            handle.Get()->GetBrowserWindowInterface()->GetTabStripModel());

  EXPECT_EQ(raw_contents, handle.Get()->GetContents());
  EXPECT_EQ(nullptr, tabstrip()->GetOpenerOfTabAt(0));
  EXPECT_EQ(false, handle.Get()->IsPinned());
  EXPECT_EQ(false, tabstrip()->IsTabBlocked(0));

  delegate()->SetBrowserWindowInterface(nullptr);
}

TEST_F(TabStripModelTest, TestDetachSplitInGroupNewSelection) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), true);

  EXPECT_EQ(tabstrip()->count(), 4);

  tabstrip()->AddToNewGroup(std::vector<int>{1, 2, 3});
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      std::vector<int>{3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ForgetAllOpeners();

  tabstrip()->DetachSplitTabForInsertion(split_id);
  EXPECT_EQ(tabstrip()->active_index(), 1);
}

TEST_F(TabStripModelTest, TestDetachTabInGroupNewSelection) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), true);

  EXPECT_EQ(tabstrip()->count(), 4);

  tabstrip()->AddToNewGroup(std::vector<int>{1, 2});
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->ForgetAllOpeners();

  tabstrip()->DetachTabAtForInsertion(2);
  EXPECT_EQ(tabstrip()->active_index(), 1);
}

TEST_F(TabStripModelTest, TestDetachTabInSplitNewSelection) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), true);
  EXPECT_EQ(tabstrip()->count(), 4);
  tabstrip()->AddToNewGroup(std::vector<int>{1, 2, 3});
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ForgetAllOpeners();

  tabstrip()->DetachTabAtForInsertion(1);
  EXPECT_EQ(tabstrip()->active_index(), 1);
}

TEST_F(TabStripModelTest, TestDetachSplitForInsertion) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(5), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(6), true);

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  tabstrip()->ForgetAllOpeners();

  std::unique_ptr<DetachedTabCollection> detached_split =
      tabstrip()->DetachSplitTabForInsertion(split_id);

  tabs::SplitTabCollection* split_collection =
      std::get<std::unique_ptr<tabs::SplitTabCollection>>(
          detached_split->collection_)
          .get();

  EXPECT_EQ(split_collection->TabCountRecursive(), 2u);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_id));
  EXPECT_EQ(tabstrip()->count(), 4);
  EXPECT_EQ(tabstrip()->active_index(), 2);
  // Reinsert the detached group.
  tabstrip()->InsertDetachedSplitTabAt(std::move(detached_split), 0, false);

  EXPECT_TRUE(tabstrip()->ContainsSplit(split_id));
  EXPECT_EQ(tabstrip()->GetSplitData(split_id)->ListTabs().size(), 2u);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0)->GetSplit().value(), split_id);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1)->GetSplit().value(), split_id);
  EXPECT_EQ(tabstrip()->count(), 6);
}

TEST_F(TabStripModelTest, TestDetachGroupForInsertion) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(5), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(6), true);

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{1, 2});
  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);
  tabs::TabGroupTabCollection* group_collection =
      std::get<std::unique_ptr<tabs::TabGroupTabCollection>>(
          detached_group->collection_)
          .get();

  EXPECT_EQ(group_collection->TabCountRecursive(), 2u);
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(tabstrip()->count(), 4);

  // Reinsert the detached group.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 0);

  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs().length(),
      2u);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0)->GetGroup().value(), group_id);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1)->GetGroup().value(), group_id);
  EXPECT_EQ(tabstrip()->count(), 6);
}

TEST_F(TabStripModelTest, TestInsertDetachGroupStartOfTabstrip) {
  PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2});

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{3, 4});
  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);
  tabs::TabGroupTabCollection* group_collection =
      std::get<std::unique_ptr<tabs::TabGroupTabCollection>>(
          detached_group->collection_)
          .get();

  EXPECT_EQ(group_collection->TabCountRecursive(), 2u);
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(tabstrip()->count(), 3);

  // Reinsert the detached group.
  gfx::Range insert_indices =
      tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 0);

  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs().length(),
      2u);
  EXPECT_EQ(tabstrip()->count(), 5);

  // group is inserted after the pinned container.
  EXPECT_EQ(insert_indices, gfx::Range(2, 4));
}

TEST_F(TabStripModelTest, TestDetachGroupNewSelection) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(5), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(6), true);

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{1, 2});

  // Test the first preference is a tab the group opened.
  tabstrip()->ActivateTabAt(2);
  tabstrip()->ForgetAllOpeners();
  tabstrip()->SetOpenerOfTabAt(0, tabstrip()->GetTabAtIndex(1));
  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);

  EXPECT_EQ(tabstrip()->active_index(), 0);

  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 1);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->ForgetAllOpeners();
  tabstrip()->SetOpenerOfTabAt(4, tabstrip()->GetTabAtIndex(1));
  detached_group = tabstrip()->DetachTabGroupForInsertion(group_id);

  EXPECT_EQ(tabstrip()->active_index(), 2);

  // Test the second preference is a tab the group's opener opened.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 1);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->ForgetAllOpeners();
  tabstrip()->SetOpenerOfTabAt(2, tabstrip()->GetTabAtIndex(3));
  tabstrip()->SetOpenerOfTabAt(1, tabstrip()->GetTabAtIndex(4));
  tabstrip()->SetOpenerOfTabAt(0, tabstrip()->GetTabAtIndex(4));

  detached_group = tabstrip()->DetachTabGroupForInsertion(group_id);
  EXPECT_EQ(tabstrip()->active_index(), 0);

  // Test the third preference is the group's opener.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 1);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->ForgetAllOpeners();
  tabstrip()->SetOpenerOfTabAt(2, tabstrip()->GetTabAtIndex(3));

  detached_group = tabstrip()->DetachTabGroupForInsertion(group_id);
  EXPECT_EQ(tabstrip()->active_index(), 1);

  // Next preference is the tab after the last tab of the group.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 2);
  tabstrip()->ActivateTabAt(2);
  tabstrip()->ForgetAllOpeners();

  detached_group = tabstrip()->DetachTabGroupForInsertion(group_id);
  EXPECT_EQ(tabstrip()->active_index(), 2);

  // Last preference is the tab before the first tab of the group.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group),
                                       tabstrip()->count());
  tabstrip()->ActivateTabAt(5);
  tabstrip()->ForgetAllOpeners();

  detached_group = tabstrip()->DetachTabGroupForInsertion(group_id);
  EXPECT_EQ(tabstrip()->active_index(), 3);
}

TEST_F(TabStripModelTest, TestDetachAndInsertGroupWithSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{1, 2, 3});

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);
  tabs::TabGroupTabCollection* group_collection =
      std::get<std::unique_ptr<tabs::TabGroupTabCollection>>(
          detached_group->collection_)
          .get();

  EXPECT_EQ(group_collection->TabCountRecursive(), 3u);
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(tabstrip()->count(), 2);

  // Reinsert the detached group.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 0);

  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs().length(),
      3u);
  EXPECT_EQ(tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs(),
            gfx::Range(0, 3));
  std::vector<tabs::TabInterface*> expected_split_tabs = {
      tabstrip()->GetTabAtIndex(1), tabstrip()->GetTabAtIndex(2)};
  EXPECT_EQ(tabstrip()->GetSplitData(split_id)->ListTabs(),
            expected_split_tabs);
  EXPECT_EQ(tabstrip()->count(), 5);
  EXPECT_EQ("1 2s 3s 0 4", GetTabStripStateString(tabstrip()));
}

TEST_F(TabStripModelTest, InsertDetachedGroupSelectionObserver) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(4), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(5), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(6), false);

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{1, 2});
  tabstrip()->ActivateTabAt(1);
  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);

  tabs::TabInterface* active_tab = tabstrip()->GetActiveTab();
  observer()->ClearStates();

  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group),
                                       tabstrip()->count());
  ObservedSelectionChange change = observer()->GetLatestSelectionChange();

  EXPECT_EQ(active_tab->GetHandle(), change.old_tab);
  EXPECT_EQ(tabstrip()->GetActiveTab()->GetHandle(), change.new_tab);
  EXPECT_EQ(tabstrip()->active_index(), 4);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, TestBasicOpenerAPI) {
  // This is a basic test of opener functionality. opener is created
  // as the first tab in the strip and then we create 5 other tabs in the
  // background with opener set as their opener.

  std::unique_ptr<WebContents> opener = CreateWebContents();
  WebContents* raw_opener = opener.get();
  tabstrip()->AppendWebContents(std::move(opener), true);
  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  WebContents* raw_contents1 = contents1.get();
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  std::unique_ptr<WebContents> contents3 = CreateWebContents();
  std::unique_ptr<WebContents> contents4 = CreateWebContents();
  std::unique_ptr<WebContents> contents5 = CreateWebContents();
  WebContents* raw_contents5 = contents5.get();

  // We use `InsertWebContentsAt` here instead of `AppendWebContents` so that
  // openership relationships are preserved.
  tabstrip()->InsertWebContentsAt(tabstrip()->count(), std::move(contents1),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip()->InsertWebContentsAt(tabstrip()->count(), std::move(contents2),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip()->InsertWebContentsAt(tabstrip()->count(), std::move(contents3),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip()->InsertWebContentsAt(tabstrip()->count(), std::move(contents4),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip()->InsertWebContentsAt(tabstrip()->count(), std::move(contents5),
                                  AddTabTypes::ADD_INHERIT_OPENER);

  // All the tabs should have the same opener.
  for (int i = 1; i < tabstrip()->count(); ++i) {
    const tabs::TabInterface* tab_opener = tabstrip()->GetOpenerOfTabAt(i);
    EXPECT_EQ(raw_opener, tab_opener ? tab_opener->GetContents() : nullptr);
  }

  // If there is a next adjacent item, then the index should be of that item.
  EXPECT_EQ(2, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(1, 2), [](int) { return true; }));
  // If the last tab in the opener tree is closed, the preceding tab in the same
  // tree should be selected.
  EXPECT_EQ(4, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(5, 6), [](int) { return true; }));

  // Tests the method that finds the last tab opened by the same opener in the
  // strip (this is the insertion index for the next background tab for the
  // specified opener).
  EXPECT_EQ(5, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener, 1));

  // For a tab that has opened no other tabs, the return value should always be
  // -1...
  EXPECT_EQ(-1, tabstrip()->GetIndexOfNextWebContentsOpenedBy(
                    gfx::Range(1, 2), [](int) { return true; }));
  EXPECT_EQ(-1,
            tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_contents1, 3));

  // ForgetAllOpeners should destroy all opener relationships.
  tabstrip()->ForgetAllOpeners();
  EXPECT_EQ(-1, tabstrip()->GetIndexOfNextWebContentsOpenedBy(
                    gfx::Range(1, 2), [](int) { return true; }));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfNextWebContentsOpenedBy(
                    gfx::Range(5, 6), [](int) { return true; }));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener, 1));

  // Specify the last tab as the opener of the others.
  for (int i = 0; i < tabstrip()->count() - 1; ++i) {
    tabstrip()->SetOpenerOfTabAt(
        i, tabs::TabInterface::GetFromContents(raw_contents5));
  }

  for (int i = 0; i < tabstrip()->count() - 1; ++i) {
    const tabs::TabInterface* tab_opener = tabstrip()->GetOpenerOfTabAt(i);
    EXPECT_EQ(raw_contents5, tab_opener ? tab_opener->GetContents() : nullptr);
  }

  // If there is a next adjacent item, then the index should be of that item.
  EXPECT_EQ(2, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(1, 2), [](int) { return true; }));

  // If the last tab in the opener tree is closed, the preceding tab in the same
  // opener tree should be selected.
  EXPECT_EQ(3, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(4, 5), [](int) { return true; }));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

static int GetInsertionIndex(TabStripModel* tabstrip) {
  return tabstrip->DetermineInsertionIndex(ui::PAGE_TRANSITION_LINK, false);
}

static void InsertWebContentses(TabStripModel* tabstrip,
                                std::unique_ptr<WebContents> contents1,
                                std::unique_ptr<WebContents> contents2,
                                std::unique_ptr<WebContents> contents3) {
  tabstrip->InsertWebContentsAt(GetInsertionIndex(tabstrip),
                                std::move(contents1),
                                AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip->InsertWebContentsAt(GetInsertionIndex(tabstrip),
                                std::move(contents2),
                                AddTabTypes::ADD_INHERIT_OPENER);
  tabstrip->InsertWebContentsAt(GetInsertionIndex(tabstrip),
                                std::move(contents3),
                                AddTabTypes::ADD_INHERIT_OPENER);
}

static bool IsSiteInContentSettingExceptionList(
    HostContentSettingsMap* settings,
    GURL& url,
    ContentSettingsType type) {
  content_settings::SettingInfo info;
  settings->GetWebsiteSetting(url, url, type, &info);
  auto pattern = ContentSettingsPattern::FromURLNoWildcard(url);
  return info.primary_pattern.Compare(pattern) ==
         ContentSettingsPattern::IDENTITY;
}

// Tests opening background tabs.
TEST_F(TabStripModelTest, TestLTRInsertionOptions) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);

  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  WebContents* raw_contents1 = contents1.get();
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  WebContents* raw_contents2 = contents2.get();
  std::unique_ptr<WebContents> contents3 = CreateWebContents();
  WebContents* raw_contents3 = contents3.get();

  // Test LTR
  InsertWebContentses(tabstrip(), std::move(contents1), std::move(contents2),
                      std::move(contents3));
  EXPECT_EQ(raw_contents1, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_contents2, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_contents3, tabstrip()->GetWebContentsAt(3));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, FocusMode) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  // Initially, no group should be focused.
  EXPECT_FALSE(tabstrip()->GetFocusedGroup().has_value());

  // Add some tabs and create a group.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});

  // Focus the group.
  tabstrip()->EnterFocusMode(group_id);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Setting the same group again should not change anything.
  tabstrip()->EnterFocusMode(group_id);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Unfocus the group.
  tabstrip()->ExitFocusMode();
  EXPECT_FALSE(tabstrip()->GetFocusedGroup().has_value());
}

// A privileged WebContents (a WebContents created with PrivilegedParams) is
// hosted natively by its owning feature, never as a browser tab. Inserting one
// into a tab strip is a CHECK failure.
TEST_F(TabStripModelTest, PrivilegedWebContentsCannotBeInserted) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());

  WebContents::CreateParams params(profile());
  WebContents::PrivilegedParams privileged_params;
  privileged_params.feature_id = 42;
  params.privileged_params = privileged_params;
  std::unique_ptr<WebContents> privileged = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(params));
  ASSERT_TRUE(privileged->IsPrivileged());

  EXPECT_DEATH_IF_SUPPORTED(
      model.AppendWebContents(std::move(privileged), true), "");
}

TEST_F(TabStripModelTest, ClosingFocusedGroupUnsetsFocus) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  model.CloseAllTabsInGroup(group);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.ExitReason",
                                      TabGroupFocusExitReason::kGroupClosed, 1);
}

TEST_F(TabStripModelTest, UngroupingFocusedGroupUnsetsFocus) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  model.RemoveFromGroup({0, 1});
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.ExitReason",
                                      TabGroupFocusExitReason::kGroupUngrouped,
                                      1);
}

TEST_F(TabStripModelTest, InsertingDetachedTabGroupUnsetsFocus) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group1 = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group1);
  EXPECT_EQ(model.GetFocusedGroup(), group1);

  TestTabStripModelDelegate delegate2;
  TabStripModel model2(&delegate2, profile());
  model2.AppendWebContents(CreateWebContents(), true);
  model2.AppendWebContents(CreateWebContents(), true);
  const tab_groups::TabGroupId group2 = model2.AddToNewGroup({0, 1});
  std::unique_ptr<DetachedTabCollection> detached_group =
      model2.DetachTabGroupForInsertion(group2);

  model.InsertDetachedTabGroupAt(std::move(detached_group), 0);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
  EXPECT_TRUE(model.group_model()->ContainsTabGroup(group1));
  EXPECT_TRUE(model.group_model()->ContainsTabGroup(group2));
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kGroupHeaderDraggedIn, 1);
}

TEST_F(TabStripModelTest,
       ClosingLastTabOfFocusedGroupUnsetsFocusAndLogsHistogram) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  // Closing first tab keeps group focused.
  model.CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(model.GetFocusedGroup(), group);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);

  // Closing last tab unsets focus and logs histogram.
  model.CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason", TabGroupFocusExitReason::kLastTabClosed, 1);
}

TEST_F(TabStripModelTest, FocusModeSessionDurationHistogramOnExit) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});

  // Focus the group. Session starts, no histogram recorded yet.
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 0);

  // Unfocus the group. Session ends, duration histogram recorded.
  model.ExitFocusMode();
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);
}

TEST_F(TabStripModelTest, FocusModeSessionDurationHistogramOnSwitchGroup) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  base::HistogramTester histogram_tester;
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group1 = model.AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = model.AddToNewGroup({2, 3});

  // Focus group 1.
  model.EnterFocusMode(group1);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 0);

  // Switch focus directly from group 1 to group 2.
  // Group 1 session should end and record a duration histogram.
  model.EnterFocusMode(group2);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);

  // Unfocus group 2. Group 2 session ends and records another duration
  // histogram.
  model.ExitFocusMode();
  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 2);
}

TEST_F(TabStripModelTest,
       FocusModePinnedTabsUsageHistogramRecordedWhenPinnedTabsPresent) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  base::HistogramTester histogram_tester;

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  model.SetTabPinned(0, true);
  const tab_groups::TabGroupId group = model.AddToNewGroup({1, 2});

  // Focus group.
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  // Activate pinned tab (activation 1).
  model.ActivateTabAt(0);

  // Switch back to a normal tab.
  model.ActivateTabAt(1);

  // Activate pinned tab again (activation 2).
  model.ActivateTabAt(0);

  // Exit focus mode.
  model.ExitFocusMode();

  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivationsPerSession", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivatedInSession", true, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabExistedInSession", true, 1);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.PinnedTabCountOnEntry",
                                      1, 1);
}

TEST_F(TabStripModelTest,
       FocusModePinnedTabsUsageHistogramZeroActivationsWhenUntouched) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  base::HistogramTester histogram_tester;

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  model.SetTabPinned(0, true);
  const tab_groups::TabGroupId group = model.AddToNewGroup({1, 2});

  model.EnterFocusMode(group);

  // Switch between tabs within the group without touching pinned tab 0.
  model.ActivateTabAt(1);
  model.ActivateTabAt(2);

  model.ExitFocusMode();

  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivationsPerSession", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivatedInSession", false, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabExistedInSession", true, 1);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.PinnedTabCountOnEntry",
                                      1, 1);
}

TEST_F(TabStripModelTest,
       FocusModePinnedTabsUsageHistogramRecordedWhenNoPinnedTabsPresent) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  base::HistogramTester histogram_tester;

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});

  model.EnterFocusMode(group);

  // Switch between tabs within the group.
  model.ActivateTabAt(1);

  model.ExitFocusMode();

  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivationsPerSession", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivatedInSession", false, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabExistedInSession", false, 1);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.PinnedTabCountOnEntry",
                                      0, 1);
}

TEST_F(TabStripModelTest,
       FocusModePinnedTabsUsageHistogramPinnedTabAddedDuringSession) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  base::HistogramTester histogram_tester;

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({1, 2});

  model.EnterFocusMode(group);

  // Pin a tab while focus mode is active.
  model.SetTabPinned(0, true);

  // Activate the newly pinned tab.
  model.ActivateTabAt(0);

  model.ExitFocusMode();

  histogram_tester.ExpectTotalCount("TabGroups.Focus.SessionDuration", 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivationsPerSession", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabActivatedInSession", true, 1);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.PinnedTabExistedInSession", true, 1);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.PinnedTabCountOnEntry",
                                      0, 1);
}

TEST_F(TabStripModelTest, FocusModePinnedTabCountOnEntryHistogram) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  base::HistogramTester histogram_tester;

  for (int i = 0; i < 6; ++i) {
    model.AppendWebContents(CreateWebContents(), i == 0);
  }

  const tab_groups::TabGroupId group1 = model.AddToNewGroup({3, 4});
  const tab_groups::TabGroupId group2 = model.AddToNewGroup({5});

  // Enter focus mode with 0 pinned tabs.
  model.EnterFocusMode(group1);
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.PinnedTabCountOnEntry",
                                      0, 1);
  model.ExitFocusMode();

  // Pin 3 tabs and enter focus mode again.
  model.SetTabPinned(0, true);
  model.SetTabPinned(1, true);
  model.SetTabPinned(2, true);

  model.EnterFocusMode(group1);
  histogram_tester.ExpectBucketCount("TabGroups.Focus.PinnedTabCountOnEntry", 3,
                                     1);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.PinnedTabCountOnEntry", 2);

  // Switching directly to another focused group starts a new focus session and
  // records the current pinned tab count again.
  model.EnterFocusMode(group2);
  histogram_tester.ExpectBucketCount("TabGroups.Focus.PinnedTabCountOnEntry", 3,
                                     2);
  histogram_tester.ExpectTotalCount("TabGroups.Focus.PinnedTabCountOnEntry", 3);
}

TEST_F(TabStripModelTest, RemovingLastTabOfFocusedGroupUnsetsFocus) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), false);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  // Removing the inactive tab keeps focus mode on the group.
  model.RemoveFromGroup({1});
  EXPECT_EQ(model.GetFocusedGroup(), group);

  model.RemoveFromGroup({0});
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
}

TEST_F(TabStripModelTest, FocusGroupActivatesTabs) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  // Add 4 tabs.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  EXPECT_EQ(4, tabstrip()->count());
  EXPECT_EQ(0, tabstrip()->active_index());

  // Group tabs at index 1 and 2.
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});

  // Initially, only active tab is selected.
  EXPECT_TRUE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_FALSE(tabstrip()->IsTabSelected(2));
  EXPECT_FALSE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(1u, tabstrip()->selection_model().size());

  // Focus the group.
  tabstrip()->EnterFocusMode(group_id);

  // Now tabs 1 should be selected.
  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_TRUE(tabstrip()->IsTabSelected(1));
  EXPECT_FALSE(tabstrip()->IsTabSelected(2));
  EXPECT_FALSE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(1u, tabstrip()->selection_model().size());

  // The active tab should be in the group. Since the active tab was 0 (outside
  // the group), it should have moved to the first tab of the group (index 1).
  EXPECT_EQ(1, tabstrip()->active_index());

  // Activate tab 2, which is in the same focused group.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // The active tab should change.
  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_TRUE(tabstrip()->IsTabSelected(2));
  EXPECT_FALSE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(1u, tabstrip()->selection_model().size());
  EXPECT_EQ(2, tabstrip()->active_index());

  // Now, focus another group.
  tab_groups::TabGroupId group_id2 = tabstrip()->AddToNewGroup({3});
  tabstrip()->EnterFocusMode(group_id2);

  // Now only tab 3 should be selected.
  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_FALSE(tabstrip()->IsTabSelected(2));
  EXPECT_TRUE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(1u, tabstrip()->selection_model().size());
  EXPECT_EQ(3, tabstrip()->active_index());

  // Selection remains the same if the Focus is cleared.
  tabstrip()->ExitFocusMode();
  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_FALSE(tabstrip()->IsTabSelected(2));
  EXPECT_TRUE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(1u, tabstrip()->selection_model().size());
  EXPECT_EQ(3, tabstrip()->active_index());
}

TEST_F(TabStripModelTest, FocusGroupClampsSelection) {
  // Add 4 tabs.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);

  // group the last 2 tabs.
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({2, 3});

  // Select all of the tabs
  ui::ListSelectionModel selection_model;
  selection_model.set_anchor(std::nullopt);
  selection_model.set_active(0);
  selection_model.AddIndexToSelection(0);
  selection_model.AddIndexToSelection(1);
  selection_model.AddIndexToSelection(2);
  selection_model.AddIndexToSelection(3);
  tabstrip()->SetSelectionFromModel(selection_model);

  EXPECT_TRUE(tabstrip()->IsTabSelected(0));
  EXPECT_TRUE(tabstrip()->IsTabSelected(1));
  EXPECT_TRUE(tabstrip()->IsTabSelected(2));
  EXPECT_TRUE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(4u, tabstrip()->selection_model().size());
  EXPECT_EQ(0, tabstrip()->active_index());

  // Now only tabs in the group should be selected.
  tabstrip()->EnterFocusMode(group_id);

  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_TRUE(tabstrip()->IsTabSelected(2));
  EXPECT_TRUE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(2u, tabstrip()->selection_model().size());
  EXPECT_EQ(2, tabstrip()->active_index());

  // Selection remains the same if the Focus is cleared.
  tabstrip()->ExitFocusMode();
  EXPECT_FALSE(tabstrip()->IsTabSelected(0));
  EXPECT_FALSE(tabstrip()->IsTabSelected(1));
  EXPECT_TRUE(tabstrip()->IsTabSelected(2));
  EXPECT_TRUE(tabstrip()->IsTabSelected(3));
  EXPECT_EQ(2u, tabstrip()->selection_model().size());
  EXPECT_EQ(2, tabstrip()->active_index());
}

TEST_F(TabStripModelTest, OnTabGroupFocusChangedObserver) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  // Add some tabs and create a group.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});

  // Mock observer to track calls to OnTabGroupFocusChanged.
  testing::StrictMock<MockTabStripModelObserver> mock_observer;
  tabstrip()->AddObserver(&mock_observer);

  // Expect a call when the group is focused.
  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Optional(group_id),
                                                    testing::Eq(std::nullopt)));
  tabstrip()->EnterFocusMode(group_id);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Expect no call when the same group is focused again.
  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::_, testing::_))
      .Times(0);
  tabstrip()->EnterFocusMode(group_id);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Expect a call when the group is unfocused.
  EXPECT_CALL(mock_observer,
              OnTabGroupFocusChanged(testing::Eq(std::nullopt),
                                     testing::Optional(group_id)));
  tabstrip()->ExitFocusMode();
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  tabstrip()->RemoveObserver(&mock_observer);
}

TEST_F(TabStripModelTest, ClosingFocusedGroupUnsetsFocusAndNotifies) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});

  testing::StrictMock<MockTabStripModelObserver> mock_observer;
  tabstrip()->AddObserver(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Optional(group),
                                                    testing::Eq(std::nullopt)));
  tabstrip()->EnterFocusMode(group);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Eq(std::nullopt),
                                                    testing::Optional(group)));
  tabstrip()->CloseAllTabsInGroup(group);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_EQ(tabstrip()->GetFocusedGroup(), std::nullopt);
  tabstrip()->RemoveObserver(&mock_observer);
}

TEST_F(TabStripModelTest,
       CloseAllTabsInGroupAddsFallbackTabWhenClosingLastGroup) {
  FallbackTabTestDelegate test_delegate;
  TabStripModel model(&test_delegate, profile());
  test_delegate.set_tabstrip(&model, profile());
  test_delegate.set_insert_tab_on_add(true);

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  model.CloseAllTabsInGroup(group);

  // Focus must be unset and AddTabAt must be called with correct arguments.
  ASSERT_EQ(test_delegate.calls().size(), 1u);
  EXPECT_EQ(test_delegate.calls()[0].url, GURL());
  EXPECT_EQ(test_delegate.calls()[0].index, -1);
  EXPECT_TRUE(test_delegate.calls()[0].foreground);
  EXPECT_EQ(test_delegate.calls()[0].focused_group_at_call_time, std::nullopt);

  // The fallback tab must remain in the tabstrip outside of any group.
  EXPECT_EQ(model.count(), 1);
  EXPECT_EQ(model.GetTabGroupForTab(0), std::nullopt);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
}

TEST_F(TabStripModelTest, CloseAllTabsInGroupNoFallbackTabWhenOtherTabsExist) {
  FallbackTabTestDelegate test_delegate;
  TabStripModel model(&test_delegate, profile());
  test_delegate.set_tabstrip(&model, profile());

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);

  model.CloseAllTabsInGroup(group);

  // No fallback tab should be requested when other tabs exist outside the
  // group.
  EXPECT_EQ(test_delegate.calls().size(), 0u);
  EXPECT_EQ(model.count(), 1);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
}

TEST_F(TabStripModelTest,
       CloseAllTabsInGroupHandlesGroupRemovedDuringAddTabAt) {
  FallbackTabTestDelegate test_delegate;
  TabStripModel model(&test_delegate, profile());
  test_delegate.set_tabstrip(&model, profile());
  test_delegate.set_insert_tab_on_add(true);
  test_delegate.set_ungroup_on_add(true);

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);

  // When AddTabAt triggers ungrouping, CloseAllTabsInGroup should not crash.
  model.CloseAllTabsInGroup(group);

  EXPECT_EQ(test_delegate.calls().size(), 1u);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
}

TEST_F(TabStripModelTest, UngroupingFocusedGroupUnsetsFocusAndNotifies) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});

  testing::StrictMock<MockTabStripModelObserver> mock_observer;
  tabstrip()->AddObserver(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Optional(group),
                                                    testing::Eq(std::nullopt)));
  tabstrip()->EnterFocusMode(group);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Eq(std::nullopt),
                                                    testing::Optional(group)));
  tabstrip()->RemoveFromGroup({0, 1});
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_EQ(tabstrip()->GetFocusedGroup(), std::nullopt);
  tabstrip()->RemoveObserver(&mock_observer);
}

TEST_F(TabStripModelTest, ClosingLastTabOfFocusedGroupUnsetsFocusAndNotifies) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});

  testing::StrictMock<MockTabStripModelObserver> mock_observer;
  tabstrip()->AddObserver(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Optional(group),
                                                    testing::Eq(std::nullopt)));
  tabstrip()->EnterFocusMode(group);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_CALL(mock_observer, OnTabGroupFocusChanged(testing::Eq(std::nullopt),
                                                    testing::Optional(group)));
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_EQ(tabstrip()->GetFocusedGroup(), std::nullopt);
  tabstrip()->RemoveObserver(&mock_observer);
}

// This test constructs a tabstrip, and then simulates loading several tabs in
// the background from link clicks on the first tab. Then it simulates opening
// a new tab from the first tab in the foreground via a link click, verifies
// that this tab is opened adjacent to the opener, then closes it.
// Finally it tests that a tab opened for some non-link purpose opens at the
// end of the strip, not bundled to any existing context.
TEST_F(TabStripModelTest, TestInsertionIndexDetermination) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  WebContents* raw_opener = opener.get();
  tabstrip()->AppendWebContents(std::move(opener), true);

  // Open some other random unrelated tab in the background to monkey with our
  // insertion index.
  std::unique_ptr<WebContents> other = CreateWebContents();
  WebContents* raw_other = other.get();
  tabstrip()->AppendWebContents(std::move(other), false);

  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  WebContents* raw_contents1 = contents1.get();
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  WebContents* raw_contents2 = contents2.get();
  std::unique_ptr<WebContents> contents3 = CreateWebContents();
  WebContents* raw_contents3 = contents3.get();

  // Start by testing LTR.
  InsertWebContentses(tabstrip(), std::move(contents1), std::move(contents2),
                      std::move(contents3));
  EXPECT_EQ(raw_opener, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_contents1, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_contents2, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_contents3, tabstrip()->GetWebContentsAt(3));
  EXPECT_EQ(raw_other, tabstrip()->GetWebContentsAt(4));

  // The opener API should work...
  EXPECT_EQ(3, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(2, 3), [](int) { return true; }));
  EXPECT_EQ(2, tabstrip()->GetIndexOfNextWebContentsOpenedByOpenerOf(
                   gfx::Range(3, 4), [](int) { return true; }));
  EXPECT_EQ(3, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener, 1));

  // Now open a foreground tab from a link. It should be opened adjacent to the
  // opener tab.
  std::unique_ptr<WebContents> fg_link_contents = CreateWebContents();
  WebContents* raw_fg_link_contents = fg_link_contents.get();
  int insert_index =
      tabstrip()->DetermineInsertionIndex(ui::PAGE_TRANSITION_LINK, true);
  EXPECT_EQ(1, insert_index);
  tabstrip()->InsertWebContentsAt(
      insert_index, std::move(fg_link_contents),
      AddTabTypes::ADD_ACTIVE | AddTabTypes::ADD_INHERIT_OPENER);
  EXPECT_EQ(1, tabstrip()->active_index());
  EXPECT_EQ(raw_fg_link_contents, tabstrip()->GetActiveWebContents());

  // Now close this contents. The selection should move to the opener contents.
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(0, tabstrip()->active_index());

  // Now open a new empty tab. It should open at the end of the tabstrip()->
  std::unique_ptr<WebContents> fg_nonlink_contents = CreateWebContents();
  WebContents* raw_fg_nonlink_contents = fg_nonlink_contents.get();
  insert_index = tabstrip()->DetermineInsertionIndex(
      ui::PAGE_TRANSITION_AUTO_BOOKMARK, true);
  EXPECT_EQ(tabstrip()->count(), insert_index);
  // We break the opener relationship...
  tabstrip()->InsertWebContentsAt(insert_index, std::move(fg_nonlink_contents),
                                  AddTabTypes::ADD_NONE);
  // Now select it, so that GestureType != kNone causes the opener
  // relationship to be forgotten...
  tabstrip()->ActivateTabAt(
      tabstrip()->count() - 1,
      TabStripUserGestureDetails(
          TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(tabstrip()->count() - 1, tabstrip()->active_index());
  EXPECT_EQ(raw_fg_nonlink_contents, tabstrip()->GetActiveWebContents());

  // Verify that all opener relationships are forgotten.
  EXPECT_EQ(-1, tabstrip()->GetIndexOfNextWebContentsOpenedBy(
                    gfx::Range(2, 3), [](int) { return true; }));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfNextWebContentsOpenedBy(
                    gfx::Range(3, 4), [](int) { return true; }));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener, 1));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests that non-adjacent tabs with an opener are ignored when deciding where
// to position tabs.
TEST_F(TabStripModelTest, TestInsertionIndexDeterminationAfterDragged) {
  // Start with three tabs, of which the first is active.
  std::unique_ptr<WebContents> opener1 = CreateWebContentsWithID(1);
  WebContents* raw_opener1 = opener1.get();
  tabstrip()->AppendWebContents(std::move(opener1), true /* foreground */);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(3), false);
  EXPECT_EQ("1 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  // Open a link in a new background tab.
  tabstrip()->InsertWebContentsAt(GetInsertionIndex(tabstrip()),
                                  CreateWebContentsWithID(11),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  EXPECT_EQ("1 11 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  EXPECT_EQ(1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  // Drag that tab (which activates it) one to the right.
  tabstrip()->MoveWebContentsAt(1, 2, true /* select_after_move */);
  EXPECT_EQ("1 2 11 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(11, GetID(tabstrip()->GetActiveWebContents()));
  // It should no longer be counted by GetIndexOfLastWebContentsOpenedBy,
  // since there is a tab in between, even though its opener is unchanged.
  // TODO(johnme): Maybe its opener should be reset when it's dragged away.
  EXPECT_EQ(-1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  tabs::TabInterface* tab_opener = tabstrip()->GetOpenerOfTabAt(2);
  EXPECT_EQ(raw_opener1, tab_opener ? tab_opener->GetContents() : nullptr);

  // Activate the parent tab again.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));

  // Open another link in a new background tab.
  tabstrip()->InsertWebContentsAt(GetInsertionIndex(tabstrip()),
                                  CreateWebContentsWithID(12),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  // Tab 12 should be next to 1, and considered opened by it.
  EXPECT_EQ("1 12 2 11 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  EXPECT_EQ(1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests that grandchild tabs are considered to be opened by their grandparent
// tab when deciding where to position tabs.
TEST_F(TabStripModelTest, TestInsertionIndexDeterminationNestedOpener) {
  // Start with two tabs, of which the first is active:
  std::unique_ptr<WebContents> opener1 = CreateWebContentsWithID(1);
  WebContents* raw_opener1 = opener1.get();
  tabstrip()->AppendWebContents(std::move(opener1), true /* foreground */);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  EXPECT_EQ("1 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  EXPECT_EQ(-1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  // Open a link in a new background child tab.
  std::unique_ptr<WebContents> child11 = CreateWebContentsWithID(11);
  WebContents* raw_child11 = child11.get();
  tabstrip()->InsertWebContentsAt(GetInsertionIndex(tabstrip()),
                                  std::move(child11),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  EXPECT_EQ("1 11 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  EXPECT_EQ(1, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  // Activate the child tab:
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(11, GetID(tabstrip()->GetActiveWebContents()));

  // Open a link in a new background grandchild tab.
  tabstrip()->InsertWebContentsAt(GetInsertionIndex(tabstrip()),
                                  CreateWebContentsWithID(111),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  EXPECT_EQ("1 11 111 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(11, GetID(tabstrip()->GetActiveWebContents()));
  // The grandchild tab should be counted by GetIndexOfLastWebContentsOpenedBy
  // as opened by both its parent (child11) and grandparent (opener1).
  EXPECT_EQ(2, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));
  EXPECT_EQ(2, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_child11, 1));

  // Activate the parent tab again:
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));

  // Open another link in a new background child tab (a sibling of child11).
  tabstrip()->InsertWebContentsAt(GetInsertionIndex(tabstrip()),
                                  CreateWebContentsWithID(12),
                                  AddTabTypes::ADD_INHERIT_OPENER);
  EXPECT_EQ("1 11 111 12 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  // opener1 has three adjacent descendants (11, 111, 12)
  EXPECT_EQ(3, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));
  // child11 has only one adjacent descendant (111)
  EXPECT_EQ(2, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_child11, 1));

  // Closing a tab should cause its children to inherit the tab's opener.
  int previous_tab_count = tabstrip()->count();
  tabstrip()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE |
             TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  EXPECT_EQ(previous_tab_count - 1, tabstrip()->count());
  EXPECT_EQ("1 111 12 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(1, GetID(tabstrip()->GetActiveWebContents()));
  // opener1 is now the opener of 111, so has two adjacent descendants (111, 12)
  tabs::TabInterface* tab_opener = tabstrip()->GetOpenerOfTabAt(1);
  EXPECT_EQ(raw_opener1, tab_opener ? tab_opener->GetContents() : nullptr);
  EXPECT_EQ(2, tabstrip()->GetIndexOfLastWebContentsOpenedBy(raw_opener1, 0));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests that selection is shifted to the correct tab when a tab is closed.
// If the tab is in the background when it is closed, the selection does not
// change.
TEST_F(TabStripModelTest, CloseInactiveTabKeepsSelection) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that selection is shifted to the correct tab when a tab is closed.
// If the tab doesn't have an opener or a group, selection shifts to the right.
TEST_F(TabStripModelTest, CloseActiveTabShiftsSelectionRight) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ForgetAllOpeners();
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(1, tabstrip()->active_index());

  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that selection is shifted to the correct tab when a tab is closed.
// If the tab doesn't have an opener but is in a group, selection shifts to
// another tab in the same group.
TEST_F(TabStripModelTest, CloseGroupedTabShiftsSelectionWithinGroup) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ForgetAllOpeners();
  tabstrip()->AddToNewGroup({0, 1, 2});
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(1, tabstrip()->active_index());

  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that the active selection will change to another non collapsed tab when
// the active index is in the collapsing group.
TEST_F(TabStripModelTest, CollapseGroupShiftsSelection_SuccessNextTab) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(1, tabstrip()->active_index());

  std::optional<int> next_active = tabstrip()->GetNextExpandedActiveTab(group);

  EXPECT_EQ(2, next_active);

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that the active selection will change to another non collapsed tab when
// the active index is in the collapsing group.
TEST_F(TabStripModelTest, CollapseGroupShiftsSelection_SuccessPreviousTab) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(2, tabstrip()->active_index());

  std::optional<int> next_active = tabstrip()->GetNextExpandedActiveTab(group);

  EXPECT_EQ(1, next_active);

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that there is no valid selection to shift to when the active tab is in
// the group that will be collapsed.
TEST_F(TabStripModelTest, CollapseGroupShiftsSelection_NoAvailableTabs) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1, 2, 3});
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(1, tabstrip()->active_index());

  std::optional<int> next_active = tabstrip()->GetNextExpandedActiveTab(group);

  EXPECT_EQ(std::nullopt, next_active);

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that selection is shifted to the correct tab when a tab is closed.
// If the tab does have an opener, selection shifts to the next tab opened by
// the same opener scanning LTR.
TEST_F(TabStripModelTest, CloseTabWithOpenerShiftsSelectionWithinOpened) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  InsertWebContentses(tabstrip(), CreateWebContents(), CreateWebContents(),
                      CreateWebContents());
  ASSERT_EQ(0, tabstrip()->active_index());

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(2, tabstrip()->active_index());

  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(2, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that selection is shifted to the correct tab when a tab is closed.
// If the tab has an opener but no "siblings" opened by the same opener,
// selection shifts to the opener itself.
TEST_F(TabStripModelTest, CloseTabWithOpenerShiftsSelectionToOpener) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  tabstrip()->AppendWebContents(std::move(opener), true);
  std::unique_ptr<WebContents> other_contents = CreateWebContents();
  tabstrip()->InsertWebContentsAt(1, std::move(other_contents),
                                  AddTabTypes::ADD_NONE);
  ASSERT_EQ(2, tabstrip()->count());
  std::unique_ptr<WebContents> opened_contents = CreateWebContents();
  tabstrip()->InsertWebContentsAt(
      2, std::move(opened_contents),
      AddTabTypes::ADD_ACTIVE | AddTabTypes::ADD_INHERIT_OPENER);
  ASSERT_EQ(2, tabstrip()->active_index());

  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, IsContextMenuCommandEnabledBadTab) {
  constexpr int kTestTabCount = 1;

  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), kTestTabCount, 0, {0}));
  ASSERT_EQ(kTestTabCount, tabstrip()->count());

  // nullptr should return false for context menu commands being enabled.
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      nullptr, TabStripModel::CommandCloseTab));

  // Detached tab should return false for context menu commands being enabled.
  std::unique_ptr<tabs::TabModel> detached_tab =
      tabstrip()->DetachTabAtForInsertion(0);
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      detached_tab.get(), TabStripModel::CommandCloseTab));
}

// Tests IsContextMenuCommandEnabled and ExecuteContextMenuCommand with
// CommandCloseTab.
TEST_F(TabStripModelTest, CommandCloseTab) {
  // Make sure can_close is honored.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 1, 0, {0}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseTab));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseTab);
  ASSERT_TRUE(tabstrip()->empty());

  // Make sure close on a tab that is selected affects all the selected tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseTab));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseTab);
  // Should have closed tabs 0 and 1.
  EXPECT_EQ("2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Select two tabs and make close on a tab that isn't selected doesn't affect
  // selected tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseTab));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(2),
                                        TabStripModel::CommandCloseTab);
  // Should have closed tab 2.
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Tests with 3 tabs, one pinned, two tab selected, one of which is pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 1, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseTab));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseTab);
  // Should have closed tabs 0 and 1.
  EXPECT_EQ("2", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests IsContextMenuCommandEnabled and ExecuteContextMenuCommand with
// CommandCloseOtherTabs.
TEST_F(TabStripModelTest, CommandCloseOtherTabs) {
  // Create three tabs, select two tabs, CommandCloseOtherTabs should be enabled
  // and close two tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseOtherTabs);
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Select two tabs, CommandCloseOtherTabs should be enabled and invoking it
  // with a non-selected index should close the two other tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseOtherTabs);
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Select all, CommandCloseOtherTabs should not be enabled.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1, 2}));
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Three tabs, pin one, select the two non-pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 1, {1, 2}));
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCloseOtherTabs));
  // If we don't pass in the pinned index, the command should be enabled.
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // 3 tabs, one pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 1, {1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCloseOtherTabs));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                        TabStripModel::CommandCloseOtherTabs);
  // The pinned tab shouldn't be closed.
  EXPECT_EQ("0p 1", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Unselected split tab.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 1, {1}));
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(3);
  ASSERT_EQ("0p 1s 2s 3", GetTabStripStateString(tabstrip()));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCloseOtherTabs));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseOtherTabs));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                        TabStripModel::CommandCloseOtherTabs);
  // The pinned tab and the other tab in the split shouldn't be closed.
  EXPECT_EQ("0p 1s 2s", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, CloseOtherTabsInGroupIndices) {
  if (!tabstrip()->SupportsTabGroups()) {
    return;
  }

  class GroupIndexChangeObserver : public TabStripModelObserver {
   public:
    struct Call {
      int tab_id;
      tabs::TabHandle handle;
      std::optional<tab_groups::TabGroupId> old_group;
      std::optional<tab_groups::TabGroupId> new_group;
    };
    std::vector<Call> calls;

    void TabGroupedStateChanged(TabStripModel* tab_strip_model,
                                std::optional<tab_groups::TabGroupId> old_group,
                                std::optional<tab_groups::TabGroupId> new_group,
                                tabs::TabHandle tab) override {
      calls.push_back(
          {GetID(tab.Get()->GetContents()), tab, old_group, new_group});
    }
  };

  // Create 3 tabs.
  PrepareTabs(tabstrip(), 3);
  const tabs::TabHandle t0_handle = tabstrip()->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle t2_handle = tabstrip()->GetTabAtIndex(2)->GetHandle();

  // Group all 3 tabs.
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1, 2});

  // Set T1 as active.
  tabstrip()->ActivateTabAt(1);

  GroupIndexChangeObserver observer;
  tabstrip()->AddObserver(&observer);

  // Execute "Close other tabs" on T1 (which is at index 1).
  // This should close T0 (index 0) and T2 (index 2).
  // T1 should remain in the group.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                        TabStripModel::CommandCloseOtherTabs);

  // We expect T0 (id 0) and T2 (id 2) to be removed from the group.
  ASSERT_EQ(2u, observer.calls.size());

  EXPECT_EQ(0, observer.calls[0].tab_id);
  EXPECT_EQ(t0_handle, observer.calls[0].handle);
  EXPECT_EQ(group, observer.calls[0].old_group);
  EXPECT_EQ(std::nullopt, observer.calls[0].new_group);

  EXPECT_EQ(2, observer.calls[1].tab_id);
  EXPECT_EQ(t2_handle, observer.calls[1].handle);
  EXPECT_EQ(group, observer.calls[1].old_group);
  EXPECT_EQ(std::nullopt, observer.calls[1].new_group);

  // Verify T1 (id 1) remains and is still in the group.
  EXPECT_EQ(1, tabstrip()->count());
  EXPECT_EQ(1, GetID(tabstrip()->GetWebContentsAt(0)));
  EXPECT_EQ(group, tabstrip()->GetTabAtIndex(0)->GetGroup());

  tabstrip()->RemoveObserver(&observer);
  tabstrip()->CloseAllTabs();
}

// Tests IsContextMenuCommandEnabled and ExecuteContextMenuCommand with
// CommandCloseTabsToRight.
TEST_F(TabStripModelTest, CommandCloseTabsToRight) {
  // Create three tabs, select last two tabs, CommandCloseTabsToRight should
  // only be enabled for the first tab.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {1, 2}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCloseTabsToRight));
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCloseTabsToRight));
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseTabsToRight));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseTabsToRight);
  EXPECT_EQ("0", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  // Unselected split tab.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 1, {1}));
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(3);
  ASSERT_EQ("0p 1s 2s 3", GetTabStripStateString(tabstrip()));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCloseTabsToRight));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandCloseTabsToRight));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                        TabStripModel::CommandCloseTabsToRight);
  // The pinned tab and the other tab in the split shouldn't be closed.
  EXPECT_EQ("0p 1s 2s", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests IsContextMenuCommandEnabled and ExecuteContextMenuCommand with
// CommandTogglePinned.
TEST_F(TabStripModelTest, CommandTogglePinned) {
  // Create three tabs with one pinned, pin the first two.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 1, {0, 1}));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandTogglePinned));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandTogglePinned));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandTogglePinned));
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandTogglePinned);
  EXPECT_EQ("0p 1p 2", GetTabStripStateString(tabstrip()));

  // Execute CommandTogglePinned again, this should unpin.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandTogglePinned);
  EXPECT_EQ("0 1 2", GetTabStripStateString(tabstrip()));

  // Pin the last.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(2),
                                        TabStripModel::CommandTogglePinned);
  EXPECT_EQ("2p 0 1", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, SetFocusedGroupActivatesTab) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  // Add some tabs and create a group.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});

  // Make sure the active tab is outside the group.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(0, tabstrip()->active_index());

  // Focus the group.
  tabstrip()->EnterFocusMode(group_id);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // The active tab should now be in the group.
  EXPECT_EQ(group_id,
            tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
}

TEST_F(TabStripModelTest, DetachingFocusedGroupUnsetsFocus) {
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  ASSERT_TRUE(model.empty());

  model.AppendWebContents(CreateWebContents(), true);
  model.AppendWebContents(CreateWebContents(), true);

  const tab_groups::TabGroupId group = model.AddToNewGroup({0, 1});
  model.EnterFocusMode(group);
  EXPECT_EQ(model.GetFocusedGroup(), group);

  model.DetachTabGroupForInsertion(group);
  EXPECT_EQ(model.GetFocusedGroup(), std::nullopt);
}

TEST_F(TabStripModelTest, ReorderingTabsInFocusedGroupPreservesFocus) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Reorder tabs inside the focused group using SetSelectionFromModel.
  ui::ListSelectionModel selection;
  selection.SetSelectedIndex(2);
  tabstrip()->SetSelectionFromModel(selection);

  // Focus should be preserved because tab 2 is within the focused group.
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, SelectingTabOutsideFocusedGroupUnsetsFocus) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);
  base::HistogramTester histogram_tester;

  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Select tab 3 which is outside the focused group.
  ui::ListSelectionModel selection;
  selection.SetSelectedIndex(3);
  tabstrip()->SetSelectionFromModel(selection);

  // Focus should be unset because selection is outside the focused group.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kTabOutsideGroupActivated, 1);
}

TEST_F(TabStripModelTest, ClosingOnlyTabInFocusedGroupUnsetsFocus) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 3);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Close index 1, which is the only tab in the focused group.
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, NewBackgroundTabWithoutGroupPreservesFocus) {
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Add a background tab without specifying a group.
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_NONE);

  // The tab is ungrouped, and adding an inactive tab outside the focused group
  // preserves focus mode.
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(4));
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, NewForegroundTabWithoutGroupUnsetsFocus) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Add a foreground tab without specifying a group.
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // The tab is ungrouped, and adding an active tab outside the focused group
  // unsets focus mode.
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(4));
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kTabOutsideGroupActivated, 1);
}

TEST_F(TabStripModelTest,
       InsertActiveDetachedSplitOutsideFocusedGroupUnsetsFocus) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tabstrip()->ActivateTabAt(0);
  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  std::unique_ptr<DetachedTabCollection> detached_split =
      tabstrip()->DetachSplitTabForInsertion(split_id);

  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Reinsert the active split outside the focused group.
  tabstrip()->InsertDetachedSplitTabAt(std::move(detached_split), 0,
                                       /*pinned=*/false);

  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kTabOutsideGroupActivated, 1);
}

TEST_F(TabStripModelTest, DeletingTabOutsideFocusedGroupPreservesFocus) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Close tab at index 0 (an ungrouped tab outside the focused group).
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);

  // Focus mode should be retained when a tab outside the focused group is
  // closed.
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, NewPinnedTabInFocusedGroupDoesNotJoinFocusedGroup) {
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Add a new pinned tab.
  tabstrip()->AddWebContents(CreateWebContents(), 0, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_PINNED);

  // Pinned tabs cannot belong to a tab group even when focus mode is active.
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(0));
}

TEST_F(TabStripModelTest, CommandCloseOtherTabsInFocusedGroupOnly) {
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Execute "Close Other Tabs" on tab index 1.
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(1),
      TabStripModel::ContextMenuCommand::CommandCloseOtherTabs);

  // Tab 2 (in focused group) should be closed, but Tab 0 and Tab 3 (outside
  // group) remain.
  EXPECT_EQ(3, tabstrip()->count());
  EXPECT_EQ(group_id, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
}

TEST_F(TabStripModelTest, CommandCloseTabsToRightInFocusedGroupOnly) {
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1, 2});
  tab_groups::TabGroupId group_b = tabstrip()->AddToNewGroup({3});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  // Execute "Close Tabs to the Right" on tab index 0 inside group_a.
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0),
      TabStripModel::ContextMenuCommand::CommandCloseTabsToRight);

  // Tabs 1 and 2 (inside group_a) should be closed, but Tab 3 (group_b)
  // remains.
  EXPECT_EQ(2, tabstrip()->count());
  EXPECT_EQ(group_a, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(group_b, tabstrip()->GetTabGroupForTab(1));
}

TEST_F(TabStripModelTest, SelectingPinnedTabPreservesFocus) {
  PrepareTabs(tabstrip(), 4);
  tabstrip()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Activate the pinned tab (index 0).
  tabstrip()->ActivateTabAt(0);

  // Focus should be preserved.
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, UnpinningActivePinnedTabExitsFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tabstrip()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Activate the pinned tab (index 0).
  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Unpin the active pinned tab.
  tabstrip()->SetTabPinned(0, false);

  // Unpinning the active pinned tab should exit focus mode.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_FALSE(tabstrip()->IsTabPinned(tabstrip()->active_index()));
  EXPECT_EQ(std::nullopt,
            tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectUniqueSample("TabGroups.Focus.ExitReason",
                                      TabGroupFocusExitReason::kUnpinActiveTab,
                                      1);
}

TEST_F(TabStripModelTest, UnpinningInactivePinnedTabPreservesFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tabstrip()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Ensure active tab is within the focused group (index 1).
  tabstrip()->ActivateTabAt(1);
  ASSERT_EQ(1, tabstrip()->active_index());

  // Unpin the inactive pinned tab (index 0).
  tabstrip()->SetTabPinned(0, false);

  // Focus mode should be preserved, and the unpinned tab should be outside the
  // group.
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_id,
            tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, AddingActiveTabToNewGroupExitsFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Add the active tab (index 0) to a new group.
  tabstrip()->AddToNewGroup({0});

  // Focus mode should exit so the new group and its editor bubble are visible.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason", TabGroupFocusExitReason::kGroupCreated, 1);
}

TEST_F(TabStripModelTest, AddingInactiveTabToNewGroupExitsFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Add the inactive tab (index 1) to a new group.
  tabstrip()->AddToNewGroup({1});

  // Focus mode should exit so the new group and its editor bubble are visible.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason", TabGroupFocusExitReason::kGroupCreated, 1);
}

TEST_F(TabStripModelTest, RemovingActiveTabFromGroupExitsFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 3);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1, 2});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Remove the active tab (index 0) from the group.
  tabstrip()->RemoveFromGroup({0});

  // Focus mode should be exited since the active tab is now ungrouped.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(std::nullopt,
            tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kActiveTabGroupOperation, 1);
}

TEST_F(TabStripModelTest, AddingActiveTabToExistingGroupExitsFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tab_groups::TabGroupId group_b = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Add the active tab (index 0) to group_b.
  tabstrip()->AddToExistingGroup({0}, group_b);

  // Focus mode should exit when active tab leaves the focused group.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_b, tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason",
      TabGroupFocusExitReason::kActiveTabGroupOperation, 1);
}

TEST_F(TabStripModelTest, AddingInactiveTabToExistingGroupPreservesFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tab_groups::TabGroupId group_b = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Move inactive tab 1 from group_a to group_b.
  tabstrip()->AddToExistingGroup({1}, group_b);

  // Focus mode should be preserved on group_a.
  EXPECT_EQ(group_a, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_a, tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, RemovingInactiveTabFromGroupPreservesFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 3);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1, 2});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Remove inactive tab 1 from group_a.
  tabstrip()->RemoveFromGroup({1});

  // Focus mode should be preserved on group_a.
  EXPECT_EQ(group_a, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_a, tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, PinningActiveTabInFocusedGroupPreservesFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Pin the active tab.
  tabstrip()->SetTabPinned(0, true);

  // Focus mode should be preserved on group_a.
  EXPECT_EQ(group_a, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->IsTabPinned(tabstrip()->active_index()));
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, PinningInactiveTabInFocusedGroupPreservesFocusMode) {
  base::HistogramTester histogram_tester;
  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->EnterFocusMode(group_a);
  ASSERT_EQ(group_a, tabstrip()->GetFocusedGroup());

  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());

  // Pin inactive tab 1.
  tabstrip()->SetTabPinned(1, true);

  // Focus mode should be preserved on group_a.
  EXPECT_EQ(group_a, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_a, tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
  histogram_tester.ExpectTotalCount("TabGroups.Focus.ExitReason", 0);
}

TEST_F(TabStripModelTest, RemovingPinnedTabPreservesFocusAndSelectsGroupTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 4);
  tabstrip()->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Close/remove the pinned tab at index 0.
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);

  // Focus mode should be preserved, and a tab in the focused group should be
  // selected.
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(group_id,
            tabstrip()->GetTabGroupForTab(tabstrip()->active_index()));
}

TEST_F(TabStripModelTest, ClosingTabInFocusedGroupSelectsAdjacentTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 5);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2, 3});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Activate the middle tab in the focused group (index 2).
  tabstrip()->ActivateTabAt(2);
  EXPECT_EQ(2, tabstrip()->active_index());

  // Close the active tab (index 2). The selection should move to the adjacent
  // tab to the right in the group (index 2, formerly index 3), rather than
  // jumping back to the first tab in the group (index 1).
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(2, tabstrip()->active_index());
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Close the last tab in the focused group (index 2). The selection should
  // move to the preceding tab in the group (index 1).
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest,
       ClosingTabInFocusedGroupSkipsOutsideOpenerForSurvivingGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 4);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Activate tab 1 in the focused group and set ungrouped tab 0 as its opener.
  tabstrip()->ActivateTabAt(1);
  tabstrip()->SetOpenerOfTabAt(1, tabstrip()->GetTabAtIndex(0));

  // Closing tab 1 should skip its outside opener (tab 0) and select the
  // surviving tab in the focused group (formerly index 2, now index 1).
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, ClosingLastTabInFocusedGroupRestoresGlobalSelection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 3);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  // Set ungrouped tab 2 as opened by tab 1 so global fallback prefers tab 2
  // over tab 0.
  tabs::TabInterface* expected_next_tab = tabstrip()->GetTabAtIndex(2);
  tabstrip()->SetOpenerOfTabAt(2, tabstrip()->GetTabAtIndex(1));

  // Close the only tab in the focused group. Selection should fall back to
  // global selection rules (selecting `expected_next_tab`) and exit focus mode.
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(expected_next_tab, tabstrip()->GetActiveTab());
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest,
       ClosingPinnedTabAdjacentToCollapsedGroupWithFocusActive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  PrepareTabs(tabstrip(), 4);
  tabstrip()->SetTabPinned(0, true);

  tab_groups::TabGroupId collapsed_group = tabstrip()->AddToNewGroup({1});
  tabstrip()->ChangeTabGroupVisuals(
      collapsed_group, tab_groups::TabGroupVisualData(
                           u"Collapsed", tab_groups::TabGroupColorId::kBlue,
                           /*is_collapsed=*/true));

  tab_groups::TabGroupId focused_group = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->EnterFocusMode(focused_group);
  ASSERT_EQ(focused_group, tabstrip()->GetFocusedGroup());

  // Activate the pinned tab (index 0), which is valid in focus mode.
  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());
  ASSERT_EQ(focused_group, tabstrip()->GetFocusedGroup());

  // Close the pinned tab (index 0). Selection must skip the adjacent collapsed
  // non-focused group (now index 0) and select the first tab in the focused
  // group (now index 1), preserving focus mode.
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1, tabstrip()->active_index());
  EXPECT_EQ(focused_group, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, RotateFocusedGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);

  // Case 1: If there are no tab groups, rotating focus is a no-op.
  PrepareTabs(tabstrip(), 2);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());

  // Case 2: If there is a tab group but not in focus mode, rotation is a no-op.
  tab_groups::TabGroupId group0 = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());

  // Case 3: If there is only one tab group and it is focused, rotation keeps
  // the group focused and does not unfocus.
  tabstrip()->EnterFocusMode(group0);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());

  // Case 4: When multiple groups exist, rotation cycles through open groups and
  // wraps around without unfocusing.
  PrepareTabs(tabstrip(), 3);
  tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({2});
  tab_groups::TabGroupId group2 = tabstrip()->AddToNewGroup({4});

  // While unfocused, rotating forward or backward is still a no-op.
  tabstrip()->ExitFocusMode();
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());

  // Enter focus mode on group0. Rotating forward transitions through all groups
  // in visual order and wraps around to group0 without unfocusing.
  tabstrip()->EnterFocusMode(group0);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(group1, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(group2, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());

  // Rotating backward transitions through all groups in reverse visual order
  // and wraps around without unfocusing.
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(group2, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(group1, tabstrip()->GetFocusedGroup());
  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(group0, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, RotateFocusedGroup_EphemeralGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->AddToNewGroup({0});

  // When focused on an ephemeral group, rotating forward or backward should not
  // switch focus away from the ephemeral group.
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1});
  EXPECT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());

  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());

  tabstrip()->RotateFocusedGroup(/*forward=*/false);
  EXPECT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, CloseAllTabsInGroup_EphemeralGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 2);
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({0, 1});
  ASSERT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());

  // Closing a tab group should be a no-op for an ephemeral group in non-group
  // focus mode.
  tabstrip()->CloseAllTabsInGroup(ephemeral_group);
  EXPECT_EQ(2, tabstrip()->count());
  EXPECT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
}

// Moving every tab of an ephemeral group to another window removes the group
// rather than transplanting it, and is reported as its own exit reason instead
// of looking like the group's last tab was closed.
TEST_F(TabStripModelTest, MovingEphemeralGroupToAnotherWindowRemovesIt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});
  ASSERT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());

  base::HistogramTester histogram_tester;
  auto detached = tabstrip()->DetachTabsAndCollectionsForInsertion({1, 2});

  // Two loose tabs, not one group collection.
  EXPECT_EQ(2u, detached.size());
  for (const auto& entry : detached) {
    EXPECT_TRUE(std::holds_alternative<std::unique_ptr<DetachedTab>>(entry));
  }

  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  histogram_tester.ExpectUniqueSample(
      "TabGroups.Focus.ExitReason", TabGroupFocusExitReason::kGroupDetached, 1);
}

TEST_F(TabStripModelTest, EnterFocusModeWithIndices_CreatesEphemeralGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();

  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  std::optional<tab_groups::TabGroupId> focused_group;
  // Ephemeral groups do not fire OnTabGroupAdded() until promoted.
  EXPECT_CALL(observer, OnTabGroupAdded(testing::_)).Times(0);
  EXPECT_CALL(observer, OnTabGroupFocusChanged(testing::_, testing::_))
      .WillOnce([&](std::optional<tab_groups::TabGroupId> new_group,
                    std::optional<tab_groups::TabGroupId> old_group) {
        focused_group = new_group;
        EXPECT_EQ(std::nullopt, old_group);
      });

  const tab_groups::TabGroupId group = tabstrip()->EnterFocusMode({1, 2});
  tabstrip()->RemoveObserver(&observer);

  EXPECT_EQ(focused_group, group);
  EXPECT_EQ(group, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->IsEphemeralTabGroup(group));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(0));
}

TEST_F(TabStripModelTest, EphemeralGroupRemovalLock_KeepsGroupUntilReleased) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});
  ASSERT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());

  base::ScopedClosureRunner lock;
  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  EXPECT_CALL(observer,
              OnTabGroupFocusChanged(
                  std::optional<tab_groups::TabGroupId>(std::nullopt),
                  std::optional<tab_groups::TabGroupId>(ephemeral_group)))
      .WillOnce([&]() {
        lock = tabstrip()->TakeEphemeralGroupRemovalLock(ephemeral_group);
        EXPECT_TRUE(lock);
      });

  tabstrip()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  testing::Mock::VerifyAndClearExpectations(&observer);
  tabstrip()->RemoveObserver(&observer);

  // Focus mode has exited, but the ephemeral group remains in the model while
  // the lock is held so the UI can animate its collapse.
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  EXPECT_EQ(ephemeral_group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(ephemeral_group, tabstrip()->GetTabGroupForTab(2));

  // Releasing the lock removes the group.
  lock.RunAndReset();
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
}

TEST_F(TabStripModelTest,
       EphemeralGroupRemovalLock_ReleasedDuringNotificationRemovesOnce) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});

  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  EXPECT_CALL(observer,
              OnTabGroupFocusChanged(
                  std::optional<tab_groups::TabGroupId>(std::nullopt),
                  std::optional<tab_groups::TabGroupId>(ephemeral_group)))
      .WillOnce([&]() {
        // An observer that takes the lock but finds nothing to animate (e.g.
        // under reduced motion) releases it before this notification returns.
        // The group must survive the release so that `ExitFocusMode()` can
        // remove it exactly once after the notification.
        base::ScopedClosureRunner lock =
            tabstrip()->TakeEphemeralGroupRemovalLock(ephemeral_group);
        ASSERT_TRUE(lock);
        lock.RunAndReset();
        EXPECT_TRUE(
            tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
      });

  tabstrip()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  testing::Mock::VerifyAndClearExpectations(&observer);
  tabstrip()->RemoveObserver(&observer);

  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
}

TEST_F(TabStripModelTest,
       EphemeralGroupRemovalLock_UnavailableForStructuralExits) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});

  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  EXPECT_CALL(observer,
              OnTabGroupFocusChanged(
                  std::optional<tab_groups::TabGroupId>(std::nullopt),
                  std::optional<tab_groups::TabGroupId>(ephemeral_group)))
      .WillOnce([&]() {
        // Structural exits need the tabs ungrouped as soon as `ExitFocusMode()`
        // returns, so the lock is refused.
        EXPECT_FALSE(
            tabstrip()->TakeEphemeralGroupRemovalLock(ephemeral_group));
      });

  tabstrip()->ExitFocusMode(TabGroupFocusExitReason::kActiveTabGroupOperation);
  testing::Mock::VerifyAndClearExpectations(&observer);
  tabstrip()->RemoveObserver(&observer);

  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
}

TEST_F(TabStripModelTest,
       EphemeralGroupRemovalLock_ReleaseIsNoOpIfGroupNoLongerEphemeral) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});

  base::ScopedClosureRunner lock;
  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  EXPECT_CALL(observer, OnTabGroupFocusChanged(testing::_, testing::_))
      .WillOnce([&]() {
        lock = tabstrip()->TakeEphemeralGroupRemovalLock(ephemeral_group);
      });
  tabstrip()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  tabstrip()->RemoveObserver(&observer);
  ASSERT_TRUE(lock);
  ASSERT_TRUE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));

  // Promoting the group while the lock is held turns it into a regular group,
  // which releasing the lock must leave intact.
  tabstrip()->PromoteEphemeralTabGroup(ephemeral_group);
  lock.RunAndReset();
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  EXPECT_FALSE(tabstrip()->IsEphemeralTabGroup(ephemeral_group));
  EXPECT_EQ(ephemeral_group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(ephemeral_group, tabstrip()->GetTabGroupForTab(2));
}

TEST_F(TabStripModelTest,
       EphemeralGroupRemovalLock_GroupMembershipMayChangeWhileLocked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  tab_groups::TabGroupId ephemeral_group = tabstrip()->EnterFocusMode({1, 2});

  base::ScopedClosureRunner lock;
  MockTabStripModelObserver observer;
  tabstrip()->AddObserver(&observer);
  EXPECT_CALL(observer, OnTabGroupFocusChanged(testing::_, testing::_))
      .WillOnce([&]() {
        lock = tabstrip()->TakeEphemeralGroupRemovalLock(ephemeral_group);
      });
  tabstrip()->ExitFocusMode(TabGroupFocusExitReason::kHeaderUnfocusButton);
  tabstrip()->RemoveObserver(&observer);
  ASSERT_TRUE(lock);

  // Grouping one of the locked group's tabs elsewhere simply removes it from
  // the ephemeral group; the rest stays until the lock is released.
  tab_groups::TabGroupId new_group = tabstrip()->AddToNewGroup({0, 1});
  EXPECT_EQ(new_group, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(new_group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(ephemeral_group, tabstrip()->GetTabGroupForTab(2));

  lock.RunAndReset();
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral_group));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
}

// OnTabGroupPromoted() is sent only when an ephemeral group is promoted, not
// for ordinary group creation (which only sends OnTabGroupAdded()).
TEST_F(TabStripModelTest, OnTabGroupPromotedOnlyForPromotion) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  class PromotionObserver : public TabStripModelObserver {
   public:
    void OnTabGroupAdded(const tab_groups::TabGroupId& group_id) override {
      added.push_back(group_id);
    }
    void OnTabGroupPromoted(const tab_groups::TabGroupId& group_id) override {
      // OnTabGroupAdded() is sent for `group_id` immediately before this.
      EXPECT_EQ(1, std::ranges::count(added, group_id));
      promoted.push_back(group_id);
    }
    std::vector<tab_groups::TabGroupId> added;
    std::vector<tab_groups::TabGroupId> promoted;
  } observer;

  PrepareTabs(tabstrip(), 2);
  tabstrip()->ForgetAllOpeners();
  tabstrip()->AddObserver(&observer);

  const tab_groups::TabGroupId regular_group = tabstrip()->AddToNewGroup({0});
  const tab_groups::TabGroupId ephemeral_group =
      tabstrip()->EnterFocusMode({1});
  EXPECT_THAT(observer.added, testing::ElementsAre(regular_group));
  EXPECT_TRUE(observer.promoted.empty());

  tabstrip()->PromoteEphemeralTabGroup(ephemeral_group);
  EXPECT_THAT(observer.added,
              testing::ElementsAre(regular_group, ephemeral_group));
  EXPECT_THAT(observer.promoted, testing::ElementsAre(ephemeral_group));

  // Promoting a group that is not ephemeral is a no-op: neither notification
  // is sent again.
  tabstrip()->PromoteEphemeralTabGroup(regular_group);
  tabstrip()->PromoteEphemeralTabGroup(ephemeral_group);
  EXPECT_THAT(observer.promoted, testing::ElementsAre(ephemeral_group));
  EXPECT_THAT(observer.added,
              testing::ElementsAre(regular_group, ephemeral_group));

  tabstrip()->RemoveObserver(&observer);
}

#if !BUILDFLAG(IS_CHROMEOS)
// Creating a `TestingProfile` in a death test subprocess fails on ChromeOS
// because `UnitTestTestSuite::Run()` initializes Blink before `TestSuite`
// initializes ICU, causing `TimezoneSettingsStubImpl` to hit a DCHECK in
// `timezone_settings_helper.cc`.
namespace {

// Runs `closure` from inside the OnTabGroupFocusChanged() notification, i.e.
// while the TabStripModel's reentrancy guard is held by the mutation that sent
// the notification.
class ReentrantFocusObserver : public TabStripModelObserver {
 public:
  explicit ReentrantFocusObserver(base::OnceClosure closure)
      : closure_(std::move(closure)) {}

  void OnTabGroupFocusChanged(
      std::optional<tab_groups::TabGroupId> new_focused_group_id,
      std::optional<tab_groups::TabGroupId> old_focused_group_id) override {
    if (closure_) {
      std::move(closure_).Run();
    }
  }

 private:
  base::OnceClosure closure_;
};

enum class FocusReentrancyCase {
  kExitFocusMode,
  kEnterFocusModeGroup,
  kRotateFocusedGroup,
  kEnterNonGroupFocusMode,
  kPromoteEphemeralTabGroup,
};

// Sets up the environment and triggers a reentrant focus-mode call. Kept out
// of the test fixture so the parent test process does not pay TestingProfile /
// BrowserTaskEnvironment startup cost before spawning the "threadsafe" death
// test subprocess.
void TriggerReentrantFocusEntryPoint(FocusReentrancyCase test_case) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  content::BrowserTaskEnvironment task_environment;
  content::RenderViewHostTestEnabler rvh_test_enabler;
  TestingProfile::Builder profile_builder;
  // GTest suppresses ChromeUnitTestSuiteInitializer::OnTestStart() in
  // death-test subprocesses, so PublisherHostFactory is not registered there.
  profile_builder.AddTestingFactory(
      apps::AppServiceProxyFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> profile = profile_builder.Build();
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile.get());

  auto add_tab = [&]() {
    model.AppendWebContents(content::WebContentsTester::CreateTestWebContents(
                                profile.get(), nullptr),
                            true);
  };

  switch (test_case) {
    case FocusReentrancyCase::kExitFocusMode: {
      add_tab();
      const tab_groups::TabGroupId group = model.AddToNewGroup({0});
      ReentrantFocusObserver observer(
          base::BindOnce([](TabStripModel* m) { m->ExitFocusMode(); }, &model));
      model.AddObserver(&observer);
      model.EnterFocusMode(group);
      break;
    }
    case FocusReentrancyCase::kEnterFocusModeGroup: {
      add_tab();
      add_tab();
      model.ForgetAllOpeners();
      const tab_groups::TabGroupId group_a = model.AddToNewGroup({0});
      const tab_groups::TabGroupId group_b = model.AddToNewGroup({1});
      model.EnterFocusMode(group_a);
      ReentrantFocusObserver observer(base::BindOnce(
          [](TabStripModel* m, tab_groups::TabGroupId group) {
            m->EnterFocusMode(group);
          },
          &model, group_b));
      model.AddObserver(&observer);
      model.ExitFocusMode();
      break;
    }
    case FocusReentrancyCase::kRotateFocusedGroup: {
      add_tab();
      const tab_groups::TabGroupId group = model.AddToNewGroup({0});
      model.EnterFocusMode(group);
      ReentrantFocusObserver observer(base::BindOnce(
          [](TabStripModel* m) { m->RotateFocusedGroup(true); }, &model));
      model.AddObserver(&observer);
      model.ExitFocusMode();
      break;
    }
    case FocusReentrancyCase::kEnterNonGroupFocusMode: {
      add_tab();
      add_tab();
      model.ForgetAllOpeners();
      const tab_groups::TabGroupId group = model.AddToNewGroup({0});
      model.EnterFocusMode(group);
      ReentrantFocusObserver observer(base::BindOnce(
          [](TabStripModel* m) { m->EnterFocusMode(std::vector<int>{1}); },
          &model));
      model.AddObserver(&observer);
      model.ExitFocusMode();
      break;
    }
    case FocusReentrancyCase::kPromoteEphemeralTabGroup: {
      add_tab();
      ReentrantFocusObserver observer(base::BindOnce(
          [](TabStripModel* m) {
            m->PromoteEphemeralTabGroup(*m->GetFocusedGroup());
          },
          &model));
      model.AddObserver(&observer);
      model.EnterFocusMode(std::vector<int>{0});
      break;
    }
  }
}

class TabStripModelFocusReentrancyDeathTest
    : public chrome_test_utils::TestingBrowserProcessDeathTestMixin,
      public testing::TestWithParam<FocusReentrancyCase> {};

// Every public focus-mode entry point takes the reentrancy guard, so calling
// one from inside a TabStripModel notification CHECKs. Split into one death
// assertion per test because Chromium's "threadsafe" death test style spawns a
// fresh unit_tests subprocess per assertion, which otherwise times out under
// UBSan/TSan.
TEST_P(TabStripModelFocusReentrancyDeathTest, RejectsReentrancy) {
  EXPECT_CHECK_DEATH_WITH(TriggerReentrantFocusEntryPoint(GetParam()),
                          "!\\*guard_flag");
}

INSTANTIATE_TEST_SUITE_P(
    All,
    TabStripModelFocusReentrancyDeathTest,
    testing::Values(FocusReentrancyCase::kExitFocusMode,
                    FocusReentrancyCase::kEnterFocusModeGroup,
                    FocusReentrancyCase::kRotateFocusedGroup,
                    FocusReentrancyCase::kEnterNonGroupFocusMode,
                    FocusReentrancyCase::kPromoteEphemeralTabGroup),
    [](const testing::TestParamInfo<FocusReentrancyCase>& info) {
      switch (info.param) {
        case FocusReentrancyCase::kExitFocusMode:
          return "ExitFocusMode";
        case FocusReentrancyCase::kEnterFocusModeGroup:
          return "EnterFocusModeGroup";
        case FocusReentrancyCase::kRotateFocusedGroup:
          return "RotateFocusedGroup";
        case FocusReentrancyCase::kEnterNonGroupFocusMode:
          return "EnterNonGroupFocusMode";
        case FocusReentrancyCase::kPromoteEphemeralTabGroup:
          return "PromoteEphemeralTabGroup";
      }
    });

}  // namespace
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Focus-mode transitions triggered from inside other guarded mutations (e.g.
// activating a tab outside the focused group from ActivateTabAt()) go through
// the unguarded *Impl paths and must not trip the reentrancy guard.
TEST_F(TabStripModelTest, FocusModeExitFromGuardedMutationDoesNotReenter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  PrepareTabs(tabstrip(), 3);
  tabstrip()->ForgetAllOpeners();
  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});

  // Regular group: activating an outside tab exits focus mode.
  tabstrip()->EnterFocusMode(group);
  ASSERT_EQ(group, tabstrip()->GetFocusedGroup());
  tabstrip()->ActivateTabAt(2);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group));

  // Ephemeral group: activating an outside tab exits focus mode and removes
  // the group, all from within ActivateTabAt()'s guard.
  const tab_groups::TabGroupId ephemeral = tabstrip()->EnterFocusMode({2});
  ASSERT_EQ(ephemeral, tabstrip()->GetFocusedGroup());
  tabstrip()->ActivateTabAt(0);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_FALSE(tabstrip()->group_model()->ContainsTabGroup(ephemeral));

  // Closing the focused group's tabs exits focus mode from within
  // CloseAllTabsInGroup()'s guard.
  tabstrip()->EnterFocusMode(group);
  tabstrip()->CloseAllTabsInGroup(group);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
}

TEST_F(TabStripModelTest, AddToNewSplit_MultipleIndices_Active) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->ActivateTabAt(2);
  ASSERT_EQ(2, tabstrip()->active_index());
  tabstrip()->AddToNewSplit({2, 3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kExtensionsApi);
  EXPECT_EQ(2, tabstrip()->active_index());
  EXPECT_EQ("0 1 2s 3s 4", GetTabStripStateString(tabstrip()));
}

TEST_F(TabStripModelTest, AddToNewSplit_MultipleIndices_Background) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->ActivateTabAt(0);
  ASSERT_EQ(0, tabstrip()->active_index());
  tabstrip()->AddToNewSplit({2, 3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kExtensionsApi);
  EXPECT_EQ(0, tabstrip()->active_index());
  EXPECT_EQ("0 1 2s 3s 4", GetTabStripStateString(tabstrip()));
}

TEST_F(TabStripModelTest, SplitTabPinning) {
  for (bool split_is_selected : {true, false}) {
    for (bool use_left_tab : {true, false}) {
      ASSERT_NO_FATAL_FAILURE(
          PrepareTabstripForSelectionTest(tabstrip(), 5, 1, {2}));
      tabstrip()->AddToNewSplit(
          {3}, split_tabs::SplitTabVisualData(),
          split_tabs::SplitTabCreatedSource::kToolbarButton);
      ASSERT_EQ("0p 1 2s 3s 4", GetTabStripStateString(tabstrip()));
      if (!split_is_selected) {
        tabstrip()->ActivateTabAt(1);
      }

      tabstrip()->ExecuteContextMenuCommand(
          tabstrip()->GetTabAtIndex(2 + !use_left_tab),
          TabStripModel::CommandTogglePinned);
      EXPECT_EQ("0p 2ps 3ps 1 4", GetTabStripStateString(tabstrip()));

      tabstrip()->ExecuteContextMenuCommand(
          tabstrip()->GetTabAtIndex(1 + !use_left_tab),
          TabStripModel::CommandTogglePinned);
      EXPECT_EQ("0p 2s 3s 1 4", GetTabStripStateString(tabstrip()));

      tabstrip()->CloseAllTabs();
      EXPECT_TRUE(tabstrip()->empty());
    }
  }
}

TEST_F(TabStripModelTest, SplitTabPinningBulk) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 12, 2, {4}));
  tabstrip()->AddToNewSplit({5}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0p 1p 2 3 4s 5s 6 7 8 9 10 11",
            GetTabStripStateString(tabstrip()));
  tabstrip()->ActivateTabAt(8);
  tabstrip()->AddToNewSplit({9}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0p 1p 2 3 4s 5s 6 7 8s 9s 10 11",
            GetTabStripStateString(tabstrip()));
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(2);
  tabstrip()->SelectTabAt(4);
  tabstrip()->SelectTabAt(5);
  tabstrip()->SelectTabAt(7);
  tabstrip()->SelectTabAt(10);
  // tabs 0 2 4 5 7 8 9 10 should be selected
  ASSERT_EQ(
      base::MakeFlatSet<size_t>(std::vector{0, 2, 4, 5, 7, 8, 9, 10}),
      tabstrip()->selection_model().GetListSelectionModel().selected_indices());

  // pin multiple selected tabs and splits
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(5),
      TabStripModel::CommandTogglePinned);  // tab 5
  EXPECT_EQ("0p 1p 2p 4ps 5ps 7p 8ps 9ps 10p 3 6 11",
            GetTabStripStateString(tabstrip()));

  // unpin multiple selected tabs and splits
  tabstrip()->DeselectTabAt(2);  // tab 2
  tabstrip()->DeselectTabAt(8);  // tab 10
  // tabs 0 4 5 7 8 9 should be selected
  ASSERT_EQ(
      base::MakeFlatSet<size_t>(std::vector{0, 3, 4, 5, 6, 7}),
      tabstrip()->selection_model().GetListSelectionModel().selected_indices());
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0),
      TabStripModel::CommandTogglePinned);  // tab 0
  EXPECT_EQ("1p 2p 10p 0 4s 5s 7 8s 9s 3 6 11",
            GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, RestoreSplit) {
  // Create five tabs with two pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));
  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();
  // Add tab at index 2 and 3 to a split.
  tabstrip()->RestoreSplit(split_id, {2, 3}, split_tabs::SplitTabVisualData());

  EXPECT_EQ("0p 1p 2s 3s 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetSplitData(split_id)->ListTabs().size(), 2u);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, SplitAddedChangeReportsReasonAndSource) {
  struct SplitAddedObserver : public TabStripModelObserver {
    void OnSplitTabChanged(const SplitTabChange& change) override {
      if (change.type == SplitTabChange::Type::kAdded) {
        reason = change.GetAddedChange()->reason();
        source = change.GetAddedChange()->source();
      }
    }
    std::optional<SplitTabChange::SplitTabAddReason> reason;
    std::optional<split_tabs::SplitTabCreatedSource> source;
  } observer;
  tabstrip()->AddObserver(&observer);

  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kBookmarkContextMenu);
  EXPECT_EQ(observer.reason,
            SplitTabChange::SplitTabAddReason::kNewSplitTabAdded);
  EXPECT_EQ(observer.source,
            split_tabs::SplitTabCreatedSource::kBookmarkContextMenu);

  tabstrip()->RestoreSplit(split_tabs::SplitTabId::GenerateNew(), {2, 3},
                           split_tabs::SplitTabVisualData());
  EXPECT_EQ(observer.reason,
            SplitTabChange::SplitTabAddReason::kSplitTabRestored);
  EXPECT_EQ(observer.source, std::nullopt);

  tabstrip()->RemoveObserver(&observer);
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddToSplitInGroup) {
  // Create five tabs with two pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      4, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0p 1p 3 2s 4s", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs().length(),
      2u);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, AddToSplitInGroup_MultipleIndices) {
  for (bool use_grouped_tab_as_pivot : {true, false}) {
    // Create five tabs with two pinned.
    ASSERT_NO_FATAL_FAILURE(
        PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

    // Add tab at index 4 to a group.
    tabstrip()->AddToNewGroup({4});

    const std::vector<int> split_indices =
        use_grouped_tab_as_pivot ? std::vector{4, 2} : std::vector{2, 4};
    tabstrip()->AddToNewSplit(
        split_indices, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kExtensionsApi);

    const std::string expected_tab_strip =
        use_grouped_tab_as_pivot ? "0p 1p 3 2g0s 4g0s" : "0p 1p 2s 4s 3";
    EXPECT_EQ(expected_tab_strip,
              GetTabStripStateString(tabstrip(), /*annotate_groups=*/true));

    tabstrip()->CloseAllTabs();
    EXPECT_TRUE(tabstrip()->empty());
  }
}

TEST_F(TabStripModelTest, AddToSplitInPinned) {
  // Create five tabs with two pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, AddToSplitInPinned_MultipleIndices) {
  for (bool use_pinned_tab_as_pivot : {true, false}) {
    // Create five tabs with one pinned.
    ASSERT_NO_FATAL_FAILURE(
        PrepareTabstripForSelectionTest(tabstrip(), 5, 1, {2}));

    const std::vector<int> split_indices =
        use_pinned_tab_as_pivot ? std::vector{0, 1} : std::vector{1, 0};
    tabstrip()->AddToNewSplit(
        split_indices, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kExtensionsApi);

    const std::string expected_tab_strip =
        use_pinned_tab_as_pivot ? "0ps 1ps 2 3 4" : "0s 1s 2 3 4";
    EXPECT_EQ(use_pinned_tab_as_pivot, tabstrip()->IsTabPinned(0));
    EXPECT_EQ(use_pinned_tab_as_pivot, tabstrip()->IsTabPinned(1));
    EXPECT_EQ(expected_tab_strip, GetTabStripStateString(tabstrip()));

    tabstrip()->CloseAllTabs();
    EXPECT_TRUE(tabstrip()->empty());
  }
}

TEST_F(TabStripModelTest, AddToSplitInSelected) {
  // Create five tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0s 1s 2 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->active_index(), 0);
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(0));
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(1));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, AddToSplitBlocked) {
  // Create five tabs.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->SetTabBlocked(1, true);

  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0s 1s 2 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->active_index(), 0);
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(0));
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(1));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, UnsplitOperation) {
  // Create five tabs with two pinned.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ("active=0 anchor=0 selection=0 1",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  tabstrip()->RemoveSplit(split_tab_id);
  EXPECT_EQ("0p 3p 1p 2 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ("active=0 anchor=0 selection=0",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, MoveInsideSplitRemovesSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(tabstrip()->GetSplitData(split_tab_id)->ListTabs().size(), 2u);
  tabstrip()->MoveWebContentsAt(3, 1, false);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_tab_id));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, MoveFromSplitRemovesSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(tabstrip()->GetSplitData(split_tab_id)->ListTabs().size(), 2u);
  tabstrip()->MoveWebContentsAt(1, 3, false);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_tab_id));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, AddTabInsideSplitRemovesSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(tabstrip()->GetSplitData(split_tab_id)->ListTabs().size(), 2u);

  std::unique_ptr<WebContents> new_blank_contents = CreateWebContents();
  tabstrip()->InsertWebContentsAt(1, std::move(new_blank_contents),
                                  AddTabTypes::ADD_NONE);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_tab_id));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, RemoveSplitTabRemovesEntireSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(tabstrip()->GetSplitData(split_tab_id)->ListTabs().size(), 2u);

  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_tab_id));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, MoveGroupWithinSplitRemovesSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));

  tabstrip()->ActivateTabAt(
      3, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {4}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ(tabstrip()->GetSplitData(split_tab_id)->ListTabs().size(), 2u);
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->MoveGroupTo(group_id, 2);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_tab_id));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, AddToNewGroupRemovesPartialSplits) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {0}));

  // Create a split with tabs 0 and 1.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId retain_split = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Create a split with tabs 2 and 3.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId remove_split = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Add the entire first split, and part of the second split to a new group.
  // Expect only the second split to be removed.
  tabstrip()->AddToNewGroup({0, 1, 2});
  EXPECT_TRUE(tabstrip()->ContainsSplit(retain_split));
  EXPECT_FALSE(tabstrip()->ContainsSplit(remove_split));
}

TEST_F(TabStripModelTest, AddToExistingGroupRemovesPartialSplits) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 0, {0}));

  // Create an existing group with tab 5.
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({5});

  // Create a split with tabs 0 and 1.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId retain_split = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Create a split with tabs 2 and 3.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId remove_split = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Add the entire first split, and part of the second split to the existing
  // group. Expect only the second split to be removed.
  tabstrip()->AddToExistingGroup({0, 1, 2}, group);
  EXPECT_TRUE(tabstrip()->ContainsSplit(retain_split));
  EXPECT_FALSE(tabstrip()->ContainsSplit(remove_split));
}

TEST_F(TabStripModelTest, RemoveFromGroupRemovesPartialSplits) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {0}));

  // Add tabs 0 - 3 to a group.
  tabstrip()->AddToNewGroup({0, 1, 2, 3});

  // Create a split with tabs 0 and 1.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId retain_split = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Create a split with tabs 2 and 3.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  split_tabs::SplitTabId remove_split = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Remove the entire first split, and part of the second split. Expect only
  // the second split to be removed.
  tabstrip()->RemoveFromGroup({0, 1, 2});
  EXPECT_TRUE(tabstrip()->ContainsSplit(retain_split));
  EXPECT_FALSE(tabstrip()->ContainsSplit(remove_split));
}

TEST_F(TabStripModelTest, SplitLayoutTest) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(
      tabstrip()->GetSplitData(split_tab_id)->visual_data()->split_layout(),
      split_tabs::SplitTabLayout::kSideBySide);

  histogram_tester.ExpectUniqueSample(
      "TabStrip.SplitView.Created",
      split_tabs::SplitTabCreatedSource::kToolbarButton, 1);
  histogram_tester.ExpectUniqueSample(
      "TabStrip.SplitView.OrientationOnCreation",
      split_tabs::SplitTabLayout::kSideBySide, 1);
  histogram_tester.ExpectUniqueSample(
      "TabStrip.SplitView.ToolbarButton.OrientationOnCreation",
      split_tabs::SplitTabLayout::kSideBySide, 1);

  tabstrip()->UpdateSplitLayout(
      split_tab_id, split_tabs::SplitTabLayout::kStacked,
      split_tabs::SplitTabOrientationChangeSource::kToolbarButton);
  EXPECT_EQ(
      tabstrip()->GetSplitData(split_tab_id)->visual_data()->split_layout(),
      split_tabs::SplitTabLayout::kStacked);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "SplitViewOrientationChanged.ToolbarButton"));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, SplitRatioTest) {
  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(
      tabstrip()->GetSplitData(split_tab_id)->visual_data()->split_layout(),
      split_tabs::SplitTabLayout::kSideBySide);

  tabstrip()->UpdateSplitRatio(split_tab_id, 0.7);
  EXPECT_EQ(
      tabstrip()->GetSplitData(split_tab_id)->visual_data()->split_ratio(),
      0.7);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

class SplitTabVisualsObserver : public TabStripModelObserver {
 public:
  explicit SplitTabVisualsObserver(TabStripModel* model) : model_(model) {
    model_->AddObserver(this);
  }
  ~SplitTabVisualsObserver() override { model_->RemoveObserver(this); }

  void OnSplitTabChanged(const SplitTabChange& change) override {
    if (change.type == SplitTabChange::Type::kVisualsChanged) {
      is_intermediate_ = change.GetVisualsChange()->is_intermediate();
      reason_ = change.GetVisualsChange()->reason();
      call_count_++;
    }
  }

  std::optional<bool> is_intermediate() const { return is_intermediate_; }
  std::optional<SplitTabChange::SplitVisualChangeReason> reason() const {
    return reason_;
  }
  int call_count() const { return call_count_; }

  void Reset() {
    is_intermediate_.reset();
    reason_.reset();
    call_count_ = 0;
  }

 private:
  raw_ptr<TabStripModel> model_;
  std::optional<bool> is_intermediate_;
  std::optional<SplitTabChange::SplitVisualChangeReason> reason_;
  int call_count_ = 0;
};

TEST_F(TabStripModelTest, UpdateSplitRatioIntermediate) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  SplitTabVisualsObserver observer(tabstrip());

  // Test non-intermediate update (default).
  tabstrip()->UpdateSplitRatio(split_tab_id, 0.7);
  EXPECT_EQ(observer.call_count(), 1);
  EXPECT_FALSE(observer.is_intermediate().value_or(true));
  EXPECT_EQ(observer.reason().value(),
            SplitTabChange::SplitVisualChangeReason::kRatioUpdated);

  observer.Reset();

  // Test intermediate update.
  tabstrip()->UpdateSplitRatio(split_tab_id, 0.6, /*is_intermediate=*/true);
  EXPECT_EQ(observer.call_count(), 1);
  EXPECT_TRUE(observer.is_intermediate().value_or(false));
  EXPECT_EQ(observer.reason().value(),
            SplitTabChange::SplitVisualChangeReason::kRatioUpdated);

  observer.Reset();

  // Test explicit non-intermediate update.
  tabstrip()->UpdateSplitRatio(split_tab_id, 0.5, /*is_intermediate=*/false);
  EXPECT_EQ(observer.call_count(), 1);
  EXPECT_FALSE(observer.is_intermediate().value_or(true));
  EXPECT_EQ(observer.reason().value(),
            SplitTabChange::SplitVisualChangeReason::kRatioUpdated);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, ReplaceActiveTabInSplit) {
  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));

  tabstrip()->UpdateTabInSplit(tabstrip()->GetTabAtIndex(0)->GetHandle(),
                               tabstrip()->GetTabAtIndex(3)->GetHandle(),
                               split_tabs::SplitUpdateType::kReplace);
  EXPECT_EQ("2ps 3ps 1p 4", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, SwapActiveTabInSplit) {
  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));

  base::MockCallback<base::RepeatingCallback<void(tabs::TabInterface*)>>
      will_become_hiden_callback;
  EXPECT_CALL(will_become_hiden_callback, Run).Times(1);
  base::CallbackListSubscription subscription =
      tabstrip()->GetTabAtIndex(0)->RegisterWillBecomeHidden(
          will_become_hiden_callback.Get());

  tabstrip()->UpdateTabInSplit(tabstrip()->GetTabAtIndex(0)->GetHandle(),
                               tabstrip()->GetTabAtIndex(3)->GetHandle(),
                               split_tabs::SplitUpdateType::kSwap);
  EXPECT_EQ("2ps 3ps 1p 0 4", GetTabStripStateString(tabstrip()));
  testing::Mock::VerifyAndClearExpectations(&will_become_hiden_callback);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, SwapActiveTabInSplitWithOnlyTabInGroup) {
  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId update_group_id = tabstrip()->AddToNewGroup({3});

  tabstrip()->UpdateTabInSplit(tabstrip()->GetTabAtIndex(0)->GetHandle(),
                               tabstrip()->GetTabAtIndex(3)->GetHandle(),
                               split_tabs::SplitUpdateType::kSwap);
  EXPECT_EQ("2ps 3ps 1p 0 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), update_group_id);
  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, UpdateTabInSplitWithNullOrDetachedTabDoesNotCrash) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Calling UpdateTabInSplit with null handles or detached tabs should safely
  // no-op.
  tabstrip()->UpdateTabInSplit(tabs::TabHandle::Null(),
                               tabstrip()->GetTabAtIndex(3)->GetHandle(),
                               split_tabs::SplitUpdateType::kSwap);
  tabstrip()->UpdateTabInSplit(tabstrip()->GetTabAtIndex(0)->GetHandle(),
                               tabs::TabHandle::Null(),
                               split_tabs::SplitUpdateType::kSwap);
  tabstrip()->UpdateTabInSplit(tabs::TabHandle::Null(), tabs::TabHandle::Null(),
                               split_tabs::SplitUpdateType::kSwap);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ReverseTabsInSplit) {
  // Create five tabs with two pinned, select the last.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {2}));

  // Add tab at index 4 to a group.
  tabstrip()->AddToNewGroup({4});
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0ps 3ps 1p 2 4", GetTabStripStateString(tabstrip()));
  std::vector<tabs::TabInterface*> old_tabs =
      tabstrip()->GetSplitData(split_tab_id)->ListTabs();
  EXPECT_EQ(2ul, old_tabs.size());

  tabstrip()->ReverseTabsInSplit(split_tab_id);

  EXPECT_EQ("3ps 0ps 1p 2 4", GetTabStripStateString(tabstrip()));
  std::vector<tabs::TabInterface*> new_tabs =
      tabstrip()->GetSplitData(split_tab_id)->ListTabs();
  EXPECT_EQ(2ul, new_tabs.size());
  EXPECT_EQ(old_tabs[1], new_tabs[0]);
  EXPECT_EQ(old_tabs[0], new_tabs[1]);

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, ReverseAndReplaceTabsInSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {1}));

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_EQ("0 1s 2s", GetTabStripStateString(tabstrip()));

  tabstrip()->ReverseTabsInSplit(split_tab_id);
  EXPECT_EQ("0 2s 1s", GetTabStripStateString(tabstrip()));

  tabstrip()->UpdateTabInSplit(tabstrip()->GetTabAtIndex(1)->GetHandle(),
                               tabstrip()->GetTabAtIndex(0)->GetHandle(),
                               split_tabs::SplitUpdateType::kReplace);
  EXPECT_EQ("0s 1s", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests IsContextMenuCommandEnabled and ExecuteContextMenuCommand with
// CommandToggleGrouped.
TEST_F(TabStripModelTest, CommandToggleGrouped) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  // Create three tabs, select the first two, and add the first to a group.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0, 1}));
  tab_groups::TabGroupId original_group = tabstrip()->AddToNewGroup({0});
  ASSERT_TRUE(tabstrip()->GetTabGroupForTab(0).has_value());

  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandToggleGrouped));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandToggleGrouped));
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(2), TabStripModel::CommandToggleGrouped));

  // Execute CommandToggleGrouped once. Expect both tabs to be in a new group,
  // since they weren't already in the same group.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleGrouped);
  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), tabstrip()->GetTabGroupForTab(1));
  EXPECT_NE(tabstrip()->GetTabGroupForTab(0), original_group);

  // Only the active tab will remain selected when adding multiple tabs to a
  // group; all selected tabs continue to be selected when removing multiple
  // tabs from a group.
  tabstrip()->SelectTabAt(1);

  // Execute CommandToggleGrouped again. Expect both tabs to be ungrouped, since
  // they were in the same group.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleGrouped);
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(1).has_value());

  // Execute CommandToggleGrouped again. Expect both tabs to be grouped again.
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleGrouped);
  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), tabstrip()->GetTabGroupForTab(1));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests the following context menu commands:
//  - Close Tab
//  - Close Other Tabs
//  - Close Tabs To Right
TEST_F(TabStripModelTest, TestContextMenuCloseCommands) {
  std::unique_ptr<WebContents> opener = CreateWebContents();
  WebContents* raw_opener = opener.get();
  tabstrip()->AppendWebContents(std::move(opener), true);

  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  std::unique_ptr<WebContents> contents3 = CreateWebContents();

  InsertWebContentses(tabstrip(), std::move(contents1), std::move(contents2),
                      std::move(contents3));
  EXPECT_EQ(0, tabstrip()->active_index());

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(2),
                                        TabStripModel::CommandCloseTab);
  EXPECT_EQ(3, tabstrip()->count());

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandCloseTabsToRight);
  EXPECT_EQ(1, tabstrip()->count());
  EXPECT_EQ(raw_opener, tabstrip()->GetActiveWebContents());

  std::unique_ptr<WebContents> dummy = CreateWebContents();
  WebContents* raw_dummy = dummy.get();
  tabstrip()->AppendWebContents(std::move(dummy), false);

  contents1 = CreateWebContents();
  contents2 = CreateWebContents();
  contents3 = CreateWebContents();
  InsertWebContentses(tabstrip(), std::move(contents1), std::move(contents2),
                      std::move(contents3));
  EXPECT_EQ(5, tabstrip()->count());

  int dummy_index = tabstrip()->count() - 1;
  tabstrip()->ActivateTabAt(
      dummy_index, TabStripUserGestureDetails(
                       TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(raw_dummy, tabstrip()->GetActiveWebContents());

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(dummy_index),
                                        TabStripModel::CommandCloseOtherTabs);
  EXPECT_EQ(1, tabstrip()->count());
  EXPECT_EQ(raw_dummy, tabstrip()->GetActiveWebContents());

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

TEST_F(TabStripModelTest, HasTabsClosedByCommand) {
  const auto has = [this](int index, TabStripModel::ContextMenuCommand id) {
    return tabstrip()->HasTabsClosedByCommand(
        tabstrip()->GetTabAtIndex(index)->GetHandle(), id);
  };

  // A single tab: neither command closes anything.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  EXPECT_FALSE(has(0, TabStripModel::CommandCloseTabsToRight));
  EXPECT_FALSE(has(0, TabStripModel::CommandCloseOtherTabs));

  for (int i = 1; i < 5; ++i) {
    tabstrip()->AppendWebContents(CreateWebContents(), true);
  }

  EXPECT_TRUE(has(0, TabStripModel::CommandCloseTabsToRight));
  EXPECT_TRUE(has(3, TabStripModel::CommandCloseTabsToRight));
  // Nothing to the right of the last tab.
  EXPECT_FALSE(has(4, TabStripModel::CommandCloseTabsToRight));

  EXPECT_TRUE(has(0, TabStripModel::CommandCloseOtherTabs));
  EXPECT_TRUE(has(4, TabStripModel::CommandCloseOtherTabs));

  // Pin the first two tabs. Pinned tabs aren't closed by the close other
  // commands.
  tabstrip()->SetTabPinned(0, true);
  tabstrip()->SetTabPinned(1, true);

  EXPECT_TRUE(has(0, TabStripModel::CommandCloseTabsToRight));
  EXPECT_TRUE(has(4, TabStripModel::CommandCloseOtherTabs));

  // With every other tab pinned, closing the other tabs from the last one
  // closes nothing, while closing to the right of a pinned tab still does.
  tabstrip()->SetTabPinned(2, true);
  tabstrip()->SetTabPinned(3, true);

  EXPECT_FALSE(has(4, TabStripModel::CommandCloseOtherTabs));
  EXPECT_FALSE(has(4, TabStripModel::CommandCloseTabsToRight));
  EXPECT_TRUE(has(0, TabStripModel::CommandCloseTabsToRight));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());

  EXPECT_FALSE(tabstrip()->HasTabsClosedByCommand(
      tabs::TabHandle::Null(), TabStripModel::CommandCloseTabsToRight));
  EXPECT_FALSE(tabstrip()->HasTabsClosedByCommand(
      tabs::TabHandle::Null(), TabStripModel::CommandCloseOtherTabs));
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabs::TabHandle::Null(), TabStripModel::CommandCloseTab));
  tabstrip()->ExecuteContextMenuCommand(tabs::TabHandle::Null(),
                                        TabStripModel::CommandCloseTab);
}

TEST_F(TabStripModelTest, GetCommonGroupForTabs) {
  // Empty vector returns nullopt.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({}), std::nullopt);

  // Vector with null handle returns nullopt without crashing.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tabs::TabHandle::Null()}),
            std::nullopt);

  // Append four tabs.
  for (int i = 0; i < 4; ++i) {
    tabstrip()->AppendWebContents(CreateWebContents(), true);
  }
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();

  // Ungrouped tabs return nullopt.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tab1}), std::nullopt);

  // Group tab0 and tab1 together.
  tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({0, 1});
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0}), group1);
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tab1}), group1);

  // Group tab2 into a distinct group.
  tab_groups::TabGroupId group2 = tabstrip()->AddToNewGroup({2});
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab2}), group2);

  // Tabs from different groups return nullopt.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tab2}), std::nullopt);
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tab1, tab2}),
            std::nullopt);

  // Mixture of grouped and ungrouped tabs returns nullopt.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tab3}), std::nullopt);

  // Vector with a valid tab and a null handle returns nullopt.
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, tabs::TabHandle::Null()}),
            std::nullopt);

  // Tabs belonging to a different TabStripModel return nullopt.
  TestTabStripModelDelegate other_delegate;
  TabStripModel other_model(&other_delegate, profile());
  other_model.AppendWebContents(CreateWebContents(), true);
  other_model.AddToNewGroup({0});
  tabs::TabHandle other_tab = other_model.GetTabAtIndex(0)->GetHandle();
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({other_tab}), std::nullopt);
  EXPECT_EQ(tabstrip()->GetCommonGroupForTabs({tab0, other_tab}), std::nullopt);
  other_model.CloseAllTabs();

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AreAllUngrouped) {
  // Empty vector returns false.
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({}));

  // Append three tabs (all initially ungrouped).
  for (int i = 0; i < 3; ++i) {
    tabstrip()->AppendWebContents(CreateWebContents(), true);
  }
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();

  // All ungrouped tabs return true.
  EXPECT_TRUE(tabstrip()->AreAllUngrouped({tab0}));
  EXPECT_TRUE(tabstrip()->AreAllUngrouped({tab0, tab1, tab2}));

  // Group tab0.
  tabstrip()->AddToNewGroup({0});

  // Since tab0 is grouped, sets containing tab0 return false.
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tab0}));
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tab0, tab1}));
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tab0, tab1, tab2}));

  // The remaining ungrouped tabs still return true.
  EXPECT_TRUE(tabstrip()->AreAllUngrouped({tab1, tab2}));

  // Vector with null handle or tab from a different TabStripModel returns
  // false.
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tabs::TabHandle::Null()}));
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tab1, tabs::TabHandle::Null()}));

  TestTabStripModelDelegate other_delegate;
  TabStripModel other_model(&other_delegate, profile());
  other_model.AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle other_tab = other_model.GetTabAtIndex(0)->GetHandle();
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({other_tab}));
  EXPECT_FALSE(tabstrip()->AreAllUngrouped({tab1, other_tab}));
  other_model.CloseAllTabs();

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, WillContextMenuPin) {
  EXPECT_FALSE(tabstrip()->WillContextMenuPin(tabs::TabHandle::Null()));

  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  // Unpinned tab: will pin.
  EXPECT_TRUE(tabstrip()->WillContextMenuPin(tab0));

  tabstrip()->SetTabPinned(0, true);
  // Pinned tab: will unpin (so WillContextMenuPin returns false).
  EXPECT_FALSE(tabstrip()->WillContextMenuPin(tab0));

  // Add a second (unpinned) tab and select both tabs.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  // Mixed selection (tab0 pinned, tab1 unpinned): will pin all selected tabs.
  EXPECT_TRUE(tabstrip()->WillContextMenuPin(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuPin(tab1));

  // Pin tab1 as well so all selected tabs are pinned: will unpin.
  tabstrip()->SetTabPinned(1, true);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_FALSE(tabstrip()->WillContextMenuPin(tab0));
  EXPECT_FALSE(tabstrip()->WillContextMenuPin(tab1));

  // Unpin both tabs so all selected tabs are unpinned: will pin.
  tabstrip()->SetTabPinned(0, false);
  tabstrip()->SetTabPinned(1, false);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_TRUE(tabstrip()->WillContextMenuPin(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuPin(tab1));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, WillContextMenuGroup) {
  EXPECT_FALSE(tabstrip()->WillContextMenuGroup(tabs::TabHandle::Null()));

  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  // Ungrouped tab: will group.
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab0));

  tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({0});
  // Grouped tab: will ungroup (so WillContextMenuGroup returns false).
  EXPECT_FALSE(tabstrip()->WillContextMenuGroup(tab0));

  // Add a second (ungrouped) tab and select both tabs.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  // Mixed selection (tab0 grouped, tab1 ungrouped): will group.
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab1));

  // Put tab1 into a different group while both are selected: will group into a
  // single group.
  tabstrip()->AddToNewGroup({1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab1));

  // Move tab1 into group1 so all selected tabs share the same group: will
  // ungroup.
  tabstrip()->AddToExistingGroup({1}, group1);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_FALSE(tabstrip()->WillContextMenuGroup(tab0));
  EXPECT_FALSE(tabstrip()->WillContextMenuGroup(tab1));

  // Remove both from group so all selected tabs are ungrouped: will group.
  tabstrip()->RemoveFromGroup({0, 1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab1));

  // Put both tabs into an ephemeral group: will still group into a real group.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});
  tabstrip()->EnterFocusMode({0, 1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab0));
  EXPECT_TRUE(tabstrip()->WillContextMenuGroup(tab1));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, GetSortedIndicesForTabs) {
  EXPECT_TRUE(tabstrip()->GetSortedIndicesForTabs({}).empty());
  EXPECT_TRUE(
      tabstrip()->GetSortedIndicesForTabs({tabs::TabHandle::Null()}).empty());

  for (int i = 0; i < 4; ++i) {
    tabstrip()->AppendWebContents(CreateWebContents(), true);
  }
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();

  EXPECT_EQ(tabstrip()->GetSortedIndicesForTabs({tab3, tab0, tab1}),
            std::vector<int>({0, 1, 3}));
  EXPECT_EQ(
      tabstrip()->GetSortedIndicesForTabs({tab1, tabs::TabHandle::Null()}),
      std::vector<int>({1}));

  tabstrip()->CloseAllTabs();
}

// Tests whether or not WebContentses are inserted in the correct position
// using this "smart" function with a simulated middle click action on a series
// of links on the home page.
TEST_F(TabStripModelTest, AddWebContents_MiddleClickLinksAndClose) {
  // Open the Home Page.
  std::unique_ptr<WebContents> homepage_contents = CreateWebContents();
  WebContents* raw_homepage_contents = homepage_contents.get();
  tabstrip()->AddWebContents(std::move(homepage_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Open some other tab, by user typing.
  std::unique_ptr<WebContents> typed_page_contents = CreateWebContents();
  WebContents* raw_typed_page_contents = typed_page_contents.get();
  tabstrip()->AddWebContents(std::move(typed_page_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(2, tabstrip()->count());

  // Re-select the home page.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a bunch of tabs by simulating middle clicking on links on the home
  // page.
  std::unique_ptr<WebContents> middle_click_contents1 = CreateWebContents();
  WebContents* raw_middle_click_contents1 = middle_click_contents1.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents1), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> middle_click_contents2 = CreateWebContents();
  WebContents* raw_middle_click_contents2 = middle_click_contents2.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents2), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> middle_click_contents3 = CreateWebContents();
  WebContents* raw_middle_click_contents3 = middle_click_contents3.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents3), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  EXPECT_EQ(5, tabstrip()->count());

  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_middle_click_contents1, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_middle_click_contents2, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_middle_click_contents3, tabstrip()->GetWebContentsAt(3));
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetWebContentsAt(4));

  // Select a tab in the middle of the tabs opened from the home page and start
  // closing them. Each WebContents should be closed, right to left. This test
  // is constructed to start at the middle WebContents in the tree to make sure
  // the cursor wraps around to the first WebContents in the tree before
  // closing the opener or any other WebContents.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_middle_click_contents3, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_middle_click_contents1, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetActiveWebContents());

  EXPECT_EQ(1, tabstrip()->count());

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests whether or not a WebContents created by a left click on a link
// that opens a new tab is inserted correctly adjacent to the tab that spawned
// it.
TEST_F(TabStripModelTest, AddWebContents_LeftClickPopup) {
  // Open the Home Page.
  std::unique_ptr<WebContents> homepage_contents = CreateWebContents();
  WebContents* raw_homepage_contents = homepage_contents.get();
  tabstrip()->AddWebContents(std::move(homepage_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Open some other tab, by user typing.
  std::unique_ptr<WebContents> typed_page_contents = CreateWebContents();
  WebContents* raw_typed_page_contents = typed_page_contents.get();
  tabstrip()->AddWebContents(std::move(typed_page_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(2, tabstrip()->count());

  // Re-select the home page.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a tab by simulating a left click on a link that opens in a new tab.
  std::unique_ptr<WebContents> left_click_contents = CreateWebContents();
  WebContents* raw_left_click_contents = left_click_contents.get();
  tabstrip()->AddWebContents(std::move(left_click_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_ACTIVE);

  // Verify the state meets our expectations.
  EXPECT_EQ(3, tabstrip()->count());
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_left_click_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetWebContentsAt(2));

  // The newly created tab should be selected.
  EXPECT_EQ(raw_left_click_contents, tabstrip()->GetActiveWebContents());

  // After closing the selected tab, the selection should move to the left, to
  // the opener.
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetActiveWebContents());

  EXPECT_EQ(2, tabstrip()->count());

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests whether or not new tabs that should split context (typed pages,
// generated urls, also blank tabs) open at the end of the tabstrip instead of
// in the middle.
TEST_F(TabStripModelTest, AddWebContents_CreateNewBlankTab) {
  // Open the Home Page.
  std::unique_ptr<WebContents> homepage_contents = CreateWebContents();
  WebContents* raw_homepage_contents = homepage_contents.get();
  tabstrip()->AddWebContents(std::move(homepage_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Open some other tab, by user typing.
  std::unique_ptr<WebContents> typed_page_contents = CreateWebContents();
  WebContents* raw_typed_page_contents = typed_page_contents.get();
  tabstrip()->AddWebContents(std::move(typed_page_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(2, tabstrip()->count());

  // Re-select the home page.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a new blank tab in the foreground.
  std::unique_ptr<WebContents> new_blank_contents = CreateWebContents();
  WebContents* raw_new_blank_contents = new_blank_contents.get();
  tabstrip()->AddWebContents(std::move(new_blank_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // Verify the state of the tabstrip()->
  EXPECT_EQ(3, tabstrip()->count());
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_new_blank_contents, tabstrip()->GetWebContentsAt(2));

  // Now open a couple more blank tabs in the background.
  std::unique_ptr<WebContents> background_blank_contents1 = CreateWebContents();
  WebContents* raw_background_blank_contents1 =
      background_blank_contents1.get();
  tabstrip()->AddWebContents(std::move(background_blank_contents1), -1,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> background_blank_contents2 = CreateWebContents();
  WebContents* raw_background_blank_contents2 =
      background_blank_contents2.get();
  tabstrip()->AddWebContents(std::move(background_blank_contents2), -1,
                             ui::PAGE_TRANSITION_GENERATED,
                             AddTabTypes::ADD_NONE);
  EXPECT_EQ(5, tabstrip()->count());
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_new_blank_contents, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_background_blank_contents1, tabstrip()->GetWebContentsAt(3));
  EXPECT_EQ(raw_background_blank_contents2, tabstrip()->GetWebContentsAt(4));

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests whether opener state is correctly forgotten when the user switches
// context.
TEST_F(TabStripModelTest, AddWebContents_ForgetOpeners) {
  // Open the home page.
  std::unique_ptr<WebContents> homepage_contents = CreateWebContents();
  WebContents* raw_homepage_contents = homepage_contents.get();
  tabstrip()->AddWebContents(std::move(homepage_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Open a blank new tab.
  std::unique_ptr<WebContents> typed_page_contents = CreateWebContents();
  WebContents* raw_typed_page_contents = typed_page_contents.get();
  tabstrip()->AddWebContents(std::move(typed_page_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(2, tabstrip()->count());

  // Re-select the first tab (home page).
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a bunch of tabs by simulating middle clicking on links on the home
  // page.
  std::unique_ptr<WebContents> middle_click_contents1 = CreateWebContents();
  WebContents* raw_middle_click_contents1 = middle_click_contents1.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents1), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> middle_click_contents2 = CreateWebContents();
  WebContents* raw_middle_click_contents2 = middle_click_contents2.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents2), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> middle_click_contents3 = CreateWebContents();
  WebContents* raw_middle_click_contents3 = middle_click_contents3.get();
  tabstrip()->AddWebContents(std::move(middle_click_contents3), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  // Break out of the context by selecting a tab in a different context.
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetWebContentsAt(4));
  tabstrip()->SelectLastTab();
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetActiveWebContents());

  // Step back into the context by selecting a tab inside it.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(raw_middle_click_contents2, tabstrip()->GetActiveWebContents());

  // Now test that closing tabs selects to the right until there are no more,
  // then to the left, as if there were no context (context has been
  // successfully forgotten).
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_middle_click_contents3, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_typed_page_contents, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_middle_click_contents1, tabstrip()->GetActiveWebContents());
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(raw_homepage_contents, tabstrip()->GetActiveWebContents());

  EXPECT_EQ(1, tabstrip()->count());

  tabstrip()->CloseAllTabs();
  EXPECT_TRUE(tabstrip()->empty());
}

// Tests whether or not a WebContents in a new tab belongs in the same tab
// group as its opener.
TEST_F(TabStripModelTest, AddWebContents_LinkOpensInSameGroupAsOpener) {
  // Open the home page and add the tab to a group.
  std::unique_ptr<WebContents> homepage_contents = CreateWebContents();
  tabstrip()->AddWebContents(std::move(homepage_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);
  ASSERT_EQ(1, tabstrip()->count());
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0});
  ASSERT_EQ(tabstrip()->GetTabGroupForTab(0), group_id);
  ASSERT_EQ(observer()->group_update(group_id).contents_update_count, 1);

  // Open a tab by simulating a link that opens in a new tab.
  std::unique_ptr<WebContents> contents = CreateWebContents();
  tabstrip()->AddWebContents(std::move(contents), -1, ui::PAGE_TRANSITION_LINK,
                             AddTabTypes::ADD_ACTIVE);
  EXPECT_EQ(2, tabstrip()->count());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);

  // There should have been a separate notification for the tab being grouped.
  EXPECT_EQ(observer()->group_update(group_id).contents_update_count, 2);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}

// Tests that a inserting a new ungrouped tab between two tabs in the same group
// will add that new tab to the group.
TEST_F(TabStripModelTest, AddWebContents_UngroupedTabDoesNotBreakContinuity) {
  // Open two tabs and add them to a tab group.
  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  tabstrip()->AddWebContents(std::move(contents1), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  tabstrip()->AddWebContents(std::move(contents2), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);
  ASSERT_EQ(2, tabstrip()->count());
  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});
  ASSERT_EQ(tabstrip()->GetTabGroupForTab(0), group_id);
  ASSERT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);

  // Open a new tab between the two tabs in a group and ensure the new tab is
  // also in the group.
  std::unique_ptr<WebContents> contents = CreateWebContents();
  WebContents* raw_contents = contents.get();
  tabstrip()->AddWebContents(
      std::move(contents), 1, ui::PAGE_TRANSITION_FIRST,
      AddTabTypes::ADD_ACTIVE | AddTabTypes::ADD_FORCE_INDEX);
  EXPECT_EQ(3, tabstrip()->count());
  ASSERT_EQ(1, tabstrip()->GetIndexOfWebContents(raw_contents));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);

  tabstrip()->CloseAllTabs();
  ASSERT_TRUE(tabstrip()->empty());
}
// Added for http://b/issue?id=958960
TEST_F(TabStripModelTest, AppendContentsReselectionTest) {
  // Open the Home Page.
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Open some other tab, by user typing.
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_NONE);

  // The selected tab should still be the first.
  EXPECT_EQ(0, tabstrip()->active_index());

  // Now simulate a link click that opens a new tab (by virtue of target=_blank)
  // and make sure the correct tab gets selected when the new tab is closed.
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  EXPECT_EQ(2, tabstrip()->active_index());
  int previous_tab_count = tabstrip()->count();
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(previous_tab_count - 1, tabstrip()->count());
  EXPECT_EQ(0, tabstrip()->active_index());

  // Clean up after ourselves.
  tabstrip()->CloseAllTabs();
}

// Added for http://b/issue?id=1027661
TEST_F(TabStripModelTest, ReselectionConsidersChildrenTest) {
  // Open page A
  std::unique_ptr<WebContents> page_a_contents = CreateWebContents();
  WebContents* raw_page_a_contents = page_a_contents.get();
  tabstrip()->AddWebContents(std::move(page_a_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  // Simulate middle click to open page A.A and A.B
  std::unique_ptr<WebContents> page_a_a_contents = CreateWebContents();
  WebContents* raw_page_a_a_contents = page_a_a_contents.get();
  tabstrip()->AddWebContents(std::move(page_a_a_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  std::unique_ptr<WebContents> page_a_b_contents = CreateWebContents();
  WebContents* raw_page_a_b_contents = page_a_b_contents.get();
  tabstrip()->AddWebContents(std::move(page_a_b_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  // Select page A.A
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(raw_page_a_a_contents, tabstrip()->GetActiveWebContents());

  // Simulate a middle click to open page A.A.A
  std::unique_ptr<WebContents> page_a_a_a_contents = CreateWebContents();
  WebContents* raw_page_a_a_a_contents = page_a_a_a_contents.get();
  tabstrip()->AddWebContents(std::move(page_a_a_a_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  EXPECT_EQ(raw_page_a_a_a_contents, tabstrip()->GetWebContentsAt(2));

  // Close page A.A
  tabstrip()->CloseWebContentsAt(tabstrip()->active_index(),
                                 TabCloseTypes::CLOSE_NONE);

  // Page A.A.A should be selected, NOT A.B
  EXPECT_EQ(raw_page_a_a_a_contents, tabstrip()->GetActiveWebContents());

  // Close page A.A.A
  tabstrip()->CloseWebContentsAt(tabstrip()->active_index(),
                                 TabCloseTypes::CLOSE_NONE);

  // Page A.B should be selected
  EXPECT_EQ(raw_page_a_b_contents, tabstrip()->GetActiveWebContents());

  // Close page A.B
  tabstrip()->CloseWebContentsAt(tabstrip()->active_index(),
                                 TabCloseTypes::CLOSE_NONE);

  // Page A should be selected
  EXPECT_EQ(raw_page_a_contents, tabstrip()->GetActiveWebContents());

  // Clean up.
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, NewTabAtEndOfStripInheritsOpener) {
  // Open page A
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE);

  // Open pages B, C and D in the background from links on page A...
  for (int i = 0; i < 3; ++i) {
    tabstrip()->AddWebContents(CreateWebContents(), -1,
                               ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  }

  // Switch to page B's tab.
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a New Tab at the end of the strip (simulate Ctrl+T)
  std::unique_ptr<WebContents> new_contents = CreateWebContents();
  WebContents* raw_new_contents = new_contents.get();
  tabstrip()->AddWebContents(std::move(new_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(4, tabstrip()->GetIndexOfWebContents(raw_new_contents));
  EXPECT_EQ(4, tabstrip()->active_index());

  // Close the New Tab that was just opened. We should be returned to page B's
  // Tab...
  tabstrip()->CloseWebContentsAt(4, TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(1, tabstrip()->active_index());

  // Open a non-New Tab tab at the end of the strip, with a TYPED transition.
  // This is like typing a URL in the address bar and pressing Alt+Enter. The
  // behavior should be the same as above.
  std::unique_ptr<WebContents> page_e_contents = CreateWebContents();
  WebContents* raw_page_e_contents = page_e_contents.get();
  tabstrip()->AddWebContents(std::move(page_e_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(4, tabstrip()->GetIndexOfWebContents(raw_page_e_contents));
  EXPECT_EQ(4, tabstrip()->active_index());

  // Close the Tab. Selection should shift back to page B's Tab.
  tabstrip()->CloseWebContentsAt(4, TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(1, tabstrip()->active_index());

  // Open a non-New Tab tab at the end of the strip, with some other
  // transition. This is like right clicking on a bookmark and choosing "Open
  // in New Tab". No opener relationship should be preserved between this Tab
  // and the one that was active when the gesture was performed.
  std::unique_ptr<WebContents> page_f_contents = CreateWebContents();
  WebContents* raw_page_f_contents = page_f_contents.get();
  tabstrip()->AddWebContents(std::move(page_f_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_BOOKMARK,
                             AddTabTypes::ADD_ACTIVE);

  EXPECT_EQ(4, tabstrip()->GetIndexOfWebContents(raw_page_f_contents));
  EXPECT_EQ(4, tabstrip()->active_index());

  // Close the Tab. The next-adjacent should be selected.
  tabstrip()->CloseWebContentsAt(4, TabCloseTypes::CLOSE_NONE);

  EXPECT_EQ(3, tabstrip()->active_index());

  // Clean up.
  tabstrip()->CloseAllTabs();
}

// A test of navigations in a tab that is part of a tree of openers from some
// parent tab. If the navigations are link clicks, the opener relationships of
// the tab. If they are of any other type, they are not preserved.
TEST_F(TabStripModelTest, NavigationForgetsOpeners) {
  // Open page A
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE);

  // Open pages B, C and D in the background from links on page A...
  std::unique_ptr<WebContents> page_c_contents = CreateWebContents();
  WebContents* raw_page_c_contents = page_c_contents.get();
  std::unique_ptr<WebContents> page_d_contents = CreateWebContents();
  WebContents* raw_page_d_contents = page_d_contents.get();
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_LINK,
                             AddTabTypes::ADD_NONE);
  tabstrip()->AddWebContents(std::move(page_c_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  tabstrip()->AddWebContents(std::move(page_d_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  // Open page E in a different opener tree from page A.
  std::unique_ptr<WebContents> page_e_contents = CreateWebContents();
  WebContents* raw_page_e_contents = page_e_contents.get();
  tabstrip()->AddWebContents(std::move(page_e_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_NONE);

  // Tell the TabStripModel that we are navigating page D via a link click.
  tabstrip()->ActivateTabAt(
      3, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->TabNavigating(raw_page_d_contents, ui::PAGE_TRANSITION_LINK);

  // Close page D, page C should be selected. (part of same opener tree).
  tabstrip()->CloseWebContentsAt(3, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(2, tabstrip()->active_index());

  // Tell the TabStripModel that we are navigating in page C via a bookmark.
  tabstrip()->TabNavigating(raw_page_c_contents,
                            ui::PAGE_TRANSITION_AUTO_BOOKMARK);

  // Close page C, page E should be selected. (C is no longer part of the
  // A-B-C-D tree, selection moves to the right).
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(raw_page_e_contents,
            tabstrip()->GetWebContentsAt(tabstrip()->active_index()));

  tabstrip()->CloseAllTabs();
}

// A test for the "quick look" use case where the user can open a new tab at the
// end of the tab strip, do one search, and then close the tab to get back to
// where they were.
TEST_F(TabStripModelTest, NavigationForgettingDoesntAffectNewTab) {
  // Open a tab and several tabs from it, then select one of the tabs that was
  // opened.
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE);

  std::unique_ptr<WebContents> page_c_contents = CreateWebContents();
  WebContents* raw_page_c_contents = page_c_contents.get();
  std::unique_ptr<WebContents> page_d_contents = CreateWebContents();
  WebContents* raw_page_d_contents = page_d_contents.get();
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_LINK,
                             AddTabTypes::ADD_NONE);
  tabstrip()->AddWebContents(std::move(page_c_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  tabstrip()->AddWebContents(std::move(page_d_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // TEST 1: A tab in the middle of a bunch of tabs is active and the user opens
  // a new tab at the end of the tabstrip()-> Closing that new tab will select
  // the tab that they were last on.

  // Open a new tab at the end of the TabStrip.
  std::unique_ptr<WebContents> new_tab_contents = CreateWebContents();
  WebContents* raw_new_tab_contents = new_tab_contents.get();
  content::WebContentsTester::For(raw_new_tab_contents)
      ->NavigateAndCommit(GURL("chrome://newtab"));
  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // The opener should still be remembered after one navigation.
  content::NavigationSimulator::CreateBrowserInitiated(
      GURL("http://example.com"), raw_new_tab_contents)
      ->Start();
  tabstrip()->TabNavigating(raw_new_tab_contents, ui::PAGE_TRANSITION_TYPED);

  // At this point, if we close this tab the last selected one should be
  // re-selected.
  tabstrip()->CloseWebContentsAt(tabstrip()->count() - 1,
                                 TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(raw_page_c_contents,
            tabstrip()->GetWebContentsAt(tabstrip()->active_index()));

  // TEST 2: As above, but the user selects another tab in the strip and thus
  // that new tab's opener relationship is forgotten.

  // Open a new tab again.
  tabstrip()->AddWebContents(CreateWebContents(), -1, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // Now select the first tab.
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Now select the last tab.
  tabstrip()->ActivateTabAt(
      tabstrip()->count() - 1,
      TabStripUserGestureDetails(
          TabStripUserGestureDetails::GestureType::kOther));

  // Now close the last tab. The next adjacent should be selected.
  tabstrip()->CloseWebContentsAt(tabstrip()->count() - 1,
                                 TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(raw_page_d_contents,
            tabstrip()->GetWebContentsAt(tabstrip()->active_index()));

  // TEST 3: As above, but the user does multiple navigations and thus the tab's
  // opener relationship is forgotten.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open a new tab but navigate away from the new tab page.
  new_tab_contents = CreateWebContents();
  raw_new_tab_contents = new_tab_contents.get();
  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);
  content::WebContentsTester::For(raw_new_tab_contents)
      ->NavigateAndCommit(GURL("http://example.org"));

  // Do another navigation. The opener should be forgotten.
  content::NavigationSimulator::CreateBrowserInitiated(
      GURL("http://example.com"), raw_new_tab_contents)
      ->Start();
  tabstrip()->TabNavigating(raw_new_tab_contents, ui::PAGE_TRANSITION_TYPED);

  // Close the tab. The next adjacent should be selected.
  tabstrip()->CloseWebContentsAt(tabstrip()->count() - 1,
                                 TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(raw_page_d_contents,
            tabstrip()->GetWebContentsAt(tabstrip()->active_index()));

  tabstrip()->CloseAllTabs();
}

namespace {

class UnloadListenerTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  UnloadListenerTabStripModelDelegate() = default;
  UnloadListenerTabStripModelDelegate(
      const UnloadListenerTabStripModelDelegate&) = delete;
  UnloadListenerTabStripModelDelegate& operator=(
      const UnloadListenerTabStripModelDelegate&) = delete;
  ~UnloadListenerTabStripModelDelegate() override = default;

  void set_run_unload_listener(bool value) { run_unload_ = value; }
  void set_should_run_unload_listener(bool value) {
    should_run_unload_ = value;
  }

  bool ShouldRunUnloadListenerBeforeClosing(WebContents* contents) override {
    return should_run_unload_;
  }

  bool RunUnloadListenerBeforeClosing(WebContents* contents) override {
    return run_unload_;
  }

 private:
  // Whether to report that we need to run an unload listener before closing.
  bool should_run_unload_ = false;
  bool run_unload_ = false;
};

}  // namespace

// Tests that fast shutdown is attempted appropriately.
TEST_F(TabStripModelTest, FastShutdown) {
  UnloadListenerTabStripModelDelegate delegate;
  TabStripModel tabstrip(&delegate, profile());
  MockTabStripModelObserver observer;
  tabstrip.AddObserver(&observer);

  EXPECT_TRUE(tabstrip.empty());

  // Make sure fast shutdown is attempted when tabs that share a RPH are shut
  // down.
  {
    std::unique_ptr<WebContents> contents1 = CreateWebContents();
    WebContents* raw_contents1 = contents1.get();
    std::unique_ptr<WebContents> contents2 =
        CreateWebContentsWithSharedRPH(contents1.get());

    SetID(contents1.get(), 1);
    SetID(contents2.get(), 2);

    tabstrip.AppendWebContents(std::move(contents1), true);
    tabstrip.AppendWebContents(std::move(contents2), true);

    // Turn on the fake unload listener so the tabs don't actually get shut
    // down when we call CloseAllTabs()---we need to be able to check that
    // fast shutdown was attempted.
    delegate.set_run_unload_listener(true);
    tabstrip.CloseAllTabs();
    // On a mock RPH this checks whether we *attempted* fast shutdown.
    // A real RPH would reject our attempt since there is an unload handler.
    EXPECT_TRUE(raw_contents1->GetPrimaryMainFrame()
                    ->GetProcess()
                    ->FastShutdownStarted());
    EXPECT_EQ(2, tabstrip.count());

    delegate.set_run_unload_listener(false);
    observer.ClearStates();
    tabstrip.CloseAllTabs();
    EXPECT_TRUE(tabstrip.empty());
  }

  // Make sure fast shutdown is not attempted when only some tabs that share a
  // RPH are shut down.
  {
    std::unique_ptr<WebContents> contents1 = CreateWebContents();
    WebContents* raw_contents1 = contents1.get();
    std::unique_ptr<WebContents> contents2 =
        CreateWebContentsWithSharedRPH(contents1.get());

    SetID(contents1.get(), 1);
    SetID(contents2.get(), 2);

    tabstrip.AppendWebContents(std::move(contents1), true);
    tabstrip.AppendWebContents(std::move(contents2), true);

    tabstrip.CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
    EXPECT_FALSE(raw_contents1->GetPrimaryMainFrame()
                     ->GetProcess()
                     ->FastShutdownStarted());
    EXPECT_EQ(1, tabstrip.count());

    tabstrip.CloseAllTabs();
    EXPECT_TRUE(tabstrip.empty());
  }
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(TabStripModelTest, FastShutdownOnSessionEnd) {
  for (browser_shutdown::ShutdownType type :
       {browser_shutdown::ShutdownType::kEndSession,
        browser_shutdown::ShutdownType::kBrowserExit}) {
    UnloadListenerTabStripModelDelegate delegate;
    TabStripModel tabstrip(&delegate, profile());

    std::unique_ptr<WebContents> contents1 = CreateWebContents();
    content::RenderProcessHost* rph =
        contents1->GetPrimaryMainFrame()->GetProcess();
    std::unique_ptr<WebContents> contents2 =
        CreateWebContentsWithSharedRPH(contents1.get());

    tabstrip.AppendWebContents(std::move(contents1), true);
    tabstrip.AppendWebContents(std::move(contents2), true);
    delegate.set_should_run_unload_listener(true);

    base::AutoReset<browser_shutdown::ShutdownType> shutdown_type =
        browser_shutdown::SetShutdownTypeForTesting(type);

    tabstrip.CloseAllTabs();
    EXPECT_TRUE(rph->FastShutdownStarted());
    EXPECT_TRUE(tabstrip.empty());
  }
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that close_types are preserved when unload listeners are triggered.
TEST_F(TabStripModelTest, CloseTypesPreservedAfterUnload) {
  UnloadListenerTabStripModelDelegate delegate;
  TabStripModel tabstrip(&delegate, profile());

  std::unique_ptr<WebContents> contents = CreateWebContents();
  tabstrip.AppendWebContents(std::move(contents), true);

  auto close_types = TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB;
  delegate.set_run_unload_listener(true);
  tabstrip.CloseWebContentsAt(0, close_types);
  EXPECT_EQ(1, tabstrip.count());
  WebContents* raw_contents = tabstrip.GetWebContentsAt(0);
  EXPECT_EQ(close_types,
            TabCloseTypesData::FromWebContents(raw_contents)->close_types());
}

// Tests various permutations of pinning tabs.
TEST_F(TabStripModelTest, Pinning) {
  using State = MockTabStripModelObserver::State;

  std::unique_ptr<WebContents> contents1 = CreateWebContentsWithID(1);
  WebContents* raw_contents1 = contents1.get();
  std::unique_ptr<WebContents> contents3 = CreateWebContentsWithID(3);
  WebContents* raw_contents3 = contents3.get();

  // Note! The ordering of these tests is important, each subsequent test
  // builds on the state established in the previous. This is important if you
  // ever insert tests rather than append.

  // Initial state, three tabs, first selected.
  tabstrip()->AppendWebContents(std::move(contents1), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(2), false);
  tabstrip()->AppendWebContents(std::move(contents3), false);

  observer()->ClearStates();

  // Pin the first tab, this shouldn't visually reorder anything.
  {
    EXPECT_EQ(0, tabstrip()->SetTabPinned(0, true));

    // As the order didn't change, we should get a pinned notification.
    ASSERT_EQ(1, observer()->GetStateCount());
    State state(raw_contents1, std::nullopt, MockTabStripModelObserver::PINNED);
    observer()->ExpectStateEquals(0, state);

    // And verify the state.
    EXPECT_EQ("1p 2 3", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Unpin the first tab.
  {
    EXPECT_EQ(0, tabstrip()->SetTabPinned(0, false));

    // As the order didn't change, we should get a pinned notification.
    ASSERT_EQ(1, observer()->GetStateCount());
    State state(raw_contents1, std::nullopt, MockTabStripModelObserver::PINNED);
    observer()->ExpectStateEquals(0, state);

    // And verify the state.
    EXPECT_EQ("1 2 3", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Pin the 3rd tab, which should move it to the front.
  {
    EXPECT_EQ(0, tabstrip()->SetTabPinned(2, true));

    // The pinning should have resulted in a move and a pinned notification.
    ASSERT_EQ(2, observer()->GetStateCount());
    State state(raw_contents3, 0, MockTabStripModelObserver::MOVE);
    state.src_index = 2;
    observer()->ExpectStateEquals(0, state);

    state =
        State(raw_contents3, std::nullopt, MockTabStripModelObserver::PINNED);
    observer()->ExpectStateEquals(1, state);

    // And verify the state.
    EXPECT_EQ("3p 1 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Pin the tab "1", which shouldn't move anything.
  {
    EXPECT_EQ(1, tabstrip()->SetTabPinned(1, true));

    // As the order didn't change, we should get a pinned notification.
    ASSERT_EQ(1, observer()->GetStateCount());
    State state(raw_contents1, std::nullopt, MockTabStripModelObserver::PINNED);
    observer()->ExpectStateEquals(0, state);

    // And verify the state.
    EXPECT_EQ("3p 1p 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Try to move tab "2" to the front, it should be ignored.
  {
    EXPECT_EQ(2, tabstrip()->MoveWebContentsAt(2, 0, false));

    // As the order didn't change, we should get a pinned notification.
    ASSERT_EQ(0, observer()->GetStateCount());

    // And verify the state.
    EXPECT_EQ("3p 1p 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Unpin tab "3", which implicitly moves it to the end.
  {
    EXPECT_EQ(1, tabstrip()->SetTabPinned(0, false));

    ASSERT_EQ(2, observer()->GetStateCount());
    State state(raw_contents3, 1, MockTabStripModelObserver::MOVE);
    state.src_index = 0;
    observer()->ExpectStateEquals(0, state);

    state =
        State(raw_contents3, std::nullopt, MockTabStripModelObserver::PINNED);
    observer()->ExpectStateEquals(1, state);

    // And verify the state.
    EXPECT_EQ("1p 3 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Unpin tab "3", nothing should happen.
  {
    EXPECT_EQ(1, tabstrip()->SetTabPinned(1, false));

    ASSERT_EQ(0, observer()->GetStateCount());

    EXPECT_EQ("1p 3 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  // Pin "3" and "1".
  {
    EXPECT_EQ(0, tabstrip()->SetTabPinned(0, true));
    EXPECT_EQ(1, tabstrip()->SetTabPinned(1, true));

    EXPECT_EQ("1p 3p 2", GetTabStripStateString(tabstrip()));

    observer()->ClearStates();
  }

  std::unique_ptr<WebContents> contents4 = CreateWebContentsWithID(4);
  WebContents* raw_contents4 = contents4.get();

  // Insert "4" between "1" and "3". As "1" and "4" are pinned, "4" should end
  // up after them.
  {
    EXPECT_EQ(2, tabstrip()->InsertWebContentsAt(1, std::move(contents4),
                                                 AddTabTypes::ADD_NONE));

    ASSERT_EQ(1, observer()->GetStateCount());
    State state(raw_contents4, 2, MockTabStripModelObserver::INSERT);
    observer()->ExpectStateEquals(0, state);

    EXPECT_EQ("1p 3p 4 2", GetTabStripStateString(tabstrip()));
  }

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

// Makes sure the TabStripModel calls the right observer methods during a
// replace.
TEST_F(TabStripModelTest, ReplaceSendsSelected) {
  using State = MockTabStripModelObserver::State;

  std::unique_ptr<WebContents> first_contents = CreateWebContents();
  WebContents* raw_first_contents = first_contents.get();
  tabstrip()->AddWebContents(std::move(first_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);
  observer()->ClearStates();

  std::unique_ptr<WebContents> new_contents = CreateWebContents();
  WebContents* raw_new_contents = new_contents.get();
  tabstrip()->DiscardWebContents(raw_first_contents, std::move(new_contents));

  ASSERT_EQ(2, observer()->GetStateCount());

  // First event should be for replaced.
  State state(raw_new_contents, 0, MockTabStripModelObserver::REPLACED);
  state.src_contents = reinterpret_cast<uintptr_t>(raw_first_contents);
  observer()->ExpectStateEquals(0, state);

  // And the second for selected.
  state = State(raw_new_contents, 0, MockTabStripModelObserver::ACTIVATE);
  state.src_contents = reinterpret_cast<uintptr_t>(raw_first_contents);
  state.change_reason = TabStripModelObserver::CHANGE_REASON_REPLACED;
  observer()->ExpectStateEquals(1, state);

  // Now add another tab and replace it, making sure we don't get a selected
  // event this time.
  std::unique_ptr<WebContents> third_contents = CreateWebContents();
  WebContents* raw_third_contents = third_contents.get();
  tabstrip()->AddWebContents(std::move(third_contents), 1,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE);

  observer()->ClearStates();

  // And replace it.
  new_contents = CreateWebContents();
  raw_new_contents = new_contents.get();
  tabstrip()->DiscardWebContents(raw_third_contents, std::move(new_contents));

  ASSERT_EQ(1, observer()->GetStateCount());

  state = State(raw_new_contents, 1, MockTabStripModelObserver::REPLACED);
  state.src_contents = reinterpret_cast<uintptr_t>(raw_third_contents);
  observer()->ExpectStateEquals(0, state);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

// Ensure pinned tabs are not mixed with non-pinned tabs when using
// MoveWebContentsAt.
TEST_F(TabStripModelTest, MoveWebContentsAtWithPinned) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 3, {0}));
  EXPECT_EQ("0p 1p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  // Move middle tabs into the wrong area.
  tabstrip()->MoveWebContentsAt(1, 5, true);
  EXPECT_EQ("0p 2p 1p 3 4 5", GetTabStripStateString(tabstrip()));
  tabstrip()->MoveWebContentsAt(4, 1, true);
  EXPECT_EQ("0p 2p 1p 4 3 5", GetTabStripStateString(tabstrip()));

  // Test moving edge cases into the wrong area.
  tabstrip()->MoveWebContentsAt(5, 0, true);
  EXPECT_EQ("0p 2p 1p 5 4 3", GetTabStripStateString(tabstrip()));
  tabstrip()->MoveWebContentsAt(0, 5, true);
  EXPECT_EQ("2p 1p 0p 5 4 3", GetTabStripStateString(tabstrip()));

  // Test moving edge cases in the correct area.
  tabstrip()->MoveWebContentsAt(3, 5, true);
  EXPECT_EQ("2p 1p 0p 4 3 5", GetTabStripStateString(tabstrip()));
  tabstrip()->MoveWebContentsAt(2, 0, true);
  EXPECT_EQ("0p 2p 1p 4 3 5", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 3, {3}));
  EXPECT_EQ("0p 1p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1p 2p 4 3 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1p 2p 4 5 3", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1p 2p 4 5 3", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_Pinned) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 3, {0}));
  EXPECT_EQ("0p 1p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1p 0p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1p 2p 0p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1p 2p 0p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_Group) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  EXPECT_EQ("0 1 2 3", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({1, 2});
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), std::nullopt);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0 1 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1 0 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1 2 0 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), group);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1 2 0 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), std::nullopt);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_GroupAtEnd) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 2, 0, {0}));
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1 0", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1 0", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), std::nullopt);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_PinnedDoesNotGroup) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 1, {0}));
  EXPECT_EQ("0p 1 2 3", GetTabStripStateString(tabstrip()));

  tabstrip()->AddToNewGroup({1, 2});
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), std::nullopt);

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), std::nullopt);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_Split) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {1}));
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddToNewSplit({4}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->AddToNewGroup({3, 4});
  ASSERT_EQ("0 1s 2s 3g0s 4g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(0);
  tabstrip()->MoveTabNext();
  EXPECT_EQ("1s 2s 0 3g0s 4g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1s 2s 0g0 3g0s 4g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1s 2s 3g0s 4g0s 0g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1s 2s 3g0s 4g0s 0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1s 2s 3g0s 4g0s 0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(0);
  tabstrip()->MoveTabNext();
  EXPECT_EQ("1g0s 2g0s 3g0s 4g0s 0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("3g0s 4g0s 1g0s 2g0s 0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("3g0s 4g0s 1s 2s 0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("3g0s 4g0s 0 1s 2s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("3g0s 4g0s 0 1s 2s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabNext_SplitPinned) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 3, {0}));
  tabstrip()->ActivateTabAt(1);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0p 1ps 2ps", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(0);
  tabstrip()->MoveTabNext();
  EXPECT_EQ("1ps 2ps 0p", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("1ps 2ps 0p", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(0);
  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1ps 2ps", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabNext();
  EXPECT_EQ("0p 1ps 2ps", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 3, {5}));
  EXPECT_EQ("0p 1p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0p 1p 2p 3 5 4", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0p 1p 2p 5 3 4", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0p 1p 2p 5 3 4", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious_Pinned) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 3, {2}));
  EXPECT_EQ("0p 1p 2p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0p 2p 1p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2p 0p 1p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2p 0p 1p 3 4 5", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious_Group) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {3}));
  EXPECT_EQ("0 1 2 3", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({1, 2});
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), std::nullopt);

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0 1 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), group);

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0 1 3 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), group);

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0 3 1 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group);

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0 3 1 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), std::nullopt);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious_GroupAtEnd) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 2, 0, {1}));
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("1 0", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("1 0", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), std::nullopt);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious_Split) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {0}));
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->ActivateTabAt(2);
  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0g0s 1g0s 2s 3s 4", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(4);
  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0g0s 1g0s 4 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0g0s 1g0s 4g0 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4g0 0g0s 1g0s 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4 0g0s 1g0s 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4 0g0s 1g0s 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(4);
  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4 0g0s 1g0s 2g0s 3g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4 2g0s 3g0s 0g0s 1g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("4 2s 3s 0g0s 1g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2s 3s 4 0g0s 1g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2s 3s 4 0g0s 1g0s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabPrevious_SplitPinned) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 3, {0}));
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0ps 1ps 2p", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(2);
  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2p 0ps 1ps", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("2p 0ps 1ps", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(2);
  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0ps 1ps 2p", GetTabStripStateString(tabstrip(), true));

  tabstrip()->MoveTabPrevious();
  EXPECT_EQ("0ps 1ps 2p", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveSelectedTabsTo) {
  struct TestData {
    // Number of tabs the tab strip should have.
    const int tab_count;

    // Number of pinned tabs.
    const int pinned_count;

    // Index of the tabs to select.
    const std::vector<int> selected_tabs;

    // Index to move the tabs to.
    const int target_index;

    // Expected state after the move (space separated list of indices).
    const std::string state_after_move;
  };
  auto test_data = std::to_array<TestData>({
      // 1 selected tab.
      {2, 0, {0}, 1, "1 0"},
      {3, 0, {0}, 2, "1 2 0"},
      {3, 0, {2}, 0, "2 0 1"},
      {3, 0, {2}, 1, "0 2 1"},
      {3, 0, {0, 1}, 0, "0 1 2"},

      // 2 selected tabs.
      {6, 0, {4, 5}, 1, "0 4 5 1 2 3"},
      {3, 0, {0, 1}, 1, "2 0 1"},
      {4, 0, {0, 2}, 1, "1 0 2 3"},
      {6, 0, {0, 1}, 3, "2 3 4 0 1 5"},

      // 3 selected tabs.
      {6, 0, {0, 2, 3}, 3, "1 4 5 0 2 3"},
      {7, 0, {4, 5, 6}, 1, "0 4 5 6 1 2 3"},
      {7, 0, {1, 5, 6}, 4, "0 2 3 4 1 5 6"},

      // 5 selected tabs.
      {8, 0, {0, 2, 3, 6, 7}, 3, "1 4 5 0 2 3 6 7"},

      // 7 selected tabs
      {16,
       0,
       {0, 1, 2, 3, 4, 7, 9},
       8,
       "5 6 8 10 11 12 13 14 0 1 2 3 4 7 9 15"},

      // With pinned tabs.
      {6, 2, {2, 3}, 2, "0p 1p 2 3 4 5"},
      {6, 2, {0, 4}, 3, "1p 0p 2 3 4 5"},
      {6, 3, {1, 2, 4}, 0, "1p 2p 0p 4 3 5"},
      {8, 3, {1, 3, 4}, 4, "0p 2p 1p 5 6 3 4 7"},

      {7, 4, {2, 3, 4}, 3, "0p 1p 2p 3p 5 4 6"},
  });

  for (size_t i = 0; i < std::size(test_data); ++i) {
    ASSERT_NO_FATAL_FAILURE(PrepareTabstripForSelectionTest(
        tabstrip(), test_data[i].tab_count, test_data[i].pinned_count,
        test_data[i].selected_tabs));
    tabstrip()->MoveSelectedTabsTo(test_data[i].target_index, std::nullopt);
    EXPECT_EQ(test_data[i].state_after_move, GetTabStripStateString(tabstrip()))
        << i;
    tabstrip()->CloseAllTabs();
  }
}

TEST_F(TabStripModelTest, MoveSelectedTabsToWithEntireGroupSelected) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 10, 5, {2, 3, 6, 7}));

  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({6, 7});
  tabstrip()->SelectTabAt(6);
  tabstrip()->SelectTabAt(7);
  tabstrip()->SelectTabAt(9);

  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);
  EXPECT_EQ("0p 1p 4p 2p 3p 6 7 9 5 8", GetTabStripStateString(tabstrip()));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveSelectedTabsToWithPartGroupSelected) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 10, 5, {2, 3}));

  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({6, 7});
  tabstrip()->SelectTabAt(6);

  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);
  EXPECT_EQ("0p 1p 4p 2p 3p 6 5 7 8 9", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group_id)->ListTabs().length(),
      1u);
}

TEST_F(TabStripModelTest, MoveSelectedTabsToWithSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 10, 5, {2, 3, 6, 7}));

  tabstrip()->ActivateTabAt(
      6, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip()->AddToNewSplit({7}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  PrepareTabstripForSelectionTest(tabstrip(), 0, 0, {6, 7});

  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);
  EXPECT_EQ("0p 1p 2p 3p 4p 6s 7s 5 8 9", GetTabStripStateString(tabstrip()));
}

TEST_F(TabStripModelTest, MoveSelectedTabsToWithGroupAndSplit) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 13, 5, {2, 3}));

  tab_groups::TabGroupId group_id_one = tabstrip()->AddToNewGroup({6, 7, 8});
  tab_groups::TabGroupId group_id_two = tabstrip()->AddToNewGroup({10});

  // Create splits in group, ungrouped and pinned states.
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->AddToNewSplit({0}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  tabstrip()->ActivateTabAt(
      6, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->AddToNewSplit({7}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  tabstrip()->ActivateTabAt(
      11, TabStripUserGestureDetails(
              TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->AddToNewSplit({12}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Move all the split tabs along with some other tabs.
  PrepareTabstripForSelectionTest(tabstrip(), 0, 0,
                                  {0, 1, 6, 7, 8, 10, 11, 12});

  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);
  EXPECT_EQ("2p 3p 4p 0ps 1ps 6s 7s 8 10 11s 12s 5 9",
            GetTabStripStateString(tabstrip()));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id_one));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id_two));
}

// Tests that moving a tab forgets all openers referencing it.
TEST_F(TabStripModelTest, MoveSelectedTabsTo_ForgetOpeners) {
  // Open page A as a new tab and then A1 in the background from A.
  std::unique_ptr<WebContents> page_a_contents = CreateWebContents();
  WebContents* raw_page_a_contents = page_a_contents.get();
  tabstrip()->AddWebContents(std::move(page_a_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE);
  std::unique_ptr<WebContents> page_a1_contents = CreateWebContents();
  WebContents* raw_page_a1_contents = page_a1_contents.get();
  tabstrip()->AddWebContents(std::move(page_a1_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  // Likewise, open pages B and B1.
  std::unique_ptr<WebContents> page_b_contents = CreateWebContents();
  WebContents* raw_page_b_contents = page_b_contents.get();
  tabstrip()->AddWebContents(std::move(page_b_contents), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE);
  std::unique_ptr<WebContents> page_b1_contents = CreateWebContents();
  WebContents* raw_page_b1_contents = page_b1_contents.get();
  tabstrip()->AddWebContents(std::move(page_b1_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  EXPECT_EQ(raw_page_a_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_page_a1_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_page_b_contents, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_page_b1_contents, tabstrip()->GetWebContentsAt(3));

  // Move page B to the start of the tab tabstrip()->
  tabstrip()->MoveSelectedTabsTo(0, std::nullopt);

  // Open page B2 in the background from B. It should end up after B.
  std::unique_ptr<WebContents> page_b2_contents = CreateWebContents();
  WebContents* raw_page_b2_contents = page_b2_contents.get();
  tabstrip()->AddWebContents(std::move(page_b2_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  EXPECT_EQ(raw_page_b_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_page_b2_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_page_a_contents, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_page_a1_contents, tabstrip()->GetWebContentsAt(3));
  EXPECT_EQ(raw_page_b1_contents, tabstrip()->GetWebContentsAt(4));

  // Switch to A.
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(raw_page_a_contents, tabstrip()->GetActiveWebContents());

  // Open page A2 in the background from A. It should end up after A1.
  std::unique_ptr<WebContents> page_a2_contents = CreateWebContents();
  WebContents* raw_page_a2_contents = page_a2_contents.get();
  tabstrip()->AddWebContents(std::move(page_a2_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  EXPECT_EQ(raw_page_b_contents, tabstrip()->GetWebContentsAt(0));
  EXPECT_EQ(raw_page_b2_contents, tabstrip()->GetWebContentsAt(1));
  EXPECT_EQ(raw_page_a_contents, tabstrip()->GetWebContentsAt(2));
  EXPECT_EQ(raw_page_a1_contents, tabstrip()->GetWebContentsAt(3));
  EXPECT_EQ(raw_page_a2_contents, tabstrip()->GetWebContentsAt(4));
  EXPECT_EQ(raw_page_b1_contents, tabstrip()->GetWebContentsAt(5));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoUngroupedTabsIntoGroupLeftToRight) {
  PrepareTabs(tabstrip(), 6);
  const tab_groups::TabGroupId existing_group_id =
      tabstrip()->AddToNewGroup({3, 4});
  EXPECT_EQ("0 1 2 3g0 4g0 5", GetTabStripStateString(tabstrip(), true));

  tabstrip()->AddToExistingGroup({1, 2}, existing_group_id);

  EXPECT_EQ("0 1g0 2g0 3g0 4g0 5", GetTabStripStateString(tabstrip(), true));

  // Verify grouping: all four tabs should be in the same group.
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(4), existing_group_id);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoUngroupedTabsIntoGroupRightToLeft) {
  PrepareTabs(tabstrip(), 7);
  const tab_groups::TabGroupId existing_group_id =
      tabstrip()->AddToNewGroup({3, 4});
  EXPECT_EQ("0 1 2 3g0 4g0 5 6", GetTabStripStateString(tabstrip(), true));

  tabstrip()->AddToExistingGroup({5, 6}, existing_group_id);

  EXPECT_EQ("0 1 2 3g0 4g0 5g0 6g0", GetTabStripStateString(tabstrip(), true));

  // Verify grouping: all four tabs should be in the same group.
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(4), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(5), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(6), existing_group_id);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoGroupedTabsOutOfGroupLeft) {
  PrepareTabs(tabstrip(), 6);
  const tab_groups::TabGroupId existing_group_id =
      tabstrip()->AddToNewGroup({1, 2, 3, 4});
  EXPECT_EQ("0 1g0 2g0 3g0 4g0 5", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(1);
  tabstrip()->SelectTabAt(2);
  ExpectSelectionIsExactly(tabstrip(), {1, 2});

  tabstrip()->MoveSelectedTabsTo(1, std::nullopt);

  EXPECT_EQ("0 1 2 3g0 4g0 5", GetTabStripStateString(tabstrip(), true));

  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(1).has_value());
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(2).has_value());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(4), existing_group_id);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoGroupedTabsOutOfGroupRight) {
  PrepareTabs(tabstrip(), 6);
  const tab_groups::TabGroupId existing_group_id =
      tabstrip()->AddToNewGroup({1, 2, 3, 4});
  EXPECT_EQ("0 1g0 2g0 3g0 4g0 5", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(3);
  tabstrip()->SelectTabAt(4);
  ExpectSelectionIsExactly(tabstrip(), {3, 4});

  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);

  EXPECT_EQ("0 1g0 2g0 3 4 5", GetTabStripStateString(tabstrip(), true));

  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), existing_group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), existing_group_id);
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(3).has_value());
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(4).has_value());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoPinnedTabsToGroupWithoutChangingIndex) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 2, {0, 1}));
  EXPECT_EQ("0p 1p 2 3", GetTabStripStateString(tabstrip()));

  tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0, 1});

  EXPECT_EQ("0g0 1g0 2 3", GetTabStripStateString(tabstrip(), true));

  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(2).has_value());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTwoGroupTabs) {
  PrepareTabs(tabstrip(), 5);
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1, 2, 3});
  EXPECT_EQ("0 1g0 2g0 3g0 4", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(2);
  tabstrip()->SelectTabAt(3);
  ExpectSelectionIsExactly(tabstrip(), {2, 3});

  tabstrip()->MoveSelectedTabsTo(1, group_id);

  EXPECT_EQ("0 2g0 3g0 1g0 4", GetTabStripStateString(tabstrip(), true));

  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(3), group_id);
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(4).has_value());

  tabstrip()->CloseAllTabs();
}

// Verifies moving all tabs of a group into itself is a no-op at its current
// start index and repositions the group cleanly when the destination differs
// (including when a pinned tab is also selected before an ungrouped gap).
TEST_F(TabStripModelTest, MoveSelectedTabsToWithEntireGroupIntoSameGroup) {
  PrepareTabs(tabstrip(), 4);
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({1});
  ASSERT_EQ("0 1g0 2 3", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(1);
  tabstrip()->MoveSelectedTabsTo(1, group_id);
  EXPECT_EQ("0 1g0 2 3", GetTabStripStateString(tabstrip(), true));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));

  tabstrip()->AddToExistingGroup({2}, group_id);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->SelectTabAt(2);
  tabstrip()->MoveSelectedTabsTo(1, group_id);
  EXPECT_EQ("0 1g0 2g0 3", GetTabStripStateString(tabstrip(), true));

  // Moving past the current start index (`destination_index > group_start`).
  tabstrip()->MoveSelectedTabsTo(2, group_id);
  EXPECT_EQ("0 3 1g0 2g0", GetTabStripStateString(tabstrip(), true));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));

  // Selecting a pinned tab plus all tabs of the group across a gap moves the
  // group earlier (`destination_index < group_start`) without crashing.
  tabstrip()->SetTabPinned(0, true);
  tabstrip()->ActivateTabAt(2);
  tabstrip()->SelectTabAt(3);
  tabstrip()->SelectTabAt(0);
  tabstrip()->MoveSelectedTabsTo(0, group_id);
  EXPECT_EQ("0p 1g0 2g0 3", GetTabStripStateString(tabstrip(), true));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));

  tabstrip()->CloseAllTabs();
}

// Verifies repositioning a whole group through `MoveSelectedTabsTo()` dissolves
// an overlapping destination split via `MoveGroupToImpl()`.
TEST_F(TabStripModelTest, MoveSelectedTabsToWholeGroupIntoSplitRemovesSplit) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->ActivateTabAt(1);
  const split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({3, 4});
  ASSERT_EQ("0 1s 2s 3g0 4g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->ActivateTabAt(3);
  tabstrip()->SelectTabAt(4);
  tabstrip()->MoveSelectedTabsTo(2, group_id);
  EXPECT_FALSE(tabstrip()->ContainsSplit(split_id));
  EXPECT_TRUE(tabstrip()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ("0 1 3g0 4g0 2", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

// Verifies range selection (`ExtendSelectionTo` / `AddSelectionFromAnchorTo`)
// skips hidden tabs outside the focused group when both endpoints remain valid
// in focus mode, and keeps the full range when the target exits focus mode.
TEST_F(TabStripModelTest, ExtendSelectionSkipsHiddenTabsInFocusMode) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->SetTabPinned(0, true);
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ(group_id, tabstrip()->GetFocusedGroup());

  auto selected_indices = [&]() {
    return tabstrip()
        ->selection_model()
        .GetListSelectionModel()
        .selected_indices();
  };

  // Forward Shift+click from pinned tab 0 to focused tab 2 skips hidden tab 1.
  tabstrip()->ActivateTabAt(0);
  tabstrip()->ExtendSelectionTo(2);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(ui::ListSelectionModel::SelectedIndices({0, 2}),
            selected_indices());

  // Reverse Shift+click from focused tab 3 to pinned tab 0 skips hidden tab 1.
  tabstrip()->ActivateTabAt(3);
  tabstrip()->ExtendSelectionTo(0);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(ui::ListSelectionModel::SelectedIndices({0, 2, 3}),
            selected_indices());

  // Ctrl/Cmd+Shift+click from pinned tab 0 to focused tab 2 also skips tab 1.
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddSelectionFromAnchorTo(2);
  EXPECT_EQ(group_id, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(ui::ListSelectionModel::SelectedIndices({0, 2}),
            selected_indices());

  // Extending directly onto a tab outside the focused group exits focus mode
  // and retains the full range including the target.
  tabstrip()->ActivateTabAt(0);
  tabstrip()->ExtendSelectionTo(1);
  EXPECT_EQ(std::nullopt, tabstrip()->GetFocusedGroup());
  EXPECT_EQ(ui::ListSelectionModel::SelectedIndices({0, 1}),
            selected_indices());

  tabstrip()->CloseAllTabs();
}

// Verifies `MoveSelectedTabsTo()` keeps a focused group anchored relative to
// hidden tabs (for both whole-group and subset selections with pinned tabs)
// and handles strict-superset moves into the same group without crashing.
TEST_F(TabStripModelTest,
       MoveSelectedTabsToFocusedGroupClampsAndHandlesSuperset) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->SetTabPinned(0, true);
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({2, 3});
  tabstrip()->EnterFocusMode(group_id);
  ASSERT_EQ("0p 1 2g0 3g0 4", GetTabStripStateString(tabstrip(), true));

  // Pinned tab + entire focused group stays anchored past hidden tab 1.
  ui::ListSelectionModel selection;
  selection.AddIndexToSelection(0);
  selection.AddIndexToSelection(2);
  selection.AddIndexToSelection(3);
  selection.set_anchor(2);
  selection.set_active(0);
  tabstrip()->SetSelectionFromModel(selection);
  tabstrip()->MoveSelectedTabsTo(0, group_id);
  EXPECT_EQ("0p 1 2g0 3g0 4", GetTabStripStateString(tabstrip(), true));

  // Pinned tab + strict subset of focused group clamps into the group range.
  selection.Clear();
  selection.AddIndexToSelection(0);
  selection.AddIndexToSelection(2);
  selection.set_anchor(2);
  selection.set_active(0);
  tabstrip()->SetSelectionFromModel(selection);
  tabstrip()->MoveSelectedTabsTo(0, group_id);
  EXPECT_EQ("0p 1 2g0 3g0 4", GetTabStripStateString(tabstrip(), true));

  // Leading strict superset `{1, 2, 3}` and trailing strict superset
  // `{1, 2, 3, 4}` move into `group_id` without skipping the destination group.
  selection.Clear();
  selection.AddIndexToSelection(1);
  selection.AddIndexToSelection(2);
  selection.AddIndexToSelection(3);
  selection.set_anchor(1);
  selection.set_active(2);
  tabstrip()->SetSelectionFromModel(selection);
  tabstrip()->MoveSelectedTabsTo(1, group_id);
  EXPECT_EQ("0p 1g0 2g0 3g0 4", GetTabStripStateString(tabstrip(), true));

  selection.Clear();
  selection.AddIndexToSelection(1);
  selection.AddIndexToSelection(2);
  selection.AddIndexToSelection(3);
  selection.AddIndexToSelection(4);
  selection.set_anchor(1);
  selection.set_active(2);
  tabstrip()->SetSelectionFromModel(selection);
  tabstrip()->MoveSelectedTabsTo(1, group_id);
  EXPECT_EQ("0p 1g0 2g0 3g0 4g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, CloseSelectedTabs) {
  for (int i = 0; i < 3; ++i) {
    tabstrip()->AppendWebContents(CreateWebContents(), true);
  }
  tabstrip()->SelectTabAt(1);
  tabstrip()->CloseSelectedTabs();
  EXPECT_EQ(1, tabstrip()->count());
  EXPECT_EQ(0, tabstrip()->active_index());
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, FirstTabIsActive) {
  // Add the first tab as a background tab.
  tabstrip()->AppendWebContents(CreateWebContents(), /*foreground=*/false);

  // The tab is still added as active, because it is the first tab.
  EXPECT_EQ(0, tabstrip()->active_index());
}

TEST_F(TabStripModelTest, MultipleSelection) {
  using State = MockTabStripModelObserver::State;

  std::unique_ptr<WebContents> contents0 = CreateWebContents();
  WebContents* raw_contents0 = contents0.get();
  std::unique_ptr<WebContents> contents3 = CreateWebContents();
  WebContents* raw_contents3 = contents3.get();
  tabstrip()->AppendWebContents(std::move(contents0), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(std::move(contents3), false);
  observer()->ClearStates();

  // Selection and active tab change.
  tabstrip()->ActivateTabAt(
      3, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(3, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action,
            MockTabStripModelObserver::DEACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::ACTIVATE);
  State s1(raw_contents3, 3, MockTabStripModelObserver::SELECT);
  s1.src_index = 0;
  observer()->ExpectStateEquals(2, s1);
  observer()->ClearStates();

  // Adding all tabs to selection, active tab is now at 0.
  tabstrip()->ExtendSelectionTo(0);
  ASSERT_EQ(3, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action,
            MockTabStripModelObserver::DEACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::ACTIVATE);
  State s2(raw_contents0, 0, MockTabStripModelObserver::SELECT);
  s2.src_index = 3;
  observer()->ExpectStateEquals(2, s2);
  observer()->ClearStates();

  // Toggle the active tab, should make the next index active.
  tabstrip()->DeselectTabAt(0);
  EXPECT_EQ(1, tabstrip()->active_index());
  EXPECT_EQ(3U, tabstrip()->selection_model().size());
  EXPECT_EQ(4, tabstrip()->count());
  ASSERT_EQ(3, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action,
            MockTabStripModelObserver::DEACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::ACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(2).action,
            MockTabStripModelObserver::SELECT);
  observer()->ClearStates();

  // Toggle the first tab back to selected and active.
  tabstrip()->SelectTabAt(0);
  EXPECT_EQ(0, tabstrip()->active_index());
  EXPECT_EQ(4U, tabstrip()->selection_model().size());
  EXPECT_EQ(4, tabstrip()->count());
  ASSERT_EQ(3, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action,
            MockTabStripModelObserver::DEACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::ACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(2).action,
            MockTabStripModelObserver::SELECT);
  observer()->ClearStates();

  // Closing one of the selected tabs, not the active one.
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(3, tabstrip()->count());
  ASSERT_EQ(3, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action, MockTabStripModelObserver::CLOSE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::DETACH);
  ASSERT_EQ(observer()->GetStateAt(2).action,
            MockTabStripModelObserver::SELECT);
  observer()->ClearStates();

  // Closing the active tab, while there are others tabs selected.
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(2, tabstrip()->count());
  ASSERT_EQ(5, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action, MockTabStripModelObserver::CLOSE);
  ASSERT_EQ(observer()->GetStateAt(1).action,
            MockTabStripModelObserver::DETACH);
  ASSERT_EQ(observer()->GetStateAt(2).action,
            MockTabStripModelObserver::DEACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(3).action,
            MockTabStripModelObserver::ACTIVATE);
  ASSERT_EQ(observer()->GetStateAt(4).action,
            MockTabStripModelObserver::SELECT);
  observer()->ClearStates();

  // Active tab is at 0, deselecting all but the active tab.
  tabstrip()->DeselectTabAt(1);
  ASSERT_EQ(1, observer()->GetStateCount());
  ASSERT_EQ(observer()->GetStateAt(0).action,
            MockTabStripModelObserver::SELECT);
  observer()->ClearStates();

  // Attempting to deselect the only selected and therefore active tab,
  // it is ignored (no notifications being sent) and tab at 0 remains selected
  // and active.
  tabstrip()->DeselectTabAt(0);
  ASSERT_EQ(0, observer()->GetStateCount());

  tabstrip()->RemoveObserver(observer());
  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveAnchorTabReassignsToActiveTab) {
  std::unique_ptr<WebContents> contents0 = CreateWebContentsWithID(0);
  std::unique_ptr<WebContents> contents1 = CreateWebContentsWithID(1);
  std::unique_ptr<WebContents> contents2 = CreateWebContentsWithID(2);
  std::unique_ptr<WebContents> contents3 = CreateWebContentsWithID(3);

  tabstrip()->AppendWebContents(std::move(contents0), true);
  tabstrip()->AppendWebContents(std::move(contents1), false);
  tabstrip()->AppendWebContents(std::move(contents2), false);
  tabstrip()->AppendWebContents(std::move(contents3), false);

  // Activate Tab 3 (index 3).
  tabstrip()->ActivateTabAt(3);

  // Extend selection to Tab 0 (index 0).
  tabstrip()->ExtendSelectionTo(0);

  EXPECT_EQ(0, tabstrip()->active_index());
  EXPECT_EQ(
      3, tabstrip()->GetIndexOfTab(tabstrip()->selection_model().anchor_tab()));
  EXPECT_NE(tabstrip()->selection_model().active_tab(),
            tabstrip()->selection_model().anchor_tab());

  // Close Tab 3 (the anchor tab) while Tab 0 remains active.
  tabstrip()->CloseWebContentsAt(3, TabCloseTypes::CLOSE_NONE);

  EXPECT_NE(nullptr, tabstrip()->selection_model().anchor_tab());
  EXPECT_EQ(tabstrip()->selection_model().active_tab(),
            tabstrip()->selection_model().anchor_tab());
  EXPECT_TRUE(tabstrip()->selection_model().Valid());
}

// Verifies that if we change the selection from a multi selection to a single
// selection, but not in a way that changes the selected_index that
// TabSelectionChanged is invoked.
TEST_F(TabStripModelTest, MultipleToSingle) {
  using State = MockTabStripModelObserver::State;

  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  WebContents* raw_contents2 = contents2.get();
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(std::move(contents2), false);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(1);
  observer()->ClearStates();

  // This changes the selection (0 is no longer selected) but the selected_index
  // still remains at 1.
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ASSERT_EQ(1, observer()->GetStateCount());
  State s(raw_contents2, 1, MockTabStripModelObserver::SELECT);
  s.src_index = 1;
  s.change_reason = TabStripModelObserver::CHANGE_REASON_NONE;
  observer()->ExpectStateEquals(0, s);
  tabstrip()->RemoveObserver(observer());
  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

namespace {

// Test Browser-like class for TabStripModelTest.TabBlockedState.
class TabBlockedStateTestBrowser
    : public TabStripModelObserver,
      public web_modal::WebContentsModalDialogManagerDelegate {
 public:
  explicit TabBlockedStateTestBrowser(TabStripModel* tab_strip_model)
      : tab_strip_model_(tab_strip_model) {
    tab_strip_model_->AddObserver(this);
  }
  TabBlockedStateTestBrowser(const TabBlockedStateTestBrowser&) = delete;
  TabBlockedStateTestBrowser& operator=(const TabBlockedStateTestBrowser&) =
      delete;
  ~TabBlockedStateTestBrowser() override {
    tab_strip_model_->RemoveObserver(this);
  }

 private:
  // TabStripModelObserver
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() != TabStripModelChange::kInserted) {
      return;
    }

    for (const auto& contents : change.GetInsert()->contents) {
      web_modal::WebContentsModalDialogManager* manager =
          web_modal::WebContentsModalDialogManager::FromWebContents(
              contents.contents);
      if (manager) {
        manager->SetDelegate(this);
      }
    }
  }

  // WebContentsModalDialogManagerDelegate
  void SetWebContentsBlocked(content::WebContents* contents,
                             bool blocked) override {
    int index = tab_strip_model_->GetIndexOfWebContents(contents);

    // Removal of tabs from the TabStripModel can cause observer callbacks to
    // invoke this method. The WebContents may no longer exist in the
    // TabStripModel.
    if (index == TabStripModel::kNoTab) {
      return;
    }

    tab_strip_model_->SetTabBlocked(index, blocked);
  }

  raw_ptr<TabStripModel> tab_strip_model_;
};

class DummySingleWebContentsDialogManager
    : public web_modal::SingleWebContentsDialogManager {
 public:
  explicit DummySingleWebContentsDialogManager(
      gfx::NativeWindow dialog,
      web_modal::SingleWebContentsDialogManagerDelegate* delegate)
      : delegate_(delegate), dialog_(dialog) {}
  DummySingleWebContentsDialogManager(
      const DummySingleWebContentsDialogManager&) = delete;
  DummySingleWebContentsDialogManager& operator=(
      const DummySingleWebContentsDialogManager&) = delete;
  ~DummySingleWebContentsDialogManager() override = default;

  void Show() override {}
  void Hide() override {}
  void Close() override { delegate_->WillClose(dialog_); }
  void Focus() override {}
  void Pulse() override {}
  void HostChanged(web_modal::WebContentsModalDialogHost* new_host) override {}
  gfx::NativeWindow dialog() override { return dialog_; }
  bool IsActive() const override { return true; }

 private:
  raw_ptr<web_modal::SingleWebContentsDialogManagerDelegate> delegate_;
  gfx::NativeWindow dialog_;
};

}  // namespace

// Verifies a newly inserted tab retains its previous blocked state.
// http://crbug.com/41038967
TEST_F(TabStripModelTest, TabBlockedState) {
  // Start with a source tab tabstrip()->
  TestTabStripModelDelegate dummy_tab_strip_delegate;
  TabStripModel strip_src(&dummy_tab_strip_delegate, profile());
  TabBlockedStateTestBrowser browser_src(&strip_src);

  // Add a tab.
  std::unique_ptr<WebContents> contents1 = CreateWebContents();
  web_modal::WebContentsModalDialogManager::CreateForWebContents(
      contents1.get());
  strip_src.AppendWebContents(std::move(contents1), /*foreground=*/true);

  // Add another tab.
  std::unique_ptr<WebContents> contents2 = CreateWebContents();
  WebContents* raw_contents2 = contents2.get();
  web_modal::WebContentsModalDialogManager::CreateForWebContents(
      contents2.get());
  strip_src.AppendWebContents(std::move(contents2), false);

  // Create a destination tab tabstrip()->
  TabStripModel strip_dst(&dummy_tab_strip_delegate, profile());
  TabBlockedStateTestBrowser browser_dst(&strip_dst);

  // Setup a SingleWebContentsDialogManager for tab `contents2`.
  web_modal::WebContentsModalDialogManager* modal_dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(raw_contents2);

  // Show a dialog that blocks tab `contents2`.
  // DummySingleWebContentsDialogManager doesn't care about the
  // dialog window value, so any dummy value works.
  DummySingleWebContentsDialogManager* native_manager =
      new DummySingleWebContentsDialogManager(gfx::NativeWindow(),
                                              modal_dialog_manager);
  modal_dialog_manager->ShowDialogWithManager(
      gfx::NativeWindow(),
      std::unique_ptr<web_modal::SingleWebContentsDialogManager>(
          native_manager));
  EXPECT_TRUE(strip_src.IsTabBlocked(1));

  // Detach the tab.
  std::unique_ptr<tabs::TabModel> moved_tab =
      strip_src.DetachTabAtForInsertion(1);
  EXPECT_EQ(raw_contents2, moved_tab->GetContents());

  // Attach the tab to the destination tab tabstrip()->
  strip_dst.AppendTab(std::move(moved_tab), true);
  EXPECT_TRUE(strip_dst.IsTabBlocked(0));

  strip_dst.CloseAllTabs();
  strip_src.CloseAllTabs();
}

// Verifies ordering of tabs opened via a link from a pinned tab with a
// subsequent pinned tab.
TEST_F(TabStripModelTest, LinkClicksWithPinnedTabOrdering) {
  // Open two pages, pinned.
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE | AddTabTypes::ADD_PINNED);
  tabstrip()->AddWebContents(CreateWebContents(), -1,
                             ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                             AddTabTypes::ADD_ACTIVE | AddTabTypes::ADD_PINNED);

  // Activate the first tab (a).
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Open two more tabs as link clicks. The first tab, c, should appear after
  // the pinned tabs followed by the second tab (d).
  std::unique_ptr<WebContents> page_c_contents = CreateWebContents();
  WebContents* raw_page_c_contents = page_c_contents.get();
  std::unique_ptr<WebContents> page_d_contents = CreateWebContents();
  WebContents* raw_page_d_contents = page_d_contents.get();
  tabstrip()->AddWebContents(std::move(page_c_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);
  tabstrip()->AddWebContents(std::move(page_d_contents), -1,
                             ui::PAGE_TRANSITION_LINK, AddTabTypes::ADD_NONE);

  EXPECT_EQ(2, tabstrip()->GetIndexOfWebContents(raw_page_c_contents));
  EXPECT_EQ(3, tabstrip()->GetIndexOfWebContents(raw_page_d_contents));
  tabstrip()->CloseAllTabs();
}

// This test covers a bug in TabStripModel::MoveWebContentsAt(). Specifically
// if `select_after_move` was true it checked if the index
// select_after_move (as an int) was selected rather than `to_position`.
TEST_F(TabStripModelTest, MoveWebContentsAt) {
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);

  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(1, tabstrip()->active_index());

  tabstrip()->MoveWebContentsAt(2, 3, true);
  EXPECT_EQ(3, tabstrip()->active_index());

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, NewTabsUngrouped) {
  tabstrip()->AppendWebContents(CreateWebContents(), false);

  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(0).has_value());

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroup) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AppendWebContents(CreateWebContents(), false);

  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  EXPECT_EQ("active=2 anchor=2 selection=2",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  tabstrip()->AddToNewGroup({0, 2});

  EXPECT_EQ("active=1 anchor=1 selection=1",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(0).has_value());

  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, FindGroupIdFor) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  {
    auto result = tabstrip()->FindGroupIdFor(tabs::TabCollection::Handle(888));
    ASSERT_FALSE(result.has_value());
  }

  {
    tabstrip()->AppendWebContents(CreateWebContents(), false);
    auto* tab = tabstrip()->GetTabAtIndex(0);

    ASSERT_TRUE(tab != nullptr);

    auto group_id = tabstrip()->AddToNewGroup({0});

    auto* collection = tab->GetParentCollection();
    ASSERT_TRUE(collection != nullptr);

    auto result = tabstrip()->FindGroupIdFor(collection->GetHandle());
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(group_id, result.value());
  }
}

TEST_F(TabStripModelTest, AddTabToNewGroupUpdatesObservers) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  tabstrip()->AppendWebContents(CreateWebContents(), true);

  observer()->ClearStates();
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ReplacingTabGroupUpdatesObservers) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  observer()->ClearStates();
  tab_groups::TabGroupId first_group = tabstrip()->AddToNewGroup({0, 1});
  tab_groups::TabGroupId second_group = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(2u, observer()->group_updates().size());
  EXPECT_EQ(3, observer()->group_update(first_group).contents_update_count);
  EXPECT_EQ(1, observer()->group_update(second_group).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupMiddleOfExistingGroup) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  PrepareTabs(tabstrip(), 4);
  tabstrip()->AddToNewGroup({0, 1, 2, 3});

  tabstrip()->AddToNewGroup({1, 2});
  EXPECT_EQ("0g0 3g0 1g1 2g1", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       AddActiveTabToExistingGroupVerifyListSelectionModelUpdate) {
  ASSERT_TRUE(tabstrip()->SupportsTabGroups());

  PrepareTabs(tabstrip(), 7);
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewGroup({3, 4, 5, 6});

  EXPECT_EQ("active=0 anchor=0 selection=0",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(3);

  tabstrip()->AddToExistingGroup({0}, group.value());

  EXPECT_EQ("active=2 anchor=2 selection=2",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupMiddleOfExistingGroupTwoGroups) {
  PrepareTabs(tabstrip(), 4);
  tabstrip()->AddToNewGroup({0, 1, 2});
  tabstrip()->AddToNewGroup({3});

  tabstrip()->AddToNewGroup({1});
  EXPECT_EQ("0g0 2g0 1g1 3g2", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupReorders) {
  PrepareTabs(tabstrip(), 3);

  tabstrip()->AddToNewGroup({0, 2});

  EXPECT_EQ("0g0 2g0 1", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupUnpins) {
  PrepareTabs(tabstrip(), 2);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->AddToNewGroup({0, 1});

  EXPECT_EQ("0g0 1g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupUnpinsAndReorders) {
  PrepareTabs(tabstrip(), 3);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->SetTabPinned(1, true);
  tabstrip()->AddToNewGroup({0});

  EXPECT_EQ("1p 0g0 2", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToNewGroupMovesPinnedAndUnpinnedTabs) {
  PrepareTabs(tabstrip(), 4);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->SetTabPinned(1, true);
  tabstrip()->SetTabPinned(2, true);
  tabstrip()->AddToNewGroup({0, 1});
  EXPECT_EQ("2p 0g0 1g0 3", GetTabStripStateString(tabstrip(), true));

  tabstrip()->AddToNewGroup({0, 2});
  EXPECT_EQ("2g0 1g0 0g1 3", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabAndSplitsToNewGroup) {
  PrepareTabs(tabstrip(), 8);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->SetTabPinned(1, true);
  tabstrip()->SetTabPinned(2, true);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->SetTabPinned(3, true);
  tabstrip()->ActivateTabAt(5);
  tabstrip()->AddToNewSplit({6}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0p 1ps 2ps 3p 4 5s 6s 7",
            GetTabStripStateString(tabstrip(), true));

  tabstrip()->AddToNewGroup({0, 1, 2, 5, 6, 7});
  EXPECT_EQ("3p 0g0 1g0s 2g0s 5g0s 6g0s 7g0 4",
            GetTabStripStateString(tabstrip(), true));

  tabstrip()->AddToNewGroup({0, 2, 3, 6});
  EXPECT_EQ("3g0 1g0s 2g0s 7g0 0g1 5g1s 6g1s 4",
            GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToExistingGroupIdempotent) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  tabstrip()->AddToNewGroup({0});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(0);
  tabstrip()->AddToExistingGroup({0}, group.value());

  observer()->ClearStates();
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);
  EXPECT_EQ(0, observer()->GetStateCount());

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToExistingGroup) {
  PrepareTabs(tabstrip(), 2);

  tabstrip()->AddToNewGroup({0});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(0);

  tabstrip()->AddToExistingGroup({1}, group.value());
  EXPECT_EQ("0g0 1g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToExistingGroupUpdatesObservers) {
  PrepareTabs(tabstrip(), 2);

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);
  observer()->ClearStates();
  ASSERT_EQ(0u, observer()->group_updates().size());

  tabstrip()->AddToExistingGroup({1}, group);
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToLeftOfExistingGroupReorders) {
  PrepareTabs(tabstrip(), 3);

  tabstrip()->AddToNewGroup({2});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(2);

  tabstrip()->AddToExistingGroup({0}, group.value());
  EXPECT_EQ("1 0g0 2g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToRighOfExistingGroupReorders) {
  PrepareTabs(tabstrip(), 3);

  tabstrip()->AddToNewGroup({0});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(0);

  tabstrip()->AddToExistingGroup({2}, group.value());
  EXPECT_EQ("0g0 2g0 1", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToExistingGroupReorders) {
  PrepareTabs(tabstrip(), 4);

  tabstrip()->AddToNewGroup({1});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(1);

  tabstrip()->AddToExistingGroup({0, 3}, group.value());
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), group);
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(3).has_value());
  EXPECT_EQ("0 1 3 2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabToExistingGroupUnpins) {
  PrepareTabs(tabstrip(), 2);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->AddToNewGroup({1});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(1);

  tabstrip()->AddToExistingGroup({0}, group.value());
  EXPECT_FALSE(tabstrip()->IsTabPinned(0));
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddTabAndSplitsToExistingGroup) {
  PrepareTabs(tabstrip(), 8);

  tabstrip()->SetTabPinned(0, true);
  tabstrip()->SetTabPinned(1, true);
  tabstrip()->SetTabPinned(2, true);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->SetTabPinned(3, true);
  tabstrip()->ActivateTabAt(5);
  tabstrip()->AddToNewSplit({6}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->AddToNewGroup({4});
  ASSERT_EQ("0p 1ps 2ps 3p 4g0 5s 6s 7",
            GetTabStripStateString(tabstrip(), true));
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(4);

  tabstrip()->AddToExistingGroup({0, 1, 2, 5, 6, 7}, group.value());
  EXPECT_EQ("3p 0g0 1g0s 2g0s 4g0 5g0s 6g0s 7g0",
            GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, PinTabInGroupUngroups) {
  PrepareTabs(tabstrip(), 2);

  tabstrip()->AddToNewGroup({0, 1});
  EXPECT_EQ(0, tabstrip()->SetTabPinned(1, true));

  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(1).has_value());
  EXPECT_EQ("1p 0", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, TogglePinnedTabInSplitUnsplits) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 2, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(2);
  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_EQ("0ps 1ps 2s 3s 4", GetTabStripStateString(tabstrip()));

  EXPECT_EQ(1, tabstrip()->SetTabPinned(0, false));
  EXPECT_EQ("1p 0 2s 3s 4", GetTabStripStateString(tabstrip()));

  EXPECT_EQ(1, tabstrip()->SetTabPinned(2, true));
  EXPECT_EQ("1p 2p 0 3 4", GetTabStripStateString(tabstrip()));
}

TEST_F(TabStripModelTest, RemoveTabFromGroupNoopForUngroupedTab) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);

  observer()->ClearStates();
  tabstrip()->RemoveFromGroup({0});
  EXPECT_EQ(0, observer()->GetStateCount());

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});

  tabstrip()->RemoveFromGroup({0});

  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(0).has_value());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroupUpdatesObservers) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  observer()->ClearStates();

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);

  tabstrip()->RemoveFromGroup({0});
  EXPECT_EQ(0u, observer()->group_updates().size());

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroupMaintainsOrder) {
  PrepareTabs(tabstrip(), 2);
  tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->RemoveFromGroup({0});
  EXPECT_EQ("0 1g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroupDoesntReorderIfNoGroup) {
  PrepareTabs(tabstrip(), 3);
  tabstrip()->AddToNewGroup({0});

  tabstrip()->RemoveFromGroup({0, 1});
  EXPECT_EQ("0 1 2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       RemoveTabFromGroupMaintainsRelativeOrderOfSelectedTabs) {
  PrepareTabs(tabstrip(), 4);
  tabstrip()->AddToNewGroup({0, 1, 2, 3});

  tabstrip()->RemoveFromGroup({0, 2});
  EXPECT_EQ("0 1g0 3g0 2", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroupMixtureOfGroups) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->AddToNewGroup({0, 1});
  tabstrip()->AddToNewGroup({2, 3});

  tabstrip()->RemoveFromGroup({0, 3, 4});
  EXPECT_EQ("0 1g0 2g1 3 4", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabFromGroupDeletesGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);

  tabstrip()->RemoveFromGroup({0});

  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 0U);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, RemoveTabsAndSplitsFromGroup) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->ActivateTabAt(1);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->AddToNewGroup({0, 1, 2, 3, 4});
  ASSERT_EQ("0g0 1g0s 2g0s 3g0 4g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->RemoveFromGroup({1, 2, 3});
  EXPECT_EQ("1s 2s 0g0 4g0 3", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();

  PrepareTabs(tabstrip(), 5);
  tabstrip()->ActivateTabAt(2);
  tabstrip()->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->AddToNewGroup({0, 1, 2, 3, 4});
  ASSERT_EQ("0g0 1g0 2g0s 3g0s 4g0", GetTabStripStateString(tabstrip(), true));

  tabstrip()->RemoveFromGroup({1, 2, 3});
  EXPECT_EQ("1 0g0 4g0 2s 3s", GetTabStripStateString(tabstrip(), true));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddToNewGroupDeletesGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(0);

  tabstrip()->AddToNewGroup({0});

  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);
  EXPECT_NE(tabstrip()->GetTabGroupForTab(0), group);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveGroupToTest) {
  PrepareTabs(tabstrip(), 5);

  const tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({0, 1, 2});
  tabstrip()->MoveGroupTo(group1, 2);

  EXPECT_EQ("3 4 0 1 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group1, tabstrip()->GetTabGroupForTab(4));

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AddToExistingGroupDeletesGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AddToNewGroup({0});
  tabstrip()->AddToNewGroup({1});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 2U);
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(1);

  tabstrip()->AddToExistingGroup({1}, tabstrip()->GetTabGroupForTab(0).value());

  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);
  EXPECT_NE(tabstrip()->group_model()->ListTabGroups()[0], group);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, CloseTabDeletesGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);

  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);

  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 0U);
}

TEST_F(TabStripModelTest, CloseTabNotifiesObserversOfGroupChange) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  observer()->ClearStates();

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(0u, observer()->group_updates().size());
}

TEST_F(TabStripModelTest, InsertWebContentsAtWithGroupNotifiesObservers) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  observer()->ClearStates();

  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0, 1});
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(2, observer()->group_update(group).contents_update_count);

  tabstrip()->InsertWebContentsAt(1, CreateWebContents(), AddTabTypes::ADD_NONE,
                                  group);

  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(3, observer()->group_update(group).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

// When inserting a WebContents, if a group is not specified, the new tab
// should be left ungrouped.
TEST_F(TabStripModelTest, InsertWebContentsAtDoesNotGroupByDefault) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), false);
  tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->InsertWebContentsAt(2, CreateWebContents(),
                                  AddTabTypes::ADD_NONE);

  // The newly added tab should not be in the group.
  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(0).has_value());
  EXPECT_TRUE(tabstrip()->GetTabGroupForTab(1).has_value());
  EXPECT_FALSE(tabstrip()->GetTabGroupForTab(2).has_value());

  tabstrip()->CloseAllTabs();
}

// When inserting a WebContents, if a group is specified, the new tab should be
// added to that group.
TEST_F(TabStripModelTest, InsertWebContentsAtWithGroupGroups) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(0), true);
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), false);
  tabstrip()->AddToNewGroup({0, 1});
  std::optional<tab_groups::TabGroupId> group =
      tabstrip()->GetTabGroupForTab(0);

  tabstrip()->InsertWebContentsAt(1, CreateWebContentsWithID(2),
                                  AddTabTypes::ADD_NONE, group);

  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), group);
  EXPECT_EQ("0 2 1", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, NewTabWithGroup) {
  PrepareTabs(tabstrip(), 3);
  auto group = tabstrip()->AddToNewGroup({1});

  tabstrip()->AddWebContents(CreateWebContentsWithID(3), 2,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE,
                             group);
  EXPECT_EQ("0 1 3 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, NewTabWithGroupDeletedCorrectly) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  tabstrip()->InsertWebContentsAt(1, CreateWebContents(), AddTabTypes::ADD_NONE,
                                  tabstrip()->GetTabGroupForTab(0));

  tabstrip()->RemoveFromGroup({1});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1U);
  tabstrip()->RemoveFromGroup({0});
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 0U);

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, NewTabWithoutIndexInsertsAtEndOfGroup) {
  PrepareTabs(tabstrip(), 3);
  auto group = tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->AddWebContents(CreateWebContentsWithID(3), -1,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE,
                             group);
  EXPECT_EQ("0 1 3 2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, DiscontinuousNewTabIndexTooHigh) {
  PrepareTabs(tabstrip(), 3);
  auto group = tabstrip()->AddToNewGroup({0, 1});

  tabstrip()->AddWebContents(CreateWebContentsWithID(3), 3,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE,
                             group);
  EXPECT_EQ("0 1 3 2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, DiscontinuousNewTabIndexTooLow) {
  PrepareTabs(tabstrip(), 3);
  auto group = tabstrip()->AddToNewGroup({1, 2});

  tabstrip()->AddWebContents(CreateWebContentsWithID(3), 0,
                             ui::PAGE_TRANSITION_TYPED, AddTabTypes::ADD_NONE,
                             group);
  EXPECT_EQ("0 3 1 2", GetTabStripStateString(tabstrip()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, CreateGroupSetsVisualData) {
  std::vector<tab_groups::TabGroupColorId> all_colors =
      TabGroupModel::GetColorOrdering();
  PrepareTabs(tabstrip(), all_colors.size() + 1);

  // Expect groups to cycle through the available color set.
  int index = 0;
  for (tab_groups::TabGroupColorId color : all_colors) {
    const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({index});
    EXPECT_EQ(
        tabstrip()->group_model()->GetTabGroup(group)->visual_data()->color(),
        color);
    ++index;
  }

  // Expect the last group to cycle back to the first color.
  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({index});
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group)->visual_data()->color(),
      all_colors.front());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, SetVisualDataForGroup) {
  PrepareTabs(tabstrip(), 1);
  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});

  const tab_groups::TabGroupVisualData new_data(
      u"Foo", tab_groups::TabGroupColorId::kCyan);
  tabstrip()->ChangeTabGroupVisuals(group, new_data);
  const tab_groups::TabGroupVisualData* data =
      tabstrip()->group_model()->GetTabGroup(group)->visual_data();
  EXPECT_EQ(data->title(), new_data.title());
  EXPECT_EQ(data->color(), new_data.color());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, VisualDataChangeNotifiesObservers) {
  PrepareTabs(tabstrip(), 1);
  const tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({0});

  // Check that we are notified about the placeholder
  // tab_groups::TabGroupVisualData.
  ASSERT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group).contents_update_count);

  const tab_groups::TabGroupVisualData new_data(
      u"Foo", tab_groups::TabGroupColorId::kBlue);
  tabstrip()->ChangeTabGroupVisuals(group, new_data);

  // Now check that we are notified when we change it, once at creation
  // and once from the explicit update.
  ASSERT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(2, observer()->group_update(group).visuals_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabToStartOfGroupDoesNotChangeGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group = tabstrip()->AddToNewGroup({1, 2, 3});

  tabstrip()->MoveWebContentsAt(2, 1, false);
  EXPECT_EQ("0 2 1 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabToMiddleOfGroupDoesNotChangeGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group = tabstrip()->AddToNewGroup({1, 2, 3});

  tabstrip()->MoveWebContentsAt(1, 2, false);
  EXPECT_EQ("0 2 1 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabToEndOfGroupDoesNotChangeGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group = tabstrip()->AddToNewGroup({1, 2, 3});

  tabstrip()->MoveWebContentsAt(2, 3, false);
  EXPECT_EQ("0 1 3 2 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabOutsideOfGroupToStartOfTabstripClearsGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group = tabstrip()->AddToNewGroup({1, 2, 3});

  tabstrip()->MoveWebContentsAt(1, 0, false);
  EXPECT_EQ("1 0 2 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabOutsideOfGroupToEndOfTabstripClearsGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group = tabstrip()->AddToNewGroup({1, 2, 3});

  tabstrip()->MoveWebContentsAt(3, 4, false);
  EXPECT_EQ("0 1 2 4 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(3));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(4));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingTabBetweenUngroupedTabsClearsGroup) {
  PrepareTabs(tabstrip(), 5);
  tabstrip()->AddToNewGroup({0, 1, 2});

  tabstrip()->MoveWebContentsAt(1, 3, false);
  EXPECT_EQ("0 2 3 1 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(3));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(4));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingUngroupedTabBetweenGroupsDoesNotAssignGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group1 = tabstrip()->AddToNewGroup({1, 2});
  const auto group2 = tabstrip()->AddToNewGroup({3, 4});

  tabstrip()->MoveWebContentsAt(0, 2, false);
  EXPECT_EQ("1 2 0 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group1, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       MovingUngroupedTabBetweenGroupAndUngroupedDoesNotAssignGroup) {
  PrepareTabs(tabstrip(), 4);
  const auto group = tabstrip()->AddToNewGroup({1, 2});

  tabstrip()->MoveWebContentsAt(0, 2, false);
  EXPECT_EQ("1 2 0 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       MovingUngroupedTabBetweenUngroupedAndGroupDoesNotAssignGroup) {
  PrepareTabs(tabstrip(), 4);
  const auto group = tabstrip()->AddToNewGroup({2, 3});

  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_EQ("1 0 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       MovingGroupMemberBetweenTwoDifferentGroupsClearsGroup) {
  PrepareTabs(tabstrip(), 6);
  const auto group1 = tabstrip()->AddToNewGroup({0, 1});
  const auto group2 = tabstrip()->AddToNewGroup({2, 3});
  const auto group3 = tabstrip()->AddToNewGroup({4, 5});

  tabstrip()->MoveWebContentsAt(0, 3, false);
  EXPECT_EQ("1 2 3 0 4 5", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group1, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(3));
  EXPECT_EQ(group3, tabstrip()->GetTabGroupForTab(4));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       MovingSingleTabGroupBetweenTwoGroupsDoesNotClearGroup) {
  PrepareTabs(tabstrip(), 5);
  const auto group1 = tabstrip()->AddToNewGroup({0});
  const auto group2 = tabstrip()->AddToNewGroup({1, 2});
  const auto group3 = tabstrip()->AddToNewGroup({3, 4});

  tabstrip()->MoveWebContentsAt(0, 2, false);
  EXPECT_EQ("1 2 0 3 4", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group1, tabstrip()->GetTabGroupForTab(2));
  EXPECT_EQ(group3, tabstrip()->GetTabGroupForTab(3));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingUngroupedTabIntoGroupSetsGroup) {
  PrepareTabs(tabstrip(), 3);
  const auto group = tabstrip()->AddToNewGroup({1, 2});

  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_EQ("1 0 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group, tabstrip()->GetTabGroupForTab(2));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MovingGroupedTabIntoGroupChangesGroup) {
  PrepareTabs(tabstrip(), 3);
  tabstrip()->AddToNewGroup({0});
  const auto group2 = tabstrip()->AddToNewGroup({1, 2});

  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_EQ("1 0 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(0));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(1));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(2));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveWebContentsAtCorrectlyRemovesGroupEntries) {
  PrepareTabs(tabstrip(), 3);
  tabstrip()->AddToNewGroup({0});
  const auto group2 = tabstrip()->AddToNewGroup({1, 2});

  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_EQ("1 0 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(1));
  const std::vector<tab_groups::TabGroupId> expected_groups{group2};
  EXPECT_EQ(expected_groups, tabstrip()->group_model()->ListTabGroups());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveWebContentsAtCorrectlySendsGroupChangedEvent) {
  PrepareTabs(tabstrip(), 3);

  const tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({0});
  const tab_groups::TabGroupId group2 = tabstrip()->AddToNewGroup({1, 2});

  EXPECT_EQ(2u, observer()->group_updates().size());
  EXPECT_EQ(1, observer()->group_update(group1).contents_update_count);
  EXPECT_EQ(2, observer()->group_update(group2).contents_update_count);

  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_EQ("1 0 2", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(group2, tabstrip()->GetTabGroupForTab(1));

  // group1 should be deleted. group2 should have an update.
  EXPECT_EQ(1u, observer()->group_updates().size());
  EXPECT_EQ(3, observer()->group_update(group2).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveWebContentsAtCorrectlySendsGroupClearedEvent) {
  PrepareTabs(tabstrip(), 3);

  const tab_groups::TabGroupId group1 = tabstrip()->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = tabstrip()->AddToNewGroup({2});
  EXPECT_EQ(2u, observer()->group_updates().size());
  EXPECT_EQ(2, observer()->group_update(group1).contents_update_count);
  EXPECT_EQ(1, observer()->group_update(group2).contents_update_count);

  tabstrip()->MoveWebContentsAt(0, 2, false);
  EXPECT_EQ("1 2 0", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(std::nullopt, tabstrip()->GetTabGroupForTab(2));

  // The tab should be removed from group1 but not added to group2.
  EXPECT_EQ(2u, observer()->group_updates().size());
  EXPECT_EQ(3, observer()->group_update(group1).contents_update_count);
  EXPECT_EQ(1, observer()->group_update(group2).contents_update_count);

  observer()->ClearStates();
  tabstrip()->CloseAllTabs();
}

// Ensure that the opener for a tab never refers to a dangling WebContents.
// Regression test for crbug.com/40052517.
TEST_F(TabStripModelTest, DanglingOpener) {
  PrepareTabs(tabstrip(), 2);

  tabs::TabInterface* tab_1 = tabstrip()->GetTabAtIndex(0);
  tabs::TabInterface* tab_2 = tabstrip()->GetTabAtIndex(1);
  WebContents* contents_2 = tab_2->GetContents();
  ASSERT_TRUE(tab_1);
  ASSERT_TRUE(tab_2);

  // Set the openers for the two tabs to each other.
  tabstrip()->SetOpenerOfTabAt(0, tab_2);
  tabstrip()->SetOpenerOfTabAt(1, tab_1);
  EXPECT_EQ("0 1", GetTabStripStateString(tabstrip()));

  // Move the first tab to the end of the tab tabstrip()->
  EXPECT_EQ(1,
            tabstrip()->MoveWebContentsAt(0, 1, false /* select_after_move */));
  EXPECT_EQ("1 0", GetTabStripStateString(tabstrip()));

  // Replace the WebContents at index 0 with a new WebContents.
  std::unique_ptr<WebContents> replaced_contents =
      tabstrip()->DiscardWebContents(contents_2, CreateWebContentsWithID(5));
  EXPECT_EQ(contents_2, replaced_contents.get());
  replaced_contents.reset();
  EXPECT_EQ("5 0", GetTabStripStateString(tabstrip()));
  ASSERT_TRUE(contents_2);

  // Ensure the opener for the tab at index 0 isn't dangling. It should be null
  // instead.
  tabs::TabInterface* opener = tabstrip()->GetOpenerOfTabAt(0);
  EXPECT_FALSE(opener);

  tabstrip()->CloseAllTabs();
}

class TabToWindowTestTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  bool CanMoveTabsToWindow(const std::vector<int>& indices) override {
    for (int index : indices) {
      can_move_calls_.push_back(index);
    }
    return true;
  }

  void MoveTabsToNewWindow(const std::vector<int>& indices) override {
    for (int index : indices) {
      move_calls_.push_back(index);
    }
  }

  void MoveGroupToNewWindow(const tab_groups::TabGroupId& group) override {}

  void OnRemovingAllTabsFromGroups(
      const std::vector<tab_groups::TabGroupId>& group_ids,
      base::OnceCallback<void()> callback) override {
    removing_all_tabs_calls_.push_back(group_ids);
    std::move(callback).Run();
  }

  std::vector<int> can_move_calls() { return can_move_calls_; }
  std::vector<int> move_calls() { return move_calls_; }
  const std::vector<std::vector<tab_groups::TabGroupId>>&
  removing_all_tabs_calls() const {
    return removing_all_tabs_calls_;
  }

 private:
  std::vector<int> can_move_calls_;
  std::vector<int> move_calls_;
  std::vector<std::vector<tab_groups::TabGroupId>> removing_all_tabs_calls_;
};

// Sanity check to ensure that the "Move Tabs to Window" command talks to
// the delegate correctly.
TEST_F(TabStripModelTest, MoveTabsToNewWindow) {
  TabToWindowTestTabStripModelDelegate delegate;
  TabStripModel tabstrip(&delegate, profile());
  PrepareTabs(&tabstrip, 3);

  EXPECT_EQ(delegate.can_move_calls().size(), 0u);
  EXPECT_EQ(delegate.move_calls().size(), 0u);

  EXPECT_TRUE(tabstrip.IsContextMenuCommandEnabled(
      tabstrip.GetTabAtIndex(2), TabStripModel::CommandMoveTabsToNewWindow));

  // ASSERT and not EXPECT since we're accessing back() later.
  ASSERT_EQ(delegate.can_move_calls().size(), 1u);
  EXPECT_EQ(delegate.move_calls().size(), 0u);
  EXPECT_EQ(delegate.can_move_calls().back(), 2);

  tabstrip.ExecuteContextMenuCommand(tabstrip.GetTabAtIndex(0),
                                     TabStripModel::CommandMoveTabsToNewWindow);
  // Whether ExecuteCommand checks if the command is valid or not is an
  // implementation detail, so let's not be brittle.
  EXPECT_GT(delegate.can_move_calls().size(), 0u);
  ASSERT_EQ(delegate.move_calls().size(), 1u);
  EXPECT_EQ(delegate.move_calls().back(), 0);

  tabstrip.CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveTabsToNewWindow_WithGroup) {
  TabToWindowTestTabStripModelDelegate delegate;
  TabStripModel tabstrip(&delegate, profile());
  PrepareTabs(&tabstrip, 3);

  tab_groups::TabGroupId group_id = tabstrip.AddToNewGroup({0});

  EXPECT_TRUE(tabstrip.IsContextMenuCommandEnabled(
      tabstrip.GetTabAtIndex(0), TabStripModel::CommandMoveTabsToNewWindow));

  tabstrip.ExecuteContextMenuCommand(tabstrip.GetTabAtIndex(0),
                                     TabStripModel::CommandMoveTabsToNewWindow);

  // Moving tabs in a group to a new window must not trigger group deletion
  // confirmation.
  EXPECT_TRUE(delegate.removing_all_tabs_calls().empty());
  EXPECT_EQ(delegate.move_calls().size(), 1u);
  EXPECT_EQ(delegate.move_calls().back(), 0);
  EXPECT_FALSE(tabstrip.group_model()->GetTabGroup(group_id)->IsGroupClosing());

  tabstrip.CloseAllTabs();
}

TEST_F(TabStripModelTest, SurroundingGroupAtIndex) {
  PrepareTabs(tabstrip(), 4);

  auto group1 = tabstrip()->AddToNewGroup({1, 2});
  tabstrip()->AddToNewGroup({3});

  EXPECT_EQ(std::nullopt, tabstrip()->GetSurroundingTabGroup(0));
  EXPECT_EQ(std::nullopt, tabstrip()->GetSurroundingTabGroup(1));
  EXPECT_EQ(group1, tabstrip()->GetSurroundingTabGroup(2));
  EXPECT_EQ(std::nullopt, tabstrip()->GetSurroundingTabGroup(3));
  EXPECT_EQ(std::nullopt, tabstrip()->GetSurroundingTabGroup(4));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ActivateRecordsStartTime) {
  PrepareTabs(tabstrip(), 2);

  // PrepareTabs should leave the last tab active.
  ASSERT_EQ(tabstrip()->GetActiveWebContents(),
            tabstrip()->GetWebContentsAt(1));
  ASSERT_FALSE(HasTabSwitchStartTimeAtIndex(0));
  ASSERT_FALSE(HasTabSwitchStartTimeAtIndex(1));

  // ActivateTabAt should only update the start time if the active tab changes.
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(0));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(1));
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(0));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(1));
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(0));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(1));
}

TEST_F(TabStripModelTest, ActivateRecordsStartTime_UnSplitToSplit) {
  // Create 3 tabs with a split containing tabs 1 and 2.
  PrepareTabs(tabstrip(), 3);
  ASSERT_EQ(tabstrip()->GetActiveWebContents(),
            tabstrip()->GetWebContentsAt(2));
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // ActivateTabAt should update the start time when the tab outside the split
  // becomes active.
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(0));
  tabstrip()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(0));
}

TEST_F(TabStripModelTest, ActivateRecordsStartTime_SplitToUnSplit) {
  // Create 3 tabs with a split containing tabs 1 and 2.
  PrepareTabs(tabstrip(), 3);
  ASSERT_EQ(tabstrip()->GetActiveWebContents(),
            tabstrip()->GetWebContentsAt(2));
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(0);

  // ActivateTabAt should update the start time when a tab in the split becomes
  // active. Only the tab that was activated should get a start time.
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(1));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(2));
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(1));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(2));
}

TEST_F(TabStripModelTest, ActivateRecordsStartTime_SplitToSameSplit) {
  // Create 3 tabs with a split containing tabs 1 and 2.
  PrepareTabs(tabstrip(), 3);
  ASSERT_EQ(tabstrip()->GetActiveWebContents(),
            tabstrip()->GetWebContentsAt(2));
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // ActivateTabAt should not update the start time when the other tab in the
  // split becomes active.
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(1));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(2));
  tabstrip()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(1));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(2));
}

TEST_F(TabStripModelTest, ActivateRecordsStartTime_SplitToOtherSplit) {
  // Create 4 tabs, with a split containing tabs 0 and 1, and a split containing
  // tabs 2 and 3.
  PrepareTabs(tabstrip(), 4);
  ASSERT_EQ(tabstrip()->GetActiveWebContents(),
            tabstrip()->GetWebContentsAt(3));
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // ActivateTabAt should update the start time when a tab in the other split
  // becomes active. Only the tab that was activated should get a start time.
  ASSERT_FALSE(HasTabSwitchStartTimeAtIndex(2));
  ASSERT_FALSE(HasTabSwitchStartTimeAtIndex(3));
  tabstrip()->ActivateTabAt(
      2, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(HasTabSwitchStartTimeAtIndex(2));
  EXPECT_FALSE(HasTabSwitchStartTimeAtIndex(3));
}

TEST_F(TabStripModelTest, ToggleSiteMuted) {
  GURL url("https://example.com/");
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile());

  std::unique_ptr<WebContents> new_tab_contents = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents.get())
      ->SetLastCommittedURL(url);

  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // Validate if the mute site menu item shows up and the site is unmuted
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandToggleSiteMuted));
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Validate if toggling the state successfully mutes the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteInContentSettingExceptionList(settings, url,
                                                  ContentSettingsType::SOUND));

  // Toggling the state again to successfully unmute the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_FALSE(IsSiteInContentSettingExceptionList(settings, url,
                                                   ContentSettingsType::SOUND));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ToggleSiteMutedWithLessSpecificRule) {
  GURL url("https://example.com/");
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile());

  std::unique_ptr<WebContents> new_tab_contents = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents.get())
      ->SetLastCommittedURL(url);

  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // Validate if the mute site menu item shows up and the site is unmuted
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandToggleSiteMuted));
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Add a wildcard to mute all HTTPS sites as a custom behavior
  ContentSettingsPattern primary_pattern =
      ContentSettingsPattern::FromString("https://*");
  ContentSettingsPattern secondary_pattern =
      ContentSettingsPattern::FromString("*");
  settings->SetContentSettingCustomScope(primary_pattern, secondary_pattern,
                                         ContentSettingsType::SOUND,
                                         CONTENT_SETTING_BLOCK);
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Validate we are able to unmute the site (with the wildcard custom behavior)
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteInContentSettingExceptionList(settings, url,
                                                  ContentSettingsType::SOUND));

  // Validate we are able to mute the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Validate we are able to unmute the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteInContentSettingExceptionList(settings, url,
                                                  ContentSettingsType::SOUND));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ToggleSiteMutedWithOtherDisjointRule) {
  GURL url("https://example.com/");
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile());

  std::unique_ptr<WebContents> new_tab_contents = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents.get())
      ->SetLastCommittedURL(url);

  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  // Validate if the mute site menu item shows up and the site is unmuted
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandToggleSiteMuted));
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Add a wildcard to mute all HTTPS sites as a custom behavior
  ContentSettingsPattern primary_pattern =
      ContentSettingsPattern::FromString("https://www.google.com");
  ContentSettingsPattern secondary_pattern =
      ContentSettingsPattern::FromString("*");
  settings->SetContentSettingCustomScope(primary_pattern, secondary_pattern,
                                         ContentSettingsType::SOUND,
                                         CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Validate we are able to mute the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteInContentSettingExceptionList(settings, url,
                                                  ContentSettingsType::SOUND));

  // Validate we are able to unmute the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_FALSE(IsSiteInContentSettingExceptionList(settings, url,
                                                   ContentSettingsType::SOUND));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ToggleSiteMutedWithDifferentDefault) {
  GURL url("https://example.com/");
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile());

  std::unique_ptr<WebContents> new_tab_contents = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents.get())
      ->SetLastCommittedURL(url);

  tabstrip()->AddWebContents(std::move(new_tab_contents), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);

  settings->SetDefaultContentSetting(ContentSettingsType::SOUND,
                                     ContentSetting::CONTENT_SETTING_BLOCK);

  // Validate if the mute site menu item shows up and the site is muted
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandToggleSiteMuted));
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  // Validate if toggling the state successfully unmutes the site
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteInContentSettingExceptionList(settings, url,
                                                  ContentSettingsType::SOUND));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ToggleMuteUnmuteMultipleSites) {
  GURL url1("https://example1.com/");
  std::unique_ptr<WebContents> new_tab_contents1 = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents1.get())
      ->SetLastCommittedURL(url1);
  tabstrip()->AddWebContents(std::move(new_tab_contents1), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));

  GURL url2("https://example2.com/");
  std::unique_ptr<WebContents> new_tab_contents2 = CreateWebContents();
  content::WebContentsTester::For(new_tab_contents2.get())
      ->SetLastCommittedURL(url2);
  tabstrip()->AddWebContents(std::move(new_tab_contents2), -1,
                             ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(1)->GetHandle()));

  tabstrip()->SelectTabAt(0);
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(1));

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_TRUE(IsSiteMuted(tabstrip()->GetTabAtIndex(1)->GetHandle()));

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(0)->GetHandle()));
  EXPECT_FALSE(IsSiteMuted(tabstrip()->GetTabAtIndex(1)->GetHandle()));

  // Also test null handles with IsSiteMuted, HasTabMuteOverride,
  // IsTabEffectivelyMuted, and WillContextMenuMuteSites.
  EXPECT_FALSE(IsSiteMuted(tabs::TabHandle::Null()));
  EXPECT_FALSE(HasTabMuteOverride(tabs::TabHandle::Null()));
  EXPECT_FALSE(IsTabEffectivelyMuted(tabs::TabHandle::Null()));
  EXPECT_FALSE(tabstrip()->WillContextMenuMuteSites(tabs::TabHandle::Null()));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ToggleSiteMutedWithPerTabOverride) {
  GURL url("https://example.com/");
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(profile());

  std::unique_ptr<WebContents> contents = CreateWebContents();
  WebContents* raw_contents = contents.get();
  content::WebContentsTester::For(raw_contents)->SetLastCommittedURL(url);
  tabstrip()->AddWebContents(std::move(contents), -1, ui::PAGE_TRANSITION_TYPED,
                             AddTabTypes::ADD_ACTIVE);
  const tabs::TabHandle tab = tabstrip()->GetTabAtIndex(0)->GetHandle();

  // Tab muted via AppleScript on an unmuted site: menu flips to unmute, and
  // toggling clears only the tab override without touching content settings.
  SetTabAudioMuted(raw_contents, true, TabMutedReason::kAppleScript, "");
  EXPECT_FALSE(IsSiteMuted(tab));
  EXPECT_TRUE(HasTabMuteOverride(tab));
  EXPECT_TRUE(IsTabEffectivelyMuted(tab));
  EXPECT_FALSE(tabstrip()->WillContextMenuMuteSites(tab));

  tabstrip()->ExecuteContextMenuCommand(tab,
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(raw_contents->IsAudioMuted());
  EXPECT_EQ(GetTabAudioMutedReason(raw_contents),
            TabMutedReason::kContentSetting);
  EXPECT_FALSE(HasTabMuteOverride(tab));
  EXPECT_FALSE(IsSiteMuted(tab));
  EXPECT_FALSE(IsSiteInContentSettingExceptionList(settings, url,
                                                   ContentSettingsType::SOUND));
  EXPECT_TRUE(tabstrip()->WillContextMenuMuteSites(tab));

  // Tab unmuted via extension on a site blocked by default: menu flips to mute,
  // and toggling clears the tab override without adding a redundant exception.
  settings->SetDefaultContentSetting(ContentSettingsType::SOUND,
                                     ContentSetting::CONTENT_SETTING_BLOCK);
  SetTabAudioMuted(raw_contents, false, TabMutedReason::kExtension, "ext-id");
  EXPECT_TRUE(IsSiteMuted(tab));
  EXPECT_TRUE(HasTabMuteOverride(tab));
  EXPECT_FALSE(IsTabEffectivelyMuted(tab));
  EXPECT_TRUE(tabstrip()->WillContextMenuMuteSites(tab));

  tabstrip()->ExecuteContextMenuCommand(tab,
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_TRUE(raw_contents->IsAudioMuted());
  EXPECT_EQ(GetTabAudioMutedReason(raw_contents),
            TabMutedReason::kContentSetting);
  EXPECT_FALSE(HasTabMuteOverride(tab));
  EXPECT_TRUE(IsSiteMuted(tab));
  EXPECT_FALSE(IsSiteInContentSettingExceptionList(settings, url,
                                                   ContentSettingsType::SOUND));
  EXPECT_FALSE(tabstrip()->WillContextMenuMuteSites(tab));

  // For URLs where HostContentSettingsMap cannot store a per-site exception
  // (e.g. `about:blank`), clearing a per-tab override reconciles the tab with
  // the actual effective site setting rather than desynchronizing them.
  settings->SetDefaultContentSetting(ContentSettingsType::SOUND,
                                     ContentSetting::CONTENT_SETTING_ALLOW);
  content::WebContentsTester::For(raw_contents)
      ->SetLastCommittedURL(GURL("about:blank"));
  SetTabAudioMuted(raw_contents, false, TabMutedReason::kExtension, "ext-id");
  EXPECT_FALSE(IsSiteMuted(tab));
  EXPECT_TRUE(tabstrip()->WillContextMenuMuteSites(tab));

  tabstrip()->ExecuteContextMenuCommand(tab,
                                        TabStripModel::CommandToggleSiteMuted);
  EXPECT_FALSE(IsSiteMuted(tab));
  EXPECT_FALSE(raw_contents->IsAudioMuted());
  EXPECT_EQ(GetTabAudioMutedReason(raw_contents),
            TabMutedReason::kContentSetting);
  EXPECT_FALSE(HasTabMuteOverride(tab));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, AppendTab) {
  MockBrowserWindowInterface bwi;
  delegate()->SetBrowserWindowInterface(&bwi);
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(::testing::Return(tabstrip()));
  ASSERT_TRUE(tabstrip()->empty());

  // Create a 2 tabs to serve as an opener and the previous opener.
  PrepareTabs(tabstrip(), 4);
  ASSERT_EQ(4, tabstrip()->count());

  // Force the opener of tab in index 1 to be tab at index 0.
  tabstrip()->SetOpenerOfTabAt(1, tabstrip()->GetTabAtIndex(0));
  ASSERT_EQ(tabstrip()->GetTabAtIndex(0), tabstrip()->GetOpenerOfTabAt(1));

  // Detach 2 tabs for the test, one for each option.
  std::unique_ptr<tabs::TabModel> tab_model_with_foreground_true =
      tabstrip()->DetachTabAtForInsertion(2);
  tabs::TabInterface* tab_with_foreground_true_ptr =
      tab_model_with_foreground_true.get();
  ASSERT_EQ(3, tabstrip()->count());
  // Tabs not in a tabstrip are not supported - this should CHECK.
  ASSERT_DEATH_IF_SUPPORTED(
      tab_with_foreground_true_ptr->GetBrowserWindowInterface(), "");

  std::unique_ptr<tabs::TabModel> tab_model_with_foreground_false =
      tabstrip()->DetachTabAtForInsertion(2);
  tabs::TabInterface* tab_with_foreground_false_ptr =
      tab_model_with_foreground_false.get();
  ASSERT_EQ(2, tabstrip()->count());
  // Tabs not in a tabstrip are not supported - this should CHECK.
  ASSERT_DEATH_IF_SUPPORTED(
      tab_with_foreground_true_ptr->GetBrowserWindowInterface(), "");

  // Add a 3rd tab using the foreground option. When the foreground option is
  // used, the new tab should become active, and the previous tab should become
  // the opener for the newly active tab.
  tabstrip()->AppendTab(std::move(tab_model_with_foreground_true),
                        /*foreground=*/true);
  EXPECT_TRUE(tabstrip()->ContainsIndex(2));
  EXPECT_EQ(2, tabstrip()->active_index());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1), tabstrip()->GetOpenerOfTabAt(2));
  EXPECT_EQ(tab_with_foreground_true_ptr->GetBrowserWindowInterface()
                ->GetTabStripModel(),
            tabstrip());

  // Add a 4th tab using the non foreground option. this is similar to using the
  // AddType NONE, which should not set the active tab and should not inherit
  // the opener.
  tabstrip()->AppendTab(std::move(tab_model_with_foreground_false),
                        /*foreground=*/false);
  EXPECT_TRUE(tabstrip()->ContainsIndex(3));
  EXPECT_EQ(2, tabstrip()->active_index());
  EXPECT_EQ(nullptr, tabstrip()->GetOpenerOfTabAt(3));
  EXPECT_EQ(tab_with_foreground_false_ptr->GetBrowserWindowInterface()
                ->GetTabStripModel(),
            tabstrip());

  delegate()->SetBrowserWindowInterface(nullptr);
}

TEST_F(TabStripModelTest, SelectionChangedSingleOperationObserverTest) {
  // Add 4 tabs to the tabstrip model
  PrepareTabs(tabstrip(), 4);
  ASSERT_EQ(4, tabstrip()->count());
  tabstrip()->ActivateTabAt(0);

  // Check selection change after insertion.
  tabstrip()->InsertWebContentsAt(0, CreateWebContentsWithID(5),
                                  AddTabTypes::ADD_NONE);
  ObservedSelectionChange change = observer()->GetLatestSelectionChange();

  // Active webcontents and selection list should not change.
  EXPECT_EQ(change.old_tab, tabstrip()->GetTabAtIndex(1)->GetHandle());
  EXPECT_EQ(change.new_tab, tabstrip()->GetTabAtIndex(1)->GetHandle());
  EXPECT_EQ(change.old_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(1)->GetHandle()});
  EXPECT_EQ(change.new_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(1)->GetHandle()});

  // Check selection change after move.
  tabstrip()->MoveWebContentsAt(0, 2, false);
  change = observer()->GetLatestSelectionChange();

  // Active webcontents and selected tab handles should not change.
  EXPECT_EQ(change.old_tab, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(change.new_tab, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(change.old_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(0)->GetHandle()});
  EXPECT_EQ(change.new_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(0)->GetHandle()});

  // Check selection change after move with select_after_move as true.
  tabstrip()->MoveWebContentsAt(1, 0, true);
  change = observer()->GetLatestSelectionChange();

  EXPECT_EQ(change.old_tab, tabstrip()->GetTabAtIndex(1)->GetHandle());
  EXPECT_EQ(change.new_tab, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(change.old_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(1)->GetHandle()});
  EXPECT_EQ(change.new_state.selected_tabs(),
            base::flat_set<tabs::TabHandle>{
                tabstrip()->GetTabAtIndex(0)->GetHandle()});

  observer()->ClearStates();
}

TEST_F(TabStripModelTest, SelectionChangedForMoveGroupWithSelectedTab) {
  // Add 6 tabs to the tabstrip model.
  PrepareTabs(tabstrip(), 6);
  ASSERT_EQ(6, tabstrip()->count());
  tabstrip()->ActivateTabAt(2);

  // Group tabs 1, 2, and 3 into a tab group.
  tab_groups::TabGroupId group = tabstrip()->AddToNewGroup({1, 2, 3});
  ASSERT_EQ(group, tabstrip()->GetTabAtIndex(1)->GetGroup().value());

  tabstrip()->SelectTabAt(0);

  // Verify the selection model before moving the group.
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(2));
  EXPECT_EQ(tabstrip()->selection_model().GetListSelectionModel().active(), 0u);

  // Check selection change after moving the group.
  tabstrip()->MoveGroupTo(group, 2);
  ObservedSelectionChange change = observer()->GetLatestSelectionChange();

  // Active webcontents and selected tab handles should not change.
  EXPECT_EQ(change.old_tab, tabstrip()->GetTabAtIndex(0)->GetHandle());
  EXPECT_EQ(change.new_tab, tabstrip()->GetTabAtIndex(0)->GetHandle());

  const base::flat_set<tabs::TabHandle> expected_selected_tabs = {
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      tabstrip()->GetTabAtIndex(3)->GetHandle(),
  };
  EXPECT_EQ(change.old_state.selected_tabs(), expected_selected_tabs);
  EXPECT_EQ(change.new_state.selected_tabs(), expected_selected_tabs);

  observer()->ClearStates();
}

TEST_F(TabStripModelTest, SelectionChangedForMoveSelectedTabsTo) {
  // Add 6 tabs to the tabstrip model.
  PrepareTabs(tabstrip(), 6);
  ASSERT_EQ(6, tabstrip()->count());
  tabstrip()->ActivateTabAt(2);

  tabstrip()->ActivateTabAt(0);
  tabstrip()->SelectTabAt(2);
  tabstrip()->SelectTabAt(4);

  // Verify the selection model before moving the tabs.
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(0));
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(2));
  EXPECT_TRUE(
      tabstrip()->selection_model().GetListSelectionModel().IsSelected(4));
  EXPECT_EQ(tabstrip()->selection_model().GetListSelectionModel().active(), 4u);

  // Move the selected tabs to index 3.
  tabstrip()->MoveSelectedTabsTo(3, std::nullopt);
  ObservedSelectionChange change = observer()->GetLatestSelectionChange();

  // Active webcontents and selected tab handles should remain consistent.
  EXPECT_EQ(change.old_tab, tabstrip()->GetTabAtIndex(5)->GetHandle());
  EXPECT_EQ(change.new_tab, tabstrip()->GetTabAtIndex(5)->GetHandle());

  const base::flat_set<tabs::TabHandle> expected_selected_tabs = {
      tabstrip()->GetTabAtIndex(3)->GetHandle(),
      tabstrip()->GetTabAtIndex(4)->GetHandle(),
      tabstrip()->GetTabAtIndex(5)->GetHandle(),
  };
  EXPECT_EQ(change.old_state.selected_tabs(), expected_selected_tabs);
  EXPECT_EQ(change.new_state.selected_tabs(), expected_selected_tabs);

  observer()->ClearStates();
}

TEST_F(TabStripModelTest, LifecycleCallbacks_SwitchingTabToSplit) {
  // Create three tabs with a split containing tabs 0 and 1.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(2);

  auto s0 = ExpectWillBecomeHiddenCallbackCount(2, 1);
  auto s2 = ExpectWillDeactivateCallbackCount(2, 1);

  // Set the selection to be the tab inside the split.
  tabstrip()->SelectTabAt(0);

  // Verify that the callback was called for each tab.
  VerifyAndClearCallbacks();
}

TEST_F(TabStripModelTest, LifecycleCallbacks_SwitchingTabAwayFromSplit) {
  // Create three tabs with a split containing tabs 0 and 1.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  auto s0 = ExpectWillBecomeHiddenCallbackCount(0, 1);
  auto s1 = ExpectWillBecomeHiddenCallbackCount(1, 1);
  auto s2 = ExpectWillDeactivateCallbackCount(0, 1);
  auto s3 = ExpectWillDeactivateCallbackCount(1, 0);

  // Set the selection to be the tab outside the split.
  tabstrip()->SelectTabAt(2);

  // Verify that the callback was called for each tab.
  VerifyAndClearCallbacks();
}

TEST_F(TabStripModelTest, LifecycleCallbacks_SwitchingTabWithinSplit) {
  // Create three tabs with a split containing tabs 0 and 1.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  auto s0 = ExpectWillBecomeHiddenCallbackCount(0, 0);
  auto s1 = ExpectWillBecomeHiddenCallbackCount(1, 0);
  auto s2 = ExpectWillDeactivateCallbackCount(0, 1);
  auto s3 = ExpectWillDeactivateCallbackCount(1, 0);

  // Set the selection to be the other tab in the split.
  tabstrip()->SelectTabAt(1);

  // Verify that the callback was called for each tab.
  VerifyAndClearCallbacks();
}

TEST_F(TabStripModelTest, LifecycleCallbacks_UnsplitTabs) {
  // Create three tabs with a split containing tabs 0 and 1.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 3, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  auto s0 = ExpectWillBecomeHiddenCallbackCount(0, 0);
  auto s1 = ExpectWillBecomeHiddenCallbackCount(1, 1);
  auto s2 = ExpectWillDeactivateCallbackCount(0, 0);
  auto s3 = ExpectWillDeactivateCallbackCount(1, 0);

  // Unsplit the tabs.
  tabstrip()->RemoveSplit(split_id);

  // Verify that the callback was called for each tab.
  VerifyAndClearCallbacks();
}

TEST_F(TabStripModelTest, ExtendSelectionTo_SplitTabs) {
  // Create six tabs with a split containing tabs 0 and 1 and another split with
  // tabs 4 and 5.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(4);
  tabstrip()->AddToNewSplit({5}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0s 1s 2 3 4s 5s", GetTabStripStateString(tabstrip()));

  // When active tab is part of a split, the selection should cover the split.
  tabstrip()->ActivateTabAt(1);
  tabstrip()->ExtendSelectionTo(2);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});

  // When index tab is part of a split and selection extends left, the selection
  // should cover the split.
  tabstrip()->ActivateTabAt(2);
  tabstrip()->ExtendSelectionTo(1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});

  // When index tab is part of a split and selection extends right, the
  // selection should cover the split.
  tabstrip()->ActivateTabAt(3);
  tabstrip()->ExtendSelectionTo(4);
  ExpectSelectionIsExactly(tabstrip(), {3, 4, 5});
}

TEST_F(TabStripModelTest, ExtendSelectionTo_MultipleInDifferentDirection) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));
  tabstrip()->ActivateTabAt(2);

  tabstrip()->ExtendSelectionTo(4);
  ExpectSelectionIsExactly(tabstrip(), {2, 3, 4});
  EXPECT_EQ(tabstrip()->active_index(), 4);

  tabstrip()->ExtendSelectionTo(0);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});
  EXPECT_EQ(tabstrip()->active_index(), 0);
}

TEST_F(TabStripModelTest, ExtendSelectionTo_MultipleInSameDirection) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {0}));
  tabstrip()->ActivateTabAt(0);

  tabstrip()->ExtendSelectionTo(1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1});
  EXPECT_EQ(tabstrip()->active_index(), 1);

  tabstrip()->ExtendSelectionTo(2);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});
  EXPECT_EQ(tabstrip()->active_index(), 2);
}

TEST_F(TabStripModelTest, AddSelectionFromAnchorTo_SplitTabs) {
  // Create six tabs with a split containing tabs 0 and 1 and another split with
  // tabs 4 and 5.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(4);
  tabstrip()->AddToNewSplit({5}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddSelectionFromAnchorTo(4);
  ExpectSelectionIsExactly(tabstrip(), {3, 4, 5});
  EXPECT_EQ(tabstrip()->active_index(), 4);

  tabstrip()->ActivateTabAt(2);
  tabstrip()->ExtendSelectionTo(1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});
  EXPECT_EQ(tabstrip()->active_index(), 1);
}

TEST_F(TabStripModelTest,
       AddSelectionFromAnchorTo_MultipleInDifferentDirection) {
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {2}));
  tabstrip()->ActivateTabAt(2);

  tabstrip()->AddSelectionFromAnchorTo(4);
  ExpectSelectionIsExactly(tabstrip(), {2, 3, 4});
  EXPECT_EQ(tabstrip()->active_index(), 4);

  tabstrip()->AddSelectionFromAnchorTo(0);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2, 3, 4});
  EXPECT_EQ(tabstrip()->active_index(), 0);
}

TEST_F(TabStripModelTest, AddSelectionFromModel_SplitActiveTab) {
  // Create four tabs with a split containing tabs 2 and 3.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0 1 2s 3s", GetTabStripStateString(tabstrip()));

  // Set selection from model for the split active tab.
  tabs::TabStripModelSelectionState selection_state(tabstrip());
  selection_state.SetActiveTab(tabstrip()->GetActiveTab());
  selection_state.SetAnchorTab(tabstrip()->GetActiveTab());
  tabstrip()->SetSelectionFromModel(std::move(selection_state));

  // Validate if all the tabs in the split are selected and the
  // active tab remains unchanged.
  ExpectSelectionIsExactly(tabstrip(), {2, 3});
  EXPECT_EQ(tabstrip()->active_index(), 3);
}

TEST_F(TabStripModelTest, AddSelectionFromAnchorTo_SplitTab) {
  // Create six tabs with a split containing tabs 0 and 1.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 6, 0, {0}));
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  ui::ListSelectionModel selection_model;
  selection_model.AddIndexToSelection(3);
  selection_model.set_anchor(3);
  selection_model.set_active(3);
  tabstrip()->SetSelectionFromModel(selection_model);
  ExpectSelectionIsExactly(tabstrip(), {3});
  tabstrip()->AddSelectionFromAnchorTo(1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2, 3});
}

TEST_F(TabStripModelTest, SelectTabAt_SplitTabs) {
  // Create four tabs with a split containing tabs 2 and 3.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0 1 2s 3s", GetTabStripStateString(tabstrip()));

  // When selected tab is part of a split, both tabs in the split are selected.
  tabstrip()->ActivateTabAt(1);
  tabstrip()->SelectTabAt(2);
  ExpectSelectionIsExactly(tabstrip(), {1, 2, 3});
}

TEST_F(TabStripModelTest, DeselectTabAt_SplitTabs) {
  // Create four tabs with a split containing tabs 2 and 3.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0 1 2s 3s", GetTabStripStateString(tabstrip()));

  // When deselected tab is part of a split, both tabs in the split are
  // deselected.
  tabstrip()->ActivateTabAt(0);
  tabstrip()->SelectTabAt(2);
  tabstrip()->DeselectTabAt(2);
  ExpectSelectionIsExactly(tabstrip(), {0});
}

TEST_F(TabStripModelTest, DeselectTabAt_CantDeselectOnlySelectedSplitTabs) {
  // Create four tabs with a split containing tabs 2 and 3.
  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(tabstrip(), 4, 0, {0}));
  tabstrip()->ActivateTabAt(3);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_EQ("0 1 2s 3s", GetTabStripStateString(tabstrip()));

  // When deselected part of a split tab when no other tabs are selected,
  // nothing happens.
  tabstrip()->ActivateTabAt(2);
  tabstrip()->DeselectTabAt(2);
  ExpectSelectionIsExactly(tabstrip(), {2, 3});
}

TEST_F(TabStripModelTest, RemoveSplitInSelectionActivatesRemainingTab) {
  // Add 6 tabs to the tabstrip model. The first 4 tabs will be selected with
  // the tab at index 1 as the active tab. Tabs 1 and 2 are in a split view.
  PrepareTabs(tabstrip(), 6);
  ASSERT_EQ(6, tabstrip()->count());
  tabstrip()->ActivateTabAt(1);
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(3);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(2);
  tabstrip()->SelectTabAt(1);

  // Verify the selection model before closing the tab.
  EXPECT_EQ(tabstrip()->active_index(), 1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2, 3});

  // Close the right half of the split tab.
  tabstrip()->CloseWebContentsAt(2, TabCloseTypes::CLOSE_NONE);

  // Verify that the other half of the split is active and 3 tabs are selected.
  EXPECT_EQ(tabstrip()->active_index(), 1);
  ExpectSelectionIsExactly(tabstrip(), {0, 1, 2});
}

TEST_F(TabStripModelTest, RemoveSplitUnselectsNonActiveTab) {
  // Add 4 tabs to the tabstrip model. Tabs 1 and 2 are in a split view and
  // active/selected.
  PrepareTabs(tabstrip(), 4);
  ASSERT_EQ(4, tabstrip()->count());
  tabstrip()->ActivateTabAt(1);
  split_tabs::SplitTabId split_tab_id = tabstrip()->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Verify the selection model before closing the tab.
  EXPECT_EQ(tabstrip()->active_index(), 1);
  ExpectSelectionIsExactly(tabstrip(), {1, 2});

  // Unsplit the tabs
  tabstrip()->RemoveSplit(split_tab_id);

  // Verify that only the active tab (1) is selected.
  EXPECT_EQ(tabstrip()->active_index(), 1);
  ExpectSelectionIsExactly(tabstrip(), {1});
}

TEST_F(TabStripModelTest, SplitSelectionTestFromModel) {
  TestTabStripModelDelegate delegate;
  TabStripModel tabstrip(&delegate, profile());
  EXPECT_TRUE(tabstrip.empty());

  ASSERT_NO_FATAL_FAILURE(
      PrepareTabstripForSelectionTest(&tabstrip, 10, 5, {2, 3, 6, 7}));

  tabstrip.ActivateTabAt(6,
                         TabStripUserGestureDetails(
                             TabStripUserGestureDetails::GestureType::kOther));

  tabstrip.AddToNewSplit({7}, split_tabs::SplitTabVisualData(),
                         split_tabs::SplitTabCreatedSource::kToolbarButton);

  tabstrip.ActivateTabAt(2,
                         TabStripUserGestureDetails(
                             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip.AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                         split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Pass in only one of the selected tabs in the splits.
  PrepareTabstripForSelectionTest(&tabstrip, 0, 0, {6, 2});
  ui::ListSelectionModel::SelectedIndices expected_sel_indices;
  expected_sel_indices.insert(6);
  expected_sel_indices.insert(7);
  expected_sel_indices.insert(1);
  expected_sel_indices.insert(2);

  EXPECT_EQ(
      tabstrip.selection_model().GetListSelectionModel().selected_indices(),
      expected_sel_indices);
}

TEST_F(TabStripModelTest, RemoveLeftTabInSplitActivatesRemainingTab) {
  // Add 4 tabs to the tabstrip model. Tabs 0 and 1 are in a split view.
  PrepareTabs(tabstrip(), 4);
  ASSERT_EQ(4, tabstrip()->count());
  tabstrip()->ActivateTabAt(0);
  tabstrip()->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Verify the selection model before closing the tab.
  EXPECT_EQ("0s 1s 2 3", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->active_index(), 0);
  ExpectSelectionIsExactly(tabstrip(), {0, 1});

  // Close the left half of the split tab.
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);

  // Verify that the other half of the split is now active.
  EXPECT_EQ(tabstrip()->active_index(), 0);
  ExpectSelectionIsExactly(tabstrip(), {0});
}

TEST_F(TabStripModelTest,
       RemoveRightTabInSplitActivatesRemainingTabNotBackgroundTab) {
  // Add 3 tabs to the tabstrip model. Tabs 0 and 2 are in a split view.
  PrepareTabs(tabstrip(), 3);
  tabstrip()->ActivateTabAt(0);

  // Create split with tabs 0 and 2.
  tabstrip()->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ActivateTabAt(1);
  EXPECT_EQ("0s 2s 1", GetTabStripStateString(tabstrip()));
  EXPECT_EQ(tabstrip()->active_index(), 1);

  // Close the right side of split (tab 2).
  tabstrip()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);

  // Tab 0 (other split half) should be active, NOT tab 1 (background tab).
  EXPECT_EQ(tabstrip()->active_index(), 0);
  ExpectSelectionIsExactly(tabstrip(), {0});
}

TEST_F(TabStripModelTest, IteratorTest) {
  // Get the iterator without any tabs being present.
  TabStripModel::TabIterator it = tabstrip()->begin();
  EXPECT_EQ(*it, nullptr);
  EXPECT_EQ(it, tabstrip()->end());

  // Add only one unpinned tab
  PrepareTabstripForSelectionTest(tabstrip(), 1, 0, {0});
  it = tabstrip()->begin();
  EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(0));
  EXPECT_EQ(++it, tabstrip()->end());

  // Add 4 tabs to the tabstrip model. Tabs 0 and 1 are in a split view.
  PrepareTabstripForSelectionTest(tabstrip(), 50, 10, {0});

  tabstrip()->AddToNewGroup({15, 16});
  tabstrip()->AddToNewGroup({25, 26});
  tabstrip()->AddToNewGroup({40});

  it = tabstrip()->begin();
  int i = 0;
  while (it != tabstrip()->end()) {
    EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(i++));
    it++;
  }
  EXPECT_EQ(i, tabstrip()->count());
}

TEST_F(TabStripModelTest, IteratorTestPinnedTab) {
  // Add only one unpinned tab
  PrepareTabstripForSelectionTest(tabstrip(), 10, 10, {0});

  TabStripModel::TabIterator it = tabstrip()->begin();
  int i = 0;
  while (it != tabstrip()->end()) {
    EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(i++));
    it++;
  }
  EXPECT_EQ(i, tabstrip()->count());
}

TEST_F(TabStripModelTest, IteratorTestGroupOnlyTabs) {
  // Add only one unpinned tab
  PrepareTabstripForSelectionTest(tabstrip(), 5, 0, {0});
  tabstrip()->AddToNewGroup({0, 1, 2, 3, 4});

  TabStripModel::TabIterator it = tabstrip()->begin();
  int i = 0;
  while (it != tabstrip()->end()) {
    EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(i++));
    it++;
  }
  EXPECT_EQ(i, tabstrip()->count());
}

TEST_F(TabStripModelTest, IteratorTestAt) {
  PrepareTabstripForSelectionTest(tabstrip(), 10, 2, {0});
  tabstrip()->AddToNewGroup({4, 5, 6});

  for (int start_index = 0; start_index < tabstrip()->count(); ++start_index) {
    tabs::TabInterface* start_tab = tabstrip()->GetTabAtIndex(start_index);
    TabStripModel::TabIterator it = tabstrip()->at(start_tab);
    int current_index = start_index;
    while (it != tabstrip()->end()) {
      EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(current_index++));
      ++it;
    }
    EXPECT_EQ(current_index, tabstrip()->count());
  }

  // Iterate backwards from end() to begin().
  auto it = tabstrip()->end();
  for (int i = tabstrip()->count() - 1; i >= 0; --i) {
    --it;
    EXPECT_EQ(*it, tabstrip()->GetTabAtIndex(i));
  }
  EXPECT_EQ(it, tabstrip()->begin());
}

TEST_F(TabStripModelTest, GetTabsAtIndices) {
  // Add a bunch of tabs.
  PrepareTabstripForSelectionTest(tabstrip(), 7, 2, {0});
  tabstrip()->AddToNewGroup({3, 4, 5});
  tabstrip()->ActivateTabAt(
      4, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  tabstrip()->AddToNewSplit(std::vector<int>{5},
                            split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_EQ("0p 1p 2 3g0 4g0s 5g0s 6",
            GetTabStripStateString(tabstrip(), true));

  std::vector<tabs::TabInterface*> tabs{
      tabstrip()->GetTabAtIndex(1), tabstrip()->GetTabAtIndex(3),
      tabstrip()->GetTabAtIndex(4), tabstrip()->GetTabAtIndex(6)};
  EXPECT_EQ(tabs, tabstrip()->GetTabsAtIndices({1, 3, 4, 6}));
}

TEST_F(TabStripModelTest, TestSelectionModelAccessor) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 10,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {2, 4, 6, 8});

  ui::ListSelectionModel expected_model;
  expected_model.AddIndexToSelection(2);
  expected_model.AddIndexToSelection(4);
  expected_model.AddIndexToSelection(6);
  expected_model.AddIndexToSelection(8);
  expected_model.set_active(2);
  expected_model.set_anchor(2);

  EXPECT_EQ(expected_model,
            tabstrip()->selection_model().GetListSelectionModel());
}

// A TestTabStripModelDelegate that allows controlling when the group
// destruction callback is run.
class CallbackControllingTabStripModelDelegate
    : public TestTabStripModelDelegate {
 public:
  CallbackControllingTabStripModelDelegate() = default;

  void OnGroupsDestruction(const std::vector<tab_groups::TabGroupId>& group_ids,
                           base::OnceCallback<void()> close_callback,
                           bool delete_groups) override {
    callback_ = std::move(close_callback);
  }

  void RunCallback() {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceCallback<void()> callback_;
};

class TabStripModelCallbackTest : public testing::Test {
 public:
  TabStripModelCallbackTest()
      : profile_(std::make_unique<TestingProfile>()),
        delegate_(
            std::make_unique<CallbackControllingTabStripModelDelegate>()) {
    ON_CALL(bwi_, GetTabStripModel())
        .WillByDefault(::testing::Return(tabstrip_.get()));
    ON_CALL(bwi_, GetProfile())
        .WillByDefault(::testing::Return(profile_.get()));
    delegate_->SetBrowserWindowInterface(&bwi_);
    tabstrip_ =
        std::make_unique<TabStripModel>(delegate_.get(), profile_.get());
  }

  std::unique_ptr<content::WebContents> CreateWebContents() {
    return content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                             nullptr);
  }

  TabStripModel* tabstrip() { return tabstrip_.get(); }
  CallbackControllingTabStripModelDelegate* delegate() {
    return delegate_.get();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  testing::NiceMock<MockBrowserWindowInterface> bwi_;
  std::unique_ptr<CallbackControllingTabStripModelDelegate> delegate_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  std::unique_ptr<TabStripModel> tabstrip_;
};

// Tests that if a group or tab is removed before a command is executed, the
// A tab from a group is moved to a new group, but the tab is closed before the
// move is complete.
TEST_F(TabStripModelCallbackTest, MoveTabToNewGroupThenCloseTab) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  tabstrip()->SelectTabAt(0);
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0),
      TabStripModel::CommandAddToNewGroupFromMenuItem));
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0),
      TabStripModel::CommandAddToNewGroupFromMenuItem);
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  delegate()->RunCallback();
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 0u);
  tabstrip()->CloseAllTabs();
}

// A tab from a group is moved to another group, but the tab is closed before
// the move is complete.
TEST_F(TabStripModelCallbackTest, MoveTabToExistingGroupThenCloseTab) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  tab_groups::TabGroupId group2_id = tabstrip()->AddToNewGroup({1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->ExecuteAddToExistingGroupCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(), group2_id);
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  delegate()->RunCallback();
  EXPECT_EQ(
      tabstrip()->group_model()->GetTabGroup(group2_id)->ListTabs().length(),
      1u);
  tabstrip()->CloseAllTabs();
}

// A tab is moved to a group, but the group is deleted before the move is
// complete.
TEST_F(TabStripModelCallbackTest, MoveTabToGroupThenDeleteGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AddToNewGroup({0});
  tab_groups::TabGroupId group2_id = tabstrip()->AddToNewGroup({1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->ExecuteAddToExistingGroupCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(), group2_id);
  tabstrip()->CloseAllTabsInGroup(group2_id);
  delegate()->RunCallback();
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 0u);
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelCallbackTest, MoveMultipleTabsToNewGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabInterface* tab0 = tabstrip()->GetTabAtIndex(0);
  tabs::TabInterface* tab1 = tabstrip()->GetTabAtIndex(1);
  tabs::TabInterface* tab2 = tabstrip()->GetTabAtIndex(2);
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(2);

  tabstrip()->ExecuteContextMenuCommand(tab0->GetHandle(),
                                        TabStripModel::CommandAddToNewGroup);
  EXPECT_EQ(tabstrip()->group_model()->ListTabGroups().size(), 1u);
  tab_groups::TabGroupId group_id =
      tabstrip()->group_model()->ListTabGroups()[0];
  EXPECT_EQ(tab0->GetGroup(), group_id);
  EXPECT_EQ(tab2->GetGroup(), group_id);
  EXPECT_EQ(tab1->GetGroup(), std::nullopt);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), group_id);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), std::nullopt);
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelCallbackTest, MoveMultipleTabsToExistingGroup) {
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabstrip()->AppendWebContents(CreateWebContents(), true);
  tabs::TabInterface* tab0 = tabstrip()->GetTabAtIndex(0);
  tabs::TabInterface* tab1 = tabstrip()->GetTabAtIndex(1);
  tabs::TabInterface* tab2 = tabstrip()->GetTabAtIndex(2);
  tab_groups::TabGroupId existing_group = tabstrip()->AddToNewGroup({1});
  tabstrip()->SelectTabAt(0);
  tabstrip()->SelectTabAt(2);

  tabstrip()->ExecuteAddToExistingGroupCommand(tab0->GetHandle(),
                                               existing_group);
  EXPECT_EQ(tab0->GetGroup(), existing_group);
  EXPECT_EQ(tab1->GetGroup(), existing_group);
  EXPECT_EQ(tab2->GetGroup(), existing_group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(0), existing_group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(1), existing_group);
  EXPECT_EQ(tabstrip()->GetTabGroupForTab(2), existing_group);
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest,
       CommandDuplicatePreservesTabStripOrderWithSplitAndNormalTabs) {
  class RecordingDuplicateDelegate : public TestTabStripModelDelegate {
   public:
    bool CanDuplicateContentsAt(int index) override { return true; }
    WebContents* DuplicateContentsAt(int index) override {
      events.push_back("tab:" + base::NumberToString(index));
      return nullptr;
    }
    void DuplicateSplit(split_tabs::SplitTabId split) override {
      events.push_back("split");
    }
    std::vector<std::string> events;
  };

  RecordingDuplicateDelegate duplicate_delegate;
  TabStripModel model(&duplicate_delegate, profile());
  for (int i = 0; i < 4; ++i) {
    model.AppendWebContents(CreateWebContentsWithID(i), true);
  }
  model.ActivateTabAt(0, TabStripUserGestureDetails(
                             TabStripUserGestureDetails::GestureType::kOther));
  model.AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Select the split tabs (0, 1) and trailing normal tabs (2, 3) out of order.
  model.SelectTabAt(3);
  model.SelectTabAt(0);
  model.SelectTabAt(2);
  model.SelectTabAt(1);

  EXPECT_TRUE(model.IsContextMenuCommandEnabled(
      model.GetTabAtIndex(0)->GetHandle(), TabStripModel::CommandDuplicate));
  model.ExecuteContextMenuCommand(model.GetTabAtIndex(0)->GetHandle(),
                                  TabStripModel::CommandDuplicate);

  EXPECT_THAT(duplicate_delegate.events,
              testing::ElementsAre("split", "tab:2", "tab:3"));
  model.CloseAllTabs();
}

TEST_F(TabStripModelTest, CommandGlicUnshare) {
  tabstrip()->AppendWebContents(CreateWebContentsWithID(1), true);
  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandGlicUnshare));

  // This should not crash (it CHECKs the delegate returns true).
  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(0),
                                        TabStripModel::CommandGlicUnshare);
}

TEST_F(TabStripModelTest, TabStripUIWasSetResetOnObserverRemoval) {
  MockTabStripModelObserver observer;
  tabstrip()->SetTabStripUI(&observer);

  // Removing the UI observer should reset the internal flag.
  tabstrip()->RemoveObserver(&observer);

  // This should not crash (DCHECK failure) if the flag was properly reset.
  MockTabStripModelObserver observer2;
  tabstrip()->SetTabStripUI(&observer2);
  tabstrip()->RemoveObserver(&observer2);
}

TEST_F(TabStripModelTest, ReinsertSplitCollectionVerifyListSelectionModel) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 5,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {0, 2, 3, 4});

  // Make a split and then remove it.
  split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabstrip()->ForgetAllOpeners();

  std::unique_ptr<DetachedTabCollection> detached_split =
      tabstrip()->DetachSplitTabForInsertion(split_id);

  EXPECT_EQ(tabstrip()->active_index(), 0);

  EXPECT_EQ("active=0 anchor=0 selection=0 1 2",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  // Reinsert the split collection and make sure our list selection model
  // got updated.
  tabstrip()->InsertDetachedSplitTabAt(std::move(detached_split), 0, false);

  // Active tab became the split tab
  EXPECT_EQ("active=0 anchor=0 selection=0 1",
            tabstrip()->selection_model().GetListSelectionModel().ToString());
}

TEST_F(TabStripModelTest, ReinsertTabGroupCollectionVerifyListSelectionModel) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 5,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {0, 2, 4});

  // Make a group and then remove it.
  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{1, 2});
  std::unique_ptr<DetachedTabCollection> detached_group =
      tabstrip()->DetachTabGroupForInsertion(group_id);

  EXPECT_EQ(tabstrip()->active_index(), 0);

  EXPECT_EQ("active=0 anchor=0 selection=0 2",
            tabstrip()->selection_model().GetListSelectionModel().ToString());

  // Reinsert the tab group collection and make sure our list selection model
  // got updated.
  tabstrip()->InsertDetachedTabGroupAt(std::move(detached_group), 0);
  // Note the active and anchor did not change.
  EXPECT_EQ("active=2 anchor=2 selection=2 4",
            tabstrip()->selection_model().GetListSelectionModel().ToString());
}

TEST_F(TabStripModelTest, TabGroupCallbackOnTabAdded) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 2,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {0});

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{0});
  TabGroup* const tab_group = tabstrip()->group_model()->GetTabGroup(group_id);

  bool was_notified = false;
  base::CallbackListSubscription subscription =
      tab_group->RegisterOnGroupChanged(base::BindRepeating(
          [](bool* was_notified) { *was_notified = true; }, &was_notified));
  tabstrip()->AddToExistingGroup({1}, group_id);
  EXPECT_TRUE(was_notified);
}

TEST_F(TabStripModelTest, TabGroupCallbackOnTabRemoved) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 2,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {0});

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{0, 1});
  TabGroup* const tab_group = tabstrip()->group_model()->GetTabGroup(group_id);

  bool was_notified = false;
  base::CallbackListSubscription subscription =
      tab_group->RegisterOnGroupChanged(base::BindRepeating(
          [](bool* was_notified) { *was_notified = true; }, &was_notified));
  tabstrip()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  EXPECT_TRUE(was_notified);
}

TEST_F(TabStripModelTest, TabGroupCallbackOnTabMoved) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count*/ 2,
                                  /*pinned_count*/ 0,
                                  /*selected_tabs*/ {0});

  tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup(std::vector<int>{0, 1});
  TabGroup* const tab_group = tabstrip()->group_model()->GetTabGroup(group_id);

  bool was_notified = false;
  base::CallbackListSubscription subscription =
      tab_group->RegisterOnGroupChanged(base::BindRepeating(
          [](bool* was_notified) { *was_notified = true; }, &was_notified));
  tabstrip()->MoveWebContentsAt(0, 1, false);
  EXPECT_TRUE(was_notified);
}

TEST_F(TabStripModelTest, CloseWebContents) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/3,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  content::WebContents* contents_to_close = tabstrip()->GetWebContentsAt(1);
  EXPECT_EQ(3, tabstrip()->count());
  tabstrip()->CloseWebContents(contents_to_close, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(2, tabstrip()->count());
  EXPECT_EQ(TabStripModel::kNoTab,
            tabstrip()->GetIndexOfWebContents(contents_to_close));
}

TEST_F(TabStripModelTest, ContextMenuCommandWindowActivation) {
  testing::NiceMock<MockBrowserWindowInterface> bwi;
  testing::NiceMock<ui::MockBaseWindow> base_window;
  ON_CALL(bwi, GetWindow()).WillByDefault(::testing::Return(&base_window));
  ON_CALL(bwi, GetTabStripModel()).WillByDefault(::testing::Return(tabstrip()));
  delegate()->SetBrowserWindowInterface(&bwi);

  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/5,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});

  // Executing a non-close context menu command on an inactive window should
  // activate it.
  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(false));
  EXPECT_CALL(base_window, Activate()).Times(1);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandNewTabToRight);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  // Executing a context menu command when the window is already active should
  // not call Activate() again.
  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(true));
  EXPECT_CALL(base_window, Activate()).Times(0);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandTogglePinned);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  // Unpinning while inactive should activate the window.
  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(false));
  EXPECT_CALL(base_window, Activate()).Times(1);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandTogglePinned);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  // Submenu commands should also activate an inactive window.
  const tab_groups::TabGroupId group_id = tabstrip()->AddToNewGroup({0});
  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(false));
  EXPECT_CALL(base_window, Activate()).Times(1);
  tabstrip()->ExecuteAddToExistingGroupCommand(
      tabstrip()->GetTabAtIndex(1)->GetHandle(), group_id);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(false));
  EXPECT_CALL(base_window, Activate()).Times(1);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(1)->GetHandle(),
      TabStripModel::CommandAddToSplit);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  // Close commands should not activate an inactive window.
  ON_CALL(base_window, IsActive()).WillByDefault(::testing::Return(false));
  EXPECT_CALL(base_window, Activate()).Times(0);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(4)->GetHandle(),
      TabStripModel::CommandCloseTab);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(2)->GetHandle(),
      TabStripModel::CommandCloseTabsToRight);
  tabstrip()->ExecuteContextMenuCommand(
      tabstrip()->GetTabAtIndex(0)->GetHandle(),
      TabStripModel::CommandCloseOtherTabs);
  testing::Mock::VerifyAndClearExpectations(&base_window);

  delegate()->SetBrowserWindowInterface(nullptr);
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, SingleTabStateHandleOverloads) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/3,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();

  EXPECT_EQ(0, tabstrip()->GetIndexOfTab(tab0));
  EXPECT_EQ(TabStripModel::kNoTab,
            tabstrip()->GetIndexOfTab(tabs::TabHandle::Null()));

  // Opener queries and mutations.
  EXPECT_EQ(nullptr, tabstrip()->GetOpenerOfTab(tab1));
  tabstrip()->SetOpenerOfTab(tab1, tab0.Get());
  EXPECT_EQ(tab0.Get(), tabstrip()->GetOpenerOfTab(tab1));

  // Blocked state.
  EXPECT_FALSE(tab1.Get()->IsBlocked());
  tabstrip()->SetTabBlocked(tab1, true);
  EXPECT_TRUE(tab1.Get()->IsBlocked());
  tabstrip()->SetTabBlocked(tab1, false);
  EXPECT_FALSE(tab1.Get()->IsBlocked());

  // Pinned state (pinning tab2 moves it to index 0; unpinning places it at
  // the start of unpinned tabs, index 0).
  EXPECT_EQ(0, tabstrip()->SetTabPinned(tab2, true));
  EXPECT_TRUE(tab2.Get()->IsPinned());
  EXPECT_EQ(0, tabstrip()->SetTabPinned(tab2, false));
  EXPECT_FALSE(tab2.Get()->IsPinned());

  // Foreground state (including splits).
  EXPECT_TRUE(tabstrip()->IsTabInForeground(tab0));
  EXPECT_FALSE(tabstrip()->IsTabInForeground(tab1));
  tabstrip()->AddToNewSplit({tabstrip()->GetIndexOfTab(tab1)},
                            split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kTabContextMenu);
  EXPECT_TRUE(tabstrip()->IsTabInForeground(tab0));
  EXPECT_TRUE(tabstrip()->IsTabInForeground(tab1));
  EXPECT_FALSE(tabstrip()->IsTabInForeground(tab2));
  tabstrip()->RemoveSplit(tab0.Get()->GetSplit().value());

  // Collapsed group query.
  EXPECT_FALSE(tabstrip()->IsTabCollapsed(tab1));
  const tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup({tabstrip()->GetIndexOfTab(tab1)});
  tabstrip()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Group", tab_groups::TabGroupColorId::kGrey,
                    /*is_collapsed=*/true));
  EXPECT_TRUE(tabstrip()->IsTabCollapsed(tab1));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, SingleTabSelectionHandleOverloads) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/4,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();

  tabstrip()->ActivateTab(tab2);
  EXPECT_EQ(tab2.Get(), tabstrip()->GetActiveTab());
  EXPECT_TRUE(tab2.Get()->IsSelected());
  EXPECT_FALSE(tab0.Get()->IsSelected());

  tabstrip()->SelectTab(tab0);
  EXPECT_EQ(tab0.Get(), tabstrip()->GetActiveTab());
  EXPECT_TRUE(tab0.Get()->IsSelected());
  EXPECT_TRUE(tab2.Get()->IsSelected());

  tabstrip()->DeselectTab(tab2);
  EXPECT_FALSE(tab2.Get()->IsSelected());
  EXPECT_TRUE(tab0.Get()->IsSelected());

  tabstrip()->ExtendSelectionTo(tab2);
  EXPECT_TRUE(tab0.Get()->IsSelected());
  EXPECT_TRUE(tab1.Get()->IsSelected());
  EXPECT_TRUE(tab2.Get()->IsSelected());
  EXPECT_FALSE(tab3.Get()->IsSelected());

  tabstrip()->ActivateTab(tab1);
  tabstrip()->AddSelectionFromAnchorTo(tab3);
  EXPECT_TRUE(tab1.Get()->IsSelected());
  EXPECT_TRUE(tab2.Get()->IsSelected());
  EXPECT_TRUE(tab3.Get()->IsSelected());
  EXPECT_EQ(tab3.Get(), tabstrip()->GetActiveTab());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, CloseAndDetachHandleOverloads) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/5,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();
  tabs::TabHandle tab4 = tabstrip()->GetTabAtIndex(4)->GetHandle();

  // CloseTab(TabHandle)
  tabstrip()->CloseTab(tab1, TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(nullptr, tab1.Get());
  EXPECT_EQ(4, tabstrip()->count());

  // DetachTabForInsertion(TabHandle)
  std::unique_ptr<tabs::TabModel> detached_tab =
      tabstrip()->DetachTabForInsertion(tab2);
  ASSERT_NE(nullptr, detached_tab);
  EXPECT_EQ(tab2, detached_tab->GetHandle());
  EXPECT_EQ(3, tabstrip()->count());
  tabstrip()->AppendTab(std::move(detached_tab), /*foreground=*/false);
  EXPECT_EQ(4, tabstrip()->count());

  // DetachWebContentsForInsertion(TabHandle)
  std::unique_ptr<content::WebContents> detached_contents =
      tabstrip()->DetachWebContentsForInsertion(tab3);
  ASSERT_NE(nullptr, detached_contents);
  EXPECT_EQ(nullptr, tab3.Get());
  EXPECT_EQ(3, tabstrip()->count());

  // DetachAndDeleteWebContents(TabHandle)
  tabstrip()->DetachAndDeleteWebContents(tab4);
  EXPECT_EQ(nullptr, tab4.Get());
  EXPECT_EQ(2, tabstrip()->count());

  // DetachTabsAndCollectionsForInsertion(vector<TabHandle>)
  auto detached_items =
      tabstrip()->DetachTabsAndCollectionsForInsertion({tab2});
  EXPECT_EQ(1u, detached_items.size());
  EXPECT_EQ(1, tabstrip()->count());

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, ContainsTab) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/4,
                                  /*pinned_count=*/1,
                                  /*selected_tabs=*/{0});
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();
  tabstrip()->AddToNewGroup({1});
  tabstrip()->AddToNewSplit({2, 3}, split_tabs::SplitTabVisualData(),
                            split_tabs::SplitTabCreatedSource::kTabContextMenu);

  EXPECT_FALSE(tabstrip()->ContainsTab(tabs::TabHandle::Null()));
  EXPECT_FALSE(tabstrip()->ContainsTab(nullptr));
  EXPECT_TRUE(tabstrip()->ContainsTab(tab0));
  EXPECT_TRUE(tabstrip()->ContainsTab(tab1));
  EXPECT_TRUE(tabstrip()->ContainsTab(tab2));
  EXPECT_TRUE(tabstrip()->ContainsTab(tab3));

  TestTabStripModelDelegate other_delegate;
  TabStripModel other_strip(&other_delegate, profile());
  other_strip.AppendWebContents(CreateWebContents(), true);
  tabs::TabHandle other_tab = other_strip.GetTabAtIndex(0)->GetHandle();
  EXPECT_FALSE(tabstrip()->ContainsTab(other_tab));
  EXPECT_TRUE(other_strip.ContainsTab(other_tab));

  std::unique_ptr<tabs::TabModel> detached =
      tabstrip()->DetachTabAtForInsertion(1);
  EXPECT_FALSE(tabstrip()->ContainsTab(detached->GetHandle()));

  other_strip.CloseAllTabs();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, GroupSplitFocusHandleOverloads) {
  base::test::ScopedFeatureList feature_list(features::kTabGroupsFocusing);
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/4,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  tabs::TabHandle tab0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  tabs::TabHandle tab1 = tabstrip()->GetTabAtIndex(1)->GetHandle();
  tabs::TabHandle tab2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  tabs::TabHandle tab3 = tabstrip()->GetTabAtIndex(3)->GetHandle();

  // AddToNewGroup / AddToExistingGroup / RemoveFromGroup with unsorted handles.
  const tab_groups::TabGroupId group_id =
      tabstrip()->AddToNewGroup({tab2, tab0});
  EXPECT_EQ(group_id, tab0.Get()->GetGroup());
  EXPECT_EQ(group_id, tab2.Get()->GetGroup());
  tabstrip()->AddToExistingGroup({tab1}, group_id);
  EXPECT_EQ(group_id, tab1.Get()->GetGroup());
  tabstrip()->RemoveFromGroup({tab2, tab0, tab1});
  EXPECT_EQ(std::nullopt, tab0.Get()->GetGroup());
  EXPECT_EQ(std::nullopt, tab1.Get()->GetGroup());
  EXPECT_EQ(std::nullopt, tab2.Get()->GetGroup());

  // AddToNewSplit with handles.
  const split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {tab1, tab3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);
  EXPECT_EQ(split_id, tab1.Get()->GetSplit());
  EXPECT_EQ(split_id, tab3.Get()->GetSplit());
  tabstrip()->RemoveSplit(split_id);

  // EnterFocusMode(vector<TabHandle>).
  const tab_groups::TabGroupId ephemeral_group =
      tabstrip()->EnterFocusMode({tab1, tab2});
  EXPECT_EQ(ephemeral_group, tabstrip()->GetFocusedGroup());
  EXPECT_TRUE(tabstrip()->IsEphemeralTabGroup(ephemeral_group));
  tabstrip()->ExitFocusMode();

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, CommandCopyLinks) {
  struct ScopedTestClipboard {
    ScopedTestClipboard() { ui::TestClipboard::CreateForCurrentThread(); }
    ~ScopedTestClipboard() {
      ui::Clipboard::DestroyClipboardForCurrentThread();
    }
  } scoped_test_clipboard;

  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;

  // Tab 0 has an internal URL that cannot be copied.
  std::unique_ptr<content::WebContents> tab0 = CreateWebContents();
  content::WebContentsTester::For(tab0.get())
      ->NavigateAndCommit(GURL("chrome://version"));
  tabstrip()->AppendWebContents(std::move(tab0), true);

  // Tab 1 and 2 have valid URLs.
  std::unique_ptr<content::WebContents> tab1 = CreateWebContents();
  content::WebContentsTester::For(tab1.get())
      ->NavigateAndCommit(GURL("https://example.com/one"));
  tabstrip()->AppendWebContents(std::move(tab1), false);

  std::unique_ptr<content::WebContents> tab2 = CreateWebContents();
  content::WebContentsTester::For(tab2.get())
      ->NavigateAndCommit(GURL("https://example.com/two"));
  tabstrip()->AppendWebContents(std::move(tab2), false);

  // When the feature is disabled, the command should be disabled and execution
  // should return early without modifying clipboard or recording metrics.
  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(features::kTabCopyLinks);

    tabstrip()->ActivateTabAt(1);
    EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
        tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCopyLinks));

    tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                          TabStripModel::CommandCopyLinks);
    EXPECT_EQ(0, user_action_tester.GetActionCount("TabContextMenu_CopyLinks"));
    histogram_tester.ExpectTotalCount(
        "Tab.ContextMenu.CopyLinks.SelectedTabsCount", 0);
    EXPECT_TRUE(ui::clipboard_test_util::ReadURLs(
                    ui::Clipboard::GetForCurrentThread(), /*data_dst=*/nullptr)
                    .empty());
  }

  base::test::ScopedFeatureList feature_list(features::kTabCopyLinks);

  // Command should be disabled when only tab 0 (chrome://version) is selected.
  tabstrip()->ActivateTabAt(0);
  EXPECT_FALSE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(0), TabStripModel::CommandCopyLinks));

  // Mixed selection of chrome:// + https:// (tabs 0 and 1) -> enabled.
  {
    ui::ListSelectionModel mixed_selection;
    mixed_selection.AddIndexToSelection(0);
    mixed_selection.AddIndexToSelection(1);
    mixed_selection.set_active(1);
    tabstrip()->SetSelectionFromModel(mixed_selection);

    EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
        tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCopyLinks));

    tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                          TabStripModel::CommandCopyLinks);

    EXPECT_EQ(1, user_action_tester.GetActionCount("TabContextMenu_CopyLinks"));
    histogram_tester.ExpectUniqueSample(
        "Tab.ContextMenu.CopyLinks.SelectedTabsCount", 2, 1);

    // Executing copies only the valid https link.
    const std::vector<ui::ClipboardUrlInfo> single_urls =
        ui::clipboard_test_util::ReadURLs(ui::Clipboard::GetForCurrentThread(),
                                          /*data_dst=*/nullptr);
    ASSERT_EQ(single_urls.size(), 1u);
    EXPECT_EQ(single_urls[0].url, GURL("https://example.com/one"));
  }

  // Select tabs 1 and 2.
  ui::ListSelectionModel selection;
  selection.AddIndexToSelection(1);
  selection.AddIndexToSelection(2);
  selection.set_active(1);
  tabstrip()->SetSelectionFromModel(selection);

  EXPECT_TRUE(tabstrip()->IsContextMenuCommandEnabled(
      tabstrip()->GetTabAtIndex(1), TabStripModel::CommandCopyLinks));

  tabstrip()->ExecuteContextMenuCommand(tabstrip()->GetTabAtIndex(1),
                                        TabStripModel::CommandCopyLinks);

  // Check metrics.
  EXPECT_EQ(2, user_action_tester.GetActionCount("TabContextMenu_CopyLinks"));
  histogram_tester.ExpectBucketCount(
      "Tab.ContextMenu.CopyLinks.SelectedTabsCount", 2, 2);

  // Check clipboard contents.
  const std::vector<ui::ClipboardUrlInfo> urls =
      ui::clipboard_test_util::ReadURLs(ui::Clipboard::GetForCurrentThread(),
                                        /*data_dst=*/nullptr);
  ASSERT_EQ(urls.size(), 2u);
  EXPECT_EQ(urls[0].url, GURL("https://example.com/one"));
  EXPECT_EQ(urls[1].url, GURL("https://example.com/two"));

  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, SetSelectionFromModel_PrunesDestroyedAndForeignTabs) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/3,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0});
  tabs::TabInterface* tab0_ptr = tabstrip()->GetTabAtIndex(0);
  tabs::TabInterface* tab1_ptr = tabstrip()->GetTabAtIndex(1);
  const tabs::TabHandle tab1 = tab1_ptr->GetHandle();

  // Build a selection state with `tab0` active and `tab1` as anchor.
  tabs::TabStripModelSelectionState saved_state(tabstrip());
  saved_state.SetSelectedTabs({tab0_ptr, tab1_ptr}, /*active_tab=*/tab0_ptr,
                              /*anchor_tab=*/tab1_ptr);

  // Also add a tab belonging to a different TabStripModel.
  TestTabStripModelDelegate other_delegate;
  TabStripModel other_strip(&other_delegate, profile());
  other_strip.AppendWebContents(CreateWebContents(), true);
  const tabs::TabHandle foreign_tab = other_strip.GetTabAtIndex(0)->GetHandle();
  saved_state.AddTabToSelection(foreign_tab);

  // Destroy `tab1` before applying `saved_state`.
  tabstrip()->CloseTab(tab1, TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(nullptr, tab1.Get());

  tabstrip()->SetSelectionFromModel(saved_state);

  // Only `tab0` belongs to `tabstrip()` and is alive.
  EXPECT_EQ(1u, tabstrip()->selection_model().size());
  EXPECT_FALSE(tabstrip()->selection_model().IsSelected(tab1));
  EXPECT_FALSE(tabstrip()->selection_model().IsSelected(foreign_tab));
  EXPECT_NE(nullptr, tabstrip()->selection_model().anchor_tab());
  EXPECT_TRUE(tabstrip()
                  ->selection_model()
                  .GetListSelectionModel()
                  .anchor()
                  .has_value());

  other_strip.CloseAllTabs();
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, SetSelectionFromModel_DetachedSelectionState) {
  PrepareTabstripForSelectionTest(tabstrip(), /*tab_count=*/3,
                                  /*pinned_count=*/0,
                                  /*selected_tabs=*/{0, 1});
  ASSERT_EQ(0, tabstrip()->active_index());
  tabstrip()->ActivateTabAt(2);
  ObservedSelectionChange change = observer()->GetLatestSelectionChange();
  ASSERT_EQ(2, tabstrip()->active_index());
  // Restoring `old_state` (a detached `TabStripModelSelectionState` where
  // `model_ == nullptr`) should restore the selection without clobbering
  // `TabStripModel::selection_model_`'s `model_` back-pointer.
  tabstrip()->SetSelectionFromModel(change.old_state);
  ExpectSelectionIsExactly(tabstrip(), {0, 1});
  EXPECT_EQ(0, tabstrip()->active_index());
  tabstrip()->CloseAllTabs();
}

TEST_F(TabStripModelTest, MoveSplitToClampsAcrossPinnedBoundary) {
  // PINNED=[p0], UNPINNED=[u1, Split(s2, s3), u4].
  for (int i = 0; i < 5; ++i) {
    tabstrip()->AppendWebContents(CreateWebContentsWithID(i),
                                  /*foreground=*/false);
  }
  tabstrip()->SetTabPinned(0, true);
  tabstrip()->ActivateTabAt(2);
  const split_tabs::SplitTabId split_id = tabstrip()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  const tabs::TabHandle p0 = tabstrip()->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle s2 = tabstrip()->GetTabAtIndex(2)->GetHandle();
  const tabs::TabHandle s3 = tabstrip()->GetTabAtIndex(3)->GetHandle();

  // Unpinned split with out-of-range index 0 clamps to pinned boundary (1).
  tabstrip()->MoveSplitTo(split_id, 0, /*pinned=*/false, std::nullopt);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0), p0.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1), s2.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(2), s3.Get());

  // Unpinned split moved into pinned with index 99 clamps to pinned end (1).
  tabstrip()->MoveSplitTo(split_id, 99, /*pinned=*/true, std::nullopt);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0), p0.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1), s2.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(2), s3.Get());
  EXPECT_TRUE(tabstrip()->IsTabPinned(1));
  EXPECT_TRUE(tabstrip()->IsTabPinned(2));

  // Pinned split moved within pinned with index 99 clamps using
  // remaining_pinned (1), keeping [p0, s2, s3].
  tabstrip()->MoveSplitTo(split_id, 99, /*pinned=*/true, std::nullopt);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0), p0.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1), s2.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(2), s3.Get());
  EXPECT_TRUE(tabstrip()->IsTabPinned(1));
  EXPECT_TRUE(tabstrip()->IsTabPinned(2));

  // Pinned split unpinned with index 0 clamps to remaining_pinned (1),
  // leaving [p0 | s2, s3, u1, u4].
  tabstrip()->MoveSplitTo(split_id, 0, /*pinned=*/false, std::nullopt);
  EXPECT_EQ(tabstrip()->GetTabAtIndex(0), p0.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(1), s2.Get());
  EXPECT_EQ(tabstrip()->GetTabAtIndex(2), s3.Get());
  EXPECT_TRUE(tabstrip()->IsTabPinned(0));
  EXPECT_FALSE(tabstrip()->IsTabPinned(1));
  EXPECT_FALSE(tabstrip()->IsTabPinned(2));
  tabstrip()->CloseAllTabs();
}

class TabStripModelFocusCujTest : public TabStripModelTest {
 public:
  void SetUp() override {
    TabStripModelTest::SetUp();
    focus_features_.InitWithFeatures(
        {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});
  }

 protected:
  using EntryPoint = TabGroupFocusEntryPoint;
  using ExitReason = TabGroupFocusExitReason;

  static constexpr char kSwitchesHistogram[] =
      "TabGroups.Focus.GroupSwitchesPerContinuousSession";
  static constexpr char kPromotedHistogram[] =
      "TabGroups.Focus.NonGroupPromotedInSession";

  std::unique_ptr<TabStripModel> CreatePopulatedModel(int tab_count) {
    auto model = std::make_unique<TabStripModel>(delegate(), profile());
    PrepareTabs(model.get(), tab_count);
    return model;
  }

  void ToggleFocusFromContextMenu(TabStripModel* model, int tab_index) {
    model->ExecuteContextMenuCommand(model->GetTabAtIndex(tab_index),
                                     TabStripModel::CommandToggleFocusGroup);
  }

 private:
  base::test::ScopedFeatureList focus_features_;
};

TEST_F(TabStripModelFocusCujTest, ProgrammaticAndOtrEntriesDoNotRecord) {
  base::HistogramTester histograms;
  PrepareTabs(tabstrip(), 3);
  const tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0});

  // Programmatic persistent-group and ephemeral entries do not record.
  tabstrip()->EnterFocusMode(group_a);
  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  const tab_groups::TabGroupId ephemeral = tabstrip()->EnterFocusMode({1});
  tabstrip()->PromoteEphemeralTabGroup(ephemeral);
  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);

  // Off-the-record profiles do not record Focus CUJ histograms.
  Profile* const otr_profile = profile()->GetPrimaryOTRProfile(true);
  TabStripModel otr_model(delegate(), otr_profile);
  for (int i = 0; i < 2; ++i) {
    otr_model.AppendWebContents(
        content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr),
        true);
  }
  otr_model.EnterFocusMode(otr_model.AddToNewGroup({0}),
                           EntryPoint::kTabContextMenu);
  otr_model.ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  otr_model.EnterFocusMode({1}, EntryPoint::kTabContextMenuSingleTab);
  otr_model.ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  otr_model.CloseAllTabs();

  histograms.ExpectTotalCount(kSwitchesHistogram, 0);
  histograms.ExpectTotalCount(kPromotedHistogram, 0);
}

TEST_F(TabStripModelFocusCujTest, UnpromotedNonGroupFocusRecordsFalseOnExit) {
  PrepareTabs(tabstrip(), 3);

  // Single-tab unpromoted Non-Group session records false on exit.
  {
    base::HistogramTester histograms;
    tabstrip()->ActivateTabAt(0);
    ToggleFocusFromContextMenu(tabstrip(), 0);
    tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
    histograms.ExpectUniqueSample(kPromotedHistogram, false, 1);
    histograms.ExpectTotalCount(kSwitchesHistogram, 0);
  }

  // Multi-tab unpromoted Non-Group session records false on exit.
  {
    base::HistogramTester histograms;
    tabstrip()->ActivateTabAt(0);
    tabstrip()->ExtendSelectionTo(1);
    ToggleFocusFromContextMenu(tabstrip(), 0);
    tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
    histograms.ExpectUniqueSample(kPromotedHistogram, false, 1);
    histograms.ExpectTotalCount(kSwitchesHistogram, 0);
  }
}

TEST_F(TabStripModelFocusCujTest,
       PromotedNonGroupFocusStaysContinuousAcrossRotation) {
  base::HistogramTester histograms;
  PrepareTabs(tabstrip(), 3);
  const tab_groups::TabGroupId existing_group = tabstrip()->AddToNewGroup({0});

  tabstrip()->ActivateTabAt(1);
  ToggleFocusFromContextMenu(tabstrip(), 1);
  ASSERT_TRUE(tabstrip()->GetFocusedGroup().has_value());
  tabstrip()->PromoteEphemeralTabGroup(*tabstrip()->GetFocusedGroup());

  // Promoting and rotating to another group keep the session active.
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  EXPECT_EQ(tabstrip()->GetFocusedGroup(), existing_group);
  histograms.ExpectTotalCount(kPromotedHistogram, 0);

  tabstrip()->ExitFocusMode(ExitReason::kEditorBubble);
  histograms.ExpectUniqueSample(kPromotedHistogram, true, 1);
  histograms.ExpectUniqueSample(kSwitchesHistogram, 1, 1);
}

TEST_F(TabStripModelFocusCujTest,
       UnpromotedNonGroupDirectSwitchToPersistentGroupRecordsFalse) {
  base::HistogramTester histograms;
  PrepareTabs(tabstrip(), 3);
  const tab_groups::TabGroupId persistent_group =
      tabstrip()->AddToNewGroup({0});

  tabstrip()->ActivateTabAt(1);
  ToggleFocusFromContextMenu(tabstrip(), 1);
  tabstrip()->EnterFocusMode(persistent_group,
                             EntryPoint::kBookmarksBarContextMenu);
  histograms.ExpectUniqueSample(kPromotedHistogram, false, 1);

  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  histograms.ExpectUniqueSample(kPromotedHistogram, false, 1);
  histograms.ExpectUniqueSample(kSwitchesHistogram, 0, 1);
}

TEST_F(TabStripModelFocusCujTest, SoleGroupCloseWithFallbackTabRecordsSession) {
  base::HistogramTester histograms;
  FallbackTabTestDelegate fallback_delegate;
  TabStripModel fallback_model(&fallback_delegate, profile());
  fallback_delegate.set_tabstrip(&fallback_model, profile());
  fallback_delegate.set_insert_tab_on_add(true);

  PrepareTabs(&fallback_model, 1);
  fallback_model.EnterFocusMode({0}, EntryPoint::kTabContextMenuSingleTab);
  const tab_groups::TabGroupId group_id = *fallback_model.GetFocusedGroup();
  fallback_model.PromoteEphemeralTabGroup(group_id);
  fallback_model.CloseAllTabsInGroup(group_id);

  EXPECT_EQ(fallback_model.count(), 1);
  histograms.ExpectUniqueSample(kPromotedHistogram, true, 1);
  histograms.ExpectUniqueSample(kSwitchesHistogram, 0, 1);
  fallback_model.CloseAllTabs();
}

TEST_F(TabStripModelFocusCujTest, WindowEmptyingCloseRecordsSession) {
  base::HistogramTester histograms;

  // CloseAllTabs() iterates in reverse, so focusing tab 1 exercises exiting
  // while `closing_all_` is true and tab 0 is still in the strip.
  auto close_all_model = CreatePopulatedModel(2);
  close_all_model->EnterFocusMode({1}, EntryPoint::kTabContextMenuSingleTab);
  close_all_model->CloseAllTabs();
  EXPECT_TRUE(close_all_model->empty());

  // Closing the sole remaining tab in the window exercises exiting when
  // `empty()` is true.
  auto sole_tab_model = CreatePopulatedModel(1);
  sole_tab_model->EnterFocusMode({0}, EntryPoint::kTabContextMenuSingleTab);
  sole_tab_model->PromoteEphemeralTabGroup(*sole_tab_model->GetFocusedGroup());
  sole_tab_model->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
  EXPECT_TRUE(sole_tab_model->empty());

  histograms.ExpectUniqueSample(kSwitchesHistogram, 0, 1);
  histograms.ExpectBucketCount(kPromotedHistogram, false, 1);
  histograms.ExpectBucketCount(kPromotedHistogram, true, 1);
  histograms.ExpectTotalCount(kPromotedHistogram, 2);
}

TEST_F(TabStripModelFocusCujTest,
       GroupSwitchesContinueAcrossRotationAndDirectSwitch) {
  base::HistogramTester histograms;
  PrepareTabs(tabstrip(), 4);
  const tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0});
  tabstrip()->AddToNewGroup({1});
  const tab_groups::TabGroupId group_c = tabstrip()->AddToNewGroup({2});

  tabstrip()->EnterFocusMode(group_a, EntryPoint::kTabContextMenu);
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  tabstrip()->EnterFocusMode(group_c, EntryPoint::kBookmarksBarContextMenu);
  // Re-entering the already-focused group is a no-op and does not increment.
  tabstrip()->EnterFocusMode(group_c, EntryPoint::kEditorBubble);
  histograms.ExpectTotalCount(kSwitchesHistogram, 0);

  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  histograms.ExpectUniqueSample(kSwitchesHistogram, 2, 1);
  histograms.ExpectTotalCount(kPromotedHistogram, 0);
}

TEST_F(TabStripModelFocusCujTest,
       ProgrammaticFocusTransitionToUserEntryStartsZeroSwitchSession) {
  base::HistogramTester histograms;
  PrepareTabs(tabstrip(), 3);
  const tab_groups::TabGroupId group_a = tabstrip()->AddToNewGroup({0});
  const tab_groups::TabGroupId group_b = tabstrip()->AddToNewGroup({1});

  // Programmatic rotation does not start a session.
  tabstrip()->EnterFocusMode(group_a);
  tabstrip()->RotateFocusedGroup(/*forward=*/true);
  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  histograms.ExpectTotalCount(kSwitchesHistogram, 0);

  // User entry while programmatically focused starts a fresh 0-switch session.
  tabstrip()->EnterFocusMode(group_a);
  tabstrip()->EnterFocusMode(group_b, EntryPoint::kEditorBubble);
  tabstrip()->ExitFocusMode(ExitReason::kHeaderUnfocusButton);
  histograms.ExpectUniqueSample(kSwitchesHistogram, 0, 1);
}
