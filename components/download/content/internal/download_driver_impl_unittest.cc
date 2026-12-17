// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/internal/download_driver_impl.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_simple_task_runner.h"
#include "base/uuid.h"
#include "components/download/content/public/all_download_item_notifier.h"
#include "components/download/internal/background_service/test/mock_download_driver_client.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/mock_simple_download_manager.h"
#include "content/public/test/fake_download_item.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::NiceMock;
using testing::Return;

namespace download {

namespace {

ACTION_P(PopulateVector, items) {
  arg0->insert(arg0->begin(), items.begin(), items.end());
}

const char kFakeGuid[] = "fake_guid";
const char kFakeURL[] = "https://www.example.com/kale";
constexpr base::FilePath::CharType kTestStorageDir[] =
    FILE_PATH_LITERAL("/test/storage_files");

// Matcher to compare driver entries. Not all the memeber fields are compared.
// Currently no comparison in non test code, so no operator== override for
// driver entry.
MATCHER_P(DriverEntryEqual, entry, "") {
  return entry.guid == arg.guid && entry.state == arg.state &&
         entry.done == arg.done && entry.can_resume == arg.can_resume &&
         entry.bytes_downloaded == arg.bytes_downloaded &&
         entry.expected_total_size == arg.expected_total_size &&
         entry.current_file_path.value() == arg.current_file_path.value() &&
         entry.completion_time == arg.completion_time &&
         entry.hash256 == arg.hash256;
}

}  // namespace

class DownloadDriverImplTest : public testing::Test {
 public:
  DownloadDriverImplTest()
      : coordinator_(base::NullCallback()),
        task_runner_(new base::TestSimpleTaskRunner),
        current_default_handle_(task_runner_) {}

  DownloadDriverImplTest(const DownloadDriverImplTest&) = delete;
  DownloadDriverImplTest& operator=(const DownloadDriverImplTest&) = delete;

  ~DownloadDriverImplTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        download::features::kDeferredDownloadHistoryLoading);
    EXPECT_CALL(mock_client_, IsTrackingDownload(_))
        .WillRepeatedly(Return(true));
    driver_ = std::make_unique<DownloadDriverImpl>(
        &coordinator_, base::FilePath(kTestStorageDir));
    coordinator_.SetSimpleDownloadManager(&mock_manager_, true);
    ON_CALL(mock_manager_, CanDownload(_)).WillByDefault(Return(true));
  }

  void InitializeReadyDriver() {
    mock_manager_.NotifyOnDownloadInitialized();
    EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
    driver_->Initialize(&mock_client_);
    task_runner_->RunUntilIdle();
  }

 protected:
  SimpleDownloadManagerCoordinator coordinator_;
  NiceMock<MockSimpleDownloadManager> mock_manager_;
  MockDriverClient mock_client_;
  std::unique_ptr<DownloadDriverImpl> driver_;
  scoped_refptr<base::TestSimpleTaskRunner> task_runner_;
  base::SingleThreadTaskRunner::CurrentDefaultHandle current_default_handle_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Ensure the download manager can be initialized after the download driver.
TEST_F(DownloadDriverImplTest, ManagerLateInitialization) {
  driver_->Initialize(&mock_client_);

  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadsInitialized(&coordinator_, true);

  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(0);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadsInitialized(&coordinator_, false);
}

TEST_F(DownloadDriverImplTest, TestHardRecover) {
  driver_->Initialize(&mock_client_);

  EXPECT_CALL(mock_client_, OnDriverHardRecoverComplete(true)).Times(1);
  driver_->HardRecover();
  task_runner_->RunUntilIdle();
}

TEST_F(DownloadDriverImplTest, WaitForActiveDownloadsInitialization) {
  driver_->Initialize(&mock_client_);
  EXPECT_FALSE(driver_->IsReady());

  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
  mock_manager_.NotifyOnDownloadInitialized();
  task_runner_->RunUntilIdle();

  EXPECT_TRUE(driver_->IsReady());
}

TEST_F(DownloadDriverImplTest, DriverInitializeAfterManagerReady) {
  mock_manager_.NotifyOnDownloadInitialized();
  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
  driver_->Initialize(&mock_client_);
  task_runner_->RunUntilIdle();
  EXPECT_TRUE(driver_->IsReady());
}

TEST_F(DownloadDriverImplTest, CoordinatorBufferingCallbacks) {
  SimpleDownloadManagerCoordinator coordinator(base::NullCallback());
  bool callback_run = false;
  coordinator.WaitForActiveDownloadsInitialization(
      base::BindLambdaForTesting([&]() { callback_run = true; }));
  EXPECT_FALSE(callback_run);
  coordinator.SetSimpleDownloadManager(&mock_manager_, true);
  mock_manager_.NotifyOnDownloadInitialized();
  task_runner_->RunUntilIdle();
  EXPECT_TRUE(callback_run);
}
// Ensure driver remove call before download created will result in content
// layer remove call and not propagating the event to driver's client.
TEST_F(DownloadDriverImplTest, RemoveBeforeCreated) {
  using DownloadState = download::DownloadItem::DownloadState;

  driver_->Initialize(&mock_client_);

  EXPECT_CALL(mock_client_, OnDriverReady(true));
  mock_manager_.NotifyOnDownloadInitialized();

  const std::string kTestGuid = "abc";
  content::FakeDownloadItem fake_item;
  fake_item.SetGuid(kTestGuid);
  fake_item.SetIsTransient(true);
  fake_item.SetState(DownloadState::IN_PROGRESS);

  // Download is not created yet in content layer.
  ON_CALL(mock_manager_, GetDownloadByGuid(kTestGuid))
      .WillByDefault(Return(nullptr));
  driver_->Remove(kTestGuid, false);
  task_runner_->RunUntilIdle();

  // Download is created in content layer.
  ON_CALL(mock_manager_, GetDownloadByGuid(kTestGuid))
      .WillByDefault(Return(&fake_item));
  EXPECT_CALL(mock_client_, OnDownloadCreated(_)).Times(0);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadCreated(&coordinator_, &fake_item);
  task_runner_->RunUntilIdle();

  // Expect a remove call down to content layer download item.
  EXPECT_TRUE(fake_item.removed());
}

// Ensures download updates from download items are propagated correctly.
TEST_F(DownloadDriverImplTest, DownloadItemUpdateEvents) {
  using DownloadState = download::DownloadItem::DownloadState;
  using DownloadInterruptReason = download::DownloadInterruptReason;

  mock_manager_.NotifyOnDownloadInitialized();
  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
  driver_->Initialize(&mock_client_);

  content::FakeDownloadItem fake_item;
  fake_item.SetState(DownloadState::IN_PROGRESS);
  fake_item.SetGuid(kFakeGuid);
  fake_item.SetIsTransient(true);
  fake_item.SetTargetFilePath(
      base::FilePath(kTestStorageDir).AppendASCII(kFakeGuid));
  fake_item.SetReceivedBytes(0);
  fake_item.SetTotalBytes(1024);
  DriverEntry entry = DownloadDriverImpl::CreateDriverEntry(&fake_item);

  EXPECT_CALL(mock_client_, OnDownloadUpdated(DriverEntryEqual(entry)))
      .Times(1)
      .RetiresOnSaturation();
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &fake_item);
  task_runner_->RunUntilIdle();

  // Nothing happens for cancelled state.
  fake_item.SetState(DownloadState::CANCELLED);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &fake_item);
  task_runner_->RunUntilIdle();

  fake_item.SetReceivedBytes(1024);
  fake_item.SetState(DownloadState::COMPLETE);
  fake_item.SetHash("01234567ABCDEF");
  entry = DownloadDriverImpl::CreateDriverEntry(&fake_item);
  EXPECT_CALL(mock_client_, OnDownloadSucceeded(DriverEntryEqual(entry)))
      .Times(1)
      .RetiresOnSaturation();
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &fake_item);
  task_runner_->RunUntilIdle();

  fake_item.SetState(DownloadState::INTERRUPTED);
  fake_item.SetLastReason(
      DownloadInterruptReason::DOWNLOAD_INTERRUPT_REASON_SERVER_BAD_CONTENT);
  entry = DownloadDriverImpl::CreateDriverEntry(&fake_item);
  EXPECT_CALL(mock_client_, OnDownloadFailed(DriverEntryEqual(entry),
                                             FailureType::RECOVERABLE))
      .Times(1)
      .RetiresOnSaturation();
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &fake_item);
  task_runner_->RunUntilIdle();
}

TEST_F(DownloadDriverImplTest, TestGetActiveDownloadsCall) {
  using DownloadState = download::DownloadItem::DownloadState;
  content::FakeDownloadItem item1;
  item1.SetState(DownloadState::IN_PROGRESS);
  item1.SetGuid(base::Uuid::GenerateRandomV4().AsLowercaseString());

  content::FakeDownloadItem item2;
  item2.SetState(DownloadState::CANCELLED);
  item2.SetGuid(base::Uuid::GenerateRandomV4().AsLowercaseString());

  content::FakeDownloadItem item3;
  item3.SetState(DownloadState::COMPLETE);
  item3.SetGuid(base::Uuid::GenerateRandomV4().AsLowercaseString());

  content::FakeDownloadItem item4;
  item4.SetState(DownloadState::INTERRUPTED);
  item4.SetGuid(base::Uuid::GenerateRandomV4().AsLowercaseString());

  std::vector<download::DownloadItem*> items{&item1, &item2, &item3, &item4};

  ON_CALL(mock_manager_, GetAllDownloads(_))
      .WillByDefault(PopulateVector(items));

  mock_manager_.NotifyOnDownloadInitialized();
  EXPECT_CALL(mock_client_, OnDriverReady(true)).Times(1);
  driver_->Initialize(&mock_client_);

  auto guids = driver_->GetActiveDownloads();

  EXPECT_EQ(1U, guids.size());
  EXPECT_NE(guids.end(), guids.find(item1.GetGuid()));
}

TEST_F(DownloadDriverImplTest, TestCreateDriverEntry) {
  using DownloadState = download::DownloadItem::DownloadState;
  content::FakeDownloadItem item;
  const std::string kGuid("dummy guid");
  const std::vector<GURL> kUrls = {GURL("http://www.example.com/foo.html"),
                                   GURL("http://www.example.com/bar.html")};
  scoped_refptr<net::HttpResponseHeaders> headers =
      new net::HttpResponseHeaders("HTTP/1.1 201\n");

  item.SetGuid(kGuid);
  item.SetUrlChain(kUrls);
  item.SetState(DownloadState::IN_PROGRESS);
  item.SetResponseHeaders(headers);

  DriverEntry entry = driver_->CreateDriverEntry(&item);

  EXPECT_EQ(kGuid, entry.guid);
  EXPECT_EQ(kUrls, entry.url_chain);
  EXPECT_EQ(DriverEntry::State::IN_PROGRESS, entry.state);
  EXPECT_EQ(headers, entry.response_headers);
}

bool HasHeader(const DownloadUrlParameters::RequestHeadersType& headers,
               const std::string& header) {
  for (const auto& pair : headers) {
    if (pair.first == header)
      return true;
  }
  return false;
}

// Range header set in RequestParams will be set correctly in
// DownloadUrlParameters when calling |DownloadDriver::Start|.
TEST_F(DownloadDriverImplTest, Start_WithRangeHeader) {
  RequestParams request_params;
  request_params.url = GURL(kFakeURL);
  request_params.request_headers.SetHeader("Range", "bytes=5-10");
  const base::FilePath target_path =
      base::FilePath(kTestStorageDir).AppendASCII(kFakeGuid);
  EXPECT_CALL(mock_manager_, DownloadUrlMock(_)).RetiresOnSaturation();
  driver_->Start(request_params, kFakeGuid, target_path, nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  const auto* download_url_parameters =
      mock_manager_.GetDownloadUrlParameters();
  DCHECK(download_url_parameters);
  EXPECT_TRUE(download_url_parameters->disallow_parent_symlinks());
  EXPECT_FALSE(download_url_parameters->use_if_range());
  auto range_request_offset = download_url_parameters->range_request_offset();
  EXPECT_EQ(5, range_request_offset.first);
  EXPECT_EQ(10, range_request_offset.second);
  EXPECT_FALSE(HasHeader(download_url_parameters->request_headers(),
                         net::HttpRequestHeaders::kRange));
  EXPECT_FALSE(HasHeader(download_url_parameters->request_headers(),
                         net::HttpRequestHeaders::kIfRange));

  request_params.request_headers.SetHeader("Range", "bytes=-10");
  EXPECT_CALL(mock_manager_, DownloadUrlMock(_)).RetiresOnSaturation();
  driver_->Start(request_params, kFakeGuid, target_path, nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  download_url_parameters = mock_manager_.GetDownloadUrlParameters();
  DCHECK(download_url_parameters);
  EXPECT_FALSE(download_url_parameters->use_if_range());
  range_request_offset = download_url_parameters->range_request_offset();
  EXPECT_EQ(kInvalidRange, range_request_offset.first);
  EXPECT_EQ(10, range_request_offset.second);
  EXPECT_FALSE(HasHeader(download_url_parameters->request_headers(),
                         net::HttpRequestHeaders::kRange));
  EXPECT_FALSE(HasHeader(download_url_parameters->request_headers(),
                         net::HttpRequestHeaders::kIfRange));
}

namespace {

DriverEntry MakeFailedDriverEntry(const std::string& guid) {
  DriverEntry entry;
  entry.guid = guid;
  entry.state = DriverEntry::State::CANCELLED;
  entry.done = true;
  return entry;
}

class TrackingFakeDownloadItem : public content::FakeDownloadItem {
 public:
  void Resume(bool user_resume) override { resumed_ = true; }
  void Pause() override { paused_ = true; }
  void DeleteFile(base::OnceCallback<void(bool)> callback) override {
    file_deleted_ = true;
    std::move(callback).Run(true);
  }
  void SetFetchRequestMode(::network::mojom::RequestMode mode) override {
    fetch_request_mode_ = mode;
    content::FakeDownloadItem::SetFetchRequestMode(mode);
  }

  bool resumed() const { return resumed_; }
  bool paused() const { return paused_; }
  bool file_deleted() const { return file_deleted_; }
  std::optional<::network::mojom::RequestMode> fetch_request_mode() const {
    return fetch_request_mode_;
  }

 private:
  bool resumed_ = false;
  bool paused_ = false;
  bool file_deleted_ = false;
  std::optional<::network::mojom::RequestMode> fetch_request_mode_;
};

}  // namespace

TEST_F(DownloadDriverImplTest, StartRejectsInvalidInputs) {
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  RequestParams request_params;
  request_params.url = GURL(kFakeURL);
  EXPECT_CALL(mock_manager_, DownloadUrlMock(_)).Times(0);
  EXPECT_CALL(mock_client_, OnDownloadFailed(_, _)).Times(0);
  for (const char* guid :
       {"outside-path-guid", "../invalid", "empty-url-guid", "file-url-guid",
        "content-url-guid", "bad-range-guid"}) {
    EXPECT_CALL(mock_client_,
                OnDownloadFailed(DriverEntryEqual(MakeFailedDriverEntry(guid)),
                                 FailureType::NOT_RECOVERABLE))
        .Times(1);
  }

  driver_->Start(request_params, "", storage_dir.AppendASCII("sample"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  driver_->Remove("", /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  driver_->Start(request_params, "outside-path-guid",
                 base::FilePath(FILE_PATH_LITERAL("/other/dir/sample")),
                 nullptr, TRAFFIC_ANNOTATION_FOR_TESTS);
  driver_->Start(request_params, "../invalid",
                 storage_dir.AppendASCII("sample"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  driver_->Start(RequestParams(), "empty-url-guid",
                 storage_dir.AppendASCII("empty-url-guid"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  RequestParams file_url_params;
  file_url_params.url = GURL("file:///etc/passwd");
  driver_->Start(file_url_params, "file-url-guid",
                 storage_dir.AppendASCII("file-url-guid"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  RequestParams content_url_params;
  content_url_params.url = GURL("content://com.example.provider/item");
  driver_->Start(content_url_params, "content-url-guid",
                 storage_dir.AppendASCII("content-url-guid"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  RequestParams bad_range_params = request_params;
  bad_range_params.request_headers.SetHeader(net::HttpRequestHeaders::kRange,
                                             "bytes=invalid");
  driver_->Start(bad_range_params, "bad-range-guid",
                 storage_dir.AppendASCII("bad-range-guid"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  // Pending failure notification is suppressed if removed before running.
  driver_->Start(RequestParams(), "cancelled-guid",
                 storage_dir.AppendASCII("cancelled-guid"), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  driver_->Remove("cancelled-guid", /*remove_file=*/false);
  task_runner_->RunUntilIdle();
}

// Item with target or full path outside `storage_dir` (or mismatched target
// filename) is ignored for service operations and fails cleanly on tracked
// notifications without reusing or deleting the external item.
TEST_F(DownloadDriverImplTest, RejectsTrackedItemOutsideStorageDirectory) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  RequestParams request_params;
  request_params.url = GURL(kFakeURL);
  const std::string external_guid = "external-guid";
  TrackingFakeDownloadItem external_item;
  external_item.SetGuid(external_guid);
  external_item.SetIsTransient(true);
  external_item.SetState(DownloadState::INTERRUPTED);
  external_item.SetDummyFilePath(
      base::FilePath(FILE_PATH_LITERAL("/other/dir/sample")));
  external_item.SetTargetFilePath(storage_dir.AppendASCII(external_guid));
  ON_CALL(mock_manager_, GetDownloadByGuid(external_guid))
      .WillByDefault(Return(&external_item));

  EXPECT_CALL(mock_manager_, DownloadUrlMock(_)).Times(0);
  EXPECT_CALL(mock_client_, OnDownloadFailed(_, FailureType::NOT_RECOVERABLE))
      .Times(1);
  driver_->Start(request_params, external_guid,
                 storage_dir.AppendASCII(external_guid), nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  task_runner_->RunUntilIdle();

  EXPECT_FALSE(driver_->Find(external_guid).has_value());
  driver_->ResumeWithFactory(external_guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  driver_->Pause(external_guid);
  driver_->Remove(external_guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(external_item.resumed());
  EXPECT_FALSE(external_item.paused());
  EXPECT_FALSE(external_item.file_deleted());
  EXPECT_FALSE(external_item.removed());

  external_item.SetDummyFilePath(storage_dir.AppendASCII(external_guid));
  external_item.SetTargetFilePath(storage_dir.AppendASCII("different_name"));
  external_item.SetState(DownloadState::COMPLETE);
  EXPECT_FALSE(driver_->Find(external_guid).has_value());
  EXPECT_CALL(mock_client_, OnDownloadSucceeded(_)).Times(0);
  EXPECT_CALL(mock_client_, OnDownloadFailed(_, FailureType::NOT_RECOVERABLE))
      .Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &external_item);
  task_runner_->RunUntilIdle();
}

// Non-transient item is rejected even if its path is empty.
TEST_F(DownloadDriverImplTest, RejectsNonTransientItem) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string non_transient_guid = "non-transient-guid";
  TrackingFakeDownloadItem non_transient_item;
  non_transient_item.SetGuid(non_transient_guid);
  non_transient_item.SetIsTransient(false);
  non_transient_item.SetState(DownloadState::INTERRUPTED);
  ON_CALL(mock_manager_, GetDownloadByGuid(non_transient_guid))
      .WillByDefault(Return(&non_transient_item));
  EXPECT_FALSE(driver_->Find(non_transient_guid).has_value());
  driver_->ResumeWithFactory(non_transient_guid, nullptr, std::nullopt,
                             std::nullopt, std::nullopt);
  EXPECT_FALSE(non_transient_item.resumed());
}

// Untracked external user downloads (`IsTrackingDownload == false`) still
// notify the controller for external-download throttling.
TEST_F(DownloadDriverImplTest, ForwardsUntrackedExternalDownloadUpdates) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string untracked_guid = "untracked-guid";
  TrackingFakeDownloadItem untracked_item;
  untracked_item.SetGuid(untracked_guid);
  untracked_item.SetIsTransient(false);
  untracked_item.SetState(DownloadState::IN_PROGRESS);
  untracked_item.SetTargetFilePath(
      base::FilePath(FILE_PATH_LITERAL("/user/downloads/report.pdf")));
  EXPECT_CALL(mock_client_, IsTrackingDownload(untracked_guid))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(mock_client_, OnDownloadCreated(_)).Times(1);
  EXPECT_CALL(mock_client_, OnDownloadUpdated(_)).Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadCreated(&coordinator_, &untracked_item);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &untracked_item);
  task_runner_->RunUntilIdle();
}

// Valid transient item inside `storage_dir` succeeds across its full lifecycle.
TEST_F(DownloadDriverImplTest, AllowsValidTransientItemLifecycle) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  RequestParams request_params;
  request_params.url = GURL(kFakeURL);
  const std::string valid_guid = "valid-guid";
  const base::FilePath valid_path = storage_dir.AppendASCII(valid_guid);
  EXPECT_CALL(mock_manager_, DownloadUrlMock(_)).Times(1);
  driver_->Start(request_params, valid_guid, valid_path, nullptr,
                 TRAFFIC_ANNOTATION_FOR_TESTS);
  ASSERT_NE(nullptr, mock_manager_.GetDownloadUrlParameters());
  EXPECT_EQ(valid_path, mock_manager_.GetDownloadUrlParameters()->file_path());

  TrackingFakeDownloadItem valid_item;
  valid_item.SetGuid(valid_guid);
  valid_item.SetIsTransient(true);
  valid_item.SetState(DownloadState::IN_PROGRESS);
  valid_item.SetForcedFilePath(valid_path);
  ON_CALL(mock_manager_, GetDownloadByGuid(valid_guid))
      .WillByDefault(Return(&valid_item));

  EXPECT_CALL(mock_client_, OnDownloadCreated(_)).Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadCreated(&coordinator_, &valid_item);
  task_runner_->RunUntilIdle();

  driver_->Pause(valid_guid);
  EXPECT_TRUE(valid_item.paused());

  valid_item.SetDummyFilePath(
      storage_dir.AppendASCII("Unconfirmed 42.crdownload"));
  valid_item.SetTargetFilePath(valid_path);
  valid_item.SetState(DownloadState::INTERRUPTED);
  EXPECT_TRUE(driver_->Find(valid_guid).has_value());
  driver_->ResumeWithFactory(valid_guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  EXPECT_TRUE(valid_item.resumed());

  valid_item.SetDummyFilePath(valid_path);
  valid_item.SetState(DownloadState::COMPLETE);
  EXPECT_CALL(mock_client_, OnDownloadSucceeded(_)).Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &valid_item);
  task_runner_->RunUntilIdle();

  driver_->Remove(valid_guid, /*remove_file=*/true);
  task_runner_->RunUntilIdle();
  EXPECT_TRUE(valid_item.file_deleted());
  EXPECT_TRUE(valid_item.removed());
}

// Deferred `DoRemoveDownload()` refuses to remove an external item that appears
// after `Remove()` was called, and clears it from `guid_to_remove_`.
TEST_F(DownloadDriverImplTest, DeferredRemoveIgnoresExternalItem) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string deferred_guid = "deferred-guid";
  TrackingFakeDownloadItem deferred_external_item;
  deferred_external_item.SetGuid(deferred_guid);
  deferred_external_item.SetIsTransient(true);
  deferred_external_item.SetState(DownloadState::IN_PROGRESS);
  deferred_external_item.SetTargetFilePath(
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.txt")));
  EXPECT_CALL(mock_manager_, GetDownloadByGuid(deferred_guid))
      .WillOnce(Return(nullptr))
      .WillOnce(Return(&deferred_external_item));
  driver_->Remove(deferred_guid, /*remove_file=*/true);
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(deferred_external_item.file_deleted());
  EXPECT_FALSE(deferred_external_item.removed());

  std::vector<download::DownloadItem*> all_downloads = {
      &deferred_external_item};
  EXPECT_CALL(mock_manager_, GetAllDownloads(_))
      .WillOnce(PopulateVector(all_downloads));
  EXPECT_TRUE(driver_->GetActiveDownloads().contains(deferred_guid));
}

// Invalid item colliding with a tracked service GUID is dropped on creation.
TEST_F(DownloadDriverImplTest, DropsInvalidTrackedItemOnDownloadCreated) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  TrackingFakeDownloadItem external_item;
  external_item.SetGuid("external-created-guid");
  external_item.SetIsTransient(true);
  external_item.SetState(DownloadState::IN_PROGRESS);
  external_item.SetTargetFilePath(
      base::FilePath(FILE_PATH_LITERAL("/other_dir/victim.txt")));
  EXPECT_CALL(mock_client_, IsTrackingDownload("external-created-guid"))
      .WillOnce(Return(true));
  EXPECT_CALL(mock_client_, OnDownloadCreated(_)).Times(0);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadCreated(&coordinator_, &external_item);
  task_runner_->RunUntilIdle();
}

// Completed transient item with an empty target path is rejected.
TEST_F(DownloadDriverImplTest, RejectsCompleteItemWithEmptyTargetPath) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string empty_complete_guid = "empty-complete-guid";
  TrackingFakeDownloadItem empty_complete_item;
  empty_complete_item.SetGuid(empty_complete_guid);
  empty_complete_item.SetIsTransient(true);
  empty_complete_item.SetState(DownloadState::COMPLETE);
  ON_CALL(mock_manager_, GetDownloadByGuid(empty_complete_guid))
      .WillByDefault(Return(&empty_complete_item));
  EXPECT_FALSE(driver_->Find(empty_complete_guid).has_value());
}

// `GetActiveDownloads()` excludes valid items pending removal while keeping
// other in-progress items.
TEST_F(DownloadDriverImplTest, GetActiveDownloadsExcludesRemovedGuids) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  const std::string removed_valid_guid = "removed-valid-guid";
  const base::FilePath removed_valid_path =
      storage_dir.AppendASCII(removed_valid_guid);
  TrackingFakeDownloadItem removed_valid_item;
  removed_valid_item.SetGuid(removed_valid_guid);
  removed_valid_item.SetIsTransient(true);
  removed_valid_item.SetDummyFilePath(removed_valid_path);
  removed_valid_item.SetTargetFilePath(removed_valid_path);
  removed_valid_item.SetState(DownloadState::IN_PROGRESS);
  ON_CALL(mock_manager_, GetDownloadByGuid(removed_valid_guid))
      .WillByDefault(Return(&removed_valid_item));
  driver_->Remove(removed_valid_guid, /*remove_file=*/true);
  EXPECT_FALSE(removed_valid_item.file_deleted());
  EXPECT_FALSE(removed_valid_item.removed());

  const std::string active_valid_guid = "active-valid-guid";
  TrackingFakeDownloadItem active_valid_item;
  active_valid_item.SetGuid(active_valid_guid);
  active_valid_item.SetIsTransient(true);
  active_valid_item.SetState(DownloadState::IN_PROGRESS);
  active_valid_item.SetTargetFilePath(
      storage_dir.AppendASCII(active_valid_guid));

  std::vector<download::DownloadItem*> all_downloads = {&active_valid_item,
                                                        &removed_valid_item};
  EXPECT_CALL(mock_manager_, GetAllDownloads(_))
      .WillOnce(PopulateVector(all_downloads));
  const std::set<std::string> active_guids = driver_->GetActiveDownloads();
  EXPECT_TRUE(active_guids.contains(active_valid_guid));
  EXPECT_FALSE(active_guids.contains(removed_valid_guid));

  task_runner_->RunUntilIdle();
  EXPECT_TRUE(removed_valid_item.file_deleted());
  EXPECT_TRUE(removed_valid_item.removed());
}

// Transient item with external `forced_file_path` is rejected even when
// `full_path` and `target_file_path` are empty.
TEST_F(DownloadDriverImplTest, RejectsTransientItemWithExternalForcedFilePath) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string forced_escape_guid = "forced-escape-guid";
  TrackingFakeDownloadItem forced_escape_item;
  forced_escape_item.SetGuid(forced_escape_guid);
  forced_escape_item.SetIsTransient(true);
  forced_escape_item.SetState(DownloadState::INTERRUPTED);
  forced_escape_item.SetForcedFilePath(
      base::FilePath(FILE_PATH_LITERAL("/other_dir/forced_victim.txt")));
  ON_CALL(mock_manager_, GetDownloadByGuid(forced_escape_guid))
      .WillByDefault(Return(&forced_escape_item));

  EXPECT_FALSE(driver_->Find(forced_escape_guid).has_value());
  driver_->ResumeWithFactory(forced_escape_guid, nullptr, std::nullopt,
                             std::nullopt, std::nullopt);
  EXPECT_FALSE(forced_escape_item.resumed());
  driver_->Remove(forced_escape_guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(forced_escape_item.file_deleted());
  EXPECT_FALSE(forced_escape_item.removed());
}

// Transient item with an invalid GUID is rejected even when all paths are
// empty.
TEST_F(DownloadDriverImplTest, RejectsTransientItemWithInvalidGuid) {
  using DownloadState = download::DownloadItem::DownloadState;
  InitializeReadyDriver();

  const std::string invalid_guid = "../invalid";
  TrackingFakeDownloadItem invalid_guid_item;
  invalid_guid_item.SetGuid(invalid_guid);
  invalid_guid_item.SetIsTransient(true);
  invalid_guid_item.SetState(DownloadState::INTERRUPTED);
  ON_CALL(mock_manager_, GetDownloadByGuid(invalid_guid))
      .WillByDefault(Return(&invalid_guid_item));

  EXPECT_FALSE(driver_->Find(invalid_guid).has_value());
  driver_->ResumeWithFactory(invalid_guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  EXPECT_FALSE(invalid_guid_item.resumed());
  driver_->Remove(invalid_guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(invalid_guid_item.file_deleted());
  EXPECT_FALSE(invalid_guid_item.removed());
}

// Completed transient item with a valid `target_path` but a `full_path`
// pointing at another file inside `storage_dir` is rejected so `DeleteFile()`
// cannot remove another download's file.
TEST_F(DownloadDriverImplTest, RejectsCompleteItemWithMismatchedFullPath) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  const std::string guid = "complete-guid";
  TrackingFakeDownloadItem mismatched_item;
  mismatched_item.SetGuid(guid);
  mismatched_item.SetIsTransient(true);
  mismatched_item.SetState(DownloadState::COMPLETE);
  mismatched_item.SetTargetFilePath(storage_dir.AppendASCII(guid));
  mismatched_item.SetDummyFilePath(storage_dir.AppendASCII("other-guid"));
  ON_CALL(mock_manager_, GetDownloadByGuid(guid))
      .WillByDefault(Return(&mismatched_item));

  EXPECT_FALSE(driver_->Find(guid).has_value());
  driver_->Remove(guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(mismatched_item.file_deleted());
  EXPECT_FALSE(mismatched_item.removed());

  EXPECT_CALL(mock_client_, OnDownloadSucceeded(_)).Times(0);
  EXPECT_CALL(mock_client_, OnDownloadFailed(_, FailureType::NOT_RECOVERABLE))
      .Times(1);
  static_cast<AllDownloadEventNotifier::Observer*>(driver_.get())
      ->OnDownloadUpdated(&coordinator_, &mismatched_item);
  task_runner_->RunUntilIdle();
}

// Empty `files_storage_dir` rejects even transient non-COMPLETE items whose
// paths are all empty.
TEST_F(DownloadDriverImplTest, RejectsItemsWhenStorageDirectoryIsEmpty) {
  using DownloadState = download::DownloadItem::DownloadState;
  driver_ =
      std::make_unique<DownloadDriverImpl>(&coordinator_, base::FilePath());
  InitializeReadyDriver();

  const std::string guid = "empty-storage-dir-guid";
  TrackingFakeDownloadItem item;
  item.SetGuid(guid);
  item.SetIsTransient(true);
  item.SetState(DownloadState::INTERRUPTED);
  ON_CALL(mock_manager_, GetDownloadByGuid(guid)).WillByDefault(Return(&item));

  EXPECT_FALSE(driver_->Find(guid).has_value());
  driver_->ResumeWithFactory(guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  EXPECT_FALSE(item.resumed());
  driver_->Remove(guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  EXPECT_FALSE(item.removed());
}

TEST_F(DownloadDriverImplTest, ResumeWithFactoryPropagatesFetchRequestMode) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  const std::string guid = "resume-mode-guid";
  TrackingFakeDownloadItem item;
  item.SetGuid(guid);
  item.SetIsTransient(true);
  item.SetState(DownloadState::INTERRUPTED);
  item.SetTargetFilePath(storage_dir.AppendASCII(guid));
  ON_CALL(mock_manager_, GetDownloadByGuid(guid)).WillByDefault(Return(&item));

  // Passing std::nullopt does not call SetFetchRequestMode or overwrite the
  // existing mode.
  driver_->ResumeWithFactory(guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  EXPECT_TRUE(item.resumed());
  EXPECT_FALSE(item.fetch_request_mode().has_value());
  EXPECT_EQ(item.GetFetchRequestMode(),
            ::network::mojom::RequestMode::kNavigate);

  // Passing kCors propagates the mode before resuming.
  driver_->ResumeWithFactory(guid, nullptr, std::nullopt, std::nullopt,
                             ::network::mojom::RequestMode::kCors);
  EXPECT_EQ(item.fetch_request_mode(), ::network::mojom::RequestMode::kCors);
  EXPECT_EQ(item.GetFetchRequestMode(), ::network::mojom::RequestMode::kCors);
}

// Interrupted transient item with a non-empty `full_path` but empty
// `target_path` and `forced_path` is rejected so target determination cannot
// move `full_path` outside `files_storage_dir_`.
TEST_F(DownloadDriverImplTest,
       RejectsInterruptedItemWithFullPathAndEmptyTargetPath) {
  using DownloadState = download::DownloadItem::DownloadState;
  const base::FilePath storage_dir(kTestStorageDir);
  InitializeReadyDriver();

  const std::string guid = "missing-target-guid";
  TrackingFakeDownloadItem item;
  item.SetGuid(guid);
  item.SetIsTransient(true);
  item.SetState(DownloadState::INTERRUPTED);
  item.SetDummyFilePath(storage_dir.AppendASCII("partial.crdownload"));
  ON_CALL(mock_manager_, GetDownloadByGuid(guid)).WillByDefault(Return(&item));

  EXPECT_FALSE(driver_->Find(guid).has_value());
  driver_->ResumeWithFactory(guid, nullptr, std::nullopt, std::nullopt,
                             std::nullopt);
  EXPECT_FALSE(item.resumed());
  driver_->Remove(guid, /*remove_file=*/true);
  EXPECT_FALSE(task_runner_->HasPendingTask());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(item.file_deleted());
  EXPECT_FALSE(item.removed());

  // Interrupted item with all three paths empty is also rejected.
  const std::string all_empty_guid = "all-empty-interrupted-guid";
  TrackingFakeDownloadItem empty_item;
  empty_item.SetGuid(all_empty_guid);
  empty_item.SetIsTransient(true);
  empty_item.SetState(DownloadState::INTERRUPTED);
  ON_CALL(mock_manager_, GetDownloadByGuid(all_empty_guid))
      .WillByDefault(Return(&empty_item));

  EXPECT_FALSE(driver_->Find(all_empty_guid).has_value());
  driver_->ResumeWithFactory(all_empty_guid, nullptr, std::nullopt,
                             std::nullopt, std::nullopt);
  EXPECT_FALSE(empty_item.resumed());

  // `IN_PROGRESS` item with non-empty `full_path` and empty
  // `target_path`/`forced_path` is rejected.
  const std::string in_progress_guid = "in-progress-missing-target-guid";
  TrackingFakeDownloadItem in_progress_item;
  in_progress_item.SetGuid(in_progress_guid);
  in_progress_item.SetIsTransient(true);
  in_progress_item.SetState(DownloadState::IN_PROGRESS);
  in_progress_item.SetDummyFilePath(
      storage_dir.AppendASCII("partial.crdownload"));
  ON_CALL(mock_manager_, GetDownloadByGuid(in_progress_guid))
      .WillByDefault(Return(&in_progress_item));
  EXPECT_FALSE(driver_->Find(in_progress_guid).has_value());

  // `INTERRUPTED` item with a valid `forced_path` and empty `target_path` is
  // accepted.
  const std::string forced_guid = "interrupted-forced-path-guid";
  TrackingFakeDownloadItem forced_item;
  forced_item.SetGuid(forced_guid);
  forced_item.SetIsTransient(true);
  forced_item.SetState(DownloadState::INTERRUPTED);
  forced_item.SetForcedFilePath(storage_dir.AppendASCII(forced_guid));
  ON_CALL(mock_manager_, GetDownloadByGuid(forced_guid))
      .WillByDefault(Return(&forced_item));
  EXPECT_TRUE(driver_->Find(forced_guid).has_value());
}

}  // namespace download
