// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/component_updater/component_updater_service.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "components/component_updater/component_updater_service_internal.h"
#include "components/component_updater/pref_names.h"
#include "components/component_updater/timer_update_scheduler.h"
#include "components/component_updater/update_scheduler.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/test_configurator.h"
#include "components/update_client/test_installer.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/network_change_notifier.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace component_updater {

using CancelMode = ::update_client::CancelMode;
using Configurator = ::update_client::Configurator;
using Result = ::update_client::CrxInstaller::Result;
using TestConfigurator = ::update_client::TestConfigurator;
using UpdateClient = ::update_client::UpdateClient;

using ::testing::_;
using ::testing::AnyNumber;
using ::testing::ElementsAre;
using ::testing::InSequence;
using ::testing::Invoke;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

class MockInstaller : public update_client::CrxInstaller {
 public:
  MockInstaller() = default;
  MOCK_METHOD(void,
              Install,
              (const base::FilePath& unpack_path,
               const std::string& public_key,
               std::unique_ptr<InstallParams> install_params,
               ProgressCallback progress_callback,
               Callback callback),
              (override));
  MOCK_METHOD(std::optional<base::FilePath>,
              GetInstalledFile,
              (const std::string& file),
              (override));
  MOCK_METHOD(bool, Uninstall, (), (override));

 private:
  ~MockInstaller() override = default;
};

class MockUpdateClient : public UpdateClient {
 public:
  MockUpdateClient() = default;

  MOCK_METHOD(void, AddObserver, (Observer * observer), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer * observer), (override));
  MOCK_METHOD(base::RepeatingClosure,
              Install,
              (const std::string& id,
               CrxDataCallback crx_data_callback,
               CrxStateChangeCallback crx_state_change_callback,
               Callback callback),
              (override));
  MOCK_METHOD(void,
              Update,
              (const std::vector<std::string>& ids,
               CrxDataCallback crx_data_callback,
               CrxStateChangeCallback crx_state_change_callback,
               bool is_foreground,
               Callback callback),
              (override));
  MOCK_METHOD(void,
              CheckForUpdate,
              (const std::string& ids,
               CrxDataCallback crx_data_callback,
               CrxStateChangeCallback crx_state_change_callback,
               bool is_foreground,
               Callback callback),
              (override));
  MOCK_METHOD(bool,
              GetCrxUpdateState,
              (const std::string& id, CrxUpdateItem* update_item),
              (const, override));
  MOCK_METHOD(bool, IsUpdating, (const std::string& id), (const, override));
  MOCK_METHOD(void, Stop, (), (override));
  MOCK_METHOD(bool,
              Cancel,
              (const std::string& id, CancelMode mode),
              (override));
  MOCK_METHOD(void,
              SendPing,
              (const CrxComponent& crx_component,
               PingParams ping_params,
               Callback callback),
              (override));
  MOCK_METHOD(void,
              CleanupStaleDownloads,
              (base::Time older_than, base::OnceClosure callback),
              (override));

 private:
  ~MockUpdateClient() override = default;
};

class MockServiceObserver : public ServiceObserver {
 public:
  MOCK_METHOD(void, OnEvent, (const update_client::CrxUpdateItem&), (override));
};

class MockUpdateScheduler : public UpdateScheduler {
 public:
  MOCK_METHOD(void,
              Schedule,
              (base::TimeDelta initial_delay,
               base::TimeDelta delay,
               const UserTask& user_task),
              (override));
  MOCK_METHOD(void, Stop, (), (override));
};

class LoopHandler {
 public:
  explicit LoopHandler(int max_cnt, base::OnceClosure quit_closure)
      : max_cnt_(max_cnt), quit_closure_(std::move(quit_closure)) {}

  base::RepeatingClosure OnInstall(const std::string&,
                                   UpdateClient::CrxDataCallback,
                                   UpdateClient::CrxStateChangeCallback,
                                   Callback callback) {
    Handle(std::move(callback));
    return base::DoNothing();
  }

  void OnUpdate(const std::vector<std::string>&,
                UpdateClient::CrxDataCallback,
                UpdateClient::CrxStateChangeCallback,
                bool is_foreground,
                Callback callback) {
    Handle(std::move(callback));
  }

 private:
  void Handle(Callback callback) {
    ++cnt_;
    if (cnt_ >= max_cnt_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(quit_closure_));
    }
    std::move(callback).Run(update_client::Error::NONE);
  }

  const int max_cnt_ = 0;
  base::OnceClosure quit_closure_;
  int cnt_ = 0;
};

class ComponentUpdaterTest : public testing::Test {
 public:
  ComponentUpdaterTest();
  ComponentUpdaterTest(const ComponentUpdaterTest&) = delete;
  ComponentUpdaterTest& operator=(const ComponentUpdaterTest&) = delete;
  ~ComponentUpdaterTest() override;

  // Makes the full path to a component updater test file.
  const base::FilePath test_file(const char* file);

  MockUpdateClient& update_client() { return *update_client_; }
  ComponentUpdateService& component_updater() { return *component_updater_; }
  scoped_refptr<TestConfigurator> configurator() const { return config_; }
  base::OnceClosure quit_closure() { return runloop_.QuitClosure(); }
  MockUpdateScheduler& scheduler() { return *scheduler_; }

 protected:
  void RunThreads();
  void TriggerUpdateComplete(const std::string& id);

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

 private:
  // With mock time, timers such as the update checks of `timer_scheduler_` fire
  // as soon as the test is idle, without waiting for their delay.
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::RunLoop runloop_;

  std::unique_ptr<TestingPrefServiceSimple> pref_ =
      std::make_unique<TestingPrefServiceSimple>();
  scoped_refptr<TestConfigurator> config_;
  scoped_refptr<MockUpdateClient> update_client_ =
      base::MakeRefCounted<MockUpdateClient>();
  // Runs the update checks scheduled with `scheduler_`, unless a test overrides
  // the default actions of `scheduler_`. Must outlive `component_updater_`,
  // whose destructor stops it.
  TimerUpdateScheduler timer_scheduler_;
  std::unique_ptr<ComponentUpdateService> component_updater_;
  raw_ptr<MockUpdateScheduler> scheduler_;
};

class OnDemandTester {
 public:
  void OnDemand(ComponentUpdateService* cus,
                const std::string& id,
                OnDemandUpdater::Priority priority);
  void Wait() { run_loop_.Run(); }
  update_client::Error error() const { return error_; }

 private:
  void OnDemandComplete(update_client::Error error);

  base::RunLoop run_loop_;
  update_client::Error error_ = update_client::Error::NONE;
};

void OnDemandTester::OnDemand(ComponentUpdateService* cus,
                              const std::string& id,
                              OnDemandUpdater::Priority priority) {
  cus->GetOnDemandUpdater().OnDemandUpdate(
      id, priority,
      base::BindOnce(&OnDemandTester::OnDemandComplete,
                     base::Unretained(this)));
}

void OnDemandTester::OnDemandComplete(update_client::Error error) {
  error_ = error;
  run_loop_.Quit();
}

std::unique_ptr<ComponentUpdateService> TestComponentUpdateServiceFactory(
    scoped_refptr<Configurator> config) {
  EXPECT_TRUE(config);
  return std::make_unique<CrxUpdateService>(
      config, std::make_unique<MockUpdateScheduler>(),
      base::MakeRefCounted<MockUpdateClient>(), "",
      /*update_checks_disabled=*/false);
}

ComponentUpdaterTest::ComponentUpdaterTest() {
  EXPECT_CALL(update_client(), AddObserver(_));
  auto scheduler = std::make_unique<MockUpdateScheduler>();
  scheduler_ = scheduler.get();
  ON_CALL(*scheduler_, Schedule(_, _, _))
      .WillByDefault(
          Invoke(&timer_scheduler_, &TimerUpdateScheduler::Schedule));
  ON_CALL(*scheduler_, Stop())
      .WillByDefault(Invoke(&timer_scheduler_, &TimerUpdateScheduler::Stop));
  RegisterComponentUpdateServicePrefs(pref_->registry());
  update_client::RegisterPrefs(pref_->registry());
  config_ = base::MakeRefCounted<TestConfigurator>(pref_.get());
  component_updater_ = std::make_unique<CrxUpdateService>(
      config_, std::move(scheduler), update_client_, "",
      /*update_checks_disabled=*/false);
}

ComponentUpdaterTest::~ComponentUpdaterTest() {
  EXPECT_CALL(update_client(), RemoveObserver(_));
}

void ComponentUpdaterTest::RunThreads() {
  runloop_.Run();
}

void ComponentUpdaterTest::TriggerUpdateComplete(const std::string& id) {
  update_client::Callback update_callback;
  EXPECT_CALL(update_client(), Update)
      .WillOnce([&update_callback](const std::vector<std::string>&,
                                   UpdateClient::CrxDataCallback,
                                   UpdateClient::CrxStateChangeCallback, bool,
                                   update_client::Callback callback) {
        update_callback = std::move(callback);
      });

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);

  ASSERT_TRUE(update_callback);
  std::move(update_callback).Run(update_client::Error::NONE);
}

TEST_F(ComponentUpdaterTest, AddObserver) {
  MockServiceObserver observer;
  EXPECT_CALL(update_client(), AddObserver(&observer));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  component_updater().AddObserver(&observer);
}

TEST_F(ComponentUpdaterTest, RemoveObserver) {
  MockServiceObserver observer;
  EXPECT_CALL(update_client(), RemoveObserver(&observer));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  component_updater().RemoveObserver(&observer);
}

// Tests that UpdateClient::Update is called by the timer loop when
// components are registered, and the component update starts.
// Also tests that Uninstall is called when a component is unregistered.
TEST_F(ComponentUpdaterTest, RegisterComponent) {
  base::HistogramTester ht;

  scoped_refptr<MockInstaller> installer =
      base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));

  const std::string id1 = "abagagagagagagagagagagagagagagag";
  const std::string id2 = "jebgalgnebhfojomionfpkfelancnnkf";

  // Quit after two update checks have fired.
  LoopHandler loop_handler(2, quit_closure());
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/false, _))
      .WillRepeatedly(Invoke(&loop_handler, &LoopHandler::OnUpdate));

  EXPECT_CALL(update_client(), IsUpdating(id1));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(scheduler(), Stop());

  EXPECT_TRUE(component_updater().RegisterComponent(
      {.app_id = id1,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer,
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));
  EXPECT_TRUE(component_updater().RegisterComponent(
      {.app_id = id2,
       .public_key_hash = base::ToVector(update_client::jebg_hash),
       .version = base::Version("0.9"),
       .installer = installer,
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));

  RunThreads();
  EXPECT_TRUE(component_updater().UnregisterComponent(id1));

  ht.ExpectUniqueSample("ComponentUpdater.Calls", 1, 2);
  ht.ExpectUniqueSample("ComponentUpdater.UpdateCompleteResult", 0, 2);
  ht.ExpectTotalCount("ComponentUpdater.UpdateCompleteTime", 2);
}

// Tests that on-demand updates invoke UpdateClient::Update.
TEST_F(ComponentUpdaterTest, OnDemandUpdate) {
  base::HistogramTester ht;

  // Don't run periodic update task.
  ON_CALL(scheduler(), Schedule(_, _, _)).WillByDefault(Return());

  auto& cus = component_updater();

  // Tests calling OnDemand for an unregistered component. This call results in
  // an error, which is recorded by the OnDemandTester instance. Since the
  // component was not registered, the call is ignored for UMA metrics.
  OnDemandTester ondemand_tester_component_not_registered;
  ondemand_tester_component_not_registered.OnDemand(
      &cus, "ihfokbkgjpifnbbojhneepfflplebdkc",
      OnDemandUpdater::Priority::FOREGROUND);

  // Register two components, then call `OnDemand` for each component, with
  // foreground and background priorities. Expect calls to `Schedule` because
  // components have registered, calls `Update` corresponding to each `OnDemand`
  // invocation, and calls to `Stop` when the mocks are torn down.
  LoopHandler loop_handler(2, quit_closure());
  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/true, _))
      .WillOnce(Invoke(&loop_handler, &LoopHandler::OnUpdate));
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/false, _))
      .WillOnce(Invoke(&loop_handler, &LoopHandler::OnUpdate));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());

  {
    EXPECT_TRUE(cus.RegisterComponent(
        {.app_id = "jebgalgnebhfojomionfpkfelancnnkf",
         .public_key_hash = base::ToVector(update_client::jebg_hash),
         .version = base::Version("0.9"),
         .installer = base::MakeRefCounted<MockInstaller>(),
         .requires_network_encryption = false,
         .supports_group_policy_enable_component_updates = true}));
  }
  {
    EXPECT_TRUE(cus.RegisterComponent(
        {.app_id = "abagagagagagagagagagagagagagagag",
         .public_key_hash = base::ToVector(update_client::abag_hash),
         .version = base::Version("0.9"),
         .installer = base::MakeRefCounted<MockInstaller>(),
         .requires_network_encryption = false,
         .supports_group_policy_enable_component_updates = true}));
  }

  OnDemandTester ondemand_tester;
  ondemand_tester.OnDemand(&cus, "jebgalgnebhfojomionfpkfelancnnkf",
                           OnDemandUpdater::Priority::FOREGROUND);
  ondemand_tester.OnDemand(&cus, "abagagagagagagagagagagagagagagag",
                           OnDemandUpdater::Priority::BACKGROUND);
  RunThreads();

  EXPECT_EQ(update_client::Error::INVALID_ARGUMENT,
            ondemand_tester_component_not_registered.error());
  EXPECT_EQ(update_client::Error::NONE, ondemand_tester.error());

  ht.ExpectUniqueSample("ComponentUpdater.Calls", 0, 2);
  ht.ExpectUniqueSample("ComponentUpdater.UpdateCompleteResult", 0, 2);
  ht.ExpectTotalCount("ComponentUpdater.UpdateCompleteTime", 2);
}

// Tests that with update checks disabled, components are registered but no
// update checks are made, neither periodically nor on demand.
TEST_F(ComponentUpdaterTest, UpdateChecksDisabled) {
  auto update_client = base::MakeRefCounted<MockUpdateClient>();
  auto scheduler = std::make_unique<MockUpdateScheduler>();
  EXPECT_CALL(*update_client, AddObserver(_));
  EXPECT_CALL(*update_client, RemoveObserver(_));
  EXPECT_CALL(*update_client, Stop());
  EXPECT_CALL(*update_client, Update).Times(0);
  EXPECT_CALL(*scheduler, Schedule).Times(0);
  EXPECT_CALL(*scheduler, Stop());
  CrxUpdateService cus(configurator(), std::move(scheduler), update_client, "",
                       /*update_checks_disabled=*/true);

  const std::string id = "jebgalgnebhfojomionfpkfelancnnkf";
  EXPECT_TRUE(cus.RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::jebg_hash),
       .version = base::Version("0.9"),
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));
  CrxUpdateItem item;
  EXPECT_TRUE(cus.GetComponentDetails(id, &item));

  base::test::TestFuture<update_client::Error> future;
  cus.OnDemandUpdate(id, OnDemandUpdater::Priority::FOREGROUND,
                     future.GetCallback());
  EXPECT_EQ(future.Get(), update_client::Error::UPDATE_DISABLED);

  // Also for components that are not registered, which is the case for the
  // components normally registered by RegisterComponentsForUpdate().
  base::test::TestFuture<update_client::Error> unregistered_future;
  cus.OnDemandUpdate("ihfokbkgjpifnbbojhneepfflplebdkc",
                     OnDemandUpdater::Priority::FOREGROUND,
                     unregistered_future.GetCallback());
  EXPECT_EQ(unregistered_future.Get(), update_client::Error::UPDATE_DISABLED);

  // Throttled requests are unblocked right away instead of waiting on an
  // update.
  bool unblocked = false;
  cus.MaybeThrottle(
      id,
      base::BindOnce([](bool* unblocked) { *unblocked = true; }, &unblocked));
  EXPECT_TRUE(unblocked);
}

// Tests that throttling an update invokes UpdateClient::Update.
TEST_F(ComponentUpdaterTest, MaybeThrottle) {
  base::HistogramTester ht;

  // Don't run periodic update task.
  ON_CALL(scheduler(), Schedule(_, _, _)).WillByDefault(Return());

  LoopHandler loop_handler(1, quit_closure());
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/true, _))
      .WillOnce(Invoke(&loop_handler, &LoopHandler::OnUpdate));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(scheduler(), Stop());

  EXPECT_TRUE(component_updater().RegisterComponent(
      {.app_id = "jebgalgnebhfojomionfpkfelancnnkf",
       .public_key_hash = base::ToVector(update_client::jebg_hash),
       .version = base::Version("0.9"),
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));
  component_updater().MaybeThrottle("jebgalgnebhfojomionfpkfelancnnkf",
                                    base::DoNothing());

  RunThreads();

  ht.ExpectUniqueSample("ComponentUpdater.Calls", 0, 1);
  ht.ExpectUniqueSample("ComponentUpdater.UpdateCompleteResult", 0, 1);
  ht.ExpectTotalCount("ComponentUpdater.UpdateCompleteTime", 1);
}

TEST_F(ComponentUpdaterTest, ComponentDetails) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string name = "test_name";

  const base::Version version("1.0");

  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .name = name,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = version,
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));

  CrxUpdateItem item;
  ASSERT_TRUE(component_updater().GetComponentDetails(id, &item));
  ASSERT_TRUE(item.component);
  const CrxComponent& registered = *item.component;

  EXPECT_EQ(registered.app_id, id);
  EXPECT_EQ(registered.version, version);
  EXPECT_EQ(registered.name, name);

#if BUILDFLAG(CHROME_FOR_TESTING)
  // In Chrome for Testing component updates are disabled.
  EXPECT_FALSE(registered.updates_enabled);
#else
  EXPECT_TRUE(registered.updates_enabled);
#endif  // BUILDFLAG(CHROME_FOR_TESTING)
}

TEST_F(ComponentUpdaterTest, UpdatesDisabled) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string name = "test_name";

  const base::Version version("1.0");

  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .name = name,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = version,
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true,
       .allow_updates = false}));

  CrxUpdateItem item;
  ASSERT_TRUE(component_updater().GetComponentDetails(id, &item));
  ASSERT_TRUE(item.component);
  const CrxComponent& registered = *item.component;

  EXPECT_FALSE(registered.updates_enabled);
}

// Controlled by ComponentUpdatesEnabled policy.
// See more at https://chromeenterprise.google/policies/#ComponentUpdatesEnabled
TEST_F(ComponentUpdaterTest, UpdatesDisabledByPolicy) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string name = "test_name";

  const base::Version version("1.0");
  // Simulate admin disabling component updates via policy.
  configurator()->GetPrefService()->SetBoolean(prefs::kComponentUpdatesEnabled,
                                               false);

  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .name = name,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = version,
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       // Enables admin control of component updates. In production, this value
       // is determined by the component implementation of
       // ComponentInstallerPolicy::SupportsGroupPolicyEnabledComponentUpdates
       .supports_group_policy_enable_component_updates = true}));

  CrxUpdateItem item;
  ASSERT_TRUE(component_updater().GetComponentDetails(id, &item));
  ASSERT_TRUE(item.component);
  const CrxComponent& registered = *item.component;

  EXPECT_FALSE(registered.updates_enabled);
}

// Components that override SupportsGroupPolicyEnabledComponentUpdates to return
// false are always allowed to update, regardless of policy state.
// See more at https://chromeenterprise.google/policies/#ComponentUpdatesEnabled
TEST_F(ComponentUpdaterTest, CriticalComponentAlwaysUpdates) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string name = "test_name";

  const base::Version version("1.0");
  // Simulate admin disabling component updates via policy.
  configurator()->GetPrefService()->SetBoolean(prefs::kComponentUpdatesEnabled,
                                               false);

  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .name = name,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = version,
       .installer = base::MakeRefCounted<MockInstaller>(),
       .requires_network_encryption = false,
       // Exempt the component from the policy that disables updates.
       .supports_group_policy_enable_component_updates = false}));

  CrxUpdateItem item;
  ASSERT_TRUE(component_updater().GetComponentDetails(id, &item));
  ASSERT_TRUE(item.component);
  const CrxComponent& registered = *item.component;

  EXPECT_EQ(registered.app_id, id);
  EXPECT_EQ(registered.version, version);
  EXPECT_EQ(registered.name, name);

  EXPECT_TRUE(registered.updates_enabled);
}

TEST_F(ComponentUpdaterTest,
       RegisterCancelsPendingUnregistrationBeforeUpdateCompletes) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  scoped_refptr<MockInstaller> installer =
      base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).Times(0);

  const ComponentRegistration component = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer,
      .requires_network_encryption = false,
      .supports_group_policy_enable_component_updates = true};

  EXPECT_TRUE(component_updater().RegisterComponent(component));

  // Unregister during an in-progress update adds component ID to the pending
  // unregistration list.
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(true));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));

  // Re-register removes the component ID from the pending unregistration list
  // so the component is not uninstalled after the update completes.
  EXPECT_TRUE(component_updater().RegisterComponent(component));

  // The update does not uninstall the component.
  TriggerUpdateComplete(id);

  CrxUpdateItem item;
  EXPECT_TRUE(component_updater().GetComponentDetails(id, &item));
  EXPECT_TRUE(item.component);
}

TEST_F(ComponentUpdaterTest,
       RegisterCancelsPendingUnregistrationAfterUpdateCompletes) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  scoped_refptr<MockInstaller> installer =
      base::MakeRefCounted<MockInstaller>();
  // The component is uninstalled after the first update completes when
  // processing the pending unregistration list.
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));

  const ComponentRegistration component = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer,
      .requires_network_encryption = false,
      .supports_group_policy_enable_component_updates = true};

  EXPECT_TRUE(component_updater().RegisterComponent(component));

  // Unregister during an in progress update adds component ID to the pending
  // unregistration list.
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(true));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));

  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  // When the first update completes the component is uninstalled.
  TriggerUpdateComplete(id);

  CrxUpdateItem item;
  EXPECT_FALSE(component_updater().GetComponentDetails(id, &item));
  EXPECT_FALSE(item.component);

  // Re-register removes the component ID from the pending unregistration list
  // so the component is not uninstalled after the update completes.
  EXPECT_TRUE(component_updater().RegisterComponent(component));

  // The second update does not uninstall the component.
  TriggerUpdateComplete(id);

  EXPECT_TRUE(component_updater().GetComponentDetails(id, &item));
  EXPECT_TRUE(item.component);
}

TEST_F(ComponentUpdaterTest, PendingUnregistrationIsDrainedAfterProcessing) {
  const std::string id1 = "abagagagagagagagagagagagagagagag";
  const std::string id2 = "jebgalgnebhfojomionfpkfelancnnkf";
  auto installer1 = base::MakeRefCounted<MockInstaller>();
  auto installer2 = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer1, Uninstall()).WillOnce(Return(true));
  EXPECT_CALL(*installer2, Uninstall()).Times(0);

  EXPECT_TRUE(component_updater().RegisterComponent(
      {.app_id = id1,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer1,
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));
  EXPECT_TRUE(component_updater().RegisterComponent(
      {.app_id = id2,
       .public_key_hash = base::ToVector(update_client::jebg_hash),
       .version = base::Version("0.9"),
       .installer = installer2,
       .requires_network_encryption = false,
       .supports_group_policy_enable_component_updates = true}));

  EXPECT_CALL(update_client(), IsUpdating(id1)).WillOnce(Return(true));
  EXPECT_TRUE(component_updater().UnregisterComponent(id1));

  // Still updating: `id1` stays pending.
  EXPECT_CALL(update_client(), IsUpdating(id1)).WillOnce(Return(true));
  TriggerUpdateComplete(id1);
  CrxUpdateItem item;
  EXPECT_TRUE(component_updater().GetComponentDetails(id1, &item));

  // Finished updating: `id1` is uninstalled and drained from the pending list.
  EXPECT_CALL(update_client(), IsUpdating(id1)).WillOnce(Return(false));
  TriggerUpdateComplete(id2);
  EXPECT_FALSE(component_updater().GetComponentDetails(id1, &item));

  EXPECT_CALL(update_client(), IsUpdating(id1)).Times(0);
  TriggerUpdateComplete(id2);
}

// Forwards `mode` and passes through the return value of
// `UpdateClient::Cancel()`.
TEST_F(ComponentUpdaterTest, CancelForwardsMode) {
  const std::string id = "jebgalgnebhfojomionfpkfelancnnkf";
  EXPECT_CALL(update_client(), Cancel(id, CancelMode::kDeletePartialDownload))
      .WillOnce(Return(true));
  EXPECT_CALL(update_client(), Cancel(id, CancelMode::kKeepPartialDownload))
      .WillOnce(Return(false));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  EXPECT_TRUE(
      component_updater().Cancel(id, CancelMode::kDeletePartialDownload));
  EXPECT_FALSE(
      component_updater().Cancel(id, CancelMode::kKeepPartialDownload));
}

// Tests the behavior of the component updater when the cost of the connection
// changes.
class ComponentUpdaterMeteredTest : public ComponentUpdaterTest {
 protected:
  using ComponentState = ::update_client::ComponentState;
  using ConnectionCost = ::net::NetworkChangeNotifier::ConnectionCost;

  static constexpr char kComponent1[] = "jebgalgnebhfojomionfpkfelancnnkf";
  static constexpr char kComponent2[] = "abagagagagagagagagagagagagagagag";
  static constexpr char kComponent3[] = "ihfokbkgjpifnbbojhneepfflplebdkc";

  void SetUp() override {
    // Don't run the periodic update task.
    ON_CALL(scheduler(), Schedule(_, _, _)).WillByDefault(Return());
    EXPECT_CALL(scheduler(), Schedule(_, _, _)).Times(AnyNumber());
    EXPECT_CALL(update_client(), Stop());
    EXPECT_CALL(scheduler(), Stop());
    // Component updates are enabled, so that `UPDATE_DISABLED` can only come
    // from the metered connection.
    configurator()->GetPrefService()->SetBoolean(
        prefs::kComponentUpdatesEnabled, true);
  }

  CrxUpdateService& crx_update_service() {
    return static_cast<CrxUpdateService&>(component_updater());
  }

  ComponentRegistration MakeRegistration(
      const std::string& id,
      bool allow_updates_on_metered_connection) {
    auto installer = base::MakeRefCounted<MockInstaller>();
    ON_CALL(*installer, Uninstall()).WillByDefault(Return(true));
    return {
        .app_id = id,
        .public_key_hash = base::ToVector(update_client::jebg_hash),
        .version = base::Version("0.9"),
        .installer = std::move(installer),
        .requires_network_encryption = false,
        .supports_group_policy_enable_component_updates = true,
        .allow_updates_on_metered_connection =
            allow_updates_on_metered_connection,
    };
  }

  // Makes the update client report that the update of `id` is in `state`.
  void SetUpdateState(const std::string& id, ComponentState state) {
    EXPECT_CALL(update_client(), GetCrxUpdateState(id, _))
        .WillRepeatedly([state](const std::string&, CrxUpdateItem* item) {
          item->state = state;
          return true;
        });
  }

  // Changes the cost of the connection as seen by the configurator, and
  // notifies the observers of the network change notifier. The notification is
  // delivered asynchronously, on the test sequence.
  void SetConnectionCost(ConnectionCost cost) {
    configurator()->SetIsNetworkConnectionMetered(
        cost == net::NetworkChangeNotifier::CONNECTION_COST_METERED);
    net::NetworkChangeNotifier::NotifyObserversOfConnectionCostChangeForTests(
        cost);
  }

  // Changes the connection type reported by `NetworkChangeNotifier` and
  // notifies `NetworkChangeObserver`s.
  void SetConnectionType(net::NetworkChangeNotifier::ConnectionType type) {
    network_change_notifier_.mock_network_change_notifier()->SetConnectionType(
        type);
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(type);
  }

  // Returns an update item reporting that the update client refused to update
  // `id` with `ServiceError::UPDATE_DISABLED`.
  CrxUpdateItem MakeUpdateDisabledItem(
      const std::string& id,
      bool allow_updates_on_metered_connection = false,
      ComponentState previous_state = ComponentState::kCanUpdate) {
    return {
        .state = ComponentState::kUpdateError,
        .id = id,
        .component =
            CrxComponent{
                .app_id = id,
                .updates_enabled = configurator()->GetPrefService()->GetBoolean(
                    prefs::kComponentUpdatesEnabled),
                .allow_updates_on_metered_connection =
                    allow_updates_on_metered_connection,
            },
        .error_category = update_client::ErrorCategory::kService,
        .error_code =
            std::to_underlying(update_client::ServiceError::UPDATE_DISABLED),
        .previous_state = previous_state,
    };
  }

 private:
  // Needed so that `NotifyObserversOfConnectionCostChangeForTests()` has a
  // global `NetworkChangeNotifier` instance.
  net::test::ScopedMockNetworkChangeNotifier network_change_notifier_;
};

// A connection that becomes metered stops the downloads of the components
// that are not allowed to update on metered connections, and only those.
TEST_F(ComponentUpdaterMeteredTest, MeteredConnectionStopsDownloads) {
  ASSERT_TRUE(component_updater().RegisterComponent(
      MakeRegistration(kComponent1,
                       /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(
      MakeRegistration(kComponent2,
                       /*allow_updates_on_metered_connection=*/true)));
  ASSERT_TRUE(component_updater().RegisterComponent(
      MakeRegistration(kComponent3,
                       /*allow_updates_on_metered_connection=*/false)));

  SetUpdateState(kComponent1, ComponentState::kDownloading);
  SetUpdateState(kComponent2, ComponentState::kDownloading);
  SetUpdateState(kComponent3, ComponentState::kUpdating);

  base::RunLoop run_loop;
  EXPECT_CALL(update_client(),
              Cancel(kComponent1, CancelMode::kKeepPartialDownload))
      .WillOnce([&run_loop](const std::string&, CancelMode) {
        run_loop.Quit();
        return true;
      });
  // Neither the component allowed on metered connections nor the component
  // that is past its download are cancelled. All components are visited in
  // the single notification that cancels `kComponent1`, so quitting the loop
  // on that cancellation is enough to verify the two negative expectations.
  EXPECT_CALL(update_client(), Cancel(kComponent2, _)).Times(0);
  EXPECT_CALL(update_client(), Cancel(kComponent3, _)).Times(0);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  run_loop.Run();
}

// A download stopped by a metered connection is requested again, at the
// priority it was requested with, once the connection is no longer metered.
TEST_F(ComponentUpdaterMeteredTest, UnmeteredConnectionResumesStoppedDownload) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  SetUpdateState(kComponent1, ComponentState::kDownloading);

  base::RunLoop cancel_loop;
  base::RunLoop resume_loop;
  {
    InSequence seq;
    // The foreground on-demand update stays in flight until it is cancelled.
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce(Return());
    EXPECT_CALL(update_client(),
                Cancel(kComponent1, CancelMode::kKeepPartialDownload))
        .WillOnce([&cancel_loop](const std::string&, CancelMode) {
          cancel_loop.Quit();
          return true;
        });
    // The update is requested again with the same priority.
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce(
            [&resume_loop](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resume_loop.Quit(); });
  }

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), kComponent1,
                  OnDemandUpdater::Priority::FOREGROUND);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cancel_loop.Run();

  // The resumption is delayed; mock time advances to it when the loop is idle.
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  resume_loop.Run();
}

// When two foreground on-demand updates are requested for the same component,
// the completion of the first does not drop the foreground priority of the
// second.
TEST_F(ComponentUpdaterMeteredTest,
       QueuedForegroundUpdatePreservesPriorityWhenFirstCompletes) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  SetUpdateState(kComponent1, ComponentState::kDownloading);

  update_client::Callback first_callback;
  update_client::Callback second_callback;
  base::RunLoop cancel_loop;
  base::RunLoop resume_loop;
  {
    InSequence seq;
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce([&first_callback](const std::vector<std::string>&,
                                    UpdateClient::CrxDataCallback,
                                    UpdateClient::CrxStateChangeCallback, bool,
                                    update_client::Callback callback) {
          first_callback = std::move(callback);
        });
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce([&second_callback](const std::vector<std::string>&,
                                     UpdateClient::CrxDataCallback,
                                     UpdateClient::CrxStateChangeCallback, bool,
                                     update_client::Callback callback) {
          second_callback = std::move(callback);
        });
    EXPECT_CALL(update_client(),
                Cancel(kComponent1, CancelMode::kKeepPartialDownload))
        .WillOnce(
            [&second_callback, &cancel_loop](const std::string&, CancelMode) {
              base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE, base::BindOnce(std::move(second_callback),
                                            update_client::Error::NONE));
              cancel_loop.Quit();
              return true;
            });
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce(
            [&resume_loop](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resume_loop.Quit(); });
  }

  OnDemandTester first_tester;
  OnDemandTester second_tester;
  first_tester.OnDemand(&component_updater(), kComponent1,
                        OnDemandUpdater::Priority::FOREGROUND);
  second_tester.OnDemand(&component_updater(), kComponent1,
                         OnDemandUpdater::Priority::FOREGROUND);

  // The first update completes before the connection turns metered.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(first_callback), update_client::Error::NONE));
  first_tester.Wait();
  EXPECT_EQ(update_client::Error::NONE, first_tester.error());

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cancel_loop.Run();
  second_tester.Wait();
  EXPECT_EQ(update_client::Error::NONE, second_tester.error());

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  resume_loop.Run();
}

// An update refused by the update client because the connection is metered is
// requested again, at background priority, once the connection is no longer
// metered. A component that allows metered updates is never deferred.
TEST_F(ComponentUpdaterMeteredTest,
       UnmeteredConnectionResumesUpdateRefusedOnMeteredConnection) {
  ASSERT_TRUE(component_updater().RegisterComponent(
      MakeRegistration(kComponent1,
                       /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(
      MakeRegistration(kComponent2,
                       /*allow_updates_on_metered_connection=*/true)));

  base::RunLoop resume_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce(
          [&resume_loop](const std::vector<std::string>&,
                         UpdateClient::CrxDataCallback,
                         UpdateClient::CrxStateChangeCallback, bool,
                         update_client::Callback) { resume_loop.Quit(); });
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent2), _, _, _, _))
      .Times(0);

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(
      kComponent2, /*allow_updates_on_metered_connection=*/true));

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  resume_loop.Run();
}

// An update refused while component updates are disabled by policy is not
// deferred.
TEST_F(ComponentUpdaterMeteredTest, PolicyDisabledUpdateIsNotDeferred) {
  configurator()->GetPrefService()->SetBoolean(prefs::kComponentUpdatesEnabled,
                                               false);
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  EXPECT_CALL(update_client(), Update).Times(0);

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Minutes(1));
}

// Unregistering a component drops any pending deferral for it, including when
// unregistration is deferred because an update is still in progress.
TEST_F(ComponentUpdaterMeteredTest,
       UnregisteringComponentClearsPendingDeferral) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  EXPECT_CALL(update_client(), IsUpdating(kComponent1))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(update_client(), IsUpdating(kComponent2))
      .WillRepeatedly(Return(true));
  EXPECT_CALL(update_client(), Update).Times(0);

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));
  EXPECT_TRUE(component_updater().UnregisterComponent(kComponent1));
  EXPECT_TRUE(component_updater().UnregisterComponent(kComponent2));

  // A late refusal event for a component pending unregistration must not
  // re-defer it either.
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Minutes(1));
}

// A downloading component whose unregistration is pending is cancelled with
// `kDeletePartialDownload` (not `kKeepPartialDownload`) and is not deferred
// when the connection becomes metered.
TEST_F(ComponentUpdaterMeteredTest,
       MeteredConnectionDeletesPartialDownloadForPendingUnregistration) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  SetUpdateState(kComponent1, ComponentState::kDownloading);
  SetUpdateState(kComponent2, ComponentState::kDownloading);

  EXPECT_CALL(update_client(), IsUpdating(kComponent2)).WillOnce(Return(true));
  EXPECT_TRUE(component_updater().UnregisterComponent(kComponent2));

  base::RunLoop cancel_loop;
  int cancel_count = 0;
  auto on_cancel = [&cancel_loop, &cancel_count](const std::string&,
                                                 CancelMode) {
    if (++cancel_count == 2) {
      cancel_loop.Quit();
    }
    return true;
  };
  EXPECT_CALL(update_client(),
              Cancel(kComponent1, CancelMode::kKeepPartialDownload))
      .WillOnce(on_cancel);
  EXPECT_CALL(update_client(),
              Cancel(kComponent2, CancelMode::kDeletePartialDownload))
      .WillOnce(on_cancel);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cancel_loop.Run();

  // Only `kComponent1` was deferred and resumes when unmetered.
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .Times(1);
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Seconds(5));
}

// Resuming several deferred components batches the background updates into one
// call while sending foreground updates individually.
TEST_F(ComponentUpdaterMeteredTest,
       UnmeteredConnectionBatchesBackgroundAndSeparatesForegroundUpdates) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent3, /*allow_updates_on_metered_connection=*/false)));

  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent1, _))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent2, _))
      .WillRepeatedly(Return(false));
  SetUpdateState(kComponent3, ComponentState::kDownloading);

  base::RunLoop cancel_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent3), _, _, /*is_foreground=*/true, _))
      .WillOnce(Return());
  EXPECT_CALL(update_client(),
              Cancel(kComponent3, CancelMode::kKeepPartialDownload))
      .WillOnce([&cancel_loop](const std::string&, CancelMode) {
        cancel_loop.Quit();
        return true;
      });

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), kComponent3,
                  OnDemandUpdater::Priority::FOREGROUND);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cancel_loop.Run();

  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));

  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent3), _, _, /*is_foreground=*/true, _))
      .Times(1);
  EXPECT_CALL(update_client(),
              Update(UnorderedElementsAre(kComponent1, kComponent2), _, _,
                     /*is_foreground=*/false, _))
      .Times(1);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Seconds(5));
}

// An update refusal event that arrives after the connection has already turned
// unmetered still starts the resumption timer.
TEST_F(ComponentUpdaterMeteredTest,
       LateRefusalAfterUnmeteredNotificationStillResumes) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));

  // The connection is already unmetered when the refusal event from the earlier
  // metered update check is delivered.
  configurator()->SetIsNetworkConnectionMetered(false);

  base::RunLoop resume_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce(
          [&resume_loop](const std::vector<std::string>&,
                         UpdateClient::CrxDataCallback,
                         UpdateClient::CrxStateChangeCallback, bool,
                         update_client::Callback) { resume_loop.Quit(); });

  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  resume_loop.Run();
}

// Deferred background updates wait for pending per-app purges and skip any
// components unregistered while waiting.
TEST_F(ComponentUpdaterMeteredTest,
       ResumeDeferredBackgroundUpdateWaitsForPurgeAndFiltersUnregistered) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const ComponentRegistration reg2 = MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false);
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(reg2));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent3, /*allow_updates_on_metered_connection=*/false)));

  SetUpdateState(kComponent1, ComponentState::kDownloading);
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent2, _))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent3, _))
      .WillRepeatedly(Return(false));

  update_client::Callback foreground_callback;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent1), _, _, /*is_foreground=*/true, _))
      .WillOnce([&foreground_callback](const std::vector<std::string>&,
                                       UpdateClient::CrxDataCallback,
                                       UpdateClient::CrxStateChangeCallback,
                                       bool, update_client::Callback callback) {
        foreground_callback = std::move(callback);
      });
  EXPECT_CALL(update_client(),
              Cancel(kComponent1, CancelMode::kKeepPartialDownload))
      .WillOnce([&foreground_callback](const std::string&, CancelMode) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(std::move(foreground_callback),
                                      update_client::Error::NONE));
        return true;
      });

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), kComponent1,
                  OnDemandUpdater::Priority::FOREGROUND);
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  tester.Wait();

  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent3));

  const base::FilePath app_dir_2 =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), kComponent2);
  bool background_waited = false;
  base::RunLoop resume_loop;
  EXPECT_CALL(update_client(), IsUpdating(kComponent2)).WillOnce(Return(false));
  EXPECT_CALL(update_client(), IsUpdating(kComponent3)).WillOnce(Return(false));
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent1), _, _, /*is_foreground=*/true, _))
      .WillOnce([this, &app_dir_2, &reg2, &background_waited](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        // Trigger a purge for `kComponent2` just before `ResumeDeferredUpdates`
        // queues the background batch, and unregister `kComponent3`
        // asynchronously while the batch waits on the purge barrier.
        const base::FilePath part_file_2 = app_dir_2.AppendASCII("hash").Append(
            update_client::kPartialPayloadFileName);
        ASSERT_TRUE(base::CreateDirectory(part_file_2.DirName()));
        ASSERT_TRUE(base::WriteFile(part_file_2, "partial"));
        EXPECT_TRUE(component_updater().UnregisterComponent(kComponent2));
        ASSERT_TRUE(component_updater().RegisterComponent(reg2));
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](ComponentUpdateService* service, bool* waited_flag) {
                  *waited_flag = true;
                  EXPECT_TRUE(service->UnregisterComponent(kComponent3));
                },
                &component_updater(), &background_waited));
        std::move(callback).Run(update_client::Error::NONE);
      });
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent2), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&app_dir_2, &background_waited, &resume_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_TRUE(background_waited);
        EXPECT_FALSE(base::PathExists(app_dir_2));
        std::move(callback).Run(update_client::Error::NONE);
        resume_loop.Quit();
      });

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  resume_loop.Run();
}

TEST_F(ComponentUpdaterTest, UnregisterComponentPurgesPartialDownloads) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string other_id = "jebgalgnebhfojomionfpkfelancnnkf";
  const base::FilePath part_file =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)
          .AppendASCII("hash")
          .Append(update_client::kPartialPayloadFileName);
  const base::FilePath other_part_file =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), other_id)
          .AppendASCII("hash")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::CreateDirectory(other_part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "partial"));
  ASSERT_TRUE(base::WriteFile(other_part_file, "other"));

  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer}));

  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(base::PathExists(
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)));
  EXPECT_TRUE(base::PathExists(other_part_file));
}

TEST_F(ComponentUpdaterTest,
       UnregisterComponentUninstallFalseStillPurgesPartials) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath part_file =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)
          .AppendASCII("hash")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "partial"));

  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(false));
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer}));

  EXPECT_FALSE(component_updater().UnregisterComponent(id));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(base::PathExists(
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)));
}

TEST_F(ComponentUpdaterTest, UnregisterComponentWithoutCacheDoesNotCrash) {
  configurator()->SetDownloadCacheRoot(std::nullopt);

  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // Re-registering without a download cache root posts no purge, so an
  // immediate on-demand update reaches `Update()` synchronously.
  ASSERT_TRUE(component_updater().RegisterComponent(registration));
  bool updated_sync = false;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&updated_sync](const std::vector<std::string>&,
                                UpdateClient::CrxDataCallback,
                                UpdateClient::CrxStateChangeCallback, bool,
                                update_client::Callback callback) {
        updated_sync = true;
        std::move(callback).Run(update_client::Error::NONE);
      });
  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);
  EXPECT_TRUE(updated_sync);
  tester.Wait();
}

TEST_F(ComponentUpdaterTest,
       UnregisterComponentDeferredWhileUpdatingPurgesOnComplete) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath part_file =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)
          .AppendASCII("hash")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "partial"));

  EXPECT_CALL(scheduler(), Schedule(_, _, _));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer}));

  // While `id` is updating, `UnregisterComponent()` defers the uninstall and
  // keeps the partial downloads.
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(true));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::PathExists(part_file));

  // Once the update finishes, the deferred unregistration uninstalls and
  // purges the partial downloads.
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  TriggerUpdateComplete(id);
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(base::PathExists(
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)));
}

TEST_F(ComponentUpdaterTest,
       UnregisterAndReregisterSequencesPurgeBeforeUpdate) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath app_dir =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id);
  const base::FilePath part_file = app_dir.AppendASCII("hash").Append(
      update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "partial"));

  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  // Register again right after unregistering, while the purge posted by
  // `UnregisterComponent()` may still be pending.
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  bool on_demand_returned = false;
  base::RunLoop update_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&app_dir, &on_demand_returned, &update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_TRUE(on_demand_returned);
        EXPECT_FALSE(base::PathExists(app_dir));
        std::move(callback).Run(update_client::Error::NONE);
        update_loop.Quit();
      });

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);
  on_demand_returned = true;
  update_loop.Run();
  tester.Wait();

  // The purge reply ran on this sequence before the barrier reply entered
  // `Update()`, so the pending purge count is already 0 and the next
  // on-demand update reaches `Update()` synchronously.
  bool second_updated_sync = false;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&second_updated_sync](const std::vector<std::string>&,
                                       UpdateClient::CrxDataCallback,
                                       UpdateClient::CrxStateChangeCallback,
                                       bool, update_client::Callback callback) {
        second_updated_sync = true;
        std::move(callback).Run(update_client::Error::NONE);
      });
  OnDemandTester second_tester;
  second_tester.OnDemand(&component_updater(), id,
                         OnDemandUpdater::Priority::FOREGROUND);
  EXPECT_TRUE(second_updated_sync);
  second_tester.Wait();
}

TEST_F(ComponentUpdaterTest, OnDemandUpdateForOtherComponentNotBlockedByPurge) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const std::string other_id = "jebgalgnebhfojomionfpkfelancnnkf";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = installer}));
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = other_id,
       .public_key_hash = base::ToVector(update_client::jebg_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));

  EXPECT_TRUE(component_updater().UnregisterComponent(id));

  bool updated_sync = false;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(other_id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&updated_sync](const std::vector<std::string>&,
                                UpdateClient::CrxDataCallback,
                                UpdateClient::CrxStateChangeCallback, bool,
                                update_client::Callback callback) {
        updated_sync = true;
        std::move(callback).Run(update_client::Error::NONE);
      });
  OnDemandTester tester;
  tester.OnDemand(&component_updater(), other_id,
                  OnDemandUpdater::Priority::FOREGROUND);
  EXPECT_TRUE(updated_sync);
  tester.Wait();
  base::ThreadPoolInstance::Get()->FlushForTesting();
}

TEST_F(ComponentUpdaterTest,
       OnDemandUpdateUnregisteredWhileWaitingForPurgeReturnsInvalidArgument) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).Times(2).WillRepeatedly(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), IsUpdating(id))
      .Times(2)
      .WillRepeatedly(Return(false));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), Update).Times(0);
  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  tester.Wait();
  EXPECT_EQ(tester.error(), update_client::Error::INVALID_ARGUMENT);
}

TEST_F(ComponentUpdaterTest, OnDemandUpdateAfterStopReturnsCanceled) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop()).Times(2);
  EXPECT_CALL(scheduler(), Stop()).Times(2);
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));

  component_updater().Stop();
  EXPECT_CALL(update_client(), Update).Times(0);
  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);
  tester.Wait();
  EXPECT_EQ(tester.error(), update_client::Error::UPDATE_CANCELED);
}

TEST_F(ComponentUpdaterTest, OnDemandUpdateStoppedWhileWaitingReturnsCanceled) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(update_client(), Stop()).Times(2);
  EXPECT_CALL(scheduler(), Stop()).Times(2);
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), Update).Times(0);
  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);
  component_updater().Stop();
  tester.Wait();
  EXPECT_EQ(tester.error(), update_client::Error::UPDATE_CANCELED);
}

TEST_F(ComponentUpdaterTest, MaybeThrottleAfterStopUnblocksImmediately) {
  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop()).Times(2);
  EXPECT_CALL(scheduler(), Stop()).Times(2);
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));

  component_updater().Stop();
  EXPECT_CALL(update_client(), Update).Times(0);
  bool unblocked = false;
  component_updater().MaybeThrottle(
      id, base::BindOnce([](bool* flag) { *flag = true; }, &unblocked));
  EXPECT_TRUE(unblocked);
}

TEST_F(ComponentUpdaterTest,
       MaybeThrottleUnregisteredWhileWaitingForPurgeUnblocks) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).Times(2).WillRepeatedly(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), IsUpdating(id))
      .Times(2)
      .WillRepeatedly(Return(false));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), Update).Times(0);
  base::RunLoop unblocked_loop;
  component_updater().MaybeThrottle(id, unblocked_loop.QuitClosure());
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  unblocked_loop.Run();
}

TEST_F(ComponentUpdaterTest, MaybeThrottleStoppedWhileWaitingForPurgeUnblocks) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(2)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  EXPECT_CALL(update_client(), Stop()).Times(2);
  EXPECT_CALL(scheduler(), Stop()).Times(2);
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).WillOnce(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), Update).Times(0);
  base::RunLoop unblocked_loop;
  component_updater().MaybeThrottle(id, unblocked_loop.QuitClosure());
  component_updater().Stop();
  unblocked_loop.Run();
}

TEST_F(ComponentUpdaterTest, OnDemandUpdateWaitsForPurgeQueuedWhileWaiting) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath app_dir =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id);
  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .Times(3)
      .WillRepeatedly(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  auto installer = base::MakeRefCounted<MockInstaller>();
  EXPECT_CALL(*installer, Uninstall()).Times(2).WillRepeatedly(Return(true));
  const ComponentRegistration registration = {
      .app_id = id,
      .public_key_hash = base::ToVector(update_client::abag_hash),
      .version = base::Version("1.0"),
      .installer = installer};
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  EXPECT_CALL(update_client(), IsUpdating(id))
      .Times(2)
      .WillRepeatedly(Return(false));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));

  bool past_first_barrier = false;
  base::RunLoop update_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&app_dir, &past_first_barrier, &update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_TRUE(past_first_barrier);
        EXPECT_FALSE(base::PathExists(app_dir));
        std::move(callback).Run(update_client::Error::NONE);
        update_loop.Quit();
      });

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), id,
                  OnDemandUpdater::Priority::FOREGROUND);

  // Finish Purge #1 and Barrier #1 on the worker sequence while their replies
  // are still pending on the main sequence, then queue Purge #2 before the
  // first barrier reply runs.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  const base::FilePath part_file = app_dir.AppendASCII("hash").Append(
      update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "partial"));
  EXPECT_TRUE(component_updater().UnregisterComponent(id));
  ASSERT_TRUE(component_updater().RegisterComponent(registration));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce([](bool* flag) { *flag = true; }, &past_first_barrier));

  update_loop.Run();
  tester.Wait();
}

TEST_F(ComponentUpdaterTest, CheckForUpdatesCleansExpiredPartialDownloads) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath expired_part =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), "expired")
          .AppendASCII("h1")
          .Append(update_client::kPartialPayloadFileName);
  const base::FilePath fresh_part =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), id)
          .AppendASCII("h2")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(expired_part.DirName()));
  ASSERT_TRUE(base::CreateDirectory(fresh_part.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_part, "expired"));
  ASSERT_TRUE(base::WriteFile(fresh_part, "fresh"));

  // `TaskEnvironment(MOCK_TIME)` starts `base::Time::Now()` at Unix epoch plus
  // host uptime, which can be less than `kPartialDownloadTtl` on freshly booted
  // bots. Advance mock time past `kPartialDownloadTtl` so `expired_time` is
  // always after the Unix epoch, and explicitly touch both files against mock
  // time.
  task_environment().AdvanceClock(update_client::kPartialDownloadTtl +
                                  base::Days(1));
  const base::Time now = base::Time::Now();
  const base::Time expired_time =
      now - update_client::kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_part, expired_time, expired_time));
  ASSERT_TRUE(base::TouchFile(fresh_part, now, now));

  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));
  ASSERT_TRUE(user_task);

  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(false));
  base::RunLoop update_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/false, _))
      .WillOnce([&expired_part, &fresh_part, &update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_FALSE(base::PathExists(expired_part));
        EXPECT_TRUE(base::PathExists(fresh_part));
        std::move(callback).Run(update_client::Error::NONE);
        update_loop.Quit();
      });

  user_task.Run();
  update_loop.Run();
}

TEST_F(ComponentUpdaterTest, CheckForUpdatesSkipsStaleCleanupWhileUpdating) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath expired_part =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), "expired")
          .AppendASCII("h1")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(expired_part.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_part, "expired"));

  task_environment().AdvanceClock(update_client::kPartialDownloadTtl +
                                  base::Days(1));
  const base::Time expired_time =
      base::Time::Now() - update_client::kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_part, expired_time, expired_time));

  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));
  ASSERT_TRUE(user_task);

  EXPECT_CALL(update_client(), IsUpdating(id)).WillOnce(Return(true));
  base::RunLoop update_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/false, _))
      .WillOnce([&expired_part, &update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_TRUE(base::PathExists(expired_part));
        std::move(callback).Run(update_client::Error::NONE);
        update_loop.Quit();
      });

  user_task.Run();
  update_loop.Run();
}

TEST_F(ComponentUpdaterTest, CheckForUpdatesAfterStopSkipsStaleCleanup) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath expired_part =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), "expired")
          .AppendASCII("h1")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(expired_part.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_part, "expired"));

  task_environment().AdvanceClock(update_client::kPartialDownloadTtl +
                                  base::Days(1));
  const base::Time expired_time =
      base::Time::Now() - update_client::kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_part, expired_time, expired_time));

  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop()).Times(2);
  EXPECT_CALL(scheduler(), Stop()).Times(2);
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));
  ASSERT_TRUE(user_task);

  component_updater().Stop();
  base::RunLoop update_loop;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/false, _))
      .WillOnce([&expired_part, &update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_TRUE(base::PathExists(expired_part));
        std::move(callback).Run(update_client::Error::NONE);
        update_loop.Quit();
      });

  user_task.Run();
  update_loop.Run();
}

TEST_F(ComponentUpdaterTest, OnDemandUpdateWaitsForStaleCleanup) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  configurator()->SetDownloadCacheRoot(cache_dir.GetPath());

  const std::string id = "abagagagagagagagagagagagagagagag";
  const base::FilePath expired_part =
      update_client::GetPartialDownloadAppDir(cache_dir.GetPath(), "expired")
          .AppendASCII("h1")
          .Append(update_client::kPartialPayloadFileName);
  ASSERT_TRUE(base::CreateDirectory(expired_part.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_part, "expired"));

  task_environment().AdvanceClock(update_client::kPartialDownloadTtl +
                                  base::Days(1));
  const base::Time expired_time =
      base::Time::Now() - update_client::kPartialDownloadTtl - base::Hours(1);
  ASSERT_TRUE(base::TouchFile(expired_part, expired_time, expired_time));

  UpdateScheduler::UserTask user_task;
  EXPECT_CALL(scheduler(), Schedule(_, _, _))
      .WillOnce(::testing::SaveArg<2>(&user_task));
  EXPECT_CALL(update_client(), Stop());
  EXPECT_CALL(scheduler(), Stop());
  ASSERT_TRUE(component_updater().RegisterComponent(
      {.app_id = id,
       .public_key_hash = base::ToVector(update_client::abag_hash),
       .version = base::Version("1.0"),
       .installer = base::MakeRefCounted<MockInstaller>()}));
  ASSERT_TRUE(user_task);

  OnDemandTester tester;
  bool on_demand_returned = false;
  EXPECT_CALL(update_client(), IsUpdating(id))
      .WillOnce([this, &tester, &id, &on_demand_returned]() {
        // Post the on-demand request so it executes right after stale cleanup
        // is posted and `partial_cleanup_in_progress_` becomes true.
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                [](ComponentUpdateService* service, OnDemandTester* out_tester,
                   const std::string& app_id, bool* returned_flag) {
                  out_tester->OnDemand(service, app_id,
                                       OnDemandUpdater::Priority::FOREGROUND);
                  *returned_flag = true;
                },
                &component_updater(), &tester, id, &on_demand_returned));
        return false;
      });

  base::RunLoop run_loop;
  int completed_updates = 0;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/false, _))
      .WillOnce([&expired_part, &completed_updates, &run_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback callback) {
        EXPECT_FALSE(base::PathExists(expired_part));
        std::move(callback).Run(update_client::Error::NONE);
        if (++completed_updates == 2) {
          run_loop.Quit();
        }
      });
  EXPECT_CALL(update_client(),
              Update(ElementsAre(id), _, _, /*is_foreground=*/true, _))
      .WillOnce([&expired_part, &on_demand_returned, &completed_updates,
                 &run_loop](const std::vector<std::string>&,
                            UpdateClient::CrxDataCallback,
                            UpdateClient::CrxStateChangeCallback, bool,
                            update_client::Callback callback) {
        EXPECT_TRUE(on_demand_returned);
        EXPECT_FALSE(base::PathExists(expired_part));
        std::move(callback).Run(update_client::Error::NONE);
        if (++completed_updates == 2) {
          run_loop.Quit();
        }
      });

  user_task.Run();
  run_loop.Run();
  tester.Wait();
  EXPECT_EQ(tester.error(), update_client::Error::NONE);
}

// A component that finishes updating before the resumption timer fires is
// removed from the deferred set.
TEST_F(ComponentUpdaterMeteredTest, CompletedUpdateClearsPendingDeferral) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  EXPECT_CALL(update_client(), Update).Times(0);

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  crx_update_service().OnEvent({.state = ComponentState::kUpdated,
                                .id = kComponent1,
                                .next_version = base::Version("1.0")});

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Minutes(1));
}

// A connection that becomes metered again before the deferred updates resume
// stops the resumption timer and keeps them deferred until the next unmetered
// transition.
TEST_F(ComponentUpdaterMeteredTest,
       MeteredConnectionAgainKeepsUpdatesDeferred) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  // The update client is not updating the component when the connection
  // becomes metered again.
  base::RunLoop metered_loop;
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent1, _))
      .WillOnce([&metered_loop](const std::string&, CrxUpdateItem*) {
        metered_loop.Quit();
        return false;
      });

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  // Start the 5s resumption timer, then switch back to metered after 2s.
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Seconds(2));
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  metered_loop.Run();

  // Switch back to unmetered at t = 4s. Because the first timer was stopped at
  // t = 2s, nothing resumes at t = 5s (1s later); the update resumes at t = 9s
  // (5s after the second unmetered notification).
  task_environment().FastForwardBy(base::Seconds(2));
  bool resumed = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&resumed](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resumed = true; });

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(resumed);

  task_environment().FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(resumed);
}

// A background deferral does not downgrade an already-deferred foreground
// update.
TEST_F(ComponentUpdaterMeteredTest, DeferredForegroundUpdateStaysForeground) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  SetUpdateState(kComponent1, ComponentState::kDownloading);

  update_client::Callback update_callback;
  base::RunLoop resume_loop;
  {
    InSequence seq;
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce([&update_callback](const std::vector<std::string>&,
                                     UpdateClient::CrxDataCallback,
                                     UpdateClient::CrxStateChangeCallback, bool,
                                     update_client::Callback callback) {
          update_callback = std::move(callback);
        });
    EXPECT_CALL(update_client(),
                Cancel(kComponent1, CancelMode::kKeepPartialDownload))
        .WillOnce([&update_callback](const std::string&, CancelMode) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(update_callback),
                                        update_client::Error::NONE));
          return true;
        });
    EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                        /*is_foreground=*/true, _))
        .WillOnce(
            [&resume_loop](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resume_loop.Quit(); });
  }

  OnDemandTester tester;
  tester.OnDemand(&component_updater(), kComponent1,
                  OnDemandUpdater::Priority::FOREGROUND);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  tester.Wait();

  // A subsequent background `UPDATE_DISABLED` event for the same component
  // must not downgrade its deferred priority from FOREGROUND to BACKGROUND.
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  resume_loop.Run();
}

// Consecutive non-metered notifications (e.g. UNKNOWN followed by UNMETERED)
// do not restart the 5-second resumption timer.
TEST_F(ComponentUpdaterMeteredTest,
       SecondNonMeteredNotificationDoesNotRestartTimer) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));

  bool resumed = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&resumed](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resumed = true; });

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  // Transitioning to UNKNOWN starts the 5s timer; a follow-up UNMETERED
  // notification 3s later must not push resumption past t = 5s.
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNKNOWN);
  task_environment().FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(resumed);

  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(resumed);
}

// Disconnecting from a metered hotspot into an offline state (which reports
// `CONNECTION_COST_UNMETERED`) does not run `ResumeDeferredUpdates()` while
// offline, and connecting to an unmetered Wi-Fi network later resumes the
// deferred updates via `OnNetworkChanged()`.
TEST_F(ComponentUpdaterMeteredTest,
       HotspotToOfflineToWifiResumesDeferredUpdates) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  // Going offline reports `CONNECTION_COST_UNMETERED`, but must not resume
  // deferred updates while `IsOffline()` is true.
  bool resumed = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&resumed](const std::vector<std::string>&,
                           UpdateClient::CrxDataCallback,
                           UpdateClient::CrxStateChangeCallback, bool,
                           update_client::Callback) { resumed = true; });

  SetConnectionType(net::NetworkChangeNotifier::CONNECTION_NONE);
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  task_environment().FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(resumed);

  // Connecting to an unmetered Wi-Fi network fires `OnNetworkChanged` (without
  // necessarily firing `OnConnectionCostChanged` again) and resumes the
  // deferred update after the 5-second delay.
  SetConnectionType(net::NetworkChangeNotifier::CONNECTION_WIFI);
  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(resumed);
}

// An explicit `OnDemandUpdate()` while online and unmetered clears a pending
// deferral of equal or lower priority so the 5-second timer does not queue a
// duplicate update, while preserving a foreground deferral if only a background
// on-demand update is requested.
TEST_F(ComponentUpdaterMeteredTest,
       OnDemandUpdateWhileUnmeteredClearsPendingDeferral) {
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  SetUpdateState(kComponent2, ComponentState::kDownloading);

  base::RunLoop cancel_loop;
  update_client::Callback k2_callback;
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent2), _, _, /*is_foreground=*/true, _))
      .WillOnce([&k2_callback](const std::vector<std::string>&,
                               UpdateClient::CrxDataCallback,
                               UpdateClient::CrxStateChangeCallback, bool,
                               update_client::Callback callback) {
        k2_callback = std::move(callback);
      });
  EXPECT_CALL(update_client(),
              Cancel(kComponent2, CancelMode::kKeepPartialDownload))
      .WillOnce([&k2_callback, &cancel_loop](const std::string&, CancelMode) {
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(k2_callback), update_client::Error::NONE));
        cancel_loop.Quit();
        return true;
      });
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent1, _))
      .WillRepeatedly(Return(false));

  OnDemandTester fg_tester;
  fg_tester.OnDemand(&component_updater(), kComponent2,
                     OnDemandUpdater::Priority::FOREGROUND);

  // Defer `kComponent1` as BACKGROUND and `kComponent2` as FOREGROUND.
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  cancel_loop.Run();
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  // Switch to unmetered, starting the 5-second resumption timer.
  SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);

  // Before the 5-second timer fires:
  // 1. A FOREGROUND `OnDemandUpdate` for `kComponent1` clears its BACKGROUND
  //    deferral, so `kComponent1` is updated only once (now) and not a second
  //    time at t = 5s.
  // 2. A BACKGROUND `OnDemandUpdate` for `kComponent2` does NOT clear its
  //    FOREGROUND deferral, so `kComponent2` still resumes as FOREGROUND at
  //    t = 5s.
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent1), _, _, /*is_foreground=*/true, _))
      .Times(1);
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .Times(0);
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent2), _, _,
                                      /*is_foreground=*/false, _))
      .Times(1);
  EXPECT_CALL(update_client(),
              Update(ElementsAre(kComponent2), _, _, /*is_foreground=*/true, _))
      .Times(1);

  OnDemandTester k1_fg_tester;
  k1_fg_tester.OnDemand(&component_updater(), kComponent1,
                        OnDemandUpdater::Priority::FOREGROUND);
  OnDemandTester k2_bg_tester;
  k2_bg_tester.OnDemand(&component_updater(), kComponent2,
                        OnDemandUpdater::Priority::BACKGROUND);

  task_environment().FastForwardBy(base::Seconds(5));
}

TEST_F(ComponentUpdaterMeteredTest, MeteredDeferralReasonHistograms) {
  base::HistogramTester histograms;
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent3, /*allow_updates_on_metered_connection=*/false)));

  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent1, _))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent2, _))
      .WillRepeatedly(Return(false));
  SetUpdateState(kComponent3, ComponentState::kDownloading);

  base::RunLoop cancel_loop;
  EXPECT_CALL(update_client(),
              Cancel(kComponent3, CancelMode::kKeepPartialDownload))
      .WillOnce([&cancel_loop](const std::string&, CancelMode) {
        cancel_loop.Quit();
        return true;
      });
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/true, _))
      .WillOnce(Return());

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(
      kComponent2, /*allow_updates_on_metered_connection=*/false,
      ComponentState::kUpdating));

  // Upgrading a deferred component to foreground priority does not double-count
  // `DeferralReason`.
  OnDemandTester fg_tester;
  fg_tester.OnDemand(&component_updater(), kComponent1,
                     OnDemandUpdater::Priority::FOREGROUND);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));

  SetConnectionCost(ConnectionCost::CONNECTION_COST_METERED);
  cancel_loop.Run();

  histograms.ExpectBucketCount("ComponentUpdater.MeteredUpdate.DeferralReason",
                               MeteredUpdateDeferralReason::kRefusedAtStart, 1);
  histograms.ExpectBucketCount(
      "ComponentUpdater.MeteredUpdate.DeferralReason",
      MeteredUpdateDeferralReason::kCancelledMidDownload, 1);
  histograms.ExpectBucketCount(
      "ComponentUpdater.MeteredUpdate.DeferralReason",
      MeteredUpdateDeferralReason::kRefusedAtDownloadGate, 1);
  histograms.ExpectTotalCount("ComponentUpdater.MeteredUpdate.DeferralReason",
                              3);
}

// Verifies `ComponentUpdater.MeteredUpdate.Resolution` across all terminal
// outcomes, plus re-deferral, stale-callback suppression, and repeated
// `Stop()` calls.
TEST_F(ComponentUpdaterMeteredTest, MeteredResolutionHistograms) {
  base::HistogramTester histograms;
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent2, /*allow_updates_on_metered_connection=*/false)));
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent3, /*allow_updates_on_metered_connection=*/false)));

  EXPECT_CALL(update_client(), IsUpdating(kComponent1))
      .WillRepeatedly(Return(false));

  // Defer three components, then unregister `kComponent1` while deferred.
  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent3));
  EXPECT_TRUE(component_updater().UnregisterComponent(kComponent1));

  // Re-register `kComponent1` for task-level failure coverage later.
  ASSERT_TRUE(component_updater().RegisterComponent(MakeRegistration(
      kComponent1, /*allow_updates_on_metered_connection=*/false)));

  // Resume `kComponent2` and `kComponent3`; re-defer `kComponent2` mid-download
  // (must not emit `kResumedAndFailed`) and succeed `kComponent3`.
  update_client::Callback bg_callback1;
  UpdateClient::CrxStateChangeCallback bg_state_callback1;
  base::RunLoop resume_loop1;
  EXPECT_CALL(update_client(),
              Update(UnorderedElementsAre(kComponent2, kComponent3), _, _,
                     /*is_foreground=*/false, _))
      .WillOnce([&bg_callback1, &bg_state_callback1, &resume_loop1](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback state_change_callback,
                    bool, update_client::Callback callback) {
        bg_state_callback1 = std::move(state_change_callback);
        bg_callback1 = std::move(callback);
        resume_loop1.Quit();
      });
  SetConnectionCost(ConnectionCost::CONNECTION_COST_UNMETERED);
  resume_loop1.Run();

  SetUpdateState(kComponent2, ComponentState::kDownloading);
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent3, _))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(update_client(), GetCrxUpdateState(kComponent1, _))
      .WillRepeatedly(Return(false));
  base::RunLoop cancel_loop;
  EXPECT_CALL(update_client(),
              Cancel(kComponent2, CancelMode::kKeepPartialDownload))
      .WillOnce([&cancel_loop](const std::string&, CancelMode) {
        cancel_loop.Quit();
        return true;
      });
  SetConnectionCost(ConnectionCost::CONNECTION_COST_METERED);
  cancel_loop.Run();

  crx_update_service().OnEvent(
      {.state = ComponentState::kUpdated, .id = kComponent3});
  // `kComponent2`'s stale task callback is suppressed because `kComponent2` was
  // re-deferred; `kComponent3` already succeeded.
  if (bg_state_callback1) {
    bg_state_callback1.Run(
        {.state = ComponentState::kUpdateError,
         .id = kComponent2,
         .error_category = update_client::ErrorCategory::kService,
         .error_code =
             std::to_underlying(update_client::ServiceError::CANCELLED)});
  }
  std::move(bg_callback1).Run(update_client::Error::INVALID_ARGUMENT);

  // Resume `kComponent2`; deliver a stale `CANCELLED` event from an earlier
  // task (must not emit `kResumedAndFailed`), then fail via the active task's
  // state-change callback before completing with `Error::NONE`.
  base::RunLoop resume_loop2;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent2), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&bg_state_callback1, &resume_loop2](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback state_change_callback,
                    bool, update_client::Callback callback) {
        const CrxUpdateItem stale_cancelled = {
            .state = ComponentState::kUpdateError,
            .id = kComponent2,
            .error_category = update_client::ErrorCategory::kService,
            .error_code =
                std::to_underlying(update_client::ServiceError::CANCELLED),
        };
        // Neither a superseded task's callback nor the global observer's
        // generic `kUpdateError` should misattribute to the active attempt.
        if (bg_state_callback1) {
          bg_state_callback1.Run(stale_cancelled);
        }
        state_change_callback.Run(
            {.state = ComponentState::kUpdateError, .id = kComponent2});
        std::move(callback).Run(update_client::Error::NONE);
        resume_loop2.Quit();
      });
  SetConnectionCost(ConnectionCost::CONNECTION_COST_UNMETERED);
  resume_loop2.Run();

  // Defer and resume `kComponent1`, failing via the task completion callback,
  // and leave `kComponent2` deferred across shutdown (`Stop()` twice).
  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent1));
  base::RunLoop resume_loop3;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponent1), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&resume_loop3](const std::vector<std::string>&,
                                UpdateClient::CrxDataCallback,
                                UpdateClient::CrxStateChangeCallback, bool,
                                update_client::Callback callback) {
        std::move(callback).Run(update_client::Error::INVALID_ARGUMENT);
        resume_loop3.Quit();
      });
  SetConnectionCost(ConnectionCost::CONNECTION_COST_UNMETERED);
  resume_loop3.Run();

  configurator()->SetIsNetworkConnectionMetered(true);
  crx_update_service().OnEvent(MakeUpdateDisabledItem(kComponent2));
  EXPECT_CALL(update_client(), Stop()).Times(2).RetiresOnSaturation();
  EXPECT_CALL(scheduler(), Stop()).Times(2).RetiresOnSaturation();
  component_updater().Stop();
  component_updater().Stop();

  histograms.ExpectBucketCount("ComponentUpdater.MeteredUpdate.Resolution",
                               MeteredUpdateResolution::kResumedAndSucceeded,
                               1);
  histograms.ExpectBucketCount("ComponentUpdater.MeteredUpdate.Resolution",
                               MeteredUpdateResolution::kResumedAndFailed, 2);
  histograms.ExpectBucketCount("ComponentUpdater.MeteredUpdate.Resolution",
                               MeteredUpdateResolution::kCancelledByUnregister,
                               1);
  histograms.ExpectBucketCount("ComponentUpdater.MeteredUpdate.Resolution",
                               MeteredUpdateResolution::kStoppedAtShutdown, 1);
  histograms.ExpectTotalCount("ComponentUpdater.MeteredUpdate.Resolution", 5);
}

namespace {

class ComponentUpdaterPageLoadDeferralTest : public ComponentUpdaterTest {
 protected:
  static constexpr char kComponentId[] = "jebgalgnebhfojomionfpkfelancnnkf";
  static constexpr char kSecondComponentId[] =
      "abagagagagagagagagagagagagagagag";

  // testing::Test:
  void SetUp() override {
    EXPECT_CALL(scheduler(), Schedule(_, _, _))
        .WillOnce([this](base::TimeDelta, base::TimeDelta,
                         const UpdateScheduler::UserTask& user_task) {
          scheduled_task_ = user_task;
        });
    EXPECT_CALL(update_client(), Stop()).Times(AnyNumber());
    EXPECT_CALL(scheduler(), Stop()).Times(AnyNumber());
  }

  void RegisterTestComponent() {
    RegisterTestComponent(kComponentId,
                          base::ToVector(update_client::jebg_hash));
  }

  void RegisterTestComponent(const std::string& id,
                             std::vector<uint8_t> public_key_hash) {
    auto installer = base::MakeRefCounted<MockInstaller>();
    ON_CALL(*installer, Uninstall()).WillByDefault(Return(true));
    ASSERT_TRUE(component_updater().RegisterComponent(
        {.app_id = id,
         .public_key_hash = std::move(public_key_hash),
         .version = base::Version("0.9"),
         .installer = std::move(installer),
         .requires_network_encryption = false,
         .supports_group_policy_enable_component_updates = true}));
  }

  UpdateScheduler::UserTask scheduled_task_;
};

TEST_F(ComponentUpdaterPageLoadDeferralTest, DoesNothingWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&run_loop](const std::vector<std::string>&,
                            UpdateClient::CrxDataCallback,
                            UpdateClient::CrxStateChangeCallback, bool,
                            update_client::Callback) { run_loop.Quit(); });

  task_environment().FastForwardBy(base::Seconds(10));
  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  run_loop.Run();

  EXPECT_EQ(base::TimeTicks::Now(), start);
  ht.ExpectUniqueSample("ComponentUpdater.Calls", 1, 1);
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 10000, 1);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Outcome", 0);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Duration", 0);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest, ResumesWhenPageLoadFinishes) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop first_update_loop;
  base::RunLoop second_update_loop;
  int update_calls = 0;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&update_calls, &first_update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback) {
        ++update_calls;
        first_update_loop.Quit();
      })
      .WillOnce([&update_calls, &second_update_loop](
                    const std::vector<std::string>&,
                    UpdateClient::CrxDataCallback,
                    UpdateClient::CrxStateChangeCallback, bool,
                    update_client::Callback) {
        ++update_calls;
        second_update_loop.Quit();
      });

  task_environment().FastForwardBy(base::Seconds(10));
  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  task_environment().FastForwardBy(base::Seconds(2));
  // An overlapping scheduled tick must not reset the retry timer.
  scheduled_task_.Run();
  configurator()->SetIsVisiblePageLoading(false);
  task_environment().FastForwardBy(base::Seconds(2));
  EXPECT_EQ(update_calls, 0);
  task_environment().FastForwardBy(base::Seconds(1));
  first_update_loop.Run();
  const base::TimeTicks first_update_time = base::TimeTicks::Now();
  scheduled_task_.Run();
  second_update_loop.Run();

  EXPECT_EQ(first_update_time - start, base::Seconds(5));
  EXPECT_EQ(base::TimeTicks::Now(), first_update_time);
  EXPECT_EQ(update_calls, 2);
  ht.ExpectUniqueSample("ComponentUpdater.Calls", 1, 2);
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 15000, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kResumed, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 5000, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest, EnforcesMaxDurationCap) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  bool update_called = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce(
          [&update_called, &run_loop](const std::vector<std::string>&,
                                      UpdateClient::CrxDataCallback,
                                      UpdateClient::CrxStateChangeCallback,
                                      bool, update_client::Callback) {
            update_called = true;
            run_loop.Quit();
          });

  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  task_environment().FastForwardBy(base::Seconds(59));
  EXPECT_FALSE(update_called);
  task_environment().FastForwardBy(base::Seconds(1));
  run_loop.Run();

  EXPECT_TRUE(update_called);
  EXPECT_EQ(base::TimeTicks::Now() - start, base::Seconds(60));
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 60000, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kCapReached, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 60000, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest, ZeroMaxDurationDisablesDeferral) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDeferComponentUpdatesDuringPageLoad,
      {{kDeferComponentUpdatesMaxDuration.name, "0s"}});
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&run_loop](const std::vector<std::string>&,
                            UpdateClient::CrxDataCallback,
                            UpdateClient::CrxStateChangeCallback, bool,
                            update_client::Callback) { run_loop.Quit(); });

  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  run_loop.Run();

  EXPECT_EQ(base::TimeTicks::Now(), start);
  ht.ExpectTotalCount("ComponentUpdater.TimeToFirstCheck", 1);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Outcome", 0);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Duration", 0);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest,
       StopCancelsPendingAndAllowsForegroundOnDemand) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/false, _))
      .Times(0);
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/true, _))
      .WillOnce([](const std::vector<std::string>&,
                   UpdateClient::CrxDataCallback,
                   UpdateClient::CrxStateChangeCallback, bool,
                   update_client::Callback callback) {
        std::move(callback).Run(update_client::Error::NONE);
      });

  scheduled_task_.Run();
  OnDemandTester foreground_tester;
  foreground_tester.OnDemand(&component_updater(), kComponentId,
                             OnDemandUpdater::Priority::FOREGROUND);
  foreground_tester.Wait();
  task_environment().FastForwardBy(base::Seconds(2));
  component_updater().Stop();
  configurator()->SetIsVisiblePageLoading(false);
  task_environment().FastForwardBy(base::Seconds(10));

  EXPECT_EQ(foreground_tester.error(), update_client::Error::NONE);
  ht.ExpectTotalCount("ComponentUpdater.TimeToFirstCheck", 0);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kCancelled, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 2000, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest,
       CheckAfterStopDoesNotDeferOrRecordTimeToFirstCheck) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&run_loop](const std::vector<std::string>&,
                            UpdateClient::CrxDataCallback,
                            UpdateClient::CrxStateChangeCallback, bool,
                            update_client::Callback) { run_loop.Quit(); });

  component_updater().Stop();
  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  run_loop.Run();

  EXPECT_EQ(base::TimeTicks::Now(), start);
  ht.ExpectTotalCount("ComponentUpdater.TimeToFirstCheck", 0);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Outcome", 0);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Duration", 0);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest,
       UnregisterLastComponentCancelsPending) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  EXPECT_CALL(update_client(), Update(_, _, _, /*is_foreground=*/false, _))
      .Times(0);
  EXPECT_CALL(update_client(), IsUpdating(kComponentId))
      .WillOnce(Return(false));

  scheduled_task_.Run();
  task_environment().FastForwardBy(base::Seconds(3));
  const bool unregistered =
      component_updater().UnregisterComponent(kComponentId);
  configurator()->SetIsVisiblePageLoading(false);
  task_environment().FastForwardBy(base::Seconds(10));

  EXPECT_TRUE(unregistered);
  ht.ExpectTotalCount("ComponentUpdater.TimeToFirstCheck", 0);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kCancelled, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 3000, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest, ClampsRetryIntervalBelowMinimum) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDeferComponentUpdatesDuringPageLoad,
      {{kDeferComponentUpdatesRetryInterval.name, "10ms"}});
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  bool update_called = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce(
          [&update_called, &run_loop](const std::vector<std::string>&,
                                      UpdateClient::CrxDataCallback,
                                      UpdateClient::CrxStateChangeCallback,
                                      bool, update_client::Callback) {
            update_called = true;
            run_loop.Quit();
          });

  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  configurator()->SetIsVisiblePageLoading(false);
  task_environment().FastForwardBy(base::Milliseconds(99));
  EXPECT_FALSE(update_called);
  task_environment().FastForwardBy(base::Milliseconds(1));
  run_loop.Run();

  EXPECT_TRUE(update_called);
  EXPECT_EQ(base::TimeTicks::Now() - start, base::Milliseconds(100));
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 100, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kResumed, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 100, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest,
       CapFiresAtExactRemainingWhenNotMultipleOfRetryInterval) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDeferComponentUpdatesDuringPageLoad,
      {{kDeferComponentUpdatesRetryInterval.name, "5s"},
       {kDeferComponentUpdatesMaxDuration.name, "7s"}});
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent();
  base::RunLoop run_loop;
  bool update_called = false;
  EXPECT_CALL(update_client(), Update(ElementsAre(kComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce(
          [&update_called, &run_loop](const std::vector<std::string>&,
                                      UpdateClient::CrxDataCallback,
                                      UpdateClient::CrxStateChangeCallback,
                                      bool, update_client::Callback) {
            update_called = true;
            run_loop.Quit();
          });

  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_FALSE(update_called);
  task_environment().FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(update_called);
  task_environment().FastForwardBy(base::Seconds(1));
  run_loop.Run();

  EXPECT_TRUE(update_called);
  EXPECT_EQ(base::TimeTicks::Now() - start, base::Seconds(7));
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 7000, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kCapReached, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 7000, 1);
}

TEST_F(ComponentUpdaterPageLoadDeferralTest,
       UnregisterNonLastComponentKeepsDeferralAlive) {
  base::test::ScopedFeatureList feature_list(
      kDeferComponentUpdatesDuringPageLoad);
  base::HistogramTester ht;
  configurator()->SetIsVisiblePageLoading(true);
  RegisterTestComponent(kComponentId, base::ToVector(update_client::jebg_hash));
  RegisterTestComponent(kSecondComponentId,
                        base::ToVector(update_client::abag_hash));
  EXPECT_CALL(update_client(), IsUpdating(kComponentId))
      .WillOnce(Return(false));
  base::RunLoop run_loop;
  EXPECT_CALL(update_client(), Update(ElementsAre(kSecondComponentId), _, _,
                                      /*is_foreground=*/false, _))
      .WillOnce([&run_loop](const std::vector<std::string>&,
                            UpdateClient::CrxDataCallback,
                            UpdateClient::CrxStateChangeCallback, bool,
                            update_client::Callback) { run_loop.Quit(); });

  const base::TimeTicks start = base::TimeTicks::Now();
  scheduled_task_.Run();
  task_environment().FastForwardBy(base::Seconds(2));
  const bool unregistered =
      component_updater().UnregisterComponent(kComponentId);
  EXPECT_TRUE(unregistered);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Outcome", 0);
  ht.ExpectTotalCount("ComponentUpdater.PageLoadDeferral.Duration", 0);
  configurator()->SetIsVisiblePageLoading(false);
  task_environment().FastForwardBy(base::Seconds(3));
  run_loop.Run();

  EXPECT_EQ(base::TimeTicks::Now() - start, base::Seconds(5));
  ht.ExpectUniqueSample("ComponentUpdater.TimeToFirstCheck", 5000, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Outcome",
                        PageLoadDeferralOutcome::kResumed, 1);
  ht.ExpectUniqueSample("ComponentUpdater.PageLoadDeferral.Duration", 5000, 1);
}

}  // namespace

}  // namespace component_updater
