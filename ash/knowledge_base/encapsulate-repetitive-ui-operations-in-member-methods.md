---
name: ash/encapsulate-repetitive-ui-operations-in-member-methods
description: "Encapsulate repetitive operations, condition checks, accessibility announcements, and subview state mutations on composite UI helper structs or custom view classes into member methods."
rubric: design
severity: should_fix
---

**Rule.** Encapsulate repetitive operations, condition checks, accessibility
announcements, and subview state mutations on composite UI helper structs or
custom view classes into member methods. Do not duplicate multi-step validation
checks, text retrieval, or widget interactions across multiple field instances
in parent dialogs or views.

**Why.** Inlining repetitive subview interactions or condition checks across
multiple field instances in parent views duplicates boilerplate logic and risks
inconsistent behavior if one call site is updated but another is missed.
Encapsulating operations within the helper struct or custom view keeps
components self-contained and simplifies parent view logic.

## Examples

Bad:

```cpp
void SaveAndFillDialog::OnDidChangeFocus(views::View* before, views::View* now) {
  if (before == &card_number_data_.GetInputTextField()) {
    if (!card_number_data_.GetInputTextField().GetText().empty() &&
        !card_number_data_.is_valid_input) {
      card_number_data_.error_label->GetViewAccessibility().AnnouncePolitely(
          card_number_data_.error_label->GetText());
    }
  } else if (before == &cvc_data_.GetInputTextField()) {
    if (!cvc_data_.GetInputTextField().GetText().empty() &&
        !cvc_data_.is_valid_input) {
      cvc_data_.error_label->GetViewAccessibility().AnnouncePolitely(
          cvc_data_.error_label->GetText());
    }
  }
}
```

Good:

```cpp
void LabeledTextfieldWithErrorMessage::MaybeAnnounceError() {
  if (!GetInputTextField().GetText().empty() && !is_valid_input) {
    error_label->GetViewAccessibility().AnnouncePolitely(
        error_label->GetText());
  }
}

void SaveAndFillDialog::OnDidChangeFocus(views::View* before, views::View* now) {
  if (before == &card_number_data_.GetInputTextField()) {
    card_number_data_.MaybeAnnounceError();
  } else if (before == &cvc_data_.GetInputTextField()) {
    cvc_data_.MaybeAnnounceError();
  }
}
```
