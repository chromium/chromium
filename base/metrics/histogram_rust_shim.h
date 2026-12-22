// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_METRICS_HISTOGRAM_RUST_SHIM_H_
#define BASE_METRICS_HISTOGRAM_RUST_SHIM_H_

#include <stddef.h>
#include <stdint.h>

#include "third_party/rust/cxx/v1/cxx.h"

namespace base {
class HistogramBase;
}  // namespace base

namespace base::rust {

void record_bool(::rust::Str name, bool sample);
void record_exact_linear(::rust::Str name,
                         int32_t sample,
                         int32_t exclusive_max);
void record_percentage(::rust::Str name, int32_t percent);
void record_sparse(::rust::Str name, int32_t sample);
void record_custom_counts(::rust::Str name,
                          int32_t sample,
                          int32_t min,
                          int32_t exclusive_max,
                          size_t buckets);
void record_counts_100(::rust::Str name, int32_t sample);
void record_counts_1000(::rust::Str name, int32_t sample);
void record_counts_10000(::rust::Str name, int32_t sample);
void record_counts_100000(::rust::Str name, int32_t sample);
void record_counts_1m(::rust::Str name, int32_t sample);
void record_counts_10m(::rust::Str name, int32_t sample);
void record_memory_kb(::rust::Str name, int32_t sample_kb);
void record_memory_mb(::rust::Str name, int32_t sample_mb);
void record_memory_large_mb(::rust::Str name, int32_t sample_mb);
void record_custom_times(::rust::Str name,
                         int64_t sample_us,
                         int64_t min_us,
                         int64_t max_us,
                         size_t buckets);
void record_short_times(::rust::Str name, int64_t sample_us);
void record_medium_times(::rust::Str name, int64_t sample_us);
void record_long_times(::rust::Str name, int64_t sample_us);
void record_long_times_100(::rust::Str name, int64_t sample_us);
void record_custom_microseconds_times(::rust::Str name,
                                      int64_t sample_us,
                                      int64_t min_us,
                                      int64_t max_us,
                                      size_t buckets);
void record_microseconds_times(::rust::Str name, int64_t sample_us);
int64_t time_ticks_now_microseconds();

// Lookups and sample recording for the cached histogram handles in
// histogram.rs. The returned references stay valid for the life of the
// process, like the pointers cached by the C++ UMA_HISTOGRAM_* macros:
// registered histograms are leaked, and the fallback DummyHistogram is a
// never-destroyed singleton. Recording takes a const reference because Rust
// shares the histogram across threads; HistogramBase is thread-safe.
const HistogramBase& get_boolean_histogram(::rust::Str name);
const HistogramBase& get_sparse_histogram(::rust::Str name);
const HistogramBase& get_exact_linear_histogram(::rust::Str name,
                                                int32_t exclusive_max);
const HistogramBase& get_custom_counts_histogram(::rust::Str name,
                                                 int32_t min,
                                                 int32_t exclusive_max,
                                                 size_t buckets);
const HistogramBase& get_custom_times_histogram(::rust::Str name,
                                                int64_t min_us,
                                                int64_t max_us,
                                                size_t buckets);
const HistogramBase& get_custom_microseconds_times_histogram(::rust::Str name,
                                                             int64_t min_us,
                                                             int64_t max_us,
                                                             size_t buckets);
void histogram_add(const HistogramBase& histogram, int32_t sample);
void histogram_add_time_milliseconds(const HistogramBase& histogram,
                                     int64_t sample_us);
void histogram_add_time_microseconds(const HistogramBase& histogram,
                                     int64_t sample_us);

}  // namespace base::rust

#endif  // BASE_METRICS_HISTOGRAM_RUST_SHIM_H_
