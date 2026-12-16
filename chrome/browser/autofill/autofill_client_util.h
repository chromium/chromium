// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_AUTOFILL_CLIENT_UTIL_H_
#define CHROME_BROWSER_AUTOFILL_AUTOFILL_CLIENT_UTIL_H_

#include "components/autofill/core/browser/country_type.h"

class Profile;

namespace autofill {

// Returns the latest uppercase country code from the variations service, or an
// empty country code if the variations service is unavailable.
GeoIpCountryCode GetCountryCodeFromVariations();

// Returns whether wallet public pass storage is enabled for `profile`.
bool IsWalletPublicPassStorageEnabled(Profile* profile);

// Returns whether the Personal Context (Suggestions from Gemini / Enhanced
// autofill) setting should be shown for `profile`.
bool ShouldShowPersonalContextAutofillSetting(Profile* profile);

}  // namespace autofill

#endif  // CHROME_BROWSER_AUTOFILL_AUTOFILL_CLIENT_UTIL_H_
