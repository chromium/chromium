// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MODEL_FEATURES_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MODEL_FEATURES_H_

#import "base/feature_list.h"

// Enables a new blur method for the autofill bottom sheet.
BASE_DECLARE_FEATURE(kAutofillBottomSheetNewBlur);

// Enables the throttling of form suggestion refresh in the form input keyboard
// accessory.
BASE_DECLARE_FEATURE(kThrottleFormInputAccessorySuggestionRefresh);

// Enables skipping reloading input views in the form input keyboard accessory
// when the app is in the background.
BASE_DECLARE_FEATURE(kFormInputAccessorySkipInputViewReloadInBackground);

// Enables the keyboard accessory view to let touches pass through blank areas.
BASE_DECLARE_FEATURE(kFormInputAccessoryPassThroughTouches);

// Kill switch: ignores taps on keyboard accessory suggestions right after they
// appear or change to mitigate tapjacking.
BASE_DECLARE_FEATURE(kFormInputAccessoryIgnoreEarlyTaps);

// Returns true if early taps on keyboard accessory suggestions should be
// ignored.
bool IsFormInputAccessoryIgnoreEarlyTapsEnabled();

// Feature flag to asynchronously check device re-authentication availability
// for `EntityDataManager` to avoid blocking the UI thread during client
// initialization.
BASE_DECLARE_FEATURE(kAutofillAiAsyncReauthAvailability);

// Enables the unified manual fallback sheet.
BASE_DECLARE_FEATURE(kIOSUnifiedManualFallbackSheet);

// Enables restoring and re-showing pending Autofill save prompts (such as
// Autofill AI Save Entity and Save Card bottom sheets) when the user returns
// to the originating tab after navigating away to view external disclosure
// links or via the tab grid.
BASE_DECLARE_FEATURE(kAutofillReshowSavePromptOnTabReturn);

// Enables keeping Scan and Save card details across the prompt reshow on tab
// return. Requires `kAutofillReshowSavePromptOnTabReturn`.
BASE_DECLARE_FEATURE(kAutofillReshowScanCardPromptOnTabReturn);

// Requires confirmation before filling a grouped password from manual fill.
BASE_DECLARE_FEATURE(kIOSManualFillGroupedPasswordConfirmation);
#endif  // IOS_CHROME_BROWSER_AUTOFILL_MODEL_FEATURES_H_
