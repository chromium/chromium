---
name: ash/require-ui-review-for-new-ash-shortcuts
description: "Do not add new global keyboard shortcuts to Ash without explicit UI review approval."
rubric: design
severity: should_fix
---

**Rule.** Do not add new global keyboard shortcuts to Ash (e.g., in
`ash/accelerators/accelerator_table.cc` or via `AcceleratorController`) without
explicit UI review approval. There is a very high bar for adding new Ash
shortcuts.

**Why.** Global Ash keyboard shortcuts are a scarce, user-visible resource across
all Chromebook users and can conflict with web, extension, or existing system
bindings. New shortcuts require UI review sign-off before landing.

## Examples

Bad:

```cpp
// Adding a new entry to kAcceleratorData without UI review approval.
{true, ui::VKEY_K, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN,
 AcceleratorAction::kNewFeatureAction},
```

Good:

```cpp
// Reuse an existing UX-approved action/shortcut, or link UI review approval
// in the CL description before adding a new AcceleratorData entry.
```
