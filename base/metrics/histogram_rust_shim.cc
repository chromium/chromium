// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/histogram_rust_shim.h"

#include <stddef.h>
#include <stdint.h>

#include <string_view>

#include "base/check_deref.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/sparse_histogram.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"

namespace base::rust {

void record_bool(::rust::Str name, bool sample) {
  UmaHistogramBoolean(std::string_view(name), sample);
}

void record_exact_linear(::rust::Str name,
                         int32_t sample,
                         int32_t exclusive_max) {
  UmaHistogramExactLinear(std::string_view(name), sample, exclusive_max);
}

void record_percentage(::rust::Str name, int32_t percent) {
  UmaHistogramPercentage(std::string_view(name), percent);
}

void record_sparse(::rust::Str name, int32_t sample) {
  UmaHistogramSparse(std::string_view(name), sample);
}

void record_custom_counts(::rust::Str name,
                          int32_t sample,
                          int32_t min,
                          int32_t exclusive_max,
                          size_t buckets) {
  UmaHistogramCustomCounts(std::string_view(name), sample, min, exclusive_max,
                           buckets);
}

void record_counts_100(::rust::Str name, int32_t sample) {
  UmaHistogramCounts100(std::string_view(name), sample);
}

void record_counts_1000(::rust::Str name, int32_t sample) {
  UmaHistogramCounts1000(std::string_view(name), sample);
}

void record_counts_10000(::rust::Str name, int32_t sample) {
  UmaHistogramCounts10000(std::string_view(name), sample);
}

void record_counts_100000(::rust::Str name, int32_t sample) {
  UmaHistogramCounts100000(std::string_view(name), sample);
}

void record_counts_1m(::rust::Str name, int32_t sample) {
  UmaHistogramCounts1M(std::string_view(name), sample);
}

void record_counts_10m(::rust::Str name, int32_t sample) {
  UmaHistogramCounts10M(std::string_view(name), sample);
}

void record_memory_kb(::rust::Str name, int32_t sample_kb) {
  UmaHistogramMemoryKB(std::string_view(name), sample_kb);
}

void record_memory_mb(::rust::Str name, int32_t sample_mb) {
  UmaHistogramMemoryMB(std::string_view(name), sample_mb);
}

void record_memory_large_mb(::rust::Str name, int32_t sample_mb) {
  UmaHistogramMemoryLargeMB(std::string_view(name), sample_mb);
}

void record_custom_times(::rust::Str name,
                         int64_t sample_us,
                         int64_t min_us,
                         int64_t max_us,
                         size_t buckets) {
  UmaHistogramCustomTimes(std::string_view(name), Microseconds(sample_us),
                          Microseconds(min_us), Microseconds(max_us), buckets);
}

void record_short_times(::rust::Str name, int64_t sample_us) {
  UmaHistogramTimes(std::string_view(name), Microseconds(sample_us));
}

void record_medium_times(::rust::Str name, int64_t sample_us) {
  UmaHistogramMediumTimes(std::string_view(name), Microseconds(sample_us));
}

void record_long_times(::rust::Str name, int64_t sample_us) {
  UmaHistogramLongTimes(std::string_view(name), Microseconds(sample_us));
}

void record_long_times_100(::rust::Str name, int64_t sample_us) {
  UmaHistogramLongTimes100(std::string_view(name), Microseconds(sample_us));
}

void record_custom_microseconds_times(::rust::Str name,
                                      int64_t sample_us,
                                      int64_t min_us,
                                      int64_t max_us,
                                      size_t buckets) {
  UmaHistogramCustomMicrosecondsTimes(
      std::string_view(name), Microseconds(sample_us), Microseconds(min_us),
      Microseconds(max_us), buckets);
}

void record_microseconds_times(::rust::Str name, int64_t sample_us) {
  UmaHistogramMicrosecondsTimes(std::string_view(name),
                                Microseconds(sample_us));
}

int64_t time_ticks_now_microseconds() {
  return base::TimeTicks::Now().since_origin().InMicroseconds();
}

const HistogramBase& get_boolean_histogram(::rust::Str name) {
  return CHECK_DEREF(BooleanHistogram::FactoryGet(
      std::string_view(name), HistogramBase::kUmaTargetedHistogramFlag));
}

const HistogramBase& get_sparse_histogram(::rust::Str name) {
  return CHECK_DEREF(SparseHistogram::FactoryGet(
      std::string_view(name), HistogramBase::kUmaTargetedHistogramFlag));
}

const HistogramBase& get_exact_linear_histogram(::rust::Str name,
                                                int32_t exclusive_max) {
  return CHECK_DEREF(LinearHistogram::FactoryGet(
      std::string_view(name), 1, exclusive_max,
      checked_cast<size_t>(int64_t{exclusive_max} + 1),
      HistogramBase::kUmaTargetedHistogramFlag));
}

const HistogramBase& get_custom_counts_histogram(::rust::Str name,
                                                 int32_t min,
                                                 int32_t exclusive_max,
                                                 size_t buckets) {
  return CHECK_DEREF(
      Histogram::FactoryGet(std::string_view(name), min, exclusive_max, buckets,
                            HistogramBase::kUmaTargetedHistogramFlag));
}

const HistogramBase& get_custom_times_histogram(::rust::Str name,
                                                int64_t min_us,
                                                int64_t max_us,
                                                size_t buckets) {
  return CHECK_DEREF(Histogram::FactoryTimeGet(
      std::string_view(name), Microseconds(min_us), Microseconds(max_us),
      buckets, HistogramBase::kUmaTargetedHistogramFlag));
}

const HistogramBase& get_custom_microseconds_times_histogram(::rust::Str name,
                                                             int64_t min_us,
                                                             int64_t max_us,
                                                             size_t buckets) {
  return CHECK_DEREF(Histogram::FactoryMicrosecondsTimeGet(
      std::string_view(name), Microseconds(min_us), Microseconds(max_us),
      buckets, HistogramBase::kUmaTargetedHistogramFlag));
}

// Rust can only share a `&HistogramBase`, which cxx passes as a const
// reference. HistogramBase's Add methods are not const, but they are
// thread-safe and the histogram objects are never const, so casting away const
// here is fine.
void histogram_add(const HistogramBase& histogram, int32_t sample) {
  const_cast<HistogramBase&>(histogram).Add(sample);
}

void histogram_add_time_milliseconds(const HistogramBase& histogram,
                                     int64_t sample_us) {
  const_cast<HistogramBase&>(histogram).AddTimeMillisecondsGranularity(
      Microseconds(sample_us));
}

void histogram_add_time_microseconds(const HistogramBase& histogram,
                                     int64_t sample_us) {
  const_cast<HistogramBase&>(histogram).AddTimeMicrosecondsGranularity(
      Microseconds(sample_us));
}

}  // namespace base::rust
