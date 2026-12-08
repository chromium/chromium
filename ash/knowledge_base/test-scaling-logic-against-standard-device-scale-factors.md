---
name: ash/test-scaling-logic-against-standard-device-scale-factors
description: "Test display scale factor conversions, rounding, and window geometry stability across standard scale factors in Ash and Exo unit tests."
rubric: testing
severity: should_fix
---

**Rule.** When writing or modifying unit tests for display scale factor (DSF)
conversions, coordinate transformations, pixel-to-DP rounding, shadow bounds, or
window geometry stability across display scaling in Ash, Exo, or UI, iterate
through standard device scale factors (such as display::kZoomListBucketsForDsf)
and multiple varied window dimensions rather than testing only a single
hardcoded scale factor or static size. Verify that rounding between device
pixels and density-independent pixels (DP) maintains consistent bounds and
metrics during operations like dragging, resizing, or surface commits across
fractional scale factors (e.g., 1.0, 1.25, 1.6, 2.0, 2.25).

**Why.** Coordinate conversions, shadow bounds calculations, and pixel-to-DP
rounding logic can introduce subtle off-by-one errors, coordinate jitter, or
rounding drift at specific fractional device scale factors (e.g., 1.25x, 1.5x,
1.6x, 2.25x) and non-uniform window dimensions. Iterating across standard device
scale factor buckets (display::kZoomListBucketsForDsf) and varied test widths
ensures comprehensive test coverage and prevents geometry instability or visual
glitches across all supported Chromebook display configurations.

## Examples

Bad:

```cpp
TEST_F(ClientControlledShellSurfaceScaleTest,
       SetBoundsAndShadowRemainStableDuringDrag) {
  UpdateDisplay("1200x800*1.25");
  display::Display primary_display =
      display::Screen::Get()->GetPrimaryDisplay();
  shell_surface->SetScaleFactor(1.25f);

  // Testing only a single scale factor and static dimension misses
  // fractional rounding drift.
  constexpr int kExpectedWidth = 9;
  shell_surface->SetBounds(primary_display.id(), gfx::Rect(10, 10, 11, 11));
  shell_surface->SetShadowBounds(gfx::Rect(10, 10, 11, 11));
  surface->Commit();
  EXPECT_EQ(kExpectedWidth, delegate->geometry_bounds().back().width());
}
```

Good:

```cpp
TEST_F(ClientControlledShellSurfaceScaleTest,
       SetBoundsAndShadowRemainStableDuringDrag) {
  // Iterate through standard device scale factors and varied dimensions.
  for (const auto& bucket : display::kZoomListBucketsForDsf) {
    float dsf = bucket.first;
    UpdateDisplay(base::StringPrintf("1200x800*%f", dsf));

    display::Display primary_display =
        display::Screen::Get()->GetPrimaryDisplay();
    shell_surface->SetScaleFactor(dsf);

    for (int width : {11, 23, 31, 47, 51}) {
      int expected_width_in_dp = std::round(width * 1.f / dsf);
      shell_surface->SetBounds(primary_display.id(),
                               gfx::Rect(10, 10, width, 11));
      shell_surface->SetShadowBounds(gfx::Rect(10, 10, width, 11));
      surface->Commit();
      EXPECT_EQ(expected_width_in_dp,
                delegate->geometry_bounds().back().width());
    }
  }
}
```
