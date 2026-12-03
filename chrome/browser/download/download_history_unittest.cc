// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/download_history.h"

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/rand_util.h"
#include "base/stl_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_utils.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/history/content/browser/download_conversions.h"
#include "components/history/core/browser/download_constants.h"
#include "components/history/core/browser/download_row.h"
#include "components/history/core/browser/history_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_download_manager.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/api/downloads/downloads_api.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/android/content_uri_test_utils.h"
#else
#include "chrome/browser/download/download_item_web_app_data.h"
#endif

using testing::_;
using testing::DoAll;
using testing::Invoke;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRefOfCopy;
using testing::SetArgPointee;
using testing::WithArg;

namespace {

using IdSet = DownloadHistory::IdSet;
using StrictMockDownloadItem = testing::StrictMock<download::MockDownloadItem>;

enum class LoadDownloadRowResult {
  kCreateDownload,
  kRemoveDownload,
  kSkipCreation,
};

struct CreateDownloadHistoryEntry {
  explicit CreateDownloadHistoryEntry(
      const history::DownloadRow& row,
      LoadDownloadRowResult result = LoadDownloadRowResult::kCreateDownload,
      const base::FilePath& display_name = base::FilePath()) {
    this->row = row;
    this->result = result;
    this->display_name = display_name;
  }

  history::DownloadRow row;
  LoadDownloadRowResult result;
  base::FilePath display_name;
};

class FakeHistoryAdapter : public DownloadHistory::HistoryAdapter {
 public:
  FakeHistoryAdapter() : DownloadHistory::HistoryAdapter(nullptr) {}
  FakeHistoryAdapter(const FakeHistoryAdapter&) = delete;
  FakeHistoryAdapter& operator=(const FakeHistoryAdapter&) = delete;

  void QueryDownloads(
      history::HistoryService::DownloadQueryCallback callback) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&FakeHistoryAdapter::QueryDownloadsDone,
                                  base::Unretained(this), std::move(callback)));
  }
  void QueryDownloadsDone(
      history::HistoryService::DownloadQueryCallback callback) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    CHECK(expect_query_downloads_.has_value());

    // Use swap to reset the std::optional<...> to a known state before
    // moving the value (moving the value out of a std::optional<...>
    // does not reset it to std::nullopt).
    using std::swap;
    std::optional<std::vector<history::DownloadRow>> rows;
    swap(rows, expect_query_downloads_);

    std::move(callback).Run(std::move(*rows));
  }

  void set_slow_create_download(bool slow) { slow_create_download_ = slow; }

  void CreateDownload(
      const history::DownloadRow& row,
      history::HistoryService::DownloadCreateCallback callback) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    create_download_row_ = row;
    // Must not call CreateDownload() again before FinishCreateDownload()!
    DCHECK(create_download_callback_.is_null());
    create_download_callback_ =
        base::BindOnce(std::move(callback), !fail_create_download_);
    fail_create_download_ = false;
    if (!slow_create_download_)
      FinishCreateDownload();
  }

  void FinishCreateDownload() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    std::move(create_download_callback_).Run();
  }

  void UpdateDownload(const history::DownloadRow& row,
                      bool should_commit_immediately) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    update_download_ = row;
    should_commit_immediately_ = should_commit_immediately;
  }

  void RemoveDownloads(const IdSet& ids) override {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    for (auto it = ids.begin(); it != ids.end(); ++it) {
      remove_downloads_.insert(*it);
    }
  }

  void ExpectWillQueryDownloads(std::vector<history::DownloadRow> rows) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    expect_query_downloads_ = std::move(rows);
  }

  void ExpectQueryDownloadsDone() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    EXPECT_FALSE(expect_query_downloads_.has_value());
  }

  void FailCreateDownload() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    fail_create_download_ = true;
  }

  void ExpectDownloadCreated(const history::DownloadRow& row) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    EXPECT_EQ(row, create_download_row_);
    create_download_row_ = history::DownloadRow();
  }

  void ExpectNoDownloadCreated() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    EXPECT_EQ(history::DownloadRow(), create_download_row_);
  }

  void ExpectDownloadUpdated(const history::DownloadRow& row,
                             bool should_commit_immediately) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    EXPECT_EQ(update_download_, row);
    EXPECT_EQ(should_commit_immediately_, should_commit_immediately);
    update_download_ = history::DownloadRow();
    should_commit_immediately_ = false;
  }

  void ExpectNoDownloadUpdated() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    EXPECT_EQ(history::DownloadRow(), update_download_);
  }

  void ExpectNoDownloadsRemoved() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    EXPECT_EQ(0u, remove_downloads_.size());
  }

  void ExpectDownloadsRemoved(const IdSet& ids) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
    IdSet differences = base::STLSetDifference<IdSet>(ids, remove_downloads_);
    for (int different : differences)
      ADD_FAILURE() << different;
    remove_downloads_.clear();
  }

 private:
  bool slow_create_download_ = false;
  bool fail_create_download_ = false;
  bool should_commit_immediately_ = false;
  base::OnceClosure create_download_callback_;
  history::DownloadRow update_download_;
  std::optional<std::vector<history::DownloadRow>> expect_query_downloads_;
  IdSet remove_downloads_;
  history::DownloadRow create_download_row_;
};

class TestDownloadHistoryObserver : public DownloadHistory::Observer {
 public:
  void OnHistoryQueryComplete() override {
    on_history_query_complete_called_ = true;
  }
  bool on_history_query_complete_called_ = false;
};

class DownloadHistoryTest : public testing::Test {
 public:
  DownloadHistoryTest()
      : manager_(std::make_unique<NiceMock<content::MockDownloadManager>>()) {}
  DownloadHistoryTest(const DownloadHistoryTest&) = delete;
  DownloadHistoryTest& operator=(const DownloadHistoryTest&) = delete;

 protected:
  void TearDown() override {
    history_ = nullptr;
    manager_observer_ = nullptr;
    download_history_.reset();
  }

  NiceMock<content::MockDownloadManager>& manager() { return *manager_.get(); }
  download::MockDownloadItem& item(size_t index) { return *items_[index]; }
  DownloadHistory* download_history() { return download_history_.get(); }

  void SetManagerObserver(
      content::DownloadManager::Observer* manager_observer) {
    manager_observer_ = manager_observer;
  }
  content::DownloadManager::Observer* manager_observer() {
    return manager_observer_;
  }

  content::MockDownloadManager::CreateDownloadItemAdapter
  GetCreateDownloadItemAdapterFromDownloadRow(
      const history::DownloadRow& row,
      const base::FilePath& display_name = base::FilePath()) {
    return content::MockDownloadManager::CreateDownloadItemAdapter(
        row.guid, history::ToContentDownloadId(row.id), row.current_path,
        row.target_path, row.url_chain, row.referrer_url,
        row.embedder_download_data, row.tab_url, row.tab_referrer_url,
        std::nullopt, row.mime_type, row.original_mime_type, row.start_time,
        row.end_time, row.etag, row.last_modified, row.received_bytes,
        row.total_bytes, std::string(),
        history::ToContentDownloadState(row.state),
        history::ToContentDownloadDangerType(row.danger_type),
        history::ToContentDownloadInterruptReason(row.interrupt_reason),
        row.opened, row.last_access_time, row.transient,
        history::ToContentReceivedSlices(row.download_slice_info),
        display_name);
  }

  // Creates the DownloadHistory. If |return_null_item| is true, |manager_|
  // will return nullptr on CreateDownloadItem() call,
  void CreateDownloadHistory(std::vector<CreateDownloadHistoryEntry> entries) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    EXPECT_CALL(manager(), AddObserver(_))
        .WillOnce(
            WithArg<0>(Invoke(this, &DownloadHistoryTest::SetManagerObserver)));
    EXPECT_CALL(manager(), RemoveObserver(_));
    download_created_index_ = 0;
    std::vector<history::DownloadRow> rows;
    for (const auto& entry : entries) {
      rows.emplace_back(entry.row);
      content::MockDownloadManager::CreateDownloadItemAdapter adapter =
          GetCreateDownloadItemAdapterFromDownloadRow(entry.row,
                                                      entry.display_name);
      switch (entry.result) {
        case LoadDownloadRowResult::kRemoveDownload:
          EXPECT_CALL(manager(), MockCreateDownloadItem(adapter))
              .WillOnce(Return(nullptr));
          break;
        case LoadDownloadRowResult::kCreateDownload:
          EXPECT_CALL(manager(), MockCreateDownloadItem(adapter))
              .WillOnce(DoAll(
                  InvokeWithoutArgs(
                      this, &DownloadHistoryTest::CallOnDownloadCreatedInOrder),
                  Return(&item(download_created_index_))));
          break;
        case LoadDownloadRowResult::kSkipCreation:
          break;
      }
    }
    history_ = new FakeHistoryAdapter();
    history_->ExpectWillQueryDownloads(std::move(rows));
    EXPECT_CALL(manager(), GetAllDownloads(_)).WillRepeatedly(Return());
    download_history_ = std::make_unique<DownloadHistory>(
        &manager(), std::unique_ptr<DownloadHistory::HistoryAdapter>(history_));
    task_environment_.RunUntilIdle();
    history_->ExpectQueryDownloadsDone();
  }

  void CallOnDownloadCreated(size_t index) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    manager_observer()->OnDownloadCreated(&manager(), &item(index));
  }

  void CallOnDownloadCreatedInOrder() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    CallOnDownloadCreated(download_created_index_++);
  }

  void set_slow_create_download(bool slow) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->set_slow_create_download(slow);
  }

  void FinishCreateDownload() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->FinishCreateDownload();
  }

  void FailCreateDownload() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->FailCreateDownload();
  }

  void ExpectDownloadCreated(const history::DownloadRow& row) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectDownloadCreated(row);
  }

  void ExpectNoDownloadCreated() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectNoDownloadCreated();
  }

  void ExpectDownloadUpdated(const history::DownloadRow& row,
                             bool should_commit_immediately) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectDownloadUpdated(row, should_commit_immediately);
  }

  void ExpectNoDownloadUpdated() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectNoDownloadUpdated();
  }

  void ExpectNoDownloadsRemoved() {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectNoDownloadsRemoved();
  }

  void ExpectDownloadsRemoved(const IdSet& ids) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    history_->ExpectDownloadsRemoved(ids);
  }

  void AddAllDownloads(
      content::DownloadManager::DownloadVector* download_vector) {
    for (size_t i = 0; i < items_.size(); ++i)
      download_vector->push_back(&item(i));
  }

  void InitDownloadRow(const base::FilePath::CharType* path,
                       const char* url_string,
                       const char* referrer_string,
                       download::DownloadItem::DownloadState state,
                       history::DownloadRow* row) {
    base::Time now = base::Time::Now();

    row->current_path = base::FilePath(path);
    row->target_path = base::FilePath(path);
    row->url_chain.push_back(GURL(url_string));
    row->referrer_url = GURL(referrer_string);
    row->embedder_download_data =
        manager_->StoragePartitionConfigToSerializedEmbedderDownloadData(
            content::StoragePartitionConfig::CreateDefault(&profile_));
    row->tab_url = GURL("http://example.com/tab-url");
    row->tab_referrer_url = GURL("http://example.com/tab-referrer-url");
    row->mime_type = "application/octet-stream";
    row->original_mime_type = "application/octet-stream";
    row->start_time = now - base::Minutes(10);
    row->end_time = now - base::Minutes(1);
    row->etag = "Etag";
    row->last_modified = "abc";
    row->received_bytes = 100;
    row->total_bytes = 100;
    row->state = history::ToHistoryDownloadState(state);
    row->danger_type = history::ToHistoryDownloadDangerType(
        download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS);
    row->interrupt_reason = history::ToHistoryDownloadInterruptReason(
        download::DOWNLOAD_INTERRUPT_REASON_NONE);
    row->id =
        history::ToHistoryDownloadId(static_cast<uint32_t>(items_.size() + 1));
    row->guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
    row->opened = false;
    row->last_access_time = now;
    row->transient = false;
  }

  void InitBasicItem(const base::FilePath::CharType* path,
                     const char* url_string,
                     const char* referrer_string,
                     download::DownloadItem::DownloadState state,
                     history::DownloadRow* row) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

    size_t index = items_.size();
    items_.push_back(std::make_unique<StrictMockDownloadItem>());

    InitDownloadRow(path, url_string, referrer_string, state, row);

    EXPECT_CALL(item(index), GetId()).WillRepeatedly(Return(row->id));
    EXPECT_CALL(item(index), GetGuid())
        .WillRepeatedly(ReturnRefOfCopy(row->guid));
    EXPECT_CALL(item(index), GetFullPath())
        .WillRepeatedly(ReturnRefOfCopy(row->current_path));
    EXPECT_CALL(item(index), GetTargetFilePath())
        .WillRepeatedly(ReturnRefOfCopy(row->target_path));
    DCHECK_LE(1u, row->url_chain.size());
    EXPECT_CALL(item(index), GetURL())
        .WillRepeatedly(ReturnRefOfCopy(row->url_chain[0]));
    EXPECT_CALL(item(index), GetUrlChain())
        .WillRepeatedly(ReturnRefOfCopy(row->url_chain));
    EXPECT_CALL(item(index), GetMimeType())
        .WillRepeatedly(Return(row->mime_type));
    EXPECT_CALL(item(index), GetOriginalMimeType())
        .WillRepeatedly(Return(row->original_mime_type));
    EXPECT_CALL(item(index), GetReferrerUrl())
        .WillRepeatedly(ReturnRefOfCopy(row->referrer_url));
    EXPECT_CALL(item(index), GetSerializedEmbedderDownloadData())
        .WillRepeatedly(ReturnRefOfCopy(row->embedder_download_data));
    EXPECT_CALL(item(index), GetTabUrl())
        .WillRepeatedly(ReturnRefOfCopy(row->tab_url));
    EXPECT_CALL(item(index), GetTabReferrerUrl())
        .WillRepeatedly(ReturnRefOfCopy(row->tab_referrer_url));
    EXPECT_CALL(item(index), GetStartTime())
        .WillRepeatedly(Return(row->start_time));
    EXPECT_CALL(item(index), GetEndTime())
        .WillRepeatedly(Return(row->end_time));
    EXPECT_CALL(item(index), GetETag())
        .WillRepeatedly(ReturnRefOfCopy(row->etag));
    EXPECT_CALL(item(index), GetLastModifiedTime())
        .WillRepeatedly(ReturnRefOfCopy(row->last_modified));
    EXPECT_CALL(item(index), GetReceivedBytes())
        .WillRepeatedly(Return(row->received_bytes));
    EXPECT_CALL(item(index), GetReceivedSlices())
        .WillRepeatedly(ReturnRefOfCopy(
            std::vector<download::DownloadItem::ReceivedSlice>()));
    EXPECT_CALL(item(index), GetTotalBytes())
        .WillRepeatedly(Return(row->total_bytes));
    EXPECT_CALL(item(index), GetState()).WillRepeatedly(Return(state));
    EXPECT_CALL(item(index), GetDangerType())
        .WillRepeatedly(Return(download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS));
    EXPECT_CALL(item(index), GetLastReason())
        .WillRepeatedly(Return(download::DOWNLOAD_INTERRUPT_REASON_NONE));
    EXPECT_CALL(item(index), GetOpened()).WillRepeatedly(Return(row->opened));
    EXPECT_CALL(item(index), GetLastAccessTime())
        .WillRepeatedly(Return(row->last_access_time));
    EXPECT_CALL(item(index), IsTransient())
        .WillRepeatedly(Return(row->transient));
    EXPECT_CALL(item(index), GetTargetDisposition())
        .WillRepeatedly(
            Return(download::DownloadItem::TARGET_DISPOSITION_OVERWRITE));
    EXPECT_CALL(item(index), IsSavePackageDownload())
        .WillRepeatedly(Return(false));
    EXPECT_CALL(item(index), IsDone()).WillRepeatedly(Return(false));
    EXPECT_CALL(item(index), GetDownloadCreationType())
        .WillRepeatedly(
            Return(state == download::DownloadItem::IN_PROGRESS
                       ? download::DownloadItem::TYPE_ACTIVE_DOWNLOAD
                       : download::DownloadItem::TYPE_HISTORY_IMPORT));
    EXPECT_CALL(manager(), GetDownload(row->id))
        .WillRepeatedly(Return(&item(index)));
    EXPECT_CALL(item(index), IsTemporary()).WillRepeatedly(Return(false));
    EXPECT_CALL(item(index), UpdateObservers()).Times(testing::AnyNumber());
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    new extensions::DownloadedByExtension(&item(index), row->by_ext_id,
                                          row->by_ext_name);
#endif
#if !BUILDFLAG(IS_ANDROID)
    if (!row->by_web_app_id.empty()) {
      DownloadItemWebAppData::CreateAndAttachToItem(&item(index),
                                                    row->by_web_app_id);
    }
#endif

    std::vector<raw_ptr<download::DownloadItem, DanglingUntriaged>> items;
    for (size_t i = 0; i < items_.size(); ++i) {
      items.push_back(&item(i));
    }
    EXPECT_CALL(*manager_.get(), GetAllDownloads(_))
        .WillRepeatedly(SetArgPointee<0>(items));
  }

  void set_download_created_index(int index) {
    download_created_index_ = index;
  }

  FakeHistoryAdapter* CreateHistoryAdapter() {
    history_ = new FakeHistoryAdapter();
    return history_;
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::vector<std::unique_ptr<StrictMockDownloadItem>> items_;
  std::unique_ptr<NiceMock<content::MockDownloadManager>> manager_;
  raw_ptr<FakeHistoryAdapter> history_ = nullptr;
  std::unique_ptr<DownloadHistory> download_history_;
  raw_ptr<content::DownloadManager::Observer> manager_observer_ = nullptr;
  size_t download_created_index_ = 0;
  base::test::ScopedFeatureList feature_list_;
  TestingProfile profile_;
};

// Test loading an item from the database, changing it and removing it.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_LoadWithDownloadDB) {
  // Load a download from history, create the item, OnDownloadCreated,
  // OnDownloadUpdated, OnDownloadRemoved.
  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);
  {
    std::vector<CreateDownloadHistoryEntry> entries = {
        CreateDownloadHistoryEntry(row)};
    CreateDownloadHistory(std::move(entries));
    ExpectNoDownloadCreated();
  }
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // Pretend that something changed on the item, the update will not be
  // persisted.
  EXPECT_CALL(item(0), GetOpened()).WillRepeatedly(Return(true));
  item(0).NotifyObserversDownloadUpdated();
  ExpectNoDownloadUpdated();

  // Pretend that the user removed the item.
  IdSet ids;
  ids.insert(row.id);
  item(0).NotifyObserversDownloadRemoved();
  ExpectDownloadsRemoved(ids);
}

// Test that the OnHistoryQueryComplete() observer method is invoked for an
// observer that was added before the initial history query completing.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_OnHistoryQueryComplete_Pre) {
  class TestHistoryAdapter : public DownloadHistory::HistoryAdapter {
   public:
    TestHistoryAdapter(
        history::HistoryService::DownloadQueryCallback* callback_storage)
        : HistoryAdapter(nullptr),
          query_callback_(callback_storage) {}
    void QueryDownloads(
        history::HistoryService::DownloadQueryCallback callback) override {
      *query_callback_ = std::move(callback);
    }

    raw_ptr<history::HistoryService::DownloadQueryCallback> query_callback_;
  };

  TestDownloadHistoryObserver observer;
  history::HistoryService::DownloadQueryCallback query_callback;
  std::unique_ptr<TestHistoryAdapter> test_history_adapter(
      new TestHistoryAdapter(&query_callback));

  // Create a new DownloadHistory object. This should cause
  // TestHistoryAdapter::QueryDownloads() to be called. The TestHistoryAdapter
  // stored the completion callback.
  std::unique_ptr<DownloadHistory> history(
      new DownloadHistory(&manager(), std::move(test_history_adapter)));
  history->AddObserver(&observer);
  EXPECT_FALSE(observer.on_history_query_complete_called_);
  ASSERT_FALSE(query_callback.is_null());

  // Now invoke the query completion callback.
  std::vector<history::DownloadRow> query_results;
  std::move(query_callback).Run(std::move(query_results));
  EXPECT_TRUE(observer.on_history_query_complete_called_);
  history->RemoveObserver(&observer);
}

// Test that Download.History.DownloadCount histogram is emitted with the number
// of rows received from history query.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_DownloadCountHistogram) {
  base::HistogramTester histogram_tester;
  class TestHistoryAdapter : public DownloadHistory::HistoryAdapter {
   public:
    explicit TestHistoryAdapter(
        history::HistoryService::DownloadQueryCallback* callback_storage)
        : HistoryAdapter(nullptr), query_callback_(callback_storage) {}
    void QueryDownloads(
        history::HistoryService::DownloadQueryCallback callback) override {
      *query_callback_ = std::move(callback);
    }

    raw_ptr<history::HistoryService::DownloadQueryCallback> query_callback_;
  };

  history::HistoryService::DownloadQueryCallback query_callback;
  auto test_history_adapter =
      std::make_unique<TestHistoryAdapter>(&query_callback);

  std::unique_ptr<DownloadHistory> history(
      new DownloadHistory(&manager(), std::move(test_history_adapter)));
  ASSERT_FALSE(query_callback.is_null());

  std::vector<history::DownloadRow> query_results(3);
  query_results[0].id = 1;
  query_results[1].id = 2;
  query_results[2].id = 3;
  std::move(query_callback).Run(std::move(query_results));

  histogram_tester.ExpectUniqueSample("Download.History.DownloadCount", 3, 1);
}

// Test that Download.History.DownloadCount.PostRemoval* histograms are emitted
// with the number of downloads loaded, excluding removed rows.
TEST_F(DownloadHistoryTest, DownloadCountPostRemovalHistograms) {
  // Loading `old` requires kRemoveOldDownloadsFromHistory to be disabled.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      download::features::kRemoveOldDownloadsFromHistory);
  base::HistogramTester histogram_tester;
  const base::Time now = base::Time::Now();

  history::DownloadRow removed, recent, last_90_days, old;
  // Removed because the DownloadManager doesn't create an item for it.
  InitDownloadRow(FILE_PATH_LITERAL("/foo/removed.pdf"),
                  "http://example.com/removed.pdf",
                  "http://example.com/referrer.html",
                  download::DownloadItem::COMPLETE, &removed);
  removed.id = 101;
  InitBasicItem(FILE_PATH_LITERAL("/foo/recent.pdf"),
                "http://example.com/recent.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &recent);
  InitBasicItem(FILE_PATH_LITERAL("/foo/last_90_days.pdf"),
                "http://example.com/last_90_days.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &last_90_days);
  last_90_days.start_time = now - base::Days(60);
  InitBasicItem(FILE_PATH_LITERAL("/foo/old.pdf"), "http://example.com/old.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &old);
  old.start_time = now - base::Days(200);

  CreateDownloadHistory({CreateDownloadHistoryEntry(
                             removed, LoadDownloadRowResult::kRemoveDownload),
                         CreateDownloadHistoryEntry(recent),
                         CreateDownloadHistoryEntry(last_90_days),
                         CreateDownloadHistoryEntry(old)});

  histogram_tester.ExpectUniqueSample("Download.History.DownloadCount", 4, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.DownloadCount.PostRemoval", 3, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.DownloadCount.PostRemoval.Last30Days", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.DownloadCount.PostRemoval.Last90Days", 2, 1);
  histogram_tester.ExpectTotalCount(
      "Download.History.HeavyProfile.MaxDownloadsPerDay", 0);
  histogram_tester.ExpectTotalCount(
      "Download.History.HeavyProfile.PercentByExtension", 0);
}

// Test that Download.History.HeavyProfile.* histograms are emitted only for
// time windows that meet the heavy profile threshold.
TEST_F(DownloadHistoryTest, HeavyProfileHistograms) {
  auto scoped_threshold =
      DownloadHistory::SetHeavyProfileThresholdForTesting(4);
  base::HistogramTester histogram_tester;
  const base::Time now = base::Time::Now();
  // Anchor timestamps to the start of a 24-hour Windows-epoch day bucket so
  // `recent1` and `recent2` always fall in the same day bucket.
  const base::Time yesterday = base::Time::FromDeltaSinceWindowsEpoch(
      base::Days(now.ToDeltaSinceWindowsEpoch().InDaysFloored() - 1));

  history::DownloadRow removed, recent1, recent2, recent3, last_90_days, old;
  InitDownloadRow(FILE_PATH_LITERAL("/foo/removed.pdf"),
                  "blob:https://alpha.example.com/removed",
                  "https://alpha.example.com/referrer.html",
                  download::DownloadItem::CANCELLED, &removed);
  removed.id = 101;
  removed.by_ext_id = "ext";
  removed.by_web_app_id = "app";
  removed.opened = true;
  removed.start_time = yesterday + base::Hours(1);

  InitBasicItem(FILE_PATH_LITERAL("/foo/report.pdf"),
                "blob:https://alpha.example.com/1",
                "https://alpha.example.com/referrer.html",
                download::DownloadItem::COMPLETE, &recent1);
  recent1.tab_url = GURL("https://alpha.example.com/page1");
  recent1.start_time = yesterday + base::Hours(1);
  recent1.by_ext_id = "ext_1";
  recent1.by_ext_name = "ext_name_1";
  recent1.opened = true;

  InitBasicItem(FILE_PATH_LITERAL("/foo/report (1).pdf"),
                "data:text/plain,hello",
                "https://alpha.example.com/referrer.html",
                download::DownloadItem::COMPLETE, &recent2);
  recent2.tab_url = GURL("https://alpha.example.com/page2");
  recent2.start_time = yesterday + base::Hours(2);
  recent2.by_web_app_id = "app_1";

  InitBasicItem(FILE_PATH_LITERAL("/foo/dir (1)/other.pdf"), "about:blank", "",
                download::DownloadItem::CANCELLED, &recent3);
  recent3.tab_url = GURL();
  recent3.start_time = yesterday - base::Days(10) + base::Hours(1);

  InitBasicItem(FILE_PATH_LITERAL("/foo/report - 2026-10-15T150004.123.pdf"),
                "https://alpha.example.com/report.pdf", "",
                download::DownloadItem::COMPLETE, &last_90_days);
  last_90_days.tab_url = GURL();
  last_90_days.start_time = yesterday - base::Days(60) + base::Hours(1);
  last_90_days.opened = true;

  InitBasicItem(FILE_PATH_LITERAL("/foo/archive (copy).zip"),
                "https://gamma.example.com/archive.zip",
                "https://gamma.example.com/referrer.html",
                download::DownloadItem::INTERRUPTED, &old);
  old.tab_url = GURL("https://gamma.example.com/page");
  old.start_time = yesterday - base::Days(200) + base::Hours(1);
  old.by_ext_id = "ext_2";
  old.by_ext_name = "ext_name_2";

  CreateDownloadHistory({CreateDownloadHistoryEntry(
                             removed, LoadDownloadRowResult::kRemoveDownload),
                         CreateDownloadHistoryEntry(recent1),
                         CreateDownloadHistoryEntry(recent2),
                         CreateDownloadHistoryEntry(recent3),
                         CreateDownloadHistoryEntry(last_90_days),
                         CreateDownloadHistoryEntry(old)});

  // Only 3 downloads were started in the last 30 days (< threshold of 4).
  histogram_tester.ExpectTotalCount(
      "Download.History.HeavyProfile.MaxDownloadsPerDay.Last30Days", 0);
  histogram_tester.ExpectTotalCount(
      "Download.History.HeavyProfile.PercentByExtension.Last30Days", 0);

  // 4 downloads were started in the last 90 days (>= threshold of 4).
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.MaxDownloadsPerDay.Last90Days", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentBlobOrDataUrl.Last90Days", 50, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentByExtension.Last90Days", 25, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentByWebApp.Last90Days", 25, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentFromTopOrigin.Last90Days", 75, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentIncomplete.Last90Days", 25, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentInPeakDay.Last90Days", 50, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentOpened.Last90Days", 50, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentUniquifiedDuplicates.Last90Days",
      50, 1);

  // 5 downloads were loaded in total (>= threshold of 4).
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.MaxDownloadsPerDay", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentBlobOrDataUrl", 40, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentByExtension", 40, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentByWebApp", 20, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentFromTopOrigin", 60, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentIncomplete", 40, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentInPeakDay", 40, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentOpened", 40, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.HeavyProfile.PercentUniquifiedDuplicates", 40, 1);
}

TEST_F(DownloadHistoryTest, GetPathWithoutUniquifier) {
  auto strip = [](const base::FilePath::CharType* path) {
    return DownloadHistory::GetPathWithoutUniquifier(base::FilePath(path));
  };

  // Unmodified paths without uniquifiers.
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report.pdf")), "/foo/report.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report")), "/foo/report");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/archive (copy).zip")),
            "/foo/archive (copy).zip");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report ().pdf")),
            "/foo/report ().pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (0).pdf")),
            "/foo/report (0).pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (01).pdf")),
            "/foo/report (01).pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (101).pdf")),
            "/foo/report (101).pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/Tax (2024).pdf")),
            "/foo/Tax (2024).pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (1)extra.pdf")),
            "/foo/report (1)extra.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/dir (1)/report.pdf")),
            "/foo/dir (1)/report.pdf");
  EXPECT_EQ(
      strip(FILE_PATH_LITERAL("/foo/dir - 2026-10-15T150004.123/report.pdf")),
      "/foo/dir - 2026-10-15T150004.123/report.pdf");

  // Numeric uniquifiers.
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (1).pdf")), "/foo/report.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (99).pdf")),
            "/foo/report.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (100).pdf")),
            "/foo/report.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (1)")), "/foo/report");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/archive (1).tar.gz")),
            "/foo/archive.tar.gz");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report (1) (2).pdf")),
            "/foo/report (1).pdf");

  // Timestamp uniquifiers.
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report - 2026-10-15T150004.123.pdf")),
            "/foo/report.pdf");
  EXPECT_EQ(strip(FILE_PATH_LITERAL("/foo/report - 2026-10-15T150004.123")),
            "/foo/report");
  EXPECT_EQ(
      strip(FILE_PATH_LITERAL("/foo/archive - 2026-10-15T150004.123.tar.gz")),
      "/foo/archive.tar.gz");
}

// Test that the OnHistoryQueryComplete() observer method is invoked for an
// observer that was added after the initial history query completing.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_OnHistoryQueryComplete_Post) {
  TestDownloadHistoryObserver observer;
  CreateDownloadHistory({});
  download_history()->AddObserver(&observer);
  EXPECT_TRUE(observer.on_history_query_complete_called_);
  download_history()->RemoveObserver(&observer);
}

// Test creating an completed item, saving it to the database, changing it,
// saving it back, removing it.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_Create) {
  // Create a fresh item not from history, OnDownloadCreated, OnDownloadUpdated,
  // OnDownloadRemoved.
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));

  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // Pretend that something changed on the item.
  EXPECT_CALL(item(0), GetOpened()).WillRepeatedly(Return(true));
  item(0).NotifyObserversDownloadUpdated();
  row.opened = true;
  // The previous row was cached in memory, all the changes will be updated
  // immediately
  ExpectDownloadUpdated(row, true);

  // Pretend that the user removed the item.
  IdSet ids;
  ids.insert(row.id);
  item(0).NotifyObserversDownloadRemoved();
  ExpectDownloadsRemoved(ids);
}

// Test creating a new item, saving it, removing it by setting it Temporary,
// changing it without saving it back because it's Temporary, clearing
// IsTemporary, saving it back, changing it, saving it back because it isn't
// Temporary anymore.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_Temporary) {
  // Create a fresh item not from history, OnDownloadCreated, OnDownloadUpdated,
  // OnDownloadRemoved.
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));

  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // Pretend the item was marked temporary. DownloadHistory should remove it
  // from history and start ignoring it.
  EXPECT_CALL(item(0), IsTemporary()).WillRepeatedly(Return(true));
  item(0).NotifyObserversDownloadUpdated();
  IdSet ids;
  ids.insert(row.id);
  ExpectDownloadsRemoved(ids);

  // Change something that would make DownloadHistory call UpdateDownload if the
  // item weren't temporary.
  EXPECT_CALL(item(0), GetReceivedBytes()).WillRepeatedly(Return(4200));
  item(0).NotifyObserversDownloadUpdated();
  ExpectNoDownloadUpdated();

  // Changing a temporary item back to a non-temporary item should make
  // DownloadHistory call CreateDownload.
  EXPECT_CALL(item(0), IsTemporary()).WillRepeatedly(Return(false));
  item(0).NotifyObserversDownloadUpdated();
  row.received_bytes = 4200;
  ExpectDownloadCreated(row);
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  EXPECT_CALL(item(0), GetReceivedBytes()).WillRepeatedly(Return(100));
  item(0).NotifyObserversDownloadUpdated();
  row.received_bytes = 100;
  ExpectDownloadUpdated(row, true);
}

// Test removing downloads while they're still being added.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_RemoveWhileAdding) {
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  // Instruct CreateDownload() to not callback to DownloadHistory immediately,
  // but to wait for FinishCreateDownload().
  set_slow_create_download(true);

  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));

  // Call OnDownloadRemoved before calling back to DownloadHistory::ItemAdded().
  // Instead of calling RemoveDownloads() immediately, DownloadHistory should
  // add the item's id to removed_while_adding_. Then, ItemAdded should
  // immediately remove the item's record from history.
  item(0).NotifyObserversDownloadRemoved();
  EXPECT_CALL(manager(), GetDownload(item(0).GetId()))
      .WillRepeatedly(Return(static_cast<download::DownloadItem*>(nullptr)));
  ExpectNoDownloadsRemoved();
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));

  // Now callback to DownloadHistory::ItemAdded(), and expect a call to
  // RemoveDownloads() for the item that was removed while it was being added.
  FinishCreateDownload();
  IdSet ids;
  ids.insert(row.id);
  ExpectDownloadsRemoved(ids);
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));
}

// Test loading multiple items from the database and removing them all.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_Multiple) {
  // Load a download from history, create the item, OnDownloadCreated,
  // OnDownloadUpdated, OnDownloadRemoved.
  history::DownloadRow row0, row1;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row0);
  InitBasicItem(FILE_PATH_LITERAL("/foo/qux.pdf"), "http://example.com/qux.pdf",
                "http://example.com/referrer1.html",
                download::DownloadItem::COMPLETE, &row1);
  {
    std::vector<CreateDownloadHistoryEntry> entries = {
        CreateDownloadHistoryEntry(row0), CreateDownloadHistoryEntry(row1)};
    CreateDownloadHistory(std::move(entries));
    ExpectNoDownloadCreated();
  }

  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(1)));

  // Pretend that the user removed both items.
  IdSet ids;
  ids.insert(row0.id);
  ids.insert(row1.id);
  item(0).NotifyObserversDownloadRemoved();
  item(1).NotifyObserversDownloadRemoved();
  ExpectDownloadsRemoved(ids);
}

// Test what happens when HistoryService/CreateDownload::CreateDownload() fails.
TEST_F(DownloadHistoryTest, DownloadHistoryTest_CreateFailed) {
  // Create a fresh item not from history, OnDownloadCreated, OnDownloadUpdated,
  // OnDownloadRemoved.
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));

  FailCreateDownload();
  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));

  EXPECT_CALL(item(0), GetReceivedBytes()).WillRepeatedly(Return(100));
  item(0).NotifyObserversDownloadUpdated();
  row.received_bytes = 100;
  ExpectDownloadCreated(row);
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
}

TEST_F(DownloadHistoryTest, DownloadHistoryTest_UpdateWhileAdding) {
  // Create a fresh item not from history, OnDownloadCreated, OnDownloadUpdated,
  // OnDownloadRemoved.
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  // Instruct CreateDownload() to not callback to DownloadHistory immediately,
  // but to wait for FinishCreateDownload().
  set_slow_create_download(true);

  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));

  // Pretend that something changed on the item.
  EXPECT_CALL(item(0), GetOpened()).WillRepeatedly(Return(true));
  item(0).NotifyObserversDownloadUpdated();

  FinishCreateDownload();
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // ItemAdded should call OnDownloadUpdated, which should detect that the item
  // changed while it was being added and call UpdateDownload immediately.
  row.opened = true;
  ExpectDownloadUpdated(row, true);
}

// Test creating and updating an completed item.
TEST_F(DownloadHistoryTest, CreateCompletedItem) {
  // Create a fresh item not from download DB
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  // Incomplete download will not be inserted into history.
  CallOnDownloadCreated(0);
  ExpectNoDownloadCreated();

  // Completed download should be inserted.
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  EXPECT_CALL(item(0), GetState())
      .WillRepeatedly(Return(download::DownloadItem::COMPLETE));
  row.state = history::DownloadState::COMPLETE;
  item(0).NotifyObserversDownloadUpdated();
  ExpectDownloadCreated(row);
}

// Test creating history download item that exists in DownloadDB.
TEST_F(DownloadHistoryTest, CreateHistoryItemInDownloadDB) {
  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  // Modify the item so it doesn't match the history record.
  EXPECT_CALL(item(0), GetReceivedBytes()).WillRepeatedly(Return(50));
  std::vector<CreateDownloadHistoryEntry> entries = {
      CreateDownloadHistoryEntry(row)};
  CreateDownloadHistory(std::move(entries));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // Modify the item, it should not trigger any updates.
  EXPECT_CALL(item(0), GetOpened()).WillRepeatedly(Return(true));
  item(0).NotifyObserversDownloadUpdated();
  ExpectNoDownloadUpdated();

  // Completes the item, it should trigger an update.
  EXPECT_CALL(item(0), GetState())
      .WillRepeatedly(Return(download::DownloadItem::COMPLETE));
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  row.opened = true;
  row.received_bytes = 50;
  row.state = history::DownloadState::COMPLETE;
  item(0).NotifyObserversDownloadUpdated();
  ExpectDownloadUpdated(row, true);
}

// Test that new in-progress download will not be added to history.
TEST_F(DownloadHistoryTest, CreateInProgressDownload) {
  // Create an in-progress download.
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  // Pretend the manager just created |item|.
  CallOnDownloadCreated(0);
  ExpectNoDownloadCreated();
  EXPECT_FALSE(DownloadHistory::IsPersisted(&item(0)));
}

// Test that in-progress save package updates are only persisted when fields
// actually change.
TEST_F(DownloadHistoryTest, InProgressSavePackageNoopSecondUpdate) {
  CreateDownloadHistory({});

  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);
  EXPECT_CALL(item(0), IsSavePackageDownload()).WillRepeatedly(Return(true));

  // Save package downloads are persisted even while in progress.
  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);

  EXPECT_CALL(item(0), GetReceivedBytes()).WillRepeatedly(Return(200));
  item(0).NotifyObserversDownloadUpdated();
  row.received_bytes = 200;
  ExpectDownloadUpdated(row, false);

  // No additional update should be issued if the state is unchanged.
  item(0).NotifyObserversDownloadUpdated();
  ExpectNoDownloadUpdated();
}

// Test that in-progress download already in history will be updated once it
// becomes non-resumable.
TEST_F(DownloadHistoryTest, InProgressHistoryItemBecomesNonResumable) {
  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  // Modify the item so it doesn't match the history record.
  EXPECT_CALL(item(0), GetLastReason())
      .WillRepeatedly(
          Return(download::DOWNLOAD_INTERRUPT_REASON_SERVER_FORBIDDEN));
  EXPECT_CALL(item(0), GetState())
      .WillRepeatedly(Return(download::DownloadItem::INTERRUPTED));
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  std::vector<CreateDownloadHistoryEntry> entries = {
      CreateDownloadHistoryEntry(row)};

  // Create the history and a db update should be triggered.
  CreateDownloadHistory(std::move(entries));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  row.interrupt_reason = download::DOWNLOAD_INTERRUPT_REASON_SERVER_FORBIDDEN;
  row.state = history::DownloadState::INTERRUPTED;
  ExpectDownloadUpdated(row, true);
}

// Test loading history download item that will be cleared by |manager_|
TEST_F(DownloadHistoryTest, RemoveClearedItemFromHistory) {
  history::DownloadRow row;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  std::vector<CreateDownloadHistoryEntry> entries = {
      CreateDownloadHistoryEntry(row, LoadDownloadRowResult::kRemoveDownload)};
  CreateDownloadHistory(std::move(entries));

  // The download should be removed from history afterwards.
  IdSet ids;
  ids.insert(row.id);
  ExpectDownloadsRemoved(ids);
}

// Test that large data URL will be truncated before being inserted into
// history.
TEST_F(DownloadHistoryTest, CreateLargeDataURLCompletedItem) {
  // Create a fresh item not from download DB
  CreateDownloadHistory({});

  history::DownloadRow row;
  std::string data_url = "data:text/html,";
  data_url.append(std::string(10000, 'a'));
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), data_url.c_str(),
                "http://example.com/referrer.html",
                download::DownloadItem::IN_PROGRESS, &row);

  // Incomplete download will not be inserted into history.
  CallOnDownloadCreated(0);
  ExpectNoDownloadCreated();

  // Completed download should be inserted.
  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));
  EXPECT_CALL(item(0), GetState())
      .WillRepeatedly(Return(download::DownloadItem::COMPLETE));
  row.state = history::DownloadState::COMPLETE;
  data_url.resize(8192);
  row.url_chain.back() = GURL(data_url);
  item(0).NotifyObserversDownloadUpdated();
  ExpectDownloadCreated(row);
}

// Tests that overwritten download is removed from history DB after the
// expiration time.
TEST_F(DownloadHistoryTest,
       DownloadHistoryTest_OverwrittenDownloadRemovedAfterExpiration) {
  std::map<std::string, std::string> params = {
      {download::kOverwrittenDownloadDeleteTimeFinchKey, "0"}};
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      download::features::kDeleteOverwrittenDownloads, params);
  // Load a download from history, create the item, OnDownloadCreated,
  // OnDownloadUpdated, OnDownloadRemoved.
  history::DownloadRow row0, row1, row2;
  InitDownloadRow(FILE_PATH_LITERAL("/foo/bar.pdf"),
                  "http://example.com/bar.pdf",
                  "http://example.com/referrer.html",
                  download::DownloadItem::COMPLETE, &row0);
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"),
                "http://example2.com/bar.pdf",
                "http://example.com/referrer1.html",
                download::DownloadItem::COMPLETE, &row1);
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"),
                "http://example2.com/bar.pdf",
                "http://example.com/referrer1.html",
                download::DownloadItem::IN_PROGRESS, &row2);
  {
    std::vector<CreateDownloadHistoryEntry> rows = {
        CreateDownloadHistoryEntry(row0, LoadDownloadRowResult::kSkipCreation),
        CreateDownloadHistoryEntry(row1), CreateDownloadHistoryEntry(row2)};
    CreateDownloadHistory(std::move(rows));

    ExpectNoDownloadCreated();
  }

  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(1)));
  EXPECT_EQ(item(0).GetState(), download::DownloadItem::COMPLETE);
  EXPECT_EQ(item(1).GetState(), download::DownloadItem::IN_PROGRESS);
}

// Tests that overwritten download is not removed from history DB before the
// expiration time.
TEST_F(DownloadHistoryTest,
       DownloadHistoryTest_OverwrittenDownloadNotRemovedPriorToExpiration) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      download::features::kDeleteOverwrittenDownloads);
  // Load a download from history, create the item, OnDownloadCreated,
  // OnDownloadUpdated, OnDownloadRemoved.
  history::DownloadRow row0, row1;
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row0);
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"),
                "http://example2.com/bar.pdf",
                "http://example.com/referrer1.html",
                download::DownloadItem::COMPLETE, &row1);
  {
    std::vector<CreateDownloadHistoryEntry> rows = {
        CreateDownloadHistoryEntry(row0), CreateDownloadHistoryEntry(row1)};
    CreateDownloadHistory(std::move(rows));

    ExpectNoDownloadCreated();
  }

  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(1)));
}

class DownloadHistoryRemoveOldDownloadsTest
    : public DownloadHistoryTest,
      public testing::WithParamInterface<bool> {
 public:
  DownloadHistoryRemoveOldDownloadsTest() {
    feature_list_.InitWithFeatureState(
        download::features::kRemoveOldDownloadsFromHistory, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DownloadHistoryRemoveOldDownloadsTest,
                         testing::Bool());

// Tests that completed downloads started more than 90 days ago are removed from
// history instead of being loaded iff kRemoveOldDownloadsFromHistory is
// enabled, and that other downloads are loaded either way.
TEST_P(DownloadHistoryRemoveOldDownloadsTest, LoadHistory) {
  const bool enabled = GetParam();
  base::HistogramTester histogram_tester;
  const base::Time now = base::Time::Now();

  history::DownloadRow recent, completed_89_days_ago, interrupted_old,
      completed_old;
  InitBasicItem(FILE_PATH_LITERAL("/foo/recent.pdf"),
                "http://example.com/recent.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &recent);
  InitBasicItem(FILE_PATH_LITERAL("/foo/completed_89_days_ago.pdf"),
                "http://example.com/completed_89_days_ago.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &completed_89_days_ago);
  completed_89_days_ago.start_time = now - base::Days(89);
  // Old interrupted downloads are left to DownloadManager to clear.
  InitBasicItem(FILE_PATH_LITERAL("/foo/interrupted_old.pdf"),
                "http://example.com/interrupted_old.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::INTERRUPTED, &interrupted_old);
  interrupted_old.start_time = now - base::Days(200);
  if (enabled) {
    InitDownloadRow(FILE_PATH_LITERAL("/foo/completed_old.pdf"),
                    "http://example.com/completed_old.pdf",
                    "http://example.com/referrer.html",
                    download::DownloadItem::COMPLETE, &completed_old);
  } else {
    InitBasicItem(FILE_PATH_LITERAL("/foo/completed_old.pdf"),
                  "http://example.com/completed_old.pdf",
                  "http://example.com/referrer.html",
                  download::DownloadItem::COMPLETE, &completed_old);
  }
  completed_old.start_time = now - base::Days(91);

  CreateDownloadHistory(
      {CreateDownloadHistoryEntry(recent),
       CreateDownloadHistoryEntry(completed_89_days_ago),
       CreateDownloadHistoryEntry(interrupted_old),
       CreateDownloadHistoryEntry(
           completed_old, enabled ? LoadDownloadRowResult::kSkipCreation
                                  : LoadDownloadRowResult::kCreateDownload)});

  if (enabled) {
    ExpectDownloadsRemoved({completed_old.id});
  } else {
    ExpectNoDownloadsRemoved();
  }
  histogram_tester.ExpectUniqueSample("Download.History.DownloadCount", 4, 1);
  histogram_tester.ExpectUniqueSample(
      "Download.History.DownloadCount.PostRemoval", enabled ? 3 : 4, 1);
}

// Tests that the age of downloads is measured from the most recent download
// rather than from now, so that recent downloads are kept after a forward clock
// jump.
TEST_P(DownloadHistoryRemoveOldDownloadsTest, AgeRelativeToMostRecentDownload) {
  const bool enabled = GetParam();
  const base::Time now = base::Time::Now();

  // Simulate a clock that jumped 200 days forward since the last download.
  history::DownloadRow most_recent, older_within_90_days, older_beyond_90_days;
  InitBasicItem(FILE_PATH_LITERAL("/foo/most_recent.pdf"),
                "http://example.com/most_recent.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &most_recent);
  most_recent.start_time = now - base::Days(200);
  InitBasicItem(FILE_PATH_LITERAL("/foo/older_within_90_days.pdf"),
                "http://example.com/older_within_90_days.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &older_within_90_days);
  older_within_90_days.start_time = now - base::Days(289);
  if (enabled) {
    InitDownloadRow(FILE_PATH_LITERAL("/foo/older_beyond_90_days.pdf"),
                    "http://example.com/older_beyond_90_days.pdf",
                    "http://example.com/referrer.html",
                    download::DownloadItem::COMPLETE, &older_beyond_90_days);
  } else {
    InitBasicItem(FILE_PATH_LITERAL("/foo/older_beyond_90_days.pdf"),
                  "http://example.com/older_beyond_90_days.pdf",
                  "http://example.com/referrer.html",
                  download::DownloadItem::COMPLETE, &older_beyond_90_days);
  }
  older_beyond_90_days.start_time = now - base::Days(291);

  CreateDownloadHistory(
      {CreateDownloadHistoryEntry(most_recent),
       CreateDownloadHistoryEntry(older_within_90_days),
       CreateDownloadHistoryEntry(
           older_beyond_90_days,
           enabled ? LoadDownloadRowResult::kSkipCreation
                   : LoadDownloadRowResult::kCreateDownload)});

  if (enabled) {
    ExpectDownloadsRemoved({older_beyond_90_days.id});
  } else {
    ExpectNoDownloadsRemoved();
  }
}

#if BUILDFLAG(IS_ANDROID)
// Test loading history download rows with content URIs retrieves display names.
TEST_F(DownloadHistoryTest, LoadContentUriDownloads) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // 1. Test a content document URI (handled by DownloadDocumentUriBridge).
  base::FilePath doc_file = temp_dir.GetPath().AppendASCII("test_doc_file.txt");
  ASSERT_TRUE(base::WriteFile(doc_file, "test content"));
  std::optional<base::FilePath> doc_uri =
      base::test::android::GetInMemoryContentDocumentUriFromCacheDirFilePath(
          doc_file);
  ASSERT_TRUE(doc_uri.has_value());
  ASSERT_TRUE(doc_uri->IsContentUri());

  history::DownloadRow row0;
  InitBasicItem(doc_uri->value().c_str(), "http://example.com/doc.txt",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row0);

  // 2. Test a FileProvider content URI (handled by DownloadCollectionBridge).
  base::FilePath collection_file =
      temp_dir.GetPath().AppendASCII("test_collection_file.txt");
  ASSERT_TRUE(base::WriteFile(collection_file, "test content"));
  std::optional<base::FilePath> collection_uri =
      base::test::android::GetContentUriFromCacheDirFilePath(collection_file);
  ASSERT_TRUE(collection_uri.has_value());
  ASSERT_TRUE(collection_uri->IsContentUri());

  history::DownloadRow row1;
  InitBasicItem(collection_uri->value().c_str(),
                "http://example.com/collection.txt",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row1);

  std::vector<CreateDownloadHistoryEntry> rows = {
      CreateDownloadHistoryEntry(row0, LoadDownloadRowResult::kCreateDownload,
                                 base::FilePath("test_doc_file.txt")),
      CreateDownloadHistoryEntry(row1, LoadDownloadRowResult::kCreateDownload,
                                 base::FilePath("test_collection_file.txt"))};
  CreateDownloadHistory(std::move(rows));
  ExpectNoDownloadCreated();
}

// Test loading history download rows with content URIs when
// kRetrieveDisplayNamesForHistoryDownloads is disabled.
TEST_F(DownloadHistoryTest, LoadContentUriDownloadsFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      download::features::kRetrieveDisplayNamesForHistoryDownloads);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath doc_file = temp_dir.GetPath().AppendASCII("test_doc_file.txt");
  ASSERT_TRUE(base::WriteFile(doc_file, "test content"));
  std::optional<base::FilePath> doc_uri =
      base::test::android::GetInMemoryContentDocumentUriFromCacheDirFilePath(
          doc_file);
  ASSERT_TRUE(doc_uri.has_value());
  ASSERT_TRUE(doc_uri->IsContentUri());

  history::DownloadRow row0;
  InitBasicItem(doc_uri->value().c_str(), "http://example.com/doc.txt",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row0);

  std::vector<CreateDownloadHistoryEntry> rows = {CreateDownloadHistoryEntry(
      row0, LoadDownloadRowResult::kCreateDownload, base::FilePath())};
  CreateDownloadHistory(std::move(rows));
  ExpectNoDownloadCreated();
}
#else
// Test that web app id is inserted into history.
TEST_F(DownloadHistoryTest, ByWebAppId) {
  // Create a fresh item not from download DB
  CreateDownloadHistory({});

  history::DownloadRow row;
  row.by_web_app_id = "by_web_app_id";
  InitBasicItem(FILE_PATH_LITERAL("/foo/bar.pdf"), "http://example.com/bar.pdf",
                "http://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &row);

  EXPECT_CALL(item(0), IsDone()).WillRepeatedly(Return(true));

  CallOnDownloadCreated(0);
  ExpectDownloadCreated(row);
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  EXPECT_NE(DownloadItemWebAppData::Get(&item(0)), nullptr);
}
#endif

TEST_F(DownloadHistoryTest, SkipsAndRemovesTransientRowFromHistory) {
  history::DownloadRow transient_row;
  InitDownloadRow(FILE_PATH_LITERAL("/custom/dir/transient_sample.bin"),
                  "https://example.com/transient.bin",
                  "https://example.com/referrer.html",
                  download::DownloadItem::INTERRUPTED, &transient_row);
  transient_row.id = history::ToHistoryDownloadId(100);
  transient_row.transient = true;
  transient_row.interrupt_reason = history::ToHistoryDownloadInterruptReason(
      download::DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED);

  history::DownloadRow completed_row;
  InitBasicItem(FILE_PATH_LITERAL("/custom/dir/completed_sample.pdf"),
                "https://example.com/completed.pdf",
                "https://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &completed_row);

  history::DownloadRow rejected_row;
  InitDownloadRow(FILE_PATH_LITERAL("/custom/dir/rejected.bin"),
                  "https://example.com/rejected.bin",
                  "https://example.com/referrer.html",
                  download::DownloadItem::COMPLETE, &rejected_row);
  rejected_row.id = history::ToHistoryDownloadId(3);

  CreateDownloadHistory(
      {CreateDownloadHistoryEntry(transient_row,
                                  LoadDownloadRowResult::kSkipCreation),
       CreateDownloadHistoryEntry(completed_row),
       CreateDownloadHistoryEntry(rejected_row,
                                  LoadDownloadRowResult::kRemoveDownload)});

  ExpectDownloadsRemoved({transient_row.id, rejected_row.id});
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));

  // A subsequent download assigned `rejected_row.id` must not be mistaken for
  // a history-restored item due to a stale `loading_id_`.
  history::DownloadRow fresh_row;
  InitBasicItem(FILE_PATH_LITERAL("/custom/dir/fresh.pdf"),
                "https://example.com/fresh.pdf",
                "https://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &fresh_row);
  ASSERT_EQ(rejected_row.id, fresh_row.id);
  EXPECT_CALL(item(1), IsDone()).WillRepeatedly(Return(true));
  CallOnDownloadCreated(1);
  ExpectDownloadCreated(fresh_row);
}

TEST_F(DownloadHistoryTest, SanitizesResumableInterruptedHistoryRow) {
  history::DownloadRow interrupted_row;
  InitBasicItem(FILE_PATH_LITERAL("/custom/dir/interrupted_sample.bin"),
                "https://example.com/interrupted.bin",
                "https://example.com/referrer.html",
                download::DownloadItem::INTERRUPTED, &interrupted_row);
  interrupted_row.interrupt_reason = history::ToHistoryDownloadInterruptReason(
      download::DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED);
  interrupted_row.download_slice_info = {
      history::DownloadSliceInfo(interrupted_row.id, 0, 50, false)};

  history::DownloadRow sanitized_row = interrupted_row;
  sanitized_row.current_path.clear();
  sanitized_row.target_path.clear();
  sanitized_row.etag.clear();
  sanitized_row.last_modified.clear();
  sanitized_row.received_bytes = 0;
  sanitized_row.download_slice_info.clear();

  history::DownloadRow completed_row;
  InitBasicItem(FILE_PATH_LITERAL("/custom/dir/completed_sample.pdf"),
                "https://example.com/completed.pdf",
                "https://example.com/referrer.html",
                download::DownloadItem::COMPLETE, &completed_row);

  EXPECT_CALL(manager(), AddObserver(_))
      .WillOnce([this](content::DownloadManager::Observer* observer) {
        SetManagerObserver(observer);
      });
  EXPECT_CALL(manager(), RemoveObserver(_));
  EXPECT_CALL(manager(), MockCreateDownloadItem(
                             GetCreateDownloadItemAdapterFromDownloadRow(
                                 sanitized_row, base::FilePath())))
      .WillOnce([this] {
        CallOnDownloadCreated(0);
        return &item(0);
      });
  EXPECT_CALL(manager(), MockCreateDownloadItem(
                             GetCreateDownloadItemAdapterFromDownloadRow(
                                 completed_row, base::FilePath())))
      .WillOnce([this] {
        CallOnDownloadCreated(1);
        return &item(1);
      });

  auto adapter = std::make_unique<FakeHistoryAdapter>();
  FakeHistoryAdapter* adapter_ptr = adapter.get();
  adapter_ptr->ExpectWillQueryDownloads({interrupted_row, completed_row});
  EXPECT_CALL(manager(), GetAllDownloads(_)).WillRepeatedly(Return());
  auto download_history =
      std::make_unique<DownloadHistory>(&manager(), std::move(adapter));
  content::RunAllPendingInMessageLoop(content::BrowserThread::UI);
  adapter_ptr->ExpectQueryDownloadsDone();
  adapter_ptr->ExpectNoDownloadsRemoved();
  adapter_ptr->ExpectNoDownloadUpdated();
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(0)));
  EXPECT_TRUE(DownloadHistory::IsPersisted(&item(1)));
  SetManagerObserver(nullptr);
}

}  // anonymous namespace
