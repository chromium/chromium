---
name: webapps/use-manifest-id-strong-type
description: >-
  Check when WebApps C++ parameters, fields, return types, or comparisons use
  raw GURL instead of webapps::ManifestId.
rubric: correctness
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment2 -->

**Rule.** Use `webapps::ManifestId` (the strong type alias for
`ValidManifestId`) instead of raw `GURL` for manifest ID parameters, fields, and
return values. When parsing untrusted or unvalidated URLs, call
`webapps::ManifestId::Create()` instead of calling the checking
`webapps::ManifestId(GURL)` constructor. Never compare `manifest_id.value()`
directly against a raw `GURL` that might contain a `#ref` fragment. Instead,
compare `webapps::ManifestId` values directly or normalize raw URLs with
`ManifestId::Create()` or `GetWithoutRef()`.

**Do not flag.** Do not flag `ValidManifestId(...)` or
`webapps::ManifestId(...)` constructor calls on already-validated
`blink::Manifest` fields (such as `manifest.id()`) or compile-time constants.

**Why.** Raw `GURL` values can be empty, invalid, or retain `#ref` fragments
that break app identity matching and cause lookup bugs. Calling the explicit
`ValidManifestId(GURL)` constructor on an invalid URL triggers a `CHECK` crash,
whereas `ManifestId::Create()` returns `std::nullopt`.

## Examples

Bad:

```cpp
bool MatchesBannerApp(const GURL& raw_manifest_id,
                      const webapps::WebAppBannerData& banner_data) {
  // A raw GURL can be invalid or carry a #ref fragment.
  return banner_data.manifest_id.value() == raw_manifest_id;
}
```

Good:

```cpp
bool MatchesBannerApp(const webapps::ManifestId& manifest_id,
                      const webapps::WebAppBannerData& banner_data) {
  return banner_data.manifest_id == manifest_id;
}

std::optional<webapps::ManifestId> ParsePolicyManifestId(
    std::string_view policy_manifest_id) {
  return webapps::ManifestId::Create(policy_manifest_id);
}

webapps::ManifestId ManifestIdFromValidatedManifest(
    const blink::Manifest& manifest) {
  return webapps::ManifestId(manifest.id());
}
```
