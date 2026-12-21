---
name: extensions/abort-dnr-ruleset-evaluation-for-file-urls-without-file-acce
description: "When matching or evaluating Declarative Net Request (DNR) rulesets against file:// URLs, return false to abort ruleset evaluation completely if the extension lacks explicit file access permissions (!util::AllowFileAccess(...))."
rubric: safety
severity: should_fix
---

**Rule.** When matching or evaluating Declarative Net Request (DNR) rulesets
against file:// URLs, return false to abort ruleset evaluation completely if the
extension lacks explicit file access permissions (!util::AllowFileAccess(...)).
Do not rely on setting host_permission_access = PageAccess::kDenied, because DNR
block and allow rules bypass host permission checks.

**Why.** Unlike redirect rules, Declarative Net Request block and allow rules do
not require host permissions. Setting host permissions to PageAccess::kDenied
only suppresses redirect actions while permitting block and allow rules to
evaluate and intercept local file requests without user-granted file access.

## Examples

Bad:

```cpp
if (request.url.SchemeIsFile() &&
    !util::AllowFileAccess(ruleset.extension_id, browser_context_)) {
  host_permission_access = PageAccess::kDenied;
  if (ruleset.matcher->host_permissions_always_required() ==
      HostPermissionsAlwaysRequired::kTrue) {
    return false;
  }
}
```

Good:

```cpp
if (request.url.SchemeIsFile() &&
    !util::AllowFileAccess(ruleset.extension_id, browser_context_)) {
  return false;
}
```
