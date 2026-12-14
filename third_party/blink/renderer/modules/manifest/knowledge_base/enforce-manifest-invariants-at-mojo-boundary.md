---
name: manifest/enforce-manifest-invariants-at-mojo-boundary
description: >-
  Check when ManifestParser or manifest Mojom definitions enforce structural,
  URL, origin, or syntax rules across the renderer-browser Mojo boundary.
rubric: security
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment16 -->

**Rule.** Mirror Blink `ManifestParser` structural, URL, origin, or syntax
invariants at the Mojo boundary when browser code relies on them for security or
`CHECK` assertions. Place intrinsic field invariants in
`Manifest::ValidateInvariants()` (returning `ManifestInvariantError`) or the
nested `StructTraits::Read()` in `manifest_mojom_traits.cc`. Enforce
document-context invariants (such as matching document origin or requested
manifest URL) in `ManifestManagerHost` using `mojo::ReportBadMessage()`.

**Do not flag.** Exempt benign `ManifestParser` normalizations (such as
whitespace trimming, color parsing, or dropping invalid icon sizes) that browser
code does not assume or assert.

**Why.** `ManifestParser` runs in the renderer process, so parser checks alone
do not enforce invariants across the Mojo IPC boundary. Checks in
`manifest_mojom_traits`, `Manifest::ValidateInvariants()`, and
`ManifestManagerHost` enforce those invariants on deserialized `blink::Manifest`
objects.

## Examples

Bad:

```cpp
// In manifest_mojom_traits.cc: trusts renderer DisplayOverrideItem without
// mirroring ManifestParser's kUnframed check for url_patterns.
bool StructTraits<blink::mojom::DisplayOverrideItemDataView,
                  ::blink::Manifest::DisplayOverride>::
    Read(blink::mojom::DisplayOverrideItemDataView data,
         ::blink::Manifest::DisplayOverride* out) {
  blink::mojom::DisplayMode display_mode;
  std::vector<::blink::SafeUrlPattern> url_patterns;
  if (!data.ReadDisplay(&display_mode) ||
      !data.ReadUrlPatterns(&url_patterns)) {
    return false;
  }
  if (display_mode == blink::mojom::DisplayMode::kUnframed) {
    *out = ::blink::Manifest::DisplayOverride::CreateUnframed(
        std::move(url_patterns));
  } else {
    *out = ::blink::Manifest::DisplayOverride::Create(display_mode);
  }
  return true;
}
```

Good:

```cpp
// In manifest_mojom_traits.cc: rejects url_patterns outside kUnframed, and
// StructTraits<ManifestDataView, Manifest>::Read() calls ValidateInvariants().
bool StructTraits<blink::mojom::DisplayOverrideItemDataView,
                  ::blink::Manifest::DisplayOverride>::
    Read(blink::mojom::DisplayOverrideItemDataView data,
         ::blink::Manifest::DisplayOverride* out) {
  blink::mojom::DisplayMode display_mode;
  if (!data.ReadDisplay(&display_mode)) {
    return false;
  }
  std::vector<::blink::SafeUrlPattern> url_patterns;
  if (!data.ReadUrlPatterns(&url_patterns)) {
    return false;
  }
  if (display_mode != blink::mojom::DisplayMode::kUnframed &&
      !url_patterns.empty()) {
    return false;
  }
  if (display_mode == blink::mojom::DisplayMode::kUnframed) {
    *out = ::blink::Manifest::DisplayOverride::CreateUnframed(
        std::move(url_patterns));
  } else {
    *out = ::blink::Manifest::DisplayOverride::Create(display_mode);
  }
  return true;
}
```
