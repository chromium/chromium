# Chrome WebUSB Delegate, Chooser & Permission Context Security Notes

Supplemental security facts for `//chrome/browser/usb/*` (excluding test-only
code), supplementing
[services/device/SECURITY.md](/services/device/SECURITY.md) for general Web
Device APIs security, and Chromium's
[Security for Agents](/docs/security/security-for-agents.md). Before filing a
bug, review Security for Agents to double-check your findings.

## Threat Model & Problem Patterns

- **Hardware Blocklist Enforcement**: Enforce the USB hardware blocklist (such
  as FIDO security keys) during both permission checks and chooser display.
  Blocklist entries may only be bypassed by authorized isolated contexts with
  unrestricted USB or auto-granted privileged extensions.
- **Profile-Scoped Storage-Partition Isolation**: Because USB device permissions
  are stored at the profile level, block guest contexts and HTTP/HTTPS pages in
  non-default `StoragePartition`s from using WebUSB so isolated partitions
  cannot share grants with the default profile.
- **Untrusted Hardware Landing Page URLs**: Hardware-supplied WebUSB landing
  page URLs are untrusted external inputs; require them to be valid,
  HTTP/HTTPS, and potentially trustworthy before showing notifications that open
  them.
- **Intentional Filters & Extension Exemptions**: Mass-storage-only devices are
  hidden from the chooser unless allowed by ChromeOS enterprise detachable
  device allowlists. Service-worker WebUSB access is restricted to extensions,
  and allowlisted privileged extensions (such as ChromeOS HID and Smart Card
  extensions) intentionally receive elevated WebUSB access.
