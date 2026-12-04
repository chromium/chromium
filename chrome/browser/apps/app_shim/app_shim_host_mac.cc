// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/app_shim/app_shim_host_mac.h"

#include <string_view>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_shared_memory.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/strings/strcat.h"
#include "chrome/browser/apps/app_shim/app_shim_host_bootstrap_mac.h"
#include "chrome/browser/web_applications/os_integration/mac/web_app_shortcut_mac.h"
#include "chrome/common/chrome_features.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/metrics/histogram_controller.h"
#include "components/metrics/public/mojom/histogram_fetcher.mojom.h"
#include "components/remote_cocoa/browser/application_host.h"
#include "components/remote_cocoa/common/application.mojom.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/common/process_type.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"

AppShimHost::AppShimHost(AppShimHost::Client* client,
                         const std::string& app_id,
                         const base::FilePath& profile_path,
                         bool uses_remote_views)
    : client_(client),
      app_shim_receiver_(app_shim_.BindNewPipeAndPassReceiver()),
      app_id_(app_id),
      profile_path_(profile_path),
      uses_remote_views_(uses_remote_views),
      child_process_id_(
          content::ChildProcessHost::GenerateChildProcessUniqueId()),
      launch_weak_factory_(this) {
  // Create the interfaces used to host windows, so that browser windows may be
  // created before the host process finishes launching.
  if (uses_remote_views_) {
    EnsureRemoteCocoaApplication();
  }

  auto shared_memory = base::HistogramSharedMemory::Create(
      child_process_id_.value(),
      {content::PROCESS_TYPE_UTILITY, "AppShimMetrics", 512 << 10});
  if (shared_memory) {
    histogram_allocator_ = std::move(shared_memory->allocator);
  }
  metrics::HistogramController::GetInstance()->SetHistogramMemory(
      this,
      shared_memory ? std::move(shared_memory->region)
                    : base::UnsafeSharedMemoryRegion(),
      metrics::HistogramController::ChildProcessMode::kGetHistogramData);
}

AppShimHost::~AppShimHost() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  metrics::HistogramController::GetInstance()->NotifyChildDied(
      GetProcessIdForHistogram());
  // If this instance gets destructed while a test is still waiting for it to be
  // connected, we should unblock the test. The shim would have never connected,
  // but unblocking the test at least can cause the test to fail gracefully
  // rather than timeout waiting for something that will never happen.
  if (on_shim_connected_for_testing_) {
    std::move(on_shim_connected_for_testing_).Run();
  }
}

void AppShimHost::EnsureRemoteCocoaApplication() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  uses_remote_views_ = true;
  if (remote_cocoa_application_host_ ||
      !base::FeatureList::IsEnabled(features::kAppShimRemoteCocoa)) {
    return;
  }
  // Create the interface that will be used by views::NativeWidgetMac to
  // create NSWindows hosted in the app shim process.
  mojo::PendingAssociatedReceiver<remote_cocoa::mojom::Application>
      views_application_receiver;
  remote_cocoa_application_host_ =
      std::make_unique<remote_cocoa::ApplicationHost>(
          &views_application_receiver,
          web_app::GetBundleIdentifierForShim(app_id_, profile_path_));
  app_shim_->CreateRemoteCocoaApplication(
      std::move(views_application_receiver));
}

void AppShimHost::ChannelError(uint32_t custom_reason,
                               const std::string& description) {
  LOG(ERROR) << "Channel error custom_reason:" << custom_reason
             << " description: " << description;

  RecordLifecycleState(LifecycleState::kTerminatedAfterConnect);

  if (auto* provider = metrics::SubprocessMetricsProvider::GetInstance()) {
    provider->DeregisterSubprocessAllocator(child_process_id_);
  } else {
    // SubprocessMetricsProvider can be null in tests.
    CHECK_IS_TEST();
  }

  // OnShimProcessDisconnected will delete |this|.
  client_->OnShimProcessDisconnected(this);
}

void AppShimHost::LaunchShimInternal(
    web_app::LaunchShimUpdateBehavior update_behavior,
    web_app::ShimLaunchMode launch_mode) {
  CHECK(launch_shim_has_been_called_, base::NotFatalUntil::M161);
  CHECK(!bootstrap_, base::NotFatalUntil::M161);
  launch_weak_factory_.InvalidateWeakPtrs();
  pending_chrome_initiated_launch_mode_ = launch_mode;
  initial_launch_mode_ = launch_mode;
  launch_initiated_time_ = base::TimeTicks::Now();
  has_received_pid_ = false;
  RecordLifecycleState(LifecycleState::kLaunchInitiated);
  client_->OnShimLaunchRequested(
      this, update_behavior, launch_mode,
      base::BindOnce(&AppShimHost::OnShimProcessLaunched,
                     launch_weak_factory_.GetWeakPtr(), update_behavior,
                     launch_mode),
      base::BindOnce(&AppShimHost::OnShimProcessTerminated,
                     launch_weak_factory_.GetWeakPtr(), update_behavior,
                     launch_mode));
}

void AppShimHost::OnShimProcessLaunched(
    web_app::LaunchShimUpdateBehavior update_behavior,
    web_app::ShimLaunchMode launch_mode,
    base::Process shim_process) {
  // If a bootstrap connected, then it should have invalidated all weak
  // pointers, preventing this from being called.
  CHECK(!bootstrap_, base::NotFatalUntil::M161);

  // If the shim process was created, then await either an AppShimHostBootstrap
  // connecting or the process exiting.
  if (shim_process.IsValid()) {
    has_received_pid_ = true;
    RecordLifecycleState(LifecycleState::kPidReceived);
    return;
  }

  // Shim launch failing is treated the same as the shim launching but
  // terminating before connecting.
  OnShimProcessTerminated(update_behavior, launch_mode);
}

void AppShimHost::OnShimProcessTerminated(
    web_app::LaunchShimUpdateBehavior update_behavior,
    web_app::ShimLaunchMode launch_mode) {
  CHECK(!bootstrap_, base::NotFatalUntil::M161);

  RecordLifecycleState(has_received_pid_
                           ? LifecycleState::kDisconnectedBeforeHandshake
                           : LifecycleState::kLaunchFailed);

  if (auto* provider = metrics::SubprocessMetricsProvider::GetInstance()) {
    provider->DeregisterSubprocessAllocator(child_process_id_);
  } else {
    // SubprocessMetricsProvider can be null in tests.
    CHECK_IS_TEST();
  }

  // If this was a launch without recreating shims, then the launch may have
  // failed because the shims were not present, or because they were out of
  // date. Try again, recreating the shims this time.
  if (!web_app::RecreateShimsRequested(update_behavior)) {
    DLOG(ERROR) << "Failed to launch shim, attempting to recreate.";
    shim_recreated_ = true;
    LaunchShimInternal(
        web_app::LaunchShimUpdateBehavior::kRecreateUnconditionally,
        launch_mode);
    return;
  }

  // If we attempted to recreate the app shims and still failed to launch, then
  // there is no hope to launch the app. Close its windows (since they will
  // never be seen).
  // TODO(crbug.com/40605763): Consider adding some UI to tell the
  // user that the process launch failed.
  DLOG(ERROR) << "Failed to launch recreated shim, giving up.";

  MaybeRecordLaunchResult(has_received_pid_
                              ? LaunchResult::kFailedTerminatedBeforeConnection
                              : LaunchResult::kFailedProcessCreation);

  // OnShimProcessDisconnected will delete |this|.
  client_->OnShimProcessDisconnected(this);
}

////////////////////////////////////////////////////////////////////////////////
// AppShimHost, chrome::mojom::AppShimHost

void AppShimHost::SetOnShimConnectedForTesting(base::OnceClosure closure) {
  on_shim_connected_for_testing_ = std::move(closure);
}

void AppShimHost::SetNotificationPermissionStatusForTesting(
    mac_notifications::mojom::PermissionStatus status) {
  notification_permission_status_overridden_for_testing_ = true;
  client_->OnNotificationPermissionStatusChanged(
      this, last_notification_permission_status_, status);
  last_notification_permission_status_ = status;
}

base::ProcessId AppShimHost::GetAppShimPid() const {
  if (bootstrap_) {
    return bootstrap_->GetAppShimPid();
  }
  return base::kNullProcessId;
}

base::WeakPtr<AppShimHost> AppShimHost::GetLaunchWeakPtr() {
  return launch_weak_factory_.GetWeakPtr();
}

bool AppShimHost::HasBootstrapConnected() const {
  return bootstrap_ != nullptr;
}

void AppShimHost::OnBootstrapConnected(
    std::unique_ptr<AppShimHostBootstrap> bootstrap) {
  // Prevent any callbacks from any pending launches (e.g, if an internal and
  // external launch happen to race).
  launch_weak_factory_.InvalidateWeakPtrs();

  RecordLifecycleState(LifecycleState::kBootstrapConnected);
  MaybeRecordLaunchResult(LaunchResult::kSuccess);

  CHECK(!bootstrap_, base::NotFatalUntil::M161);
  bootstrap_ = std::move(bootstrap);
  bootstrap_->OnConnectedToHost(std::move(app_shim_receiver_));

  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  host_receiver_.Bind(bootstrap_->GetAppShimHostReceiver());
  host_receiver_.set_disconnect_with_reason_handler(
      base::BindOnce(&AppShimHost::ChannelError, base::Unretained(this)));

  auto* provider = metrics::SubprocessMetricsProvider::GetInstance();
  if (!provider) {
    CHECK_IS_TEST();
  } else if (histogram_allocator_) {
    provider->RegisterSubprocessAllocator(
        child_process_id_, std::make_unique<base::PersistentHistogramAllocator>(
                               std::move(histogram_allocator_)));
  }

  if (on_shim_connected_for_testing_) {
    std::move(on_shim_connected_for_testing_).Run();
  }
}

void AppShimHost::LaunchShim(web_app::ShimLaunchMode launch_mode) {
  if (launch_shim_has_been_called_) {
    return;
  }
  launch_shim_has_been_called_ = true;

  if (bootstrap_) {
    // If there is a connected app shim process, and this is not a background
    // launch, focus the app windows.
    if (launch_mode != web_app::ShimLaunchMode::kBackground) {
      client_->OnShimFocus(this);
    }
  } else {
    // Otherwise, attempt to launch whatever app shims we find.
    LaunchShimInternal(web_app::LaunchShimUpdateBehavior::kDoNotRecreate,
                       launch_mode);
  }
}

void AppShimHost::FocusApp() {
  client_->OnShimFocus(this);
}

void AppShimHost::ReopenApp() {
  client_->OnShimReopen(this);
}

void AppShimHost::FilesOpened(const std::vector<base::FilePath>& files) {
  client_->OnShimOpenedFiles(this, files);
}

void AppShimHost::ProfileSelectedFromMenu(const base::FilePath& profile_path) {
  client_->OnShimSelectedProfile(this, profile_path);
}

void AppShimHost::OpenAppSettings() {
  client_->OnShimOpenedAppSettings(this);
}

void AppShimHost::UrlsOpened(const std::vector<GURL>& urls) {
  client_->OnShimOpenedUrls(this, urls);
}

void AppShimHost::OpenAppWithOverrideUrl(const GURL& override_url) {
  client_->OnShimOpenAppWithOverrideUrl(this, override_url);
}

void AppShimHost::EnableAccessibilitySupport(
    chrome::mojom::AppShimScreenReaderSupportMode mode) {
  content::BrowserAccessibilityState* accessibility_state =
      content::BrowserAccessibilityState::GetInstance();
  switch (mode) {
    case chrome::mojom::AppShimScreenReaderSupportMode::kComplete: {
      process_accessibility_mode_ =
          accessibility_state->CreateScopedModeForProcess(
              ui::kAXModeComplete | ui::AXMode::kFromPlatform);
      break;
    }
    case chrome::mojom::AppShimScreenReaderSupportMode::kPartial: {
      process_accessibility_mode_ =
          accessibility_state->CreateScopedModeForProcess(
              ui::kAXModeBasic | ui::AXMode::kFromPlatform);
      break;
    }
  }
}

void AppShimHost::ApplicationWillTerminate() {
  client_->OnShimWillTerminate(this);
}

void AppShimHost::NotificationPermissionStatusChanged(
    mac_notifications::mojom::PermissionStatus status) {
  if (notification_permission_status_overridden_for_testing_) {
    return;
  }
  client_->OnNotificationPermissionStatusChanged(
      this, last_notification_permission_status_, status);
  last_notification_permission_status_ = status;
}

base::FilePath AppShimHost::GetProfilePath() const {
  // This should only be used by single-profile-app paths.
  // TODO(crbug.com/572515497): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!profile_path_.empty());
  return profile_path_;
}

std::string AppShimHost::GetAppId() const {
  return app_id_;
}

remote_cocoa::ApplicationHost* AppShimHost::GetRemoteCocoaApplicationHost()
    const {
  return remote_cocoa_application_host_.get();
}

chrome::mojom::AppShim* AppShimHost::GetAppShim() const {
  return app_shim_.get();
}

void AppShimHost::SetBadgeLabel(
    const std::string& badge_label,
    chrome::mojom::AppShim::SetBadgeLabelCallback callback) {
  GetAppShim()->SetBadgeLabel(
      badge_label,
      base::BindOnce(&AppShimHost::OnSetBadgeLabelComplete,
                     weak_factory_.GetWeakPtr(),
                     mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                         std::move(callback),
                         chrome::mojom::AppShimBadgeResult::kNoResponse)));
}

void AppShimHost::OnSetBadgeLabelComplete(
    chrome::mojom::AppShim::SetBadgeLabelCallback callback,
    chrome::mojom::AppShimBadgeResult result) {
  if (notification_permission_status_overridden_for_testing_) {
    result = last_notification_permission_status_ ==
                     mac_notifications::mojom::PermissionStatus::kGranted
                 ? chrome::mojom::AppShimBadgeResult::kSuccess
                 : chrome::mojom::AppShimBadgeResult::kBlockedByOSPermission;
  }
  std::move(callback).Run(result);
}

void AppShimHost::BindChildHistogramFetcherFactory(
    mojo::PendingReceiver<metrics::mojom::ChildHistogramFetcherFactory>
        factory) {
  app_shim_->BindChildHistogramFetcherFactory(std::move(factory));
}

bool AppShimHost::IsWebiumRenderer() const {
  return false;
}

void AppShimHost::RecordLifecycleState(LifecycleState state) {
  if (!initial_launch_mode_) {
    return;
  }
  std::string_view mode_str =
      (*initial_launch_mode_ == web_app::ShimLaunchMode::kBackground)
          ? "Background"
          : "Normal";
  base::UmaHistogramEnumeration(
      base::StrCat({"Apps.AppShim.Lifecycle.", mode_str}), state);

  if (state == LifecycleState::kBootstrapConnected) {
    base::UmaHistogramMediumTimes(
        base::StrCat({"Apps.AppShim.TimeToConnect.", mode_str}),
        base::TimeTicks::Now() - launch_initiated_time_);
  } else if (state == LifecycleState::kDisconnectedBeforeHandshake ||
             state == LifecycleState::kLaunchFailed) {
    base::UmaHistogramMediumTimes(
        base::StrCat({"Apps.AppShim.TimeToFailure.", mode_str}),
        base::TimeTicks::Now() - launch_initiated_time_);
  }
}

void AppShimHost::MaybeRecordLaunchResult(LaunchResult result) {
  if (!pending_chrome_initiated_launch_mode_) {
    return;
  }
  if (result == LaunchResult::kSuccess && shim_recreated_) {
    result = LaunchResult::kSuccessAfterRecreate;
  }
  std::string_view mode_str = (*pending_chrome_initiated_launch_mode_ ==
                               web_app::ShimLaunchMode::kBackground)
                                  ? "Background"
                                  : "Normal";
  base::UmaHistogramEnumeration(
      base::StrCat({"Apps.AppShim.LaunchResult.", mode_str}), result);
  pending_chrome_initiated_launch_mode_.reset();
}

uint64_t AppShimHost::GetProcessIdForHistogram() const {
  // TODO(crbug.com/379869738): Remove GetUnsafeValue.
  return child_process_id_.GetUnsafeValue();
}
