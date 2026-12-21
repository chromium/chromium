# Security Model for the WebUI Toolbar

The WebUI toolbar (`chrome://webui-toolbar.top-chrome/`) implements Chrome's
desktop browser toolbar controls—including navigation buttons, the location bar,
page actions, extensions, and toolbar menus—using WebUI running in a Top Chrome
(Chrome's UI above the web content) renderer process backed by browser-process
Mojo services, isolated from web content though potentially shared with other
Top Chrome WebUIs.

<!-- last-reviewed: 2026-12 -->

## Scope

This policy covers most files owned (directly or transitively) by
`//chrome/browser/ui/initial_webui/OWNERS`:

- `//chrome/browser/ui/initial_webui/`
- `//chrome/browser/ui/webui/webui_toolbar/`
- `//chrome/browser/resources/webui_toolbar/`
- `//chrome/browser/resources/webui_toolbar_shared/`
- `//chrome/browser/ui/views/location_bar/*webui*`
- `//chrome/browser/ui/views/page_action/*webui*`
- `//chrome/browser/ui/views/toolbar/*webui*`
- `//components/browser_apis/browser_controls/`
- `//components/browser_apis/ui_controllers/toolbar/` (Note: this directory
  includes `extensions_bar.mojom`, whose primary browser-side consumer is
  `WebUIBrowserUI`, which is out of scope for this document; accordingly, this
  policy does not fully cover that API.)

It does not apply to test directories, test utilities, or test files, including
`//chrome/test/data/webui/webui_toolbar/`,
`//chrome/browser/ui/webui/webui_toolbar/testing/`,
`//chrome/browser/ui/views/toolbar/test_support/`, and `*_unittest.cc`,
`*_browsertest.cc`, and `*_interactive_uitest.cc` files.

## Security Boundaries & Threat Model

### Process Type & Sandbox

The WebUI toolbar spans two processes on desktop platforms (Windows, macOS,
Linux, and ChromeOS):

- **Browser process (unsandboxed):** Hosts `WebUIToolbarUI`,
  `WebUIToolbarWebView`, `BrowserControlsService`, `ToolbarUIService`,
  `InitialWebUIManager`, and the Views/location-bar/page-action integration
  code. Executes native browser commands, manages browser state, and serves
  resources and state updates to the renderer.
- **Top Chrome WebUI Renderer process (sandboxed):** Renders the
  `chrome://webui-toolbar.top-chrome/` TypeScript/HTML/CSS frontend in a Top
  Chrome renderer process isolated from standard web content renderers (which
  may be shared with other Top Chrome WebUIs). Communicates with the Browser
  process over the toolbar's own Mojo interfaces
  (`browser_controls_api.mojom.BrowserControlsService` and
  `toolbar_ui_api.mojom.ToolbarUIService`). In addition, it uses shared
  Chromium IPC mechanisms implemented outside the scope of this document,
  including `help_bubble.mojom.HelpBubbleHandlerFactory` and
  `tracked_element.mojom.TrackedElementHandler` (paired with renderer-side
  `TrackedElementManager`). It also enables legacy WebUI bindings
  (`BindingsPolicyValue::kWebUi` and `BindingsPolicyValue::kWebUiHistograms`),
  which are used only to push histogram metrics from the renderer to the
  browser, to inject synchronous `initialState` via `SetWebUIProperty()`
  (distinct from `ToolbarUIService::GetInitialState()`'s `InitialState`), and
  to deliver bound profile state updates from the browser to the renderer.

### Untrusted Inputs

Although the WebUI toolbar runs in a privileged `chrome://` origin isolated
from web content renderers, it displays and reacts to several untrusted
(web-provided or web-controlled) inputs. Similar to the Views toolbar,
web-provided assets are parsed and sanitized before being passed to the Top
Chrome WebUI renderer. Untrusted inputs include:

- **Icons for extensions:** Extension-provided icon assets rendered in the
  toolbar's extensions container.
- **Icons for installed apps:** App-provided icon assets for installed web apps
  rendered in the toolbar.
- **URLs shown in the location bar:** Arbitrary URLs controlled by navigated
  web sites, displayed in the omnibox/location bar.
- **Timing of web-triggered UI changes:** The timing of UI state changes driven
  by web content, such as when the media playing button appears or when site
  permissions are requested.
- **Strings from extensions:** Extension-provided strings (e.g., names and
  tooltips) displayed in the extensions container.
- **Origins shown in permission chips:** Site origins displayed in location-bar
  permission request and indicator chips.
- **Clipboard / pasted data:** Text or URLs pasted into the omnibox, which may
  have been written to the clipboard by untrusted web pages via clipboard APIs.
- **Dragged data and URLs:** Text, URLs, or files dragged from a web page and
  dropped onto the toolbar (e.g., onto the home button or omnibox).

In addition, browser-process Mojo handlers (`BrowserControlsService` and
`ToolbarUIService`) treat incoming Mojo IPC messages from the WebUI renderer as
crossing a process boundary.

### Trust Relationships & Compromised Renderer

- **Web content renderers:** Fully untrusted. Web content cannot bind
  `BrowserControlsService` or `ToolbarUIService`, and runs in separate renderer
  processes from `chrome://webui-toolbar.top-chrome/`.
- **WebUI toolbar renderer:** Runs in a sandboxed renderer process, with each
  toolbar instance bound to its hosting `BrowserWindowInterface` and `Profile`.
  Browser-process Mojo handlers must not suffer memory corruption or violate
  browser-process invariants on malformed IPC messages, and must authorize
  actions through browser-side controllers (e.g.,
  `BrowserCommandController::IsCommandEnabled()`). On parseable Mojo messages
  with unexpected or stale data, handlers prefer returning an error (or
  ignoring the request) rather than `CHECK`ing or terminating the WebUI
  renderer. However, a compromised `chrome://webui-toolbar.top-chrome/`
  renderer already represents the browser toolbar UI for that window and can
  invoke the toolbar actions exposed over its bound Mojo interfaces. Because
  toolbar layout is computed in the WebUI renderer, the Browser process also
  trusts renderer-reported anchor bounds—via `TrackedElementHandler` for native
  bubbles and dialogs (such as help bubbles, page info, and permission bubbles)
  and via `ToolbarUIService::ShowContextMenu()` / `ShowOverflowMenu()` for
  toolbar menus—converting them from viewport-relative coordinates to screen
  coordinates; a compromised WebUI toolbar renderer can therefore control the
  anchor locations of those bubbles and menus.
- **Cross-profile isolation:** Preventing cross-profile data leaks (including
  to/from Incognito or Guest profiles) is in scope. Because a Top Chrome WebUI
  renderer (e.g., under `kTopChromeWebUISharedRenderer`), `WebUIDataSource`, or
  prewarmed toolbar may be shared across windows of different profiles,
  profile-specific data and actions must remain strictly scoped to the hosting
  window's bound `Profile` and must not leak between profiles.
- **Rule of Two:** The WebUI toolbar code never decodes untrusted,
  attacker-encoded images in the browser process. Extension and app icons are
  decoded and sanitized in sandboxed processes; in the browser process, the
  toolbar only *encodes* PNGs from already-decoded in-memory bitmaps, which are
  then decoded in the sandboxed WebUI renderer. Browser-side Mojo handlers
  consume typed Mojo structs rather than performing complex binary parsing.

## Security-Critical Actions

The WebUI toolbar performs several security-critical UI and browser actions
where spoofing, occlusion, or clickjacking can directly undermine user trust or
grant sensitive capabilities:

- **Displays the page info icon:** Indicates basic trust and connection
  security state for the current web site.
- **Displays the current site's URL:** Shows the URL of the active site in the
  location bar, which often dictates the user's trust in the site.
- **Grants site permissions:** Surfaces permission prompts and indicators that
  allow the user to grant sensitive site permissions (e.g., location, camera,
  microphone, etc.).
- **Grants extension access:** Hosts the extension request-access button as
  well as individual extension buttons, where clicking on an extension button
  grants that extension access to the current page.

## Out of Scope (Non-Bugs)

### User-Initiated Toolbar Layout Changes

User-initiated changes to the toolbar (for example, pinning or unpinning
toolbar buttons) are expected to shift the positions of toolbar buttons. This
layout movement is working as intended—we are not concerned about users
clickjacking themselves through their own deliberate toolbar customization
actions.

### Transient Layout & Input Races

Minor races between renderer layout/input and browser state updates—such as a
context menu briefly opening at a slightly stale anchor position or an
occasional button press being ignored during a tab switch or navigation—are
functional bugs rather than security vulnerabilities, provided they do not
spoof security-critical UI or cause unintended permission/access grants.

## Design Justifications & Accepted Risks

### Monolithic Toolbar State Updates

Where possible and efficient, the browser pushes a monolithic `ToolbarState`
object (`ToolbarUIObserver::OnToolbarStateChanged()`) rather than
differentially encoded state updates. Although differential updates could
reduce per-update payload size, a missed or misordered delta could leave the
toolbar in an inconsistent state for extended periods—potentially displaying
stale or mismatched security-critical UI (such as the URL or page info icon).
Pushing full state snapshots provides eventual consistency so the toolbar
self-heals on subsequent updates.

### Compromised WebUI Toolbar Renderer Capabilities

Because `chrome://webui-toolbar.top-chrome/` implements the browser window's
toolbar UI, a compromised WebUI toolbar renderer can drive navigation across
tabs within its hosting window, switch tabs, or display misleading UI within
the toolbar. This is an accepted consequence of moving toolbar controls into a
WebUI renderer, mitigated by strict process isolation from web content
renderers. An *uncompromised* WebUI toolbar must never misrepresent
security-critical state (such as the current URL or page info icon).

### Initial WebUI Startup & Resource Loading Optimizations

To match native Views startup latency, the WebUI toolbar uses Initial WebUI
optimizations (documented in [README.md](README.md)), including loading local
resources in-process via `LocalResourceURLLoaderFactory`, bypassing the network
stack and navigation throttles for the toolbar's own `WebContents`, skipping
IPC channel pausing (`kSkipIPCChannelPausingForNonGuests`), pre-establishing
the GPU channel, and bypassing extension/spellcheck initialization. These
shortcuts are scoped strictly to the toolbar's own `WebContents`
(`is_for_initial_webui` + `WebUIConfig::IsInitialWebUI()`) serving local
browser-bundled resources and do not apply to web content or general tabs.

## Known Issues

- [crbug.com/590391067](https://crbug.com/590391067)
- [crbug.com/595153416](https://crbug.com/595153416)

## Reporting

Report security issues through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[security-for-agents.md](//docs/security/security-for-agents.md) and
[chrome/browser/ui/SECURITY.md](//chrome/browser/ui/SECURITY.md).

## Further Documentation

- [Life of a WebUI ReloadButton](README.md): Architecture, process isolation,
  navigation, resource loading, surface synchronization, and command execution
  overview.
- [Security Considerations for Browser UI](//docs/security/security-considerations-for-browser-ui.md)
- Historical security bugs in this component:
  [Chromium issue tracker](https://issues.chromium.org/issues?q=(componentid:1935629%7Ccomponentid:1984361)+type:bug+security)
  (`(componentid:1935629|componentid:1984361) type:bug security`).
