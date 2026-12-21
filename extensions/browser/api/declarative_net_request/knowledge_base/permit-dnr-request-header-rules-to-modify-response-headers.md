---
name: extensions/permit-dnr-request-header-rules-to-modify-response-headers
description: "In Declarative Net Request (DNR) rule validation and indexing, do not reject or disallow rules that match on request headers (requestHeaders or excludedRequestHeaders) from modifying response headers (responseHeaders or response_headers_to_modify)."
rubric: correctness
severity: should_fix
---

**Rule.** In Declarative Net Request (DNR) rule validation and indexing, do not
reject or disallow rules that match on request headers (`requestHeaders` or
`excludedRequestHeaders`) from modifying response headers (`responseHeaders` or
`response_headers_to_modify`). Because request header conditions are evaluated
during request dispatch before response headers are received, matching request
headers to modify response headers is valid; only reject rules that match on
response headers and attempt to modify request headers
(`ERROR_RESPONSE_HEADER_RULE_CANNOT_MODIFY_REQUEST_HEADERS`).

**Why.** Network request stages occur sequentially: request headers are
determined during the `onBeforeSendHeaders` stage before response headers arrive
in `onHeadersReceived`. Because request header conditions are already known and
evaluated when response headers arrive, rules conditioned on request headers can
safely modify response headers. Conversely, modifying request headers after
response headers arrive is impossible because the request has already been
dispatched to the network.

## Examples

Bad:

```cpp
// Bad: Erroneously rejecting request header matching rules that modify response headers.
if (parsed_rule.action.response_headers) {
  if (!indexed_rule->request_headers.empty() ||
      !indexed_rule->excluded_request_headers.empty()) {
    return ParseResult::
        ERROR_REQUEST_HEADER_RULE_CANNOT_MODIFY_RESPONSE_HEADERS;
  }
  indexed_rule->response_headers_to_modify =
      std::move(*parsed_rule.action.response_headers);
  PopulateHeaderRegexOptions(indexed_rule->response_headers_to_modify);
}
```

Good:

```cpp
// Good: Allow request header matching to modify response headers; only reject the reverse.
if (parsed_rule.action.response_headers) {
  indexed_rule->response_headers_to_modify =
      std::move(*parsed_rule.action.response_headers);
  PopulateHeaderRegexOptions(indexed_rule->response_headers_to_modify);
}

if (rule.has_response_headers_condition() &&
    rule.has_modify_request_headers_action()) {
  return ParseResult::ERROR_RESPONSE_HEADER_RULE_CANNOT_MODIFY_REQUEST_HEADERS;
}
```
