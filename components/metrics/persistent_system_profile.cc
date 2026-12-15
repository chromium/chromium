// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/persistent_system_profile.h"

#include <algorithm>
#include <array>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "base/atomicops.h"
#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/debug/crash_logging.h"
#include "base/memory/singleton.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/notreached.h"
#include "base/pickle.h"
#include "base/strings/string_view_util.h"
#include "components/variations/active_field_trials.h"

namespace metrics {

namespace {

// To provide atomic addition of records so that there is no confusion between
// writers and readers, all of the metadata about a record is contained in a
// structure that can be stored as a single atomic 32-bit word.
union RecordHeader {
  struct {
    unsigned continued : 1;  // Flag indicating if there is more after this.
    unsigned type : 7;       // The type of this record.
    unsigned amount : 24;    // The amount of data to follow.
  } as_parts;
  base::subtle::Atomic32 as_atomic;
};

constexpr uint32_t kTypeIdSystemProfile = 0x330A7150;  // SHA1(SystemProfile)
// Type ID for inactive (staging/retired) system profile segments used during
// double-buffered writes. Readers only iterate `kTypeIdSystemProfile`, so
// inactive segments are invisible to both current and older readers.
constexpr uint32_t kTypeIdSystemProfileInactive = kTypeIdSystemProfile + 1;
constexpr size_t kSystemProfileAllocSize = 4 << 10;  // 4 KiB
constexpr size_t kMaxRecordSize = (1 << 24) - sizeof(RecordHeader);
constexpr char kFieldTrialDeletionSentinel[] = "";

static_assert(sizeof(RecordHeader) == sizeof(base::subtle::Atomic32),
              "bad RecordHeader size");
static_assert(base::PersistentMemoryAllocator::kAllocAlignment %
                      sizeof(RecordHeader) ==
                  0,
              "RecordHeader size must divide kAllocAlignment");

// Calculate the size of a record based on the amount of data. This adds room
// for the record header and rounds up to the next multiple of the record-header
// size.
size_t CalculateRecordSize(size_t data_amount) {
  return base::bits::AlignUp(data_amount + sizeof(RecordHeader),
                             sizeof(RecordHeader));
}

}  // namespace

PersistentSystemProfile::RecordAllocator::RecordAllocator(
    base::PersistentMemoryAllocator* memory_allocator,
    uint32_t type_id,
    std::vector<base::PersistentMemoryAllocator::Reference> existing_refs,
    size_t min_size)
    : allocator_(memory_allocator),
      type_id_(type_id),
      segment_refs_(std::move(existing_refs)) {
  Reset();
  AddSegment(min_size);
}

PersistentSystemProfile::RecordAllocator::RecordAllocator(
    const base::PersistentMemoryAllocator* memory_allocator)
    : allocator_(
          const_cast<base::PersistentMemoryAllocator*>(memory_allocator)),
      type_id_(kTypeIdSystemProfile) {}

PersistentSystemProfile::RecordAllocator::RecordAllocator(
    RecordAllocator&&) noexcept = default;
PersistentSystemProfile::RecordAllocator&
PersistentSystemProfile::RecordAllocator::operator=(RecordAllocator&&) =
    default;
PersistentSystemProfile::RecordAllocator::~RecordAllocator() = default;

void PersistentSystemProfile::RecordAllocator::Reset() {
  // Clear the first word of all blocks so they're known to be "empty".
  for (base::PersistentMemoryAllocator::Reference ref : segment_refs_) {
    // Get the block as a char* and cast it. It can't be fetched directly as
    // an array of RecordHeader because that's not a fundamental type and only
    // arrays of fundamental types are allowed. Use kTypeIdAny because tail
    // segments in a slot may have `kTypeIdSystemProfileInactive`.
    RecordHeader* header =
        reinterpret_cast<RecordHeader*>(allocator_->GetAsArray<char>(
            ref, base::PersistentMemoryAllocator::kTypeIdAny,
            sizeof(RecordHeader)));
    // `header` may be null if the underlying persistent memory is corrupted
    // concurrently after the segment was validated.
    if (header) {
      base::subtle::NoBarrier_Store(&header->as_atomic, 0);
    }
  }

  // Reset slot cursors.
  next_segment_index_ = 0;
  alloc_reference_ = 0;
  alloc_size_ = 0;
  end_offset_ = 0;
}

bool PersistentSystemProfile::RecordAllocator::Write(RecordType type,
                                                     std::string_view record) {
  const char* data = record.data();
  size_t remaining_size = record.size();

  // Allocate space and write records until everything has been stored.
  do {
    if (end_offset_ == alloc_size_) {
      if (!AddSegment(remaining_size)) {
        return false;
      }
    }
    // Write out as much of the data as possible. `data` and `remaining_size`
    // are updated in place.
    if (!WriteData(type, &data, &remaining_size)) {
      return false;
    }
  } while (remaining_size > 0);

  return true;
}

void PersistentSystemProfile::RecordAllocator::SetType(uint32_t new_type_id) {
  if (new_type_id == kTypeIdSystemProfile) {
    // Activate used segments head-to-tail so a continuation segment is never
    // active without its head segment (if interrupted mid-activation, a reader
    // hits NextSegment() == false on continued == 1 and fails cleanly).
    for (size_t i = 0; i < next_segment_index_; ++i) {
      allocator_->ChangeType(segment_refs_[i], kTypeIdSystemProfile,
                             kTypeIdSystemProfileInactive, /*clear=*/false);
    }
  } else {
    // Retire segments tail-to-head so a continuation segment is never left
    // active after its head segment is retired.
    for (size_t i = segment_refs_.size(); i > 0; --i) {
      allocator_->ChangeType(segment_refs_[i - 1], kTypeIdSystemProfileInactive,
                             kTypeIdSystemProfile, /*clear=*/false);
    }
  }
  type_id_ = new_type_id;
}

std::vector<base::PersistentMemoryAllocator::Reference>
PersistentSystemProfile::RecordAllocator::GetActiveSegmentRefs() const {
  return std::vector<base::PersistentMemoryAllocator::Reference>(
      segment_refs_.begin(), segment_refs_.begin() + next_segment_index_);
}

bool PersistentSystemProfile::RecordAllocator::HasMoreData() const {
  if (alloc_reference_ == 0 && !NextSegment()) {
    return false;
  }

  char* block = allocator_->GetAsArray<char>(alloc_reference_,
                                             kTypeIdSystemProfile, alloc_size_);
  if (!block) {
    return false;
  }

  RecordHeader header;
  header.as_atomic =
      base::subtle::Acquire_Load(reinterpret_cast<base::subtle::Atomic32*>(
          UNSAFE_TODO(block + end_offset_)));
  return header.as_parts.type != kUnusedSpace;
}

bool PersistentSystemProfile::RecordAllocator::Read(RecordType* type,
                                                    std::string* record) const {
  *type = kUnusedSpace;
  record->clear();

  // Access data and read records until everything has been loaded.
  while (true) {
    if (end_offset_ == alloc_size_) {
      if (!NextSegment()) {
        return false;
      }
    }
    if (ReadData(type, record)) {
      return *type != kUnusedSpace;
    }
  }
}

bool PersistentSystemProfile::RecordAllocator::NextSegment() const {
  base::PersistentMemoryAllocator::Iterator iter(allocator_, alloc_reference_);
  uint32_t ref = iter.GetNextOfType(kTypeIdSystemProfile, &alloc_size_);
  if (!ref) {
    return false;
  }
  alloc_reference_ = ref;
  end_offset_ = 0;
  return true;
}

bool PersistentSystemProfile::RecordAllocator::AddSegment(size_t min_size) {
  if (next_segment_index_ < segment_refs_.size()) {
    const base::PersistentMemoryAllocator::Reference ref =
        segment_refs_[next_segment_index_++];
    if (type_id_ == kTypeIdSystemProfile &&
        allocator_->GetType(ref) == kTypeIdSystemProfileInactive) {
      if (!allocator_->ChangeType(ref, kTypeIdSystemProfile,
                                  kTypeIdSystemProfileInactive,
                                  /*clear=*/false)) {
        return false;
      }
    }
    alloc_reference_ = ref;
    end_offset_ = 0;
    // The first record-header should have been zeroed as part of the allocation
    // or by the "reset" procedure.
    base::subtle::Atomic32* header =
        allocator_->GetAsArray<base::subtle::Atomic32>(
            alloc_reference_, type_id_, 1, &alloc_size_);
    if (!header) {
      return false;
    }
    DCHECK_EQ(0, base::subtle::NoBarrier_Load(header));
    return true;
  }

  const size_t size =
      std::max(CalculateRecordSize(min_size), kSystemProfileAllocSize);

  size_t new_alloc_size = 0;
  const base::PersistentMemoryAllocator::Reference ref =
      allocator_->Allocate(size, type_id_, &new_alloc_size);
  if (!ref) {
    return false;  // Allocator must be full.
  }
  allocator_->MakeIterable(ref);

  segment_refs_.push_back(ref);
  next_segment_index_ = segment_refs_.size();
  alloc_reference_ = ref;
  alloc_size_ = new_alloc_size;
  end_offset_ = 0;
  return true;
}

bool PersistentSystemProfile::RecordAllocator::WriteData(RecordType type,
                                                         const char** data,
                                                         size_t* data_size) {
  char* block =
      allocator_->GetAsArray<char>(alloc_reference_, type_id_, alloc_size_);
  if (!block) {
    return false;  // It's bad if there is no accessible block.
  }

  const size_t max_write_size = std::min(
      kMaxRecordSize, alloc_size_ - end_offset_ - sizeof(RecordHeader));
  const size_t write_size = std::min(*data_size, max_write_size);
  const size_t record_size = CalculateRecordSize(write_size);
  DCHECK_LT(write_size, record_size);

  // Write the data and the record header.
  RecordHeader header;
  header.as_atomic = 0;
  header.as_parts.type = type;
  header.as_parts.amount = write_size;
  header.as_parts.continued = (write_size < *data_size);
  const size_t offset = end_offset_;
  end_offset_ += record_size;
  DCHECK_GE(alloc_size_, end_offset_);
  if (end_offset_ < alloc_size_) {
    // An empty record header has to be next before this one gets written.
    base::subtle::NoBarrier_Store(reinterpret_cast<base::subtle::Atomic32*>(
                                      UNSAFE_TODO(block + end_offset_)),
                                  0);
  }
  UNSAFE_TODO(memcpy(block + offset + sizeof(header), *data, write_size));
  base::subtle::Release_Store(
      reinterpret_cast<base::subtle::Atomic32*>(UNSAFE_TODO(block + offset)),
      header.as_atomic);

  // Account for what was stored and prepare for follow-on records with any
  // remaining data.
  UNSAFE_TODO(*data += write_size);
  *data_size -= write_size;

  return true;
}

bool PersistentSystemProfile::RecordAllocator::ReadData(
    RecordType* type,
    std::string* record) const {
  DCHECK_GT(alloc_size_, end_offset_);

  char* block = allocator_->GetAsArray<char>(alloc_reference_,
                                             kTypeIdSystemProfile, alloc_size_);
  if (!block) {
    *type = kUnusedSpace;
    return true;  // No more data.
  }

  // Get and validate the record header.
  RecordHeader header;
  header.as_atomic =
      base::subtle::Acquire_Load(reinterpret_cast<base::subtle::Atomic32*>(
          UNSAFE_TODO(block + end_offset_)));
  bool continued = !!header.as_parts.continued;
  if (header.as_parts.type == kUnusedSpace) {
    *type = kUnusedSpace;
    return true;  // End of all records.
  } else if (*type == kUnusedSpace) {
    *type = static_cast<RecordType>(header.as_parts.type);
  } else if (*type != header.as_parts.type) {
    DUMP_WILL_BE_NOTREACHED();  // Continuation didn't match start of
                                // record.
    *type = kUnusedSpace;
    record->clear();
    return false;
  }
  size_t read_size = header.as_parts.amount;
  if (end_offset_ + sizeof(header) + read_size > alloc_size_) {
    // TODO(crbug.com/40064026): Remove these. They are used to investigate
    // unexpected failures.
    SCOPED_CRASH_KEY_NUMBER("PersistentSystemProfile", "end_offset_",
                            end_offset_);
    SCOPED_CRASH_KEY_NUMBER("PersistentSystemProfile", "read_size", read_size);
    SCOPED_CRASH_KEY_NUMBER("PersistentSystemProfile", "alloc_size_",
                            alloc_size_);
    DUMP_WILL_BE_NOTREACHED();  // Invalid header amount.
    *type = kUnusedSpace;
    return true;  // Don't try again.
  }

  // Append the record data to the output string.
  record->append(UNSAFE_TODO(block + end_offset_ + sizeof(header)), read_size);
  end_offset_ += CalculateRecordSize(read_size);
  DCHECK_GE(alloc_size_, end_offset_);

  return !continued;
}

// static
std::array<PersistentSystemProfile::RecordAllocator, 2>
PersistentSystemProfile::DoubleBufferedRecordAllocator::CreateSlots(
    base::PersistentMemoryAllocator* memory_allocator,
    size_t min_size) {
  // Scan once at registration time to adopt any pre-existing active or inactive
  // system profile segments before caching them in the two slots.
  std::vector<base::PersistentMemoryAllocator::Reference> active_refs;
  std::vector<base::PersistentMemoryAllocator::Reference> inactive_refs;
  base::PersistentMemoryAllocator::Iterator iter(memory_allocator);
  uint32_t type = 0;
  while (base::PersistentMemoryAllocator::Reference ref = iter.GetNext(&type)) {
    if (type == kTypeIdSystemProfile) {
      active_refs.push_back(ref);
      // Transition pre-existing active segments to inactive so only the head
      // segment reactivated in slot 0 is initially visible to readers.
      memory_allocator->ChangeType(ref, kTypeIdSystemProfileInactive,
                                   kTypeIdSystemProfile, /*clear=*/false);
    } else if (type == kTypeIdSystemProfileInactive) {
      inactive_refs.push_back(ref);
    }
  }
  return {
      RecordAllocator(memory_allocator, kTypeIdSystemProfile,
                      std::move(active_refs), min_size),
      RecordAllocator(memory_allocator, kTypeIdSystemProfileInactive,
                      std::move(inactive_refs), min_size),
  };
}

PersistentSystemProfile::DoubleBufferedRecordAllocator::
    DoubleBufferedRecordAllocator(
        base::PersistentMemoryAllocator* memory_allocator,
        size_t min_size)
    : allocator_(memory_allocator),
      slots_(CreateSlots(memory_allocator, min_size)) {}

PersistentSystemProfile::DoubleBufferedRecordAllocator::
    DoubleBufferedRecordAllocator(DoubleBufferedRecordAllocator&&) noexcept =
        default;
PersistentSystemProfile::DoubleBufferedRecordAllocator&
PersistentSystemProfile::DoubleBufferedRecordAllocator::operator=(
    DoubleBufferedRecordAllocator&&) = default;
PersistentSystemProfile::DoubleBufferedRecordAllocator::
    ~DoubleBufferedRecordAllocator() = default;

bool PersistentSystemProfile::DoubleBufferedRecordAllocator::Write(
    RecordType type,
    std::string_view record) {
  return slots_[active_slot_].Write(type, record);
}

bool PersistentSystemProfile::DoubleBufferedRecordAllocator::WriteProfile(
    std::string_view serialized_profile,
    std::string_view serialized_gpu_info) {
  auto write_records = [&](RecordAllocator& slot) {
    if (!slot.Write(kSystemProfileProto, serialized_profile)) {
      return false;
    }
    if (!serialized_gpu_info.empty()) {
      // Failures to write the optional GPU info update record are explicitly
      // ignored so the main system profile write still succeeds.
      slot.Write(kGpuInfo, serialized_gpu_info);
    }
    return true;
  };

  RecordAllocator& active = slots_[active_slot_];
  // If the active slot is completely empty (e.g. the very first write after
  // registration, before any records have been written), write directly into
  // it. This also preserves behavior on tiny allocators that only have room for
  // a single 4 KiB segment.
  if (active.IsEmpty()) {
    if (!write_records(active)) {
      active.Reset();
      return false;
    }
    return true;
  }

  // Stage the new profile into the inactive slot so the previously active
  // profile stays intact for concurrent readers and in-flight flushes, and
  // remains untouched if staging fails (e.g. allocator full).
  const size_t staging_slot = 1 - active_slot_;
  RecordAllocator& staging = slots_[staging_slot];
  staging.Reset();
  if (!write_records(staging)) {
    staging.Reset();
    return false;
  }

  // Always retire the old active slot before publishing the staged slot so a
  // concurrent reader's NextSegment() never mixes segments across slots.
  active.SetType(kTypeIdSystemProfileInactive);
  staging.SetType(kTypeIdSystemProfile);
  active_slot_ = staging_slot;
  return true;
}

std::vector<base::PersistentMemoryAllocator::Reference>
PersistentSystemProfile::DoubleBufferedRecordAllocator::GetFlushRefs() const {
  // Intentionally return only the active slot's segments: flushing the retired
  // slot's BlockHeader page(s) would re-introduce a page-level msync() race
  // when the next write stages into that slot and double FlushFileBuffers() /
  // msync() disk barriers per write. On sudden power loss before OS writeback
  // of the retired header, recovery cleanly reads the prior valid profile.
  return slots_[active_slot_].GetActiveSegmentRefs();
}

PersistentSystemProfile::PersistentSystemProfile() = default;

PersistentSystemProfile::~PersistentSystemProfile() = default;

void PersistentSystemProfile::RegisterPersistentAllocator(
    base::PersistentMemoryAllocator* memory_allocator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Create and store the allocator. A `min_size` of "1" ensures that a memory
  // block is reserved now.
  allocators_.emplace_back(memory_allocator, 1);
  all_have_complete_profile_ = false;
}

void PersistentSystemProfile::DeregisterPersistentAllocator(
    base::PersistentMemoryAllocator* memory_allocator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // This would be more efficient with a std::map but it's not expected that
  // allocators will get deregistered with any frequency, if at all.
  std::erase_if(allocators_, [=](const DoubleBufferedRecordAllocator& records) {
    return records.allocator() == memory_allocator;
  });
  if (allocators_.empty()) {
    serialized_gpu_info_.clear();
  }
}

void PersistentSystemProfile::SetSystemProfile(
    const std::string& serialized_profile,
    bool complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (allocators_.empty() || serialized_profile.empty()) {
    return;
  }

  bool all_complete = true;
  for (DoubleBufferedRecordAllocator& allocator : allocators_) {
    // Don't overwrite a complete profile with an incomplete one.
    if (!complete && allocator.has_complete_profile()) {
      continue;
    }
    // System profile always starts fresh using double-buffered segments.
    const bool written = allocator.WriteProfile(
        serialized_profile, (!complete && !serialized_gpu_info_.empty())
                                ? std::string_view(serialized_gpu_info_)
                                : std::string_view());
    if (written && complete) {
      allocator.set_complete_profile();
    }
    if (!allocator.has_complete_profile()) {
      all_complete = false;
    }
  }

  if (complete && all_complete) {
    all_have_complete_profile_ = true;
    serialized_gpu_info_.clear();
  }
}

void PersistentSystemProfile::SetSystemProfile(
    const SystemProfileProto& profile,
    bool complete) {
  // Avoid serialization if passed profile is not complete and all allocators
  // already have complete ones.
  if (!complete && all_have_complete_profile_) {
    return;
  }

  std::string serialized_profile;
  if (!profile.SerializeToString(&serialized_profile)) {
    return;
  }
  SetSystemProfile(serialized_profile, complete);
}

bool HasInitializedGpuInfo(
    const SystemProfileProto::Hardware::Graphics& graphics) {
  return graphics.vendor_id() != 0 || !graphics.gl_vendor().empty();
}

void PersistentSystemProfile::RecordGpuInfo(
    const SystemProfileProto::Hardware::Graphics& gpu_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (allocators_.empty() || !HasInitializedGpuInfo(gpu_info)) {
    return;
  }

  std::string serialized_gpu_info;
  if (gpu_info.SerializeToString(&serialized_gpu_info) &&
      serialized_gpu_info != serialized_gpu_info_) {
    serialized_gpu_info_ = std::move(serialized_gpu_info);
    WriteToAll(kGpuInfo, serialized_gpu_info_);
  }
}

void PersistentSystemProfile::AddFieldTrial(std::string_view trial,
                                            std::string_view group) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!trial.empty());

  base::Pickle pickler;
  pickler.WriteString(trial);
  pickler.WriteString(group);

  WriteToAll(kFieldTrialInfo, base::as_string_view(pickler));
}

void PersistentSystemProfile::RemoveFieldTrial(std::string_view trial) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!trial.empty());

  base::Pickle pickler;
  pickler.WriteString(trial);
  pickler.WriteString(kFieldTrialDeletionSentinel);

  WriteToAll(kFieldTrialInfo, base::as_string_view(pickler));
}

std::vector<base::PersistentMemoryAllocator::Reference>
PersistentSystemProfile::GetFlushRefs(
    const base::PersistentMemoryAllocator* memory_allocator) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (const DoubleBufferedRecordAllocator& allocator : allocators_) {
    if (allocator.allocator() == memory_allocator) {
      return allocator.GetFlushRefs();
    }
  }
  return {};
}

// static
bool PersistentSystemProfile::HasSystemProfile(
    const base::PersistentMemoryAllocator& memory_allocator) {
  const RecordAllocator records(&memory_allocator);
  return records.HasMoreData();
}

// static
bool PersistentSystemProfile::GetSystemProfile(
    const base::PersistentMemoryAllocator& memory_allocator,
    SystemProfileProto* system_profile) {
  const RecordAllocator records(&memory_allocator);

  RecordType type;
  std::string record;
  do {
    if (!records.Read(&type, &record)) {
      return false;
    }
  } while (type != kSystemProfileProto);

  if (!system_profile) {
    return true;
  }

  if (!system_profile->ParseFromString(record)) {
    return false;
  }

  MergeUpdateRecords(memory_allocator, system_profile);

  // For now, prevent independent logs from having a `fg_bg_id` field set,
  // since there are many edge cases that would result in an incorrect value.
  // Otherwise, for example, if the user foregrounds, backgrounds, and closes
  // the application all before the first log can be closed, `fg_bg_id` should
  // be unset, but an independent log generated from that session would have a
  // value set. Or, if the user backgrounds the application, and very shortly
  // after kills the application, an independent log generated from the leftover
  // background metrics from that session would have its `fg_bg_id` set to the
  // value of when the application was still in the foreground (since that's the
  // last complete system profile written to the PMA file).
  // TODO(crbug.com/383881315): Improve this.
  system_profile->clear_fg_bg_id();

  return true;
}

// static
void PersistentSystemProfile::MergeUpdateRecords(
    const base::PersistentMemoryAllocator& memory_allocator,
    SystemProfileProto* system_profile) {
  const RecordAllocator records(&memory_allocator);

  RecordType type;
  std::string record;
  std::map<uint32_t, uint32_t> field_trials;
  bool updated = false;
  const bool needs_gpu_info =
      !HasInitializedGpuInfo(system_profile->hardware().gpu());

  // This is done separate from the code that gets the profile because it
  // compartmentalizes the code and makes it possible to reuse this section
  // should it be needed to merge "update" records into a new "complete"
  // system profile that somehow didn't get all the updates.
  while (records.Read(&type, &record)) {
    switch (type) {
      case kUnusedSpace:
        // These should never be returned.
        NOTREACHED();

      case kSystemProfileProto:
        // Profile was passed in; ignore this one.
        break;

      case kGpuInfo: {
        if (needs_gpu_info) {
          SystemProfileProto::Hardware::Graphics gpu_info;
          if (gpu_info.ParseFromString(record) &&
              HasInitializedGpuInfo(gpu_info)) {
            *system_profile->mutable_hardware()->mutable_gpu() =
                std::move(gpu_info);
          }
        }
        break;
      }

      case kFieldTrialInfo: {
        // Get the set of known trial IDs so duplicates don't get added.
        if (field_trials.empty()) {
          for (int i = 0; i < system_profile->field_trial_size(); ++i) {
            field_trials[system_profile->field_trial(i).name_id()] =
                system_profile->field_trial(i).group_id();
          }
        }

        base::PickleIterator iter =
            base::PickleIterator::WithData(base::as_byte_span(record));
        std::string_view trial;
        std::string_view group;
        if (iter.ReadStringPiece(&trial) && iter.ReadStringPiece(&group)) {
          variations::ActiveGroupId field_ids =
              variations::MakeActiveGroupId(trial, group);
          if (group == kFieldTrialDeletionSentinel) {
            field_trials.erase(field_ids.name);
          } else {
            field_trials[field_ids.name] = field_ids.group;
          }
        }
        updated = true;
      } break;
    }
  }

  // Skip rewriting the field trials if there was no update.
  if (!updated) {
    return;
  }

  // Rewrite the full list of field trials to avoid duplicates.
  system_profile->clear_field_trial();

  for (const auto& trial : field_trials) {
    SystemProfileProto::FieldTrial* field_trial =
        system_profile->add_field_trial();
    field_trial->set_name_id(trial.first);
    field_trial->set_group_id(trial.second);
  }
}

void PersistentSystemProfile::WriteToAll(RecordType type,
                                         std::string_view record) {
  for (auto& allocator : allocators_) {
    allocator.Write(type, record);
  }
}

GlobalPersistentSystemProfile* GlobalPersistentSystemProfile::GetInstance() {
  return base::Singleton<
      GlobalPersistentSystemProfile,
      base::LeakySingletonTraits<GlobalPersistentSystemProfile>>::get();
}

}  // namespace metrics
