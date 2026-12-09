# Omnibox Developer & Agent Guidelines

This document outlines the architectural patterns, coding standards, and testing guidelines for the Omnibox component in Chrome on Android.

## Maintaining These Guidelines

Agents working within or modifying the Omnibox codebase are expected to actively maintain this file:

- **Keep Guidance Accurate & Current**: When any instruction, architectural pattern, or code reference in this document becomes outdated—either as a direct result of a change or in relation to it—update this file accordingly.
- **Capture New General Rules**: When discovering, clarifying, or establishing general architectural rules, design patterns, or constraints (e.g., interface immutability, component ownership, lifecycle expectations), proactively amend this document to preserve the knowledge for future agents and developers.

## Architecture

### Subfolder Responsibilities

The Omnibox Java code resides under `chrome/browser/ui/android/omnibox/java/src/org/chromium/chrome/browser/omnibox/` and is divided into the following subfolders:

- **`suggestions`**: Manages the list of autocomplete suggestions displayed in the omnibox dropdown. This includes processors for different suggestion types (e.g. search, URL, carousel, tail suggestions), the recycler view container, and visual styles for dropdown elements.
- **`status`**: Implements the status view at the left side of the omnibox (e.g., security indicators, search engine logos, and page controls/IPH indicators).
- **`styles`**: Contains common styling resources, resource providers, drawing utilities, and image loaders shared across Omnibox views.
- **`geo`**: Handles geographic location tracking and generation of location headers for search requests.
- **`voice`**: Provides voice recognition handler and helper utilities to support voice search from the omnibox.
- **`fusebox`**: Contains implementation for the experimental Fusebox/refinement UI inside the omnibox flow.

### Key Architectural Guidelines

- **SearchEngineService Role**: Serves as an asset and string provider, handling default search engine details and related icons/strings.
- **Strict Responsibility Boundaries**: Components must strictly adhere to their designated domain and responsibilities:
  - The `suggestions` UI stack must focus strictly on layout and rendering. It **must not** attempt to understand or manage the backend mechanics of how Autocomplete works.
  - The voice recognition handler (e.g., `VoiceRecognitionHandler`) should not formulate URLs.
  - The status view (e.g., `StatusView`) should not construct template URL icon resources.
- **Clank MVC Principles**:
  All Omnibox UI modules must strictly follow Clank MVC conventions:
  - **Coordinator**: The component's public API. It handles creation, lifecycle, and external integration. Like Mediators, Coordinators should avoid direct manipulation of views.
  - **Mediator**: Contains the component's business logic. It handles events and triggers state updates. The Mediator **must only** communicate with the View by updating the `PropertyModel`. It must not retain direct references to View objects or manipulate them directly.
  - **ViewBinder**: A stateless component that translates changes in the `PropertyModel` to the View. This is the **only** class that is permitted to manipulate View properties at runtime.
  - **View**: Android `View` components that hold layout references. They should host very little logic, if any.
  - **Property-Driven View Updates**: Coordinators and Mediators **must avoid manipulating views directly**. If the component is a proper MVC component, and a change can be represented using properties, it **must** be represented via properties in the `PropertyModel`. In almost all cases (including context menu content, visibility, click handlers, styling, and text state), properties should be used. Exceptions may arise only when it is impossible to capture and agree on a discrete state (e.g. transient actions like `requestFocus()`).
  - **Avoid Plumbing Statically Accessible Feature Flags Through `PropertyModel`**: Do not route statically accessible, session-invariant values (such as Finch-backed feature flags in `OmniboxFeatures`) through `Mediator` -> `PropertyModel` -> `ViewBinder` -> `View` when `PropertyModel` adds no value. Similarly, avoid holding and repeatedly updating multiple mutually-exclusive child `View` fields when all but one are permanently `View.GONE`; resolve the single active `View` reference once during view initialization (e.g. in the `View` constructor or `onFinishInflate()`).

## Coding

### Model Properties (`*Properties.java`) & ViewBinders

- **Comprehensive Property Coverage**: As established in Clank MVC Principles, every mutable visual or behavioral attribute that can be represented as a discrete state must be captured as a property in `PropertyModel` rather than directly driven by View method calls.
- **Alphabetical Sorting**: Properties listed in `*Properties.java` files must be sorted alphabetically for easier lookup (both within field declarations and in `ALL_KEYS` / `ALL_UNIQUE_KEYS` arrays).
- **Semantic Grouping & Naming**: Properties listed in `*Properties.java` files must be grouped semantically by prefix (e.g. `BTN_ADD_VISIBLE`, `BTN_ADD_ENABLED`, `BTN_ADD_CALLBACK`) so alphabetical sorting naturally groups related properties together.
- **ViewBinder Order Consistency**: `ViewBinder` binding logic (`bind(...)` method's `if/else if` chain or dispatch logic) must follow the exact same order as `*Properties.java` for all new code.
- **Direct Reference Equality (`propertyKey == FooProperties.KEY_NAME`)**: In `ViewBinder.bind(...)` methods, always use direct reference equality (`propertyKey == FooProperties.BAR`) rather than `FooProperties.BAR.equals(propertyKey)` or `propertyKey.equals(...)`. Property keys are unique singleton instances, and equality is never overridden for them; calling `equals()` is unnecessary, incurs virtual method invocation overhead, and is inefficient on hot UI update paths.
- **Cross-Property Reads in `ViewBinder` & Null-Safety**: `PropertyModelChangeProcessor.create(...)` only binds properties present in `model.getAllSetProperties()` upon construction (though `ModelListAdapter` rebinds all keys when recycling views). However, if a `ViewBinder` branch reads *another* object property from the model (i.e. a property accessed across multiple branches of `ViewBinder`), that other property may still be unset (`null`) when the first property is bound—`ViewBinder` methods must either initialize such shared properties in `PropertyModel.Builder` or guard against `null`.
- **`@IntDef` Properties**:
  - Properties representing an `@IntDef` **MUST** use `WritableIntDefPropertyKey<T>` or `ReadableIntDefPropertyKey<T>` (typed with the `@IntDef` annotation interface) rather than generic `WritableIntPropertyKey` / `ReadableIntPropertyKey` for clarity, documentation, and compile-time safety.
  - Each `@IntDef` must have a dedicated 1:1 association with a specific property (no multi-purpose omnibus enums; see `@IntDef State Definitions & Naming`).
- **Prefer `ReadablePropertyKey`s**: Where applicable (such as fixed callbacks, listeners, immutable values, or delegates set only during model instantiation and never mutated afterward), `ReadablePropertyKey`s (`ReadableObjectPropertyKey`, `ReadableIntDefPropertyKey`, `ReadableBooleanPropertyKey`, etc.) should be preferred over `WritablePropertyKey`s.

### General Guidelines

- **Keep `AutocompleteController` Focused on Matching**: Do not add callsite-inferable or UI-specific helper logic to `AutocompleteController` or `AutocompleteControllerAndroid`. Keep them focused on autocomplete matching and derive callsite-specific properties (e.g., from `AutocompleteMatch` or `url.scheme`) at the callsite.
- **OmniboxResourceProvider Migration**: Do not add new static methods to `OmniboxResourceProvider`. The component is actively being migrated to instance methods to eliminate redundant client-side caching and prevent UI inconsistencies. Any new functionality must be added as an instance method and accessed through an `OmniboxResourceProvider` instance (typically supplied via `PropertyModel` or dependency injection).
- **OmniboxResourceProvider Single Instance**: Production code must use the single shared `OmniboxResourceProvider` owned by `LocationBarCoordinator` (plumbed through constructors, `initialize()`, or `PropertyModel`). Never construct additional ORP instances in production code. Test files may construct an ORP, but must create it once (e.g. a `mProvider` / `mResourceProvider` field set up in `@Before`) and reuse it, switching color schemes with `setBrandedColorScheme(...)` instead of constructing a new instance per scheme or per assertion. Each constructor call registers `ComponentCallbacks` on the context, so throwaway instances also leak callbacks.
- **OmniboxResourceProvider Caching**: Where possible, ORP instance methods should resolve resources through its `ResourceCache` (`mCache.getDimen/getColor/getColorAttr/getColorStateList/getDrawable/getString`) for faster retrieval. A value may only be cached if the existing reset logic guarantees it is re-evaluated when it can change:
  - `updateStateAndCache()` recreates the cache only when the **layout size bucket** (phone / tablet-narrow / tablet-wide / desktop), **locale**, **night mode**, **densityDpi**, or **fontScale** changes (Chrome activities handle `density`/`fontScale` config changes in-process, so these reach a live ORP). It does **not** reset on `setBrandedColorScheme()` alone, nor on orientation or screen width changes within the same bucket.
  - Cache entries are keyed by resource ID. Branch on mutable state (color scheme, incognito, feature flags) **before** the cache lookup to pick the resource ID, then cache by that ID (e.g. `getStatusSeparatorColor()`). Never cache a value computed from mutable state under a fixed key.
  - Do not cache resources whose value depends on configuration the reset logic does not track (e.g. `-land`/`-wNNNdp`/`-swNNNdp` qualifiers that do not align with the layout size buckets, or `IncognitoColors`/`MaterialColors` results that depend on the color scheme). Resolve those directly from `mContext`, or extend `updateStateAndCache()` to track the missing dimension first.
- **Listener & Observer Cleanup**: Always remove listeners and observers in the component's `destroy()` method to prevent memory leaks. Observe strict MVC boundaries during destruction: Coordinators and Mediators unregister observers from models, data providers, and child components; View click listeners and UI callback teardowns belong inside the View / `ViewBinder` lifecycle (e.g. `LocationBarLayout.destroy()`), not directly held or cleared in the Coordinator.
- **Destruction Propagation**: A parent component `X` **must** implement a `destroy()` method if any of the subcomponents it owns implements a `destroy()` method. The parent's `destroy()` method must clean up and invoke `destroy()` on all its children.
- **Input Session Lifecycle (`beginInput()` / `endInput()`)**:
  - Prefer `beginInput()` / `endInput()` terminology for Omnibox input-session lifecycle methods across mediators and collaborators.
  - While `beginInput()` and `endInput()` should be paired, a new `beginInput()` can still occasionally fire without a preceding `endInput()` for now. Per-session state resets should therefore also run in `beginInput()`, not solely in `endInput()`.
- **Try-With-Resources**:
  - In production code, always use `try`-with-resources blocks (or explicitly document why it cannot be used) whenever referencing a class that supports it (implements `AutoCloseable`, e.g. `TimingMetric`).
  - In test code, the use of `try`-with-resources is recommended but not required.
- **View Inflation**: Prefer using `AsyncViewInflation` where possible to keep the Main Thread free and reduce startup latency.
  - **Ban `GestureDetector` in Constructors**: Never instantiate `GestureDetector` (or `GestureDetectorCompat`) inside a `View` or component constructor. `GestureDetector` creates an internal `Handler` bound to the calling thread's `Looper`, which fails out-of-UI-thread inflation (`AsyncLayoutInflater`) and forces an on-UI-thread retry. Attach gesture detection at a later lifecycle stage instead (e.g. after the view is inflated in `onFinishInflate()`, or when attached to the window in `onAttachedToWindow()`).
- **Match Incognito Color Tokens to Night Mode (Not Day Mode)**: Incognito uses a fixed dark palette whose surface tokens correspond to **night mode**, not day mode. When a day/night color selector shifts tokens between `color/` and `color-night/` (e.g. `@color/interactable_chip_bg_color` using `?attr/colorSurfaceContainer` in day mode and `?attr/colorSurfaceContainerHigh` in night mode), the incognito equivalent must match the **night mode** token (`@color/gm3_baseline_surface_container_high_dark`), never the day mode token (`@color/gm3_baseline_surface_container_dark`). Conversely, when an incognito surface needs a higher-elevation token than day mode, ensure regular night mode also shifts to the matching token.
- **Imports**: Use `import` statements whenever possible instead of using fully qualified class names within the code.
- **Avoid Ambiguous `var`**: Avoid using `var` when the type is not obvious from immediately surrounding code.
- **Javadoc & Method Contracts**:
  - Keep Javadoc comments updated to reflect code changes. Javadoc must accurately capture what the method does and its proper contract (parameters, return values, side effects, and expectations).
  - When updating classes, always read the top-level class comment to catch any critical context, invariants, or restrictions (what is / what is not allowed).
- **Reuse & Pre-research**: Research relevant existing libraries, utilities, and methods before implementing something new. Follow existing patterns in the codebase when applicable.
- **Resource & Type Annotations**: Always annotate integer resource IDs and typed values with appropriate AndroidX annotations (e.g., `@ColorInt`, `@ColorRes`, `@DrawableRes`, `@StringRes`, `@Px`).
  - **Nullability Annotations**: Use `org.chromium.build.annotations.Nullable` (enforced by NullAway / JSpecify). Do not use `androidx.annotation.Nullable` or `javax.annotation.Nullable` in `@NullMarked` files (enforced by Checkstyle `WrongNullable`).
- **`@CheckResult` Annotation**:
  - Use `@CheckResult` (from `androidx.annotation.CheckResult`) to annotate results that, if thrown away or ignored, would result in a memory leak, resource leak, or failure to satisfy contract (e.g., "returns `true` if callback will be emitted").
  - At call sites, it is acceptable to skip/ignore the return value only if annotated with an explanatory comment (e.g., `// Attempt to retrieve actual icon if we have it, otherwise show fallback icon`).
- **Constants over Magic Numbers**: Do not create or use magic numbers directly in the code. Define and use descriptive constants instead.
- **Minimum Visibility**:
  - Visibility should always reflect the minimum visibility required to satisfy the purpose of a class or method; do not make things `public` by default.
  - Prefer `private`, package-private (no access modifier), and `protected`, in that order.
  - Package-private is preferred when visibility is required across classes in the package; if both package-private and `protected` satisfy the need, use package-private (reserve `protected` for when subclass access is required and package visibility does not suffice). Avoid adding `/* package */` comments, as package-private is simply the absence of a modifier in Java and arbitrary inline comments are not recognized by `google-java-format`.
- **Method Signatures & Parameter Comments**:
  - Avoid creating constructors or methods that accept too many boolean parameters, as this degrades readability.
  - **Boolean Parameter Annotations**: Call-site boolean literals (`true` / `false`) must be documented with a `/* paramName= */` comment unless the parameter's meaning is unmistakably clear from the method name (e.g., `setVisible(true)` is fine, but `open(view, /* animated= */ true)` is not).
  - **Repeated Plain-Old-Data (POD) Parameters**: Consecutive primitive / POD parameters (e.g., consecutive `int`, `long`, `float`, `boolean` literals) should be documented at call sites with `/* paramName= */` comments when their meaning or order is ambiguous (e.g., `MotionEvent.obtain(/* downTime= */ 0, /* eventTime= */ 0, /* action= */ ACTION_DOWN, /* x= */ 0, /* y= */ 0, /* metaState= */ 0)`).
  - **Avoid Redundant Annotations**:
    - Do **not** add `/* paramName= */` comments when an argument is passed from a variable already named like that parameter (e.g., `new Rect(l, t, r, b)` assuming `Rect` takes `(l, t, r, b)`, or `updateSize(width, height)`). It is completely fine (and preferred) to skip them.
    - Do **not** add comments for self-evident single-argument calls or setters (e.g., `setValue(/* value= */ value)` is completely unnecessary and discouraged).
    - Parameter comments are intended to clarify ambiguous literals and unclear expressions, not to duplicate variable names.
  - **ErrorProne `[ParameterName]` Strict Rule**: When using `/* paramName= */`, ErrorProne strictly verifies that `paramName` matches the exact formal parameter name in the method declaration (`[ParameterName]`). Checkstyle also strictly requires the `/* paramName= */` syntax (flagging comments without `=`). Always check the target method declaration to ensure the name matches; if the parameter name is unclear or misleading, rename the parameter in the method declaration rather than omitting `=`.
- **`@IntDef` State Definitions & Naming**:
  - **Unambiguous, Descriptive State Names**: The combination of the `@IntDef` name and its item constants must clearly communicate concrete domain states:
    - *Disallowed*: Pseudo-booleans (e.g. `TRUE` / `FALSE`), and generic numerical placeholders (e.g. `STATE_0` / `STATE_1` / `STATE_2`).
    - *Required*: Concrete, domain-specific state names (e.g. `LayoutMode.POPOVER` / `LayoutMode.EMBEDDED` / `LayoutMode.FLOATING`, or `SearchEngineUsed.UNSET` / `SearchEngineUsed.FIRST_PARTY` / `SearchEngineUsed.THIRD_PARTY`).
    - The full combination `IntDefName.ITEM_NAME` must clearly describe the state and be completely unambiguous in context.
  - **Dedicated 1:1 Association (No Multi-Purpose Omnibus Enums)**: One `@IntDef` must be associated with one specific property or domain concept. It must **not** be reused to describe disparate properties across different objects or components (e.g. a generic `@IntDef` with `UNKNOWN` / `PRESENT` / `GONE` cannot be used to describe view visibility, internet connectivity, and soft keyboard presence simultaneously). Each distinct property or concept must define its own dedicated, domain-specific `@IntDef` (or use standard platform definitions like Android `@Visibility`).
  - **Explicit Equality Checking (`==`) & Helper Methods**: Always explicitly test for **equality** (`state == State.VALUE`) rather than inequality (`state != State.OTHER`). Testing inequality (`!=`) assumes a binary domain and silently breaks when new valid or invalid states are introduced. If multiple states need to be tested across multiple places, devise a dedicated helper method rather than repeating composite conditions:
    ```java
    public static boolean isHubOrTabSearch(@PageClassification int pageClassification) {
        return pageClassification == PageClassification.ANDROID_HUB
                || pageClassification == PageClassification.ANDROID_TAB_SEARCH_OVERLAY;
    }
    ```
- **Avoid `@TriBool` for Invalid/Uninitialized States**:
  - Do not use `@TriBool` (or tri-state `@IntDef`s) when one of the states represents an invalid or uninitialized condition (e.g. "not initialized" or "unknown").
  - An invalid state must fail fast and lead directly to a crash (e.g. throwing an exception or assertion) rather than quietly propagating as a third value. If an `@IntDef` defines 3 states (e.g. `INVALID`, `UNINITIALIZED`, `INITIALIZED`), branching with binary assumptions leads to completely unpredictable outcomes:
    ```java
    if (state == Initialized) { do this }
    if (state != Initialized) { do that } // Matches both Uninitialized AND Invalid!
    if (state == Uninitialized) { do something else }
    if (state != Uninitialized) { now we have 4 bugs } // Matches both Initialized AND Invalid!
    ```
    When `state` is `INVALID`, both `!= Initialized` and `!= Uninitialized` evaluate to `true`. Every inequality check (`!=`) inadvertently conflates the invalid state with the opposite valid state or conflates multiple states, causing conflicting branch execution and unpredictable runtime behavior across callers.
  - If the intention is to clearly capture a valid state when an unset/uninitialized state is possible, prefer `@Nullable Boolean` paired with `Boolean.TRUE.equals(state)` or `Boolean.FALSE.equals(state)`. This pattern is safer because:
    - It requires explicitly naming the exact state being tested *for* (`Boolean.TRUE.equals(state)` only matches `Boolean.TRUE`, not `false` and not `null`).
    - Any failure to explicitly name the state (such as accidental unboxing `if (state)`) is non-idiomatic, caught by ErrorProne, and results in a fast crash (`NullPointerException`) indicating the state is invalid or uninitialized ("hey, this is incorrect").
- **Complexity & Early Returns**: Prefer early return statements over deeply nested conditional statements. Keep the cyclomatic complexity of methods low.
- **Prefer Switch Expressions (`return switch (...)` / `variable = switch (...)`)**:
  - Prefer modern Java `switch` expressions over verbose `if / else if` ladders or legacy statement `switch` blocks when mapping or resolving discrete `@IntDef`, `@LongDef`, `@StringDef`, or primitive/string values to a result (enums are banned in Chromium Java).
  - Using `return switch (key) { ... }` or assigning directly via `variable = switch (key) { ... }`:
    - Eliminates mutable temporary variables and repetitive branching boilerplate.
    - Eliminates fallthrough bugs (no `break` statements required) and enforces exhaustiveness at compile time.
    - Avoids heap allocation, primitive boxing, and `<clinit>` overhead compared to static lookup collections (e.g. `Map.of()`).
    - Substantially reduces cyclomatic complexity and visual nesting.
  - *Exemption for `ViewBinder.bind(...)`*: `PropertyKey` instances are static final object references rather than compile-time constants or enums, so Java syntax does not permit switching on them (`case FooProperties.BAR:` is a compiler error). `ViewBinder` dispatch must continue to use an `if / else if` chain with direct reference equality (`==`).
- **Method Length & Single Responsibility**:
  - The optimal size of a method is **<50 lines of code (LOC)**.
  - Methods longer than 50 LOC should be divided assuming they do more than one thing.
  - Methods longer than 80 lines of code are strongly discouraged.
  - Highlight this guideline only when encountering long methods during inspection or refactoring.
  - **Decomposition Pattern (Pipeline & Top-Down Orchestration)**:
    When dividing long multi-step methods (e.g. loading content, processing it, and updating a view):
    - **Top-Down Orchestration**: A high-level coordinator method should orchestrate the pipeline by invoking distinct stages in order (e.g. `d() { a(); b(); c(); }` where `a()` loads data, `b()` processes data, and `c()` updates the view/model). The coordinator may perform trivial tail operations (e.g. 1–2 lines setting a property on the model) directly without needing an artificial single-line helper. Sub-orchestrators for complex sub-phases are encouraged where appropriate.
    - **Workers Must Not Pull Upstream Dependencies**: Downstream worker methods (e.g. formatters, processors, or updaters like `c()`) must receive required data as explicit parameters rather than calling upstream loaders/processors themselves (i.e. `c()` must not call `a()` or `b()`). Letting workers call upstream stages inverts control, hides heavy I/O or compute side effects behind innocent-sounding worker names, and violates the Single Level of Abstraction Principle (SLAP).
    - **Testability Benefits (Unit vs. Integration)**: Decomposing strictly into pure workers and top-down coordinators enables clean test separation:
      - Worker methods (`a()`, `b()`, `c()`) can be unit tested in isolation as focused, deterministic units with zero mocks, minimal fixtures, and no UI overhead.
      - The coordinator (`d()`) can be tested via unit or integration tests focusing strictly on sequencing, branching, and interaction boundaries.
  - **Empirical Codebase Distribution**:
    Across production Omnibox Java code, method length naturally adheres to this ceiling:
    - $\le$ 30 LOC: ~95.2%
    - 31–50 LOC: ~2.8%
    - 51–80 LOC: ~1.4%
    - \> 80 LOC: ~0.6%
    Over 98% of production methods naturally sit at $\le$ 50 LOC.
  - **Permitted Exceptions in the 50–80 LOC Range (False Positives)**:
    Certain structural patterns may exceed 50 LOC without violating single responsibility or introducing high cognitive load. These are permitted provided they satisfy specific criteria:
    1. **Flat `ViewBinder.bind(...)` Dispatch Chains**:
       - *Permitted*: An `if / else if` chain routing model properties to view setters in alphabetical order using direct reference equality (`propertyKey == FooProperties.KEY`), where each branch consists of a concise 1-to-2 line call on the view.
       - *Justification*: Method length is purely a linear function of property count in the model. Fragmenting a pure router into artificial sub-binders breaks alphabetical ordering, disrupts searchability, and introduces indirection without reducing complexity.
       - *Constraint*: Multi-line view manipulation logic, animations, or view hierarchy adjustments must *not* be inlined inside `bind()` branches; they must be extracted to private helper methods.
    2. **Pure Lookup / Mapping Switch Statements & Expressions**:
       - *Permitted*: Linear `switch` statements or expressions mapping an `@IntDef` (e.g. `@PageClassification`), `@StringDef`, or primitive value to a resource ID, constant, or histogram name (e.g. `getFallbackIconFromIconType()`).
       - *Best Practice*: Prefer switch expressions (`return switch (...)` or `variable = switch (...)`) with arrow syntax (`case X -> Y;`) over legacy statement switches or chained `if / else if` blocks to minimize visual line count and eliminate intermediate mutable variables.
       - *Justification*: Cyclomatic complexity per branch is 1 with zero state mutation or side effects; splitting into sub-switches obscures the lookup table without architectural benefit.
    3. **Android View Constructors Parsing Attributes**:
       - *Permitted*: Custom view constructors reading styling from `AttributeSet` / `TypedArray` (e.g. `obtainStyledAttributes()`) and initializing default drawables, colors, or paddings.
       - *Justification*: Sequential extraction of XML attributes followed by `recycle()` is standard Android idiom and tightly scoped to view instantiation.
- **Isolating Repetitive Statements**:
  - Non-trivial repetitive statements (encompassing at least 2 operations, e.g., `a && b || c`, or `a == x && b == y && c == z`) used more than 2 times in a file should be isolated to helper methods and reused.
  - If used across multiple files, isolate them to an appropriate separate utility/helper file so that everyone uses the same logic.
- **Avoid `instanceof` Checks**: Avoid using `instanceof` and explicit downcasting. `instanceof` is typically a code smell indicating that concrete implementation details are being shoehorned into code that should be properly abstracted. Prefer polymorphism, interface contracts, or delegating behavior directly to the class hierarchy rather than type-checking and branching on concrete types.
- **Nested Classes Isolation**: Large nested or inner classes ($\ge$ 100 LOC) should be isolated to a separate file.
- **Thread Synchronization & Atomic Primitives**: Prefer atomic primitives over locks when sharing basic information across threads (e.g. `AtomicBoolean` rather than `Object sLock` + `Boolean mMember`).
- **Placement**: Ensure logic is implemented in the correct architectural location as early as possible in the flow.
- **OmniboxUrlUtils for NTP Evaluation**: In Omnibox and LocationBar UI logic, always use `OmniboxUrlUtils.isNtpUrl(url)` rather than calling `UrlUtilities.isNtpUrl(url)` directly. This ensures consistent handling of transient empty/invalid URLs occurring during new tab or new window creation before navigation commits (see crbug.com/553118979), preventing UI flickers (such as showing a globe icon instead of the search engine logo) and enabling early cursor focus.
- **JNI Type Conversions (`@JniType`) & Safe Native Pointers (`JniTypeToken`, `JniUniquePtr`)**:
  - Rely on `@JniType` when declaring native methods to avoid manually converting types.
  - If a conversion doesn't exist and is used more than 3 times already, the conversion should be added and existing call sites should be updated.
  - **Strongly Prefer `JniTypeToken` & `JniUniquePtr` Over Raw `long` Pointers**:
    - Never pass or store raw `long` native addresses (`reinterpret_cast<intptr_t>(ptr)`) or write manual `delete this` / `delete ptr` in native `Destroy` methods when Java owns a C++ peer.
    - Define a type token extending `org.jni_zero.JniTypeToken` annotated with `@JniType("::namespace::NativeClass")` to associate the Java token with the C++ class at compile time.
    - Use `JniUniquePtr<NativeClassToken>` (`jni_zero::JniUniquePtr<NativeClass>` in C++, constructed via `jni_zero::MakeUnique<NativeClass>(...)`) when Java owns the native object. Call `mNative.destroy()` in Java's `destroy()` method—this automatically invokes the C++ destructor, eliminating manual `delete` in native code, providing compile-time type safety, use-after-free protection, and automatic `LifetimeAssert` leak detection.
    - Declare `@NativeMethods` parameters accepting the pointer as `JniPtr<NativeClassToken> self` (which dispatches directly to C++ member functions without needing a boilerplate `Destroy(JNIEnv*)` method). Use `JniRawPtr<NativeClassToken>` (`jni_zero::MakeRaw(ptr)`) when C++ owns the object and Java only borrows a long-lived reference (`mNative.release()`).
    - **Lifecycle Scope & `LifetimeAssert` (`Activity`/UI vs `ProfileKeyedMap`)**:
      - `JniUniquePtr` registers a `LifetimeAssert` (`safeToGc = false`) whenever `BuildConfig.ENABLE_ASSERTS` is true (debug and `dcheck_always_on` builds). Consequences: (a) a `JniUniquePtr` that is garbage-collected without `destroy()` throws `LifetimeAssertException`, regardless of scope; (b) in instrumentation tests (`chrome_public_test_apk`), `BaseJUnit4ClassRunner.onAfterTestClass()` (and, for `@Batch(Batch.UNIT_TESTS)` classes, `performExtraAssertions()` after every test method) calls `LifetimeAssert.assertAllInstancesDestroyedForTesting()`, failing on any instance not yet destroyed.
      - **`ProfileKeyedMap` entries**: `ProfileKeyedMap.getForProfile()` wraps factory invocations in `LifetimeAssert.scopedDisable(...)` when a destroy action is registered (e.g. `ProfileKeyedMap.createMapOfDestroyables()`), so `ProfileKeyedMap`-owned services such as `SearchEngineService` can safely use `JniUniquePtr` without failing batched instrumentation tests.
      - **Other process- or Profile-scoped singletons** created outside `ProfileKeyedMap` that outlive tests must wrap creation in `LifetimeAssert.scopedDisable("...")` (only when cleanup is guaranteed on teardown, or for process-lifetime singletons that live until process exit).
- **Time Measurement (`TimeUtils` over `SystemClock`)**: Prefer `TimeUtils` (`org.chromium.base.TimeUtils`, e.g. `TimeUtils.uptimeMillis()`, `TimeUtils.elapsedRealtimeMillis()`) over `SystemClock` or `System.currentTimeMillis()`. `TimeUtils` provides a unified, mockable clock in tests via `FakeTimeTestRule` and eliminates wall-clock flakiness.
- **Static Test Overrides (`ResettersForTesting`)**: Any static variable (`sVariableName`) that provides a `setVariableNameForTesting(...)` method must register a resetter inside the setter:
  ```java
  ResettersForTesting.register(() -> sVariableName = defaultValue);
  ```
  This ensures test overrides do not bleed over into subsequent tests. Resetting static overrides in an `@After` block is strictly prohibited.
- **Class Member Ordering**: Group all `static final` constants, static fields, and instance member fields at the very top of the class definition (never interspersed between methods or placed at the bottom of the file). In test classes, place `@Rule`s, fields, and `@Before`/`@After` lifecycle methods at the top of the class before any `@Test` methods, and collocate private helper methods together.
- **Remove Orphaned Callee Methods & Unused `.grdp` Strings When Deleting Code**: Whenever code is deleted, check all methods called from the deleted code; if any callee has no remaining production callers (even if still referenced in unit tests), remove the dead method and its test references in the same CL. Similarly, when removing the last Java/XML reference to an `R.string.*` resource in `components/omnibox_strings.grdp`, remove the `IDS_*` entry in the same CL so `chrome_public_apk__lint` does not fail with `[UnusedResources]`.
- **Prefer Concrete Generic Types Over Unbounded Wildcards (`<?>`)**: Declare fields and suppliers with concrete type parameters (e.g. `SettableMonotonicObservableSupplier<AiModeButtonUiConfig>`) rather than unbounded wildcards (`<?>`).

## Feature Flags

When introducing or modifying Omnibox feature flags:

- **C++ Definitions**:
  - Declare the feature in `components/omnibox/common/omnibox_features.h` (`BASE_DECLARE_FEATURE(kOmniboxFoo);`).
  - Define the feature in `components/omnibox/common/omnibox_features.cc` (`BASE_FEATURE(kOmniboxFoo, DISABLED);`).
  - Expose it to Java by adding `&kOmniboxFoo` to `kFeaturesExposedToJava` in `components/omnibox/common/omnibox_features.cc`. This automatically generates `OmniboxFeatureList.OMNIBOX_FOO`.
- **Java Wrapper**:
  - In `components/omnibox/common/android/java/src/org/chromium/components/omnibox/OmniboxFeatures.java`, define a `CachedFlag` via `newFlag(OmniboxFeatureList.OMNIBOX_FOO, FeatureState.DISABLED)`.
  - Expose a public accessor `isFooEnabled()`, and if needed for Robolectric unit tests, a `@Nullable Boolean` test override setter (`setFooForTesting(@Nullable Boolean)`), registering `ResettersForTesting.register(() -> sFooForTesting = null)` inside the setter.
- **chrome://flags Exposure**:
  - Add name and description constants to `chrome/browser/flag_descriptions.h` (`kOmniboxFooName`, `kOmniboxFooDescription`).
  - Add the entry under `#if BUILDFLAG(IS_ANDROID)` in `chrome/browser/about_flags.cc` using `FEATURE_VALUE_TYPE(omnibox::kOmniboxFoo)`.

## Testing

- **Test File Registration**: When creating a new unit test file (e.g. `FooUnitTest.java`), always register it in `chrome/browser/ui/android/omnibox/BUILD.gn` under the `robolectric_tests` `sources` list so `an -t` and GN correctly resolve the build target.
- **Naming Conventions**:
  - Unit test files must be named `*UnitTest.java` (e.g., `AutocompleteMediatorUnitTest`) to clearly distinguish them from integration/instrumentation/render tests.
  - UI unit tests (unit tests that run on device) must be named `*UiTest.java` (e.g., `StatusViewUiTest`).
  - **Omit `ForTesting` Suffixes on Test-Only Support Classes & Helpers**: Helper classes, inner subclasses, and methods defined inside test files (`*Test.java`, `*UnitTest.java`) are already in test-only scope and do not need `ForTesting` suffixes (e.g. use `TestLayout` instead of `LayoutForTesting`). Reserve `*ForTesting` strictly for production classes exposing hooks to tests.
- **Rely on `OmniboxTestUtils` in Integration Tests**:
  - Integration and on-device instrumentation tests (`*Test.java`) should rely on `OmniboxTestUtils` instead of inventing equivalent logic locally.
  - Reusable omnibox-oriented helper functions, assertions, and interaction routines should be contributed directly to `OmniboxTestUtils` (`org.chromium.chrome.test.util.OmniboxTestUtils`) to foster consistency and prevent helper proliferation.
- **Drop `@Config(manifest = Config.NONE)`**: Do not include `@Config(manifest = Config.NONE)` (or `@Config(manifest = NONE)`).
  - Omnibox unit tests are executed under `chrome_junit_tests`, which compiles Chrome's Android resources and merged manifest into a `resource_apk` archive (`chrome_junit_tests.robo.ap_`), supplied to Robolectric via `android_resource_apk` in `test_config.properties`.
  - When `android_resource_apk` is present, Robolectric's build-system loader (`DefaultManifestFactory`) loads the manifest directly from the `resource_apk` and **explicitly ignores** `@Config(manifest = ...)` annotations.
  - For resource-free suites (e.g. `base_junit_tests`), `manifest = --none` is injected globally into `robolectric.properties` by `local_machine_junit_test_run.py`.
  - In all scenarios, class-level `@Config(manifest = ...)` annotations are completely redundant no-ops and should be omitted from new tests and dropped from existing tests.
- **Avoid Test Size Annotations in Unit Tests**: Do not annotate unit tests (`*UnitTest.java`) with size annotations such as `@SmallTest`, `@MediumTest`, or `@LargeTest`. These annotations are only relevant for on-device instrumentation tests (`*Test.java`) where the runner uses them to enforce timeouts and shard batches. In host-based Robolectric unit tests, they have no effect, carry no meaning, and are purely redundant boilerplate.
- **`@DisableIf.Device` & `@Restriction(DeviceFormFactor.*)` Runner Compatibility**: `@DisableIf.Device(DeviceFormFactor.DESKTOP)` and `@Restriction(DeviceFormFactor.DESKTOP)` are only supported on tests running under `ChromeJUnit4ClassRunner` / `ChromeJUnit4RunnerDelegate` (which install `UiDisableIfSkipCheck` and `UiRestriction`). Using them on a test running under `BaseJUnit4RunnerDelegate` or `BaseJUnit4ClassRunner` throws an `UnsupportedOperationException` at runtime.
- **Test Length**: Unit tests should be kept concise.
  - The *target* size of a test function is **<30 lines of code (LOC)** (ideal: **10 ± 5 lines of code**).
  - Test cases longer than **30 lines of code** are strongly discouraged.
- **Isolating Setup Logic**: Isolate complex initialization and mock configurations inside helper methods or `@Before` setup blocks. The test method itself should focus solely on setting up the specific scenario, triggering the target behavior, and asserting the expected outcomes in a few clear lines.
- **Consolidating Tests with Heavy Setup**: When the execution runtime of a setup phase is heavy (e.g. expensive layout inflation, complex state graphs, or framework bootstrapping that dominates test run time), consider consolidating tests that share the exact same setup where it makes sense. Instead of executing the heavy setup repeatedly across multiple tests merely to assert different facets of the resulting state:
  ```java
  // Consolidate when running the same heavy setup repeatedly incurs significant runtime overhead:
  testAAndBCombined() {
    heavySetupHelper();
    assertTrue(someResult);
    assertFalse(someOtherResult());
  }
  ```
  Common setup logic must still be isolated in a helper method or `@Before` block rather than duplicated inline, keeping the test body concise and strictly within the `<30 LOC` target.
- **Batching On-Device Tests (`@Batch(Batch.PER_CLASS)`)**: On-device suites default to one full browser restart per test case, which dominates their runtime. Every new `*Test.java` / `*UiTest.java` suite should declare `@Batch(Batch.PER_CLASS)` unless a concrete, documented obstacle exists. When batching an existing suite, audit these recurring hazards:
  - **Per-test `EmbeddedTestServer`**: a server created in `@Before` and destroyed in `@After` gets a new port every test. Anything that captured a URL in process-wide state (most notably a search engine registered with `TemplateUrlService`) is then left pointing at a dead port. Declare `EmbeddedTestServerRule` as a `@ClassRule` by default:
    - Do not hand-roll the equivalent with `@BeforeClass`/`@AfterClass`. `EmbeddedTestServer` registers `stopAndDestroyServer` with `ResettersForTesting`, which fires after *every* test method, so a manually started server is dead from the second test onwards. The opt-out (`mDisableResetterForTesting`) is package private to `org.chromium.net.test` and only `EmbeddedTestServerRule` can set it.
    - The rule is lazy: the server is created on the first `getServer()` call, so class scope costs nothing for tests that never touch it.
    - Keep it a per-test `@Rule` only when the class genuinely needs it: per-test server configuration (`setServerPort`, `setServerUsesHttps`, `setCertificateType` all assert the server has not been created yet), or per-test server-side state (custom request handlers and `addDefaultHandlers` accumulate, request counters, tests that stop the server deliberately).
  - **Profile-scoped state**: the `Profile` and its `TemplateUrlService` outlive the batch. Register test search engines once per process and only re-apply the selection (`setSearchEngine`) per test. Detect the already-registered case by querying the service (`getTemplateUrlForKeyword(keyword) != null`) rather than by tracking a static boolean, so the guard cannot drift out of sync with the real state. Note `addSearchEngine` returns `false` on a duplicate keyword instead of throwing, so assert its result.
  - **Static production state**: statics owned by production code (e.g. `GeolocationHeader`'s priming flag) are not reset by the activity teardown. Reset them in `@Before` via a `resetStateForTesting()` style hook — never in `@After`, which may be skipped when a test throws.
  - **Missing `ResettersForTesting`**: a `setFooForTesting(...)` without a registered resetter silently leaks into the next test in the batch. Fix the setter rather than working around it in the test.
  - **`@RequiresRestart` is a no-op without `@Batch`**: it only overrides a class-level `@Batch` for a single method. Finding it on an unbatched class is a strong hint the class was meant to be batched.
  - **Render tests are batchable**: `ChromeRenderTestRule`, night mode `@ClassParameter`s and even `FreshCtaTransitTestRule` all work under `Batch.PER_CLASS` (see `ReaderModeBottomSheetRenderTest`). A fresh activity per test is still required when night mode varies per parameter; batching saves the process restart, not the activity launch.
  - **Verifying**: the run is batched when the emitted logcat file name contains `_batch_shard0_` and a single logcat covers the whole suite.
- **Remove Redundant and Zombie Tests**: Redundant and zombie tests need to be removed.
- **Use `@UiThreadTest` over `runOnUiThreadBlocking()`**:
  - Tests that wrap their entire logic with `runOnUiThreadBlocking()` should be rewritten as `@UiThreadTest`.
  - Wrapping whole test bodies in `runOnUiThreadBlocking()` introduces gratuitous lambda nesting, obscures failure stack traces, and incurs unnecessary thread-hopping overhead. Annotate the test method directly with `@UiThreadTest` (from `androidx.test.annotation.UiThreadTest`) instead.
- **Use `TimeUtils` over `SystemClock`**:
  - Unit tests must use `TimeUtils` (`org.chromium.base.TimeUtils`) and avoid using `SystemClock`.
  - Using `TimeUtils` makes the clock properly mockable (e.g. via `FakeTimeTestRule`), allowing tests to advance time deterministically and run without any unnecessary `Thread.sleep()` statements or real-time delays.
- **Static Test Overrides & `ResettersForTesting` (No `@After` Resets)**:
  - ANY static variable (`sVariableName`) that has a `setVariableNameForTesting(...)` method **must** add `ResettersForTesting.register(() -> sVariableName = defaultValue)` inside the setter so that the override does not bleed over to subsequent tests.
  - It is **not permitted** to reset the value in an `@After` section, because if a test throws an exception, `@After` may not get executed, resulting in cross-test state leakage.
- **Strict Mockito Stubs**: All new tests **must** (and existing tests ideally **should**) use strict Mockito stubbing to prevent aggregating dead stubbed code:
  ```java
  @Rule
  public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
  ```
- **Lenient Stubbing (`lenient()`)**:
  - `lenient()` calls should be used in `@Before` / `@BeforeClass` (or shared setup helpers) to configure commonly used mocks.
  - `lenient()` calls are **not allowed** inside `@Test` methods.
  - `lenient()` should be used sparingly—only to address mock calls that are commonly executed and impact a significant number of test cases.
- **Do Not Mock Data Classes, `View`, `Activity`, or `Context`**:
  - Data classes, value objects, and state containers should not be mocked. Construct and pass real instances instead.
  - Above all, `AutocompleteInput` **must not be mocked**—always instantiate and use real `AutocompleteInput` objects.
  - Do not mock or spy Android `View` subclasses, `Activity`, or `Context` in unit tests (use `ApplicationProvider.getApplicationContext()` or `Robolectric.buildActivity(Activity.class).setup().get()` instead). When testing behavior that depends on rendered layout geometry or `final` framework methods (e.g. `TextView#getLayout()`, hit-testing, or multi-line wrapping), write an on-device/emulator UI test (`*UiTest.java`) rather than injecting fake layouts or reflection in Robolectric.
- **Mockito Spies Discouraged (`@Spy` / `spy()`)**:
  - Mockito spies should be used rarely. While not banned, they are strongly discouraged: interacting with partially stubbed live code runs real methods and constructors, creating a substantial risk of unintended state mutation and subtle side effects.
  - When a spy is genuinely necessary, the explicit reason for using a spy **must be properly captured in a comment** at the declaration site explaining why a real object, fake, or standard mock is insufficient.
- **Mocking and Spying with Annotations**:
  - Declare mocks (`@Mock`), spies (`@Spy`), and argument captors (`@Captor`) as class fields using Mockito annotations.
  - Direct runtime calls to `mock()` and `spy()` (as well as `ArgumentCaptor.forClass(...)`) are banned / highly discouraged due to proxy creation overhead, invocation recording, and GC pressure. `@Mock` and `@Spy` field annotations initialized once by `MockitoRule` are preferred instead.
  - Prefer plain Java fakes/stubs (implementing interfaces directly) or lightweight real objects over mocks where feasible.
- **Annotation Placement**: Field-level test annotations (`@Rule`, `@Mock`, `@Spy`, `@Captor`) must precede access modifiers (e.g., `@Mock private Foo mFoo;`). `@Rule` fields must be declared `public final`.
- **Keep Tests Fast & Unwelcome Test Patterns**:
  Heavy Mockito constructs and framework-level reflection introduce measurable execution overhead, high GC pressure, and bytecode transformation penalties. Require cautious and rare adoption of these patterns to keep tests fast:
  - **`mockStatic(...)` and `mockConstruction(...)` (Unwelcome)**:
    - *Problem*: Forces the ByteBuddy agent to dynamically re-instrument loaded classes in memory, requiring global locking, thread-local state tracking, and expensive cleanup.
    - *Alternative*: Refactor code to use dependency injection (passing instances, factories, or `Supplier`s) rather than invoking static methods or un-injected constructors.
  - **`verifyNoMoreInteractions(...)` and `inOrder(...)` (Unwelcome)**:
    - *Problem*:
      - *Performance*: Scans and walks the entire invocation log across all mock instances to reconstruct chronological call sequences.
      - *Pitfall*: `inOrder.verify(...)` does not verify whether an in-order action happened as a result of the immediate preceding test step or was triggered earlier by something else (e.g. during initial setup). See [`ActionButtonViewUnitTest.java#showOnlyFocusButton_selected`](https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/android/omnibox/java/src/org/chromium/chrome/browser/omnibox/suggestions/base/ActionButtonViewUnitTest.java;l=68-80;drc=ad765941be2ebfb09c8a0014c89b6d063f863cfa) as a textbook example of this issue.
    - *Alternative*: Prefer state verification (checking output models or property values) or direct, targeted `verify(...)` calls on critical interfaces. The recommended approach is:
      - `verify(mock).method(argument);` (implies `times(1)`)
      - `verify(mock).method(any());` (implies `times(1)`)
      - Avoid bundling explicit `/* times(1) */` / `times(1)` parameters since single invocation is already the default. If verifying actions across distinct test phases, isolate step boundaries using `clearInvocations(mock)`.
  - **`reset(mock)` (Unwelcome)**:
    - *Problem*: Reconstructs internal Mockito handler state, wipes configured stubs, defeats JIT optimizations, and can leak state across test runs.
    - *Alternative*: Use `clearInvocations(mock)` if you only need to discard recorded interactions without resetting stubs, rely on standard `@Mock` field lifecycle re-initialization by `MockitoRule` between test runs, or instantiate fresh fakes/lightweight real objects in `@Before`.
  - **Java Reflection (`setAccessible(true)` / `ReflectionTestUtils`) (Unwelcome)**:
    - *Problem*: Bypasses encapsulation, breaks JIT escape analysis and method inlining, and produces fragile tests.
    - *Alternative*: Interact with the class under test through existing public contracts or via its `PropertyModel` (the primary intended interface in Clank MVC). If internal state access is unavoidable, provide package-private `@VisibleForTesting` accessors or `getFooForTesting()` / `setFooForTesting()` methods. (Note: methods with a `ForTesting` suffix must **never** be annotated with `@VisibleForTesting`, as this triggers Checkstyle `VisibleForTestingForTesting`. Any static setter must register a resetter with `ResettersForTesting.register(...)`.)
  - **`Thread.sleep(...)` / Wall-Clock Waiting (Unwelcome)**:
    - *Problem*: Causes slow, flaky, and non-deterministic tests dependent on host CPU scheduling and execution speed.
    - *Alternative*: Use `TimeUtils` and `FakeTimeTestRule` to advance simulated time deterministically without sleeping.

