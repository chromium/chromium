---
name: google_apis/check-is-successful-error-code-in-process-url-fetch-results
description: "In UrlFetchRequestBase::ProcessURLFetchResults overrides, do not rely on !response_head or response_head == nullptr to detect request failures."
rubric: correctness
severity: should_fix
---

**Rule.** In `UrlFetchRequestBase::ProcessURLFetchResults` overrides, do not rely
on `!response_head` or `response_head == nullptr` to detect request failures.
Before processing or deserializing the response payload, check `GetErrorCode()`
via `IsSuccessfulErrorCode(GetErrorCode())` or explicit status-code handling,
or forward `GetErrorCode()` straight to the callback.

**Why.** UrlFetchRequestBase::ProcessURLFetchResults is invoked whenever a
request completes without authentication errors, including HTTP error responses
(such as 400 Bad Request or 500 Internal Server Error) where response_head is
non-null. Checking only !response_head allows HTTP error responses to fall
through into payload parsing logic, causing deserialization failures or
incorrect success handling.

## Examples

Bad:

```cpp
void CreateContactRequest::ProcessURLFetchResults(
    const network::mojom::URLResponseHead* response_head,
    base::FilePath response_file,
    std::string response_body) {
  if (!response_head) {
    RunCallbackOnPrematureFailure(GetErrorCode());
    OnProcessURLFetchResultsComplete();
    return;
  }
  // Fails on HTTP 4xx/5xx: response_head is non-null, so error bodies are
  // mistakenly parsed as successful payloads.
  std::optional<Person> person = ParsePerson(response_body);
  // ...
}
```

Good:

```cpp
void CreateContactRequest::ProcessURLFetchResults(
    const network::mojom::URLResponseHead* response_head,
    base::FilePath response_file,
    std::string response_body) {
  ApiErrorCode error = GetErrorCode();
  if (!IsSuccessfulErrorCode(error)) {
    RunCallbackOnPrematureFailure(error);
    OnProcessURLFetchResultsComplete();
    return;
  }
  std::optional<Person> person = ParsePerson(response_body);
  // ...
}
```
