---
name: ios/prefer-add-same-constraints
description: Use constraints_ui_util.h helpers instead of manual NSLayoutConstraint arrays when pinning edges, matching position and size, or centering views and layout guides.
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: UI and Assets Best Practices
    quote: Build layouts with Auto Layout constraints and layout guides, using the helpers in `//ios/chrome/common/ui/util/constraints_ui_util.h` (`AddSameConstraints()`, `AddSameConstraintsWithInsets()`, etc.) to reduce boilerplate.
---

**Rule.** Use `//ios/chrome/common/ui/util/constraints_ui_util.h` helpers to pin
edges, match position and size, or center views and layout guides instead of
manually activating `NSLayoutConstraint` arrays. Common helpers include
`AddSameConstraints()`, `AddSameConstraintsWithInset()`,
`AddSameConstraintsWithInsets()`, `AddSameConstraintsToSides()`,
`AddSameConstraintsToSidesWithInsets()`, and `AddSameCenterConstraints()`.
`AddSameConstraints()` also replaces manual layouts that match both center and
dimension anchors (`centerXAnchor`, `centerYAnchor`, `widthAnchor`, and
`heightAnchor`). Keep manual constraints when you need constraint references,
non-default priorities, multipliers, inequalities, or center offsets. Do not
split a single matching constraint out of a larger constraint array just to call
a helper.

**Why.** Using `constraints_ui_util.h` keeps `UIView` and `UILayoutGuide`
layouts concise and consistent across `//ios/chrome/`. The helpers express
common edge and center layouts in one call, and the inset variants negate
trailing and bottom constants automatically. See
`ios/best_practices.md#ui-and-assets-best-practices`.

## Examples

Bad:

```cpp
// Variant 1: Manually pinning all four edges with a top inset.
[NSLayoutConstraint activateConstraints:@[
  [subview.topAnchor constraintEqualToAnchor:parent.topAnchor
                                    constant:kTopInset],
  [subview.leadingAnchor constraintEqualToAnchor:parent.leadingAnchor],
  [subview.trailingAnchor constraintEqualToAnchor:parent.trailingAnchor],
  [subview.bottomAnchor constraintEqualToAnchor:parent.bottomAnchor],
]];

// Variant 2: Manually matching position and size with center and dimension
// anchors.
[NSLayoutConstraint activateConstraints:@[
  [overlay.centerXAnchor constraintEqualToAnchor:container.centerXAnchor],
  [overlay.centerYAnchor constraintEqualToAnchor:container.centerYAnchor],
  [overlay.widthAnchor constraintEqualToAnchor:container.widthAnchor],
  [overlay.heightAnchor constraintEqualToAnchor:container.heightAnchor],
]];

// Variant 3: Manually pinning selected edges with directional insets.
[NSLayoutConstraint activateConstraints:@[
  [view.leadingAnchor constraintEqualToAnchor:guide.leadingAnchor
                                     constant:insets.leading],
  [view.trailingAnchor constraintEqualToAnchor:guide.trailingAnchor
                                      constant:-insets.trailing],
  [view.bottomAnchor constraintEqualToAnchor:guide.bottomAnchor
                                    constant:-insets.bottom],
]];

// Variant 4: Manually centering a view on both axes.
[NSLayoutConstraint activateConstraints:@[
  [spinner.centerXAnchor constraintEqualToAnchor:container.centerXAnchor],
  [spinner.centerYAnchor constraintEqualToAnchor:container.centerYAnchor],
]];
```

Good:

```cpp
// Variant 1: Pinning all four edges with a top inset.
NSDirectionalEdgeInsets topInsets =
    NSDirectionalEdgeInsetsMake(kTopInset, 0, 0, 0);
AddSameConstraintsWithInsets(subview, parent, topInsets);

// Variant 2: Matching position and size in one call.
AddSameConstraints(overlay, container);

// Variant 3: Pinning selected edges with directional insets.
AddSameConstraintsToSidesWithInsets(
    view, guide, LayoutSides::kHorizontal | LayoutSides::kBottom, insets);

// Variant 4: Centering a view on both axes.
AddSameCenterConstraints(spinner, container);
```
