# Login Screen Extensions APIs Security Model

The ChromeOS-only APIs under `//chrome/browser/chromeos/extensions/login_screen`
(`chrome.login`, `chrome.loginScreenStorage`, and `chrome.loginState`) are
restricted to a small, hard-coded allowlist of enterprise policy-force-installed
authentication extensions (see
`//chromeos/ash/experiences/extensions/common/api/_permission_features.json` and
`//extensions/common/api/_behavior_features.json`).

## Trust Model and Operating Assumptions

* **Single login-screen provider per device:** Managed devices are designed to
  deploy only one login-screen authentication provider at a time (typically a
  vendor's login-screen extension paired with its in-session counterpart).
  Multiple login-screen authentication extensions cannot operate simultaneously
  on the same device—login-screen UI presentation and session lifecycle
  management are single-provider by design. Accordingly, isolation between
  distinct allowlisted login-screen extensions co-installed on the same device
  is not a security boundary of this component.
* **Intentional cross-extension handoff and active-session behavior:**
  Bidirectional data handoff between a vendor's login-screen and in-session
  extensions (including calling `chrome.loginScreenStorage.storeCredentials()`
  while a user session is active, for lock-screen switching and logout cleanup)
  is intentional. Only persistent writes
  (`chrome.loginScreenStorage.storePersistentData()`) are restricted by
  `session_manager` to when no user session is active.

## Enforced Security Boundaries

* Non-allowlisted or non-policy-installed extensions and web renderers must not
  gain access to these APIs.
* `chrome.loginScreenStorage.storePersistentData()` must not succeed while a
  user session is active.
* Login-screen and lock-screen extension restrictions (such as content script
  URL restrictions and `chrome.storage` restrictions) must remain enforced.
