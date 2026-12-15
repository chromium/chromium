// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_SERVICES_ISOLATED_XR_DEVICE_XR_SANDBOX_HOOK_LINUX_H_
#define CONTENT_SERVICES_ISOLATED_XR_DEVICE_XR_SANDBOX_HOOK_LINUX_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "sandbox/linux/syscall_broker/broker_file_permission.h"
#include "sandbox/policy/linux/sandbox_linux.h"

namespace vr {

// Which OpenXR runtime a manifest names. The hook grants file and socket
// access per runtime, so this selects the extra access a given runtime needs
// beyond the common set. Add a value as a new runtime gains a hook rule.
enum class XrRuntimeId {
  // Any runtime with no runtime-specific rules (e.g. Monado): the common
  // grants are enough.
  kOther,
  // SteamVR, identified by "VALVE_runtime_is_steamvr" in its manifest; its IPC
  // needs extra /dev/shm and log-directory access.
  kSteamVr,
};

// The fields of an OpenXR runtime manifest's "runtime" object that the hook
// acts on.
struct XrRuntimeManifest {
  // "library_path" as written: absolute, or relative to the manifest's
  // directory.
  std::string library_path;
  // The runtime the manifest identifies, selecting its hook rules.
  XrRuntimeId runtime_id = XrRuntimeId::kOther;
};

// Parses |json|, the contents of an OpenXR runtime manifest. Returns nullopt
// if it is not a manifest naming a runtime library. Exposed for testing.
std::optional<XrRuntimeManifest> ParseXrRuntimeManifest(std::string_view json);

// Uses dlopen(RTLD_NOLOAD) to give the already-loaded runtime the relative path
// the OpenXR loader will use. This avoids reopening paths containing "." or
// ".." that the file broker rejects. Returns true on success; skips absolute
// paths and bare library names. Exposed for testing.
bool AliasRuntimeLibraryForLoader(const std::string& manifest_path,
                                  const std::string& library_path);

// Parses an ICD manifest JSON (Vulkan ICD, glvnd EGL vendor, or EGL external
// platform) and returns its ICD.library_path value, or nullopt if absent.
std::optional<std::string> ParseIcdLibraryPathForTesting(std::string_view json);

// Extracts the dotted driver version suffix from a resolved NVIDIA library
// path (e.g. "/usr/lib/libGLX_nvidia.so.615.78.08" -> "615.78.08"). Returns
// nullopt for ABI symlinks such as "libGLX_nvidia.so.0" or unrelated names.
std::optional<std::string> ExtractNvidiaDriverVersionForTesting(
    const base::FilePath& library_path);

// Allow reads of the NixOS driver profile and its backing directories.
std::vector<sandbox::syscall_broker::BrokerFilePermission>
GetNixOsDriverFilePermissions(const base::FilePath& driver_dir);

// Allow the NVIDIA device nodes, kernel module state, glvnd/EGL manifest
// directories, and GBM backends used by the XR runtime.
std::vector<sandbox::syscall_broker::BrokerFilePermission>
GetNvidiaDriverFilePermissions();
std::vector<sandbox::syscall_broker::BrokerFilePermission>
GetNvidiaDriverFilePermissions(const std::vector<base::FilePath>& manifest_dirs,
                               const std::vector<base::FilePath>& gbm_dirs);

// Allow SteamVR's OpenVR path registry and log directories, including custom
// install layouts declared in openvrpaths.vrpath or VR_LOG_PATH.
std::vector<sandbox::syscall_broker::BrokerFilePermission>
GetSteamVrFilePermissions(const base::FilePath& config_home,
                          const base::FilePath& home,
                          const base::FilePath& vr_log_path,
                          const base::FilePath& vr_pathreg_override);

// Pre-sandbox hook for the XR Device Service (kXrCompositing) on Linux: maps
// the OpenXR loader and active runtime in before the sandbox seals, and
// brokers the manifest paths, runtime library, Vulkan ICD and DRM nodes.
bool XrPreSandboxHook(sandbox::policy::SandboxLinux::Options options);

}  // namespace vr

#endif  // CONTENT_SERVICES_ISOLATED_XR_DEVICE_XR_SANDBOX_HOOK_LINUX_H_
