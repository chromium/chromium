# `//chrome/browser` design principles

These design principles make it easier to write, debug, and maintain code in
`//chrome/browser`.

## Disclaimer
* These are not intended to be static. If you think a
  principle doesn't make sense, reach out to `//chrome/OWNERS`.
* These are intended to apply to new code and major refactors. Project Bedrock
  is refactoring the most pressing problems. Feature teams should not feel
  obliged to refactor existing code.
* To better understand the relationship between `//chrome/browser` and the rest
  of the code base, see [Google internal
  documentation](http://go/anatomy-of-the-browser).

## Core primitives

There are 4 major conceptual primitives: profile, browser window, tab, and
`WebContents`.

A profile logically represents all data and settings associated with a single
user. This includes all cookies, saved passwords, browsing history, installed
extensions, etc. Multiple profiles may represent a single person who wants to
have multiple different tranches of data, or may represent multiple people
who are sharing a single device and want to keep their data separated.

A browser window is the core UI surface for Chrome. There exist other windows
(e.g. profile picker), but the majority of user time in Chrome is spent
interacting with browser windows.

A browser window contains a set of tabs, which can be navigated to websites.

`WebContents` is the core primitive vended by `//content`. It renders websites.
Note that each tab corresponds to exactly 1 `WebContents`, but not every
`WebContents` is a tab. For example, the profile picker in a standalone window
uses a WebContents to render the UI, but it is not a tab, and is not associated
with a browser window.

The expression of these primitives in code:
* Global state that is shared across profiles is stored in `BrowserProcess`,
  specifically `GlobalFeatures`. For example, there is a single network stack,
  and a single graphics stack.
* `class Profile` represents a profile. State is stored in
  `ProfileKeyedService`.
* `class BrowserWindowInterface` represents a browser window. State is stored in
  `BrowserWindowFeatures`.
* `class TabInterface` represents a tab, and state is stored in `TabFeatures`.

For legacy reasons, `class Browser` is a god-object anti-pattern that is used
prolifically within `//chrome/browser`. Project Bedrock is an umbrella project
that covers several workstreams to fix this. See [Google internal
documentation](http://go/chrome-project-bedrock). Public contributors can visit
[Project Bedrock -
Public](https://docs.google.com/document/d/1aQRPDX9RjWHE48rAHntsV64VU1-4uZO_nkL6A7ohr2k/).

To keep the dependency graph as precise as possible, we use a pattern called
[UnownedUserData](../ui/base/unowned_user_data/README.md). This allows consumers of
`BrowserWindowInterface` and `TabInterface` to depend on a specific
`BrowserWindowFeature` or `TabFeature` without depending on features. This also
allows for easier unit and integration testing.

## Feature Design Examples in Production

All features should be designed in accordance with the above architecture.

The following examples demonstrate best practices for Tab feature and Browser
feature development, including dependency injection, construction, and modular
BUILD.gn setup.

### Simple Tab Feature: `JsOptimizationsPageActionController`

`JsOptimizationsPageActionController`
[[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/views/js_optimization/js_optimizations_page_action_controller.h)
is a simple tab-scoped feature that controls the visibility of a page action
icon.

*   **Dependency Injection:** It avoids global state and `Browser*` by taking
    exactly what it needs in its constructor, being `tabs::TabInterface&` and
    `page_actions::PageActionController&`.
*   **Construction:** It is instantiated in `TabFeatures::Init()`.
*   **Modular BUILD.gn:** It lives in its own directory
    `chrome/browser/ui/views/js_optimization/BUILD.gn`
    [[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/views/js_optimization/BUILD.gn),
    defining separate `js_optimization` and `impl` targets for its headers and
    implementation respectively.

```cpp
// chrome/browser/ui/views/js_optimization/js_optimizations_page_action_controller.h
class JsOptimizationsPageActionController : public tabs::ContentsObservingTabFeature {
 public:
  JsOptimizationsPageActionController(
      tabs::TabInterface& tab_interface,
      page_actions::PageActionController& page_action_controller);
  ...
};

// chrome/browser/ui/tabs/tab_features.cc
js_optimizations_page_action_controller_ =
    std::make_unique<JsOptimizationsPageActionController>(
        tab, *page_action_controller_);
```

```gn
# chrome/browser/ui/views/js_optimization/BUILD.gn
source_set("js_optimization") {
  sources = [ "js_optimizations_page_action_controller.h" ]
  public_deps = [
    "//chrome/browser/ui/tabs",
    "//components/tabs:public",
  ]
}

source_set("impl") {
  sources = [ "js_optimizations_page_action_controller.cc" ]
  public_deps = [
    ":js_optimization",
    "//chrome/browser:primitives",
    "//chrome/browser/site_protection",
    "//chrome/browser/site_protection:utils",
    "//chrome/browser/ui/actions",
    "//chrome/browser/ui/tabs",
    "//chrome/browser/ui/views",
    "//chrome/browser/ui/views/page_action",
  ]
}
```

### Complicated Tab Feature: `CommerceUiTabHelper`

`CommerceUiTabHelper`
[[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/commerce/commerce_ui_tab_helper.h)
is a more complex tab-scoped feature that manages tab-specific state and
operations for commerce features. It requires several dependencies and
integrates with `TabFeatures::GetUserDataFactory()`.

*   **Dependency Injection:** It takes exactly the dependencies it needs, such
    as `ShoppingService*`, in its constructor.
*   **Construction:** It is instantiated in `TabFeatures::Init()` using
    `GetUserDataFactory().CreateInstance<...>()`.
    *   This automatically manages the lifetime of the object and allows it to
        be accessed via `TabInterface::GetUnownedUserDataHost()`.
    *   The impl uses the unowned user data pattern to expose the class
        instance via the static `CommerceUiTabHelper::From(TabInterface*)`.
*   **Modular BUILD.gn:** It lives in its own directory
    `chrome/browser/ui/commerce/BUILD.gn`
    [[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/commerce/BUILD.gn),
    defining a `commerce` target for headers for itself and other classes in its
    directory, with a separate `impl`.

```cpp
// chrome/browser/ui/commerce/commerce_ui_tab_helper.h
class CommerceUiTabHelper : public tabs::ContentsObservingTabFeature {
 public:
  CommerceUiTabHelper(tabs::TabInterface& tab_interface,
                      ShoppingService* shopping_service,
                      bookmarks::BookmarkModel* model,
                      image_fetcher::ImageFetcher* image_fetcher,
                      SidePanelRegistry* side_panel_registry);
  ...
};

// chrome/browser/ui/tabs/tab_features.cc
commerce_ui_tab_helper_ =
    GetUserDataFactory().CreateInstance<commerce::CommerceUiTabHelper>(
        tab, tab,
        commerce::ShoppingServiceFactory::GetForBrowserContext(profile),
        BookmarkModelFactory::GetForBrowserContext(profile),
        ImageFetcherServiceFactory::GetForKey(profile->GetProfileKey())
            ->GetImageFetcher(image_fetcher::ImageFetcherConfig::kNetworkOnly),
        side_panel_registry_.get());
```

### Simple Browser Feature: `SessionServiceTabGroupSyncObserver`

`SessionServiceTabGroupSyncObserver`
[[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/tabs/saved_tab_groups/session_service_tab_group_sync_observer.h)
is a simple browser-scoped feature that observes tab group sync events and
updates the session service.

*   **Dependency Injection:** It takes exactly what it needs in its constructor,
    being `Profile*`, `TabStripModel*`, and `SessionID`.
*   **Construction:** It is instantiated in `BrowserWindowFeatures::Init()`.
*   **Modular BUILD.gn:** It lives in
    `chrome/browser/ui/tabs/saved_tab_groups/BUILD.gn`
    [[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/tabs/saved_tab_groups/BUILD.gn),
    defining a `saved_tab_groups` rule for headers with a corresponding separate
    `impl`.

```cpp
// chrome/browser/ui/tabs/saved_tab_groups/session_service_tab_group_sync_observer.h
class SessionServiceTabGroupSyncObserver
    : public TabGroupSyncService::Observer {
 public:
  SessionServiceTabGroupSyncObserver(Profile* profile,
                                     TabStripModel* tab_strip_model,
                                     SessionID session_id);
 ...
};

// chrome/browser/ui/browser_window/internal/browser_window_features.cc
session_service_tab_group_sync_observer_ =
    std::make_unique<tab_groups::SessionServiceTabGroupSyncObserver>(
        profile, browser->GetTabStripModel(), browser->GetSessionID());
```

### Complicated Browser Feature: `VerticalTabStripStateController`

`VerticalTabStripStateController`
[[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h)
is a complex browser-scoped feature that manages the state of the vertical tab
strip.

*   **Dependency Injection:** It takes multiple dependencies via its
    constructor, including `BrowserWindowInterface*`, `PrefService*`, and
    `SessionService*`.
*   **Construction:** It is instantiated in `BrowserWindowFeatures::Init()`
    using `GetUserDataFactory().CreateInstance<...>()`.
    *   This automatically manages the lifetime of the object and allows it to
        be accessed via `BrowserWindowInterface::GetUnownedUserDataHost()`
    *   The impl uses the unowned user data pattern to expose the class
        instance via the static
        `VerticalTabStripStateController::From(BrowserWindowInterface*)`.
*   **Modular BUILD.gn:** It has a modular build setup in
    `chrome/browser/ui/tabs/BUILD.gn`
    [[link]](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/tabs/BUILD.gn),
    defining a `tabs` rule for headers with a separate `impl`.

```cpp
// chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h
class VerticalTabStripStateController : public SessionServiceBaseObserver,
                                        public BrowserListObserver {
 public:
  DECLARE_USER_DATA(VerticalTabStripStateController);

  explicit VerticalTabStripStateController(
      BrowserWindowInterface* browser_window,
      PrefService* pref_service,
      actions::ActionItem* root_action_item,
      SessionService* session_service,
      SessionID session_id,
      std::optional<bool> restored_state_collapsed,
      std::optional<int> restored_state_uncollapsed_width);
  ...
};

// chrome/browser/ui/browser_window/internal/browser_window_features.cc
vertical_tab_strip_state_controller_ =
    GetUserDataFactory().CreateInstance<tabs::VerticalTabStripStateController>(
        *browser, browser, profile->GetPrefs(),
        browser_actions_->root_action_item(),
        SessionServiceFactory::GetForProfile(browser_->GetProfile()),
        browser_->GetSessionID(), restored_state_collapsed,
        restored_state_uncollapsed_width);
```

## Modularity
All features should be logically grouped in the directory structure with
well-defined API surfaces. Dependencies should be injected during construction.

Modularity has many positive externalities:
* Smaller, co-located logical units reduce cognitive complexity in
  understanding and modifying the code base.
* Separation of interface from implementation prevents tight coupling between
  features. This in turn reduces spooky action at a distance, where seemingly
  innocuous changes break a distant, supposedly unrelated feature.
* Dependency injection exposes circular dependencies, which is a common
  source of fragility/bugs.
* Dependency injection allows for more targeted testing, which reduces test
  flakiness, and avoids a common bug where test behavior diverges from
  production behavior.

Requirements:
* For most features, all code should live in some combination of
  `//component/<feature>` and `//chrome/browser/<feature>` (or
  `//chrome/browser/ui/<feature>`), and not in `//chrome/browser/ui/views`.
    * The historical rule restricting access to views in `//chrome/browser`
      and `//chrome/browser/ui` has been removed.
    * The historical rule disallowing ui code in `//chrome/browser` has been
      removed.
    * WebUI resources are the only exception. They will continue to live in
      `//chrome/browser/resources/<feature>` alongside standalone `BUILD.gn`
      files. This keeps all html/TS/CSS code in `//chrome/browser` in one
      place.
* Each child directory of `//chrome/browser` or `//chrome/browser/ui/` must
  have a standalone `BUILD.gn` and `OWNERS` file.
    * All files in the directory should belong to targets in the `BUILD.gn`.
    * Do NOT add to `//chrome/browser/BUILD.gn:browser`,
      `//chrome/test/BUILD.gn` or `//chrome/browser/ui/BUILD.gn:ui`.
* gn circular dependencies are disallowed. Logical
  circular dependencies are allowed (for legacy reasons) but discouraged.
    * [cookie
      controls](https://chromium-review.googlesource.com/c/chromium/src/+/5771416/5/chrome/browser/ui/cookie_controls/BUILD.gn)
      is an example of a feature with logical circular dependencies.
        * The header files are moved into a "cookie_controls" target with no
          circular dependencies.
        * The cc files are moved into an "impl" target, with circular
          dependencies allowed with `//chrome/browser:browser` and
          `//chrome/browser/ui:ui`. These circular dependencies will
          disappear when all sources are removed from `//chrome/browser:browser` and `//chrome/browser/ui:ui`.
        * The separation between header and cc files is functionally
          equivalent to creating abstract base classes in one target, with
          h/cc files in a separate target. This just skips the boilerplate
          of creating the abstract base classes.
        * Even though there are no build circular dependencies, there are
          still logical circular dependencies from the cc files. This
          discrepancy is because C++ allows headers to forward declare
          dependencies, which do not need to be reflected in gn.
    * [Lens
      overlay](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/lens/BUILD.gn;drc=8e2c1c747f15a93c55ab2f10ebc8b32801ba129e)
      is an example with *almost* no circular dependencies.
        * It has a logical circular dependency on `//chrome/browser/ui:ui`,
          which will no longer be necessary once NTP is also modularized (crbug.com/382237520).
        * The BUILD.gn should use public/sources separation.
            * The main reason for this is to guard against future, unexpected usage
              of parts of the code that were intended to be private. This makes it
              difficult to change implementation details in the future.
            * This directory may have a public/ subdirectory to enforce further
              encapsulation, though this example does not use it.
* This directory may have its own namespace.
* There are several global functions that facilitate dependency
  inversion. It will not be possible to call them from modularized features
  (no dependency cycles), and their usage in non-modularized features is
  discouraged:
    * `chrome::FindBrowserWithTab` (and everything in browser_finder.h)
    * `GetBrowserViewForNativeWindow`  (via browser_view.h)
    * `FindBrowserWindowWithWebContents` (via browser_window.h)
* Don't use `class Browser `. This is a god-object anti-pattern that makes
  modularization impossible.

```cpp
// Do not do this:
FooFeature(Browser* browser) : browser_(browser) {}
FooFeature::DoStuff() { DoStuffWith(browser_->profile()->GetPrefs()); }

// Do this:
FooFeature(PrefService* prefs) : prefs_(prefs) {}
FooFeature::DoStuff() { DoStuffWith(prefs_); }
```

## Feature design details
* Features should have a core controller with precise lifetime semantics. The
  core controller for most desktop features should be owned and instantiated by
  one of the following classes:
    * `TabFeatures` (member of `TabModel`)
        * This class should own all tab-centric features. e.g. print preview,
          lens overlay, compose, find-in-page, etc.
            * If the feature requires instantiation of
              `content::WebContentsUserData`, it should be done in this class.
        * For desktop chrome, `TabHelpers::AttachTabHelpers` will become a
          remove-only method. Clank/WebView may continue to use section 2 of
          `TabHelpers::AttachTabHelpers` (Clank/WebView only).
        * Features that also target other embedders (e.g., Chrome on iOS or
          Android WebView) should follow
          [//components/README.md](../components/README.md).
        * Lazy instantiation of `content::WebContentsUserData` is an
          anti-pattern.
    * `BrowserWindowFeatures` (member of `Browser`)
        * example: omnibox, security chip, bookmarks bar, side panel
        * If a browser feature needs to interact with tabs, it should take into
          account visibility (whether the tab is in the foreground or
          background) and activeness (the tab reflected in the omnibox, tracked
          by `TabStripModel`). These states can be observed on the
          [TabInterface](https://source.chromium.org/chromium/chromium/src/+/main:components/tabs/public/tab_interface.h;l=115-160?q=TabInterface%20-f:out%2F&ss=chromium).
          More than one tab can be visible but only one can be active since
          multiple `content::WebContents` can be visible at once.
    * `BrowserContextKeyedServiceFactory` (functionally a member of `Profile`)
        * Override `ServiceIsCreatedWithBrowserContext` to return `true`. This
          guarantees precise lifetime semantics.
        * Lazy instantiation is an anti-pattern.
            * Production code is started via `content::ContentMain()`. Test
              harnesses use a test-suite dependent start-point, e.g.
              `base::LaunchUnitTests`. Tests typically instantiate a subset of
              the lazily-instantiated factories instantiated by production code,
              at a different time, with a different order. This results in
              different, sometimes broken behavior in tests. This is typically
              papered over by modifying the production logic to include
              otherwise unnecessary conditionals, typically early-exits.
              Overriding `ServiceIsCreatedWithBrowserContext` guarantees
              identical behavior between test and production code.
        * Use `TestingProfile::Builder::AddTestingFactory` to stub or fake
          services.
        * Separating the .h and .cc file into different build targets is
          allowed.
            * BrowserContextKeyedServiceFactory combines 3 pieces of
              functionality:
                * A getter to receive a service based on an instance of
                  `Profile`.
                * A mechanism to establishing dependencies.
                * A way to glue together //chrome layer logic with //components
                  layer logic.
                * The latter two pieces of functionality are implemented in the
                  .cc file and typically result in dependencies on other parts
                  of //chrome. The first piece of functionality is implemented
                  in the .h file and does not necessarily introduce a dependency
                  on //chrome, since the returned service can be defined in
                  //components.
    * GlobalFeatures.
        * Features which are scoped to the entire process and span multiple
          Profiles should be members of GlobalFeatures.
        * GlobalFeatures is a member of BrowserProcess and they have similar
          lifetime semantics. The main difference is that historically
          BrowserProcess used the antipattern of lazy instantiation, and the
          setup of TestingBrowserProcess encourages divergence between test
          logic and production logic. On the other hand, GlobalFeatures is
          always instantiated.
            * This is not making any statements about initialization (e.g.
              performing non-trivial setup).
    * The core controller should not be a `NoDestructor` singleton.

```cpp
// Properly scoped state avoids categories of bugs and subtle issues. For
// example: one common mistake is to store window-scoped state on a tab-scoped
// object. This results in subtle bugs (or crashes) when a tab is dragged into a
// new window.

// Do not do this:
FooTabFeature {
  // As per (1) above, we shouldn't be passing or storing Browser* anyways.
  // Another common anti-pattern is to dynamically look up Browser* via
  // browser_finder methods. These often result in the wrong Browser*
  Browser* browser_;

  // This will point to the wrong BrowserView if the tab is dragged into a new
  // window. Furthermore, BrowserView* itself is a container of hundreds of
  // other views. The tab-scoped feature typically wants something much more
  // specific.
  BrowserView* browser_view_;

  // Extensions are profile-scoped, and thus any state/logic should be in a
  // ProfileKeyedService. If the user has multiple tabs (possibly across
  // multiple windows) simultaneously interacting with FooTabFeature, then it's
  // likely that the extension will uninstall while it's still in use.
  void InstallExtension();
  void UninstallExtension();
};

// Instead do this:
FooTabFeature {
  // Guaranteed to remain valid for the lifetime of this class. This can be used
  // to dynamically access relevant window state via
  // tab_->GetBrowserWindowInterface()->GetFeatures().GetFooWindowFeature()
  TabInterface* tab_;
};

FooService : public KeyedService {
  void InstallExtension();
  void UninstallExtension();
};
```

* Global functions should not access non-global state.
    * Pure functions do not access global state and are allowed. e.g. `base::UTF8ToWide()`
    * Global functions that wrap global state are allowed, e.g.
      `IsFooFeatureEnabled()` wraps the global variable
      `BASE_FEATURE(kFooFeature,...)`
    * Global functions that access non-global state are disallowed. e.g.
      static methods on `BrowserList`.
* No distinction between `//chrome/browser/BUILD.gn` and
  `//chrome/browser/ui/BUILD.gn`
    * There is plenty of UI code outside of the `ui` subdirectory, and plenty of
      non-UI code inside of the `ui` subdirectory. Currently the two BUILD files
      allow circular includes. We will continue to treat these directories and
      BUILD files as interchangeable.

## UI
* Features should use WebUI and Views toolkit, which are x-platform.
    * Usage of underlying primitives is discouraged (aura, Cocoa, gtk, win32,
      etc.). This is usually a sign that either the feature is misusing the UI
      toolkits, or that the UI toolkits are missing important functionality.
* Features should use "MVC"
    * Clear separation between controller (control flow), view (presentation of
      UI) and model (storage of data).
    * For simple features that do not require data persistence, we only require
      separation of controller from view.
    * TODO: work with UI/toolkit team to come up with appropriate examples.
* Views:
    * For simple configuration changes, prefer to use existing setter methods
      and builder syntax.
    * Feel free to create custom view subclasses to encapsulate logic or
      override methods where doing so helps implement layout as the composition
      of smaller standard layouts, or similar. Don't try to jam the kitchen sink
      into a single giant view.
    * However, avoid subclassing existing concrete view subclasses, e.g. to add
      or tweak existing behavior. This risks violating the Google style guidance
      on multiple inheritance and makes maintenance challenging. In particular
      do not do this with core controls, as the behaviors of common controls
      should not vary across the product.
    * Any UI that decorates a WebContents (overlay, dev tools, watermark, etc)
      should live in `ContentsContainerView`. Each `ContentsContainerView`
      contains a single `ContentsWebView`.
* Avoid subclassing Widgets.
* Avoid self-owned objects/classes for views or controllers.

## General
* Code unrelated to building a web-browser should not live in //chrome.
    * See [chromeos/code.md](chromeos/code.md) for details on ChromeOS
      (non-browser) code, which can depend on `//components` but not
      `//chrome`.
* Cross-embedder code (e.g., shared with Chrome on iOS or Android WebView)
  should follow [//components/README.md](../components/README.md).
    * When an existing `//chrome/browser/<feature>` service later gains another
      embedder, move its shared logic into `//components/`, keep factories and
      embedder-specific wiring in `//chrome/browser/<feature>`, and pass the
      `//components/` service to callers via constructor dependency injection
      rather than coupling new callers to legacy `//chrome` targets.
* Avoid nested message loops.
* Threaded code should have DCHECKs asserting correct sequence.
    * Provides documentation and correctness checks.
    * See base/sequence_checker.h.
* Avoid tight coupling of unrelated features.
    * This results in O(N^2) complexity, since every pair of features ends up
      implicitly coupled.
    * The proper solution is to work with UX to use consistent design language,
      which in turn results in O(N) complexity.
```cpp
// Good, complexity is O(N) and no tight coupling using a well-understood and
// common design pattern: modality. Similar logic will be needed in other modal
// UIs. The logic in this class does not change regardless of how many other new
// modal features are created.
class Sparkles {
  // Shows sparkles over the entire tab. Should not be shown over other Chrome
  // contents (e.g. print preview)
  void Show() {
    if (tab_->CanShowModalUI()) {
      MakeSparkles();
      // Prevents other modals from showing until the member is reset.
      modal_ui_ = tab_->ShowModalUI();
    }
  }

  std::unique_ptr<ScopedTabModalUI> modal_ui_;
  raw_ptr<TabInterface> tab_;
};

// Bad. Introduces tight coupling between unrelated features. Similar logic is
// needed in PrintPreview and DevTools. Complexity will scale with O(N^2). When
// a new modal feature is created, every modal feature will need to be updated.
class Sparkles {
  void Show() {
    if (PrintPreview::Showing()) {
      return;
    }
    if (DevTools::Showing()) {
      return;
    }
    MakeSparkles();
  }
};
```
* Avoid C preprocessor conditionals e.g. `#if BUILDFLAG(FEATURE_FOO)`. Use
  runtime logic (e.g. base::Feature or API keys) or build-time GN
  conditionals, e.g. `if (is_win)`.
    * We ship a single product (Chrome) to multiple platforms. The purpose of
      preprocessor conditionals is:
        * (1) to allow platform-agnostic code to reference platform-specific
          code.
            * e.g. `#if BUILDFLAG(OS_WIN)`
        * (2) to glue src-internal into public //chromium/src.
            * e.g. `#if BUILDFLAG(GOOGLE_CHROME_BRANDING)`
        * (3) To make behavior changes to non-production binaries
            * e.g. `#if !defined(NDEBUG)`
            * e.g. `#if defined(ADDRESS_SANITIZER)`
    * (1) primarily serves as glue.
    * (2) turns Chromium into Chrome. We want the two to be as similar as
      possible. This preprocessor conditional should be used very sparingly.
      Almost all our tests are run against Chromium, so any logic behind this
      conditional will be mostly untested.
    * (3) is a last resort. The point of DEBUG/ASAN/... builds is to provide
      insight into problems that affect the production binaries we ship. By
      changing the production logic to do something different, we are no longer
      accomplishing this goal.
    * In all cases, large segments of code should not be gated behind
      preprocessor conditionals. Instead, they should be pulled into separate
      files via GN.
    * We have some grandfathered features that have large swathes of code in
      separate build files/translation units (e.g. extensions). Using a custom
      feature flag (e.g. `BUILDFLAG(ENABLE_EXTENSIONS)`) to glue this into the
      main source is allowed. The glue code should be kept to a minimum.
* New //chrome scoped GN arguments are disallowed.
  * Each new argument exponentially increases the number of unique build
    configurations. We are not scaling the number of test or production
    configurations, so adding new arguments resulted in untested and unshipped
    configurations. Use the existing platform build flags to control
    compilation, and use runtime logic to control availability within a
    platform. Reach out to //chrome OWNERS if you think your use case requires
    an exception.
  * GN variables are allowed. GN variables allow reduction of duplicated GN
    code, but cannot be overridden by `gn args`.
* Avoid run-time channel checking.
* Macros are rarely appropriate. See google [style
  guide](https://google.github.io/styleguide/cppguide.html#Preprocessor_Macros)
    * As a rule of thumb, the macros themselves should not contain conditional
      logic. Macros should not be triply (or more deeply) nested. When in doubt,
      ask a member of //chrome/OWNERS.
* Avoid test only conditionals
    * This was historically common in unit_tests, because it was not possible to
      stub out dependencies due to lack of a clear API surface. By requiring
      modular features with clear API surfaces, it also becomes easy to perform
      dependency injection for tests, thereby removing the need for conditionals
      that can be nullptr in tests.
    * In the event that they are necessary, document and enforce via
      `CHECK_IS_TEST()`.
    * As a corollary: do not use BrowserWithTestWindowTest. In production code,
      there is a 1:1 correspondence between "class Browser" and "class
      BrowserView". Features that span the two classes (which is most UI
      features) should be able to unconditionally reference "class BrowserView".
      The existence of this test suite forces features tested by these tests to
      have "if (!browser_view)" test-only checks in production code. Either
      write a browser test (where both classes are provided by the test fixture)
      or a unit test that requires neither.
        * This also comes from a corollary of don't use "class Browser".
          Historically, features were written that take a "class Browser" as an
          input parameter. "class Browser" cannot be stubbed/faked/mocked, and
          BrowserWithTestWindowTest was written as a workaround as a way to
          provide a "class Browser" without a "class BrowserView". New features
          should not be taking "class Browser" as input, and should instead
          perform dependency injection.
* Every UI feature should have at least 1 CUJ test.
    * New UI features should write these tests using InteractiveBrowserTest.
* Do not write change detector unit tests. The purpose of a unit test is to
  validate behavior of common and edge cases for a block of code that has many
  possible valid inputs.
```cpp
// Good. Depending on context, this can be broken into separate tests.
bool IsPrime(int input);
TEST(Math, CheckIsPrime) {
  EXPECT_TRUE(IsPrime(2));
  EXPECT_TRUE(IsPrime(3));
  EXPECT_FALSE(IsPrime(99));
  EXPECT_FALSE(IsPrime(-2));
  EXPECT_FALSE(IsPrime(0));
  EXPECT_FALSE(IsPrime(1));
}

// Bad. This is a change detector test. Change detector tests are easy to spot
// because the test logic looks the same as the production logic.
class ShowButtonOnBrowserActivation : public BrowserActivationListener {
  void ShowButton();
  bool DidShowButton();

  // BrowserActivationListener overrides:
  void BrowserDidActivate() override {
    ShowButton();
  }
};

Test(ShowButtonOnBrowserActivationTest, ShowButtonOnActivate) {
  ShowButtonOnBrowserActivation listener;
  listener.BrowserDidActivate();
  EXPECT_TRUE(listener.DidShowButton());
}

```
* Avoid unreachable branches.
    * We should have a semantic understanding of each path of control flow. How
      is this reached? If we don't know, then we should not have a conditional.
* For a given `base::Callback`, execution should either be always synchronous, or
always asynchronous. Mixing the two means callers have to deal with two distinct
control flows, which often leads to incorrect handling of one.
Avoid the following:
```cpp
if (result.cached) {
  RunCallbackSync()
} else {
  GetResultAndRunCallbackAsync()
}
```
* Avoid re-entrancy. Control flow should remain as localized as possible.
Bad (unnecessary delegation, re-entrancy)
```cpp
class CarFactory {
  std::unique_ptr<Car> CreateCar() {
    if (!CanCreateCar()) {
      return nullptr;
    }
    if (FactoryIsBusy() && !delegate->ShouldShowCarIfFactoryIsBusy()) {
      return nullptr;
    }
    return std::make_unique<Car>();
  }

  bool CanCreateCar();
  bool FactoryIsBusy();

  Delegate* delegate_ = nullptr;
};

class CarSalesPerson : public Delegate {
  // Can return nullptr, in which case no car is shown.
  std::unique_ptr<Car> ShowCar() {
    return car_factory_->CreateCar();
  }

  // Delegate overrides:
  // Whether the car should be shown, even if the factory is busy.
  bool ShouldShowCarIfFactoryIsBusy() override;

  CarFactory* car_factory_ = nullptr;
};
```

Good, version 1: Remove delegation. Pass all relevant state to CarFactory so that CreateCar() does not depend on non-local state.
```cpp
class CarFactory {
  std::unique_ptr<Car> CreateCar(bool show_even_if_factory_is_busy) {
    if (!CanCreateCar()) {
      return nullptr;
    }
    if (FactoryIsBusy() && !show_even_if_factory_is_busy) {
      return nullptr;
    }
    return std::make_unique<Car>();
  }
  bool CanCreateCar();
  bool FactoryIsBusy();
};

class CarSalesPerson {
  // Can return nullptr, in which case no car is shown.
  std::unique_ptr<Car> ShowCar() {
    return car_factory_->CreateCar(ShouldShowCarIfFactoryIsBusy());
  }

  // Whether the car should be shown, even if the factory is busy.
  bool ShouldShowCarIfFactoryIsBusy();

  CarFactory* car_factory_ = nullptr;
};
```

Good, version 2: Remove delegation. CreateCar always creates a car (fewer conditionals). State only flows from CarFactory to CarSalesPerson (and never backwards).
```cpp
class CarFactory {
  bool CanCreateCar();
  bool FactoryIsBusy();
  // Never returns nullptr.
  std::unique_ptr<Car> CreateCar();
};

class CarSalesPerson {
  // Can return nullptr, in which case no car is shown
  std::unique_ptr<Car> ShowCar() {
    if (!car_factory_->CanCreateCar()) {
      return nullptr;
    }
    if (car_factory_->FactoryIsBusy() && !ShouldShowCarIfFactoryIsBusy()) {
      return nullptr;
    }
    return car_factory_->CreateCar();
  }

  // Whether the car should be shown, even if the factory is busy.
  bool ShouldShowCarIfFactoryIsBusy();
  CarFactory* car_factory_ = nullptr;
};
```

* Circular dependencies are a symptom of problematic design.

Bad. FeatureShowcase depends on FeatureA. FeatureA depends on FeatureB.
FeatureB depends on FeatureShowcase. The root problem is that the design for
FeatureShowcase uses both a pull and a push model for control flow.
```cpp
// Shows an icon per feature. Needs to know whether each icon is visible.
class FeatureShowcase {
  FeatureShowcase() {
    // Checks whether A should be visible, and if so, shows A.
    if (FeatureA::IsVisible())
      ShowFeatureA();
  }

  // Called to make B visible.
  void ShowFeatureB();

};

class FeatureA {
  // Feature A depends on feature B.
  FeatureA(FeatureB* b);

  static bool IsVisible();
};

class FeatureB {
  FeatureB(FeatureShowcase* showcase) {
    if (IsVisible())
      showcase->ShowFeatureB();
  }
  static bool IsVisible();
};
```

Good, version 1. FeatureShowcase uses a pull model for control flow.
FeatureShowcase depends on FeatureA and FeatureB. FeatureA depends on FeatureB.
There is no circular dependency.
```cpp
// Shows an icon per feature. Needs to know whether each icon is visible.
class FeatureShowcase {
  FeatureShowcase() {
    if (FeatureA::IsVisible())
      ShowFeatureA();
    if (FeatureB::IsVisible())
      ShowFeatureB();
  }
};

class FeatureA {
  // Feature A depends on feature B.
  FeatureA(FeatureB* b);

  static bool IsVisible();
};

class FeatureB {
  FeatureB();
  static bool IsVisible();
};
```

Good, version 2. FeatureShowcase uses a push model for control flow. FeatureA
and FeatureB both depend on FeatureShowcase. There is no circular dependency.
```cpp
// Shows an icon per feature. Needs to know whether each icon is visible.
class FeatureShowcase {
  FeatureShowcase();

  // Called to make A visible.
  void ShowFeatureA();

  // Called to make B visible.
  void ShowFeatureB();
};

class FeatureA {
  // Feature A depends on feature B.
  FeatureA(FeatureB* b, FeatureShowcase* showcase) {
    if (IsVisible())
        showcase->ShowFeatureA();
  }

  static bool IsVisible();
};

class FeatureB {
  FeatureB(FeatureShowcase* showcase) {
    if (IsVisible())
        showcase->ShowFeatureB();
  }

  static bool IsVisible();
};
```
