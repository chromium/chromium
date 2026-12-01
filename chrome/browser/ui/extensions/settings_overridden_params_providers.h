// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_OVERRIDDEN_PARAMS_PROVIDERS_H_
#define CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_OVERRIDDEN_PARAMS_PROVIDERS_H_

#include <optional>

#include "build/build_config.h"
#include "chrome/browser/ui/extensions/extension_settings_overridden_dialog.h"

class Profile;

namespace settings_overridden_params {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(MissingParams)
enum class MissingParams {
  kNone = 0,
  kMissingNewSearchName = 1,
  kMissingPreviousSearchName = 2,
  kMaxValue = kMissingPreviousSearchName,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/extensions/enums.xml:MissingParams)

// Retrieves the params for displaying the NTP setting overridden dialog, if
// there is a controlling extension. Otherwise, returns an empty optional.
std::optional<ExtensionSettingsOverriddenDialog::Params> GetNtpOverriddenParams(
    Profile* profile);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// Returns true if an extension is controlling the default search engine, the
// search engine matches the user's existing engine, and the user has not yet
// acknowledged the settings bubble (the state associated with
// https://crbug.com/540532980).
bool HasUnacknowledgedMatchingDseExtension(Profile* profile);

// Retrieves the params for displaying the dialog indicating that the default
// search engine has been overridden, if there is a controlling extension.
// Otherwise, returns std::nullopt.
std::optional<ExtensionSettingsOverriddenDialog::Params>
GetSearchOverriddenParams(Profile& profile);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

}  // namespace settings_overridden_params

#endif  // CHROME_BROWSER_UI_EXTENSIONS_SETTINGS_OVERRIDDEN_PARAMS_PROVIDERS_H_
