// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_COLLECTION_TAB_MODEL_IMPL_H_
#define CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_COLLECTION_TAB_MODEL_IMPL_H_

#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/tabmodel/jni_headers/SplitTabData_shared_jni.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;
class TabAndroid;
class TabGroup;

namespace split_tabs {
class SplitTabVisualData;
}  // namespace split_tabs

namespace tab_groups {
class TabGroupVisualData;
}  // namespace tab_groups

namespace tabs {
class TabStripCollection;
class TabInterface;

// The C++ portion of TabCollectionTabModelImpl.java. Note this is intentionally
// a different entity from TabModelJniBridge as that class is shared between the
// non-tab collection and tab collection implementations. In future, after tab
// launches, it may be prudent to merge the C++ objects.
class TabCollectionTabModelImpl {
 public:
  explicit TabCollectionTabModelImpl(Profile* profile);
  ~TabCollectionTabModelImpl();

  TabCollectionTabModelImpl(const TabCollectionTabModelImpl&) = delete;
  TabCollectionTabModelImpl& operator=(const TabCollectionTabModelImpl&) =
      delete;

  // Moves a tab updating its group or pinned state if applicable. Returns the
  // final index of the tab.
  int MoveTabRecursive(
      size_t current_index,
      size_t new_index,
      const std::optional<tab_groups::TabGroupId>& new_tab_group_id,
      bool new_is_pinned);

  // Adds a tab to the tab model. Returns the final index of the tab.
  int AddTabRecursive(TabAndroid* tab,
                      size_t index,
                      const std::optional<tab_groups::TabGroupId>& tab_group_id,
                      bool is_attaching_group,
                      bool is_pinned);

  // Removes a tab from the tab model.
  void RemoveTab(TabAndroid* tab);

  // Create tab group.
  void CreateTabGroup(const tab_groups::TabGroupId& tab_group_id,
                      const std::u16string& tab_group_title,
                      int32_t j_color_id,
                      bool is_collapsed);

  // Moves the tab group to a the new index. Returns the final index of the
  // group.
  int MoveTabGroupTo(const tab_groups::TabGroupId& tab_group_id, int to_index);

  // Returns the tabs in a group. If the group is not found, returns an empty
  // vector.
  std::vector<TabAndroid*> GetTabsInGroup(
      const tab_groups::TabGroupId& tab_group_id) const;

  // Returns the number of tabs in a group. If the group is not found, returns
  // 0.
  int GetTabCountForGroup(const tab_groups::TabGroupId& tab_group_id) const;

  // Returns whether a tab group with tabs exists.
  bool TabGroupExists(const tab_groups::TabGroupId& tab_group_id) const;

  // Returns the number of individual tabs and tab groups.
  int GetIndividualTabAndGroupCount() const;

  // Returns the number of tab groups.
  int GetTabGroupCount() const;

  // Returns the index of a tab within its group. Returns -1 if tab is not in a
  // group or not found.
  int GetIndexOfTabInGroup(TabAndroid* tab,
                           const tab_groups::TabGroupId& tab_group_id) const;

  // Update tab group visual data.
  void UpdateTabGroupVisualData(
      const tab_groups::TabGroupId& tab_group_id,
      const std::optional<std::u16string>& tab_group_title,
      const std::optional<int32_t>& j_color_id,
      const std::optional<bool>& is_collapsed);

  // Getters for tab group visual data.
  std::u16string GetTabGroupTitle(
      const tab_groups::TabGroupId& tab_group_id) const;
  int32_t GetTabGroupColor(const tab_groups::TabGroupId& tab_group_id) const;
  bool GetTabGroupCollapsed(const tab_groups::TabGroupId& tab_group_id) const;

  // Checks if a detached tab group exists.
  bool DetachedTabGroupExists(const tab_groups::TabGroupId& tab_group_id) const;

  // Closes a detached tab group.
  void CloseDetachedTabGroup(const tab_groups::TabGroupId& tab_group_id);

  // Gets a list of all tabs.
  std::vector<TabAndroid*> GetAllTabs() const;

  // Gets a list of all tab group IDs.
  std::vector<tab_groups::TabGroupId> GetAllTabGroupIds() const;

  // Gets a list of representative tabs.
  std::vector<TabAndroid*> GetRepresentativeTabList() const;

  // Sets the last shown tab for a group.
  void SetLastShownTabForGroup(const tab_groups::TabGroupId& tab_group_id,
                               TabAndroid* tab_android);

  // Gets the last shown tab for a group.
  TabAndroid* GetLastShownTabForGroup(
      const tab_groups::TabGroupId& tab_group_id) const;

  // Returns the index of the first non-pinned tab.
  int GetIndexOfFirstNonPinnedTab() const;

  // Returns the TabStripCollection associated with this TabModel.
  jni_zero::JniRawPtr<tabs::TabStripCollection> GetTabStripCollection();

  // Pairs `tabs` into a new Split View. All tabs must belong to the same
  // parent collection.
  void CreateSplit(const split_tabs::SplitTabId& split_id,
                   const std::vector<TabInterface*>& tabs,
                   split_tabs::SplitTabVisualData visual_data);

  // Separates the Split View with `split_id`, keeping its tabs in place.
  //
  // Returns the Java SplitTabData for the Split View prior to unsplitting,
  // or nullptr if `split_id` does not exist in this TabModel.
  jni_zero::ScopedJavaLocalRef<JSplitTabData> Unsplit(
      const split_tabs::SplitTabId& split_id);

  // Reverses the pane order of the Split View with `split_id`.
  //
  // `split_id`: Identifies the Split View to reverse; must exist in the model.
  //
  // Returns the tabs in the Split View in their updated pane order after
  // reversing.
  std::vector<TabAndroid*> ReverseSplit(const split_tabs::SplitTabId& split_id);

  // Updates the SplitTabVisualData for the Split View with `split_id`.
  //
  // `split_id`: Identifies the Split View to update; must exist in the model.
  // `visual_data`: The new SplitTabVisualData; `split_ratio()` must be finite
  //     and in [0.0, 1.0].
  //
  // Returns the previous SplitTabVisualData if `visual_data` is valid and
  // changed, or std::nullopt otherwise.
  std::optional<split_tabs::SplitTabVisualData> SetSplitTabVisualData(
      const split_tabs::SplitTabId& split_id,
      split_tabs::SplitTabVisualData visual_data);

  // Returns the Java SplitTabData for `split_id`, or nullptr if not found.
  jni_zero::ScopedJavaLocalRef<JSplitTabData> GetSplitTabData(
      const split_tabs::SplitTabId& split_id) const;

  // Returns the set of SplitTabIds in this TabModel.
  std::set<split_tabs::SplitTabId> ListSplits() const;

 private:
  // Returns a safe index for adding or moving a tab or tab group.
  // `is_tab_group` is used to indicate if we are working with a tab or a tab
  // group. `current_index` is the current index of the tab; it should be
  // nullopt when adding a new tab to the collection. `proposed_index` is the
  // index at which the tab or group is proposed to be moved or added. The
  // returned value should be used instead. `tab_group_id` and `is_pinned` are
  // the collection the tab or group will be in after the add or move operation.
  size_t GetSafeIndex(bool is_tab_group,
                      const std::optional<size_t>& current_index,
                      size_t proposed_index,
                      const std::optional<tab_groups::TabGroupId>& tab_group_id,
                      bool is_pinned) const;
  std::optional<tab_groups::TabGroupId> GetGroupIdAt(size_t index) const;
  TabGroup* GetTabGroupChecked(const tab_groups::TabGroupId& tab_group_id,
                               bool allow_detached = false) const;
  const tab_groups::TabGroupVisualData* GetTabGroupVisualDataChecked(
      const tab_groups::TabGroupId& tab_group_id) const;

  // Returns true if the tab group is in either the tab strip or the detached
  // list.
  bool HasTabGroup(const tab_groups::TabGroupId& tab_group_id) const;

  raw_ptr<Profile> profile_;

  // Always valid until destroyed.
  std::unique_ptr<tabs::TabStripCollection> tab_strip_collection_;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_UI_ANDROID_TAB_MODEL_TAB_COLLECTION_TAB_MODEL_IMPL_H_
