// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/histogram_base.h"

#include <limits.h>

#include <memory>
#include <set>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback.h"
#include "base/json/json_string_value_serializer.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/sparse_histogram.h"
#include "base/metrics/statistics_recorder.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/pickle.h"
#include "base/process/process_handle.h"
#include "base/rand_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/trace_event/histogram_scope.h"  // no-presubmit-check
#include "base/values.h"

namespace base {

std::string HistogramTypeToString(HistogramType type) {
  switch (type) {
    case HISTOGRAM:
      return "HISTOGRAM";
    case LINEAR_HISTOGRAM:
      return "LINEAR_HISTOGRAM";
    case BOOLEAN_HISTOGRAM:
      return "BOOLEAN_HISTOGRAM";
    case CUSTOM_HISTOGRAM:
      return "CUSTOM_HISTOGRAM";
    case SPARSE_HISTOGRAM:
      return "SPARSE_HISTOGRAM";
    case DUMMY_HISTOGRAM:
      return "DUMMY_HISTOGRAM";
  }
  NOTREACHED();
}

// static
HistogramBase::NameStorage HistogramBase::NameStorage::CopyFrom(
    std::string_view name) {
  CHECK(!name.empty());
  CHECK_LE(name.size(), kMaxNameLength);
  auto buf = base::HeapArray<char>::Uninit(name.size() + 1);
  buf.copy_prefix_from(name);
  buf[name.size()] = '\0';
  return NameStorage(std::move(buf));
}

HistogramBase::NameStorage::NameStorage(NameStorage&& other)
    : owned_(std::move(other.owned_)), view_(std::exchange(other.view_, {})) {}

HistogramBase::NameStorage::~NameStorage() = default;

// static
HistogramBase::NameStorage HistogramBase::NameStorage::BorrowDurable(
    std::string_view name) {
  CHECK(!name.empty());
  CHECK_LE(name.size(), kMaxNameLength);
  return NameStorage(name);
}

HistogramBase::NameStorage::NameStorage(std::string_view borrowed)
    : view_(borrowed) {}

HistogramBase::NameStorage::NameStorage(base::HeapArray<char> owned)
    : owned_(std::move(owned)),
      view_(base::as_string_view(owned_.first(owned_.size() - 1))) {}

bool HistogramBase::NameStorage::ReleaseOwnership() {
  if (owned_.empty()) {
    return false;
  }
  CHECK_EQ(std::move(owned_).leak().data(), view_.data());
  return true;
}

HistogramBase::CountAndBucketData::CountAndBucketData(Count32 count,
                                                      int64_t sum,
                                                      ListValue buckets)
    : count(count), sum(sum), buckets(std::move(buckets)) {}

HistogramBase::CountAndBucketData::~CountAndBucketData() = default;

HistogramBase::CountAndBucketData::CountAndBucketData(
    CountAndBucketData&& other) = default;

HistogramBase::CountAndBucketData& HistogramBase::CountAndBucketData::operator=(
    CountAndBucketData&& other) = default;

const HistogramBase::Sample32 HistogramBase::kSampleType_MAX = INT_MAX;

// static
HistogramBase* HistogramBase::DeserializeInfo(
    PickleIterator* iter,
    HistogramBase::NameMapper mapper) {
  int type;
  if (!iter->ReadInt(&type)) {
    return nullptr;
  }

  HistogramBase* result;
  switch (type) {
    case HISTOGRAM:
      result = Histogram::DeserializeInfoImpl(iter, mapper);
      break;
    case LINEAR_HISTOGRAM:
      result = LinearHistogram::DeserializeInfoImpl(iter, mapper);
      break;
    case BOOLEAN_HISTOGRAM:
      result = BooleanHistogram::DeserializeInfoImpl(iter, mapper);
      break;
    case CUSTOM_HISTOGRAM:
      result = CustomHistogram::DeserializeInfoImpl(iter, mapper);
      break;
    case SPARSE_HISTOGRAM:
      result = SparseHistogram::DeserializeInfoImpl(iter, mapper);
      break;
    default:
      return nullptr;
  }

  if (result != nullptr &&
      result->GetHistogramType() != static_cast<HistogramType>(type)) {
    // If there's a type mismatch, this could be a DummyHistogram returned by
    // FactoryGetInternal() due to invalid arguments. In this case, return
    // nullptr to indicate an error.
    return nullptr;
  }
  return result;
}

HistogramBase::HistogramBase(NameStorage name)
    : histogram_name_(name.view_.data()),
      histogram_name_length_(base::saturated_cast<uint16_t>(name.view_.size())),
      flags_(kNoFlags),
      owns_histogram_name_(name.ReleaseOwnership()) {
  CHECK(histogram_name_);
  DCHECK(!name.view_.empty());
  DCHECK_LE(name.view_.size(), kMaxNameLength);
}

HistogramBase::~HistogramBase() {
  if (owns_histogram_name_) {
    base::HeapArray<char>::DeleteLeakedData(const_cast<char*>(histogram_name_));
  }
}

void HistogramBase::CheckName(std::string_view name) const {
  DCHECK_EQ(histogram_name(), name)
      << "Provided histogram name doesn't match instance name. Are you using a "
         "dynamic string in a macro?";
}

void HistogramBase::SetFlags(int32_t flags) {
  flags_.fetch_or(static_cast<uint16_t>(flags), std::memory_order_relaxed);
}

void HistogramBase::ClearFlags(int32_t flags) {
  flags_.fetch_and(static_cast<uint16_t>(~flags), std::memory_order_relaxed);
}

bool HistogramBase::HasFlags(int32_t flags) const {
  // Check this->flags() is a superset of |flags|, i.e. every flag in |flags| is
  // included.
  return (this->flags() & flags) == flags;
}

void HistogramBase::AddTimeMillisecondsGranularity(TimeDelta time) {
  Add(saturated_cast<Sample32>(time.InMilliseconds()));
}

void HistogramBase::AddTimeMicrosecondsGranularity(TimeDelta time) {
  // Intentionally drop high-resolution reports on clients with low-resolution
  // clocks. High-resolution metrics cannot make use of low-resolution data and
  // reporting it merely adds noise to the metric. https://crbug.com/807615#c16
  if (TimeTicks::IsHighResolution()) {
    Add(saturated_cast<Sample32>(time.InMicroseconds()));
  }
}

void HistogramBase::AddBoolean(bool value) {
  Add(value ? 1 : 0);
}

void HistogramBase::SerializeInfo(Pickle* pickle) const {
  pickle->WriteInt(GetHistogramType());
  SerializeInfoImpl(pickle);
}

uint32_t HistogramBase::FindCorruption(const HistogramSamples& samples) const {
  // Not supported by default.
  return NO_INCONSISTENCIES;
}

void HistogramBase::WriteJSON(std::string* output,
                              JSONVerbosityLevel verbosity_level) const {
  CountAndBucketData count_and_bucket_data = GetCountAndBucketData();
  DictValue parameters = GetParameters();

  JSONStringValueSerializer serializer(output);
  DictValue root;
  root.Set("name", histogram_name());
  root.Set("count", count_and_bucket_data.count);
  root.Set("sum", static_cast<double>(count_and_bucket_data.sum));
  root.Set("flags", flags());
  root.Set("params", std::move(parameters));
  if (verbosity_level != JSON_VERBOSITY_LEVEL_OMIT_BUCKETS) {
    root.Set("buckets", std::move(count_and_bucket_data.buckets));
  }
  root.Set("pid", static_cast<int>(GetUniqueIdForProcess().GetUnsafeValue()));
  serializer.Serialize(root);
}

void HistogramBase::FindAndRunCallbacks(HistogramBase::Sample32 sample) const {
  auto event_id = trace_event::HistogramScope::GetFlowId();
  StatisticsRecorder::GlobalSampleCallback global_sample_callback =
      StatisticsRecorder::global_sample_callback();
  if (global_sample_callback) {
    global_sample_callback(histogram_name(), name_hash(), sample, event_id);
  }

  // We check the flag first since it is very cheap and we can avoid the
  // function call and lock overhead of FindAndRunHistogramCallbacks().
  if (!HasFlags(kCallbackExists)) {
    return;
  }

  StatisticsRecorder::FindAndRunHistogramCallbacks(
      base::PassKey<HistogramBase>(), histogram_name(), name_hash(), sample,
      event_id);
}

HistogramBase::CountAndBucketData HistogramBase::GetCountAndBucketData() const {
  std::unique_ptr<HistogramSamples> snapshot = SnapshotSamples();
  Count32 count = snapshot->TotalCount();
  int64_t sum = snapshot->sum();
  std::unique_ptr<SampleCountIterator> it = snapshot->Iterator();

  ListValue buckets;
  while (!it->Done()) {
    Sample32 bucket_min;
    int64_t bucket_max;
    Count32 bucket_count;
    it->Get(&bucket_min, &bucket_max, &bucket_count);

    DictValue bucket_value;
    bucket_value.Set("low", bucket_min);
    // TODO(crbug.com/40228085): Make base::Value able to hold int64_t and
    // remove this cast.
    bucket_value.Set("high", static_cast<int>(bucket_max));
    bucket_value.Set("count", bucket_count);
    buckets.Append(std::move(bucket_value));
    it->Next();
  }

  return CountAndBucketData(count, sum, std::move(buckets));
}

void HistogramBase::WriteAscii(std::string* output) const {
  base::DictValue graph_dict = ToGraphDict();
  output->append(*graph_dict.FindStr("header"));
  output->append("\n");
  output->append(*graph_dict.FindStr("body"));
}

// static
HistogramBase::NameStorage HistogramBase::GetPermanentName(
    std::string_view name) {
  // A set of histogram names that provides the "permanent" lifetime required by
  // histogram objects for those strings that are not already code constants or
  // held in persistent memory. The container used for `permanent_names` MUST
  // support pointer-stability for its keys, due to small-string-optimization
  // in std::string.
  static base::NoDestructor<std::set<std::string, std::less<>>> permanent_names;
  static base::NoDestructor<Lock> permanent_names_lock;

  AutoLock lock(*permanent_names_lock);
  auto it = permanent_names->lower_bound(name);
  if (it == permanent_names->end() || *it != name) {
    it = permanent_names->emplace_hint(it, name);
  }
  return NameStorage::BorrowDurable(*it);
}

// static
std::string_view HistogramBase::MapHistogramName(
    std::string_view histogram_name,
    int* flags,
    const NameMapper& mapper) {
  const int original_flags = *flags;
  // The exemption only matters to `mapper`; clear it so histograms in this
  // process never carry it.
  *flags &= ~kExemptFromNameMappingFlag;
  if (histogram_name.empty() || histogram_name.size() > kMaxNameLength) {
    return {};
  }
  std::string_view name_to_use =
      mapper ? mapper.Run(histogram_name, original_flags) : histogram_name;
  if (name_to_use.size() > kMaxNameLength) {
    return {};
  }
  return name_to_use;
}

}  // namespace base
