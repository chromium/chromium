// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/isolated_xr_device/xr_sandbox_hook_linux.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "build/build_config.h"
#include "sandbox/linux/syscall_broker/broker_command.h"
#include "sandbox/linux/syscall_broker/broker_file_permission.h"

using sandbox::syscall_broker::BrokerFilePermission;
using sandbox::syscall_broker::MakeBrokerCommandSet;

namespace vr {

namespace {

// Returns the env var |name|, or an empty string if unset/empty.
std::string GetEnv(const char* name) {
  const char* value = getenv(name);
  return (value && value[0]) ? std::string(value) : std::string();
}

// The shared libraries the OpenXR and Vulkan loaders dlopen() BY NAME rather
// than via DT_NEEDED. Pre-warmed in the hook and named in the broker
// allow-list below as a fall-back; RTLD_NOW maps in their closure.
constexpr const char* kRuntimeLoadedSonames[] = {
    // The Vulkan loader itself (the OpenXR runtime creates a VkInstance).
    "libvulkan.so.1",
    // Mesa ICDs: the installed GPU drivers (radeon = RADV, freedreno =
    // Qualcomm Adreno, e.g. Steam Frame) and the software rasteriser the
    // loader falls back to. Absent drivers are simply skipped.
    "libvulkan_radeon.so",
    "libvulkan_intel.so",
    "libvulkan_freedreno.so",
    "libvulkan_lvp.so",
    // NVIDIA proprietary Vulkan ICD (matches LoadVulkanLibraries() in
    // gpu_pre_sandbox_hook_linux.cc).
    "libGLX_nvidia.so.0",
    // Mesa implicit layers the Vulkan loader activates by default.
    "libVkLayer_MESA_device_select.so",
    "libVkLayer_MESA_anti_lag.so",
};

// System libraries NVIDIA's closed-source Vulkan ICD lazily dlopen()s outside
// manifests and DT_NEEDED when initializing without a display connection
// (extends gpu_pre_sandbox_hook_linux.cc::LoadNvidiaLibraries()). Best-effort
// and not exhaustive: NVIDIA's own EGL vendor and external-platform plugins are
// discovered dynamically from glvnd/EGL manifests below so new plugins are
// picked up automatically; new system-library dependencies are added here as
// reported, matching LoadNvidiaLibraries().
constexpr const char* kNvidiaRuntimeLoadedSonames[] = {
    "libEGL.so.1",      "libgbm.so.1",         "libdrm.so.2",
    "libdbus-1.so.3",   "libX11-xcb.so.1",     "libxcb-dri3.so.0",
    "libxcb-glx.so.0",  "libxcb-present.so.0", "libxcb-randr.so.0",
    "libxcb-sync.so.1", "libxcb-xfixes.so.0",
};

// Version-suffixed Vulkan helper libraries NVIDIA's ICD lazily dlopen()s
// alongside libGLX_nvidia.so.<version> (not discoverable from manifests or
// DT_NEEDED). Scoped to Vulkan/allocator helpers rather than globbing all
// libnvidia-*.so.<version> to avoid loading unrelated CUDA/NVENC libraries.
constexpr const char* kNvidiaVersionedLibraryPrefixes[] = {
    "libnvidia-glvkspirv.so.",
    "libnvidia-rtcore.so.",
    "libnvidia-cbl.so.",
    "libnvidia-allocator.so.",
};

// Directories the dynamic loader searches for the sonames above;
// access()-probed at hook time so only paths that exist enter the policy.
constexpr const char* kLibrarySearchDirs[] = {
    "/usr/lib/x86_64-linux-gnu",
    "/lib/x86_64-linux-gnu",
    "/usr/lib/aarch64-linux-gnu",
    "/lib/aarch64-linux-gnu",
    "/usr/lib64",
    "/usr/lib",
    "/lib",
    "/usr/local/lib64",
    "/usr/local/lib",
};

constexpr const char* kNvidiaManifestDirs[] = {
    "/usr/share/glvnd/egl_vendor.d",
    "/etc/glvnd/egl_vendor.d",
    "/usr/share/egl/egl_external_platform.d",
    "/etc/egl/egl_external_platform.d",
};

constexpr char kNixOsDriverDir[] = "/run/opengl-driver";

// Flatpak runtimes ship the GPU drivers, with their Vulkan ICD and layer
// manifests, in the GL extension mounted here, and the runtime's Vulkan
// loader looks for manifests only under it.
#if defined(ARCH_CPU_X86_64)
constexpr char kFlatpakGlExtensionDir[] = "/usr/lib/x86_64-linux-gnu/GL";
#elif defined(ARCH_CPU_ARM64)
constexpr char kFlatpakGlExtensionDir[] = "/usr/lib/aarch64-linux-gnu/GL";
#endif

// The XDG config directories the OpenXR loader searches for the
// active-runtime manifest when $XR_RUNTIME_JSON is unset, in loader order.
std::vector<std::string> GetManifestSearchDirs() {
  std::vector<std::string> dirs;
  std::string config_home = GetEnv("XDG_CONFIG_HOME");
  if (config_home.empty()) {
    std::string home = GetEnv("HOME");
    if (!home.empty()) {
      config_home = home + "/.config";
    }
  }
  if (!config_home.empty()) {
    dirs.push_back(config_home);
  }
  std::string config_dirs = GetEnv("XDG_CONFIG_DIRS");
  if (config_dirs.empty()) {
    config_dirs = "/etc/xdg";
  }
  for (const auto& dir :
       base::SplitString(config_dirs, ":", base::TRIM_WHITESPACE,
                         base::SPLIT_WANT_NONEMPTY)) {
    dirs.push_back(dir);
  }
  dirs.push_back("/etc");
  return dirs;
}

// Returns the active-runtime manifest path: $XR_RUNTIME_JSON if set, else the
// first <config dir>/openxr/1/active_runtime[.<arch>].json that exists --
// commonly a symlink under /etc installed by the runtime's package.
std::string FindActiveRuntimeManifest() {
  std::string runtime_json = GetEnv("XR_RUNTIME_JSON");
  if (!runtime_json.empty()) {
    return runtime_json;
  }
  // Newer loaders prefer an architecture-specific manifest name.
#if defined(ARCH_CPU_X86_64)
  constexpr const char* kManifestNames[] = {"active_runtime.x86_64.json",
                                            "active_runtime.json"};
#elif defined(ARCH_CPU_ARM64)
  constexpr const char* kManifestNames[] = {"active_runtime.aarch64.json",
                                            "active_runtime.json"};
#else
  constexpr const char* kManifestNames[] = {"active_runtime.json"};
#endif
  for (const std::string& dir : GetManifestSearchDirs()) {
    for (const char* name : kManifestNames) {
      std::string path = dir + "/openxr/1/" + name;
      if (access(path.c_str(), R_OK) == 0) {
        return path;
      }
    }
  }
  return std::string();
}

// Resolves the manifest through a possible symlink (e.g.
// /etc/openxr/1/active_runtime.json -> the packaged manifest) so relative
// paths anchor at the real file, matching the OpenXR loader.
base::FilePath CanonicalizeManifestPath(const std::string& manifest_path) {
  const base::FilePath original_path(manifest_path);
  return base::ReadSymbolicLinkAbsolute(original_path).value_or(original_path);
}

// Reads and parses the active-runtime manifest at |manifest_path|.
std::optional<XrRuntimeManifest> ReadRuntimeManifest(
    const std::string& manifest_path) {
  if (manifest_path.empty()) {
    return std::nullopt;
  }
  std::string contents;
  if (!base::ReadFileToString(base::FilePath(manifest_path), &contents)) {
    return std::nullopt;
  }
  return ParseXrRuntimeManifest(contents);
}

// Returns the absolute path of the runtime library named by the active-runtime
// manifest, or an empty string. A relative |library_path| is resolved against
// the canonical manifest's directory, as the loader does.
std::string GetRuntimeLibraryPath(const std::string& manifest_path,
                                  const std::string& library_path) {
  base::FilePath path(library_path);
  if (!path.IsAbsolute()) {
    path = CanonicalizeManifestPath(manifest_path).DirName().Append(path);
  }
  // Manifests routinely name the library relatively ("./libfoo.so"), which
  // leaves "." or ".." components in the joined path. The broker rejects those
  // outright, so resolve them here rather than handing it a path it will
  // refuse.
  base::FilePath absolute = base::MakeAbsoluteFilePath(path);
  return absolute.empty() ? std::string() : absolute.value();
}

// Files and directories the OpenXR/Vulkan loaders and the runtime open()/stat()
// from this process; read-only except runtime log and shader-cache dirs.
// Frames travel over the IPC socket and DMA-BUF fds, not brokered files.
// Returns |path| with "." and ".." components resolved, or an empty path if it
// is not absolute. The broker CHECK-fails on such components, and these paths
// come from the environment, so normalize instead of trusting them. Lexical so
// it also works for directories that do not exist yet (e.g. shader caches).
base::FilePath NormalizePath(const std::string& path) {
  base::FilePath input(path);
  if (path.empty() || !input.IsAbsolute()) {
    return base::FilePath();
  }
  std::vector<base::FilePath::StringType> out;
  for (const auto& component : input.GetComponents()) {
    if (component == base::FilePath::kCurrentDirectory) {
      continue;
    }
    if (component == base::FilePath::kParentDirectory) {
      if (out.size() > 1) {
        out.pop_back();
      }
      continue;
    }
    out.push_back(component);
  }
  base::FilePath result(FILE_PATH_LITERAL("/"));
  for (size_t i = 1; i < out.size(); i++) {
    result = result.Append(out[i]);
  }
  return result;
}

// The AF_UNIX sockets the OpenXR runtimes connect() to, and the names they
// bind() their own endpoints under. Both syscalls are brokered
// (COMMAND_CONNECT/COMMAND_BIND), so the XR process can only reach these and
// no other socket on the system, and can only create endpoints under the
// listed names. The endpoints are runtime-specific and not covered by the
// OpenXR spec, so they are listed per runtime; an abstract-namespace name is
// spelled with a leading '@'.
void AddRuntimeSocketPermissions(
    std::vector<BrokerFilePermission>& permissions) {
  std::string runtime_dir = GetEnv("XDG_RUNTIME_DIR");
  if (runtime_dir.empty()) {
    runtime_dir = GetEnv("XDG_CACHE_HOME");
  }
  if (!runtime_dir.empty()) {
    // Monado: its client library connects to this compositor IPC socket
    // (XRT_IPC_MSG_SOCK_FILENAME). WiVRn, built on Monado, renames it.
    for (const char* name : {"monado_comp_ipc", "wivrn/comp_ipc"}) {
      base::FilePath socket =
          NormalizePath(base::FilePath(runtime_dir).AppendASCII(name).value());
      if (!socket.empty()) {
        permissions.push_back(
            BrokerFilePermission::ConnectOnly(socket.value()));
      }
    }
  }

  // SteamVR mints per-instance names under this prefix (SteamVR_Namespace,
  // VR_ServerPipe_<pid>, VR_CompositorPipe_<pid>), so only the prefix can be
  // listed. Every name under it is bound by SteamVR's own processes, and the
  // abstract namespace has no access control, so any local process can already
  // reach them; the grant adds nothing beyond what SteamVR itself exposes.
  permissions.push_back(
      BrokerFilePermission::ConnectOnlyRecursive("@/steamvr/"));

  // SteamVR's client library also bind()s its own per-instance endpoints
  // ("fd-cl-<n>" in the abstract namespace), over which the compositor sends
  // the shared Vulkan texture fds back with SCM_RIGHTS.
  permissions.push_back(BrokerFilePermission::BindOnlyRecursive("@fd-cl-"));
}

std::vector<BrokerFilePermission> GetOpenXrFilePermissions(
    const std::string& manifest_path,
    const std::string& runtime_library_path,
    XrRuntimeId runtime_id) {
  std::vector<BrokerFilePermission> permissions{
      BrokerFilePermission::ReadOnly("/dev/urandom"),
      BrokerFilePermission::ReadOnly("/etc/ld.so.cache"),
  };

  auto add_dir = [&permissions](const std::string& dir) {
    base::FilePath path = NormalizePath(dir);
    if (path.empty()) {
      return;
    }
    permissions.push_back(BrokerFilePermission::ReadOnlyRecursive(
        path.AsEndingWithSeparator().value()));
  };
  auto add_dir_rw = [&permissions](const std::string& dir) {
    base::FilePath path = NormalizePath(dir);
    if (path.empty()) {
      return;
    }
    permissions.push_back(BrokerFilePermission::ReadWriteCreateRecursive(
        path.AsEndingWithSeparator().value()));
  };
  auto add_file = [&permissions](const std::string& file) {
    base::FilePath path = NormalizePath(file);
    if (path.empty()) {
      return;
    }
    permissions.push_back(BrokerFilePermission::ReadOnly(path.value()));
  };
  // The loader canonicalizes paths with realpath(), which readlink()s every
  // component and gives up on any error other than EINVAL. readlink() is
  // brokered and needs read access to the exact path, so grant each ancestor
  // directory of |file|: readlink() on a directory only reports EINVAL, and
  // the grant otherwise just lets the directory be opened for listing.
  auto add_ancestor_dirs = [&permissions](const std::string& file) {
    base::FilePath path = NormalizePath(file);
    if (path.empty()) {
      return;
    }
    for (base::FilePath dir = path.DirName(); dir.value() != "/";
         dir = dir.DirName()) {
      permissions.push_back(BrokerFilePermission::ReadOnly(dir.value()));
    }
  };

  // The loader resolves the active-runtime manifest (possibly through a
  // symlink) before dlopen()ing the runtime it names; grant the manifest, its
  // canonical location, and the runtime .so's directory (helper libraries).
  // realpath() also walks the ancestors of each of these.
  if (!manifest_path.empty()) {
    add_file(manifest_path);
    add_ancestor_dirs(manifest_path);
    base::FilePath canonical = CanonicalizeManifestPath(manifest_path);
    add_file(canonical.value());
    add_dir(canonical.DirName().value());
    add_ancestor_dirs(base::MakeAbsoluteFilePath(canonical).value());
  }
  if (!runtime_library_path.empty()) {
    add_dir(base::FilePath(runtime_library_path).DirName().value());
    add_ancestor_dirs(runtime_library_path);
  }

  std::string home = GetEnv("HOME");
  std::string config_home = GetEnv("XDG_CONFIG_HOME");
  if (config_home.empty() && !home.empty()) {
    config_home = home + "/.config";
  }
  for (const std::string& dir : GetManifestSearchDirs()) {
    add_dir(dir + "/openxr");
  }
  add_dir("/usr/share/openxr");
  add_dir("/usr/local/share/openxr");

  // SteamVR only: openvrpaths.vrpath locates the SteamVR install and log
  // directory (which varies across Steam packages, e.g. ~/.local/share/Steam
  // vs Ubuntu/Debian's ~/.steam/debian-installation).
  if (runtime_id == XrRuntimeId::kSteamVr) {
    auto steamvr_permissions = GetSteamVrFilePermissions(
        base::FilePath(config_home), base::FilePath(home),
        base::FilePath(GetEnv("VR_LOG_PATH")),
        base::FilePath(GetEnv("VR_PATHREG_OVERRIDE")));
    permissions.insert(permissions.end(), steamvr_permissions.begin(),
                       steamvr_permissions.end());
  }

  // Mesa on-disk shader caches; the driver creates and rewrites entries.
  std::string cache_home = GetEnv("XDG_CACHE_HOME");
  if (cache_home.empty() && !home.empty()) {
    cache_home = home + "/.cache";
  }
  if (!cache_home.empty()) {
    add_dir_rw(cache_home + "/mesa_shader_cache");
    add_dir_rw(cache_home + "/mesa_shader_cache_db");
    add_dir_rw(cache_home + "/radv_builtin_shaders");
  }

  // POSIX shared memory: like the GPU process, only objects this process
  // creates itself (O_CREAT | O_EXCL), so pre-existing ones belonging to other
  // processes cannot be opened. SteamVR's IPC cannot work that way: vrserver
  // creates shared objects with per-instance names (u<uid>-Shm_<id>) outside
  // the sandbox that vrclient opens O_RDWR by name, and its named IPC object
  // (u<uid>-ValveIPCSharedObj-SteamVR) is opened O_RDWR | O_CREAT by whichever
  // side comes first, so that runtime alone gets read/write/create access.
  if (runtime_id == XrRuntimeId::kSteamVr) {
    add_dir_rw("/dev/shm");
  } else {
    permissions.push_back(
        BrokerFilePermission::ReadWriteCreateTemporaryRecursive("/dev/shm/"));
  }

  // PCI ID database consulted by Mesa while enumerating devices; the second
  // location is used by AMD's packaged driver stacks.
  add_dir("/usr/share/libdrm");
  add_dir("/opt/amdgpu/share/libdrm");

  // PrewarmGraphicsLibraries() has already made the whole closure resident, so
  // this is only a fall-back for a skipped pre-warm: name the individual
  // libraries rather than granting recursive read over the library tree.
  for (const char* soname : kRuntimeLoadedSonames) {
    for (const char* dir : kLibrarySearchDirs) {
      std::string path = base::StringPrintf("%s/%s", dir, soname);
      if (access(path.c_str(), R_OK) == 0) {
        permissions.push_back(BrokerFilePermission::ReadOnly(path));
      }
    }
  }

  // Vulkan ICD and implicit-layer manifests describing the installed driver.
  add_dir("/usr/share/vulkan");
  add_dir("/etc/vulkan");
#if defined(ARCH_CPU_X86_64) || defined(ARCH_CPU_ARM64)
  if (access(kFlatpakGlExtensionDir, R_OK) == 0) {
    add_dir(kFlatpakGlExtensionDir);
    add_ancestor_dirs(std::string(kFlatpakGlExtensionDir) + "/vulkan");
  }
#endif

  auto nixos_permissions =
      GetNixOsDriverFilePermissions(base::FilePath(kNixOsDriverDir));
  permissions.insert(permissions.end(), nixos_permissions.begin(),
                     nixos_permissions.end());

  // The runtime creates its own Vulkan instance here, so it needs the same GPU
  // access the GPU process has: the DRM nodes (read-write) plus the sysfs
  // entries the driver reads while enumerating physical devices.
  permissions.push_back(BrokerFilePermission::ReadOnly("/dev/dri"));
  for (int i = 0; i < 8; ++i) {
    permissions.push_back(BrokerFilePermission::ReadWrite(
        base::StringPrintf("/dev/dri/renderD%d", 128 + i)));
    permissions.push_back(BrokerFilePermission::ReadWrite(
        base::StringPrintf("/dev/dri/card%d", i)));
  }
  add_dir("/sys/dev/char");
  add_dir("/sys/class/drm");
  add_dir("/sys/devices");
  add_dir("/sys/bus/pci/devices");

  auto nvidia_permissions = GetNvidiaDriverFilePermissions();
  permissions.insert(permissions.end(), nvidia_permissions.begin(),
                     nvidia_permissions.end());

  AddRuntimeSocketPermissions(permissions);

  return permissions;
}

// dlopen()s the runtime and driver libraries with RTLD_NOW so their DT_NEEDED
// closure maps in while the filesystem is reachable. MUST run AFTER
// StartBrokerProcess(), which forks and needs a single-threaded process.
void PrewarmGraphicsLibraries(const std::string& runtime_library_path) {
  constexpr int kFlags = RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE;
  for (const char* soname : kRuntimeLoadedSonames) {
    // Best-effort: a driver for another vendor simply isn't present.
    dlopen(soname, kFlags);
  }
  // Loading the runtime library maps in its whole closure (libvulkan, libGLX,
  // libX11, ...) so the OpenXR loader reuses the resident copy post-seal.
  if (!runtime_library_path.empty()) {
    dlopen(runtime_library_path.c_str(), kFlags);
  }
}

// Load dependencies from /nix/store before enabling seccomp.
void PrewarmNixOsDriverLibraries() {
  if (!base::DirectoryExists(base::FilePath(kNixOsDriverDir))) {
    return;
  }
  constexpr int kFlags = RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE;
  for (const char* soname : kRuntimeLoadedSonames) {
    if (!dlopen(soname, kFlags | RTLD_NOLOAD)) {
      dlopen(base::StringPrintf("%s/lib/%s", kNixOsDriverDir, soname).c_str(),
             kFlags);
    }
  }
}

void AddAncestorDirs(const base::FilePath& path,
                     std::vector<BrokerFilePermission>& permissions) {
  for (base::FilePath dir = path.DirName(); dir.value() != "/";
       dir = dir.DirName()) {
    permissions.push_back(BrokerFilePermission::ReadOnly(dir.value()));
  }
}

void AddReadOnlyDirWithListing(const base::FilePath& dir,
                               std::vector<BrokerFilePermission>& permissions) {
  base::FilePath normalized = NormalizePath(dir.value());
  if (normalized.empty()) {
    return;
  }
  // Exact directory path allows opendir()/stat(); trailing slash allows files
  // inside it.
  permissions.push_back(BrokerFilePermission::ReadOnly(normalized.value()));
  permissions.push_back(BrokerFilePermission::ReadOnlyRecursive(
      normalized.AsEndingWithSeparator().value()));
}

void AddResolvedReadOnlyFile(const base::FilePath& file,
                             std::vector<BrokerFilePermission>& permissions) {
  base::FilePath normalized = NormalizePath(file.value());
  if (normalized.empty()) {
    return;
  }
  permissions.push_back(BrokerFilePermission::ReadOnly(normalized.value()));
  AddAncestorDirs(normalized, permissions);
  base::FilePath resolved = base::MakeAbsoluteFilePath(normalized);
  if (!resolved.empty() && resolved != normalized) {
    permissions.push_back(BrokerFilePermission::ReadOnly(resolved.value()));
    AddAncestorDirs(resolved, permissions);
  }
}

std::vector<base::FilePath> GetNvidiaManifestDirs() {
  std::vector<base::FilePath> dirs;
  for (const char* dir : kNvidiaManifestDirs) {
    dirs.emplace_back(dir);
  }
  for (const char* env_var :
       {"__EGL_VENDOR_LIBRARY_DIRS", "__EGL_EXTERNAL_PLATFORM_CONFIG_DIRS"}) {
    for (const auto& dir :
         base::SplitString(GetEnv(env_var), ":", base::TRIM_WHITESPACE,
                           base::SPLIT_WANT_NONEMPTY)) {
      base::FilePath normalized = NormalizePath(dir);
      if (!normalized.empty()) {
        dirs.push_back(normalized);
      }
    }
  }
  return dirs;
}

std::vector<base::FilePath> GetGbmBackendDirs() {
  std::vector<base::FilePath> dirs;
  std::string env_dirs = GetEnv("GBM_BACKENDS_PATH");
  for (const auto& dir : base::SplitString(env_dirs, ":", base::TRIM_WHITESPACE,
                                           base::SPLIT_WANT_NONEMPTY)) {
    base::FilePath normalized = NormalizePath(dir);
    if (!normalized.empty()) {
      dirs.push_back(normalized);
    }
  }
  for (const char* lib_dir : kLibrarySearchDirs) {
    dirs.push_back(base::FilePath(lib_dir).Append("gbm"));
  }
  return dirs;
}

std::vector<std::string> ParseOpenVrLogDirs(std::string_view json) {
  std::vector<std::string> dirs;
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!root) {
    return dirs;
  }
  const base::ListValue* logs = root->FindList("log");
  if (!logs) {
    return dirs;
  }
  for (const base::Value& entry : *logs) {
    if (std::optional<std::string_view> path = entry.GetIfStr();
        path && !path->empty()) {
      dirs.emplace_back(*path);
    }
  }
  return dirs;
}

std::optional<std::string> ParseIcdLibraryPath(std::string_view json) {
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!root) {
    return std::nullopt;
  }
  const base::DictValue* icd = root->FindDict("ICD");
  if (!icd) {
    return std::nullopt;
  }
  const std::string* library_path = icd->FindString("library_path");
  if (!library_path || library_path->empty()) {
    return std::nullopt;
  }
  return *library_path;
}

std::optional<std::string> ExtractNvidiaDriverVersion(
    const base::FilePath& library_path) {
  constexpr std::string_view kPrefix = "libGLX_nvidia.so.";
  std::string basename = library_path.BaseName().value();
  if (!base::StartsWith(basename, kPrefix)) {
    return std::nullopt;
  }
  std::string_view suffix = std::string_view(basename).substr(kPrefix.size());
  // ABI symlinks end in ".0"; real driver builds have a dotted version string
  // (e.g. "615.78.08" or "565.77").
  if (suffix.empty() || suffix.find('.') == std::string_view::npos) {
    return std::nullopt;
  }
  return std::string(suffix);
}

// Collects NVIDIA library_path entries from JSON manifests in |manifest_dirs|.
std::vector<std::string> CollectNvidiaManifestLibraries(
    const std::vector<base::FilePath>& manifest_dirs) {
  std::vector<std::string> libraries;
  std::set<std::string> seen;
  for (const base::FilePath& dir : manifest_dirs) {
    if (!base::DirectoryExists(dir)) {
      continue;
    }
    base::FileEnumerator files(dir, /*recursive=*/false,
                               base::FileEnumerator::FILES, "*.json");
    for (base::FilePath file = files.Next(); !file.empty();
         file = files.Next()) {
      std::string contents;
      if (!base::ReadFileToString(file, &contents)) {
        continue;
      }
      std::optional<std::string> library_path = ParseIcdLibraryPath(contents);
      if (!library_path) {
        continue;
      }
      if (base::ToLowerASCII(*library_path).find("nvidia") ==
          std::string::npos) {
        continue;
      }
      std::string resolved_lib = *library_path;
      if (resolved_lib.find('/') != std::string::npos &&
          !base::FilePath(resolved_lib).IsAbsolute()) {
        base::FilePath abs = base::MakeAbsoluteFilePath(
            file.DirName().Append(base::FilePath(resolved_lib)));
        if (!abs.empty()) {
          resolved_lib = abs.value();
        }
      }
      if (seen.insert(resolved_lib).second) {
        libraries.push_back(std::move(resolved_lib));
      }
    }
  }
  return libraries;
}

void PrewarmNvidiaLibraries() {
  constexpr int kFlags = RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE;
  const bool has_nixos_dir =
      base::DirectoryExists(base::FilePath(kNixOsDriverDir));
  void* glx_nvidia = dlopen("libGLX_nvidia.so.0", kFlags | RTLD_NOLOAD);
  if (!glx_nvidia && has_nixos_dir) {
    glx_nvidia =
        dlopen(base::StringPrintf("%s/lib/libGLX_nvidia.so.0", kNixOsDriverDir)
                   .c_str(),
               kFlags | RTLD_NOLOAD);
  }
  if (!glx_nvidia && access("/dev/nvidiactl", F_OK) != 0) {
    return;
  }

  auto prewarm_soname = [has_nixos_dir](const std::string& lib) -> void* {
    if (void* handle = dlopen(lib.c_str(), kFlags)) {
      return handle;
    }
    if (has_nixos_dir && lib.find('/') == std::string::npos) {
      return dlopen(
          base::StringPrintf("%s/lib/%s", kNixOsDriverDir, lib.c_str()).c_str(),
          kFlags);
    }
    return nullptr;
  };

  for (const char* soname : kNvidiaRuntimeLoadedSonames) {
    prewarm_soname(soname);
  }

  std::vector<base::FilePath> manifest_dirs = GetNvidiaManifestDirs();
  manifest_dirs.emplace_back("/usr/share/vulkan/icd.d");
  manifest_dirs.emplace_back("/etc/vulkan/icd.d");
  for (const std::string& lib : CollectNvidiaManifestLibraries(manifest_dirs)) {
    void* handle = prewarm_soname(lib);
    if (!glx_nvidia && handle &&
        lib.find("libGLX_nvidia.so.") != std::string::npos) {
      glx_nvidia = handle;
    }
  }
  if (!glx_nvidia) {
    glx_nvidia = dlopen("libGLX_nvidia.so.0", kFlags | RTLD_NOLOAD);
  }

  for (const base::FilePath& gbm_dir : GetGbmBackendDirs()) {
    base::FilePath backend = gbm_dir.Append("nvidia-drm_gbm.so");
    if (access(backend.value().c_str(), R_OK) == 0) {
      dlopen(backend.value().c_str(), kFlags);
    }
  }

  // Pre-load NVIDIA's version-suffixed helper libraries (such as the SPIR-V
  // compiler and ray-tracing core) from the same directory as the resolved
  // libGLX_nvidia.so.<version>.
  if (glx_nvidia) {
    void* sym = dlsym(glx_nvidia, "vk_icdGetInstanceProcAddr");
    Dl_info info;
    if (sym && dladdr(sym, &info) && info.dli_fname) {
      base::FilePath real_path =
          base::MakeAbsoluteFilePath(base::FilePath(info.dli_fname));
      if (std::optional<std::string> version =
              ExtractNvidiaDriverVersion(real_path)) {
        const base::FilePath driver_dir = real_path.DirName();
        for (const char* prefix : kNvidiaVersionedLibraryPrefixes) {
          std::string soname = std::string(prefix) + *version;
          if (!dlopen(soname.c_str(), kFlags)) {
            dlopen(driver_dir.Append(soname).value().c_str(), kFlags);
          }
        }
      }
    }
  }
}

}  // namespace

std::optional<std::string> ParseIcdLibraryPathForTesting(
    std::string_view json) {
  return ParseIcdLibraryPath(json);
}

std::optional<std::string> ExtractNvidiaDriverVersionForTesting(
    const base::FilePath& library_path) {
  return ExtractNvidiaDriverVersion(library_path);
}

std::vector<BrokerFilePermission> GetNixOsDriverFilePermissions(
    const base::FilePath& driver_dir) {
  std::vector<BrokerFilePermission> permissions;
  if (!driver_dir.IsAbsolute() || driver_dir.ReferencesParent() ||
      !base::DirectoryExists(driver_dir)) {
    return permissions;
  }

  // ICDs can name /nix/store libraries directly.
  std::set<base::FilePath> directories{driver_dir};
  base::FilePath resolved_profile = base::MakeAbsoluteFilePath(driver_dir);
  if (!resolved_profile.empty()) {
    directories.insert(resolved_profile);
  }
  base::FileEnumerator files(
      driver_dir, true, base::FileEnumerator::FILES,
      base::FilePath::StringType(),
      base::FileEnumerator::FolderSearchPolicy::ALL,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    base::FilePath resolved = base::MakeAbsoluteFilePath(file);
    if (resolved.empty()) {
      LOG(ERROR) << "Cannot resolve graphics driver file: " << file;
      continue;
    }
    directories.insert(resolved.DirName());
  }
  if (files.GetError() != base::File::FILE_OK) {
    LOG(ERROR) << "Cannot enumerate graphics driver profile: " << driver_dir
               << ": " << base::File::ErrorToString(files.GetError());
  }
  std::set<base::FilePath> ancestors;
  for (const auto& dir : directories) {
    permissions.push_back(BrokerFilePermission::ReadOnlyRecursive(
        dir.AsEndingWithSeparator().value()));
    for (base::FilePath parent = dir; parent.value() != "/";
         parent = parent.DirName()) {
      ancestors.insert(parent);
    }
  }
  for (const auto& dir : ancestors) {
    permissions.push_back(BrokerFilePermission::ReadOnly(dir.value()));
  }
  return permissions;
}

std::vector<BrokerFilePermission> GetNvidiaDriverFilePermissions(
    const std::vector<base::FilePath>& manifest_dirs,
    const std::vector<base::FilePath>& gbm_dirs) {
  // SteamVR lists DRM devices when it cannot match a GPU by UUID. NVIDIA's
  // Vulkan ICD also checks kernel module initstate, driver params, and
  // /dev/nvidia0..9 (matching gpu_pre_sandbox_hook_linux.cc).
  std::vector<BrokerFilePermission> permissions{
      BrokerFilePermission::ReadOnly("/sys/class/drm"),
      BrokerFilePermission::ReadOnly("/sys/module/nvidia/initstate"),
      BrokerFilePermission::ReadOnly("/sys/module/nvidia_modeset/initstate"),
      BrokerFilePermission::ReadOnly("/proc/driver/nvidia/params"),
      BrokerFilePermission::ReadWrite("/dev/nvidiactl"),
      BrokerFilePermission::ReadWrite("/dev/nvidia-modeset"),
  };
  for (int i = 0; i < 10; ++i) {
    permissions.push_back(BrokerFilePermission::ReadWrite(
        base::StringPrintf("/dev/nvidia%d", i)));
  }

  // Headless NVIDIA Vulkan initialization goes through libglvnd EGL and
  // egl-external-platform manifests.
  for (const base::FilePath& dir : manifest_dirs) {
    AddReadOnlyDirWithListing(dir, permissions);
  }
  for (const std::string& lib : CollectNvidiaManifestLibraries(manifest_dirs)) {
    AddResolvedReadOnlyFile(base::FilePath(lib), permissions);
  }

  // libgbm loads nvidia-drm_gbm.so from the distro's GBM backend directory,
  // where it is typically a symlink to libnvidia-allocator.so.<version>.
  for (const base::FilePath& gbm_dir : gbm_dirs) {
    base::FilePath normalized = NormalizePath(gbm_dir.value());
    if (normalized.empty() || !base::DirectoryExists(normalized)) {
      continue;
    }
    AddReadOnlyDirWithListing(normalized, permissions);
    base::FilePath backend = normalized.Append("nvidia-drm_gbm.so");
    if (access(backend.value().c_str(), R_OK) == 0) {
      AddResolvedReadOnlyFile(backend, permissions);
    }
  }

  return permissions;
}

std::vector<BrokerFilePermission> GetNvidiaDriverFilePermissions() {
  std::vector<BrokerFilePermission> permissions =
      GetNvidiaDriverFilePermissions(GetNvidiaManifestDirs(),
                                     GetGbmBackendDirs());
  // Also allow any absolute NVIDIA library_path declared in Vulkan ICD JSONs
  // (e.g. Debian alternatives or custom installs); the manifest directories
  // themselves are already allowed by GetOpenXrFilePermissions().
  for (const std::string& lib : CollectNvidiaManifestLibraries(
           {base::FilePath("/usr/share/vulkan/icd.d"),
            base::FilePath("/etc/vulkan/icd.d")})) {
    AddResolvedReadOnlyFile(base::FilePath(lib), permissions);
  }
  return permissions;
}

std::vector<BrokerFilePermission> GetSteamVrFilePermissions(
    const base::FilePath& config_home,
    const base::FilePath& home,
    const base::FilePath& vr_log_path,
    const base::FilePath& vr_pathreg_override) {
  std::vector<BrokerFilePermission> permissions;
  const base::FilePath config_path = NormalizePath(config_home.value());
  const base::FilePath home_path = NormalizePath(home.value());
  std::set<std::string> granted_log_dirs;

  // Read openvrpaths.vrpath (or $VR_PATHREG_OVERRIDE) so packaged Steam
  // installs (e.g. ~/.steam/debian-installation/logs, Flatpak, or custom
  // libraries) get their configured log directory.
  base::FilePath vrpath_file;
  if (!vr_pathreg_override.empty()) {
    if (vr_pathreg_override.IsAbsolute() &&
        !vr_pathreg_override.ReferencesParent()) {
      vrpath_file = NormalizePath(vr_pathreg_override.value());
    }
  } else if (!config_path.empty()) {
    vrpath_file = config_path.Append("openvr/openvrpaths.vrpath");
  }

  // Reject log paths equal to or an ancestor of sensitive directories or the
  // path registry file (both lexical and symlink-resolved, e.g. /home ->
  // /var/home), so a crafted entry cannot widen the sandbox or make
  // openvrpaths.vrpath writable.
  std::vector<base::FilePath> protected_paths;
  auto add_protected = [&protected_paths](const base::FilePath& path) {
    if (path.empty()) {
      return;
    }
    protected_paths.push_back(path);
    base::FilePath resolved = base::MakeAbsoluteFilePath(path);
    if (!resolved.empty() && resolved != path) {
      protected_paths.push_back(std::move(resolved));
    }
  };
  add_protected(home_path);
  add_protected(config_path);
  if (!config_path.empty()) {
    add_protected(config_path.Append("openvr"));
  }
  if (!vrpath_file.empty()) {
    add_protected(vrpath_file);
    add_protected(vrpath_file.DirName());
  }

  auto is_too_broad = [&protected_paths](const base::FilePath& path) {
    if (path.empty() || path.value() == "/") {
      return true;
    }
    for (const base::FilePath& protected_path : protected_paths) {
      if (path == protected_path || path.IsParent(protected_path)) {
        return true;
      }
    }
    return false;
  };

  auto grant_log_dir = [&](const base::FilePath& dir) {
    if (dir.empty() || !dir.IsAbsolute() || dir.ReferencesParent()) {
      return;
    }
    base::FilePath normalized = NormalizePath(dir.value());
    base::FilePath resolved = base::MakeAbsoluteFilePath(normalized);
    if (is_too_broad(normalized) ||
        (!resolved.empty() && is_too_broad(resolved))) {
      return;
    }
    if (base::PathExists(normalized) && !base::DirectoryExists(normalized)) {
      return;
    }
    auto add_rw = [&](const base::FilePath& path) {
      if (!granted_log_dirs.insert(path.value()).second) {
        return;
      }
      permissions.push_back(BrokerFilePermission::ReadOnly(path.value()));
      permissions.push_back(BrokerFilePermission::ReadWriteCreateRecursive(
          path.AsEndingWithSeparator().value()));
    };
    add_rw(normalized);
    if (!resolved.empty() && resolved != normalized) {
      add_rw(resolved);
    }
  };

  if (!config_path.empty()) {
    AddReadOnlyDirWithListing(config_path.Append("openvr"), permissions);
    grant_log_dir(config_path.Append("openvr/logs"));
  }
  if (!home_path.empty()) {
    grant_log_dir(home_path.Append(".local/share/Steam/logs"));
  }

  if (!vrpath_file.empty()) {
    AddResolvedReadOnlyFile(vrpath_file, permissions);
    std::string contents;
    if (base::ReadFileToString(vrpath_file, &contents)) {
      for (const std::string& log_dir : ParseOpenVrLogDirs(contents)) {
        grant_log_dir(base::FilePath(log_dir));
      }
    }
  }

  if (!vr_log_path.empty()) {
    grant_log_dir(vr_log_path);
  }

  return permissions;
}

std::optional<XrRuntimeManifest> ParseXrRuntimeManifest(std::string_view json) {
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!root) {
    return std::nullopt;
  }
  const base::DictValue* runtime = root->FindDict("runtime");
  if (!runtime) {
    return std::nullopt;
  }
  const std::string* library_path = runtime->FindString("library_path");
  if (!library_path || library_path->empty()) {
    return std::nullopt;
  }
  XrRuntimeManifest manifest;
  manifest.library_path = *library_path;
  manifest.runtime_id =
      runtime->FindBool("VALVE_runtime_is_steamvr").value_or(false)
          ? XrRuntimeId::kSteamVr
          : XrRuntimeId::kOther;
  return manifest;
}

bool AliasRuntimeLibraryForLoader(const std::string& manifest_path,
                                  const std::string& library_path) {
  if (library_path.find('/') == std::string::npos ||
      base::FilePath(library_path).IsAbsolute()) {
    return false;
  }
  base::FilePath manifest_file =
      base::MakeAbsoluteFilePath(base::FilePath(manifest_path));
  if (manifest_file.empty()) {
    return false;
  }
  std::string name = manifest_file.DirName().value() + "/" + library_path;
  // glibc matches the file by device and inode, then remembers this name.
  // RTLD_NOLOAD prevents loading a new library.
  return dlopen(name.c_str(),
                RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE | RTLD_NOLOAD);
}

bool XrPreSandboxHook(sandbox::policy::SandboxLinux::Options options) {
  // Resolve the manifest ($XR_RUNTIME_JSON or the XDG/etc search) and the
  // runtime library it names before the broker forks (plain file reads, no
  // threads); the library is dlopen()ed afterwards.
  const std::string manifest_path = FindActiveRuntimeManifest();
  const std::optional<XrRuntimeManifest> manifest =
      ReadRuntimeManifest(manifest_path);
  const std::string runtime_library_path =
      manifest ? GetRuntimeLibraryPath(manifest_path, manifest->library_path)
               : std::string();

  auto* instance = sandbox::policy::SandboxLinux::GetInstance();
  instance->StartBrokerProcess(
      MakeBrokerCommandSet({
          sandbox::syscall_broker::COMMAND_ACCESS,
          sandbox::syscall_broker::COMMAND_BIND,
          sandbox::syscall_broker::COMMAND_CONNECT,
          sandbox::syscall_broker::COMMAND_OPEN,
          sandbox::syscall_broker::COMMAND_READLINK,
          sandbox::syscall_broker::COMMAND_STAT,
      }),
      GetOpenXrFilePermissions(
          manifest_path, runtime_library_path,
          manifest ? manifest->runtime_id : XrRuntimeId::kOther),
      options);

  // Pre-warm the runtime + graphics driver closure now that the broker has
  // forked, so the recursive system-library grants are unnecessary.
  PrewarmGraphicsLibraries(runtime_library_path);
  PrewarmNixOsDriverLibraries();
  PrewarmNvidiaLibraries();
  if (manifest) {
    AliasRuntimeLibraryForLoader(manifest_path, manifest->library_path);
  }

  // Intentionally no EngageNamespaceSandboxIfPossible(): its network namespace
  // breaks the runtime's connect() to the compositor's host AF_UNIX socket.
  // The process is still confined by XrProcessPolicy and the file broker.

  return true;
}

}  // namespace vr
