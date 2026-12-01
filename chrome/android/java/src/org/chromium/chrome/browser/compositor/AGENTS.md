# Compositor (`chrome/android/java/.../browser/compositor`)

## `CompositorViewHolder`: visible tab vs. current tab

`CompositorViewHolder` keeps the tab whose view it shows in `mTabVisible`.
`getCurrentTab()` returns the tab model's current tab instead. The two are
usually the same tab, but not always:

- The current tab changes before `setTab()` updates `mTabVisible`.
- Split View (`chrome/browser/ui/android/split_view`) shows two tabs, and only
  one of them is the current tab.

Rules for new code:

- To size, position, show or hide tab content, act on the visible tab. Use
  `mTabVisible`, or `getContentView()`, `getWebContents()` and
  `updateWebContentsSize()`, which resolve it. These three fall back to the
  current tab while no tab is visible, which is the case in Actor PiP.
- Call `getCurrentTab()` only when the code is about the current tab
  specifically, such as moving focus to it. Do not use it for anything that must
  apply to every visible tab. Say why in a comment.
