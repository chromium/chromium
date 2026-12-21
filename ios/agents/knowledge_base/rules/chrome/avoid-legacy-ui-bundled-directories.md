---
name: ios/avoid-legacy-ui-bundled-directories
description: Never create new ui_bundled/ directories or combined coordinator/UI GN targets; put coordinators and mediators in coordinator/ and UI code in ui/ with separate targets.
rubric: design
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Feature Subdirectories
    quote: '**Never create a `ui_bundled/` directory** for a new feature.'
  - path: ios/architecture/coordinators.md
    heading: Directory Structure and Dependencies
    quote: 'To enforce layering boundaries in the source tree, feature code is organized into three subdirectories under `//ios/chrome/browser/<feature_name>/`: - `model/`: Model-layer classes (such as keyed services, tab helpers, and browser agents). - `coordinator/`: Coordinator-layer classes, including both **coordinators** and **mediators**. - `ui/`: UI-layer classes, including views and view controllers.'
  - path: ios/chrome/browser/shared/README.md
    heading: Shared folder
    quote: 'This folder contains the code shared by several features. Please add code to one of subfolder: * `coordinator/` if the code is *only* shared by coordinators/mediators * `model/` if the code is *only* shared by model objects * `ui/` if the code is *only* shared by ui elements * `public/` if the code is shared by all'
---

**Rule.** Never create a `ui_bundled/` directory or a combined coordinator/UI GN
target (such as `ui_bundled`, `coordinator_ui`, or `ui_coordinator`) in
`//ios/chrome/browser/`. Put coordinators and mediators in `coordinator/`, and
put views, view controllers, and protocols shared with `coordinator/` (such as
`*Consumer` and `*Mutator`) in `ui/`. Define separate GN targets under
`coordinator/` and `ui/`.

**Why.** Features in `//ios/chrome/browser/` split `model/`, `coordinator/`, and
`ui/` into separate subdirectories and GN targets so `DEPS` and `gn check`
enforce layer boundaries. Isolating `ui/` keeps views and view controllers from
sharing `DEPS` and `deps` with `coordinator/` or importing coordinators and
mediators directly. It also lets callers depend on `ui/` without pulling in
coordinator or model targets. See
`ios/best_practices.md#feature-subdirectories`.

## Examples

Bad:

```cpp
# Variant 1: Creating a ui_bundled/ directory and target for a new feature.
# ios/chrome/browser/foo/ui_bundled/BUILD.gn
source_set("ui_bundled") {
  sources = [
    "foo_consumer.h",
    "foo_coordinator.h",
    "foo_coordinator.mm",
    "foo_mediator.h",
    "foo_mediator.mm",
    "foo_view_controller.h",
    "foo_view_controller.mm",
  ]
}

# Variant 2: Combining a coordinator and view controller in one target.
# ios/chrome/browser/bar/BUILD.gn
source_set("coordinator_ui") {
  sources = [
    "bar_coordinator.h",
    "bar_coordinator.mm",
    "bar_view_controller.h",
    "bar_view_controller.mm",
  ]
}
```

Good:

```cpp
# Variant 1: Separate coordinator/ and ui/ subdirectories and targets.
# ios/chrome/browser/foo/coordinator/BUILD.gn
source_set("coordinator") {
  sources = [
    "foo_coordinator.h",
    "foo_coordinator.mm",
    "foo_mediator.h",
    "foo_mediator.mm",
  ]
  deps = [ "//ios/chrome/browser/foo/ui" ]
}

# ios/chrome/browser/foo/ui/BUILD.gn
source_set("ui") {
  sources = [
    "foo_consumer.h",
    "foo_view_controller.h",
    "foo_view_controller.mm",
  ]
}

# Variant 2: Separate coordinator/ and ui/ targets even for a small feature.
# ios/chrome/browser/bar/coordinator/BUILD.gn
source_set("coordinator") {
  sources = [
    "bar_coordinator.h",
    "bar_coordinator.mm",
  ]
  deps = [ "//ios/chrome/browser/bar/ui" ]
}

# ios/chrome/browser/bar/ui/BUILD.gn
source_set("ui") {
  sources = [
    "bar_view_controller.h",
    "bar_view_controller.mm",
  ]
}
```
