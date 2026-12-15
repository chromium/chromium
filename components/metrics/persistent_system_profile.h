// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_METRICS_PERSISTENT_SYSTEM_PROFILE_H_
#define COMPONENTS_METRICS_PERSISTENT_SYSTEM_PROFILE_H_

#include <stdint.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/sequence_checker.h"
#include "third_party/metrics_proto/system_profile.pb.h"

namespace base {
template <typename T>
struct DefaultSingletonTraits;
}  // namespace base

namespace metrics {

// Returns true when `graphics` contains initialized GPU info (a non-zero
// adapter vendor ID or a non-empty GL vendor string).
bool HasInitializedGpuInfo(
    const SystemProfileProto::Hardware::Graphics& graphics);

// Manages a copy of the system profile inside persistent memory segments.
class PersistentSystemProfile {
 public:
  PersistentSystemProfile();

  PersistentSystemProfile(const PersistentSystemProfile&) = delete;
  PersistentSystemProfile& operator=(const PersistentSystemProfile&) = delete;

  ~PersistentSystemProfile();

  // This object can store records in multiple memory allocators.
  void RegisterPersistentAllocator(
      base::PersistentMemoryAllocator* memory_allocator);
  void DeregisterPersistentAllocator(
      base::PersistentMemoryAllocator* memory_allocator);

  // Stores a complete system profile. Use the version taking the serialized
  // version if available to avoid multiple serialization actions. The
  // |complete| flag indicates that this profile contains all known information
  // and can replace whatever exists. If the flag is false, the existing profile
  // will only be replaced if it is also incomplete. This method should not be
  // called too many times with incomplete profiles before setting a complete
  // profile to prevent impact on startup.
  void SetSystemProfile(const std::string& serialized_profile, bool complete);
  void SetSystemProfile(const SystemProfileProto& profile, bool complete);

  // Records GPU info that became available after the startup profile was saved.
  // Applied on recovery only when the base profile lacks initialized GPU info.
  void RecordGpuInfo(const SystemProfileProto::Hardware::Graphics& gpu_info);

  // Records the existence of a field trial.
  void AddFieldTrial(std::string_view trial, std::string_view group);

  // Removes the field trial from the system profile.
  void RemoveFieldTrial(std::string_view trial);

  // Returns the references to the active system-profile segment(s) within
  // `memory_allocator` to flush to disk after a profile write. Returns an empty
  // vector if `memory_allocator` is not registered or has no active segments.
  std::vector<base::PersistentMemoryAllocator::Reference> GetFlushRefs(
      const base::PersistentMemoryAllocator* memory_allocator) const;

  // Tests if a persistent memory allocator contains an system profile.
  static bool HasSystemProfile(
      const base::PersistentMemoryAllocator& memory_allocator);

  // Retrieves the system profile from a persistent memory allocator. Returns
  // true if a profile was successfully retrieved. If null is passed for the
  // |system_profile|, only a basic check for the existence of one will be
  // done.
  static bool GetSystemProfile(
      const base::PersistentMemoryAllocator& memory_allocator,
      SystemProfileProto* system_profile);

 private:
  friend class PersistentSystemProfileTest;

  // Defines record types that can be stored inside our local Allocators.
  enum RecordType : uint8_t {
    kUnusedSpace = 0,  // The default value for empty memory.
    kSystemProfileProto,
    kFieldTrialInfo,
    kGpuInfo,
  };

  // A class for managing record allocations inside a single slot of a
  // persistent memory segment.
  class RecordAllocator {
   public:
    // Construct an allocator for writing with the given `type_id`, adopting any
    // `existing_refs` and ensuring at least one segment of `min_size` is ready.
    RecordAllocator(
        base::PersistentMemoryAllocator* memory_allocator,
        uint32_t type_id,
        std::vector<base::PersistentMemoryAllocator::Reference> existing_refs,
        size_t min_size);

    // Construct an allocator for reading.
    explicit RecordAllocator(
        const base::PersistentMemoryAllocator* memory_allocator);

    // Move is allowed for easy use with STL containers.
    RecordAllocator(const RecordAllocator&) = delete;
    RecordAllocator& operator=(const RecordAllocator&) = delete;
    RecordAllocator(RecordAllocator&&) noexcept;
    RecordAllocator& operator=(RecordAllocator&&);
    ~RecordAllocator();

    // These methods manage writing records to the allocator. Do not mix these
    // with "read" calls; it's one or the other.
    bool IsEmpty() const {
      return end_offset_ == 0 && next_segment_index_ <= 1;
    }
    void Reset();
    bool Write(RecordType type, std::string_view record);

    // Transitions this slot's segments to `new_type_id`. When activating
    // (`kTypeIdSystemProfile`), activates used segments head-to-tail so a
    // continuation segment is never active without its head; when retiring
    // (`kTypeIdSystemProfileInactive`), retires all segments tail-to-head.
    void SetType(uint32_t new_type_id);

    // Returns the references of segments currently used in this slot.
    std::vector<base::PersistentMemoryAllocator::Reference>
    GetActiveSegmentRefs() const;

    // Read a record from the allocator. Do not mix this with "write" calls;
    // it's one or the other.
    bool HasMoreData() const;
    bool Read(RecordType* type, std::string* record) const;

   private:
    // Advance to the next record segment in the memory allocator, creating a
    // new one if necessary with sufficient `min_size` space.
    bool AddSegment(size_t min_size);

    // Advance to the next record segment in the memory allocator (reader only).
    bool NextSegment() const;

    // Writes data to the current position, updating the passed values past
    // the amount written. Returns false in case of an error.
    bool WriteData(RecordType type, const char** data, size_t* data_size);

    // Reads data from the current position, updating the passed string
    // in-place. `type` must be initialized to kUnusedSpace and `record` must
    // be an empty string before the first call but unchanged thereafter.
    // Returns true when record is complete.
    bool ReadData(RecordType* type, std::string* record) const;

    // This never changes but can't be "const" because vector calls operator=().
    raw_ptr<base::PersistentMemoryAllocator> allocator_;  // Storage location.
    uint32_t type_id_;

    // Cached references to system profile segments owned by this slot in order,
    // avoiding full scans of unrelated allocations on every write.
    std::vector<base::PersistentMemoryAllocator::Reference> segment_refs_;
    size_t next_segment_index_ = 0;

    // Read/write cursor state (mutated by const read methods in reader mode).
    mutable uint32_t alloc_reference_ = 0;  // Last storage block.
    mutable size_t alloc_size_ = 0;         // Size of the block.
    mutable size_t end_offset_ = 0;         // End of data in block.
  };

  // Pairs two single-slot RecordAllocators (one active, one staging/inactive)
  // so profile updates stage into the inactive slot without overwriting the
  // currently active profile in place.
  class DoubleBufferedRecordAllocator {
   public:
    DoubleBufferedRecordAllocator(
        base::PersistentMemoryAllocator* memory_allocator,
        size_t min_size);

    DoubleBufferedRecordAllocator(const DoubleBufferedRecordAllocator&) =
        delete;
    DoubleBufferedRecordAllocator& operator=(
        const DoubleBufferedRecordAllocator&) = delete;
    DoubleBufferedRecordAllocator(DoubleBufferedRecordAllocator&&) noexcept;
    DoubleBufferedRecordAllocator& operator=(DoubleBufferedRecordAllocator&&);
    ~DoubleBufferedRecordAllocator();

    bool Write(RecordType type, std::string_view record);

    // Writes a new system profile (and optional GPU info replay record) using
    // double-buffered slots so the previously active profile stays intact while
    // the new profile is staged, then retires the old slot and activates the
    // staged slot. Returns false without disturbing the active slot if staging
    // fails.
    bool WriteProfile(std::string_view serialized_profile,
                      std::string_view serialized_gpu_info);

    std::vector<base::PersistentMemoryAllocator::Reference> GetFlushRefs()
        const;

    const base::PersistentMemoryAllocator* allocator() const {
      return allocator_;
    }

    bool has_complete_profile() const { return has_complete_profile_; }
    void set_complete_profile() { has_complete_profile_ = true; }

   private:
    static std::array<RecordAllocator, 2> CreateSlots(
        base::PersistentMemoryAllocator* memory_allocator,
        size_t min_size);

    raw_ptr<base::PersistentMemoryAllocator> allocator_;
    std::array<RecordAllocator, 2> slots_;
    size_t active_slot_ = 0;
    bool has_complete_profile_ = false;
  };

  // Write a record to all registered allocators.
  void WriteToAll(RecordType type, std::string_view record);

  // Merges all "update" records into a system profile.
  static void MergeUpdateRecords(
      const base::PersistentMemoryAllocator& memory_allocator,
      SystemProfileProto* system_profile);

  // The list of registered persistent allocators.
  std::vector<DoubleBufferedRecordAllocator> allocators_;

  // Serialized SystemProfileProto::Hardware::Graphics from the latest
  // RecordGpuInfo() call, replayed across incomplete profile rewrites.
  std::string serialized_gpu_info_;

  // Indicates if a complete profile has been stored to all allocators.
  bool all_have_complete_profile_ = false;

  SEQUENCE_CHECKER(sequence_checker_);
};

// A singleton instance of the above.
class GlobalPersistentSystemProfile : public PersistentSystemProfile {
 public:
  static GlobalPersistentSystemProfile* GetInstance();

  GlobalPersistentSystemProfile(const GlobalPersistentSystemProfile&) = delete;
  GlobalPersistentSystemProfile& operator=(
      const GlobalPersistentSystemProfile&) = delete;

 private:
  friend struct base::DefaultSingletonTraits<GlobalPersistentSystemProfile>;

  GlobalPersistentSystemProfile() = default;
  ~GlobalPersistentSystemProfile() = default;
};

}  // namespace metrics

#endif  // COMPONENTS_METRICS_PERSISTENT_SYSTEM_PROFILE_H_
