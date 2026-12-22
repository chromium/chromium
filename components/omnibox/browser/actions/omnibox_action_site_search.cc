// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/actions/omnibox_action_site_search.h"

#include "build/build_config.h"
#include "components/search_engines/template_url.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/omnibox/browser/actions/omnibox_action_factory_android.h"
#include "third_party/jni_zero/jni_zero.h"
#endif

OmniboxActionSiteSearch::OmniboxActionSiteSearch(
    const TemplateURL* template_url)
    : OmniboxAction(OmniboxAction::LabelStrings(template_url->GetFullName(),
                                                template_url->GetFullName(),
                                                u"",
                                                template_url->GetFullName()),
                    {}),
      keyword_(template_url->keyword()),
      starter_pack_id_(static_cast<int>(template_url->starter_pack_id())) {}

OmniboxActionSiteSearch::~OmniboxActionSiteSearch() = default;

OmniboxActionId OmniboxActionSiteSearch::ActionId() const {
  return OmniboxActionId::SITE_SEARCH;
}

#if BUILDFLAG(IS_ANDROID)
jni_zero::ScopedJavaLocalRef<JOmniboxAction>
OmniboxActionSiteSearch::GetOrCreateJavaObject(JNIEnv* env) const {
  if (!j_omnibox_action_) {
    j_omnibox_action_.Reset(BuildSiteSearchAction(
        env, reinterpret_cast<intptr_t>(this), strings_.hint,
        strings_.accessibility_hint, keyword_, starter_pack_id_));
  }
  return jni_zero::ScopedJavaLocalRef<JOmniboxAction>(j_omnibox_action_);
}
#endif
