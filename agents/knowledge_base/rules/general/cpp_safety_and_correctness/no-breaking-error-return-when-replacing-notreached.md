---
name: general/no-breaking-error-return-when-replacing-notreached
rubric: correctness
severity: should_fix
---

**Rule.** When replacing legacy NOTREACHED() assertions in parsers or handlers
of external, OS, or third-party data formats, do not introduce breaking behavior
changes by returning an error (such as return false;). Unless all callers are
audited to handle failure gracefully, continue with best-effort parsing and
report the unexpected case through a channel that reaches developers:

- `base::debug::DumpWithoutCrashing()` with crash keys (`SCOPED_CRASH_KEY_*`)
  for an unexpected case that is not an invariant, such as an OS API or file
  returning an undocumented value.
- `CHECK(cond, base::NotFatalUntil::MNNN)` or
  `NOTREACHED(base::NotFatalUntil::MNNN)` when the case is an invariant that
  should become fatal in a future milestone.
- A UMA histogram when only the frequency of the case matters.

Do not suggest `LOG(WARNING)` or `LOG(ERROR)` for this: logs are not uploaded
with crash reports, and the style guide asks to remove logging before check-in
(styleguide/c++/c++.md#logging, styleguide/c++/checks.md). Use `DVLOG(1)` only
for local developer debugging, in addition to one of the reports above.

**Why.** Historically, NOTREACHED() was non-fatal in release builds, allowing
existing callers to succeed by silently falling through unhandled fields or
unexpected variant types. Replacing it with an early error return can break
existing callers and cause production regressions.

## Examples

Bad:

```cpp
switch (pv.get().vt) {
  case VT_LPWSTR:
    properties->set_app_id(pv.get().pwszVal);
    break;
  default:
    return false;
}
```

Good:

```cpp
switch (pv.get().vt) {
  case VT_LPWSTR:
    properties->set_app_id(pv.get().pwszVal);
    break;
  default:
    // Skip unknown types and report them so that support for them can be
    // added.
    SCOPED_CRASH_KEY_NUMBER("AppUserModel", "variant_type", pv.get().vt);
    base::debug::DumpWithoutCrashing();
    break;
}
```
