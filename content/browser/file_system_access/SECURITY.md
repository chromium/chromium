# File System Access Browser Security Notes

Supplemental security facts for `//content/browser/file_system_access/*`
(excluding test-only code), supplementing
[content/SECURITY.md](/content/SECURITY.md) and Chromium's
[Security for Agents](/docs/security/security-for-agents.md). Before filing a
bug, review Security for Agents to double-check your findings.

## Process & Threat Model

- **Browser Process & Compromised Renderer Assumption**: All code in this
  directory runs in the unsandboxed browser process and exposes Mojo IPC
  interfaces (`blink.mojom.FileSystemAccess*`) to untrusted renderer processes.
  Caller origins, `StorageKey`s, and frame/worker eligibility must come from
  browser-side state rather than IPC fields, and invalid renderer inputs must
  be rejected (e.g., via `mojo::ReportBadMessage()`).
- **Sensitive Path Blocklist**: Local file and directory grants are mediated by
  the embedder's `FileSystemAccessPermissionContext`, including the sensitive
  path blocklist and Safe Browsing checks.

## Severity, Working Behavior & Non-Bugs

- **Sensitive Path Blocklist Scope & Severity**: The sensitive path blocklist
  protects well-known OS and browser credential/system directories and is not an
  exhaustive deny-list of every third-party application. All blocklist bypasses
  are treated as either Low Severity (`S3`) security issues (for covered paths
  and applications, per Chromium's
  [Severity Guidelines](/docs/security/severity-guidelines.md#TOC-Low-severity))
  or `type:bug` (for uncovered applications). In particular, reports that a
  third-party application's config directory is not on the sensitive path
  blocklist are not security bugs.
- **File Picker Minimum Window Size**: File System Access pickers in this
  directory (`showOpenFilePicker()`, `showSaveFilePicker()`, and
  `showDirectoryPicker()`, implemented in `file_system_chooser.cc`) do not
  enforce a minimum top-level window size threshold before showing or while
  displaying native file picker dialogs. A native OS file dialog can cover
  popup windows far larger than any practical threshold, and enforcing a fixed
  minimum window size broke legitimate small upload popups in enterprise and
  internal web applications (see crbug.com/592061278 and crbug.com/583188705).
  Reports relying on small popup window dimensions to occlude the triggering
  window behind a native file dialog are therefore working behavior rather than
  a security bug. As a current implementation detail, the 400x300 DIP check
  gated behind `features::kFileChooserMinWindowSize` is disabled by default
  (`FEATURE_DISABLED_BY_DEFAULT`), and `<input type="file">` in
  `//chrome/browser/file_select_helper.cc` shares this check and disabled
  default.
