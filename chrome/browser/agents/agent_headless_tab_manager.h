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
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class NavigationHandle;
struct OpenURLParams;
class WebContents;
}  // namespace content

namespace agents {

// Reason a headless tab left headless management.
enum class AgentHeadlessTabRemoveReason {
  // The headless tab was closed and destroyed.
  kClosed,
  // The headless tab was promoted to a normal browser tab via `ToTab()`.
  kPromoted,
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

// Options for promoting a headless tab into a normal browser tab via `ToTab()`.
struct PromoteHeadlessTabOptions {
  PromoteHeadlessTabOptions();
  PromoteHeadlessTabOptions(const PromoteHeadlessTabOptions&);
  PromoteHeadlessTabOptions& operator=(const PromoteHeadlessTabOptions&);
  PromoteHeadlessTabOptions(PromoteHeadlessTabOptions&&) noexcept;
  PromoteHeadlessTabOptions& operator=(PromoteHeadlessTabOptions&&) noexcept;
  ~PromoteHeadlessTabOptions();

  // Target normal regular-profile window (required; rejects incognito, app,
  // popup, and closing windows).
  raw_ptr<BrowserWindowInterface> window = nullptr;
  // Optional tab-strip insertion index; appends when unset.
  std::optional<int> index;
  // Whether to activate the promoted tab. Setting true requires
  // `has_user_gesture`.
  bool active = false;
  // Whether to unmute the promoted tab. Setting true requires
  // `has_user_gesture`.
  bool unmute = false;
  // True when triggered by a user gesture.
  bool has_user_gesture = false;
};

// Result of promoting a headless tab into a normal browser tab via `ToTab()`.
struct PromotedHeadlessTabInfo {
  PromotedHeadlessTabInfo();
  PromotedHeadlessTabInfo(const PromotedHeadlessTabInfo&);
  PromotedHeadlessTabInfo& operator=(const PromotedHeadlessTabInfo&);
  PromotedHeadlessTabInfo(PromotedHeadlessTabInfo&&) noexcept;
  PromotedHeadlessTabInfo& operator=(PromotedHeadlessTabInfo&&) noexcept;
  ~PromotedHeadlessTabInfo();

  int tab_id = -1;
  SessionID window_id = SessionID::InvalidValue();
  tabs::TabHandle tab;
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

  // Returns whether `agent_id` currently holds active, unpaused, exclusive
  // write permission on `tab` within `task_id`.
  using TabWriteAccessValidator =
      base::RepeatingCallback<bool(const extensions::ExtensionId&,
                                   std::string_view,
                                   tabs::TabHandle)>;

  // Called synchronously right before `AdoptFromTab()` detaches a validated
  // normal tab from its `TabStripModel`, so the owner can detach any tab-close
  // observer without mistaking the adoption for a closed tab.
  using WillAdoptTabCallback = base::RepeatingCallback<void(tabs::TabHandle)>;

  // Called synchronously right after `AdoptFromTab()` moves a validated normal
  // tab into headless ownership under `(agent_id, task_id)`.
  using DidAdoptTabCallback = base::RepeatingCallback<
      void(const extensions::ExtensionId&, std::string_view, tabs::TabHandle)>;

  // Called synchronously right after `ToTab()` inserts a promoted headless tab
  // back into a normal browser window as `tab` under `(agent_id, task_id)`.
  using DidPromoteTabCallback = base::RepeatingCallback<
      void(const extensions::ExtensionId&, std::string_view, tabs::TabHandle)>;

  AgentHeadlessTabManager(Profile* profile,
                          ActiveTaskValidator active_task_validator,
                          TabWriteAccessValidator tab_write_access_validator,
                          WillAdoptTabCallback will_adopt_tab_callback,
                          DidAdoptTabCallback did_adopt_tab_callback,
                          DidPromoteTabCallback did_promote_tab_callback);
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

  // Moves an existing normal browser tab (`source_tab`) with active write
  // permission in `(agent_id, task_id)` into always-muted headless ownership
  // without reloading, preserving its `SessionTabHelper` tab ID and
  // `navigable_id`. Rejects pinned, split, sole-tab-in-window, or
  // camera/microphone-capturing tabs.
  base::expected<AgentHeadlessTabInfo, std::string> AdoptFromTab(
      const extensions::ExtensionId& agent_id,
      std::string_view task_id,
      tabs::TabHandle source_tab);

  // Promotes a headless tab owned by `agent_id` into a normal browser tab in
  // `options.window` without reloading, preserving its tab ID and
  // `navigable_id`.
  base::expected<PromotedHeadlessTabInfo, std::string> ToTab(
      const extensions::ExtensionId& agent_id,
      int headless_tab_id,
      PromoteHeadlessTabOptions options);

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
  AgentHeadlessTabInfo AdoptWebContentsInternal(
      const extensions::ExtensionId& agent_id,
      std::string_view task_id,
      std::unique_ptr<content::WebContents> web_contents);
  bool CanAcceptNewContents(int source_tab_id) const;
  content::WebContents* HandleAddNewContents(
      int source_tab_id,
      std::unique_ptr<content::WebContents> new_contents,
      bool* was_blocked);
  content::WebContents* HandleOpenURLInNewTab(
      int source_tab_id,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback);
  void HandleCloseRequested(int headless_tab_id);
  void HandleTabUpdated(int headless_tab_id, std::optional<GURL> fav_icon_url);
  void DestroyEntry(int headless_tab_id);

  const raw_ptr<Profile> profile_;
  ActiveTaskValidator active_task_validator_;
  TabWriteAccessValidator tab_write_access_validator_;
  WillAdoptTabCallback will_adopt_tab_callback_;
  DidAdoptTabCallback did_adopt_tab_callback_;
  DidPromoteTabCallback did_promote_tab_callback_;

  uint64_t next_creation_seq_ = 1;
  base::flat_map<int, std::unique_ptr<Entry>> tabs_;

  base::ObserverList<Observer> observers_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_HEADLESS_TAB_MANAGER_H_
