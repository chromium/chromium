---
name: ash/override-calculate-preferred-size-for-wrapping-views
description: "Compute dimensions dynamically for multiline or wrapping views by overriding CalculatePreferredSize(const views::SizeBounds&) rather than hardcoding a static size."
rubric: correctness
severity: blocking
---

**Rule.** When sizing multiline, wrapping, or height-for-width views (such as
views::StyledLabel or custom wrapping containers), compute dimensions
dynamically by overriding CalculatePreferredSize(const views::SizeBounds&)
rather than hardcoding a static size via SetPreferredSize(). Query
available_size.width() or GetHeightForWidth() during the layout pass to adapt to
bounded or unbounded container widths.

**Why.** Assigning a static preferred size on wrapping views during content
creation or updates fails to adapt to dynamic parent bounds, varying bubble
widths, localization string length differences, and embedded links. Overriding
CalculatePreferredSize(const views::SizeBounds&) ensures dimensions adapt
fluidly to available container bounds and avoids layout clipping and pixel test
failures.

## Examples

Bad:

```cpp
const int label_width =
    PageInfoViewFactory::kMinBubbleWidth - button_insets.width();
cookies_description_label_->SetPreferredSize(gfx::Size(
    label_width, cookies_description_label_->GetHeightForWidth(label_width)));
```

Good:

```cpp
gfx::Size CookiesView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  if (!cookies_description_label_->GetVisible()) {
    return gfx::Size();
  }
  const int target_width = available_size.width().is_bounded()
                               ? available_size.width().value()
                               : default_width_;
  const int height =
      cookies_description_label_->GetHeightForWidth(target_width);
  return gfx::Size(target_width, height);
}
```
