# Compositor (`chrome/android/java/.../browser/compositor`)

## `CompositorViewHolder`: visible tab(s) vs. current tab

`CompositorViewHolder` shows one or two tabs, for single-tab mode or Split View.
It always owns two `ForegroundTabHolder`s (stored in `mForegroundTabHolders`, a
`ForegroundTabHolder[]`), where each holder keeps the state of a visible tab.

- For single-tab mode, the first holder contains the visible tab and the second
  one contains no tab.
- For Split View, both holders contain the visible tabs, which are arranged in
  their pane order.

The tab model's current tab, from `getCurrentTab()`, is not always held by the
`ForegroundTabHolder`s:

- The current tab changes before `setTab()` updates the first
  `ForegroundTabHolder`.
- Actor PiP detaches the current tab with `overrideTab(null)`. No tab is shown
  then, and the tab is rendered offscreen at its own size.

Rules for new code:

- To size, position, show or hide tab content, act on the visible tab(s). Use
  the `ForegroundTabHolder`s in `mForegroundTabHolders` to reach them.
  `updateWebContentsSize()` sizes every visible tab. While no tab is visible, do
  not update the current tab instead.
- Loop over `mForegroundTabHolders`. Do this also when the code needs only one
  visible tab, for example the current tab: look for that tab in the loop.
  `getFirstForegroundTabHolder()` is for existing code that handles only one
  visible tab. Do not call it in new code.
- Call `getCurrentTab()` only when the code is about the current tab
  specifically, such as moving focus to it. Do not use it for anything that must
  apply to every visible tab. Say why in a comment.
- Put state that belongs to one visible tab in `ForegroundTabHolder`, not in a
  new field of `CompositorViewHolder`. Split View needs that state once per
  visible tab.
- A `ForegroundTabHolder` outlives its tab. If state in it must not carry over
  to the next tab, reset it in `ForegroundTabHolder#setTab()`.
- The window has one virtual keyboard, and its insets are computed for one
  virtual keyboard mode. So the mode belongs to the window. Keep it in
  `CompositorViewHolder`, and change it only with
  `CompositorViewHolder#updateVirtualKeyboardMode()`.
- Virtual keyboard state that differs between visible tabs, such as the stable
  WebContents heights, is per tab. Keep it in `VirtualKeyboardState`, which
  `ForegroundTabHolder` owns, not in `CompositorViewHolder`.
- `ForegroundTabHolder` observes its tab. To handle another `TabObserver`
  callback for the visible tab, add it to the observer in `ForegroundTabHolder`.
  If `CompositorViewHolder` has to act on it, add a method to
  `ForegroundTabHolder.Listener`. Do not add a second `TabObserver`.
