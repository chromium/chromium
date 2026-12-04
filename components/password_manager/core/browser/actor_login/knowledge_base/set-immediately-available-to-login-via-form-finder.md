---
name: components/password_manager/core/browser/actor_login/set-immediately-available-to-login-via-form-finder
description: >-
  When populating password-based actor_login::Credential instances in production
  services or fetchers, determine immediatelyAvailableToLogin dynamically via
  ActorLoginFormFinder rather than hardcoding true or false.
rubric: correctness
severity: should_fix
---

**Rule.** When constructing, populating, or returning password-based
(`CredentialType::kPassword`) `actor_login::Credential` instances in actor login
services, delegates, or fetchers (such as `GetCredentials()`), evaluate
`immediatelyAvailableToLogin` dynamically by checking whether an eligible
sign-in form exists on the page (e.g., via
`ActorLoginFormFinder::GetSigninFormManager()`). Do not hardcode
`immediatelyAvailableToLogin` to `true` without verifying page readiness, and
do not hardcode it to `false` when sign-in forms may be present.

Not a violation: Federated credentials (such as those populated by
`ActorLoginFederatedCredentialsFetcher`), which derive `immediatelyAvailableToLogin`
from identity-provider readiness rather than DOM sign-in forms, or unit
tests/test helpers constructing stub/mock `actor_login::Credential` fixtures.

**Why.** `Credential::immediatelyAvailableToLogin` tells actor decision engines
and tools (such as `AttemptLoginTool`) whether interactive sign-in forms are
detected and actionable on the current page. Hardcoding it to `true` causes
premature login attempts on pages without forms, while hardcoding it to `false`
filters out valid credentials or aborts login with `kLoginNotLoginPage`.

## Examples

Bad:

```cpp
// Hardcoding true or false unconditionally in production password fetchers:
actor_login::Credential credential;
credential.type = actor_login::CredentialType::kPassword;
credential.username = username_;
credential.immediatelyAvailableToLogin = true;
```

Good:

```cpp
// Compute dynamically via ActorLoginFormFinder:
bool has_signin_form =
    actor_login::ActorLoginFormFinder::GetSigninFormManager(
        form_finder_result.eligible_managers) != nullptr;
credential.immediatelyAvailableToLogin = has_signin_form;
```
