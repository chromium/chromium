// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TAB_GROUP_COORDINATOR_H_
#define CHROME_BROWSER_AGENTS_AGENT_TAB_GROUP_COORDINATOR_H_

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"

class BrowserWindowInterface;
class Profile;
class TabGroup;
class TabStripModel;

namespace agents {

// Profile-scoped desktop coordinator that groups newly actuated tabs into a
// per-conversation tab group referenced by `tabs::TabCollectionHandle`.
//
// Because `tabs::TabCollectionHandle` stays stable across same-window reorders
// and cross-window drags/moves for non-ephemeral groups, this coordinator
// avoids per-window tracking and resolves the live `TabGroup` and
// `TabStripModel` directly from handles on demand. Tabs that cannot be pulled
// into the conversation's group (for example, pinned tabs, split tabs, already
// grouped tabs, or tabs in another window) are left untouched and recorded in
// the conversation's `standalone_tabs`.
class AgentTabGroupCoordinator {
 public:
  struct LiveTabGroup {
    raw_ptr<TabGroup> group = nullptr;
    raw_ptr<TabStripModel> tab_strip = nullptr;
    raw_ptr<BrowserWindowInterface> browser = nullptr;
  };

  // `profile` may be null (in which case `SyncConversation()` is a no-op and
  // returns false). When non-null, `profile` must outlive this coordinator.
  explicit AgentTabGroupCoordinator(Profile* profile);
  AgentTabGroupCoordinator(const AgentTabGroupCoordinator&) = delete;
  AgentTabGroupCoordinator& operator=(const AgentTabGroupCoordinator&) = delete;
  ~AgentTabGroupCoordinator();

  // Resolves `group_handle` to a live, non-ephemeral, non-closing tab group
  // currently attached to a normal, non-closing browser window belonging to
  // `profile`. Returns `std::nullopt` if `profile` is null, or if the handle is
  // null, destroyed, detached, ephemeral, closing, or belongs to a different
  // profile or non-normal/deleting window.
  static std::optional<LiveTabGroup> ResolveLiveTabGroup(
      const Profile* profile,
      tabs::TabCollectionHandle group_handle);

  // Returns whether `tab` can safely be pulled into `target_group_handle` (or
  // into a newly created group if `target_group_handle` is null or its
  // underlying collection has been destroyed). Returns false if `profile` or
  // `tab` is null, or for pinned tabs, split tabs, tabs already in any group,
  // tabs outside a normal non-closing editable tab strip belonging to
  // `profile`, tabs in a different window than a live `target_group_handle`,
  // creating a new group or pulling into a non-focused group during Focus Mode,
  // or when `target_group_handle` still exists but is currently detached or
  // closing.
  static bool CanPullTabIntoGroup(
      const Profile* profile,
      tabs::TabInterface* tab,
      tabs::TabCollectionHandle target_group_handle);

  // Synchronizes newly added `allowed_write_tabs` for the conversation
  // identified by `(extension_id, conversation_id)`, updating `group_handle`
  // and `standalone_tabs` in place. Returns true if `group_handle` or
  // `standalone_tabs` changed.
  //
  // Each tab in `allowed_write_tabs` is processed at most once per task so a
  // tab manually ungrouped by the user is never pulled back into the group.
  bool SyncConversation(
      const extensions::ExtensionId& extension_id,
      std::string_view conversation_id,
      std::u16string_view default_title,
      const base::flat_set<tabs::TabHandle>& allowed_write_tabs,
      tabs::TabCollectionHandle& group_handle,
      base::flat_set<tabs::TabHandle>& standalone_tabs);

  // Clears per-task processed-tab tracking for the conversation identified by
  // `(extension_id, conversation_id)`.
  void ClearConversationState(const extensions::ExtensionId& extension_id,
                              std::string_view conversation_id);

  // Clears per-task processed-tab tracking for all conversations of
  // `extension_id`.
  void ClearAgentState(const extensions::ExtensionId& extension_id);

  // Clears all per-task processed-tab tracking.
  void ClearAllState();

 private:
  using ConversationKey = std::pair<extensions::ExtensionId, std::string>;

  const raw_ptr<Profile> profile_;
  // Tabs already evaluated for an active task so a tab manually dragged out of
  // the conversation's group is not re-grouped on subsequent updates.
  base::flat_map<ConversationKey, base::flat_set<tabs::TabHandle>>
      processed_tabs_;
  bool is_syncing_ = false;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TAB_GROUP_COORDINATOR_H_
