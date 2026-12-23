// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_RECENTLY_CLOSED_TABS_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_RECENTLY_CLOSED_TABS_BRIDGE_H_

#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/recent_tabs/jni_headers/RecentlyClosedBridge_shared_jni.h"
#include "chrome/browser/ui/android/tab_model/android_live_tab_context_wrapper.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

namespace recent_tabs {

// Used to iterating over sessions::TabRestoreService::Entries in most recently
// added tab to least recently added tab order.
class TabIterator {
 public:
  using iterator_category = std::forward_iterator_tag;
  using difference_type = size_t;
  using value_type = sessions::tab_restore::Tab;
  using pointer = value_type*;
  using reference = value_type&;

  TabIterator(const sessions::TabRestoreService::Entries& entries,
              sessions::TabRestoreService::Entries::const_iterator it);

  ~TabIterator();

  static TabIterator begin(const sessions::TabRestoreService::Entries& entries);

  static TabIterator end(const sessions::TabRestoreService::Entries& entries);

  // Whether the current entry is a sessions::tab_restore::Tab.
  bool IsCurrentEntryTab() const;

  // Gets an iterator to the current entry being traversed.
  sessions::TabRestoreService::Entries::const_iterator CurrentEntry() const;

  TabIterator& operator++();
  TabIterator operator++(int);
  bool operator==(const TabIterator& other) const;
  const sessions::tab_restore::Tab& operator*() const;
  const sessions::tab_restore::Tab* operator->() const;

 private:
  void SetupInnerTabList();

  const raw_ref<const sessions::TabRestoreService::Entries> entries_;
  sessions::TabRestoreService::Entries::const_iterator current_entry_;
  raw_ptr<const std::vector<std::unique_ptr<sessions::tab_restore::Tab>>>
      tabs_ = nullptr;
  std::optional<std::vector<
      std::unique_ptr<sessions::tab_restore::Tab>>::const_reverse_iterator>
      current_tab_ = std::nullopt;
  raw_ptr<const sessions::tab_restore::Tab> current_tab_ptr_ = nullptr;
};

// Provides the list of recently closed tabs to Java.
class RecentlyClosedTabsBridge : public sessions::TabRestoreServiceObserver {
 public:
  RecentlyClosedTabsBridge(
      jni_zero::ScopedJavaGlobalRef<JRecentlyClosedBridge> jbridge,
      Profile* profile);

  RecentlyClosedTabsBridge(const RecentlyClosedTabsBridge&) = delete;
  RecentlyClosedTabsBridge& operator=(const RecentlyClosedTabsBridge&) = delete;
  ~RecentlyClosedTabsBridge() override;

  bool GetRecentlyClosedEntries(
      JNIEnv* env,
      jni_zero::JavaRef<JList<JRecentlyClosedEntry>> jentries,
      int32_t max_entry_count);
  bool OpenRecentlyClosedTab(TabModel* model,
                             int32_t tab_session_id,
                             int32_t j_disposition);
  bool OpenRecentlyClosedEntry(JNIEnv* env,
                               TabModel* model,
                               int32_t session_id);
  // Restores a previously saved entry of closed tabs for an undo operation.
  // Returns the new tab id per placement index (-1 if not restored), or an
  // empty vector if the entry does not exist, there is no service, or `model`
  // is null or belongs to a different profile.
  std::vector<int32_t> RestoreForUndo(TabModel* model,
                                      int32_t entry_id,
                                      const std::vector<int32_t>& tab_ids,
                                      const std::vector<int32_t>& indices,
                                      const std::vector<bool>& pinned);
  bool OpenMostRecentlyClosedEntry(JNIEnv* env, TabModel* model);
  void ClearRecentlyClosedEntries();
  void ClearLeastRecentlyUsedClosedEntries(int32_t num_to_remove);

  // Observer callback for TabRestoreServiceObserver. Notifies the Java bridge
  // that the recently closed tabs list has changed.
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;

  // Observer callback when our associated TabRestoreService is destroyed.
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;

 private:
  // Constructs and initializes tab_restore_service_ if it is null.
  // tab_restore_service_ may still be NULL, however, in incognito mode.
  void EnsureTabRestoreService();

  // Returns true if `model` belongs to `profile_` and `tab_restore_service_`
  // is available (initializing it if needed).
  bool EnsureTabRestoreServiceForModel(TabModel* model);

  void RestoreAndroidTabGroups(
      JNIEnv* env,
      TabModel* model,
      const std::map<tab_groups::TabGroupId,
                     AndroidLiveTabContextRestoreWrapper::TabGroup>& groups);

  // The Java RecentlyClosedBridge.
  jni_zero::ScopedJavaGlobalRef<JRecentlyClosedBridge> bridge_;

  // The profile whose recently closed tabs are being monitored.
  raw_ptr<Profile> profile_;

  // TabRestoreService that we are observing.
  raw_ptr<sessions::TabRestoreService> tab_restore_service_;

  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      tab_restore_service_observation_{this};
};

}  // namespace recent_tabs

#endif  // CHROME_BROWSER_ANDROID_RECENTLY_CLOSED_TABS_BRIDGE_H_
