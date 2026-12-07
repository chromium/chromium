// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/system/sys_info.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process_metrics.h"
#include "base/run_loop.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "base/test/scoped_chromeos_version_info.h"
#include "base/test/scoped_running_on_chromeos.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest-death-test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/com_init_util.h"
#include "base/win/scoped_bstr.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/scoped_variant.h"
#include "base/win/wmi.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "base/system/sys_info_internal.h"
#include "base/test/scoped_feature_list.h"
#endif  // BUILDFLAG(IS_MAC)

namespace base {

#if BUILDFLAG(IS_ANDROID)
// Some Android (Cast) test devices have a large portion of physical memory
// reserved. During investigation, around 115-150 MB were seen reserved, so we
// track this here with a factory of safety of 2.
static constexpr ByteSize kReservedPhysicalMemory = MiB(300);
#endif  // BUILDFLAG(IS_ANDROID)

using SysInfoTest = PlatformTest;

TEST_F(SysInfoTest, NumProcs) {
  // We aren't actually testing that it's correct, just that it's sane.
  EXPECT_GE(SysInfo::NumberOfProcessors(), 1);

  EXPECT_GE(SysInfo::NumberOfEfficientProcessors(), 0);
  EXPECT_LT(SysInfo::NumberOfEfficientProcessors(),
            SysInfo::NumberOfProcessors());
}

#if BUILDFLAG(IS_MAC)
TEST_F(SysInfoTest, NumProcsWithSecurityMitigationEnabled) {
  // Reset state so that the call to SetCpuSecurityMitigationsEnabled() below
  // succeeds even if SysInfo::NumberOfProcessors() was previously called.
  SysInfo::ResetCpuSecurityMitigationsEnabledForTesting();

  // Verify that the number of number of available processors available when CPU
  // security mitigation is enabled is the number of available "physical"
  // processors.
  test::ScopedFeatureList feature_list_;
  feature_list_.InitAndEnableFeature(kNumberOfCoresWithCpuSecurityMitigation);
  SysInfo::SetCpuSecurityMitigationsEnabled();
  EXPECT_EQ(SysInfo::NumberOfProcessors(),
            internal::NumberOfPhysicalProcessors());

  // Reset state set by this test.
  SysInfo::ResetCpuSecurityMitigationsEnabledForTesting();
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(SysInfoTest, AmountOfMem) {
  // We aren't actually testing that it's correct, just that it's sane.
  EXPECT_GT(SysInfo::AmountOfTotalPhysicalMemory(), ByteSize(0));
  // The maxmimal amount of virtual memory can be zero which means unlimited.
  EXPECT_GE(SysInfo::AmountOfVirtualMemory(), ByteSize(0));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_AmountOfAvailablePhysicalMemory \
  DISABLED_AmountOfAvailablePhysicalMemory
#else
#define MAYBE_AmountOfAvailablePhysicalMemory AmountOfAvailablePhysicalMemory
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
TEST_F(SysInfoTest, MAYBE_AmountOfAvailablePhysicalMemory) {
  SystemMemoryInfo info;
  ASSERT_TRUE(GetSystemMemoryInfo(&info));
  EXPECT_GT(info.free, ByteSize(0));
  if (!info.available.is_zero()) {
    // If there is MemAvailable from kernel.
    EXPECT_LT(info.available, info.total);
    const ByteSize amount = SysInfo::AmountOfAvailablePhysicalMemory(info);
    // We aren't actually testing that it's correct, just that it's sane.
    // Available memory is |free - reserved + reclaimable (inactive, non-free)|.
    // On some android platforms, reserved is a substantial portion.
    const ByteSize available =
#if BUILDFLAG(IS_ANDROID)
        std::max(info.free - kReservedPhysicalMemory, ByteSizeDelta(0))
            .AsByteSize();
#else
        info.free;
#endif  // BUILDFLAG(IS_ANDROID)
    EXPECT_GT(amount, available);
    EXPECT_LT(amount, info.available);
    // Simulate as if there is no MemAvailable.
    info.available = ByteSize(0);
  }

  // There is no MemAvailable. Check the fallback logic.
  const ByteSize amount = SysInfo::AmountOfAvailablePhysicalMemory(info);
  // We aren't actually testing that it's correct, just that it's sane.
  EXPECT_GT(amount, info.free);
  EXPECT_LT(amount, info.total);
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)

TEST_F(SysInfoTest, AmountOfFreeDiskSpace) {
  // We aren't actually testing that it's correct, just that it's sane.
  FilePath tmp_path;
  ASSERT_TRUE(GetTempDir(&tmp_path));
  EXPECT_GE(SysInfo::AmountOfFreeDiskSpace(tmp_path), 0) << tmp_path;
}

TEST_F(SysInfoTest, AmountOfTotalDiskSpace) {
  // We aren't actually testing that it's correct, just that it's sane.
  FilePath tmp_path;
  ASSERT_TRUE(GetTempDir(&tmp_path));
  EXPECT_GT(SysInfo::AmountOfTotalDiskSpace(tmp_path), 0) << tmp_path;
}

TEST_F(SysInfoTest, AmountOfDiskSpace) {
  // We aren't actually testing that it's correct, just that it's sane.
  FilePath tmp_path;
  ASSERT_TRUE(GetTempDir(&tmp_path));
  ASSERT_OK_AND_ASSIGN(SysInfo::DiskSpaceInfo disk_space,
                       SysInfo::AmountOfDiskSpace(tmp_path));
  EXPECT_TRUE(disk_space.total.is_positive()) << tmp_path;
  EXPECT_GE(disk_space.available, ByteSize()) << tmp_path;
  EXPECT_GE(disk_space.total, disk_space.available) << tmp_path;
}

#if BUILDFLAG(IS_FUCHSIA)
// Verify that specifying total disk space for nested directories matches
// the deepest-nested.
TEST_F(SysInfoTest, NestedVolumesAmountOfTotalDiskSpace) {
  constexpr int64_t kOuterVolumeQuota = 1024;
  constexpr int64_t kInnerVolumeQuota = kOuterVolumeQuota / 2;

  FilePath tmp_path;
  ASSERT_TRUE(GetTempDir(&tmp_path));
  SysInfo::SetAmountOfTotalDiskSpace(tmp_path, kOuterVolumeQuota);
  const FilePath subdirectory_path = tmp_path.Append("subdirectory");
  SysInfo::SetAmountOfTotalDiskSpace(subdirectory_path, kInnerVolumeQuota);

  EXPECT_EQ(SysInfo::AmountOfTotalDiskSpace(tmp_path), kOuterVolumeQuota);
  EXPECT_EQ(SysInfo::AmountOfTotalDiskSpace(subdirectory_path),
            kInnerVolumeQuota);

  // Remove the inner directory quota setting and check again.
  SysInfo::SetAmountOfTotalDiskSpace(subdirectory_path, -1);
  EXPECT_EQ(SysInfo::AmountOfTotalDiskSpace(subdirectory_path),
            kOuterVolumeQuota);
}

// Verify that AmountOfDiskSpace returns the correct total for nested
// directories, matching the deepest-nested quota.
TEST_F(SysInfoTest, NestedVolumesAmountOfDiskSpace) {
  constexpr int64_t kOuterVolumeQuota = 1024;
  constexpr int64_t kInnerVolumeQuota = kOuterVolumeQuota / 2;

  FilePath tmp_path;
  ASSERT_TRUE(GetTempDir(&tmp_path));
  SysInfo::SetAmountOfTotalDiskSpace(tmp_path, kOuterVolumeQuota);
  const FilePath subdirectory_path = tmp_path.Append("subdirectory");
  SysInfo::SetAmountOfTotalDiskSpace(subdirectory_path, kInnerVolumeQuota);

  ASSERT_OK_AND_ASSIGN(SysInfo::DiskSpaceInfo outer_disk_space,
                       SysInfo::AmountOfDiskSpace(tmp_path));
  EXPECT_EQ(outer_disk_space.total, ByteSize(uint64_t{kOuterVolumeQuota}));

  ASSERT_OK_AND_ASSIGN(SysInfo::DiskSpaceInfo inner_disk_space,
                       SysInfo::AmountOfDiskSpace(subdirectory_path));
  EXPECT_EQ(inner_disk_space.total, ByteSize(uint64_t{kInnerVolumeQuota}));

  // Remove the inner directory quota setting and check again.
  SysInfo::SetAmountOfTotalDiskSpace(subdirectory_path, -1);
  ASSERT_OK_AND_ASSIGN(SysInfo::DiskSpaceInfo fallback_disk_space,
                       SysInfo::AmountOfDiskSpace(subdirectory_path));
  EXPECT_EQ(fallback_disk_space.total, ByteSize(uint64_t{kOuterVolumeQuota}));
}
#endif  // BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)

TEST_F(SysInfoTest, OperatingSystemVersion) {
  std::string version = SysInfo::OperatingSystemVersion();
  EXPECT_FALSE(version.empty());
}

TEST_F(SysInfoTest, OperatingSystemVersionNumbers) {
  int32_t os_major_version = -1;
  int32_t os_minor_version = -1;
  int32_t os_bugfix_version = -1;
  SysInfo::OperatingSystemVersionNumbers(&os_major_version, &os_minor_version,
                                         &os_bugfix_version);
  EXPECT_GT(os_major_version, -1);
  EXPECT_GT(os_minor_version, -1);
  EXPECT_GT(os_bugfix_version, -1);
}
#endif

#if BUILDFLAG(IS_APPLE)
TEST_F(SysInfoTest, OperatingSystemBuildVersion) {
  std::string build_number(SysInfo::OperatingSystemBuildVersion());
  EXPECT_GT(build_number.length(), 0U);
}
#endif  // BUILDFLAG(IS_APPLE)

TEST_F(SysInfoTest, Uptime) {
  TimeDelta up_time_1 = SysInfo::Uptime();
  // UpTime() is implemented internally using TimeTicks::Now(), which documents
  // system resolution as being 1-15ms. Sleep a little longer than that.
  PlatformThread::Sleep(Milliseconds(20));
  TimeDelta up_time_2 = SysInfo::Uptime();
  EXPECT_GT(up_time_1.InMicroseconds(), 0);
  EXPECT_GT(up_time_2.InMicroseconds(), up_time_1.InMicroseconds());
}

#if BUILDFLAG(IS_APPLE)
TEST_F(SysInfoTest, HardwareModelNameFormatMacAndiOS) {
  std::string hardware_model = SysInfo::HardwareModelName();
  ASSERT_FALSE(hardware_model.empty());

  // Check that the model is of the expected format, which is different on iOS
  // simulators and real iOS / MacOS devices.
#if BUILDFLAG(IS_IOS) && TARGET_OS_SIMULATOR
  // On iOS simulators, the device model looks like "iOS Simulator (Foo[,Bar])"
  // where Foo is either "Unknown", "iPhone" or "iPad", and Bar, if present, is
  // a number.
  EXPECT_TRUE(base::MatchPattern(hardware_model, "iOS Simulator (*)"))
      << hardware_model;
  std::vector<std::string_view> mainPieces =
      SplitStringPiece(hardware_model, "()", KEEP_WHITESPACE, SPLIT_WANT_ALL);
  ASSERT_EQ(3u, mainPieces.size()) << hardware_model;
  std::vector<std::string_view> modelPieces =
      SplitStringPiece(mainPieces[1], ",", KEEP_WHITESPACE, SPLIT_WANT_ALL);
  ASSERT_GE(modelPieces.size(), 1u) << hardware_model;
  if (modelPieces.size() == 1u) {
    EXPECT_TRUE(modelPieces[0] == "Unknown" || modelPieces[0] == "iPhone" ||
                modelPieces[0] == "iPad")
        << hardware_model;
  } else {
    int value;
    EXPECT_TRUE(StringToInt(modelPieces[1], &value)) << hardware_model;
  }
#else
  // The expected format is "Foo,Bar" where Foo is "iPhone" or "iPad" and Bar is
  // a number.
  std::vector<std::string_view> pieces =
      SplitStringPiece(hardware_model, ",", KEEP_WHITESPACE, SPLIT_WANT_ALL);
  ASSERT_EQ(2u, pieces.size()) << hardware_model;
  int value;
  EXPECT_TRUE(StringToInt(pieces[1], &value)) << hardware_model;
#endif  // BUILDFLAG(IS_IOS) && TARGET_OS_SIMULATOR
}
#endif  // BUILDFLAG(IS_APPLE)

TEST_F(SysInfoTest, GetHardwareInfo) {
  test::TaskEnvironment task_environment;
  std::optional<SysInfo::HardwareInfo> hardware_info;

  auto callback = base::BindOnce(
      [](std::optional<SysInfo::HardwareInfo>* target_info,
         SysInfo::HardwareInfo info) { *target_info = std::move(info); },
      &hardware_info);
  SysInfo::GetHardwareInfo(std::move(callback));
  task_environment.RunUntilIdle();

  ASSERT_TRUE(hardware_info.has_value());
  EXPECT_TRUE(IsStringUTF8(hardware_info->manufacturer));
  EXPECT_TRUE(IsStringUTF8(hardware_info->model));
  bool empty_result_expected =
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
      false;
#else
      true;
#endif
  EXPECT_EQ(hardware_info->manufacturer.empty(), empty_result_expected);
  EXPECT_EQ(hardware_info->model.empty(), empty_result_expected);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(SysInfoTest, HardwareManufacturer) {
  std::string manufacturer = SysInfo::HardwareManufacturer();
  EXPECT_TRUE(IsStringUTF8(manufacturer));
  EXPECT_FALSE(manufacturer.empty());
}

TEST_F(SysInfoTest, GetAndroidBuildFingerprint) {
  std::string fingerprint = SysInfo::GetAndroidBuildFingerprint();
  EXPECT_TRUE(IsStringUTF8(fingerprint));
  EXPECT_FALSE(fingerprint.empty());
  // Speculative regression test for https://crbug.com/532132431.
  EXPECT_EQ(fingerprint.find("Must use"), std::string::npos);
}
#endif

#if BUILDFLAG(IS_WIN)
TEST_F(SysInfoTest, GetHardwareInfoWMIMatchRegistry) {
  base::win::ScopedCOMInitializer com_initializer;
  test::TaskEnvironment task_environment;
  std::optional<SysInfo::HardwareInfo> hardware_info;

  auto callback = base::BindOnce(
      [](std::optional<SysInfo::HardwareInfo>* target_info,
         SysInfo::HardwareInfo info) { *target_info = std::move(info); },
      &hardware_info);
  SysInfo::GetHardwareInfo(std::move(callback));
  task_environment.RunUntilIdle();

  ASSERT_TRUE(hardware_info.has_value());

  Microsoft::WRL::ComPtr<IWbemServices> wmi_services;
  EXPECT_TRUE(base::win::CreateLocalWmiConnection(true, &wmi_services));

  static constexpr wchar_t query_computer_system[] =
      L"SELECT Manufacturer,Model FROM Win32_ComputerSystem";

  Microsoft::WRL::ComPtr<IEnumWbemClassObject> enumerator_computer_system;
  HRESULT hr = wmi_services->ExecQuery(
      base::win::ScopedBstr(L"WQL").Get(),
      base::win::ScopedBstr(query_computer_system).Get(),
      WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr,
      &enumerator_computer_system);
  EXPECT_FALSE(FAILED(hr) || !enumerator_computer_system.Get());

  Microsoft::WRL::ComPtr<IWbemClassObject> class_object;
  ULONG items_returned = 0;
  hr = enumerator_computer_system->Next(WBEM_INFINITE, 1, &class_object,
                                        &items_returned);
  EXPECT_FALSE(FAILED(hr) || !items_returned);

  base::win::ScopedVariant manufacturerVar;
  std::wstring manufacturer;
  hr = class_object->Get(L"Manufacturer", 0, manufacturerVar.Receive(), nullptr,
                         nullptr);
  if (SUCCEEDED(hr) && manufacturerVar.type() == VT_BSTR) {
    manufacturer.assign(V_BSTR(manufacturerVar.ptr()),
                        ::SysStringLen(V_BSTR(manufacturerVar.ptr())));
  }
  base::win::ScopedVariant modelVar;
  std::wstring model;
  hr = class_object->Get(L"Model", 0, modelVar.Receive(), nullptr, nullptr);
  if (SUCCEEDED(hr) && modelVar.type() == VT_BSTR) {
    model.assign(V_BSTR(modelVar.ptr()),
                 ::SysStringLen(V_BSTR(modelVar.ptr())));
  }

  EXPECT_TRUE(hardware_info->manufacturer == base::SysWideToUTF8(manufacturer));
  EXPECT_TRUE(hardware_info->model == base::SysWideToUTF8(model));
}
#endif

#if BUILDFLAG(IS_CHROMEOS)

TEST_F(SysInfoTest, GoogleChromeOSVersionNumbers) {
  int32_t os_major_version = -1;
  int32_t os_minor_version = -1;
  int32_t os_bugfix_version = -1;
  const char kLsbRelease[] =
      "FOO=1234123.34.5\n"
      "CHROMEOS_RELEASE_VERSION=1.2.3.4\n";
  test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  SysInfo::OperatingSystemVersionNumbers(&os_major_version, &os_minor_version,
                                         &os_bugfix_version);
  EXPECT_EQ(1, os_major_version);
  EXPECT_EQ(2, os_minor_version);
  EXPECT_EQ(3, os_bugfix_version);
}

TEST_F(SysInfoTest, GoogleChromeOSVersionNumbersFirst) {
  int32_t os_major_version = -1;
  int32_t os_minor_version = -1;
  int32_t os_bugfix_version = -1;
  const char kLsbRelease[] =
      "CHROMEOS_RELEASE_VERSION=1.2.3.4\n"
      "FOO=1234123.34.5\n";
  test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  SysInfo::OperatingSystemVersionNumbers(&os_major_version, &os_minor_version,
                                         &os_bugfix_version);
  EXPECT_EQ(1, os_major_version);
  EXPECT_EQ(2, os_minor_version);
  EXPECT_EQ(3, os_bugfix_version);
}

TEST_F(SysInfoTest, GoogleChromeOSNoVersionNumbers) {
  int32_t os_major_version = -1;
  int32_t os_minor_version = -1;
  int32_t os_bugfix_version = -1;
  const char kLsbRelease[] = "FOO=1234123.34.5\n";
  test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  SysInfo::OperatingSystemVersionNumbers(&os_major_version, &os_minor_version,
                                         &os_bugfix_version);
  EXPECT_EQ(0, os_major_version);
  EXPECT_EQ(0, os_minor_version);
  EXPECT_EQ(0, os_bugfix_version);
}

TEST_F(SysInfoTest, GoogleChromeOSLsbReleaseTime) {
  const char kLsbRelease[] = "CHROMEOS_RELEASE_VERSION=1.2.3.4";
  // Use a fake time that can be safely displayed as a string.
  const Time lsb_release_time(Time::FromSecondsSinceUnixEpoch(12345.6));
  test::ScopedChromeOSVersionInfo version(kLsbRelease, lsb_release_time);
  Time parsed_lsb_release_time = SysInfo::GetLsbReleaseTime();
  EXPECT_DOUBLE_EQ(lsb_release_time.InSecondsFSinceUnixEpoch(),
                   parsed_lsb_release_time.InSecondsFSinceUnixEpoch());
}

TEST_F(SysInfoTest, IsRunningOnChromeOS) {
  {
    const char kLsbRelease1[] =
        "CHROMEOS_RELEASE_NAME=Non Chrome OS\n"
        "CHROMEOS_RELEASE_VERSION=1.2.3.4\n";
    test::ScopedChromeOSVersionInfo version(kLsbRelease1, Time());
    EXPECT_FALSE(SysInfo::IsRunningOnChromeOS());
  }
  {
    const char kLsbRelease2[] =
        "CHROMEOS_RELEASE_NAME=Chrome OS\n"
        "CHROMEOS_RELEASE_VERSION=1.2.3.4\n";
    test::ScopedChromeOSVersionInfo version(kLsbRelease2, Time());
    EXPECT_TRUE(SysInfo::IsRunningOnChromeOS());
  }
  {
    const char kLsbRelease3[] = "CHROMEOS_RELEASE_NAME=Chromium OS\n";
    test::ScopedChromeOSVersionInfo version(kLsbRelease3, Time());
    EXPECT_TRUE(SysInfo::IsRunningOnChromeOS());
  }
}

// Regression test for https://crbug.com/1148904.
TEST_F(SysInfoTest, ScopedChromeOSVersionInfoDoesNotChangeEnvironment) {
  std::unique_ptr<Environment> environment = Environment::Create();
  ASSERT_FALSE(environment->HasVar("LSB_RELEASE"));
  {
    const char kLsbRelease[] =
        "CHROMEOS_RELEASE_NAME=Chrome OS\n"
        "CHROMEOS_RELEASE_VERSION=1.2.3.4\n";
    test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  }
  EXPECT_FALSE(environment->HasVar("LSB_RELEASE"));
}

TEST_F(SysInfoTest, CrashOnBaseImage) {
  const char kLsbRelease[] =
      "CHROMEOS_RELEASE_NAME=Chrome OS\n"
      "CHROMEOS_RELEASE_VERSION=1.2.3.4\n"
      "CHROMEOS_RELEASE_TRACK=stable-channel\n";
  test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  EXPECT_TRUE(SysInfo::IsRunningOnChromeOS());
  EXPECT_DEATH_IF_SUPPORTED({ SysInfo::CrashIfChromeOSNonTestImage(); }, "");
}

TEST_F(SysInfoTest, NoCrashOnTestImage) {
  const char kLsbRelease[] =
      "CHROMEOS_RELEASE_NAME=Chrome OS\n"
      "CHROMEOS_RELEASE_VERSION=1.2.3.4\n"
      "CHROMEOS_RELEASE_TRACK=testimage-channel\n";
  test::ScopedChromeOSVersionInfo version(kLsbRelease, Time());
  EXPECT_TRUE(SysInfo::IsRunningOnChromeOS());
  // Should not crash.
  SysInfo::CrashIfChromeOSNonTestImage();
}

TEST_F(SysInfoTest, NoCrashOnLinuxBuild) {
  test::ScopedChromeOSVersionInfo version("", Time());
  EXPECT_FALSE(SysInfo::IsRunningOnChromeOS());
  // Should not crash.
  SysInfo::CrashIfChromeOSNonTestImage();
}

TEST_F(SysInfoTest, ScopedRunningOnChromeOS) {
  // base_unittests run both on linux-chromeos and actual devices, so the
  // initial state of IsRunningOnChromeOS may vary.
  bool was_running = SysInfo::IsRunningOnChromeOS();
  {
    test::ScopedRunningOnChromeOS running_on_chromeos;
    EXPECT_TRUE(SysInfo::IsRunningOnChromeOS());
  }
  // Previous value restored.
  EXPECT_EQ(was_running, SysInfo::IsRunningOnChromeOS());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_POSIX)
TEST_F(SysInfoTest, KernelVersionNumber) {
  auto current_kernel_version = SysInfo::KernelVersionNumber::Current();

  EXPECT_GT(current_kernel_version, SysInfo::KernelVersionNumber());
  // Chromium will realistically never run on a kernel as old as 2.1.11
  EXPECT_GT(current_kernel_version, SysInfo::KernelVersionNumber(2, 1, 11));

  SysInfo::KernelVersionNumber next_major_kernel_version(
      current_kernel_version.major + 1);
  EXPECT_LT(current_kernel_version, next_major_kernel_version);

  SysInfo::KernelVersionNumber next_minor_kernel_version(
      current_kernel_version.major, current_kernel_version.minor + 1);
  EXPECT_LT(current_kernel_version, next_minor_kernel_version);

  SysInfo::KernelVersionNumber next_bugfix_kernel_version(
      current_kernel_version.major, current_kernel_version.minor,
      current_kernel_version.bugfix + 1);
  EXPECT_LT(current_kernel_version, next_bugfix_kernel_version);
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
TEST_F(SysInfoTest, NumberOfEfficientProcessors) {
  std::vector<uint64_t> frequencies = SysInfo::MaxFrequencyPerProcessor();
  if (frequencies.empty()) {
    GTEST_SKIP() << "Cannot test, not able to detect max core frequency. "
                 << "This is expected on VMs for instance";
  }

  EXPECT_EQ(static_cast<int>(frequencies.size()),
            SysInfo::NumberOfProcessors());
  // Can be 0, if this is not a big.LITTLE architecture.
  EXPECT_LE(static_cast<int>(SysInfo::NumberOfEfficientProcessors()),
            SysInfo::NumberOfProcessors());
  uint64_t min_frequency = *std::ranges::min_element(frequencies);
  size_t expected_count = SysInfo::NumberOfEfficientProcessors() == 0
                              ? frequencies.size()
                              : SysInfo::NumberOfEfficientProcessors();
  EXPECT_EQ(std::ranges::count_if(frequencies,
                                  [min_frequency](uint64_t freq) {
                                    return freq == min_frequency;
                                  }),
            expected_count);
}

TEST_F(SysInfoTest, MaxFrequencyPerProcessor) {
  std::vector<uint64_t> frequencies = SysInfo::MaxFrequencyPerProcessor();
  if (frequencies.empty()) {
    GTEST_SKIP() << "Cannot test, not able to detect max core frequency. "
                 << "This is expected on VMs for instance";
  }

  EXPECT_EQ(static_cast<int>(frequencies.size()),
            SysInfo::NumberOfProcessors());
  // Make sure that the frequency is correctly parsed. We could perhaps assert
  // that it's somewhat realistic, but this might fail in e.g. VM environments.
  EXPECT_TRUE(
      std::ranges::all_of(frequencies, [](uint64_t freq) { return freq > 0; }));
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
        // BUILDFLAG(IS_ANDROID)

TEST_F(SysInfoTest, MemoryOverride_LowEndDevice) {
  {
    test::ScopedAmountOfPhysicalMemoryOverride memory_override(MiB(512));
    EXPECT_TRUE(SysInfo::IsLowEndDevice());
  }
  {
    test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(4));
    EXPECT_FALSE(SysInfo::IsLowEndDevice());
  }
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
TEST_F(SysInfoTest, MemoryOverride_IsNGbDevice) {
  {
    test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(3));
    EXPECT_TRUE(SysInfo::Is3GbDevice());
    EXPECT_FALSE(SysInfo::Is4GbDevice());
    EXPECT_FALSE(SysInfo::Is6GbDevice());
  }
  {
    test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(4));
    EXPECT_FALSE(SysInfo::Is3GbDevice());
    EXPECT_TRUE(SysInfo::Is4GbDevice());
    EXPECT_FALSE(SysInfo::Is6GbDevice());
  }
  {
    test::ScopedAmountOfPhysicalMemoryOverride memory_override(GiB(6));
    EXPECT_FALSE(SysInfo::Is3GbDevice());
    EXPECT_FALSE(SysInfo::Is4GbDevice());
    EXPECT_TRUE(SysInfo::Is6GbDevice());
  }
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
TEST_F(SysInfoTest, GetAndroidSystemProperty) {
  EXPECT_FALSE(
      SysInfo::HasAndroidSystemProperty("chromium.test.nonexistent.prop"));
  EXPECT_TRUE(SysInfo::HasAndroidSystemProperty("ro.build.id"));
  EXPECT_TRUE(SysInfo::HasAndroidSystemProperty("ro.build.fingerprint"));

  EXPECT_FALSE(SysInfo::GetAndroidSystemProperty<size_t>(
                   "chromium.test.nonexistent.prop",
                   [](std::string_view value) {
                     ADD_FAILURE();
                     return value.size();
                   })
                   .has_value());

  std::optional<size_t> build_id_len =
      SysInfo::GetAndroidSystemProperty<size_t>(
          "ro.build.id", [](std::string_view value) { return value.size(); });
  ASSERT_TRUE(build_id_len.has_value());
  EXPECT_GT(build_id_len.value(), 0u);

  // Returning std::optional<U> from the mapper is not flattened.
  std::optional<std::optional<int>> nested =
      SysInfo::GetAndroidSystemProperty<std::optional<int>>(
          "ro.build.id",
          [](std::string_view) -> std::optional<int> { return std::nullopt; });
  ASSERT_TRUE(nested.has_value());
  EXPECT_FALSE(nested.value().has_value());

  std::optional<std::string> fingerprint =
      SysInfo::GetAndroidSystemProperty<std::string>(
          "ro.build.fingerprint",
          [](std::string_view value) { return std::string(value); });
  ASSERT_TRUE(fingerprint.has_value());
  EXPECT_FALSE(fingerprint.value().empty());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace base
