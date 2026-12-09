// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/version_info/channel.h"
#include "build/build_config.h"
#include "components/activity_reporter/activity_reporter.h"
#include "components/activity_reporter/activity_reporter_impl.h"
#include "components/update_client/network.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/check.h"
#include "base/functional/callback_helpers.h"
#endif

namespace activity_reporter {

std::unique_ptr<ActivityReporter> CreateActivityReporter(
    base::RepeatingCallback<PrefService*()> pref_service_provider,
    scoped_refptr<update_client::NetworkFetcherFactory> network_fetcher_factory,
    base::RepeatingCallback<version_info::Channel()> channel_provider,
    base::RepeatingCallback<std::string()> brand_provider,
    base::RepeatingCallback<bool()> custom_tab_in_foreground_provider,
    base::RepeatingClosure updater_active_callback,
    bool per_user_install) {
#if !BUILDFLAG(IS_ANDROID)
  // Reporting browser and custom tab app ids is Android-only.
  CHECK(!custom_tab_in_foreground_provider);
#endif
  return CreateActivityReporterImpl(
      std::move(pref_service_provider), std::move(network_fetcher_factory),
      std::move(channel_provider), std::move(brand_provider),
#if BUILDFLAG(IS_ANDROID)
      std::move(custom_tab_in_foreground_provider),
#else
      /*custom_tab_in_foreground_provider=*/base::NullCallback(),
#endif
      std::move(updater_active_callback), per_user_install);
}

}  // namespace activity_reporter
