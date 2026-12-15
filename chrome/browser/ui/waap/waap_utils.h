// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WAAP_WAAP_UTILS_H_
#define CHROME_BROWSER_UI_WAAP_WAAP_UTILS_H_

#include <memory>

#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "url/gurl.h"

class Profile;

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace ui {
struct ColorProviderKey;
}

namespace waap {

// Represents the source of a new browser window creation. Used to slice the
// InitialWebUI.NewWindow.* histograms. The first window that paints in the
// browser process is recorded under InitialWebUI.Startup.* instead, whatever
// its source.
// LINT.IfChange(NewWindowCreationSource)
enum class NewWindowCreationSource {
  // kUnknown = 0,  // Deprecated; unset source is now represented with
  //                // `std::optional`.
  // kBrowserInitiated = 1,  // Deprecated; split into specific sources below.
  // Created by dragging tab(s) out of a tab strip into a new window via
  // `TabDragController` or `TabDragWindowAdapterImpl`.
  kDragToNewWindow = 2,
  // Created when restoring saved windows or tabs, e.g. `SessionRestoreImpl`
  // (including `kLastAndUrlsStartupPref` and foreign tab restore),
  // `BrowserLiveTabContext::Create()` (`TabRestoreService` window restore), or
  // Ash `BrowserRestoreObserver` opening startup URLs in a new window after a
  // restore.
  kSessionRestore = 3,
  // Created via `chrome::OpenEmptyWindow()`,
  // `chrome::ScopedTabbedBrowserDisplayer`, or UI/feature helpers opening an
  // initial window when the profile has none (e.g. keyboard shortcut
  // Ctrl/Cmd+N, app menu "New window" / "New Incognito window", macOS Dock or
  // menu bar commands, AppleScript, Glic, Actor, background mode, or settings /
  // singleton-tab helpers). The window usually starts with a single NTP tab (or
  // initially empty before the caller adds a tab), though startup tabs may be
  // added during browser creation when `should_trigger_session_restore` is
  // true.
  kNewEmptyWindow = 4,
  // Created by moving existing tab(s) or a tab group into a new window, e.g.
  // via `chrome::MoveTabsToNewWindow()`, `chrome::MoveGroupToNewWindow()`,
  // `BrowserTabStripModelDelegate::CreateNewStripWithTabs()`, or workspace /
  // desk tab-grouping tools.
  kMoveTabsToNewWindow = 5,
  // Created by a browser or app launch that opens a new normal browser window,
  // e.g. `StartupBrowserCreatorImpl::OpenTabsInBrowser()` (OS/shell shortcut or
  // `--new-window` handled by an already running browser, or opening a window
  // for another profile or Guest mode), macOS AppleEvent URL launch, launching
  // a web/extension app configured to open in a browser tab when no tabbed
  // window exists, or launching a ChromeOS desk template or coral group
  // (`DesksTemplatesAppLaunchHandler`).
  kLaunch = 6,
  // Created by `SessionRestoreImpl::FinishedTabCreation()` as a fallback when
  // the restored session has no tabbed browser windows. Unlike
  // `kSessionRestore`, this window restores no tabs; it only opens the startup
  // tabs or the NTP.
  kSessionRestoreFallback = 7,
  // Created during navigation in `Navigate()` (`browser_navigator.cc`), web app
  // navigation capturing (`navigation_capturing_process.cc`), or navigation
  // helpers (`ChromeWebContentsHandler`, `OmniboxEverywhereService`, macOS
  // bookmark menu, Ash `NewTabWithPostData`), e.g. opening a link in a new
  // window or incognito window
  // (`ui::mojom::WindowOpenDisposition::kNewWindow` / `kOffTheRecord`),
  // Shift+Enter in the omnibox, navigating when no tabbed browser window exists
  // for the profile, or capturing/reparenting a web app navigation into a new
  // tabbed browser window.
  kNavigation = 8,
  // Created by an extension API or extension host helper opening a new normal
  // browser window, e.g. `chrome.windows.create()`, `chrome.tabs.create()`,
  // `chrome.runtime.openOptionsPage()`, `OpenTabHelper`, or
  // `ChromeExtensionHostDelegate`.
  kExtension = 9,
  // Created by test helpers (e.g. `InProcessBrowserTest::AddBlankTabAndShow()`,
  // `CreateBrowser()`, `CreateIncognitoBrowser()`, `CreateGuestBrowser()`, or
  // `SyncTest`). Not recorded to `InitialWebUI.NewWindow.*` histograms.
  kTest = 10,
  kMaxValue = kTest,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/histograms.xml:CreationSource)

// Result of initial surface synchronization for the WebUI toolbar. Orders the
// reload button's first paint against the browser window's first presentation.
// If the reload button never paints, records whether the window closed or its
// renderer went away, and whether that happened before or after the browser
// window's presentation. A paint after the browser window's presentation does
// not mean the surface sync deadline expired: Viz presents the browser frame as
// soon as the toolbar surface has any frame, even one that does not show the
// reload button yet.
// LINT.IfChange(InitialWebUISurfaceSyncResult)
enum class InitialWebUISurfaceSyncResult {
  kPaintedByBrowserPresentation = 0,
  kPaintedAfterBrowserPresentation = 1,
  kClosedAfterBrowserPresentation = 2,
  kRenderProcessGoneAfterBrowserPresentation = 3,
  kClosedBeforeBrowserPresentation = 4,
  kRenderProcessGoneBeforeBrowserPresentation = 5,
  kMaxValue = kRenderProcessGoneBeforeBrowserPresentation,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:InitialWebUISurfaceSyncResult)

// Returns true if the given URL is for an enabled initial WebUI under
// `browser_context` (see `content::WebUIConfig::IsInitialWebUI()`). This only
// checks the URL; callers that already have a `content::WebContents` should
// use `WebContents::IsForInitialWebUI()` instead.
bool IsForInitialWebUI(content::BrowserContext* browser_context,
                       const GURL& url);

class PrewarmHelper {
 public:
  // Configures the WebContents used for a non-tab WebUI (e.g. page type, page
  // load metrics, task manager tag, background color, and zoom gestures).
  // `profile` is the profile of the window showing `web_contents`. When
  // `web_contents` is in TopChromeWebUIProfile, `profile` is first set as its
  // user profile.
  static void ConfigureWebUIContents(content::WebContents* web_contents,
                                     Profile* profile,
                                     int task_manager_string_id);

  // Creates the WebContents of the Top Chrome WebUI at `url` in
  // `contents_profile`, without configuring or navigating it. If `url` is for
  // an initial WebUI (see `IsForInitialWebUI()`), the WebContents is created
  // for an initial WebUI (see
  // `content::WebContents::CreateParams::is_for_initial_webui`), so only a
  // WebContents created here commits `url` as an initial WebUI navigation.
  // When `initially_hidden` is true, the WebContents starts hidden so
  // background prewarming does not register as a visible page load.
  static std::unique_ptr<content::WebContents> CreateWebUIContents(
      Profile& contents_profile,
      const GURL& url,
      bool initially_hidden = false);

  // Prewarms the WebContents of the Top Chrome WebUI at `url` for a window of
  // `profile`. Creates the WebContents in
  // webui::GetProfileForTopChromeWebUIContents() and configures it for
  // `profile` using ConfigureWebUIContents(). If `pre_navigate` is true, starts
  // loading `url`; otherwise, only initializes the renderer process. When
  // `initially_hidden` is true, the WebContents starts hidden so background
  // prewarming does not register as a visible page load.
  static std::unique_ptr<content::WebContents> PrewarmWebUiContents(
      Profile* profile,
      const GURL& url,
      int task_manager_string_id,
      bool pre_navigate,
      bool initially_hidden = false);

#if !BUILDFLAG(IS_ANDROID)
  // Returns the color provider key that `ConfigureWebUIContents()` gives the
  // WebContents, which the WebUI keeps until it is attached to a window.
  static ui::ColorProviderKey GetColorProviderKey(Profile* profile);

  // Prewarms and navigates an unbound WebUI toolbar WebContents in
  // TopChromeWebUIProfile, seeding its prewarm color provider key from
  // `template_profile` without binding a user profile. Runs `seed` after
  // configuring the WebContents and before `LoadURL()`, since
  // `WebUIRenderFrameCreated()` can run inside `LoadURL()`. When
  // `initially_hidden` is true, the WebContents starts hidden so background
  // prewarming does not register as a visible page load.
  static std::unique_ptr<content::WebContents> PrewarmUnboundWebUIContents(
      Profile& template_profile,
      base::FunctionRef<void(content::WebContents&)> seed,
      bool initially_hidden = false);

  // Binds an unbound `web_contents` in TopChromeWebUIProfile to `profile`: sets
  // its user profile, creates `PrefsTabHelper` and syncs renderer prefs,
  // switches the prewarm color provider source only when `profile`'s key
  // differs from the current prewarm source's key, and recomputes
  // WebPreferences. Returns whether the color provider key changed.
  static bool BindUserProfile(content::WebContents& web_contents,
                              Profile& profile);
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  static void ConfigureCommonWebUiContents(content::WebContents* web_contents,
                                           int task_manager_string_id,
                                           bool create_prefs_tab_helper);
};

}  // namespace waap

#endif  // CHROME_BROWSER_UI_WAAP_WAAP_UTILS_H_
