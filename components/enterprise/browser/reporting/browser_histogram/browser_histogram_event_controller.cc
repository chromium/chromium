// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/sample_map.h"
#include "base/metrics/sample_vector.h"
#include "base/metrics/statistics_recorder.h"
#include "base/sequence_checker.h"

namespace enterprise_reporting {

BrowserHistogramEventController::AccumulatedHistogram::AccumulatedHistogram(
    std::string name,
    std::unique_ptr<base::HistogramSamples> samples)
    : name(std::move(name)), samples(std::move(samples)) {}

BrowserHistogramEventController::AccumulatedHistogram::AccumulatedHistogram(
    AccumulatedHistogram&&) noexcept = default;

BrowserHistogramEventController::AccumulatedHistogram&
BrowserHistogramEventController::AccumulatedHistogram::operator=(
    AccumulatedHistogram&&) noexcept = default;

BrowserHistogramEventController::AccumulatedHistogram::~AccumulatedHistogram() =
    default;

BrowserHistogramEventController::BrowserHistogramEventController(
    base::span<const std::string_view> allowlist)
    : allowlist_(base::ToVector(allowlist, [](std::string_view name) {
        return std::string(name);
      })) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

BrowserHistogramEventController::~BrowserHistogramEventController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.clear();
  accumulated_samples_.clear();
}

void BrowserHistogramEventController::SetActive(bool active) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active == active_) {
    return;
  }

  active_ = active;
  if (active_) {
    observers_.reserve(allowlist_.size());
    for (const std::string& histogram_name : allowlist_) {
      observers_.push_back(
          std::make_unique<
              base::StatisticsRecorder::ScopedHistogramSampleObserver>(
              histogram_name,
              base::BindRepeating(&BrowserHistogramEventController::OnSample,
                                  weak_factory_.GetWeakPtr())));
    }
  } else {
    observers_.clear();
    accumulated_samples_.clear();
  }
}

bool BrowserHistogramEventController::IsActive() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return active_;
}

bool BrowserHistogramEventController::HasPendingHistograms() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return !accumulated_samples_.empty();
}

size_t BrowserHistogramEventController::PendingHistogramCountForTesting()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return accumulated_samples_.size();
}

const base::HistogramSamples*
BrowserHistogramEventController::GetPendingSamplesForTesting(
    std::string_view histogram_name) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = accumulated_samples_.find(base::HashMetricName(histogram_name));
  return it != accumulated_samples_.end() ? it->second.samples.get() : nullptr;
}

void BrowserHistogramEventController::OnSample(
    std::string_view histogram_name,
    uint64_t name_hash,
    base::HistogramBase::Sample32 sample) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!active_) {
    return;
  }

  auto it = accumulated_samples_.find(name_hash);
  if (it == accumulated_samples_.end()) {
    base::HistogramBase* histogram =
        base::StatisticsRecorder::FindHistogram(name_hash, histogram_name);
    if (!histogram) {
      return;
    }

    std::unique_ptr<base::HistogramSamples> samples;
    switch (histogram->GetHistogramType()) {
      case base::HISTOGRAM:
      case base::LINEAR_HISTOGRAM:
      case base::BOOLEAN_HISTOGRAM:
      case base::CUSTOM_HISTOGRAM:
        samples = std::make_unique<base::SampleVector>(
            name_hash,
            static_cast<const base::Histogram*>(histogram)->bucket_ranges());
        break;
      case base::SPARSE_HISTOGRAM:
        samples = std::make_unique<base::SampleMap>(name_hash);
        break;
      case base::DUMMY_HISTOGRAM:
        return;
    }

    it = accumulated_samples_
             .emplace(name_hash,
                      AccumulatedHistogram{std::string(histogram_name),
                                           std::move(samples)})
             .first;
  }

  // TODO(crbug.com/565114982): Pass the actual sample count instead of assuming
  // 1.
  it->second.samples->Accumulate(sample, 1);
}

}  // namespace enterprise_reporting
