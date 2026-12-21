# Preloading and Prewarming WebUIs

[TOC]

Opening a WebUI on demand pays for renderer setup, `content::WebContents`
creation, navigation, JS parsing, and initial Mojo fetches before first paint.
For latency-sensitive Top Chrome surfaces (bubbles, side panels, toolbars, and
omnibox popups), preloading or caching avoids cold-start lag and blank flashes.

## Choosing a Strategy

Use the lightest pattern that meets your surface's latency needs. Note that
cached reuse after first open is commonly **combined** with centralized Top
Chrome preloading (as in Organizer Panel and Tab Search):

| Pattern | When to use | Primary APIs / Examples | Trade-offs |
| :--- | :--- | :--- | :--- |
| Cached reuse only (`IsPreloadable() = false`) | First open can pay cold start; fast re-opens matter | `WebUIBubbleManager` (e.g., `AgentsFlyoutUI`) | Zero startup cost; cold first open |
| Centralized Top Chrome preload (+ optional caching) | Most bubbles, side panels, and panels | `WebUIContentsPreloadManager`, `DefaultTopChromeWebUIConfig` (e.g., `OrganizerPanelUI`, `TabSearchUI`) | 1 global slot; no embedder at preload |
| Deferred prewarming & pooling | High-frequency UIs needing per-window readiness | `OmniboxPopupPresenterBase`, `OmniboxPopupWebUIPoolClient` | Custom scheduling & transfer code |
| Dedicated spare prerendering | Critical browser-startup surfaces | `WebUIContentsPrerenderer`, `initial_webui::PrewarmHelper` | Highest complexity and memory use |

*   **Cached reuse after first open:** Hosts keep the `WebContents` alive
    (hidden) when closed so re-opens skip navigation—useful both alone when
    `IsPreloadable()` is `false` (such as `AgentsFlyoutUI` in
    `WebUIBubbleManager`) and after a `WebUIContentsPreloadManager` hit/miss.
    `WebUIBubbleManager` retains its `WebContents` for 30 seconds
    (`kWebViewRetentionTime` in `webui_bubble_manager.cc`;
    `force_load_on_create` reloads on reopen rather than disabling caching),
    and `OrganizerPanelController` retains `web_contents_` for the browser
    window lifetime. By contrast, `SidePanelWebUIView` (`WasHidden()` /
    `WasShown()` via `SidePanelEntry::CacheView()`) only caches views while
    the side panel remains open (switching entries) or when a tab-scoped
    entry is backgrounded by switching tabs; closing the side panel runs
    `SidePanelCoordinator::OnViewVisibilityChanged()`, which calls
    `ClearCachedEntryViews()` and destroys the active view (so non-preloadable
    window-scoped entries like `BookmarksSidePanelUI` do a cold load after
    close).
*   **Centralized Top Chrome preloading:** `WebUIContentsPreloadManager`
    (`chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h`) is a
    process-wide singleton holding **at most one** preloaded `WebContents`
    globally across all profiles. On `TYPE_NORMAL` `BrowserView` warmup (and
    after `Request()`), it picks the highest-engagement `IsPreloadable()` UI
    above `MINIMAL` via `SiteEngagementService` (or `FixedCandidateSelector`
    when `smart-preload` is off), skipping shutdown, non-regular profiles, and
    moderate/critical memory pressure. Both `OrganizerPanelController` and
    `WebUIContentsWrapper` hosts (such as `TabSearchUI` and
    `HistoryClustersSidePanelUI`) request preloaded contents from this manager
    on first creation.
*   **Deferred prewarming & cross-window pooling:** To avoid competing for the
    single global slot, features like Omnibox popups schedule creation
    themselves (`kAfterWindowPresentation` / `kOnOmniboxFocus` in
    `omnibox_popup_presenter_base.h`) or transfer an idle `WebUIContentsWrapper`
    across same-profile windows via `OmniboxPopupWebUIPoolClient`, calling
    `SetRequestTime()` on show for metrics.
*   **Dedicated spare prerendering:** Used on the browser startup/new-window
    path by the WebUI toolbar to prewarm a renderer or spare `WebContents` with
    staleness checks (`IsSpareCurrent()`), memory-limit eviction, and
    cross-window profile binding (`InitialWebUIProfileService`). See
    `chrome/browser/ui/webui/webui_toolbar/README.md`.

## Setting Up Top Chrome Preloading

The steps below cover standard Top Chrome WebUIs. If your host cannot use
`WebUIContentsWrapper`, see [Custom Hosts](#custom-hosts).

### 1. Subclass `TopChromeWebUIController` and `DefaultTopChromeWebUIConfig`

In your UI header/source (see
`chrome/browser/ui/webui/organizer_panel/organizer_panel_ui.h` and
`top_chrome_webui_config.h`; use `UntrustedTopChromeWebUIController` for
`chrome-untrusted://`):

```cpp
class OrganizerPanelUIConfig
    : public DefaultTopChromeWebUIConfig<OrganizerPanelUI> {
 public:
  OrganizerPanelUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool IsPreloadable() override;
  std::optional<int> GetCommandIdForTesting() override;
  std::optional<GURL> GetPreloadEngagementAliasURL() const override;
};

class OrganizerPanelUI : public TopChromeWebUIController, ... {
 public:
  explicit OrganizerPanelUI(content::WebUI* web_ui);
  ...
  static constexpr std::string_view GetWebUIName() { return "OrganizerPanel"; }
};
```

Key hooks on `TopChromeWebUIConfig`:

*   **`IsPreloadable()` and `GetCommandIdForTesting()`:** Both are required to
    enable preloading. `WebUIContentsPreloadManagerBrowserSmokeTest` runs every
    preloadable UI's command ID to verify it opens without crashing. For
    mutually exclusive UIs, gate both configs inversely (e.g.,
    `OrganizerPanelUIConfig` and `TabSearchUIConfig`).
*   **`GetWebUIName()`:** Returns the name *without* a leading dot. For any UI
    hosted in `WebUIContentsWrapperT`, you must also register a dot-prefixed
    `<variant name=".YourUI"/>` entry in **both**
    `tools/metrics/histograms/metadata/page/histograms.xml` (`WebUIName`) and
    `tools/metrics/histograms/metadata/ui/histograms.xml`
    (`TopChromeWebUIName`). `WebUIContentsWrapperT` `static_assert`s on
    `views_metrics::IsValidWebUIName()`, which is generated from
    `page/histograms.xml`. (`OrganizerPanel` does not use
    `WebUIContentsWrapperT` and is not registered in `WebUIName`.)
*   **`GetPreloadEngagementAliasURL()` & `ProcessModel`:** Optionally alias a
    legacy WebUI URL when replacing it (Organizer Panel aliases
    `chrome::kChromeUITabSearchURL`). Trusted `chrome://` configs share the
    `kTopChromeProcess` domain (`chrome::kChromeUITopChromeDomain`) unless set
    to `kDedicatedProcess`; `chrome-untrusted://` stays site-locked.

### 2. Signal Readiness via `ShowUI()`

Wait in TypeScript until initial async data and rendering settle (for example,
`OrganizerPanelAppElement.firstUpdated()` waits on `waitForSectionsLoaded()` in
`chrome/browser/resources/organizer_panel/app.ts` using `try/finally`), then
call Mojo `showUI()` -> `webui_controller_->embedder()->ShowUI()`.

During preload, `WebUIContentsPreloadManager` installs
`WebUIControllerEmbedderStub`, which marks `ready_to_show = true` and hides the
`WebContents` via `WasHidden()` when `kPreloadTopChromeWebUIHideWhenReady` is
enabled.

### 3. Adopt in a Standard Host (or Custom Host)

#### Standard Hosts (`WebUIContentsWrapperT`)

`WebUIBubbleManager::Create<YourUI>()` and `CustomWebUIHelpBubble` construct
`WebUIContentsWrapperT<YourUI>` for you; `SidePanelWebUIViewT<YourUI>` takes a
`WebUIContentsWrapperT<YourUI>` that you construct. The wrapper automatically
requests from `WebUIContentsPreloadManager`, installs the `embedder`, records
`is_ready_to_show()`, sets up `SiteEngagementService::Helper`, and auto-resizes
if `ShouldAutoResizeHost()` is true. `WebUIBubbleManager::ShowBubble()`
separately records `contents_warmup_level()` via
`WebUIContentsWarmupLevelRecorder` (neither `WebUIContentsWrapper`,
`SidePanelWebUIView`, nor `CustomWebUIHelpBubble` does this).

#### Custom Hosts

Most features should use `WebUIContentsWrapper`. If custom container or
lifecycle requirements prevent it (as in `OrganizerPanelController`,
`chrome/browser/ui/tabs/organizer/organizer_panel_controller.cc`), calling
`WebUIContentsPreloadManager::GetInstance()->Request()` directly means you must:

1.  Observe `web_contents_` and re-attach `set_embedder()` both after
    `Request()` and in `PrimaryPageChanged()` (after verifying
    `!IsErrorDocument()` and `TopChromeWebUIConfig::From(...)`).
2.  Bind context with `webui::SetBrowserWindowInterface()` (or
    `SetTabInterface()`).
3.  Attach `site_engagement::SiteEngagementService::Helper` (and set a
    `WebContentsModalDialogManager` delegate if needed).
4.  Track open latency with `WebUIContentsWarmupLevelRecorder` if needed (return
    `WebUIContentsWarmupLevel::kReshowingWebContents` on cached re-opens, as in
    `OrganizerPanelController`, or call `SetUsedCachedContents(true)`, as
    `WebUIBubbleManager::ShowBubble()` does).
5.  Call `WasHidden()` before attaching if `result.is_ready_to_show` is true
    but visibility is not `HIDDEN`, if your UI reloads on `hidden -> visible`.

### 4. Handle Late-Bound Context and Refresh on Show

*   **Window/tab context is `nullptr` at preload:** Never assume
    `webui::GetBrowserWindowInterface()` or `GetTabInterface()` is non-null in
    constructors or cache raw pointers to them. Subscribe via
    `webui::RegisterBrowserWindowInterfaceChanged()` (as in
    `OrganizerPanelPageHandler`) or expose a controller setter (as in
    `HistoryClustersSidePanelUI::SetBrowserWindowInterface()`), and check for
    `nullptr` (and `TYPE_NORMAL` / active host state) in every handler method.
*   **Refresh stale data:** Preloaded and cached `WebContents` render before the
    user opens them. Reload on `document` `visibilitychange` (`hidden ->
    visible`) and clear transient search/focus state on hide (`app.ts`), or
    push a refresh from C++ before show (`TabSearchBubbleHost`).
*   **Shared `TopChromeWebUIProfile` compatibility:** Under the currently
    disabled-by-default `features::kTopChromeWebUISharedRenderer` (see
    `top_chrome_webui_profile.cc` and `top_chrome_webui_user_profile.h`),
    allowlisted `chrome://` UIs share one process-wide `Profile`. Register
    shared `URLDataSource`s with `Profile::FromWebUI()`, use
    `webui::GetUserProfile()` for user-specific services, and deliver
    per-window `loadTimeData` via
    `TopChromeWebUIController::AddProfileLoadTimeData()` (requiring
    `enable_chrome_send` and `profile_load_time_data.js`; `OrganizerPanelUI`
    does this, though its PageHandlers still read
    `Profile::FromBrowserContext()`).

## Common Edge Cases and Ways Preloading Breaks

*   **Unwanted preload side effects & backend contention:** Preloaded
    `WebContents` start `VISIBLE` (`initially_hidden = false`) before `ShowUI()`
    hides them, and may never be opened.
    *   Never trigger one-shot promos on initial load or `WebContents`
        visibility (`ForeignTabsPageHandler` gates
        `ShouldStartShowingCrossDeviceSigninPromo()` on host visibility so
        preload and window minimize don't burn impressions).
    *   Ignore background updates while hidden or preloading
        (`TabSearchPageHandler` skips `OnTabEvents()` /
        `TabRestoreServiceChanged()` when `!IsWebContentsVisible() ||
        (preload_state && preload_state->pending_request)`).
    *   Do not preload heavy startup fan-outs
        (`BookmarksSidePanelUIConfig::IsPreloadable()` returns `false` due to
        image service contention; `crbug.com/373838921`).
*   **Double-fetches, stale async `ShowUI()`, and no-hide bugs:** On cold open,
    guard `visibilitychange` reloads (e.g., `hasBeenHidden_`) so initial load
    and visibility events don't double-fetch. Gate async reloads and `showUI()`
    with a monotonic generation / `WeakPtr` and current open state so closing
    mid-reload cannot mutate or log metrics on a closed UI.
*   **Direct tab opens:** Opening a preloadable URL directly in a tab of a
    `TYPE_NORMAL` browser sets `GetTabInterface()` while the bubble/panel host
    (e.g., `OrganizerPanelController`) is inactive or not showing; handler
    methods should not assume the surface is hosted inside its panel/bubble.
*   **Policy errors and `RenderDocument` reloads:** Enterprise policies can
    commit an error document and destroy the WebUI controller, and
    `RenderDocument` swaps controllers on reload. Always check
    `!IsErrorDocument()` (and `TopChromeWebUIConfig::From(...)` in custom hosts)
    and re-attach `set_embedder()` in `PrimaryPageChanged()` /
    `ReloadWebContents()`.
*   **Theme colors before widget attachment:** Because preloaded contents start
    without a `views::Widget`, `WebUIContentsPreloadManager` binds a temporary
    profile widget `ColorProviderSource`. Frontend pages should run
    `ColorChangeUpdater.forDocument().start()` so theme updates propagate when
    shown.
*   **Latency and close metrics traps:**
    *   `NavigationStart` happens at preload time.
        `NonTabPageLoadMetricsObserver` subtracts preload wait time via
        `GetRequestTime()` for `WebUI.TopChrome.RequestToFCP{WebUIName}` /
        `LCP`; custom prewarmed hosts (such as Omnibox popups, tracked via
        `TopChromeWebUIMetricsObserver`) must call `SetRequestTime()` on show.
    *   FCP/LCP and `WebContentsObserver::DidFirstVisuallyNonEmptyPaint()` fire
        once per navigation (`CompletedFirstVisuallyNonEmptyPaint()` stays
        `true`), not on cached re-shows (`kReshowingWebContents`); use
        `InsertVisualStateCallback()` if measuring every open.
    *   Do not log UI-close metrics on `WebContents::WasHidden()`, which fires
        on preload hide and window minimize. Note that `WebUI.ShownUrl` excludes
        preloaded UIs that are never requested, unlike `WebUI.CreatedForUrl`.
*   **Test flakiness & singleton state:** `kPreloadOnWarmup` creates an extra
    startup `WebContents`, which can affect tests counting `WebContents` or
    observing global navigations. `ChromeViewsTestBase` automatically disables
    preload navigations; other `testing::Test` suites calling `Request()`
    without full `//content` setup must call `DisableNavigationForTesting()` /
    `ReenableNavigationForTesting()`. Tests using
    `WebUIContentsPreloadManagerTestAPI` must clean up preloaded contents and
    avoid leaving a null `PreloadCandidateSelector` in `TearDown()`.

## Key Flags and Metrics

*   **Feature flags (`chrome/browser/ui/ui_features.h`):**
    `features::kPreloadTopChromeWebUI` (params: `preload-mode`,
    `smart-preload`, `delay-preload`, and `exclude-origins` for Finch
    kill-switch per origin), `features::kPreloadTopChromeWebUIHideWhenReady`,
    and `features::kPreloadTopChromeWebUILessNavigations`.
*   **Core histograms (`tools/metrics/histograms/metadata/ui/histograms.xml`):**
    `WebUI.TopChrome.Preload.Result`, `WebUI.TopChrome.Preload.Reason`,
    `WebUI.TopChrome.RequestToFCP{WebUIName}`,
    `WebUI.TopChrome.RequestToLCP{WebUIName}`, and `WebUI.ShownUrl`.
