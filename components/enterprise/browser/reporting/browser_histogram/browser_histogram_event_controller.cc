// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/sample_map.h"
#include "base/metrics/sample_vector.h"
#include "base/metrics/statistics_recorder.h"
#include "base/rand_util.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/metrics/histogram_encoder.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/policy_logger.h"

namespace enterprise_reporting {

namespace {
constexpr base::TimeDelta kMinUploadInterval = base::Seconds(30);
constexpr double kUploadIntervalJitterPercentage = 20.0;
}  // namespace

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
    UploadCallback upload_callback,
    base::span<const std::string_view> allowlist)
    : upload_callback_(std::move(upload_callback)),
      allowlist_(base::ToVector(allowlist, [](std::string_view name) {
        return std::string(name);
      })) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

BrowserHistogramEventController::~BrowserHistogramEventController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.clear();
  upload_timer_.Stop();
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
    ScheduleNextUpload();
  } else {
    observers_.clear();
    upload_timer_.Stop();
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

bool BrowserHistogramEventController::Flush(UploadDoneCallback done_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!upload_callback_ || accumulated_samples_.empty()) {
    return false;
  }

  base::flat_map<uint64_t, AccumulatedHistogram> pending_samples =
      std::move(accumulated_samples_);
  accumulated_samples_.clear();

  std::vector<AccumulatedHistogram> sorted_entries;
  sorted_entries.reserve(pending_samples.size());
  for (auto& [hash, entry] : pending_samples) {
    if (entry.samples && entry.samples->TotalCount() > 0) {
      sorted_entries.push_back(std::move(entry));
    }
  }
  if (sorted_entries.empty()) {
    return false;
  }

  std::sort(sorted_entries.begin(), sorted_entries.end(),
            [](const AccumulatedHistogram& a, const AccumulatedHistogram& b) {
              return a.name < b.name;
            });

  ::chrome::cros::reporting::proto::BrowserHistogramEvent histogram_event;
  for (const auto& entry : sorted_entries) {
    metrics::EncodeHistogramDelta(entry.name, *entry.samples, [&]() {
      return histogram_event.add_histograms();
    });
  }

  if (histogram_event.histograms_size() == 0) {
    return false;
  }

  VLOG_POLICY(1, REPORTING)
      << "Sending browser histogram report with "
      << histogram_event.histograms_size() << " histograms.";

  ::chrome::cros::reporting::proto::Event wrapper;
  *wrapper.mutable_browser_histogram_event() = std::move(histogram_event);

  upload_callback_.Run(
      std::move(wrapper),
      base::BindOnce(&BrowserHistogramEventController::OnUploadCompleted,
                     weak_factory_.GetWeakPtr(), std::move(done_callback)));
  return true;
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

void BrowserHistogramEventController::ScheduleNextUpload() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::TimeDelta base_interval = std::max(
      kChromeEnterpriseUMAMetricsUploadInterval.Get(), kMinUploadInterval);
  const base::TimeDelta delay = base::RandomizeByPercentage(
      base_interval, kUploadIntervalJitterPercentage);
  upload_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(&BrowserHistogramEventController::OnUploadTimerFired,
                     weak_factory_.GetWeakPtr()));
}

void BrowserHistogramEventController::OnUploadTimerFired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleNextUpload();
  Flush();
}

void BrowserHistogramEventController::OnUploadCompleted(
    UploadDoneCallback done_callback,
    policy::CloudPolicyClient::Result result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!result.IsSuccess()) {
    // Failed uploads are not retried; the samples for this interval are
    // dropped.
    if (result.IsDMServerError()) {
      DLOG(WARNING) << "Browser histogram event upload failed with status "
                    << result.GetDMServerError();
    } else if (result.IsClientNotRegisteredError()) {
      DLOG(WARNING)
          << "Browser histogram event upload failed: client not registered.";
    }
  }
  std::move(done_callback).Run(result);
}

}  // namespace enterprise_reporting
