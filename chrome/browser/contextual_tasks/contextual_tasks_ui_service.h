// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_types.h"
#include "chrome/browser/contextual_tasks/verified_submitted_tabs_store.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "content/public/browser/page_navigator.h"
#include "net/base/backoff_entry.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "url/gurl.h"
#include "url/origin.h"

class AimEligibilityService;
class BrowserWindowInterface;
class GoogleServiceAuthError;
class Profile;

namespace base {
class Uuid;
}  // namespace base

namespace content {
class RenderFrameHost;
class WebContents;
struct GlobalRenderFrameHostToken;
struct OpenURLParams;
}  // namespace content

namespace contextual_search {
class ContextualSearchSessionHandle;
enum class ContextualSearchSource;
}  // namespace contextual_search

namespace lens {
class LensMediaLinkHandler;
}  // namespace lens

namespace signin {
class AccessTokenFetcher;
class IdentityManager;
struct AccessTokenInfo;
}  // namespace signin

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace contextual_tasks {

inline constexpr char kTaskQueryParam[] = "chrome_task_id";
inline constexpr char kChromeHostParam[] = "chrome_host";

class ContextualTasksCookieSynchronizer;
class ContextualTasksEligibilityManager;
class ContextualTasksService;
class ContextualTasksUIInterface;
class ContextualTasksUiServiceDelegate;
class ContextualTasksWindowTracker;
class ContextualTasksWindowTrackerManager;

struct StartTaskUiOptions {
  bool associate_web_contents = true;
  omnibox::ChromeAimEntryPoint entry_point =
      omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT;
  bool use_mstk_for_task_association = false;
  std::optional<base::TimeTicks> open_time_ticks = std::nullopt;
};

// A service used to coordinate all of the side panel instances showing an AI
// thread. Events like tab switching and Intercepted navigations from both the
// sidepanel and omnibox will be routed here.
class ContextualTasksUiService : public KeyedService {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnContextualTasksUiServiceShutdown(
        ContextualTasksUiService* service) {}
    virtual void OnLensOverlayStateChanged(bool is_showing) {}
  };

  ContextualTasksUiService(
      Profile* profile,
      std::unique_ptr<ContextualTasksUiServiceDelegate> delegate,
      contextual_tasks::ContextualTasksService* contextual_tasks_service,
      signin::IdentityManager* identity_manager,
      AimEligibilityService* aim_eligibility_service,
      std::unique_ptr<ContextualTasksEligibilityManager> eligibility_manager,
      std::unique_ptr<ContextualTasksCookieSynchronizer> cookie_synchronizer);
  ContextualTasksUiService(const ContextualTasksUiService&) = delete;
  ContextualTasksUiService operator=(const ContextualTasksUiService&) = delete;
  ~ContextualTasksUiService() override;

  // KeyedService:
  void Shutdown() override;

  // Triggers the cookie synchronization to the isolated partition.
  virtual void EnsureCookiesSynced(
      base::OnceClosure callback = base::DoNothing());

  // Clears the cookies in the isolated partition, e.g. after the user signs
  // out of Google on the web, so the partition no longer carries the
  // signed-out account's session.
  virtual void ClearWebviewPartitionCookies(
      base::OnceClosure callback = base::DoNothing());

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  Profile* profile() const { return profile_; }

  // Registers a tracked window with its ID, associated task ID, and URL.
  void RegisterWindow(ContextualTaskId task_id,
                      const GURL& url,
                      ContextualWindowId window_id);

  // Requests the browser to close a tracked window.
  void CloseTrackedWindow(ContextualWindowId window_id);

  // A notification that the browser attempted to navigate to the AI page. If
  // this method is being called, it means the navigation was blocked and should
  // open in the side panel for `source_tab`.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  virtual void OnNavigationToAiPageIntercepted(
      const GURL& url,
      base::WeakPtr<tabs::TabInterface> source_tab);

  // A notification to this service that a link in the AI thread was clicked by
  // the user. This will open a tab and associate it with the visible thread.
  virtual void OnThreadLinkClicked(
      const GURL& url,
      base::Uuid task_id,
      base::WeakPtr<tabs::TabInterface> tab,
      base::WeakPtr<BrowserWindowInterface> browser,
      const url::Origin& initiator_origin);

  // Determines if a new tab should be allowed to open for a thread link click.
  // Returns false if the link can be handled by focusing an existing tab or
  // scrolling/highlighting a citation.
  bool ShouldAllowNewTabOpen(const GURL& url,
                             BrowserWindowInterface* browser,
                             const base::Uuid& task_id);

  // A notification that a navigation to the search results page occurred in the
  // contextual tasks WebUI while being viewed in the side panel.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  virtual void OnSearchResultsNavigationInSidePanel(
      content::OpenURLParams url_params,
      base::WeakPtr<ContextualTasksUIInterface> web_ui_interface);

  // Returns true if `url` is allowed as a `window.open()` target from the
  // desktop rearchitected side panel.
  static bool IsAllowedWindowOpenTargetUrl(const GURL& url);

  // Returns true if popups without a user gesture are permitted for the side
  // panel's committed origin (or via `--disable-popup-blocking`). Neither
  // `profile` nor `source_contents` is retained. Returns false if `profile` is
  // `nullptr` unless `--disable-popup-blocking` is set. If `source_contents` is
  // `nullptr` or has no valid committed URL, falls back to the default popup
  // content setting.
  static bool IsSidePanelPopupAllowedWithoutGesture(
      Profile* profile,
      content::WebContents* source_contents);

  // A notification that a navigation is occurring. This method gives the
  // service the opportunity to prevent the navigation from happening in
  // order to handle it manually. Returns true if the navigation is being
  // handled by the service (e.g. the navigation is blocked), and false
  // otherwise. The WebContents the navigation originated from is provided
  // along with `from_can_create_window` which indicates whether the navigation
  // would open in a new tab or window. The `is_from_embedded_page` param is to
  // help determine if the navigation was from something like a link or redirect
  // versus an action in Chrome's UI like back/forward.
  virtual bool HandleNavigation(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      bool is_from_embedded_page,
      bool from_can_create_window,
      bool is_same_site_or_from_ui,
      const std::optional<url::Origin>& initiator_origin,
      const std::optional<content::GlobalRenderFrameHostToken>&
          initiator_frame_token,
      const blink::mojom::WindowFeatures& window_features);

  // Returns the contextual_task UI for a task.
  virtual GURL GetContextualTaskUrlForTask(const base::Uuid& task_id);

  // Sets the entry point override for a given task.
  virtual void SetInitialEntryPointForTask(
      const base::Uuid& task_id,
      omnibox::ChromeAimEntryPoint entry_point);

  // Returns the URL that a task was created for. Once this is retrieved, the
  // entry is removed from the cache.
  virtual std::optional<GURL> GetInitialUrlForTask(const base::Uuid& uuid);

  // Sets the URL that the UI for a task loads initially.
  virtual void SetInitialUrlForTask(const base::Uuid& task_id, const GURL& url);

  // Returns the URL that a task should be created for. This function does
  // not clear the entry from the cache.
  virtual std::optional<GURL> GetCreationUrlForTask(const base::Uuid& task_id);

  // Adds a callback to be run when the URL for a task becomes available.
  // This is only used in cases where the side panel is "warmed up" (i.e. using
  // very specific *GhostLoader methods).
  virtual void AddPendingUrlCallback(
      const base::Uuid& task_id,
      base::OnceCallback<void(const GURL&)> callback);

  // Returns whether the task is waiting for a URL to be generated.
  virtual bool IsTaskWaitingForUrl(const base::Uuid& task_id);

  // Returns the profile-scoped store of Chrome-submitted tab verifications.
  VerifiedSubmittedTabsStore& verified_submitted_tabs_store() {
    return verified_submitted_tabs_store_;
  }

  // Clears all verified submitted tab entries and rotates the HMAC secret.
  void ClearVerifiedSubmittedTabs();

  // Clears verified submitted tab entries within `[delete_begin, delete_end)`,
  // rotating the HMAC secret when the store empties or all time is cleared.
  void ClearVerifiedSubmittedTabsBetween(base::Time delete_begin,
                                         base::Time delete_end);

  // Removes verified submitted tab entries matching `urls` within
  // `[delete_begin, delete_end)`, rotating the HMAC secret when the store
  // empties.
  void RemoveVerifiedSubmittedTabsForUrls(
      base::span<const GURL> urls,
      base::Time delete_begin = base::Time::Min(),
      base::Time delete_end = base::Time::Max());

  // Get a thread URL based on the task ID. If no task is found or the task does
  // not have a thread ID, the default AI URL is returned. The URL has the
  // Google search host override applied, as in GetAiPageUrl().
  virtual void GetThreadUrlFromTaskId(const base::Uuid& task_id,
                                      base::OnceCallback<void(GURL)> callback);

  // Adds a pending window association for a URL.
  void AddPendingWindowAssociation(const GURL& url, const base::Uuid& task_id);

  // Gets and clears the pending window association for a URL.
  std::optional<base::Uuid> GetAndClearPendingWindowAssociation(
      const GURL& url);

  // Returns the URL for the default AI page. This is the URL that should be
  // loaded in the absence of any other context.
  virtual GURL GetDefaultAiPageUrl();

  // Returns the URL for the default AI page for a given task.
  virtual GURL GetDefaultAiPageUrlForTask(const base::Uuid& task_id);

  // Returns whether the provided WebContents is a tracked window for any task.
  virtual bool IsTrackedWindow(content::WebContents* web_contents);

  // Returns the RenderFrameHost that is tied to the `target_rfh` message proxy.
  // This is used to route messages from opened windows back to the <webview>
  // that opened them, even across separate StoragePartitions. If
  //  `target_rfh` isn't a tracked message proxy or `source_origin` isn't an
  //  allowlisted origin to send postMessages to the <webview>, then returns
  //  null.
  content::RenderFrameHost* GetGuestForMessage(
      content::RenderFrameHost* target_rfh,
      const url::Origin& source_origin);

  // Called when the task shown in the side panel changes. If `new_task_id` is
  // unset or invalid, the UI is in zero-state and a new empty task is created.
  virtual void OnTaskChanged(BrowserWindowInterface* browser_window_interface,
                             content::WebContents* web_contents,
                             const std::optional<base::Uuid>& old_task_id,
                             const std::optional<base::Uuid>& new_task_id);

  // Turns on smart tab sharing in the specified browser window's active WebUI.
  virtual void TurnOnSmartTabSharing(BrowserWindowInterface* browser);

  // Opens the contextual tasks side panel and creates a new task with the given
  // URL as its initial thread URL.
  void StartTaskUiInSidePanel(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      const GURL& url,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      StartTaskUiOptions options = {});

  // Resets the open side panel with a new zero-state task in-place. This
  // creates a new task, associates it with the active tab, initializes the
  // session, signals the WebUI to reset its state, and refreshes the active
  // tab context.
  void ResetZeroStateInOpenSidePanel(
      content::WebContents* panel_contents,
      tabs::TabInterface* tab_interface,
      const GURL& url,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      omnibox::ChromeAimEntryPoint entry_point);

  // Cleans up a closed side panel for the active tab's task by disassociating
  // all associated tabs and releasing cached resources.
  virtual void DestroyClosedSidePanel(
      BrowserWindowInterface* browser_window_interface);

  // Opens the contextual tasks side panel showing a ghost loader while waiting
  // for the initial thread URL to be provided for that task. This creates an
  // empty task. If the panel is already open for a task, this is a no-op.
  virtual void InitSidePanelWithGhostLoader(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      omnibox::ChromeAimEntryPoint entry_point =
          omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // Opens the contextual tasks side panel with the protected error page showing
  // by default.
  virtual void StartTaskUiInSidePanelWithErrorPage(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      omnibox::ChromeAimEntryPoint entry_point =
          omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT);

  // Returns whether the provided URL is to an AI page.
  virtual bool IsAiUrl(const GURL& url);

  // Returns whether the provided task ID is for a task that should show the
  // error page on load.
  virtual bool IsPendingErrorPage(const base::Uuid& task_id);

  // Returns whether the provided URL is to a contextual tasks WebUI page.
  static bool IsContextualTasksUrl(const GURL& url);

  // Gets the contextual task Id from a contextual task host URL.
  static base::Uuid GetTaskIdFromUrl(const GURL& url);

  // Returns whether the provided URL is a Google search results page. This
  // method does not check for the validity of any parameters that
  // differentiate different modes or queries.
  virtual bool IsSearchResultsUrl(const GURL& url);

  // Returns whether the provided URL is a share URL.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  bool IsShareUrl(const GURL& url);

  // Returns whether the provided URL is for a valid (e.g. can be loaded in
  // the embedded page in the WebUI) search results page that contains the
  // correct params and isn't a shopping query.
  bool IsValidSearchResultsPage(const GURL& url);

  // Returns whether `url` is allowed to commit in the side panel, excluding
  // text-fragment citations routed to the browser tab strip.
  virtual bool CanUrlCommitInSidePanel(const GURL& url);

  // Returns whether a renderer-initiated navigation targeting `source_contents`
  // in the desktop rearchitected side panel originates from a different
  // `WebContents` (e.g. `window.opener.location = ...` from a child tab) and
  // must be canceled. `source_contents` may be null (in which case this returns
  // false) and is not retained beyond the call. `initiator_origin` and
  // `initiator_frame_token` are optional and may be null.
  bool ShouldBlockCrossWebContentsSidePanelNavigation(
      content::WebContents* source_contents,
      const url::Origin* initiator_origin,
      const content::GlobalRenderFrameHostToken* initiator_frame_token) const;

  // Returns whether a recreated side panel can load the provided URL again,
  // e.g. for a reopened tab: a Google AI URL, or a valid Google Search results
  // page like a Lens search. Excludes pages that the side panel only shows
  // temporarily, like Google CAPTCHA and sign-in pages.
  virtual bool IsRestorableSidePanelUrl(const GURL& url);

  // Returns whether the provided URL is a Google CAPTCHA ("sorry") page.
  virtual bool IsGoogleCaptchaUrl(const GURL& url);

  // Returns a copy of base_url with the URL params from webui_url applied to
  // it. This will exclude chrome webui-specific params, specifically "task".
  static GURL CopyParamsFromWebUIUrl(const GURL& base_url,
                                     const GURL& webui_url);

  // Returns a copy of base_url with the URL params from webui_url applied to
  // it. If the result is empty, returns base_url.
  static GURL GetAiUrlFromWebUIUrl(const GURL& base_url, const GURL& webui_url);

  // Returns whether the provided host is trusted for overrides.
  static bool IsTrustedHost(const std::string& host);

  // Returns `url` with the active host override applied: an explicit forced
  // embedded page host, or else the Google search host override if the default
  // search engine of `profile` uses it. Leaves non-HTTP(S) URLs, protected
  // auth URLs, and Google CAPTCHA ("/sorry/") pages unchanged.
  static GURL GetEffectiveUrl(const GURL& url, Profile& profile);

  // Returns the AI page URL for `profile`, with the Google search host override
  // applied if the default search engine of `profile` uses it, unless an
  // explicit forced embedded page host is set.
  static GURL GetAiPageUrl(Profile& profile);

  // Returns the host parameter from the URL if present and trusted.
  static std::optional<std::string> GetHostFromUrl(const GURL& url);

  // Called when the Lens overlay is shown/hidden. No-op if the active UI is not
  // in the side panel since the Lens button is always hidden in a tab.
  virtual void OnLensOverlayStateChanged(
      BrowserWindowInterface* browser_window_interface,
      bool is_showing,
      std::optional<lens::LensOverlayInvocationSource> invocation_source);

  // Associates a WebContents with a task, assuming the URL of the WebContents'
  // main frame or side panel is a contextual task URL.
  void AssociateWebContentsToTask(content::WebContents* web_contents,
                                  const base::Uuid& task_id);

  // Called when a tab in the sources menu is clicked. Switches to the tab or
  // reopens the tab depending on whether the tab is already open on tab strip.
  virtual void OnTabClickedFromSourcesMenu(int32_t tab_id,
                                           const GURL& url,
                                           BrowserWindowInterface* browser);

  // Called when a file in the sources menu is clicked. Opens the file in a new
  // foreground tab.
  virtual void OnFileClickedFromSourcesMenu(const GURL& url,
                                            BrowserWindowInterface* browser);

  // Called when an image in the sources menu is clicked. Opens the image in a
  // new foreground tab.
  virtual void OnImageClickedFromSourcesMenu(const GURL& url,
                                             BrowserWindowInterface* browser);
  // Return whether there is a user signed into the browser with valid
  // credentials (aka, an OAuth token can be obtained).
  virtual bool IsSignedInToBrowserWithValidCredentials();

  // Returns whether the user was signed in with valid credentials when the
  // ContextualTasksUI for `web_contents` was initialized, falling back to
  // `IsSignedInToBrowserWithValidCredentials()` if no ContextualTasksUI is
  // attached.
  virtual bool IsSignedInForWebContentsOnInit(
      content::WebContents* web_contents);

  // Shows the OAuth error dialog for the given `web_contents`.
  virtual void ShowOauthErrorDialogForWebContents(
      base::WeakPtr<content::WebContents> web_contents);

  // Return whether the cookie jar contains the primary account.
  virtual bool CookieJarContainsPrimaryAccount();

  // Return whether the primary account is signed into the browser with valid
  // credentials and is signed in on the web. See
  // `contextual_tasks::IsSignedInToBrowserAndWeb()`.
  virtual bool IsSignedInToBrowserAndWeb();

  // Returns the eligibility manager.
  virtual ContextualTasksEligibilityManager* GetEligibilityManager() const;

  // Fetches an access token for the primary account.
  using GetAccessTokenCallback = base::OnceCallback<void(const std::string&)>;
  virtual void GetAccessToken(GetAccessTokenCallback callback,
                              base::WeakPtr<content::WebContents> web_contents);

  // Gets the entry point override for a given task.
  omnibox::ChromeAimEntryPoint GetInitialEntryPointForTask(
      const base::Uuid& task_id);

  // Show the feedback form.
  virtual void OpenFeedbackUi(BrowserWindowInterface* browser,
                              const GURL& page_url);

  // Shows the dogfood feedback form in `browser`. No-op if dogfood feedback is
  // disabled.
  virtual void OpenDogfoodFeedbackUi(BrowserWindowInterface* browser,
                                     const GURL& page_url);

  // Shows a snackbar to undo the closure of the contextual tasks sheet.
  virtual void ShowUndoSnackbar(
      BrowserWindowInterface* browser_window_interface);

  // Invokes the platform's native voice recognition system.
  virtual void StartPlatformVoiceRecognition(
      BrowserWindowInterface* browser,
      content::WebContents* requesting_contents);

  // Called when the platform voice recognition completes with a result.
  virtual void OnVoiceTranscribed(const std::string& query);

  // Returns whether the provided URL is for the primary account in Chrome.
  virtual bool IsUrlForPrimaryAccount(const GURL& url);

  const std::vector<std::unique_ptr<ContextualTasksWindowTracker>>&
  window_trackers_for_testing() const;

  base::WeakPtr<ContextualTasksUiService> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Returns true if there is an active session on `web_contents` or a pending
  // session for `task_id` that is allowed while ineligible.
  bool IsSessionAllowedWhileIneligible(content::WebContents* web_contents,
                                       const base::Uuid& task_id) const;

  void AddPendingSessionHandleForTesting(
      const base::Uuid& task_id,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle);

  // TODO(crbug.com/533072235): Deprecated test helper for OpenUrl(). Will be
  // removed when OpenUrl() and legacy HandleNavigationImpl are cleaned up.
  void OpenUrlForTesting(const content::OpenURLParams& url_params,
                         const blink::mojom::WindowFeatures& window_features,
                         base::WeakPtr<BrowserWindowInterface> browser) {
    OpenUrl(url_params, window_features, std::move(browser));
  }

  bool ShouldShowOauthErrorDialogForTesting(
      content::WebContents* web_contents) {
    return ShouldShowOauthErrorDialog(web_contents);
  }

  // Applies required side panel URL modifications (e.g. forced host override,
  // gsc=2, hl, cs, theme, country overrides) to the given URL for side panel
  // load.
  static GURL AddRequiredSidePanelUrlChanges(
      const GURL& url,
      content::WebContents* source_contents);

  // Returns the active forced embedded page URL query parameters for `profile`.
  // Regular profiles use their profile-scoped runtime override if set, falling
  // back to the `contextual-tasks-forced-embedded-page-params` feature param.
  // Null, off-the-record, and Guest profiles only return the feature param
  // default.
  static base::flat_map<std::string, std::string>
  GetForcedEmbeddedPageParamsForProfile(const Profile* profile);

  // Sets or clears the profile-scoped runtime override for forced embedded page
  // URL query parameters. Passing `std::nullopt` clears the runtime override
  // and falls back to the feature param; passing an empty map explicitly
  // suppresses all forced parameters for `profile`. Entries failing
  // `IsValidForcedEmbeddedPageParam()` are ignored. Ignored for null,
  // off-the-record, and Guest profiles.
  static void SetForcedEmbeddedPageParamsOverrideForProfile(
      Profile* profile,
      std::optional<base::flat_map<std::string, std::string>> params);

  // Returns whether dashed red debug borders are enabled for Chrome-rendered
  // Contextual Tasks UI surfaces in `profile`. Defaults to false and always
  // returns false for null, off-the-record, and Guest profiles.
  static bool IsDebugUiBordersEnabledForProfile(const Profile* profile);

  // Sets whether dashed red debug borders are enabled for Chrome-rendered
  // Contextual Tasks UI surfaces in `profile` for the current browser session.
  // Ignored for null, off-the-record, and Guest profiles.
  static void SetDebugUiBordersEnabledForProfile(Profile* profile,
                                                 bool enabled);

 protected:
  friend class ContextualTasksNavigationThrottle;
  friend class ContextualTasksUiServiceTest;

  virtual void StartTaskUiInSidePanelImpl(
      BrowserWindowInterface* browser_window_interface,
      tabs::TabInterface* tab_interface,
      const GURL& url,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle,
      StartTaskUiOptions options);

  // Navigates to a share URL.
  // TODO(crbug.com/533072235): Deprecated. Still used by the legacy
  // HandleNavigationImpl as well as HandleCitationClick() and
  // HandleSidePanelExternalNavigation() from
  // HandleNavigationImplPostRearchitecture(); migrate those callers off before
  // removing.
  virtual void OpenUrl(const content::OpenURLParams& url_params,
                       const blink::mojom::WindowFeatures& window_features,
                       base::WeakPtr<BrowserWindowInterface> browser);
  // The actual implementation of `HandleNavigation` that extracts more of the
  // components needed to decide if the navigation should be handled by this
  // service.
  // TODO(crbug.com/533072235): Deprecated. This code was a legacy artifact of
  // the requirement to intercept navigations to AIM and send them to Contextual
  // Tasks. This method quickly grew into an unreadable monolith and is being
  // deprecated as part of the Contextual Tasks rearchitecture. Do not add any
  // new logic or callers to this code without first consulting the Lens on
  // Chrome team (lens-chrome-eng@google.com).
  virtual bool HandleNavigationImpl(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      bool is_from_embedded_page,
      bool from_can_create_window,
      bool is_same_site_or_from_ui,
      const std::optional<url::Origin>& initiator_origin,
      const std::optional<content::GlobalRenderFrameHostToken>&
          initiator_frame_token,
      const blink::mojom::WindowFeatures& window_features);

  // Post-rearchitecture navigation handler called when
  // kContextualTasksRearchitecture is enabled.
  virtual bool HandleNavigationImplPostRearchitecture(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      bool is_from_embedded_page,
      bool from_can_create_window,
      bool is_same_site_or_from_ui,
      const std::optional<url::Origin>& initiator_origin,
      const std::optional<content::GlobalRenderFrameHostToken>&
          initiator_frame_token,
      const blink::mojom::WindowFeatures& window_features);

  // Returns whether a renderer-initiated side-panel navigation must be blocked
  // (cross-WebContents opener hijacking or hidden-panel tab/citation/sign-in
  // attempts). `source_contents` must be non-null; `initiator_origin` and
  // `initiator_frame_token` are optional and may be `nullptr`. None of the
  // pointer parameters are retained beyond the call.
  bool ShouldBlockSidePanelNavigation(
      const content::OpenURLParams& url_params,
      content::WebContents* source_contents,
      bool from_can_create_window,
      const url::Origin* initiator_origin,
      const content::GlobalRenderFrameHostToken* initiator_frame_token);

  // Gates and routes a side-panel `CanCreateWindow` (`window.open()`) request.
  // Returns true if the request was blocked or handled via fallback routing, or
  // false to allow native `CreateNewWindow` to proceed. `source_contents` must
  // be non-null; `tab` may be `nullptr`. Neither pointer is retained beyond the
  // call.
  bool HandleWindowOpenRequest(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      const blink::mojom::WindowFeatures& window_features);

  // Routes a side-panel navigation through the side-panel handlers (URL
  // parameter updates, Lens, citations, and external links). Returns true if a
  // handler handled the navigation. When `allow_without_gesture` is true,
  // external-link routing allows renderer-initiated navigations without a user
  // gesture while citation handling remains gesture-gated. `source_contents`
  // must be non-null; `tab` may be `nullptr`. Neither pointer is retained
  // beyond the call.
  bool RouteSidePanelNavigation(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      const blink::mojom::WindowFeatures& window_features,
      bool allow_without_gesture = false);

  // Determines if a navigation in the side panel requires URL modifications
  // (e.g. forced host override, gsc=2, hl, cs) to be applied.
  // Only applies when source_contents is explicitly the side panel WebContents.
  virtual bool ShouldAddRequiredSidePanelUrlChanges(
      const content::OpenURLParams& url_params,
      content::WebContents* source_contents);

  // Handles side panel navigation by applying required side panel URL
  // modifications (forced host override, gsc=2, hl, cs, theme, country
  // overrides) and reloading the URL in the side panel WebContents. Returns
  // true if the navigation was handled.
  virtual bool AddRequiredSidePanelUrlChanges(
      content::OpenURLParams url_params,
      content::WebContents* source_contents);

  // Returns whether the given WebContents is currently hosted within the side
  // panel.
  virtual bool IsWebContentsInSidePanel(
      content::WebContents* web_contents) const;

  // Returns whether the URL is allowed to navigate and commit within the side
  // panel (e.g. Google AI URL, valid Google Search results page, Google
  // Captcha, or sign-in domain).
  virtual bool IsAllowedSidePanelUrl(const GURL& url);

  // Returns whether the given navigation should be treated as a user-initiated
  // citation link click from within the side panel.
  virtual bool ShouldHandleCitationClick(
      const content::OpenURLParams& url_params,
      content::WebContents* source_contents);

  // Handles a citation link click originating in the side panel.
  // Routes video and PDF citations to the active tab, activates and scrolls
  // existing tabs matching the citation URL using text fragments, or clobbers
  // the active tab / opens a new adjacent tab. Citation handling always
  // requires a browser-initiated navigation or a user gesture; when neither is
  // present, `allow_without_gesture` is forwarded to
  // `HandleSidePanelExternalNavigation()`.
  virtual bool HandleCitationClick(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      const blink::mojom::WindowFeatures& window_features,
      bool allow_without_gesture);

  // Returns whether the given navigation should be treated as a Chromnient or
  // Lens search results navigation within the side panel.
  virtual bool ShouldHandleLensNavigation(
      const GURL& url,
      content::WebContents* source_contents);

  // Handles a Chromnient or Lens search results navigation originating in the
  // side panel. Preserves valid search results query refinements within the
  // side panel while dispatching external search results and unsupported search
  // modes (e.g. shopping) to the main browser tab strip. Forwards
  // `allow_without_gesture` when delegating to `HandleCitationClick()` for
  // external-link fallback handling.
  virtual bool HandleLensNavigation(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      const blink::mojom::WindowFeatures& window_features,
      bool allow_without_gesture);

  // Returns whether the given navigation should be treated as an external link
  // clicked from within the side panel, routing to the browser tab strip.
  virtual bool ShouldHandleSidePanelExternalNavigation(
      const GURL& url,
      content::WebContents* source_contents);

  // Handles an external link navigation originating in the side panel by
  // routing HTTP(S) links to the main browser tab strip via OpenUrl (converting
  // CURRENT_TAB to NEW_FOREGROUND_TAB). When `allow_without_gesture` is true,
  // permits routing a renderer-initiated navigation without a user gesture
  // (e.g. when popup policy allows unactivated popups); active-tab clobbering
  // in `OpenUrl()` remains gesture-gated.
  virtual bool HandleSidePanelExternalNavigation(
      content::OpenURLParams url_params,
      content::WebContents* source_contents,
      tabs::TabInterface* tab,
      const blink::mojom::WindowFeatures& window_features,
      bool allow_without_gesture);

  // Helper to build the common search parameters map for Contextual Tasks,
  // matching what was previously provided to app.ts via GetCommonSearchParams.
  static std::map<std::string, std::string>
  GetCommonSearchParamsMapForContextualTasks(
      content::WebContents* source_contents);

  // Used primarily for debugging - loads a URL in the specified WebContents.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  virtual void LoadUrlInWebContents(
      const GURL& url,
      base::WeakPtr<content::WebContents> web_contents);

  // Redirects a navigation to a contextual tasks WebUI URL to an AIM URL.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  void ScheduleRedirectWebUIUrlToAim(
      content::OpenURLParams url_params,
      base::WeakPtr<content::WebContents> source_contents,
      tabs::TabInterface* target_tab);

  // Creates a LensMediaLinkHandler for the given WebContents.
  // Virtual to allow overriding in tests to mock the handler.
#if !BUILDFLAG(IS_ANDROID)
  virtual std::unique_ptr<lens::LensMediaLinkHandler> CreateMediaLinkHandler(
      content::WebContents* web_contents);
#endif

  // Handles PDF citation links by scrolling to page if applicable.
  // Returns true if handled.
  // Virtual to allow overriding in tests.
  virtual bool MaybeHandlePdfCitation(const GURL& url,
                                      tabs::TabInterface* tab,
                                      const base::Uuid& task_id);

  // Checks whether a top-level navigation targeting a Contextual Tasks WebUI
  // URL occurs in an environment that is ineligible for the feature (e.g., user
  // is ineligible or Google is not the default search provider).
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  virtual bool ShouldRedirectIneligibleRequest(
      const GURL& url,
      content::WebContents* source_contents) const;

 private:
  enum class OAuthFetchTrigger {
    // The fetch triggered by the navigation interception of a Google AI page.
    kAimNavigationInterception,
    // A resource request within the Contextual Tasks <webview>.
    kFetchRequest,
  };

  // Starts an access token fetch for the primary account. Trigger is used
  // to slice the access token metrics.
  void StartAccessTokenFetch(
      std::optional<OAuthFetchTrigger> trigger = std::nullopt);

  // Records various metrics related to OAuth.
  void RecordOAuthMetrics(GoogleServiceAuthError error,
                          signin::AccessTokenInfo access_token_info);

  // Creates a WebContents for the given origin to be used as an
  // opener for message routing. This WebContents is not loading any content.
  // Origin will be used as the initiator_origin and initiator_base_url for the
  // created WebContents. This is the value shown to window.opener.origin`
  // when assigned to an opener. This should be the same origin as the
  // initiator of creating the WebContents that this will be the proxy for.
  std::unique_ptr<content::WebContents> CreateMessageProxyWebContents(
      const url::Origin& origin);

  // Called when the OAuth token is received. If the token is valid, it is
  // passed to all pending access token callbacks. Otherwise, the fetch is
  // retried if the error is transient, or an empty token is passed to the
  // callbacks if the error is persistent.
  void OnOAuthTokenReceived(GoogleServiceAuthError error,
                            signin::AccessTokenInfo access_token_info);

  // Returns whether an OAuth error dialog should be shown for the given
  // `web_contents`.
  bool ShouldShowOauthErrorDialog(content::WebContents* web_contents);

  // Runs all pending access token callbacks with the provided token.
  void RunPendingAccessTokenCallbacks(const std::string& token);

  // Called when the contextual tasks eligibility changes.
  void OnEligibilityChanged(bool eligible);

  // Focus an existing tab based on the provided URL if it exists. The URLs are
  // compared without text selection directives as they don't change the page
  // content and only tell the browser what text to highlight on the page. A
  // pointer to the selected tab is returned if found.
  tabs::TabInterface* MaybeFocusExistingOpenTab(const GURL& url,
                                                TabListInterface* tab_list,
                                                const base::Uuid& task_id);

  // Handles video citation links by seeking existing video if applicable.
  // Returns true if handled.
  bool MaybeHandleVideoCitation(const GURL& url,
                                tabs::TabInterface* tab,
                                const base::Uuid& task_id);

  // Handles text fragment citation links by searching and highlighting matching
  // text on the tab if applicable. Returns true if handled.
  bool MaybeHandleTextFragmentCitation(const GURL& url,
                                       tabs::TabInterface* tab,
                                       const base::Uuid& task_id,
                                       BrowserWindowInterface* browser);

  // A callback for checking whether text fragments from a URL are on a page.
  void OnTextFinderLookupComplete(
      base::WeakPtr<tabs::TabInterface> tab,
      const GURL& url,
      base::Uuid task_id,
      base::WeakPtr<BrowserWindowInterface> browser,
      const std::vector<std::pair<std::string, bool>>& lookup_results);

  // Helper method to associate the WebContents with the task and set the
  // session handle.
  void InitializeTaskInSidePanel(
      content::WebContents* web_contents,
      const base::Uuid& task_id,
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle);

  // Associates all submitted and persisted tabs in the session handle with the
  // given task.
  void AssociateSessionTabsToTask(
      const contextual_search::ContextualSearchSessionHandle* session_handle,
      const base::Uuid& task_id);


  // Sets the initial thread URL for a given task and runs any pending
  // callbacks.
  virtual void OnInitialThreadUrlAvailable(const base::Uuid& task_id,
                                           const GURL& url);

  struct OpenUrlNavigationState;

  // Completes post-navigation task association, opener tab wiring, and
  // window-tracker matching once `delegate_->Navigate()` finishes.
  void OnOpenUrlNavigationCompleted(
      std::unique_ptr<OpenUrlNavigationState> state,
      content::WebContents* new_contents_ptr);

  // Checks if the provided URL matches any of the allowed hosts.
  bool IsAllowedHost(const GURL& url);

  // Returns the host override for a given task if it differs from the default.
  std::string GetHostForTask(const base::Uuid& task_id);

  // Removes a window tracker from the list of trackers.
  // TODO(crbug.com/533072235): Deprecated. This method is being deprecated and
  // should not be used. It is only used by the legacy HandleNavigationImpl
  // which will be cleaned up (see comment there).
  void RemoveWindowTracker(base::WeakPtr<ContextualTasksWindowTracker> tracker);

 private:
  base::ObserverList<Observer> observers_;

  const raw_ptr<Profile> profile_;

  // The delegate to perform platform specific tasks.
  std::unique_ptr<ContextualTasksUiServiceDelegate> delegate_;

  const raw_ptr<contextual_tasks::ContextualTasksService>
      contextual_tasks_service_;

  const raw_ptr<signin::IdentityManager> identity_manager_;

  const raw_ptr<AimEligibilityService> aim_eligibility_service_;

  // The access token fetcher for the current request.
  std::unique_ptr<signin::AccessTokenFetcher> access_token_fetcher_;

  // Pending access token callbacks.
  std::vector<
      std::pair<GetAccessTokenCallback, base::WeakPtr<content::WebContents>>>
      pending_access_token_callbacks_;

  // Backoff entry used to control the retry logic for the OAuth token request.
  net::BackoffEntry request_access_token_backoff_;

  // A timer used to refresh the OAuth token before it expires.
  base::OneShotTimer token_refresh_timer_;

  // The trigger that started the current active OAuth token fetch.
  std::optional<OAuthFetchTrigger> current_oauth_fetch_trigger_;

  // The time when the current active OAuth token fetch was started.
  base::TimeTicks fetch_start_time_;

  // The cookie synchronizer for the isolated partition.
  std::unique_ptr<ContextualTasksCookieSynchronizer> cookie_synchronizer_;

  // Helper to manage Contextual Tasks eligibility.
  std::unique_ptr<ContextualTasksEligibilityManager> eligibility_manager_;
  base::CallbackListSubscription eligibility_subscription_;
  bool is_eligible_ = false;

  struct TaskState {
    TaskState();
    TaskState(const TaskState&) = delete;
    TaskState& operator=(const TaskState&) = delete;
    ~TaskState();

    // The URL that was used to create the task, if it exists. Cleared once
    // the UI is loaded with the correct thread.
    std::optional<GURL> creation_url;

    // The initial Magi State Token (mstk) used to create the task.
    std::string initial_mstk;

    // The entry point that was used to open the task.
    omnibox::ChromeAimEntryPoint entry_point_override =
        omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT;

    // Source trigger if this task should show the error page on load.
    std::optional<contextual_search::ContextualSearchSource>
        pending_error_page_source;

    // Whether the task is waiting for a URL to be generated, and an optional
    // callback to run when the URL becomes available.
    bool waiting_for_url = false;
    base::OnceCallback<void(const GURL&)> pending_url_callback;

    // Pending session handle stored before calling Show() to prevent a race
    // condition where the NavigationThrottle runs before
    // InitializeTaskInSidePanel() has a chance to associate the handle with
    // the WebContents.
    std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
        pending_session_handle;

    // Whether the task was explicitly initiated to open in the side panel.
    // Used to verify that pending navigations for ineligible users are destined
    // for the side panel.
    bool is_side_panel_task = false;
  };

  // Per-task UI state keyed by task ID.
  // TODO(crbug.com/480176325): Clean the contents of the map when tasks
  // are cleaned up.
  std::map<base::Uuid, TaskState> task_states_;

  // Manager for window trackers. Class responsible for creating and destroying
  // trackers and matching them to URLs and WebContents.
  std::unique_ptr<ContextualTasksWindowTrackerManager> tracker_manager_;

  // Profile-scoped store of tabs submitted by Chrome, keyed by context ID.
  // Scoped to the `Profile` so tabs with the same URL in different profiles
  // (with separate cookie jars) are never matched or recontextualized across
  // profiles, and entries follow per-profile browsing data deletion.
  VerifiedSubmittedTabsStore verified_submitted_tabs_store_;

  // The WebContents that initiated the platform voice recognition. Used to
  // safely inject the transcribed query back into the correct WebUI panel.
  base::WeakPtr<content::WebContents>
      web_contents_for_outstanding_voice_request_;

  // Tracks in-flight `OpenUrl()` navigation states owned by the delegate's
  // completion callback so `Shutdown()` can clear raw pointers (including
  // `initiating_profile` and `opener`) and release `message_proxy_web_contents`
  // without destroying `NavigateParams` early.
  std::vector<base::WeakPtr<OpenUrlNavigationState>> pending_open_url_states_;

  base::WeakPtrFactory<ContextualTasksUiService> weak_ptr_factory_{this};
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_H_
