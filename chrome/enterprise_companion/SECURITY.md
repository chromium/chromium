# Security Guidance for //chrome/enterprise_companion

`//chrome/enterprise_companion` (Chrome Enterprise Companion App, CECA) is a
system-wide elevated daemon (running as `NT AUTHORITY\SYSTEM` on Windows and
`root` on macOS and Linux) that performs device enrollment and cloud policy
fetching for `//chrome/updater` and Chrome Browser. For general Chromium
security guidance, see [Security for Agents][security-for-agents], the
[Chrome Security FAQ][faq], and
[//chrome/updater/SECURITY.md][updater-security].

## Security Boundaries

* **Standard user or sandbox to `SYSTEM` / `root`:** An unprivileged local
  user (`Medium` integrity or lower on Windows, non-`root` UID on macOS and
  Linux) or a process inside a Chromium sandbox (`Low`, `Untrusted`, or
  `AppContainer` integrity on Windows; sandboxed processes on macOS and Linux)
  must not be able to execute arbitrary code or modify arbitrary files or
  registry keys as `SYSTEM` / `root`.

## Non-Boundaries / Out of Scope

Issues that require any of the following preconditions or show only the
following effects are working as intended (or functional `Type=Bug` issues)
and are not security vulnerabilities:

* **Administrator or `System`-integrity accounts on Windows:** Transitions
  from an elevated administrator (`High` integrity) or from another process
  already running at `System` integrity (such as `LocalService`,
  `NetworkService`, or `NT SERVICE\*` Session 0 services) to `SYSTEM` are not
  a security boundary defended by CECA. Do not assume code execution in an
  administrator or `System`-integrity service context as an attacker starting
  point.
* **`root` on macOS and Linux:** `root` to `root` is not a security boundary.
* **Manually running CECA as an unprivileged user:** In production, CECA runs
  system-wide (`SYSTEM` / `root`), and per-user updaters skip policy fetches.
  Scenarios that rely on launching `enterprise_companion` at `Medium`
  integrity (or as a non-`root` user) against a same-integrity or same-user
  peer do not apply to shipped installs.
* **Local DoS, enterprise policy bypasses, or handle closure without privilege
  escalation:** Local IPC inputs or pipe squatting that only prevent policy
  fetches, bypass enterprise policies on desktop OSes, trigger a controlled
  crash (such as a `CHECK` failure), or close handles without demonstrating
  privilege escalation or memory corruption are not security vulnerabilities.

[security-for-agents]: https://chromium.googlesource.com/chromium/src/+/main/docs/security/security-for-agents.md
[faq]: https://chromium.googlesource.com/chromium/src/+/main/docs/security/faq.md
[updater-security]: https://chromium.googlesource.com/chromium/src/+/main/chrome/updater/SECURITY.md
