// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_HEADLESS_TAB_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_HEADLESS_TAB_MANAGER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "extensions/common/extension_id.h"
#include "url/gurl.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace agents {

// Reason a headless tab left headless management.
enum class AgentHeadlessTabRemoveReason {
  // The headless tab was closed and destroyed.
  kClosed,
};

// Snapshot of a task-scoped, always-muted background headless tab owned by an
// agent extension.
struct AgentHeadlessTabInfo {
  AgentHeadlessTabInfo();
  AgentHeadlessTabInfo(const AgentHeadlessTabInfo&);
  AgentHeadlessTabInfo& operator=(const AgentHeadlessTabInfo&);
  AgentHeadlessTabInfo(AgentHeadlessTabInfo&&) noexcept;
  AgentHeadlessTabInfo& operator=(AgentHeadlessTabInfo&&) noexcept;
  ~AgentHeadlessTabInfo();

  friend bool operator==(const AgentHeadlessTabInfo&,
                         const AgentHeadlessTabInfo&) = default;

  // Unique integer ID (collision-free with `chrome.tabs`; preserved across
  // `AdoptFromTab()` and `ToTab()`).
  int id = -1;
  // WebDriver BiDi top-level browsing context ID (DevTools main-frame token).
  std::string navigable_id;
  extensions::ExtensionId agent_id;
  std::string task_id;
  GURL url;
  std::u16string title;
  GURL fav_icon_url;
};

// Desktop profile-scoped manager owning task-scoped, always-muted background
// headless `WebContents` isolated from `chrome.tabs` and `TabStripModel`.
class AgentHeadlessTabManager : public ProfileObserver {
 public:
  // Pure observation interface for headless tab lifecycle events. Notifications
  // are called inline after state updates finish; observers must not create or
  // close headless tabs (read-only queries are safe because state is already
  // updated). Teardown via `ClearAllTabs()` does not notify.
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnHeadlessTabCreated(const AgentHeadlessTabInfo& tab) {}
    virtual void OnHeadlessTabUpdated(int headless_tab_id,
                                      const AgentHeadlessTabInfo& tab) {}
    virtual void OnHeadlessTabRemoved(const extensions::ExtensionId& agent_id,
                                      int headless_tab_id,
                                      AgentHeadlessTabRemoveReason reason) {}
  };

  // Returns whether `(agent_id, task_id)` names a currently active task.
  using ActiveTaskValidator =
      base::RepeatingCallback<bool(const extensions::ExtensionId&,
                                   std::string_view)>;

  AgentHeadlessTabManager(Profile* profile,
                          ActiveTaskValidator active_task_validator);
  AgentHeadlessTabManager(const AgentHeadlessTabManager&) = delete;
  AgentHeadlessTabManager& operator=(const AgentHeadlessTabManager&) = delete;
  ~AgentHeadlessTabManager() override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // Creates an always-muted background headless tab owned by `(agent_id,
  // task_id)`, opened to `about:blank` with the default 1280x800 viewport.
  base::expected<AgentHeadlessTabInfo, std::string> Create(
      const extensions::ExtensionId& agent_id,
      std::string_view task_id);

  // Closes and destroys a headless tab owned by `agent_id` (whether
  // agent-created or adopted). Use `ToTab()` to return a tab to the tab strip.
  base::expected<void, std::string> Close(
      const extensions::ExtensionId& agent_id,
      int headless_tab_id);

  // Returns metadata for a headless tab owned by `agent_id`, or `std::nullopt`.
  std::optional<AgentHeadlessTabInfo> Get(
      const extensions::ExtensionId& agent_id,
      int headless_tab_id) const;

  // Lists headless tabs owned by `agent_id` in creation order, optionally
  // filtered by `task_id`.
  std::vector<AgentHeadlessTabInfo> Query(
      const extensions::ExtensionId& agent_id,
      std::optional<std::string_view> task_id) const;

  // Closes and destroys all remaining headless tabs owned by `(agent_id,
  // task_id)` (for example, when `stopTask()` completes).
  void CloseTabsForTask(const extensions::ExtensionId& agent_id,
                        std::string_view task_id);

  // Closes and destroys all remaining headless tabs owned by `agent_id`
  // (whether agent-created or adopted) when the extension unloads (matching
  // `Close()` and `CloseTabsForTask()`).
  void HandleAgentUnloaded(const extensions::ExtensionId& agent_id);

  // Lookup helpers for WebDriver BiDi and UI integration.
  content::WebContents* GetWebContents(int headless_tab_id) const;
  std::optional<AgentHeadlessTabInfo> GetByWebContents(
      const content::WebContents* web_contents) const;
  std::optional<AgentHeadlessTabInfo> GetByNavigableId(
      std::string_view navigable_id) const;
  bool HasHeadlessTabsForAgent(const extensions::ExtensionId& agent_id) const;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  friend class AgentHeadlessTabManagerTest;
  class HeadlessTabHost;
  struct Entry;

  void ClearAllTabs();
  base::expected<void, std::string> CheckCapacity(
      const extensions::ExtensionId& agent_id,
      std::string_view task_id) const;
  AgentHeadlessTabInfo BuildInfo(const Entry& entry) const;
  base::expected<AgentHeadlessTabInfo, std::string> AdoptWebContentsInternal(
      const extensions::ExtensionId& agent_id,
      std::string_view task_id,
      std::unique_ptr<content::WebContents> web_contents);
  void HandleCloseRequested(int headless_tab_id);
  void HandleTabUpdated(int headless_tab_id, std::optional<GURL> fav_icon_url);
  void DestroyEntry(int headless_tab_id);

  const raw_ptr<Profile> profile_;
  ActiveTaskValidator active_task_validator_;

  uint64_t next_creation_seq_ = 1;
  base::flat_map<int, std::unique_ptr<Entry>> tabs_;

  base::ObserverList<Observer> observers_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_HEADLESS_TAB_MANAGER_H_
