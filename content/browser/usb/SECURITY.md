# WebUSB Browser Broker Security Notes

Supplemental security facts for `//content/browser/usb/*` (excluding test-only
code), supplementing
[services/device/SECURITY.md](/services/device/SECURITY.md) for general Web
Device APIs security, and Chromium's
[Security for Agents](/docs/security/security-for-agents.md). Before filing a
bug, review Security for Agents to double-check your findings.

## Threat Model & Problem Patterns

- **Protected Interface Filtering & Intentional Exemptions**: Protected USB
  interface classes (such as HID, Mass Storage, Smart Card, Video, and Wireless
  Controllers) must be blocked by default. Exemptions are intentionally granted
  only to authorized isolated contexts with unrestricted USB, Chrome Apps, and
  allowlisted privileged extensions (such as ChromeOS HID and Smart Card
  extensions).
- **Chooser Activation & Service-Worker Restrictions**: Reject device chooser
  requests from service workers and require an active document with
  browser-verified transient user activation so inactive frames or background
  workers cannot trigger choosers or consume gestures from newly committed
  documents.
- **Asynchronous Enumeration & Revocation**: Re-check current device permissions
  before returning asynchronous enumeration results, and immediately close
  active device connections when permission is revoked.
- **Opaque-Origin Enforcement Scope**: Opaque-origin checks currently inspect
  the top-level document origin rather than walking every intermediate ancestor;
  enforcement across the full ancestor chain is the target invariant.
