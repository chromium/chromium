// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/tab_model/tab_collection_tab_model_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_group_android.h"
#include "chrome/browser/profiles/profile.h"
#include "components/split_tabs/android/split_tab_id_jni_conversion.h"
#include "components/split_tabs/android/split_tab_visual_data_jni_conversion.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/pinned_tab_collection.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "components/tabs/public/unpinned_tab_collection.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/range/range.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/TabCollectionTabModelImpl_jni.h"
#include "chrome/browser/tabmodel/jni_headers/SplitTabData_jni.h"

using tab_groups::TabGroupColorId;
using tab_groups::TabGroupId;
using tab_groups::TabGroupVisualData;

namespace tabs {

namespace {

// Represents INVALID_COLOR_ID from TabGroupColorUtils.java.
constexpr int kInvalidTabGroupColorId = -1;

constexpr int kInvalidTabIndex = -1;

// When moving a tab from a lower index to a higher index a value of 1 less
// should be used to account for the tab being removed from the list before it
// is re-inserted.
size_t ClampIfMovingToHigherIndex(const std::optional<size_t>& current_index,
                                  size_t new_index) {
  return (new_index != 0 && current_index && *current_index < new_index)
             ? new_index - 1
             : new_index;
}

std::vector<TabAndroid*> GetTabsInSplit(
    const SplitTabCollection& split_collection) {
  std::vector<TabInterface*> tabs = split_collection.data()->ListTabs();
  std::vector<TabAndroid*> android_tabs;
  android_tabs.reserve(tabs.size());
  for (TabInterface* tab : tabs) {
    android_tabs.push_back(TabAndroid::FromTabInterface(tab));
  }
  return android_tabs;
}

}  // namespace

TabCollectionTabModelImpl::TabCollectionTabModelImpl(Profile* profile)
    : profile_(profile),
      tab_strip_collection_(std::make_unique<TabStripCollection>()) {}

TabCollectionTabModelImpl::~TabCollectionTabModelImpl() = default;

int TabCollectionTabModelImpl::MoveTabRecursive(
    size_t current_index,
    size_t new_index,
    const std::optional<TabGroupId>& new_tab_group_id,
    bool new_is_pinned) {
  new_index = GetSafeIndex(/*is_tab_group=*/false, current_index, new_index,
                           new_tab_group_id, new_is_pinned);

  tab_strip_collection_->MoveTabRecursive(current_index, new_index,
                                          new_tab_group_id, new_is_pinned);
  return base::checked_cast<int>(new_index);
}

int TabCollectionTabModelImpl::AddTabRecursive(
    TabAndroid* tab_android,
    size_t index,
    const std::optional<TabGroupId>& tab_group_id,
    bool is_attaching_group,
    bool is_pinned) {
  CHECK(tab_android);

  index = GetSafeIndex(/*is_tab_group=*/false, /*current_index=*/std::nullopt,
                       index, tab_group_id, is_pinned);

  // When the tab is attaching a detached group we first add the tab to the
  // collection and then move the tab to the group.
  tab_strip_collection_->AddTabRecursive(
      tabs::ScopedTab(tab_android), index,
      is_attaching_group ? std::nullopt : tab_group_id, is_pinned);

  if (is_attaching_group) {
    tab_strip_collection_->MoveTabRecursive(index, index, *tab_group_id,
                                            is_pinned);
  }

  return base::checked_cast<int>(index);
}

void TabCollectionTabModelImpl::RemoveTab(TabAndroid* tab) {
  CHECK(tab);

  // TabStripCollection requires SplitTabCollection instances to hold >= 2 tabs
  // so if a tab is in SplitTabCollection, we should "unsplit" before removing
  // the tab.
  //
  // Note that Java code may choose to explicitly "unsplit" before calling this
  // function, but we want to keep the "unsplit" logic here to guarantee
  // invariants in TabStripCollection.
  if (std::optional<split_tabs::SplitTabId> split_id = tab->GetSplit()) {
    tab_strip_collection_->Unsplit(*split_id);
  }

  tab_strip_collection_->RemoveTab(tab);
}

void TabCollectionTabModelImpl::CreateTabGroup(
    const TabGroupId& tab_group_id,
    const std::u16string& tab_group_title,
    int32_t j_color_id,
    bool is_collapsed) {
  TabGroupAndroid::Factory factory(profile_);
  std::unique_ptr<TabGroupTabCollection> group_collection =
      std::make_unique<TabGroupTabCollection>(
          factory, tab_group_id,
          TabGroupVisualData(tab_group_title,
                             static_cast<TabGroupColorId>(j_color_id),
                             is_collapsed));
  tab_strip_collection_->CreateTabGroup(std::move(group_collection));
}

std::vector<TabAndroid*> TabCollectionTabModelImpl::GetTabsInGroup(
    const TabGroupId& tab_group_id) const {
  TabGroupTabCollection* group_collection =
      tab_strip_collection_->GetTabGroupCollection(tab_group_id);

  std::vector<TabAndroid*> tabs;
  if (!group_collection) {
    return tabs;
  }

  tabs.reserve(group_collection->TabCountRecursive());
  for (TabInterface* group_tab : *group_collection) {
    CHECK(group_tab);
    tabs.push_back(TabAndroid::FromTabInterface(group_tab));
  }
  return tabs;
}

int TabCollectionTabModelImpl::GetTabCountForGroup(
    const TabGroupId& tab_group_id) const {
  TabGroupTabCollection* group_collection =
      tab_strip_collection_->GetTabGroupCollection(tab_group_id);

  if (!group_collection) {
    return 0;
  }

  return group_collection->TabCountRecursive();
}

bool TabCollectionTabModelImpl::TabGroupExists(
    const TabGroupId& tab_group_id) const {
  TabGroupTabCollection* group_collection =
      tab_strip_collection_->GetTabGroupCollection(tab_group_id);
  return group_collection;
}

int TabCollectionTabModelImpl::GetIndividualTabAndGroupCount() const {
  // The direct child count of the pinned and unpinned collections will include
  // all individual tabs and tab groups.
  return tab_strip_collection_->unpinned_collection()->ChildCount() +
         tab_strip_collection_->pinned_collection()->ChildCount();
}

int TabCollectionTabModelImpl::GetTabGroupCount() const {
  return tab_strip_collection_->GetAllTabGroupIds().size();
}

int TabCollectionTabModelImpl::GetIndexOfTabInGroup(
    TabAndroid* tab_android,
    const TabGroupId& tab_group_id) const {
  CHECK(tab_android);

  TabGroupTabCollection* group_collection =
      tab_strip_collection_->GetTabGroupCollection(tab_group_id);

  if (!group_collection) {
    return kInvalidTabIndex;
  }

  std::optional<size_t> index = group_collection->GetIndexOfTab(tab_android);
  return index ? base::checked_cast<int>(*index) : kInvalidTabIndex;
}

int TabCollectionTabModelImpl::MoveTabGroupTo(const TabGroupId& tab_group_id,
                                              int to_index) {
  TabGroup* group = GetTabGroupChecked(tab_group_id);
  gfx::Range range = group->ListTabs();
  to_index =
      GetSafeIndex(/*is_tab_group=*/true, range.start(), to_index, tab_group_id,
                   /*is_pinned=*/false);
  // When moving to a higher index the implementation will first remove the tab
  // group before adding the tab group. This means the destination index needs
  // to account for the size of the group. To do this we subtract the number of
  // tabs in the group from the `to_index`. Note that GetSafeIndex() already
  // subtracts one when moving to a higher index so we subtract 1 less.
  if (to_index >= base::checked_cast<int>(range.end() - 1U)) {
    to_index -= range.length() - 1;
    CHECK_GE(to_index, 0);
  }

  std::vector<int> tab_indices;
  tab_indices.reserve(range.length());
  for (size_t i = range.start(); i < range.end(); ++i) {
    tab_indices.push_back(base::checked_cast<int>(i));
  }

  static constexpr TabCollection::TypeEnumSet kRetainCollectionTypes{
      tabs::TabCollection::Type::SPLIT, tabs::TabCollection::Type::GROUP};

  tab_strip_collection_->MoveTabsRecursive(
      tab_indices, static_cast<size_t>(to_index),
      /*new_group_id=*/std::nullopt,
      /*new_pinned_state=*/false, kRetainCollectionTypes);

  return base::checked_cast<int>(to_index);
}

void TabCollectionTabModelImpl::UpdateTabGroupVisualData(
    const TabGroupId& tab_group_id,
    const std::optional<std::u16string>& tab_group_title,
    const std::optional<int32_t>& j_color_id,
    const std::optional<bool>& is_collapsed) {
  TabGroup* group = GetTabGroupChecked(tab_group_id);
  const TabGroupVisualData* old_visual_data = group->visual_data();
  CHECK(old_visual_data);

  TabGroupVisualData new_visual_data(
      tab_group_title.value_or(old_visual_data->title()),
      j_color_id.has_value() ? static_cast<TabGroupColorId>(j_color_id.value())
                             : old_visual_data->color(),
      is_collapsed.value_or(old_visual_data->is_collapsed()));
  group->SetVisualData(new_visual_data);
}

std::u16string TabCollectionTabModelImpl::GetTabGroupTitle(
    const TabGroupId& tab_group_id) const {
  if (!HasTabGroup(tab_group_id)) {
    return std::u16string();
  }
  const TabGroupVisualData* visual_data =
      GetTabGroupVisualDataChecked(tab_group_id);
  return visual_data->title();
}

int32_t TabCollectionTabModelImpl::GetTabGroupColor(
    const TabGroupId& tab_group_id) const {
  if (!HasTabGroup(tab_group_id)) {
    return kInvalidTabGroupColorId;
  }
  const TabGroupVisualData* visual_data =
      GetTabGroupVisualDataChecked(tab_group_id);
  return static_cast<int32_t>(visual_data->color());
}

bool TabCollectionTabModelImpl::GetTabGroupCollapsed(
    const TabGroupId& tab_group_id) const {
  if (!HasTabGroup(tab_group_id)) {
    return false;
  }
  const TabGroupVisualData* visual_data =
      GetTabGroupVisualDataChecked(tab_group_id);
  return visual_data->is_collapsed();
}

bool TabCollectionTabModelImpl::DetachedTabGroupExists(
    const TabGroupId& tab_group_id) const {
  TabGroupTabCollection* detached_group =
      tab_strip_collection_->GetDetachedTabGroup(tab_group_id);
  return detached_group != nullptr;
}

void TabCollectionTabModelImpl::CloseDetachedTabGroup(
    const TabGroupId& tab_group_id) {
  TabGroupTabCollection* detached_group =
      tab_strip_collection_->GetDetachedTabGroup(tab_group_id);
  if (!detached_group) {
    CHECK(!tab_strip_collection_->GetTabGroupCollection(tab_group_id))
        << "Tried to close an attached tab group.";
    LOG(WARNING) << "Detached tab group already closed.";
    return;
  }
  tab_strip_collection_->CloseDetachedTabGroup(tab_group_id);
}

std::vector<TabAndroid*> TabCollectionTabModelImpl::GetAllTabs() const {
  std::vector<TabAndroid*> tabs;
  tabs.reserve(tab_strip_collection_->TabCountRecursive());

  for (TabInterface* tab_in_collection : *tab_strip_collection_) {
    TabAndroid* tab = TabAndroid::FromTabInterface(tab_in_collection);
    if (!tab) {
      continue;
    }
    tabs.push_back(tab);
  }
  return tabs;
}

std::vector<TabGroupId> TabCollectionTabModelImpl::GetAllTabGroupIds() const {
  return tab_strip_collection_->GetAllTabGroupIds();
}

std::vector<TabAndroid*> TabCollectionTabModelImpl::GetRepresentativeTabList()
    const {
  std::vector<TabAndroid*> tabs;
  tabs.reserve(tab_strip_collection_->pinned_collection()->ChildCount() +
               tab_strip_collection_->unpinned_collection()->ChildCount());

  std::optional<TabGroupId> current_group_id;
  for (TabInterface* tab : *tab_strip_collection_) {
    std::optional<TabGroupId> tab_group_id = tab->GetGroup();
    if (!tab_group_id) {
      current_group_id = std::nullopt;
      CHECK(tab);
      tabs.push_back(TabAndroid::FromTabInterface(tab));
    } else if (current_group_id != tab_group_id) {
      current_group_id = tab_group_id;
      TabGroupAndroid* group =
          static_cast<TabGroupAndroid*>(GetTabGroupChecked(*tab_group_id));

      std::optional<TabHandle> last_shown_tab = group->last_shown_tab();
      // By the time a tab group is used in GetRepresentativeTabList it should
      // have a valid `last_shown_tab`. The only time this should be empty is
      // either while the tab group is detached or during the synchronous
      // process of attaching the group. During neither of these times is this
      // method expected to be called.
      CHECK(last_shown_tab);
      TabAndroid* tab_android = TabAndroid::FromTabHandle(*last_shown_tab);
      CHECK(tab_android);
      tabs.push_back(tab_android);
    }
  }
  return tabs;
}

void TabCollectionTabModelImpl::SetLastShownTabForGroup(
    const TabGroupId& tab_group_id,
    TabAndroid* tab_android) {
  TabGroupAndroid* group = static_cast<TabGroupAndroid*>(
      GetTabGroupChecked(tab_group_id, /*allow_detached=*/true));
  if (tab_android) {
    group->set_last_shown_tab(tab_android->GetHandle());
  } else {
    group->set_last_shown_tab(std::nullopt);
  }
}

TabAndroid* TabCollectionTabModelImpl::GetLastShownTabForGroup(
    const TabGroupId& tab_group_id) const {
  TabGroupAndroid* group = static_cast<TabGroupAndroid*>(
      GetTabGroupChecked(tab_group_id, /*allow_detached=*/true));
  auto handle = group->last_shown_tab();
  if (!handle) {
    return nullptr;
  }
  return TabAndroid::FromTabHandle(*handle);
}

int TabCollectionTabModelImpl::GetIndexOfFirstNonPinnedTab() const {
  return tab_strip_collection_->IndexOfFirstNonPinnedTab();
}

jni_zero::JniRawPtr<tabs::TabStripCollection>
TabCollectionTabModelImpl::GetTabStripCollection() {
  return jni_zero::MakeRaw(tab_strip_collection_.get());
}

void TabCollectionTabModelImpl::CreateSplit(
    const split_tabs::SplitTabId& split_id,
    const std::vector<TabInterface*>& tabs,
    split_tabs::SplitTabVisualData visual_data) {
  // TODO(crbug.com/585322223): Guard GetSafeIndex() and MoveTabRecursive()
  // against SplitTabCollection index and contiguity invariants.
  tab_strip_collection_->CreateSplit(split_id, tabs, std::move(visual_data));
}

jni_zero::ScopedJavaLocalRef<JSplitTabData> TabCollectionTabModelImpl::Unsplit(
    const split_tabs::SplitTabId& split_id) {
  jni_zero::ScopedJavaLocalRef<JSplitTabData> split_tab_data =
      GetSplitTabData(split_id);
  if (!split_tab_data) {
    return nullptr;
  }

  tab_strip_collection_->Unsplit(split_id);
  return split_tab_data;
}

std::vector<TabAndroid*> TabCollectionTabModelImpl::ReverseSplit(
    const split_tabs::SplitTabId& split_id) {
  CHECK(tab_strip_collection_->GetSplitTabCollection(split_id));
  tab_strip_collection_->ReverseSplit(split_id);

  // Re-fetch instead of keeping the pre-call pointer so we do not depend on
  // ReverseSplit() preserving the same SplitTabCollection instance.
  SplitTabCollection* split_collection =
      tab_strip_collection_->GetSplitTabCollection(split_id);
  CHECK(split_collection);
  return GetTabsInSplit(*split_collection);
}

std::optional<split_tabs::SplitTabVisualData>
TabCollectionTabModelImpl::SetSplitTabVisualData(
    const split_tabs::SplitTabId& split_id,
    split_tabs::SplitTabVisualData visual_data) {
  SplitTabCollection* split_collection =
      tab_strip_collection_->GetSplitTabCollection(split_id);
  CHECK(split_collection);

  const double split_ratio = visual_data.split_ratio();

  // Defense-in-depth for builds with Java assertions disabled (in
  // assert-enabled builds, SplitTabVisualData's constructor asserts the same
  // range). Negated range check also rejects NaN and infinities.
  if (!(0.0 <= split_ratio && split_ratio <= 1.0)) {
    return std::nullopt;
  }

  split_tabs::SplitTabVisualData* current_visual_data =
      split_collection->data()->visual_data();
  if (*current_visual_data == visual_data) {
    return std::nullopt;
  }

  split_tabs::SplitTabVisualData old_visual_data = *current_visual_data;
  *current_visual_data = std::move(visual_data);
  return old_visual_data;
}

jni_zero::ScopedJavaLocalRef<JSplitTabData>
TabCollectionTabModelImpl::GetSplitTabData(
    const split_tabs::SplitTabId& split_id) const {
  SplitTabCollection* split_collection =
      tab_strip_collection_->GetSplitTabCollection(split_id);
  if (!split_collection) {
    return nullptr;
  }

  const split_tabs::SplitTabData* data = split_collection->data();
  return SplitTabDataJni::New(jni_zero::AttachCurrentThread(), data->id(),
                              GetTabsInSplit(*split_collection),
                              *data->visual_data());
}

std::set<split_tabs::SplitTabId> TabCollectionTabModelImpl::ListSplits() const {
  return tab_strip_collection_->ListSplits();
}

// Private methods:

size_t TabCollectionTabModelImpl::GetSafeIndex(
    bool is_tab_group,
    const std::optional<size_t>& current_index,
    size_t proposed_index,
    const std::optional<TabGroupId>& tab_group_id,
    bool is_pinned) const {
  size_t first_non_pinned_index = ClampIfMovingToHigherIndex(
      current_index, tab_strip_collection_->IndexOfFirstNonPinnedTab());
  if (is_pinned) {
    return std::min(proposed_index, first_non_pinned_index);
  }

  size_t total_tabs = ClampIfMovingToHigherIndex(
      current_index, tab_strip_collection_->TabCountRecursive());
  size_t clamped_index =
      std::clamp(proposed_index, first_non_pinned_index, total_tabs);

  // If a tab is part of a group, it cannot be moved out of the group.
  if (!is_tab_group && tab_group_id) {
    TabGroupTabCollection* group_collection =
        tab_strip_collection_->GetTabGroupCollection(*tab_group_id);
    if (group_collection) {
      gfx::Range range = group_collection->GetTabGroup()->ListTabs();
      if (!range.is_empty()) {
        return std::clamp(
            proposed_index,
            ClampIfMovingToHigherIndex(current_index, range.start()),
            ClampIfMovingToHigherIndex(current_index, range.end()));
      }
    }
  }

  // Early exit if the index is one of the edges, as it is a safe index.
  if (clamped_index == first_non_pinned_index || clamped_index == total_tabs) {
    return clamped_index;
  }

  // If the destination is inside a group, the tab should be moved to be
  // adjacent to the group.
  std::optional<TabGroupId> group_at_index = GetGroupIdAt(clamped_index);
  if (group_at_index) {
    // When moving a tab group to be within its own range this should no-op.
    if (is_tab_group && group_at_index == tab_group_id) {
      return current_index.value_or(clamped_index);
    }

    TabGroupTabCollection* destination_group_collection =
        tab_strip_collection_->GetTabGroupCollection(*group_at_index);
    gfx::Range destination_range =
        destination_group_collection->GetTabGroup()->ListTabs();

    // If a tab is being moved to a location that is a group of size 1, the move
    // should be allowed.
    if (destination_range.length() == 1) {
      return clamped_index;
    }

    // If the tab is otherwise inside a group we need to push the move outside
    // the group.
    const size_t front_delta = clamped_index - destination_range.start();
    const size_t back_delta = (destination_range.end() - 1) - clamped_index;

    // Check which side of the group the tab is being moved from. This is used
    // to determine which side of the group the tab should be moved to.
    const bool is_moving_from_left =
        current_index && *current_index < destination_range.start();

    // Push the tab to be in front of the group if the front delta is smaller or
    // the deltas are equal and the tab is being moved from in front of the
    // group.
    const bool keep_in_front =
        front_delta < back_delta ||
        (front_delta == back_delta && is_moving_from_left);

    if (keep_in_front) {
      return ClampIfMovingToHigherIndex(current_index,
                                        destination_range.start());
    } else {
      return ClampIfMovingToHigherIndex(current_index, destination_range.end());
    }
  }

  return clamped_index;
}

std::optional<TabGroupId> TabCollectionTabModelImpl::GetGroupIdAt(
    size_t index) const {
  if (index < tab_strip_collection_->TabCountRecursive()) {
    TabInterface* tab = tab_strip_collection_->GetTabAtIndexRecursive(index);
    if (!tab) {
      return std::nullopt;
    }
    return tab->GetGroup();
  } else {
    return std::nullopt;
  }
}

TabGroup* TabCollectionTabModelImpl::GetTabGroupChecked(
    const TabGroupId& tab_group_id,
    bool allow_detached) const {
  TabGroupTabCollection* group_collection =
      tab_strip_collection_->GetTabGroupCollection(tab_group_id);
  if (!group_collection && allow_detached) {
    group_collection = tab_strip_collection_->GetDetachedTabGroup(tab_group_id);
  }
  CHECK(group_collection);
  TabGroup* group = group_collection->GetTabGroup();
  CHECK(group);
  return group;
}

const TabGroupVisualData*
TabCollectionTabModelImpl::GetTabGroupVisualDataChecked(
    const TabGroupId& tab_group_id) const {
  TabGroup* group = GetTabGroupChecked(tab_group_id, /*allow_detached=*/true);
  const TabGroupVisualData* visual_data = group->visual_data();
  CHECK(visual_data);
  return visual_data;
}

bool TabCollectionTabModelImpl::HasTabGroup(const TabGroupId& group_id) const {
  return tab_strip_collection_->GetTabGroupCollection(group_id) ||
         tab_strip_collection_->GetDetachedTabGroup(group_id);
}

static jni_zero::JniUniquePtr<TabCollectionTabModelImpl>
JNI_TabCollectionTabModelImpl_Init(Profile* profile) {
  return jni_zero::MakeUnique<TabCollectionTabModelImpl>(profile);
}

}  // namespace tabs

DEFINE_JNI(TabCollectionTabModelImpl)
