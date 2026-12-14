// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/app_shim/app_shim_host_mac.h"

#include <unistd.h>

#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_simple_task_runner.h"
#include "chrome/browser/apps/app_shim/app_shim_host_bootstrap_mac.h"
#include "chrome/common/mac/app_shim.mojom.h"
#include "components/variations/net/variations_command_line.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class TestingAppShim : public chrome::mojom::AppShim {
 public:
  TestingAppShim() = default;
  TestingAppShim(const TestingAppShim&) = delete;
  TestingAppShim& operator=(const TestingAppShim&) = delete;

  chrome::mojom::AppShimHostBootstrap::OnShimConnectedCallback
  GetOnShimConnectedCallback() {
    return base::BindOnce(&TestingAppShim::OnShimConnectedDone,
                          base::Unretained(this));
  }
  mojo::PendingReceiver<chrome::mojom::AppShimHostBootstrap>
  GetHostBootstrapReceiver() {
    return host_bootstrap_remote_.BindNewPipeAndPassReceiver();
  }
  mojo::Remote<chrome::mojom::AppShimHostBootstrap>& host_bootstrap_remote() {
    return host_bootstrap_remote_;
  }

  chrome::mojom::AppShimLaunchResult GetLaunchResult() const {
    EXPECT_TRUE(received_launch_done_result_);
    return launch_done_result_;
  }

  const variations::VariationsCommandLine& GetFeatureState() const {
    EXPECT_TRUE(received_launch_done_result_);
    return received_feature_state_;
  }

  void WaitForLaunchResult() {
    if (received_launch_done_result_) {
      return;
    }
    base::RunLoop run_loop;
    on_launch_done_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  void OnShimConnectedDone(
      chrome::mojom::AppShimLaunchResult result,
      variations::VariationsCommandLine feature_state,
      mojo::PendingReceiver<chrome::mojom::AppShim> app_shim_receiver) {
    received_launch_done_result_ = true;
    launch_done_result_ = result;
    received_feature_state_ = std::move(feature_state);
    if (on_launch_done_closure_) {
      std::move(on_launch_done_closure_).Run();
    }
  }

  // chrome::mojom::AppShim implementation.
  void CreateRemoteCocoaApplication(
      mojo::PendingAssociatedReceiver<remote_cocoa::mojom::Application>
          receiver) override {}
  void CreateCommandDispatcherForWidget(uint64_t widget_id) override {}
  void SetUserAttention(
      chrome::mojom::AppShimAttentionType attention_type) override {}
  void SetBadgeLabel(const std::string& badge_label,
                     SetBadgeLabelCallback callback) override {
    std::move(callback).Run(chrome::mojom::AppShimBadgeResult::kSuccess);
  }
  void UpdateProfileMenu(std::vector<chrome::mojom::ProfileMenuItemPtr>
                             profile_menu_items) override {}
  void UpdateApplicationDockMenu(
      std::vector<chrome::mojom::ApplicationDockMenuItemPtr> dock_menu_items)
      override {}
  void BindNotificationProvider(
      mojo::PendingReceiver<mac_notifications::mojom::MacNotificationProvider>
          provider) override {}
  void RequestNotificationPermission(
      RequestNotificationPermissionCallback callback) override {}
  void SynchronizeNotificationPermissionStatus() override {}
  void BindChildHistogramFetcherFactory(
      mojo::PendingReceiver<metrics::mojom::ChildHistogramFetcherFactory>
          receiver) override {}

  bool received_launch_done_result_ = false;
  chrome::mojom::AppShimLaunchResult launch_done_result_ =
      chrome::mojom::AppShimLaunchResult::kSuccess;
  variations::VariationsCommandLine received_feature_state_;
  base::OnceClosure on_launch_done_closure_;

  mojo::Remote<chrome::mojom::AppShimHostBootstrap> host_bootstrap_remote_;
};

class TestingAppShimHost : public AppShimHost {
 public:
  TestingAppShimHost(Client* client,
                     const std::string& app_id,
                     const base::FilePath& profile_path)
      : AppShimHost(client,
                    app_id,
                    profile_path,
                    false /* uses_remote_views */) {}
  TestingAppShimHost(const TestingAppShimHost&) = delete;
  TestingAppShimHost& operator=(const TestingAppShimHost&) = delete;
  ~TestingAppShimHost() override = default;
};

class TestingAppShimHostBootstrap : public AppShimHostBootstrap {
 public:
  explicit TestingAppShimHostBootstrap(
      mojo::PendingReceiver<chrome::mojom::AppShimHostBootstrap> host_receiver)
      : AppShimHostBootstrap(AuditTokenForCurrentProcess()),
        test_weak_factory_(this) {
    // AppShimHost will bind to the receiver from ServeChannel. For testing
    // purposes, have this receiver passed in at creation.
    host_bootstrap_receiver_.Bind(std::move(host_receiver));
  }
  TestingAppShimHostBootstrap(const TestingAppShimHostBootstrap&) = delete;
  TestingAppShimHostBootstrap& operator=(const TestingAppShimHostBootstrap&) =
      delete;

  base::WeakPtr<TestingAppShimHostBootstrap> GetWeakPtr() {
    return test_weak_factory_.GetWeakPtr();
  }

  using AppShimHostBootstrap::OnShimConnected;

 private:
  base::WeakPtrFactory<TestingAppShimHostBootstrap> test_weak_factory_;

  static audit_token_t AuditTokenForCurrentProcess() {
    audit_token_t token;
    mach_msg_type_number_t size = TASK_AUDIT_TOKEN_COUNT;
    int kr = task_info(mach_task_self(), TASK_AUDIT_TOKEN, (task_info_t)&token,
                       &size);
    CHECK(kr == KERN_SUCCESS) << " Error getting audit token.";
    return token;
  }
};

const char kTestAppId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

chrome::mojom::AppShimInfoPtr MakeAppShimInfo(
    chrome::mojom::AppShimLaunchType launch_type) {
  auto app_shim_info = chrome::mojom::AppShimInfo::New();
  app_shim_info->profile_path = base::FilePath("Profile 1");
  app_shim_info->app_id = kTestAppId;
  app_shim_info->app_url = GURL("https://example.com");
  app_shim_info->launch_type = launch_type;
  return app_shim_info;
}

class AppShimHostTest : public testing::Test,
                        public AppShimHostBootstrap::Client,
                        public AppShimHost::Client {
 public:
  AppShimHostTest() {
    task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();
  }
  AppShimHostTest(const AppShimHostTest&) = delete;
  AppShimHostTest& operator=(const AppShimHostTest&) = delete;
  ~AppShimHostTest() override = default;

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }
  scoped_refptr<base::SingleThreadTaskRunner> task_runner() {
    return task_runner_;
  }
  AppShimHost* host() { return host_.get(); }
  chrome::mojom::AppShimHost* GetMojoHost() { return host_remote_.get(); }

  void DoOnShimConnected(chrome::mojom::AppShimLaunchType launch_type) {
    // Ownership of TestingAppShimHostBootstrap will be transferred to its host.
    (new TestingAppShimHostBootstrap(shim_->GetHostBootstrapReceiver()))
        ->OnShimConnected(host_remote_.BindNewPipeAndPassReceiver(),
                          MakeAppShimInfo(launch_type),
                          shim_->GetOnShimConnectedCallback());
  }

  // Sends OnShimConnected over the bootstrap mojo pipe, so that the
  // implementation receives a real mojo reply callback.
  void DoOnShimConnectedOverMojo(chrome::mojom::AppShimLaunchType launch_type) {
    auto app_shim_info = MakeAppShimInfo(launch_type);
    app_shim_info->notification_action_handler =
        notification_action_handler_.InitWithNewPipeAndPassReceiver();
    new TestingAppShimHostBootstrap(shim_->GetHostBootstrapReceiver());
    shim_->host_bootstrap_remote()->OnShimConnected(
        host_remote_.BindNewPipeAndPassReceiver(), std::move(app_shim_info),
        shim_->GetOnShimConnectedCallback());
  }

  bool IsBootstrapRemoteConnected() {
    return shim_->host_bootstrap_remote().is_connected();
  }

  void WaitForBootstrapRemoteDisconnect() {
    base::RunLoop run_loop;
    shim_->host_bootstrap_remote().set_disconnect_handler(
        run_loop.QuitClosure());
    run_loop.Run();
  }

  chrome::mojom::AppShimLaunchResult GetLaunchResult() {
    RunUntilIdle();
    return shim_->GetLaunchResult();
  }

  chrome::mojom::AppShimLaunchResult WaitForLaunchResult() {
    shim_->WaitForLaunchResult();
    return shim_->GetLaunchResult();
  }

  const variations::VariationsCommandLine& GetFeatureState() {
    shim_->WaitForLaunchResult();
    return shim_->GetFeatureState();
  }

  void SimulateDisconnect() { host_remote_.reset(); }

  void WaitForDisconnect() {
    if (!host_) {
      return;
    }
    base::RunLoop run_loop;
    on_process_disconnected_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 protected:
  // AppShimHostBootstrap::Client:
  void OnShimProcessConnected(
      std::unique_ptr<AppShimHostBootstrap> bootstrap) override {
    ++launch_count_;
    if (bootstrap->GetLaunchType() == chrome::mojom::AppShimLaunchType::kNormal)
      ++launch_now_count_;
    if (!host_) {
      host_ = std::make_unique<TestingAppShimHost>(this, bootstrap->GetAppId(),
                                                   bootstrap->GetProfilePath());
    }
    if (launch_result_ == chrome::mojom::AppShimLaunchResult::kSuccess)
      host_->OnBootstrapConnected(std::move(bootstrap));
    else
      bootstrap->OnFailedToConnectToHost(launch_result_);
  }

  // AppShimHost::Client:
  void OnShimLaunchRequested(
      AppShimHost* host,
      web_app::LaunchShimUpdateBehavior update_behavior,
      web_app::ShimLaunchMode launch_mode,
      apps::ShimLaunchedCallback launched_callback,
      apps::ShimTerminatedCallback terminated_callback) override {
    launched_callback_ = std::move(launched_callback);
    terminated_callback_ = std::move(terminated_callback);
  }
  void OnShimProcessDisconnected(AppShimHost* host) override {
    DCHECK_EQ(host, host_.get());
    host_ = nullptr;
    ++close_count_;
    if (on_process_disconnected_closure_) {
      std::move(on_process_disconnected_closure_).Run();
    }
  }
  void OnShimFocus(AppShimHost* host) override { ++focus_count_; }
  void OnShimReopen(AppShimHost* host) override {}
  void OnShimOpenedFiles(AppShimHost* host,
                         const std::vector<base::FilePath>& files) override {}
  void OnShimSelectedProfile(AppShimHost* host,
                             const base::FilePath& profile_path) override {}
  void OnShimOpenedAppSettings(AppShimHost* host) override {}
  void OnShimOpenedUrls(AppShimHost* host,
                        const std::vector<GURL>& urls) override {}
  void OnShimOpenAppWithOverrideUrl(AppShimHost* host,
                                    const GURL& override_url) override {}
  void OnShimWillTerminate(AppShimHost* host) override {}
  void OnNotificationPermissionStatusChanged(
      AppShimHost* host,
      std::optional<mac_notifications::mojom::PermissionStatus> previous_status,
      mac_notifications::mojom::PermissionStatus status) override {}

  chrome::mojom::AppShimLaunchResult launch_result_ =
      chrome::mojom::AppShimLaunchResult::kSuccess;
  int launch_count_ = 0;
  int launch_now_count_ = 0;
  int close_count_ = 0;
  int focus_count_ = 0;
  apps::ShimLaunchedCallback launched_callback_;
  apps::ShimTerminatedCallback terminated_callback_;
  base::OnceClosure on_process_disconnected_closure_;
  std::unique_ptr<TestingAppShimHost> host_;

 private:
  void SetUp() override {
    testing::Test::SetUp();
    shim_ = std::make_unique<TestingAppShim>();
  }

  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  content::BrowserTaskEnvironment task_environment_;

  std::unique_ptr<TestingAppShim> shim_;

  std::unique_ptr<AppShimHostBootstrap> launched_bootstrap_;

  mojo::Remote<chrome::mojom::AppShimHost> host_remote_;
  mojo::PendingRemote<mac_notifications::mojom::MacNotificationActionHandler>
      notification_action_handler_;
};

}  // namespace

TEST_F(AppShimHostTest, TestOnShimConnectedWithHandler) {
  base::HistogramTester histogram_tester;
  AppShimHostBootstrap::SetClient(this);
  DoOnShimConnected(chrome::mojom::AppShimLaunchType::kNormal);
  EXPECT_EQ(kTestAppId, host()->GetAppId());
  EXPECT_EQ(chrome::mojom::AppShimLaunchResult::kSuccess, GetLaunchResult());
  EXPECT_EQ(1, launch_count_);
  EXPECT_EQ(1, launch_now_count_);
  EXPECT_EQ(0, focus_count_);
  EXPECT_EQ(0, close_count_);

  GetMojoHost()->FocusApp();
  RunUntilIdle();
  EXPECT_EQ(1, focus_count_);

  SimulateDisconnect();
  RunUntilIdle();
  EXPECT_EQ(1, close_count_);
  EXPECT_EQ(nullptr, host());
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix("Apps.AppShim.").empty());
  AppShimHostBootstrap::SetClient(nullptr);
}

TEST_F(AppShimHostTest, TestNoLaunchNow) {
  AppShimHostBootstrap::SetClient(this);
  DoOnShimConnected(chrome::mojom::AppShimLaunchType::kRegisterOnly);
  EXPECT_EQ(kTestAppId, host()->GetAppId());
  EXPECT_EQ(chrome::mojom::AppShimLaunchResult::kSuccess, GetLaunchResult());
  EXPECT_EQ(1, launch_count_);
  EXPECT_EQ(0, launch_now_count_);
  EXPECT_EQ(0, focus_count_);
  EXPECT_EQ(0, close_count_);
  AppShimHostBootstrap::SetClient(nullptr);
}

// A bootstrap may be destroyed while its OnShimConnected reply callback is
// still pending, e.g. when browser shutdown drops queued host-connection
// callbacks. This must close the channel instead of crashing.
TEST_F(AppShimHostTest, DestroyBootstrapWithPendingCallback) {
  // A null client makes OnShimConnected drop the bootstrap without running
  // its callback, as happens when the AppShimListener is destroyed at
  // shutdown.
  AppShimHostBootstrap::SetClient(nullptr);
  DoOnShimConnectedOverMojo(chrome::mojom::AppShimLaunchType::kNormal);
  WaitForBootstrapRemoteDisconnect();
  EXPECT_FALSE(IsBootstrapRemoteConnected());
}

TEST_F(AppShimHostTest, TestFailLaunch) {
  AppShimHostBootstrap::SetClient(this);
  launch_result_ = chrome::mojom::AppShimLaunchResult::kAppNotFound;
  DoOnShimConnected(chrome::mojom::AppShimLaunchType::kNormal);
  EXPECT_EQ(chrome::mojom::AppShimLaunchResult::kAppNotFound,
            GetLaunchResult());
  AppShimHostBootstrap::SetClient(nullptr);
}

TEST_F(AppShimHostTest, TestLifecycleMetricsBackgroundLaunch) {
  base::HistogramTester histogram_tester;
  host_ = std::make_unique<TestingAppShimHost>(this, kTestAppId,
                                               base::FilePath("Profile 1"));
  host_->LaunchShim(web_app::ShimLaunchMode::kBackground);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Background",
      AppShimHost::LifecycleState::kLaunchInitiated, 1);

  // Simulate shim process successfully launching.
  ASSERT_TRUE(launched_callback_);
  std::move(launched_callback_).Run(base::Process::Current());

  histogram_tester.ExpectBucketCount("Apps.AppShim.Lifecycle.Background",
                                     AppShimHost::LifecycleState::kPidReceived,
                                     1);

  // Simulate bootstrap connecting.
  AppShimHostBootstrap::SetClient(this);
  DoOnShimConnected(chrome::mojom::AppShimLaunchType::kRegisterOnly);

  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Background",
      AppShimHost::LifecycleState::kBootstrapConnected, 1);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToConnect.Background", 1);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToFailure.Background", 0);
  histogram_tester.ExpectUniqueSample("Apps.AppShim.LaunchResult.Background",
                                      AppShimHost::LaunchResult::kSuccess, 1);

  // Simulate disconnect.
  SimulateDisconnect();
  RunUntilIdle();

  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Background",
      AppShimHost::LifecycleState::kTerminatedAfterConnect, 1);
  histogram_tester.ExpectTotalCount("Apps.AppShim.Lifecycle.Background", 4);
  AppShimHostBootstrap::SetClient(nullptr);
}

TEST_F(AppShimHostTest, TestLifecycleMetricsFailedLaunch) {
  base::HistogramTester histogram_tester;
  host_ = std::make_unique<TestingAppShimHost>(this, kTestAppId,
                                               base::FilePath("Profile 1"));
  host_->LaunchShim(web_app::ShimLaunchMode::kNormal);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Normal",
      AppShimHost::LifecycleState::kLaunchInitiated, 1);

  // Simulate initial launch failing; this triggers an automatic recreate retry.
  ASSERT_TRUE(launched_callback_);
  std::move(launched_callback_).Run(base::Process());

  histogram_tester.ExpectBucketCount("Apps.AppShim.Lifecycle.Normal",
                                     AppShimHost::LifecycleState::kLaunchFailed,
                                     1);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Normal",
      AppShimHost::LifecycleState::kLaunchInitiated, 2);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToFailure.Normal", 1);

  // Simulate recreated launch also failing.
  ASSERT_TRUE(launched_callback_);
  std::move(launched_callback_).Run(base::Process());

  histogram_tester.ExpectBucketCount("Apps.AppShim.Lifecycle.Normal",
                                     AppShimHost::LifecycleState::kLaunchFailed,
                                     2);
  histogram_tester.ExpectTotalCount("Apps.AppShim.Lifecycle.Normal", 4);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToFailure.Normal", 2);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToConnect.Normal", 0);
  histogram_tester.ExpectUniqueSample(
      "Apps.AppShim.LaunchResult.Normal",
      AppShimHost::LaunchResult::kFailedProcessCreation, 1);
  EXPECT_EQ(1, close_count_);
  EXPECT_EQ(nullptr, host());
}

TEST_F(AppShimHostTest, TestLifecycleMetricsDisconnectedBeforeHandshake) {
  base::HistogramTester histogram_tester;
  host_ = std::make_unique<TestingAppShimHost>(this, kTestAppId,
                                               base::FilePath("Profile 1"));
  host_->LaunchShim(web_app::ShimLaunchMode::kNormal);

  // Simulate shim process successfully launching, then terminating before
  // connecting.
  ASSERT_TRUE(launched_callback_);
  std::move(launched_callback_).Run(base::Process::Current());
  ASSERT_TRUE(terminated_callback_);
  std::move(terminated_callback_).Run();

  histogram_tester.ExpectBucketCount("Apps.AppShim.Lifecycle.Normal",
                                     AppShimHost::LifecycleState::kPidReceived,
                                     1);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Normal",
      AppShimHost::LifecycleState::kDisconnectedBeforeHandshake, 1);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Normal",
      AppShimHost::LifecycleState::kLaunchInitiated, 2);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToFailure.Normal", 1);

  // Simulate the recreated shim launching and connecting successfully.
  ASSERT_TRUE(launched_callback_);
  std::move(launched_callback_).Run(base::Process::Current());
  AppShimHostBootstrap::SetClient(this);
  DoOnShimConnected(chrome::mojom::AppShimLaunchType::kNormal);

  histogram_tester.ExpectBucketCount("Apps.AppShim.Lifecycle.Normal",
                                     AppShimHost::LifecycleState::kPidReceived,
                                     2);
  histogram_tester.ExpectBucketCount(
      "Apps.AppShim.Lifecycle.Normal",
      AppShimHost::LifecycleState::kBootstrapConnected, 1);
  histogram_tester.ExpectTotalCount("Apps.AppShim.TimeToConnect.Normal", 1);
  histogram_tester.ExpectUniqueSample(
      "Apps.AppShim.LaunchResult.Normal",
      AppShimHost::LaunchResult::kSuccessAfterRecreate, 1);
  AppShimHostBootstrap::SetClient(nullptr);
}

TEST_F(AppShimHostTest, PropagatesVariationCountryOverMojo) {
  base::test::ScopedFeatureList scoped_feature_list;
  {
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->SetVariationCountry("us");
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));
  }

  AppShimHostBootstrap::SetClient(this);
  DoOnShimConnectedOverMojo(chrome::mojom::AppShimLaunchType::kNormal);
  EXPECT_EQ(chrome::mojom::AppShimLaunchResult::kSuccess,
            WaitForLaunchResult());
  EXPECT_EQ("us", GetFeatureState().variation_country);

  SimulateDisconnect();
  WaitForDisconnect();
  EXPECT_EQ(nullptr, host());
  AppShimHostBootstrap::SetClient(nullptr);
}
