// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_ERROR_PAGE_H_
#define COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_ERROR_PAGE_H_

#include <optional>
#include <string>

#include "base/i18n/language_tag.h"
#include "base/types/optional_ref.h"
#include "base/types/strong_alias.h"
#include "build/build_config.h"
#include "components/supervised_user/core/browser/supervised_user_utils.h"

namespace supervised_user {
class Custodian;

// Whether the supervised user is allowed to request access to blocked sites.
using AllowAccessRequests =
    base::StrongAlias<class AllowAccessRequestsTag, bool>;

// Configuration options for building the supervised user error page HTML with
// approvals.
struct ErrorPageOptions {
  FilteringBehaviorReason reason = FilteringBehaviorReason::DEFAULT;
  bool already_sent_remote_request = false;
  bool is_main_frame = true;
  // Should be false when the embedder cannot present the local approval flow,
  // so that the local approval button is hidden.
  bool is_local_web_approvals_supported = true;
  std::optional<float> ios_font_size_multiplier = std::nullopt;
};

int GetInterstitialMessageID(FilteringBehaviorReason reason);

#if BUILDFLAG(IS_ANDROID)
std::string BuildErrorPageHtmlWithoutApprovals(
    const GURL& url,
    const base::i18n::LanguageTag& app_locale);
#endif  // BUILDFLAG(IS_ANDROID)

// Builds the error page HTML with the approvals section. The local approval
// button is only shown when `options.is_local_web_approvals_supported` is true
// and local web approvals are enabled for the frame type.
std::string BuildErrorPageHtmlWithApprovals(
    AllowAccessRequests allow_access_requests,
    base::optional_ref<const Custodian> custodian,
    base::optional_ref<const Custodian> second_custodian,
    const base::i18n::LanguageTag& app_locale,
    const ErrorPageOptions& options);

}  //  namespace supervised_user

#endif  // COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_ERROR_PAGE_H_
