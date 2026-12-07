// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYSTEM_SYS_INFO_H_
#define BASE_SYSTEM_SYS_INFO_H_

#include <stddef.h>
#include <stdint.h>

#include <compare>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_export.h"
#include "base/byte_size.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_MAC)
#include "base/feature_list.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/function_ref.h"
#include "base/strings/cstring_view.h"
#endif

namespace base {

#if BUILDFLAG(IS_MAC)
// When enabled, NumberOfProcessors() returns the number of physical processors
// instead of the number of logical processors if CPU security mitigations are
// enabled for the current process.
BASE_EXPORT BASE_DECLARE_FEATURE(kNumberOfCoresWithCpuSecurityMitigation);
#endif

#if BUILDFLAG(IS_CHROMEOS)
// Strings for environment variables.
BASE_EXPORT extern const char kLsbReleaseKey[];
BASE_EXPORT extern const char kLsbReleaseTimeKey[];
#endif

namespace debug {
FORWARD_DECLARE_TEST(SystemMetricsTest, ParseMeminfo);
}

namespace test {
class ScopedAmountOfPhysicalMemoryOverride;
}

class FilePath;
struct SystemMemoryInfo;

class BASE_EXPORT SysInfo {
 public:
  // Returns the number of processors/cores available for the current
  // application. This is typically the number of logical cores installed on the
  // system, but could instead be the number of physical cores when
  // SetCpuSecurityMitigationsEnabled() has been invoked to indicate that CPU
  // security mitigations are enabled on Mac.
  // On some platforms this may cache the resulting value in its implementation,
  // e.g. on Linux/ChromeOS where this function cannot run in a sandbox and so
  // a cached value must be returned.
  static int NumberOfProcessors();

  // Returns the number of the most efficient logical processors for the current
  // application. This is typically e-cores on Intel hybrid architecture, or
  // LITTLE cores on ARM bit.LITTLE architecture.
  // Returns 0 on symmetric architecture or when it failed to recognize.
  // This function will cache the result value in its implementation.
  //
  // Note that due to caching, this is not expected to be accurate in case of
  // CPU unplug, which can happen, in particular in VMs. More specifically, the
  // returned value is only expected to be valid at the time where this was
  // first called. Subsequent calls may return a stable value, which can be an
  // under/overestimate in case of CPU hotplug.
  static int NumberOfEfficientProcessors();

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  // Returns the maximum frequency of all the processors in Hz, if
  // available. The data may not be available in virtual machines for
  // instance. In this case, the returned value is empty.
  //
  // Also note that due to caching, this is not expected to be accurate in case
  // of CPU unplug, which can happen, in particular in VMs. More specifically,
  // the returned value is only expected to be valid at the time where this was
  // first called. Subsequent calls may return a stable value, which can be an
  // under/overestimate in case of CPU hotplug.
  static const std::vector<uint64_t>& MaxFrequencyPerProcessor();
#endif

  // Return the number of bytes of physical memory on the current machine.
  // If low-end device mode is manually enabled via command line flag, this
  // will return the lesser of the actual physical memory, or 512MB.
  static ByteSize AmountOfTotalPhysicalMemory();

  // Return the number of bytes of current available physical memory on the
  // machine.
  // (The amount of memory that can be allocated without any significant
  // impact on the system. It can lead to freeing inactive file-backed
  // and/or speculative file-backed memory).
  static ByteSize AmountOfAvailablePhysicalMemory();

  // Return the number of bytes of virtual memory of this process. A return
  // value of zero means that there is no limit on the available virtual
  // memory.
  static ByteSize AmountOfVirtualMemory();

  // Return the available disk space in bytes on the volume containing |path|,
  // or nullopt on failure.
  // TODO(crbug.com/505771669): Use `AmountOfDiskSpace()` instead of this
  // function.
  static std::optional<int64_t> AmountOfFreeDiskSpace(const FilePath& path);

  // Return the total disk space in bytes on the volume containing |path|, or
  // nullopt on failure.
  // TODO(crbug.com/505771669): Use `AmountOfDiskSpace()` instead of this
  // function.
  static std::optional<int64_t> AmountOfTotalDiskSpace(const FilePath& path);

  struct DiskSpaceInfo {
    ByteSize total;
    ByteSize available;
  };

  // Return the total and available disk space on the volume containing |path|,
  // or nullopt on failure.
  static std::optional<DiskSpaceInfo> AmountOfDiskSpace(const FilePath& path);

#if BUILDFLAG(IS_FUCHSIA)
  // Sets the total amount of disk space to report under the specified |path|.
  // If |bytes| is -ve then any existing entry for |path| is removed.
  static void SetAmountOfTotalDiskSpace(const FilePath& path, int64_t bytes);
#endif

  // Returns system uptime.
  static TimeDelta Uptime();

  // Returns a descriptive string for the current machine model or an empty
  // string if the machine model is unknown or an error occurred.
  // e.g. "MacPro1,1" on Mac, "iPhone9,3" on iOS or "Nexus 5" on Android. Only
  // implemented on macOS, iOS, Android, Chrome OS and Windows. This returns an
  // empty string on other platforms.
  //
  // For macOS, a useful reference of the resulting strings returned by this
  // function and their corresponding hardware can be found at
  // https://everymac.com/systems/by_capability/mac-specs-by-machine-model-machine-id.html
  //
  // For iOS, corresponding hardware can be found at
  // https://deviceatlas.com/resources/clientside/ios-hardware-identification
  static std::string HardwareModelName();

  // Returns the SOC manufacturer's name or an empty string if the manufacturer
  // is unknown or an error occurred.
  // e.g. "Google" on Pixel 8 Pro. Only implemented on Android, returns an
  // empty string on other platforms.
  static std::string SocManufacturer();

#if BUILDFLAG(IS_ANDROID)
  // Returns the hardware manufacturer name of the current machine
  // synchronously. This is only supported on Android as Windows and Linux
  // would require IO operations and other platforms are static.
  static std::string HardwareManufacturer();

  // Returns true if the device has support for large process counts.
  static bool HasLargeProcessCountSupport();
#endif

#if BUILDFLAG(IS_MAC)
  struct HardwareModelNameSplit {
    std::string category;
    int model = 0;
    int variant = 0;
  };
  // Hardware model names on the Mac are of the shape "Mac𝓍,𝓎" where the
  // prefix is the general category, the 𝓍 is the model, and the 𝓎 is the
  // variant. This function takes the hardware model name as returned by
  // HardwareModelName() above, and returns it split into its constituent parts.
  // Returns nullopt if the value cannot be parsed.
  //
  // /!\ WARNING
  //
  // This is NOT A USEFUL FUNCTION and SHOULD NOT BE USED. While the `model`
  // value does inform as to what generation of hardware it is within the
  // `category`, this is not useful in determining the capabilities of the
  // hardware. Instead of using the `model` value, check the actual capabilities
  // of the hardware to verify what it can do rather than relying on a hardware
  // model name. In addition, while the `category` value used to have meaning
  // and could be used to determine the type of hardware (e.g. desktop vs
  // laptop), in 2022 Apple started using the generic category of "Mac", thus
  // removing its usefulness when used alone. While the entire model string as
  // returned by HardwareModelName() above can be useful for identifying a
  // specific piece of equipment, splitting apart it is not useful.
  //
  // Do not add any further callers! When the aforementioned 2022-era hardware
  // is the minimum requirement for Chromium, remove this function and adjust
  // all callers appropriately.
  static std::optional<HardwareModelNameSplit> SplitHardwareModelNameDoNotUse(
      std::string_view name);
#endif

  struct HardwareInfo {
    std::string manufacturer;
    std::string model;
  };
  // Returns via |callback| a struct containing descriptive UTF-8 strings for
  // the current machine manufacturer and model, or empty strings if the
  // information is unknown or an error occurred. Implemented on Windows, macOS,
  // iOS, Linux, Chrome OS and Android.
  static void GetHardwareInfo(base::OnceCallback<void(HardwareInfo)> callback);

  // Returns the name of the host operating system.
  static std::string OperatingSystemName();

  // Returns the version of the host operating system.
  static std::string OperatingSystemVersion();

  // Retrieves detailed numeric values for the OS version.
  // DON'T USE THIS ON THE MAC OR WINDOWS to determine the current OS release
  // for OS version-specific feature checks and workarounds. If you must use an
  // OS version check instead of a feature check, use
  // base::mac::MacOSVersion()/MacOSMajorVersion() family from
  // base/mac/mac_util.h, or base::win::GetVersion() from
  // base/win/windows_version.h.
  static void OperatingSystemVersionNumbers(int32_t* major_version,
                                            int32_t* minor_version,
                                            int32_t* bugfix_version);

#if BUILDFLAG(IS_APPLE)
  // Returns the iOS/macOS build version, which is a structured alphanumeric
  // string (e.g. 20A2411, 11A465, 9A2264r). Build versions are useful to
  // differentiate between different releases of iOS/macOS that have the same
  // major/minor/bugfix version numbers. For example, beta releases have the
  // same version number but different build versions, as do releases of the OS
  // that support new hardware before support is rolled into the mainline OS
  // branch.
  static std::string OperatingSystemBuildVersion();
#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_POSIX)
  // Struct containing the the kernel version number of the host operating
  // system.
  struct BASE_EXPORT KernelVersionNumber {
    // Queries the current kernel version number using uname and parses the
    // release string to construct the KernelVersionNumber struct. This does not
    // cache the result.
    static KernelVersionNumber Current();

    friend bool operator==(const KernelVersionNumber& v1,
                           const KernelVersionNumber& v2) = default;

    friend auto operator<=>(const KernelVersionNumber& v1,
                            const KernelVersionNumber& v2) = default;

    int32_t major = 0;
    int32_t minor = 0;
    int32_t bugfix = 0;
  };
#endif  // BUILDFLAG(IS_POSIX)

  // Returns the architecture of the running operating system.
  // Exact return value may differ across platforms.
  // e.g. a 32-bit x86 kernel on a 64-bit capable CPU will return "x86",
  //      whereas a x86-64 kernel on the same CPU will return "x86_64"
  static std::string OperatingSystemArchitecture();

  // Returns the architecture of the running process, which might be different
  // than the architecture returned by OperatingSystemArchitecture() (e.g.
  // macOS Rosetta, a 32-bit binary on a 64-bit OS, etc).
  // Will return one of: "x86", "x86_64", "ARM", "ARM_64", or an empty string if
  // none of the above.
  static std::string ProcessCPUArchitecture();

  // Returns the CPU model name of the system. If it can not be figured out,
  // an empty string is returned.
  // More detailed info can be obtained from base/cpu.h.
  static std::string CPUModelName();

  // Return the smallest amount of memory (in bytes) which the VM system will
  // allocate. On some platforms, such as Windows, this may not match the page
  // size (e.g. x86/x86-64 Windows use a 4KB page size but a 64KB allocation
  // granularity).
  static size_t VMAllocationGranularity();

#if BUILDFLAG(IS_CHROMEOS)
  // Set |value| and return true if LsbRelease contains information about |key|.
  static bool GetLsbReleaseValue(const std::string& key, std::string* value);

  // Convenience function for GetLsbReleaseValue("CHROMEOS_RELEASE_BOARD",...).
  // Returns "unknown" if CHROMEOS_RELEASE_BOARD is not set. Otherwise, returns
  // the full name of the board. Note that the returned value often differs
  // between developers' systems and devices that use official builds. E.g. for
  // a developer-built image, the function could return 'glimmer', while in an
  // official build, it may be something like 'glimmer-signed-mp-v4keys'.
  //
  // NOTE: Strings returned by this function should be treated as opaque values
  // within Chrome (e.g. for reporting metrics elsewhere). If you need to make
  // Chrome behave differently for different Chrome OS devices, either directly
  // check for the hardware feature that you care about (preferred) or add a
  // command-line flag to Chrome and pass it from session_manager (based on
  // whether a USE flag is set or not). See https://goo.gl/BbBkzg for more
  // details.
  static std::string GetLsbReleaseBoard();

  // Returns the creation time of /etc/lsb-release. (Used to get the date and
  // time of the Chrome OS build).
  static Time GetLsbReleaseTime();

  // Returns true when actually running in a Chrome OS environment.
  static bool IsRunningOnChromeOS();

  // Overrides |lsb_release| and |lsb_release_time|. Overrides cannot be nested.
  // Call ResetChromeOSVersionInfoForTest() to restore the previous values.
  // Prefer base::test::ScopedChromeOSVersionInfo to calling this function.
  static void SetChromeOSVersionInfoForTest(const std::string& lsb_release,
                                            Time lsb_release_time);

  // Undoes the function above.
  static void ResetChromeOSVersionInfoForTest();

  // Returns the kernel version of the host operating system.
  static std::string KernelVersion();

  // Crashes if running on Chrome OS non-test image. Use only for really
  // sensitive and risky use cases. Only works while running in verified mode,
  // this check an easily be bypassed in dev mode.
  static void CrashIfChromeOSNonTestImage();
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
  // Returns true if the Android system property `name` is set and non-empty.
  static bool HasAndroidSystemProperty(cstring_view name);

  // Reads an Android system property without heap allocation, mapping the
  // non-empty value to `T`. Returns std::nullopt if the property is unset or
  // empty. Does not flatten nested std::optional types.
  template <typename T>
  static std::optional<T> GetAndroidSystemProperty(
      cstring_view name,
      FunctionRef<T(std::string_view)> mapper) {
    std::optional<T> result;
    GetAndroidSystemPropertyImpl(
        name, [&](std::string_view value) { result.emplace(mapper(value)); });
    return result;
  }

  // Returns the Android build's codename.
  static std::string GetAndroidBuildCodename();

  // Returns the Android build ID.
  static std::string GetAndroidBuildID();

  // Returns the Android hardware system property, equivalent to Java's
  // Build.HARDWARE.
  static std::string GetAndroidHardware();

  // Returns the Android hardware EGL system property.
  static std::string GetAndroidHardwareEGL();

  // Returns the Android hardware class system property. Unlike individual
  // component Hardware ID, this is at a device level to capture a class of
  // devices with similar hardware components.
  static std::string GetAndroidHardwareClass();

  // Returns the android.os.Build.FINGERPRINT. This corresponds to the
  // ro.build.fingerprint system property.
  static std::string GetAndroidBuildFingerprint();
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_IOS)
  // Overrides the hardware model name. The overridden value is used instead of
  // `StringSysctl({CTL_HW, HW_MACHINE})`. `name` should not be empty.
  static void OverrideHardwareModelName(std::string name);
#endif  // BUILDFLAG(IS_IOS)

  // Returns true for low-end devices that may require extreme tradeoffs,
  // including user-visible changes, for acceptable performance.
  // For general memory optimizations, consider |AmountOfTotalPhysicalMemory|.
  //
  // On Android this returns true when memory <= 1GB on Android O and later.
  // This is not the same as "low-memory".
  // On Desktop this returns true when memory <= 2GB.
  static bool IsLowEndDevice();

  // The same as IsLowEndDevice() except on Android.
  //
  // On Android this returns:
  //   true when IsLowEndDevice() returns true.
  //   true when the physical memory of the device is 4gb or 6gb and
  //             the feature: kPartialLowEndModeOnMidEndDevices() is enabled.
  static bool IsLowEndDeviceOrPartialLowEndModeEnabled();
  static bool IsLowEndDeviceOrPartialLowEndModeEnabled(
      const FeatureParam<bool>& param_for_exclusion);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  // Returns true for Android devices whose memory is X GB, considering
  // carveouts. The carveouts is memory reserved by the system, e.g.
  // for drivers, MTE, etc. It's very common for querying app to see
  // hundreds MBs less than actual physical memory installed on the system.
  // Addendum: This logic should also work for ChromeOS.
  static bool Is3GbDevice();
  static bool Is4GbDevice();
  static bool Is6GbDevice();
  // Returns true for Android devices whose memory is 4GB or 6GB, considering
  // carveouts.
  static bool Is4GbOr6GbDevice();
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
  // Indicates that CPU security mitigations are enabled for the current
  // process. This is used to control the behavior of NumberOfProcessors(), see
  // comment on that method.
  static void SetCpuSecurityMitigationsEnabled();

  // Resets all state associated with CPU security mitigations.
  static void ResetCpuSecurityMitigationsEnabledForTesting();
#endif

 private:
  friend class test::ScopedAmountOfPhysicalMemoryOverride;
  FRIEND_TEST_ALL_PREFIXES(SysInfoTest, AmountOfAvailablePhysicalMemory);
  FRIEND_TEST_ALL_PREFIXES(debug::SystemMetricsTest, ParseMeminfo);

  static int NumberOfEfficientProcessorsImpl();
  static ByteSize AmountOfTotalPhysicalMemoryImpl();
  static ByteSize AmountOfAvailablePhysicalMemoryImpl();
  static bool IsLowEndDeviceImpl();
  static HardwareInfo GetHardwareInfoSync();

#if BUILDFLAG(IS_ANDROID)
  static bool GetAndroidSystemPropertyImpl(
      cstring_view name,
      FunctionRef<void(std::string_view)> callback);
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_AIX)
  static ByteSize AmountOfAvailablePhysicalMemory(
      const SystemMemoryInfo& meminfo);
#endif

  // Sets the amount of physical memory for testing, thus allowing tests to run
  // irrespective of the host machine's configuration.
  static std::optional<ByteSize> SetAmountOfPhysicalMemoryForTesting(
      ByteSize amount_of_memory);
  static void ClearAmountOfPhysicalMemoryForTesting();
};

#if BUILDFLAG(IS_POSIX)
// Stream operator so that SysInfo::KernelVersionNumber can be logged with a
// consistent format.
BASE_EXPORT std::ostream& operator<<(std::ostream& out,
                                     const SysInfo::KernelVersionNumber& v);
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace base

#endif  // BASE_SYSTEM_SYS_INFO_H_
