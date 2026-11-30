// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/skills/features.h"
#include "build/build_config.h"

namespace features {

BASE_FEATURE(kSkillsEnabled,
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
BASE_FEATURE(kSkillsAndExtensionsAppMenu, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsMetricsProviderEnabled, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsRefinementEnabled, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsAutocomplete, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkills1PDisabledForNonEnLocales,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsSubheadersEnabled, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsWebViewV2Enabled, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsNoWebviewDialog, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkillsNoWebviewTab, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSkillsServiceApi, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kSkillsServiceApiUrl{
    &kSkillsServiceApi, "endpoint",
    "https://chromeskills.pa.googleapis.com/v1/management/"
    "firstPartySkills"};
const base::FeatureParam<std::string> kSkillsServiceApiOAuth2Scope{
    &kSkillsServiceApi, "oauth2_scope",
    "https://www.googleapis.com/auth/chromeskills"};

BASE_FEATURE(kEnterprisePublishedSkillsPolicyEnabled,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kInterceptedSkillsUrl{
    &kSkillsWebViewV2Enabled, "intercepted_skills_url",
    "https://clients5.google.com/chromeskills/"
    "settings?utm_source=chrome-skills-settings"};

const base::FeatureParam<std::string> kSkillsSettingsPageUrl{
    &kSkillsWebViewV2Enabled, "skills_settings_page_url",
    "chrome://settings/ai/skills"};

}  // namespace features
