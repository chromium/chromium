// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/background_service/controller_impl.h"

#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/test/test_simple_task_runner.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "base/uuid.h"
#include "components/download/internal/background_service/client_set.h"
#include "components/download/internal/background_service/config.h"
#include "components/download/internal/background_service/entry.h"
#include "components/download/internal/background_service/entry_utils.h"
#include "components/download/internal/background_service/file_monitor.h"
#include "components/download/internal/background_service/model_impl.h"
#include "components/download/internal/background_service/navigation_monitor_impl.h"
#include "components/download/internal/background_service/scheduler/scheduler.h"
#include "components/download/internal/background_service/stats.h"
#include "components/download/internal/background_service/test/black_hole_log_sink.h"
#include "components/download/internal/background_service/test/entry_utils.h"
#include "components/download/internal/background_service/test/mock_file_monitor.h"
#include "components/download/internal/background_service/test/test_device_status_listener.h"
#include "components/download/internal/background_service/test/test_download_driver.h"
#include "components/download/internal/background_service/test/test_store.h"
#include "components/download/public/background_service/features.h"
#include "components/download/public/background_service/test/empty_client.h"
#include "components/download/public/background_service/test/empty_logger.h"
#include "components/download/public/background_service/test/mock_client.h"
#include "net/base/isolation_info.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_version.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::SaveArg;

namespace download {

namespace {

const base::FilePath::CharType kDownloadDirPath[] =
    FILE_PATH_LITERAL("/test/downloads");
constexpr char kKey[] = "k";
constexpr char kValue[] = "v";
constexpr char kInitialUrl[] = "https://initial.example/file";
constexpr char kRetryUrl[] = "https://retry.example/secret";
constexpr char kRedirectedUrl[] = "https://initial.example/redirected";
constexpr char kExampleOriginUrl[] = "https://example.com";
constexpr char kExampleFileUrl[] = "https://example.com/file";
constexpr char kAccessControlAllowOriginHeader[] =
    "Access-Control-Allow-Origin";
constexpr char kInitialMarkerHeader[] = "X-Initial";
constexpr char kContentRangeHeader[] = "Content-Range";
constexpr char kContinuationContentRange[] = "bytes 10-19/20";
constexpr char kFullRestartContentRange[] = "bytes 0-19/20";
constexpr char kRestart206Header[] = "X-Restart-206";

bool GuidInEntryList(const std::vector<Entry>& entries,
                     const std::string& guid) {
  for (const auto& entry : entries) {
    if (entry.guid == guid) {
      return true;
    }
  }
  return false;
}

DriverEntry BuildDriverEntry(const Entry& entry, DriverEntry::State state) {
  DriverEntry dentry;
  dentry.guid = entry.guid;
  dentry.state = state;
  return dentry;
}

class UploadClient : public test::MockClient {
 public:
  UploadClient() = default;

  UploadClient(const UploadClient&) = delete;
  UploadClient& operator=(const UploadClient&) = delete;

  ~UploadClient() override = default;

  void GetUploadData(const std::string& guid,
                     GetUploadDataCallback callback) override;
  bool RequiresCustomRequestParameters() const override {
    return requires_custom_request_parameters_;
  }
  void SetUploadResponseDelayForGuid(const std::string& guid,
                                     unsigned int delay);
  void set_requires_custom_request_parameters(bool value) {
    requires_custom_request_parameters_ = value;
  }
  void set_include_post_body(bool value) { include_post_body_ = value; }
  void set_custom_initiator(std::optional<url::Origin> initiator) {
    custom_initiator_ = std::move(initiator);
  }
  void set_custom_isolation_info(
      std::optional<net::IsolationInfo> isolation_info) {
    custom_isolation_info_ = std::move(isolation_info);
  }
  // Runs synchronously at the start of GetUploadData(), before the response
  // is posted.
  void set_on_get_upload_data(
      base::RepeatingCallback<void(const std::string&)> callback) {
    on_get_upload_data_ = std::move(callback);
  }

 private:
  base::RepeatingCallback<void(const std::string&)> on_get_upload_data_;
  std::map<std::string, unsigned int> upload_response_delay_;
  bool requires_custom_request_parameters_ = false;
  bool include_post_body_ = true;
  std::optional<url::Origin> custom_initiator_;
  std::optional<net::IsolationInfo> custom_isolation_info_;
};

void UploadClient::GetUploadData(const std::string& guid,
                                 GetUploadDataCallback callback) {
  if (on_get_upload_data_) {
    on_get_upload_data_.Run(guid);
  }
  DownloadRequestParameters params;
  if (include_post_body_) {
    params.post_body = base::MakeRefCounted<network::ResourceRequestBody>();
  }
  params.initiator = custom_initiator_;
  params.isolation_info = custom_isolation_info_;
  unsigned int delay = upload_response_delay_[guid];
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(params)),
      base::Seconds(delay));
}

void UploadClient::SetUploadResponseDelayForGuid(const std::string& guid,
                                                 unsigned int delay) {
  upload_response_delay_[guid] = delay;
}

class MockTaskScheduler : public TaskScheduler {
 public:
  MockTaskScheduler() = default;
  ~MockTaskScheduler() override = default;

  // TaskScheduler implementation.
  MOCK_METHOD6(ScheduleTask,
               void(DownloadTaskType, bool, bool, int, int64_t, int64_t));
  MOCK_METHOD1(CancelTask, void(DownloadTaskType));
};

class MockScheduler : public Scheduler {
 public:
  MockScheduler() = default;
  ~MockScheduler() override = default;

  MOCK_METHOD1(Reschedule, void(const Model::EntryList&));
  MOCK_METHOD2(Next, Entry*(const Model::EntryList&, const DeviceStatus&));
};

class DelayedStartTestDownloadDriver : public test::TestDownloadDriver {
 public:
  // test::TestDownloadDriver:
  void Initialize(DownloadDriver::Client* client) override {
    driver_client_ = client;
    TestDownloadDriver::Initialize(client);
  }

  void Start(
      const RequestParams& params,
      const std::string& guid,
      const base::FilePath& file_path,
      scoped_refptr<network::ResourceRequestBody> post_body,
      const net::NetworkTrafficAnnotationTag& traffic_annotation) override {
    ++start_counts_[guid];
    DriverEntry entry;
    entry.guid = guid;
    entry.current_file_path = file_path;
    entry.state = DriverEntry::State::IN_PROGRESS;
    entry.paused = false;
    entry.url_chain = {params.url};
    entry.response_headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200");
    pending_entries_[guid] = entry;
  }

  void CompletePendingStart(
      const std::string& guid,
      DriverEntry::State live_state = DriverEntry::State::IN_PROGRESS) {
    auto it = pending_entries_.find(guid);
    ASSERT_NE(it, pending_entries_.end());
    DriverEntry created_entry = std::move(it->second);
    pending_entries_.erase(it);
    DriverEntry live_entry = created_entry;
    live_entry.state = live_state;
    AddTestData({live_entry});
    driver_client_->OnDownloadCreated(created_entry);
  }

  int GetStartCount(const std::string& guid) const {
    auto it = start_counts_.find(guid);
    return it == start_counts_.end() ? 0 : it->second;
  }

 private:
  raw_ptr<DownloadDriver::Client> driver_client_ = nullptr;
  std::map<std::string, DriverEntry> pending_entries_;
  std::map<std::string, int> start_counts_;
};

class ScopedPauseModelTrial {
 public:
  ScopedPauseModelTrial(base::FeatureList::OverrideState override_state,
                        std::string_view trial_name) {
    outer_scope_.InitWithEmptyFeatureAndFieldTrialLists();
    auto feature_list = std::make_unique<base::FeatureList>();
    base::FieldTrial* trial =
        base::FieldTrialList::CreateFieldTrial(trial_name, "Group");
    feature_list->RegisterFieldTrialOverride(
        kPausePredictionModelDownloadsDuringNavigation.name, override_state,
        trial);
    feature_scope_.InitWithFeatureList(std::move(feature_list));
  }

 private:
  base::test::ScopedFeatureList outer_scope_;
  base::test::ScopedFeatureList feature_scope_;
};

class DownloadServiceControllerImplTest : public testing::Test {
 public:
  DownloadServiceControllerImplTest()
      : task_runner_(new base::TestMockTimeTaskRunner),
        current_default_handle_(task_runner_),
        controller_(nullptr),
        client_(nullptr),
        driver_(nullptr),
        store_(nullptr),
        model_(nullptr),
        device_status_listener_(nullptr),
        scheduler_(nullptr),
        file_monitor_(nullptr),
        init_callback_called_(false) {
    start_callback_ =
        base::BindRepeating(&DownloadServiceControllerImplTest::StartCallback,
                            base::Unretained(this));
  }

  DownloadServiceControllerImplTest(const DownloadServiceControllerImplTest&) =
      delete;
  DownloadServiceControllerImplTest& operator=(
      const DownloadServiceControllerImplTest&) = delete;

  ~DownloadServiceControllerImplTest() override = default;

  void SetUp() override {
    RebuildController(std::make_unique<test::TestDownloadDriver>());
  }

  void RebuildController(std::unique_ptr<test::TestDownloadDriver> driver) {
    auto client = std::make_unique<NiceMock<test::MockClient>>();
    auto client3 = std::make_unique<NiceMock<UploadClient>>();
    auto store = std::make_unique<test::TestStore>();
    auto config = std::make_unique<Configuration>();
    config_ = config.get();
    config_->max_retry_count = 1;
    config_->max_resumption_count = 4;
    config_->file_keep_alive_time = base::Minutes(10);
    config_->file_cleanup_window = base::Minutes(5);
    config_->max_concurrent_downloads = 5;
    config_->max_running_downloads = 5;
    auto logger = std::make_unique<test::EmptyLogger>();
    log_sink_ = std::make_unique<test::BlackHoleLogSink>();

    client_ = client.get();
    client3_ = client3.get();
    driver_ = driver.get();
    store_ = store.get();

    auto clients = std::make_unique<DownloadClientMap>();
    clients->insert(std::make_pair(DownloadClient::TEST, std::move(client)));
    clients->insert(std::make_pair(DownloadClient::TEST_2,
                                   std::make_unique<test::EmptyClient>()));
    clients->insert(std::make_pair(DownloadClient::TEST_3, std::move(client3)));
    auto client_set = std::make_unique<ClientSet>(std::move(clients));
    auto model = std::make_unique<ModelImpl>(std::move(store));
    auto device_status_listener =
        std::make_unique<test::TestDeviceStatusListener>();
    auto scheduler = std::make_unique<NiceMock<MockScheduler>>();
    auto task_scheduler = std::make_unique<MockTaskScheduler>();

    auto download_file_dir = base::FilePath(kDownloadDirPath);
    auto file_monitor = std::make_unique<NiceMock<MockFileMonitor>>();

    model_ = model.get();
    device_status_listener_ = device_status_listener.get();
    scheduler_ = scheduler.get();
    task_scheduler_ = task_scheduler.get();
    file_monitor_ = file_monitor.get();

    controller_ = std::make_unique<ControllerImpl>(
        std::move(config), std::move(logger), log_sink_.get(),
        std::move(client_set), std::move(driver), std::move(model),
        std::move(device_status_listener), &navigation_monitor,
        std::move(scheduler), std::move(task_scheduler),
        std::move(file_monitor), download_file_dir);
    task_finished_successfully_ = false;
  }

  void NotifyTaskFinished(bool success) { task_finished_successfully_ = true; }

 protected:
  void OnInitCompleted() {
    EXPECT_TRUE(controller_->GetState() == Controller::State::READY ||
                controller_->GetState() == Controller::State::UNAVAILABLE);
    init_callback_called_ = true;
  }

  void InitializeController() {
    controller_->Initialize(
        base::BindOnce(&DownloadServiceControllerImplTest::OnInitCompleted,
                       base::Unretained(this)));
  }

  DownloadParams MakeDownloadParams() {
    DownloadParams params;
    params.client = DownloadClient::TEST;
    params.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
    params.request_params.url = GURL("https://example.com/download");
    params.callback = start_callback_;
    return params;
  }

  Entry BuildActiveEntry(DownloadClient client,
                         SchedulingParams::Priority priority,
                         bool pause_on_navigation = false) {
    Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
    entry.client = client;
    entry.scheduling_params.priority = priority;
    entry.scheduling_params.pause_on_navigation = pause_on_navigation;
    return entry;
  }

  void StubSchedulerNext() {
    ON_CALL(*scheduler_, Next(_, _))
        .WillByDefault([this](const Model::EntryList& entries,
                              const DeviceStatus& status) -> Entry* {
          for (Entry* entry : entries) {
            if (entry->state == Entry::State::AVAILABLE &&
                status
                    .MeetsCondition(entry->scheduling_params,
                                    config_->download_battery_percentage)
                    .MeetsRequirements()) {
              return entry;
            }
          }
          return nullptr;
        });
  }

  std::string StartFreshDownload(
      SchedulingParams::Priority priority,
      bool pause_on_navigation,
      SchedulingParams::NetworkRequirements network_requirements =
          SchedulingParams::NetworkRequirements::NONE,
      DownloadClient client = DownloadClient::TEST) {
    DownloadParams params = MakeDownloadParams();
    params.client = client;
    params.traffic_annotation =
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS);
    params.scheduling_params.priority = priority;
    params.scheduling_params.pause_on_navigation = pause_on_navigation;
    params.scheduling_params.network_requirements = network_requirements;
    const std::string guid = params.guid;
    EXPECT_CALL(*this,
                StartCallback(guid, DownloadParams::StartResult::ACCEPTED))
        .Times(1);
    controller_->StartDownload(std::move(params));
    task_runner_->RunUntilIdle();
    return guid;
  }

  void InitReadyController(std::vector<Entry> entries,
                           std::vector<DriverEntry> dentries,
                           DeviceStatus device_status) {
    device_status_listener_->SetDeviceStatus(device_status);
    driver_->AddTestData(dentries);
    InitializeController();
    store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
    file_monitor_->TriggerInit(true);
    store_->AutomaticallyTriggerAllFutureCallbacks(true);
    driver_->MakeReady();
    task_runner_->RunUntilIdle();
  }

  MOCK_METHOD2(StartCallback,
               void(const std::string&, DownloadParams::StartResult));

  scoped_refptr<base::TestMockTimeTaskRunner> task_runner_;
  base::SingleThreadTaskRunner::CurrentDefaultHandle current_default_handle_;

  std::unique_ptr<LogSink> log_sink_;
  NavigationMonitorImpl navigation_monitor;
  std::unique_ptr<ControllerImpl> controller_;
  raw_ptr<Configuration> config_;
  raw_ptr<test::MockClient> client_;
  raw_ptr<UploadClient> client3_;
  raw_ptr<test::TestDownloadDriver> driver_;
  raw_ptr<test::TestStore> store_;
  raw_ptr<ModelImpl> model_;
  raw_ptr<test::TestDeviceStatusListener> device_status_listener_;
  raw_ptr<MockScheduler> scheduler_;
  raw_ptr<MockTaskScheduler> task_scheduler_;
  raw_ptr<MockFileMonitor> file_monitor_;

  // A repeatable DownloadParams::StartCallback.
  base::RepeatingCallback<void(const std::string&, DownloadParams::StartResult)>
      start_callback_;
  bool init_callback_called_;
  bool task_finished_successfully_;
};

}  // namespace

TEST_F(DownloadServiceControllerImplTest, SuccessfulInitModelFirst) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(0);
  EXPECT_EQ(controller_->GetState(), Controller::State::CREATED);

  InitializeController();
  EXPECT_TRUE(store_->init_called());
  EXPECT_EQ(controller_->GetState(), Controller::State::INITIALIZING);

  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  EXPECT_EQ(controller_->GetState(), Controller::State::INITIALIZING);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  driver_->MakeReady();
  task_runner_->RunUntilIdle();
  EXPECT_EQ(controller_->GetState(), Controller::State::READY);

  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::SUCCESS),
      1);
}

TEST_F(DownloadServiceControllerImplTest, SuccessfulInitDriverFirst) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(0);
  EXPECT_EQ(controller_->GetState(), Controller::State::CREATED);

  InitializeController();
  EXPECT_TRUE(store_->init_called());
  EXPECT_EQ(controller_->GetState(), Controller::State::INITIALIZING);

  driver_->MakeReady();
  EXPECT_FALSE(init_callback_called_);
  EXPECT_EQ(controller_->GetState(), Controller::State::INITIALIZING);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(controller_->GetState(), Controller::State::READY);
  EXPECT_TRUE(init_callback_called_);

  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::SUCCESS),
      1);
}

TEST_F(DownloadServiceControllerImplTest, HardRecoveryAfterFailedModel) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client_, OnServiceInitialized(true, _)).Times(0);
  EXPECT_EQ(controller_->GetState(), Controller::State::CREATED);

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(false, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);

  EXPECT_EQ(controller_->GetState(), Controller::State::RECOVERING);
  driver_->TriggerHardRecoverComplete(true);
  store_->TriggerHardRecover(true);
  file_monitor_->TriggerHardRecover(true);

  EXPECT_CALL(*client_, OnServiceInitialized(true, _)).Times(1);
  task_runner_->RunUntilIdle();
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::FAILURE),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(
          stats::StartUpResult::FAILURE_REASON_MODEL),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Recovery",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::SUCCESS),
      1);
}

TEST_F(DownloadServiceControllerImplTest, HardRecoveryAfterFailedFileMonitor) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client_, OnServiceInitialized(true, _)).Times(0);
  EXPECT_EQ(controller_->GetState(), Controller::State::CREATED);

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(false);

  EXPECT_EQ(controller_->GetState(), Controller::State::RECOVERING);
  driver_->TriggerHardRecoverComplete(true);
  store_->TriggerHardRecover(true);
  file_monitor_->TriggerHardRecover(true);

  EXPECT_CALL(*client_, OnServiceInitialized(true, _)).Times(1);
  task_runner_->RunUntilIdle();
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::FAILURE),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(
          stats::StartUpResult::FAILURE_REASON_FILE_MONITOR),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Recovery",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::SUCCESS),
      1);
}

TEST_F(DownloadServiceControllerImplTest, HardRecoveryFails) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client_, OnServiceInitialized(true, _)).Times(0);
  EXPECT_EQ(controller_->GetState(), Controller::State::CREATED);

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(false, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);

  EXPECT_EQ(controller_->GetState(), Controller::State::RECOVERING);
  driver_->TriggerHardRecoverComplete(true);
  store_->TriggerHardRecover(true);
  file_monitor_->TriggerHardRecover(false);

  EXPECT_CALL(*client_, OnServiceUnavailable()).Times(1);
  task_runner_->RunUntilIdle();
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::FAILURE),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Initialization",
      static_cast<base::HistogramBase::Sample32>(
          stats::StartUpResult::FAILURE_REASON_MODEL),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Recovery",
      static_cast<base::HistogramBase::Sample32>(stats::StartUpResult::FAILURE),
      1);
  histogram_tester.ExpectBucketCount(
      "Download.Service.StartUpStatus.Recovery",
      static_cast<base::HistogramBase::Sample32>(
          stats::StartUpResult::FAILURE_REASON_FILE_MONITOR),
      1);
}

TEST_F(DownloadServiceControllerImplTest, SuccessfulInitWithExistingDownload) {
  Entry entry1 = test::BuildBasicEntry();
  Entry entry2 = test::BuildBasicEntry();
  Entry entry3 =
      test::BuildEntry(DownloadClient::INVALID,
                       base::Uuid::GenerateRandomV4().AsLowercaseString());

  std::vector<Entry> entries = {entry1, entry2, entry3};
  std::vector<DownloadMetaData> expected_downloads = {
      util::BuildDownloadMetaData(&entry1, driver_),
      util::BuildDownloadMetaData(&entry2, driver_)};

  EXPECT_CALL(*client_,
              OnServiceInitialized(false, testing::UnorderedElementsAreArray(
                                              expected_downloads)));

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  task_runner_->RunUntilIdle();
  EXPECT_TRUE(init_callback_called_);
}

TEST_F(DownloadServiceControllerImplTest,
       PersistedEntriesWithUnsupportedUrlAreRemoved) {
  Entry valid_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  valid_entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(valid_entry.guid);

  Entry file_url_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  file_url_entry.request_params.url = GURL("file:///etc/passwd");
  file_url_entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(file_url_entry.guid);

  Entry chrome_url_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  chrome_url_entry.request_params.url = GURL("chrome://settings");
  chrome_url_entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(chrome_url_entry.guid);

  std::vector<Entry> entries = {valid_entry, file_url_entry, chrome_url_entry};
  std::vector<DownloadMetaData> expected_downloads = {
      util::BuildDownloadMetaData(&valid_entry, driver_)};

  EXPECT_CALL(*client_,
              OnServiceInitialized(false, testing::UnorderedElementsAreArray(
                                              expected_downloads)));

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  task_runner_->RunUntilIdle();

  EXPECT_TRUE(init_callback_called_);
  EXPECT_FALSE(driver_->Find(file_url_entry.guid).has_value());
  EXPECT_FALSE(driver_->Find(chrome_url_entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       StartDownloadFailsWithUnsupportedUrl) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  for (const char* url : {"file:///etc/passwd", "chrome://settings",
                          "data:text/plain,hello", "not a url"}) {
    SCOPED_TRACE(url);
    DownloadParams params = MakeDownloadParams();
    params.request_params.url = GURL(url);
    EXPECT_CALL(
        *this,
        StartCallback(params.guid, DownloadParams::StartResult::INTERNAL_ERROR))
        .Times(1);
    controller_->StartDownload(std::move(params));
    task_runner_->RunUntilIdle();
  }

  EXPECT_TRUE(store_->updated_entries().empty());
}

TEST_F(DownloadServiceControllerImplTest, UnknownFileDeletion) {
  Entry entry1 = test::BuildBasicEntry();
  Entry entry2 = test::BuildBasicEntry();
  Entry entry3 = test::BuildBasicEntry();

  std::vector<Entry> entries = {entry1, entry2, entry3};

  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry3 =
      BuildDriverEntry(entry3, DriverEntry::State::IN_PROGRESS);
  std::vector<DriverEntry> dentries = {dentry1, dentry3};

  EXPECT_CALL(*file_monitor_, DeleteUnknownFiles(_, _, _));

  driver_->AddTestData(dentries);
  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest,
       CleanupTaskCallsFileMonitorAndSchedulesNewTaskInFuture) {
  Entry entry1 = test::BuildBasicEntry();
  Entry entry2 = test::BuildBasicEntry();
  Entry entry3 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry3.completion_time = base::Time::Now();

  std::vector<Entry> entries = {entry1, entry2, entry3};

  EXPECT_CALL(*file_monitor_, CleanupFilesForCompletedEntries(_, _)).Times(2);
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  task_runner_->RunUntilIdle();
  controller_->OnStartScheduledTask(
      DownloadTaskType::CLEANUP_TASK,
      base::BindOnce(&DownloadServiceControllerImplTest::NotifyTaskFinished,
                     base::Unretained(this)));

  task_runner_->RunUntilIdle();
  EXPECT_FALSE(task_finished_successfully_);
  controller_->OnStopScheduledTask(DownloadTaskType::CLEANUP_TASK);
}

TEST_F(DownloadServiceControllerImplTest,
       OnStartScheduledTaskCallbackInvokedIfControllerNotReady) {
  Entry entry1 = test::BuildBasicEntry();
  Entry entry2 = test::BuildBasicEntry();
  Entry entry3 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry3.completion_time = base::Time::Now();

  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(0);

  InitializeController();
  controller_->OnStartScheduledTask(
      DownloadTaskType::CLEANUP_TASK,
      base::BindOnce(&DownloadServiceControllerImplTest::NotifyTaskFinished,
                     base::Unretained(this)));

  task_runner_->RunUntilIdle();
  EXPECT_TRUE(task_finished_successfully_);
  controller_->OnStopScheduledTask(DownloadTaskType::CLEANUP_TASK);
}

TEST_F(DownloadServiceControllerImplTest, GetOwnerOfDownload) {
  Entry entry = test::BuildBasicEntry();
  std::vector<Entry> entries = {entry};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  driver_->MakeReady();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  task_runner_->RunUntilIdle();

  EXPECT_EQ(DownloadClient::TEST, controller_->GetOwnerOfDownload(entry.guid));
  EXPECT_EQ(DownloadClient::INVALID,
            controller_->GetOwnerOfDownload(
                base::Uuid::GenerateRandomV4().AsLowercaseString()));
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadAccepted) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  EXPECT_CALL(*this,
              StartCallback(params.guid, DownloadParams::StartResult::ACCEPTED))
      .Times(1);
  controller_->StartDownload(std::move(params));

  // TODO(dtrainor): Compare the full DownloadParams with the full Entry.
  store_->TriggerUpdate(true);

  std::vector<Entry> entries = store_->updated_entries();
  Entry entry = entries[0];
  DCHECK_EQ(entry.client, DownloadClient::TEST);
  EXPECT_TRUE(base::StartsWith(entry.target_file_path.value(), kDownloadDirPath,
                               base::CompareCase::SENSITIVE));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadFailsWithBackoff) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  Entry entry = test::BuildBasicEntry();
  std::vector<Entry> entries = {entry};

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Set the failure expectations.
  config_->max_scheduled_downloads = 1U;

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  auto guid = params.guid;
  EXPECT_CALL(*this,
              StartCallback(params.guid, DownloadParams::StartResult::BACKOFF))
      .Times(1);
  controller_->StartDownload(std::move(params));

  EXPECT_FALSE(GuidInEntryList(store_->updated_entries(), guid));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest,
       AddDownloadFailsWithDuplicateGuidInModel) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  Entry entry = test::BuildBasicEntry();
  std::vector<Entry> entries = {entry};

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  params.guid = entry.guid;
  EXPECT_CALL(
      *this,
      StartCallback(params.guid, DownloadParams::StartResult::UNEXPECTED_GUID))
      .Times(1);
  controller_->StartDownload(std::move(params));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadFailsWithDuplicateCall) {
  testing::InSequence sequence;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger two download with the same guids.
  DownloadParams params1 = MakeDownloadParams();
  DownloadParams params2 = MakeDownloadParams();
  auto guid = params1.guid;
  params1.guid = params2.guid = guid;
  EXPECT_CALL(
      *this,
      StartCallback(params1.guid, DownloadParams::StartResult::UNEXPECTED_GUID))
      .Times(1);
  EXPECT_CALL(
      *this, StartCallback(params1.guid, DownloadParams::StartResult::ACCEPTED))
      .Times(1);
  controller_->StartDownload(std::move(params1));
  controller_->StartDownload(std::move(params2));
  store_->TriggerUpdate(true);

  EXPECT_TRUE(GuidInEntryList(store_->updated_entries(), guid));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadFailsWithBadClient) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  params.client = DownloadClient::INVALID;
  EXPECT_CALL(*this,
              StartCallback(params.guid,
                            DownloadParams::StartResult::UNEXPECTED_CLIENT))
      .Times(1);
  controller_->StartDownload(std::move(params));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadFailsWithClientCancel) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  auto guid = params.guid;
  EXPECT_CALL(
      *this,
      StartCallback(params.guid, DownloadParams::StartResult::CLIENT_CANCELLED))
      .Times(1);
  controller_->StartDownload(std::move(params));

  controller_->CancelDownload(guid);
  store_->TriggerUpdate(true);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, AddDownloadFailsWithInternalError) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Trigger the download.
  DownloadParams params = MakeDownloadParams();
  EXPECT_CALL(*this, StartCallback(params.guid,
                                   DownloadParams::StartResult::INTERNAL_ERROR))
      .Times(1);
  controller_->StartDownload(std::move(params));

  store_->TriggerUpdate(false);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, Pause) {
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry3.completion_time = base::Time::Now();
  std::vector<Entry> entries = {entry1, entry2, entry3};

  // Setup download driver test data.
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry3 = BuildDriverEntry(entry3, DriverEntry::State::COMPLETE);
  dentry3.done = true;
  driver_->AddTestData(std::vector<DriverEntry>{dentry2, dentry3});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  // The default network status is disconnected so no entries will be polled
  // from the scheduler.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Pause in progress available entry.
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entry1.guid)->state);
  controller_->PauseDownload(entry1.guid);
  EXPECT_FALSE(driver_->Find(entry1.guid).has_value());
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entry1.guid)->state);

  // Pause in progress active entry.
  controller_->PauseDownload(entry2.guid);
  EXPECT_TRUE(driver_->Find(entry2.guid)->paused);
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entry2.guid)->state);

  // Entries in complete states can't be paused.
  controller_->PauseDownload(entry3.guid);
  EXPECT_FALSE(driver_->Find(entry3.guid).has_value());
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entry3.guid)->state);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, Resume) {
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::PAUSED);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry1, entry2};

  // Setup download driver test data.
  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  dentry1.paused = true;
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry1, dentry2});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Resume the paused download.
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entry1.guid)->state);
  controller_->ResumeDownload(entry1.guid);
  EXPECT_FALSE(driver_->Find(entry1.guid)->paused);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry1.guid)->state);

  // Entries in active state can't be resumed.
  controller_->ResumeDownload(entry2.guid);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry2.guid)->state);
  EXPECT_FALSE(driver_->Find(entry2.guid)->paused);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, Cancel) {
  // Setup download service test data.
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry};

  // Setup download driver test data.
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::CANCELLED))
      .Times(1);

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  controller_->CancelDownload(entry.guid);
  EXPECT_EQ(nullptr, model_->Get(entry.guid));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, OnDownloadFailed) {
  // Setup download service test data.
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.custom_data = {{kKey, kValue}};
  std::vector<Entry> entries = {entry};

  // Setup download driver test data.
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry});

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .WillOnce(SaveArg<1>(&completion_info));

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  driver_->NotifyDownloadFailed(dentry, FailureType::NOT_RECOVERABLE);
  EXPECT_EQ(nullptr, model_->Get(entry.guid));

  task_runner_->RunUntilIdle();

  EXPECT_EQ(1u, completion_info.custom_data.size());
  EXPECT_EQ(kValue, completion_info.custom_data[kKey]);
}

TEST_F(DownloadServiceControllerImplTest, OnDownloadFailedFromDriverCancel) {
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry1, entry2};

  // Setup download driver test data.
  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry1, dentry2});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry1.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry2.guid, _, Client::FailureReason::NETWORK))
      .Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  DriverEntry done_dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::CANCELLED);
  done_dentry1.done = true;

  DriverEntry done_dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::CANCELLED);
  done_dentry2.done = true;

  // A "Done" entry should fail even if it is considered recoverable.
  driver_->NotifyDownloadFailed(done_dentry1, FailureType::RECOVERABLE);
  EXPECT_EQ(nullptr, model_->Get(entry1.guid));

  driver_->NotifyDownloadFailed(done_dentry2, FailureType::NOT_RECOVERABLE);
  EXPECT_EQ(nullptr, model_->Get(entry2.guid));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, NoopResumeDoesNotHitAttemptCounts) {
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry2.scheduling_params.network_requirements =
      SchedulingParams::NetworkRequirements::UNMETERED;
  std::vector<Entry> entries = {entry1, entry2};

  // Setup download driver test data.
  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry1, dentry2});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadFailed(_, _, _)).Times(0);

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  config_->max_retry_count = 1;
  config_->max_resumption_count = 1;

  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, RetryOnFailure) {
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry1, entry2, entry3};

  // Setup download driver test data.
  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::INTERRUPTED);
  dentry1.can_resume = false;
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::INTERRUPTED);
  dentry2.can_resume = false;
  DriverEntry dentry3 =
      BuildDriverEntry(entry3, DriverEntry::State::INTERRUPTED);
  dentry3.can_resume = true;
  driver_->AddTestData(std::vector<DriverEntry>{dentry1, dentry2, dentry3});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  config_->max_retry_count = 3;
  config_->max_resumption_count = 4;

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Test retry on failure.
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry1.guid, _)).Times(1);
  base::FilePath path = base::FilePath::FromUTF8Unsafe("123");
  driver_->NotifyDownloadFailed(dentry1, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry1, FailureType::RECOVERABLE);
  driver_->NotifyDownloadSucceeded(dentry1);

  EXPECT_CALL(*client_,
              OnDownloadFailed(entry2.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadFailed(dentry2, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry2, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry2, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry2, FailureType::RECOVERABLE);
  // Failed entry should exist because we retry after a delay.
  EXPECT_NE(nullptr, model_->Get(entry2.guid));

  task_runner_->FastForwardUntilNoTasksRemain();
  // Retry is done, and failed entry should be removed.
  EXPECT_EQ(nullptr, model_->Get(entry2.guid));

  EXPECT_CALL(*client_,
              OnDownloadFailed(entry3.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadFailed(dentry3, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry3, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry3, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry3, FailureType::RECOVERABLE);
  driver_->NotifyDownloadFailed(dentry3, FailureType::RECOVERABLE);
  // Failed entry should exist because we retry after a delay.
  EXPECT_NE(nullptr, model_->Get(entry3.guid));

  task_runner_->FastForwardUntilNoTasksRemain();
  // Retry is done, and failed entry should be removed.
  EXPECT_EQ(nullptr, model_->Get(entry2.guid));
}

TEST_F(DownloadServiceControllerImplTest, OnDownloadSucceeded) {
  // Setup download service test data.
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.custom_data[kKey] = kValue;
  std::vector<Entry> entries = {entry};

  // Setup download driver test data.
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry});

  CompletionInfo completion_info(dentry.current_file_path,
                                 dentry.bytes_downloaded, entry.url_chain,
                                 entry.response_headers);
  completion_info.hash256 = "01234567ABCDEF";
  completion_info.custom_data[kKey] = kValue;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, completion_info));

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  DriverEntry done_dentry =
      BuildDriverEntry(entry, DriverEntry::State::COMPLETE);
  done_dentry.done = true;
  done_dentry.current_file_path = completion_info.path;
  done_dentry.bytes_downloaded = completion_info.bytes_downloaded;
  done_dentry.hash256 = completion_info.hash256;
  base::Time now = base::Time::Now();
  done_dentry.completion_time = now;

  int64_t start_time = 0;
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .WillOnce(SaveArg<4>(&start_time));
  driver_->NotifyDownloadSucceeded(done_dentry);
  Entry* updated_entry = model_->Get(entry.guid);
  DCHECK(updated_entry);
  EXPECT_EQ(Entry::State::COMPLETE, updated_entry->state);
  EXPECT_EQ(completion_info.bytes_downloaded, updated_entry->bytes_downloaded);
  EXPECT_EQ(completion_info.path, updated_entry->target_file_path);
  EXPECT_EQ(now, updated_entry->completion_time);
  EXPECT_LE(done_dentry.completion_time + config_->file_keep_alive_time,
            now + base::Seconds(start_time));
  EXPECT_EQ(completion_info.hash256, done_dentry.hash256);
  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, CompletionInfoPropagated) {
  // Create initial Entry and DriverEntry objects.
  Entry succeeded_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  ASSERT_TRUE(succeeded_entry.response_headers);
  Entry succeeded_with_hash_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  ASSERT_TRUE(succeeded_with_hash_entry.response_headers);
  Entry failed_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  ASSERT_TRUE(failed_entry.response_headers);
  std::vector<Entry> entries = {succeeded_entry, succeeded_with_hash_entry,
                                failed_entry};

  DriverEntry succeeded_dentry =
      BuildDriverEntry(succeeded_entry, DriverEntry::State::IN_PROGRESS);
  DriverEntry succeeded_with_hash_dentry = BuildDriverEntry(
      succeeded_with_hash_entry, DriverEntry::State::IN_PROGRESS);
  DriverEntry failed_dentry =
      BuildDriverEntry(failed_entry, DriverEntry::State::IN_PROGRESS);

  driver_->AddTestData(std::vector<DriverEntry>{
      succeeded_dentry, succeeded_with_hash_dentry, failed_dentry});

  // Mock expectations.
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  CompletionInfo succeeded_completion_info;
  EXPECT_CALL(*client_, OnDownloadSucceeded(succeeded_entry.guid, _))
      .WillOnce(SaveArg<1>(&succeeded_completion_info));

  CompletionInfo succeeded_with_hash_completion_info;
  EXPECT_CALL(*client_, OnDownloadSucceeded(succeeded_with_hash_entry.guid, _))
      .WillOnce(SaveArg<1>(&succeeded_with_hash_completion_info));

  CompletionInfo failed_completion_info;
  EXPECT_CALL(*client_, OnDownloadFailed(failed_entry.guid, _, _))
      .WillOnce(SaveArg<1>(&failed_completion_info));

  // Initialize and complete the downloads.
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  DriverEntry succeeded_done_dentry =
      BuildDriverEntry(succeeded_entry, DriverEntry::State::COMPLETE);
  succeeded_done_dentry.done = true;
  succeeded_done_dentry.current_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(succeeded_entry.guid);

  DriverEntry succeeded_with_hash_done_dentry =
      BuildDriverEntry(succeeded_with_hash_entry, DriverEntry::State::COMPLETE);
  succeeded_with_hash_done_dentry.done = true;
  succeeded_with_hash_done_dentry.current_file_path =
      base::FilePath(kDownloadDirPath)
          .AppendASCII(succeeded_with_hash_entry.guid);
  succeeded_with_hash_done_dentry.hash256 = "01234567ABCDEF";

  DriverEntry failed_done_dentry =
      BuildDriverEntry(failed_entry, DriverEntry::State::COMPLETE);
  failed_done_dentry.current_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(failed_entry.guid);
  failed_done_dentry.done = true;

  driver_->NotifyDownloadSucceeded(succeeded_done_dentry);
  driver_->NotifyDownloadSucceeded(succeeded_with_hash_done_dentry);
  driver_->NotifyDownloadFailed(failed_done_dentry,
                                FailureType::NOT_RECOVERABLE);
  task_runner_->RunUntilIdle();

  // Check the CompletionInfo provided when the download completes.
  ASSERT_TRUE(succeeded_completion_info.response_headers);
  EXPECT_EQ(succeeded_completion_info.response_headers->raw_headers(),
            succeeded_entry.response_headers->raw_headers());
  EXPECT_EQ(succeeded_completion_info.path,
            succeeded_done_dentry.current_file_path);
  EXPECT_EQ(succeeded_completion_info.hash256, "");

  ASSERT_TRUE(succeeded_with_hash_completion_info.response_headers);
  EXPECT_EQ(succeeded_with_hash_completion_info.response_headers->raw_headers(),
            succeeded_with_hash_entry.response_headers->raw_headers());
  EXPECT_EQ(succeeded_with_hash_completion_info.path,
            succeeded_with_hash_done_dentry.current_file_path);
  EXPECT_EQ(succeeded_with_hash_completion_info.hash256,
            succeeded_with_hash_done_dentry.hash256);

  ASSERT_TRUE(failed_completion_info.response_headers);
  EXPECT_EQ(failed_completion_info.response_headers->raw_headers(),
            failed_entry.response_headers->raw_headers());
  EXPECT_EQ(failed_completion_info.path, base::FilePath());
}

TEST_F(DownloadServiceControllerImplTest, CleanupTaskScheduledAtEarliestTime) {
  // Setup download service test data.
  // File keep alive time is 10 minutes.
  // entry1 should be ignored.
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry1.completion_time = base::Time::Now() - base::Minutes(7);
  entry1.last_cleanup_check_time = entry1.completion_time;
  Entry entry2 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry2.completion_time = base::Time::Now() - base::Minutes(1);
  entry2.last_cleanup_check_time = entry2.completion_time;
  Entry entry3 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry3.completion_time = base::Time::Now() - base::Minutes(2);
  entry3.last_cleanup_check_time = entry3.completion_time;

  // For entry4, keep_alive_until time should be considered instead.
  Entry entry4 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry4.completion_time = base::Time::Now() - base::Minutes(5);
  entry4.last_cleanup_check_time = base::Time::Now() - base::Minutes(1);
  std::vector<Entry> entries = {entry1, entry2, entry3, entry4};

  // Setup download driver test data.
  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry1});

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  DriverEntry done_dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::COMPLETE);
  done_dentry1.done = true;
  done_dentry1.bytes_downloaded = 1024;
  done_dentry1.completion_time = base::Time::Now();
  done_dentry1.current_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(entry1.guid);

  // Since keep_alive_time is 10 minutes and oldest completion time was 2
  // minutes ago, we should see the cleanup window start at 8 minutes.
  EXPECT_CALL(*task_scheduler_, ScheduleTask(DownloadTaskType::CLEANUP_TASK,
                                             false, false, 0, 480, 780))
      .Times(1);
  driver_->NotifyDownloadSucceeded(done_dentry1);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entry1.guid)->state);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, OnDownloadUpdated) {
  // Setup download service test data.
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry};

  // Setup download driver test data.
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  DriverEntry dentry_update;
  dentry_update.state = DriverEntry::State::IN_PROGRESS;
  dentry_update.guid = entry.guid;
  dentry_update.bytes_downloaded = 1024;
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  EXPECT_CALL(*client_, OnDownloadUpdated(entry.guid, /* bytes_uploaded= */ 0u,
                                          dentry_update.bytes_downloaded));
  driver_->NotifyDownloadUpdate(dentry_update);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry.guid)->state);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest, DownloadCompletionTest) {
  // TODO(dtrainor): Simulate a UNKNOWN once that is supported.
  // Setup download service test data.
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry3.scheduling_params.cancel_time = base::Time::Now();
  std::vector<Entry> entries = {entry1, entry2, entry3};

  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  driver_->AddTestData(std::vector<DriverEntry>{dentry1, dentry2});

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Test FailureReason::TIMEDOUT.
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry3.guid, _, Client::FailureReason::TIMEDOUT))
      .Times(1);

  // Set up the Controller.

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Test FailureReason::CANCELLED.
  EXPECT_CALL(*client_, OnDownloadFailed(entry1.guid, _,
                                         Client::FailureReason::CANCELLED))
      .Times(1);
  controller_->CancelDownload(entry1.guid);

  // Test FailureReason::NETWORK.
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry2.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadFailed(dentry2, FailureType::NOT_RECOVERABLE);

  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest,
       UploadTestForSuccessPauseCancelFailureTimeout) {
  auto create_entry = [this](unsigned int delay) {
    Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
    entry.client = DownloadClient::TEST_3;
    client3_->SetUploadResponseDelayForGuid(entry.guid, delay);
    return entry;
  };

  auto verify_entry =
      [this](const std::string& guid,
             std::optional<Entry::State> expected_state,
             std::optional<DriverEntry::State> expected_driver_state,
             bool has_upload_data) {
        auto* entry = model_->Get(guid);
        auto driver_entry = driver_->Find(guid);
        EXPECT_EQ(expected_state.has_value(), entry != nullptr);
        if (expected_state.has_value()) {
          EXPECT_EQ(expected_state.value(), entry->state);
          EXPECT_EQ(has_upload_data, entry->has_upload_data);
        }

        EXPECT_EQ(expected_driver_state.has_value(), driver_entry.has_value());
        if (expected_driver_state.has_value()) {
          EXPECT_EQ(expected_driver_state.value(), driver_entry.value().state);
        }
      };

  // entry1 - successful flow, entry2 - cancel before client response,
  // entry3 - client response timeout, entry4 - network failure.
  // entry5 - pause before client response.
  Entry entry1 = create_entry(15);
  Entry entry2 = create_entry(25);
  Entry entry3 = create_entry(50);
  Entry entry4 = create_entry(10);
  Entry entry5 = create_entry(25);
  config_->pending_upload_timeout_delay = base::Seconds(30);
  config_->max_concurrent_downloads = 8u;
  config_->max_running_downloads = 8u;
  config_->max_retry_count = 4u;
  std::vector<Entry> entries = {entry1, entry2, entry3, entry4, entry5};

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // No driver entry yet as entries are waiting for client response.
  verify_entry(entry1.guid, Entry::State::ACTIVE, std::nullopt, false);
  verify_entry(entry2.guid, Entry::State::ACTIVE, std::nullopt, false);
  verify_entry(entry3.guid, Entry::State::ACTIVE, std::nullopt, false);
  verify_entry(entry4.guid, Entry::State::ACTIVE, std::nullopt, false);
  verify_entry(entry5.guid, Entry::State::ACTIVE, std::nullopt, false);

  // At 20 seconds.
  task_runner_->FastForwardBy(base::Seconds(20));

  // Test that entry1 is marked as upload and is in progress.
  verify_entry(entry1.guid, Entry::State::ACTIVE,
               DriverEntry::State::IN_PROGRESS, true);

  // Successfully complete the upload for entry1.
  EXPECT_CALL(*client3_, OnDownloadSucceeded(entry1.guid, _)).Times(1);
  auto dentry1 = driver_->Find(entry1.guid);
  dentry1.value().state = DriverEntry::State::COMPLETE;
  driver_->NotifyDownloadSucceeded(dentry1.value());
  task_runner_->RunUntilIdle();
  verify_entry(entry1.guid, Entry::State::COMPLETE,
               DriverEntry::State::COMPLETE, true);

  // Call PauseDownload before client response for entry5.
  controller_->PauseDownload(entry5.guid);
  task_runner_->RunUntilIdle();
  verify_entry(entry5.guid, Entry::State::PAUSED, std::nullopt, false);

  // Test CancelDownload before client response for entry2.
  EXPECT_CALL(*client3_, OnDownloadFailed(entry2.guid, _,
                                          Client::FailureReason::CANCELLED))
      .Times(1);
  controller_->CancelDownload(entry2.guid);
  task_runner_->RunUntilIdle();
  verify_entry(entry2.guid, std::nullopt, std::nullopt, false);

  // At 25 seconds.
  task_runner_->FastForwardBy(base::Seconds(5));

  // Entry2, entry5 receive client response.
  verify_entry(entry2.guid, std::nullopt, std::nullopt, false);
  verify_entry(entry5.guid, Entry::State::PAUSED, std::nullopt, true);

  // Entry3 timeouts before client response.
  EXPECT_CALL(
      *client3_,
      OnDownloadFailed(entry3.guid, _, Client::FailureReason::UPLOAD_TIMEDOUT))
      .Times(1);

  // At 40 seconds.
  task_runner_->FastForwardBy(base::Seconds(15));
  verify_entry(entry3.guid, std::nullopt, std::nullopt, false);

  // Test network failure for entry4. First check the entry is in progress.
  verify_entry(entry4.guid, Entry::State::ACTIVE,
               DriverEntry::State::IN_PROGRESS, true);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry4.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  DriverEntry dentry4 =
      BuildDriverEntry(entry4, DriverEntry::State::INTERRUPTED);
  driver_->NotifyDownloadFailed(dentry4, FailureType::NOT_RECOVERABLE);
  task_runner_->RunUntilIdle();
  verify_entry(entry4.guid, std::nullopt, std::nullopt, false);

  // Entry5 is still paused, call ResumeDownload. It should make another fresh
  // request for data.
  verify_entry(entry5.guid, Entry::State::PAUSED, std::nullopt, true);
  controller_->ResumeDownload(entry5.guid);
  task_runner_->RunUntilIdle();
  verify_entry(entry5.guid, Entry::State::ACTIVE, std::nullopt, true);

  // At 65 seconds. Entry5 receives data for the second time and continues.
  task_runner_->FastForwardBy(base::Seconds(25));
  verify_entry(entry5.guid, Entry::State::ACTIVE,
               DriverEntry::State::IN_PROGRESS, true);
}

TEST_F(DownloadServiceControllerImplTest, StartupRecovery) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  std::vector<Entry> entries;
  std::vector<DriverEntry> driver_entries;
  entries.push_back(test::BuildBasicEntry(Entry::State::NEW));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));
  entries.push_back(test::BuildBasicEntry(Entry::State::NEW));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::COMPLETE));
  entries.push_back(test::BuildBasicEntry(Entry::State::NEW));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::CANCELLED));
  entries.push_back(test::BuildBasicEntry(Entry::State::NEW));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::INTERRUPTED));
  entries.push_back(test::BuildBasicEntry(Entry::State::NEW));

  entries.push_back(test::BuildBasicEntry(Entry::State::AVAILABLE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));
  entries.push_back(test::BuildBasicEntry(Entry::State::AVAILABLE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::COMPLETE));
  entries.push_back(test::BuildBasicEntry(Entry::State::AVAILABLE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::CANCELLED));
  entries.push_back(test::BuildBasicEntry(Entry::State::AVAILABLE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::INTERRUPTED));
  entries.push_back(test::BuildBasicEntry(Entry::State::AVAILABLE));

  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));
  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::COMPLETE));
  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::CANCELLED));
  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::INTERRUPTED));
  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));

  entries.push_back(test::BuildBasicEntry(Entry::State::PAUSED));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));
  entries.push_back(test::BuildBasicEntry(Entry::State::PAUSED));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::COMPLETE));
  entries.push_back(test::BuildBasicEntry(Entry::State::PAUSED));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::CANCELLED));
  entries.push_back(test::BuildBasicEntry(Entry::State::PAUSED));
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::INTERRUPTED));
  entries.push_back(test::BuildBasicEntry(Entry::State::PAUSED));

  entries.push_back(test::BuildBasicEntry(Entry::State::COMPLETE));
  entries.back().completion_time = base::Time::Now();
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));
  entries.push_back(test::BuildBasicEntry(Entry::State::COMPLETE));
  entries.back().completion_time = base::Time::Now();
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::COMPLETE));
  entries.push_back(test::BuildBasicEntry(Entry::State::COMPLETE));
  entries.back().completion_time = base::Time::Now();
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::CANCELLED));
  entries.push_back(test::BuildBasicEntry(Entry::State::COMPLETE));
  entries.back().completion_time = base::Time::Now();
  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::INTERRUPTED));
  entries.push_back(test::BuildBasicEntry(Entry::State::COMPLETE));
  entries.back().completion_time = base::Time::Now();

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  driver_->AddTestData(driver_entries);
  driver_->MakeReady();
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  // Allow the initialization routines and persistent layers to do their thing.
  task_runner_->RunUntilIdle();

  // Validate Model and DownloadDriver states.
  // Note that we are accessing the Model instead of the Store here to make it
  // easier to query the states.
  // TODO(dtrainor): Check more of the DriverEntry state to validate that the
  // entries are either paused or resumed accordingly.

  // Entry::State::NEW.
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[0].guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[1].guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[2].guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[3].guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[4].guid)->state);
  EXPECT_EQ(std::nullopt, driver_->Find(entries[0].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[1].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[2].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[3].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[4].guid));

  // Entry::State::AVAILABLE.
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[5].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[6].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[7].guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[8].guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entries[9].guid)->state);
  EXPECT_NE(std::nullopt, driver_->Find(entries[5].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[6].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[7].guid));
  EXPECT_NE(std::nullopt, driver_->Find(entries[8].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[9].guid));

  // Entry::State::ACTIVE.
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[10].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[11].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[12].guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[13].guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[14].guid)->state);
  EXPECT_NE(std::nullopt, driver_->Find(entries[10].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[11].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[12].guid));
  EXPECT_NE(std::nullopt, driver_->Find(entries[13].guid));
  EXPECT_NE(std::nullopt, driver_->Find(entries[14].guid));

  // Entry::State::PAUSED.
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entries[15].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[16].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[17].guid)->state);
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entries[18].guid)->state);
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entries[19].guid)->state);
  EXPECT_NE(std::nullopt, driver_->Find(entries[15].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[16].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[17].guid));
  EXPECT_NE(std::nullopt, driver_->Find(entries[18].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[19].guid));

  // prog, comp, canc, int, __
  // Entry::State::COMPLETE.
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[20].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[21].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[22].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[23].guid)->state);
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entries[24].guid)->state);
  EXPECT_EQ(std::nullopt, driver_->Find(entries[20].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[21].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[22].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[23].guid));
  EXPECT_EQ(std::nullopt, driver_->Find(entries[24].guid));
}

TEST_F(DownloadServiceControllerImplTest, StartupRecoveryForUploadEntries) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  std::vector<Entry> entries;
  std::vector<DriverEntry> driver_entries;

  auto add_entry = [&entries, &driver_entries](
                       Entry::State state,
                       std::optional<DriverEntry::State> driver_state) {
    Entry entry = test::BuildBasicEntry(state);
    entry.has_upload_data = true;
    if (state == Entry::State::COMPLETE) {
      entry.completion_time = base::Time::Now();
    }

    entries.push_back(entry);
    if (driver_state.has_value()) {
      driver_entries.push_back(BuildDriverEntry(entry, driver_state.value()));
    }
  };

  add_entry(Entry::State::ACTIVE, DriverEntry::State::IN_PROGRESS);
  add_entry(Entry::State::ACTIVE, DriverEntry::State::COMPLETE);
  add_entry(Entry::State::ACTIVE, DriverEntry::State::CANCELLED);
  add_entry(Entry::State::ACTIVE, DriverEntry::State::INTERRUPTED);
  add_entry(Entry::State::ACTIVE, std::nullopt);

  add_entry(Entry::State::PAUSED, DriverEntry::State::IN_PROGRESS);
  add_entry(Entry::State::PAUSED, DriverEntry::State::COMPLETE);
  add_entry(Entry::State::PAUSED, DriverEntry::State::CANCELLED);
  add_entry(Entry::State::PAUSED, DriverEntry::State::INTERRUPTED);
  add_entry(Entry::State::PAUSED, std::nullopt);

  add_entry(Entry::State::COMPLETE, DriverEntry::State::IN_PROGRESS);
  add_entry(Entry::State::COMPLETE, DriverEntry::State::COMPLETE);
  add_entry(Entry::State::COMPLETE, DriverEntry::State::CANCELLED);
  add_entry(Entry::State::COMPLETE, DriverEntry::State::INTERRUPTED);
  add_entry(Entry::State::COMPLETE, std::nullopt);

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  driver_->AddTestData(driver_entries);
  driver_->MakeReady();
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);

  // Allow the initialization routines and persistent layers to do their thing.
  task_runner_->RunUntilIdle();

  auto verify_entry = [this](const std::string& guid, Entry::State state,
                             std::optional<DriverEntry::State> driver_state) {
    EXPECT_EQ(state, model_->Get(guid)->state);
    auto driver_entry = driver_->Find(guid);
    EXPECT_EQ(driver_state.has_value(), driver_entry.has_value());
    if (driver_entry.has_value()) {
      EXPECT_EQ(driver_state, driver_entry->state);
    }
  };

  // Validate Model and DownloadDriver states. Any IN_PROGRESS or INTERRUPTED
  // download should be moved to complete state for ACTIVE/PAUSED entries.

  // Entry::State::ACTIVE.
  verify_entry(entries[0].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[1].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[2].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[3].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[4].guid, Entry::State::ACTIVE,
               DriverEntry::State::IN_PROGRESS);

  // Entry::State::PAUSED.
  verify_entry(entries[5].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[6].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[7].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[8].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[9].guid, Entry::State::PAUSED, std::nullopt);

  // Entry::State::COMPLETE.
  verify_entry(entries[10].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[11].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[12].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[13].guid, Entry::State::COMPLETE, std::nullopt);
  verify_entry(entries[14].guid, Entry::State::COMPLETE, std::nullopt);
}

// Download driver will remove the download if failed to persist the response
// headers.
TEST_F(DownloadServiceControllerImplTest, StartupRecoveryNoResponseHeaders) {
  std::vector<Entry> entries;
  std::vector<DriverEntry> driver_entries;
  entries.push_back(test::BuildBasicEntry(Entry::State::ACTIVE));
  entries.back().response_headers = nullptr;
  entries.back().did_received_response = false;

  driver_entries.push_back(
      BuildDriverEntry(entries.back(), DriverEntry::State::IN_PROGRESS));

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  InitializeController();
  driver_->AddTestData(driver_entries);
  driver_->MakeReady();
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  task_runner_->ProcessNextNTasks(1);

  // Verify that the driver entry will be removed without response headers.
  EXPECT_FALSE(driver_->Find(entries[0].guid).has_value());

  task_runner_->RunUntilIdle();

  // The download is retried.
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entries[0].guid)->state);
  EXPECT_TRUE(model_->Get(entries[0].guid)->did_received_response);
  auto expected_driver_entry = driver_->Find(entries[0].guid);
  EXPECT_TRUE(expected_driver_entry.has_value());
  EXPECT_EQ(model_->Get(entries[0].guid)->url_chain,
            expected_driver_entry->url_chain);
  EXPECT_EQ(model_->Get(entries[0].guid)->response_headers->raw_headers(),
            expected_driver_entry->response_headers->raw_headers());
}

TEST_F(DownloadServiceControllerImplTest, ExistingExternalDownload) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry3.scheduling_params.priority = SchedulingParams::Priority::UI;

  // Simulate an existing download the service knows about and one it does not.
  DriverEntry dentry1 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry2;
  dentry2.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  dentry2.state = DriverEntry::State::IN_PROGRESS;

  std::vector<Entry> entries = {entry1, entry2, entry3};
  std::vector<DriverEntry> dentries = {dentry1, dentry2};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->AddTestData(dentries);
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry1.guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry2.guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry3.guid)->state);

  EXPECT_FALSE(driver_->Find(entry1.guid).has_value());

  EXPECT_TRUE(driver_->Find(entry2.guid).has_value());
  EXPECT_TRUE(driver_->Find(entry2.guid).value().paused);

  EXPECT_TRUE(driver_->Find(entry3.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry3.guid).value().paused);

  // Simulate a successful external download.
  driver_->NotifyDownloadSucceeded(dentry2);
  task_runner_->RunUntilIdle();

  EXPECT_TRUE(driver_->Find(entry1.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry3.guid).value().paused);
}

TEST_F(DownloadServiceControllerImplTest, NewExternalDownload) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry2.scheduling_params.priority = SchedulingParams::Priority::UI;

  DriverEntry dentry1 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);

  std::vector<Entry> entries = {entry1, entry2};
  std::vector<DriverEntry> dentries = {dentry1};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Set up the Controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->AddTestData(dentries);
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry1.guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry2.guid)->state);

  EXPECT_TRUE(driver_->Find(entry1.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry1.guid).value().paused);
  EXPECT_TRUE(driver_->Find(entry2.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  DriverEntry dentry2;
  dentry2.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  dentry2.state = DriverEntry::State::IN_PROGRESS;

  // Simulate a newly created external download.
  driver_->Start(RequestParams(), dentry2.guid, dentry2.current_file_path,
                 nullptr, TRAFFIC_ANNOTATION_FOR_TESTS);

  EXPECT_TRUE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  // Simulate a paused external download.
  dentry2.paused = true;
  driver_->NotifyDownloadUpdate(dentry2);

  EXPECT_FALSE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  // Simulate a resumed external download.
  dentry2.paused = false;
  driver_->NotifyDownloadUpdate(dentry2);

  EXPECT_TRUE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  // Simulate a failed external download.
  dentry2.state = DriverEntry::State::INTERRUPTED;
  driver_->NotifyDownloadFailed(dentry2, FailureType::RECOVERABLE);

  EXPECT_FALSE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  // Rebuild the download so we can simulate more.
  dentry2.state = DriverEntry::State::IN_PROGRESS;
  driver_->Start(RequestParams(), dentry2.guid, dentry2.current_file_path,
                 nullptr, TRAFFIC_ANNOTATION_FOR_TESTS);

  EXPECT_TRUE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);

  // Simulate a successful external download.
  dentry2.state = DriverEntry::State::COMPLETE;
  driver_->NotifyDownloadSucceeded(dentry2);

  EXPECT_FALSE(driver_->Find(entry1.guid).value().paused);
  EXPECT_FALSE(driver_->Find(entry2.guid).value().paused);
}

TEST_F(DownloadServiceControllerImplTest, CancelTimeTest) {
  Entry entry1 = test::BuildBasicEntry();
  entry1.state = Entry::State::ACTIVE;
  entry1.create_time = base::Time::Now() - base::Seconds(10);
  entry1.scheduling_params.cancel_time = base::Time::Now() - base::Seconds(5);

  Entry entry2 = test::BuildBasicEntry();
  entry2.state = Entry::State::COMPLETE;
  entry2.create_time = base::Time::Now() - base::Seconds(10);
  entry2.scheduling_params.cancel_time = base::Time::Now() - base::Seconds(2);
  entry2.completion_time = base::Time::Now();
  std::vector<Entry> entries = {entry1, entry2};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // At startup, timed out entries should be killed.
  std::vector<Entry*> updated_entries = model_->PeekEntries();
  EXPECT_EQ(1u, updated_entries.size());
}

TEST_F(DownloadServiceControllerImplTest, RemoveCleanupEligibleDownloads) {
  config_->file_keep_alive_time = base::Minutes(5);
  config_->max_file_keep_alive_time = base::Minutes(50);

  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry1.client = DownloadClient::TEST_2;

  Entry entry2 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry2.completion_time = base::Time::Now() - base::Minutes(2);
  entry2.last_cleanup_check_time = entry2.completion_time;
  entry2.client = DownloadClient::TEST_2;

  Entry entry3 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry3.completion_time = base::Time::Now() - base::Minutes(20);
  entry3.last_cleanup_check_time = entry3.completion_time;
  entry3.client = DownloadClient::TEST_2;

  // last_cleanup_check_time was recent and enough time hasn't passed.
  Entry entry4 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry4.completion_time = base::Time::Now() - base::Minutes(20);
  entry4.last_cleanup_check_time = base::Time::Now() - base::Minutes(2);
  entry4.client = DownloadClient::TEST_2;

  // Client doesn't want to delete.
  Entry entry5 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry5.completion_time = base::Time::Now() - base::Minutes(45);
  entry5.last_cleanup_check_time = base::Time::Now() - base::Minutes(20);
  entry5.client = DownloadClient::TEST;

  // Client doesn't want to delete, but entry has gotten too many life times.
  Entry entry6 = test::BuildBasicEntry(Entry::State::COMPLETE);
  entry6.completion_time = base::Time::Now() - base::Minutes(80);
  entry6.last_cleanup_check_time = base::Time::Now() - base::Minutes(20);
  entry6.client = DownloadClient::TEST;

  std::vector<Entry> entries = {entry1, entry2, entry3, entry4, entry5, entry6};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  std::vector<Entry*> expected = {&entry1, &entry2, &entry4, &entry5};
  EXPECT_EQ(expected.size(), model_->PeekEntries().size());
  EXPECT_TRUE(
      test::CompareEntryListUsingGuidOnly(expected, model_->PeekEntries()));
}

// Ensures no more downloads are activated if the number of downloads exceeds
// the max running download configuration.
TEST_F(DownloadServiceControllerImplTest, ThrottlingConfigMaxRunning) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry1, entry2};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Setup the Configuration.
  config_->max_concurrent_downloads = 1u;
  config_->max_running_downloads = 1u;

  // Setup the controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);

  // Hit the max running configuration threshold, nothing should be called.
  EXPECT_CALL(*scheduler_, Next(_, _)).Times(0);
  EXPECT_CALL(*scheduler_, Reschedule(_)).Times(1);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entry1.guid)->state);
}

// Ensures max concurrent download configuration considers both active and
// paused downloads.
TEST_F(DownloadServiceControllerImplTest, ThrottlingConfigMaxConcurrent) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::PAUSED);
  std::vector<Entry> entries = {entry1, entry2, entry3};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Setup the Configuration.
  config_->max_concurrent_downloads = 2u;
  config_->max_running_downloads = 1u;

  // Setup the controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);

  // Can have one more download due to max concurrent configuration.
  testing::InSequence seq;
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entry1.guid)->state);
  EXPECT_CALL(*scheduler_, Next(_, _))
      .Times(1)
      .WillOnce(Return(model_->Get(entry1.guid)))
      .RetiresOnSaturation();
  // |scheduler_| will poll entry2 on next time, but it should not change the
  // state of entry2 due to max running download configuration.
  ON_CALL(*scheduler_, Next(_, _))
      .WillByDefault(Return(model_->Get(entry2.guid)));

  EXPECT_CALL(*scheduler_, Reschedule(_)).Times(1);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(entry1.guid)->state);
  EXPECT_EQ(Entry::State::AVAILABLE, model_->Get(entry2.guid)->state);
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(entry3.guid)->state);
}

TEST_F(DownloadServiceControllerImplTest, DownloadTaskQueuesAfterFinish) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  Entry entry3 = test::BuildBasicEntry(Entry::State::AVAILABLE);
  entry3.scheduling_params.network_requirements =
      SchedulingParams::NetworkRequirements::UNMETERED;
  std::vector<Entry> entries = {entry1, entry2, entry3};

  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  std::vector<DriverEntry> dentries = {dentry1};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Setup the Configuration.
  config_->max_concurrent_downloads = 1u;
  config_->max_running_downloads = 1u;

  // Setup the controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  driver_->AddTestData(dentries);
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);

  ON_CALL(*scheduler_, Next(_, _)).WillByDefault(Return(nullptr));

  // This will happen as the controller initializes and realizes it has more
  // work to do but isn't running a job.
  EXPECT_CALL(*scheduler_, Reschedule(_)).Times(1);

  // When the first download is done, it will attempt to clean up and schedule a
  // task.
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(2);

  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Simulate a task start, which should limit our calls to Reschedule() because
  // we are in a task.
  controller_->OnStartScheduledTask(
      DownloadTaskType::DOWNLOAD_TASK,
      base::BindOnce(&DownloadServiceControllerImplTest::NotifyTaskFinished,
                     base::Unretained(this)));

  // Set up new expectations to start a new download.
  ON_CALL(*scheduler_, Next(_, _))
      .WillByDefault(Return(model_->Get(entry2.guid)));

  {
    // We should not reschedule if we still are doing work inside the job.
    EXPECT_CALL(*scheduler_, Reschedule(_)).Times(0);

    // Simulate a download success event, which will trigger the controller to
    // start a new download.
    std::optional<DriverEntry> driver_entry = driver_->Find(entry1.guid);
    EXPECT_TRUE(driver_entry.has_value());
    driver_->NotifyDownloadSucceeded(driver_entry.value());
    task_runner_->RunUntilIdle();
  }

  ON_CALL(*scheduler_, Next(_, _)).WillByDefault(Return(nullptr));

  {
    EXPECT_CALL(*scheduler_, Reschedule(_)).Times(1);

    // Simulate a download success event, which will trigger the controller to
    // end it's task and schedule the task once (because the task is currently
    // running).
    std::optional<DriverEntry> dentry2 = driver_->Find(entry2.guid);
    EXPECT_TRUE(dentry2.has_value());
    driver_->NotifyDownloadSucceeded(dentry2.value());
    task_runner_->RunUntilIdle();
  }
}

TEST_F(DownloadServiceControllerImplTest, CleanupTaskQueuesAfterFinish) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  std::vector<Entry> entries = {entry1, entry2};

  DriverEntry dentry1 =
      BuildDriverEntry(entry1, DriverEntry::State::IN_PROGRESS);
  DriverEntry dentry2 =
      BuildDriverEntry(entry2, DriverEntry::State::IN_PROGRESS);
  std::vector<DriverEntry> dentries = {dentry1, dentry2};

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  // Setup the Configuration.
  config_->max_concurrent_downloads = 2u;
  config_->max_running_downloads = 2u;

  // Setup the controller.
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  driver_->AddTestData(dentries);
  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // No cleanup tasks expected until we stop the job.
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(0);
  controller_->OnStartScheduledTask(
      DownloadTaskType::CLEANUP_TASK,
      base::BindOnce(&DownloadServiceControllerImplTest::NotifyTaskFinished,
                     base::Unretained(this)));

  // Trigger download succeed events, which should not schedule a cleanup until
  // the existing cleanup has finished.
  task_runner_->RunUntilIdle();
  driver_->NotifyDownloadSucceeded(driver_->Find(entry1.guid).value());
  task_runner_->RunUntilIdle();
  driver_->NotifyDownloadSucceeded(driver_->Find(entry2.guid).value());
  task_runner_->RunUntilIdle();

  // Now finish the job.  We expect a cleanup task to be scheduled.
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);
  controller_->OnStopScheduledTask(DownloadTaskType::CLEANUP_TASK);
}

TEST_F(DownloadServiceControllerImplTest,
       PauseNewHighPriorityDownloadDuringNavigation) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  StubSchedulerNext();
  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);

  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  EXPECT_FALSE(driver_->Find(guid).has_value());

  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(resume_delay / 2);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  task_runner_->FastForwardBy(resume_delay);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(resume_delay);

  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_FALSE(driver_->Find(guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       DeviceStatusChangeDuringSettleWindowDoesNotStartEarly) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  const base::TimeDelta half_resume_delay = resume_delay / 2;
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  StubSchedulerNext();
  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(half_resume_delay);
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(resume_delay - half_resume_delay);
  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_FALSE(driver_->Find(guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       InFlightResumableHighPriorityDownloadNotPausedDuringNavigation) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  Entry entry =
      BuildActiveEntry(DownloadClient::TEST, SchedulingParams::Priority::HIGH,
                       /*pause_on_navigation=*/true);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.can_resume = true;
  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));

  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  task_runner_->FastForwardBy(base::TimeDelta());

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  ASSERT_TRUE(driver_->Find(entry.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry.guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       PostponedHighPriorityDownloadStartsAfterMaxDelayCap) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  base::subtle::ScopedTimeClockOverrides time_override(
      []() { return base::Time::FromSecondsSinceUnixEpoch(1'700'000'000); },
      nullptr, nullptr);
  const base::TimeDelta max_delay = kMaxNavigationPostponeDelay.Get();
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  const base::TimeDelta half_resume_delay = resume_delay / 2;
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  StubSchedulerNext();
  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  const base::TimeDelta initial_nav_step = base::Seconds(2);
  task_runner_->FastForwardBy(initial_nav_step);
  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(half_resume_delay);
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  const base::TimeDelta final_margin = base::Milliseconds(100);
  task_runner_->FastForwardBy(max_delay - initial_nav_step - half_resume_delay -
                              final_margin);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(final_margin);
  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_FALSE(driver_->Find(guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       PostponedHighPriorityResumeDoesNotUnpauseNormalDownloadEarly) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  Entry normal_entry =
      BuildActiveEntry(DownloadClient::TEST, SchedulingParams::Priority::NORMAL,
                       /*pause_on_navigation=*/false);
  DriverEntry normal_dentry =
      BuildDriverEntry(normal_entry, DriverEntry::State::IN_PROGRESS);
  normal_dentry.can_resume = true;
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  InitReadyController(
      {normal_entry}, {normal_dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  StubSchedulerNext();
  const std::string high_guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true);
  EXPECT_FALSE(driver_->Find(high_guid).has_value());
  ASSERT_TRUE(driver_->Find(normal_entry.guid).has_value());
  EXPECT_TRUE(driver_->Find(normal_entry.guid)->paused);

  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  task_runner_->FastForwardBy(resume_delay);

  ASSERT_TRUE(driver_->Find(high_guid).has_value());
  EXPECT_FALSE(driver_->Find(high_guid)->paused);
  EXPECT_TRUE(driver_->Find(normal_entry.guid)->paused);

  task_runner_->FastForwardBy(config_->navigation_completion_delay -
                              resume_delay);
  EXPECT_FALSE(driver_->Find(normal_entry.guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       RepeatedNavigationDoesNotRelogSuspendForAlreadyPausedDownload) {
  Entry entry =
      BuildActiveEntry(DownloadClient::TEST, SchedulingParams::Priority::NORMAL,
                       /*pause_on_navigation=*/false);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.can_resume = true;
  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  base::HistogramTester histogram_tester;

  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  task_runner_->FastForwardBy(base::TimeDelta());

  ASSERT_TRUE(driver_->Find(entry.guid).has_value());
  EXPECT_TRUE(driver_->Find(entry.guid)->paused);
  histogram_tester.ExpectBucketCount("Download.Service.Entry.Event",
                                     stats::DownloadEvent::SUSPEND, 1);
  // One ANY and one EXTERNAL_NAVIGATION sample from the initial pause.
  histogram_tester.ExpectTotalCount("Download.Service.PauseReason", 2);
}

TEST_F(DownloadServiceControllerImplTest,
       HighPriorityDownloadNotPausedWhenFeatureDisabled) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_DISABLE_FEATURE,
                              "PauseModelTrial");
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  StubSchedulerNext();
  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);

  EXPECT_TRUE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_FALSE(driver_->Find(guid)->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       PauseOnNavigationFeatureNotQueriedOutsideCollision) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  Entry non_resumable_entry =
      BuildActiveEntry(DownloadClient::TEST, SchedulingParams::Priority::HIGH,
                       /*pause_on_navigation=*/true);
  DriverEntry non_resumable_dentry =
      BuildDriverEntry(non_resumable_entry, DriverEntry::State::IN_PROGRESS);
  non_resumable_dentry.can_resume = false;
  InitReadyController(
      {non_resumable_entry}, {non_resumable_dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  StubSchedulerNext();
  const std::string paused_guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::UNMETERED);
  controller_->PauseDownload(paused_guid);

  // Move an UNMETERED upload download to ACTIVE, then flip to METERED before
  // `OnDownloadReadyToStart()` so it stays `new_download && already_blocked`
  // when navigation starts.
  client3_->set_include_post_body(false);
  std::string blocked_guid;
  client3_->set_on_get_upload_data(
      base::BindLambdaForTesting([&](const std::string& requested_guid) {
        blocked_guid = requested_guid;
        device_status_listener_->NotifyObserver(
            DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
      }));
  EXPECT_EQ(blocked_guid,
            StartFreshDownload(SchedulingParams::Priority::HIGH,
                               /*pause_on_navigation=*/true,
                               SchedulingParams::NetworkRequirements::UNMETERED,
                               DownloadClient::TEST_3));

  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  task_runner_->RunUntilIdle();

  const std::string opt_out_guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/false);
  const std::string ui_priority_guid = StartFreshDownload(
      SchedulingParams::Priority::UI, /*pause_on_navigation=*/true);

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  ASSERT_TRUE(driver_->Find(opt_out_guid).has_value());
  EXPECT_FALSE(driver_->Find(opt_out_guid)->paused);
  ASSERT_TRUE(driver_->Find(ui_priority_guid).has_value());
  EXPECT_FALSE(driver_->Find(ui_priority_guid)->paused);
  ASSERT_TRUE(driver_->Find(non_resumable_entry.guid).has_value());
  EXPECT_FALSE(driver_->Find(non_resumable_entry.guid)->paused);
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(paused_guid)->state);
  EXPECT_EQ(Entry::State::ACTIVE, model_->Get(blocked_guid)->state);
  EXPECT_FALSE(driver_->Find(blocked_guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       RestoredHighPriorityEntryIsNotPostponedOrEnrolled) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  Entry entry =
      BuildActiveEntry(DownloadClient::TEST, SchedulingParams::Priority::HIGH,
                       /*pause_on_navigation=*/true);
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  InitReadyController(
      {entry}, {},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  ASSERT_TRUE(driver_->Find(entry.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry.guid)->paused);
}

// Verifies that an entry's postpone cap is measured from `Entry::create_time`,
// not reset when it waits behind an earlier wave on a metered network.
TEST_F(DownloadServiceControllerImplTest,
       PostponeCapUsesRemainingAgeFromCreateTime) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  const base::TimeDelta max_delay = kMaxNavigationPostponeDelay.Get();
  static base::Time now;
  now = base::Time::FromSecondsSinceUnixEpoch(1'700'000'000);
  base::subtle::ScopedTimeClockOverrides time_override([]() { return now; },
                                                       nullptr, nullptr);
  config_->max_running_downloads = 1u;
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  // Queue two waves while metered so both sit AVAILABLE and accumulate age.
  const std::string wave1_guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::UNMETERED);
  const std::string wave2_guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::UNMETERED);
  ON_CALL(*scheduler_, Next(_, _))
      .WillByDefault(
          [this, wave1_guid, wave2_guid](const Model::EntryList&,
                                         const DeviceStatus& status) -> Entry* {
            for (const std::string& guid : {wave1_guid, wave2_guid}) {
              Entry* entry = model_->Get(guid);
              if (entry && entry->state == Entry::State::AVAILABLE &&
                  status
                      .MeetsCondition(entry->scheduling_params,
                                      config_->download_battery_percentage)
                      .MeetsRequirements()) {
                return entry;
              }
            }
            return nullptr;
          });
  EXPECT_FALSE(driver_->Find(wave1_guid).has_value());
  EXPECT_FALSE(driver_->Find(wave2_guid).has_value());

  // Advance wall clock and task runner by `age`, then unblock on unmetered
  // network so only the remaining `(max_delay - age)` budget is scheduled.
  const base::TimeDelta age = base::Seconds(2);
  now += age;
  task_runner_->FastForwardBy(age);
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(driver_->Find(wave1_guid).has_value());

  task_runner_->FastForwardBy(max_delay - age - base::Milliseconds(100));
  EXPECT_FALSE(driver_->Find(wave1_guid).has_value());

  // Wave 1 starts once its remaining cap expires; wave 2 stays queued behind
  // `max_running_downloads = 1u`.
  task_runner_->FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(driver_->Find(wave1_guid).has_value());
  EXPECT_FALSE(driver_->Find(wave2_guid).has_value());

  // Complete wave 1 after `max_delay` has elapsed since creation; wave 2 must
  // start immediately with no fresh postpone window.
  now += max_delay - age;
  driver_->NotifyDownloadSucceeded(
      BuildDriverEntry(*model_->Get(wave1_guid), DriverEntry::State::COMPLETE));
  task_runner_->RunUntilIdle();

  ASSERT_TRUE(driver_->Find(wave2_guid).has_value());
  EXPECT_FALSE(driver_->Find(wave2_guid)->paused);
}

// Verifies that backward clock skew (`create_time` in the future) clamps the
// navigation postpone cap at `max_delay`.
TEST_F(DownloadServiceControllerImplTest,
       PostponeCapClampedOnBackwardClockSkew) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  const base::TimeDelta max_delay = kMaxNavigationPostponeDelay.Get();
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  const std::string guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::NONE);
  model_->Get(guid)->create_time = base::Time::Now() + base::Minutes(5);
  ON_CALL(*scheduler_, Next(_, _))
      .WillByDefault(
          [this, guid](const Model::EntryList&, const DeviceStatus&) -> Entry* {
            Entry* entry = model_->Get(guid);
            return (entry && entry->state == Entry::State::AVAILABLE) ? entry
                                                                      : nullptr;
          });
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(max_delay - base::Milliseconds(100));
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(driver_->Find(guid).has_value());
}

// Verifies that when a new navigation starts during an async `GetUploadData()`
// callback after settle resume, the entry keeps its original cap deadline
// rather than resetting to a fresh `max_delay`.
TEST_F(DownloadServiceControllerImplTest,
       OnNavigationPostponeResumePreservesRemainingCapAcrossAsyncGap) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  base::subtle::ScopedTimeClockOverrides time_override(
      []() { return base::Time::FromSecondsSinceUnixEpoch(1'700'000'000); },
      nullptr, nullptr);
  const base::TimeDelta max_delay = kMaxNavigationPostponeDelay.Get();
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  config_->max_retry_count = 3u;
  client3_->set_include_post_body(false);
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  // Start an upload-backed download that delays responding to
  // `GetUploadData()`, and inject a re-entrant `START_NAVIGATION` before it
  // finishes preparing.
  StubSchedulerNext();
  const std::string guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::NONE, DownloadClient::TEST_3);
  client3_->SetUploadResponseDelayForGuid(guid, 1);
  bool saw_upload_request = false;
  client3_->set_on_get_upload_data(
      base::BindLambdaForTesting([&](const std::string& requested_guid) {
        if (requested_guid != guid) {
          return;
        }
        client3_->SetUploadResponseDelayForGuid(guid, 0);
        if (!saw_upload_request) {
          saw_upload_request = true;
          navigation_monitor.OnNavigationEvent(
              NavigationEvent::START_NAVIGATION);
        }
      }));
  EXPECT_FALSE(driver_->Find(guid).has_value());

  // Complete navigation and fire settle resume (`resume_delay`); the upload
  // delay triggers the re-entrant navigation and blocks activation again.
  task_runner_->FastForwardBy(base::Seconds(1));
  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(resume_delay + base::Seconds(1));
  EXPECT_TRUE(saw_upload_request);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  // Verify activation occurs at the original deadline (`max_delay` total),
  // not `max_delay` from the second navigation.
  const base::TimeDelta remaining =
      max_delay - base::Seconds(1) - resume_delay - base::Seconds(1);
  task_runner_->FastForwardBy(remaining - base::Milliseconds(100));
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(driver_->Find(guid).has_value());
}

// Verifies that when device criteria block a postponed entry at settle resume
// and a new navigation starts before criteria recover, the original cap
// deadline is preserved.
TEST_F(DownloadServiceControllerImplTest,
       OnNavigationPostponeResumePreservesRemainingCapAcrossCriteriaBlock) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  base::subtle::ScopedTimeClockOverrides time_override(
      []() { return base::Time::FromSecondsSinceUnixEpoch(1'700'000'000); },
      nullptr, nullptr);
  const base::TimeDelta max_delay = kMaxNavigationPostponeDelay.Get();
  const base::TimeDelta resume_delay = kNavigationPostponeResumeDelay.Get();
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);

  StubSchedulerNext();
  const std::string guid = StartFreshDownload(
      SchedulingParams::Priority::HIGH, /*pause_on_navigation=*/true,
      SchedulingParams::NetworkRequirements::UNMETERED);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  // Complete navigation while metered so settle resume cannot start the entry.
  task_runner_->FastForwardBy(base::Seconds(1));
  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  task_runner_->FastForwardBy(resume_delay);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  // Start another navigation before restoring unmetered network so it stays
  // postponed only for the remaining cap budget.
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(driver_->Find(guid).has_value());

  // Verify activation occurs at the original `max_delay` deadline.
  const base::TimeDelta remaining = max_delay - base::Seconds(1) - resume_delay;
  task_runner_->FastForwardBy(remaining - base::Milliseconds(100));
  EXPECT_FALSE(driver_->Find(guid).has_value());

  task_runner_->FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(driver_->Find(guid).has_value());
}

// Verifies that a new navigation arriving between `driver_->Start()` and
// `OnDownloadCreated()` does not postpone, retry, or re-start the download.
TEST_F(DownloadServiceControllerImplTest,
       NavigationDuringAsyncDriverStartDoesNotPostpone) {
  ScopedPauseModelTrial trial(base::FeatureList::OVERRIDE_ENABLE_FEATURE,
                              "PauseModelTrial");
  auto delayed_driver = std::make_unique<DelayedStartTestDownloadDriver>();
  DelayedStartTestDownloadDriver* delayed_driver_ptr = delayed_driver.get();
  RebuildController(std::move(delayed_driver));
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  StubSchedulerNext();

  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  EXPECT_CALL(*client_, OnDownloadFailed(_, _, _)).Times(0);
  navigation_monitor.OnNavigationEvent(NavigationEvent::START_NAVIGATION);
  controller_->PauseDownload(guid);
  controller_->ResumeDownload(guid);
  task_runner_->RunUntilIdle();

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive("PauseModelTrial"));
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
  EXPECT_CALL(*client_, OnDownloadStarted(guid, _, _));
  delayed_driver_ptr->CompletePendingStart(guid);
  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_FALSE(driver_->Find(guid)->paused);

  navigation_monitor.OnNavigationEvent(NavigationEvent::NAVIGATION_COMPLETE);
  task_runner_->FastForwardBy(kNavigationPostponeResumeDelay.Get());
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
}

// Verifies that pausing a download while `driver_->Start()` is awaiting
// `OnDownloadCreated()` applies the pause as soon as `OnDownloadCreated()`
// arrives without triggering a duplicate start.
TEST_F(DownloadServiceControllerImplTest,
       PauseDuringAsyncDriverStartPausesOnDownloadCreated) {
  auto delayed_driver = std::make_unique<DelayedStartTestDownloadDriver>();
  DelayedStartTestDownloadDriver* delayed_driver_ptr = delayed_driver.get();
  RebuildController(std::move(delayed_driver));
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  StubSchedulerNext();

  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
  EXPECT_FALSE(driver_->Find(guid).has_value());

  controller_->PauseDownload(guid);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(Entry::State::PAUSED, model_->Get(guid)->state);
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);

  EXPECT_CALL(*client_, OnDownloadStarted(guid, _, _));
  delayed_driver_ptr->CompletePendingStart(guid);
  ASSERT_TRUE(driver_->Find(guid).has_value());
  EXPECT_TRUE(driver_->Find(guid)->paused);
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);

  controller_->ResumeDownload(guid);
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(driver_->Find(guid)->paused);
}

// Verifies that `OnDownloadCreated()` does not prematurely retry or remove an
// entry whose live driver state already transitioned to `INTERRUPTED` before
// the queued creation callback ran.
TEST_F(DownloadServiceControllerImplTest,
       OnDownloadCreatedDoesNotRetryAlreadyInterruptedEntry) {
  auto delayed_driver = std::make_unique<DelayedStartTestDownloadDriver>();
  DelayedStartTestDownloadDriver* delayed_driver_ptr = delayed_driver.get();
  RebuildController(std::move(delayed_driver));
  InitReadyController(
      {}, {}, DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  StubSchedulerNext();
  const std::string guid = StartFreshDownload(SchedulingParams::Priority::HIGH,
                                              /*pause_on_navigation=*/true);
  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
  ASSERT_NE(nullptr, model_->Get(guid));
  const uint32_t initial_attempt_count = model_->Get(guid)->attempt_count;
  EXPECT_EQ(initial_attempt_count, 1u);

  EXPECT_CALL(*client_, OnDownloadStarted(guid, _, _));
  delayed_driver_ptr->CompletePendingStart(guid,
                                           DriverEntry::State::INTERRUPTED);

  EXPECT_EQ(delayed_driver_ptr->GetStartCount(guid), 1);
  ASSERT_NE(nullptr, model_->Get(guid));
  EXPECT_EQ(model_->Get(guid)->attempt_count, initial_attempt_count);
  EXPECT_EQ(model_->Get(guid)->resumption_count, 0u);
  std::optional<DriverEntry> dentry = driver_->Find(guid);
  ASSERT_TRUE(dentry.has_value());
  EXPECT_EQ(dentry->state, DriverEntry::State::INTERRUPTED);

  EXPECT_CALL(*client_,
              OnDownloadFailed(guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadFailed(*dentry, FailureType::NOT_RECOVERABLE);
  task_runner_->RunUntilIdle();
}

TEST_F(DownloadServiceControllerImplTest,
       BodylessPostFailsImmediatelyWithoutRetry) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.method = "POST";
  entry.has_upload_data = false;

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  InitializeController();
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  std::optional<DriverEntry> dentry = driver_->Find(entry.guid);
  ASSERT_TRUE(dentry.has_value());
  EXPECT_EQ(DriverEntry::State::IN_PROGRESS, dentry->state);
  dentry->done = false;

  // Recoverable failures on non-GET requests without upload bodies must fail
  // immediately rather than retrying as GET via DownloadItemImpl::Resume().
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadFailed(*dentry, FailureType::RECOVERABLE);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(entry.guid));
}

TEST_F(DownloadServiceControllerImplTest,
       CompletionRefreshesUrlChainAndResponseHeadersFromDriver) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.url_chain = {GURL("https://example.com/initial")};
  auto initial_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 405 Method Not Allowed");
  initial_headers->SetHeader("Access-Control-Allow-Origin", "*");
  entry.response_headers = initial_headers;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  auto final_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  dentry.state = DriverEntry::State::COMPLETE;
  dentry.done = true;
  dentry.url_chain = {GURL("https://example.com/final")};
  dentry.response_headers = final_headers;

  CompletionInfo captured_info;
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&captured_info));
  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();

  ASSERT_EQ(1u, captured_info.url_chain.size());
  EXPECT_EQ(GURL("https://example.com/final"), captured_info.url_chain[0]);
  ASSERT_NE(nullptr, captured_info.response_headers);
  EXPECT_EQ(200, captured_info.response_headers->response_code());
  EXPECT_FALSE(
      captured_info.response_headers->HasHeader("Access-Control-Allow-Origin"));
}

TEST_F(DownloadServiceControllerImplTest,
       ActiveBodylessPostIsNotCancelledOrReplayedOnUpdateDriverStates) {
  base::HistogramTester histogram_tester;
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.method = "POST";
  entry.has_upload_data = false;

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadFailed(_, _, _)).Times(0);
  InitializeController();
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  std::optional<DriverEntry> dentry = driver_->Find(entry.guid);
  ASSERT_TRUE(dentry.has_value());
  EXPECT_EQ(DriverEntry::State::IN_PROGRESS, dentry->state);
  EXPECT_FALSE(dentry->paused);
  histogram_tester.ExpectBucketCount("Download.Service.Entry.Event",
                                     stats::DownloadEvent::START, 1);

  // Trigger UpdateDriverStates() while the bodyless POST is actively running.
  // It must not be cancelled or restarted.
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->RunUntilIdle();

  dentry = driver_->Find(entry.guid);
  ASSERT_TRUE(dentry.has_value());
  EXPECT_EQ(DriverEntry::State::IN_PROGRESS, dentry->state);
  EXPECT_FALSE(dentry->paused);
  histogram_tester.ExpectBucketCount("Download.Service.Entry.Event",
                                     stats::DownloadEvent::START, 1);
}

TEST_F(DownloadServiceControllerImplTest,
       ResolveInitialRequestStatesRemovesInProgressBodylessPostDriverEntry) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.method = "POST";
  entry.has_upload_data = false;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(_, _)).Times(0);

  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  driver_->AddTestData({dentry});
  driver_->MakeReady();
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  task_runner_->RunUntilIdle();

  // Like upload entries in StartupRecoveryForUploadEntries, an in-progress
  // bodyless POST transitions to COMPLETE and removes its driver entry so
  // startup never resumes it as GET.
  ASSERT_NE(nullptr, model_->Get(entry.guid));
  EXPECT_EQ(Entry::State::COMPLETE, model_->Get(entry.guid)->state);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       FailureRefreshesUrlChainAndResponseHeadersFromDriver) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.url_chain = {GURL("https://example.com/initial")};
  auto initial_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 405 Method Not Allowed");
  initial_headers->SetHeader("Access-Control-Allow-Origin", "*");
  entry.response_headers = initial_headers;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  auto final_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 500 Error");
  dentry.state = DriverEntry::State::INTERRUPTED;
  dentry.done = true;
  dentry.url_chain = {GURL("https://example.com/final_error")};
  dentry.response_headers = final_headers;

  CompletionInfo captured_info;
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .WillOnce(SaveArg<1>(&captured_info));
  driver_->NotifyDownloadFailed(dentry, FailureType::NOT_RECOVERABLE);
  task_runner_->RunUntilIdle();

  ASSERT_EQ(1u, captured_info.url_chain.size());
  EXPECT_EQ(GURL("https://example.com/final_error"),
            captured_info.url_chain[0]);
  ASSERT_NE(nullptr, captured_info.response_headers);
  EXPECT_EQ(500, captured_info.response_headers->response_code());
  EXPECT_FALSE(
      captured_info.response_headers->HasHeader("Access-Control-Allow-Origin"));
}

TEST_F(DownloadServiceControllerImplTest,
       SanitizesEntriesWithUnexpectedPathsOnStartup) {
  const base::FilePath download_dir(kDownloadDirPath);

  Entry valid_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  valid_entry.target_file_path = download_dir.AppendASCII(valid_entry.guid);
  valid_entry.completion_time = base::Time::Now();
  valid_entry.last_cleanup_check_time = valid_entry.completion_time;
  valid_entry.bytes_downloaded = 64u;

  Entry outside_dir_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  outside_dir_entry.target_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/sample_file"));
  outside_dir_entry.completion_time = base::Time::Now() + base::Days(365);
  outside_dir_entry.last_cleanup_check_time = outside_dir_entry.completion_time;
  outside_dir_entry.bytes_downloaded = 64u;

  Entry parent_ref_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  parent_ref_entry.target_file_path =
      download_dir.Append(FILE_PATH_LITERAL("../sample_file"));
  parent_ref_entry.completion_time = base::Time::Now();
  parent_ref_entry.last_cleanup_check_time = parent_ref_entry.completion_time;

  Entry subdir_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  subdir_entry.target_file_path =
      download_dir.Append(FILE_PATH_LITERAL("nested"))
          .AppendASCII(subdir_entry.guid);
  subdir_entry.completion_time = base::Time::Now();
  subdir_entry.last_cleanup_check_time = subdir_entry.completion_time;

  Entry invalid_guid_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  invalid_guid_entry.guid = "../invalid_guid";
  invalid_guid_entry.target_file_path = download_dir.AppendASCII("sample");
  invalid_guid_entry.completion_time = base::Time::Now();
  invalid_guid_entry.last_cleanup_check_time =
      invalid_guid_entry.completion_time;

  Entry mismatched_driver_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  mismatched_driver_entry.target_file_path =
      download_dir.AppendASCII(mismatched_driver_entry.guid);
  DriverEntry mismatched_dentry = BuildDriverEntry(
      mismatched_driver_entry, DriverEntry::State::INTERRUPTED);
  mismatched_dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/in_progress_file"));

  Entry orphaned_outside_entry = test::BuildBasicEntry(Entry::State::COMPLETE);
  orphaned_outside_entry.client = DownloadClient::INVALID;
  orphaned_outside_entry.target_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/orphaned_file"));

  Entry cross_entry_target = test::BuildBasicEntry(Entry::State::COMPLETE);
  cross_entry_target.target_file_path =
      download_dir.AppendASCII(valid_entry.guid);
  cross_entry_target.completion_time = base::Time::Now();
  cross_entry_target.last_cleanup_check_time =
      cross_entry_target.completion_time;

  Entry invalid_header_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  invalid_header_entry.target_file_path =
      download_dir.AppendASCII(invalid_header_entry.guid);
  invalid_header_entry.request_params.request_headers.SetHeader(
      net::HttpRequestHeaders::kRange, "bytes=invalid-range");

  std::vector<Entry> entries = {valid_entry,
                                outside_dir_entry,
                                parent_ref_entry,
                                subdir_entry,
                                invalid_guid_entry,
                                mismatched_driver_entry,
                                orphaned_outside_entry,
                                cross_entry_target,
                                invalid_header_entry};

  EXPECT_CALL(*file_monitor_, DeleteFiles(testing::IsEmpty(),
                                          stats::FileCleanupReason::ORPHANED))
      .Times(1);

  std::vector<DownloadMetaData> initialized_downloads;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _))
      .WillOnce(SaveArg<1>(&initialized_downloads));

  InitializeController();
  driver_->AddTestData(std::vector<DriverEntry>{mismatched_dentry});
  driver_->MakeReady();
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>(entries));
  file_monitor_->TriggerInit(true);
  task_runner_->RunUntilIdle();

  ASSERT_EQ(1u, initialized_downloads.size());
  EXPECT_EQ(valid_entry.guid, initialized_downloads[0].guid);
  ASSERT_TRUE(initialized_downloads[0].completion_info.has_value());
  EXPECT_EQ(valid_entry.target_file_path,
            initialized_downloads[0].completion_info->path);

  EXPECT_NE(nullptr, model_->Get(valid_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(outside_dir_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(parent_ref_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(subdir_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(invalid_guid_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(mismatched_driver_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(orphaned_outside_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(cross_entry_target.guid));
  EXPECT_EQ(nullptr, model_->Get(invalid_header_entry.guid));
  EXPECT_TRUE(driver_->Find(mismatched_driver_entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest, StartDownloadRejectsInvalidGuid) {
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitializeController();
  store_->TriggerInit(true, std::make_unique<std::vector<Entry>>());
  file_monitor_->TriggerInit(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  DownloadParams params = MakeDownloadParams();
  params.guid = "../invalid_guid";
  EXPECT_CALL(*this, StartCallback(params.guid,
                                   DownloadParams::StartResult::INTERNAL_ERROR))
      .Times(1);
  controller_->StartDownload(std::move(params));
  task_runner_->RunUntilIdle();

  EXPECT_EQ(nullptr, model_->Get("../invalid_guid"));
}

TEST_F(DownloadServiceControllerImplTest,
       CompletionRejectsDriverPathOutsideDownloadDir) {
  base::HistogramTester histogram_tester;
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(entry.guid);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  dentry.state = DriverEntry::State::COMPLETE;
  dentry.done = true;
  dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/secret_file"));

  EXPECT_CALL(*client_, OnDownloadSucceeded(_, _)).Times(0);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(entry.guid));
  // Driver entry must NOT be removed because its path lies outside download
  // dir.
  EXPECT_TRUE(driver_->Find(entry.guid).has_value());
  // UMA must log FAIL once and never SUCCEED.
  histogram_tester.ExpectBucketCount("Download.Service.Finish.Type",
                                     CompletionType::SUCCEED, 0);
  histogram_tester.ExpectBucketCount("Download.Service.Finish.Type",
                                     CompletionType::FAIL, 1);
}

TEST_F(DownloadServiceControllerImplTest,
       UpdateDriverStateRejectsDriverPathOutsideDownloadDir) {
  base::HistogramTester histogram_tester;
  Entry entry = test::BuildBasicEntry(Entry::State::PAUSED);
  entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(entry.guid);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.paused = true;

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Mutate the driver entry path outside `kDownloadDirPath` before resuming,
  // and exhaust retry/resumption counters so validation must run before
  // retry-limit accounting.
  model_->Get(entry.guid)->attempt_count = 100;
  model_->Get(entry.guid)->resumption_count = 100;
  dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.bin"));
  driver_->Remove(entry.guid, /*remove_file=*/false);
  driver_->AddTestData({dentry});

  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  controller_->ResumeDownload(entry.guid);
  task_runner_->RunUntilIdle();

  EXPECT_EQ(nullptr, model_->Get(entry.guid));
  // External driver item must NOT be resumed or removed.
  std::optional<DriverEntry> remaining = driver_->Find(entry.guid);
  ASSERT_TRUE(remaining.has_value());
  EXPECT_EQ(DriverEntry::State::INTERRUPTED, remaining->state);
  EXPECT_TRUE(remaining->paused);
  histogram_tester.ExpectBucketCount("Download.Service.Finish.Type",
                                     CompletionType::FAIL, 1);
}

TEST_F(DownloadServiceControllerImplTest,
       CompletionFailsWhenDriverEntryMissing) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(entry.guid);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  driver_->Remove(entry.guid, /*remove_file=*/false);
  dentry.state = DriverEntry::State::COMPLETE;
  dentry.done = true;

  EXPECT_CALL(*client_, OnDownloadSucceeded(_, _)).Times(0);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  static_cast<DownloadDriver::Client*>(controller_.get())
      ->OnDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(entry.guid));
}

TEST_F(DownloadServiceControllerImplTest,
       OnDownloadReadyToStartValidatesPaths) {
  const base::FilePath download_dir(kDownloadDirPath);
  Entry empty_target = test::BuildBasicEntry(Entry::State::PAUSED);
  Entry invalid_target = test::BuildBasicEntry(Entry::State::PAUSED);
  invalid_target.target_file_path =
      download_dir.AppendASCII(invalid_target.guid);
  Entry invalid_driver = test::BuildBasicEntry(Entry::State::PAUSED);
  invalid_driver.target_file_path =
      download_dir.AppendASCII(invalid_driver.guid);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  store_->TriggerInit(true,
                      std::make_unique<std::vector<Entry>>(std::vector<Entry>{
                          empty_target, invalid_target, invalid_driver}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Empty `target_file_path` synthesizes `<download_dir>/<guid>`.
  controller_->ResumeDownload(empty_target.guid);
  task_runner_->RunUntilIdle();
  std::optional<DriverEntry> started = driver_->Find(empty_target.guid);
  ASSERT_TRUE(started.has_value());
  EXPECT_EQ(download_dir.AppendASCII(empty_target.guid),
            started->current_file_path);

  // Invalid `target_file_path` fails before calling `driver_->Start()`.
  EXPECT_CALL(*client_, OnDownloadFailed(invalid_target.guid, _,
                                         Client::FailureReason::NETWORK))
      .Times(1);
  controller_->ResumeDownload(invalid_target.guid);
  model_->Get(invalid_target.guid)->target_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/bad"));
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(invalid_target.guid));
  EXPECT_FALSE(driver_->Find(invalid_target.guid).has_value());

  // Existing driver entry outside `download_dir` fails without resume/remove.
  DriverEntry bad_dentry =
      BuildDriverEntry(invalid_driver, DriverEntry::State::INTERRUPTED);
  bad_dentry.paused = true;
  bad_dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.bin"));
  EXPECT_CALL(*client_, OnDownloadFailed(invalid_driver.guid, _,
                                         Client::FailureReason::NETWORK))
      .Times(1);
  controller_->ResumeDownload(invalid_driver.guid);
  driver_->AddTestData({bad_dentry});
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(invalid_driver.guid));
  std::optional<DriverEntry> remaining = driver_->Find(invalid_driver.guid);
  ASSERT_TRUE(remaining.has_value());
  EXPECT_TRUE(remaining->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       DistinguishesCompleteAndInProgressPathsInDownloadDir) {
  const base::FilePath download_dir(kDownloadDirPath);
  Entry entry = test::BuildBasicEntry(Entry::State::PAUSED);
  entry.target_file_path = download_dir.AppendASCII(entry.guid);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.paused = true;
  dentry.current_file_path =
      download_dir.AppendASCII("Unconfirmed 42.crdownload");

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  // Intermediate filename inside `download_dir` is allowed while not COMPLETE.
  controller_->ResumeDownload(entry.guid);
  task_runner_->RunUntilIdle();
  std::optional<DriverEntry> resumed = driver_->Find(entry.guid);
  ASSERT_TRUE(resumed.has_value());
  EXPECT_FALSE(resumed->paused);

  // Mismatched filename inside `download_dir` is rejected on COMPLETE.
  dentry.state = DriverEntry::State::COMPLETE;
  dentry.done = true;
  dentry.current_file_path = download_dir.AppendASCII("other_guid");
  EXPECT_CALL(*client_, OnDownloadSucceeded(_, _)).Times(0);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();
  EXPECT_EQ(nullptr, model_->Get(entry.guid));
  EXPECT_TRUE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       ChangeDownloadCriteriaHandlesInvalidDriverPath) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.target_file_path =
      base::FilePath(kDownloadDirPath).AppendASCII(entry.guid);
  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.paused = false;

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  driver_->AddTestData({dentry});
  store_->TriggerInit(
      true, std::make_unique<std::vector<Entry>>(std::vector<Entry>{entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.bin"));
  driver_->Remove(entry.guid, /*remove_file=*/false);
  driver_->AddTestData({dentry});

  SchedulingParams new_params = entry.scheduling_params;
  new_params.priority = SchedulingParams::Priority::HIGH;
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  controller_->ChangeDownloadCriteria(entry.guid, new_params);
  task_runner_->RunUntilIdle();

  EXPECT_EQ(nullptr, model_->Get(entry.guid));
  EXPECT_TRUE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       UpdateDriverStatesHandlesMidIterationRemoval) {
  const base::FilePath download_dir(kDownloadDirPath);

  // Ordered GUIDs ensure deterministic `model_->PeekEntries()` order.
  Entry invalid_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  invalid_entry.guid = "a-invalid";
  invalid_entry.target_file_path = download_dir.AppendASCII(invalid_entry.guid);
  invalid_entry.scheduling_params.network_requirements =
      SchedulingParams::NetworkRequirements::UNMETERED;
  DriverEntry invalid_dentry =
      BuildDriverEntry(invalid_entry, DriverEntry::State::INTERRUPTED);
  invalid_dentry.paused = true;

  Entry promoted_entry = test::BuildBasicEntry(Entry::State::AVAILABLE);
  promoted_entry.guid = "b-promoted-invalid";
  promoted_entry.target_file_path =
      download_dir.AppendASCII(promoted_entry.guid);
  promoted_entry.scheduling_params.network_requirements =
      SchedulingParams::NetworkRequirements::UNMETERED;

  Entry valid_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  valid_entry.guid = "c-valid";
  valid_entry.target_file_path = download_dir.AppendASCII(valid_entry.guid);
  valid_entry.scheduling_params.network_requirements =
      SchedulingParams::NetworkRequirements::UNMETERED;
  DriverEntry valid_dentry =
      BuildDriverEntry(valid_entry, DriverEntry::State::INTERRUPTED);
  valid_dentry.paused = true;
  valid_dentry.current_file_path = valid_entry.target_file_path;

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::METERED));
  InitializeController();
  driver_->AddTestData({invalid_dentry, valid_dentry});
  store_->TriggerInit(true,
                      std::make_unique<std::vector<Entry>>(std::vector<Entry>{
                          invalid_entry, promoted_entry, valid_entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  invalid_dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim_a.bin"));
  driver_->Remove(invalid_entry.guid, /*remove_file=*/false);
  DriverEntry promoted_dentry =
      BuildDriverEntry(promoted_entry, DriverEntry::State::INTERRUPTED);
  promoted_dentry.paused = true;
  promoted_dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim_b.bin"));
  driver_->AddTestData({invalid_dentry, promoted_dentry});

  EXPECT_CALL(*scheduler_, Next(_, _))
      .WillOnce(Return(model_->Get(promoted_entry.guid)))
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(*client_, OnDownloadFailed(invalid_entry.guid, _,
                                         Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*client_, OnDownloadFailed(promoted_entry.guid, _,
                                         Client::FailureReason::NETWORK))
      .Times(1);
  device_status_listener_->NotifyObserver(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->RunUntilIdle();

  EXPECT_EQ(nullptr, model_->Get(invalid_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(promoted_entry.guid));
  EXPECT_TRUE(driver_->Find(invalid_entry.guid).has_value());
  EXPECT_TRUE(driver_->Find(promoted_entry.guid).has_value());
  EXPECT_NE(nullptr, model_->Get(valid_entry.guid));
  std::optional<DriverEntry> valid_after = driver_->Find(valid_entry.guid);
  ASSERT_TRUE(valid_after.has_value());
  EXPECT_FALSE(valid_after->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       KillTimedOutDownloadsHandlesReentrantRemoval) {
  const base::FilePath download_dir(kDownloadDirPath);

  Entry expired_entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  expired_entry.guid = "a-expired";
  expired_entry.target_file_path = download_dir.AppendASCII(expired_entry.guid);
  DriverEntry expired_dentry =
      BuildDriverEntry(expired_entry, DriverEntry::State::IN_PROGRESS);

  Entry promoted_entry = test::BuildBasicEntry(Entry::State::AVAILABLE);
  promoted_entry.guid = "b-promoted-invalid";
  promoted_entry.target_file_path =
      download_dir.AppendASCII(promoted_entry.guid);

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  device_status_listener_->SetDeviceStatus(
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  InitializeController();
  driver_->AddTestData({expired_dentry});
  store_->TriggerInit(true,
                      std::make_unique<std::vector<Entry>>(
                          std::vector<Entry>{expired_entry, promoted_entry}));
  file_monitor_->TriggerInit(true);
  store_->AutomaticallyTriggerAllFutureCallbacks(true);
  driver_->MakeReady();
  task_runner_->RunUntilIdle();

  const base::Time past = base::Time::Now() - base::Seconds(5);
  model_->Get(expired_entry.guid)->scheduling_params.cancel_time = past;
  model_->Get(promoted_entry.guid)->scheduling_params.cancel_time = past;
  DriverEntry promoted_dentry =
      BuildDriverEntry(promoted_entry, DriverEntry::State::INTERRUPTED);
  promoted_dentry.paused = true;
  promoted_dentry.current_file_path =
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.bin"));
  driver_->AddTestData({promoted_dentry});

  EXPECT_CALL(*scheduler_, Next(_, _))
      .WillOnce(Return(model_->Get(promoted_entry.guid)))
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(*client_, OnDownloadFailed(expired_entry.guid, _,
                                         Client::FailureReason::TIMEDOUT))
      .Times(1);
  EXPECT_CALL(*client_, OnDownloadFailed(promoted_entry.guid, _,
                                         Client::FailureReason::NETWORK))
      .Times(1);
  DownloadParams params = MakeDownloadParams();
  params.guid = "c-new";
  EXPECT_CALL(*this,
              StartCallback(params.guid, DownloadParams::StartResult::ACCEPTED))
      .Times(1);
  controller_->StartDownload(std::move(params));
  task_runner_->RunUntilIdle();

  EXPECT_EQ(nullptr, model_->Get(expired_entry.guid));
  EXPECT_EQ(nullptr, model_->Get(promoted_entry.guid));
  EXPECT_TRUE(driver_->Find(promoted_entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersAndUrlChainOnNonPartialSuccess) {
  static constexpr char kRetryHeader[] = "X-Retry";
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kRetryUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kRetryHeader, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();

  EXPECT_EQ(completion_info.url_chain, std::vector<GURL>({GURL(kRetryUrl)}));
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRetryHeader, "1"));
  EXPECT_FALSE(completion_info.response_headers->HasHeader(
      kAccessControlAllowOriginHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       KeepsInitialHeadersOnPartialContentSuccess) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->RunUntilIdle();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(), net::HTTP_OK);
  EXPECT_TRUE(completion_info.response_headers->HasHeaderValue(
      kAccessControlAllowOriginHeader, "*"));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnPartialContentWhenUrlChainChanges) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl), GURL(kRedirectedUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, dentry.url_chain);
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnPartialContentWhenEntryUrlChainEmpty) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain.clear();
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, dentry.url_chain);
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnSameUrlPartialRestartFromZero) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kFullRestartContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, dentry.url_chain);
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnSameUrlPartialContentAfterErrorStatus) {
  static constexpr char kPartialAfterErrorHeader[] = "X-Partial-After-Error";
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "404 Not Found")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kPartialAfterErrorHeader, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, dentry.url_chain);
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(completion_info.response_headers->HasHeaderValue(
      kPartialAfterErrorHeader, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnSameUrlPartialContentWithoutContentRange) {
  static constexpr char kNoRange206Header[] = "X-No-Range-206";
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers = net::HttpResponseHeaders::Builder(
                                net::HttpVersion(1, 1), "206 Partial Content")
                                .AddHeader(kAccessControlAllowOriginHeader, "*")
                                .AddHeader(kNoRange206Header, "1")
                                .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, dentry.url_chain);
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kNoRange206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       FailedDownloadPreservesInitialHeadersOnPartialContinuation) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .WillOnce(SaveArg<1>(&completion_info));

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  dentry.state = DriverEntry::State::INTERRUPTED;
  dentry.done = true;
  driver_->NotifyDownloadFailed(dentry, FailureType::NOT_RECOVERABLE);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(), net::HTTP_OK);
  EXPECT_TRUE(completion_info.response_headers->HasHeaderValue(
      kAccessControlAllowOriginHeader, "*"));
  EXPECT_FALSE(completion_info.response_headers->HasHeader(kRestart206Header));
}

TEST_F(DownloadServiceControllerImplTest,
       FailedDownloadRefreshesHeadersOnPartialRestartFromZero) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kFullRestartContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .WillOnce(SaveArg<1>(&completion_info));

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  dentry.state = DriverEntry::State::INTERRUPTED;
  dentry.done = true;
  driver_->NotifyDownloadFailed(dentry, FailureType::NOT_RECOVERABLE);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       FailsClosedWhenCustomParamsClientOmitsInitiator) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_isolation_info(
      net::IsolationInfo::CreateForInternalRequest(origin));

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*task_scheduler_, CancelTask(DownloadTaskType::CLEANUP_TASK))
      .Times(testing::AnyNumber());

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(model_->Get(entry.guid), nullptr);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       FailsClosedWhenCustomParamsClientOmitsIsolationInfo) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_initiator(origin);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*task_scheduler_, CancelTask(DownloadTaskType::CLEANUP_TASK))
      .Times(testing::AnyNumber());

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(model_->Get(entry.guid), nullptr);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       FailsClosedWhenCustomParamsClientProvidesEmptyIsolationInfo) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_initiator(origin);
  client3_->set_custom_isolation_info(net::IsolationInfo());

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*task_scheduler_, CancelTask(DownloadTaskType::CLEANUP_TASK))
      .Times(testing::AnyNumber());

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(model_->Get(entry.guid), nullptr);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(
    DownloadServiceControllerImplTest,
    FailsClosedWhenCustomParamsClientUsesNavigateModeWithoutSecurityContext) {
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode =
      network::mojom::RequestMode::kNavigate;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*task_scheduler_, CancelTask(DownloadTaskType::CLEANUP_TASK))
      .Times(testing::AnyNumber());

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(model_->Get(entry.guid), nullptr);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       FailsClosedOnFreshStartWhenCustomParamsClientOmitsSecurityContext) {
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_, OnDownloadStarted(_, _, _)).Times(0);
  EXPECT_CALL(*client3_,
              OnDownloadFailed(entry.guid, _, Client::FailureReason::NETWORK))
      .Times(1);
  EXPECT_CALL(*task_scheduler_, CancelTask(DownloadTaskType::CLEANUP_TASK))
      .Times(testing::AnyNumber());

  InitReadyController(
      {entry}, {},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(model_->Get(entry.guid), nullptr);
  EXPECT_FALSE(driver_->Find(entry.guid).has_value());
}

TEST_F(DownloadServiceControllerImplTest,
       ResumesDownloadWhenCustomParamsClientSuppliesSecurityContext) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  const net::IsolationInfo isolation_info =
      net::IsolationInfo::CreateForInternalRequest(origin);
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_initiator(origin);
  client3_->set_custom_isolation_info(isolation_info);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_, OnDownloadFailed(_, _, _)).Times(0);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  Entry* stored_entry = model_->Get(entry.guid);
  ASSERT_NE(stored_entry, nullptr);
  EXPECT_EQ(stored_entry->request_params.initiator, origin);
  ASSERT_TRUE(stored_entry->request_params.isolation_info.has_value());
  EXPECT_FALSE(stored_entry->request_params.isolation_info->IsEmpty());

  std::optional<DriverEntry> resumed_entry = driver_->Find(entry.guid);
  ASSERT_TRUE(resumed_entry.has_value());
  EXPECT_FALSE(resumed_entry->paused);
}

TEST_F(DownloadServiceControllerImplTest,
       StartsFreshDownloadWhenCustomParamsClientSuppliesSecurityContext) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  const net::IsolationInfo isolation_info =
      net::IsolationInfo::CreateForInternalRequest(origin);
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_initiator(origin);
  client3_->set_custom_isolation_info(isolation_info);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_, OnDownloadStarted(entry.guid, _, _)).Times(1);
  EXPECT_CALL(*client3_, OnDownloadFailed(_, _, _)).Times(0);

  InitReadyController(
      {entry}, {},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_NE(model_->Get(entry.guid), nullptr);
  std::optional<DriverEntry> started_entry = driver_->Find(entry.guid);
  ASSERT_TRUE(started_entry.has_value());
  EXPECT_EQ(started_entry->state, DriverEntry::State::IN_PROGRESS);
}

TEST_F(DownloadServiceControllerImplTest,
       MultiResumeViaOnDownloadUpdatedPersistsAndPreservesV2Headers) {
  static constexpr char kVersionHeader[] = "X-Version";
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kVersionHeader, "v1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers = entry.response_headers;

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  const size_t initial_updates = store_->updated_entries().size();

  // First update carries a restarted 200 (v2) response, which refreshes the
  // persisted entry metadata.
  auto v2_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kVersionHeader, "v2")
          .Build();
  dentry.response_headers = v2_headers;
  driver_->NotifyDownloadUpdate(dentry);
  EXPECT_EQ(store_->updated_entries().size(), initial_updates + 1);
  ASSERT_TRUE(model_->Get(entry.guid)->response_headers);
  EXPECT_TRUE(model_->Get(entry.guid)
                  ->response_headers->HasHeaderValue(kVersionHeader, "v2"));

  // Second update with identical v2 headers (different object, same raw
  // headers) must not trigger a redundant store write.
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kVersionHeader, "v2")
          .Build();
  dentry.bytes_downloaded = 512;
  driver_->NotifyDownloadUpdate(dentry);
  EXPECT_EQ(store_->updated_entries().size(), initial_updates + 1);

  // Subsequent compatible 206 continuation completes with v2 headers.
  dentry.state = DriverEntry::State::COMPLETE;
  dentry.done = true;
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();
  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(), net::HTTP_OK);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kVersionHeader, "v2"));
}

TEST_F(DownloadServiceControllerImplTest,
       MultiResumeViaRecoverableOnDownloadFailedPersistsAndPreservesV2Headers) {
  static constexpr char kVersionHeader[] = "X-Version";
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kVersionHeader, "v1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers = entry.response_headers;

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  const size_t initial_updates = store_->updated_entries().size();

  DriverEntry dentry_v2_restart = dentry;
  dentry_v2_restart.state = DriverEntry::State::INTERRUPTED;
  dentry_v2_restart.done = false;
  dentry_v2_restart.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kVersionHeader, "v2")
          .Build();
  driver_->NotifyDownloadFailed(dentry_v2_restart, FailureType::RECOVERABLE);
  EXPECT_EQ(store_->updated_entries().size(), initial_updates + 1);
  ASSERT_TRUE(store_->LastUpdatedEntry()->response_headers);
  EXPECT_TRUE(store_->LastUpdatedEntry()->response_headers->HasHeaderValue(
      kVersionHeader, "v2"));

  // Compatible 206 continuation after recovery preserves v2 headers.
  DriverEntry dentry_done = dentry_v2_restart;
  dentry_done.state = DriverEntry::State::COMPLETE;
  dentry_done.done = true;
  dentry_done.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();
  driver_->NotifyDownloadSucceeded(dentry_done);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(), net::HTTP_OK);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kVersionHeader, "v2"));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnPartialContentWhenDriverUrlChainEmpty) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kInitialMarkerHeader, "1")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain.clear();
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, std::vector<GURL>({GURL(kInitialUrl)}));
  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_FALSE(
      completion_info.response_headers->HasHeader(kInitialMarkerHeader));
}

TEST_F(DownloadServiceControllerImplTest,
       ClearsStaleHeadersWhenUrlChainChangesWithNullResponseHeaders) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kRetryUrl)};
  dentry.response_headers = nullptr;

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(completion_info.url_chain, std::vector<GURL>({GURL(kRetryUrl)}));
  EXPECT_FALSE(completion_info.response_headers);
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnSameUrlPartialContinuationDroppingAcao) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_FALSE(completion_info.response_headers->HasHeader(
      kAccessControlAllowOriginHeader));
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
}

TEST_F(DownloadServiceControllerImplTest,
       RefreshesHeadersOnSameUrlPartialContinuationWithConflictingETag) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kInitialUrl);
  entry.url_chain = {GURL(kInitialUrl)};
  entry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader("ETag", "\"v1\"")
          .Build();

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::IN_PROGRESS);
  dentry.url_chain = {GURL(kInitialUrl)};
  dentry.response_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeader, "*")
          .AddHeader("ETag", "\"v2\"")
          .AddHeader(kRestart206Header, "1")
          .Build();

  CompletionInfo completion_info;
  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client_, OnDownloadSucceeded(entry.guid, _))
      .WillOnce(SaveArg<1>(&completion_info));
  EXPECT_CALL(*task_scheduler_,
              ScheduleTask(DownloadTaskType::CLEANUP_TASK, _, _, _, _, _))
      .Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));

  driver_->NotifyDownloadSucceeded(dentry);
  task_runner_->FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(completion_info.response_headers);
  EXPECT_EQ(completion_info.response_headers->response_code(),
            net::HTTP_PARTIAL_CONTENT);
  EXPECT_TRUE(
      completion_info.response_headers->HasHeaderValue(kRestart206Header, "1"));
  EXPECT_EQ(completion_info.response_headers->GetNormalizedHeader("ETag"),
            "\"v2\"");
}

TEST_F(DownloadServiceControllerImplTest,
       ResumeWithFactoryPropagatesFetchRequestMode) {
  const url::Origin origin = url::Origin::Create(GURL(kExampleOriginUrl));
  const net::IsolationInfo isolation_info =
      net::IsolationInfo::CreateForInternalRequest(origin);
  client3_->set_requires_custom_request_parameters(true);
  client3_->set_include_post_body(false);
  client3_->set_custom_initiator(origin);
  client3_->set_custom_isolation_info(isolation_info);

  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.client = DownloadClient::TEST_3;
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  entry.request_params.initiator = std::nullopt;
  entry.request_params.isolation_info = std::nullopt;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client3_, OnServiceInitialized(false, _)).Times(1);
  EXPECT_CALL(*client3_, OnDownloadFailed(_, _, _)).Times(0);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(driver_->last_resume_fetch_request_mode(),
            network::mojom::RequestMode::kCors);
}

TEST_F(DownloadServiceControllerImplTest,
       DirectResumeViaUpdateDriverStatePropagatesFetchRequestMode) {
  Entry entry = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry.request_params.url = GURL(kExampleFileUrl);
  entry.request_params.fetch_request_mode = network::mojom::RequestMode::kCors;

  DriverEntry dentry = BuildDriverEntry(entry, DriverEntry::State::INTERRUPTED);
  dentry.can_resume = true;
  dentry.paused = true;

  EXPECT_CALL(*client_, OnServiceInitialized(false, _)).Times(1);

  InitReadyController(
      {entry}, {dentry},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardUntilNoTasksRemain();

  EXPECT_EQ(driver_->last_resume_fetch_request_mode(),
            network::mojom::RequestMode::kCors);
}

// A client can cancel downloads synchronously from GetUploadData(), e.g.
// Background Fetch aborting a job whose service worker is gone. The cancelled
// entries are freed, and the controller must not touch them afterwards.
TEST_F(DownloadServiceControllerImplTest,
       ClientCancelsDownloadsFromGetUploadData) {
  Entry entry1 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry1.client = DownloadClient::TEST_3;
  Entry entry2 = test::BuildBasicEntry(Entry::State::ACTIVE);
  entry2.client = DownloadClient::TEST_3;
  config_->max_concurrent_downloads = 8u;
  config_->max_running_downloads = 8u;

  // Like aborting a Background Fetch job, cancel every download of the client
  // the first time it is asked for upload data.
  bool cancelled = false;
  client3_->set_on_get_upload_data(
      base::BindLambdaForTesting([&](const std::string& guid) {
        if (cancelled) {
          return;
        }
        cancelled = true;
        controller_->CancelDownload(entry1.guid);
        controller_->CancelDownload(entry2.guid);
      }));

  EXPECT_CALL(*client3_, OnDownloadFailed(entry1.guid, _,
                                          Client::FailureReason::CANCELLED))
      .Times(1);
  EXPECT_CALL(*client3_, OnDownloadFailed(entry2.guid, _,
                                          Client::FailureReason::CANCELLED))
      .Times(1);

  // No driver entries: on start-up both ACTIVE entries go through
  // PrepareToStartDownload(), which asks the client for upload data.
  InitReadyController(
      {entry1, entry2}, {},
      DeviceStatus(BatteryStatus::CHARGING, NetworkStatus::UNMETERED));
  task_runner_->FastForwardBy(base::Seconds(10));

  EXPECT_TRUE(cancelled);
  EXPECT_EQ(nullptr, model_->Get(entry1.guid));
  EXPECT_EQ(nullptr, model_->Get(entry2.guid));
  EXPECT_FALSE(driver_->Find(entry1.guid).has_value());
  EXPECT_FALSE(driver_->Find(entry2.guid).has_value());
}

}  // namespace download
