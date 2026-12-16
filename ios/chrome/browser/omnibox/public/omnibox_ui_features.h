// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OMNIBOX_PUBLIC_OMNIBOX_UI_FEATURES_H_
#define IOS_CHROME_BROWSER_OMNIBOX_PUBLIC_OMNIBOX_UI_FEATURES_H_

#import "base/feature_list.h"
#import "base/time/time.h"

/// TODO(crbug.com/388820891): Update milestone after refactoring is complete.
const base::NotFatalUntil kOmniboxRefactoringNotFatalUntil =
    base::NotFatalUntil::M200;

// Returns whether rich autocompletion is enabled.
bool IsRichAutocompletionEnabled();

// Kill switch for ZPS suggestions on clobber in the composebox.
BASE_DECLARE_FEATURE(kOmniboxZPSOnClobber);

// Returns whether on clobber suggestions are enabled.
bool IsZPSOnClobberEnabled();

// Feature flag to prerender URL suggestions on touch down in the omnibox popup.
BASE_DECLARE_FEATURE(kOmniboxPrerenderOnTouchDown);

// Parameter name for the stationary touch-down delay before starting
// prerendering.
extern const char kOmniboxPrerenderOnTouchDownDelayParam[];

// Returns whether prerender on touch down is enabled.
bool IsOmniboxPrerenderOnTouchDownEnabled();

// Returns the stationary touch-down delay before starting prerendering.
base::TimeDelta GetOmniboxPrerenderOnTouchDownDelay();

#endif  // IOS_CHROME_BROWSER_OMNIBOX_PUBLIC_OMNIBOX_UI_FEATURES_H_
