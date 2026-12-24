# Blink Renderer Inspector Security

`//third_party/blink/renderer/core/inspector/` (along with `//third_party/blink/renderer/core/probe/` and Blink module inspector agents under `//third_party/blink/renderer/modules/`, excluding `*_test.cc`) runs in the sandboxed Renderer process and does not defend against compromise of its own renderer process. It inherits the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md), [Security for Agents](/docs/security/security-for-agents.md), and [Protecting Sensitive Form Field Values from Automated Agents](/docs/security/sensitive-field-values.md).

## Security Boundaries

*   **Untrusted session containment:** Untrusted CDP sessions receive only allowlisted Blink inspector agents and restricted per-command and outbound-header capabilities, preventing cross-origin leaks or forbidden request overrides when frames share a renderer process (authoritative target-attachment and host-file checks are enforced in the Browser process).
*   **Side-effect-free IO-thread V8 interrupts:** Commands dispatched via IO-thread V8 execution interrupts must remain strictly limited to side-effect-free operations that never execute page JavaScript or mutate DOM/style state during an interrupt.

## Local Non-Bugs

*   **Intra-process tampering, trusted-session inspection, and CDP-only safe crashes:** State manipulation from an already-compromised renderer without crossing a process boundary, direct C++ unit-test calls bypassing Browser-side CDP validation, page detection of open DevTools, and CDP-only deterministic safe release `CHECK` or non-V8 `DCHECK` crashes without release memory corruption.
