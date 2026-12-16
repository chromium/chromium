// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_INTERACTION_ANDROID_ELEMENT_IDENTIFIERS_H_
#define CHROME_BROWSER_UI_ANDROID_INTERACTION_ANDROID_ELEMENT_IDENTIFIERS_H_

namespace internal {

// This populates the internal name cache providing string -> identifier
// lookups. Failure to register an identifier or event here will cause an
// attempt to send an event about that identifier or event to crash.
void RegisterKnownAndroidElementIdentifiersAndEvents();

}  // namespace internal

#endif  // CHROME_BROWSER_UI_ANDROID_INTERACTION_ANDROID_ELEMENT_IDENTIFIERS_H_
