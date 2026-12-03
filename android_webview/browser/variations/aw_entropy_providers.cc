// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/variations/aw_entropy_providers.h"

#include <set>

#include "android_webview/common/aw_cached_flags.h"
#include "android_webview/common/aw_features.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "components/metrics/entropy_state.h"

namespace android_webview {

AwEntropyProviders::AwEntropyProviders(
    std::unique_ptr<const variations::EntropyProviders> standard_providers,
    uint32_t nonembedded_low_entropy_source,
    std::unique_ptr<const std::set<std::string_view>>
        nonembedded_low_entropy_source_denylist)
    : variations::EntropyProviders(
          /*high_entropy_source=*/std::string_view(),
          /*low_entropy_source=*/
          {static_cast<uint32_t>(standard_providers->low_entropy_source()),
           static_cast<uint32_t>(standard_providers->low_entropy_domain())},
          // WebView has no limited entropy randomization source in the
          // embedding app.
          // TODO(crbug.com/591841558): Add a comment to AwEntropyProviders
          // about limited entropy randomization on Android WebView.
          /*limited_entropy_source=*/std::string_view(),
          standard_providers->benchmarking_enabled()),
      delegating_provider_(std::move(standard_providers),
                           nonembedded_low_entropy_source,
                           std::move(nonembedded_low_entropy_source_denylist)) {
}

AwEntropyProviders::~AwEntropyProviders() = default;

const base::FieldTrial::EntropyProvider& AwEntropyProviders::low_entropy()
    const {
  return delegating_provider_;
}

const base::FieldTrial::EntropyProvider& AwEntropyProviders::default_entropy()
    const {
  return delegating_provider_;
}

AwEntropyProviders::DelegatingEntropyProvider::DelegatingEntropyProvider(
    std::unique_ptr<const variations::EntropyProviders> standard_providers,
    uint32_t nonembedded_low_entropy_source,
    std::unique_ptr<const std::set<std::string_view>>
        nonembedded_low_entropy_source_denylist)
    : standard_providers_(std::move(standard_providers)),
      nonembedded_low_entropy_source_denylist_(
          std::move(nonembedded_low_entropy_source_denylist)),
      nonembedded_low_entropy_source_provider_(
          {nonembedded_low_entropy_source,
           metrics::EntropyState::kMaxLowEntropySize}) {}

AwEntropyProviders::DelegatingEntropyProvider::~DelegatingEntropyProvider() =
    default;

double AwEntropyProviders::DelegatingEntropyProvider::GetEntropyForTrial(
    std::string_view trial_name,
    uint32_t randomization_seed) const {
  if ((!trial_name.empty() &&
       !nonembedded_low_entropy_source_denylist_->contains(trial_name)) ||
      (trial_name.empty() && android_webview::CachedFlags::IsEnabled(
                                 features::kWebViewUseWVLESForLayeredStudy))) {
    return nonembedded_low_entropy_source_provider_.GetEntropyForTrial(
        trial_name, randomization_seed);
  }
  return standard_providers_->low_entropy().GetEntropyForTrial(
      trial_name, randomization_seed);
}

}  // namespace android_webview
