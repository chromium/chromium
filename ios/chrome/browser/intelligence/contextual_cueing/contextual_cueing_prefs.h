// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_PREFS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_PREFS_H_

class PrefService;

namespace contextual_cueing {

// Returns whether the `ChromeSuggestionsSettings` enterprise policy allows
// Chrome to show suggestions such as contextual cues.
bool ChromeSuggestionsAllowedByPolicy(const PrefService* prefs);

}  // namespace contextual_cueing

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_PREFS_H_
