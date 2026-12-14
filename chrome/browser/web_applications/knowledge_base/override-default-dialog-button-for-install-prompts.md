---
name: webapps/override-default-dialog-button-for-install-prompts
description: >-
  Check WebApp, Sub-App, and IWA install or launch confirmation dialogs. Require
  overriding the default dialog button to prevent accidental Enter confirmation.
rubric: security
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment11 -->

**Rule.** Security-sensitive WebApp, Sub-App, and IWA install or launch
confirmation dialogs must override the default dialog button to `kCancel` or
`kNone`. Call `.OverrideDefaultButton(ui::mojom::DialogButton::kCancel)` or
`ui::mojom::DialogButton::kNone` on `ui::DialogModel::Builder`, or call
`views::DialogDelegate::SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kCancel))`
or `kNone` on `views::DialogDelegate` subclasses.

**Why.** Without overriding the default button, focus defaults to the OK button.
Overriding the default button to `kCancel` or `kNone` prevents users from
accidentally confirming an install dialog by pressing Enter.

## Examples

Bad:

```cpp
std::unique_ptr<ui::DialogModel> model =
    ui::DialogModel::Builder(std::move(controller))
        .SetTitle(title)
        .AddOkButton(std::move(accept_callback))
        .AddCancelButton(std::move(cancel_callback))
        // Leaves default button on OK, allowing accidental confirmation via Enter.
        .Build();

// Or in a views::DialogDelegate subclass:
SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kOk));
```

Good:

```cpp
std::unique_ptr<ui::DialogModel> model =
    ui::DialogModel::Builder(std::move(controller))
        .SetTitle(title)
        .AddOkButton(std::move(accept_callback))
        .AddCancelButton(std::move(cancel_callback))
        .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
        .Build();

// Or in a views::DialogDelegate subclass:
SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kCancel));
```
