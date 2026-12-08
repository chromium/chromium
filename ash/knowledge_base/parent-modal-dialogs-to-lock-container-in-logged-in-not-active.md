---
name: ash/parent-modal-dialogs-to-lock-container-in-logged-in-not-active
description: "When mapping ChromeOS session states (session_manager::SessionState) to modal window containers (such as kShellWindowId_SystemModalContainer or kShellWindowId_LockSystemModalContainer), map SessionState::LOGGED_IN_NOT_ACTIVE to ash::kShellWindowId_LockSystemModalContainer rather than the active session container."
rubric: correctness
severity: should_fix
---

**Rule.** When mapping ChromeOS session states (session_manager::SessionState)
to modal window containers (such as kShellWindowId_SystemModalContainer or
kShellWindowId_LockSystemModalContainer), map SessionState::LOGGED_IN_NOT_ACTIVE
to ash::kShellWindowId_LockSystemModalContainer rather than the active session
container. Explicitly handle unsupported session states (such as OOBE, RMA, or
UNKNOWN) with NOTREACHED() rather than silently falling back to the active user
session container.

**Why.** SessionState::LOGGED_IN_NOT_ACTIVE is a transient transition state
after authentication before the user session becomes active, during which the
login screen is still visible. Dialogs parented to the active session container
during this state will be occluded behind the login/lock layer, and silently
falling back to the active container on unsupported states displays modal UI in
invalid contexts.

## Examples

Bad:

```cpp
ash::ShellWindowId GetParentContainerId() {
  switch (session_controller()->GetSessionState()) {
    case SessionState::LOCKED:
    case SessionState::LOGIN_PRIMARY:
    case SessionState::LOGIN_SECONDARY:
      return ash::kShellWindowId_LockSystemModalContainer;

    case SessionState::ACTIVE:
    case SessionState::LOGGED_IN_NOT_ACTIVE:
    case SessionState::OOBE:
    case SessionState::RMA:
    case SessionState::UNKNOWN:
      return ash::kShellWindowId_SystemModalContainer;
  }
}
```

Good:

```cpp
ash::ShellWindowId GetParentContainerId() {
  switch (session_controller()->GetSessionState()) {
    case SessionState::LOCKED:
    case SessionState::LOGIN_PRIMARY:
    case SessionState::LOGIN_SECONDARY:
    case SessionState::LOGGED_IN_NOT_ACTIVE:
      return ash::kShellWindowId_LockSystemModalContainer;

    case SessionState::ACTIVE:
      return ash::kShellWindowId_SystemModalContainer;

    case SessionState::OOBE:
    case SessionState::RMA:
    case SessionState::UNKNOWN:
      NOTREACHED() << "Unsupported session state for modal dialog.";
  }
}
```
