// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_controller.h"

#include <string>
#include <utility>

#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/types/pass_key.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/default_browser_metrics.h"
#include "chrome/browser/default_browser/default_browser_setter.h"

namespace default_browser {

DefaultBrowserController::DefaultBrowserController(
    DefaultBrowserManager& manager,
    DefaultBrowserSetterType setter_type,
    DefaultBrowserEntrypointType ui_entrypoint)
    : manager_(manager),
      setter_type_(setter_type),
      ui_entrypoint_(ui_entrypoint) {}

DefaultBrowserController::~DefaultBrowserController() = default;

void DefaultBrowserController::OnShown() {
  IncrementShownMetric();
}

void DefaultBrowserController::OnAccepted(
    DefaultBrowserControllerCompletionCallback completion_callback,
    const DefaultBrowserSetter::ExecuteParams& params) {
  RecordInteractionMetric(DefaultBrowserInteractionType::kAccepted);
  manager_->RunSetter(base::PassKey<DefaultBrowserController>(), setter_type_,
                      ui_entrypoint_, params, std::move(completion_callback));
}

void DefaultBrowserController::OnIgnored() {
  RecordInteractionMetric(DefaultBrowserInteractionType::kIgnored);
}

void DefaultBrowserController::OnDismissed() {
  RecordInteractionMetric(DefaultBrowserInteractionType::kDismissed);
}

void DefaultBrowserController::OnClosedOnDefaultRestored() {
  RecordInteractionMetric(
      DefaultBrowserInteractionType::kClosedOnDefaultRestored);
}

// static
void DefaultBrowserController::RecordRetryCount(
    DefaultBrowserEntrypointType ui_entrypoint,
    int retry_count) {
  CHECK_GE(retry_count, 0);
  CHECK_LE(retry_count, kMaxRecordedRetryCount);
  base::UmaHistogramExactLinear(
      GetEntrypointHistogramName(ui_entrypoint, GetDefaultBrowserSetterType(),
                                 "RetryCount"),
      retry_count, /*exclusive_max=*/kMaxRecordedRetryCount + 1);
}

void DefaultBrowserController::IncrementShownMetric() {
  base::UmaHistogramCounts100(
      GetEntrypointHistogramName(ui_entrypoint_, setter_type(), "Shown"), 1);
}

void DefaultBrowserController::RecordInteractionMetric(
    DefaultBrowserInteractionType interaction) {
  base::UmaHistogramEnumeration(
      GetEntrypointHistogramName(ui_entrypoint_, setter_type(), "Interaction"),
      interaction);
}

}  // namespace default_browser
