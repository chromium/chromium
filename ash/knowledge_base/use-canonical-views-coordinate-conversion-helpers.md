---
name: ash/use-canonical-views-coordinate-conversion-helpers
description: "Use canonical views::View coordinate conversion helpers (ConvertPointToScreen, ConvertPointToTarget, ConvertRectToTarget, ConvertPointToWidget) instead of manual offset arithmetic."
rubric: readability
severity: should_fix
---

**Rule.** When converting coordinates, points, or bounding boxes between views,
widgets, or screen space, use canonical `views::View` coordinate conversion
helpers (such as `ConvertPointToScreen()`, `ConvertPointToTarget()`,
`ConvertRectToTarget()`, or `ConvertPointToWidget()`) instead of manual
coordinate offset arithmetic.

**Why.** Manual offset arithmetic (such as subtracting client area origins or
screen offsets) fails to account for display scaling factors, RTL mirroring,
window frame insets, and view transforms. Canonical `views::View` conversion
methods accurately transform coordinates across arbitrary view hierarchies and
screen spaces.

## Examples

Bad:

```cpp
gfx::Rect OverlayWindowLiveCaptionDialog::GetEffectiveBoundsOfView(
    views::View* view) const {
  return view->GetBoundsInScreen() -
         GetWidget()->GetClientAreaBoundsInScreen().OffsetFromOrigin();
}
```

Good:

```cpp
const gfx::Point tap_location =
    views::View::ConvertPointToScreen(GetWidget()->GetRootView(),
                                      event->location());
if (live_caption_button_->GetBoundsInScreen().Contains(tap_location)) {
  OnLiveCaptionButtonPressed();
}
```
