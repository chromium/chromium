// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_SEARCH_ENGINE_CHOICE_SWITCHES_H_
#define COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_SEARCH_ENGINE_CHOICE_SWITCHES_H_

#include "base/component_export.h"
#include "base/feature_list.h"
#include "build/build_config.h"

namespace switches {

// When enabled, include account capabilities checks in choice screen
// eligibility evaluation.
COMPONENT_EXPORT(SEARCH_ENGINE_CHOICE_SWITCHES)
BASE_DECLARE_FEATURE(kChoiceScreenEligibilityCheckAccountCapabilities);

// When enabled, include management status checks in choice screen eligibility
// evaluation.
COMPONENT_EXPORT(SEARCH_ENGINE_CHOICE_SWITCHES)
BASE_DECLARE_FEATURE(kChoiceScreenEligibilityCheckManagementStatus);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Enables choice of arbitrary default search engine from the prepopulated list.
COMPONENT_EXPORT(SEARCH_ENGINE_CHOICE_SWITCHES)
BASE_DECLARE_FEATURE(kSearchSettingsWithMoreEngines);
#endif

// Remembers search engine choice screen completions per regional program so
// returning to a previously completed region does not re-prompt.
COMPONENT_EXPORT(SEARCH_ENGINE_CHOICE_SWITCHES)
BASE_DECLARE_FEATURE(kRememberChoiceCompletionsInOtherRegions);

#if !BUILDFLAG(IS_ANDROID)
// Enables post-choice default search engine reminder notices for eligible
// regional programs. Requires `kRememberChoiceCompletionsInOtherRegions`.
COMPONENT_EXPORT(SEARCH_ENGINE_CHOICE_SWITCHES)
BASE_DECLARE_FEATURE(kSearchEngineChoicePostChoiceReminders);
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace switches

#endif  // COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_SEARCH_ENGINE_CHOICE_SWITCHES_H_
