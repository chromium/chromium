---
name: components/password_manager/core/browser/actor_login/do-not-mix-password-change-flows-into-shared-mqls
description: >-
  Do not pass ActorLoginQualityLoggerInterface from unrelated or uninstrumented
  caller flows unless source distinction and all early error exits are
  instrumented; pass nullptr with a TODO to avoid polluting Actor Login MQLS
  metrics.
rubric: correctness
severity: should_fix
---

**Rule.** When wiring `ActorLoginQualityLoggerInterface` in `actor_login/`
services or helpers (such as `AutomatedPasswordChangeCredentialFiller` or
delegate entry points), do not pass a non-null `mqls_logger` from unrelated or
uninstrumented caller flows unless the logger distinguishes the caller source
and all early error paths are instrumented. If a caller flow is uninstrumented
or early returns bypass logging, pass `/*mqls_logger=*/nullptr` with a tracked
`// TODO(crbug.com/...):` comment until end-to-end logging is wired.

Not a violation: Passing a non-null `ActorLoginQualityLoggerInterface` in the
main Actor Login flow (`ActorLoginServiceImpl`, `ActorLoginDelegateImpl`), or in
a caller flow that explicitly distinguishes its source and logs all early error
exits.

**Why.** `ActorLoginQualityLoggerInterface` powers Actor Login model quality
metrics and dashboards. Emitting logs from unrelated or partially instrumented
entry points—or passing a logger when early error returns skip logging—pollutes
Actor Login telemetry and skews evaluation baselines; passing `nullptr` with a
tracked TODO keeps metrics clean.

## Examples

Bad:

```cpp
// Bad: passing mqls_logger from an unrelated/uninstrumented caller where early
// error returns are not logged.
if (!password_manager) {
  std::move(async_callback).Run(LoginStatusResult::kErrorNoSigninForm);
  return;
}
credential_filler_ = std::make_unique<AutomatedPasswordChangeCredentialFiller>(
    request_origin, credential, password_manager_client, mqls_logger,
    attempt_login_tool_start_time, base::NullCallback(),
    std::move(async_callback),
    password_manager::CloneStoredCredential(credential_));
```

Good:

```cpp
// Good: pass nullptr with a tracked TODO until source distinction and all
// error paths are instrumented.
if (!password_manager) {
  std::move(async_callback).Run(LoginStatusResult::kErrorNoSigninForm);
  return;
}
// TODO(crbug.com/...): Enable MQLS logging once all paths are instrumented.
credential_filler_ = std::make_unique<AutomatedPasswordChangeCredentialFiller>(
    request_origin, credential, password_manager_client,
    /*mqls_logger=*/nullptr, attempt_login_tool_start_time,
    base::NullCallback(), std::move(async_callback),
    password_manager::CloneStoredCredential(credential_));
```
