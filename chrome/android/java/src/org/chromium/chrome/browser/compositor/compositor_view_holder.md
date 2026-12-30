# CompositorViewHolder

`CompositorViewHolder` is a `FrameLayout` that wraps `CompositorView` so it can
intercept `ViewGroup` input events, coordinates `LayoutManagerImpl`, and
delegates subsystems to package-private `final` collaborators in this
directory.

- For the directory index, see [AGENTS.md](AGENTS.md).
- When changing Split View behavior, also read the
  [Split View rules](/chrome/browser/ui/android/split_view/AGENTS.md). Consult
  the [Split View README](/chrome/browser/ui/android/split_view/README.md) as
  needed for design and rollout details.

## Architecture

### Visible tabs and current tab

`CompositorViewHolder` shows one or two tabs (single-tab mode or Split View).
It always owns two `ForegroundTabHolder` instances in `mForegroundTabHolders`,
where each holder keeps the state of one visible tab:

- In single-tab mode, the first holder contains the visible tab and the second
  holder has no tab.
- In Split View, both holders contain the visible tabs in pane order.

The tab model's current tab from `getCurrentTab()` is not always held by
`mForegroundTabHolders`:

- The current tab changes before `setTab()` updates the first
  `ForegroundTabHolder`.
- Actor Picture-in-Picture (PiP) detaches the current tab with
  `overrideTab(null)`. No tab is shown then, and the tab renders offscreen at
  its own size.

### Collaborators

All collaborators below are package-private `final` classes owned by
`CompositorViewHolder` unless noted otherwise. See each class's Javadoc for
internal details and lifecycle specifics.

| Collaborator | Responsibility |
| :--- | :--- |
| `CompositorAdjusterForBrowserControls` | Adjusts foreground content views and viewport insets for browser controls, and observes browser controls changes. |
| `CompositorAdjusterForSideUi` | Adjusts foreground content offsets and viewport insets for Side UI, and observes Side UI changes. |
| `CompositorBufferSwapCallbackTracker` | Tracks callbacks waiting on compositor layout, frame acknowledgment, and buffer swap. |
| `CompositorDragAndDropHandler` | Handles drag-and-drop dispatch bookkeeping (offsets and detached-source `ACTION_DRAG_ENDED` delivery) and drop URI permissions. |
| `CompositorFocusController` and `CompositorAccessibilityProvider` | Manages Android accessibility and keyboard focus for virtual views on the compositor canvas. `CompositorFocusController` owns `CompositorAccessibilityProvider`, which exposes the virtual view hierarchy. |
| `CompositorFullscreenTracker` | Tracks fullscreen state and notifies `CompositorViewHolder` when it changes. |
| `CompositorTempBackgroundRemover` | Removes the temporary startup background on `CompositorView` after the first composited frame, with a fallback timeout. |
| `CompositorVirtualKeyboardHandler` | Manages window-level deferred `WebContents` height-inset state (`WebContentsHeightInsetState`), tracks IME insets animations, clamps `WebContents` heights using per-tab `VirtualKeyboardState` (updating it on size and inset changes), and dispatches `OVERLAYS_CONTENT` JavaScript `geometrychange` events. |
| `ForegroundTabHolder` | Holds per-visible-tab state and the single `TabObserver` for its tab, forwarding events to `ForegroundTabHolder.Listener`. |
| `VirtualKeyboardState` | Owned by `ForegroundTabHolder`. Holds per-tab virtual keyboard state: stable `WebContents` heights and whether the last overlay rectangle sent to the page was empty. |

### What stays in `CompositorViewHolder`

- **`CompositorView` and `LayoutManagerImpl` coordination:** Child-view setup,
  foreground tab coordination, and lifecycle orchestration across the
  collaborators above.
- **Direct `ViewGroup` input-event handling:** Interception and dispatch stay
  in `CompositorViewHolder`.
- **Window-level virtual keyboard mode and inset tracker:**
  `mVirtualKeyboardMode`, `mApplicationBottomInsetSupplier`, and
  `handleWindowInsetChanged()` stay together because the window has one virtual
  keyboard and its insets are computed for one mode. Keeping them in one class
  prevents drift.
- **Viewport-size fields:** Reusable `mTempVisibleDisplayFrame` and
  `mTempViewportSize` stay as fields to avoid allocations on per-frame paths.
  `mLastNonPipViewportSize` stores the last non-empty viewport size outside PiP
  mode, exposed by `getLastNonPipViewportSize()`.

## Rules

### Visible tabs versus current tab

- Act on visible tabs through the `mForegroundTabHolders` array to size,
  position, show, or hide tab content. The `updateWebContentsSize()` method
  sizes every visible tab. While no tab is visible, you MUST NOT fall back to
  `getCurrentTab()`.
- Loop over `mForegroundTabHolders` even when you need only one visible tab,
  such as the current tab. Keep `mForegroundTabHolders` as an array rather than
  a `List` so hot input-event loops avoid iterator allocations. You MUST NOT
  call `getFirstForegroundTabHolder()` or directly index element `0` (such as
  `mForegroundTabHolders[0]`) in new code. Existing occurrences are legacy
  single-tab code being migrated.
- Call `getCurrentTab()` only when the operation targets the current tab
  specifically, such as moving focus to it, and explain why in a comment. NEVER
  use `getCurrentTab()` for behavior that must apply to every visible tab.

### Where to put state and logic

- Keep `CompositorViewHolder` limited to its direct responsibilities (see
  **What stays in `CompositorViewHolder`** above). You MUST NOT add new state
  or logic to `CompositorViewHolder` if it belongs in an existing collaborator
  or can be cleanly encapsulated in a new, cohesive collaborator. You MUST NOT
  extract thin wrappers that only forward `ViewGroup` calls.
- Put state scoped to one visible tab in `ForegroundTabHolder`, not in
  `CompositorViewHolder` or a window-level collaborator. Because a
  `ForegroundTabHolder` outlives its tab, reset any state that must not carry
  over inside `ForegroundTabHolder#setTab()`.
- Put per-tab virtual keyboard state in `VirtualKeyboardState` (owned by
  `ForegroundTabHolder`), not in `CompositorViewHolder` or
  `CompositorVirtualKeyboardHandler`.
- Change `mVirtualKeyboardMode` only through
  `CompositorViewHolder#updateVirtualKeyboardMode()` so it stays in sync with
  `mApplicationBottomInsetSupplier`.
- Prefer local variables over new reusable `mTemp*` fields. Add a reusable
  field only on hot paths (such as per-frame layout or input dispatch) where
  allocations matter.

### Collaborator and observer boundaries

- Keep `CompositorViewHolder` collaborators package-private and `final`.
  Decouple them from `CompositorViewHolder` through nested delegate or listener
  interfaces or suppliers rather than passing a `CompositorViewHolder`-typed
  reference. Passing `this` as a narrow type (such as `View`, `ViewGroup`,
  `LayoutManagerHost`, or `ViewGroup.OnHierarchyChangeListener`) is allowed.
- Put new external observer implementations in private inner classes of the
  owning collaborator. You MUST NOT add new observer interfaces to
  `CompositorViewHolder`'s `implements` list.
- Add new `TabObserver` callbacks for visible tabs to `ForegroundTabHolder`,
  and expose a method on `ForegroundTabHolder.Listener` if
  `CompositorViewHolder` must react. NEVER add a second `TabObserver`.
- Clean up any collaborator that registers observers or listeners, posts
  delayed callbacks, or holds permissions in `CompositorViewHolder#shutDown()`
  (or in `onDetachedFromWindow()` for view-attached accessibility delegates).
- When you add, remove, or rename a package-private collaborator, update the
  **Collaborators** table above.
