// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"

#import <algorithm>

#import "base/metrics/field_trial_params.h"
#import "components/omnibox/common/omnibox_features.h"
#import "ui/base/device_form_factor.h"

bool IsRichAutocompletionEnabled() {
  return base::FeatureList::IsEnabled(omnibox::kRichAutocompletion);
}

BASE_FEATURE(kOmniboxZPSOnClobber, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsZPSOnClobberEnabled() {
  return base::FeatureList::IsEnabled(kOmniboxZPSOnClobber);
}

BASE_FEATURE(kOmniboxPrerenderOnTouchDown, base::FEATURE_DISABLED_BY_DEFAULT);

const char kOmniboxPrerenderOnTouchDownDelayParam[] = "touch_down_delay";

BASE_FEATURE_PARAM(base::TimeDelta,
                   kOmniboxPrerenderOnTouchDownDelay,
                   &kOmniboxPrerenderOnTouchDown,
                   kOmniboxPrerenderOnTouchDownDelayParam,
                   base::Milliseconds(80));

bool IsOmniboxPrerenderOnTouchDownEnabled() {
  return base::FeatureList::IsEnabled(kOmniboxPrerenderOnTouchDown);
}

base::TimeDelta GetOmniboxPrerenderOnTouchDownDelay() {
  return std::max(base::TimeDelta(), kOmniboxPrerenderOnTouchDownDelay.Get());
}
