// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_ui.h"

#include "base/check.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/ui/webui/metrics_internals/field_trials_handler.h"
#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_access.h"
#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_features.h"
#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_handler.h"
#include "chrome/browser/ui/webui/metrics_internals/runtime_mutable_features_handler.h"
#include "chrome/common/webui_url_constants.h"
#include "components/grit/metrics_internals_resources.h"
#include "components/grit/metrics_internals_resources_map.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "ui/webui/webui_util.h"

#if BUILDFLAG(STRUCTURED_METRICS_DEBUG_ENABLED)
#include "chrome/browser/ui/webui/metrics_internals/structured_metrics_internals_handler.h"
#endif

bool MetricsInternalsUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && profiles::IsRegularUserProfile(profile);
}

// LINT.IfChange(metrics_internals_ui)

MetricsInternalsUI::MetricsInternalsUI(content::WebUI* web_ui)
    : WebUIController(web_ui) {
  // Set up the chrome://metrics-internals source.
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(),
      chrome::kChromeUIMetricsInternalsHost);

  // Add required resources.
  webui::SetupWebUIDataSource(source, kMetricsInternalsResources,
                              IDR_METRICS_INTERNALS_METRICS_INTERNALS_HTML);

  Profile* profile = Profile::FromBrowserContext(
      web_ui->GetWebContents()->GetBrowserContext());
  CHECK(profile);
  const bool show_names = ShouldShowMetricsInternalsTrialNames(*profile);
  const bool can_modify = CanModifyMetricsInternals(*profile);
  web_ui->AddMessageHandler(std::make_unique<MetricsInternalsHandler>());
  web_ui->AddMessageHandler(
      std::make_unique<RuntimeMutableFeaturesHandler>(show_names, can_modify));
  web_ui->AddMessageHandler(
      std::make_unique<FieldTrialsHandler>(show_names, can_modify));

// Set up the resource and message handler for
// chrome://metrics-internals/structured.
#if BUILDFLAG(STRUCTURED_METRICS_DEBUG_ENABLED)
  source->AddResourcePath(
      "structured", IDR_METRICS_INTERNALS_STRUCTURED_STRUCTURED_INTERNALS_HTML);
  source->AddResourcePath(
      "structured/",
      IDR_METRICS_INTERNALS_STRUCTURED_STRUCTURED_INTERNALS_HTML);
  web_ui->AddMessageHandler(
      std::make_unique<StructuredMetricsInternalsHandler>());
#endif

  source->AddBoolean(
      "enablePrivateMetricsTab",
      base::FeatureList::IsEnabled(features::kPrivateMetricsWebUI));
  source->AddBoolean("canModifyMetricsInternals", can_modify);
}

// LINT.ThenChange(//ios/chrome/browser/webui/ui_bundled/metrics_internals/metrics_internals_ui.mm)
