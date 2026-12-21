---
name: ios/append-new-flags-to-end-of-about-flags
description: Append new flag entries to the end of kFeatureEntries in about_flags.mm rather than sorting or grouping them.
rubric: readability
severity: should_fix
citations:
  - path: docs/how_to_add_your_feature_flag.md
    heading: 'Step 2: Adding the feature flag to the chrome://flags UI.'
    quote: Add your changes at the bottom of the list, search for "Add new entries above this line."
---

**Rule.** Append new flag entries to the end of `kFeatureEntries` in
`about_flags.mm`. Do not insert new entries into the middle of the array to sort
them alphabetically or group them next to related flags. Edit existing entries
in place rather than moving them.

**Why.** `chrome://flags` displays unmodified flags in `kFeatureEntries` array
order. Appending new entries and editing existing ones in place keeps existing
flags in stable positions and puts newer flags at the bottom. Unlike
`ios_chrome_flag_descriptions.h` and `flag-metadata.json`, `kFeatureEntries` is
not alphabetically sorted, so appending gives every CL one consistent place to
add entries.

## Examples

Bad:

```cpp
constexpr auto kFeatureEntries = std::to_array<flags_ui::FeatureEntry>({
    {"foo-feature", flag_descriptions::kFooFeatureName,
     flag_descriptions::kFooFeatureDescription, flags_ui::kOsIos,
     FEATURE_VALUE_TYPE(kFooFeature)},
    // Bad: Inserted in the middle of `kFeatureEntries` next to a related flag.
    {"foo-feature-extended", flag_descriptions::kFooFeatureExtendedName,
     flag_descriptions::kFooFeatureExtendedDescription, flags_ui::kOsIos,
     FEATURE_WITH_PARAMS_VALUE_TYPE(kFooFeatureExtended,
                                    kFooFeatureExtendedVariations,
                                    "FooFeatureExtended")},
    // ...
    {"bar-feature", flag_descriptions::kBarFeatureName,
     flag_descriptions::kBarFeatureDescription, flags_ui::kOsIos,
     FEATURE_VALUE_TYPE(kBarFeature)},
});
```

Good:

```cpp
constexpr auto kFeatureEntries = std::to_array<flags_ui::FeatureEntry>({
    {"foo-feature", flag_descriptions::kFooFeatureName,
     flag_descriptions::kFooFeatureDescription, flags_ui::kOsIos,
     FEATURE_VALUE_TYPE(kFooFeature)},
    // ...
    {"bar-feature", flag_descriptions::kBarFeatureName,
     flag_descriptions::kBarFeatureDescription, flags_ui::kOsIos,
     FEATURE_VALUE_TYPE(kBarFeature)},
    // Good: Appended at the end of `kFeatureEntries`.
    {"foo-feature-extended", flag_descriptions::kFooFeatureExtendedName,
     flag_descriptions::kFooFeatureExtendedDescription, flags_ui::kOsIos,
     FEATURE_WITH_PARAMS_VALUE_TYPE(kFooFeatureExtended,
                                    kFooFeatureExtendedVariations,
                                    "FooFeatureExtended")},
});
```
