// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_H_
#define COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_H_

#include <list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/token.h"
#include "base/uuid.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_user_agent_override.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/sessions_export.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/ui_base_types.h"

namespace sessions {

class LiveTab;
class TabRestoreServiceObserver;

// TabRestoreService is responsible for maintaining the most recently closed
// tabs and windows. When a tab is closed TabRestoreService::CreateHistoricalTab
// is invoked and a Tab is created to represent the tab. Similarly, when a
// browser is closed, BrowserClosing is invoked and a Window is created to
// represent the window. Similarly, when a group is closed,
// CreateHistoricalGroup is invoked and a Group is created to represent the
// group.
//
// To restore a tab/window from the TabRestoreService invoke RestoreEntryById
// or RestoreMostRecentEntry.
//
// To listen for changes to the set of entries managed by the TabRestoreService
// add an observer.
class SESSIONS_EXPORT TabRestoreService : public KeyedService {
 public:
  typedef std::list<std::unique_ptr<tab_restore::Entry>> Entries;
  typedef base::RepeatingCallback<bool(const SerializedNavigationEntry& entry)>
      DeletionPredicate;

  struct RestoreResult {
    enum class Status { kRestored, kEntryNotFound, kWindowCreationFailed };
    Status status = Status::kEntryNotFound;
    // A successful restore can have no surviving tabs if they closed
    // synchronously.
    std::vector<raw_ptr<LiveTab>> restored_tabs;
  };

  ~TabRestoreService() override = default;

  // Adds/removes an observer. TabRestoreService does not take ownership of
  // the observer.
  virtual void AddObserver(TabRestoreServiceObserver* observer) = 0;
  virtual void RemoveObserver(TabRestoreServiceObserver* observer) = 0;

  // Creates a Tab to represent |live_tab| and notifies observers the list of
  // entries has changed.
  //
  // When |context| is an app window, this records the whole window and
  // returns the Window entry's id. Returns the SessionID of the top-level
  // entry stored by this call, or std::nullopt if nothing was stored (e.g.
  // while restoring, no restorable navigations, or the entry was filtered
  // out). The id identifies the entry at return time; the entry may later be
  // removed (pruning, restore, clear).
  virtual std::optional<SessionID> CreateHistoricalTab(LiveTab* live_tab,
                                                       int index) = 0;

  // Creates a Group to represent a tab group with ID |id|, containing group
  // metadata and all tabs within the group.
  //
  // Returns the SessionID of the top-level entry stored by this call, or
  // std::nullopt if nothing was stored (e.g. while restoring, no restorable
  // navigations, or the entry was filtered out). The id identifies the entry
  // at return time; the entry may later be removed (pruning, restore, clear).
  virtual std::optional<SessionID> CreateHistoricalGroup(
      LiveTabContext* context,
      const tab_groups::TabGroupId& id) = 0;

  // Creates a Split to represent a split view with ID |id|, containing
  // the two tabs within the split.
  virtual void CreateHistoricalSplit(LiveTabContext* context,
                                     const split_tabs::SplitTabId& id) = 0;

  // Invoked when the group is done closing.
  virtual void GroupClosed(const tab_groups::TabGroupId& group) = 0;

  // Invoked when the group is did not fully close, e.g. because one of the tabs
  // had a beforeunload handler.
  virtual void GroupCloseStopped(const tab_groups::TabGroupId& group) = 0;

  // Invoked when the ephemeral tab group `group_id` is promoted to a regular
  // group. Closed tab entries (and tabs inside closed split entries) that were
  // captured while `group_id` was ephemeral are promoted to permanent group
  // entries with `visual_data`. Entries of groups that were never ephemeral
  // are not touched.
  virtual void PromoteEphemeralTabGroup(
      const tab_groups::TabGroupId& group_id,
      const tab_groups::TabGroupVisualData& visual_data) = 0;

  // Invoked when `group_id` is saved (or re-saved) as `saved_group_id`. Sets
  // the saved group id of closed entries (tabs, splits, groups, and windows)
  // in `group_id` whose saved group id differs. No-op (no rewrite, no
  // notification) if nothing changes.
  virtual void UpdateSavedTabGroupId(const tab_groups::TabGroupId& group_id,
                                     const base::Uuid& saved_group_id) = 0;

  // Invoked when the split is done closing.
  virtual void SplitClosed(const split_tabs::SplitTabId& id) = 0;

  // Invoked when the split did not fully close.
  virtual void SplitCloseStopped(const split_tabs::SplitTabId& id) = 0;

  // TODO(blundell): Rename and fix comment.
  // Invoked when a browser is closing. If |context| is a tabbed browser with
  // at least one tab, a Window is created, added to entries and observers are
  // notified.
  //
  // Returns the SessionID of the top-level entry stored by this call, or
  // std::nullopt if nothing was stored (e.g. while restoring, no restorable
  // navigations, or the entry was filtered out). The id identifies the entry
  // at return time; the entry may later be removed (pruning, restore, clear).
  virtual std::optional<SessionID> BrowserClosing(LiveTabContext* context) = 0;

  // TODO(blundell): Rename and fix comment.
  // Invoked when the browser is done closing.
  virtual void BrowserClosed(LiveTabContext* context) = 0;

  // Removes all entries from the list and notifies observers the list
  // of tabs has changed.
  virtual void ClearEntries() = 0;

  // Removes all SerializedNavigationEntries matching |predicate| and notifies
  // observers the list of tabs has changed.
  virtual void DeleteNavigationEntries(const DeletionPredicate& predicate) = 0;

  // Returns the entries, ordered with most recently closed entries at the
  // front.
  virtual const Entries& entries() const = 0;

  // Restores the most recently closed entry using the same placement rules as
  // RestoreEntryById(). Does nothing if there are no entries.
  virtual void RestoreMostRecentEntry(LiveTabContext* context) = 0;

  // Removes the Entry with id |id|. The entry could be a Tab, Group, or Window.
  virtual void RemoveEntryById(SessionID id) = 0;

  // Bulk removes the least recently used |num_to_remove| entries.
  virtual void RemoveLeastRecentlyUsedEntries(int num_to_remove) = 0;

  // Restores an entry by id. Returns kEntryNotFound if |id| is unknown, or
  // kWindowCreationFailed if a required window could not be created. In the
  // latter case, the entry remains available for retry.
  // On success, returns only the restored tabs that are still open.
  //
  // If |context| is NULL, this creates a new window for the entry.
  // |disposition| is respected, but the attributes (tabstrip index, browser
  // window) of the tab when it was closed will be respected if disposition is
  // UNKNOWN.
  virtual RestoreResult RestoreEntryById(
      LiveTabContext* context,
      SessionID id,
      ui::mojom::WindowOpenDisposition disposition) = 0;

  // Loads the tabs and previous session. This does nothing if the tabs
  // from the previous session have already been loaded.
  virtual void LoadTabsFromLastSession() = 0;

  // Returns true if the tab entries have been loaded.
  virtual bool IsLoaded() const = 0;

  // Deletes the last session.
  virtual void DeleteLastSession() = 0;

  // Returns true if we're in the process of restoring some entries.
  virtual bool IsRestoring() const = 0;
};

}  // namespace sessions

#endif  // COMPONENTS_SESSIONS_CORE_TAB_RESTORE_SERVICE_H_
