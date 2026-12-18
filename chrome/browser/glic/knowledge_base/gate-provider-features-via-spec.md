---
name: glic/gate-provider-features-via-spec
rubric: architecture
severity: blocking
---

**Rule.** A Glic feature whose availability depends on the profile's provider
(consumer Gemini or Gemini Enterprise) MUST be a `GlicFeature` value in
`chrome/browser/glic/host/glic_provider_feature.mojom`, and production code MUST
check it only through the profile's `GlicProviderSpec`:

-   Availability: `glic::GetGlicProviderSpec(profile).SupportsFeature(
    GlicFeature::kFoo)`, or a `GlicEnabling::Is<Foo>Enabled(profile)` helper
    that calls it.
-   Parameters: a `GlicProviderSpec::Get<Foo>FeatureParams()` accessor that
    returns a params struct declared in `glic_provider_spec.h`.
-   The feature's flag and its parameters are declared in
    `chrome/browser/glic/public/provider_features.{h,cc}`, which only
    `glic_provider_spec_impl.cc`, `about_flags.cc` and tests include. Never call
    `base::FeatureList::IsEnabled()`, `base::GetFieldTrialParam*()` or
    `base::FeatureParam<T>::Get()` for these flags elsewhere.
-   Each new `GlicFeature` is handled explicitly in both `SupportsFeature()`
    switches in `glic_provider_spec_impl.cc`. The consumer spec checks the
    flag. The Gemini Enterprise spec returns `false`, or, if Gemini Enterprise
    supports the feature, checks the same flag or a Gemini Enterprise policy.
    The Gemini Enterprise params accessor returns the struct's defaults unless
    Gemini Enterprise needs its own values.

A flag that also keys a New Badge (`user_education::NewBadgeSpecification`)
may stay in `chrome/browser/glic/public/features.h`, since the badge is
registered by flag, but the feature's availability is still checked only
through `SupportsFeature()` (see `GlicFeature::kSmartSuggestionContextMenu`
and `features::kGlicSuggestionContextMenu`).

**Why.** The Gemini Enterprise spec returns `false` from `SupportsFeature()` for
consumer-only features such as `GlicFeature::kShareImage` and
`GlicFeature::kTextSelectionContextMenu`. A direct flag check skips that
provider check, so a consumer-only entry point (and its Finch parameters) is
exposed to Gemini Enterprise profiles whose web client may not support it.
Because both `SupportsFeature()` switches have no `default:` case, adding a
`GlicFeature` without deciding its Gemini Enterprise behavior fails to compile.

## Examples

Bad:

```cpp
// Checks the flag directly, so Gemini Enterprise profiles get the feature too.
bool GlicEnabling::IsShareImageEnabledForProfile(Profile* profile) {
  auto enablement = EnablementForProfile(profile);
  return enablement.IsEnabled() && enablement.EligibleForShareImage() &&
         base::FeatureList::IsEnabled(features::kGlicShareImage);
}

// Reads a Finch parameter directly instead of through the spec.
const bool auto_submit = base::GetFieldTrialParamByFeatureAsBool(
    features::kGlicTextSelectionContextMenu,
    features::kGlicTextSelectionContextMenuAutoSubmitParam, false);
```

Good:

```cpp
bool GlicEnabling::IsShareImageEnabledForProfile(Profile* profile) {
  auto enablement = EnablementForProfile(profile);
  return enablement.IsEnabled() && enablement.EligibleForShareImage() &&
         GetGlicProviderSpec(profile).SupportsFeature(GlicFeature::kShareImage);
}

const bool auto_submit = glic::GetGlicProviderSpec(profile)
                             .GetTextSelectionContextMenuFeatureParams()
                             .auto_submit;
```
