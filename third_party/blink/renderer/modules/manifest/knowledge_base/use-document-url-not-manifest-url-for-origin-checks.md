---
name: manifest/use-document-url-not-manifest-url-for-origin-checks
description: >-
  Check when ManifestParser or ManifestManagerHost uses manifest_url or
  manifest_url_ in origin, same-site, migration, or security comparisons.
rubric: security
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment17 -->

**Rule.** Compare manifest security, migration, and site-isolation constraints
against `document_url_` (in `ManifestParser`), `document_url` or
`GetLastCommittedOrigin()` (in `ManifestManagerHost`), or `manifest_id`, never
`manifest_url`. Use `manifest_url_` and `manifest_url` only as the base URL for
relative URL resolution and manifest fetch provenance checks.

**Why.** Manifests can be served from a CDN or a different origin than the
installing document. Origin or same-site checks against `manifest_url` break
cross-origin manifest hosting and compare against the wrong origin.

## Examples

Bad:

```cpp
// In ManifestParser::ParseMigrateFrom(): wrongly checks same-site against manifest_url_.
KURL manifest_id = KURL(manifest_url_, manifest_id_str);
if (!SecurityOrigin::Create(manifest_id)
         ->IsSameSiteWith(SecurityOrigin::Create(manifest_url_).get())) {
  AddErrorInfo("migrate_from entry ignored.");
  continue;
}

// In ManifestManagerHost::ValidateParsedManifestFromString(): checks manifest_url origin.
if (!url::Origin::Create(manifest_url).IsSameOriginWith(manifest->GetOrigin())) {
  mojo::ReportBadMessage("Manifest origin mismatch.");
  return std::nullopt;
}
```

Good:

```cpp
// In ManifestParser::ParseMigrateFrom(): resolve with manifest_url_, check document_url_.
KURL manifest_id = KURL(manifest_url_, manifest_id_str);
if (!SecurityOrigin::Create(manifest_id)
         ->IsSameSiteWith(SecurityOrigin::Create(document_url_).get())) {
  AddErrorInfo("migrate_from entry ignored, id should be same site as document.");
  continue;
}

// In ManifestManagerHost::ValidateParsedManifestFromString(): use manifest_url only
// for fetch provenance, and anchor origin checks to document_url.
if (manifest->manifest_url() != manifest_url) {
  mojo::ReportBadMessage("Returned manifest has incorrect manifest URL");
  return std::nullopt;
}
url::Origin document_origin = url::Origin::Create(document_url);
if (!document_origin.IsSameOriginWith(manifest->GetOrigin())) {
  mojo::ReportBadMessage("Manifest origin must match the document origin.");
  return std::nullopt;
}
```
