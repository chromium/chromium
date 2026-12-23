// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SESSIONS_SESSION_RESTORE_H_
#define CHROME_BROWSER_SESSIONS_SESSION_RESTORE_H_

#include <stdint.h>

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "build/build_config.h"
#include "chrome/browser/sessions/session_restore_observer.h"
#include "components/sessions/core/session_types.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class BrowserWindowInterface;
class Profile;
class SessionRestoreImpl;
#if BUILDFLAG(IS_ANDROID)
class TabModel;
#endif  // BUILDFLAG(IS_ANDROID)

namespace content {
class WebContents;
}

struct StartupTab;
using StartupTabs = std::vector<StartupTab>;

// SessionRestore handles restoring either the last or saved session. Session
// restore come in two variants, asynchronous or synchronous. The synchronous
// variety is meant for startup and blocks until restore is complete.
// TODO(crbug.com/469787848): Migrate SessionRestore implementation internals
// to BrowserWindowInterface.
class SessionRestore {
 public:
  // Same type as SessionRestoreStateCounts, which is declared next to
  // SessionRestoreObserver because the observer interface reports it. This
  // alias lets existing callers keep using SessionRestore::StateCounts.
  using StateCounts = SessionRestoreStateCounts;

  // Keys of the per-profile `kPreSmartRestartSessionState` dictionary pref,
  // which holds the tab and window counts saved before a restart. Profile
  // counts are saved separately in local state; see
  // ProfileDiffAfterRestartRecorder.
  static constexpr char kNormalTabsKey[] = "normal_tabs";
  static constexpr char kNormalWindowsKey[] = "normal_windows";
  static constexpr char kAppTabsKey[] = "app_tabs";
  static constexpr char kAppWindowsKey[] = "app_windows";

  // Bitmask representing behaviors available when restoring a session. Populate
  // using the values below.
  using BehaviorBitmask = uint32_t;

  enum {
    // Indicates the active tab of the supplied browser should be closed.
    CLOBBER_CURRENT_TAB = 1 << 0,

    // Indicates that if there is a problem restoring the last session then a
    // new tabbed browser should be created.
    ALWAYS_CREATE_TABBED_BROWSER = 1 << 1,

    // Restore blocks until complete. This is intended for use during startup
    // when we want to block until restore is complete.
    SYNCHRONOUS = 1 << 2,

    // Restore apps as well.
    RESTORE_APPS = 1 << 3,

    // Restores normal browsers.
    RESTORE_BROWSER = 1 << 4,
  };

  // Notification callback list.
  using CallbackList = base::RepeatingCallbackList<void(Profile*, int)>;
  using RestoredCallback = base::RepeatingCallback<void(Profile*, int)>;

  SessionRestore(const SessionRestore&) = delete;
  SessionRestore& operator=(const SessionRestore&) = delete;

  // Restores the last session. `behavior` is a bitmask of Behaviors. If window
  // creation is disallowed for the profile, no restore starts, even if a
  // `browser` was supplied. Otherwise the first window may reuse `browser`.
  // For synchronous restores, returns the last active browser,
  // or nullptr if no browser was restored or restoration was canceled. For
  // asynchronous restores, returns `browser` if restoration starts, otherwise
  // nullptr; completion is reported separately.
  //
  // If `startup_tabs` is non-empty, a tab is added for each of the URLs.
  static BrowserWindowInterface* RestoreSession(
      Profile* profile,
      BrowserWindowInterface* browser,
      BehaviorBitmask behavior,
      const StartupTabs& startup_tabs);

  struct RestoreResult {
    base::WeakPtr<BrowserWindowInterface> browser;
    bool canceled = false;
  };

  // Restores synchronously. A canceled restore may still have a surviving
  // window. Startup may use it, but must not fall back to creating another.
  static RestoreResult RestoreSessionForStartup(
      Profile* profile,
      BehaviorBitmask behavior,
      const StartupTabs& startup_tabs);

  // Restores the last session when the last session crashed. It's a wrapper
  // of function RestoreSession.
  static void RestoreSessionAfterCrash(BrowserWindowInterface* browser);

  // Opens the startup pages when the last session crashed.
  static void OpenStartupPagesAfterCrash(BrowserWindowInterface* browser);

  // Specifically used in the restoration of a foreign session.  This function
  // restores the given session windows to multiple browsers. Takes a callback
  // that receives only the windows that were created. Rejected or canceled
  // restores can produce an empty or partial result.
  static void RestoreForeignSessionWindows(
      Profile* profile,
      std::vector<const sessions::SessionWindow*>::const_iterator begin,
      std::vector<const sessions::SessionWindow*>::const_iterator end,
      base::OnceCallback<void(std::vector<BrowserWindowInterface*>)> callback);

  // Specifically used in the restoration of a foreign session.  This method
  // restores the given session tab to the browser of `source_web_contents` if
  // the disposition is not NEW_WINDOW. Returns the WebContents corresponding
  // to the restored tab, or nullptr if restoration is rejected or a required
  // window cannot be created. If `disposition` is CURRENT_TAB,
  // `source_web_contents` may be destroyed. If `skip_renderer_creation` is
  // true and `disposition` is BACKGROUND_TAB, initialize the tab lazily.
  static content::WebContents* RestoreForeignSessionTab(
      content::WebContents* source_web_contents,
      const sessions::SessionTab& tab,
      ui::mojom::WindowOpenDisposition disposition,
      bool skip_renderer_creation = false);

#if BUILDFLAG(IS_ANDROID)
  // Restores `tab` as a background tab without a renderer into `tab_model`
  // with no parent tab. Returns the restored WebContents, or nullptr if tab
  // creation fails.
  static content::WebContents* RestoreForeignSessionTabInBackground(
      TabModel* tab_model,
      const sessions::SessionTab& tab);
#endif  // BUILDFLAG(IS_ANDROID)

  // Returns true if we're in the process of restoring |profile|.
  static bool IsRestoring(const Profile* profile);

  // Returns true if any profile's own last session is currently being
  // restored. Restores of sessions from other devices (foreign sessions) are
  // ignored.
  static bool IsAnySessionCurrentlyRestoring();

  // Returns true if any session has been restored during the current process
  // lifetime.
  static bool IsAnySessionRestored();

  // Returns true if synchronously restoring a session.
  static bool IsRestoringSynchronously();

  // Registers a callback that is notified every time session restore completes.
  // Note that 'complete' means all the browsers and tabs have been created but
  // have not necessarily finished loading. The integer supplied to the callback
  // indicates the number of tabs that were created.
  static base::CallbackListSubscription RegisterOnSessionRestoredCallback(
      const RestoredCallback& callback);

  // Add/remove an observer to/from this session restore.
  static void AddObserver(SessionRestoreObserver* observer);
  static void RemoveObserver(SessionRestoreObserver* observer);

  // Get called when the tab loader finishes loading tabs in tab restore even
  // without session restore started.
  static void OnTabLoaderFinishedLoadingTabs();

  // Is called when windows are read from the last session restore file.
  static void OnGotSession(
      Profile* profile,
      bool for_apps,
      const std::vector<const sessions::SessionWindow*>& windows);

 private:
  friend class SessionRestoreImpl;
  FRIEND_TEST_ALL_PREFIXES(SessionRestoreObserverTest, SingleSessionRestore);
  FRIEND_TEST_ALL_PREFIXES(SessionRestoreObserverTest,
                           SequentialSessionRestores);
  FRIEND_TEST_ALL_PREFIXES(SessionRestoreObserverTest,
                           ConcurrentSessionRestores);
  FRIEND_TEST_ALL_PREFIXES(SessionRestoreObserverTest,
                           TabManagerShouldObserveSessionRestore);

  // Session restore observer list.
  using SessionRestoreObserverList =
      base::ObserverList<SessionRestoreObserver>::Unchecked;

  SessionRestore();

  static RestoreResult StartRestore(Profile* profile,
                                    BrowserWindowInterface* browser,
                                    BehaviorBitmask behavior,
                                    const StartupTabs& startup_tabs);

  // Accessor for |*on_session_restored_callbacks_|. Creates a new object the
  // first time so that it always returns a valid object.
  static CallbackList* on_session_restored_callbacks();

  // Accessor for the observer list. Create the list the first time to always
  // return a valid reference.
  static SessionRestoreObserverList* observers();

  // Notify SessionRestoreObservers session restore started. If there are
  // multiple concurrent session restores, observers get notified only once in
  // the first session restore.
  static void NotifySessionRestoreStartedLoadingTabs();

  // Whether session restore started or not.
  static bool session_restore_started_;
};

#endif  // CHROME_BROWSER_SESSIONS_SESSION_RESTORE_H_
