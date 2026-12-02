// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/jobs/finalize_install_or_update_job.h"

#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gtest_util.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/time/default_clock.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/commands/web_app_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/model/integrity_block_data.h"
#include "chrome/browser/web_applications/model/management_data.h"
#include "chrome/browser/web_applications/model/migration_behavior.h"
#include "chrome/browser/web_applications/model/migration_source.h"
#include "chrome/browser/web_applications/os_integration/os_integration_sub_manager.h"
#include "chrome/browser/web_applications/os_integration/shortcut_creation_reason.h"
#include "chrome/browser/web_applications/proto/web_app_install_state.pb.h"
#include "chrome/browser/web_applications/scope_extension_info.h"
#include "chrome/browser/web_applications/test/fake_os_integration_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_origin_association_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/test_file_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_manager.h"
#include "chrome/browser/web_applications/web_app_install_utils.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/common/chrome_features.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/sync/base/time.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#include "components/webapps/isolated_web_apps/types/iwa_origin.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_LINUX)
#include "base/nix/xdg_util.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace web_app {

namespace {

using testing::_;

constexpr char kDefaultAppUrl[] = "https://foo.example";
constexpr char16_t kDefaultAppTitle[] = u"Foo Title";

struct FinalizeInstallResult {
  webapps::AppId installed_app_id;
  webapps::InstallResultCode code;
};

class MockWebAppCommandScheduler : public WebAppCommandScheduler {
 public:
  explicit MockWebAppCommandScheduler(Profile& profile)
      : WebAppCommandScheduler(profile) {}
  ~MockWebAppCommandScheduler() override = default;

  MOCK_METHOD(void,
              ScheduleResolveWebAppPendingMigrationInfo,
              (base::OnceClosure callback, const base::Location& location),
              (override));
};

class FinalizeInstallOrUpdateJobWrapperCommand
    : public WebAppCommand<AppLock,
                           webapps::AppId,
                           webapps::InstallResultCode> {
 public:
  FinalizeInstallOrUpdateJobWrapperCommand(
      Profile* profile,
      const WebAppInstallInfo& install_info,
      const FinalizeJobOptions& options,
      base::OnceCallback<void(webapps::AppId, webapps::InstallResultCode)>
          callback,
      std::unique_ptr<FinalizerDelegate> finalizer_delegate = nullptr)
      : WebAppCommand<AppLock, webapps::AppId, webapps::InstallResultCode>(
            "FinalizeInstallOrUpdateJobWrapperCommand",
            AppLockDescription(
                GenerateAppId(std::nullopt, install_info.start_url())),
            std::move(callback),
            std::make_tuple(webapps::AppId(),
                            webapps::InstallResultCode::
                                kCancelledOnWebAppProviderShuttingDown)),
        profile_(profile),
        install_info_(install_info.Clone()),
        options_(options),
        finalizer_delegate_(std::move(finalizer_delegate)) {}

  void StartWithLock(std::unique_ptr<AppLock> lock) override {
    lock_ = std::move(lock);
    job_ = std::make_unique<FinalizeInstallOrUpdateJob>(
        *profile_, lock_.get(), lock_.get(), install_info_, options_,
        std::move(finalizer_delegate_));
    job_->Start(base::BindOnce(
        &FinalizeInstallOrUpdateJobWrapperCommand::OnInstallFinalized,
        weak_factory_.GetWeakPtr()));
  }

  void OnInstallFinalized(const webapps::AppId& app_id,
                          webapps::InstallResultCode code) {
    CompleteAndSelfDestruct(webapps::IsSuccess(code) ? CommandResult::kSuccess
                                                     : CommandResult::kFailure,
                            app_id, code);
  }

 private:
  raw_ptr<Profile> profile_;
  WebAppInstallInfo install_info_;
  FinalizeJobOptions options_;
  std::unique_ptr<FinalizerDelegate> finalizer_delegate_;
  std::unique_ptr<AppLock> lock_;
  std::unique_ptr<FinalizeInstallOrUpdateJob> job_;
  base::WeakPtrFactory<FinalizeInstallOrUpdateJobWrapperCommand> weak_factory_{
      this};
};

class TestInstallManagerObserver : public WebAppInstallManagerObserver {
 public:
  explicit TestInstallManagerObserver(WebAppInstallManager* install_manager) {
    install_manager_observation_.Observe(install_manager);
  }

  void OnWebAppManifestUpdated(const webapps::AppId& app_id) override {
    web_app_manifest_updated_called_ = true;
  }

  bool web_app_manifest_updated_called() const {
    return web_app_manifest_updated_called_;
  }

 private:
  bool web_app_manifest_updated_called_ = false;
  base::ScopedObservation<WebAppInstallManager, WebAppInstallManagerObserver>
      install_manager_observation_{this};
};

class TestOsIntegrationManager : public FakeOsIntegrationManager {
 public:
  explicit TestOsIntegrationManager(Profile* profile)
      : FakeOsIntegrationManager(profile,
                                 /*file_handler_manager=*/nullptr,
                                 /*protocol_handler_manager=*/nullptr) {}
  ~TestOsIntegrationManager() override = default;

  void Synchronize(
      const webapps::AppId& app_id,
      base::OnceClosure callback,
      std::optional<SynchronizeOsOptions> options = std::nullopt) override {
    last_synchronize_options_ = options;
    FakeOsIntegrationManager::Synchronize(app_id, std::move(callback), options);
  }

  const std::optional<SynchronizeOsOptions>& last_synchronize_options() const {
    return last_synchronize_options_;
  }

 private:
  std::optional<SynchronizeOsOptions> last_synchronize_options_;
};

}  // namespace

class FinalizeInstallOrUpdateJobTest : public WebAppTest {
 public:
  FinalizeInstallOrUpdateJobTest() = default;
  FinalizeInstallOrUpdateJobTest(const FinalizeInstallOrUpdateJobTest&) =
      delete;
  FinalizeInstallOrUpdateJobTest& operator=(
      const FinalizeInstallOrUpdateJobTest&) = delete;
  ~FinalizeInstallOrUpdateJobTest() override = default;

  void SetUp() override {
    WebAppTest::SetUp();

    FakeWebAppProvider* provider = FakeWebAppProvider::Get(profile());
    auto install_manager =
        std::make_unique<WebAppInstallManager>(profile()->GetPrefs());
    install_manager_observer_ =
        std::make_unique<TestInstallManagerObserver>(install_manager.get());
    provider->SetInstallManager(std::move(install_manager));
    provider->SetOriginAssociationManager(
        std::make_unique<FakeWebAppOriginAssociationManager>(*profile()));

    auto os_integration_manager =
        std::make_unique<TestOsIntegrationManager>(profile());
    os_integration_manager_ = os_integration_manager.get();
    provider->SetOsIntegrationManager(std::move(os_integration_manager));

    auto mock_scheduler =
        std::make_unique<MockWebAppCommandScheduler>(*profile());
    mock_scheduler_ = mock_scheduler.get();
    // Expect (and flush at the end of this method) initially scheduled pending
    // migration sync command.
    EXPECT_CALL(*mock_scheduler_,
                ScheduleResolveWebAppPendingMigrationInfo(_, _))
        .WillOnce(base::test::RunOnceClosure<0>());
    provider->SetScheduler(std::move(mock_scheduler));

    test::AwaitStartWebAppProviderAndSubsystems(profile());

    provider->command_manager().AwaitAllCommandsCompleteForTesting();
    testing::Mock::VerifyAndClearExpectations(mock_scheduler_);
  }

  void TearDown() override {
    os_integration_manager_ = nullptr;
    mock_scheduler_ = nullptr;
    install_manager_observer_.reset();
    WebAppTest::TearDown();
  }

  std::unique_ptr<WebAppInstallInfo> CreateAppInfo(std::string_view start_url,
                                                   std::u16string title) {
    auto info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(start_url));
    info->title = std::move(title);
    return info;
  }

  IconBitmaps CreateDummyIconBitmaps() {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(16, 16);
    IconBitmaps bitmaps;
    bitmaps.any[16] = std::move(bitmap);
    return bitmaps;
  }

  FinalizeInstallResult AwaitFinalizeInstallOrUpdate(
      const WebAppInstallInfo& info,
      const FinalizeJobOptions& options,
      std::unique_ptr<FinalizerDelegate> delegate = nullptr) {
    FinalizeInstallResult result{};
    base::test::TestFuture<webapps::AppId, webapps::InstallResultCode> future;
    provider().command_manager().ScheduleCommand(
        std::make_unique<FinalizeInstallOrUpdateJobWrapperCommand>(
            profile(), info, options, future.GetCallback(),
            std::move(delegate)));
    result.code = future.Get<webapps::InstallResultCode>();
    result.installed_app_id = future.Get<webapps::AppId>();
    return result;
  }

  void AddFileHandler(
      std::vector<blink::Manifest::FileHandler>* file_handlers) {
    blink::Manifest::FileHandler file_handler;
    file_handler.action = GURL("https://example.com/action");
    file_handler.name = u"Test handler";
    file_handler.accept[u"application/pdf"].emplace_back(u".pdf");
    file_handlers->push_back(std::move(file_handler));
  }

  WebAppProvider& provider() { return *WebAppProvider::GetForTest(profile()); }
  WebAppRegistrar& registrar() { return provider().registrar_unsafe(); }
  WebAppInstallManager& install_manager() {
    return provider().install_manager();
  }

 protected:
  std::unique_ptr<TestInstallManagerObserver> install_manager_observer_;
  raw_ptr<TestOsIntegrationManager> os_integration_manager_ = nullptr;
  raw_ptr<MockWebAppCommandScheduler> mock_scheduler_;

 private:
  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
};

TEST_F(FinalizeInstallOrUpdateJobTest, BasicInstallSucceeds) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest, ConcurrentInstallSucceeds) {
  auto info1 = CreateAppInfo("https://foo1.example", u"Foo1 Title");
  auto info2 = CreateAppInfo("https://foo2.example", u"Foo2 Title");

  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  base::test::TestFuture<webapps::AppId, webapps::InstallResultCode> future1;
  base::test::TestFuture<webapps::AppId, webapps::InstallResultCode> future2;

  // Start install finalization for the 1st app.
  provider().command_manager().ScheduleCommand(
      std::make_unique<FinalizeInstallOrUpdateJobWrapperCommand>(
          profile(), *info1, options, future1.GetCallback()));

  // Start install finalization for the 2nd app.
  provider().command_manager().ScheduleCommand(
      std::make_unique<FinalizeInstallOrUpdateJobWrapperCommand>(
          profile(), *info2, options, future2.GetCallback()));

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            future1.Get<webapps::InstallResultCode>());
  EXPECT_EQ(
      future1.Get<webapps::AppId>(),
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info1->start_url()));

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall,
            future2.Get<webapps::InstallResultCode>());
  EXPECT_EQ(
      future2.Get<webapps::AppId>(),
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info2->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallStoresLatestWebAppInstallSource) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::WebappInstallSource::INTERNAL_DEFAULT,
            *registrar().GetLatestAppInstallSource(result.installed_app_id));
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       NonLocalThenLocalInstallSetsBothInstallTime) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  options.install_state = proto::SUGGESTED_FROM_ANOTHER_DEVICE;
  // OS Hooks must be disabled for non-locally installed app.
  options.add_to_applications_menu = false;
  options.add_to_desktop = false;
  options.add_to_quick_launch_bar = false;

  {
    FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

    ASSERT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
    const WebApp* installed_app =
        registrar().GetAppById(result.installed_app_id);

    EXPECT_EQ(proto::SUGGESTED_FROM_ANOTHER_DEVICE,
              installed_app->install_state());
    EXPECT_TRUE(installed_app->first_install_time().is_null());
    EXPECT_TRUE(installed_app->latest_install_time().is_null());
  }

  options.install_state = proto::INSTALLED_WITH_OS_INTEGRATION;

  {
    FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

    ASSERT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
    const WebApp* installed_app =
        registrar().GetAppById(result.installed_app_id);

    EXPECT_EQ(proto::INSTALLED_WITH_OS_INTEGRATION,
              installed_app->install_state());
    EXPECT_FALSE(installed_app->first_install_time().is_null());
    EXPECT_FALSE(installed_app->latest_install_time().is_null());
    EXPECT_EQ(installed_app->first_install_time(),
              installed_app->latest_install_time());
  }
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       LatestInstallTimeAlwaysUpdatedIfReinstalled) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  options.add_to_applications_menu = false;
  options.add_to_desktop = false;
  options.add_to_quick_launch_bar = false;
  options.install_state = proto::InstallState::INSTALLED_WITH_OS_INTEGRATION;

  base::Time old_first_install_time;
  base::Time old_latest_install_time;

  base::SimpleTestClock test_clock;
  provider().SetClockForTesting(&test_clock);
  auto toProtoResolutionTime = [](base::Time time) {
    return syncer::ProtoTimeToTime(syncer::TimeToProtoTime(time));
  };
  test_clock.SetNow(toProtoResolutionTime(base::Time::Now()));

  {
    FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

    ASSERT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
    const WebApp* installed_app =
        registrar().GetAppById(result.installed_app_id);

    EXPECT_EQ(installed_app->install_state(),
              proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
    old_first_install_time = installed_app->first_install_time();
    old_latest_install_time = installed_app->latest_install_time();
    EXPECT_FALSE(old_first_install_time.is_null());
    EXPECT_FALSE(old_latest_install_time.is_null());
    EXPECT_EQ(old_first_install_time, old_latest_install_time);
    EXPECT_EQ(old_first_install_time, toProtoResolutionTime(test_clock.Now()));
  }
  test_clock.Advance(base::Hours(1));

  // Try reinstalling the same app again, the latest install time should be
  // updated but the first install time should still stay the same.
  {
    FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

    ASSERT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
    const WebApp* installed_app =
        registrar().GetAppById(result.installed_app_id);

    EXPECT_EQ(installed_app->install_state(),
              proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
    EXPECT_FALSE(installed_app->first_install_time().is_null());
    EXPECT_FALSE(installed_app->latest_install_time().is_null());
    EXPECT_EQ(installed_app->first_install_time(), old_first_install_time);
    EXPECT_NE(installed_app->latest_install_time(), old_latest_install_time);
    EXPECT_EQ(installed_app->latest_install_time(),
              toProtoResolutionTime(test_clock.Now()));
  }
  // Reset the clock to the default clock, so raw_ptr issues don't happen.
  provider().SetClockForTesting(base::DefaultClock::GetInstance());
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallNoDesktopShortcut) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_desktop = false;

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallNoQuickLaunchBarShortcut) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_quick_launch_bar = false;

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       InstallNoDesktopShortcutAndNoQuickLaunchBarShortcut) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_desktop = false;
  options.add_to_quick_launch_bar = false;

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallNoCreateOsShorcuts) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_desktop = false;
  options.add_to_quick_launch_bar = false;
  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       InstallOsHooksEnabledForUserInstalledApps) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallUrlSetInWebAppDB) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  info->install_url = GURL("https://foo.example/installer");
  FinalizeJobOptions options(webapps::WebappInstallSource::EXTERNAL_POLICY);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_EQ(
      result.installed_app_id,
      GenerateAppId(/*manifest_id_path=*/std::nullopt, info->start_url()));

  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  ASSERT_TRUE(installed_app);
  EXPECT_TRUE(
      installed_app->management_data().HasSource(WebAppManagement::kPolicy));
  EXPECT_FALSE(installed_app->management_data().IsPlaceholder(
      WebAppManagement::kPolicy));
  EXPECT_THAT(installed_app->management_data().GetInstallUrls(
                  WebAppManagement::kPolicy),
              testing::ElementsAre(GURL("https://foo.example/installer")));
}

TEST(FinalizeInstallOrUpdateJobStaticTest, WriteManagementData) {
  const GURL start_url(kDefaultAppUrl);
  const GURL install_url("https://foo.example/installer");

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    app.AddSource(WebAppManagement::kPolicy);
    FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kPolicy, /*is_placeholder=*/true, install_url,
        /*additional_policy_ids=*/{});
    EXPECT_TRUE(app.management_data().IsPlaceholder(WebAppManagement::kPolicy));
    EXPECT_THAT(app.management_data().GetInstallUrls(WebAppManagement::kPolicy),
                testing::ElementsAre(install_url));
  }

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    app.AddSource(WebAppManagement::kWebAppStore);
    FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kWebAppStore, /*is_placeholder=*/false, GURL(),
        /*additional_policy_ids=*/{"id1"});
    EXPECT_TRUE(
        app.management_data().HasSource(WebAppManagement::kWebAppStore));
    EXPECT_THAT(app.management_data().GetAdditionalPolicyIds(),
                testing::ElementsAre("id1"));
  }

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    app.AddSource(WebAppManagement::kUserInstalled);
    app.AddSource(WebAppManagement::kSync);
    FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kUserInstalled, /*is_placeholder=*/false,
        install_url, /*additional_policy_ids=*/{});
    FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kSync, /*is_placeholder=*/false, install_url,
        /*additional_policy_ids=*/{});
    EXPECT_FALSE(app.management_data().HasInstallUrl(install_url));
  }
}

TEST(FinalizeInstallOrUpdateJobDeathTest, WriteManagementDataChecks) {
  const GURL start_url(kDefaultAppUrl);
  const GURL install_url("https://foo.example/installer");

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    EXPECT_CHECK_DEATH(FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kUserInstalled, /*is_placeholder=*/false,
        /*install_url=*/GURL(), /*additional_policy_ids=*/{}));
  }

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    app.AddSource(WebAppManagement::kDefault);
    EXPECT_CHECK_DEATH(FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kDefault, /*is_placeholder=*/true, install_url,
        /*additional_policy_ids=*/{}));
  }

  {
    WebApp app(GenerateManifestIdFromStartUrlOnly(start_url), start_url,
               start_url.GetWithoutFilename());
    app.AddSource(WebAppManagement::kPolicy);
    EXPECT_CHECK_DEATH(FinalizeInstallOrUpdateJob::WriteManagementData(
        app, WebAppManagement::kPolicy, /*is_placeholder=*/false, install_url,
        /*additional_policy_ids=*/{"id1"}));
  }
}

TEST_F(FinalizeInstallOrUpdateJobTest, PopUpContentSettingsGrantedForIwa) {
  std::unique_ptr<ScopedBundledIsolatedWebApp> app =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion("1.0.0"))
          .BuildBundle();
  app->TrustSigningKey();
  const web_app::IsolatedWebAppUrlInfo url_info =
      app->InstallChecked(profile());
  scoped_refptr<HostContentSettingsMap> host_content_settings_map(
      HostContentSettingsMapFactory::GetForProfile(profile()));

  EXPECT_EQ(ContentSetting::CONTENT_SETTING_ALLOW,
            host_content_settings_map->GetContentSetting(
                url_info.origin().GetURL(), url_info.origin().GetURL(),
                ContentSettingsType::POPUPS));
}

TEST_F(FinalizeInstallOrUpdateJobTest, ValidateOriginAssociationsApproved) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  auto scope_extension =
      ScopeExtensionInfo::CreateForScope(GURL(kDefaultAppUrl),
                                         /*has_origin_wildcard=*/true);
  CHECK(!scope_extension.origin.opaque());
  info->scope_extensions = {scope_extension};

  // Set data such that scope_extension will be returned in validated data.
  std::map<ScopeExtensionInfo, ScopeExtensionInfo> data = {
      {scope_extension, scope_extension}};
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetData(data);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  EXPECT_EQ(installed_app->install_state(),
            proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  EXPECT_EQ(ScopeExtensions({scope_extension}),
            installed_app->validated_scope_extensions());
}

TEST_F(FinalizeInstallOrUpdateJobTest, ValidateOriginAssociationsDenied) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  auto scope_extension =
      ScopeExtensionInfo::CreateForScope(GURL(kDefaultAppUrl),
                                         /*has_origin_wildcard=*/true);
  info->scope_extensions = {scope_extension};

  // Set data such that scope_extension will not be returned in validated data.
  std::map<ScopeExtensionInfo, ScopeExtensionInfo> data;
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetData(data);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  EXPECT_EQ(installed_app->install_state(),
            proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  EXPECT_EQ(ScopeExtensions(), installed_app->validated_scope_extensions());
}

TEST_F(FinalizeInstallOrUpdateJobTest, ValidateMigrationSourcesApproved) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  MigrationSource source(
      webapps::ManifestId(GURL("https://migration.foo.example/")),
      MigrationBehavior::kSuggest);
  info->migration_sources = {source};

  // Set data such that migration source will be returned in validated data.
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetMigrationSourcesData(
          {webapps::ManifestId(GURL("https://migration.foo.example/"))});

  EXPECT_CALL(*mock_scheduler_, ScheduleResolveWebAppPendingMigrationInfo(_, _))
      .WillOnce(base::test::RunOnceClosure<0>());

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  EXPECT_THAT(
      installed_app->unvalidated_migration_sources(),
      testing::ElementsAre(testing::Property(
          &MigrationSource::manifest_id,
          webapps::ManifestId(GURL("https://migration.foo.example/")))));
  EXPECT_THAT(
      installed_app->validated_migration_sources(),
      testing::ElementsAre(testing::Property(
          &MigrationSource::manifest_id,
          webapps::ManifestId(GURL("https://migration.foo.example/")))));
}

TEST_F(FinalizeInstallOrUpdateJobTest, ValidateShortcutsSanitizedOutsideScope) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  WebAppShortcutsMenuItemInfo valid_shortcut;
  valid_shortcut.name = u"Valid";
  valid_shortcut.url = GURL("https://foo.example/shortcut");

  WebAppShortcutsMenuItemInfo invalid_shortcut;
  invalid_shortcut.name = u"Invalid";
  invalid_shortcut.url = GURL("https://bar.example/shortcut");

  info->shortcuts_menu_item_infos = {valid_shortcut, invalid_shortcut};

  // Provide dummy icon bitmaps for both shortcuts.
  info->shortcuts_menu_icon_bitmaps = {CreateDummyIconBitmaps(),
                                       CreateDummyIconBitmaps()};

  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);

  // The invalid shortcut should be removed.
  ASSERT_EQ(1u, installed_app->shortcuts_menu_item_infos().size());
  EXPECT_EQ(u"Valid", installed_app->shortcuts_menu_item_infos()[0].name);
}

TEST_F(FinalizeInstallOrUpdateJobTest, ValidateShortcutsKeptInExtendedScope) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  WebAppShortcutsMenuItemInfo extended_scope_shortcut;
  extended_scope_shortcut.name = u"Extended Scope";
  extended_scope_shortcut.url = GURL("https://bar.example/shortcut");

  info->shortcuts_menu_item_infos = {extended_scope_shortcut};
  info->shortcuts_menu_icon_bitmaps = {CreateDummyIconBitmaps()};

  // Add bar.example as a validated scope extension.
  auto scope_extension =
      ScopeExtensionInfo::CreateForScope(GURL("https://bar.example/"),
                                         /*has_origin_wildcard=*/true);
  info->scope_extensions = {scope_extension};

  // Set data such that scope_extension will be returned in validated data.
  std::map<ScopeExtensionInfo, ScopeExtensionInfo> data = {
      {scope_extension, scope_extension}};
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetData(data);

  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);

  // The shortcut should be kept since it is in the validated extended scope.
  ASSERT_EQ(1u, installed_app->shortcuts_menu_item_infos().size());
  EXPECT_EQ(u"Extended Scope",
            installed_app->shortcuts_menu_item_infos()[0].name);
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       SuggestedFromMigrationSucceedsWithoutValidatedSource) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  options.install_state = proto::InstallState::SUGGESTED_FROM_MIGRATION;
  options.add_to_applications_menu = false;
  options.add_to_desktop = false;
  options.add_to_quick_launch_bar = false;

  MigrationSource source(
      webapps::ManifestId(GURL("https://migration.foo.example/")),
      MigrationBehavior::kSuggest);
  info->migration_sources = {source};

  // Set data such that migration source will NOT be returned in validated data.
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetMigrationSourcesData({});

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  EXPECT_EQ(proto::InstallState::SUGGESTED_FROM_MIGRATION,
            installed_app->install_state());
  EXPECT_THAT(
      installed_app->unvalidated_migration_sources(),
      testing::ElementsAre(testing::Property(
          &MigrationSource::manifest_id,
          webapps::ManifestId(GURL("https://migration.foo.example/")))));
  EXPECT_TRUE(installed_app->validated_migration_sources().empty());
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       SuggestedFromMigrationFailsWithoutMigrationSources) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);
  options.install_state = proto::InstallState::SUGGESTED_FROM_MIGRATION;

  info->migration_sources = {};

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kNoValidMigrationSource, result.code);
  EXPECT_FALSE(registrar().GetAppById(result.installed_app_id));
}

class FinalizeInstallOrUpdateJobTestQueriesAndFragments
    : public FinalizeInstallOrUpdateJobTest,
      public testing::WithParamInterface<std::tuple<std::string, std::string>> {
 public:
  FinalizeInstallOrUpdateJobTestQueriesAndFragments() = default;
  FinalizeInstallOrUpdateJobTestQueriesAndFragments(
      const FinalizeInstallOrUpdateJobTestQueriesAndFragments&) = delete;
  FinalizeInstallOrUpdateJobTestQueriesAndFragments& operator=(
      const FinalizeInstallOrUpdateJobTestQueriesAndFragments&) = delete;
  ~FinalizeInstallOrUpdateJobTestQueriesAndFragments() override = default;
};

TEST_P(FinalizeInstallOrUpdateJobTestQueriesAndFragments,
       ValidateOriginAssociationsDropQueriesAndFragments) {
  std::string start_url_str, expected_sanitized_start_url_str;
  std::tie(start_url_str, expected_sanitized_start_url_str) = GetParam();
  GURL start_url(start_url_str);
  GURL expected_sanitized_start_url(expected_sanitized_start_url_str);
  auto info = CreateAppInfo(start_url_str, kDefaultAppTitle);
  FinalizeJobOptions options(webapps::WebappInstallSource::INTERNAL_DEFAULT);

  auto scope_extension =
      ScopeExtensionInfo::CreateForScope(start_url,
                                         /*has_origin_wildcard=*/true);
  CHECK(!scope_extension.origin.opaque());
  info->scope_extensions = {scope_extension};

  // Set data such that scope_extension will be returned in validated data.
  std::map<ScopeExtensionInfo, ScopeExtensionInfo> data = {
      {scope_extension, scope_extension}};
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetData(data);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  const WebApp* installed_app = registrar().GetAppById(result.installed_app_id);
  EXPECT_EQ(installed_app->install_state(),
            proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  EXPECT_EQ(ScopeExtensions({scope_extension}),
            installed_app->validated_scope_extensions());
  for (const auto& scope_ext_info :
       installed_app->validated_scope_extensions()) {
    ASSERT_EQ(expected_sanitized_start_url, scope_ext_info.scope);
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    FinalizeInstallOrUpdateJobTestQueriesAndFragments,
    testing::Values(
        std::tuple<std::string, std::string>("https://foo.example/path",
                                             "https://foo.example/path"),
        std::tuple<std::string, std::string>(
            "https://foo.example/search?q=querystring",
            "https://foo.example/search"),
        std::tuple<std::string, std::string>("https://foo.example/#hello",
                                             "https://foo.example"),
        std::tuple<std::string, std::string>(
            "https://foo.example/search?q=querystring#hello",
            "https://foo.example/search")));

TEST_F(FinalizeInstallOrUpdateJobTest,
       FinalizeJobQuickLaunchBarPinningEnabled) {
  auto info = WebAppInstallInfo::CreateWithStartUrlForTesting(
      GURL("https://foo.example"));
  info->title = u"Foo Title";
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_quick_launch_bar = true;

  static_cast<FakeWebAppUiManager&>(provider().ui_manager())
      .SetCanAddAppToQuickLaunchBar(true);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_TRUE(
      provider().ui_manager().IsAppInQuickLaunchBar(result.installed_app_id));
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       FinalizeJobQuickLaunchBarPinningDisabled) {
  auto info = WebAppInstallInfo::CreateWithStartUrlForTesting(
      GURL("https://foo.example"));
  info->title = u"Foo Title";
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);
  options.add_to_quick_launch_bar = false;

  static_cast<FakeWebAppUiManager&>(provider().ui_manager())
      .SetCanAddAppToQuickLaunchBar(true);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  EXPECT_FALSE(
      provider().ui_manager().IsAppInQuickLaunchBar(result.installed_app_id));
}

TEST_F(FinalizeInstallOrUpdateJobTest, OnWebAppManifestUpdatedTriggered) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  test::InstallWebApp(profile(),
                      std::make_unique<WebAppInstallInfo>(info->Clone()),
                      /*overwrite_existing_manifest_fields=*/true,
                      webapps::WebappInstallSource::EXTERNAL_POLICY);

  base::SimpleTestClock clock;
  clock.SetNow(base::Time::UnixEpoch() + base::Microseconds(1234567));
  provider().SetClockForTesting(&clock);
  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  provider().SetClockForTesting(base::DefaultClock::GetInstance());

  ASSERT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);
  const WebApp* app = registrar().GetAppById(result.installed_app_id);
  ASSERT_TRUE(app);
  EXPECT_EQ(syncer::ProtoTimeToTime(syncer::TimeToProtoTime(clock.Now())),
            app->manifest_update_time());
  EXPECT_TRUE(install_manager_observer_->web_app_manifest_updated_called());
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       FailedSilentUpdateLeavesManifestUpdateTimeUnset) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  const webapps::AppId app_id = test::InstallWebApp(
      profile(), std::make_unique<WebAppInstallInfo>(info->Clone()),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_POLICY);

  info->icon_bitmaps = CreateDummyIconBitmaps();
  provider().file_utils()->AsTestFileUtils()->SetRemainingDiskSpaceSize(0);
  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  ASSERT_EQ(webapps::InstallResultCode::kWriteDataFailed, result.code);
  const WebApp* app = registrar().GetAppById(app_id);
  ASSERT_TRUE(app);
  EXPECT_TRUE(app->manifest_update_time().is_null());
}

TEST_F(FinalizeInstallOrUpdateJobTest, ManifestUpdateOsIntegrationDefaultApps) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  webapps::AppId app_id = test::InstallWebAppWithoutOsIntegration(
      profile(), std::make_unique<WebAppInstallInfo>(info->Clone()),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_DEFAULT);
  EXPECT_EQ(proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION,
            registrar().GetInstallState(app_id));

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  EXPECT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);
  EXPECT_TRUE(install_manager_observer_->web_app_manifest_updated_called());

  // Post manifest update, OS integration is not triggered for default apps.
  EXPECT_EQ(proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION,
            registrar().GetInstallState(app_id));
}

TEST_F(FinalizeInstallOrUpdateJobTest, InstallOsHooksDisabledForDefaultApps) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  webapps::AppId app_id = test::InstallWebAppWithoutOsIntegration(
      profile(), std::make_unique<WebAppInstallInfo>(info->Clone()),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_DEFAULT);

  EXPECT_EQ(app_id, GenerateAppId(/*manifest_id_path=*/std::nullopt,
                                  info->start_url()));

  // Update the app, adding a file handler.
  std::vector<blink::Manifest::FileHandler> file_handlers;
  AddFileHandler(&file_handlers);
  PopulateFileHandlerInfoFromManifest(file_handlers, info->start_url(),
                                      info.get());

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  EXPECT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);
}

TEST_F(FinalizeInstallOrUpdateJobTest, MigrationSourceChangeSchedulesSync) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetMigrationSourcesData(
          {webapps::ManifestId(GURL("https://migration.foo.example/"))});

  // 1. Install without migration sources.
  test::InstallWebApp(profile(),
                      std::make_unique<WebAppInstallInfo>(info->Clone()),
                      /*overwrite_existing_manifest_fields=*/true,
                      webapps::WebappInstallSource::INTERNAL_DEFAULT);

  // 2. Expect ScheduleResolveWebAppPendingMigrationInfo to be called.
  EXPECT_CALL(*mock_scheduler_, ScheduleResolveWebAppPendingMigrationInfo(_, _))
      .WillOnce(base::test::RunOnceClosure<0>());

  // 3. Finalize update with migration sources.
  MigrationSource source(
      webapps::ManifestId(GURL("https://migration.foo.example/")),
      MigrationBehavior::kSuggest);
  info->migration_sources = {source};

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  EXPECT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       ValidateShortcutsSanitizedOutsideScopeOnUpdate) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  webapps::AppId app_id = test::InstallWebApp(
      profile(), std::make_unique<WebAppInstallInfo>(info->Clone()),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_POLICY);

  WebAppShortcutsMenuItemInfo valid_shortcut;
  valid_shortcut.name = u"Valid";
  valid_shortcut.url = GURL("https://foo.example/shortcut");

  WebAppShortcutsMenuItemInfo invalid_shortcut;
  invalid_shortcut.name = u"Invalid";
  invalid_shortcut.url = GURL("https://bar.example/shortcut");

  info->shortcuts_menu_item_infos = {valid_shortcut, invalid_shortcut};

  // Provide dummy icon bitmaps for both shortcuts.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  IconBitmaps valid_bitmaps;
  valid_bitmaps.any[16] = bitmap;
  IconBitmaps invalid_bitmaps;
  invalid_bitmaps.any[16] = bitmap;
  info->shortcuts_menu_icon_bitmaps = {valid_bitmaps, invalid_bitmaps};

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  EXPECT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);

  const WebApp* updated_app = registrar().GetAppById(app_id);
  ASSERT_EQ(1u, updated_app->shortcuts_menu_item_infos().size());
  EXPECT_EQ(u"Valid", updated_app->shortcuts_menu_item_infos()[0].name);
}

TEST_F(FinalizeInstallOrUpdateJobTest,
       ValidateShortcutsKeptInExtendedScopeOnUpdate) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);

  webapps::AppId app_id = test::InstallWebApp(
      profile(), std::make_unique<WebAppInstallInfo>(info->Clone()),
      /*overwrite_existing_manifest_fields=*/true,
      webapps::WebappInstallSource::EXTERNAL_POLICY);

  WebAppShortcutsMenuItemInfo extended_scope_shortcut;
  extended_scope_shortcut.name = u"Extended Scope";
  extended_scope_shortcut.url = GURL("https://bar.example/shortcut");

  info->shortcuts_menu_item_infos = {extended_scope_shortcut};
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  IconBitmaps extended_bitmaps;
  extended_bitmaps.any[16] = bitmap;
  info->shortcuts_menu_icon_bitmaps = {extended_bitmaps};

  // Add bar.example as a validated scope extension.
  auto scope_extension =
      ScopeExtensionInfo::CreateForScope(GURL("https://bar.example/"),
                                         /*has_origin_wildcard=*/true);
  info->scope_extensions = {scope_extension};

  // Set data such that scope_extension will be returned in validated data.
  std::map<ScopeExtensionInfo, ScopeExtensionInfo> data = {
      {scope_extension, scope_extension}};
  static_cast<FakeWebAppOriginAssociationManager&>(
      provider().origin_association_manager())
      .SetData(data);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(
      *info, FinalizeJobOptions::ForSilentUpdate());

  EXPECT_EQ(webapps::InstallResultCode::kSuccessAlreadyInstalled, result.code);

  const WebApp* updated_app = registrar().GetAppById(app_id);
  ASSERT_EQ(1u, updated_app->shortcuts_menu_item_infos().size());
  EXPECT_EQ(u"Extended Scope",
            updated_app->shortcuts_menu_item_infos()[0].name);
}

class FinalizeInstallOrUpdateJobShortcutReasonTest
    : public base::test::WithFeatureOverride,
      public FinalizeInstallOrUpdateJobTest {
 public:
  FinalizeInstallOrUpdateJobShortcutReasonTest()
      : base::test::WithFeatureOverride(features::kWebAppInstallDialog) {}
};

TEST_P(FinalizeInstallOrUpdateJobShortcutReasonTest,
       UserInstallShortcutCreationReason) {
  auto info = CreateAppInfo(kDefaultAppUrl, kDefaultAppTitle);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON);

  FinalizeInstallResult result = AwaitFinalizeInstallOrUpdate(*info, options);

  EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, result.code);
  ASSERT_TRUE(os_integration_manager_->last_synchronize_options().has_value());
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(IsParamFeatureEnabled() ? SHORTCUT_CREATION_AUTOMATED
                                    : SHORTCUT_CREATION_BY_USER,
            os_integration_manager_->last_synchronize_options()->reason);
#else
  EXPECT_EQ(SHORTCUT_CREATION_BY_USER,
            os_integration_manager_->last_synchronize_options()->reason);
#endif
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    FinalizeInstallOrUpdateJobShortcutReasonTest);

#if BUILDFLAG(IS_LINUX)
class FinalizeInstallOrUpdateJobPortalPreflightTest
    : public base::test::WithFeatureOverride,
      public testing::Test {
 public:
  FinalizeInstallOrUpdateJobPortalPreflightTest()
      : base::test::WithFeatureOverride(kWebAppsUseDynamicLauncherPortal) {}

 private:
  base::nix::ScopedAppSandboxOverrideForTesting app_sandbox_override_{
      base::nix::AppSandbox::kFlatpak};
};

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest, UserInstall) {
  FinalizeJobOptions options(
      webapps::WebappInstallSource::MENU_CREATE_SHORTCUT);
  EXPECT_EQ(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(options),
            IsParamFeatureEnabled());
}

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest, HostInstallSkipped) {
  // Without an app sandbox, launchers are always written directly, regardless
  // of the feature state.
  base::nix::ScopedAppSandboxOverrideForTesting no_sandbox(
      base::nix::AppSandbox::kNone);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::MENU_CREATE_SHORTCUT);
  EXPECT_FALSE(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(options));
}

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest, SnapInstallSkipped) {
  // The DynamicLauncher portal doesn't support snaps, so snap installs keep
  // using the legacy path regardless of the feature state.
  base::nix::ScopedAppSandboxOverrideForTesting snap(
      base::nix::AppSandbox::kSnap);
  FinalizeJobOptions options(
      webapps::WebappInstallSource::MENU_CREATE_SHORTCUT);
  EXPECT_FALSE(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(options));
}

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest, SilentUpdateSkipped) {
  // Silent updates can't show the portal dialog. They must not run the
  // preflight, regardless of the feature state.
  EXPECT_FALSE(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(
      FinalizeJobOptions::ForSilentUpdate()));
}

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest, NonUserInstallSkipped) {
  EXPECT_FALSE(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(
      FinalizeJobOptions(webapps::WebappInstallSource::EXTERNAL_POLICY)));
}

TEST_P(FinalizeInstallOrUpdateJobPortalPreflightTest,
       InstallWithoutOsIntegrationSkipped) {
  FinalizeJobOptions options(
      webapps::WebappInstallSource::MENU_CREATE_SHORTCUT);
  options.install_state = proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION;
  EXPECT_FALSE(FinalizeInstallOrUpdateJob::ShouldRunPortalPreflight(options));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    FinalizeInstallOrUpdateJobPortalPreflightTest);
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace web_app
