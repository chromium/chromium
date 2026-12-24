// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/multi_memory_consumer.h"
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
class Profile;
template <typename T>
class WebUIContentsWrapperT;

// The pool of WebUI omnibox popups that a profile's browser windows share. It
// tracks the hosts that share their popup, so that a window can take an
// idle popup of the same kind from another window instead of loading a new
// `WebContents`. Each popup in use stays owned by its window's host; with
// `omnibox::kOmniboxWebUIPopupShareParkOnClose`, a closing window's idle popup
// can also be parked here until another window adopts it, and with
// `omnibox::kOmniboxWebUIPopupShareSparePopup`, when multiple windows of a
// registered kind are open and at least one has a popup while another has none,
// the pool preloads a detached spare popup once no popup of that kind is idle
// or loading. Used only with `omnibox::kOmniboxWebUIPopupShareAcrossWindows`.
// Created by `OmniboxPopupWebUIPoolFactory`. Drops idle popups under memory
// pressure with `omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure`, and
// drops/suppresses preloaded spares at moderate memory pressure with
// `omnibox::kOmniboxWebUIPopupShareSparePopup`.
class OmniboxPopupWebUIPool : public KeyedService,
                              public base::MultiMemoryConsumer {
 public:
  // Where `TakeIdleWebUIContents()` obtained a returned popup.
  enum class TakenFrom {
    kOtherWindow,
    kParked,
    kSpare,
  };

  // Result of `TakeIdleWebUIContents()`.
  struct TakenWebUIContents {
    TakenWebUIContents();
    TakenWebUIContents(
        std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
        TakenFrom taken_from);
    TakenWebUIContents(TakenWebUIContents&&) noexcept;
    TakenWebUIContents& operator=(TakenWebUIContents&&) noexcept;
    ~TakenWebUIContents();

    std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents;
    TakenFrom taken_from = TakenFrom::kOtherWindow;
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

  // `profile` may be null only in tests (`CHECK_IS_TEST()`), which disables
  // detached spare popup preloading. When non-null, `profile` is retained until
  // `Shutdown()` and must remain valid until then.
  explicit OmniboxPopupWebUIPool(Profile* profile = nullptr);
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

  // Returns an idle popup of the same kind as `host`, or an empty result
  // (`contents == nullptr`) if there is none. Prefers a park-on-close popup
  // over stealing from another window, and prefers an idle attached popup over
  // a preloaded spare so window switches do not destroy and reload popups.
  TakenWebUIContents TakeIdleWebUIContents(
      const OmniboxPopupWebUIPoolHost& host);

  // Destroys any idle popups of the same kind as `host` in other browser
  // windows, and any parked popup other than a preloaded spare kept for an
  // empty window when `omnibox::kOmniboxWebUIPopupShareSparePopup` is enabled.
  // Returns how many it destroyed.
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

  // Called after a host's popup paints a frame on screen, so the pool can
  // preload a detached spare popup without contending with the first paint.
  void OnPopupPresented(OmniboxPopupState kind);

  // Called when a host's popup finishes loading, so a waiting client can take
  // it and, when `can_schedule_spare` is true, the pool can preload a spare if
  // the loaded popup is still busy.
  void OnWebUIContentsLoaded(OmniboxPopupState kind,
                             bool can_schedule_spare = true);

  // Destroys the idle popups. A classic or full popup in the browser window
  // that was activated last is kept until it has been hidden for
  // `omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout`: the user is
  // likely to open it again soon, and memory pressure that persists would
  // otherwise reload it on every use. AI Mode popups are opened less often, so
  // they are always dropped. Returns how many popups it destroyed.
  size_t DropIdleWebUIContents();

  // Returns whether memory pressure at `limit` drops the idle popups.
  static bool ShouldDropIdleWebUIContents(base::MemoryLimit limit);

  // Returns whether memory pressure at `limit` drops and suppresses preloaded
  // spare popups.
  static bool ShouldSuppressSparePopup(base::MemoryLimit limit);

  // base::MultiMemoryConsumer:
  void OnReleaseMemory(std::string_view name) override;
  void OnUpdateMemoryLimit(std::string_view name,
                           base::MemoryLimit memory_limit) override;

  bool HasParkedWebUIContentForTesting(OmniboxPopupState kind) const;
  content::WebContents* GetParkedWebContentsForTesting(OmniboxPopupState kind);
  void ParkWebUIContentsForTesting(
      OmniboxPopupState kind,
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents);
  size_t HostCountForTesting() const;
  size_t ClientCountForTesting() const;

 private:
  class ParkedPopup;

  // Returns whether detached spare popup preloading is enabled and safe now.
  bool ShouldCreateSparePopup() const;
  // Returns whether `parked_popups_` holds a usable popup for `kind`.
  bool HasUsableParkedPopup(OmniboxPopupState kind) const;
  // Returns whether any host of `kind` has an idle attached popup, or a
  // non-crashed loading attached popup (hidden only unless
  // `include_shown_loading` is true).
  bool HasIdleOrLoadingAttachedPopup(OmniboxPopupState kind,
                                     bool include_shown_loading = false) const;
  // Posts a task to preload a detached spare popup for `kind` if none is
  // already queued.
  void ScheduleMaybeCreateSparePopup(OmniboxPopupState kind);
  // Preloads and parks one detached spare popup for `kind` if any host of
  // `kind` holds a popup, another host of `kind` has none, and none is idle or
  // loading.
  void MaybeCreateSparePopup(OmniboxPopupState kind);
  // Stores `contents` in `parked_popups_` for `kind`, replacing any prior
  // parked entry. `is_spare` distinguishes preloaded spares from popups parked
  // on window close.
  void ParkWebUIContents(
      OmniboxPopupState kind,
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents,
      bool is_spare = false);
  // Removes and returns the parked popup for `kind` if it is usable and not
  // loading, or returns an empty result (dropping an unusable entry if
  // present).
  TakenWebUIContents TakeParkedWebUIContents(OmniboxPopupState kind);
  // Drops the parked popup for `kind`, if any, recording `outcome` if not
  // already recorded, waking a waiting client if it was loading, and returning
  // whether the dropped entry was usable.
  bool DropParkedPopup(OmniboxPopupState kind, ParkedPopupOutcome outcome);
  // Drops parked popups (only preloaded spares when `spares_only` is true),
  // recording `outcome` for any whose outcome is not yet recorded, waking a
  // waiting client if any was loading, and returning how many dropped entries
  // were usable.
  size_t DropAllParkedPopups(ParkedPopupOutcome outcome,
                             bool spares_only = false);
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

  raw_ptr<Profile> profile_;
  std::vector<raw_ptr<OmniboxPopupWebUIPoolHost>> hosts_;
  base::flat_map<OmniboxPopupState, std::unique_ptr<ParkedPopup>>
      parked_popups_;
  base::flat_set<OmniboxPopupState> holder_closed_kinds_;
  base::flat_set<OmniboxPopupState> spare_creation_pending_;
  std::vector<raw_ptr<OmniboxPopupWebUIPoolClient>> clients_;
  base::WeakPtr<views::Widget> last_active_browser_widget_;
  std::optional<base::MultiMemoryConsumerRegistration>
      memory_consumer_registration_;
  bool is_shutting_down_ = false;
  base::WeakPtrFactory<OmniboxPopupWebUIPool> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_H_
