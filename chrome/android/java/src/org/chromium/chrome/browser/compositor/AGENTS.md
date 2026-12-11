# Compositor (`chrome/android/java/.../browser/compositor`)

## `CompositorViewHolder`: visible tab vs. current tab

`CompositorViewHolder` keeps the state of the tab whose view it shows in
`mForegroundTabHolder`, a `ForegroundTabHolder`. The holder always exists. Its
tab is null when no tab is shown. `getCurrentTab()` returns the tab model's
current tab instead. The two are usually the same tab, but not always:

- The current tab changes before `setTab()` updates `mForegroundTabHolder`.
- Split View (`chrome/browser/ui/android/split_view`) shows two tabs, and only
  one of them is the current tab.
- Actor PiP detaches the current tab with `overrideTab(null)`. No tab is shown
  then, and the tab is rendered offscreen at its own size.

Rules for new code:

- To size, position, show or hide tab content, act on the visible tab. Use
  `mForegroundTabHolder.getTab()`, or `getContentView()`, `getWebContents()`
  and `updateWebContentsSize()`, which resolve it. While no tab is visible, do
  not update the current tab instead.
- Call `getCurrentTab()` only when the code is about the current tab
  specifically, such as moving focus to it. Do not use it for anything that must
  apply to every visible tab. Say why in a comment.
- Put state that belongs to one visible tab in `ForegroundTabHolder`, not in a
  new field of `CompositorViewHolder`. Split View needs that state once per
  visible tab.
- The holder outlives its tab. If state in the holder must not carry over to
  the next tab, reset it in `ForegroundTabHolder#setTab()`.
- The virtual keyboard state of a tab, such as the virtual keyboard mode, is per
  tab. Keep it in `VirtualKeyboardState`, which `ForegroundTabHolder` owns, not
  in `CompositorViewHolder`.
- `ForegroundTabHolder` observes its tab. To handle another `TabObserver`
  callback for the visible tab, add it to the observer in `ForegroundTabHolder`.
  If `CompositorViewHolder` has to act on it, add a method to
  `ForegroundTabHolder.Listener`. Do not add a second `TabObserver`.
