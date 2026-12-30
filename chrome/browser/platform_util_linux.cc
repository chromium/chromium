// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/platform_util.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/files/file_path.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/nix/xdg_util.h"
#include "base/no_destructor.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/kill.h"
#include "base/process/launch.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "chrome/browser/platform_util_internal.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/check_for_service_and_start.h"
#include "components/dbus/xdg/portal.h"
#include "components/dbus/xdg/portal_constants.h"
#include "components/dbus/xdg/request.h"
#include "content/public/browser/browser_thread.h"
#include "dbus/bus.h"
#include "dbus/object_proxy.h"
#include "net/base/filename_util.h"
#include "url/gurl.h"

using content::BrowserThread;

namespace platform_util {

namespace {

const char kFreedesktopFileManagerName[] = "org.freedesktop.FileManager1";
const char kFreedesktopFileManagerPath[] = "/org/freedesktop/FileManager1";
const char kMethodShowItems[] = "ShowItems";

const char kFreedesktopPortalOpenURI[] = "org.freedesktop.portal.OpenURI";
const char kMethodOpenDirectory[] = "OpenDirectory";
const char kMethodOpenURI[] = "OpenURI";
const char kMethodOpenFile[] = "OpenFile";
const char kMethodSchemeSupported[] = "SchemeSupported";
const char kActivationTokenKey[] = "activation_token";

constexpr uint32_t kOpenUriMinVersion = 1;
constexpr uint32_t kOpenFileMinVersion = 2;
constexpr uint32_t kOpenDirectoryMinVersion = 3;
constexpr uint32_t kSchemeSupportedMinVersion = 5;

// Aborts the launch in the child process if `path` is not a directory.
class VerifyDirectoryDelegate : public base::LaunchOptions::PreExecDelegate {
 public:
  explicit VerifyDirectoryDelegate(const std::string& path) : path_(path) {}

  // base::LaunchOptions::PreExecDelegate:
  void RunAsyncSafe() override {
    struct stat info;
    if (stat(path_.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
      _exit(127);
    }
  }

 private:
  const std::string path_;
};

void OnLaunchOptionsCreated(const std::string& command,
                            const base::FilePath& working_directory,
                            const std::string& arg,
                            bool arg_is_directory,
                            base::LaunchOptions options) {
  std::vector<std::string> argv;
  argv.push_back(command);
  argv.push_back(arg);
  options.current_directory = working_directory;
  options.allow_new_privs = true;
  // xdg-open can fall back on mailcap which eventually might plumb through
  // to a command that needs a terminal.  Set the environment variable telling
  // it that we definitely don't have a terminal available and that it should
  // bring up a new terminal if necessary.  See "man mailcap".
  options.environment["MM_NOTTTY"] = "1";

  // In Google Chrome, we do not let GNOME's bug-buddy intercept our crashes.
  // However, we do not want this environment variable to propagate to external
  // applications. See http://crbug.com/41012584
  char* disable_gnome_bug_buddy = getenv("GNOME_DISABLE_CRASH_DIALOG");
  if (disable_gnome_bug_buddy &&
      disable_gnome_bug_buddy == std::string("SET_BY_GOOGLE_CHROME")) {
    options.environment["GNOME_DISABLE_CRASH_DIALOG"] = std::string();
  }

  VerifyDirectoryDelegate verify_directory(arg);
  if (arg_is_directory) {
    options.pre_exec_delegate = &verify_directory;
  }

  base::Process process = base::LaunchProcess(argv, options);
  if (process.IsValid()) {
    base::EnsureProcessGetsReaped(std::move(process));
  }
}

RunCommandCallbackForTesting& GetRunCommandCallback() {
  static base::NoDestructor<RunCommandCallbackForTesting> callback;
  return *callback;
}

// If `arg_is_directory`, `command` only runs if `arg` is still a directory.
void RunCommand(const std::string& command,
                const std::string& arg,
                bool arg_is_directory = false) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  // External applications inherit this working directory. Use a fixed one so
  // that they never run in the directory of the item being opened or in the
  // browser's own working directory.
  const base::FilePath working_directory("/");
  if (auto& callback = GetRunCommandCallback()) {
    callback.Run(command, working_directory, arg);
    return;
  }
  base::nix::CreateLaunchOptionsWithXdgActivation(
      base::BindOnce(&OnLaunchOptionsCreated, command, working_directory, arg,
                     arg_is_directory));
}

void XDGOpen(const std::string& arg) {
  RunCommand("xdg-open", arg);
}

void XDGOpenItem(const base::FilePath& path, OpenItemType type) {
  switch (type) {
    case OPEN_FILE:
      XDGOpen(path.value());
      break;
    case OPEN_FOLDER:
      // The path is checked again right before xdg-open runs. The trailing
      // separator guards against later changes, but some openers strip it.
      RunCommand("xdg-open", path.AsEndingWithSeparator().value(),
                 /*arg_is_directory=*/true);
      break;
  }
}

void XDGEmail(const std::string& email) {
  RunCommand("xdg-email", email);
}

class PortalHelper {
 public:
  static PortalHelper& GetInstance() {
    static base::NoDestructor<PortalHelper> instance;
    return *instance;
  }

  PortalHelper() = default;

  PortalHelper(const PortalHelper&) = delete;
  PortalHelper& operator=(const PortalHelper&) = delete;

  void ShowItemInFolder(const base::FilePath& full_path) {
    if (!internal::AreShellOperationsAllowed()) {
      return;
    }
    if (!EnsureBus()) {
      OpenParentFolderFallback(full_path);
      return;
    }

    dbus_xdg::RequestXdgDesktopPortal(
        bus_.get(), kFreedesktopPortalOpenURI,
        base::BindOnce(&PortalHelper::OnShowItemPortalVersion,
                       weak_ptr_factory_.GetWeakPtr(), full_path));
  }

  void OpenExternal(const GURL& url) {
    if (!internal::AreShellOperationsAllowed()) {
      return;
    }
    // Only use the portal when sandboxed. xdg-desktop-portal resolves URI
    // schemes exclusively through .desktop file associations, so on host
    // installs it can't open schemes that are only handled by a custom
    // xdg-open, $BROWSER or mailcap entry.
    if (base::nix::GetAppSandbox() == base::nix::AppSandbox::kNone) {
      OpenExternalFallback(url);
      return;
    }
    if (!EnsureBus()) {
      OpenExternalFallback(url);
      return;
    }

    dbus_xdg::RequestXdgDesktopPortal(
        bus_.get(), kFreedesktopPortalOpenURI,
        base::BindOnce(&PortalHelper::OnOpenExternalPortalVersion,
                       weak_ptr_factory_.GetWeakPtr(), url));
  }

  void OpenItem(const base::FilePath& path,
                OpenItemType type,
                base::ScopedFD fd) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!internal::AreShellOperationsAllowed()) {
      return;
    }
    if (!fd.is_valid() || !EnsureBus()) {
      XDGOpenItem(path, type);
      return;
    }

    dbus_xdg::RequestXdgDesktopPortal(
        bus_.get(), kFreedesktopPortalOpenURI,
        base::BindOnce(&PortalHelper::OnOpenItemPortalVersion,
                       weak_ptr_factory_.GetWeakPtr(), path, type,
                       std::move(fd)));
  }

  void CheckSchemeSupported(
      const std::string& scheme,
      base::OnceCallback<void(std::optional<bool>)> callback) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!EnsureBus()) {
      std::move(callback).Run(std::nullopt);
      return;
    }

    dbus_xdg::RequestXdgDesktopPortal(
        bus_.get(), kFreedesktopPortalOpenURI,
        base::BindOnce(&PortalHelper::OnSchemeSupportedPortalVersion,
                       weak_ptr_factory_.GetWeakPtr(), scheme,
                       std::move(callback)));
  }

  void ResetForTesting(scoped_refptr<dbus::Bus> bus_override) {
    weak_ptr_factory_.InvalidateWeakPtrs();
    requests_.clear();
    pending_file_manager_requests_ = {};
    file_manager_available_.reset();
    portal_object_proxy_ = nullptr;
    file_manager_object_proxy_ = nullptr;
    bus_ = std::move(bus_override);
  }

 private:
  bool EnsureBus() {
    if (!bus_) {
      bus_ = dbus_thread_linux::GetSharedSessionBus();
    }
    return !!bus_;
  }

  dbus::ObjectProxy* GetPortalObjectProxy() {
    if (!portal_object_proxy_) {
      portal_object_proxy_ =
          bus_->GetObjectProxy(dbus_xdg::kPortalServiceName,
                               dbus::ObjectPath(dbus_xdg::kPortalObjectPath));
    }
    return portal_object_proxy_;
  }

  void OnShowItemPortalVersion(const base::FilePath& full_path,
                               uint32_t version) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (version >= kOpenDirectoryMinVersion) {
      ShowItemUsingPortal(full_path);
      return;
    }
    ShowItemUsingFileManagerOrFallback(full_path);
  }

  void ShowItemUsingFileManagerOrFallback(const base::FilePath& full_path) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (file_manager_available_.has_value()) {
      if (*file_manager_available_) {
        ShowItemUsingFileManager(full_path);
      } else {
        OpenParentFolderFallback(full_path);
      }
      return;
    }
    if (!bus_) {
      OpenParentFolderFallback(full_path);
      return;
    }

    const bool check_in_progress = !pending_file_manager_requests_.empty();
    pending_file_manager_requests_.push(full_path);
    if (!check_in_progress) {
      dbus_utils::CheckForServiceAndStart(
          bus_, kFreedesktopFileManagerName,
          base::BindOnce(&PortalHelper::OnFileManagerChecked,
                         weak_ptr_factory_.GetWeakPtr()));
    }
  }

  void OnFileManagerChecked(std::optional<bool> is_running) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    file_manager_available_ = is_running.value_or(false);
    auto pending = std::move(pending_file_manager_requests_);
    pending_file_manager_requests_ = {};
    while (!pending.empty()) {
      base::FilePath path = std::move(pending.front());
      pending.pop();
      if (*file_manager_available_) {
        ShowItemUsingFileManager(path);
      } else {
        OpenParentFolderFallback(path);
      }
    }
  }

  void OnOpenExternalPortalVersion(const GURL& url, uint32_t version) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    const uint32_t min_version =
        url.SchemeIs("file") ? kOpenFileMinVersion : kOpenUriMinVersion;
    if (version >= min_version) {
      OpenExternalUsingPortal(url);
    } else {
      OpenExternalFallback(url);
    }
  }

  void OnOpenItemPortalVersion(const base::FilePath& path,
                               OpenItemType type,
                               base::ScopedFD fd,
                               uint32_t version) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (version < kOpenFileMinVersion || !bus_) {
      XDGOpenItem(path, type);
      return;
    }
    base::nix::CreateXdgActivationToken(base::BindOnce(
        &PortalHelper::OpenItemUsingPortalWithToken,
        weak_ptr_factory_.GetWeakPtr(), path, type, std::move(fd)));
  }

  void OnSchemeSupportedPortalVersion(
      const std::string& scheme,
      base::OnceCallback<void(std::optional<bool>)> callback,
      uint32_t version) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (version < kSchemeSupportedMinVersion || !bus_) {
      std::move(callback).Run(std::nullopt);
      return;
    }

    dbus_xdg::Dictionary options;
    dbus_utils::CallMethod<"sa{sv}", "b">(
        GetPortalObjectProxy(), kFreedesktopPortalOpenURI,
        kMethodSchemeSupported,
        base::BindOnce(
            [](base::OnceCallback<void(std::optional<bool>)> callback,
               dbus_utils::CallMethodResultSig<"b"> response) {
              if (!response.has_value()) {
                std::move(callback).Run(std::nullopt);
                return;
              }
              std::move(callback).Run(std::get<0>(response.value()));
            },
            std::move(callback)),
        scheme, options);
  }

  void ShowItemUsingPortal(const base::FilePath& full_path) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](const base::FilePath& full_path) {
              base::ScopedFD fd(HANDLE_EINTR(
                  open(full_path.value().c_str(), O_RDONLY | O_CLOEXEC)));
              return fd;
            },
            full_path),
        base::BindOnce(&PortalHelper::ShowItemUsingPortalFdOpened,
                       weak_ptr_factory_.GetWeakPtr(), full_path));
  }

  void ShowItemUsingPortalFdOpened(const base::FilePath& full_path,
                                   base::ScopedFD fd) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }
    if (!fd.is_valid()) {
      // At least open the parent folder, as long as we're not in the unit
      // tests.
      OpenParentFolderFallback(full_path);
      return;
    }
    base::nix::CreateXdgActivationToken(base::BindOnce(
        &PortalHelper::ShowItemUsingPortalWithToken,
        weak_ptr_factory_.GetWeakPtr(), full_path, std::move(fd)));
  }

  void ShowItemUsingPortalWithToken(const base::FilePath& full_path,
                                    base::ScopedFD fd,
                                    std::string activation_token) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }

    dbus_xdg::Dictionary options;
    options[kActivationTokenKey] =
        dbus_utils::Variant::Wrap<"s">(activation_token);

    auto request = std::make_unique<dbus_xdg::Request>(
        bus_, GetPortalObjectProxy(), kFreedesktopPortalOpenURI,
        kMethodOpenDirectory, std::move(options), std::string(), std::move(fd));
    request->SetCallback(base::BindOnce(
        &PortalHelper::ShowItemUsingPortalResponse,
        weak_ptr_factory_.GetWeakPtr(), request.get(), full_path));
    requests_.insert(std::move(request));
  }

  void ShowItemUsingPortalResponse(
      dbus_xdg::Request* request,
      const base::FilePath& full_path,
      base::expected<dbus_xdg::Dictionary, dbus_xdg::ResponseError> results) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

    if (!results.has_value() &&
        results.error() != dbus_xdg::ResponseError::kRequestCancelledByUser) {
      OpenParentFolderFallback(full_path);
    }
    CHECK_EQ(requests_.erase(request), 1u);
  }

  void OpenExternalUsingPortal(const GURL& url) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (url.SchemeIs("file")) {
      base::FilePath path;
      if (!net::FileURLToFilePath(url, &path)) {
        OpenExternalFallback(url);
        return;
      }
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock()},
          base::BindOnce(
              [](const base::FilePath& path) {
                base::ScopedFD fd(HANDLE_EINTR(
                    open(path.value().c_str(), O_RDONLY | O_CLOEXEC)));
                return fd;
              },
              path),
          base::BindOnce(&PortalHelper::OpenExternalUsingPortalFdOpened,
                         weak_ptr_factory_.GetWeakPtr(), url));
    } else {
      OpenExternalUsingPortalFdOpened(url, base::ScopedFD());
    }
  }

  void OpenExternalUsingPortalFdOpened(const GURL& url, base::ScopedFD fd) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }
    if (url.SchemeIs("file") && !fd.is_valid()) {
      OpenExternalFallback(url);
      return;
    }
    base::nix::CreateXdgActivationToken(
        base::BindOnce(&PortalHelper::OpenExternalUsingPortalWithToken,
                       weak_ptr_factory_.GetWeakPtr(), url, std::move(fd)));
  }

  void OpenExternalUsingPortalWithToken(const GURL& url,
                                        base::ScopedFD fd,
                                        std::string activation_token) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }

    dbus_xdg::Dictionary options;
    options[kActivationTokenKey] =
        dbus_utils::Variant::Wrap<"s">(activation_token);

    std::unique_ptr<dbus_xdg::Request> request;
    if (fd.is_valid()) {
      request = std::make_unique<dbus_xdg::Request>(
          bus_, GetPortalObjectProxy(), kFreedesktopPortalOpenURI,
          kMethodOpenFile, std::move(options), std::string(), std::move(fd));
    } else {
      request = std::make_unique<dbus_xdg::Request>(
          bus_, GetPortalObjectProxy(), kFreedesktopPortalOpenURI,
          kMethodOpenURI, std::move(options), std::string(), url.spec());
    }
    request->SetCallback(
        base::BindOnce(&PortalHelper::OpenExternalUsingPortalResponse,
                       weak_ptr_factory_.GetWeakPtr(), request.get(), url));
    requests_.insert(std::move(request));
  }

  void OpenExternalUsingPortalResponse(
      dbus_xdg::Request* request,
      const GURL& url,
      base::expected<dbus_xdg::Dictionary, dbus_xdg::ResponseError> results) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

    if (!results.has_value() &&
        results.error() != dbus_xdg::ResponseError::kRequestCancelledByUser) {
      OpenExternalFallback(url);
    }
    CHECK_EQ(requests_.erase(request), 1u);
  }

  void OpenItemUsingPortalWithToken(const base::FilePath& path,
                                    OpenItemType type,
                                    base::ScopedFD fd,
                                    std::string activation_token) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }

    dbus_xdg::Dictionary options;
    options[kActivationTokenKey] =
        dbus_utils::Variant::Wrap<"s">(activation_token);

    auto request = std::make_unique<dbus_xdg::Request>(
        bus_, GetPortalObjectProxy(), kFreedesktopPortalOpenURI,
        kMethodOpenFile, std::move(options), std::string(), std::move(fd));
    request->SetCallback(base::BindOnce(
        &PortalHelper::OpenItemUsingPortalResponse,
        weak_ptr_factory_.GetWeakPtr(), request.get(), path, type));
    requests_.insert(std::move(request));
  }

  void OpenItemUsingPortalResponse(
      dbus_xdg::Request* request,
      const base::FilePath& path,
      OpenItemType type,
      base::expected<dbus_xdg::Dictionary, dbus_xdg::ResponseError> results) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

    if (!results.has_value() &&
        results.error() != dbus_xdg::ResponseError::kRequestCancelledByUser) {
      XDGOpenItem(path, type);
    }
    CHECK_EQ(requests_.erase(request), 1u);
  }

  void ShowItemUsingFileManager(const base::FilePath& full_path) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!bus_) {
      return;
    }
    if (!file_manager_object_proxy_) {
      file_manager_object_proxy_ =
          bus_->GetObjectProxy(kFreedesktopFileManagerName,
                               dbus::ObjectPath(kFreedesktopFileManagerPath));
    }

    std::vector<std::string> file_to_highlight{
        net::FilePathToFileURL(full_path).spec()};
    dbus_utils::CallMethod<"ass", "">(
        file_manager_object_proxy_, kFreedesktopFileManagerName,
        kMethodShowItems,
        base::BindOnce(&PortalHelper::ShowItemUsingFileManagerResponse,
                       weak_ptr_factory_.GetWeakPtr(), full_path),
        std::move(file_to_highlight), /*startup-id=*/"");
  }

  void ShowItemUsingFileManagerResponse(
      const base::FilePath& full_path,
      dbus_utils::CallMethodResultSig<""> response) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
    if (!response.has_value()) {
      // If the bus call fails, at least open the parent folder.
      OpenParentFolderFallback(full_path);
    }
  }

  void OpenParentFolderFallback(const base::FilePath& full_path) {
    platform_util::OpenItem(
        // profile is not used in linux
        /*profile=*/nullptr, full_path.DirName(), OPEN_FOLDER,
        OpenOperationCallback());
  }

  void OpenExternalFallback(const GURL& url) {
    if (url.SchemeIs("mailto")) {
      XDGEmail(url.spec());
    } else {
      XDGOpen(url.spec());
    }
  }

  scoped_refptr<dbus::Bus> bus_;

  std::optional<bool> file_manager_available_;
  // The proxy objects are owned by `bus_`.
  raw_ptr<dbus::ObjectProxy> portal_object_proxy_ = nullptr;
  raw_ptr<dbus::ObjectProxy> file_manager_object_proxy_ = nullptr;

  // ShowItemInFolder requests queued while org.freedesktop.FileManager1
  // availability is checked.
  std::queue<base::FilePath> pending_file_manager_requests_;

  base::flat_set<std::unique_ptr<dbus_xdg::Request>, base::UniquePtrComparator>
      requests_;

  base::WeakPtrFactory<PortalHelper> weak_ptr_factory_{this};
};

}  // namespace

void CheckSchemeSupportedByPortal(
    const std::string& scheme,
    base::OnceCallback<void(std::optional<bool>)> callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  PortalHelper::GetInstance().CheckSchemeSupported(scheme, std::move(callback));
}

void SetPortalHooksForTesting(
    scoped_refptr<dbus::Bus> bus_override,
    RunCommandCallbackForTesting run_command_callback) {
  GetRunCommandCallback() = std::move(run_command_callback);
  PortalHelper::GetInstance().ResetForTesting(  // IN-TEST
      std::move(bus_override));
}

namespace internal {

void PlatformOpenVerifiedItem(const base::FilePath& path, OpenItemType type) {
  if (base::nix::GetAppSandbox() != base::nix::AppSandbox::kNone) {
    int flags = O_RDONLY | O_CLOEXEC;
    if (type == OPEN_FOLDER) {
      flags |= O_DIRECTORY;
    }
    base::ScopedFD fd(HANDLE_EINTR(open(path.value().c_str(), flags)));
    if (!fd.is_valid() && (errno == ENOENT || errno == ENOTDIR)) {
      // The item was removed or replaced after it was verified.
      return;
    }
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](const base::FilePath& path, OpenItemType type,
                          base::ScopedFD fd) {
                         PortalHelper::GetInstance().OpenItem(path, type,
                                                              std::move(fd));
                       },
                       path, type, std::move(fd)));
    return;
  }

  // Launch options with xdg activation token can only be obtained on the UI
  // thread.
  content::GetUIThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&XDGOpenItem, path, type));
}

}  // namespace internal

void ShowItemInFolder(Profile*, const base::FilePath& full_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  PortalHelper::GetInstance().ShowItemInFolder(full_path);
}

void OpenExternal(const GURL& url) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M163);
  PortalHelper::GetInstance().OpenExternal(url);
}

}  // namespace platform_util
