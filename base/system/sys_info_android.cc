// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/system/sys_info.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/system_properties.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/android/android_info.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/strings/cstring_view.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/system/sys_info_internal.h"

namespace {

// Default version of Android to fall back to when actual version numbers
// cannot be acquired. Use a super high number in this case, as we assume
// it's due to being a pre-release version.
const int kDefaultAndroidMajorVersion = 9999;
const int kDefaultAndroidMinorVersion = 0;
const int kDefaultAndroidBugfixVersion = 0;

std::string GetAndroidSystemPropertyString(base::cstring_view name) {
  return base::SysInfo::GetAndroidSystemProperty<std::string>(
             name, [](std::string_view value) { return std::string(value); })
      .value_or(std::string());
}

// Get and parse out the OS version numbers from the system properties.
// Note if parse fails, the "default" version is returned as fallback.
void GetOsVersionStringAndNumbers(std::string* version_string,
                                  int32_t* major_version,
                                  int32_t* minor_version,
                                  int32_t* bugfix_version) {
  // Read the version number string out from the properties.
  if (std::string os_version =
          GetAndroidSystemPropertyString("ro.build.version.release");
      !os_version.empty()) {
    // Try to parse out the version numbers from the string.
    int num_read =
        UNSAFE_TODO(sscanf(os_version.c_str(), "%d.%d.%d", major_version,
                           minor_version, bugfix_version));

    if (num_read > 0) {
      // If we don't have a full set of version numbers, make the extras 0.
      if (num_read < 2) {
        *minor_version = 0;
      }
      if (num_read < 3) {
        *bugfix_version = 0;
      }
      *version_string = std::move(os_version);
      return;
    }
  }

  // For some reason, we couldn't parse the version number string.
  *major_version = kDefaultAndroidMajorVersion;
  *minor_version = kDefaultAndroidMinorVersion;
  *bugfix_version = kDefaultAndroidBugfixVersion;
  *version_string = ::base::StringPrintf("%d.%d.%d", *major_version,
                                         *minor_version, *bugfix_version);
}

}  // anonymous namespace

namespace base {

// static
bool SysInfo::HasAndroidSystemProperty(cstring_view name) {
  return GetAndroidSystemPropertyImpl(name, [](std::string_view) {});
}

// static
bool SysInfo::GetAndroidSystemPropertyImpl(
    cstring_view name,
    FunctionRef<void(std::string_view)> callback) {
  // `__system_property_read_callback` requires API 26 and avoids the
  // `PROP_VALUE_MAX` (92-byte) limit.
  if (__builtin_available(android 26, *)) {
    const prop_info* pi = __system_property_find(name.c_str());
    if (!pi) {
      return false;
    }
    struct Context {
      FunctionRef<void(std::string_view)> callback;
      bool invoked = false;
    } context{callback};
    __system_property_read_callback(
        pi,
        [](void* cookie, const char* /*name*/, const char* value,
           uint32_t /*serial*/) {
          // `__system_property_read_callback` invokes this callback
          // synchronously on the calling thread, so `cookie` remains valid.
          if (value && *value != '\0') {
            auto* ctx = static_cast<Context*>(cookie);
            ctx->invoked = true;
            ctx->callback(std::string_view(value));
          }
        },
        &context);
    return context.invoked;
  }

  std::array<char, PROP_VALUE_MAX> value_str = {};
  const int len = __system_property_get(name.c_str(), value_str.data());
  if (len <= 0) {
    return false;
  }
  callback(base::as_string_view(
      base::span(value_str).first(static_cast<size_t>(len))));
  return true;
}

std::string SysInfo::HardwareModelName() {
  return GetAndroidSystemPropertyString("ro.product.model");
}

std::string SysInfo::SocManufacturer() {
  return GetAndroidSystemPropertyString("ro.soc.manufacturer");
}

std::string SysInfo::OperatingSystemName() {
  return "Android";
}

std::string SysInfo::OperatingSystemVersion() {
  std::string version_string;
  int32_t major, minor, bugfix;
  GetOsVersionStringAndNumbers(&version_string, &major, &minor, &bugfix);
  return version_string;
}

void SysInfo::OperatingSystemVersionNumbers(int32_t* major_version,
                                            int32_t* minor_version,
                                            int32_t* bugfix_version) {
  std::string version_string;
  GetOsVersionStringAndNumbers(&version_string, major_version, minor_version,
                               bugfix_version);
}

std::string SysInfo::GetAndroidBuildCodename() {
  return GetAndroidSystemPropertyString("ro.build.version.codename");
}

std::string SysInfo::GetAndroidBuildID() {
  return GetAndroidSystemPropertyString("ro.build.id");
}

std::string SysInfo::GetAndroidHardware() {
  return GetAndroidSystemPropertyString("ro.hardware");
}

std::string SysInfo::GetAndroidHardwareEGL() {
  return GetAndroidSystemPropertyString("ro.hardware.egl");
}

std::string SysInfo::GetAndroidHardwareClass() {
  return GetAndroidSystemPropertyString("ro.boot.product.hardware.id");
}

// static
std::string SysInfo::HardwareManufacturer() {
  return GetAndroidSystemPropertyString("ro.product.manufacturer");
}

// static
bool SysInfo::HasLargeProcessCountSupport() {
  // Safesetid is only guaranteed to be enabled for 6.18 kernel on Android 17
  // and therefore the process limit can only be increased for devices with a
  // new enough kernel that are also running Android 17.
  //
  // TODO(crbug.com/422903297): Expand coverage as noted in the bug, as it's
  // stricter than it needs to be, on ARM64 in particular.
  static const bool has_support = [] {
    return android::android_info::sdk_int() >=
               android::android_info::SDK_VERSION_CINNAMON_BUN &&
           KernelVersionNumber::Current() >= KernelVersionNumber{6, 18, 0};
  }();
  return has_support;
}

// static
SysInfo::HardwareInfo SysInfo::GetHardwareInfoSync() {
  HardwareInfo info;
  info.manufacturer = HardwareManufacturer();
  info.model = HardwareModelName();
  DCHECK(IsStringUTF8(info.manufacturer));
  DCHECK(IsStringUTF8(info.model));
  return info;
}

std::string SysInfo::GetAndroidBuildFingerprint() {
  return GetAndroidSystemPropertyString("ro.build.fingerprint");
}

}  // namespace base
