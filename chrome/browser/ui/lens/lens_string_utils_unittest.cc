// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_string_utils.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/grit/branded_strings.h"
#include "components/contextual_tasks/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace lens {

TEST(LensStringUtilsTest, FeatureDisabledUsesOriginalLabels) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      contextual_tasks::kContextualTasksUpdatedEntryPoints);

  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/false),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL);
  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/true),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_CONTEXT_MENU);
}

TEST(LensStringUtilsTest, FeatureEnabledDefaultsToUpdatedLabel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kContextualTasksUpdatedEntryPoints);

  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/false),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_V2);
  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/true),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_V2);
}

TEST(LensStringUtilsTest, FeatureEnabledWithParamTrueUsesUpdatedLabel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      contextual_tasks::kContextualTasksUpdatedEntryPoints,
      {{"ContextualTasksUseUpdatedLensEntrypointLabel", "true"}});

  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/false),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_V2);
  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/true),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_V2);
}

TEST(LensStringUtilsTest, FeatureEnabledWithParamFalseUsesOriginalLabels) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      contextual_tasks::kContextualTasksUpdatedEntryPoints,
      {{"ContextualTasksUseUpdatedLensEntrypointLabel", "false"}});

  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/false),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL);
  EXPECT_EQ(GetLensOverlayEntrypointLabelAltIds(/*is_context_menu=*/true),
            IDS_LENS_OVERLAY_TAB_ENTRYPOINT_LABEL_CONTEXT_MENU);
}

}  // namespace lens
