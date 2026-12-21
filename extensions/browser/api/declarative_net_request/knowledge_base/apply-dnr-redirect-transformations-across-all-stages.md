---
name: extensions/apply-dnr-redirect-transformations-across-all-stages
description: "When handling or attributing network redirects in WebRequest event routing and Declarative Net Request (DNR): 1."
rubric: correctness
severity: should_fix
---

**Rule.** When handling or attributing network redirects in WebRequest event
routing and Declarative Net Request (DNR):
1. Apply redirect URL transformations (such as GetNewUrl) consistently across all stages where DNR actions execute, including both OnBeforeRequest and OnHeadersReceived, rather than passing raw action.redirect_url values to downstream handlers like RedirectRequestAfterHeadersReceived.
2. When tracking the initiating extension ID for redirects, plumb the extension_id out-parameter through all redirect-capable response merger helpers (MergeOnHeadersReceivedResponses alongside MergeOnBeforeRequestResponses).

**Why.** Redirects in WebRequest can be triggered during both initial request
dispatch (onBeforeRequest) and after inspecting response headers
(onHeadersReceived). Handling URL transformations or extension ID tracking only
during onBeforeRequest causes header-matched redirects to bypass URL
canonicalization or fail to attribute the redirecting extension (e.g. for Web
Accessible Resources checks).

## Examples

Bad:

```cpp
// 1. Missing DNR redirect URL transformation in OnHeadersReceived:
extension_web_request_api_helpers::RedirectRequestAfterHeadersReceived(
    *action.redirect_url, **override_response_headers,
    preserve_fragment_on_redirect_url);

// 2. Missing extension_id out-parameter in OnHeadersReceived delta merging:
} else if (blocked_request.event == EventTypes::kOnHeadersReceived) {
  helpers::MergeOnHeadersReceivedResponses(
      *request, blocked_request.response_deltas,
      blocked_request.original_response_headers.get(),
      blocked_request.override_response_headers, blocked_request.new_url,
      &ignored_actions, &response_headers_modified, &matched_dnr_actions);
}
```

Good:

```cpp
// 1. Apply GetNewUrl transformation in OnHeadersReceived:
extension_web_request_api_helpers::RedirectRequestAfterHeadersReceived(
    GetNewUrl(action.extension_id, action.redirect_url.value(),
              browser_context),
    **override_response_headers, preserve_fragment_on_redirect_url);

// 2. Plumb extension_id out-parameter in OnHeadersReceived delta merging:
} else if (blocked_request.event == EventTypes::kOnHeadersReceived) {
  helpers::MergeOnHeadersReceivedResponses(
      *request, blocked_request.response_deltas,
      blocked_request.original_response_headers.get(),
      blocked_request.override_response_headers, blocked_request.new_url,
      &extension_id, &ignored_actions, &response_headers_modified,
      &matched_dnr_actions);
}
```
