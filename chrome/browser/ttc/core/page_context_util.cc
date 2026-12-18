// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/page_context_util.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/search/search.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/ttc/app/public/page_context_types.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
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

std::optional<PageRestrictionReason> EvaluatePageContextEligibility(
    const GURL& url,
    blink::mojom::PageMetadataPtr page_metadata,
    optimization_guide::PageContextEligibility* page_context_eligibility) {
  if (page_metadata) {
    optimization_guide::AIPageContentResult content_for_metadata;
    content_for_metadata.metadata = std::move(page_metadata);
    return optimization_guide::IsPageContextEligible(
               url.GetHost(), url.GetPath(),
               optimization_guide::GetFrameMetadataFromPageContent(
                   content_for_metadata),
               page_context_eligibility)
               ? std::nullopt
               : std::make_optional(PageRestrictionReason::kSafetyPolicy);
  }

  const optimization_guide::PageEligibilityResult result =
      optimization_guide::CheckPageEligibility(
          {optimization_guide::FrameUrl(url.GetHost(), url.GetPath())},
          page_context_eligibility);
  switch (result.status) {
    case optimization_guide::PageEligibility::kEligible:
    case optimization_guide::PageEligibility::kConditionalOnMetaTags:
      return std::nullopt;
    case optimization_guide::PageEligibility::kIneligible:
      return PageRestrictionReason::kSafetyPolicy;
  }
  NOTREACHED();
}

enum class SyncRestrictionState {
  kRestricted,
  kExplicitlyAllowed,
  kNeedsAsyncCheck,
};

struct SyncRestrictionResult {
  SyncRestrictionState state;
  std::optional<PageRestrictionReason> reason;
};

SyncRestrictionResult EvaluateSyncRestriction(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker) {
  if (!IsSchemeAndHostSupported(url)) {
    return {SyncRestrictionState::kRestricted,
            PageRestrictionReason::kUnsupportedScheme};
  }
  if (enterprise_policy_checker) {
    switch (enterprise_policy_checker->Evaluate(url)) {
      case actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked:
        return {SyncRestrictionState::kRestricted,
                PageRestrictionReason::kEnterprisePolicy};
      case actor::EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed:
        // Enterprise allowlist takes precedence over actor safety lists.
        return {SyncRestrictionState::kExplicitlyAllowed, std::nullopt};
      case actor::EnterprisePolicyChecker::UrlBlockReason::kNotBlocked:
        break;
    }
  }
  return {SyncRestrictionState::kNeedsAsyncCheck, std::nullopt};
}
}  // namespace

std::optional<PageRestrictionReason> GetPageRestrictionForUrlSync(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker) {
  SyncRestrictionResult result =
      EvaluateSyncRestriction(url, enterprise_policy_checker);
  return result.state == SyncRestrictionState::kRestricted ? result.reason
                                                           : std::nullopt;
}

void GetPageRestrictionForUrl(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    blink::mojom::PageMetadataPtr page_metadata,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback) {
  SyncRestrictionResult sync_result =
      EvaluateSyncRestriction(url, enterprise_policy_checker);
  switch (sync_result.state) {
    case SyncRestrictionState::kRestricted:
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), *sync_result.reason));
      return;
    case SyncRestrictionState::kExplicitlyAllowed:
      // Enterprise allowlist overrides actor safety lists, not
      // `PageContextEligibility`. `GetAsync()` always invokes its callback
      // asynchronously.
      optimization_guide::PageContextEligibility::GetAsync(
          base::BindOnce(&EvaluatePageContextEligibility, url,
                         std::move(page_metadata))
              .Then(std::move(callback)));
      return;
    case SyncRestrictionState::kNeedsAsyncCheck:
      break;
  }

  // Ask the actor safety lists whether a navigation from `url` to itself is
  // allowed, then check `PageContextEligibility` if allowed.
  // This mirrors how the actor's safety list gating predicate (see
  // `CreateSafetyListPredicate()` in chrome/browser/actor/execution_engine.cc)
  // evaluates an event that has no distinct source URL: the destination is used
  // as the source. As there, a lack of decision (e.g. because the lists have
  // not been loaded) does not block.
  actor::SafetyListManager::GetInstance()->Find(
      url, url,
      base::BindOnce(
          [](GURL url, blink::mojom::PageMetadataPtr page_metadata,
             base::OnceCallback<void(std::optional<PageRestrictionReason>)>
                 callback,
             actor::SafetyListManager::Decision decision) {
            if (decision == actor::SafetyListManager::Decision::kBlock) {
              std::move(callback).Run(PageRestrictionReason::kSafetyPolicy);
              return;
            }
            optimization_guide::PageContextEligibility::GetAsync(
                base::BindOnce(&EvaluatePageContextEligibility, std::move(url),
                               std::move(page_metadata))
                    .Then(std::move(callback)));
          },
          url, std::move(page_metadata), std::move(callback)));
}

void GetPageRestrictionForNavigation(
    const GURL& source_url,
    const GURL& destination_url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback) {
  SyncRestrictionResult sync_result =
      EvaluateSyncRestriction(destination_url, enterprise_policy_checker);
  switch (sync_result.state) {
    case SyncRestrictionState::kRestricted:
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), *sync_result.reason));
      return;
    case SyncRestrictionState::kExplicitlyAllowed:
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
      return;
    case SyncRestrictionState::kNeedsAsyncCheck:
      break;
  }

  // Ask the actor safety lists whether a navigation from `source_url` to
  // `destination_url` is blocked. A lack of decision (e.g. because the lists
  // have not been loaded) does not block.
  actor::SafetyListManager::GetInstance()->Find(
      source_url, destination_url,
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
