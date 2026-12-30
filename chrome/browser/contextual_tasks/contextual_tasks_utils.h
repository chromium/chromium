// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UTILS_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UTILS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/lens/lens_bitmap_processing.h"
#include "components/omnibox/common/input_state.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/gurl.h"

class Profile;
class BrowserWindowInterface;

namespace base {
class TimeDelta;
class Uuid;
}  // namespace base

namespace content {
class NavigationHandle;
struct OpenURLParams;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace contextual_search {
enum class ContextualSearchSource;
class ContextualSearchMetricsRecorder;
class ContextualSearchSessionHandle;
struct TabInfo;
}  // namespace contextual_search

namespace lens {
class ClientToAimMessage;
class ClientToSearchMessage;
}  // namespace lens

namespace contextual_tasks {
namespace mojom {
class Page;
}  // namespace mojom

class ContextualTasksUIBase;
class ContextualTasksUIInterface;
class ContextualTasksService;
class ContextualTasksWebContentsUserData;
class AimMessagePoster;
struct ContextualTaskContext;
struct SiteExclusionDetail;

// Converts the chrome-tab entries of `context` into submitted
// `contextual_search::TabInfo` records suitable for
// `ContextualSearchSessionHandle::SetRestoredTabs()`. Returns an empty vector
// if `context` is null. Non-webpage / non-tab entries and entries with empty
// titles or invalid URLs are skipped.
std::vector<contextual_search::TabInfo> ToRestoredTabInfos(
    const ContextualTaskContext* context);

// Utility method to create config params for the
// ContextualSearchContextController.
std::unique_ptr<
    contextual_search::ContextualSearchContextController::ConfigParams>
CreateQueryControllerConfigParams();

// Finds the UI interface associated with the given WebContents. Returns nullptr
// if the `web_contents` does not have an associated UI.
ContextualTasksUIInterface* GetWebUiInterface(
    content::WebContents* web_contents);

// Shows the error page on the given page and records the error page shown
// metric for the given source.
void ShowAndRecordErrorPage(mojo::Remote<contextual_tasks::mojom::Page>& page,
                            contextual_search::ContextualSearchSource source);

// Records the error page shown metric for the given source.
void RecordErrorPageShown(contextual_search::ContextualSearchSource source);

// Records the HTTP response code of the inner frame contents.
void RecordInnerFrameContentsHttpResponseCode(int http_status_code,
                                              bool is_zero_state);

// Records navigation HTTP response code and net error code metrics for
// Contextual Tasks side panel navigations.
void RecordContextualTasksNavigationMetrics(
    content::NavigationHandle* navigation_handle,
    bool is_zero_state);

// Returns true if tab sharing and tab input capabilities are supported
// for the given profile (checking context sharing policy, AIM, and Fusebox
// eligibility).
bool IsTabSharingEligible(Profile* profile);

// Returns true if contextual tasks updated entry points are enabled for the
// given profile. Checks the feature flag, whether the contextual tasks side
// panel is available, and whether tab context can be shared.
bool AreContextualTasksUpdatedEntryPointsEnabled(Profile* profile);

// Returns true if the Lens Overlay "Ask about this page" button to open the
// contextual tasks side panel is enabled for `profile`. Checks the feature
// flag, whether the side panel is available, and whether tab context can be
// shared.
bool IsLensOverlaySideDoorEnabled(Profile* profile);

// Returns true if the "Ask Google..." context menu item should be shown.
bool ShouldShowAskGoogleContextMenu(Profile* profile);

// Returns true if "Ask Google..." entry points should be routed to the omnibox.
bool ShouldRouteAskGoogleToOmnibox(Profile* profile);

// Returns true if the contextual tasks context menu items should be grouped
// into a submenu.
bool ShouldUseContextualTasksContextMenuSubmenu(Profile* profile);

// Returns true if tab sharing is eligible and context sharing is enabled for
// the given profile.
bool CanShareTabContext(Profile* profile);

// Resolves `tab_id` via `tabs::TabHandle` and returns the tab only if
// `expected_profile` is non-null and matches `tab->GetProfile()` exactly (so
// regular and OTR profiles never match each other). `tabs::TabHandle` values
// are process-global; use this instead of `Get()` for renderer-supplied IDs.
tabs::TabInterface* GetTabForProfile(int32_t tab_id,
                                     const Profile* expected_profile);

// Resolves a persisted `SessionID` value to a `TabHandle` ID for a restored
// tab in `expected_profile`. If `SessionMappedTabHandleFactory` maps
// `session_id` to a live handle, returns that handle only when it belongs to
// `expected_profile` (otherwise `tabs::TabHandle::NullValue`). If unmapped,
// preserves a valid `session_id` only when it does not collide with any live
// `tabs::TabHandle`.
int32_t ResolveRestoredTabIdForProfile(int32_t session_id,
                                       const Profile* expected_profile);

// Creates the image encoding options used for uploading images and tab
// viewports.
lens::ImageEncodingOptions CreateImageEncodingOptions();

// Records metrics when a tab is added as context.
void RecordTabAddedMetric(
    tabs::TabInterface* tab,
    contextual_search::ContextualSearchMetricsRecorder* metrics_recorder,
    bool is_tab_suggestion_chip,
    BrowserWindowInterface* browser_window_interface = nullptr);

#if !BUILDFLAG(IS_ANDROID)
// Captures page context for the tab identified by `tab_handle` and uploads it
// to `session_handle` if the tab matches `expected_profile` (exact pointer
// identity; fails closed if `expected_profile` is null). Creates a context
// token on `session_handle`, initiates async page context extraction via
// TabContextualizationController, underlines the tab strip if enabled, and on
// completion checks that the token is still an uploaded context token before
// starting the upload.
// If `user_data` is provided, marks the created token's upload as started
// before invoking `GetPageContext()` and notifies `user_data` with a terminal
// validation failure if `GetPageContext()` completes without page content.
// If `on_context_uploaded` is provided, it is invoked after the upload starts.
// Returns the created context token on success, or an error.
// Not used for delayed (auto-suggested chip) tabs: those are recorded via
// ContextualSearchSessionHandle::AddPendingDelayedTab() and captured and
// uploaded at submit by QueryContextualizer.
base::expected<base::UnguessableToken,
               contextual_search::ContextUploadErrorType>
CaptureAndUploadTabContext(
    tabs::TabHandle tab_handle,
    const Profile* expected_profile,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    base::RepeatingClosure on_context_uploaded = base::DoNothing(),
    BrowserWindowInterface* browser_window_interface = nullptr,
    ContextualTasksWebContentsUserData* user_data = nullptr);

// Removes the local tab underline for `tab_handle` if context management is
// enabled, `expected_profile` is non-null, and any resolved live tab matches
// `expected_profile` (closed tab handles still clear stale underlines on
// `browser_window_interface`). When `source_web_contents` belongs to the
// Contextual Tasks side panel, only that panel's local underline for
// `tab_handle` is removed.
void RemoveTabUnderline(
    tabs::TabHandle tab_handle,
    const Profile* expected_profile,
    BrowserWindowInterface* browser_window_interface = nullptr,
    content::WebContents* source_web_contents = nullptr);
#endif

// Returns true if the given URL is valid to show as a suggested tab. AI Mode
// URLs are never valid.
// `profile` and `site_exclusion_detail` must be non-null.
bool IsValidUrlForSuggestedTab(const GURL& url,
                               Profile* profile,
                               SiteExclusionDetail& site_exclusion_detail);

// Prepares the information needed to create an AIM query request.
// This utility handles:
// - Standard proto metadata (query, tools, models).
// - Deletion of spent injected inputs from the WebUI.
// - Integration of the Lens Overlay interaction token.
std::unique_ptr<contextual_search::ContextualSearchContextController::
                    CreateClientToAimRequestInfo>
PrepareClientToAimRequestInfo(
    const std::string& query,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    AimMessagePoster* message_poster,
    omnibox::ToolKey active_tool,
    omnibox::ModelKey active_model,
    std::optional<int64_t> active_tab_context_id,
    std::optional<base::UnguessableToken> overlay_token,
    bool is_voice_search,
    const std::map<std::string, std::string>& additional_cgi_params = {});

// Finalizes the AIM query request (consuming tokens) and delivers it to the
// page.
void FinalizeAndSendAimQuery(
    std::unique_ptr<contextual_search::ContextualSearchContextController::
                        CreateClientToAimRequestInfo> request_info,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    AimMessagePoster* message_poster);

// Sends a message to the WebUI that an injected input has been removed.
void SendInjectedInputRemovedUpdate(AimMessagePoster* message_poster,
                                    const std::string& id);

// Returns true if running on Android mobile (phone form factor).
bool IsAndroidMobileFormFactor();

// Returns true if running on an Android desktop form factor device.
bool IsAndroidDesktopFormFactor();

// Returns whether the provided URL is to a contextual tasks WebUI page.
bool IsContextualTasksUrl(const GURL& url);

// Returns the AI Mode thread id of `url` (its `mtid` param), or `std::nullopt`
// if `url` has none.
std::optional<std::string> GetAiModeThreadId(const GURL& url);

// Adds the AI Mode thread `thread_id` to `task_id`, along with the thread's
// latest turn (`mstk`) from `url` and its title (preferring `synced_title`,
// preserving an existing thread title in `service`, and falling back to `q`
// from `url`).
void UpdateAiModeThreadForTask(
    ContextualTasksService& service,
    const base::Uuid& task_id,
    const std::string& thread_id,
    const GURL& url,
    std::optional<std::string> synced_title = std::nullopt);

// Returns true if `url` is an internal page (chrome://, chrome-untrusted:// or
// chrome-extension://) whose contents must not be shared as tab context.
bool IsInternalPageUrl(const GURL& url);

// Returns true if the given URL is valid for sharing as tab context with AI
// Mode (matches the composebox '+' menu tab picker eligibility).
bool IsUrlValidForContextSharing(const GURL& url);

// Returns true if `tab` at `url` can be listed in a recent tabs picker. Tabs in
// `always_include_tab_ids` stay listed even when they are internal, AI Mode, or
// page-context-ineligible pages so users can deselect them. If
// `exclude_page_context_ineligible_tabs` is true, other tabs are listed only
// when their last known page context eligibility is `kEligible`.
bool IsRecentTabSelectable(
    tabs::TabInterface& tab,
    const GURL& url,
    const base::flat_set<SessionID>& always_include_tab_ids,
    bool exclude_page_context_ineligible_tabs);

// Returns the effective pin state for the contextual tasks button.
bool GetEffectivePinState(Profile* profile);

#if !BUILDFLAG(IS_ANDROID)
// Updates the visibility of the contextual tasks pinned toolbar ActionItem.
void UpdatePinButtonVisibilityState(BrowserWindowInterface* browser_window);

// Returns the localized string resource ID corresponding to
// `default_resource_id` for the active Contextual Tasks pinning string variant.
int GetContextualTasksPinningStringId(int default_resource_id);

// Returns the localized string resource ID for the ephemeral button context
// menu close/dismiss option.
int GetContextualTasksEphemeralButtonContextMenuCloseTextId();
#endif

// Returns whether dark mode should be used for `web_contents` showing `url`,
// checking in order of priority:
// 1. The 'cs' parameter of `url`, if present.
// 2. ShouldUseDarkModeForWebContents(`web_contents`).
// `web_contents` must not be null.
bool ShouldUseDarkMode(content::WebContents* web_contents, const GURL& url);

// Returns whether dark mode should be used for `web_contents` without
// inspecting a URL's 'cs' parameter:
// - On Android, Incognito-branded profiles return true; otherwise the color
//   mode of `web_contents` when attached to a window, or its host
//   BrowserWindowInterface's WindowAndroid when unattached (matching the source
//   bound at creation), falling back to ShouldUseDarkModeForProfile() when no
//   window is available.
// - On desktop, delegates to ShouldUseDarkModeForProfile() for the profile of
//   `web_contents`.
// `web_contents` must not be null.
bool ShouldUseDarkModeForWebContents(content::WebContents* web_contents);

// Returns whether dark mode should be used for the given profile. Returns true
// if the profile is Incognito-branded (including Incognito CCTs on Android) or
// if ThemeService (including ThemeServiceAndroid on Android) uses dark colors.
bool ShouldUseDarkModeForProfile(Profile* profile);

// Returns the ClientToAimMessage containing the HandshakePing
// with supported capabilities.
lens::ClientToAimMessage GetHandshakeMessageProto();

// Returns the `ClientToSearchMessage` containing the `HandshakePing`
// with supported capabilities for `profile` (may be `nullptr`, in which case
// tab-sharing capabilities are omitted).
lens::ClientToSearchMessage GetSearchHandshakeMessageProto(Profile* profile);

// Returns the serialized ClientToAimMessage containing the HandshakePing
// with supported capabilities.
std::vector<uint8_t> GetSerializedHandshakeMessage();

// LINT.IfChange(ContextualTasksExtensionHandshakeStatus)
// Terminal outcome of one Contextual Tasks extension Service Worker port
// handshake with the Search Web page.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ExtensionHandshakeStatus {
  kSuccess = 0,
  kHostOriginRejected = 1,
  kFrameDetached = 2,
  kMojoRequestFailed = 3,
  kInvalidDocumentId = 4,
  kMaxValue = kInvalidDocumentId,
};
// LINT.ThenChange(
//   //chrome/browser/resources/contextual_tasks/extension/background.ts:ContextualTasksExtensionHandshakeStatus,
//   //tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksExtensionHandshakeStatus
// )

// LINT.IfChange(ContextualTasksExtensionPostMessageError)
// Reason a message between the Contextual Tasks extension and Search Web was
// dropped.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ExtensionPostMessageError {
  kUntrustedOrigin = 0,
  kUnexpectedDataType = 1,
  kMessageTooLarge = 2,
  kInvalidDocumentId = 3,
  kProtoParseFailed = 4,
  kMojoPipeClosed = 5,
  kMaxValue = kMojoPipeClosed,
};
// LINT.ThenChange(
//   //chrome/browser/resources/contextual_tasks/extension/background.ts:ContextualTasksExtensionPostMessageError,
//   //tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksExtensionPostMessageError
// )

void RecordExtensionHandshakeStatus(ExtensionHandshakeStatus status);
void RecordExtensionHandshakeLatency(base::TimeDelta latency);
void RecordExtensionPostMessageError(ExtensionPostMessageError error);
void RecordExtensionQueuedSearchMessagesDropped(size_t count);

// The requested open disposition when a user clicks a link in the contextual
// tasks side panel. Recorded in
// `ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ContextualTasksLinkOpenDisposition)
enum class ContextualTasksLinkOpenDisposition {
  kCurrentTab = 0,
  kNewForegroundTab = 1,
  kNewBackgroundTab = 2,
  kNewWindow = 3,
  kOffTheRecord = 4,
  kOther = 5,
  kMaxValue = kOther,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksLinkOpenDisposition)

// Records side panel link click metrics, including the requested window open
// disposition.
void RecordSidePanelLinkClickedMetrics(
    ui::mojom::WindowOpenDisposition disposition);

// Returns true if `browser` is in ChromeOS locked fullscreen mode. `browser`
// may be null, in which case this returns false. Always returns false on
// non-ChromeOS platforms.
bool IsInLockedChromeOsFullscreen(const BrowserWindowInterface* browser);

// Returns the URL to associate with a feedback report: prefers the active tab's
// committed URL in `browser` when non-empty, falling back to
// `fallback_web_contents`'s committed URL.
GURL GetFeedbackPageUrl(BrowserWindowInterface* browser,
                        content::WebContents* fallback_web_contents);

// Returns true if `source_rfh` has transient user activation, or if its
// `WebContents` has a recent browser-verified user interaction (such as when
// Blink already consumed transient activation in `FrameLoader::StartNavigation`
// before sending `BeginNavigation`) that has not yet been consumed by
// `ConsumeUserActivation()`. `source_rfh` may be null, in which case this
// returns false.
bool HasUnconsumedUserActivation(content::RenderFrameHost* source_rfh);

// Consumes transient user activation on `source_rfh`, or falls back to
// consuming an unconsumed recent browser-verified user interaction on its
// `WebContents`. Records the latest interaction timestamp on the outermost
// `WebContents` in either case so a single user click cannot be replayed across
// checks or navigation paths. `source_rfh` may be null, in which case this
// returns false.
bool ConsumeUserActivation(content::RenderFrameHost* source_rfh);

// Handles `WebContentsDelegate::OpenURLFromTab()` requests originating from a
// contextual tasks side panel host (`hosted_web_contents`). Enforces scheme
// restrictions, user-activation consumption (via `ConsumeUserActivation()` to
// prevent replay), disposition sanitization, untrusted initiator scrubbing,
// rearchitecture navigation routing, and task/opener association on the active
// browser tab.
//
// None of the pointer parameters are retained beyond the call:
// - `source` and `hosted_web_contents` may be null; returns nullptr if `source`
//   is null or does not match `hosted_web_contents`.
// - `browser_window` may be null; in-place `kCurrentTab` navigations to a
//   `chrome://contextual-tasks` URL still proceed, and all other requests
//   return nullptr.
content::WebContents* OpenURLFromSidePanel(
    BrowserWindowInterface* browser_window,
    content::WebContents* hosted_web_contents,
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback);

// Synchronizes `toolbar_ui` with `wc`'s visible or last-committed URL (or
// resets it when `wc` is null or showing an error document).
void UpdateToolbarStateFromWebContents(BrowserWindowInterface* browser_window,
                                       content::WebContents* wc,
                                       ContextualTasksUIBase* toolbar_ui,
                                       bool use_last_committed_url = false);

// Updates `toolbar_ui`'s thread title when the synced title changes for `wc`.
void UpdateToolbarThreadTitleFromWebContents(
    BrowserWindowInterface* browser_window,
    content::WebContents* wc,
    ContextualTasksUIBase* toolbar_ui);

// Returns whether the task associated with `wc` is currently waiting for its
// initial thread URL to be generated.
bool IsTaskWaitingForUrl(BrowserWindowInterface* browser_window,
                         content::WebContents* wc);

// Shared `WebContentsObserver::DidFinishNavigation()` handler for side panel
// hosts. Returns true when a non-error primary main-frame navigation committed
// and updated `toolbar_ui`.
bool HandleSidePanelDidFinishNavigation(
    content::NavigationHandle* navigation_handle,
    BrowserWindowInterface* browser_window,
    content::WebContents* wc,
    ContextualTasksUIBase* toolbar_ui,
    bool& ignore_next_stop_loading_for_about_blank,
    base::FunctionRef<void()> hide_ghost_loader);

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UTILS_H_
