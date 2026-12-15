// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/persistent_system_profile.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/rand_util.h"
#include "base/system/sys_info.h"
#include "components/metrics/metrics_log.h"
#include "components/metrics/version_utils.h"
#include "components/variations/hashing.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {

class PersistentSystemProfileTest : public testing::Test {
 public:
  const int32_t kAllocatorMemorySize = 1 << 20;  // 1 MiB

  PersistentSystemProfileTest() = default;

  PersistentSystemProfileTest(const PersistentSystemProfileTest&) = delete;
  PersistentSystemProfileTest& operator=(const PersistentSystemProfileTest&) =
      delete;

  ~PersistentSystemProfileTest() override = default;

  void SetUp() override {
    memory_allocator_ = std::make_unique<base::LocalPersistentMemoryAllocator>(
        kAllocatorMemorySize, 0, "");
    records_ = std::make_unique<PersistentSystemProfile::RecordAllocator>(
        memory_allocator_.get());
    persistent_profile_.RegisterPersistentAllocator(memory_allocator_.get());
  }

  void TearDown() override {
    persistent_profile_.DeregisterPersistentAllocator(memory_allocator_.get());
    records_.reset();
    memory_allocator_.reset();
  }

  void WriteRecord(uint8_t type, std::string_view record) {
    persistent_profile_.allocators_[0].Write(
        static_cast<PersistentSystemProfile::RecordType>(type), record);
  }

  bool ReadRecord(uint8_t* type, std::string* record) {
    PersistentSystemProfile::RecordType rec_type;

    bool success = records_->Read(&rec_type, record);
    *type = rec_type;  // Convert to uint8_t for testing.
    return success;
  }

  base::PersistentMemoryAllocator* memory_allocator() {
    return memory_allocator_.get();
  }

  PersistentSystemProfile* persistent_profile() { return &persistent_profile_; }

 private:
  PersistentSystemProfile persistent_profile_;
  std::unique_ptr<base::PersistentMemoryAllocator> memory_allocator_;
  std::unique_ptr<PersistentSystemProfile::RecordAllocator> records_;
};

namespace {

TEST_F(PersistentSystemProfileTest, Create) {
  uint32_t type;
  base::PersistentMemoryAllocator::Iterator iter(memory_allocator());
  base::PersistentMemoryAllocator::Reference ref = iter.GetNext(&type);
  DCHECK(ref);
  DCHECK_NE(0U, type);
}

TEST_F(PersistentSystemProfileTest, RecordSplitting) {
  const size_t kRecordSize = 100 << 10;  // 100 KiB
  std::string buffer(kRecordSize, '\0');
  base::RandBytes(base::as_writable_byte_span(buffer));

  WriteRecord(42, buffer);

  uint8_t type;
  std::string record;
  ASSERT_TRUE(ReadRecord(&type, &record));
  EXPECT_EQ(42U, type);
  EXPECT_EQ(buffer, record);
}

TEST_F(PersistentSystemProfileTest, ProfileStorage) {
  SystemProfileProto proto1;
  SystemProfileProto::FieldTrial* trial = proto1.add_field_trial();
  trial->set_name_id(123);
  trial->set_group_id(456);

  persistent_profile()->SetSystemProfile(proto1, false);

  SystemProfileProto proto2;
  ASSERT_TRUE(PersistentSystemProfile::HasSystemProfile(*memory_allocator()));
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &proto2));
  ASSERT_EQ(1, proto2.field_trial_size());
  EXPECT_EQ(123U, proto2.field_trial(0).name_id());
  EXPECT_EQ(456U, proto2.field_trial(0).group_id());

  // Check that the profile can be overwritten by another incomplete profile.

  trial = proto1.add_field_trial();
  trial->set_name_id(34);
  trial->set_group_id(50);

  persistent_profile()->SetSystemProfile(proto1, false);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &proto2));
  ASSERT_EQ(2, proto2.field_trial_size());
  EXPECT_EQ(123U, proto2.field_trial(0).name_id());
  EXPECT_EQ(456U, proto2.field_trial(0).group_id());
  EXPECT_EQ(34U, proto2.field_trial(1).name_id());
  EXPECT_EQ(50U, proto2.field_trial(1).group_id());

  // Check that the profile can be overwritten by a complete profile.

  trial = proto1.add_field_trial();
  trial->set_name_id(78);
  trial->set_group_id(90);

  persistent_profile()->SetSystemProfile(proto1, true);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &proto2));
  ASSERT_EQ(3, proto2.field_trial_size());
  EXPECT_EQ(123U, proto2.field_trial(0).name_id());
  EXPECT_EQ(456U, proto2.field_trial(0).group_id());
  EXPECT_EQ(34U, proto2.field_trial(1).name_id());
  EXPECT_EQ(50U, proto2.field_trial(1).group_id());
  EXPECT_EQ(78U, proto2.field_trial(2).name_id());
  EXPECT_EQ(90U, proto2.field_trial(2).group_id());

  // Check that the profile won't be overwritten by a new non-complete profile.

  trial = proto1.add_field_trial();
  trial->set_name_id(0xC0DE);
  trial->set_group_id(0xFEED);

  persistent_profile()->SetSystemProfile(proto1, false);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &proto2));
  ASSERT_EQ(3, proto2.field_trial_size());
  EXPECT_EQ(123U, proto2.field_trial(0).name_id());
  EXPECT_EQ(456U, proto2.field_trial(0).group_id());
  EXPECT_EQ(34U, proto2.field_trial(1).name_id());
  EXPECT_EQ(50U, proto2.field_trial(1).group_id());
  EXPECT_EQ(78U, proto2.field_trial(2).name_id());
  EXPECT_EQ(90U, proto2.field_trial(2).group_id());
}

TEST_F(PersistentSystemProfileTest, RecoverProfileBeforeFirstLogCloses) {
  SystemProfileProto startup_profile;
  startup_profile.mutable_hardware()->set_cpu_architecture("x86_64");
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);

  SystemProfileProto recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_FALSE(recovered.hardware().has_gpu());

  SystemProfileProto::Hardware::Graphics discovered_gpu;
  discovered_gpu.set_vendor_id(0x8086);
  discovered_gpu.set_gl_vendor("Google Inc. (Intel)");
  discovered_gpu.set_gl_renderer("ANGLE (Intel)");
  persistent_profile()->RecordGpuInfo(discovered_gpu);

  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_EQ("Google Inc. (Intel)", recovered.hardware().gpu().gl_vendor());
  EXPECT_EQ("ANGLE (Intel)", recovered.hardware().gpu().gl_renderer());
  EXPECT_EQ(0x8086U, recovered.hardware().gpu().vendor_id());
  EXPECT_EQ("x86_64", recovered.hardware().cpu_architecture());
}

TEST_F(PersistentSystemProfileTest, GpuInfoSurvivesIncompleteProfileRewrite) {
  SystemProfileProto startup_profile;
  startup_profile.mutable_hardware()->set_cpu_architecture("x86_64");
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);

  SystemProfileProto::Hardware::Graphics discovered_gpu;
  discovered_gpu.set_gl_vendor("Google Inc. (Intel)");
  persistent_profile()->RecordGpuInfo(discovered_gpu);
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);

  SystemProfileProto recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_EQ("Google Inc. (Intel)", recovered.hardware().gpu().gl_vendor());

  startup_profile.mutable_hardware()->mutable_gpu()->set_gl_vendor(
      "Google Inc. (NVIDIA)");
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/true);
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_EQ("Google Inc. (NVIDIA)", recovered.hardware().gpu().gl_vendor());

  // A complete profile without GPU info also supersedes the cached update and
  // clears it so a subsequently registered allocator does not receive stale GPU
  // info on an incomplete profile write.
  startup_profile.mutable_hardware()->clear_gpu();
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/true);
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_FALSE(recovered.hardware().has_gpu());

  base::LocalPersistentMemoryAllocator second_allocator(64 << 10, 0, "");
  persistent_profile()->RegisterPersistentAllocator(&second_allocator);
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(second_allocator, &recovered));
  EXPECT_FALSE(recovered.hardware().has_gpu());
  persistent_profile()->DeregisterPersistentAllocator(&second_allocator);
}

TEST_F(PersistentSystemProfileTest,
       ClearsGpuInfoWhenLastAllocatorDeregistered) {
  SystemProfileProto startup_profile;
  startup_profile.mutable_hardware()->set_cpu_architecture("x86_64");
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);

  SystemProfileProto::Hardware::Graphics discovered_gpu;
  discovered_gpu.set_gl_vendor("Google Inc. (Intel)");
  persistent_profile()->RecordGpuInfo(discovered_gpu);

  persistent_profile()->DeregisterPersistentAllocator(memory_allocator());
  // Calling RecordGpuInfo() while no allocator is registered should not cache
  // GPU info for future registrations.
  persistent_profile()->RecordGpuInfo(discovered_gpu);
  persistent_profile()->RegisterPersistentAllocator(memory_allocator());
  persistent_profile()->SetSystemProfile(startup_profile, /*complete=*/false);

  SystemProfileProto recovered;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_FALSE(recovered.hardware().has_gpu());

  // The same GPU info should be accepted again for the new registration.
  persistent_profile()->RecordGpuInfo(discovered_gpu);
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &recovered));
  EXPECT_EQ(discovered_gpu.gl_vendor(), recovered.hardware().gpu().gl_vendor());
}

TEST_F(PersistentSystemProfileTest, ProfileExtensions) {
  persistent_profile()->AddFieldTrial("sna", "foo");

  SystemProfileProto fetched;
  ASSERT_FALSE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));

  SystemProfileProto proto;
  SystemProfileProto::FieldTrial* trial = proto.add_field_trial();
  trial->set_name_id(123);
  trial->set_group_id(456);

  // The system profile should now start fresh. In practice, field trials should
  // already be properly updated in subsequent system profiles.
  persistent_profile()->SetSystemProfile(proto, false);
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(1, fetched.field_trial_size());
  EXPECT_EQ(123U, fetched.field_trial(0).name_id());
  EXPECT_EQ(456U, fetched.field_trial(0).group_id());

  persistent_profile()->AddFieldTrial("foo", "bar");
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(2, fetched.field_trial_size());
  EXPECT_EQ(123U, fetched.field_trial(0).name_id());
  EXPECT_EQ(456U, fetched.field_trial(0).group_id());
  EXPECT_EQ(variations::HashName("foo"), fetched.field_trial(1).name_id());
  EXPECT_EQ(variations::HashName("bar"), fetched.field_trial(1).group_id());
}

TEST_F(PersistentSystemProfileTest, OverwriteFieldTrialsInProfile) {
  // Set system profile with the field trial.
  SystemProfileProto proto;
  SystemProfileProto::FieldTrial* trial = proto.add_field_trial();
  trial->set_name_id(variations::HashName("foo"));
  trial->set_group_id(456);
  persistent_profile()->SetSystemProfile(proto, false);

  // Overwrite the same trial with different group.
  persistent_profile()->AddFieldTrial("foo", "bar");

  // The fetched profile should have the latest group name,
  SystemProfileProto fetched;
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(1, fetched.field_trial_size());
  EXPECT_EQ(variations::HashName("foo"), fetched.field_trial(0).name_id());
  EXPECT_EQ(variations::HashName("bar"), fetched.field_trial(0).group_id());
}

TEST_F(PersistentSystemProfileTest, OverwriteFieldTrials) {
  // Set up a non-empty system profile.
  SystemProfileProto proto;
  proto.set_client_uuid("id");
  persistent_profile()->SetSystemProfile(proto, false);

  // Set and overwrite the same trial with different group.
  persistent_profile()->AddFieldTrial("foo", "bar");
  persistent_profile()->AddFieldTrial("foo", "bar2");

  // The fetched profile should have the latest group name,
  SystemProfileProto fetched;
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(1, fetched.field_trial_size());
  EXPECT_EQ(variations::HashName("foo"), fetched.field_trial(0).name_id());
  EXPECT_EQ(variations::HashName("bar2"), fetched.field_trial(0).group_id());
}

TEST_F(PersistentSystemProfileTest, DeleteFieldTrials) {
  // Set up a non-empty system profile.
  SystemProfileProto proto;
  proto.set_client_uuid("id");
  persistent_profile()->SetSystemProfile(proto, false);

  // Set and delete the trial.
  persistent_profile()->AddFieldTrial("foo", "bar");
  persistent_profile()->RemoveFieldTrial("foo");

  // The fetched profile should not have the deleted trial.
  SystemProfileProto fetched;
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(0, fetched.field_trial_size());

  // Reset the trial and the fetched profile should have the latest group name.
  persistent_profile()->AddFieldTrial("foo", "bar2");
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  ASSERT_EQ(1, fetched.field_trial_size());
  EXPECT_EQ(variations::HashName("foo"), fetched.field_trial(0).name_id());
  EXPECT_EQ(variations::HashName("bar2"), fetched.field_trial(0).group_id());
}

TEST_F(PersistentSystemProfileTest, RecordCoreSystemProfile) {
  // 1. Populate the profile directly using RecordCoreSystemProfile
  SystemProfileProto system_profile;
  MetricsLog::RecordCoreSystemProfile("version",
                                      SystemProfileProto::CHANNEL_STABLE, false,
                                      "en-US", "package", &system_profile);
  system_profile.set_install_date(12345678);  // Simulate mock install date

  persistent_profile()->SetSystemProfile(system_profile, /*complete=*/false);

  // 2. Read it back from the allocator and verify
  SystemProfileProto decoded_profile;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(*memory_allocator(),
                                                        &decoded_profile));

  // 3. Assert all safe fields are populated and match expected values
  ASSERT_TRUE(decoded_profile.has_hardware());
  EXPECT_FALSE(decoded_profile.hardware().cpu_architecture().empty());
  EXPECT_EQ(static_cast<int64_t>(decoded_profile.hardware().system_ram_mb()),
            static_cast<int64_t>(
                base::SysInfo::AmountOfTotalPhysicalMemory().InMiB()));
  EXPECT_EQ(decoded_profile.hardware().hardware_class(),
            base::SysInfo::HardwareModelName());

  ASSERT_TRUE(decoded_profile.has_os());
  EXPECT_EQ(decoded_profile.os().name(), GetOperatingSystemName());
  EXPECT_EQ(decoded_profile.os().version(),
            base::SysInfo::OperatingSystemVersion());

  EXPECT_EQ(decoded_profile.install_date(), 12345678U);
}

TEST_F(PersistentSystemProfileTest, CorruptUnalignedSegmentSize) {
  constexpr uint32_t kTypeIdSystemProfile = 0x330A7150;
  base::LocalPersistentMemoryAllocator allocator(64 << 10, 0, "");
  base::PersistentMemoryAllocator::Reference ref =
      allocator.Allocate(32, kTypeIdSystemProfile);
  ASSERT_NE(0U, ref);
  allocator.MakeIterable(ref);

  // Corrupt the block header's size to 21 bytes (16-byte BlockHeader + 5 bytes
  // of data), which is not a multiple of kAllocAlignment.
  auto* block_header = reinterpret_cast<uint32_t*>(UNSAFE_TODO(
      const_cast<char*>(static_cast<const char*>(allocator.data())) + ref));
  *block_header = 21;

  PersistentSystemProfile profile;
  profile.RegisterPersistentAllocator(&allocator);

  SystemProfileProto proto;
  proto.set_client_uuid(std::string(256, 'x'));
  profile.SetSystemProfile(proto, /*complete=*/true);
  profile.AddFieldTrial("trial", "group");

  SystemProfileProto fetched;
  EXPECT_FALSE(PersistentSystemProfile::HasSystemProfile(allocator));
  EXPECT_FALSE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
}

TEST_F(PersistentSystemProfileTest, FullAllocatorDoesNotWrapAround) {
  // Create a small allocator with only enough room for a single 4 KiB segment.
  base::LocalPersistentMemoryAllocator allocator(8 << 10, 0, "");
  PersistentSystemProfile profile;
  profile.RegisterPersistentAllocator(&allocator);

  // Exhaust the rest of the allocator so no additional segments can be
  // allocated when the first segment fills up.
  while (allocator.Allocate(64, 12345) != 0) {
  }

  SystemProfileProto proto;
  proto.set_client_uuid("test-client-uuid");
  profile.SetSystemProfile(proto, /*complete=*/true);

  // Repeatedly add field trials until the single 4 KiB segment is full and
  // subsequent writes fail. Ensure this does not wrap around to overwrite the
  // start of the first segment or trigger a DCHECK.
  for (int i = 0; i < 300; ++i) {
    profile.AddFieldTrial("TrialNameThatTakesUpSpace", "GroupName");
  }

  SystemProfileProto fetched;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ("test-client-uuid", fetched.client_uuid());
}

TEST_F(PersistentSystemProfileTest, PreExistingNonZeroSegmentIsReset) {
  constexpr uint32_t kTypeIdSystemProfile = 0x330A7150;
  base::LocalPersistentMemoryAllocator allocator(64 << 10, 0, "");
  base::PersistentMemoryAllocator::Reference ref =
      allocator.Allocate(4 << 10, kTypeIdSystemProfile);
  ASSERT_NE(0U, ref);
  uint32_t* data = allocator.GetAsArray<uint32_t>(ref, kTypeIdSystemProfile, 1);
  ASSERT_NE(nullptr, data);
  *data = 0xDEADBEEF;
  allocator.MakeIterable(ref);

  PersistentSystemProfile profile;
  profile.RegisterPersistentAllocator(&allocator);
  EXPECT_FALSE(PersistentSystemProfile::HasSystemProfile(allocator));

  SystemProfileProto proto;
  proto.set_client_uuid("clean-uuid");
  profile.SetSystemProfile(proto, /*complete=*/true);

  SystemProfileProto fetched;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ("clean-uuid", fetched.client_uuid());
}

TEST_F(PersistentSystemProfileTest, MultiSegmentReuseAcrossResets) {
  base::LocalPersistentMemoryAllocator allocator(256 << 10, 0, "");
  PersistentSystemProfile profile;
  profile.RegisterPersistentAllocator(&allocator);

  // Interleave many unrelated allocations throughout the allocator.
  for (int i = 0; i < 50; ++i) {
    base::PersistentMemoryAllocator::Reference ref =
        allocator.Allocate(64, 12345);
    ASSERT_NE(0U, ref);
    allocator.MakeIterable(ref);
  }

  // Write a profile large enough to span multiple 4 KiB segments.
  SystemProfileProto large_proto;
  large_proto.set_client_uuid(std::string(20 << 10, 'a'));
  profile.SetSystemProfile(large_proto, /*complete=*/false);

  SystemProfileProto fetched;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ(large_proto.client_uuid(), fetched.client_uuid());

  // Overwrite with a small profile that fits in a single segment and verify
  // subsequent cached segments were properly reset and contain no stale data.
  SystemProfileProto small_proto;
  small_proto.set_client_uuid("short-uuid");
  profile.SetSystemProfile(small_proto, /*complete=*/false);

  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ("short-uuid", fetched.client_uuid());

  // Expand past the previously cached segment count to verify cached segments
  // are reused in order and new segments append cleanly.
  SystemProfileProto larger_proto;
  larger_proto.set_client_uuid(std::string(30 << 10, 'b'));
  profile.SetSystemProfile(larger_proto, /*complete=*/true);

  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ(larger_proto.client_uuid(), fetched.client_uuid());
}

TEST_F(PersistentSystemProfileTest,
       DoubleBufferedWritesPreservePreviousSlotAndReuse) {
  SystemProfileProto proto1;
  proto1.set_client_uuid("uuid-generation-1");
  persistent_profile()->SetSystemProfile(proto1, /*complete=*/false);

  const std::vector<base::PersistentMemoryAllocator::Reference> refs1 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs1.size());
  EXPECT_NE(0U, refs1[0]);

  // Snapshot the payload bytes of slot 0.
  size_t slot0_alloc_size = 0;
  const uint8_t* slot0_data = memory_allocator()->GetAsArray<uint8_t>(
      refs1[0], base::PersistentMemoryAllocator::kTypeIdAny,
      base::PersistentMemoryAllocator::kSizeAny, &slot0_alloc_size);
  ASSERT_NE(nullptr, slot0_data);
  const size_t slot0_data_offset =
      static_cast<size_t>(slot0_data - memory_allocator()->bytes().data());
  const base::span<const uint8_t> slot0_payload =
      memory_allocator()->bytes().subspan(slot0_data_offset, slot0_alloc_size);
  const std::vector<uint8_t> slot0_payload_before(slot0_payload.begin(),
                                                  slot0_payload.end());

  // Second write should stage into a separate standby slot without modifying
  // slot 0's payload bytes. GetFlushRefs() should return only slot 1's active
  // segment reference.
  SystemProfileProto proto2;
  proto2.set_client_uuid("uuid-generation-2");
  persistent_profile()->SetSystemProfile(proto2, /*complete=*/false);

  const std::vector<base::PersistentMemoryAllocator::Reference> refs2 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs2.size());
  EXPECT_NE(refs1[0], refs2[0]);

  SystemProfileProto fetched;
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  EXPECT_EQ("uuid-generation-2", fetched.client_uuid());

  // Slot 0's payload bytes must remain untouched during the switch to slot 1.
  EXPECT_EQ(slot0_payload_before,
            std::vector<uint8_t>(slot0_payload.begin(), slot0_payload.end()));

  // Third write should ping-pong back to slot 0 rather than allocating a third
  // segment, and GetFlushRefs() should return only slot 0's active reference.
  SystemProfileProto proto3;
  proto3.set_client_uuid("uuid-generation-3");
  persistent_profile()->SetSystemProfile(proto3, /*complete=*/true);

  const std::vector<base::PersistentMemoryAllocator::Reference> refs3 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs3.size());
  EXPECT_EQ(refs1[0], refs3[0]);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  EXPECT_EQ("uuid-generation-3", fetched.client_uuid());
}

TEST_F(PersistentSystemProfileTest, MultiSegmentInterleavedSlotsAndFlushRefs) {
  base::LocalPersistentMemoryAllocator unregistered(64 << 10, 0, "");
  EXPECT_TRUE(persistent_profile()->GetFlushRefs(&unregistered).empty());

  // Step 1: Write a small profile to slot 0 (ref A).
  SystemProfileProto small1;
  small1.set_client_uuid("slot0-small");
  persistent_profile()->SetSystemProfile(small1, /*complete=*/false);
  const std::vector<base::PersistentMemoryAllocator::Reference> refs1 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs1.size());
  const base::PersistentMemoryAllocator::Reference ref_a = refs1[0];

  // Step 2: Write a small profile to slot 1 (ref B > A).
  SystemProfileProto small2;
  small2.set_client_uuid("slot1-small");
  persistent_profile()->SetSystemProfile(small2, /*complete=*/false);
  const std::vector<base::PersistentMemoryAllocator::Reference> refs2 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs2.size());
  const base::PersistentMemoryAllocator::Reference ref_b = refs2[0];
  EXPECT_GT(ref_b, ref_a);

  // Step 3: Write a large 20 KiB profile back to slot 0, forcing slot 0 to
  // allocate continuation segment(s) at ref C > B (interleaved around ref B).
  SystemProfileProto large_proto;
  large_proto.set_client_uuid(std::string(20 << 10, 'm'));
  persistent_profile()->SetSystemProfile(large_proto, /*complete=*/false);

  SystemProfileProto fetched;
  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  EXPECT_EQ(large_proto.client_uuid(), fetched.client_uuid());

  // Verify GetFlushRefs() lists only active slot-0 segments (spanning ref A and
  // ref C > B) and excludes retired slot-1's ref B.
  const std::vector<base::PersistentMemoryAllocator::Reference> refs3 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_GE(refs3.size(), 2U);
  EXPECT_EQ(ref_a, refs3.front());
  bool found_segment_after_b = false;
  for (base::PersistentMemoryAllocator::Reference ref : refs3) {
    EXPECT_NE(ref_b, ref);
    if (ref > ref_b) {
      found_segment_after_b = true;
    }
  }
  EXPECT_TRUE(found_segment_after_b);

  // Step 4: Overwrite with a small profile into slot 1; GetFlushRefs() should
  // return only slot 1's single active segment.
  SystemProfileProto small3;
  small3.set_client_uuid("small");
  persistent_profile()->SetSystemProfile(small3, /*complete=*/true);

  const std::vector<base::PersistentMemoryAllocator::Reference> refs4 =
      persistent_profile()->GetFlushRefs(memory_allocator());
  ASSERT_EQ(1U, refs4.size());
  EXPECT_EQ(ref_b, refs4[0]);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(*memory_allocator(), &fetched));
  EXPECT_EQ("small", fetched.client_uuid());

  persistent_profile()->DeregisterPersistentAllocator(memory_allocator());
  EXPECT_TRUE(persistent_profile()->GetFlushRefs(memory_allocator()).empty());
}

TEST_F(PersistentSystemProfileTest,
       StagingFailurePreservesPriorProfileAndIncompleteState) {
  // Small allocator with only enough room for a single 4 KiB segment.
  base::LocalPersistentMemoryAllocator allocator(8 << 10, 0, "");
  PersistentSystemProfile profile;
  profile.RegisterPersistentAllocator(&allocator);

  // Exhaust remaining memory so no standby slot can be allocated.
  while (allocator.Allocate(64, 12345) != 0) {
  }

  SystemProfileProto proto1;
  proto1.set_client_uuid("first-incomplete");
  profile.SetSystemProfile(proto1, /*complete=*/false);

  SystemProfileProto::Hardware::Graphics discovered_gpu;
  discovered_gpu.set_gl_vendor("Google Inc. (Intel)");
  profile.RecordGpuInfo(discovered_gpu);

  SystemProfileProto fetched;
  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ("first-incomplete", fetched.client_uuid());
  EXPECT_EQ("Google Inc. (Intel)", fetched.hardware().gpu().gl_vendor());

  // Second write cannot allocate a standby slot; it must leave the prior valid
  // profile intact rather than overwriting in place, and must not falsely mark
  // all allocators complete or discard cached GPU info.
  SystemProfileProto proto2;
  proto2.set_client_uuid("second-complete");
  profile.SetSystemProfile(proto2, /*complete=*/true);

  ASSERT_TRUE(PersistentSystemProfile::GetSystemProfile(allocator, &fetched));
  EXPECT_EQ("first-incomplete", fetched.client_uuid());
  EXPECT_EQ("Google Inc. (Intel)", fetched.hardware().gpu().gl_vendor());

  // Registering a second allocator and writing an incomplete profile still
  // succeeds and replays the cached GPU info, confirming `complete` was not
  // falsely recorded when the full allocator failed to stage.
  base::LocalPersistentMemoryAllocator second_allocator(64 << 10, 0, "");
  profile.RegisterPersistentAllocator(&second_allocator);
  SystemProfileProto proto3;
  proto3.set_client_uuid("third-incomplete");
  profile.SetSystemProfile(proto3, /*complete=*/false);

  ASSERT_TRUE(
      PersistentSystemProfile::GetSystemProfile(second_allocator, &fetched));
  EXPECT_EQ("third-incomplete", fetched.client_uuid());
  EXPECT_EQ("Google Inc. (Intel)", fetched.hardware().gpu().gl_vendor());
  profile.DeregisterPersistentAllocator(&second_allocator);
}

}  // namespace
}  // namespace metrics
