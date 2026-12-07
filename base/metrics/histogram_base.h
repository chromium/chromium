// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_METRICS_HISTOGRAM_BASE_H_
#define BASE_METRICS_HISTOGRAM_BASE_H_

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "base/atomicops.h"
#include "base/base_export.h"
#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "base/values.h"

namespace base {

namespace metrics_internal {

// UMA provides helper macros/functions for recording enum histograms which
// understand the conventions around `Enum::kMaxValue` and ensure the use of the
// correct boundary value (which defines the range of the overflow bucket). See
// crbug.com/40512541 for more background.
template <typename T>
concept HasKMaxValue = std::is_enum_v<T> && requires { T::kMaxValue; };

}  // namespace metrics_internal

class HistogramBase;
class HistogramSamples;
class Pickle;
class PickleIterator;

////////////////////////////////////////////////////////////////////////////////
// This enum is used to facilitate deserialization of histograms from other
// processes into the browser. If you create another class that inherits from
// HistogramBase, add new histogram types and names below.

enum HistogramType {
  HISTOGRAM,
  LINEAR_HISTOGRAM,
  BOOLEAN_HISTOGRAM,
  CUSTOM_HISTOGRAM,
  SPARSE_HISTOGRAM,
  DUMMY_HISTOGRAM,
};

// Controls the verbosity of the information when the histogram is serialized to
// a JSON.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.base.metrics
enum JSONVerbosityLevel {
  // The histogram is completely serialized.
  JSON_VERBOSITY_LEVEL_FULL,
  // The bucket information is not serialized.
  JSON_VERBOSITY_LEVEL_OMIT_BUCKETS,
};

std::string HistogramTypeToString(HistogramType type);

////////////////////////////////////////////////////////////////////////////////

class BASE_EXPORT HistogramBase {
 public:
  using Sample32 = int32_t;              // Used for samples.
  using AtomicCount = subtle::Atomic32;  // Used to count samples.
  using Count32 = int32_t;  // Used to manipulate counts in temporaries.
  // Used to rename or drop a histogram name when empty is returned. Receives
  // the histogram name and its deserialized flags.
  using NameMapper =
      base::RepeatingCallback<std::string_view(std::string_view name,
                                               int32_t flags)>;

  // Maximum length of a histogram name in bytes (excluding NUL terminator).
  // Bounded by `histogram_name_length_` (uint16_t) while reserving one value
  // so `name.size() < UINT16_MAX`.
  static constexpr size_t kMaxNameLength =
      std::numeric_limits<uint16_t>::max() - 1;

  // Move-only carrier for a histogram name passed into HistogramBase
  // construction. Either borrows durable external storage or owns a private
  // NUL-terminated copy whose ownership is transferred to HistogramBase.
  class BASE_EXPORT NameStorage {
   public:
    // Allocates a private NUL-terminated copy of `name` whose ownership is
    // transferred to the `HistogramBase` constructed from it.
    static NameStorage CopyFrom(std::string_view name);

    NameStorage(const NameStorage&) = delete;
    NameStorage& operator=(const NameStorage&) = delete;
    NameStorage(NameStorage&& other);
    NameStorage& operator=(NameStorage&&) = delete;
    ~NameStorage();

   private:
    friend class DummyHistogram;
    friend class HistogramBase;
    friend class PersistentHistogramAllocator;
    friend class HistogramNameStorageNocompileTest;

    // Borrows durable external storage (such as a string literal,
    // `GetPermanentName()`, or local persistent memory) that is guaranteed to
    // outlive the `HistogramBase` constructed from it and remain immutable.
    static NameStorage BorrowDurable(std::string_view name LIFETIME_BOUND);

    explicit NameStorage(std::string_view borrowed LIFETIME_BOUND);
    explicit NameStorage(base::HeapArray<char> owned);

    // Transfers ownership of `owned_` to the caller (which must free the
    // backing pointer via `base::HeapArray<char>::DeleteLeakedData()`).
    // Returns true if ownership was transferred, false if borrowing.
    bool ReleaseOwnership();

    // Holds a private NUL-terminated copy of the name when created via
    // `CopyFrom()`. Empty when borrowing durable external storage, after
    // `ReleaseOwnership()` transfers ownership to `HistogramBase`, or after
    // being moved from.
    base::HeapArray<char> owned_;

    // View of the name excluding any NUL terminator. Points into `owned_` when
    // created via `CopyFrom()` (remaining valid across `ReleaseOwnership()`
    // while `HistogramBase` finishes construction), or into durable external
    // storage when borrowing. Empty after being moved from.
    std::string_view view_;
  };

  static const Sample32 kSampleType_MAX;  // INT_MAX

  // Flags that control histogram behavior and metadata.
  //
  // CRITICAL INVARIANT FOR FLAGS AND DESERIALIZATION:
  // Histograms can be loaded from persistent memory allocators (PMA) mapped
  // as OS-level READ_ONLY memory (e.g., `FileMetricsProvider` reading leftover
  // .pma files during startup).
  //
  // Therefore, setting or clearing flags (via `SetFlags` / `ClearFlags`), as
  // well as any operations executed during flag deserialization in
  // `PersistentHistogramAllocator::CreateHistogram()`, MUST BE STRICTLY
  // READ-ONLY with zero side-effect writes to backing persistent memory
  // storage. Any write operation on a read-only PMA page will cause a SIGSEGV.
  //
  // Note: When adding a new flag to `Flags`, add it above `kAllFlags` and OR it
  // into `kAllFlags`.
  enum Flags : uint16_t {
    kNoFlags = 0x0,

    // Histogram should be UMA uploaded.
    kUmaTargetedHistogramFlag = 0x1,

    // Indicates that this is a stability histogram. This flag exists to specify
    // which histograms should be included in the initial stability log. Please
    // refer to |MetricsService::PrepareInitialStabilityLog|.
    kUmaStabilityHistogramFlag = kUmaTargetedHistogramFlag | 0x2,

    // Indicates that the histogram was pickled to be sent across an IPC
    // Channel. If we observe this flag on a histogram being aggregated into
    // after IPC, then we are running in a single process mode, and the
    // aggregation should not take place (as we would be aggregating back into
    // the source histogram!).
    kIPCSerializationSourceFlag = 0x10,

    // Indicates that a callback exists for when a new sample is recorded on
    // this histogram. We store this as a flag with the histogram since
    // histograms can be in performance critical code, and this allows us
    // to shortcut looking up the callback if it doesn't exist.
    kCallbackExists = 0x20,

    // Indicates that the histogram is held in "persistent" memory and may
    // be accessible between processes. This flag is set internally by the
    // allocator upon creation, rather than being passed as an input flag when
    // defining or creating a histogram.
    kIsPersistent = 0x40,

    // 0x80 was `kPumaRcTargetedHistogramFlag`. It stays unused so that flags
    // persisted by older versions are not misread.

    // Indicates that embedder name-mapping policies must keep this histogram
    // under its original name instead of dropping it when no mapping rule
    // matches it. A matching rule still applies. Cleared during
    // `DeserializeInfo()` after `NameMapper` runs. Pass at creation:
    // `SetFlags()` after creation does not reach persistent memory, and
    // `FactoryGet()` returns an existing histogram unchanged.
    kExemptFromNameMappingFlag = 0x100,

    // Mask of flags indicating that the histogram should be persisted in PMA
    // files. Currently, only UMA-targeted histograms (including stability
    // histograms, which include `kUmaTargetedHistogramFlag`) are persisted.
    // Unlike `kIsPersistent` (which is a state flag set internally on histograms
    // already allocated in persistent memory), this mask is checked against the
    // histogram's creation flags (e.g. `kUmaTargetedHistogramFlag`) to determine
    // whether to allocate the histogram in the GlobalHistogramAllocator.
    // Note: This constant should only be used for testing whether a histogram
    // should be persisted, and must not be passed as a flag when creating a
    // histogram.
    kPersistentHistogramFlagsMask = kUmaTargetedHistogramFlag,

    // A combination of all flags used in tests.
    kAllFlags = kUmaTargetedHistogramFlag | kUmaStabilityHistogramFlag |
                kIPCSerializationSourceFlag | kCallbackExists | kIsPersistent |
                kExemptFromNameMappingFlag,
  };

  // Histogram data inconsistency types.
  enum Inconsistency : uint32_t {
    NO_INCONSISTENCIES = 0x0,
    RANGE_CHECKSUM_ERROR = 0x1,
    BUCKET_ORDER_ERROR = 0x2,
    COUNT_HIGH_ERROR = 0x4,
    COUNT_LOW_ERROR = 0x8,

    NEVER_EXCEEDED_VALUE = 0x10,
  };

  // Create or find existing histogram that matches the pickled info.
  // The `mapper` callback is invoked with the original histogram name and its
  // deserialized flags (with `kIPCSerializationSourceFlag` cleared). It can
  // return a new name to rename the histogram, the original name to keep it, or
  // an empty string to drop the histogram entirely. This allows renaming
  // metrics during deserialization, e.g., adding prefixes based on process
  // type. `kExemptFromNameMappingFlag` is cleared after `mapper` runs so it is
  // not persisted on the deserialized histogram.
  // Returns nullptr if the pickled data has problems.
  static HistogramBase* DeserializeInfo(base::PickleIterator* iter,
                                        HistogramBase::NameMapper mapper);

  // Construct the base histogram from either durable external storage or a
  // private copy transferred into storage owned by this object.
  explicit HistogramBase(NameStorage name LIFETIME_BOUND);

  HistogramBase(const HistogramBase&) = delete;
  HistogramBase& operator=(const HistogramBase&) = delete;

  virtual ~HistogramBase();

  // Returns the histogram's name. The returned view is only guaranteed to
  // remain valid while `*this` is alive, as histograms recovered from shared
  // memory own a private copy of the name freed on destruction.
  std::string_view histogram_name() const LIFETIME_BOUND {
    return {histogram_name_, histogram_name_length_};
  }

  // Compares |name| to the histogram name and triggers a DCHECK if they do not
  // match. This is a helper function used by histogram macros, which results in
  // in more compact machine code being generated by the macros.
  virtual void CheckName(std::string_view name) const;

  // Get a unique ID for this histogram's samples.
  virtual uint64_t name_hash() const = 0;

  // Operations with Flags enum.
  int32_t flags() const { return flags_.load(std::memory_order_relaxed); }

  // Sets flags for this histogram instance.
  // Must not attempt to mutate backing persistent memory, as the instance
  // may be backed by a read-only memory segment.
  void SetFlags(int32_t flags);
  void ClearFlags(int32_t flags);
  bool HasFlags(int32_t flags) const;

  virtual HistogramType GetHistogramType() const = 0;

  // Whether the histogram has construction arguments as parameters specified.
  // For histograms that don't have the concept of minimum, maximum or
  // bucket_count, this function always returns false.
  virtual bool HasConstructionArguments(Sample32 expected_minimum,
                                        Sample32 expected_maximum,
                                        size_t expected_bucket_count) const = 0;

  virtual void Add(Sample32 value) = 0;

  // In Add function the |value| bucket is increased by one, but in some use
  // cases we need to increase this value by an arbitrary integer. AddCount
  // function increases the |value| bucket by |count|. |count| should be greater
  // than or equal to 1.
  virtual void AddCount(Sample32 value, int count) = 0;

  // Convenient functions that call Add(Sample32).
  void AddTime(TimeDelta time) { AddTimeMillisecondsGranularity(time); }
  void AddTimeMillisecondsGranularity(TimeDelta time);
  // Note: AddTimeMicrosecondsGranularity() drops the report if this client
  // doesn't have a high-resolution clock.
  void AddTimeMicrosecondsGranularity(TimeDelta time);
  void AddBoolean(bool value);

  virtual bool AddSamples(const HistogramSamples& samples) = 0;
  virtual bool AddSamplesFromPickle(base::PickleIterator* iter) = 0;

  // Serialize the histogram info into |pickle|.
  // Note: This only serializes the construction arguments of the histogram, but
  // does not serialize the samples.
  void SerializeInfo(base::Pickle* pickle) const;

  // Try to find out data corruption from histogram and the samples.
  // The returned value is a combination of Inconsistency enum.
  virtual uint32_t FindCorruption(const HistogramSamples& samples) const;

  // Snapshot the current complete set of sample data.
  // Note that histogram data is stored per-process. The browser process
  // periodically ingests data from subprocesses. As such, the browser
  // process can see histogram data from any process but other processes
  // can only see histogram data recorded in the subprocess.
  // Moreover, the data returned here may not be up to date:
  // - this function does not use a lock so data might not be synced
  //   (e.g., across cpu caches)
  // - in the browser process, the data from subprocesses may not have
  //   synced data from subprocesses via MergeHistogramDeltas() recently.
  //
  // Override with atomic/locked snapshot if needed.
  // NOTE: this data can overflow for long-running sessions. It should be
  // handled with care and this method is recommended to be used only
  // in about:histograms and test code.
  virtual std::unique_ptr<HistogramSamples> SnapshotSamples() const = 0;

  // Returns a copy of the samples that have not yet been logged. To mark the
  // returned samples as logged, see MarkSamplesAsLogged().
  //
  // See additional caveats by SnapshotSamples().
  //
  // WARNING: This may be called from a background thread by the metrics
  // collection system. Do not make a call to this unless it was properly vetted
  // by someone familiar with the system.
  // TODO(crbug.com/466140649): Consider gating this behind a PassKey, so that
  // eventually, only StatisticsRecorder can use this.
  virtual std::unique_ptr<HistogramSamples> SnapshotUnloggedSamples() const = 0;

  // Marks the passed |samples| as logged. More formally, the |samples| passed
  // will not appear in the samples returned by a subsequent call to
  // SnapshotDelta().
  //
  // See additional caveats by SnapshotSamples().
  //
  // WARNING: This may be called from a background thread by the metrics
  // collection system. Do not make a call to this unless it was properly vetted
  // by someone familiar with the system.
  // TODO(crbug.com/466140649): Consider gating this behind a PassKey, so that
  // eventually, only StatisticsRecorder can use this.
  virtual void MarkSamplesAsLogged(const HistogramSamples& samples) = 0;

  // Calculate the change (delta) in histogram counts since the previous call
  // to this method. Each successive call will return only those counts changed
  // since the last call. Calls to MarkSamplesAsLogged() will also affect the
  // samples returned. Logically, this function is equivalent to a call to
  // SnapshotUnloggedSamples() followed by a call to MarkSamplesAsLogged().
  //
  // See additional caveats by SnapshotSamples().
  //
  // WARNING: This may be called from a background thread by the metrics
  // collection system. Do not make a call to this unless it was properly vetted
  // by someone familiar with the system.
  virtual std::unique_ptr<HistogramSamples> SnapshotDelta() = 0;

  // Calculate the change (delta) in histogram counts since the previous call
  // to SnapshotDelta() but do so without modifying any internal data as to
  // what was previous logged. After such a call, no further calls to this
  // method or to SnapshotDelta() should be done as the result would include
  // data previously returned. Because no internal data is changed, this call
  // can be made on "const" histograms such as those with data held in
  // read-only memory.
  //
  // See additional caveats by SnapshotSamples().
  virtual std::unique_ptr<HistogramSamples> SnapshotFinalDelta() const = 0;

  // The following method provides graphical histogram displays.
  virtual void WriteAscii(std::string* output) const;

  // Returns histograms data as a Dict (or an empty dict if not available),
  // with the following format:
  // {"header": "Name of the histogram with samples, mean, and/or flags",
  // "body": "ASCII histogram representation"}
  virtual base::DictValue ToGraphDict() const = 0;

  // Produce a JSON representation of the histogram with |verbosity_level| as
  // the serialization verbosity. This is implemented with the help of
  // GetParameters and GetCountAndBucketData; overwrite them to customize the
  // output.
  void WriteJSON(std::string* output, JSONVerbosityLevel verbosity_level) const;

 protected:
  struct BASE_EXPORT CountAndBucketData {
    Count32 count;
    int64_t sum;
    ListValue buckets;

    CountAndBucketData(Count32 count, int64_t sum, ListValue buckets);
    ~CountAndBucketData();

    CountAndBucketData(CountAndBucketData&& other);
    CountAndBucketData& operator=(CountAndBucketData&& other);
  };

  // Subclasses should implement this function to make SerializeInfo work.
  virtual void SerializeInfoImpl(base::Pickle* pickle) const = 0;

  // Writes information about the construction parameters in |params|.
  virtual DictValue GetParameters() const = 0;

  // Returns information about the current (non-empty) buckets and their sample
  // counts to |buckets|, the total sample count to |count| and the total sum
  // to |sum|.
  CountAndBucketData GetCountAndBucketData() const;

  // Retrieves the registered callbacks for this histogram, if any, and runs
  // them passing |sample| as the parameter.
  void FindAndRunCallbacks(Sample32 sample) const;

  // Returns a `NameStorage` borrowing a permanent string that can be used for
  // histogram objects when the original string is not a code constant or held
  // in persistent memory.
  static NameStorage GetPermanentName(std::string_view name);

  // Maps `histogram_name` via `mapper` if set and clears
  // `kExemptFromNameMappingFlag` from `*flags`. Returns an empty view if
  // `histogram_name` or the mapped name is empty or exceeds `kMaxNameLength`.
  static std::string_view MapHistogramName(std::string_view histogram_name,
                                           int* flags,
                                           const NameMapper& mapper);

 private:
  friend class HistogramBaseTest;
  friend class HistogramThreadsafeTest;

  // A pointer to storage where the histogram name is held. This can be code
  // space, the output of GetPermanentName(), a private NUL-terminated copy
  // owned by this object (when `owns_histogram_name_` is true), or any other
  // immutable storage that lives at least as long as `*this`.
  const char* const histogram_name_;

  // The length of the string pointed to by `histogram_name_`. This is stored
  // to avoid having to recalculate the length every time `histogram_name_` is
  // used and to avoid reading beyond the strings alloc in the event of memory
  // tampering or corruption.
  const uint16_t histogram_name_length_;

  // Additional information about the histogram.
  std::atomic<uint16_t> flags_{0};

  // True when `histogram_name_` points to a private NUL-terminated buffer
  // allocated by `NameStorage::CopyFrom()` and owned by `*this`. Fits in the
  // existing tail padding after `flags_` on 64-bit platforms.
  const bool owns_histogram_name_;
};

}  // namespace base

#endif  // BASE_METRICS_HISTOGRAM_BASE_H_
