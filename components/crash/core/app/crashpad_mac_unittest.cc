// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/crash/core/app/crashpad.h"

#include <mach/mach.h>
#include <stdint.h>

#include <memory>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "components/crash/core/app/crash_reporter_client.h"
#include "components/crash/core/common/shared_memory_user_stream_writer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/crashpad/crashpad/snapshot/minidump/minidump_stream.h"
#include "third_party/crashpad/crashpad/snapshot/minidump/process_snapshot_minidump.h"
#include "third_party/crashpad/crashpad/util/file/file_reader.h"

namespace crash_reporter {
namespace {

using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Property;

constexpr uint32_t kStreamType = 0x12345678;

// A client that owns one shared-memory user stream.
class TestCrashReporterClient : public CrashReporterClient {
 public:
  SharedMemoryUserStreamWriter& writer() { return writer_; }

  std::vector<base::ReadOnlySharedMemoryRegion>
  GetUserStreamSharedMemoryRegions() override {
    std::vector<base::ReadOnlySharedMemoryRegion> regions;
    regions.push_back(writer_.DuplicateRegion());
    return regions;
  }

 private:
  SharedMemoryUserStreamWriter writer_{kStreamType, 1024};
};

class CrashpadMacTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_FALSE(internal::GetCrashReportDatabase());
    ASSERT_TRUE(database_dir_.CreateUniqueTempDir());
    database_path_ = database_dir_.GetPath();
    database_ = crashpad::CrashReportDatabase::Initialize(database_path_);
    ASSERT_TRUE(database_);
    SetCrashReporterClient(&client_);
    internal::SetCrashReportDatabaseForTesting(database_.get(),
                                               &database_path_);
    crashpad_installed_ = true;
  }

  void TearDown() override {
    if (crashpad_installed_) {
      internal::SetCrashReportDatabaseForTesting(nullptr, nullptr);
      SetCrashReporterClient(nullptr);
    }
  }

  void DumpAndReadMinidump(crashpad::ProcessSnapshotMinidump* snapshot) {
    DumpProcessWithoutCrashing(mach_task_self());

    std::vector<crashpad::CrashReportDatabase::Report> reports;
    ASSERT_EQ(database_->GetPendingReports(&reports),
              crashpad::CrashReportDatabase::kNoError);
    ASSERT_EQ(reports.size(), 1u);

    crashpad::FileReader reader;
    ASSERT_TRUE(reader.Open(reports[0].file_path));
    ASSERT_TRUE(snapshot->Initialize(&reader));
  }

  TestCrashReporterClient client_;

 private:
  base::ScopedTempDir database_dir_;
  base::FilePath database_path_;
  std::unique_ptr<crashpad::CrashReportDatabase> database_;
  bool crashpad_installed_ = false;
};

// The dump should carry the data from the client's shared-memory user streams.
TEST_F(CrashpadMacTest, DumpProcessWithoutCrashingAddsUserStreams) {
  constexpr std::string_view kPayload = "test user stream payload";
  ASSERT_TRUE(client_.writer().WriteData([&](base::span<uint8_t> target) {
    target.copy_prefix_from(base::as_byte_span(kPayload));
    return kPayload.size();
  }));

  crashpad::ProcessSnapshotMinidump snapshot;
  ASSERT_NO_FATAL_FAILURE(DumpAndReadMinidump(&snapshot));
  EXPECT_THAT(snapshot.CustomMinidumpStreams(),
              Contains(AllOf(
                  Property(&crashpad::MinidumpStream::stream_type, kStreamType),
                  Property(&crashpad::MinidumpStream::data,
                           ElementsAreArray(base::as_byte_span(kPayload))))));
}

// A stream with no data yet shouldn't add anything to the dump, but the dump
// should still be written.
TEST_F(CrashpadMacTest, DumpProcessWithoutCrashingSkipsEmptyUserStreams) {
  crashpad::ProcessSnapshotMinidump snapshot;
  ASSERT_NO_FATAL_FAILURE(DumpAndReadMinidump(&snapshot));
  EXPECT_THAT(snapshot.CustomMinidumpStreams(), IsEmpty());
}

}  // namespace
}  // namespace crash_reporter
