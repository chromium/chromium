// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_APPS_APP_SHIM_APP_SHIM_HOST_MAC_H_
#define CHROME_BROWSER_APPS_APP_SHIM_APP_SHIM_HOST_MAC_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_launch.h"
#include "chrome/common/mac/app_shim.mojom.h"
#include "components/metrics/histogram_child_process.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/common/child_process_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace apps {
using ShimLaunchedCallback = base::OnceCallback<void(base::Process)>;
using ShimTerminatedCallback = base::OnceClosure;
}  // namespace apps

namespace remote_cocoa {
class ApplicationHost;
}  // namespace remote_cocoa

class AppShimHostBootstrap;

// This is the counterpart to AppShimController in
// chrome/app/chrome_main_app_mode_mac.mm. The AppShimHost is owned by the
// AppShimManager, which implements its client interface.
class AppShimHost : public chrome::mojom::AppShimHost,
                    public metrics::HistogramChildProcess {
 public:
  // The interface through which the AppShimHost interacts with
  // AppShimManager.
  class Client {
   public:
    // Request that the handler launch the app shim process.
    virtual void OnShimLaunchRequested(
        AppShimHost* host,
        web_app::LaunchShimUpdateBehavior update_behavior,
        web_app::ShimLaunchMode launch_mode,
        apps::ShimLaunchedCallback launched_callback,
        apps::ShimTerminatedCallback terminated_callback) = 0;

    // Invoked by the shim host when the connection to the shim process is
    // closed. This is also called when we give up on trying to get a shim to
    // connect.
    virtual void OnShimProcessDisconnected(AppShimHost* host) = 0;

    // Invoked by the shim host when the shim process receives a focus event.
    virtual void OnShimFocus(AppShimHost* host) = 0;

    // Invoked by the shim host when the shim process should reopen if needed.
    virtual void OnShimReopen(AppShimHost* host) = 0;

    // Invoked by the shim host when the shim opens a file, e.g, by dragging
    // a file onto the dock icon.
    virtual void OnShimOpenedFiles(
        AppShimHost* host,
        const std::vector<base::FilePath>& files) = 0;

    // Invoked when a profile is selected from the menu bar.
    virtual void OnShimSelectedProfile(AppShimHost* host,
                                       const base::FilePath& profile_path) = 0;

    //
    virtual void OnShimOpenedAppSettings(AppShimHost* host) = 0;

    // Invoked by the shim host when the shim opens a url, e.g, clicking a link
    // in mail.
    virtual void OnShimOpenedUrls(AppShimHost* host,
                                  const std::vector<GURL>& urls) = 0;

    // Invoked by the shim host when the app should be opened with an override
    // url (e.g. user clicks on an item in the application dock menu).
    virtual void OnShimOpenAppWithOverrideUrl(AppShimHost* host,
                                              const GURL& override_url) = 0;

    // Invoked by the shim host when the app is about to terminate (for example
    // because the user quit it).
    virtual void OnShimWillTerminate(AppShimHost* host) = 0;

    // Invoked by the shim host when a change to the system level notification
    // permission status has been detected. `previous_status` is the status
    // previously reported by this shim host, or nullopt if this is the first
    // status reported since the shim connected.
    virtual void OnNotificationPermissionStatusChanged(
        AppShimHost* host,
        std::optional<mac_notifications::mojom::PermissionStatus>
            previous_status,
        mac_notifications::mojom::PermissionStatus status) = 0;
  };

  AppShimHost(Client* client,
              const std::string& app_id,
              const base::FilePath& profile_path,
              bool uses_remote_views);

  AppShimHost(const AppShimHost&) = delete;
  AppShimHost& operator=(const AppShimHost&) = delete;
  ~AppShimHost() override;

  bool UsesRemoteViews() const { return uses_remote_views_; }

  // Lazily initializes `remote_cocoa_application_host_` and sends
  // `CreateRemoteCocoaApplication()` to the shim if not already done. Used when
  // a multi-profile app shim was created for a non-RemoteCocoa profile (e.g. a
  // background launch) and later attaches a profile that uses RemoteCocoa.
  void EnsureRemoteCocoaApplication();

  // Returns true if an AppShimHostBootstrap has already connected to this
  // host.
  bool HasBootstrapConnected() const;

  // Invoked to request that the shim be launched (if it has not been launched
  // already).
  void LaunchShim(
      web_app::ShimLaunchMode launch_mode = web_app::ShimLaunchMode::kNormal);

  // Invoked when the app shim has launched and connected to the browser.
  virtual void OnBootstrapConnected(
      std::unique_ptr<AppShimHostBootstrap> bootstrap);

  // Functions to allow the handler to determine which app this host corresponds
  // to.
  base::FilePath GetProfilePath() const;
  std::string GetAppId() const;

  // Return the factory to use to create new widgets in the same process.
  remote_cocoa::ApplicationHost* GetRemoteCocoaApplicationHost() const;

  // Return the app shim interface. Virtual for tests.
  virtual chrome::mojom::AppShim* GetAppShim() const;

  void SetBadgeLabel(const std::string& badge_label,
                     chrome::mojom::AppShim::SetBadgeLabelCallback callback);

  void SetOnShimConnectedForTesting(base::OnceClosure closure);

  // Overrides the notification permission status for this host and ignores any
  // subsequent status updates reported by the app shim process.
  void SetNotificationPermissionStatusForTesting(
      mac_notifications::mojom::PermissionStatus status);

  // Returns kNullProcessId if no process has connected to this host yet.
  base::ProcessId GetAppShimPid() const;

  // Returns a weak pointer from a factory that is invalidated when a new launch
  // is initiated or when the bootstrap connects.
  base::WeakPtr<AppShimHost> GetLaunchWeakPtr();

  // LINT.IfChange(AppShimLaunchResult)
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class LaunchResult {
    kSuccess = 0,
    kFailedProcessCreation = 1,
    kFailedTerminatedBeforeConnection = 2,
    kSuccessAfterRecreate = 3,
    kMaxValue = kSuccessAfterRecreate,
  };
  // LINT.ThenChange(//tools/metrics/histograms/enums.xml:AppShimLaunchResult)

  // LINT.IfChange(AppShimLifecycleState)
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class LifecycleState {
    kLaunchInitiated = 0,
    kPidReceived = 1,
    kBootstrapConnected = 2,
    kDisconnectedBeforeHandshake = 3,
    kTerminatedAfterConnect = 4,
    kLaunchFailed = 5,
    kMaxValue = kLaunchFailed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/apps/enums.xml:AppShimLifecycleState)

 protected:
  void ChannelError(uint32_t custom_reason, const std::string& description);

  // Helper function to launch the app shim process.
  void LaunchShimInternal(web_app::LaunchShimUpdateBehavior update_behavior,
                          web_app::ShimLaunchMode launch_mode);

  // Called when LaunchShim has launched (or failed to launch) a process.
  void OnShimProcessLaunched(web_app::LaunchShimUpdateBehavior update_behavior,
                             web_app::ShimLaunchMode launch_mode,
                             base::Process shim_process);

  // Called when a shim process returned via OnShimLaunchCompleted has
  // terminated.
  void OnShimProcessTerminated(
      web_app::LaunchShimUpdateBehavior update_behavior,
      web_app::ShimLaunchMode launch_mode);

  // chrome::mojom::AppShimHost.
  void FocusApp() override;
  void ReopenApp() override;
  void FilesOpened(const std::vector<base::FilePath>& files) override;
  void ProfileSelectedFromMenu(const base::FilePath& profile_path) override;
  void OpenAppSettings() override;
  void UrlsOpened(const std::vector<GURL>& urls) override;
  void OpenAppWithOverrideUrl(const GURL& override_url) override;
  void EnableAccessibilitySupport(
      chrome::mojom::AppShimScreenReaderSupportMode mode) override;
  void ApplicationWillTerminate() override;
  void NotificationPermissionStatusChanged(
      mac_notifications::mojom::PermissionStatus status) override;

  // content::HistogramChildProcess:
  void BindChildHistogramFetcherFactory(
      mojo::PendingReceiver<metrics::mojom::ChildHistogramFetcherFactory>
          factory) override;
  bool IsWebiumRenderer() const override;
  uint64_t GetProcessIdForHistogram() const override;

  // Weak, owns |this|.
  const raw_ptr<Client> client_;

  mojo::Receiver<chrome::mojom::AppShimHost> host_receiver_{this};
  mojo::Remote<chrome::mojom::AppShim> app_shim_;
  mojo::PendingReceiver<chrome::mojom::AppShim> app_shim_receiver_;

  // Only allow LaunchShim to have any effect on the first time it is called. If
  // that launch fails, it will re-launch (requesting that the shim be
  // re-created).
  bool launch_shim_has_been_called_ = false;

  std::unique_ptr<AppShimHostBootstrap> bootstrap_;

  std::unique_ptr<remote_cocoa::ApplicationHost> remote_cocoa_application_host_;

  std::string app_id_;
  base::OnceClosure on_shim_connected_for_testing_;
  base::FilePath profile_path_;
  bool uses_remote_views_;

  // Not a system-level PID, rather an ID assigned by content::ChildProcessHost
  // used to identify this process when registering with
  // metrics::SubprocessMetricsProvider.
  const content::ChildProcessId child_process_id_;

  // This holds the histogram allocator to be used for this app shim before it
  // gets passed to the remote host when it finished launching.
  std::unique_ptr<base::PersistentMemoryAllocator> histogram_allocator_;

  // This class is only ever to be used on the UI thread.
  THREAD_CHECKER(thread_checker_);

  // Will be created if accessibility APIs are needed, e.g. if the VoiceOver
  // screen reader is enabled.
  std::unique_ptr<content::ScopedAccessibilityMode> process_accessibility_mode_;

 private:
  void MaybeRecordLaunchResult(LaunchResult result);
  void RecordLifecycleState(LifecycleState state);
  void OnSetBadgeLabelComplete(
      chrome::mojom::AppShim::SetBadgeLabelCallback callback,
      chrome::mojom::AppShimBadgeResult result);

  // If a launch was initiated by Chrome, this stores the launch mode.
  // This is used to log the Apps.AppShim.LaunchResult.{LaunchMode} metric
  // when the launch succeeds (OnBootstrapConnected) or fails
  // (OnShimProcessTerminated). If this is nullopt, no launch is pending
  // or the launch was initiated externally (in which case we don't log).
  std::optional<web_app::ShimLaunchMode> pending_chrome_initiated_launch_mode_;

  // The launch mode that this host was initiated with. Stays populated even
  // after the launch completes, to log AppShimLifecycleState upon termination.
  std::optional<web_app::ShimLaunchMode> initial_launch_mode_;

  // The time at which the current Chrome-initiated launch was initiated.
  // Used to record TimeToConnect / TimeToFailure metrics.
  base::TimeTicks launch_initiated_time_;

  // Tracks if the shim process was successfully created during the current
  // launch attempt.
  bool has_received_pid_ = false;

  // True if we have attempted to recreate the shim during this launch process.
  // Used to distinguish between success on first try vs success after recreate
  // for metrics.
  bool shim_recreated_ = false;

  // Last permission status for the shim sent to
  // `OnNotificationPermissionStatusChanged()`. This is `std::nullopt` if the
  // shim hasn't reported a status yet.
  std::optional<mac_notifications::mojom::PermissionStatus>
      last_notification_permission_status_;
  bool notification_permission_status_overridden_for_testing_ = false;

  // This weak factory is used for launch callbacks only and is invalidated in
  // `OnBootstrapConnected()` and `LaunchShimInternal()`.
  base::WeakPtrFactory<AppShimHost> launch_weak_factory_;
  // Weak factory whose pointers remain valid for the lifetime of `AppShimHost`
  // (including across `OnBootstrapConnected()` for queued `AppShim` messages).
  base::WeakPtrFactory<AppShimHost> weak_factory_{this};
};

#endif  // CHROME_BROWSER_APPS_APP_SHIM_APP_SHIM_HOST_MAC_H_
