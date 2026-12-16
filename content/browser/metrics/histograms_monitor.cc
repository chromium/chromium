// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/metrics/histograms_monitor.h"

#include "base/metrics/histogram_samples.h"
#include "base/metrics/statistics_recorder.h"

namespace content {

namespace {

base::StatisticsRecorder::Histograms GetAllHistograms() {
  return base::StatisticsRecorder::GetHistograms(
      /*include_persistent=*/true,
      /*exclude_flags=*/base::HistogramBase::Flags::kNoFlags);
}

}  // namespace

HistogramsMonitor::HistogramsMonitor() = default;

HistogramsMonitor::~HistogramsMonitor() = default;

void HistogramsMonitor::StartMonitoring() {
  histograms_snapshot_.clear();
  // Save a snapshot of all current histograms that will be used as a baseline.
  const base::StatisticsRecorder::Histograms histograms = GetAllHistograms();
  histograms_snapshot_.reserve(histograms.size());
  for (const base::HistogramBase* histogram : histograms) {
    histograms_snapshot_.insert_or_assign(histogram->name_hash(),
                                          histogram->SnapshotSamples());
  }
}

base::ListValue HistogramsMonitor::GetDiff(const std::string& query) {
  base::StatisticsRecorder::Histograms histograms =
      base::StatisticsRecorder::Sort(
          base::StatisticsRecorder::WithName(GetAllHistograms(), query,
                                             /*case_sensitive=*/false));
  return GetDiffInternal(histograms);
}

base::ListValue HistogramsMonitor::GetDiffInternal(
    const base::StatisticsRecorder::Histograms& histograms) {
  base::ListValue histograms_list;
  for (const base::HistogramBase* const histogram : histograms) {
    std::unique_ptr<base::HistogramSamples> snapshot =
        histogram->SnapshotSamples();
    auto it = histograms_snapshot_.find(histogram->name_hash());
    if (it != histograms_snapshot_.end()) {
      snapshot->Subtract(*it->second);
    }
    if (snapshot->TotalCount() > 0) {
      base::DictValue histogram_dict = snapshot->ToGraphDict(
          histogram->histogram_name(), histogram->flags());
      histograms_list.Append(std::move(histogram_dict));
    }
  }
  return histograms_list;
}

}  // namespace content
