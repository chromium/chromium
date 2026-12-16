// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/recently_closed_tabs_bridge.h"

#include <optional>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/android/tab_model/android_live_tab_context.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_jni_bridge.h"
#include "components/sessions/core/live_tab.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/recent_tabs/jni_headers/RecentlyClosedBridge_jni.h"
#include "chrome/browser/recent_tabs/jni_headers/RecentlyClosedTab_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;
using base::android::ScopedJavaGlobalRef;
using base::android::ScopedJavaLocalRef;

namespace recent_tabs {
namespace {

using RestoreResult = sessions::TabRestoreService::RestoreResult;

bool TabEntryWithIdExists(const sessions::TabRestoreService::Entries& entries,
                          SessionID session_id) {
  const auto end = TabIterator::end(entries);
  for (auto it = TabIterator::begin(entries); it != end; ++it) {
    if (it->id == session_id) {
      return true;
    }
  }
  return false;
}

jni_zero::ScopedJavaLocalRef<jobject> CreateJavaRecentlyClosedTab(
    JNIEnv* env,
    const sessions::tab_restore::Tab& tab) {
  if (tab.navigations.empty() || tab.current_navigation_index < 0 ||
      static_cast<size_t>(tab.current_navigation_index) >=
          tab.navigations.size()) {
    return nullptr;
  }
  const sessions::SerializedNavigationEntry& current_navigation =
      tab.navigations.at(tab.current_navigation_index);
  return Java_RecentlyClosedTab_Constructor(
      env, tab.id.id(), tab.timestamp.InMillisecondsSinceUnixEpoch(),
      current_navigation.title(), current_navigation.virtual_url(), tab.group);
}

std::vector<jni_zero::ScopedJavaLocalRef<jobject>> PrepareTabs(
    JNIEnv* env,
    TabIterator& it,
    const sessions::TabRestoreService::Entries::const_iterator& current_entry,
    size_t tab_count) {
  std::vector<jni_zero::ScopedJavaLocalRef<jobject>> ret;
  ret.reserve(tab_count);
  while (it.CurrentEntry() == current_entry) {
    auto jtab = CreateJavaRecentlyClosedTab(env, *it);
    if (jtab) {
      ret.push_back(std::move(jtab));
    }
    ++it;
  }
  return ret;
}

// Add a tab entry to the main entries list.
void AddTabToEntries(JNIEnv* env,
                     const sessions::tab_restore::Tab& tab,
                     const JavaRef<jobject>& jentries) {
  auto jtab = CreateJavaRecentlyClosedTab(env, tab);
  if (!jtab) {
    return;
  }
  Java_RecentlyClosedBridge_addTabToEntries(env, jentries, jtab);
}

void AddGroupToEntries(
    JNIEnv* env,
    TabIterator& it,
    const sessions::TabRestoreService::Entries::const_iterator& current_entry,
    const sessions::tab_restore::Group& group,
    const JavaRef<jobject>& jentries) {
  std::vector<jni_zero::ScopedJavaLocalRef<jobject>> tabs =
      PrepareTabs(env, it, current_entry, group.tabs.size());

  Java_RecentlyClosedBridge_addGroupToEntries(
      env, jentries, group.id.id(),
      group.timestamp.InMillisecondsSinceUnixEpoch(), group.visual_data.title(),
      static_cast<int>(group.visual_data.color()), tabs);
}

void AddBulkEventToEntries(
    JNIEnv* env,
    TabIterator& it,
    const sessions::TabRestoreService::Entries::const_iterator& current_entry,
    const sessions::tab_restore::Window& window,
    const JavaRef<jobject>& jentries) {
  std::vector<jni_zero::ScopedJavaLocalRef<jobject>> tabs =
      PrepareTabs(env, it, current_entry, window.tabs.size());

  std::vector<tab_groups::TabGroupId> group_ids;
  std::vector<const std::u16string*> group_titles;

  const size_t group_count = window.tab_groups.size();
  group_ids.reserve(group_count);
  group_titles.reserve(group_count);
  for (const auto& tab_group : window.tab_groups) {
    group_ids.push_back(tab_group.first);
    group_titles.push_back(&tab_group.second->visual_data.title());
  }

  Java_RecentlyClosedBridge_addBulkEventToEntries(
      env, jentries, window.id.id(),
      window.timestamp.InMillisecondsSinceUnixEpoch(), group_ids, group_titles,
      tabs);
}

// Add `entries` to `jentries`.
void AddEntriesToList(JNIEnv* env,
                      const sessions::TabRestoreService::Entries& entries,
                      const JavaRef<jobject>& jentries,
                      int max_entry_count) {
  int added_count = 0;
  for (auto it = TabIterator::begin(entries);
       it != TabIterator::end(entries) && added_count < max_entry_count;
       ++added_count) {
    if (it.IsCurrentEntryTab()) {
      AddTabToEntries(env, *it, jentries);
      ++it;
      continue;
    }

    auto entry = it.CurrentEntry();
    const auto& entry_ref = **entry;
    if (entry_ref.type == sessions::tab_restore::Type::GROUP) {
      const auto& group =
          static_cast<const sessions::tab_restore::Group&>(entry_ref);
      AddGroupToEntries(env, it, entry, group, jentries);
      continue;
    }
    if (entry_ref.type == sessions::tab_restore::Type::WINDOW) {
      const auto& window =
          static_cast<const sessions::tab_restore::Window&>(entry_ref);
      AddBulkEventToEntries(env, it, entry, window, jentries);
      continue;
    }
    NOTREACHED();
  }
}

}  // namespace

TabIterator::TabIterator(
    const sessions::TabRestoreService::Entries& entries,
    sessions::TabRestoreService::Entries::const_iterator it)
    : entries_(entries), current_entry_(it) {
  SetupInnerTabList();
}
TabIterator::~TabIterator() = default;

// static.
TabIterator TabIterator::begin(
    const sessions::TabRestoreService::Entries& entries) {
  return TabIterator(entries, entries.cbegin());
}

// static.
TabIterator TabIterator::end(
    const sessions::TabRestoreService::Entries& entries) {
  return TabIterator(entries, entries.cend());
}

bool TabIterator::IsCurrentEntryTab() const {
  return (*current_entry_)->type == sessions::tab_restore::Type::TAB;
}

sessions::TabRestoreService::Entries::const_iterator TabIterator::CurrentEntry()
    const {
  return current_entry_;
}

TabIterator& TabIterator::operator++() {
  // Early out at end.
  if (current_entry_ == entries_->cend()) {
    current_tab_ptr_ = nullptr;
    return *this;
  }

  // Iterate backward over current set of tabs if possible.
  if (current_tab_ && tabs_ && current_tab_ != tabs_->crend()) {
    (*current_tab_)++;
    if (*current_tab_ != tabs_->crend()) {
      current_tab_ptr_ = (*current_tab_)->get();
      return *this;
    }
  }

  // At the end of an entry then go to the next entry.
  tabs_ = nullptr;
  current_tab_ = std::nullopt;
  current_entry_++;
  if (current_entry_ == entries_->cend()) {
    current_tab_ptr_ = nullptr;
    return *this;
  }

  SetupInnerTabList();

  return *this;
}

TabIterator TabIterator::operator++(int) {
  TabIterator retval = *this;
  ++(*this);
  return retval;
}

bool TabIterator::operator==(const TabIterator& other) const {
  return current_entry_ == other.current_entry_ &&
         current_tab_ == other.current_tab_;
}

const sessions::tab_restore::Tab& TabIterator::operator*() const {
  CHECK(current_tab_ptr_, base::NotFatalUntil::M161);
  return *current_tab_ptr_;
}

const sessions::tab_restore::Tab* TabIterator::operator->() const {
  CHECK(current_tab_ptr_, base::NotFatalUntil::M161);
  return current_tab_ptr_;
}

void TabIterator::SetupInnerTabList() {
  if (current_entry_ == entries_->cend()) {
    current_tab_ptr_ = nullptr;
    return;
  }

  if ((*current_entry_)->type == sessions::tab_restore::Type::TAB) {
    current_tab_ptr_ =
        static_cast<const sessions::tab_restore::Tab*>(current_entry_->get());
    return;
  }

  if ((*current_entry_)->type == sessions::tab_restore::Type::GROUP) {
    tabs_ =
        &static_cast<const sessions::tab_restore::Group*>(current_entry_->get())
             ->tabs;
  }
  if ((*current_entry_)->type == sessions::tab_restore::Type::WINDOW) {
    tabs_ = &static_cast<const sessions::tab_restore::Window*>(
                 current_entry_->get())
                 ->tabs;
  }
  if (tabs_) {
    current_tab_ = tabs_->crbegin();
    if (current_tab_ == tabs_->crend()) {
      ++(*this);
    } else {
      current_tab_ptr_ = (*current_tab_)->get();
    }
  }
}

RecentlyClosedTabsBridge::RecentlyClosedTabsBridge(
    ScopedJavaGlobalRef<jobject> jbridge,
    Profile* profile)
    : bridge_(std::move(jbridge)),
      profile_(profile),
      tab_restore_service_(nullptr) {
  if (profile_ && !profile_->ShutdownStarted()) {
    profile_observation_.Observe(profile_);
  } else {
    profile_ = nullptr;
    bridge_.Reset();
  }
}

RecentlyClosedTabsBridge::~RecentlyClosedTabsBridge() = default;

bool RecentlyClosedTabsBridge::GetRecentlyClosedEntries(
    JNIEnv* env,
    const JavaRef<jobject>& jentries_list,
    int32_t max_entry_count) {
  EnsureTabRestoreService();
  if (!tab_restore_service_) {
    return false;
  }

  AddEntriesToList(env, tab_restore_service_->entries(), jentries_list,
                   max_entry_count);
  return true;
}

bool RecentlyClosedTabsBridge::OpenRecentlyClosedTab(TabModel* model,
                                                     int32_t tab_session_id,
                                                     int32_t j_disposition) {
  if (!tab_restore_service_) {
    return false;
  }

  SessionID entry_id = SessionID::FromSerializedValue(tab_session_id);
  // Ensure the corresponding tab entry from TabRestoreService is a tab.
  if (!TabEntryWithIdExists(tab_restore_service_->entries(), entry_id)) {
    return false;
  }

  if (model == nullptr) {
    return false;
  }

  AndroidLiveTabContextRestoreWrapper restore_context(model);
  RestoreResult result = tab_restore_service_->RestoreEntryById(
      &restore_context, entry_id,
      static_cast<ui::mojom::WindowOpenDisposition>(j_disposition));
  return result.status == RestoreResult::Status::kRestored &&
         !result.restored_tabs.empty();
}

bool RecentlyClosedTabsBridge::OpenRecentlyClosedEntry(
    JNIEnv* env,
    TabModel* model,
    int32_t entry_session_id) {
  // This should only be called when in bulk restore mode otherwise per-tab
  // restore should always be used.
  if (!tab_restore_service_) {
    return false;
  }

  if (model == nullptr) {
    return false;
  }

  AndroidLiveTabContextRestoreWrapper restore_context(model);
  RestoreResult result = tab_restore_service_->RestoreEntryById(
      &restore_context, SessionID::FromSerializedValue(entry_session_id),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  RestoreAndroidTabGroups(env, model, restore_context.GetTabGroups());
  return result.status == RestoreResult::Status::kRestored &&
         !result.restored_tabs.empty();
}

std::vector<int32_t> RecentlyClosedTabsBridge::RestoreForUndo(
    JNIEnv* env,
    TabModel* model,
    int32_t entry_id,
    const std::vector<int32_t>& tab_ids,
    const std::vector<int32_t>& indices,
    const std::vector<bool>& pinned) {
  EnsureTabRestoreService();
  if (!tab_restore_service_ || !model) {
    // Return an empty vector if there is no service or model.
    return {};
  }

  CHECK_EQ(tab_ids.size(), indices.size());
  CHECK_EQ(tab_ids.size(), pinned.size());

  std::vector<AndroidLiveTabContextUndoRestoreWrapper::ClosedTab> closed_tabs;
  closed_tabs.reserve(tab_ids.size());
  for (size_t i = 0; i < tab_ids.size(); ++i) {
    closed_tabs.push_back({tab_ids[i], indices[i], pinned[i]});
  }

  AndroidLiveTabContextUndoRestoreWrapper restore_context(
      model, std::move(closed_tabs));
  RestoreResult result = tab_restore_service_->RestoreEntryById(
      &restore_context, SessionID::FromSerializedValue(entry_id),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab);

  if (result.status == RestoreResult::Status::kEntryNotFound) {
    return {};
  }

  // An existing entry gets one ID per placement, even if none were restored.
  return restore_context.GetRestoredIdsByPlacementIndex();
}

bool RecentlyClosedTabsBridge::OpenMostRecentlyClosedEntry(JNIEnv* env,
                                                           TabModel* model) {
  EnsureTabRestoreService();
  if (!tab_restore_service_ || tab_restore_service_->entries().empty()) {
    return false;
  }

  if (model == nullptr) {
    return false;
  }

  AndroidLiveTabContextRestoreWrapper restore_context(model);
  // Do not use OpenMostRecentEntry as it uses
  // ui::mojom::WindowOpenDisposition::kUnknown.
  // ui::mojom::WindowOpenDisposition::kUnknown looks for a desktop window to
  // use (N/A on Android) this ends up replacing `restore_context` with the base
  // AndroidLiveTabContext. `restore_context` is required to rebuild groups
  // information. To avoid this just use the first entry in entries when
  // restoring.
  RestoreResult result = tab_restore_service_->RestoreEntryById(
      &restore_context, tab_restore_service_->entries().front()->id,
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  RestoreAndroidTabGroups(env, model, restore_context.GetTabGroups());
  return result.status == RestoreResult::Status::kRestored &&
         !result.restored_tabs.empty();
}

void RecentlyClosedTabsBridge::ClearRecentlyClosedEntries() {
  EnsureTabRestoreService();
  if (tab_restore_service_) {
    tab_restore_service_->ClearEntries();
  }
}

void RecentlyClosedTabsBridge::ClearLeastRecentlyUsedClosedEntries(
    int32_t num_to_remove) {
  EnsureTabRestoreService();
  if (tab_restore_service_) {
    tab_restore_service_->RemoveLeastRecentlyUsedEntries(num_to_remove);
  }
}

void RecentlyClosedTabsBridge::TabRestoreServiceChanged(
    sessions::TabRestoreService* service) {
  // Skip for unit tests.
  if (!bridge_.is_null()) {
    Java_RecentlyClosedBridge_onUpdated(AttachCurrentThread(), bridge_);
  }
}

void RecentlyClosedTabsBridge::TabRestoreServiceDestroyed(
    sessions::TabRestoreService* service) {
  tab_restore_service_observation_.Reset();
  tab_restore_service_ = nullptr;
  // Do not reset `bridge_` here: TabRestoreServiceFactory::ResetForProfile()
  // can destroy and recreate the service while the Profile remains alive.
}

void RecentlyClosedTabsBridge::OnProfileWillBeDestroyed(Profile* profile) {
  CHECK_EQ(profile, profile_);
  tab_restore_service_observation_.Reset();
  tab_restore_service_ = nullptr;
  profile_observation_.Reset();
  profile_ = nullptr;
  bridge_.Reset();
}

void RecentlyClosedTabsBridge::EnsureTabRestoreService() {
  if (tab_restore_service_ || !profile_ || profile_->ShutdownStarted()) {
    return;
  }

  tab_restore_service_ = TabRestoreServiceFactory::GetForProfile(profile_);

  // TabRestoreServiceFactory::GetForProfile() can return nullptr (e.g. in
  // incognito mode).
  if (tab_restore_service_) {
    // This does nothing if the tabs have already been loaded or they
    // shouldn't be loaded.
    tab_restore_service_->LoadTabsFromLastSession();
    tab_restore_service_observation_.Observe(tab_restore_service_.get());
  }
}

void RecentlyClosedTabsBridge::RestoreAndroidTabGroups(
    JNIEnv* env,
    TabModel* model,
    const std::map<tab_groups::TabGroupId,
                   AndroidLiveTabContextRestoreWrapper::TabGroup>& groups) {
  for (const auto& group : groups) {
    Java_RecentlyClosedBridge_restoreTabGroup(
        env, bridge_, model, group.second.visual_data.title(),
        static_cast<int>(group.second.visual_data.color()),
        group.second.tab_ids);
  }
}

static jni_zero::JniUniquePtr<RecentlyClosedTabsBridge>
JNI_RecentlyClosedBridge_Init(const JavaRef<jobject>& jbridge,
                              Profile* profile) {
  return jni_zero::MakeUnique<RecentlyClosedTabsBridge>(
      ScopedJavaGlobalRef<jobject>(jbridge), profile);
}

}  // namespace recent_tabs

DEFINE_JNI(RecentlyClosedBridge)
DEFINE_JNI(RecentlyClosedTab)
