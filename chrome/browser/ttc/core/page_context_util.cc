// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/page_context_util.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/search/search.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/ttc/app/public/page_context_types.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"

namespace ttc {

namespace {

// Returns whether `url`'s scheme and host are supported for page context.
// Similar to, but stricter than, Glic's IsTabValidForSharing() (see
// chrome/browser/glic/host/context/glic_sharing_utils.cc), which also allows
// file: URLs and a few other WebUI pages.
//
// The WebUI New Tab Page is allowed on every platform that serves one, which
// includes desktop Android. The native New Tab Page used on mobile Android has
// no DOM to extract and is not supported.
//
// TODO(crbug.com/555804152): Decide what page context, if any, the mobile
// Android native New Tab Page should produce.
bool IsSchemeAndHostSupported(const GURL& url) {
  if (search::IsWebUINewTabPageOrigin(url)) {
    return true;
  }
  // Excludes all other chrome:// URLs, as well as file:, javascript:, about:,
  // data:, blob:, chrome-extension:, etc.
  return url.SchemeIsHTTPOrHTTPS();
}

}  // namespace

std::optional<PageRestrictionReason> GetPageRestrictionForUrlSync(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker) {
  if (!IsSchemeAndHostSupported(url)) {
    return PageRestrictionReason::kUnsupportedScheme;
  }
  if (enterprise_policy_checker &&
      enterprise_policy_checker->Evaluate(url) ==
          actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked) {
    return PageRestrictionReason::kEnterprisePolicy;
  }
  return std::nullopt;
}

void GetPageRestrictionForUrl(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback) {
  if (std::optional<PageRestrictionReason> sync_restriction =
          GetPageRestrictionForUrlSync(url, enterprise_policy_checker)) {
    std::move(callback).Run(*sync_restriction);
    return;
  }

  // Ask the actor safety lists whether a navigation from `url` to itself is
  // allowed, and invoke `callback` with `kSafetyPolicy` iff it is blocked.
  // This mirrors how the actor's safety list gating predicate (see
  // CreateSafetyListPredicate() in chrome/browser/actor/execution_engine.cc)
  // evaluates an event that has no distinct source URL: the destination is used
  // as the source. As there, a lack of decision (e.g. because the lists have
  // not been loaded) does not block.
  actor::SafetyListManager::GetInstance()->Find(
      url, url,
      base::BindOnce([](actor::SafetyListManager::Decision decision)
                         -> std::optional<PageRestrictionReason> {
        if (decision == actor::SafetyListManager::Decision::kBlock) {
          return PageRestrictionReason::kSafetyPolicy;
        }
        return std::nullopt;
      }).Then(std::move(callback)));
}

blink::mojom::AIPageContentOptionsPtr CreateActionablePageContentOptions() {
  auto options = optimization_guide::ActionableAIPageContentOptions(
      /*on_critical_path=*/true);
  if (page_content_annotations::features::
          ShouldAnnotatedPageContentExcludeAdRelated()) {
    options->non_salient_content_config =
        blink::mojom::NonSalientContentConfig::New();
    options->non_salient_content_config->exclude_ad_related = true;
  }
  return options;
}

}  // namespace ttc
