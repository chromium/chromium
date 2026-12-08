---
name: ash/check-is-registered-before-registering-accelerator
description: "When dynamically registering global keyboard accelerators with Ash's AcceleratorController (or ui::AcceleratorManager), verify that the shortcut is not already in use by checking !controller->IsRegistered(accelerator) before calling Register()."
rubric: correctness
severity: should_fix
---

**Rule.** When dynamically registering global keyboard accelerators with Ash's
AcceleratorController (or ui::AcceleratorManager), verify that the shortcut is
not already in use by checking !controller->IsRegistered(accelerator) before
calling Register().

**Why.** Ash's AcceleratorController assigns higher priority to later
registrations during collisions. Registering a global accelerator without first
verifying that it is unregistered can inadvertently overwrite or shadow existing
system-wide keyboard shortcuts.

## Examples

Bad:

```cpp
auto* controller = ash::Shell::Get()->accelerator_controller();
// BAD: Overwrites existing system hotkeys if a collision occurs.
controller->Register({updated_hotkey}, this);
actual_registered_hotkey_ = updated_hotkey;
```

Good:

```cpp
auto* controller = ash::Shell::Get()->accelerator_controller();
// GOOD: Verify the hotkey is not already registered before binding.
if (!controller->IsRegistered(updated_hotkey)) {
  controller->Register({updated_hotkey}, this);
  actual_registered_hotkey_ = updated_hotkey;
}
```
