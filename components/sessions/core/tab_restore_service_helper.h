// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_HELPER_H_
#define COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_HELPER_H_

#include <map>
#include <optional>
#include <set>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/trace_event/memory_dump_provider.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/sessions_export.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

namespace sessions {

class TabRestoreServiceImpl;
class TabRestoreServiceClient;
class LiveTabContext;
class TabRestoreServiceObserver;

// Helper class used to implement TabRestoreService. See tab_restore_service.h
// for method-level comments.
class SESSIONS_EXPORT TabRestoreServiceHelper
    : public base::trace_event::MemoryDumpProvider {
 public:
  using DeletionPredicate = TabRestoreService::DeletionPredicate;
  using Entries = TabRestoreService::Entries;
  using Entry = tab_restore::Entry;
  using Tab = tab_restore::Tab;
  using TimeFactory = tab_restore::TimeFactory;
  using Window = tab_restore::Window;
  using Group = tab_restore::Group;
  using Split = tab_restore::Split;

  // Provides a way for the client to add behavior to the tab restore service
  // helper (e.g. implementing tabs persistence).
  class Observer {
   public:
    // Invoked before the entries are cleared.
    virtual void OnClearEntries();

    // Invoked when navigations from entries have been deleted.
    virtual void OnNavigationEntriesDeleted();

    // Invoked when fields of existing entries have been modified in place and
    // the persisted entries need to be rewritten.
    virtual void OnEntriesModified();

    // Invoked on successful restore of |id|. |removed_entry| points to the
    // top-level entry about to be erased, or end() if none will be erased.
    virtual void OnRestoreEntryById(SessionID id,
                                    Entries::const_iterator removed_entry);

    // Invoked after an entry was added.
    virtual void OnAddEntry();

   protected:
    virtual ~Observer();
  };

  // Max number of entries we'll keep around.
  static const int kMaxEntries = 25;

  // Creates a new `TabRestoreServiceHelper`. Does not take ownership of
  // `tab_restore_service`, `client`, or `time_factory`. `time_factory` may be
  // null.
  TabRestoreServiceHelper(TabRestoreService* tab_restore_service,
                          TabRestoreServiceClient* client,
                          TimeFactory* time_factory);

  TabRestoreServiceHelper(const TabRestoreServiceHelper&) = delete;
  TabRestoreServiceHelper& operator=(const TabRestoreServiceHelper&) = delete;

  ~TabRestoreServiceHelper() override;

  void SetHelperObserver(Observer* observer);

  // Creates a mapping of local to saved ids for groups that have a
  // saved_group_id. Take in a window's group storage type, and outputs a type
  // usable for UpdateSavedGroupIDsForTabEntries.
  static std::map<tab_groups::TabGroupId, base::Uuid>
  CreateLocalSavedGroupIDMapping(
      const std::map<tab_groups::TabGroupId, std::unique_ptr<Group>>& groups);

  // Updates the saved group IDs for tabs based on the provided group mapping.
  // Used by RestoreEntryByID.
  static void UpdateSavedGroupIDsForTabEntries(
      std::vector<std::unique_ptr<tab_restore::Tab>>& tabs,
      const std::map<tab_groups::TabGroupId, base::Uuid>& group_mapping);

  // Helper methods used to implement TabRestoreService.
  void AddObserver(TabRestoreServiceObserver* observer);
  void RemoveObserver(TabRestoreServiceObserver* observer);
  std::optional<SessionID> CreateHistoricalTab(LiveTab* live_tab, int index);
  std::optional<SessionID> BrowserClosing(LiveTabContext* context);
  void BrowserClosed(LiveTabContext* context);
  std::optional<SessionID> CreateHistoricalGroup(
      LiveTabContext* context,
      const tab_groups::TabGroupId& id);
  void CreateHistoricalSplit(LiveTabContext* context,
                             const split_tabs::SplitTabId& id);
  void GroupClosed(const tab_groups::TabGroupId& group);
  void GroupCloseStopped(const tab_groups::TabGroupId& group);
  void PromoteEphemeralTabGroup(
      const tab_groups::TabGroupId& group_id,
      const tab_groups::TabGroupVisualData& visual_data);
  void UpdateSavedTabGroupId(const tab_groups::TabGroupId& group_id,
                             const base::Uuid& saved_group_id);
  void SplitClosed(const split_tabs::SplitTabId& id);
  void SplitCloseStopped(const split_tabs::SplitTabId& id);
  void ClearEntries();
  void DeleteNavigationEntries(const DeletionPredicate& predicate);

  const Entries& entries() const;
  void RestoreMostRecentEntry(LiveTabContext* context);
  void RemoveEntryById(SessionID id);
  void RemoveLeastRecentlyUsedEntries(int num_to_remove);
  TabRestoreService::RestoreResult RestoreEntryById(
      LiveTabContext* context,
      SessionID id,
      ui::mojom::WindowOpenDisposition disposition);
  bool IsRestoring() const;

  // Notifies observers the entries have changed.
  void NotifyEntriesChanged();

  // Notifies the persistence observer that existing entries were modified in
  // place, and the entries observers unless a restore is in progress (in which
  // case RestoreEntryById() notifies once it finishes).
  void NotifyEntriesModified();

  // Notifies observers the service has loaded.
  void NotifyLoaded();

  // Adds |entry| to the list of entries. If |notify| is true, observers are
  // notified. If |to_front| is true the entry is added to the front, otherwise
  // the back. Normal closes go to the front, but tab/window closes from the
  // previous session are added to the back. Returns true if the entry was stored,
  // false if it failed FilterEntry or if the service is full and |to_front| is false.
  bool AddEntry(std::unique_ptr<Entry> entry, bool notify, bool to_front);

  // Prunes |entries_| to contain only kMaxEntries, and removes uninteresting
  // entries.
  void PruneEntries();

  // Returns an iterator into |entries_| whose id or original_id matches |id|.
  // If |id| identifies a Window, then its iterator position will be returned.
  // If it identifies a tab, then the iterator position of the Window in which
  // the Tab resides is returned.
  Entries::iterator GetEntryIteratorById(SessionID id);

  // From base::trace_event::MemoryDumpProvider
  bool OnMemoryDump(const base::trace_event::MemoryDumpArgs& args,
                    base::trace_event::ProcessMemoryDump* pmd) override;

  // Calls `ValidateTab`, `ValidateWindow`, `ValidateGroup`, or `ValidateSplit`
  // as appropriate.
  static bool ValidateEntry(const Entry& entry);

 private:
  friend class TabRestoreServiceImpl;

  // Populates the tab's navigations from the LiveTab, and its browser_id and
  // pinned state from the context.
  void PopulateTab(Tab* tab,
                   int index,
                   LiveTabContext* context,
                   LiveTab* live_tab);

  LiveTabContext* CreateNormalContext(LiveTabContext* context);

  // Helper for `RestoreEntryById()` that restores a single tab and returns the
  // `LiveTabContext` into which it was restored (creating a new window if
  // `context` is null). Respects `disposition`, or the tab's original
  // attributes when `disposition` is `kUnknown`. If `live_tab` is non-null,
  // populates it with the restored `LiveTab`.
  // `session_restore_type` indicates the type of session entry the tab belongs
  // to. `is_restoring_group_or_window` indicates whether the tab is restored
  // alongside other tabs in the same group or window.
  // Returns nullptr if a required context cannot be created.
  LiveTabContext* RestoreTab(const Tab& tab,
                             LiveTabContext* context,
                             ui::mojom::WindowOpenDisposition disposition,
                             sessions::tab_restore::Type session_restore_type,
                             LiveTab** live_tab,
                             bool is_restoring_group_or_window);

  // The first tab chooses |destination|. Later tabs are added to that context.
  LiveTab* RestoreNextTab(const Tab& tab,
                          LiveTabContext* initial_context,
                          LiveTabContext** destination,
                          ui::mojom::WindowOpenDisposition disposition,
                          tab_restore::Type type,
                          bool is_restoring_group_or_window);

  LiveTab* AddTabToContext(const Tab& tab,
                           LiveTabContext& context,
                           int index,
                           ui::mojom::WindowOpenDisposition disposition,
                           tab_restore::Type type,
                           bool is_restoring_group_or_window);

  // Helper for `RestoreEntryById()`. Restores a single entry from `window`,
  // identified by `id`, which may be a tab, group, or split. Returns nullptr
  // if the required context cannot be created, leaving the entry available.
  LiveTabContext* RestoreTabOrGroupFromWindow(
      Window& window,
      SessionID id,
      LiveTabContext* context,
      ui::mojom::WindowOpenDisposition disposition,
      std::vector<base::WeakPtr<LiveTab>>* live_tabs);

  // Helper function for RestoreEntryById(). Restores a single tab from the
  // `split` and returns the remaining tab.
  std::unique_ptr<Tab> RestoreOneTabFromSplit(
      Split& split,
      SessionID id,
      LiveTabContext** context,
      ui::mojom::WindowOpenDisposition disposition,
      sessions::tab_restore::Type session_restore_type,
      std::vector<base::WeakPtr<LiveTab>>& live_tabs);

  // Restores a single split view from `group` and returns its destination.
  base::expected<LiveTabContext*, TabRestoreService::RestoreResult::Status>
  RestoreSplitFromGroup(Group& group,
                        SessionID id,
                        LiveTabContext* context,
                        ui::mojom::WindowOpenDisposition disposition,
                        std::vector<base::WeakPtr<LiveTab>>& live_tabs);

  // Helper function for CreateHistoricalGroup. Returns a Group populated with
  // metadata for the tab group `id`.
  std::unique_ptr<Group> CreateHistoricalGroupImpl(
      LiveTabContext* context,
      const tab_groups::TabGroupId& id);

  // Helper function for CreateHistoricalSplit. Returns a Split populated with
  // metadata for the split view 'id'.
  std::unique_ptr<tab_restore::Split> CreateHistoricalSplitImpl(
      LiveTabContext* context,
      const split_tabs::SplitTabId& id,
      const std::vector<std::pair<int, LiveTab*>>& split_tabs);

  // Returns true if |tab| has at least one navigation and
  // |tab->current_navigation_index| is in bounds.
  static bool ValidateTab(const Tab& tab);

  // Validates all the tabs in a window, plus the window's active tab index.
  static bool ValidateWindow(const Window& window);

  // Validates all the tabs in a group.
  static bool ValidateGroup(const Group& group);

  // Validates the two tabs in a split.
  static bool ValidateSplit(const Split& split);

  // Removes all navigation entries matching |predicate| from |tab|.
  // Returns true if |tab| should be deleted because it is empty.
  static bool DeleteFromTab(const DeletionPredicate& predicate, Tab* tab);

  // Removes all navigation entries matching |predicate| from tabs in |window|.
  // Returns true if |window| should be deleted because it is empty.
  static bool DeleteFromWindow(const DeletionPredicate& predicate,
                               Window* window);

  // Removes all navigation entries matching |predicate| from tabs in |group|.
  // Returns true if |group| should be deleted because it is empty.
  static bool DeleteFromGroup(const DeletionPredicate& predicate, Group* group);

  // Removes all navigation entries matching |predicate| from tabs in |split|.
  // Returns true if both tabs in |split| are deleted. If only one tab is
  // deleted, it is moved to |remaining_tab|.
  static bool DeleteFromSplit(const DeletionPredicate& predicate,
                              Split* split,
                              std::unique_ptr<Tab>& remaining_tab);

  // Returns true if |tab| is one we care about restoring.
  bool IsTabInteresting(const Tab& tab);

  // Checks whether |window| is interesting --- if it only contains a single,
  // uninteresting tab, it's not interesting.
  bool IsWindowInteresting(const Window& window);

  // Checks whether |group| is interesting -- as long as it contains tabs,
  // it is.
  bool IsGroupInteresting(const Group& group);

  // Checks whether |split| is interesting -- as long as it contains at least
  // one interesting tab, it is.
  bool IsSplitInteresting(const Split& split);

  // Validates and checks |entry| for interesting.
  bool FilterEntry(const Entry& entry);

  // Finds tab entries with the old browser_id and sets it to the new one.
  void UpdateTabBrowserIDs(SessionID::id_type old_id, SessionID new_id);

  // Gets the current time. This uses the time_factory_ if there is one.
  base::Time TimeNow() const;

  const raw_ptr<TabRestoreService> tab_restore_service_;

  raw_ptr<Observer> observer_;

  raw_ptr<TabRestoreServiceClient> client_;

  // Set of entries. They are ordered from most to least recent.
  Entries entries_;

  // Are we restoring a tab? If this is true we ignore requests to create a
  // historical tab.
  bool restoring_;

  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  base::ObserverList<
      TabRestoreServiceObserver,
      /*check_empty=*/false,
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>::Unchecked
      observer_list_;

  // Set of contexts that we've received a BrowserClosing method for but no
  // corresponding BrowserClosed. We cache the set of contexts closing to
  // avoid creating historical tabs for them.
  std::set<raw_ptr<LiveTabContext>> closing_contexts_;

  // Set of groups that we've received a CreateHistoricalGroup method for but no
  // corresponding GroupClosed. We cache the set of groups closing to avoid
  // creating historical tabs for them.
  std::set<tab_groups::TabGroupId> closing_groups_;

  // Maps SplitTabId to the specific SessionIDs participating in the closure.
  std::map<split_tabs::SplitTabId, std::set<SessionID>> closing_split_tabs_;

  const raw_ptr<TimeFactory> time_factory_;
};

}  // namespace sessions

#endif  // COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_HELPER_H_
