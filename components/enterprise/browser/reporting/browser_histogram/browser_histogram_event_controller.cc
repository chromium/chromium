// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/sequence_checker.h"

namespace enterprise_reporting {

BrowserHistogramEventController::BrowserHistogramEventController(
    base::span<const std::string_view> allowlist)
    : allowlist_(base::ToVector(allowlist, [](std::string_view name) {
        return std::string(name);
      })) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

BrowserHistogramEventController::~BrowserHistogramEventController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void BrowserHistogramEventController::SetActive(bool active) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  active_ = active;
}

bool BrowserHistogramEventController::IsActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return active_;
}

}  // namespace enterprise_reporting
