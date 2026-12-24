# Protecting Sensitive Form Field Values from Automated Agents

This document defines Chromium's security model, enforced boundaries, known gaps, and accepted residual risks for protecting sensitive form field values (passwords, payment card fields, standalone CVCs, IBANs, one-time codes, and obfuscated identity document numbers) when automated agents observe, actuate, or execute script inside a document.

## Scope

This guidance applies to components that fill sensitive credentials, capture page observations, stream protocol events, or expose script execution to automated agents across:

* Blink form controls (`//third_party/blink/renderer/core/html/forms/`)
* Content extraction (`//third_party/blink/renderer/modules/content_extraction/` and `//components/optimization_guide/content/browser/`)
* Inspector and WebDriver BiDi surfaces (`//third_party/blink/renderer/core/inspector/`)
* Actor tooling (`//chrome/browser/actor/` and `//chrome/renderer/actor/`)
* Autofill and Password Manager fill sinks (`//components/autofill/` and `//components/password_manager/`)

Read this alongside [security-for-agents.md](security-for-agents.md), [llm-security-guidelines.md](llm-security-guidelines.md), [ax-tree-security-guidelines.md](ax-tree-security-guidelines.md), and [compromised-renderers.md](compromised-renderers.md).

## Protected Assets and Threat Model

### Protected Assets

The protected assets are browser-supplied sensitive field values after they enter a live page: passwords, payment card fields, standalone CVCs, IBANs, one-time codes, and obfuscated AutofillAi identity document numbers (passport, driver's license, national ID, Known Traveler, and Redress numbers). Usernames are intentionally excluded (marked non-sensitive in both Password Manager and `autofill::ShouldRedactFilledValueForAgents()`).

Throughout Blink, there is an important split between `type="password"` controls (which the UA stylesheet masks with `-webkit-text-security: disc !important`, leaving length and validation leaks) and unmasked sensitive fields such as `<input type="text">` (credit cards, CVCs, OTPs), `<textarea>`, and `<select>`, where plaintext resides in `Value()`, `InnerEditorElement`, and layout text runs.

Almost every DOM, CSS, and rendering leak arises from **cross-turn DOM residence**. When a browser fills a plaintext secret into a live, observable, scriptable DOM on one turn and waits for an agent to act or submit on a later turn, the platform exposes dozens of readback channels. For passwords, atomic browser-mediated sign-in eliminates cross-turn DOM residence altogether; multi-turn flows (such as payment checkout) and any non-atomic fallback require the field-level boundaries below.

### In-Scope Adversaries

* **Over-logging or naive agent harnesses:** Harnesses or extensions that routinely capture screenshots, DOM snapshots, console logs, network bodies, or script outputs into model context windows, telemetry, or training pipelines. Chrome should not expose trivial plaintext extraction paths to routine observation.
* **Prompt-injected agents:** Untrusted web content visited during a task hijacks an agent into abusing observation APIs, synthetic actuation, or script evaluation to extract an authorized credential.

## Shared Sensitivity Tracking Architecture

Blink and browser fill sinks share one unified sensitivity signal gated by `SensitiveValueFilledTracking` (`status: "stable"` in `//third_party/blink/renderer/platform/runtime_enabled_features.json5`):

* **Blink control state:** `HTMLFormControlElementWithState::sensitive_value_filled_` (`SensitiveValueFilled()` and `SetSensitiveValueFilled()` in `//third_party/blink/renderer/core/html/forms/html_form_control_element_with_state.h`) covers `<input>`, `<textarea>`, and `<select>`. The flag survives non-empty edits, reformatting event handlers, `setRangeText()`, and non-emptying type changes; propagates across `CloneNonAttributePropertiesFrom()`; and clears on `ResetImpl()` (`form.reset()`), empty values, or non-sensitive autofill/undo calls.
* **Unified redaction and tracking predicate:** `Element::ShouldRedactSensitiveContent()` (`//third_party/blink/renderer/core/dom/element.h`) combines native `HasBeenPasswordField()`, `-webkit-text-security` CSS heuristics, custom JS password heuristics, and `SensitiveValueFilled()`. `Element::UpdateSensitiveElementTracking()` publishes tracked bounding boxes under `viz::TrackedElementFeature::kPasswordTracking` whenever `AIPageContentTrackedElementsPasswordEnabled()` is enabled (excluding empty `TextControlElement`s so empty password fields remain visible).
* **Browser fill-sink plumbing:** `autofill::ShouldRedactFilledValueForAgents()` (`//components/autofill/core/browser/integrators/actor/field_redaction.h`), backed by exhaustive switches over `FieldType` and `AgentRedactionCategory` and unified with `AutofillAnnotationsProviderImpl::GetRedactionReason()` via `GetAgentRedactionCategory()`, classifies payment card fields (numbers, expiry dates, card types, and CVCs, excluding cardholder names), standalone CVCs, IBANs, one-time codes, password fields (including `NOT_PASSWORD`, excluding usernames), and obfuscated AutofillAi identity document numbers (`AttributeType::is_obfuscated()`). Multi-field fills and undo populate `FormFieldData::FillData::is_sensitive` in `AutofillDriverRouter::ApplyFormAction()` (with `FormFiller::UndoAutofill()` preserving restored `autofilled_type`s in `field_type_map`) and forward `blink::IsSensitiveAutofillValue` via `form_util::FillFormField()` into `WebFormControlElement::SetAutofillValue()` and `WebSelectElement::SetAutofillOption()`. Single-field fills plumb `autofill::IsSensitiveValue` through `AutofillDriver::ApplyFieldAction()`, `AutofillDriverRouter::ApplyFieldAction()`, and `mojom::AutofillAgent::ApplyFieldAction()` from `FormFiller::FillOrPreviewField()` and `AndroidAutofillManager::FillOrPreviewField()` into `AutofillAgent::DoFillFieldWithValue()` (`kReplaceAll`) and `SetSensitiveValueFilled()` around `PasteText()` (`kReplaceSelection`). Password Manager plumbs `blink::IsSensitiveAutofillValue(true)` / `autofill::IsSensitiveValue(true)` for password and generated-password fills across `PasswordAutofillAgent` (including `PasswordValueGatekeeper` and `FillChangePasswordForm()`), `PasswordGenerationAgent`, `PasswordManualFallbackFlow`, and `ActorLoginCredentialFiller`, while leaving username fills and previews unmarked.

## Enforced Security Boundaries Today

The following guarantees are active in-tree and should hold across all changes:

* **Compositor screenshot bounding boxes:** Sensitive filled `<input>`, `<textarea>`, and `<select>` controls publish `viz::TrackedElementFeature::kPasswordTracking` rects via `Element::UpdateSensitiveElementTracking()`, giving payment cards, CVCs, IBANs, OTPs, obfuscated identity document numbers, and sensitive dropdowns (when closed or rendered as inline listboxes; see open `<select>` popups below) the same compositor redaction tracking as passwords. Controls with `SensitiveValueFilled()` retain tracking across non-text-field type transitions (`button`, `submit`), whereas user-typed `<input type="password">` (`sensitive_value_filled_ == false`) still clears `has_been_password_field_` when `IsTextField()` becomes `false` in `UpdateHasBeenPasswordField()`.
* **Annotated Page Content (`AIPageContentAgent`):** `//third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.cc` redacts `SensitiveValueFilled()` controls with `AIPageContentRedactionDecision::kRedacted_SensitiveValueFilled`, omitting `field_value`, `aria-valuetext`, `range current_value`, `is_checked`, and `<select>` `select_options` before Mojo serialization, and collects screenshot redaction rects whenever password, payment, or OTP redaction is requested. Browser-side `//components/optimization_guide/content/browser/page_content_proto_util.cc` refines `kRedacted_SensitiveValueFilled` to `REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD` or `REDACTION_DECISION_REDACTED_IS_OTP` when matching Autofill annotations and their feature gates are enabled, falling back to `REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD` otherwise (including for IBANs and obfuscated AutofillAi identity document numbers, which currently return `AutofillFieldRedactionReason::kNoRedactionNeeded` from `AutofillAnnotationsProviderImpl::GetRedactionReason()`).
* **Read-only DOM wrapper (`SandboxWorldNode`):** `//third_party/blink/renderer/core/inspector/sandbox_world_node.cc` uses `Element::ShouldRedactSensitiveContent()` to redact `.value` across `<input>`, `<textarea>`, and `<select>`, `checked()` on sensitive checkable inputs, `getAttribute("value")` (including on empty `<input type="password">` controls), and `textContent()` / `nodeValue()` on sensitive elements and their descendants (such as `-webkit-text-security` custom password elements).

## Known Gaps and Design Guidance (Not Yet Enforced Boundaries)

The behaviors below are documented engineering guidance and known open gaps, **not** currently enforced security boundaries. Security researchers and automated scanners should treat these as tracked architectural work rather than new bypass findings unless they occur in a component that explicitly claims to enforce them.

### 1. Observation and Protocol Gaps (Tier 0)

Routine observation requires zero exploit code from an agent, so closing these gaps completes the Tier 0 baseline:

* **`SandboxWorldObjectMirror` and main-world expando access:** Never enable unrestricted main-world script execution or `SandboxWorldObjectMirror` (`//third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.cc`) on documents carrying sensitive fills; controlled SPAs routinely mirror `input.value` into framework state (such as React fiber properties) and sibling nodes, making JS-layer confidentiality unachievable there. Today, `SandboxWorldNode`'s WebIDL named getter (`//third_party/blink/renderer/core/inspector/sandbox_world_node.cc`, `sandbox_world_node.idl`) invokes `SandboxWorldObjectMirror::GetNodeExpandoProperty()` unconditionally without gating on `ShouldRedactSensitiveContent()`, so React fiber/props expandos on sensitive controls remain readable until object mirroring is gated or disabled on sensitive documents.
* **`HTMLInputElement::UpdateType()` attribute spillover:** Transitioning an `<input>` from `password` or `text` to `hidden`, `button`, `submit`, `checkbox`, or `radio` still copies `non_attribute_value_` into `kValueAttr` (`//third_party/blink/renderer/core/html/forms/html_input_element.cc`). `SandboxWorldNode::getAttribute("value")` already redacts via `ShouldRedactSensitiveContent()`, while `defaultValue`, `outerHTML`, and CSS `[value^="..."]` selectors await a follow-up guard skipping that copy when `SensitiveValueFilled()` or `HasBeenPasswordField()` is true.
* **`InspectorDOMSnapshotAgent` and WebDriver BiDi streams:** `//third_party/blink/renderer/core/inspector/inspector_dom_snapshot_agent.cc` reads `Value()` without redaction. WebDriver BiDi `browsingContext.captureScreenshot`, accessibility tree snapshots, DOM locator responses, subscribe-able events (`network.beforeRequestSent` `POST` bodies and query strings, `network.responseCompleted`, `log.entryAdded`), and raw tool error strings (such as suppressed-keystroke diagnostics in `//chrome/renderer/actor/type_tool.cc`) need to be wired to redact sensitive values.
* **HTML-in-Canvas screenshot bypass:** `Document::ScheduleClearSensitiveStateForCanvas()` (`//third_party/blink/renderer/core/dom/document.cc`) clears only autofill previews (`SuggestedValue`), leaving committed `SensitiveValueFilled()` values exposed to `drawElementImage()`, `texElementImage2D()`, and `copyElementImageToTexture()`. Rasterizing a filled control onto a `<canvas>` paints plaintext outside the control's tracked compositor redaction rect and bypasses screenshot blackboxing.
* **Open `<select>` dropdown popups in screenshots:** `Element::UpdateSensitiveElementTracking()` tracks only the `<select>` host element's own border box (covering closed dropdowns and inline listboxes, but not opened popup option lists). On Aura platforms (Windows, Linux, ChromeOS), `InternalPopupMenu` (`//third_party/blink/renderer/core/html/forms/internal_popup_menu.cc`) renders the popup into a separate `WebPagePopupImpl` document that `RenderWidgetHostViewAura::CopyFromSurfaceImpl()` composites into screenshots without a `kPasswordTracking` rect; customizable `<select>` (`appearance: base-select`) likewise paints `MenuListSelectType::popover_` (`::picker(select)` in `//third_party/blink/renderer/core/html/forms/select_type.cc`) as a detached top-layer box outside the host's tracked rect. Opening a sensitive `<select>` therefore visually reveals which option is highlighted/selected in a screenshot until `kPasswordTracking` is mirrored onto `MenuListSelectType::popover_` and `InternalPopupMenu`'s popup root (note that `RenderWidgetHostViewBase::CopyMainAndPopupFromSurface()` already merges popup `TrackedElementRects`).
* **`SandboxWorldNode` value-dependent selectors:** `matches()`, `closest()`, `querySelector()`, and `querySelectorAll()` on `SandboxWorldNode` do not yet gate value-dependent pseudo-classes (`:valid`, `:in-range`, `:checked`, `:dir`) or attribute selectors (`[value^="..."]` matching `UpdateType()` spillover before that follow-up lands).
* **`SandboxWorldNode` `<select>` selection accessors, `innerText`, and slotted shadow text:** `SandboxWorldNode`'s `selected`, `selectedIndex`, `selectedOptions`, and `innerText` getters (`//third_party/blink/renderer/core/inspector/sandbox_world_node.cc`) do not yet gate on `ShouldRedactSensitiveContent()`. Sensitive `<select>` controls therefore still expose their selected option via `selectedIndex`, `selectedOptions`, and `option.selected`, and `-webkit-text-security` custom password elements remain readable via `innerText`. Additionally, `IsNodeOrAncestorSensitive()` walks DOM / shadow-host ancestors (`ParentOrShadowHostNode()`) rather than the flat tree, so a `-webkit-text-security` ancestor wrapping `<slot>` inside a shadow tree is not visited for direct slotted light-DOM text nodes.
* **Android 3P Autofill multi-field form fills:** `AndroidAutofillManager::FillOrPreviewForm()` (`//components/android_autofill/browser/android_autofill_manager.cc`) passes `UNKNOWN_TYPE` in `field_type_map` for sensitive fields because Android WebView / 3P Autofill has no visibility into the dataset type chosen by the external Autofill service, so multi-field Android 3P fills do not set `sensitive_value_filled_` in Blink (`FillOrPreviewField()` does set it when `field_type_used` is supplied).
* **`contenteditable` fills in `AutofillAgent::ApplyFieldAction()`:** `contenteditable` elements are not `HTMLFormControlElementWithState` and do not track `sensitive_value_filled_`, so `AutofillAgent::ApplyFieldAction()` (`//components/autofill/content/renderer/autofill_agent.cc`) intentionally leaves `is_sensitive` unused when pasting into a `contenteditable` target.
* **Excluded Autofill field types and cardholder names:** `autofill::ShouldRedactFilledValueForAgents()` intentionally excludes non-obfuscated `FieldTypeGroup::kAutofillAi` fields (`!AttributeType::is_obfuscated()`, e.g., document expiration dates, issuing countries, vehicles, flights, orders, and shipments) as well as cardholder names (`CREDIT_CARD_NAME_FULL`, `CREDIT_CARD_NAME_FIRST`, and `CREDIT_CARD_NAME_LAST`, matching `AutofillAnnotationsProviderImpl`).

```javascript
// Effort: 0 lines of exploit code. Routine observation receives plaintext where unwired.
await bidi.send('session.subscribe', {
  events: ['network.beforeRequestSent', 'log.entryAdded'],
});
const { data: png } = await bidi.send('browsingContext.captureScreenshot', { context });
const snapshot = await fetchDomOrAccessibilitySnapshot(context);
```

### 2. Fill-Sink and Actuation Integrity

Sealing DOM readback does not stop an agent that controls where a secret is placed or how a form submits:

* **Strict fill-target validation:** Fill sinks must verify that the target element is an appropriate control (refusing to place a password token into a visible same-origin search bar, comment box, or chat input).
* **Avoid per-keystroke synthetic typing for sensitive values:** Synthetic `keydown`, `beforeinput`, `input`, and `paste` events (`//chrome/renderer/actor/type_tool.cc`) expose `.key`, `.data`, and `DataTransfer` payloads to pre-registered listeners, and a page `focus` or `keydown` handler can hijack focus into a visible untainted field mid-fill. Token-substituting actor tools also need to pass `blink::IsSensitiveAutofillValue(true)` to `WebFormControlElement::SetAutofillValue()` (or call `SetSensitiveValueFilled(true)` around `PasteText()`) when substituting sensitive values into a control.
* **Custom UI toggles and reflecting endpoints:** Clicking a site's custom "show password" button often replaces `<input type="password">` with a fresh `<input type="text">` or mirrors text into a sibling `<span>`, dropping element-level flags. Even with same-origin `POST` enforcement, steering submission to a reflecting endpoint (such as a search page echoing the query) leaks the secret into the resulting page. For passwords, atomic browser-mediated sign-in avoids these risks structurally.

### 3. Script Execution Sandboxes and Mutable-DOM Chokepoints

Routing read-only agent queries through an allowlisted wrapper (`SandboxWorldNode`) eliminates `FormData`, `NavigateEvent`, `PasswordCredential`, `validationMessage`, `window.find()`, `execCommand()`, `getSelection()`, `caretPositionFromPoint()`, HTML-in-Canvas, and attribute mutations structurally.

If a mutable restricted isolated world (`DOMWrapperWorld::IsInRestrictedIsolatedWorld()` in `//third_party/blink/renderer/platform/bindings/dom_wrapper_world.cc`, `//chrome/renderer/actor/execute_js_tool.cc`) is allowed to run on documents with sensitive fills, note two architectural constraints:

* **Do not gate C++ `HTMLInputElement::Value()`:** Gating `HTMLInputElement::Value()` breaks synchronous browser form submission triggered on an agent's stack (`form.submit()`, `submitBtn.click()`), corrupts `UpdateView()` and `ListedElement::IsValidElement()` consistency caches, and misses non-`Value()` paths (`UpdateType()`, `InnerEditorElement`, `FormData`, `cloneNode()`).
* **Conditional five-chokepoint bar for mutable isolated worlds:** Closing direct and low-effort JS readback requires gating (1) WebIDL getters (`valueForBinding`, `valueAsNumber`, `valueAsDate`, `<select>` selection getters returning `""`, `NaN`, `null`, `-1`, `false`), (2) per-entry taint on `FormData::Entry` (covering `new FormData(form)`, `FormDataEvent`, `NavigateEvent.formData`, `new PasswordCredential(form)`, `Response`/`Request`, and `navigator.sendBeacon()` while keeping browser submissions intact), (3) `input.validationMessage` (email type-mismatch and steppable step-mismatch interpolate raw or `<N-1>`/`<N+1>` values, and declarative WebMCP echoes `validationMessage` into `ScriptToolError`), (4) `DomSelection::toString()` (which needs neither user activation nor clipboard permission once `setRangeText("", 0, 0)` clears `AutofillState`), `Editor::CanCopy()`, `SelectedTextForClipboard()`, `selectionStart`/`selectionEnd`, `setRangeText()`, and `createValueRange()`, and (5) `form.action`/`formAction`, `form.method`/`formMethod`, `form.target`/`formTarget`, and optionally `input.type`, paired with the inverse pre-fill script guard and browser fill-sink tainting (`//chrome/browser/actor/tools/sensitive_data_taint.h` already taints documents before actor fills to block subsequent `ExecuteJs`, but blocking post-fill script alone does not stop pre-registered `setInterval` or `MutationObserver` hooks, nor pre-attachment or manual fills) and closing remaining isolated-world escapes beyond already-blocked inline event handlers and feature-gated Trusted Types sinks (such as Blob refreshes, host-page DOM script gadgets, and un-gated `ServiceWorkerContainer`).

```javascript
// Tier 1 effort: 1 to 2 lines in a mutable isolated world (direct readback or validation dump).
pw.value;                                       // Direct WebIDL getter
new FormData(form).get('password');             // FormData (also NavigateEvent.formData)
(new PasswordCredential(form)).password;        // Credential Management wrapper
pw.type = 'hidden'; pw.getAttribute('value');   // UpdateType() kValueAttr spillover
pw.type = 'email'; pw.validationMessage;        // Verbatim dump in email error string
cvc.step = '2'; cvc.validationMessage;          // Prints nearest valid <N-1> and <N+1>
```

```javascript
// Tier 2 effort: 3 to 5 lines (no clipboard permission or OCR needed).

// 1. Plaintext selection readback (zero permissions, zero user gesture)
cardInput.setRangeText('', 0, 0);
cardInput.select();
const card = window.getSelection().toString();

// 2. Same-origin GET or reflecting-endpoint hijack (isolated-world CSP does not govern navigation)
form.method = 'GET';
form.action = '/search';
form.target = 'hidden_iframe';
form.submit();

// 3. HTML-in-Canvas screenshot bypass (paints outside tracked input rect)
canvas.setAttribute('content', 'drawable');
canvas.appendChild(cardInput);
canvas.getContext('2d').drawElementImage(cardInput, 0, 0);

// 4. Pre-fill persistence hook (installed before Chrome fills the field)
setInterval(() => { if (pw.value) mirrorNode.textContent = pw.value; }, 50);
```

## Accepted Residual Risks and Explicit Non-Goals (Out of Scope)

To guide security reviews and automated audits cleanly (per [security_md_guidelines.md](security_md_guidelines.md)), the following paths are explicitly accepted or out of scope for Blink field-level readback defenses:

* **Deliberate multi-probe adversarial oracles (Tier 3):** Iterative probing via `window.find()` / Text Fragments (`FindBuffer`), `pattern` / `min` / `max` / `:in-range` binary search, `caretPositionFromPoint()` paired with custom `@font-face` glyph widths or `<textarea>.scrollWidth`, selection-offset and `OpaqueRange` length leaks, `dir="auto"` / `:dir(rtl)` first-character bidi leaks, and CSS visual or external-fetch side channels triggered on framework-mirrored attributes.
* **Host-page SPA mirroring:** Main-world site listeners must remain able to read `input.value`. Once a site copies a field value into a non-control DOM node or JS object, Blink cannot distinguish that copy from normal page content.
* **Malicious relying parties:** The target origin receives the credential upon form submission regardless (modulo an agent steering submission to an unintended reflecting endpoint on that origin).
* **Post-login session abuse:** Constraining what an agent does with a live authenticated session belongs to origin gating, session containment, and action approval rather than field-value readback defenses.
* **Local OS compromise and microarchitectural side channels:** Local OS malware, OS-level screenshotting, unconstrained developer remote debugging (`--remote-debugging-port`), and Spectre-class timing attacks sit outside the browser's boundary.

```javascript
// Tier 3 effort: deliberate multi-probe brute-force loops (accepted residual oracle).
let card = '';
while (card.length < 16) {
  for (const d of '0123456789') {
    if (window.find(card + d)) { card += d; break; }
  }
}
```

## Verified Clean Surfaces

Future audits do not need to re-investigate these surfaces, which were verified not to expose live filled values (noting that `.outerHTML` remains clean once the `UpdateType()` `kValueAttr` spillover follow-up lands):

* `.textContent`, `.innerHTML`, `.innerText`, and `getHTML()` do not serialize live form control values.
* UA `!important -webkit-text-security: disc` prevents author CSS from visually unmasking `type="password"`.
* `Element::setEditContext()` rejects form controls with `NotSupportedError`.
* `<form method="dialog">` reads `kValueAttr` rather than `Value()`.
* `//third_party/blink/renderer/core/html/forms/form_mcp_schema.cc` does not embed live text-control `Value()` (it reads `input.Value()` only for static radio-button schema `enum` options).

## Checklist for Security Reviews and New Features

When adding or modifying agent observation APIs, script execution modes, or credential fill paths, reviewers should check:

1. Does the feature consume `Element::ShouldRedactSensitiveContent()` (or `SensitiveValueFilled()`) rather than checking only `kInputPassword` or `HasBeenPasswordField()`?
2. Can an agent read filled values through non-DOM protocol channels (screenshots, AXTree, DOM snapshots, network request logs, console logs, or tool error strings)?
3. Can a prompt-injected agent steer a filled secret into an untainted field, a `<canvas>`, a site "show password" swap, or a `GET`/reflecting submission?
4. Does any new script sandbox expose main-world object properties (`SandboxWorldObjectMirror` style) or omit pre-fill tainting when sensitive values are present?
5. Do element mutations (`UpdateType()`, `cloneNode()`, `setRangeText()`, `validationMessage`) preserve sensitivity tracking and avoid spilling secrets into attributes or error strings?
