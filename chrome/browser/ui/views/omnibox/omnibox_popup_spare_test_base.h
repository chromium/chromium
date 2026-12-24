// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_SPARE_TEST_BASE_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_SPARE_TEST_BASE_H_

#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "components/omnibox/common/omnibox_features.h"

namespace content {
class WebContents;
}  // namespace content

enum class OmniboxPopupState;
class OmniboxPopupWebUIPool;

// Mixin for browser test fixtures exercising detached spare popup preloading.
// Overrides `ShouldCreatePopupWebUIOnDemand()` to false so tests run the same
// preloading path on ChromeOS and desktop, and provides `InitSpareFeatures()`
// to configure `kOmniboxWebUIPopupShareAcrossWindows` params in one place.
template <typename Base>
class SparePopupTestBase : public Base {
 protected:
  void InitSpareFeatures(
      base::FieldTrialParams share_params,
      std::vector<base::test::FeatureRefAndParams> extra_enabled = {},
      std::vector<base::test::FeatureRef> disabled = {}) {
    // `emplace()` lets callers override `spare_popup` to "false".
    share_params.emplace(omnibox::kOmniboxWebUIPopupShareSparePopup.name,
                         "true");
    extra_enabled.emplace_back(omnibox::kOmniboxWebUIPopupShareAcrossWindows,
                               std::move(share_params));
    spare_feature_list_.InitWithFeaturesAndParameters(extra_enabled, disabled);
  }

 private:
  base::AutoReset<bool> create_on_demand_override_{
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false)};
  base::test::ScopedFeatureList spare_feature_list_;
};

// Waits for a parked spare of `state` in `pool` that differs from `exclude`,
// then waits for it to finish loading. Records a test failure and returns null
// otherwise.
content::WebContents* WaitForLoadedSpare(
    OmniboxPopupWebUIPool* pool,
    OmniboxPopupState state,
    content::WebContents* exclude = nullptr);

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_SPARE_TEST_BASE_H_
