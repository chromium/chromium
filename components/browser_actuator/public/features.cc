// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/public/features.h"

#include <string>

#include "base/metrics/field_trial_params.h"
#include "base/strings/strcat.h"
#include "build/build_config.h"
#include "net/base/url_util.h"
#include "url/gurl.h"

namespace browser_actuator {

namespace {

const base::FeatureParam<std::string> kBrowserActuatorEndpointUrlParam{
    &kBrowserActuator, "BrowserActuatorEndpointUrl",
    "https://autobrowse.pa.googleapis.com/v1:"};

const base::FeatureParam<std::string> kSendSessionMessagePathParam{
    &kBrowserActuator, "BrowserActuatorSendSessionMessagePath",
    "sendSessionMessage"};

const base::FeatureParam<std::string> kWatchSessionsPathParam{
    &kBrowserActuator, "BrowserActuatorWatchSessionsPath", "watchSessions"};

const base::FeatureParam<std::string> kRecordLogsPathParam{
    &kBrowserActuator, "BrowserActuatorRecordLogsPath", "recordLogs"};

}  // namespace

BASE_FEATURE(kBrowserActuator, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorInternals, base::FEATURE_DISABLED_BY_DEFAULT);
#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kBrowserActuatorColocationProof,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorProfileRegistry,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorLocalActuationService,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)
BASE_FEATURE(kEnableBrowserActuatorForGlicExperimentalTriggering,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorTaskIngress, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorTaskIngressDebug,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserActuatorFlowLogging, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kBrowserActuatorOAuth2ScopeParam{
    &kBrowserActuator, "BrowserActuatorOAuth2Scope",
    "https://www.googleapis.com/auth/chrome.autobrowse.actuator"};

GURL GetSendSessionMessageEndpoint() {
  GURL base_url(base::StrCat({kBrowserActuatorEndpointUrlParam.Get(),
                              kSendSessionMessagePathParam.Get()}));
  return net::AppendQueryParameter(base_url, "alt", "proto");
}

GURL GetWatchSessionsEndPoint() {
  GURL base_url(base::StrCat(
      {kBrowserActuatorEndpointUrlParam.Get(), kWatchSessionsPathParam.Get()}));
  return net::AppendQueryParameter(base_url, "alt", "proto");
}

GURL GetRecordLogsEndpoint() {
  GURL base_url(base::StrCat(
      {kBrowserActuatorEndpointUrlParam.Get(), kRecordLogsPathParam.Get()}));
  return net::AppendQueryParameter(base_url, "alt", "proto");
}

}  // namespace browser_actuator
