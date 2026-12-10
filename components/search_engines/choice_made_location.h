// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_CHOICE_MADE_LOCATION_H_
#define COMPONENTS_SEARCH_ENGINES_CHOICE_MADE_LOCATION_H_

namespace search_engines {

// The location from which the default search engine was set.
//
// Maintained by chrome-regionalcapabilities@google.com, please reach out if
// looking into adding some new entry here, as there are some requirements that
// non-`kOther` entries must meet.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// A Java counterpart will be generated for this enum.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.search_engines
// LINT.IfChange(ChoiceMadeLocation)
enum class ChoiceMadeLocation {
  // Some unspecified source, not matching some requirements that the full
  // search engine choice surfaces are compatible with. Might be used for
  // example when automatically changing default search engine via an extension,
  // or some enterprise policy.
  kOther = 0,
  // `chrome://settings/search`
  kSearchSettings = 1,
  // `chrome://settings/searchEngines`
  // This value is also used for the settings pages on mobile.
  kSearchEngineSettings = 2,
  // The search engine choice dialog for existing users or the profile picker
  // for new users.
  kChoiceScreen = 3,
  // Programmatic import of a search engine choice selected at the device level
  // (e.g., Android Play API). Behaves mostly like `kChoiceScreen` for initial
  // recording, but allows repeated signals from the OS to be dropped silently
  // without triggering assertion failures or creating duplicate records.
  kDeviceChoiceImport = 4,
  // `chrome://settings/search` "More search engines" dialog
  kSearchSettingsMoreEngines = 5,
  kMaxValue = kSearchSettingsMoreEngines,
};
// LINT.ThenChange(//chrome/browser/resources/settings/search_page/search_engines_browser_proxy.ts:ChoiceMadeLocation,
// //tools/metrics/histograms/metadata/search/enums.xml:ChoiceMadeLocation)

}  // namespace search_engines

#endif  // COMPONENTS_SEARCH_ENGINES_CHOICE_MADE_LOCATION_H_
