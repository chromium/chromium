// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/to_value_list.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/json/values_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_delegate_factory.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/commands/isolated_web_app_apply_update_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/commands/isolated_web_app_prepare_and_store_update_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_trust_checker.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/iwa_command_scheduler.h"
#include "chrome/browser/web_applications/isolated_web_apps/policy/isolated_web_app_installer.h"
#include "chrome/browser/web_applications/isolated_web_apps/policy/isolated_web_app_policy_manager.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/integrity_block_data_matcher.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_test.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/iwa_test_server_configurator.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/policy_generator.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/policy_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_check_and_prepare_task.h"
#include "chrome/browser/web_applications/locks/all_apps_lock.h"
#include "chrome/browser/web_applications/model/isolation_data.h"
#include "chrome/browser/web_applications/test/fake_web_app_database_factory.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_app_ui_manager.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_contents/web_contents_manager.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "components/web_package/signed_web_bundles/ed25519_public_key.h"
#include "components/web_package/signed_web_bundles/signed_web_bundle_id.h"
#include "components/web_package/test_support/signed_web_bundles/ed25519_key_pair.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/uninstall_result_code.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/isolated_web_apps/key_distribution/iwa_key_distribution_info_provider.h"
#include "components/webapps/isolated_web_apps/key_distribution/iwa_runtime_data_provider.h"
#include "components/webapps/isolated_web_apps/test_support/fake_iwa_runtime_data_provider.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#include "components/webapps/isolated_web_apps/types/source.h"
#include "components/webapps/isolated_web_apps/types/storage_location.h"
#include "components/webapps/isolated_web_apps/types/update_channel.h"
#include "content/public/common/content_features.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace web_app {
namespace {

using base::ToVector;
using base::test::DictionaryHasValue;
using base::test::ErrorIs;
using base::test::ValueIs;
using ::testing::_;
using ::testing::AllOf;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::ExplainMatchResult;
using ::testing::Field;
using ::testing::Ge;
using ::testing::IsEmpty;
using ::testing::IsFalse;
using ::testing::IsTrue;
using ::testing::Le;
using ::testing::Ne;
using ::testing::NotNull;
using ::testing::Optional;
using ::testing::Property;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;
using ::testing::VariantWith;

constexpr char kInitialIwaVersion[] = "1.0.0";
constexpr char kUpdateIwaVersion[] = "2.0.0";

UpdateChannel GetBetaChannel() {
  return UpdateChannel::Create("beta").value();
}

using UpdateDiscoveryTaskFuture = base::test::TestFuture<
    IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus>;

class PendingUpdateObserver : public IsolatedWebAppUpdateManager::Observer {
 public:
  explicit PendingUpdateObserver(IsolatedWebAppUpdateManager& manager) {
    observation_.Observe(&manager);
  }

  void OnPendingUpdatePrepared(const webapps::AppId& app_id) override {
    prepared_apps_.push_back(app_id);
  }

  const std::vector<webapps::AppId>& prepared_apps() const {
    return prepared_apps_;
  }

 private:
  std::vector<webapps::AppId> prepared_apps_;
  base::ScopedObservation<IsolatedWebAppUpdateManager,
                          IsolatedWebAppUpdateManager::Observer>
      observation_{this};
};

class UpdateCheckTaskResultWaiter
    : public IsolatedWebAppUpdateManager::Observer {
 public:
  UpdateCheckTaskResultWaiter(WebAppProvider& provider,
                              const webapps::AppId expected_app_id,
                              base::OnceClosure on_done)
      : expected_app_id_(expected_app_id), on_done_(std::move(on_done)) {
    observation_.Observe(&IsolatedWebAppUpdateManager::From(provider));
  }

  void OnUpdateDiscoveryCompleted(
      const webapps::AppId& app_id,
      IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus status,
      std::optional<IwaVersion> discovered_version) override {
    if (app_id != expected_app_id_) {
      return;
    }
    status_ = status;
    discovered_version_ = discovered_version;
    observation_.Reset();
    std::move(on_done_).Run();
  }

  IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus status() const {
    return status_.value();
  }

  std::optional<IwaVersion> discovered_version() const {
    return discovered_version_;
  }

 private:
  const webapps::AppId expected_app_id_;
  base::OnceClosure on_done_;
  std::optional<IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus>
      status_;
  std::optional<IwaVersion> discovered_version_;
  base::ScopedObservation<IsolatedWebAppUpdateManager,
                          IsolatedWebAppUpdateManager::Observer>
      observation_{this};
};

class IsolatedWebAppUpdateManagerTest : public IsolatedWebAppTest {
 public:
  explicit IsolatedWebAppUpdateManagerTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : IsolatedWebAppTest(time_source) {}

 protected:
  IsolatedWebAppUpdateManager& update_manager() {
    return IsolatedWebAppUpdateManager::From(provider());
  }

  FakeWebAppUiManager& fake_ui_manager() {
    return static_cast<FakeWebAppUiManager&>(provider().ui_manager());
  }

  void SetUp() override {
    resetter_ = IwaRuntimeDataProvider::SetInstanceForTesting(&data_provider_);
    IsolatedWebAppTest::SetUp();
    data_provider_.Update([&](auto& update) {
      update.AddToManagedAllowlist(test::GetDefaultEcdsaP256WebBundleId())
          .AddToManagedAllowlist(test::GetDefaultEd25519WebBundleId());
    });
  }

  void InitialIwaBundleForceInstall(
      std::unique_ptr<ScopedBundledIsolatedWebApp> app) {
    auto bundle_id = app->web_bundle_id();
    auto version = app->version();

    test_update_server().AddBundle(std::move(app));

    WebAppTestInstallObserver install_observer(profile());
    install_observer.BeginListening({GetAppId(bundle_id)});

    base::test::TestFuture<web_package::SignedWebBundleId, IwaInstallerResult>
        future;
    IsolatedWebAppPolicyManager::SetOnInstallTaskCompletedCallbackForTesting(
        future.GetRepeatingCallback());

    test::AddForceInstalledIwaToPolicy(
        profile()->GetPrefs(),
        test_update_server().CreateForceInstallPolicyEntry(bundle_id));

    auto [web_bundle_id, result] = future.Take();
    ASSERT_EQ(web_bundle_id, bundle_id);
    ASSERT_EQ(result.type(), IwaInstallerResultType::kSuccess);

    ASSERT_EQ(install_observer.Wait(), GetAppId(bundle_id));

    AssertAppInstalledAtVersion(bundle_id, version);
  }

  std::unique_ptr<ScopedBundledIsolatedWebApp> CreateIwa1Bundle(
      std::string_view version,
      std::optional<std::string_view> update_manifest_url = std::nullopt) {
    auto manifest = ManifestBuilder().SetVersion(version);
    if (update_manifest_url) {
      manifest.SetUpdateManifestUrl(GURL(*update_manifest_url));
    }

    std::unique_ptr<ScopedBundledIsolatedWebApp> app =
        IsolatedWebAppBuilder(manifest).BuildBundle(
            GetIwa1WebBundleId(), {test::GetDefaultEd25519KeyPair()});
    app->FakeInstallPageState(profile());
    return app;
  }

  std::unique_ptr<ScopedBundledIsolatedWebApp> CreateIwa2Bundle(
      std::string_view version) {
    std::unique_ptr<ScopedBundledIsolatedWebApp> app =
        IsolatedWebAppBuilder(ManifestBuilder().SetVersion(version))
            .BuildBundle(GetIwa2WebBundleId(),
                         {test::GetDefaultEcdsaP256KeyPair()});
    app->FakeInstallPageState(profile());
    return app;
  }

  webapps::AppId GetAppId(web_package::SignedWebBundleId web_bundle_id) const {
    return IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(web_bundle_id)
        .app_id();
  }

  web_package::SignedWebBundleId GetIwa1WebBundleId() const {
    return test::GetDefaultEd25519WebBundleId();
  }

  web_package::SignedWebBundleId GetIwa2WebBundleId() const {
    return test::GetDefaultEcdsaP256WebBundleId();
  }

  void AssertAppDiscoveryTaskSuccessful(
      const web_package::SignedWebBundleId& web_bundle_id) {
    UpdateDiscoveryTaskFuture future;
    UpdateDiscoveryTaskResultWaiter waiter(provider(), GetAppId(web_bundle_id),
                                           future.GetCallback());
    EXPECT_THAT(future.Take(),
                ValueIs(IsolatedWebAppUpdateCheckAndPrepareTask::Success::
                            kUpdateFoundAndSavedInDatabase));
  }

  void AssertAppDiscoveryTaskFailedWith(
      const web_package::SignedWebBundleId& web_bundle_id,
      IsolatedWebAppUpdateCheckAndPrepareTask::Error error) {
    UpdateDiscoveryTaskFuture future;
    UpdateDiscoveryTaskResultWaiter waiter(provider(), GetAppId(web_bundle_id),
                                           future.GetCallback());
    EXPECT_THAT(future.Take(), ErrorIs(error));
  }

  void AssertInstallationFinish(
      const web_package::SignedWebBundleId& web_bundle_id) {
    WebAppTestManifestUpdatedObserver manifest_updated_observer(
        &provider().install_manager());
    manifest_updated_observer.BeginListeningAndWait({GetAppId(web_bundle_id)});
  }

  void AssertAppInstalledAtVersion(
      const web_package::SignedWebBundleId& web_bundle_id,
      IwaVersion version) {
    ASSERT_EQ(provider()
                  .registrar_unsafe()
                  .GetAppById(GetAppId(web_bundle_id))
                  ->isolation_data()
                  ->version(),
              version);
  }

  void AssertAppIsolationDataUpdateManifestUrlIs(
      const web_package::SignedWebBundleId& web_bundle_id,
      const GURL& expected_update_manifest_url) {
    ASSERT_EQ(provider()
                  .registrar_unsafe()
                  .GetAppById(GetAppId(web_bundle_id))
                  ->isolation_data()
                  ->update_manifest_url()
                  .value(),
              expected_update_manifest_url);
  }

  void AssertAppNotInstalled(
      const web_package::SignedWebBundleId& web_bundle_id) {
    ASSERT_FALSE(
        provider().registrar_unsafe().GetAppById(GetAppId(web_bundle_id)));
  }

  void PrepareAndStorePendingUpdate(const IsolatedWebAppUrlInfo& url_info,
                                    const ScopedBundledIsolatedWebApp& bundle) {
    base::test::TestFuture<IsolatedWebAppUpdatePrepareAndStoreCommandResult>
        future;
    IwaCommandScheduler::From(provider())
        .PrepareAndStoreIsolatedWebAppUpdate(
            IsolatedWebAppUpdatePrepareAndStoreCommand::UpdateInfo(
                IwaSourceProdModeWithFileOp(IwaSourceBundleProdModeWithFileOp(
                    bundle.path(), IwaSourceBundleProdFileOp::kCopy)),
                bundle.version()),
            url_info, /*optional_keep_alive=*/nullptr,
            /*optional_profile_keep_alive=*/nullptr, future.GetCallback());
    ASSERT_THAT(future.Take(), ValueIs(_));
  }

  FakeIwaRuntimeDataProvider data_provider_;
  std::optional<base::AutoReset<IwaRuntimeDataProvider*>> resetter_;
};

class IsolatedWebAppUpdateManagerDevModeUpdateTest : public IsolatedWebAppTest {
 public:
  IsolatedWebAppUpdateManagerDevModeUpdateTest()
      : IsolatedWebAppTest(WithDevMode()) {}

  void SetUp() override {
    IsolatedWebAppTest::SetUp();

    IsolatedWebAppUpdateManager::From(provider())
        .SetEnableAutomaticUpdatesForTesting(true);
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

 protected:
  base::ScopedTempDir temp_dir_;
};

TEST_F(IsolatedWebAppUpdateManagerDevModeUpdateTest,
       DiscoversLocalDevModeUpdate) {
  web_package::SignedWebBundleId bundle_id =
      test::GetDefaultEd25519WebBundleId();

  auto initial_bundle =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kInitialIwaVersion)
                                .SetName("initial iwa"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  auto update_bundle =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kUpdateIwaVersion)
                                .SetName("updated iwa"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                       initial_bundle->InstallWithSource(
                           profile(), &IsolatedWebAppInstallSource::FromDevUi,
                           web_app::IwaSourceBundleDevFileOp::kCopy));

  update_bundle->FakeInstallPageState(profile());

  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future;
  IsolatedWebAppUpdateManager::From(provider())
      .DiscoverApplyAndPrioritizeLocalDevModeUpdate(
          IwaSourceBundleDevModeWithFileOp(update_bundle->path(),
                                           IwaSourceBundleDevFileOp::kCopy),
          url_info, future.GetCallback());

  EXPECT_THAT(future.Get(),
              ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
                  .version = *IwaVersion::Create(kUpdateIwaVersion),
                  .status = IsolatedWebAppUpdateManager::
                      LocalDevModeUpdateSuccess::Status::kApplied})));
  EXPECT_THAT(provider().registrar_unsafe().GetAppById(url_info.app_id()),
              test::IwaIs(Eq("updated iwa"),
                          test::IsolationDataIs(
                              Property("variant",
                                       &IsolatedWebAppStorageLocation::variant,
                                       VariantWith<IwaStorageOwnedBundle>(_)),
                              Eq(*IwaVersion::Create(kUpdateIwaVersion)),
                              /*controlled_frame_partitions=*/_,
                              /*pending_update_info=*/Eq(std::nullopt),
                              /*integrity_block_data=*/_)));
}

TEST_F(IsolatedWebAppUpdateManagerDevModeUpdateTest,
       LocalDevModeUpdatePendingWhenOnlySubAppWindowOpen) {
  web_package::SignedWebBundleId bundle_id =
      test::GetDefaultEd25519WebBundleId();
  auto initial_bundle =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion(kInitialIwaVersion))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});
  auto update_bundle =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion(kUpdateIwaVersion))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});
  auto update_bundle_v3 =
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion("3.0.0"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});
  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                       initial_bundle->InstallWithSource(
                           profile(), &IsolatedWebAppInstallSource::FromDevUi,
                           web_app::IwaSourceBundleDevFileOp::kCopy));
  update_bundle->FakeInstallPageState(profile());
  auto sub_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(
      url_info.origin().GetURL().Resolve("/sub-app"));
  sub_app_info->parent_app_id = url_info.app_id();
  webapps::AppId sub_app_id =
      test::InstallWebApp(profile(), std::move(sub_app_info));
  auto& ui_manager = *provider().ui_manager().AsFakeWebAppUiManagerForTesting();
  ui_manager.SetNumWindowsForApp(sub_app_id, 1);

  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future;
  IsolatedWebAppUpdateManager::From(provider())
      .DiscoverApplyAndPrioritizeLocalDevModeUpdate(
          IwaSourceBundleDevModeWithFileOp(update_bundle->path(),
                                           IwaSourceBundleDevFileOp::kCopy),
          url_info, future.GetCallback());

  EXPECT_THAT(
      future.Get(),
      ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
          .version = *IwaVersion::Create(kUpdateIwaVersion),
          .status = IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess::
              Status::kPendingWindowClose})));

  // A second update while the apply waiter still waits is also pending.
  update_bundle_v3->FakeInstallPageState(profile());
  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future_v3;
  IsolatedWebAppUpdateManager::From(provider())
      .DiscoverApplyAndPrioritizeLocalDevModeUpdate(
          IwaSourceBundleDevModeWithFileOp(update_bundle_v3->path(),
                                           IwaSourceBundleDevFileOp::kCopy),
          url_info, future_v3.GetCallback());
  EXPECT_THAT(
      future_v3.Get(),
      ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
          .version = *IwaVersion::Create("3.0.0"),
          .status = IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess::
              Status::kPendingWindowClose})));

  WebAppTestManifestUpdatedObserver manifest_updated_observer(
      &provider().install_manager());
  manifest_updated_observer.BeginListening({url_info.app_id()});
  ui_manager.SetNumWindowsForApp(sub_app_id, 0);
  manifest_updated_observer.Wait();
  EXPECT_EQ(provider()
                .registrar_unsafe()
                .GetAppById(url_info.app_id())
                ->isolation_data()
                ->version(),
            *IwaVersion::Create("3.0.0"));
}

TEST_F(IsolatedWebAppUpdateManagerDevModeUpdateTest,
       LocalDevModeUpdatePendingWhenWindowOpenAndAppliesAfterClose) {
  web_package::SignedWebBundleId bundle_id =
      test::GetDefaultEd25519WebBundleId();

  auto initial_bundle =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kInitialIwaVersion)
                                .SetName("initial iwa"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  auto update_bundle_v2 =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kUpdateIwaVersion)
                                .SetName("updated iwa v2"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  auto update_bundle_v3 =
      IsolatedWebAppBuilder(
          ManifestBuilder().SetVersion("3.0.0").SetName("updated iwa v3"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                       initial_bundle->InstallWithSource(
                           profile(), &IsolatedWebAppInstallSource::FromDevUi,
                           web_app::IwaSourceBundleDevFileOp::kCopy));

  update_bundle_v2->FakeInstallPageState(profile());

  auto& ui_manager = *provider().ui_manager().AsFakeWebAppUiManagerForTesting();
  ui_manager.SetNumWindowsForApp(url_info.app_id(), 1);

  PendingUpdateObserver observer(IsolatedWebAppUpdateManager::From(provider()));

  // First local update while window is open resolves with
  // `kPendingWindowClose`.
  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future_v2;
  IsolatedWebAppUpdateManager::From(provider())
      .DiscoverApplyAndPrioritizeLocalDevModeUpdate(
          IwaSourceBundleDevModeWithFileOp(update_bundle_v2->path(),
                                           IwaSourceBundleDevFileOp::kCopy),
          url_info, future_v2.GetCallback());

  EXPECT_THAT(
      future_v2.Get(),
      ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
          .version = *IwaVersion::Create(kUpdateIwaVersion),
          .status = IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess::
              Status::kPendingWindowClose})));
  EXPECT_THAT(observer.prepared_apps(), ElementsAre(url_info.app_id()));

  // Installed version is still 1.0.0 with pending update 2.0.0.
  const WebApp* app =
      provider().registrar_unsafe().GetAppById(url_info.app_id());
  ASSERT_TRUE(app);
  EXPECT_EQ(app->isolation_data()->version(),
            *IwaVersion::Create(kInitialIwaVersion));
  ASSERT_TRUE(app->isolation_data()->pending_update_info().has_value());
  EXPECT_EQ(app->isolation_data()->pending_update_info()->version,
            *IwaVersion::Create(kUpdateIwaVersion));

  // Second local update while window is STILL open must NOT drop the callback
  // even though an apply waiter already exists.
  update_bundle_v3->FakeInstallPageState(profile());
  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future_v3;
  IsolatedWebAppUpdateManager::From(provider())
      .DiscoverApplyAndPrioritizeLocalDevModeUpdate(
          IwaSourceBundleDevModeWithFileOp(update_bundle_v3->path(),
                                           IwaSourceBundleDevFileOp::kCopy),
          url_info, future_v3.GetCallback());

  EXPECT_THAT(
      future_v3.Get(),
      ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
          .version = *IwaVersion::Create("3.0.0"),
          .status = IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess::
              Status::kPendingWindowClose})));
  EXPECT_THAT(observer.prepared_apps(),
              ElementsAre(url_info.app_id(), url_info.app_id()));

  // Closing the window triggers applying the latest pending update (3.0.0).
  WebAppTestManifestUpdatedObserver manifest_updated_observer(
      &provider().install_manager());
  manifest_updated_observer.BeginListening({url_info.app_id()});
  ui_manager.SetNumWindowsForApp(url_info.app_id(), 0);
  manifest_updated_observer.Wait();

  EXPECT_THAT(provider().registrar_unsafe().GetAppById(url_info.app_id()),
              test::IwaIs(Eq("updated iwa v3"),
                          test::IsolationDataIs(
                              Property("variant",
                                       &IsolatedWebAppStorageLocation::variant,
                                       VariantWith<IwaStorageOwnedBundle>(_)),
                              Eq(*IwaVersion::Create("3.0.0")),
                              /*controlled_frame_partitions*/ _,
                              /*pending_update_info*/ Eq(std::nullopt),
                              /*integrity_block_data*/ _)));
}

TEST_F(IsolatedWebAppUpdateManagerDevModeUpdateTest,
       LocalDevModeUpdatePrioritizesAlreadyQueuedApplyTask) {
  web_package::SignedWebBundleId bundle_id =
      test::GetDefaultEd25519WebBundleId();

  auto initial_bundle =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kInitialIwaVersion)
                                .SetName("initial iwa"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});
  auto update_bundle_v2 =
      IsolatedWebAppBuilder(ManifestBuilder()
                                .SetVersion(kUpdateIwaVersion)
                                .SetName("updated iwa v2"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});
  auto update_bundle_v3 =
      IsolatedWebAppBuilder(
          ManifestBuilder().SetVersion("3.0.0").SetName("updated iwa v3"))
          .BuildBundle(bundle_id, {test::GetDefaultEd25519KeyPair()});

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo url_info,
                       initial_bundle->InstallWithSource(
                           profile(), &IsolatedWebAppInstallSource::FromDevUi,
                           web_app::IwaSourceBundleDevFileOp::kCopy));

  auto other_bundle =
      IsolatedWebAppBuilder(
          ManifestBuilder().SetVersion(kInitialIwaVersion).SetName("other iwa"))
          .BuildBundle();
  ASSERT_OK_AND_ASSIGN(IsolatedWebAppUrlInfo other_url_info,
                       other_bundle->InstallWithSource(
                           profile(), &IsolatedWebAppInstallSource::FromDevUi,
                           web_app::IwaSourceBundleDevFileOp::kCopy));

  auto& update_manager = IsolatedWebAppUpdateManager::From(provider());
  auto& ui_manager = *provider().ui_manager().AsFakeWebAppUiManagerForTesting();
  ui_manager.SetNumWindowsForApp(url_info.app_id(), 1);

  // Stage v2 while a window is open so an apply waiter is created.
  update_bundle_v2->FakeInstallPageState(profile());
  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future_v2;
  update_manager.DiscoverApplyAndPrioritizeLocalDevModeUpdate(
      IwaSourceBundleDevModeWithFileOp(update_bundle_v2->path(),
                                       IwaSourceBundleDevFileOp::kCopy),
      url_info, future_v2.GetCallback());
  ASSERT_THAT(
      future_v2.Get(),
      ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
          .version = *IwaVersion::Create(kUpdateIwaVersion),
          .status = IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess::
              Status::kPendingWindowClose})));

  // Hold a discovery task for another app on a pending manifest request so the
  // update manager's task queue stays busy and does not auto-start subsequent
  // apply tasks.
  const GURL held_manifest_url("https://example.com/held_manifest.json");
  base::test::TestFuture<void> held_request_started;
  url_loader_factory().SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (!held_request_started.IsReady() &&
            request.url == held_manifest_url) {
          held_request_started.SetValue();
        }
      }));
  update_manager.DiscoverAndPrepareUpdate(
      other_url_info, held_manifest_url, UpdateChannel::default_channel(),
      /*allow_downgrades=*/false, /*pinned_version=*/std::nullopt,
      /*dev_mode=*/true);
  ASSERT_TRUE(held_request_started.Wait());
  url_loader_factory().SetInterceptor(base::NullCallback());

  // Closing the window moves the pending update from a waiter into a queued
  // (not yet started) apply task.
  ui_manager.SetNumWindowsForApp(url_info.app_id(), 0);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return update_manager.IsUpdateBeingApplied(url_info.app_id()); }));

  // Triggering another local dev-mode update while an apply task is already
  // queued takes the `IsUpdateBeingApplied()` path, prioritizes the queued
  // apply task, applies v3, and resolves with `kApplied`.
  update_bundle_v3->FakeInstallPageState(profile());
  base::test::TestFuture<base::expected<
      IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess, std::string>>
      future_v3;
  update_manager.DiscoverApplyAndPrioritizeLocalDevModeUpdate(
      IwaSourceBundleDevModeWithFileOp(update_bundle_v3->path(),
                                       IwaSourceBundleDevFileOp::kCopy),
      url_info, future_v3.GetCallback());

  EXPECT_THAT(future_v3.Get(),
              ValueIs(Eq(IsolatedWebAppUpdateManager::LocalDevModeUpdateSuccess{
                  .version = *IwaVersion::Create("3.0.0"),
                  .status = IsolatedWebAppUpdateManager::
                      LocalDevModeUpdateSuccess::Status::kApplied})));
  EXPECT_THAT(provider().registrar_unsafe().GetAppById(url_info.app_id()),
              test::IwaIs(Eq("updated iwa v3"),
                          test::IsolationDataIs(
                              Property("variant",
                                       &IsolatedWebAppStorageLocation::variant,
                                       VariantWith<IwaStorageOwnedBundle>(_)),
                              Eq(*IwaVersion::Create("3.0.0")),
                              /*controlled_frame_partitions*/ _,
                              /*pending_update_info*/ Eq(std::nullopt),
                              /*integrity_block_data*/ _)));

  // Unblock the held manifest request so teardown finishes cleanly.
  url_loader_factory().AddResponse(held_manifest_url.spec(), "",
                                   net::HTTP_NOT_FOUND);
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
}

class IsolatedWebAppUpdateManagerUpdateTest
    : public IsolatedWebAppUpdateManagerTest {
 public:
  explicit IsolatedWebAppUpdateManagerUpdateTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : IsolatedWebAppUpdateManagerTest(time_source) {}

 protected:
  void SetUp() override {
    IsolatedWebAppUpdateManagerTest::SetUp();
    update_manager().SetEnableAutomaticUpdatesForTesting(true);

    SeedWebAppDatabase();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

  virtual void SeedWebAppDatabase() {}

  base::Value debug_log() { return update_manager().AsDebugValue(); }

  base::ListValue UpdateDiscoveryLog() {
    return debug_log()
        .GetDict()
        .FindDict("task_queue")
        ->FindList("update_discovery_log")
        ->Clone();
  }

  base::ListValue UpdateDiscoveryTasks() {
    return debug_log()
        .GetDict()
        .FindDict("task_queue")
        ->FindList("update_discovery_tasks")
        ->Clone();
  }

  base::ListValue UpdateApplyLog() {
    return debug_log()
        .GetDict()
        .FindDict("task_queue")
        ->FindList("update_apply_log")
        ->Clone();
  }

  base::ListValue UpdateApplyTasks() {
    return debug_log()
        .GetDict()
        .FindDict("task_queue")
        ->FindList("update_apply_tasks")
        ->Clone();
  }

  base::ListValue UpdateApplyWaiters() {
    return debug_log().GetDict().FindList("update_apply_waiters")->Clone();
  }
};

class IsolatedWebAppUpdateManagerUpdateMockTimeTest
    : public IsolatedWebAppUpdateManagerUpdateTest {
 public:
  IsolatedWebAppUpdateManagerUpdateMockTimeTest()
      : IsolatedWebAppUpdateManagerUpdateTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DiscoversAndPreparesUpdateOfPolicyInstalledAppsOnBetaChannel) {
  // Initial Beta channel bundle installation.
  {
    test_update_server().AddBundle(
        CreateIwa1Bundle(kInitialIwaVersion),
        std::vector<UpdateChannel>{GetBetaChannel()});

    test::AddForceInstalledIwaToPolicy(
        profile()->GetPrefs(),
        test_update_server().CreateForceInstallPolicyEntry(
            GetIwa1WebBundleId(), /*update_channel=*/GetBetaChannel()));

    web_app::WebAppTestInstallObserver(profile()).BeginListeningAndWait(
        {GetAppId(GetIwa1WebBundleId())});

    AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                                *IwaVersion::Create(kInitialIwaVersion));
  }

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion),
                                 std::vector<UpdateChannel>{GetBetaChannel()});

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result", base::Value("Success::kUpdateFoundAndDryRunSuccessful"))));
  EXPECT_THAT(UpdateApplyLog(), UnorderedElementsAre(DictionaryHasValue(
                                    "result", base::Value("Success"))));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DoesNotDiscoverUpdateOfPolicyInstalledAppsOnDefaultChannel) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  test_update_server().AddBundle(CreateIwa1Bundle("4.0.0"),
                                 std::vector<UpdateChannel>{GetBetaChannel()});

  UpdateDiscoveryTaskFuture update_future;
  UpdateDiscoveryTaskResultWaiter update_waiter(
      provider(), GetAppId(GetIwa1WebBundleId()), update_future.GetCallback());

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  EXPECT_THAT(
      update_future.Take(),
      ValueIs(
          IsolatedWebAppUpdateCheckAndPrepareTask::Success::kNoUpdateFound));

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  EXPECT_THAT(UpdateDiscoveryLog(),
              UnorderedElementsAre(DictionaryHasValue(
                  "result", base::Value("Success::kNoUpdateFound"))));
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DiscoversAndPreparesUpdateOfPolicyInstalledAppsToPinnedVersion) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  // Pins the IWA to v2.0.0.
  test::EditForceInstalledIwaPolicy(
      profile()->GetPrefs(), GetIwa1WebBundleId(),
      test_update_server().CreateForceInstallPolicyEntry(
          GetIwa1WebBundleId(),
          /*update_channel=*/std::nullopt,
          /*pinned_version=*/*IwaVersion::Create(kUpdateIwaVersion)));

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result",
          base::Value(
              "Success::kPinnedVersionUpdateFoundAndSavedInDatabase"))));
  EXPECT_THAT(UpdateApplyLog(), UnorderedElementsAre(DictionaryHasValue(
                                    "result", base::Value("Success"))));

  test_update_server().AddBundle(CreateIwa1Bundle("3.0.0"));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));

  EXPECT_THAT(UpdateDiscoveryLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DoesNotDiscoverUpdateOfPolicyInstalledAppsWithPinnedCurrentVersion) {
  // Initial pinned IWA force installation.
  {
    test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));

    test::AddForceInstalledIwaToPolicy(
        profile()->GetPrefs(),
        test_update_server().CreateForceInstallPolicyEntry(
            GetIwa1WebBundleId(),
            /*update_channel=*/std::nullopt,
            /*pinned_version=*/*IwaVersion::Create(kUpdateIwaVersion)));

    web_app::WebAppTestInstallObserver(profile()).BeginListeningAndWait(
        {GetAppId(GetIwa1WebBundleId())});

    AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                                *IwaVersion::Create(kUpdateIwaVersion));
  }
  test_update_server().AddBundle(CreateIwa1Bundle("3.0.0"));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  // As log as the IWA is pinned to v2.0.0 no updates should be discovered.
  EXPECT_THAT(UpdateDiscoveryLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DoesNotDiscoverUpdateOfPolicyInstalledAppsWhenPinnedToIncorrectVersion) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  // Pin IWA to a version that is higher than the latest version.
  test::EditForceInstalledIwaPolicy(
      profile()->GetPrefs(), GetIwa1WebBundleId(),
      test_update_server().CreateForceInstallPolicyEntry(
          GetIwa1WebBundleId(),
          /*update_channel=*/std::nullopt,
          /*pinned_version=*/*IwaVersion::Create("5.0.0")));

  // New version appears, it is still lower than the `pinned_version`.
  test_update_server().AddBundle(CreateIwa1Bundle("3.0.0"));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  // Pin IWA to lower version than the current one (downgrading by setting
  // `pinned_version` without setting `allow_downgrades` to true is impossible.
  test::AddForceInstalledIwaToPolicy(
      profile()->GetPrefs(),
      test_update_server().CreateForceInstallPolicyEntry(
          GetIwa1WebBundleId(),
          /*update_channel=*/std::nullopt,
          /*pinned_version=*/*IwaVersion::Create("0.5.0")));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result",
          base::Value("Pinned version not found in update manifest."))));
  EXPECT_THAT(UpdateDiscoveryLog(), SizeIs(1));
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DiscoverDowngradeOfPolicyInstalledApps) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle("5.0.0"));

  // Pin IWA to a lower version than the current one.
  test::EditForceInstalledIwaPolicy(
      profile()->GetPrefs(), GetIwa1WebBundleId(),
      test_update_server().CreateForceInstallPolicyEntry(
          GetIwa1WebBundleId(),
          /*update_channel=*/std::nullopt,
          /*pinned_version=*/*IwaVersion::Create(kInitialIwaVersion),
          /*allow_downgrades=*/true));

  test_update_server().AddBundle(CreateIwa1Bundle(kInitialIwaVersion));

  task_environment().FastForwardBy(
      *update_manager().GetNextUpdateDiscoveryTimeForTesting() -
      base::TimeTicks::Now());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result",
          base::Value("Success::kDowngradeVersionFoundAndSavedInDatabase"))));
  EXPECT_THAT(UpdateDiscoveryLog(), SizeIs(1));
  EXPECT_THAT(UpdateApplyLog(), SizeIs(1));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       MaybeDiscoverAndPrepareUpdate) {
  // Trigger updates for an app that is not installed. This should fail.
  EXPECT_THAT(update_manager().MaybeDiscoverAndPrepareUpdate(
                  GetAppId(GetIwa1WebBundleId())),
              IsFalse());

  // Trigger updates for an app that is not an IWA. This should fail.
  webapps::AppId non_iwa_app_id = test::InstallDummyWebApp(
      profile(), "non-iwa", GURL("https://example.com"));
  EXPECT_THAT(update_manager().MaybeDiscoverAndPrepareUpdate(non_iwa_app_id),
              IsFalse());

  auto url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa1WebBundleId());
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);

  test::RemoveForceInstalledIwaFromPolicy(profile()->GetPrefs(),
                                          GetIwa1WebBundleId());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  // Trigger updates for an app that is not installed via policy. This should
  // fail.
  EXPECT_THAT(update_manager().MaybeDiscoverAndPrepareUpdate(
                  GetAppId(GetIwa1WebBundleId())),
              IsFalse());

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));

  test::AddForceInstalledIwaToPolicy(
      profile()->GetPrefs(),
      test_update_server().CreateForceInstallPolicyEntry(GetIwa1WebBundleId()));

  EXPECT_THAT(update_manager().MaybeDiscoverAndPrepareUpdate(
                  GetAppId(GetIwa1WebBundleId())),
              IsTrue());

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 0);

  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
}
TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest, DiscoverUpdate) {
  // Trigger updates for an app that is not installed. This should fail.
  EXPECT_THAT(update_manager().DiscoverUpdate(GetAppId(GetIwa1WebBundleId())),
              IsFalse());

  // Trigger updates for an app that is not an IWA. This should fail.
  webapps::AppId non_iwa_app_id = test::InstallDummyWebApp(
      profile(), "non-iwa", GURL("https://example.com"));
  EXPECT_THAT(update_manager().DiscoverUpdate(non_iwa_app_id), IsFalse());

  auto url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa1WebBundleId());
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);

  test::RemoveForceInstalledIwaFromPolicy(profile()->GetPrefs(),
                                          GetIwa1WebBundleId());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  // Trigger updates for an app that is not installed via policy. This should
  // fail.
  EXPECT_THAT(update_manager().DiscoverUpdate(GetAppId(GetIwa1WebBundleId())),
              IsFalse());

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));

  test::AddForceInstalledIwaToPolicy(
      profile()->GetPrefs(),
      test_update_server().CreateForceInstallPolicyEntry(GetIwa1WebBundleId()));

  base::RunLoop run_loop;
  UpdateCheckTaskResultWaiter waiter(provider(), GetAppId(GetIwa1WebBundleId()),
                                     run_loop.QuitClosure());

  EXPECT_THAT(update_manager().DiscoverUpdate(GetAppId(GetIwa1WebBundleId())),
              IsTrue());

  run_loop.Run();

  EXPECT_THAT(
      waiter.status(),
      ValueIs(IsolatedWebAppUpdateCheckAndPrepareTask::Success::kUpdateFound));
  EXPECT_TRUE(waiter.discovered_version().has_value());
  EXPECT_EQ(waiter.discovered_version().value(),
            *IwaVersion::Create(kUpdateIwaVersion));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       DiscoverAndPrepareUpdatesNow) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);
  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));

  // After one hour, the update should not yet have run, but still be scheduled
  // (i.e. containing a value in the `std::optional`).
  task_environment().FastForwardBy(base::Hours(1));

  auto old_update_discovery_time =
      update_manager().GetNextUpdateDiscoveryTimeForTesting();
  EXPECT_THAT(old_update_discovery_time.has_value(), IsTrue());

  EXPECT_THAT(update_manager().DiscoverAndPrepareUpdatesNow(), Eq(1ul));
  EXPECT_THAT(update_manager().GetNextUpdateDiscoveryTimeForTesting(),
              AllOf(Ne(old_update_discovery_time), Ge(base::TimeTicks::Now())));

  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());

  EXPECT_THAT(UpdateApplyLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest, KeyRotationUpdateRetry) {
  // Install bundle with ed25519 id.
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  auto capture_discovery_task_result = [&](base::FunctionRef<void()> trigger) {
    UpdateDiscoveryTaskFuture future;
    UpdateDiscoveryTaskResultWaiter waiter(
        provider(), GetAppId(GetIwa1WebBundleId()), future.GetCallback());
    trigger();
    return future.Take();
  };

  ASSERT_THAT(capture_discovery_task_result([&] {
                // Rotate the signing key from ed25519 to ecdsaP256. This will
                // trigger an unsuccessful update.
                data_provider_.Update([&](auto& update) {
                  update.AddToKeyRotations(
                      GetIwa1WebBundleId(),
                      test::GetDefaultEcdsaP256KeyPair().public_key.bytes());
                });
              }),
              ErrorIs(_));

  ASSERT_THAT(capture_discovery_task_result([&] {
                // Fast forward by a minute -- this will trigger the first
                // exponential update attempt.
                task_environment().FastForwardBy(base::Minutes(1));
              }),
              ErrorIs(_));

  ASSERT_THAT(capture_discovery_task_result([&] {
                // Fast forward by two minutes -- this will trigger the second
                // exponential update attempt.
                task_environment().FastForwardBy(base::Minutes(2));
              }),
              ErrorIs(_));

  // Now substitute the bundle served by the manifest.
  test_update_server().AddBundle(
      IsolatedWebAppBuilder(ManifestBuilder().SetVersion(kInitialIwaVersion))
          .BuildBundle(GetIwa1WebBundleId(),
                       {test::GetDefaultEcdsaP256KeyPair()}));

  ASSERT_THAT(capture_discovery_task_result([&] {
                // Fast forward by another four minutes -- this will trigger the
                // third & successful exponential update attempt.
                task_environment().FastForwardBy(base::Minutes(4));
              }),
              ValueIs(_));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest, SubsequentKeyRotations) {
  // Install bundle with ed25519 id.
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  auto web_bundle_id = GetIwa1WebBundleId();
  auto app_id = GetAppId(web_bundle_id);

  for (uint32_t comp_v = 1; comp_v <= 10; comp_v++) {
    auto key_pair = web_package::test::Ed25519KeyPair::CreateRandom();
    test_update_server().AddBundle(
        IsolatedWebAppBuilder(ManifestBuilder().SetVersion(kInitialIwaVersion))
            .BuildBundle(web_bundle_id, {key_pair}));

    ASSERT_THAT(
        provider().registrar_unsafe().GetAppById(app_id),
        test::IwaIs(_, test::IsolationDataIs(
                           _, _, _, _, /*integrity_block_data=*/
                           testing::Not(test::IntegrityBlockDataPublicKeysAre(
                               key_pair.public_key)))));

    WebAppTestManifestUpdatedObserver manifest_updated_observer(
        &provider().install_manager());
    manifest_updated_observer.BeginListening({app_id});

    data_provider_.Update([&](auto& update) {
      update.AddToKeyRotations(web_bundle_id, key_pair.public_key.bytes());
    });

    manifest_updated_observer.Wait();

    ASSERT_THAT(provider().registrar_unsafe().GetAppById(app_id),
                test::IwaIs(_, test::IsolationDataIs(
                                   _, _, _, _, /*integrity_block_data=*/
                                   test::IntegrityBlockDataPublicKeysAre(
                                       key_pair.public_key))));
  }
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       AppliesUpdatesAfterWindowIsClosed) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));
  update_manager().DiscoverAndPrepareUpdatesNow();

  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());

  // Due to not closed IWA window, update is not applied yet.
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result", base::Value("Success::kUpdateFoundAndDryRunSuccessful"))));
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 0);

  AssertInstallationFinish(GetIwa1WebBundleId());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));
}

TEST_F(
    IsolatedWebAppUpdateManagerUpdateTest,
    EnsurePendingUpdateApplyScheduledCreatesWaiterAndAppliesAfterWindowClose) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  auto url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa1WebBundleId());
  fake_ui_manager().SetNumWindowsForApp(url_info.app_id(), 1);

  auto update_bundle = CreateIwa1Bundle(kUpdateIwaVersion);
  PrepareAndStorePendingUpdate(url_info, *update_bundle);

  ASSERT_THAT(UpdateApplyWaiters(), IsEmpty());
  ASSERT_THAT(UpdateApplyTasks(), IsEmpty());

  // Scheduling creates an apply waiter and stays idempotent on repeat calls.
  update_manager().EnsurePendingUpdateApplyScheduled(url_info);
  update_manager().EnsurePendingUpdateApplyScheduled(url_info);

  EXPECT_THAT(UpdateApplyWaiters(),
              ElementsAre(DictionaryHasValue("app_id",
                                             base::Value(url_info.app_id()))));
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(url_info.app_id(), 0);
  AssertInstallationFinish(GetIwa1WebBundleId());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       EnsurePendingUpdateApplyScheduledPrioritizesQueuedApplyTask) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  InitialIwaBundleForceInstall(CreateIwa2Bundle(kUpdateIwaVersion));

  auto iwa2_url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa2WebBundleId());
  fake_ui_manager().SetNumWindowsForApp(iwa2_url_info.app_id(), 1);

  test_update_server().AddBundle(CreateIwa2Bundle("2.2.0"));
  ASSERT_TRUE(
      update_manager().MaybeDiscoverAndPrepareUpdate(iwa2_url_info.app_id()));
  AssertAppDiscoveryTaskSuccessful(GetIwa2WebBundleId());

  // Hold IWA 1's update bundle download so its discovery task stays running and
  // blocks subsequent apply tasks from starting automatically.
  test_update_server().AddBundle(CreateIwa1Bundle("1.1.0"));
  const GURL iwa1_update_url = test_update_server().GetBundleUrlForIwa(
      GetIwa1WebBundleId(), *IwaVersion::Create("1.1.0"));
  url_loader_factory().EraseResponse(iwa1_update_url);
  base::test::TestFuture<void> started_bundle_request_future;
  url_loader_factory().SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (!started_bundle_request_future.IsReady() &&
            request.url == iwa1_update_url) {
          started_bundle_request_future.SetValue();
        }
      }));

  ASSERT_TRUE(update_manager().MaybeDiscoverAndPrepareUpdate(
      GetAppId(GetIwa1WebBundleId())));
  ASSERT_TRUE(started_bundle_request_future.Wait());
  url_loader_factory().SetInterceptor(base::NullCallback());

  // Closing IWA 2's window queues its apply task without starting it because
  // IWA 1's discovery task is still running.
  fake_ui_manager().SetNumWindowsForApp(iwa2_url_info.app_id(), 0);
  ASSERT_TRUE(
      base::test::RunUntil([&] { return UpdateApplyWaiters().empty(); }));
  ASSERT_THAT(UpdateApplyTasks(),
              ElementsAre(DictionaryHasValue(
                  "app_id", base::Value(iwa2_url_info.app_id()))));
  ASSERT_FALSE(UpdateApplyTasks()[0].GetDict().contains("start_time"));
  ASSERT_THAT(UpdateApplyLog(), IsEmpty());

  // Prioritizing starts the queued apply task immediately without creating a
  // duplicate waiter, and a repeat call while already running is a no-op.
  update_manager().EnsurePendingUpdateApplyScheduled(iwa2_url_info);
  update_manager().EnsurePendingUpdateApplyScheduled(iwa2_url_info);

  EXPECT_THAT(UpdateApplyWaiters(), IsEmpty());
  AssertInstallationFinish(GetIwa2WebBundleId());
  AssertAppInstalledAtVersion(GetIwa2WebBundleId(),
                              *IwaVersion::Create("2.2.0"));
  EXPECT_THAT(
      UpdateApplyLog(),
      ElementsAre(AllOf(
          DictionaryHasValue("app_id", base::Value(iwa2_url_info.app_id())),
          DictionaryHasValue("result", base::Value("Success")))));

  // Unblock IWA 1's held bundle download so teardown finishes cleanly.
  test_update_server().AddBundle(CreateIwa1Bundle("1.1.0"));
  AssertInstallationFinish(GetIwa1WebBundleId());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create("1.1.0"));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       NotifiesObserversWhenManifestUpdatePrepared) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  const webapps::AppId app_id = GetAppId(GetIwa1WebBundleId());
  fake_ui_manager().SetNumWindowsForApp(app_id, 1);

  PendingUpdateObserver observer(update_manager());

  {
    UpdateDiscoveryTaskFuture future;
    UpdateDiscoveryTaskResultWaiter waiter(provider(), app_id,
                                           future.GetCallback());
    EXPECT_EQ(update_manager().DiscoverAndPrepareUpdatesNow(), 1ul);
    EXPECT_THAT(
        future.Take(),
        ValueIs(
            IsolatedWebAppUpdateCheckAndPrepareTask::Success::kNoUpdateFound));
  }
  EXPECT_THAT(observer.prepared_apps(), IsEmpty());

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));
  EXPECT_EQ(update_manager().DiscoverAndPrepareUpdatesNow(), 1ul);
  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
  EXPECT_THAT(observer.prepared_apps(), ElementsAre(app_id));

  test_update_server().AddBundle(CreateIwa1Bundle("3.0.0"));
  EXPECT_TRUE(update_manager().MaybeDiscoverAndPrepareUpdate(app_id));
  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
  EXPECT_THAT(observer.prepared_apps(), ElementsAre(app_id, app_id));

  fake_ui_manager().SetNumWindowsForApp(app_id, 0);
  AssertInstallationFinish(GetIwa1WebBundleId());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create("3.0.0"));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       MaybeDiscoverAndPrepareUpdateSchedulesApplyWhenUpdateAlreadyPending) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  auto url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa1WebBundleId());
  fake_ui_manager().SetNumWindowsForApp(url_info.app_id(), 1);

  auto update_bundle = CreateIwa1Bundle(kUpdateIwaVersion);
  PrepareAndStorePendingUpdate(url_info, *update_bundle);
  test_update_server().AddBundle(std::move(update_bundle));

  ASSERT_THAT(UpdateApplyWaiters(), IsEmpty());
  ASSERT_THAT(UpdateApplyTasks(), IsEmpty());

  PendingUpdateObserver observer(update_manager());
  UpdateDiscoveryTaskFuture future;
  UpdateDiscoveryTaskResultWaiter waiter(provider(), url_info.app_id(),
                                         future.GetCallback());

  ASSERT_TRUE(
      update_manager().MaybeDiscoverAndPrepareUpdate(url_info.app_id()));
  EXPECT_THAT(future.Take(), ValueIs(IsolatedWebAppUpdateCheckAndPrepareTask::
                                         Success::kUpdateAlreadyPending));

  EXPECT_THAT(observer.prepared_apps(), IsEmpty());
  EXPECT_THAT(UpdateApplyWaiters(),
              ElementsAre(DictionaryHasValue("app_id",
                                             base::Value(url_info.app_id()))));
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(url_info.app_id(), 0);
  AssertInstallationFinish(GetIwa1WebBundleId());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       DiscoverUpdateDoesNotScheduleApplyWhenUpdateAlreadyPending) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  auto url_info =
      IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(GetIwa1WebBundleId());
  ASSERT_EQ(fake_ui_manager().GetNumWindowsForApp(url_info.app_id()), 0u);

  auto update_bundle = CreateIwa1Bundle(kUpdateIwaVersion);
  PrepareAndStorePendingUpdate(url_info, *update_bundle);
  test_update_server().AddBundle(std::move(update_bundle));

  ASSERT_THAT(UpdateApplyWaiters(), IsEmpty());
  ASSERT_THAT(UpdateApplyTasks(), IsEmpty());

  base::RunLoop run_loop;
  UpdateCheckTaskResultWaiter waiter(provider(), url_info.app_id(),
                                     run_loop.QuitClosure());

  ASSERT_TRUE(update_manager().DiscoverUpdate(url_info.app_id()));
  run_loop.Run();

  EXPECT_THAT(waiter.status(), ValueIs(IsolatedWebAppUpdateCheckAndPrepareTask::
                                           Success::kUpdateAlreadyPending));
  EXPECT_EQ(waiter.discovered_version(),
            *IwaVersion::Create(kUpdateIwaVersion));

  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  EXPECT_THAT(UpdateApplyWaiters(), IsEmpty());
  EXPECT_THAT(UpdateApplyTasks(), IsEmpty());
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));
  EXPECT_TRUE(provider()
                  .registrar_unsafe()
                  .GetAppById(url_info.app_id())
                  ->isolation_data()
                  ->pending_update_info()
                  .has_value());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       SuccessfulUnmanagedUpdate) {
  auto update_manifest_url =
      test_update_server().GetUpdateManifestUrlForIwa(GetIwa1WebBundleId());
  CreateIwa1Bundle(kInitialIwaVersion, update_manifest_url.spec())
      ->InstallChecked(profile());

  test_update_server().AddBundle(
      CreateIwa1Bundle(kUpdateIwaVersion, update_manifest_url.spec()));

  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
  AssertInstallationFinish(GetIwa1WebBundleId());
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));
  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(DictionaryHasValue(
          "result", base::Value("Success::kUpdateFoundAndDryRunSuccessful"))));
  EXPECT_THAT(UpdateApplyLog(), UnorderedElementsAre(DictionaryHasValue(
                                    "result", base::Value("Success"))));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       ManagedUpdateTakesPrecedenceDespiteNewerVersionAvailableOnUnmanaged) {
  // Force-install versions are deliberately set to lower ones than their
  // unmanaged counterparts.
  const std::string kManagedInitialVersion = "0.4.0";
  const std::string kUnmanagedInitialVersion = "1.0.0";
  const std::string kUnmanagedUpdateVersion = "3.0.0";
  const std::string kManagedUpdateVersion = "2.4.0";

  GURL managed_update_url =
      test_update_server().GetUpdateManifestUrlForIwa(GetIwa1WebBundleId());
  GURL unmanaged_update_url = GURL(managed_update_url.spec() + "-unmanaged");

  CreateIwa1Bundle(kUnmanagedInitialVersion, unmanaged_update_url.spec())
      ->InstallChecked(profile());

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUnmanagedInitialVersion));
  AssertAppIsolationDataUpdateManifestUrlIs(GetIwa1WebBundleId(),
                                            unmanaged_update_url);

  // Make sure that app is force-installed with a correct version. Keep user
  // installed source despite version change.
  {
    WebAppTestInstallObserver install_observer(profile());
    install_observer.BeginListening({GetAppId(GetIwa1WebBundleId())});

    test::AddForceInstalledIwaToPolicy(
        profile()->GetPrefs(),
        test_update_server().CreateForceInstallPolicyEntry(
            GetIwa1WebBundleId()));
    test_update_server().AddBundle(
        CreateIwa1Bundle(kManagedInitialVersion, managed_update_url.spec()));

    EXPECT_EQ(install_observer.Wait(), GetAppId(GetIwa1WebBundleId()));
    AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                                *IwaVersion::Create(kManagedInitialVersion));

    EXPECT_THAT(
        provider()
            .registrar_unsafe()
            .GetAppById(GetAppId(GetIwa1WebBundleId()))
            ->GetSources(),
        Eq(WebAppManagementTypes({WebAppManagement::Type::kIwaPolicy,
                                  WebAppManagement::Type::kIwaUserInstalled})));
  }

  std::string unmanaged_manifest_json = absl::StrFormat(
      R"json({
        "versions": [
          { "version": "%s", "src": "%s" }
        ]
      })json",
      kUnmanagedUpdateVersion,
      test_update_server()
          .GetBundleUrlForIwa(
              GetIwa1WebBundleId(),
              IwaVersion::Create(kUnmanagedUpdateVersion).value())
          .spec());

  // Make manifest from policy empty to see that the update discovery fails
  // despite having potential versions to install from unmanaged manifest.
  std::string managed_manifest_json = absl::StrFormat(
      R"json({
        "versions": [
        ]
      })json");

  // Server setup to control returned manifests.
  test_update_server().SetServedUpdateManifestResponse(
      managed_update_url, net::HTTP_OK, managed_manifest_json);
  test_update_server().SetServedUpdateManifestResponse(
      unmanaged_update_url, net::HTTP_OK, unmanaged_manifest_json);

  update_manager().DiscoverAndPrepareUpdatesNow();

  // Managed update manifest was empty, no update should have been picked up.
  AssertAppDiscoveryTaskFailedWith(
      GetIwa1WebBundleId(), IsolatedWebAppUpdateCheckAndPrepareTask::Error::
                                kUpdateManifestNoApplicableVersion);

  test_update_server().AddBundle(
      CreateIwa1Bundle(kManagedUpdateVersion, managed_update_url.spec()));

  // Add newer, managed bundle to the managed manifest.
  {
    auto new_managed_manifest_json = absl::StrFormat(
        R"json({
        "versions": [
          { "version": "%s", "src": "%s" }
        ]
      })json",
        kManagedUpdateVersion,
        test_update_server()
            .GetBundleUrlForIwa(
                GetIwa1WebBundleId(),
                IwaVersion::Create(kManagedUpdateVersion).value())
            .spec());

    test_update_server().SetServedUpdateManifestResponse(
        managed_update_url, net::HTTP_OK, new_managed_manifest_json);

    AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
    AssertInstallationFinish(GetIwa1WebBundleId());

    AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                                *IwaVersion::Create(kManagedUpdateVersion));
  }
}

TEST_F(IsolatedWebAppUpdateManagerUpdateMockTimeTest,
       UnmanagedUpdateFailsIfManifestIsNotFound) {
  auto update_manifest_url =
      test_update_server().GetUpdateManifestUrlForIwa(GetIwa1WebBundleId());
  CreateIwa1Bundle(kInitialIwaVersion, update_manifest_url.spec())
      ->InstallChecked(profile());

  test_update_server().SetServedUpdateManifestResponse(update_manifest_url,
                                                       net::HTTP_NOT_FOUND, "");

  update_manager().DiscoverAndPrepareUpdatesNow();

  AssertAppDiscoveryTaskFailedWith(GetIwa1WebBundleId(),
                                   IsolatedWebAppUpdateCheckAndPrepareTask::
                                       Error::kUpdateManifestDownloadFailed);
  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       AppliesUpdatesWithHigherPriorityThanUpdateDiscovery) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  InitialIwaBundleForceInstall(CreateIwa2Bundle(kUpdateIwaVersion));

  // Add new bundles for both apps.
  test_update_server().AddBundle(CreateIwa1Bundle("1.1.0"));
  test_update_server().AddBundle(CreateIwa2Bundle("2.2.0"));

  update_manager().DiscoverAndPrepareUpdatesNow();
  WebAppTestManifestUpdatedObserver manifest_updated_observer(
      &provider().install_manager());
  manifest_updated_observer.BeginListeningAndWait(
      {GetAppId(GetIwa1WebBundleId()), GetAppId(GetIwa2WebBundleId())});

  {
    auto update_discovery_log = UpdateDiscoveryLog();
    auto update_apply_log = UpdateApplyLog();

    EXPECT_THAT(
        update_discovery_log,
        UnorderedElementsAre(
            DictionaryHasValue(
                "result",
                base::Value("Success::kUpdateFoundAndDryRunSuccessful")),
            DictionaryHasValue(
                "result",
                base::Value("Success::kUpdateFoundAndDryRunSuccessful"))));

    EXPECT_THAT(update_apply_log,
                UnorderedElementsAre(
                    DictionaryHasValue("result", base::Value("Success")),
                    DictionaryHasValue("result", base::Value("Success"))));

    std::vector<base::Value*> times(
        {update_discovery_log[0].GetDict().Find("start_time"),
         update_discovery_log[0].GetDict().Find("end_time"),
         update_apply_log[0].GetDict().Find("start_time"),
         update_apply_log[0].GetDict().Find("end_time"),

         update_discovery_log[1].GetDict().Find("start_time"),
         update_discovery_log[1].GetDict().Find("end_time"),
         update_apply_log[1].GetDict().Find("start_time"),
         update_apply_log[1].GetDict().Find("end_time")});
    EXPECT_THAT(std::ranges::is_sorted(times, {},
                                       [](base::Value* value) {
                                         return *base::ValueToTime(value);
                                       }),
                IsTrue())
        << base::JoinString(ToVector(times, &base::Value::DebugString), "");
  }

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create("1.1.0"));

  AssertAppInstalledAtVersion(GetIwa2WebBundleId(),
                              *IwaVersion::Create("2.2.0"));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       SkipsUpdateDiscoveryTaskForNotAllowlistedIwa) {
  base::HistogramTester ht;

  // Add both apps to allowlist for installing them
  data_provider_.Update([&](auto& update) {
    update.SetManagedAllowlist({GetIwa1WebBundleId(), GetIwa2WebBundleId()});
  });

  InitialIwaBundleForceInstall(CreateIwa1Bundle(kUpdateIwaVersion));
  InitialIwaBundleForceInstall(CreateIwa2Bundle("3.0.0"));

  // Remove the first app from the allowlist
  data_provider_.Update([&](auto& update) {
    update.SetManagedAllowlist({GetIwa2WebBundleId()});
  });

  test_update_server().AddBundle(CreateIwa1Bundle("2.1.0"));
  test_update_server().AddBundle(CreateIwa2Bundle("3.1.0"));

  EXPECT_THAT(update_manager().DiscoverAndPrepareUpdatesNow(), Eq(1ul));

  WebAppTestManifestUpdatedObserver manifest_updated_observer(
      &provider().install_manager());
  manifest_updated_observer.BeginListeningAndWait(
      {GetAppId(GetIwa2WebBundleId())});

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kUpdateIwaVersion));
  AssertAppInstalledAtVersion(GetIwa2WebBundleId(),
                              *IwaVersion::Create("3.1.0"));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       StopsNonStartedUpdateDiscoveryTasksIfIwaIsUninstalled) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  InitialIwaBundleForceInstall(CreateIwa2Bundle(kUpdateIwaVersion));

  test_update_server().AddBundle(CreateIwa1Bundle("1.1.0"));
  test_update_server().AddBundle(CreateIwa2Bundle("2.2.0"));

  const GURL iwa1_update_url = test_update_server().GetBundleUrlForIwa(
      GetIwa1WebBundleId(), *IwaVersion::Create("1.1.0"));
  const GURL iwa2_update_url = test_update_server().GetBundleUrlForIwa(
      GetIwa2WebBundleId(), *IwaVersion::Create("2.2.0"));

  // Hold both update bundle responses so the first discovery task pauses
  // mid-flight while the second task stays queued without starting.
  url_loader_factory().EraseResponse(iwa1_update_url);
  url_loader_factory().EraseResponse(iwa2_update_url);
  base::test::TestFuture<GURL> started_bundle_request_future;
  url_loader_factory().SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (!started_bundle_request_future.IsReady() &&
            (request.url == iwa1_update_url ||
             request.url == iwa2_update_url)) {
          started_bundle_request_future.SetValue(request.url);
        }
      }));

  EXPECT_THAT(update_manager().DiscoverAndPrepareUpdatesNow(), Eq(2ul));

  const GURL started_bundle_url = started_bundle_request_future.Take();
  url_loader_factory().SetInterceptor(base::NullCallback());

  web_package::SignedWebBundleId iwa_to_keep =
      (started_bundle_url == iwa1_update_url) ? GetIwa1WebBundleId()
                                              : GetIwa2WebBundleId();
  web_package::SignedWebBundleId iwa_to_uninstall =
      (iwa_to_keep == GetIwa1WebBundleId()) ? GetIwa2WebBundleId()
                                            : GetIwa1WebBundleId();

  EXPECT_THAT(UpdateDiscoveryTasks(), SizeIs(2));

  // Uninstall the other IWA whose discovery task has not yet started.
  test::RemoveForceInstalledIwaFromPolicy(profile()->GetPrefs(),
                                          iwa_to_uninstall);

  WebAppTestUninstallObserver uninstall_observer(profile());
  uninstall_observer.BeginListeningAndWait({GetAppId(iwa_to_uninstall)});

  AssertAppNotInstalled(iwa_to_uninstall);
  EXPECT_THAT(UpdateDiscoveryTasks(),
              UnorderedElementsAre(DictionaryHasValue(
                  "app_id", base::Value(GetAppId(iwa_to_keep)))));
  EXPECT_THAT(UpdateDiscoveryLog(), IsEmpty());

  // Unblock the started discovery task and verify only the kept IWA updates.
  const bool keep_is_iwa1 = (iwa_to_keep == GetIwa1WebBundleId());
  test_update_server().AddBundle(keep_is_iwa1 ? CreateIwa1Bundle("1.1.0")
                                              : CreateIwa2Bundle("2.2.0"));
  AssertInstallationFinish(iwa_to_keep);
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  AssertAppInstalledAtVersion(
      iwa_to_keep, *IwaVersion::Create(keep_is_iwa1 ? "1.1.0" : "2.2.0"));
  EXPECT_THAT(UpdateDiscoveryTasks(), IsEmpty());
  EXPECT_THAT(
      UpdateDiscoveryLog(),
      ElementsAre(AllOf(
          DictionaryHasValue("app_id", base::Value(GetAppId(iwa_to_keep))),
          DictionaryHasValue(
              "result",
              base::Value("Success::kUpdateFoundAndDryRunSuccessful")))));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest, StopsWaitingIfIwaIsUninstalled) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);

  test_update_server().AddBundle(CreateIwa1Bundle(kUpdateIwaVersion));
  update_manager().DiscoverAndPrepareUpdatesNow();
  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());

  EXPECT_THAT(UpdateApplyWaiters(),
              UnorderedElementsAre(DictionaryHasValue(
                  "app_id", base::Value(GetAppId(GetIwa1WebBundleId())))));

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create(kInitialIwaVersion));

  // IWA uninstallation.
  {
    test::RemoveForceInstalledIwaFromPolicy(profile()->GetPrefs(),
                                            GetIwa1WebBundleId());
    WebAppTestUninstallObserver uninstall_observer(profile());
    uninstall_observer.BeginListeningAndWait({GetAppId(GetIwa1WebBundleId())});
  }
  EXPECT_THAT(UpdateApplyWaiters(), IsEmpty());
  EXPECT_THAT(UpdateApplyTasks(), IsEmpty());
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest,
       StopsNonStartedUpdateApplyTasksIfIwaIsUninstalled) {
  InitialIwaBundleForceInstall(CreateIwa1Bundle(kInitialIwaVersion));
  InitialIwaBundleForceInstall(CreateIwa2Bundle(kUpdateIwaVersion));

  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 1);
  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa2WebBundleId()), 1);

  test_update_server().AddBundle(CreateIwa1Bundle("1.1.0"));
  test_update_server().AddBundle(CreateIwa2Bundle("2.2.0"));

  update_manager().DiscoverAndPrepareUpdatesNow();
  AssertAppDiscoveryTaskSuccessful(GetIwa1WebBundleId());
  AssertAppDiscoveryTaskSuccessful(GetIwa2WebBundleId());

  EXPECT_THAT(
      UpdateDiscoveryLog(),
      UnorderedElementsAre(
          DictionaryHasValue(
              "result",
              base::Value("Success::kUpdateFoundAndDryRunSuccessful")),
          DictionaryHasValue(
              "result",
              base::Value("Success::kUpdateFoundAndDryRunSuccessful"))));
  EXPECT_THAT(UpdateApplyWaiters(),
              UnorderedElementsAre(
                  DictionaryHasValue(
                      "app_id", base::Value(GetAppId(GetIwa1WebBundleId()))),
                  DictionaryHasValue(
                      "app_id", base::Value(GetAppId(GetIwa2WebBundleId())))));

  // Closing both windows queues each waiter's re-check under an `AppLock`.
  // Locks are granted in order: the `AllAppsLock` check queued next runs after
  // both re-checks and sees both apply tasks queued. IWA 2's uninstallation is
  // queued after that, so its `AllAppsLock` runs ahead of IWA 1's
  // `IsolatedWebAppApplyUpdateCommand`, leaving IWA 2's apply task non-started.
  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa1WebBundleId()), 0);
  fake_ui_manager().SetNumWindowsForApp(GetAppId(GetIwa2WebBundleId()), 0);
  base::test::TestFuture<void> tasks_checked;
  provider().scheduler().ScheduleCallback<AllAppsLock>(
      "CheckUpdateApplyTasks", AllAppsLockDescription(),
      base::BindLambdaForTesting([&](AllAppsLock&, base::DictValue&) {
        EXPECT_THAT(UpdateApplyTasks(), SizeIs(2));  // two tasks are queued
        EXPECT_THAT(UpdateApplyLog(), IsEmpty());    // no task has finished
      }),
      tasks_checked.GetCallback());

  WebAppTestUninstallObserver uninstall_observer(profile());
  uninstall_observer.BeginListening({GetAppId(GetIwa2WebBundleId())});

  provider().scheduler().RemoveInstallManagementMaybeUninstall(
      GetAppId(GetIwa2WebBundleId()), WebAppManagement::Type::kIwaPolicy,
      webapps::WebappUninstallSource::kIwaEnterprisePolicy, base::DoNothing());
  EXPECT_TRUE(tasks_checked.Wait());

  test::RemoveForceInstalledIwaFromPolicy(profile()->GetPrefs(),
                                          GetIwa2WebBundleId());
  EXPECT_EQ(uninstall_observer.Wait(), GetAppId(GetIwa2WebBundleId()));

  EXPECT_THAT(UpdateApplyTasks(),
              UnorderedElementsAre(DictionaryHasValue(
                  "app_id", base::Value(GetAppId(GetIwa1WebBundleId())))));
  EXPECT_THAT(UpdateApplyLog(), IsEmpty());

  AssertInstallationFinish(GetIwa1WebBundleId());
  provider().command_manager().AwaitAllCommandsCompleteForTesting();

  AssertAppInstalledAtVersion(GetIwa1WebBundleId(),
                              *IwaVersion::Create("1.1.0"));
  AssertAppNotInstalled(GetIwa2WebBundleId());
  EXPECT_THAT(UpdateApplyTasks(), IsEmpty());
  EXPECT_THAT(UpdateApplyLog(),
              ElementsAre(AllOf(
                  DictionaryHasValue(
                      "app_id", base::Value(GetAppId(GetIwa1WebBundleId()))),
                  DictionaryHasValue("result", base::Value("Success")))));
}

class IsolatedWebAppUpdateManagerUpdateApplyOnStartupTest
    : public IsolatedWebAppUpdateManagerUpdateTest {
 protected:
  void SeedWebAppDatabase() override {
    // Seed the `WebAppProvider` with an IWA before it is started.
    EXPECT_THAT(provider().is_registry_ready(), IsFalse());

    base::FilePath path = update_location_.GetPath(profile()->GetPath());
    EXPECT_THAT(base::CreateDirectory(path.DirName()), IsTrue());

    auto update_bundle =
        IsolatedWebAppBuilder(ManifestBuilder()
                                  .SetVersion(kUpdateIwaVersion)
                                  .SetName("updated iwa"))
            .BuildBundle(path, test::GetDefaultEd25519KeyPair());
    update_bundle->TrustSigningKey();
    update_bundle->FakeInstallPageState(profile());

    auto url_info = IsolatedWebAppUrlInfo::CreateFromSignedWebBundleId(
        GetIwa1WebBundleId());

    std::unique_ptr<WebApp> iwa = CreateIsolatedWebApp(
        url_info.origin().GetURL(),
        IsolationData::Builder(
            IwaStorageOwnedBundle{"iwa1", /*dev_mode=*/false},
            *IwaVersion::Create(kInitialIwaVersion))
            .SetPendingUpdateInfo(IsolationData::PendingUpdateInfo(
                update_location_, *IwaVersion::Create(kUpdateIwaVersion)))
            .Build());

    CreateStoragePartition(url_info);

    Registry registry;
    registry.emplace(iwa->app_id(), std::move(iwa));
    auto& database_factory =
        static_cast<FakeWebAppDatabaseFactory&>(provider().database_factory());
    database_factory.WriteRegistry(registry);
  }

  IwaStorageOwnedBundle update_location_{"update_folder", /*dev_mode=*/false};

 private:
  void CreateStoragePartition(IsolatedWebAppUrlInfo& url_info) {
    content::StoragePartition* new_storage_partition =
        profile()->GetStoragePartition(
            url_info.storage_partition_config(profile()),
            /*can_create=*/true);
    EXPECT_THAT(new_storage_partition, NotNull());
  }

  std::unique_ptr<WebApp> CreateIsolatedWebApp(const GURL& start_url,
                                               IsolationData isolation_data) {
    webapps::ManifestId manifest_id = webapps::ManifestId(start_url.Resolve("/"));
    GURL scope = start_url.Resolve("/");
    auto web_app = std::make_unique<WebApp>(manifest_id, start_url, scope);
    web_app->SetName("iwa name");
    web_app->AddSource(WebAppManagement::Type::kIwaUserInstalled);
    web_app->SetUserDisplayMode(mojom::UserDisplayMode::kStandalone);
    web_app->SetIsolationData(std::move(isolation_data));
    return web_app;
  }

  base::ScopedTempDir temp_dir_;
};

TEST_F(IsolatedWebAppUpdateManagerUpdateApplyOnStartupTest,
       SchedulesPendingUpdateApplyTasks) {
  AssertInstallationFinish(GetIwa1WebBundleId());

  EXPECT_THAT(
      provider().registrar_unsafe().GetAppById(GetAppId(GetIwa1WebBundleId())),
      test::IwaIs("updated iwa", test::IsolationDataIs(
                                     update_location_,
                                     Eq(*IwaVersion::Create(kUpdateIwaVersion)),
                                     /*controlled_frame_partitions=*/_,
                                     /*pending_update_info=*/Eq(std::nullopt),
                                     /*integrity_block_data=*/_)));
}

class IsolatedWebAppUpdateManagerDiscoveryTimerTest
    : public IsolatedWebAppUpdateManagerTest {
 protected:
  void SetUp() override {
    IsolatedWebAppUpdateManagerTest::SetUp();
    update_manager().SetEnableAutomaticUpdatesForTesting(true);
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }
};

TEST_F(IsolatedWebAppUpdateManagerDiscoveryTimerTest,
       DoesNotStartUpdateDiscoveryIfNoIwaIsInstalled) {
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsFalse());
}

TEST_F(IsolatedWebAppUpdateManagerDiscoveryTimerTest,
       StartsUpdateDiscoveryTimerWithJitter) {
  std::vector<base::TimeTicks> times;
  for (int i = 0; i < 10; ++i) {
    std::unique_ptr<ScopedBundledIsolatedWebApp> app =
        IsolatedWebAppBuilder(ManifestBuilder().SetVersion(kInitialIwaVersion))
            .BuildBundle();
    app->FakeInstallPageState(profile());
    app->TrustSigningKey();
    app->InstallChecked(profile());

    auto time = update_manager().GetNextUpdateDiscoveryTimeForTesting();
    EXPECT_THAT(time,
                Optional(AllOf(Ge(base::TimeTicks::Now() + base::Hours(4)),
                               Le(base::TimeTicks::Now() + base::Hours(6)))));
    if (time.has_value()) {
      // Check that the time is truly random (and thus different) from all
      // previously generated times.
      EXPECT_THAT(times, Each(Ne(*time)));
      times.push_back(*time);
    }

    test::UninstallWebApp(profile(), GetAppId(app->web_bundle_id()));
    EXPECT_THAT(
        update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
        IsFalse());
  }
}

TEST_F(IsolatedWebAppUpdateManagerDiscoveryTimerTest,
       RunsUpdateDiscoveryWhileIwaIsInstalled) {
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsFalse());

  webapps::AppId non_iwa_id =
      test::InstallDummyWebApp(profile(), "non-iwa", GURL("https://a"));
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsFalse());

  CreateIwa1Bundle(kInitialIwaVersion)->InstallChecked(profile());
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsTrue());

  CreateIwa2Bundle(kUpdateIwaVersion)->InstallChecked(profile());
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsTrue());

  test::UninstallWebApp(profile(), GetAppId(GetIwa1WebBundleId()));
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsTrue());

  test::UninstallWebApp(profile(), non_iwa_id);
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsTrue());

  test::UninstallWebApp(profile(), GetAppId(GetIwa2WebBundleId()));
  EXPECT_THAT(
      update_manager().GetNextUpdateDiscoveryTimeForTesting().has_value(),
      IsFalse());
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest, UpdateDiscoveryTaskSuccess) {
  base::HistogramTester histogram_tester;
  IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus status =
      IsolatedWebAppUpdateCheckAndPrepareTask::Success::kNoUpdateFound;

  update_manager().TrackResultOfUpdateDiscoveryTaskForTesting(status);

  // When the discovery task is successful, no UMA metric should be recorded.
  histogram_tester.ExpectTotalCount("WebApp.Isolated.UpdateSuccess", 0);
  histogram_tester.ExpectTotalCount("WebApp.Isolated.UpdateError", 0);
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest, UpdateDiscoveryTaskFails) {
  base::HistogramTester histogram_tester;
  IsolatedWebAppUpdateCheckAndPrepareTask::CompletionStatus status =
      base::unexpected(IsolatedWebAppUpdateCheckAndPrepareTask::Error::
                           kUpdateManifestInvalidJson);

  update_manager().TrackResultOfUpdateDiscoveryTaskForTesting(status);

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Isolated.UpdateSuccess"),
      AllOf(SizeIs(1), BucketsAre(base::Bucket(/*update_success=*/false, 1))));

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Isolated.UpdateError"),
      AllOf(SizeIs(1),
            BucketsAre(base::Bucket(
                IsolatedWebAppUpdateError::kUpdateManifestInvalidJson, 1))));
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest, UpdateApplyTaskSuccess) {
  base::HistogramTester histogram_tester;
  update_manager().TrackResultOfUpdateApplyTaskForTesting(base::ok());

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Isolated.UpdateSuccess"),
      AllOf(SizeIs(1), BucketsAre(base::Bucket(/*update_success=*/true, 1))));
  histogram_tester.ExpectTotalCount("WebApp.Isolated.UpdateError", 0);
}

TEST_F(IsolatedWebAppUpdateManagerUpdateTest, UpdateApplyTaskFails) {
  base::HistogramTester histogram_tester;
  IsolatedWebAppApplyUpdateCommandResult status =
      base::unexpected<IsolatedWebAppApplyUpdateCommandError>(
          {"error message"});

  update_manager().TrackResultOfUpdateApplyTaskForTesting(status);

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Isolated.UpdateSuccess"),
      AllOf(SizeIs(1), BucketsAre(base::Bucket(/*update_success=*/false, 1))));

  EXPECT_THAT(
      histogram_tester.GetAllSamples("WebApp.Isolated.UpdateError"),
      AllOf(SizeIs(1), BucketsAre(base::Bucket(
                           IsolatedWebAppUpdateError::kUpdateApplyFailed, 1))));
}

}  // namespace
}  // namespace web_app
