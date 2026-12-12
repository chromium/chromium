---
name: autofill/initiate-suggestions-via-driver
description: Always initiate browser-triggered Autofill suggestions via AutofillDriver::RendererShouldTriggerSuggestions() instead of calling suggestion APIs directly in the browser process.
rubric: design
severity: should_fix
---

**Rule.** Never initiate Autofill suggestions purely in the browser process (for
example by calling `AutofillClient::ShowAutofillSuggestions()`,
`BrowserAutofillManager::OnAskForValuesToFillImpl()`, or
`AutofillExternalDelegate::OnQuery()` directly from browser UI or integrators).
Always initiate browser-triggered suggestions by calling
`AutofillDriver::RendererShouldTriggerSuggestions(field_id, trigger_source)` on
the target field's driver, which sends
`mojom::AutofillAgent::TriggerSuggestions()` to the renderer.

**Why.** The renderer is the source of truth for current DOM state and input
eligibility. Routing through
`AutofillDriver::RendererShouldTriggerSuggestions()` ensures
`AutofillAgent::TriggerSuggestions()` -> `ShowSuggestions()`:

- Avoids stale forms. For example, the existence, visibility, focusability, or
  screen coordinates of fields may have changed.
- Keeps the renderer's book-keeping up to date. For example, the renderer tracks
  whether suggestions are potentially currently visible, and on which field
  Autofill was last triggered.

Exceptions apply in unit tests where no renderer exists.

## Examples

Bad:

```cpp
// Bypasses AutofillAgent extraction, renderer state tracking, and routing.
autofill_manager.client().ShowAutofillSuggestions(
    open_args, autofill_external_delegate->GetWeakPtr());
```

Good:

```cpp
// Initiates suggestions from the renderer via Mojo and routes back through
// AskForValuesToFill().
autofill_manager.driver().RendererShouldTriggerSuggestions(
    field_id,
    AutofillSuggestionTriggerSource::kManualFallbackPasswords);
```
