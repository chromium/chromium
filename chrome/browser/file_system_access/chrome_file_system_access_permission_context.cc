// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/base_paths.h"
#include "base/check_op.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/function_ref.h"
#include "base/json/values_util.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/file_system_access/file_system_access_features.h"
#include "chrome/browser/file_system_access/file_system_access_permission_request_manager.h"
#include "chrome/browser/permissions/one_time_permissions_tracker_factory.h"
#include "chrome/browser/permissions/one_time_permissions_tracker_observer.h"
#include "chrome/browser/permissions/permission_decision_auto_blocker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/file_system_access/file_system_access_dialogs.h"
#include "chrome/browser/ui/file_system_access/file_system_access_restricted_directory_dialog.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/pdf/common/pdf_util.h"
#include "components/permissions/features.h"
#include "components/permissions/object_permission_context_base.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_uma_util.h"
#include "components/permissions/permission_util.h"
#include "components/safe_browsing/buildflags.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/disallow_activation_reason.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_manager.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/display/types/display_constants.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/apk_info.h"
#include "base/android/content_uri_utils.h"
#include "base/strings/string_util.h"
#include "chrome/browser/glic/host/guest_util.h"  // nogncheck
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#else
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/file_system_access/file_system_access_page_action_controller.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"  // nogncheck
#include "chrome/browser/web_applications/web_app_install_manager.h"
#include "chrome/browser/web_applications/web_app_install_manager_observer.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "components/tabs/public/tab_interface.h"
#if BUILDFLAG(ENABLE_PLATFORM_APPS)
#include "extensions/browser/extension_registry.h"  // nogncheck
#include "extensions/common/extension.h"
#endif  // BUILDFLAG(ENABLE_PLATFORM_APPS)
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/storage_partition.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
#include "chrome/browser/safe_browsing/download_protection/download_protection_service.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#endif

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/download_protection/download_protection_util.h"
#include "chrome/browser/ui/file_system_access/file_system_access_dangerous_file_dialog.h"
#include "components/safe_browsing/content/common/file_type_policies/file_type_policies.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace {

#if BUILDFLAG(IS_CHROMEOS)
base::FilePath GetExternalPath(Profile* profile,
                               storage::FileSystemContext* file_system_context,
                               storage::ExternalMountPoints* mount_points,
                               const base::FilePath& virtual_path) {
  std::string ignored_mount_name;
  storage::FileSystemMountOption ignored_mount_option;
  base::FilePath physical_path;
  if (!mount_points || !mount_points->CrackVirtualPath(
                           virtual_path, &ignored_mount_name, nullptr, nullptr,
                           &physical_path, &ignored_mount_option)) {
    return base::FilePath();
  }

  base::FilePath resolved_path = physical_path;
  if (file_system_context && profile) {
    GURL external_gurl;
    if (file_manager::util::ConvertAbsoluteFilePathToFileSystemUrl(
            profile, physical_path, file_manager::util::GetFileManagerURL(),
            &external_gurl)) {
      storage::FileSystemURL external_cracked_url =
          file_system_context->CrackURLInFirstPartyContext(external_gurl);
      if (external_cracked_url.is_valid()) {
        base::FilePath fusebox_path =
            fusebox::Server::SubstituteFuseboxFilePath(external_cracked_url);
        if (!fusebox_path.empty()) {
          resolved_path = std::move(fusebox_path);
        }
      }
    }
  }
  return resolved_path;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

using FileRequestData =
    FileSystemAccessPermissionRequestManager::FileRequestData;
using RequestAccess = FileSystemAccessPermissionRequestManager::Access;
using HandleType = content::FileSystemAccessPermissionContext::HandleType;
using AccessTrigger = content::FileSystemAccessPermissionContext::AccessTrigger;
using PersistedGrantStatus =
    ChromeFileSystemAccessPermissionContext::PersistedGrantStatus;
using GrantType = ChromeFileSystemAccessPermissionContext::GrantType;
using blink::mojom::PermissionStatus;
using permissions::PermissionAction;

// This long after the last top-level tab or window for an origin is closed (or
// is navigated to another origin), all the permissions for that origin will be
// revoked.
constexpr base::TimeDelta kPermissionRevocationTimeout = base::Seconds(5);

// Dictionary keys for the FILE_SYSTEM_ACCESS_CHOOSER_DATA setting.
// `kPermissionPathKey[] = "path"` is defined in the header file.
const char kPermissionDisplayNameKey[] = "display-name";
const char kPermissionIsDirectoryKey[] = "is-directory";
const char kPermissionWritableKey[] = "writable";
const char kPermissionReadableKey[] = "readable";
const char kDeprecatedPermissionLastUsedTimeKey[] = "time";

// Dictionary keys for the FILE_SYSTEM_LAST_PICKED_DIRECTORY website setting.
// Schema (per origin):
// {
//  ...
//   {
//     "default-id" : { "path" : <path> , "path-type" : <type>}
//     "custom-id-fruit" : { "path" : <path> , "path-type" : <type> }
//     "custom-id-flower" : { "path" : <path> , "path-type" : <type> }
//     ...
//   }
//  ...
// }
const char kDefaultLastPickedDirectoryKey[] = "default-id";
const char kCustomLastPickedDirectoryKey[] = "custom-id";
const char kPathKey[] = "path";
const char kDisplayNameKey[] = "display-name";
const char kPathTypeKey[] = "path-type";
const char kTimestampKey[] = "timestamp";

constexpr char kDefaultNotAllowedMessage[] =
    "Showing a file picker is not allowed.";

void ShowFileSystemAccessRestrictedDirectoryDialogOnUIThread(
    content::GlobalRenderFrameHostId frame_id,
    const url::Origin& origin,
    HandleType handle_type,
    bool allow_retry,
    base::OnceCallback<
        void(ChromeFileSystemAccessPermissionContext::SensitiveEntryResult)>
        callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
  if (!rfh || !rfh->IsActive()) {
    // Requested from a no longer valid RenderFrameHost.
    std::move(callback).Run(
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    // Requested from a worker, or a no longer existing tab.
    std::move(callback).Run(
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
    return;
  }

  ShowFileSystemAccessRestrictedDirectoryDialog(
      origin, handle_type, allow_retry, std::move(callback), web_contents);
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
void ShowFileSystemAccessDangerousFileDialogOnUIThread(
    content::GlobalRenderFrameHostId frame_id,
    const url::Origin& origin,
    const content::PathInfo& path_info,
    base::OnceCallback<
        void(ChromeFileSystemAccessPermissionContext::SensitiveEntryResult)>
        callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
  if (!rfh || !rfh->IsActive()) {
    // Requested from a no longer valid RenderFrameHost.
    std::move(callback).Run(
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    // Requested from a worker, or a no longer existing tab.
    std::move(callback).Run(
        ChromeFileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
    return;
  }

  ShowFileSystemAccessDangerousFileDialog(origin, path_info,
                                          std::move(callback), web_contents);
}
#endif

#if BUILDFLAG(IS_WIN)
bool ContainsInvalidDNSCharacter(base::FilePath::StringType hostname) {
  for (base::FilePath::CharType c : hostname) {
    if (!((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
          (c >= L'0' && c <= L'9') || (c == L'.') || (c == L'-') ||
          (c == L'_'))) {
      return true;
    }
  }
  return false;
}

bool IsLocalUNCServer(base::FilePath::StringViewType server) {
  if (server.size() > 1 && server.back() == FILE_PATH_LITERAL('.')) {
    server.remove_suffix(1);
  }
  static constexpr base::FilePath::StringViewType kLocalServers[] = {
      FILE_PATH_LITERAL("localhost"),
      FILE_PATH_LITERAL("wsl.localhost"),
      // Hypervisor host-share redirectors (Parallels, VMware, VirtualBox).
      FILE_PATH_LITERAL("mac"),
      FILE_PATH_LITERAL("psf"),
      FILE_PATH_LITERAL("vmware-host"),
      FILE_PATH_LITERAL(".host"),
      FILE_PATH_LITERAL("vboxsvr"),
      FILE_PATH_LITERAL("vboxsrv"),
      // Remote desktop client-drive redirectors (RDP/Horizon, Citrix HDX).
      FILE_PATH_LITERAL("tsclient"),
      FILE_PATH_LITERAL("client"),
  };
  for (const auto& candidate : kLocalServers) {
    if (base::FilePath::CompareEqualIgnoreCase(server, candidate)) {
      return true;
    }
  }
  return false;
}

// Returns true if the path is a Universal Naming Convention (UNC) path pointing
// to a local system path, device namespace, WSL loopback redirector,
// hypervisor host-share namespace, or remote-session client drive redirector.
bool MaybeIsLocalUNCPath(const base::FilePath& path) {
  if (!path.IsNetwork()) {
    return false;
  }

  const std::vector<base::FilePath::StringType> components =
      path.GetComponents();

  // Check for server name that could represent a local or host system. We only
  // check for a very short list, as it is impossible to cover all different
  // variants on Windows.
  if (components.size() >= 2 &&
      (IsLocalUNCServer(components[1]) ||
       components[1] == FILE_PATH_LITERAL("127.0.0.1") ||
       components[1] == FILE_PATH_LITERAL(".") ||
       components[1] == FILE_PATH_LITERAL("?") ||
       ContainsInvalidDNSCharacter(components[1]))) {
    return true;
  }

  // Check *admin* shares only (drive admin like "C$" and named admin).
  // Note: the share component is typically components[2], but we scan all
  // components defensively in case the structure changes.
  for (size_t i = 2; i < components.size(); ++i) {
    const auto& component = components[i];

    // component ends with "$"
    if (!component.empty() && component.back() == L'$') {
      // Drive admin share: "C$".."Z$" (case-insensitive on the letter).
      if (component.size() == 2 &&
          ((component[0] >= L'A' && component[0] <= L'Z') ||
           (component[0] >= L'a' && component[0] <= L'z'))) {
        return true;
      }

      // Named admin shares: "ADMIN$", "IPC$", "PRINT$", and "FAX$"
      if (base::FilePath::CompareEqualIgnoreCase(component,
                                                 FILE_PATH_LITERAL("ADMIN$")) ||
          base::FilePath::CompareEqualIgnoreCase(component,
                                                 FILE_PATH_LITERAL("IPC$")) ||
          base::FilePath::CompareEqualIgnoreCase(component,
                                                 FILE_PATH_LITERAL("PRINT$")) ||
          base::FilePath::CompareEqualIgnoreCase(component,
                                                 FILE_PATH_LITERAL("FAX$"))) {
        return true;
      }

      // Otherwise, it is just a hidden share (e.g. "Share$")—do not block.
    }
  }

  return false;
}

// Kill switch for the WSL home exemption below, see crbug.com/573422635.
BASE_FEATURE(kFileSystemAccessAllowWslHomeSubfolders,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Returns true if `path` is inside a home directory of a WSL distribution, such
// as \\wsl.localhost\Ubuntu\home\user\src, and not inside one of the home
// directory's dot entries, such as .ssh or .bashrc, or its bin directory. The
// home-relative rules resolve to drive-letter paths and cannot match WSL paths,
// so `ShouldBlockAccessToPath()` rejects all other WSL paths through
// `MaybeIsLocalUNCPath()`.
bool IsAllowedWslHomePath(const base::FilePath& path) {
  if (!base::FeatureList::IsEnabled(kFileSystemAccessAllowWslHomeSubfolders) ||
      !path.IsNetwork() || path.ReferencesParent()) {
    return false;
  }

  // {\\, wsl.localhost, <distro>, home, <user>, <child>, ...}. Linux paths are
  // case-sensitive, so "home" must match exactly.
  const std::vector<base::FilePath::StringType> components =
      path.GetComponents();
  if (components.size() < 6 ||
      !base::FilePath::CompareEqualIgnoreCase(
          components[1], FILE_PATH_LITERAL("wsl.localhost")) ||
      components[3] != FILE_PATH_LITERAL("home")) {
    return false;
  }

  // Rejects dot entries, and names that Windows path normalization can drop
  // (".", " .", " "), which could make the path resolve to a home directory.
  const auto is_plain_name = [](base::FilePath::StringViewType name) {
    return !name.empty() && name.front() != FILE_PATH_LITERAL('.') &&
           name.back() != FILE_PATH_LITERAL('.') &&
           name.back() != FILE_PATH_LITERAL(' ');
  };
  // ~/bin is on the default PATH, and files created from Windows in WSL can be
  // executable.
  return is_plain_name(components[2]) && is_plain_name(components[4]) &&
         is_plain_name(components[5]) &&
         components[5] != FILE_PATH_LITERAL("bin");
}
#endif

#if BUILDFLAG(IS_MAC)
// Returns a file path with the "/System/Volumes/Data" firmlink prefix stripped,
// mapping paths on the macOS Data volume back to the root "/" namespace.
//
// On macOS 10.15+, storage is split into a read-only System volume mounted at
// "/" and a read-write Data volume mounted at "/System/Volumes/Data". APFS
// firmlinks map system directories (e.g., "/Users", "/Applications",
// "/Library") between the two volumes without modifying standard POSIX
// `realpath` representations. Stripping this prefix allows blocklist rules
// defined against root-relative paths to match targets accessed through the
// Data volume firmlink path.
base::FilePath MaybeStripMacDataVolumePrefix(const base::FilePath& path) {
  static constexpr base::FilePath::CharType kDataVolumePrefix[] =
      FILE_PATH_LITERAL("/System/Volumes/Data");
  base::FilePath data_volume_prefix(kDataVolumePrefix);
  if (path == data_volume_prefix) {
    return base::FilePath(FILE_PATH_LITERAL("/"));
  }
  base::FilePath stripped_path(FILE_PATH_LITERAL("/"));
  if (data_volume_prefix.AppendRelativePath(path, &stripped_path)) {
    return stripped_path;
  }
  return path;
}
#endif

enum class NetworkPathProbeResult {
  kNormalize,
  kSkipInitialNormalize,
  kUnreachable,
};

// Probes Windows UNC paths before normalization so unreachable hosts return
// early without blocking, while missing leaves under reachable shares skip the
// initial `NormalizeFilePath` attempt and walk up to the share root.
#if BUILDFLAG(IS_WIN)
NetworkPathProbeResult ProbeNetworkPath(const base::FilePath& absolute_path) {
  if (absolute_path.IsNetwork() &&
      ::GetFileAttributesW(absolute_path.value().c_str()) ==
          INVALID_FILE_ATTRIBUTES) {
    const DWORD error = ::GetLastError();
    return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
               ? NetworkPathProbeResult::kSkipInitialNormalize
               : NetworkPathProbeResult::kUnreachable;
  }
  return NetworkPathProbeResult::kNormalize;
}
#else
NetworkPathProbeResult ProbeNetworkPath(const base::FilePath&) {
  return NetworkPathProbeResult::kNormalize;
}
#endif

// Follows one symlink hop at `ancestor` without lexically collapsing `..`, so
// `x/..` still traverses through any symlink `x` during subsequent
// normalization. Returns `std::nullopt` if the link cannot be followed
// (including loops or Windows reparse points), signaling callers to fail
// closed.
#if BUILDFLAG(IS_POSIX)
std::optional<base::FilePath> FollowUnresolvedLink(
    const base::FilePath& ancestor,
    size_t& symlink_depth) {
  constexpr size_t kMaxSymlinkDepth = 40;
  base::FilePath resolved_parent;
  if (!base::NormalizeFilePath(ancestor.DirName(), &resolved_parent)) {
    return std::nullopt;
  }
  base::FilePath link_target;
  if (!base::ReadSymbolicLink(resolved_parent.Append(ancestor.BaseName()),
                              &link_target) ||
      ++symlink_depth > kMaxSymlinkDepth || link_target.empty()) {
    return std::nullopt;
  }
  if (!link_target.IsAbsolute()) {
    link_target = resolved_parent.Append(link_target);
  }
  return link_target.StripTrailingSeparators();
}
#else
std::optional<base::FilePath> FollowUnresolvedLink(const base::FilePath&,
                                                   size_t&) {
  return std::nullopt;
}
#endif

bool HasReachedWalkRoot(const base::FilePath& ancestor,
                        const base::FilePath& parent) {
  if (parent == ancestor) {
    return true;
  }
#if BUILDFLAG(IS_WIN)
  // Do not walk above the `\\server\share` root of a UNC path.
  if (ancestor.IsNetwork() && parent.GetComponents().size() < 3) {
    return true;
  }
#endif
  return false;
}

// Normalizes `path` by resolving symbolic links, walking up to the deepest
// existing ancestor (expanding dangling symlinks on POSIX) for non-existent
// paths. Returns `std::nullopt` on unresolvable `..` or links that cannot be
// followed so callers fail closed, and skips unreachable Windows UNC hosts.
std::optional<base::FilePath> NormalizeFilePath(const base::FilePath& path) {
  base::FilePath absolute_path = path;
  if (!absolute_path.IsAbsolute()) {
    absolute_path = base::MakeAbsoluteFilePath(absolute_path);
  }
  if (absolute_path.empty()) {
    return absolute_path;
  }

  const NetworkPathProbeResult probe_result = ProbeNetworkPath(absolute_path);
  if (probe_result == NetworkPathProbeResult::kUnreachable) {
    return absolute_path;
  }
  bool try_normalize = probe_result == NetworkPathProbeResult::kNormalize;

  // TODO(crbug.com/368130513O): On Windows, this call will fail if the target
  // file path is greater than MAX_PATH. We should decide how to handle this
  // scenario.
  base::FilePath ancestor = absolute_path.StripTrailingSeparators();
  base::FilePath normalized_path;
  std::vector<base::FilePath> missing_components;
  size_t symlink_depth = 0;
  while (!std::exchange(try_normalize, true) ||
         !base::NormalizeFilePath(ancestor, &normalized_path)) {
    if (base::IsLink(ancestor)) {
      std::optional<base::FilePath> link_target =
          FollowUnresolvedLink(ancestor, symlink_depth);
      if (!link_target.has_value()) {
        return std::nullopt;
      }
      ancestor = std::move(*link_target);
      continue;
    }

    base::FilePath parent = ancestor.DirName();
    base::FilePath component = ancestor.BaseName();
    if (component.ReferencesParent()) {
      return std::nullopt;
    }
    if (HasReachedWalkRoot(ancestor, parent)) {
      return absolute_path;
    }
    if (component.value() != base::FilePath::kCurrentDirectory) {
      missing_components.push_back(std::move(component));
    }
    ancestor = std::move(parent);
  }

  for (const base::FilePath& part : std::views::reverse(missing_components)) {
    normalized_path = normalized_path.Append(part);
  }
  CHECK_EQ(path.empty(), normalized_path.empty());
  return normalized_path;
}

// Normalizes `path` for sensitive directory blocklist checking. Resolves
// symbolic links and canonicalizes the path when `should_normalize_file_path`
// is true. On macOS, additionally strips the "/System/Volumes/Data" firmlink
// prefix so paths on the Data volume map onto the root "/" blocklist namespace.
std::optional<base::FilePath> NormalizeFilePathForBlocklist(
    const base::FilePath& path,
    bool should_normalize_file_path) {
  std::optional<base::FilePath> normalized_path =
      should_normalize_file_path ? NormalizeFilePath(path) : path;
#if BUILDFLAG(IS_MAC)
  if (normalized_path.has_value()) {
    normalized_path = MaybeStripMacDataVolumePrefix(*normalized_path);
  }
#endif
  return normalized_path;
}

using BlockType = ChromeFileSystemAccessPermissionContext::BlockType;
using GitWritePath = ChromeFileSystemAccessPermissionContext::GitWritePath;

// ChromeOS supports multi-user sign-in. `base::DIR_HOME` only returns the
// profile path for the primary user, the first user to sign in. We want to use
// the `profile_path` instead since that is associated with the user that
// initiated this blocklist check.
//
// TODO(crbug.com/375490221): Improve the ChromeOS blocklist logic.
constexpr bool kUseProfilePathForDirHome = BUILDFLAG(IS_CHROMEOS);

std::unique_ptr<ChromeFileSystemAccessPermissionContext::BlockPathRules>
GenerateBlockPaths(bool should_normalize_file_path) {
  using BlockPath = ChromeFileSystemAccessPermissionContext::BlockPath;
  static constexpr BlockPath kBlockPaths[] = {
      // Don't allow users to share their entire home directory, entire desktop
      // or entire documents folder, but do allow sharing anything inside those
      // directories not otherwise blocked.
      BlockPath::CreateRelative(base::DIR_HOME, BlockType::kDontBlockChildren),
      BlockPath::CreateRelative(base::DIR_USER_DESKTOP,
                                BlockType::kDontBlockChildren),
      BlockPath::CreateRelative(chrome::DIR_USER_DOCUMENTS,
                                BlockType::kDontBlockChildren),
      // Similar restrictions for the downloads directory.
      BlockPath::CreateRelative(chrome::DIR_DEFAULT_DOWNLOADS,
                                BlockType::kDontBlockChildren),
      BlockPath::CreateRelative(chrome::DIR_DEFAULT_DOWNLOADS_SAFE,
                                BlockType::kDontBlockChildren),
      // The Chrome installation itself should not be modified by the web.
      BlockPath::CreateRelative(base::DIR_EXE, BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_MODULE, BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_ASSETS, BlockType::kBlockAllChildren),
      // And neither should the configuration of at least the currently running
      // Chrome instance (note that this does not take --user-data-dir command
      // line overrides into account).
      BlockPath::CreateRelative(chrome::DIR_USER_DATA,
                                BlockType::kBlockAllChildren),
      // ~/.ssh is pretty sensitive on all platforms, so block access to that.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".ssh"),
                                BlockType::kBlockAllChildren),
      // And limit access to ~/.gnupg as well.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".gnupg"),
                                BlockType::kBlockAllChildren),
      // ~/.config holds configuration for many cross-platform tools, so block
      // it on all platforms, see crbug.com/569012015.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".config"),
                                BlockType::kBlockAllChildren),
      // ~/.cache holds caches and virtual environments for cross-platform
      // tools, so block it on all platforms, see crbug.com/577400245.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".cache"),
                                BlockType::kBlockAllChildren),
      // Shell startup files in the home directory, including the ones read by
      // Git Bash on Windows, see crbug.com/558362029.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".bash_profile"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".bash_login"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".bashrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".profile"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".zshenv"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".zprofile"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".zshrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".zlogin"),
                                BlockType::kBlockAllChildren),
      // Block ~/bin on all platforms: the default ~/.profile on Debian and
      // Ubuntu and Git Bash on Windows prepend it to PATH, and developers
      // commonly add it to PATH on macOS as well, so a site with write access
      // could plant executables that shadow system commands. See
      // crbug.com/586898853.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("bin"),
                                BlockType::kBlockAllChildren),
      // Vim startup directories and files in the home directory, including the
      // ones read by Git for Windows' bundled Vim and native Windows Vim, see
      // crbug.com/578510310.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".vim"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("vimfiles"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".vimrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("_vimrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".gvimrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("_gvimrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".exrc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("_exrc"),
                                BlockType::kBlockAllChildren),
      // Block write access to */.git by default (covering .git directory and
      // gitfile creation, config, hooks, modules, commondir, worktrees, info,
      // and arbitrary subdirectories); `ShouldBlockAccessToGitPath()` carves
      // out safe repository data, ref, and index paths under an existing .git
      // directory so web-based Git clients (e.g. isomorphic-git) continue to
      // work. See crbug.com/465668234, crbug.com/553115714,
      // crbug.com/571913154, crbug.com/572269631, and crbug.com/577352729.
      BlockPath::CreateSuffix(FILE_PATH_LITERAL(".git"),
                              BlockType::kBlockWrite),
      // Block write access to */.hg (Mercurial) and */.jj (Jujutsu), whose
      // repository metadata (such as .hg/hgrc, legacy .jj/repo/config.toml,
      // and non-colocated .jj/repo/store/git) can execute commands during
      // routine VCS inspection. See crbug.com/589978078.
      BlockPath::CreateSuffix(FILE_PATH_LITERAL(".hg"), BlockType::kBlockWrite),
      BlockPath::CreateSuffix(FILE_PATH_LITERAL(".jj"), BlockType::kBlockWrite),
#if BUILDFLAG(IS_WIN)
      // Some Windows specific directories to block, basically all apps, the
      // operating system itself, as well as configuration data for apps.
      BlockPath::CreateRelative(base::DIR_PROGRAM_FILES,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_PROGRAM_FILESX86,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_PROGRAM_FILES6432,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_WINDOWS,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_ROAMING_APP_DATA,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_LOCAL_APP_DATA,
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_COMMON_APP_DATA,
                                BlockType::kBlockAllChildren),
      // Opening a file from an MTP device, such as a smartphone or a camera, is
      // implemented by Windows as opening a file in the temporary internet
      // files directory. To support that, allow opening files in that
      // directory, but not whole directories.
      BlockPath::CreateRelative(base::DIR_IE_INTERNET_CACHE,
                                BlockType::kBlockNestedDirectories),
      // Block Windows PowerShell 5.1 and PowerShell 7+ per-user profile,
      // configuration (`powershell.config.json`), and module directories, see
      // crbug.com/579272659.
      BlockPath::CreateRelative(chrome::DIR_USER_DOCUMENTS,
                                FILE_PATH_LITERAL("WindowsPowerShell"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(chrome::DIR_USER_DOCUMENTS,
                                FILE_PATH_LITERAL("PowerShell"),
                                BlockType::kBlockAllChildren),
#endif
#if BUILDFLAG(IS_MAC)
      // Similar Mac specific blocks.
      // Block access to /System/Volumes (internal system and container
      // volumes).
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/System/Volumes"),
                                BlockType::kBlockAllChildren),
      // Block access to devices via /dev, matching Linux, see
      // crbug.com/569012543.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/dev"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_APP_DATA,
                                BlockType::kBlockAllChildren),
      // Block access to the current bundle directory.
      BlockPath::CreateRelative(chrome::DIR_OUTER_BUNDLE,
                                BlockType::kBlockAllChildren),
      // Block access to the user's Applications directory.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL("Applications"),
                                BlockType::kBlockAllChildren),
      // Block access to the root Applications directory.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/Applications"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL("Library"),
                                BlockType::kBlockAllChildren),
      // Allow access to other cloud files, such as Google Drive.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL("Library/CloudStorage"),
                                BlockType::kDontBlockChildren),
      // Allow the site to interact with data from its corresponding natively
      // installed (sandboxed) application. It would be nice to limit a site to
      // access only _its_ corresponding natively installed application, but
      // unfortunately there's no straightforward way to do that. See
      // https://crbug.com/40095723#comment23.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL("Library/Containers"),
                                BlockType::kDontBlockChildren),
      // Allow access to iCloud files...
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL("Library/Mobile Documents"),
                                BlockType::kDontBlockChildren),
      // ... which may also appear at this directory.
      BlockPath::CreateRelative(
          base::DIR_HOME,
          FILE_PATH_LITERAL("Library/Mobile Documents/com~apple~CloudDocs"),
          BlockType::kDontBlockChildren),
#endif
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
      // On Linux also block access to devices via /dev.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/dev"),
                                BlockType::kBlockAllChildren),
      // And security sensitive data in /proc and /sys.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/proc"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/sys"),
                                BlockType::kBlockAllChildren),
      // And system files in /boot and /etc.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/boot"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/etc"),
                                BlockType::kBlockAllChildren),
      // And runtime data in /run, including per-session runtime directories
      // (/run/user/<uid>, the default $XDG_RUNTIME_DIR), see
      // crbug.com/577376424.
      BlockPath::CreateAbsolute(FILE_PATH_LITERAL("/run"),
                                BlockType::kBlockAllChildren),
      // Block ~/.dbus as well, just in case, although there probably isn't much
      // a website can do with access to that directory and its contents.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".dbus"),
                                BlockType::kBlockAllChildren),
      // Block per-user application data, see crbug.com/561996724.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".local/share"),
                                BlockType::kBlockAllChildren),
      // Block the legacy per-user fontconfig configuration, see
      // crbug.com/559780982. The current location is under ~/.config.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".fonts.conf"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".fonts.conf.d"),
                                BlockType::kBlockAllChildren),
      // Block the legacy per-user fontconfig cache and font directories. The
      // current locations are under ~/.cache and ~/.local/share.
      BlockPath::CreateRelative(base::DIR_HOME,
                                FILE_PATH_LITERAL(".fontconfig"),
                                BlockType::kBlockAllChildren),
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".fonts"),
                                BlockType::kBlockAllChildren),
      // Block the per-user NSS database, see crbug.com/557367241.
      BlockPath::CreateRelative(base::DIR_HOME, FILE_PATH_LITERAL(".pki"),
                                BlockType::kBlockAllChildren),
      // Also block base::DIR_CACHE to cover $XDG_CACHE_HOME overrides on Linux
      // and ChromeOS, and the app cache directory on Android.
      BlockPath::CreateRelative(base::DIR_CACHE, BlockType::kBlockAllChildren),
#endif
#if BUILDFLAG(IS_ANDROID)
      BlockPath::CreateRelative(base::DIR_ANDROID_APP_DATA,
                                BlockType::kBlockAllChildren),
#endif
      // TODO(crbug.com/40095723): Refine this list, for example add
      // XDG_CONFIG_HOME when it is not set ~/.config?
  };

  // Populate the hard-coded rules.
  auto block_path_rules = std::make_unique<
      ChromeFileSystemAccessPermissionContext::BlockPathRules>();

  for (const auto& blocked_path : kBlockPaths) {
    base::FilePath path;
    switch (blocked_path.block_path_type) {
      case ChromeFileSystemAccessPermissionContext::BlockPathType::kAbsolute: {
        CHECK(blocked_path.path);
        path = base::FilePath(blocked_path.path);
        break;
      }
      case ChromeFileSystemAccessPermissionContext::BlockPathType::kRelative: {
        CHECK(blocked_path.base_path_key);
        if (kUseProfilePathForDirHome &&
            blocked_path.base_path_key == base::DIR_HOME) {
          block_path_rules->profile_based_block_path_rules_.emplace_back(
              blocked_path.path, blocked_path.block_type);
          continue;
        }

        if (!base::PathService::Get(blocked_path.base_path_key.value(),
                                    &path)) {
          continue;
        }

        if (blocked_path.path) {
          path = path.Append(blocked_path.path);
        }
        break;
      }
      case ChromeFileSystemAccessPermissionContext::BlockPathType::kSuffix: {
        block_path_rules->suffix_block_path_rules_.emplace_back(
            blocked_path.path, blocked_path.block_type);
        continue;
      }
    }

    base::FilePath normalized_path =
        NormalizeFilePathForBlocklist(path, should_normalize_file_path)
            .value_or(path);
    if (blocked_path.base_path_key == base::DIR_HOME && !blocked_path.path) {
      block_path_rules->home_path_ = normalized_path;
      block_path_rules->raw_home_path_ =
          NormalizeFilePathForBlocklist(path, false).value();
    }
    block_path_rules->block_path_rules_.emplace_back(std::move(normalized_path),
                                                     blocked_path.block_type);
  }

  return block_path_rules;
}

// Match case aliases conservatively when revoking grants, as for removals.
// This may also revoke a distinct case-variant path on a case-sensitive volume.
bool IsSamePathIgnoreCase(const base::FilePath& first,
                          const base::FilePath& second) {
  return std::ranges::equal(first.GetComponents(), second.GetComponents(),
                            base::FilePath::CompareEqualIgnoreCase);
}

// Returns true if `child_components` is the same as or a descendant of
// `parent_components`, ignoring case differences.
bool IsPathOrDescendantIgnoreCase(
    const std::vector<base::FilePath::StringType>& parent_components,
    const std::vector<base::FilePath::StringType>& child_components) {
  if (parent_components.empty() ||
      parent_components.size() > child_components.size()) {
    return false;
  }

  return std::equal(parent_components.begin(), parent_components.end(),
                    child_components.begin(),
                    base::FilePath::CompareEqualIgnoreCase);
}

// Returns true if `child_path` is the same as or a descendant of
// `parent_path`, ignoring case differences. Unlike
// `base::FilePath::IsParent()`, this handles case-variant paths returned by
// native pickers on case-insensitive filesystems.
bool IsPathOrDescendantIgnoreCase(
    const base::FilePath& parent_path,
    const std::vector<base::FilePath::StringType>& parent_components,
    const base::FilePath& child_path) {
  // Fast path: Exact match or case-sensitive parent match.
  if (child_path == parent_path || parent_path.IsParent(child_path)) {
    return true;
  }
  return IsPathOrDescendantIgnoreCase(parent_components,
                                      child_path.GetComponents());
}

// Returns true if `parent_components` is a strict parent of
// `child_components`, ignoring case differences.
bool IsParentIgnoreCase(
    const std::vector<base::FilePath::StringType>& parent_components,
    const std::vector<base::FilePath::StringType>& child_components) {
  return parent_components.size() < child_components.size() &&
         IsPathOrDescendantIgnoreCase(parent_components, child_components);
}

// If `path_components` represents a hidden dot-file or dot-directory (`.*`)
// directly under `home_dir` (or a descendant of one), returns that direct
// child path under `home_dir`. Otherwise returns an empty `base::FilePath`.
base::FilePath GetBlockedHomeDotPath(
    const std::vector<base::FilePath::StringType>& path_components,
    const base::FilePath& home_dir) {
  if (home_dir.empty()) {
    return base::FilePath();
  }
  const std::vector<base::FilePath::StringType> home_components =
      home_dir.GetComponents();
  if (!IsParentIgnoreCase(home_components, path_components)) {
    return base::FilePath();
  }
  const auto& direct_child_name = path_components[home_components.size()];
  if (direct_child_name.starts_with(FILE_PATH_LITERAL('.')) &&
      direct_child_name != base::FilePath::kCurrentDirectory &&
      direct_child_name != base::FilePath::kParentDirectory) {
    return home_dir.Append(direct_child_name);
  }
  return base::FilePath();
}

// Returns the `GitWritePath` bucket for a write (`kSave` or
// `kProgrammaticWrite`) to `path` under the `*/.git` directory `git_dir`.
// Only allowlisted paths get their own bucket; every other path returns
// `kOtherBlocked` and stays write-blocked.
//
// Creating or overwriting the `.git` entry itself (directory or gitfile
// pointer) is always blocked, as are configuration, hook, submodule, worktree,
// `commondir`, and `objects/info` paths that control what Git executes. A
// narrow allowlist of repository data, ref, and index paths under an existing
// `.git` directory remains writable so web-based Git clients (e.g.
// isomorphic-git) continue to work. See
// chrome/browser/file_system_access/blocklist_policy.md for the broader
// version-control metadata policy.
GitWritePath ClassifyGitWritePath(const base::FilePath& git_dir,
                                  const base::FilePath& path,
                                  HandleType handle_type) {
  base::FilePath relative_path;
  if (!git_dir.AppendRelativePath(path, &relative_path) ||
      relative_path.ReferencesParent()) {
    return GitWritePath::kOtherBlocked;
  }

  const std::vector<base::FilePath::StringType> rel_components =
      relative_path.GetComponents();
  // `FilePath(".").GetComponents()` is empty when `path` is `<repo>/.git/.`.
  if (rel_components.empty()) {
    return GitWritePath::kOtherBlocked;
  }

  for (const auto& component : rel_components) {
    if (component == base::FilePath::kCurrentDirectory ||
        base::FilePath::CompareEqualIgnoreCase(component,
                                               FILE_PATH_LITERAL(".git"))) {
      return GitWritePath::kOtherBlocked;
    }
  }

  // Subtrees under `.git` whose contents hold repository data, refs, or
  // reflogs rather than executable hooks or configuration.
  struct AllowedGitDirectory {
    // Directory name directly under `.git`.
    base::FilePath::StringViewType name;
    // Histogram bucket recorded for writes targeting this subtree.
    GitWritePath metric_bucket;
  };
  static constexpr AllowedGitDirectory kAllowedGitDirectories[] = {
      {FILE_PATH_LITERAL("objects"), GitWritePath::kObjects},
      {FILE_PATH_LITERAL("refs"), GitWritePath::kRefs},
      {FILE_PATH_LITERAL("reftable"), GitWritePath::kReftable},
      {FILE_PATH_LITERAL("logs"), GitWritePath::kLogs},
  };
  for (const auto& allowed_dir : kAllowedGitDirectories) {
    if (base::FilePath::CompareEqualIgnoreCase(rel_components[0],
                                               allowed_dir.name)) {
      if (rel_components.size() == 1) {
        return handle_type == HandleType::kDirectory
                   ? allowed_dir.metric_bucket
                   : GitWritePath::kOtherBlocked;
      }
      // Block `.git/objects/info` (such as `alternates` and `http-alternates`),
      // which can redirect object lookups outside the repository.
      if (allowed_dir.name == FILE_PATH_LITERAL("objects") &&
          base::FilePath::CompareEqualIgnoreCase(rel_components[1],
                                                 FILE_PATH_LITERAL("info"))) {
        return GitWritePath::kOtherBlocked;
      }
      return allowed_dir.metric_bucket;
    }
  }

  // Top-level files (and atomic lock/staging files) directly under `.git` that
  // web-based Git clients (e.g. isomorphic-git) update during normal staging,
  // commit, checkout, branch, fetch, and merge workflows. These files are safe
  // to allow because Git parses them strictly as binary index entries, hex
  // object IDs, `ref:` targets, or plain-text commit messages; unlike `config`,
  // `hooks/*`, `commondir`, `gitdir`, or `objects/info/alternates`, they cannot
  // configure external commands or redirect Git's repository/object lookup.
  if (rel_components.size() == 1 && handle_type == HandleType::kFile) {
    struct AllowedGitFile {
      // Filename directly under `.git`.
      base::FilePath::StringViewType name;
      // Histogram bucket recorded for writes targeting this file.
      GitWritePath metric_bucket;
    };
    static constexpr AllowedGitFile kAllowedGitFiles[] = {
        // Staging area updated by `add`, `checkout`, and `reset`.
        {FILE_PATH_LITERAL("index"), GitWritePath::kIndex},
        {FILE_PATH_LITERAL("index.lock"), GitWritePath::kIndex},
        // Compacted ref table (`<oid> <refname>`) updated by `fetch` / `gc`.
        {FILE_PATH_LITERAL("packed-refs"), GitWritePath::kPackedRefs},
        {FILE_PATH_LITERAL("packed-refs.lock"), GitWritePath::kPackedRefs},
        {FILE_PATH_LITERAL("packed-refs.new"), GitWritePath::kPackedRefs},
        // Shallow-clone commit boundary OIDs updated by shallow `fetch`.
        {FILE_PATH_LITERAL("shallow"), GitWritePath::kShallow},
        {FILE_PATH_LITERAL("shallow.lock"), GitWritePath::kShallow},
        // Current branch symref / commit OID and pseudorefs updated by
        // `commit`, `checkout`, `fetch`, `merge`, `cherry-pick`, and `revert`.
        {FILE_PATH_LITERAL("HEAD"), GitWritePath::kHead},
        {FILE_PATH_LITERAL("HEAD.lock"), GitWritePath::kHead},
        {FILE_PATH_LITERAL("ORIG_HEAD"), GitWritePath::kOrigHead},
        {FILE_PATH_LITERAL("ORIG_HEAD.lock"), GitWritePath::kOrigHead},
        {FILE_PATH_LITERAL("FETCH_HEAD"), GitWritePath::kFetchHead},
        {FILE_PATH_LITERAL("MERGE_HEAD"), GitWritePath::kMergeHead},
        {FILE_PATH_LITERAL("CHERRY_PICK_HEAD"), GitWritePath::kCherryPickHead},
        {FILE_PATH_LITERAL("REVERT_HEAD"), GitWritePath::kRevertHead},
        // Plain-text commit/merge message and mode state (`no-ff`).
        {FILE_PATH_LITERAL("MERGE_MSG"), GitWritePath::kMergeMsg},
        {FILE_PATH_LITERAL("MERGE_MODE"), GitWritePath::kMergeMode},
        {FILE_PATH_LITERAL("COMMIT_EDITMSG"), GitWritePath::kCommitEditmsg},
    };
    for (const auto& allowed_file : kAllowedGitFiles) {
      if (base::FilePath::CompareEqualIgnoreCase(rel_components[0],
                                                 allowed_file.name)) {
        return allowed_file.metric_bucket;
      }
    }
  }

  return GitWritePath::kOtherBlocked;
}

// Returns whether writes classified as `git_write_path` should be blocked.
bool ShouldBlockGitWritePath(GitWritePath git_write_path) {
  switch (git_write_path) {
    case GitWritePath::kObjects:
    case GitWritePath::kRefs:
    case GitWritePath::kReftable:
    case GitWritePath::kLogs:
    case GitWritePath::kIndex:
    case GitWritePath::kPackedRefs:
    case GitWritePath::kShallow:
    case GitWritePath::kHead:
    case GitWritePath::kOrigHead:
    case GitWritePath::kFetchHead:
    case GitWritePath::kMergeHead:
    case GitWritePath::kCherryPickHead:
    case GitWritePath::kRevertHead:
    case GitWritePath::kMergeMsg:
    case GitWritePath::kMergeMode:
    case GitWritePath::kCommitEditmsg:
      return false;
    case GitWritePath::kOtherBlocked:
      return true;
  }
  NOTREACHED();
}

// Checks if write access (`kSave` or `kProgrammaticWrite`) to `path` should be
// blocked by a `*/.git` rule rooted at `git_dir`, and updates
// `recorded_git_write_path` so the caller can emit UMA once per write check.
// Keeps the first (normalized) bucket for allowlisted paths while preferring a
// blocking bucket if a subsequent pre-symlink check rejects the path.
bool ShouldBlockAccessToGitPath(
    const base::FilePath& git_dir,
    const base::FilePath& path,
    HandleType handle_type,
    std::optional<GitWritePath>& recorded_git_write_path) {
  const GitWritePath git_write_path =
      ClassifyGitWritePath(git_dir, path, handle_type);
  const bool should_block = ShouldBlockGitWritePath(git_write_path);
  if (should_block || !recorded_git_write_path.has_value()) {
    recorded_git_write_path = git_write_path;
  }
  return should_block;
}

template <typename Callback>
bool ForEachSuffixRuleMatch(
    const std::vector<
        ChromeFileSystemAccessPermissionContext::RawBlockPathRule>&
        suffix_rules,
    const std::vector<base::FilePath::StringType>& path_components,
    Callback&& on_match) {
  for (const auto& rule : suffix_rules) {
    base::FilePath rule_path(rule.path);
    std::vector<base::FilePath::StringType> rule_components =
        rule_path.GetComponents();
    if (rule_components.empty()) {
      continue;
    }

    auto it = path_components.begin();
    while (true) {
      it = std::search(it, path_components.end(), rule_components.begin(),
                       rule_components.end(),
                       base::FilePath::CompareEqualIgnoreCase);
      if (it == path_components.end()) {
        break;
      }

      base::FilePath current_path = base::FilePath(path_components[0]);
      for (auto path_it = path_components.begin() + 1;
           path_it != it + rule_components.size(); ++path_it) {
        current_path = current_path.Append(*path_it);
      }

      if (on_match(current_path, rule.type)) {
        return true;
      }
      ++it;
    }
  }
  return false;
}

// Checks if `path` should be blocked by the `rules`.
// The BlockType of the nearest ancestor of a path to check is what
// ultimately determines if a path is blocked or not. If a blocked path is a
// descendent of another blocked path, then it may override the
// child-blocking policy of its ancestor. For example, if /home blocks all
// children, but /home/downloads does not, then /home/downloads/file.ext
// will *not* be blocked.
bool ShouldBlockAccessToPath(
    bool should_normalize_file_path,
    base::FilePath path,
    HandleType handle_type,
    AccessTrigger access_trigger,
    std::vector<ChromeFileSystemAccessPermissionContext::BlockPathRule>
        extra_rules,
    ChromeFileSystemAccessPermissionContext::BlockPathRules block_path_rules,
    base::FilePath profile_path) {
  CHECK(!path.empty(), base::NotFatalUntil::M161);
  // TODO(crbug.com/582185934): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(path.IsAbsolute());

  const base::FilePath raw_path =
      should_normalize_file_path
          ? NormalizeFilePathForBlocklist(path, false).value()
          : base::FilePath();
#if BUILDFLAG(IS_CHROMEOS)
  const base::FilePath raw_profile_path =
      should_normalize_file_path
          ? NormalizeFilePathForBlocklist(profile_path, false).value()
          : base::FilePath();
#endif
  std::optional<base::FilePath> normalized_path =
      NormalizeFilePathForBlocklist(path, should_normalize_file_path);
  if (!normalized_path.has_value()) {
    return true;
  }
  path = std::move(*normalized_path);
  profile_path =
      NormalizeFilePathForBlocklist(profile_path, should_normalize_file_path)
          .value_or(profile_path);
  for (auto& rule : extra_rules) {
    rule.path =
        NormalizeFilePathForBlocklist(rule.path, should_normalize_file_path)
            .value_or(rule.path);
  }
  const bool check_raw_path = should_normalize_file_path && raw_path != path;

#if BUILDFLAG(IS_WIN)
  // On Windows, local UNC paths are rejected, as UNC path can be written in a
  // way that can bypass the blocklist.
  if ((MaybeIsLocalUNCPath(path) && !IsAllowedWslHomePath(path)) ||
      (check_raw_path && MaybeIsLocalUNCPath(raw_path) &&
       !IsAllowedWslHomePath(raw_path))) {
    return true;
  }
#endif

  const std::vector<base::FilePath::StringType> path_components =
      path.GetComponents();
  base::FilePath nearest_ancestor;
  std::vector<base::FilePath::StringType> nearest_ancestor_components;
  BlockType nearest_ancestor_block_type = BlockType::kDontBlockChildren;
  std::optional<GitWritePath> recorded_git_write_path;
  auto should_block_with_rule = [&](const base::FilePath& block_path,
                                    BlockType block_type) -> bool {
    if (block_type == BlockType::kBlockWrite &&
        access_trigger != AccessTrigger::kSave &&
        access_trigger != AccessTrigger::kProgrammaticWrite) {
      return false;
    }

    if (block_type == BlockType::kBlockWrite &&
        base::FilePath::CompareEqualIgnoreCase(block_path.BaseName().value(),
                                               FILE_PATH_LITERAL(".git"))) {
      return ShouldBlockAccessToGitPath(block_path, path, handle_type,
                                        recorded_git_write_path);
    }

    std::vector<base::FilePath::StringType> block_components =
        block_path.GetComponents();
    if (IsPathOrDescendantIgnoreCase(path_components, block_components)) {
      LOG(ERROR) << "Blocking access to " << path
                 << " because it is a parent of " << block_path;
      return true;
    }

    if (IsParentIgnoreCase(block_components, path_components) &&
        (nearest_ancestor.empty() ||
         IsParentIgnoreCase(nearest_ancestor_components, block_components))) {
      nearest_ancestor = block_path;
      nearest_ancestor_components = std::move(block_components);
      nearest_ancestor_block_type = block_type;
    }
    return false;
  };

  for (const auto* block_rules_ptr :
       {&extra_rules, &block_path_rules.block_path_rules_}) {
    for (const auto& block : *block_rules_ptr) {
      if (should_block_with_rule(block.path, block.type)) {
        return true;
      }
    }
  }

  for (const auto& rule : block_path_rules.profile_based_block_path_rules_) {
    if (should_block_with_rule(
            rule.path ? profile_path.Append(rule.path) : profile_path,
            rule.type)) {
      return true;
    }
  }

  // Block hidden dot-files and dot-directories (`.*`) directly under the home
  // directory (and all of their descendants), while allowing dotfiles inside
  // normal subdirectories of the home directory, see crbug.com/578803790.
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessBlockHomeDotFiles)) {
    const base::FilePath& home_dir =
        kUseProfilePathForDirHome ? profile_path : block_path_rules.home_path_;
    base::FilePath blocked_dot_path =
        GetBlockedHomeDotPath(path_components, home_dir);
    if (!blocked_dot_path.empty() &&
        should_block_with_rule(blocked_dot_path,
                               BlockType::kBlockAllChildren)) {
      return true;
    }
    if (check_raw_path) {
      const std::vector<base::FilePath::StringType> raw_path_components =
          raw_path.GetComponents();
      base::FilePath raw_blocked_dot_path =
          GetBlockedHomeDotPath(raw_path_components, home_dir);
#if BUILDFLAG(IS_CHROMEOS)
      const base::FilePath& raw_home_dir = raw_profile_path;
#else
      const base::FilePath& raw_home_dir = block_path_rules.raw_home_path_;
#endif
      if (raw_blocked_dot_path.empty() && raw_home_dir != home_dir) {
        raw_blocked_dot_path =
            GetBlockedHomeDotPath(raw_path_components, raw_home_dir);
      }
      if (!raw_blocked_dot_path.empty() &&
          !(nearest_ancestor_block_type == BlockType::kDontBlockChildren &&
            !nearest_ancestor.empty() &&
            IsParentIgnoreCase(raw_blocked_dot_path.GetComponents(),
                               nearest_ancestor_components) &&
            IsParentIgnoreCase(nearest_ancestor_components,
                               raw_path_components))) {
        return true;
      }
    }
  }

  // Checks if the path components contain the components of the suffix rule.
  // For example, if the rule is `.git/hooks`, it will block paths like
  // `/foo/bar/.git/hooks`. The `std::search` identifies the matching subrange
  // using case-insensitive comparison and constructs a `current_path` from the
  // root up to the end of the matched subrange (e.g., `/foo/bar/.git/hooks`).
  // This path is then evaluated against the regular block rules.
  const bool blocked_by_suffix =
      ForEachSuffixRuleMatch(block_path_rules.suffix_block_path_rules_,
                             path_components, should_block_with_rule) ||
      (check_raw_path &&
       ForEachSuffixRuleMatch(
           block_path_rules.suffix_block_path_rules_, raw_path.GetComponents(),
           [&](const base::FilePath& current_path, BlockType block_type) {
             if (block_type == BlockType::kBlockWrite &&
                 access_trigger != AccessTrigger::kSave &&
                 access_trigger != AccessTrigger::kProgrammaticWrite) {
               return false;
             }
             if (block_type == BlockType::kBlockWrite &&
                 base::FilePath::CompareEqualIgnoreCase(
                     current_path.BaseName().value(),
                     FILE_PATH_LITERAL(".git"))) {
               return ShouldBlockAccessToGitPath(current_path, raw_path,
                                                 handle_type,
                                                 recorded_git_write_path);
             }
             return block_type == BlockType::kBlockAllChildren ||
                    block_type == BlockType::kBlockWrite ||
                    (block_type == BlockType::kBlockNestedDirectories &&
                     (handle_type != HandleType::kFile ||
                      current_path == raw_path)) ||
                    (block_type == BlockType::kDontBlockChildren &&
                     current_path == raw_path);
           }));
  if (recorded_git_write_path.has_value()) {
    base::UmaHistogramEnumeration("Storage.FileSystemAccess.GitWritePath",
                                  *recorded_git_write_path);
  }
  if (blocked_by_suffix) {
    return true;
  }

  // The path we're checking is not in a potentially blocked directory, or the
  // nearest ancestor does not block access to its children. Grant access.
  if (nearest_ancestor.empty() ||
      nearest_ancestor_block_type == BlockType::kDontBlockChildren) {
    VLOG(1) << "Not blocking access to " << path << " because it is inside "
            << nearest_ancestor << " and it's kDontBlockChildren";
    return false;
  }

  // The path we're checking is a file, and the nearest ancestor only blocks
  // access to directories. Grant access.
  if (handle_type == HandleType::kFile &&
      nearest_ancestor_block_type == BlockType::kBlockNestedDirectories) {
    VLOG(1) << "Not blocking access to " << path << " because it is inside "
            << nearest_ancestor << " and it's kBlockNestedDirectories";
    return false;
  }

  // The nearest ancestor blocks access to its children, so block access.
  VLOG(1) << "Blocking access to " << path << " because it is inside "
          << nearest_ancestor << " and it's kBlockAllChildren";
  return true;
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
void DoSafeBrowsingCheckOnUIThread(
    base::WeakPtr<ChromeFileSystemAccessPermissionContext> permission_context,
    content::GlobalRenderFrameHostId frame_id,
    std::unique_ptr<content::FileSystemAccessWriteItem> item,
    safe_browsing::CheckDownloadCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
#if BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
  safe_browsing::SafeBrowsingService* sb_service =
      g_browser_process->safe_browsing_service();
  if (!sb_service || !sb_service->download_protection_service() ||
      !sb_service->download_protection_service()->enabled()) {
    std::move(callback).Run(safe_browsing::DownloadCheckResult::UNKNOWN);
    return;
  }

  if (!item->browser_context) {
    if (permission_context) {
      item->browser_context = permission_context->profile();
    } else if (content::RenderProcessHost* rph =
                   content::RenderProcessHost::FromID(frame_id.child_id)) {
      item->browser_context = rph->GetBrowserContext();
    }
    if (!item->browser_context) {
      std::move(callback).Run(
          safe_browsing::DownloadCheckResult::BLOCKED_SCAN_FAILED);
      return;
    }
  }

  if (!item->web_contents) {
    content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
    if (rfh) {
      CHECK_NE(rfh->GetLifecycleState(),
               content::RenderFrameHost::LifecycleState::kPrerendering,
               base::NotFatalUntil::M161);
      item->web_contents =
          content::WebContents::FromRenderFrameHost(rfh)->GetWeakPtr();
    }
  }

  sb_service->download_protection_service()->CheckFileSystemAccessWrite(
      std::move(item), std::move(callback));
#else
  std::move(callback).Run(safe_browsing::DownloadCheckResult::UNKNOWN);
#endif  // BUILDFLAG(SAFE_BROWSING_DOWNLOAD_PROTECTION)
}

ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult
InterpretSafeBrowsingResult(safe_browsing::DownloadCheckResult result) {
  using Result = safe_browsing::DownloadCheckResult;
  switch (result) {
    // Only allow downloads that are marked as SAFE or UNKNOWN by SafeBrowsing.
    // All other types are going to be blocked. UNKNOWN could be the result of a
    // failed safe browsing ping or if Safe Browsing is not enabled.
    case Result::UNKNOWN:
    case Result::SAFE:
    case Result::ALLOWLISTED_BY_POLICY:
    case Result::SENSITIVE_CONTENT_WARNING:
    case Result::DEEP_SCANNED_SAFE:
      return ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult::
          kAllow;

    case Result::DANGEROUS:
    case Result::UNCOMMON:
    case Result::DANGEROUS_HOST:
    case Result::POTENTIALLY_UNWANTED:
    case Result::BLOCKED_PASSWORD_PROTECTED:
    case Result::BLOCKED_TOO_LARGE:
    case Result::DANGEROUS_ACCOUNT_COMPROMISE:
    case Result::BLOCKED_SCAN_FAILED:
    case Result::SENSITIVE_CONTENT_BLOCK:
    case Result::FORCE_SAVE_TO_GDRIVE:
    case Result::FORCE_SAVE_TO_ONEDRIVE:
      return ChromeFileSystemAccessPermissionContext::AfterWriteCheckResult::
          kBlock;

    // This shouldn't be returned for File System Access write checks.
    case Result::ASYNC_SCANNING:
    case Result::ASYNC_LOCAL_PASSWORD_SCANNING:
    case Result::PROMPT_FOR_SCANNING:
    case Result::PROMPT_FOR_LOCAL_PASSWORD_SCANNING:
    case Result::DEEP_SCANNED_FAILED:
    case Result::IMMEDIATE_DEEP_SCAN:
      NOTREACHED();
  }
  NOTREACHED();
}
#endif  // BUILDFLAG(SAFE_BROWSING_AVAILABLE)

std::string GenerateLastPickedDirectoryKey(const std::string& id) {
  return id.empty() ? kDefaultLastPickedDirectoryKey
                    : base::StrCat({kCustomLastPickedDirectoryKey, "-", id});
}

std::string_view PathAsPermissionKey(const base::FilePath& path) {
  return std::string_view(
      reinterpret_cast<const char*>(path.value().data()),
      path.value().size() * sizeof(base::FilePath::CharType));
}

std::string_view GetGrantKeyFromGrantType(GrantType type) {
  return type == GrantType::kWrite ? kPermissionWritableKey
                                   : kPermissionReadableKey;
}

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
safe_browsing::DownloadFileType::DangerLevel GetFileTypeDangerLevel(
    const base::FilePath& path) {
  // Passing an empty source URL and null prefs ensures the result reflects
  // only the configured danger level for the file type, without applying any
  // download-specific overrides.
  return safe_browsing::FileTypePolicies::GetInstance()->GetFileDangerLevel(
      path, GURL(), /*prefs=*/nullptr);
}
#endif

std::string StringOrEmpty(const std::string* s) {
  return s ? *s : std::string();
}

bool PathInfosContains(const std::vector<content::PathInfo>& path_infos,
                       const base::FilePath& path) {
  return std::ranges::any_of(path_infos,
                             [&path](const content::PathInfo& path_info) {
                               return path_info.path == path;
                             });
}

// Chrome UI and enterprise policy only ever write `ASK` or `BLOCK` for the
// File System Access guard settings; `ALLOW` is produced solely by allowlist
// providers (WebUI / component extensions / DevTools). A user-sourced `ALLOW`
// can therefore only come from an unvalidated `Preferences` file, so treat it
// as `ASK`. See crbug.com/584014474.
ContentSetting GetGuardContentSetting(const HostContentSettingsMap& map,
                                      const url::Origin& origin,
                                      ContentSettingsType type) {
  content_settings::SettingInfo info;
  ContentSetting setting =
      map.GetContentSetting(origin.GetURL(), origin.GetURL(), type, &info);
  if (setting == CONTENT_SETTING_ALLOW &&
      info.source == content_settings::SettingSource::kUser) {
    return CONTENT_SETTING_ASK;
  }
  return setting;
}

}  // namespace

ChromeFileSystemAccessPermissionContext::Grants::Grants() = default;
ChromeFileSystemAccessPermissionContext::Grants::~Grants() = default;
ChromeFileSystemAccessPermissionContext::Grants::Grants(Grants&&) = default;
ChromeFileSystemAccessPermissionContext::Grants&
ChromeFileSystemAccessPermissionContext::Grants::operator=(Grants&&) = default;

class ChromeFileSystemAccessPermissionContext::PermissionGrantImpl
    : public content::FileSystemAccessPermissionGrant {
 public:
  PermissionGrantImpl(
      base::WeakPtr<ChromeFileSystemAccessPermissionContext> context,
      const url::Origin& origin,
      const content::PathInfo& path_info,
      HandleType handle_type,
      GrantType type,
      AccessTrigger access_trigger)
      : context_(std::move(context)),
        origin_(origin),
        handle_type_(handle_type),
        type_(type),
        path_info_(path_info),
        access_trigger_(access_trigger) {}

  // FileSystemAccessPermissionGrant:
  PermissionStatus GetStatus() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // TODO(crbug.com/40101962): Determine if this should return denied for
    // guard block, and how ancestor permission should be handled.
    if (status_ == PermissionStatus::ASK && context_ &&
        context_->CanAutoGrantViaPersistentPermission(origin_, path_info_.path,
                                                      handle_type_, type_)) {
      return PermissionStatus::GRANTED;
    }
    return status_;
  }

  PermissionStatus GetActivePermissionStatus() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return status_;
  }

  base::FilePath GetPath() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return path_info_.path;
  }

  std::string GetDisplayName() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return path_info_.display_name;
  }

  // Validates that the requesting frame is authorized to access the File System
  // Access API before checking or granting permissions.
  //
  // Returns a failure outcome if `rfh` is null, embedded within a fenced frame,
  // or executing in a cross-origin or third-party context. Returns base::ok()
  // when the frame context is authorized.
  base::expected<void, PermissionRequestOutcome> ValidateRequestingFrame(
      content::RenderFrameHost* rfh) {
    if (!rfh) {
      return base::unexpected(PermissionRequestOutcome::kInvalidFrame);
    }

    // Fenced frames must not access local file system data or prompt the user.
    if (rfh->IsNestedWithinFencedFrame()) {
      return base::unexpected(PermissionRequestOutcome::kInvalidFrame);
    }

    // Reject third-party iframes and partitioned contexts before checking
    // existing grants. This prevents cross-origin frames from inheriting or
    // upgrading permissions granted to the top-level origin.
    url::Origin embedding_origin = url::Origin::Create(
        permissions::PermissionUtil::GetLastCommittedOriginAsURL(
            rfh->GetMainFrame()));
    if (embedding_origin != origin_ ||
        rfh->GetStorageKey().IsThirdPartyContext()) {
      return base::unexpected(PermissionRequestOutcome::kThirdPartyContext);
    }

    return base::ok();
  }

  void RequestPermission(
      content::GlobalRenderFrameHostId frame_id,
      UserActivationState user_activation_state,
      base::OnceCallback<void(PermissionRequestOutcome)> callback) override {
    RequestPermissionImpl(frame_id, user_activation_state,
                          /*accepted_by_devtools=*/false, std::move(callback));
  }

  void RequestPermissionForPickerAcceptedByDevTools(
      content::GlobalRenderFrameHostId frame_id,
      base::OnceCallback<void(PermissionRequestOutcome)> callback) override {
    RequestPermissionImpl(frame_id, UserActivationState::kNotRequired,
                          /*accepted_by_devtools=*/true, std::move(callback));
  }

  // If `accepted_by_devtools` is true, the request takes the same path as if
  // the user had accepted the prompt, instead of showing it.
  void RequestPermissionImpl(
      content::GlobalRenderFrameHostId frame_id,
      UserActivationState user_activation_state,
      bool accepted_by_devtools,
      base::OnceCallback<void(PermissionRequestOutcome)> callback) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    scoped_refptr<PermissionGrantImpl> self(this);

    content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);

    // Validate the security context of the calling frame before evaluating
    // grants. Cross-origin frames must be rejected even if the target origin
    // already holds an active or persisted grant.
    if (auto validation_result = ValidateRequestingFrame(rfh);
        !validation_result.has_value()) {
      RunCallbackAndRecordPermissionRequestOutcome(std::move(callback),
                                                   validation_result.error());
      return;
    }

    // Check if a permission request has already been processed previously. This
    // check is done first because we don't want to reset the status of a
    // permission if it has already been granted.
    if (GetActivePermissionStatus() != PermissionStatus::ASK || !context_) {
      if (GetActivePermissionStatus() == PermissionStatus::GRANTED) {
        SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
      }
      std::move(callback).Run(PermissionRequestOutcome::kRequestAborted);
      return;
    }

    if (type_ == GrantType::kWrite) {
      ContentSetting content_setting =
          context_->GetWriteGuardContentSetting(origin_);

      // Content setting grants write permission without asking.
      if (content_setting == CONTENT_SETTING_ALLOW) {
        PermissionRequestOutcome outcome =
            PermissionRequestOutcome::kGrantedByContentSetting;
        RecordPermissionRequestOutcome(outcome);
        // May destroy `this`.
        SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
        std::move(callback).Run(outcome);
        return;
      }

      // Content setting blocks write permission.
      if (content_setting == CONTENT_SETTING_BLOCK) {
        PermissionRequestOutcome outcome =
            PermissionRequestOutcome::kBlockedByContentSetting;
        RecordPermissionRequestOutcome(outcome);
        // May destroy `this`.
        SetStatus(PermissionStatus::DENIED,
                  PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
        std::move(callback).Run(outcome);
        return;
      }
    }

    if (context_->CanAutoGrantViaPersistentPermission(origin_, path_info_.path,
                                                      handle_type_, type_)) {
      PermissionRequestOutcome outcome =
          PermissionRequestOutcome::kGrantedByPersistentPermission;
      RecordPermissionRequestOutcome(outcome);
      // May destroy `this`.
      SetStatus(PermissionStatus::GRANTED,
                PersistedPermissionOptions::kUpdatePersistedPermission);
      std::move(callback).Run(outcome);
      return;
    }

    if (context_->CanAutoGrantViaAncestorPersistentPermission(
            origin_, path_info_.path, type_)) {
      PermissionRequestOutcome outcome =
          PermissionRequestOutcome::kGrantedByAncestorPersistentPermission;
      RecordPermissionRequestOutcome(outcome);
      // May destroy `this`.
      SetStatus(PermissionStatus::GRANTED,
                PersistedPermissionOptions::kUpdatePersistedPermission);
      std::move(callback).Run(outcome);
      return;
    }

    // Verify prerequisites for prompting the user. Inactive documents in
    // BackForwardCache or prerendering cannot present dialogs; evict or cancel
    // them to prevent inconsistent UI state.
    if (rfh->IsInactiveAndDisallowActivation(
            content::DisallowActivationReasonId::
                kFileSystemAccessPermissionRequest)) {
      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), PermissionRequestOutcome::kInvalidFrame);
      return;
    }

    // Prevent background permission dialog spam by requiring a user gesture.
    if (user_activation_state == UserActivationState::kRequired &&
        !rfh->HasTransientUserActivation()) {
      // No permission prompts without user activation.
      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), PermissionRequestOutcome::kNoUserActivation);
      return;
    }

    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(rfh);
    if (!web_contents) {
      // Requested from a worker, or a no longer existing tab.
      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), PermissionRequestOutcome::kInvalidFrame);
      return;
    }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
    // A permission request from a webview is normally delegated to its embedder
    // without showing a prompt. However, filesystem permissions are known to be
    // broken:
    // TODO(crbug.com/352520731): Remove this once the bug is fixed.
    // Until that's fixed, we auto-grant for WebUI embedders to enable use cases
    // that need this capability: crbug.com/391586357.
    if (auto* guest = extensions::WebViewGuest::FromRenderFrameHost(rfh);
        guest != nullptr && guest->IsOwnedByWebUI()) {
      PermissionRequestOutcome outcome =
          PermissionRequestOutcome::kGrantedByAncestorPersistentPermission;
      RecordPermissionRequestOutcome(outcome);
      // May destroy `this`.
      SetStatus(PermissionStatus::GRANTED,
                PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      std::move(callback).Run(outcome);
      return;
    }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)

    auto* request_manager =
        FileSystemAccessPermissionRequestManager::FromWebContents(web_contents);
    if (!request_manager) {
      // Extension contexts (popup, side panel) may not have a permission
      // request manager attached. Since the user already explicitly selected a
      // file/folder via the file picker dialog (which is a strong user
      // gesture), we can auto-grant the permission for extensions without
      // showing an additional prompt.
      bool is_extension =
          rfh->GetLastCommittedOrigin().scheme() == "chrome-extension";
      if (is_extension) {
        PermissionRequestOutcome outcome =
            PermissionRequestOutcome::kUserGranted;
        RecordPermissionRequestOutcome(outcome);
        // May destroy `this`.
        SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
        std::move(callback).Run(outcome);
        return;
      }

      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), PermissionRequestOutcome::kRequestAborted);
      return;
    }

    // The request directly follows a directory picker that was answered by a
    // DevTools client. There is no user to answer the prompt, so take the same
    // path as if the user had accepted it. This is done where the prompt would
    // be shown, so that a request that does not get this far ends as usual.
    //
    // This is the prompt for the picked entry, also for a request that would
    // be upgraded to the restore prompt below. Accepting that one restores
    // every earlier permission of the origin and makes them persistent, which
    // is more than the DevTools client accepted.
    if (accepted_by_devtools) {
      // May destroy `this`.
      OnPermissionRequestResult(std::move(callback), PermissionAction::GRANTED);
      return;
    }

    // Drop fullscreen mode so that the user sees the URL bar.
    auto blocker = web_contents->ForSecurityDropFullscreen(
        /*display_id=*/display::kInvalidDisplayId);

    // Exiting fullscreen can run nested message loops during which the
    // permission context may be destroyed, or concurrent operations may have
    // already resolved or changed the grant status away from `ASK` (e.g. user
    // accepted/denied another prompt or permission was revoked/granted). Abort
    // if the prompt is no longer needed or if the context is gone.
    if (!blocker || !context_ ||
        GetActivePermissionStatus() != PermissionStatus::ASK) {
      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), PermissionRequestOutcome::kRequestAborted);
      return;
    }

    // Exiting fullscreen can run nested message loops during which the frame,
    // WebContents, or permission manager could be destroyed or navigated.
    // Re-resolve and validate before proceeding.
    base::expected<FileSystemAccessPermissionRequestManager*,
                   PermissionRequestOutcome>
        request_manager_or_error =
            RevalidateRequestManagerAfterFullscreenDrop(frame_id);
    if (!request_manager_or_error.has_value()) {
      RunCallbackAndRecordPermissionRequestOutcome(
          std::move(callback), request_manager_or_error.error());
      return;
    }
    request_manager = *request_manager_or_error;

    if (context_->IsEligibleToUpgradePermissionRequestToRestorePrompt(
            origin_, path_info_.path, handle_type_, access_trigger_, type_)) {
      std::vector<FileRequestData> request_data_list =
          context_->GetFileRequestDataForRestorePermissionPrompt(origin_);
      request_manager->AddRequest(
          {FileSystemAccessPermissionRequestManager::RequestType::
               kRestorePermissions,
           origin_, request_data_list},
          base::BindOnce(&PermissionGrantImpl::OnRestorePermissionRequestResult,
                         this, std::move(callback)),
          std::move(*blocker));
      return;
    }

    // If a website wants both read and write access, code in content will
    // request those as two separate requests. The |request_manager| will then
    // detect this and combine the two requests into one prompt. As such this
    // code does not have to have any way to request Access::kReadWrite.
    FileRequestData file_request_data = {path_info_, handle_type_,
                                         type_ == GrantType::kRead
                                             ? RequestAccess::kRead
                                             : RequestAccess::kWrite};
    request_manager->AddRequest(
        {FileSystemAccessPermissionRequestManager::RequestType::kNewPermission,
         origin_,
         {file_request_data}},
        base::BindOnce(&PermissionGrantImpl::OnPermissionRequestResult, this,
                       std::move(callback)),
        std::move(*blocker));
  }

  const url::Origin& origin() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return origin_;
  }

  HandleType handle_type() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return handle_type_;
  }

  GrantType type() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return type_;
  }

  // `this` may be destroyed. A `FileSystemAccessPermissionGrant::Observer` may
  // destroy `this` when notified of this the status change.
  void SetStatus(PermissionStatus new_status,
                 PersistedPermissionOptions update_options) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    scoped_refptr<PermissionGrantImpl> self(this);

    auto permission_changed = status_ != new_status;
    status_ = new_status;

    if (context_ &&
        update_options ==
            PersistedPermissionOptions::kUpdatePersistedPermission &&
        base::FeatureList::IsEnabled(
            features::kFileSystemAccessPersistentPermissions)) {
      const std::unique_ptr<Object> object = context_->GetGrantedObject(
          origin_, PathAsPermissionKey(path_info_.path));
      auto opposite_type =
          type_ == GrantType::kRead ? GrantType::kWrite : GrantType::kRead;
      if (new_status == PermissionStatus::GRANTED) {
        if (object) {
          // Persisted permissions include both read and write information in
          // one object. Figure out if the other grant type is already
          // persisted and update the existing one.
          auto type_exists =
              object->value.FindBool(GetGrantKeyFromGrantType(type_))
                  .value_or(false);
          auto opposite_type_exists =
              object->value.FindBool(GetGrantKeyFromGrantType(opposite_type))
                  .value_or(false);
          if (!type_exists && opposite_type_exists) {
            base::DictValue new_object = object->value.Clone();
            new_object.Set(GetGrantKeyFromGrantType(type_), true);
            context_->UpdateObjectPermission(origin_, object->value,
                                             std::move(new_object));
          }
        } else {
          base::DictValue grant = AsValue();
          context_->GrantObjectPermission(origin_, std::move(grant));
        }
        // Update visibility of icon when permission status is granted.
        context_->ScheduleUsageIconUpdate();
      } else if (object) {
        // Permission is not granted anymore. Remove the grant object entirely
        // if only this grant type exists in the grant object; otherwise, remove
        // the grant type key from the grant object.
        auto type_exists =
            object->value.FindBool(GetGrantKeyFromGrantType(type_))
                .value_or(false);
        auto opposite_type_exists =
            object->value.FindBool(GetGrantKeyFromGrantType(opposite_type))
                .value_or(false);
        if (type_exists) {
          if (opposite_type_exists) {
            base::DictValue new_object = object->value.Clone();
            new_object.Remove(GetGrantKeyFromGrantType(type_));
            context_->UpdateObjectPermission(origin_, object->value,
                                             std::move(new_object));
          } else {
            context_->RevokeObjectPermission(origin_, GetKey());
          }
        }
      }
    }

    if (permission_changed) {
      // May destroy `this`.
      NotifyPermissionStatusChanged();
    }
  }

  base::DictValue AsValue() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    base::DictValue value;
    value.Set(kPermissionPathKey, base::FilePathToValue(path_info_.path));
    value.Set(kPermissionDisplayNameKey, path_info_.display_name);
    value.Set(kPermissionIsDirectoryKey,
              handle_type_ == HandleType::kDirectory);
    value.Set(GetGrantKeyFromGrantType(type_), true);
    return value;
  }

  // Updates the in-memory permission grant for the `new_path` in the `grants`
  // map using the same grant from the `old_path`, and removes the grant entry
  // for the `old_path`.
  // If `allow_overwrite` is true, revoke existing destination grants using
  // case-insensitive path matching, except the source grant on case-only moves.
  static void UpdateGrantPath(
      std::map<base::FilePath, raw_ptr<PermissionGrantImpl>>& grants,
      const content::PathInfo& old_path,
      const content::PathInfo& new_path,
      bool allow_overwrite) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
    auto old_path_it = grants.find(old_path.path);
    scoped_refptr<PermissionGrantImpl> grant_to_move =
        old_path_it == grants.end() ? nullptr : old_path_it->second.get();

    if (allow_overwrite) {
      // Revoke every spelling of the destination, even if the source grant is
      // inherited from an ancestor. Keep the source itself for case-only moves.
      // Hold the removed grants alive and finish iterating before notifying
      // observers, which can release other grants in the map.
      std::vector<scoped_refptr<PermissionGrantImpl>> grants_to_revoke;
      std::erase_if(grants, [&](const auto& entry) {
        const auto& [path, grant] = entry;
        if (grant.get() != grant_to_move.get() &&
            IsSamePathIgnoreCase(path, new_path.path)) {
          grants_to_revoke.emplace_back(grant.get());
          return true;
        }
        return false;
      });
      for (const auto& grant : grants_to_revoke) {
        grant->SetStatus(
            PermissionStatus::DENIED,
            // NotifyEntryMoved handles persisted destination grants separately.
            PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      }
    }

    if (!grant_to_move) {
      // There must be an entry for an ancestor of this entry. Nothing to move.
      // TODO(crbug.com/40245144): Consolidate superfluous child grants
      // to support directory moves.
      return;
    }

    // `insert_or_assign` is used when overwriting is allowed, as it will
    // replace any grant that already exists at the destination path. `emplace`
    // is used otherwise to preserve the old behavior of not overwriting
    // existing grants. Update `grants` before `SetPath()` notifies observers,
    // which may destroy the last external reference to `grant_to_move`.
    grants.erase(old_path.path);
    if (allow_overwrite) {
      grants.insert_or_assign(new_path.path, grant_to_move.get());
    } else {
      grants.emplace(new_path.path, grant_to_move.get());
    }

    grant_to_move->SetPath(new_path);
  }

  // Calls `update` on the grant at `path` in `grants`, if present, and returns
  // whether it called `update`.
  static bool UpdateGrant(
      std::map<base::FilePath, raw_ptr<PermissionGrantImpl>>& grants,
      const base::FilePath& path,
      base::FunctionRef<void(const base::FilePath&, PermissionGrantImpl&)>
          update) {
    auto it = grants.find(path);
    if (it == grants.end() || !it->second) {
      return false;
    }
    // Keep the grant alive while `update` runs, since an observer may
    // release its last reference.
    scoped_refptr<PermissionGrantImpl> grant(it->second.get());
    update(path, *grant);
    return true;
  }

  // Calls `update` on each grant in `grants` whose path satisfies `predicate`,
  // and returns whether it called `update`. `update` may notify observers, and
  // an observer may release or replace any grant, which erases its entry from
  // `grants`. So this collects the matching paths first and looks each one up
  // again, instead of holding an iterator into `grants` across `update`.
  // Looking up by path also skips a replaced grant, which must stay `DENIED`.
  static bool UpdateGrants(
      std::map<base::FilePath, raw_ptr<PermissionGrantImpl>>& grants,
      base::FunctionRef<bool(const base::FilePath&)> predicate,
      base::FunctionRef<void(const base::FilePath&, PermissionGrantImpl&)>
          update) {
    std::vector<base::FilePath> paths;
    for (const auto& [path, grant] : grants) {
      if (grant && predicate(path)) {
        paths.push_back(path);
      }
    }
    bool updated = false;
    for (const base::FilePath& path : paths) {
      if (UpdateGrant(grants, path, update)) {
        updated = true;
      }
    }
    return updated;
  }

  // Downgrades the in-memory read permission grant. This is different from
  // ChromeFileSystemAccessPermissionContext::RevokeGrant in that this method
  // does not reset the persisted permission state.
  void DowngradeActiveReadGrant() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (GetActivePermissionStatus() != PermissionStatus::GRANTED) {
      return;
    }

    // Updates the in-memory status of the grant synchronously. This ensures
    // that any existing handle instances that hold a `scoped_refptr` to this
    // grant will immediately see the updated permission status.
    //
    // The status is set to `DENIED` instead of `ASK`. This is critical to
    // prevent a race condition. The race may occur in
    // `PermissionGrantImpl::GetStatus()`, which checks
    // `CanAutoGrantViaPersistentPermission()` if the in-memory status is
    // `ASK`. Because the on-disk persisted permission is updated
    // asynchronously after a `remove()`, a subsequent query for a new handle
    // (e.g., from IndexedDB) could read the stale on-disk state and
    // incorrectly return `GRANTED`.
    SetStatus(PermissionStatus::DENIED,
              PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
  }

 protected:
  ~PermissionGrantImpl() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (context_) {
      context_->PermissionGrantDestroyed(this);
    }
  }

 private:
  void OnPermissionRequestResult(
      base::OnceCallback<void(PermissionRequestOutcome)> callback,
      PermissionAction result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (context_) {
      context_->UpdateGrantsOnPermissionRequestResult(origin_);
    }

    switch (result) {
      case PermissionAction::GRANTED: {
        PermissionRequestOutcome outcome =
            PermissionRequestOutcome::kUserGranted;
        RecordPermissionRequestOutcome(outcome);
        // May destroy `this`.
        SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
        std::move(callback).Run(outcome);
        break;
      }
      case PermissionAction::DENIED: {
        PermissionRequestOutcome outcome =
            PermissionRequestOutcome::kUserDenied;
        RecordPermissionRequestOutcome(outcome);
        // May destroy `this`.
        SetStatus(PermissionStatus::DENIED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
        std::move(callback).Run(outcome);
        break;
      }
      case PermissionAction::DISMISSED:
      case PermissionAction::IGNORED:
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback), PermissionRequestOutcome::kUserDismissed);
        break;
      case PermissionAction::REVOKED:
      case PermissionAction::GRANTED_ONCE:
        NOTREACHED();
    }
  }

  void OnRestorePermissionRequestResult(
      base::OnceCallback<void(PermissionRequestOutcome)> callback,
      PermissionAction result) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (!context_) {
      std::move(callback).Run(PermissionRequestOutcome::kRequestAborted);
      return;
    }

    // TODO(crbug.com/40101962): Consider adding more `PermissionRequestOutcome`
    // types to account for "restore every time" case and invalid state case.

    if (context_->GetPersistedGrantType(origin_) !=
        PersistedGrantType::kDormant) {
      // User may have enabled the extended permission, or the persisted grant
      // status is changed while the prompt is shown.
      std::move(callback).Run(PermissionRequestOutcome::kRequestAborted);
      return;
    }

    switch (result) {
      case PermissionAction::GRANTED:
        context_->OnRestorePermissionAllowedEveryTime(origin_);
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
            RestorePermissionPromptOutcome::kAllowed);
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback),
            PermissionRequestOutcome::kGrantedByRestorePrompt);
        break;
      case PermissionAction::GRANTED_ONCE:
        context_->OnRestorePermissionAllowedOnce(origin_);
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
            RestorePermissionPromptOutcome::kAllowedOnce);
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback),
            PermissionRequestOutcome::kGrantedByRestorePrompt);
        break;
      case PermissionAction::DENIED:
        context_->OnRestorePermissionDeniedOrDismissed(origin_);
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
            RestorePermissionPromptOutcome::kRejected);
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback), PermissionRequestOutcome::kUserDenied);
        break;
      case PermissionAction::DISMISSED:
        context_->OnRestorePermissionDeniedOrDismissed(origin_);
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
            RestorePermissionPromptOutcome::kDismissed);
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback), PermissionRequestOutcome::kUserDismissed);
        break;
      case PermissionAction::IGNORED:
        // TODO(crbug.com/40101962): This action is not user-detectable,
        // consider replacing `PermissionRequestOutcome` with a more
        // appropriate type.
        context_->OnRestorePermissionIgnored(origin_);
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.RestorePermissionPromptOutcome",
            RestorePermissionPromptOutcome::kIgnored);
        RunCallbackAndRecordPermissionRequestOutcome(
            std::move(callback), PermissionRequestOutcome::kRequestAborted);
        break;
      case PermissionAction::REVOKED:
        NOTREACHED();
    }
  }

  void RecordPermissionRequestOutcome(PermissionRequestOutcome outcome) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (context_ &&
        (outcome ==
             PermissionRequestOutcome::kGrantedByAncestorPersistentPermission ||
         outcome == PermissionRequestOutcome::kGrantedByPersistentPermission ||
         outcome == PermissionRequestOutcome::kGrantedByRestorePrompt)) {
      context_->ScheduleUsageIconUpdate();
    }
    if (type_ == GrantType::kWrite) {
      base::UmaHistogramEnumeration(
          "Storage.FileSystemAccess.WritePermissionRequestOutcome", outcome);
      if (handle_type_ == HandleType::kDirectory) {
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.WritePermissionRequestOutcome.Directory",
            outcome);
      } else {
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.WritePermissionRequestOutcome.File",
            outcome);
      }
    } else {
      base::UmaHistogramEnumeration(
          "Storage.FileSystemAccess.ReadPermissionRequestOutcome", outcome);
      if (handle_type_ == HandleType::kDirectory) {
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.ReadPermissionRequestOutcome.Directory",
            outcome);
      } else {
        base::UmaHistogramEnumeration(
            "Storage.FileSystemAccess.ReadPermissionRequestOutcome.File",
            outcome);
      }
    }
  }

  void RunCallbackAndRecordPermissionRequestOutcome(
      base::OnceCallback<void(PermissionRequestOutcome)> callback,
      PermissionRequestOutcome outcome) {
    RecordPermissionRequestOutcome(outcome);

    std::move(callback).Run(outcome);
  }

  std::string_view GetKey() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return PathAsPermissionKey(path_info_.path);
  }

  void SetPath(const content::PathInfo& new_path) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    scoped_refptr<PermissionGrantImpl> self(this);

    if (path_info_ == new_path) {
      return;
    }

    path_info_ = new_path;

    // May destroy `this`.
    NotifyPermissionStatusChanged();
  }

 private:
  // Re-validates the RenderFrameHost, WebContents, embedding origin, and
  // permission request manager after exiting fullscreen mode.
  //
  // Exiting fullscreen mode can invoke nested modal message loops on some
  // platforms. During these loops, events such as tab closure or navigation
  // can asynchronously destroy the RenderFrameHost, WebContents, or the
  // permission manager.
  //
  // Returns the active `FileSystemAccessPermissionRequestManager` on success,
  // or a `PermissionRequestOutcome` error if the frame or context became
  // invalid.
  base::expected<FileSystemAccessPermissionRequestManager*,
                 PermissionRequestOutcome>
  RevalidateRequestManagerAfterFullscreenDrop(
      content::GlobalRenderFrameHostId frame_id) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
    if (!rfh ||
        rfh->IsInactiveAndDisallowActivation(
            content::DisallowActivationReasonId::
                kFileSystemAccessPermissionRequest) ||
        rfh->IsNestedWithinFencedFrame()) {
      return base::unexpected(PermissionRequestOutcome::kInvalidFrame);
    }

    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(rfh);
    if (!web_contents) {
      return base::unexpected(PermissionRequestOutcome::kInvalidFrame);
    }

    url::Origin embedding_origin = url::Origin::Create(
        permissions::PermissionUtil::GetLastCommittedOriginAsURL(
            rfh->GetMainFrame()));
    if (embedding_origin != origin_ ||
        rfh->GetStorageKey().IsThirdPartyContext()) {
      return base::unexpected(PermissionRequestOutcome::kThirdPartyContext);
    }

    auto* request_manager =
        FileSystemAccessPermissionRequestManager::FromWebContents(web_contents);
    if (!request_manager) {
      return base::unexpected(PermissionRequestOutcome::kRequestAborted);
    }

    return request_manager;
  }

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtr<ChromeFileSystemAccessPermissionContext> const context_;
  const url::Origin origin_;
  const HandleType handle_type_;
  const GrantType type_;
  // `path_info_.path` can be updated if the entry is moved.
  content::PathInfo path_info_;
  const AccessTrigger access_trigger_;

  // This member should only be updated via SetStatus(), to make sure
  // observers are properly notified about any change in status.
  PermissionStatus status_ = PermissionStatus::ASK;
};

struct ChromeFileSystemAccessPermissionContext::OriginState {
  // Raw pointers, owned collectively by all the handles that reference this
  // grant. When last reference goes away this state is cleared as well by
  // PermissionGrantDestroyed().
  std::map<base::FilePath, raw_ptr<PermissionGrantImpl>> read_grants;
  std::map<base::FilePath, raw_ptr<PermissionGrantImpl>> write_grants;

  // Stores paths whose read grants have been downgraded to ASK after a
  // remove() call and are eligible for restoration.
  std::set<base::FilePath> downgraded_read_paths;

  PersistedGrantStatus persisted_grant_status = PersistedGrantStatus::kLoaded;

  // Cached data about whether this origin has an actively installed web app.
  // This is used to determine the origin's extended permission eligibility.
  WebAppInstallStatus web_app_install_status = WebAppInstallStatus::kUnknown;

  // Timer that is triggered whenever the user navigates away from this origin.
  // This is used to give a website a little bit of time for background work
  // before revoking all permissions for the origin.
  std::unique_ptr<base::RetainingOneShotTimer> cleanup_timer;
};

ChromeFileSystemAccessPermissionContext::BlockPathRules::BlockPathRules() =
    default;
ChromeFileSystemAccessPermissionContext::BlockPathRules::~BlockPathRules() =
    default;
ChromeFileSystemAccessPermissionContext::BlockPathRules::BlockPathRules(
    const BlockPathRules& other) = default;
ChromeFileSystemAccessPermissionContext::BlockPathRules&
ChromeFileSystemAccessPermissionContext::BlockPathRules::operator=(
    const BlockPathRules& other) = default;

ChromeFileSystemAccessPermissionContext::
    ChromeFileSystemAccessPermissionContext(content::BrowserContext* context,
                                            const base::Clock* clock)
    : ObjectPermissionContextBase(
          ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
          ContentSettingsType::FILE_SYSTEM_ACCESS_CHOOSER_DATA,
          HostContentSettingsMapFactory::GetForProfile(context)),
      profile_(context),
      clock_(clock),
      should_normalize_file_path_(base::FeatureList::IsEnabled(
          features::kFileSystemAccessSymbolicLinkCheck)) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
  content_settings_ = base::WrapRefCounted(
      HostContentSettingsMapFactory::GetForProfile(profile_));

#if BUILDFLAG(IS_ANDROID)
  one_time_permissions_tracker_.Observe(
      OneTimePermissionsTrackerFactory::GetForBrowserContext(context));
#else
  auto* provider = web_app::WebAppProvider::GetForWebApps(
      Profile::FromBrowserContext(profile_));
  if (provider) {
    install_manager_observation_.Observe(&provider->install_manager());
  }
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    one_time_permissions_tracker_.Observe(
        OneTimePermissionsTrackerFactory::GetForBrowserContext(context));

    // Deprecated persisted permission objects contains a timestamp key, used
    // in old implementation. Revoke them so that the state is reset for the new
    // persisted permission implementation.
    std::set<url::Origin> origins =
        ObjectPermissionContextBase::GetOriginsWithGrants();
    for (const auto& origin : origins) {
      for (const auto& object :
           ObjectPermissionContextBase::GetGrantedObjects(origin)) {
        if (object->value.contains(kDeprecatedPermissionLastUsedTimeKey)) {
          RevokeObjectPermission(origin, GetKeyForObject(object->value));
        }
      }
    }
  }
#endif
}

ChromeFileSystemAccessPermissionContext::
    ~ChromeFileSystemAccessPermissionContext() = default;

void ChromeFileSystemAccessPermissionContext::InitializeBlockPaths() {
  // This method should only be called when the `block_path_rules_status_` are
  // not initialized.
  CHECK_EQ(block_path_rules_status_, ChromeFileSystemAccessPermissionContext::
                                         BlockPathRulesStatus::kNotInitialized);
  InitializeBlockPathsInternal();
}

void ChromeFileSystemAccessPermissionContext::InitializeBlockPathsInternal() {
  block_path_rules_status_ = BlockPathRulesStatus::kInitializationStarted;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&GenerateBlockPaths, should_normalize_file_path_),
      base::BindOnce(&ChromeFileSystemAccessPermissionContext::UpdateBlockPaths,
                     weak_factory_.GetWeakPtr()));
}

void ChromeFileSystemAccessPermissionContext::ResetBlockPathsForTesting() {
  InitializeBlockPathsInternal();
}

void ChromeFileSystemAccessPermissionContext::UpdateBlockPaths(
    std::unique_ptr<BlockPathRules> block_path_rules) {
  block_path_rules_ = std::move(block_path_rules);
  block_path_rules_status_ = BlockPathRulesStatus::kInitialized;
  block_rules_check_callbacks_.Notify(*block_path_rules_.get());
}

bool ChromeFileSystemAccessPermissionContext::RevokeActiveGrants(
    const url::Origin& origin,
    const base::FilePath& file_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  bool grant_revoked = false;

  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it != active_permissions_map_.end()) {
    OriginState& origin_state = origin_it->second;

    auto revoke = [](const base::FilePath&, PermissionGrantImpl& grant) {
      grant.SetStatus(
          PermissionStatus::ASK,
          PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
    };
    if (file_path.empty()) {
      if (!origin_state.downgraded_read_paths.empty()) {
        origin_state.downgraded_read_paths.clear();
        grant_revoked = true;
      }
      auto all = [](const base::FilePath&) { return true; };
      if (PermissionGrantImpl::UpdateGrants(origin_state.read_grants, all,
                                            revoke)) {
        grant_revoked = true;
      }
      if (PermissionGrantImpl::UpdateGrants(origin_state.write_grants, all,
                                            revoke)) {
        grant_revoked = true;
      }
      // Only update `persisted_grant_status` if the state has not already been
      // set via tab backgrounding.
      if (origin_state.persisted_grant_status !=
          PersistedGrantStatus::kBackgrounded) {
        origin_state.persisted_grant_status = PersistedGrantStatus::kLoaded;
      }
    } else {
      if (origin_state.downgraded_read_paths.erase(file_path)) {
        grant_revoked = true;
      }
      if (PermissionGrantImpl::UpdateGrant(origin_state.read_grants, file_path,
                                           revoke)) {
        grant_revoked = true;
      }
      if (PermissionGrantImpl::UpdateGrant(origin_state.write_grants, file_path,
                                           revoke)) {
        grant_revoked = true;
      }
    }
  }
  return grant_revoked;
}

void ChromeFileSystemAccessPermissionContext::RevokeAllActiveGrants() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (auto& [origin, origin_state] : active_permissions_map_) {
    origin_state.downgraded_read_paths.clear();

    // Only update `persisted_grant_status` if the state has not already been
    // set via tab backgrounding. We do this before iterating over grants so
    // `FileSystemAccessPermissionGrant::Observer`s can update their state
    // correctly.
    if (origin_state.persisted_grant_status !=
        PersistedGrantStatus::kBackgrounded) {
      origin_state.persisted_grant_status = PersistedGrantStatus::kLoaded;
    }

    auto all = [](const base::FilePath&) { return true; };
    auto revoke = [](const base::FilePath&, PermissionGrantImpl& grant) {
      grant.SetStatus(
          PermissionStatus::ASK,
          PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
    };
    PermissionGrantImpl::UpdateGrants(origin_state.read_grants, all, revoke);
    PermissionGrantImpl::UpdateGrants(origin_state.write_grants, all, revoke);
  }
}

scoped_refptr<content::FileSystemAccessPermissionGrant>
ChromeFileSystemAccessPermissionContext::GetReadPermissionGrant(
    const url::Origin& origin,
    const content::PathInfo& path_info,
    HandleType handle_type,
    AccessTrigger access_trigger) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // operator[] might insert a new OriginState in |active_permissions_map_|,
  // but that is exactly what we want.
  auto& origin_state = active_permissions_map_[origin];
  auto existing_grant_it = origin_state.read_grants.find(path_info.path);
  scoped_refptr<PermissionGrantImpl> grant =
      existing_grant_it != origin_state.read_grants.end()
          ? existing_grant_it->second.get()
          : nullptr;

  if (grant && grant->handle_type() != handle_type) {
    // |path| changed from being a directory to being a file or vice versa,
    // don't just re-use the existing grant but revoke the old grant before
    // creating a new grant.
    origin_state.read_grants.erase(existing_grant_it);
    grant->SetStatus(PermissionStatus::DENIED,
                     PersistedPermissionOptions::kUpdatePersistedPermission);
    grant.reset();
  }

  bool creating_new_grant = !grant;
  if (creating_new_grant) {
    grant = base::MakeRefCounted<PermissionGrantImpl>(
        weak_factory_.GetWeakPtr(), origin, path_info, handle_type,
        GrantType::kRead, access_trigger);
    origin_state.read_grants[path_info.path] = grant.get();
  }

  const ContentSetting content_setting = GetReadGuardContentSetting(origin);
  switch (content_setting) {
    case CONTENT_SETTING_ALLOW:
      // Don't persist permissions when the origin is allowlisted.
      grant->SetStatus(
          PermissionStatus::GRANTED,
          PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      break;
    case CONTENT_SETTING_ASK:
      // If a parent directory is already readable this new grant should also be
      // readable.
      if (creating_new_grant && AncestorHasActivePermission(
                                    origin, path_info.path, GrantType::kRead)) {
        grant->SetStatus(
            PermissionStatus::GRANTED,
            PersistedPermissionOptions::kUpdatePersistedPermission);
        break;
      }
      switch (access_trigger) {
        case AccessTrigger::kOpen:
        case AccessTrigger::kSave:
          // Open and Save dialog only grant read access for individual files.
          if (handle_type == HandleType::kDirectory) {
            break;
          }
          [[fallthrough]];
        case AccessTrigger::kDragAndDrop:
          // Drag&drop grants read access for all handles.
          grant->SetStatus(
              PermissionStatus::GRANTED,
              PersistedPermissionOptions::kUpdatePersistedPermission);
          break;
        case AccessTrigger::kLoadFromStorage:
        case AccessTrigger::kProgrammaticRead:
        case AccessTrigger::kProgrammaticWrite:
          break;
      }
      break;
    case CONTENT_SETTING_BLOCK:
      // Don't bother revoking persisted permissions. If the permissions have
      // not yet expired when the ContentSettingValue is changed, they will
      // effectively be reinstated.
      if (creating_new_grant) {
        grant->SetStatus(
            PermissionStatus::DENIED,
            PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      } else {
        // We won't revoke permission to an existing grant.
      }
      break;
    default:
      NOTREACHED();
  }

  if (HasGrantedActivePermissionStatus(grant.get())) {
    ScheduleUsageIconUpdate();
  }

  return grant;
}

scoped_refptr<content::FileSystemAccessPermissionGrant>
ChromeFileSystemAccessPermissionContext::GetWritePermissionGrant(
    const url::Origin& origin,
    const content::PathInfo& path_info,
    HandleType handle_type,
    AccessTrigger access_trigger) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // operator[] might insert a new OriginState in |active_permissions_map_|,
  // but that is exactly what we want.
  auto& origin_state = active_permissions_map_[origin];
  auto existing_grant_it = origin_state.write_grants.find(path_info.path);
  scoped_refptr<PermissionGrantImpl> grant =
      existing_grant_it != origin_state.write_grants.end()
          ? existing_grant_it->second.get()
          : nullptr;

  if (grant && grant->handle_type() != handle_type) {
    // |path| changed from being a directory to being a file or vice versa,
    // don't just re-use the existing grant but revoke the old grant before
    // creating a new grant.
    origin_state.write_grants.erase(existing_grant_it);
    grant->SetStatus(PermissionStatus::DENIED,
                     PersistedPermissionOptions::kUpdatePersistedPermission);
    grant.reset();
  }

  bool creating_new_grant = !grant;
  if (creating_new_grant) {
    grant = base::MakeRefCounted<PermissionGrantImpl>(
        weak_factory_.GetWeakPtr(), origin, path_info, handle_type,
        GrantType::kWrite, access_trigger);
    origin_state.write_grants[path_info.path] = grant.get();
  }

  const ContentSetting content_setting = GetWriteGuardContentSetting(origin);
  switch (content_setting) {
    case CONTENT_SETTING_ALLOW:
      // Don't persist permissions when the origin is allowlisted.
      grant->SetStatus(
          PermissionStatus::GRANTED,
          PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      break;
    case CONTENT_SETTING_ASK:
      // If a parent directory is already writable this new grant should also be
      // writable.
      if (creating_new_grant &&
          AncestorHasActivePermission(origin, path_info.path,
                                      GrantType::kWrite)) {
        grant->SetStatus(
            PermissionStatus::GRANTED,
            PersistedPermissionOptions::kUpdatePersistedPermission);
        break;
      }
      switch (access_trigger) {
        case AccessTrigger::kSave:
          // Only automatically grant write access for save dialogs.
          grant->SetStatus(
              PermissionStatus::GRANTED,
              PersistedPermissionOptions::kUpdatePersistedPermission);
          break;
        case AccessTrigger::kOpen:
        case AccessTrigger::kDragAndDrop:
        case AccessTrigger::kLoadFromStorage:
        case AccessTrigger::kProgrammaticRead:
        case AccessTrigger::kProgrammaticWrite:
          break;
      }
      break;
    case CONTENT_SETTING_BLOCK:
      // Don't bother revoking persisted permissions. If the permissions have
      // not yet expired when the ContentSettingValue is changed, they will
      // effectively be reinstated.
      if (creating_new_grant) {
        grant->SetStatus(
            PermissionStatus::DENIED,
            PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      } else {
        // We won't revoke permission to an existing grant.
      }
      break;
    default:
      NOTREACHED();
  }

  if (HasGrantedActivePermissionStatus(grant.get())) {
    ScheduleUsageIconUpdate();
  }

  return grant;
}

// Return extended permission grants for an origin.
std::vector<std::unique_ptr<permissions::ObjectPermissionContextBase::Object>>
ChromeFileSystemAccessPermissionContext::GetExtendedPersistedObjects(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (GetPersistedGrantType(origin) == PersistedGrantType::kExtended) {
    // When the origin has extended permission enabled, all permissions objects
    // represent extended grants.
    return ObjectPermissionContextBase::GetGrantedObjects(origin);
  }

  return {};
}

// Returns extended grants or active grants for an origin.
std::vector<std::unique_ptr<permissions::ObjectPermissionContextBase::Object>>
ChromeFileSystemAccessPermissionContext::GetGrantedObjects(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto persisted_grant_type = GetPersistedGrantType(origin);
  if (persisted_grant_type == PersistedGrantType::kExtended ||
      persisted_grant_type == PersistedGrantType::kShadow) {
    // Objects stored in content settings map via `ObjectPermissionContextBase`
    // represent a valid set of grants, if origin has extended or shadow grants.
    // In the case of shadow grants, it should be matching the set of active
    // permission map, but it may not have `PermissionStatus::GRANTED`, if the
    // page is refreshed and `FileSystemAccessPermissionGrant` is
    // garbage-collected, hence returning shadow grant objects directly here.
    return ObjectPermissionContextBase::GetGrantedObjects(origin);
  }

  // Otherwise, a valid set of grants are stored in the in-memory map
  // |active_permissions_map_|.
  // TODO(crbug.com/40276567): Update iteration logic below to handle the case
  // of write-only permission grants.
  std::vector<std::unique_ptr<Object>> objects;
  auto it = active_permissions_map_.find(origin);
  if (it != active_permissions_map_.end()) {
    for (const auto& grant : it->second.read_grants) {
      if (HasGrantedActivePermissionStatus(grant.second)) {
        auto value = grant.second->AsValue();

        // Persisted permissions include both read and write information in
        // one object. If a write grant for this origin/path exists, then
        // update the value to store a writable key as well.
        const auto& file_path = grant.first;
        auto write_grant_it = it->second.write_grants.find(file_path);
        if (write_grant_it != it->second.write_grants.end() &&
            HasGrantedActivePermissionStatus(write_grant_it->second)) {
          value.Set(kPermissionWritableKey, true);
        }

        objects.push_back(std::make_unique<Object>(
            origin, base::Value(std::move(value)),
            content_settings::SettingSource::kUser, IsOffTheRecord()));
      }
    }
  }

  return objects;
}

// Returns all origins' extended grants or active grants.
std::vector<std::unique_ptr<permissions::ObjectPermissionContextBase::Object>>
ChromeFileSystemAccessPermissionContext::GetAllGrantedObjects() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::vector<std::unique_ptr<Object>> all_objects;
  for (const auto& origin : GetOriginsWithGrants()) {
    auto objects = GetGrantedObjects(origin);
    std::ranges::move(objects, std::back_inserter(all_objects));
  }

  return all_objects;
}

// Returns origins that have either extended grants or active grants.
std::set<url::Origin>
ChromeFileSystemAccessPermissionContext::GetOriginsWithGrants() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::set<url::Origin> origins;

  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    // Get origins with extended permissions.
    for (const url::Origin& origin :
         ObjectPermissionContextBase::GetOriginsWithGrants()) {
      if (OriginHasExtendedPermission(origin)) {
        origins.insert(origin);
      }
    }
  }

  // Add origins that have active, granted permission grants.
  for (const auto& it : active_permissions_map_) {
    if (std::ranges::any_of(it.second.read_grants,
                            [&](const auto& grant) {
                              return HasGrantedActivePermissionStatus(
                                  grant.second);
                            }) ||
        std::ranges::any_of(it.second.write_grants, [&](const auto& grant) {
          return HasGrantedActivePermissionStatus(grant.second);
        })) {
      origins.insert(it.first);
    }
  }

  return origins;
}

std::string ChromeFileSystemAccessPermissionContext::GetKeyForObject(
    const base::DictValue& object) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto optional_path =
      base::ValueToFilePath(object.Find(kPermissionPathKey));
  CHECK(optional_path, base::NotFatalUntil::M161);
  return std::string(PathAsPermissionKey(optional_path.value()));
}

bool ChromeFileSystemAccessPermissionContext::IsValidObject(
    const base::DictValue& dict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (dict.size() < 3 || dict.size() > 5) {
    return false;
  }

  // At least one of the readable/writable keys needs to be set.
  if (!dict.FindBool(kPermissionWritableKey) &&
      !dict.FindBool(kPermissionReadableKey)) {
    return false;
  }

  if (!dict.contains(kPermissionPathKey) ||
      !dict.FindBool(kPermissionIsDirectoryKey) ||
      dict.contains(kDeprecatedPermissionLastUsedTimeKey)) {
    return false;
  }

  return true;
}

std::u16string ChromeFileSystemAccessPermissionContext::GetObjectDisplayName(
    const base::DictValue& object) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto optional_path =
      base::ValueToFilePath(object.Find(kPermissionPathKey));
  CHECK(optional_path, base::NotFatalUntil::M161);
  return optional_path->LossyDisplayName();
}

// `ObjectPermissionContextBase` reads the raw write guard from
// `HostContentSettingsMap` to gate persisted-object lookups
// (`GetGrantedObjects()`, `GrantObjectPermission()`, ...). Route it through
// `GetWriteGuardContentSetting()` so the user-`ALLOW` -> `ASK` downgrade is
// applied consistently there too.
bool ChromeFileSystemAccessPermissionContext::CanRequestObjectPermission(
    const url::Origin& origin) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetWriteGuardContentSetting(origin) == CONTENT_SETTING_ASK;
}

ContentSetting
ChromeFileSystemAccessPermissionContext::GetReadGuardContentSetting(
    const url::Origin& origin) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetGuardContentSetting(*content_settings_, origin,
                                ContentSettingsType::FILE_SYSTEM_READ_GUARD);
}

ContentSetting
ChromeFileSystemAccessPermissionContext::GetWriteGuardContentSetting(
    const url::Origin& origin) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetGuardContentSetting(*content_settings_, origin,
                                ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);
}

std::vector<base::FilePath>
ChromeFileSystemAccessPermissionContext::GetGrantedPaths(
    const url::Origin& origin) {
  return base::ToVector(GetGrantedObjects(origin), [](const auto& object) {
    const auto* path = object->value.Find(kPermissionPathKey);
    CHECK(path, base::NotFatalUntil::M161);
    return base::ValueToFilePath(path).value();
  });
}

bool ChromeFileSystemAccessPermissionContext::CanObtainReadPermission(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetReadGuardContentSetting(origin) == CONTENT_SETTING_ASK ||
         GetReadGuardContentSetting(origin) == CONTENT_SETTING_ALLOW;
}

bool ChromeFileSystemAccessPermissionContext::CanObtainWritePermission(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetWriteGuardContentSetting(origin) == CONTENT_SETTING_ASK ||
         GetWriteGuardContentSetting(origin) == CONTENT_SETTING_ALLOW;
}

bool ChromeFileSystemAccessPermissionContext::IsFileTypeDangerous(
    const base::FilePath& path) {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  return GetFileTypeDangerLevel(path) ==
         safe_browsing::DownloadFileType::DANGEROUS;
#else
  return false;
#endif
}

void ChromeFileSystemAccessPermissionContext::ConfirmSensitiveEntryAccess(
    const url::Origin& origin,
    const content::PathInfo& path_info,
    HandleType handle_type,
    AccessTrigger access_trigger,
    content::GlobalRenderFrameHostId frame_id,
    base::OnceCallback<void(SensitiveEntryResult)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const base::TimeTicks start_time = base::TimeTicks::Now();

  auto after_blocklist_check_callback = base::BindOnce(
      &ChromeFileSystemAccessPermissionContext::DidCheckPathAgainstBlocklist,
      GetWeakPtr(), origin, path_info, handle_type, access_trigger, frame_id,
      start_time, std::move(callback));
  CheckPathAgainstBlocklist(path_info, handle_type, access_trigger,
                            std::move(after_blocklist_check_callback));
}

void ChromeFileSystemAccessPermissionContext::CheckPathsAgainstEnterprisePolicy(
    std::vector<content::PathInfo> entries,
    content::GlobalRenderFrameHostId frame_id,
    EntriesAllowedByEnterprisePolicyCallback callback) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  // Get WebContents pointer in order to perform enterprise content analysis.
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
  content::WebContents* web_contents = nullptr;
  if (!entries.empty()) {
    if (rfh && rfh->IsActive()) {
      web_contents = content::WebContents::FromRenderFrameHost(rfh);
    }
  }

  if (!web_contents) {
    std::move(callback).Run(std::move(entries));
    return;
  }

  Profile* browser_profile = Profile::FromBrowserContext(profile());
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  if (!enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
          browser_profile, web_contents->GetLastCommittedURL(), &data,
          enterprise_connectors::AnalysisConnector::FILE_ATTACHED)) {
    std::move(callback).Run(std::move(entries));
    return;
  }

  data.reason =
      enterprise_connectors::ContentAnalysisRequest::FILE_PICKER_DIALOG;
  data.initiating_frame_id = frame_id;

#if BUILDFLAG(IS_CHROMEOS)
  storage::FileSystemContext* file_system_context = nullptr;
  if (rfh) {
    content::SiteInstance* site_instance = rfh->GetSiteInstance();
    if (site_instance && browser_profile) {
      file_system_context = browser_profile->GetStoragePartition(site_instance)
                                ->GetFileSystemContext();
    }
  }
  storage::ExternalMountPoints* mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
#endif

  // Resolve virtual paths for kExternal files to their physical paths
  // so they can be scanned, but keep the original entries (with virtual paths)
  // to return to the caller.
  data.paths.reserve(entries.size());
  for (const auto& entry : entries) {
    base::FilePath path_to_scan = entry.path;
#if BUILDFLAG(IS_CHROMEOS)
    if (entry.type == content::PathType::kExternal) {
      base::FilePath resolved_path = GetExternalPath(
          browser_profile, file_system_context, mount_points, entry.path);
      if (!resolved_path.empty()) {
        path_to_scan = std::move(resolved_path);
      }
    }
#endif  // BUILDFLAG(IS_CHROMEOS)
    data.paths.push_back(std::move(path_to_scan));
  }

  // CreateForFilesInWebContents() only handles real OS files. Any kExternal
  // entries that failed to resolve can't be opened by the scanner, so they are
  // reported as unscanned and reconciled based on the policy's default action
  // (fail-open or fail-closed). See
  // ContentAnalysisDelegateUnresolvedFileBrowserTest.
  enterprise_connectors::ContentAnalysisDelegate::CreateForFilesInWebContents(
      web_contents, std::move(data),
      base::BindOnce(
          &ChromeFileSystemAccessPermissionContext::OnContentAnalysisComplete,
          weak_factory_.GetWeakPtr(), std::move(entries), std::move(callback)),
      enterprise_connectors::DeepScanAccessPoint::UPLOAD);
#else
  std::move(callback).Run(std::move(entries));
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

// TODO(crbug.com/534804380): Remove the unused `paths` parameter.
void ChromeFileSystemAccessPermissionContext::OnContentAnalysisComplete(
    std::vector<content::PathInfo> entries,
    EntriesAllowedByEnterprisePolicyCallback callback,
    std::vector<base::FilePath> paths,
    std::vector<bool> allowed) {
  CHECK_EQ(paths.size(), allowed.size());
  CHECK_EQ(paths.size(), entries.size());

  std::vector<content::PathInfo> result_entries;
  for (size_t i = 0; i < paths.size(); ++i) {
    if (allowed[i]) {
      result_entries.emplace_back(entries[i].type, std::move(entries[i].path),
                                  std::move(entries[i].display_name));
    }
  }

  std::move(callback).Run(std::move(result_entries));
}

#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

void ChromeFileSystemAccessPermissionContext::
    CheckShouldBlockAccessToPathAndReply(
        base::FilePath path,
        HandleType handle_type,
        AccessTrigger access_trigger,
        std::vector<BlockPathRule> extra_rules,
        base::OnceCallback<void(bool)> callback,
        BlockPathRules block_path_rules) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ShouldBlockAccessToPath, should_normalize_file_path_,
                     std::move(path), handle_type, access_trigger,
                     std::move(extra_rules), std::move(block_path_rules),
                     profile_path_override_.value_or(profile_->GetPath())),
      std::move(callback));
}

void ChromeFileSystemAccessPermissionContext::CheckPathAgainstBlocklist(
    const content::PathInfo& path_info,
    HandleType handle_type,
    AccessTrigger access_trigger,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (path_info.type == content::PathType::kExternal) {
    std::move(callback).Run(/*should_block=*/false);
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  // The only check for content-URIs is that they are not from an internal
  // FileProvider.
  if (path_info.path.IsContentUri()) {
    base::ContentUriOwner owner = base::ResolveContentUriOwner(path_info.path);
    std::move(callback).Run(
        owner == base::ContentUriOwner::kExportedFromCurrentApp ||
        owner == base::ContentUriOwner::kNonExportedFromCurrentApp);
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  // Unlike the DIR_USER_DATA check, this handles the --user-data-dir override.
  // We check for the user data dir in two different ways: directly, via the
  // profile manager, where it exists (it does not in unit tests), and via the
  // profile's directory, assuming the profile dir is a child of the user data
  // dir.
  std::vector<BlockPathRule> extra_rules;
  extra_rules.emplace_back(profile_->GetPath().DirName(),
                           BlockType::kBlockAllChildren);
  if (g_browser_process->profile_manager()) {
    extra_rules.emplace_back(
        g_browser_process->profile_manager()->user_data_dir(),
        BlockType::kBlockAllChildren);
  }

  switch (block_path_rules_status_) {
    case BlockPathRulesStatus::kInitialized:
      // If the `block_path_rules_status_` is already initilizaed, we can just
      // post the task to a anonymous blocking traits.
      CheckShouldBlockAccessToPathAndReply(
          path_info.path, handle_type, access_trigger, std::move(extra_rules),
          std::move(callback), *block_path_rules_.get());
      return;

    case BlockPathRulesStatus::kNotInitialized:
      // If the `block_path_rules_status_` is `kNotInitialized`, lazy initialize
      // the `block_path_rules_`.
      // This will make the status `kInitializationStarted`, so fallthrough to
      // the next block.
      InitializeBlockPaths();
      [[fallthrough]];

    case BlockPathRulesStatus::kInitializationStarted:
      // The check must be performed after the rules initialization is done.
      block_rules_check_subscription_.push_back(
          block_rules_check_callbacks_.Add(base::BindOnce(
              &ChromeFileSystemAccessPermissionContext::
                  CheckShouldBlockAccessToPathAndReply,
              weak_factory_.GetWeakPtr(), path_info.path, handle_type,
              access_trigger, std::move(extra_rules), std::move(callback))));
      break;
  }
}

void ChromeFileSystemAccessPermissionContext::PerformAfterWriteChecks(
    std::unique_ptr<content::FileSystemAccessWriteItem> item,
    content::GlobalRenderFrameHostId frame_id,
    base::OnceCallback<void(AfterWriteCheckResult)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          &DoSafeBrowsingCheckOnUIThread, weak_factory_.GetWeakPtr(), frame_id,
          std::move(item),
          base::BindOnce(
              [](scoped_refptr<base::TaskRunner> task_runner,
                 base::OnceCallback<void(AfterWriteCheckResult result)>
                     callback,
                 safe_browsing::DownloadCheckResult result) {
                task_runner->PostTask(
                    FROM_HERE,
                    base::BindOnce(std::move(callback),
                                   InterpretSafeBrowsingResult(result)));
              },
              base::SequencedTaskRunner::GetCurrentDefault(),
              std::move(callback))));
#else
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::OnceCallback<void(AfterWriteCheckResult result)> callback) {
            std::move(callback).Run(AfterWriteCheckResult::kAllow);
          },
          std::move(callback)));
#endif
}

base::expected<void, std::string>
ChromeFileSystemAccessPermissionContext::CanShowFilePicker(
    content::RenderFrameHost* rfh) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
  // Because permission is scoped to profile, <webview> and <controlledframe>,
  // despite having isolated StoragePartition, will share File System Access
  // permission with the rest of the profile. Therefore, we want to disable FSA
  // for these contexts. However, <webview> is allowed to use FSA in avoidance
  // of breaking existing usage.
  if (auto* guest = extensions::WebViewGuest::FromRenderFrameHost(rfh);
      guest != nullptr) {
    // Disables file picker for <controlledframe> but allows <webview> to use
    // it.
    // TODO(crbug.com/40066989): Fix origin-keyed permission sharing between
    // <webview> and rest of profile.
    if (guest->IsOwnedByControlledFrameEmbedder()) {
      return base::unexpected(kDefaultNotAllowedMessage);
    }
    return base::ok();
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)

  // Because permission is scoped to the profile, guest contexts (like
  // <controlledframe> and SlimWebView), despite having isolated
  // StoragePartitions, would share File System Access permissions with the rest
  // of the profile. Therefore, we disable File System Access for guest
  // contexts. Note that on desktop, <webview> is explicitly allowed to use FSA
  // in the block above to avoid breaking existing usage.
  if (rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest()) {
#if BUILDFLAG(IS_ANDROID)
    // Allow Glic guest contexts to use File System Access API file pickers.
    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(rfh);
    if (glic::IsGlicGuest(web_contents) &&
        glic::GetGuestOrigin(rfh->GetBrowserContext())
            .IsSameOriginWith(rfh->GetLastCommittedOrigin())) {
      return base::ok();
    }
#endif  // BUILDFLAG(IS_ANDROID)
    return base::unexpected(kDefaultNotAllowedMessage);
  }

  // Disable any other non-default StoragePartition contexts. However, unique
  // schemes (e.g. isolated-app://) are exempt here.
  if (rfh->GetStoragePartition() !=
          rfh->GetBrowserContext()->GetDefaultStoragePartition() &&
      rfh->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return base::unexpected(kDefaultNotAllowedMessage);
  }

  return base::ok();
}

void ChromeFileSystemAccessPermissionContext::DidCheckPathAgainstBlocklist(
    const url::Origin& origin,
    const content::PathInfo& path_info,
    HandleType handle_type,
    AccessTrigger access_trigger,
    content::GlobalRenderFrameHostId frame_id,
    const base::TimeTicks start_time,
    base::OnceCallback<void(SensitiveEntryResult)> callback,
    bool should_block) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::UmaHistogramTimes(
      "Storage.FileSystemAccess.ConfirmSensitiveEntryAccessDuration",
      base::TimeTicks::Now() - start_time);

  if (access_trigger == AccessTrigger::kProgrammaticRead ||
      access_trigger == AccessTrigger::kProgrammaticWrite) {
    std::move(callback).Run(should_block ? SensitiveEntryResult::kAbort
                                         : SensitiveEntryResult::kAllowed);
    return;
  }

  if (should_block) {
    auto result_callback =
        base::BindPostTaskToCurrentDefault(std::move(callback));
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ShowFileSystemAccessRestrictedDirectoryDialogOnUIThread, frame_id,
            origin, handle_type,
            /*allow_retry=*/access_trigger != AccessTrigger::kDragAndDrop,
            std::move(result_callback)));
    return;
  }

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // If attempting to save a file with a dangerous extension, prompt the user
  // to make them confirm they actually want to save the file.
  if (handle_type == HandleType::kFile &&
      access_trigger == AccessTrigger::kSave) {
    // See https://crbug.com/40059513#comment5 for justification for why we show
    // the prompt if `danger_level` is ALLOW_ON_USER_GESTURE as well as
    // DANGEROUS.
    auto danger_level = GetFileTypeDangerLevel(path_info.path);
    if (danger_level == safe_browsing::DownloadFileType::DANGEROUS ||
        danger_level ==
            safe_browsing::DownloadFileType::ALLOW_ON_USER_GESTURE) {
      auto result_callback =
          base::BindPostTaskToCurrentDefault(std::move(callback));
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(&ShowFileSystemAccessDangerousFileDialogOnUIThread,
                         frame_id, origin, path_info,
                         std::move(result_callback)));
      return;
    }
  }
#endif

  std::move(callback).Run(SensitiveEntryResult::kAllowed);
}

void ChromeFileSystemAccessPermissionContext::MaybeEvictEntries(
    base::DictValue& dict) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  size_t num_candidates = dict.size();
  if (dict.contains(kDefaultLastPickedDirectoryKey)) {
    num_candidates--;
  }

  if (num_candidates <= max_ids_per_origin_) {
    return;
  }

  const size_t entries_to_remove = num_candidates - max_ids_per_origin_;
  std::vector<std::pair<base::Time, std::string>> oldest_entries;
  oldest_entries.reserve(entries_to_remove);

  for (auto entry : dict) {
    // Don't evict the default ID.
    if (entry.first == kDefaultLastPickedDirectoryKey) {
      continue;
    }
    // If the data is corrupted and `entry.second` is for some reason not a
    // dict, it should be first in line for eviction.
    auto timestamp = base::Time::Min();
    if (base::DictValue* as_dict = entry.second.GetIfDict()) {
      timestamp = base::ValueToTime(as_dict->Find(kTimestampKey))
                      .value_or(base::Time::Min());
    }

    if (oldest_entries.size() < entries_to_remove) {
      oldest_entries.emplace_back(timestamp, entry.first);
      if (oldest_entries.size() == entries_to_remove) {
        std::ranges::make_heap(oldest_entries);
      }
    } else if (timestamp < oldest_entries.front().first) {
      std::ranges::pop_heap(oldest_entries);
      oldest_entries.back() = {timestamp, entry.first};
      std::ranges::push_heap(oldest_entries);
    }
  }

  for (const auto& entry : oldest_entries) {
    bool did_remove_entry = dict.Remove(entry.second);
    CHECK(did_remove_entry, base::NotFatalUntil::M161);
  }
}

void ChromeFileSystemAccessPermissionContext::SetLastPickedDirectory(
    const url::Origin& origin,
    const std::string& id,
    const content::PathInfo& path_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::Value value = content_settings()->GetWebsiteSetting(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_LAST_PICKED_DIRECTORY,
      /*info=*/nullptr);
  if (!value.is_dict()) {
    value = base::Value(base::Value::Type::DICT);
  }

  base::DictValue& dict = value.GetDict();
  // Create an entry into the nested dictionary.
  base::DictValue entry;
  entry.Set(kPathKey, base::FilePathToValue(path_info.path));
  entry.Set(kPathTypeKey, static_cast<int>(path_info.type));
  entry.Set(kDisplayNameKey, path_info.display_name);
  entry.Set(kTimestampKey, base::TimeToValue(clock_->Now()));

  dict.Set(GenerateLastPickedDirectoryKey(id), std::move(entry));

  MaybeEvictEntries(dict);

  content_settings_->SetWebsiteSettingDefaultScope(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_LAST_PICKED_DIRECTORY,
      base::Value(std::move(dict)));
}

content::PathInfo
ChromeFileSystemAccessPermissionContext::GetLastPickedDirectory(
    const url::Origin& origin,
    const std::string& id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::Value value = content_settings()->GetWebsiteSetting(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_LAST_PICKED_DIRECTORY,
      /*info=*/nullptr);

  content::PathInfo path_info;
  const auto* dict = value.GetIfDict();
  if (!dict) {
    return path_info;
  }

  const auto* entry = dict->FindDict(GenerateLastPickedDirectoryKey(id));
  if (!entry) {
    return path_info;
  }

  auto type_int = entry->FindInt(kPathTypeKey)
                      .value_or(static_cast<int>(content::PathType::kLocal));
  path_info.type = type_int == static_cast<int>(content::PathType::kExternal)
                       ? content::PathType::kExternal
                       : content::PathType::kLocal;
  path_info.path =
      base::ValueToFilePath(entry->Find(kPathKey)).value_or(base::FilePath());
  path_info.display_name = StringOrEmpty(entry->FindString(kDisplayNameKey));
  return path_info;
}

base::FilePath
ChromeFileSystemAccessPermissionContext::GetWellKnownDirectoryPath(
    blink::mojom::WellKnownDirectory directory,
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // PDF viewer uses the default Download directory set in browser, if possible.
  if (directory == blink::mojom::WellKnownDirectory::kDirDownloads &&
      IsPdfExtensionOrigin(origin)) {
    base::FilePath profile_download_path =
        DownloadPrefs::FromBrowserContext(profile())->DownloadPath();
    if (!profile_download_path.empty()) {
      return profile_download_path;
    }
  }

  int key = base::PATH_START;
  switch (directory) {
    case blink::mojom::WellKnownDirectory::kDirDesktop:
      key = base::DIR_USER_DESKTOP;
      break;
    case blink::mojom::WellKnownDirectory::kDirDocuments:
      key = chrome::DIR_USER_DOCUMENTS;
      break;
    case blink::mojom::WellKnownDirectory::kDirDownloads:
      key = chrome::DIR_DEFAULT_DOWNLOADS;
      break;
    case blink::mojom::WellKnownDirectory::kDirMusic:
      key = chrome::DIR_USER_MUSIC;
      break;
    case blink::mojom::WellKnownDirectory::kDirPictures:
      key = chrome::DIR_USER_PICTURES;
      break;
    case blink::mojom::WellKnownDirectory::kDirVideos:
      key = chrome::DIR_USER_VIDEOS;
      break;
  }
  base::FilePath directory_path;
  base::PathService::Get(key, &directory_path);
  return directory_path;
}

std::u16string ChromeFileSystemAccessPermissionContext::GetPickerTitle(
    const blink::mojom::FilePickerOptionsPtr& options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Returning the empty string will fall back to the platform default for the
  // given picker type.
  std::u16string title;
  switch (options->type_specific_options->which()) {
    case blink::mojom::TypeSpecificFilePickerOptionsUnion::Tag::
        kDirectoryPickerOptions:
      title = l10n_util::GetStringUTF16(
          options->type_specific_options->get_directory_picker_options()
                      ->permission_mode ==
                  blink::mojom::FileSystemAccessPermissionMode::kReadWrite
              ? IDS_FILE_SYSTEM_ACCESS_CHOOSER_OPEN_WRITABLE_DIRECTORY_TITLE
              : IDS_FILE_SYSTEM_ACCESS_CHOOSER_OPEN_READABLE_DIRECTORY_TITLE);
      break;
    case blink::mojom::TypeSpecificFilePickerOptionsUnion::Tag::
        kSaveFilePickerOptions:
      title = l10n_util::GetStringUTF16(
          IDS_FILE_SYSTEM_ACCESS_CHOOSER_OPEN_SAVE_FILE_TITLE);
      break;
    case blink::mojom::TypeSpecificFilePickerOptionsUnion::Tag::
        kOpenFilePickerOptions:
      title = l10n_util::GetStringUTF16(
          options->type_specific_options->get_open_file_picker_options()
                  ->can_select_multiple_files
              ? IDS_FILE_SYSTEM_ACCESS_CHOOSER_OPEN_READABLE_FILES_TITLE
              : IDS_FILE_SYSTEM_ACCESS_CHOOSER_OPEN_READABLE_FILE_TITLE);
      break;
  }
  return title;
}

void ChromeFileSystemAccessPermissionContext::NotifyEntryMoved(
    const url::Origin& origin,
    const content::PathInfo& old_path,
    const content::PathInfo& new_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (old_path == new_path) {
    return;
  }

  // It's possible `new_path` already has existing persistent permission.
  // See crbug.com/423663220.
  bool allow_overwrite = base::FeatureList::IsEnabled(
      features::kFileSystemAccessMoveWithOverwrite);

  bool updated = false;
  if (allow_overwrite &&
      base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    // A destination grant can outlive all its handles. Revoke persisted aliases
    // even without a persisted source grant, before notifying active grants.
    // Preserve the source object so it can be migrated for a case-only move.
    for (const auto& object :
         ObjectPermissionContextBase::GetGrantedObjects(origin)) {
      std::optional<base::FilePath> path =
          base::ValueToFilePath(object->value.Find(kPermissionPathKey));
      if (path && *path != old_path.path &&
          IsSamePathIgnoreCase(*path, new_path.path)) {
        RevokeObjectPermission(origin, object->value);
        updated = true;
      }
    }
  }

  bool old_path_was_downgraded = false;
  auto it = active_permissions_map_.find(origin);
  if (it != active_permissions_map_.end()) {
    // TODO(crbug.com/40245144): Consolidate superfluous child grants.
    PermissionGrantImpl::UpdateGrantPath(it->second.write_grants, old_path,
                                         new_path, allow_overwrite);
    PermissionGrantImpl::UpdateGrantPath(it->second.read_grants, old_path,
                                         new_path, allow_overwrite);
    if (base::FeatureList::IsEnabled(
            blink::features::kFileSystemAccessRevokeReadOnRemove)) {
      auto& downgraded_paths = it->second.downgraded_read_paths;
      // Save the source state before clearing destination aliases, including
      // when this is a case-only rename.
      old_path_was_downgraded = downgraded_paths.erase(old_path.path) != 0;
      if (allow_overwrite) {
        std::erase_if(downgraded_paths, [&](const base::FilePath& path) {
          return IsSamePathIgnoreCase(path, new_path.path);
        });
      }
      if (old_path_was_downgraded) {
        // Carry only the moved entry's state, so a later write can restore it.
        downgraded_paths.insert(new_path.path);
      }
    }
    updated = true;
  }
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    // Active grants are a subset of persisted grants, so we also need to update
    // persisted grants, in case it's not covered by `UpdateGrantPath()` above.
    const std::unique_ptr<Object> object =
        GetGrantedObject(origin, PathAsPermissionKey(old_path.path));
    if (object) {
      base::DictValue new_object = object->value.Clone();
      new_object.Set(kPermissionPathKey, base::FilePathToValue(new_path.path));
      new_object.Set(kPermissionDisplayNameKey, new_path.display_name);
      UpdateObjectPermission(origin, object->value, std::move(new_object));
      updated = true;
    }
  }

  if (updated) {
    ScheduleUsageIconUpdate();
  }

  if (base::FeatureList::IsEnabled(
          blink::features::kFileSystemAccessRevokeReadOnRemove) &&
      !old_path_was_downgraded) {
    // Only restore if the moved entry was readable at `old_path`; otherwise
    // the origin has not authored the content now at `new_path`.
    MaybeRestoreReadPermission(origin, new_path.path);
  }
}

void ChromeFileSystemAccessPermissionContext::NotifyEntryRemovalAttempted(
    const url::Origin& origin,
    const content::PathInfo& path) {
  CHECK(base::FeatureList::IsEnabled(
      blink::features::kFileSystemAccessRevokeReadOnRemove));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (AncestorHasActivePermission(origin, path.path, GrantType::kRead)) {
    // If `path` has an active read grant inherited from its ancestor, don't
    // downgrade its permission, as it will still get ancestor grant by default.
    return;
  }

  const std::vector<base::FilePath::StringType> path_components =
      path.path.GetComponents();
  auto is_path_or_descendant = [&](const base::FilePath& file_path) {
    return IsPathOrDescendantIgnoreCase(path.path, path_components, file_path);
  };

  bool updated = false;
  auto it = active_permissions_map_.find(origin);
  if (it != active_permissions_map_.end()) {
    auto& origin_state = it->second;
    // Always insert the target path itself into downgraded read paths.
    origin_state.downgraded_read_paths.insert(path.path);
    updated = true;

    // Revoke active read grants for the target entry and its descendants.
    PermissionGrantImpl::UpdateGrants(
        origin_state.read_grants, is_path_or_descendant,
        [&origin_state](const base::FilePath& grant_path,
                        PermissionGrantImpl& grant) {
          origin_state.downgraded_read_paths.insert(grant_path);
          grant.DowngradeActiveReadGrant();
        });
  }

  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    // Active grants are a subset of persisted grants, so we also need to update
    // persisted grants, which is not covered by `DowngradeActiveReadGrant()`
    // above.
    // Revoke persisted read grants for the target entry and its descendants.
    for (const auto& object : GetGrantedObjects(origin)) {
      std::optional<base::FilePath> grant_path =
          base::ValueToFilePath(object->value.Find(kPermissionPathKey));
      if (!grant_path || !is_path_or_descendant(*grant_path)) {
        continue;
      }

      base::DictValue new_object = object->value.Clone();
      new_object.Set(GetGrantKeyFromGrantType(GrantType::kRead), false);
      UpdateObjectPermission(origin, object->value, std::move(new_object));
      updated = true;
    }
  }

  if (updated) {
    ScheduleUsageIconUpdate();
  }
}

void ChromeFileSystemAccessPermissionContext::NotifyEntryModified(
    const url::Origin& origin,
    const content::PathInfo& path) {
  CHECK(base::FeatureList::IsEnabled(
      blink::features::kFileSystemAccessRevokeReadOnRemove));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  MaybeRestoreReadPermission(origin, path.path);
}

void ChromeFileSystemAccessPermissionContext::MaybeRestoreReadPermission(
    const url::Origin& origin,
    const base::FilePath& path) {
  auto it = active_permissions_map_.find(origin);
  if (it == active_permissions_map_.end()) {
    return;
  }
  OriginState& origin_state = it->second;

  // Return early if the path was not previously downgraded.
  if (!origin_state.downgraded_read_paths.erase(path)) {
    return;
  }

  // Set the grant's status back to GRANTED if it was previously downgraded.
  auto grant_it = origin_state.read_grants.find(path);
  // Exclude the case where the path does not exist in the read_grants map.
  if (grant_it != origin_state.read_grants.end()) {
    // Since `NotifyEntryRemovalAttempted()` revokes both the active and
    // persistent read permissions, restore both to ensure consistency.
    grant_it->second->SetStatus(
        PermissionStatus::GRANTED,
        PersistedPermissionOptions::kUpdatePersistedPermission);
  }
}

void ChromeFileSystemAccessPermissionContext::
    OnFileCreatedFromShowSaveFilePicker(const GURL& file_picker_binding_context,
                                        const storage::FileSystemURL& url) {
  file_created_from_show_save_file_picker_callback_list_.Notify(
      file_picker_binding_context, url);
}

base::CallbackListSubscription ChromeFileSystemAccessPermissionContext::
    AddFileCreatedFromShowSaveFilePickerCallback(
        FileCreatedFromShowSaveFilePickerCallbackList::CallbackType callback) {
  return file_created_from_show_save_file_picker_callback_list_.Add(
      std::move(callback));
}

ChromeFileSystemAccessPermissionContext::Grants
ChromeFileSystemAccessPermissionContext::ConvertObjectsToGrants(
    std::vector<std::unique_ptr<Object>> objects) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ChromeFileSystemAccessPermissionContext::Grants grants;

  for (const auto& object : objects) {
    if (!IsValidObject(object->value)) {
      continue;
    }

    const base::DictValue& object_dict = object->value;
    const base::FilePath path =
        base::ValueToFilePath(object_dict.Find(kPermissionPathKey)).value();
    std::string display_name =
        StringOrEmpty(object_dict.FindString(kPermissionDisplayNameKey));
    if (display_name.empty()) {
      display_name = path.BaseName().AsUTF8Unsafe();
    }
    if (path.empty() || display_name.empty()) {
      continue;
    }
    HandleType handle_type =
        object_dict.FindBool(kPermissionIsDirectoryKey).value()
            ? HandleType::kDirectory
            : HandleType::kFile;
    bool is_write_grant =
        object_dict.FindBool(kPermissionWritableKey).value_or(false);
    bool is_read_grant =
        object_dict.FindBool(kPermissionReadableKey).value_or(false);

    if (handle_type == HandleType::kDirectory) {
      if (is_write_grant &&
          !PathInfosContains(grants.directory_write_grants, path)) {
        grants.directory_write_grants.emplace_back(path, display_name);
      }
      if (is_read_grant &&
          !PathInfosContains(grants.directory_read_grants, path)) {
        grants.directory_read_grants.emplace_back(path, display_name);
      }
    }
    if (handle_type == HandleType::kFile) {
      if (is_write_grant &&
          !PathInfosContains(grants.file_write_grants, path)) {
        grants.file_write_grants.emplace_back(path, display_name);
      }
      if (is_read_grant && !PathInfosContains(grants.file_read_grants, path)) {
        grants.file_read_grants.emplace_back(path, display_name);
      }
    }
  }

  return grants;
}

void ChromeFileSystemAccessPermissionContext::
    CreatePersistedGrantsFromActiveGrants(const url::Origin& origin) {
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    auto origin_it = active_permissions_map_.find(origin);
    if (origin_it != active_permissions_map_.end()) {
      OriginState& origin_state = origin_it->second;
      for (auto& read_grant : origin_state.read_grants) {
        if (HasGrantedActivePermissionStatus(read_grant.second)) {
          read_grant.second->SetStatus(
              PermissionStatus::GRANTED,
              PersistedPermissionOptions::kUpdatePersistedPermission);
        }
      }
      for (auto& write_grant : origin_state.write_grants) {
        if (HasGrantedActivePermissionStatus(write_grant.second)) {
          write_grant.second->SetStatus(
              PermissionStatus::GRANTED,
              PersistedPermissionOptions::kUpdatePersistedPermission);
        }
      }
    }
  }
}

void ChromeFileSystemAccessPermissionContext::RevokeGrant(
    const url::Origin& origin,
    const base::FilePath& file_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  bool grant_revoked = false;
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    auto key = PathAsPermissionKey(file_path);
    const std::unique_ptr<Object> object = GetGrantedObject(origin, key);
    if (object) {
      RevokeObjectPermission(origin, key);
      grant_revoked = true;
    }
  }

  if (RevokeActiveGrants(origin, file_path)) {
    grant_revoked = true;
  }

  if (grant_revoked) {
    ScheduleUsageIconUpdate();
  }
}

void ChromeFileSystemAccessPermissionContext::RevokeGrants(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  bool grant_revoked = false;
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    grant_revoked =
        ObjectPermissionContextBase::RevokeObjectPermissions(origin);
    content_settings_->SetContentSettingDefaultScope(
        origin.GetURL(), origin.GetURL(),
        ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION,
        ContentSetting::CONTENT_SETTING_DEFAULT);
  }

  if (RevokeActiveGrants(origin)) {
    grant_revoked = true;
  }

  if (grant_revoked) {
    ScheduleUsageIconUpdate();
  }
}

bool ChromeFileSystemAccessPermissionContext::OriginHasReadAccess(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // First, check if an origin has read access granted via active permissions.
  auto it = active_permissions_map_.find(origin);
  if (it != active_permissions_map_.end()) {
    return std::ranges::any_of(it->second.read_grants, [&](const auto& grant) {
      return HasGrantedActivePermissionStatus(grant.second);
    });
  }
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }

  // Check if an origin has read access granted via extended permissions.
  std::vector<std::unique_ptr<Object>> extended_grant_objects =
      GetExtendedPersistedObjects(origin);
  if (extended_grant_objects.empty()) {
    return false;
  }
  return std::ranges::any_of(extended_grant_objects, [&](const auto& grant) {
    return grant->value.FindBool(kPermissionReadableKey).value_or(false);
  });
}

bool ChromeFileSystemAccessPermissionContext::OriginHasWriteAccess(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // First, check if an origin has write access granted via active permissions.
  auto it = active_permissions_map_.find(origin);
  if (it != active_permissions_map_.end()) {
    return std::ranges::any_of(it->second.write_grants, [&](const auto& grant) {
      return HasGrantedActivePermissionStatus(grant.second);
    });
  }
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }

  // Check if an origin has write access granted via extended permissions.
  std::vector<std::unique_ptr<Object>> extended_grant_objects =
      GetExtendedPersistedObjects(origin);
  if (extended_grant_objects.empty()) {
    return false;
  }
  return std::ranges::any_of(extended_grant_objects, [&](const auto& grant) {
    return grant->value.FindBool(kPermissionWritableKey).value_or(false);
  });
}

// All tabs for a given origin have been backgrounded or cleared in the past
// 16 hours. When this happens, we update the given origin's `OriginState` to
// note that all tabs were recently backgrounded.
void ChromeFileSystemAccessPermissionContext::OnAllTabsInBackgroundTimerExpired(
    const url::Origin& origin,
    const OneTimePermissionsTrackerObserver::BackgroundExpiryType&
        expiry_type) {
  if (
#if !BUILDFLAG(IS_ANDROID)
      !base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions) ||
#endif
      expiry_type != BackgroundExpiryType::kLongTimeout) {
    return;
  }
  SetPersistedGrantStatus(origin, PersistedGrantStatus::kBackgrounded);
  if (RevokeActiveGrants(origin)) {
    permissions::PermissionUmaUtil::RecordOneTimePermissionEvent(
        ContentSettingsType::FILE_SYSTEM_WRITE_GUARD,
        permissions::OneTimePermissionEvent::EXPIRED_IN_BACKGROUND);
    ScheduleUsageIconUpdate();
  }
}

void ChromeFileSystemAccessPermissionContext::OnLastPageFromOriginClosed(
    const url::Origin& origin) {
  CleanupPermissions(origin);
}

void ChromeFileSystemAccessPermissionContext::OnShutdown() {
  one_time_permissions_tracker_.Reset();
}

#if !BUILDFLAG(IS_ANDROID)
void ChromeFileSystemAccessPermissionContext::OnWebAppInstalled(
    const webapps::AppId& app_id) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return;
  }

  auto* provider = web_app::WebAppProvider::GetForWebApps(
      Profile::FromBrowserContext(profile()));
  const auto& registrar = provider->registrar_unsafe();
  // TODO(crbug.com/340952100): Evaluate call sites of IsInstallState for
  // correctness.
  if (registrar.GetInstallState(app_id) !=
      web_app::proto::InstallState::INSTALLED_WITH_OS_INTEGRATION) {
    return;
  }

  // TODO(crbug.com/40283362): Ensure that `GetAppScope` retrieves the correct
  // GURL when Scope Extensions is launched, which allows web apps to have more
  // than one origin as a scope.
  const auto gurl = registrar.GetAppScope(app_id);
  if (!gurl.is_valid()) {
    return;
  }
  const auto origin = url::Origin::Create(gurl);
  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it == active_permissions_map_.end()) {
    // Ignore the origin if it does not have any active permissions.
    return;
  }

  // Update the cache value for web app state.
  OriginState& origin_state = origin_it->second;
  origin_state.web_app_install_status = WebAppInstallStatus::kInstalled;

  // Update the persisted grants, if needed.
  auto content_setting_value = content_settings_->GetContentSetting(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION);
  if (content_setting_value == ContentSetting::CONTENT_SETTING_ALLOW ||
      content_setting_value == ContentSetting::CONTENT_SETTING_BLOCK) {
    // The user has already enabled or disabled extended permissions from the
    // Restore Prompt or Page Info bubble. Installing a WebApp should not
    // change the extended permission state.
    return;
  }
  UpgradeToExtendedPermission(origin);
}

void ChromeFileSystemAccessPermissionContext::OnWebAppInstalledWithOsHooks(
    const webapps::AppId& app_id) {
  // TODO(crbug.com/340952100): Remove the method after the InstallState is
  // saved in the database & available from OnWebAppInstalled.
  OnWebAppInstalled(app_id);
}

void ChromeFileSystemAccessPermissionContext::OnWebAppWillBeUninstalled(
    const webapps::AppId& app_id) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return;
  }

  auto* provider = web_app::WebAppProvider::GetForWebApps(
      Profile::FromBrowserContext(profile()));
  const auto& registrar = provider->registrar_unsafe();
  auto gurl = registrar.GetAppScope(app_id);
  if (!gurl.is_valid()) {
    return;
  }
  const auto origin = url::Origin::Create(gurl);
  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it == active_permissions_map_.end()) {
    // Ignore the origin if it does not have any active permission.
    return;
  }

  // Update the cache value for web app state.
  OriginState& origin_state = origin_it->second;
  origin_state.web_app_install_status = WebAppInstallStatus::kUninstalled;

  // Update the persisted grants, if needed.
  auto content_setting_value = content_settings_->GetContentSetting(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION);
  if (content_setting_value == ContentSetting::CONTENT_SETTING_ALLOW ||
      content_setting_value == ContentSetting::CONTENT_SETTING_BLOCK) {
    // The user has already enabled or disabled extended permissions from the
    // Restore Prompt or Page Info bubble. Uninstalling a WebApp should not
    // change the extended permission state.
    return;
  }
  RemoveExtendedPermission(origin);
}

void ChromeFileSystemAccessPermissionContext::
    OnWebAppInstallManagerDestroyed() {
  install_manager_observation_.Reset();
}
#endif

void ChromeFileSystemAccessPermissionContext::NavigatedAwayFromOrigin(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    auto it = active_permissions_map_.find(origin);
    // If we have no permissions for the origin, there is nothing to do.
    if (it == active_permissions_map_.end()) {
      return;
    }

    // Start a timer to possibly clean up permissions for this origin.
    if (!it->second.cleanup_timer) {
      it->second.cleanup_timer = std::make_unique<base::RetainingOneShotTimer>(
          FROM_HERE, kPermissionRevocationTimeout,
          base::BindRepeating(
              &ChromeFileSystemAccessPermissionContext::MaybeCleanupPermissions,
              base::Unretained(this), origin));
    }
    it->second.cleanup_timer->Reset();
  }
}

void ChromeFileSystemAccessPermissionContext::TriggerTimersForTesting() {
  for (const auto& it : active_permissions_map_) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (it.second.cleanup_timer) {
      auto task = it.second.cleanup_timer->user_task();
      it.second.cleanup_timer->Stop();
      task.Run();
    }
  }
}

void ChromeFileSystemAccessPermissionContext::MaybeCleanupPermissions(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Iterate over all top-level frames by iterating over all tabs in all browser
  // windows. This also counts PWAs in windows without tab strips.
#if BUILDFLAG(IS_ANDROID)
  bool found_origin = false;
  TabModelList::ForEach(
      Profile::FromBrowserContext(profile()), [&](TabModel* tabs) {
        int tab_count = tabs->GetTabCount();
        for (int i = 0; i < tab_count; ++i) {
          content::WebContents* web_contents = tabs->GetWebContentsAt(i);
          if (!web_contents) {
            continue;
          }
          url::Origin tab_origin = url::Origin::Create(
              permissions::PermissionUtil::GetLastCommittedOriginAsURL(
                  web_contents->GetPrimaryMainFrame()));
          // Found a tab for this origin, so early exit and don't revoke grants.
          if (tab_origin == origin) {
            found_origin = true;
            return false;
          }
        }
        return true;
      });
  if (found_origin) {
    return;
  }
#else
  bool found_origin = false;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this, &origin,
       &found_origin](BrowserWindowInterface* browser_window_interface) {
        if (browser_window_interface->GetProfile() != profile()) {
          return true;
        }
        TabStripModel* tabs = browser_window_interface->GetTabStripModel();
        int tab_count = tabs->count();
        for (int i = 0; i < tab_count; ++i) {
          content::WebContents* web_contents = tabs->GetWebContentsAt(i);
          if (!web_contents) {
            continue;
          }
          url::Origin tab_origin = url::Origin::Create(
              permissions::PermissionUtil::GetLastCommittedOriginAsURL(
                  web_contents->GetPrimaryMainFrame()));
          // Found a tab for this origin, so early exit and don't revoke grants.
          if (tab_origin == origin) {
            found_origin = true;
            return false;
          }
        }
        return true;
      });
  if (found_origin) {
    return;
  }
#endif

  CleanupPermissions(origin);
}

void ChromeFileSystemAccessPermissionContext::CleanupPermissions(
    const url::Origin& origin) {
  // TODO(crbug.com/40101962): Remove this custom implementation to handle site
  // navigation, with the launch of Persistent Permissions.
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    // Clear the grants that should not be carried across sessions.
    if (!OriginHasExtendedPermission(origin) &&
        GetPersistedGrantStatus(origin) == PersistedGrantStatus::kLoaded) {
      RevokeObjectPermissions(origin);
    }
    // Reset the persisted grant status to the default state.
    SetPersistedGrantStatus(origin, PersistedGrantStatus::kLoaded);
  }
  // Revoke the active grants, setting the status to `ASK`.
  if (RevokeActiveGrants(origin)) {
    ScheduleUsageIconUpdate();
  }
}

void ChromeFileSystemAccessPermissionContext::
    OnRestorePermissionAllowedEveryTime(const url::Origin& origin) {
  UpdateGrantsOnRestorePermissionAllowed(origin);
  content_settings_->SetContentSettingDefaultScope(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION,
      ContentSetting::CONTENT_SETTING_ALLOW);
}

void ChromeFileSystemAccessPermissionContext::OnRestorePermissionAllowedOnce(
    const url::Origin& origin) {
  UpdateGrantsOnRestorePermissionAllowed(origin);
}

void ChromeFileSystemAccessPermissionContext::
    UpdateGrantsOnRestorePermissionAllowed(const url::Origin& origin) {
  // Set `PersistedGrantStatus::kCurrent` so that Persisted grants are now
  // updated from dormant grants to extended/shadow grants.
  SetPersistedGrantStatus(origin, PersistedGrantStatus::kCurrent);

  auto it = active_permissions_map_.find(origin);
  if (it == active_permissions_map_.end()) {
    return;
  }
  // Use the persisted grants to find the matching active permission, and
  // set it to `granted`.
  for (const auto& dormant_grant :
       ObjectPermissionContextBase::GetGrantedObjects(origin)) {
    const base::DictValue& object_dict = dormant_grant->value;
    base::FilePath path =
        base::ValueToFilePath(object_dict.Find(kPermissionPathKey)).value();
    auto handle_type = object_dict.FindBool(kPermissionIsDirectoryKey).value()
                           ? HandleType::kDirectory
                           : HandleType::kFile;
    if (object_dict.FindBool(kPermissionReadableKey).value_or(false)) {
      auto read_grant_it = it->second.read_grants.find(path);
      if (read_grant_it != it->second.read_grants.end() &&
          read_grant_it->second &&
          read_grant_it->second->handle_type() == handle_type) {
        read_grant_it->second->SetStatus(
            PermissionStatus::GRANTED,
            PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      }
    }
    if (object_dict.FindBool(kPermissionWritableKey).value_or(false)) {
      auto write_grant_it = it->second.write_grants.find(path);
      if (write_grant_it != it->second.write_grants.end() &&
          write_grant_it->second &&
          write_grant_it->second->handle_type() == handle_type) {
        write_grant_it->second->SetStatus(
            PermissionStatus::GRANTED,
            PersistedPermissionOptions::kDoNotUpdatePersistedPermission);
      }
    }
  }
}

void ChromeFileSystemAccessPermissionContext::
    OnRestorePermissionDeniedOrDismissed(const url::Origin& origin) {
  // Both denying and dismissing the restore prompt count as a `dismiss`
  // action, for embargo purposes.
  PermissionDecisionAutoBlockerFactory::GetForProfile(
      Profile::FromBrowserContext(profile()))
      ->RecordDismissAndEmbargo(
          origin.GetURL(),
          ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION, false);
  UpdateGrantsOnRestorePermissionNotAllowed(origin);
}

void ChromeFileSystemAccessPermissionContext::OnRestorePermissionIgnored(
    const url::Origin& origin) {
  PermissionDecisionAutoBlockerFactory::GetForProfile(
      Profile::FromBrowserContext(profile()))
      ->RecordIgnoreAndEmbargo(
          origin.GetURL(),
          ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION, false);
  UpdateGrantsOnRestorePermissionNotAllowed(origin);
}

void ChromeFileSystemAccessPermissionContext::
    UpdateGrantsOnRestorePermissionNotAllowed(const url::Origin& origin) {
  SetPersistedGrantStatus(origin, PersistedGrantStatus::kCurrent);
  // Revoke all of the persistent permissions for the given origin.
  if (!OriginHasExtendedPermission(origin)) {
    ObjectPermissionContextBase::RevokeObjectPermissions(origin);
  }
}

void ChromeFileSystemAccessPermissionContext::
    UpdateGrantsOnPermissionRequestResult(const url::Origin& origin) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return;
  }

  if (GetPersistedGrantStatus(origin) != PersistedGrantStatus::kCurrent) {
    // Requesting permission triggered the regular permission prompt, not the
    // restore permission prompt. Clear persisted grants and reset the grant
    // status so that dormant grants are not carried over to the next session.
    SetPersistedGrantStatus(origin, PersistedGrantStatus::kCurrent);
    if (!OriginHasExtendedPermission(origin)) {
      ObjectPermissionContextBase::RevokeObjectPermissions(origin);
    }
  }
}

bool ChromeFileSystemAccessPermissionContext::AncestorHasActivePermission(
    const url::Origin& origin,
    const base::FilePath& path,
    GrantType grant_type) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_permissions_map_.find(origin);
  if (it == active_permissions_map_.end()) {
    return false;
  }
  const auto& relevant_grants = grant_type == GrantType::kWrite
                                    ? it->second.write_grants
                                    : it->second.read_grants;
  if (relevant_grants.empty()) {
    return false;
  }

  // Permissions are inherited from the closest ancestor.
  for (base::FilePath parent = path.DirName(); parent != parent.DirName();
       parent = parent.DirName()) {
    auto i = relevant_grants.find(parent);
    if (i != relevant_grants.end() && i->second &&
        HasGrantedActivePermissionStatus(i->second)) {
      return true;
    }
  }
  return false;
}

bool ChromeFileSystemAccessPermissionContext::HasGrantedActivePermissionStatus(
    const PermissionGrantImpl* grant) const {
  return grant &&
         grant->GetActivePermissionStatus() == PermissionStatus::GRANTED;
}

bool ChromeFileSystemAccessPermissionContext::
    IsEligibleToUpgradePermissionRequestToRestorePrompt(
        const url::Origin& origin,
        const base::FilePath& file_path,
        HandleType handle_type,
        AccessTrigger access_trigger,
        GrantType grant_type) {
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/40101963): Enable when android persisted permissions are
  // implemented.
  return false;
#else
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }
  const bool origin_is_embargoed =
      PermissionDecisionAutoBlockerFactory::GetForProfile(
          Profile::FromBrowserContext(profile()))
          ->IsEmbargoed(
              origin.GetURL(),
              ContentSettingsType::FILE_SYSTEM_ACCESS_RESTORE_PERMISSION);
  if (origin_is_embargoed) {
    return false;
  }

  if (GetPersistedGrantType(origin) != PersistedGrantType::kDormant) {
    return false;
  }

#if BUILDFLAG(ENABLE_PLATFORM_APPS)
  // The restore prompt is not displayed when there is a platform app installed,
  // because there is no valid UI element to display the restore prompt from.
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(profile());
  const extensions::Extension* app =
      registry ? registry->enabled_extensions().GetExtensionOrAppByURL(
                     origin.GetURL())
               : nullptr;
  if (app && app->is_platform_app()) {
    return false;
  }
#endif

  // While this method is called from `RequestPermission`, which implies that
  // a `PermissionGrantImpl` exists - we want to insert the origin into the
  // permissions map if it does not exist, in order to cover cases of shutdown
  // or page navigation.
  auto& origin_state = active_permissions_map_[origin];

  // If an origin's grants have been revoked from being backgrounded, or
  // the permission request is on a handle retrieved from IndexedDB, then
  // the restore prompt may be eligible if requesting a permission on a handle,
  // which is previously granted (i.e. dormant grant exists for this file path).
  if (origin_state.persisted_grant_status ==
          PersistedGrantStatus::kBackgrounded ||
      access_trigger == AccessTrigger::kLoadFromStorage) {
    return HasPersistedGrantObject(origin, file_path, handle_type, grant_type);
  }

  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

std::vector<FileRequestData> ChromeFileSystemAccessPermissionContext::
    GetFileRequestDataForRestorePermissionPrompt(const url::Origin& origin) {
  std::vector<FileRequestData> file_request_data_list;
  auto dormant_grants = ObjectPermissionContextBase::GetGrantedObjects(origin);
  for (const auto& dormant_grant : dormant_grants) {
    if (!IsValidObject(dormant_grant->value)) {
      continue;
    }
    const base::DictValue& object_dict = dormant_grant->value;
    base::FilePath path =
        base::ValueToFilePath(object_dict.Find(kPermissionPathKey)).value();
    std::string display_name =
        StringOrEmpty(object_dict.FindString(kPermissionDisplayNameKey));
    file_request_data_list.emplace_back(
        content::PathInfo(path, !display_name.empty()
                                    ? display_name
                                    : path.BaseName().AsUTF8Unsafe()),
        object_dict.FindBool(kPermissionIsDirectoryKey).value_or(false)
            ? HandleType::kDirectory
            : HandleType::kFile,
        object_dict.FindBool(kPermissionWritableKey).value_or(false)
            ? RequestAccess::kWrite
            : RequestAccess::kRead);
  }
  return file_request_data_list;
}

bool ChromeFileSystemAccessPermissionContext::HasPersistedGrantObject(
    const url::Origin& origin,
    const base::FilePath& file_path,
    HandleType handle_type,
    GrantType grant_type) {
  auto persisted_grants =
      ObjectPermissionContextBase::GetGrantedObjects(origin);
  return std::ranges::any_of(persisted_grants, [&](const auto& object) {
    return HasMatchingValue(object->value, file_path, handle_type, grant_type);
  });
}

bool ChromeFileSystemAccessPermissionContext::HasMatchingValue(
    const base::DictValue& value,
    const base::FilePath& file_path,
    HandleType handle_type,
    GrantType grant_type) {
  return ValueToFilePath(value.Find(kPermissionPathKey)).value() == file_path &&
         value.FindBool(kPermissionIsDirectoryKey).value_or(false) ==
             (handle_type == HandleType::kDirectory) &&
         value.FindBool(GetGrantKeyFromGrantType(grant_type)).value_or(false);
}

void ChromeFileSystemAccessPermissionContext::
    SetOriginHasExtendedPermissionForTesting(const url::Origin& origin) {
  CHECK(base::FeatureList::IsEnabled(
      features::kFileSystemAccessPersistentPermissions));
  content_settings_->SetContentSettingDefaultScope(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION,
      ContentSetting::CONTENT_SETTING_ALLOW);
}

scoped_refptr<content::FileSystemAccessPermissionGrant>
ChromeFileSystemAccessPermissionContext::
    GetExtendedReadPermissionGrantForTesting(  // IN-TEST
        const url::Origin& origin,
        const content::PathInfo& path_info,
        HandleType handle_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto grant = GetReadPermissionGrant(origin, path_info, handle_type,
                                      AccessTrigger::kOpen);

  static_cast<PermissionGrantImpl*>(grant.get())
      ->SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
  return grant;
}

scoped_refptr<content::FileSystemAccessPermissionGrant>
ChromeFileSystemAccessPermissionContext::
    GetExtendedWritePermissionGrantForTesting(  // IN-TEST
        const url::Origin& origin,
        const content::PathInfo& path_info,
        HandleType handle_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto grant = GetWritePermissionGrant(origin, path_info, handle_type,
                                       AccessTrigger::kSave);

  static_cast<PermissionGrantImpl*>(grant.get())
      ->SetStatus(PermissionStatus::GRANTED,
                  PersistedPermissionOptions::kUpdatePersistedPermission);
  return grant;
}

base::AutoReset<std::optional<base::FilePath>>
ChromeFileSystemAccessPermissionContext::OverrideProfilePathForTesting(
    const base::FilePath& profile_path_override) {
  return base::AutoReset<std::optional<base::FilePath>>(&profile_path_override_,
                                                        profile_path_override);
}

void ChromeFileSystemAccessPermissionContext::Shutdown() {
  FlushScheduledSaveSettingsCalls();
  permissions::ObjectPermissionContextBase::Shutdown();
}

bool ChromeFileSystemAccessPermissionContext::
    CanAutoGrantViaPersistentPermission(const url::Origin& origin,
                                        const base::FilePath& path,
                                        HandleType handle_type,
                                        GrantType grant_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }

  auto persisted_grant_type = GetPersistedGrantType(origin);
  if (!(persisted_grant_type == PersistedGrantType::kExtended ||
        persisted_grant_type == PersistedGrantType::kShadow)) {
    // Only shadow or extended grants are auto-granted.
    return false;
  }

  auto object = GetGrantedObject(origin, PathAsPermissionKey(path));
  return object &&
         HasMatchingValue(object->value, path, handle_type, grant_type);
}

bool ChromeFileSystemAccessPermissionContext::
    CanAutoGrantViaAncestorPersistentPermission(const url::Origin& origin,
                                                const base::FilePath& path,
                                                GrantType grant_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }

  auto persisted_grant_type = GetPersistedGrantType(origin);
  if (!(persisted_grant_type == PersistedGrantType::kExtended ||
        persisted_grant_type == PersistedGrantType::kShadow)) {
    // Only shadow or extended grants are auto-granted.
    return false;
  }

  if (GetGrantedObjects(origin).empty()) {
    // Return early if the origin does not have any grant objects.
    return false;
  }

  for (base::FilePath parent = path.DirName(); parent != parent.DirName();
       parent = parent.DirName()) {
    auto object = GetGrantedObject(origin, PathAsPermissionKey(parent));
    if (object && HasMatchingValue(object->value, parent,
                                   HandleType::kDirectory, grant_type)) {
      return true;
    }
  }
  return false;
}

bool ChromeFileSystemAccessPermissionContext::OriginHasExtendedPermission(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/40101963): Enable when android persisted permissions are
  // implemented.
  return false;
#else
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return false;
  }

  auto content_setting_value = content_settings_->GetContentSetting(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION);
  if (content_setting_value == ContentSetting::CONTENT_SETTING_ALLOW) {
    return true;
  }
  if (content_setting_value == ContentSetting::CONTENT_SETTING_BLOCK) {
    return false;
  }

  // If user has not set the extended permission preference, the extended
  // permission state depends on whether the origin has an web app actively
  // installed. First, check the cached value.
  auto& origin_state = active_permissions_map_[origin];
  if (origin_state.web_app_install_status != WebAppInstallStatus::kUnknown) {
    return origin_state.web_app_install_status ==
           WebAppInstallStatus::kInstalled;
  }
  // No cached value for web app install status. Retrieve the install status.
  CHECK(profile(), base::NotFatalUntil::M161);
  auto* web_app_provider = web_app::WebAppProvider::GetForWebApps(
      Profile::FromBrowserContext(profile()));
  if (!web_app_provider) {
    return false;
  }
  auto app_id = web_app_provider->registrar_unsafe().FindBestAppWithUrlInScope(
      origin.GetURL(), web_app::WebAppFilter::InstalledInChrome());

  auto app_has_os_integration =
      app_id.has_value() &&
      web_app_provider->registrar_unsafe().GetInstallState(app_id.value()) ==
          web_app::proto::InstallState::INSTALLED_WITH_OS_INTEGRATION;
  // Update the cached value.
  origin_state.web_app_install_status = app_has_os_integration
                                            ? WebAppInstallStatus::kInstalled
                                            : WebAppInstallStatus::kUninstalled;
  return app_has_os_integration;
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeFileSystemAccessPermissionContext::SetOriginExtendedPermissionByUser(
    const url::Origin& origin) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return;
  }
  const bool has_extended_permission = OriginHasExtendedPermission(origin);
  content_settings_->SetContentSettingDefaultScope(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION,
      ContentSetting::CONTENT_SETTING_ALLOW);
  // Only update object permissions in the case that the origin did not
  // already have extended permissions.
  if (!has_extended_permission) {
    UpgradeToExtendedPermission(origin);
  }
}

void ChromeFileSystemAccessPermissionContext::
    RemoveOriginExtendedPermissionByUser(const url::Origin& origin) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessPersistentPermissions)) {
    return;
  }
  const bool has_extended_permission = OriginHasExtendedPermission(origin);
  content_settings_->SetContentSettingDefaultScope(
      origin.GetURL(), origin.GetURL(),
      ContentSettingsType::FILE_SYSTEM_ACCESS_EXTENDED_PERMISSION,
      ContentSetting::CONTENT_SETTING_BLOCK);
  // Only update object permissions in the case that the origin already had
  // extended permissions.
  if (has_extended_permission) {
    RemoveExtendedPermission(origin);
  }
}

void ChromeFileSystemAccessPermissionContext::RemoveExtendedPermission(
    const url::Origin& origin) {
  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it == active_permissions_map_.end()) {
    // Ignore the origin if it does not have any active permissions.
    return;
  }
  OriginState& origin_state = origin_it->second;
  // Re-create shadow grants based on active grants.
  RevokeObjectPermissions(origin);
  CreatePersistedGrantsFromActiveGrants(origin);
  ScheduleUsageIconUpdate();
  origin_state.persisted_grant_status = PersistedGrantStatus::kCurrent;
}

void ChromeFileSystemAccessPermissionContext::UpgradeToExtendedPermission(
    const url::Origin& origin) {
  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it == active_permissions_map_.end()) {
    // Ignore the origin if it does not have any active permissions.
    return;
  }
  OriginState& origin_state = origin_it->second;
  if (origin_state.persisted_grant_status == PersistedGrantStatus::kCurrent) {
    // Previously, the given origin's persisted grants were shadow grants, and
    // installing a WebApp or enabling extended permissions from the Page Info
    // UI promotes these grants to extended grants.
    // The persisted grants are not affected, given that they are now
    // considered extended grants.
    return;
  }
  // Previously, the given origin's persisted grants were dormant grants and
  // therefore should not be promoted to extended grants. The dormant grants
  // are cleared so that they cannot be considered extended grants.
  RevokeObjectPermissions(origin);
  ScheduleUsageIconUpdate();
  origin_state.persisted_grant_status = PersistedGrantStatus::kCurrent;
}

ChromeFileSystemAccessPermissionContext::PersistedGrantType
ChromeFileSystemAccessPermissionContext::GetPersistedGrantType(
    const url::Origin& origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (OriginHasExtendedPermission(origin)) {
    return PersistedGrantType::kExtended;
  }

  switch (GetPersistedGrantStatus(origin)) {
    case PersistedGrantStatus::kBackgrounded:
    case PersistedGrantStatus::kLoaded:
      return PersistedGrantType::kDormant;
    case PersistedGrantStatus::kCurrent:
      return PersistedGrantType::kShadow;
  }
}

PersistedGrantStatus
ChromeFileSystemAccessPermissionContext::GetPersistedGrantStatus(
    const url::Origin& origin) const {
  auto origin_it = active_permissions_map_.find(origin);
  if (origin_it != active_permissions_map_.end()) {
    return origin_it->second.persisted_grant_status;
  }
  // Return the default persisted grant status in the case that the origin is
  // not found in the active permissions map.
  return PersistedGrantStatus::kLoaded;
}

void ChromeFileSystemAccessPermissionContext::SetPersistedGrantStatus(
    const url::Origin& origin,
    PersistedGrantStatus persisted_grant_status) {
  // Insert the origin into the permissions map if it does not exist.
  auto& origin_state = active_permissions_map_[origin];
  origin_state.persisted_grant_status = persisted_grant_status;
}

void ChromeFileSystemAccessPermissionContext::PermissionGrantDestroyed(
    PermissionGrantImpl* grant) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_permissions_map_.find(grant->origin());
  if (it == active_permissions_map_.end()) {
    return;
  }

  auto& grants = grant->type() == GrantType::kRead ? it->second.read_grants
                                                   : it->second.write_grants;
  auto grant_it = grants.find(grant->GetPath());
  // Any non-denied permission grants should have still been in our grants
  // list. If this invariant is violated we would have permissions that might
  // be granted but won't be visible in any UI because the permission context
  // isn't tracking them anymore.
  if (grant_it == grants.end()) {
    CHECK_EQ(PermissionStatus::DENIED, grant->GetActivePermissionStatus(),
             base::NotFatalUntil::M161);
    return;
  }

  // The grant in |grants| for this path might have been replaced with a
  // different grant. Only erase if it actually matches the grant that was
  // destroyed.
  if (grant_it->second == grant) {
    grants.erase(grant_it);
  }

  ScheduleUsageIconUpdate();
}

void ChromeFileSystemAccessPermissionContext::ScheduleUsageIconUpdate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (usage_icon_update_scheduled_) {
    return;
  }
  usage_icon_update_scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &ChromeFileSystemAccessPermissionContext::DoUsageIconUpdate,
          weak_factory_.GetWeakPtr()));
}

void ChromeFileSystemAccessPermissionContext::DoUsageIconUpdate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  usage_icon_update_scheduled_ = false;
#if !BUILDFLAG(IS_ANDROID)
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this](BrowserWindowInterface* browser_window_interface) {
        if (browser_window_interface->GetProfile() != profile()) {
          return true;
        }
        tabs::TabInterface* const tab_interface =
            browser_window_interface->GetActiveTabInterface();
        // TODO(crbug.com/411109399): DoUsageIconUpdate() can be run during
        // browser destruction, and therefore we need to check for null here.
        // This should be updated to never run during browser destruction.
        if (!tab_interface) {
          return true;
        }
        UpdatePageAction(
            FileSystemAccessPageActionController::From(tab_interface));
        return true;
      });
#endif
}

base::WeakPtr<ChromeFileSystemAccessPermissionContext>
ChromeFileSystemAccessPermissionContext::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

#if !BUILDFLAG(IS_ANDROID)
void ChromeFileSystemAccessPermissionContext::UpdatePageAction(
    FileSystemAccessPageActionController* controller) {
  CHECK(controller);
  controller->UpdateVisibility();
}
#endif

bool ChromeFileSystemAccessPermissionContext::
    IsPathInDowngradedReadPathsForTesting(const url::Origin& origin,
                                          const base::FilePath& path) const {
  auto it = active_permissions_map_.find(origin);
  if (it == active_permissions_map_.end()) {
    return false;
  }
  return it->second.downgraded_read_paths.contains(path);
}
