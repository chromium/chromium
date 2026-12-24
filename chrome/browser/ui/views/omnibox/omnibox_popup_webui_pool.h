// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/memory_coordinator/memory_limit.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "components/keyed_service/core/keyed_service.h"

namespace content {
class WebContents;
}  // namespace content

namespace views {
class Widget;
}  // namespace views

class OmniboxPopupWebUIPoolHost;
class OmniboxPopupUI;
class OmniboxPopupWebUIPoolClient;
template <typename T>
class WebUIContentsWrapperT;

// The pool of WebUI omnibox popups that a profile's browser windows share. It
// tracks the hosts that share their popup, so that a window can take an
// idle popup of the same kind from another window instead of loading a new
// `WebContents`. Each popup in use stays owned by its window's host; with
// `omnibox::kOmniboxWebUIPopupShareParkOnClose`, a closing window's idle popup
// can also be parked here until another window adopts it. Used only with
// `omnibox::kOmniboxWebUIPopupShareAcrossWindows`. Created by
// `OmniboxPopupWebUIPoolFactory`. With
// `omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure`, it destroys the
// idle popups (attached and parked) under memory pressure.
class OmniboxPopupWebUIPool : public KeyedService, public base::MemoryConsumer {
 public:
  // Result of `TakeIdleWebUIContents()`.
  struct TakenWebUIContents {
    TakenWebUIContents();
    TakenWebUIContents(
        std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
        bool from_parked);
    TakenWebUIContents(TakenWebUIContents&&) noexcept;
    TakenWebUIContents& operator=(TakenWebUIContents&&) noexcept;
    ~TakenWebUIContents();

    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents;
    bool from_parked = false;
  };

  // Outcome of a popup parked in `OmniboxPopupWebUIPool`.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OmniboxPopupParkedOutcome)
  enum class ParkedPopupOutcome {
    kAdopted = 0,
    kDroppedOnHide = 1,
    kDroppedOnLastWindowClose = 2,
    kDroppedOnMemoryPressure = 3,
    kDroppedOnProcessExit = 4,
    kDroppedOnShutdown = 5,
    kMaxValue = kDroppedOnShutdown,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxPopupParkedOutcome)

  OmniboxPopupWebUIPool();
  OmniboxPopupWebUIPool(const OmniboxPopupWebUIPool&) = delete;
  OmniboxPopupWebUIPool& operator=(const OmniboxPopupWebUIPool&) = delete;
  ~OmniboxPopupWebUIPool() override;

  // KeyedService:
  void Shutdown() override;

  base::WeakPtr<OmniboxPopupWebUIPool> GetWeakPtr();

  // `host` and `client` must be removed before they are destroyed.
  void AddHost(OmniboxPopupWebUIPoolHost* host);
  // `kind` is the host's `GetSharedPopupKind()`, which can't be read
  // while the host is being destroyed.
  void RemoveHost(OmniboxPopupWebUIPoolHost* host, OmniboxPopupState kind);
  void AddClient(OmniboxPopupWebUIPoolClient* client);
  void RemoveClient(OmniboxPopupWebUIPoolClient* client);

  // Returns whether a parked popup or a host other than `host`, of the same
  // popup kind, has WebUI content.
  bool HasWebUIContent(const OmniboxPopupWebUIPoolHost& host) const;

  // Returns whether a parked popup or a host other than `host`, of the same
  // popup kind, has WebUI content whose page is still loading.
  bool HasLoadingWebUIContent(const OmniboxPopupWebUIPoolHost& host) const;

  // Returns an idle popup of the same kind as `host`, preferring a parked popup
  // in the pool before releasing one from another browser window, or returns an
  // empty result (`contents == nullptr`) if there is none.
  TakenWebUIContents TakeIdleWebUIContents(
      const OmniboxPopupWebUIPoolHost& host);

  // Destroys any parked popup and any idle popups of the same kind as `host` in
  // other browser windows. Returns how many it destroyed.
  size_t DropOtherIdleWebUIContents(const OmniboxPopupWebUIPoolHost& host);

  // Returns whether the last popup of `kind` was destroyed with its browser
  // window since the last call for `kind`.
  bool ConsumeHolderClosed(OmniboxPopupState kind);

  // Posts a task that runs a client waiting for a loading popup; see
  // `OmniboxPopupWebUIPoolClient::RequestWebUIContents()`. Called when a
  // popup's page finishes loading and when a client is removed.
  void PostRunWaitingClient();

  // Records the browser window of the profile that was activated last.
  void OnBrowserWindowActivated(views::Widget* browser_widget);

  // Destroys the idle popups. A classic or full popup in the browser window
  // that was activated last is kept until it has been hidden for
  // `omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout`: the user is
  // likely to open it again soon, and memory pressure that persists would
  // otherwise reload it on every use. AI Mode popups are opened less often, so
  // they are always dropped. Returns how many popups it destroyed.
  size_t DropIdleWebUIContents();

  // Returns whether memory pressure at `limit` drops the idle popups.
  static bool ShouldDropIdleWebUIContents(base::MemoryLimit limit);

  // base::MemoryConsumer:
  void OnReleaseMemory() override;
  void OnUpdateMemoryLimit() override;

  bool HasParkedWebUIContentForTesting(OmniboxPopupState kind) const;
  content::WebContents* GetParkedWebContentsForTesting(OmniboxPopupState kind);
  void ParkWebUIContentsForTesting(
      OmniboxPopupState kind,
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents);
  size_t HostCountForTesting() const;
  size_t ClientCountForTesting() const;

 private:
  class ParkedPopup;

  // Returns whether `parked_popups_` holds a usable popup for `kind`.
  bool HasUsableParkedPopup(OmniboxPopupState kind) const;
  // Returns whether any host of `kind` has an idle attached popup, or a
  // non-crashed hidden attached popup that is still loading.
  bool HasIdleOrLoadingHiddenAttachedPopup(OmniboxPopupState kind) const;
  // Stores `contents` in `parked_popups_` for `kind`, replacing any prior
  // parked entry.
  void ParkWebUIContents(
      OmniboxPopupState kind,
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents);
  // Removes and returns the parked popup for `kind` if it is usable and not
  // loading, or returns null (dropping an unusable entry if present).
  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  TakeParkedWebUIContents(OmniboxPopupState kind);
  // Drops the parked popup for `kind`, if any, recording `outcome` if not
  // already recorded, waking a waiting client if it was loading, and returning
  // whether the dropped entry was usable.
  bool DropParkedPopup(OmniboxPopupState kind, ParkedPopupOutcome outcome);
  // Drops all parked popups, recording `outcome` for any whose outcome is not
  // yet recorded, waking a waiting client if any was loading, and returning
  // how many dropped entries were usable.
  size_t DropAllParkedPopups(ParkedPopupOutcome outcome);
  // Posts `DropExitedParkedPopup()` so a parked popup whose render process
  // exited is destroyed outside observer dispatch.
  void PostDropExitedParkedPopup(OmniboxPopupState kind);
  // Drops the parked popup for `kind` if it is no longer usable and wakes any
  // client waiting for it to finish loading.
  void DropExitedParkedPopup(OmniboxPopupState kind);

  // Runs the pending request of at most one client per call, since running a
  // second one would immediately steal the popup from the first. Only clients
  // in the window that was activated last run theirs, or clients in any window
  // if none is known. The others run theirs when their window is activated.
  void RunWaitingClient();

  std::vector<raw_ptr<OmniboxPopupWebUIPoolHost>> hosts_;
  base::flat_map<OmniboxPopupState, std::unique_ptr<ParkedPopup>>
      parked_popups_;
  base::flat_set<OmniboxPopupState> holder_closed_kinds_;
  std::vector<raw_ptr<OmniboxPopupWebUIPoolClient>> clients_;
  base::WeakPtr<views::Widget> last_active_browser_widget_;
  std::optional<base::MemoryConsumerRegistration> memory_consumer_registration_;
  bool is_shutting_down_ = false;
  base::WeakPtrFactory<OmniboxPopupWebUIPool> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_
