// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <vector>

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/test/browser_test.h"

namespace {

class ActorOverlayMochaTest : public WebUIMochaBrowserTest {
 protected:
  explicit ActorOverlayMochaTest(bool chip_enabled = false) {
    // Explicitly enable active cursor features with empty params to bypass
    // fieldtrial_testing_config so tests verify the C++ defaults.
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActorUi, {{features::kGlicActorUiOverlayName, "true"}}},
        {features::kGlicActorUiMagicCursor, {}}};
    std::vector<base::test::FeatureRef> disabled_features;
    if (chip_enabled) {
      enabled_features.push_back({features::kGlicActorUiMagicCursorChip, {}});
    } else {
      disabled_features.push_back(features::kGlicActorUiMagicCursorChip);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
    set_test_loader_host(chrome::kChromeUIActorOverlayHost);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ActorOverlayMagicCursorChipMochaTest : public ActorOverlayMochaTest {
 protected:
  ActorOverlayMagicCursorChipMochaTest()
      : ActorOverlayMochaTest(/*chip_enabled=*/true) {}
};

IN_PROC_BROWSER_TEST_F(ActorOverlayMochaTest, Scrim) {
  RunTest("actor_overlay/actor_overlay_test.js", "runMochaSuite('Scrim')");
}

IN_PROC_BROWSER_TEST_F(ActorOverlayMochaTest, MagicCursor) {
  RunTest("actor_overlay/actor_overlay_test.js",
          "runMochaSuite('MagicCursor')");
}

IN_PROC_BROWSER_TEST_F(ActorOverlayMochaTest, BorderGlow) {
  RunTest("actor_overlay/actor_overlay_test.js", "runMochaSuite('BorderGlow')");
}

IN_PROC_BROWSER_TEST_F(ActorOverlayMagicCursorChipMochaTest,
                       MagicCursorChipGlide) {
  RunTest("actor_overlay/actor_overlay_test.js",
          "runMochaSuite('MagicCursorChipGlide')");
}

}  // namespace
