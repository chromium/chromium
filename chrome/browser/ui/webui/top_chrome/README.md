# Top Chrome WebUI

This directory holds the infrastructure for implementing, integrating, and
preloading **Top Chrome WebUIs** — browser UI surfaces rendered with WebUI
(such as bubbles, side panels, toolbars, and overlays) rather than regular web
tabs.

The framework keeps four orthogonal concepts separate so they can evolve
independently:

* **Top Chrome UI membership**: Declared by subclassing `TopChromeWebUIConfig`.
* **Renderer process sharing**: Controlled explicitly via
  `TopChromeWebUIConfig::ProcessModel`.
* **Embedder / window behavior**: Configured per `WebContents` by the host (for
  example via `WebContentsUserData`).
* **URL naming**: New Top Chrome WebUIs should use plain descriptive hostnames.
  Some existing hosts still end in `.top-chrome`, which is legacy naming that no
  longer controls process sharing or runtime behavior.

## Directory Overview

* **Configs and Controllers**:
  [`top_chrome_webui_config.{h,cc}`](top_chrome_webui_config.h),
  [`top_chrome_web_ui_controller.{h,cc}`](top_chrome_web_ui_controller.h), and
  [`untrusted_top_chrome_web_ui_controller.{h,cc}`](untrusted_top_chrome_web_ui_controller.h)
  define `TopChromeWebUIConfig` (process model, preloadability, engagement alias
  URL) and the controller base classes (`Embedder` interface, shared data-source
  helpers).
* **Embedding Wrapper**:
  [`webui_contents_wrapper.{h,cc}`](webui_contents_wrapper.h) owns a Top Chrome
  `WebContents` (created or adopted via `WebUIContentsPreloadManager`), hooks up
  auto-resize, draggable regions, and modal dialog delegates, and manages
  reloads.
* **Preloading and Prerendering**:
  [`webui_contents_preload_manager.{h,cc}`](webui_contents_preload_manager.h),
  [`webui_contents_preload_state.{h,cc}`](webui_contents_preload_state.h), and
  [`webui_contents_prerenderer.{h,cc}`](webui_contents_prerenderer.h) manage
  preloaded and spare prerendered `WebContents` (`WebUIContentsPreloadManager`
  holds at most one preloaded `WebContents` globally across profiles;
  `WebUIContentsPrerenderer` manages a single spare per consumer).
* **Candidate Selection**:
  [`preload_candidate_selector.{h,cc}`](preload_candidate_selector.h),
  [`profile_preload_candidate_selector.{h,cc}`](profile_preload_candidate_selector.h),
  [`preload_context.{h,cc}`](preload_context.h), and
  [`per_profile_webui_tracker.{h,cc}`](per_profile_webui_tracker.h) choose
  which eligible WebUI to preload next based on usage signals and engagement.
* **Profile Helpers and Metrics**:
  [`top_chrome_webui_profile.{h,cc}`](top_chrome_webui_profile.h) and
  [`top_chrome_webui_user_profile.{h,cc}`](top_chrome_webui_user_profile.h)
  provide shared-profile helpers;
  [`webui_contents_warmup_level.{h,cc}`](webui_contents_warmup_level.h) and
  [`webui_contents_warmup_level_recorder.{h,cc}`](webui_contents_warmup_level_recorder.h)
  compute warmup levels for latency histograms; and
  [`top_chrome_webui_metrics_mapping.{h,cc}`](top_chrome_webui_metrics_mapping.h)
  registers subprocess histogram name-mapping rules (`WebiumMetricsMapping`).
* **Test Support**:
  [`webui_contents_preload_manager_test_api.{h,cc}`](webui_contents_preload_manager_test_api.h)
  and
  [`top_chrome_web_ui_controller_test_support.{h,cc}`](top_chrome_web_ui_controller_test_support.h)
  expose preload state and test doubles for unit and browser tests.

## How to Add a Top Chrome WebUI

For general WebUI setup (resources, Mojo, build rules), see
[Creating WebUI Interfaces](/docs/webui/webui_in_chrome.md). To integrate a
WebUI into Top Chrome:

1. **Choose a plain URL host**: Use a descriptive hostname (e.g.,
   `chrome://my-feature/`). Do **not** add a `.top-chrome` suffix for new
   features (that suffix is legacy).
2. **Subclass `TopChromeWebUIController`** (or
   `UntrustedTopChromeWebUIController` for `chrome-untrusted://`), and expose
   `static constexpr std::string_view GetWebUIName()` when using
   `DefaultTopChromeWebUIConfig<T>` or `WebUIContentsWrapperT<T>`.
3. **Subclass `DefaultTopChromeWebUIConfig<T>`** (or `TopChromeWebUIConfig`),
   selecting a `ProcessModel`, and register it in
   [`chrome_web_ui_configs.cc`](/chrome/browser/ui/webui/chrome_web_ui_configs.cc)
   (or
   [`chrome_untrusted_web_ui_configs.cc`](/chrome/browser/ui/webui/chrome_untrusted_web_ui_configs.cc)).
   Note that `TopChromeWebUIConfig` overrides
   `SupportsInProcessResourceLoadingV2()` to return `true` by default, so
   WebUIs that dynamically update their `WebUIDataSource` after commit must
   override it to return `false`.
4. **Host the `WebContents`**:
   * Bubbles / side panels / desktop surfaces: use `WebUIContentsWrapperT<T>`
     (`WebUIContentsWrapperT` `static_assert`s that `GetWebUIName()` is
     registered in `histograms.xml`; see
     [Setting Up Top Chrome Preloading](/docs/webui/preloading_web_uis.md#setting-up-top-chrome-preloading)
     for the complete setup).
   * Modal or modeless dialogs: use
     [`ChromeWebUIDialog`](/chrome/browser/ui/views/web_dialogs/README.md) with
     a `WebUIContentsWrapper`.

### Example

```cpp
// Shared Top Chrome renderer process (default for chrome://):
class MyBubbleUIConfig : public DefaultTopChromeWebUIConfig<MyBubbleUI> {
 public:
  MyBubbleUIConfig()
      : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                    chrome::kChromeUIMyBubbleHost) {}
};

// Dedicated renderer process (isolated from the shared Top Chrome process):
class MyIsolatedUIConfig : public DefaultTopChromeWebUIConfig<MyIsolatedUI> {
 public:
  MyIsolatedUIConfig()
      : DefaultTopChromeWebUIConfig(
            content::kChromeUIScheme,
            chrome::kChromeUIMyIsolatedHost,
            TopChromeWebUIConfig::ProcessModel::kDedicatedProcess) {}
};
```

## Process Model (`TopChromeWebUIConfig::ProcessModel`)

* **`chrome://` + `kTopChromeProcess`** *(default)*: Shares the Top Chrome
  renderer process (process lock host `chrome::kChromeUITopChromeDomain`). Use
  for lightweight, trusted `chrome://` surfaces (e.g., tab search, toolbar, side
  panels, bubbles) where low memory and fast open latency matter. Because these
  UIs share a renderer process (per profile by default, or across profiles for
  allowlisted UIs when `features::kTopChromeWebUISharedRenderer` is enabled), a
  crash, OOM, or jank affects co-hosted Top Chrome UIs; never process untrusted
  web content in this process. Some Initial WebUI optimizations (e.g., skipping
  spellcheck setup) also apply in this process. Use `AddProfileLoadTimeData()`
  for profile-specific `loadTimeData` (it handles both shared and unshared data
  sources; when shared, pass `enable_chrome_send = true` to
  `TopChromeWebUIController` and import
  `//resources/js/profile_load_time_data.js` — see
  [`top_chrome_web_ui_controller.h`](top_chrome_web_ui_controller.h)).
* **`chrome://` + `kDedicatedProcess`**: Locked to its own site URL. Use for
  trusted `chrome://` WebUIs that derive from `TopChromeWebUIConfig` (e.g., to
  be hosted via `WebUIContentsWrapper`) but should not share the Top Chrome
  renderer process — for example, `chrome://feedback/` (which needs spellcheck),
  `chrome://newtab-footer/`, or `chrome://default-browser-modal/`.
* **`chrome-untrusted://`** (`UntrustedTopChromeWebUIController`): Always locked
  to its own site URL, regardless of `ProcessModel`. Use for any Top Chrome UI
  handling untrusted or external content (e.g., Read Anything, Compose, Data
  Sharing). These run without privileged WebUI bindings; expose minimal Mojo
  interfaces via `WebUIBrowserInterfaceBrokerRegistry`. Embedded web `<iframe>`s
  remain subject to regular web navigation throttles (e.g.,
  `IncognitoNavigationThrottle`).

## Querying Top Chrome WebUIs

| API | `kTopChromeProcess` | `kDedicatedProcess` | `chrome-untrusted://` | Checks `IsWebUIEnabled()` / `ShouldHandleURL()` |
| :--- | :--- | :--- | :--- | :--- |
| `TopChromeWebUIConfig::From(context, url) != nullptr` | true | true | true | Yes |
| `UsesTopChromeWebUIProcess(url)` | true | false | false | No |

* Use `TopChromeWebUIConfig::From()` for UI and feature policy (e.g.,
  `IncognitoNavigationThrottle`, `ProcessRankPolicyAndroid`).
* Use `UsesTopChromeWebUIProcess()` in
  [`webui_url_utils.h`](/chrome/browser/ui/webui/webui_url_utils.h) only for
  renderer process / `SiteInstance` logic (e.g., `--top-chrome-webui` switch,
  spare renderer bypass, V8 bundled code cache).

## Best Practices

* **Do not check `.top-chrome` in URLs**: Host suffixes are legacy naming, not
  a behavioral contract, and are being phased out (https://crbug.com/434151253).
* **Do not pass `chrome::kChromeUITopChromeDomain` as `process_lock_host`
  outside `TopChromeWebUIConfig`**: Non-TopChrome WebUIs should not share the
  Top Chrome renderer process.
* **Preloadable WebUIs**: See
  [Preloading and Prewarming WebUIs](/docs/webui/preloading_web_uis.md) and
  [`TopChromeWebUIConfig::IsPreloadable()`](top_chrome_webui_config.h) for
  preloading requirements and lifecycle caveats.

## Related Documentation

* [Preloading and Prewarming WebUIs](/docs/webui/preloading_web_uis.md) —
  preloading/prewarming trade-offs, profile handling, and common edge cases.
* [Creating WebUI Interfaces](/docs/webui/webui_in_chrome.md) — general WebUI
  setup, resources, `WebUIConfigMap`, and metrics.
* [`chrome-untrusted://` FAQ](/docs/webui/chrome_untrusted.md) — security
  boundary and Mojo guidelines for untrusted WebUIs.
* [Chrome WebUI Dialogs](/chrome/browser/ui/views/web_dialogs/README.md) —
  hosting `WebUIContentsWrapper` in modal or modeless dialogs.
* [Life of a WebUI ReloadButton](/chrome/browser/ui/webui/webui_toolbar/README.md)
  — deep dive into Initial WebUI, prewarming, and in-process resource loading
  V2.
