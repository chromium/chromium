// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/soda/soda_features.h"

#include "base/feature_list.h"

namespace speech {
#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kFeatureManagementCrosSodaConchLanguages,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Forces en-US to use the preloaded medium SODA model DLC even on devices with
// kFeatureManagementCrosSodaConchLanguages enabled.
BASE_FEATURE(kAlwaysUsePreloadedSodaModelEnUsForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Enables tracking and 30-day auto-uninstallation for ChromeOS regional SODA
// language packs that have no entry in `kLanguageComponentConfigs`.
BASE_FEATURE(kCrosSodaRegionalAutoUninstall, base::FEATURE_ENABLED_BY_DEFAULT);
// Prevents ChromeOS grace-window session starts from re-arming SODA uninstall
// timers or downloading untimed default packs, and clears untimed leftover
// packs once the last timed pack expires.
BASE_FEATURE(kCrosSodaGraceWindowCleanup, base::FEATURE_ENABLED_BY_DEFAULT);
#endif
}  // namespace speech
