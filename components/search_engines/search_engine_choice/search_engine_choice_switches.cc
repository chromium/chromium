// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"

#include "base/feature_list.h"
#include "build/build_config.h"

namespace switches {

BASE_FEATURE(kChoiceScreenEligibilityCheckAccountCapabilities,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kChoiceScreenEligibilityCheckManagementStatus,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kSearchSettingsWithMoreEngines, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kRememberChoiceCompletionsInOtherRegions,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSearchEngineChoicePostChoiceReminders,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace switches
