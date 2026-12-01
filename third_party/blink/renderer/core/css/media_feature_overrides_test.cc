// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/media_feature_overrides.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom-blink.h"
#include "third_party/blink/renderer/core/css/media_feature_names.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

TEST(MediaFeatureOverrides, GetOverrideInitial) {
  MediaFeatureOverrides overrides;

  EXPECT_FALSE(overrides.GetColorGamut().has_value());
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());
  EXPECT_FALSE(overrides.GetPrefersReducedTransparency().has_value());
  EXPECT_FALSE(overrides.GetPrefersBoldText().has_value());
}

TEST(MediaFeatureOverrides, SetOverrideInvalid) {
  MediaFeatureOverrides overrides;

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "1px", /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "orange", /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());

  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "orange",
      /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());

  {
    ScopedPrefersBoldTextForTest scoped_feature(true);
    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "orange", /*document=*/nullptr);
    EXPECT_FALSE(overrides.GetPrefersBoldText().has_value());

    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "1px", /*document=*/nullptr);
    EXPECT_FALSE(overrides.GetPrefersBoldText().has_value());
  }
}

TEST(MediaFeatureOverrides, SetOverrideValid) {
  MediaFeatureOverrides overrides;

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "light", /*document=*/nullptr);
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kLight,
            overrides.GetPreferredColorScheme());

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "dark", /*document=*/nullptr);
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kDark,
            overrides.GetPreferredColorScheme());

  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce",
      /*document=*/nullptr);
  EXPECT_TRUE(overrides.GetPrefersReducedTransparency().value());

  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature,
      "no-preference", /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPrefersReducedTransparency().value());

  {
    ScopedPrefersBoldTextForTest scoped_feature(true);
    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "bold", /*document=*/nullptr);
    EXPECT_EQ(overrides.GetPrefersBoldText(), true);

    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "no-preference", /*document=*/nullptr);
    EXPECT_EQ(overrides.GetPrefersBoldText(), false);
  }

  {
    ScopedPrefersBoldTextForTest scoped_feature(false);
    MediaFeatureOverrides disabled_overrides;
    disabled_overrides.SetOverride(
        media_feature_names::kPrefersBoldTextMediaFeature, "bold",
        /*document=*/nullptr);
    EXPECT_FALSE(disabled_overrides.GetPrefersBoldText().has_value());

    disabled_overrides.SetOverride(
        media_feature_names::kPrefersBoldTextMediaFeature, "no-preference",
        /*document=*/nullptr);
    EXPECT_FALSE(disabled_overrides.GetPrefersBoldText().has_value());
  }
}

TEST(MediaFeatureOverrides, ResetOverride) {
  MediaFeatureOverrides overrides;

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "light", /*document=*/nullptr);
  EXPECT_TRUE(overrides.GetPreferredColorScheme().has_value());
  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "", /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());

  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "light", /*document=*/nullptr);
  EXPECT_TRUE(overrides.GetPreferredColorScheme().has_value());
  overrides.SetOverride(media_feature_names::kPrefersColorSchemeMediaFeature,
                        "invalid", /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPreferredColorScheme().has_value());

  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce",
      /*document=*/nullptr);
  EXPECT_TRUE(overrides.GetPrefersReducedTransparency().has_value());
  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "",
      /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPrefersReducedTransparency().has_value());

  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce",
      /*document=*/nullptr);
  EXPECT_TRUE(overrides.GetPrefersReducedTransparency().has_value());
  overrides.SetOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "invalid",
      /*document=*/nullptr);
  EXPECT_FALSE(overrides.GetPrefersReducedTransparency().has_value());

  {
    ScopedPrefersBoldTextForTest scoped_feature(true);
    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "bold", /*document=*/nullptr);
    EXPECT_TRUE(overrides.GetPrefersBoldText().has_value());
    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature, "",
                          /*document=*/nullptr);
    EXPECT_FALSE(overrides.GetPrefersBoldText().has_value());

    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "bold", /*document=*/nullptr);
    EXPECT_TRUE(overrides.GetPrefersBoldText().has_value());
    overrides.SetOverride(media_feature_names::kPrefersBoldTextMediaFeature,
                          "invalid", /*document=*/nullptr);
    EXPECT_FALSE(overrides.GetPrefersBoldText().has_value());
  }
}

}  // namespace blink
