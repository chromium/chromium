// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/services/storage/dom_storage/session_storage_impl.h"

#include <stdint.h>

#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/waitable_event.h"
#include "base/system/sys_info.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/token.h"
#include "base/trace_event/memory_allocator_dump_guid.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/services/storage/dom_storage/db_status.h"
#include "components/services/storage/dom_storage/dom_storage_constants.h"
#include "components/services/storage/dom_storage/dom_storage_histogram_helper.h"
#include "components/services/storage/dom_storage/features.h"
#include "components/services/storage/dom_storage/leveldb/session_storage_leveldb.h"
#include "components/services/storage/dom_storage/test_support/dom_storage_database_testing.h"
#include "components/services/storage/dom_storage/test_support/fake_dom_storage_database.h"
#include "components/services/storage/dom_storage/test_support/fake_dom_storage_database_factory.h"
#include "components/services/storage/dom_storage/test_support/scoped_dom_storage_database_factory_for_testing.h"
#include "components/services/storage/dom_storage/test_support/storage_area_test_util.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/dom_storage/session_storage_namespace_id.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

namespace storage {

namespace {

constexpr base::Token kTestSourceToken(1, 1);

std::vector<uint8_t> StringViewToUint8Vector(std::string_view s) {
  return std::vector<uint8_t>(s.begin(), s.end());
}

}  // namespace

// Base test fixture for `SessionStorageImpl` tests. Provides common setup
// including database initialization, storage area binding, and helper methods.
class SessionStorageImplTestBase : public testing::Test {
 public:
  SessionStorageImplTestBase() { CHECK(temp_dir_.CreateUniqueTempDir()); }

  SessionStorageImplTestBase(const SessionStorageImplTestBase&) = delete;
  SessionStorageImplTestBase& operator=(const SessionStorageImplTestBase&) =
      delete;

  ~SessionStorageImplTestBase() override { EXPECT_TRUE(temp_dir_.Delete()); }

  void TearDown() override {
    if (session_storage_) {
      ShutDownSessionStorage();
    }
  }

  void OnBadMessage(const std::string& reason) { bad_message_called_ = true; }

  void SetBackingMode(SessionStorageImpl::BackingMode backing_mode) {
    DCHECK(!session_storage_);
    backing_mode_ = backing_mode;
  }

  SessionStorageImpl* session_storage_impl() {
    if (!session_storage_) {
      remote_session_storage_.reset();
      // A database with `BackingMode::kNoDisk` has no on-disk location and is
      // constructed with an empty path.
      const base::FilePath path =
          backing_mode_ == SessionStorageImpl::BackingMode::kNoDisk
              ? base::FilePath()
              : temp_path();
      session_storage_ = std::make_unique<SessionStorageImpl>(
          path, backing_mode_, base::DoNothing(),
          remote_session_storage_.BindNewPipeAndPassReceiver());
    }
    return session_storage_.get();
  }

  mojom::SessionStorageControl* session_storage() {
    session_storage_impl();
    return remote_session_storage_.get();
  }

  void ResetSessionStorage() { session_storage_.reset(); }

  // Resets `session_storage_` and waits for database shutdown tasks to finish.
  void ShutDownSessionStorage() {
    if (!session_storage_) {
      return;
    }

    remote_session_storage_.FlushForTesting();

    scoped_refptr<base::SequencedTaskRunner> db_task_runner;
    // If the database was never opened, no need to wait for it to close.
    if (session_storage_->GetDatabaseForTesting()) {
      base::RunLoop loop;
      session_storage_->GetDatabaseForTesting()
          ->database()
          .PostTaskWithThisObject(
              base::BindLambdaForTesting([&](DomStorageDatabase*) {
                db_task_runner = base::SequencedTaskRunner::GetCurrentDefault();
                loop.Quit();
              }));
      loop.Run();
    }
    session_storage_.reset();
    if (db_task_runner) {
      base::RunLoop flush_db;
      db_task_runner->PostTask(FROM_HERE, flush_db.QuitClosure());
      flush_db.Run();
    }
  }

  void DoTestPut(const std::string& namespace_id,
                 const blink::StorageKey& storage_key,
                 std::string_view key,
                 std::string_view value,
                 bool should_persist) {
    session_storage()->CreateNamespace(namespace_id);
    mojo::Remote<blink::mojom::StorageArea> area;
    session_storage()->BindStorageArea(storage_key, namespace_id,
                                       area.BindNewPipeAndPassReceiver());
    EXPECT_TRUE(test::PutSync(area.get(), StringViewToUint8Vector(key),
                              StringViewToUint8Vector(value), std::nullopt,
                              test::MakeStorageAreaSource()));
    session_storage()->DeleteNamespace(namespace_id, should_persist);
  }

  std::optional<std::vector<uint8_t>> DoTestGet(
      const std::string& namespace_id,
      const blink::StorageKey& storage_key,
      std::string_view key) {
    session_storage()->CreateNamespace(namespace_id);
    mojo::Remote<blink::mojom::StorageArea> area;
    session_storage()->BindStorageArea(storage_key, namespace_id,
                                       area.BindNewPipeAndPassReceiver());

    // Use the GetAll interface because Gets are being removed.
    std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
    session_storage()->DeleteNamespace(namespace_id, true);

    std::vector<uint8_t> key_as_bytes = StringViewToUint8Vector(key);
    for (const auto& key_value : data) {
      if (key_value->key == key_as_bytes) {
        return key_value->value;
      }
    }
    return std::nullopt;
  }

 protected:
  const base::FilePath& temp_path() const { return temp_dir_.GetPath(); }
  void FlushMojo() { remote_session_storage_.FlushForTesting(); }
  bool IsSessionStorageConnected() const {
    return remote_session_storage_.is_connected();
  }

  // Ensures the database connection is fully established. As a result,
  // subsequent Mojo calls won't be deferred via RunWhenConnected.
  void EnsureDatabaseOpen() {
    base::RunLoop loop;
    session_storage_impl()->SetDatabaseOpenCallbackForTesting(
        loop.QuitClosure());
    loop.Run();
  }

  // Waits for all pending tasks on the database thread to complete.
  void WaitForDatabaseTasks() {
    base::RunLoop loop;
    session_storage_impl()
        ->GetDatabaseForTesting()
        ->database()
        .PostTaskWithThisObject(base::BindLambdaForTesting(
            [&](DomStorageDatabase*) { loop.Quit(); }));
    loop.Run();
  }

  void TestInvalidVersionOnDisk(std::string invalid_version_string);

  bool bad_message_called_ = false;

 protected:
  // Derived fixtures must initialize `feature_list_` and then call this from
  // their constructor.
  void InitializeTaskEnvironment(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT) {
    task_environment_ =
        std::make_unique<base::test::TaskEnvironment>(time_source);
  }

  base::test::TaskEnvironment& task_environment() { return *task_environment_; }

  base::test::ScopedFeatureList feature_list_;

 private:
  // TaskEnvironment initialization results in threads calling
  // `FeatureList::IsEnabled()`. On Android tests, this can race with
  // `FeatureList::InitWithFeatureState()` in the constructor. So, we hold the
  // TaskEnvironment in a `unique_ptr` which allows us to delay its
  // initialization until after the feature list is set up.
  std::unique_ptr<base::test::TaskEnvironment> task_environment_;
  base::ScopedTempDir temp_dir_;
  SessionStorageImpl::BackingMode backing_mode_ =
      SessionStorageImpl::BackingMode::kRestoreDiskState;
  std::unique_ptr<SessionStorageImpl> session_storage_;
  mojo::Remote<mojom::SessionStorageControl> remote_session_storage_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindRepeating(&SessionStorageImplTestBase::OnBadMessage,
                          base::Unretained(this))};
};

class SessionStorageImplTest
    : public testing::WithParamInterface</*is_sqlite_enabled=*/bool>,
      public SessionStorageImplTestBase {
 public:
  SessionStorageImplTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{kDomStorageSqlite, kDomStorageSqliteInMemory},
          /*disabled_features=*/{});
    } else {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{kDomStorageSqlite, kDomStorageSqliteInMemory});
    }
    InitializeTaskEnvironment();
  }
  ~SessionStorageImplTest() override = default;

  bool IsSqliteEnabled() const { return GetParam(); }

  base::FilePath GetDatabasePath() {
    return IsSqliteEnabled() ? DomStorageDatabase::GetSqlitePath(
                                   StorageType::kSessionStorage, temp_path())
                             : DomStorageDatabase::GetLevelDbPath(
                                   StorageType::kSessionStorage, temp_path());
  }

 protected:
  void PersistVictimNamespaces(const std::string& namespace_id1,
                               const std::string& namespace_id2) {
    const blink::StorageKey victim_storage_key =
        blink::StorageKey::CreateFromStringForTesting("https://victim.test");
    DoTestPut(namespace_id1, victim_storage_key, "victim_key1",
              "victim_secret1", /*should_persist=*/true);
    DoTestPut(namespace_id2, victim_storage_key, "victim_key2",
              "victim_secret2", /*should_persist=*/true);
    ShutDownSessionStorage();
  }

  void VerifyAttackerAreaHasNoLeakedData() {
    const std::string namespace_id3 =
        blink::AllocateSessionStorageNamespaceId();
    const blink::StorageKey attacker_storage_key =
        blink::StorageKey::CreateFromStringForTesting("https://attacker.test");
    session_storage()->CreateNamespace(namespace_id3);
    mojo::Remote<blink::mojom::StorageArea> area_n3;
    session_storage()->BindStorageArea(attacker_storage_key, namespace_id3,
                                       area_n3.BindNewPipeAndPassReceiver());
    const std::vector<uint8_t> attacker_key =
        StringViewToUint8Vector("attacker_key");
    const std::vector<uint8_t> attacker_value =
        StringViewToUint8Vector("attacker_value");
    ASSERT_TRUE(test::PutSync(area_n3.get(), attacker_key, attacker_value,
                              std::nullopt, test::MakeStorageAreaSource()));
    session_storage_impl()->FlushAreaForTesting(namespace_id3,
                                                attacker_storage_key);
    WaitForDatabaseTasks();

    std::vector<blink::mojom::KeyValuePtr> data =
        test::GetAllSync(area_n3.get());
    ASSERT_EQ(1u, data.size());
    EXPECT_EQ(attacker_key, data[0]->key);
    EXPECT_EQ(attacker_value, data[0]->value);
  }
};

INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    SessionStorageImplTest,
    testing::Bool(),
    /*name_generator=*/
    [](const testing::TestParamInfo<SessionStorageImplTest::ParamType>& info) {
      return info.param ? "SQLite" : "LevelDB";
    });

TEST_P(SessionStorageImplTest, CommitRecordsUpdateMapsHistogram) {
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");
  DomStorageDatabase::Key key = StringViewToUint8Vector("key");
  DomStorageDatabase::Value value = StringViewToUint8Vector("value");

  session_storage()->CreateNamespace(namespace_id);

  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  // Verify no data initially.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  // To filter out unrelated events from initialization, wait for database setup
  // to complete before starting histogram recording.
  WaitForDatabaseTasks();
  base::HistogramTester histograms;

  // Put a value and flush to ensure we queue committing it to disk.
  EXPECT_TRUE(test::PutSync(area.get(), key, value, std::nullopt,
                            test::MakeStorageAreaSource()));
  session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key);

  // Verify the key/value pair is present.
  data = test::GetAllSync(area.get());
  ASSERT_EQ(1ul, data.size());
  EXPECT_EQ(key, data[0]->key);
  EXPECT_EQ(value, data[0]->value);
  area.reset();

  // Wait for the commit to complete, then verify it succeeded (sample 0 = kOk)
  // via histogram.
  WaitForDatabaseTasks();
  histograms.ExpectUniqueSample("Storage.SessionStorage.UpdateMaps.OnDisk", 0,
                                1);

  // Verify duration histograms were recorded for the commit operations.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.UpdateMaps.OnDisk", 1);
}

TEST_P(SessionStorageImplTest, StartupShutdownSave) {
  base::HistogramTester histograms;

  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Verify no data.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(0ul, data.size());

  // Put some data. Use a large, incompressible value so the populated database
  // size exceeds 1 KB.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    base::RandBytesAsVector(4096), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Verify data is there.
  data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(1ul, data.size());
  area_n1.reset();

  // Delete the namespace and shutdown Session Storage, BUT persist the
  // namespace so it can be loaded again.
  session_storage()->DeleteNamespace(namespace_id1, true);
  ShutDownSessionStorage();
  histograms.ExpectTotalCount("Storage.SessionStorage.ShutdownDroppedChanges",
                              0);

  // This will re-initialize Session Storage and load the persisted namespace.
  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // The data from before should be here.
  data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(1ul, data.size());
  area_n1.reset();

  // Delete the namespace, shut down Session Storage, and do not persist the
  // data.
  session_storage()->DeleteNamespace(namespace_id1, false);
  ShutDownSessionStorage();
  histograms.ExpectTotalCount("Storage.SessionStorage.ShutdownDroppedChanges",
                              0);

  // This will re-initialize Session Storage and the namespace should be empty.
  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // The data from before should not be here.
  data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(0ul, data.size());

  // Sample value of 0 denotes DbStatus::Type::kOk. The database was opened 3
  // times: initial open, after first shutdown, and after second shutdown.
  histograms.ExpectUniqueSample("Storage.SessionStorage.OpenDatabase.OnDisk",
                                /*sample=*/0, 3);
  // DB size telemetry fires once per Open.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  histograms.ExpectTotalCount("Storage.SessionStorage.DatabaseOnDiskSizeKB", 3);
  // ReadAllMetadata is called once per database open.
  histograms.ExpectUniqueSample("Storage.SessionStorage.ReadAllMetadata.OnDisk",
                                /*sample=*/0, 3);

  // Only the GetAllSync after the first restart reads from disk; the others
  // operate on in-memory maps or empty namespaces.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.ReadMapKeyValues.OnDisk",
      /*sample=*/0, 1);

  // Verify duration histograms. OpenDatabase duration fires for each open.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.OpenDatabase2.OnDisk", 3);
  // GetAllSync after the first restart triggers a ReadMapKeyValues call.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.ReadMapKeyValues.OnDisk", 1);
  // ReadAllMetadata duration fires for each database open.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.ReadAllMetadata.OnDisk", 3);
  // Only shallow map cloning uses `PutMetadata()`.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.PutMetadata.OnDisk", 0);

  ShutDownSessionStorage();
  histograms.ExpectUniqueSample("Storage.SessionStorage.ShutdownDroppedChanges",
                                false, 1);
}

TEST_P(SessionStorageImplTest, ShutdownDroppedChanges) {
  base::HistogramTester histograms;

  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  session_storage()->CreateNamespace(namespace_id);

  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  // Add a key/value pair to the storage area.  Next time, the area will load as
  // non-empty, providing the test an opportunity to drop tasks on shutdown
  // during the load.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Reload the database.
  ShutDownSessionStorage();
  histograms.ExpectUniqueSample("Storage.SessionStorage.ShutdownDroppedChanges",
                                false, 1);
  histograms.ExpectTotalCount("Storage.SessionStorage.ShutdownDroppedChanges",
                              1);
  EnsureDatabaseOpen();

  // Re-open the namespace.
  session_storage_impl()->CreateNamespace(namespace_id);
  SessionStorageNamespaceImpl* namespace_impl =
      session_storage_impl()->GetNamespaceForTesting(namespace_id);
  ASSERT_NE(namespace_impl, nullptr);

  // Re-open the storage area.
  area.reset();
  session_storage_impl()->BindStorageArea(storage_key, namespace_id,
                                          area.BindNewPipeAndPassReceiver());
  SessionStorageAreaImpl* session_storage_area_impl =
      namespace_impl->GetStorageAreaForTesting(storage_key);
  ASSERT_NE(session_storage_area_impl, nullptr);
  StorageAreaImpl* storage_area_impl =
      session_storage_area_impl->data_map()->storage_area();

  // Create a `RunLoop` that quits when the storage area starts loading.
  base::RunLoop storage_area_loading_run_loop;
  storage_area_impl->SetLoadingStartedCallbackForTesting(
      storage_area_loading_run_loop.QuitClosure());

  // Put a value in the area, forcing the area to load and then immediately
  // shutdown while the area is loading.
  auto key2 = StringViewToUint8Vector("key2");
  auto value2 = StringViewToUint8Vector("value2");
  area->Put(key2, value2, /*client_old_value=*/std::nullopt, /*source=*/nullptr,
            /*callback=*/base::DoNothing());

  // Shutdown immediately after the area starts loading.
  storage_area_loading_run_loop.Run();
  ResetSessionStorage();

  // Shutdown discards the put, which prevents `key2` and `value2` from
  // persisting to the database.
  histograms.ExpectBucketCount("Storage.SessionStorage.ShutdownDroppedChanges",
                               true, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.ShutdownDroppedChanges",
                               false, 1);
  histograms.ExpectTotalCount("Storage.SessionStorage.ShutdownDroppedChanges",
                              2);

  // Re-open the database, which allows test tear down to wait for shutdown to
  // complete.
  EnsureDatabaseOpen();
}

TEST_P(SessionStorageImplTest, ShutdownWithPendingSyncGetAll) {
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  session_storage()->CreateNamespace(namespace_id);

  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  // Add a key/value pair to the storage area.  Next time, the area will load as
  // non-empty, providing the test an opportunity to drop tasks on shutdown
  // during the load.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Reload the database.
  ShutDownSessionStorage();
  EnsureDatabaseOpen();

  // Re-open the namespace.
  session_storage_impl()->CreateNamespace(namespace_id);
  SessionStorageNamespaceImpl* namespace_impl =
      session_storage_impl()->GetNamespaceForTesting(namespace_id);
  ASSERT_NE(namespace_impl, nullptr);

  // Re-open the storage area.
  area.reset();
  session_storage_impl()->BindStorageArea(storage_key, namespace_id,
                                          area.BindNewPipeAndPassReceiver());
  SessionStorageAreaImpl* session_storage_area_impl =
      namespace_impl->GetStorageAreaForTesting(storage_key);
  ASSERT_NE(session_storage_area_impl, nullptr);
  StorageAreaImpl* storage_area_impl =
      session_storage_area_impl->data_map()->storage_area();

  // Create a `RunLoop` that quits when the storage area starts loading.
  base::RunLoop storage_area_loading_run_loop;
  storage_area_impl->SetLoadingStartedCallbackForTesting(
      storage_area_loading_run_loop.QuitClosure());

  // Use another sequence to simulate a renderer that uses synchronous mojo to
  // get all of the map's key/value pairs.
  base::RunLoop sync_get_all_run_loop;
  mojo::PendingRemote<blink::mojom::StorageArea> pending_area = area.Unbind();
  scoped_refptr<base::SequencedTaskRunner> mojo_task_runner =
      base::ThreadPool::CreateSequencedTaskRunner(
          /*task_traits=*/{});

  mojo_task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        base::ScopedAllowBaseSyncPrimitivesForTesting sync_primitives;
        mojo::Remote<blink::mojom::StorageArea> area(std::move(pending_area));

        std::vector<blink::mojom::KeyValuePtr> data;
        area->GetAll(/*new_observer=*/mojo::NullRemote(), &data);

        // `SessionStorageImpl` dropped the `GetAll()` request during shutdown
        // before it completed.
        EXPECT_EQ(data.size(), 0u);
        sync_get_all_run_loop.Quit();
      }));

  // Shutdown immediately after the area starts loading.
  storage_area_loading_run_loop.Run();
  ResetSessionStorage();

  // Wait for the synchronous get all to finish.
  sync_get_all_run_loop.Run();

  // Re-open the database, which allows test tear down to wait for shutdown to
  // complete.
  EnsureDatabaseOpen();
}

TEST_P(SessionStorageImplTest, CloneBeforeBrowserClone) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  ss_namespace1->Clone(namespace_id2);
  area_n1.FlushForTesting();

  // Do the browser-side clone afterwards.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // The data should be in namespace 2.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(1ul, data.size());
}

TEST_P(SessionStorageImplTest, Cloning) {
  base::HistogramTester histograms;

  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Internally triggered clone before the put. The clone doesn't actually count
  // until a clone comes from the namespace.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  ss_namespace1->Clone(namespace_id2);
  area_n1.FlushForTesting();
  session_storage_impl()->FlushAreaForTesting(namespace_id1, storage_key1);
  area_n1.reset();
  ss_namespace1.reset();

  // Wait for the UpdateMaps triggered by FlushAreaForTesting to complete.
  WaitForDatabaseTasks();
  histograms.ExpectUniqueSample("Storage.SessionStorage.UpdateMaps.OnDisk", 0,
                                1);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // Delete the namespace and shut down Session Storage, BUT persist the
  // namespace so it can be loaded again. This tests the case where our cloning
  // works even though the namespace is deleted (but persisted on disk).
  session_storage()->DeleteNamespace(namespace_id1, true);

  // The data from before should be in namespace 2.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(1ul, data.size());

  // Put some data in namespace 2.
  EXPECT_TRUE(
      test::PutSync(area_n2.get(), StringViewToUint8Vector("key2"),
                    StringViewToUint8Vector("value2"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(2ul, data.size());

  // Re-open namespace 1, check that we don't have the extra data.
  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // We should only have the first value.
  data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(1ul, data.size());

  // Wait for async CloneMap to complete.
  WaitForDatabaseTasks();
  histograms.ExpectUniqueSample("Storage.SessionStorage.CloneMap.OnDisk",
                                /*sample=*/0, 1);
  histograms.ExpectTotalCount("Storage.SessionStorage.Duration.CloneMap.OnDisk",
                              1);
  histograms.ExpectUniqueSample("Storage.SessionStorage.PutMetadata.OnDisk",
                                /*sample=*/0, 1);
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.PutMetadata.OnDisk", 1);
}

TEST_P(SessionStorageImplTest, ImmediateCloning) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Immediate clone.
  session_storage()->CloneNamespace(namespace_id1, namespace_id2,
                                    mojom::SessionStorageCloneType::kImmediate);

  // Open the second namespace, ensure empty.
  {
    mojo::Remote<blink::mojom::StorageArea> area_n2;
    session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                       area_n2.BindNewPipeAndPassReceiver());
    std::vector<blink::mojom::KeyValuePtr> data =
        test::GetAllSync(area_n2.get());
    EXPECT_EQ(0ul, data.size());
  }

  // Delete that namespace, copy again after a put.
  session_storage()->DeleteNamespace(namespace_id2, false);
  FlushMojo();

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value2"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  session_storage()->CloneNamespace(namespace_id1, namespace_id2,
                                    mojom::SessionStorageCloneType::kImmediate);

  // Open the second namespace, ensure populated
  {
    mojo::Remote<blink::mojom::StorageArea> area_n2;
    session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                       area_n2.BindNewPipeAndPassReceiver());
    std::vector<blink::mojom::KeyValuePtr> data =
        test::GetAllSync(area_n2.get());
    EXPECT_EQ(1ul, data.size());
  }

  session_storage()->DeleteNamespace(namespace_id2, false);
  FlushMojo();

  // Verify that cloning from the namespace object will result in a bad message.
  session_storage()->CloneNamespace(namespace_id1, namespace_id2,
                                    mojom::SessionStorageCloneType::kImmediate);

  // This should cause a bad message.
  ss_namespace1->Clone(namespace_id2);
  ss_namespace1.FlushForTesting();

  EXPECT_TRUE(bad_message_called_);
}

TEST_P(SessionStorageImplTest, Scavenging) {
  // Create our namespace, shut down Session Storage, and leave that namespace
  // on disk; then verify that it is scavenged if we re-initialize Session
  // Storage without calling CreateNamespace.

  // Create, verify we have no data.
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  // This scavenge call should NOT delete the namespace, as we just created it.
  // Cause the connection to start loading, so we start scavenging mid-load.
  session_storage()->Flush();
  session_storage()->ScavengeUnusedNamespaces();
  FlushMojo();

  // Restart Session Storage.
  ShutDownSessionStorage();
  session_storage()->CreateNamespace(namespace_id1);

  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  area_n1.reset();

  // This scavenge call should NOT delete the namespace, as we never called
  // delete.
  session_storage()->ScavengeUnusedNamespaces();

  // Restart Session Storage.
  ShutDownSessionStorage();
  session_storage()->CreateNamespace(namespace_id1);

  // Delete the namespace and shut down Session Storage, BUT persist the
  // namespace so it can be loaded again.
  session_storage()->DeleteNamespace(namespace_id1, true);

  // This scavenge call should NOT delete the namespace, as we explicitly
  // persisted the namespace.
  session_storage()->ScavengeUnusedNamespaces();
  FlushMojo();

  ShutDownSessionStorage();

  // Re-initialize Session Storage, load the persisted namespace, and verify
  // we still have data.
  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(1ul, data.size());
  area_n1.reset();

  // Shutting down Session Storage without an explicit DeleteNamespace
  // should leave the data on disk.
  ShutDownSessionStorage();

  // Re-initialize Session Storage. Scavenge should now remove the namespace
  // as there has been no call to CreateNamespace. Check that the data is
  // empty.
  session_storage()->ScavengeUnusedNamespaces();
  FlushMojo();

  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());
  data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(0ul, data.size());
}

void SessionStorageImplTestBase::TestInvalidVersionOnDisk(
    std::string invalid_version_string) {
  base::HistogramTester histograms;
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  // Initialize Session Storage, add some data to it, and check that it's there.
  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  std::optional<std::vector<uint8_t>> opt_value =
      DoTestGet(namespace_id, storage_key, "key");
  ASSERT_TRUE(opt_value);
  EXPECT_EQ(StringViewToUint8Vector("value"), opt_value.value());

  ShutDownSessionStorage();
  {
    // Re-open the database.
    base::RunLoop open_db_run_loop;
    DbStatus status;

    std::unique_ptr<AsyncDomStorageDatabase> database =
        AsyncDomStorageDatabase::Open(
            StorageType::kSessionStorage, temp_path(),
            /*memory_dump_id=*/std::nullopt,
            /*dir_to_destroy=*/base::FilePath(),
            base::BindLambdaForTesting(
                [&](AsyncDomStorageDatabase::OpenOutcome outcome) {
                  status = outcome.open_status;
                  open_db_run_loop.Quit();
                }));

    open_db_run_loop.Run();
    ASSERT_TRUE(status.ok()) << status.ToString();

    // Mess up version number in database.
    PutVersionForTesting(*database, 654654);
  }

  opt_value = DoTestGet(namespace_id, storage_key, "key");
  EXPECT_FALSE(opt_value);

  // Write data again.
  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);

  ShutDownSessionStorage();

  // Data should have been preserved now.
  opt_value = DoTestGet(namespace_id, storage_key, "key");
  ASSERT_TRUE(opt_value);
  EXPECT_EQ(StringViewToUint8Vector("value"), opt_value.value());
  ShutDownSessionStorage();

  // The invalid version causes the database Open() to fail, triggering recovery
  // via the OpenFailure path.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroySucceeded, 1);
}

TEST_P(SessionStorageImplTest, InvalidVersionOnDisk) {
  ASSERT_NO_FATAL_FAILURE(TestInvalidVersionOnDisk("argh"));
}

TEST_P(SessionStorageImplTest, WrongVersionOnDisk) {
  ASSERT_NO_FATAL_FAILURE(TestInvalidVersionOnDisk("2"));
}

TEST_P(SessionStorageImplTest, CorruptionOnDisk) {
  base::HistogramTester histograms;

  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  // Initialize Session Storage, add some data to it, and check that it's there.
  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  std::optional<std::vector<uint8_t>> opt_value =
      DoTestGet(namespace_id, storage_key, "key");
  ASSERT_TRUE(opt_value);
  EXPECT_EQ(StringViewToUint8Vector("value"), opt_value.value());

  ShutDownSessionStorage();

  base::FilePath db_path = GetDatabasePath();
  if (IsSqliteEnabled()) {
    // Replace the SQLite database file with plain text.
    ASSERT_TRUE(base::WriteFile(db_path, "Corrupt database"));
  } else {
    // Delete manifest files to mess up opening DB.
    base::FileEnumerator file_enum(db_path, true, base::FileEnumerator::FILES,
                                   FILE_PATH_LITERAL("MANIFEST*"));
    for (base::FilePath name = file_enum.Next(); !name.empty();
         name = file_enum.Next()) {
      base::DeleteFile(name);
    }
  }

  opt_value = DoTestGet(namespace_id, storage_key, "key");
  EXPECT_FALSE(opt_value);

  // Write data again.
  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);

  ShutDownSessionStorage();

  // Data should have been preserved now.
  opt_value = DoTestGet(namespace_id, storage_key, "key");
  ASSERT_TRUE(opt_value);
  EXPECT_EQ(StringViewToUint8Vector("value"), opt_value.value());
  ShutDownSessionStorage();

  // LevelDB reports corruption as an IO error. The SQLiteResultCode maps to a
  // DbStatus::Type::kCorruption error.
  uint8_t sample = IsSqliteEnabled() ? /*kCorruption=*/2 : /*kIoError=*/5;
  histograms.ExpectBucketCount("Storage.SessionStorage.OpenDatabase.OnDisk",
                               sample, 1);

  // Verify recovery histogram was emitted for the open failure.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroySucceeded, 1);
  // Verify DestroyDatabase histogram recorded success during recovery.
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/0, 1);
  // The destroy duration is recorded for the same call.
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.DestroyDatabase.OnDisk", 1);
}

TEST_P(SessionStorageImplTest, RecreateOnCommitFailure) {
  base::HistogramTester histograms;

  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  blink::StorageKey storage_key2 =
      blink::StorageKey::CreateFromStringForTesting("http://asf.com");
  blink::StorageKey storage_key3 =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  size_t num_databases_destroyed = 0;

  // Open three connections to the database.
  mojo::Remote<blink::mojom::StorageArea> area_o1;
  mojo::Remote<blink::mojom::StorageArea> area_o2;
  mojo::Remote<blink::mojom::StorageArea> area_o3;
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace;
  session_storage()->CreateNamespace(namespace_id);
  session_storage()->BindNamespace(namespace_id,
                                   ss_namespace.BindNewPipeAndPassReceiver());
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area_o1.BindNewPipeAndPassReceiver());
  session_storage()->BindStorageArea(storage_key2, namespace_id,
                                     area_o2.BindNewPipeAndPassReceiver());
  session_storage()->BindStorageArea(storage_key3, namespace_id,
                                     area_o3.BindNewPipeAndPassReceiver());

  // Make sure the storage areas are bound and the database is open before we
  // start failing commits.
  FlushMojo();
  EnsureDatabaseOpen();
  WaitForDatabaseTasks();

  // Ensure that the first opened database always fails to write data.
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(
          base::BindLambdaForTesting([&](DomStorageDatabase* db) {
            db->MakeAllCommitsFailForTesting();
            db->SetDestructionCallbackForTesting(
                base::BindLambdaForTesting([&] { ++num_databases_destroyed; }));
          }));

  // Write data to trigger commit errors and force recovery. Recovery must
  // fire after exactly kCommitErrorThreshold + 1 failing commits.
  auto value = StringViewToUint8Vector("avalue");
  for (int i = 0; i <= kCommitErrorThreshold; ++i) {
    // Every write needs to be different to make sure there actually is a
    // change to commit.
    value[0]++;
    area_o1->Put(StringViewToUint8Vector("key"), value, std::nullopt,
                 test::MakeStorageAreaSource(),
                 base::BindOnce([](bool success) { EXPECT_TRUE(success); }));
    // Deliver the Put to the impl, immediately commit it to the DB sequence,
    // and wait for the commit's reply. The reply may fire recovery if this
    // commit's failure pushes `commit_error_count_` past
    // `kCommitErrorThreshold`.
    area_o1.FlushForTesting();
    session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);
    WaitForDatabaseTasks();
  }
  // Recovery recreates `database_` right away and opens and connects to it
  // asynchronously, so `database_` stays non-null during recovery.
  ASSERT_TRUE(session_storage_impl()->GetDatabaseForTesting());
  area_o1.reset();

  // Wait for the post-recovery database to be fully connected before
  // proceeding.
  EnsureDatabaseOpen();
  EXPECT_EQ(1u, num_databases_destroyed);

  // The connection to the second area should have closed as well.
  area_o2.FlushForTesting();
  ss_namespace.FlushForTesting();
  EXPECT_FALSE(area_o2.is_connected());
  EXPECT_FALSE(ss_namespace.is_connected());

  // Reconnect area_o1 to the new database, and try to read a value.
  ss_namespace.reset();
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area_o1.BindNewPipeAndPassReceiver());

  base::RunLoop delete_loop;
  test::MockStorageAreaObserver observer4;
  area_o1->AddObserver(observer4.Bind());
  area_o1->Delete(StringViewToUint8Vector("key"), std::nullopt,
                  test::MakeStorageAreaSource(), delete_loop.QuitClosure());

  // And deleting the value from the new area should have failed (as the
  // database is empty).
  delete_loop.Run();
  area_o1.reset();
  session_storage()->DeleteNamespace(namespace_id, true);

  {
    // Committing data should now work.
    DoTestPut(namespace_id, storage_key1, "key", "value",
              /*should_persist=*/true);
    std::optional<std::vector<uint8_t>> opt_value =
        DoTestGet(namespace_id, storage_key1, "key");
    ASSERT_TRUE(opt_value);
    EXPECT_EQ(StringViewToUint8Vector("value"), opt_value.value());
  }

  // Verify that commit failures were recorded in the histogram.
  // Sum > 0 means at least one non-zero (failure) sample was recorded.
  EXPECT_GT(histograms.GetTotalSum("Storage.SessionStorage.UpdateMaps.OnDisk"),
            0);

  // Verify recovery histogram was emitted for the commit error threshold.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.CommitErrorThresholdExceeded",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroySucceeded, 1);

  // Verify DestroyDatabase histogram recorded success during recovery.
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/0, 1);

  // Verify the commit error count was recorded when the counter was reset
  // during recovery.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.CommitErrorCountAtReset",
      kCommitErrorThreshold + 1, 1);
}

TEST_P(SessionStorageImplTest, DontRecreateOnRepeatedCommitFailure) {
  base::HistogramTester histograms;

  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  size_t num_databases_destroyed = 0;

  // Open a connection to the database.
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->CreateNamespace(namespace_id);
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area.BindNewPipeAndPassReceiver());
  // Make sure the storage area is bound and the database is open before we
  // start failing commits.
  FlushMojo();
  EnsureDatabaseOpen();
  WaitForDatabaseTasks();

  // Ensure that this database always fails to write data.
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(
          base::BindLambdaForTesting([&](DomStorageDatabase* db) {
            db->MakeAllCommitsFailForTesting();
            db->SetDestructionCallbackForTesting(
                base::BindLambdaForTesting([&] { ++num_databases_destroyed; }));
          }));

  // Write data to trigger commit errors and force recovery. Recovery must
  // fire after exactly kCommitErrorThreshold + 1 failing commits.
  auto value = StringViewToUint8Vector("avalue");
  std::optional<std::vector<uint8_t>> old_value = std::nullopt;
  for (int i = 0; i <= kCommitErrorThreshold; ++i) {
    // Every write needs to be different to make sure there actually is a
    // change to commit.
    area->Put(StringViewToUint8Vector("key"), value, old_value,
              test::MakeStorageAreaSource(),
              base::BindOnce([](bool success) { EXPECT_TRUE(success); }));
    // Deliver the Put to the impl, immediately commit it to the DB sequence,
    // and wait for the commit's reply. The reply may fire recovery if this
    // commit's failure pushes `commit_error_count_` past
    // `kCommitErrorThreshold`.
    area.FlushForTesting();
    session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);
    WaitForDatabaseTasks();
    old_value = value;
    value[0]++;
  }
  // Recovery recreates `database_` right away and opens and connects to it
  // asynchronously, so `database_` stays non-null during recovery.
  ASSERT_TRUE(session_storage_impl()->GetDatabaseForTesting());
  area.reset();

  // Wait for the post-recovery database to be fully connected before
  // proceeding.
  EnsureDatabaseOpen();
  EXPECT_EQ(1u, num_databases_destroyed);
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(base::BindOnce(
          [](DomStorageDatabase* db) { db->MakeAllCommitsFailForTesting(); }));

  // Reconnect a area to the database, and repeatedly write data to it again.
  // This time all should just keep getting written, and commit errors are
  // getting ignored.
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  old_value = std::nullopt;
  for (int i = 0; i < 64; ++i) {
    // Every write needs to be different to make sure there actually is a
    // change to commit.
    area->Put(StringViewToUint8Vector("key"), value, old_value,
              test::MakeStorageAreaSource(),
              base::BindOnce([](bool success) { EXPECT_TRUE(success); }));
    area.FlushForTesting();
    WaitForDatabaseTasks();
    // And we need to flush after every change. Otherwise changes get batched up
    // and only one commit is done some time later.
    session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);

    old_value = value;
    value[0]++;
  }

  // Should still be connected after all that.
  WaitForDatabaseTasks();
  EXPECT_TRUE(area.is_connected());

  // Verify recovery histogram was emitted for the first recovery.
  histograms.ExpectBucketCount(
      "Storage.SessionStorage.Recovery.CommitErrorThresholdExceeded",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroySucceeded, 1);

  // Verify that ongoing errors after recovery were reported.
  EXPECT_GE(histograms.GetBucketCount(
                "Storage.SessionStorage.Recovery.CommitErrorThresholdExceeded",
                DomStorageDatabaseRecoveryOutcome::
                    kOngoingErrorsAfterAttemptedRecovery),
            1);

  // Verify the commit error count was recorded during the first recovery.
  histograms.ExpectBucketCount("Storage.SessionStorage.CommitErrorCountAtReset",
                               kCommitErrorThreshold + 1, 1);

  session_storage()->DeleteNamespace(namespace_id, false);
  ShutDownSessionStorage();
}

class SessionStorageImplOnDiskSQLiteRolloutTestBase
    : public SessionStorageImplTestBase {
 public:
  // Shared helpers for the `SessionStorageImplOnDiskSQLiteRolloutTest` fixture.
  base::FilePath LevelDbDir() const {
    return DomStorageDatabase::GetLevelDbPath(StorageType::kSessionStorage,
                                              temp_path());
  }

  base::FilePath SqliteDbPath() const {
    return DomStorageDatabase::GetSqlitePath(StorageType::kSessionStorage,
                                             temp_path());
  }

  base::FilePath ExpTagPath() const {
    return LevelDbDir().AppendASCII("exp-v1");
  }

  bool LevelDbDirHasContents() const {
    return base::PathExists(LevelDbDir()) &&
           !base::IsDirectoryEmpty(LevelDbDir());
  }

  // Returns the real migration implementation. Tests may wrap it to control
  // when migration runs.
  static DomStorageDatabaseFactory::MigrationCallback
  GetDefaultMigrationCallback() {
    return DomStorageDatabaseFactory::GetMigrationCallback();
  }

  // Creates a real on-disk LevelDB database at `LevelDbDir()`. If `with_tag`
  // is true, also writes the experimental tag file next to the database.
  void CreateOnDiskLevelDb(bool with_tag) {
    scoped_refptr<base::SequencedTaskRunner> runner =
        base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
    {
      base::SequenceBound<SessionStorageLevelDB> db(
          runner, DomStorageDatabaseFactory::CreatePassKeyForTesting(),
          /*write_exp_tag=*/false);
      base::test::TestFuture<DbStatus> open_future;
      db.AsyncCall(&SessionStorageLevelDB::Open)
          .WithArgs(LevelDbDir(), std::nullopt)
          .Then(open_future.GetCallback());
      ASSERT_TRUE(open_future.Take().ok());
    }

    // Drain `runner` so the DB's destruction completes and releases its LOCK
    // before we touch the directory.
    base::RunLoop flush;
    runner->PostTask(FROM_HERE, flush.QuitClosure());
    flush.Run();

    if (with_tag) {
      ASSERT_TRUE(base::WriteFile(ExpTagPath(), ""));
    }
  }
};

class SessionStorageImplOnDiskSQLiteRolloutTest
    : public SessionStorageImplOnDiskSQLiteRolloutTestBase,
      public testing::WithParamInterface<
          std::optional<DomStorageSqliteRolloutStage>> {
 public:
  SessionStorageImplOnDiskSQLiteRolloutTest() {
    if (GetParam()) {
      feature_list_.InitWithFeaturesAndParameters(
          /*enabled_features=*/{{kDomStorageSqliteNewDatabases,
                                 {{"DomStorageSqliteNewDatabasesStage",
                                   kDomStorageSqliteNewDatabasesStage.GetName(
                                       stage())}}}},
          /*disabled_features=*/{kDomStorageSqlite, kDomStorageSqliteInMemory});
    } else {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{kDomStorageSqlite, kDomStorageSqliteInMemory,
                                 kDomStorageSqliteNewDatabases});
    }
    InitializeTaskEnvironment();
  }

  DomStorageSqliteRolloutStage stage() const {
    return GetParam().value_or(
        DomStorageSqliteRolloutStage::kUseLevelDbForNewDatabases);
  }

  // Whether a newly-created on-disk database uses the SQLite backend.
  bool UsesSqliteForNewDb() const {
    return stage() == DomStorageSqliteRolloutStage::kUseSqliteForNewDatabases ||
           stage() == DomStorageSqliteRolloutStage::kUseSqliteOnly;
  }

  // Whether new on-disk databases are attributed to the experiment (the
  // "OnDiskExperimental" histogram) rather than "OnDisk".
  bool IsExperimentalStage() const {
    return stage() == DomStorageSqliteRolloutStage::kUseLevelDbAsControl ||
           stage() == DomStorageSqliteRolloutStage::kUseSqliteForNewDatabases;
  }
};

INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    SessionStorageImplOnDiskSQLiteRolloutTest,
    testing::Values(DomStorageSqliteRolloutStage::kUseLevelDbOnly,
                    DomStorageSqliteRolloutStage::kUseLevelDbForNewDatabases,
                    DomStorageSqliteRolloutStage::kUseLevelDbAsControl,
                    DomStorageSqliteRolloutStage::kUseSqliteForNewDatabases,
                    DomStorageSqliteRolloutStage::kUseSqliteOnly,
                    std::nullopt),
    [](const testing::TestParamInfo<
        std::optional<DomStorageSqliteRolloutStage>>& info) {
      return info.param
                 ? kDomStorageSqliteNewDatabasesStage.GetName(*info.param)
                 : "Disabled";
    });

TEST_P(SessionStorageImplOnDiskSQLiteRolloutTest,
       NewDatabase_UsesConfiguredBackend) {
  base::HistogramTester histograms;
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  ShutDownSessionStorage();

  if (UsesSqliteForNewDb()) {
    EXPECT_TRUE(base::PathExists(SqliteDbPath()));
    EXPECT_FALSE(LevelDbDirHasContents());
  } else {
    EXPECT_FALSE(base::PathExists(SqliteDbPath()));
    EXPECT_TRUE(LevelDbDirHasContents());
  }
  // Only the control arm tags a newly-created LevelDB.
  EXPECT_EQ(base::PathExists(ExpTagPath()),
            stage() == DomStorageSqliteRolloutStage::kUseLevelDbAsControl);
  histograms.ExpectUniqueSample(
      IsExperimentalStage()
          ? "Storage.SessionStorage.OpenDatabase.OnDiskExperimental"
          : "Storage.SessionStorage.OpenDatabase.OnDisk",
      /*sample=*/0, /*expected_bucket_count=*/1);
  // DB size telemetry fires once per Open, with the `.OnDiskExperimental`
  // suffix on experimental rollout stages and unsuffixed otherwise.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  histograms.ExpectTotalCount(
      IsExperimentalStage()
          ? "Storage.SessionStorage.DatabaseOnDiskSizeKB.OnDiskExperimental"
          : "Storage.SessionStorage.DatabaseOnDiskSizeKB",
      1);
}

TEST_P(SessionStorageImplOnDiskSQLiteRolloutTest, PreExistingUntaggedLevelDb) {
  ASSERT_NO_FATAL_FAILURE(CreateOnDiskLevelDb(/*with_tag=*/false));
  base::HistogramTester histograms;
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  // The value round-trips through the active backend (SQLite for
  // kUseSqliteOnly, the reused LevelDB otherwise), proving the write landed
  // there rather than in an orphaned LevelDB.
  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"),
            StringViewToUint8Vector("value"));
  ShutDownSessionStorage();

  // kUseSqliteOnly creates a SQLite database, orphaning the existing LevelDB.
  // The other stages reuse the existing LevelDB. Either way, the LevelDB
  // directory stays on disk and the open is attributed to "OnDisk".
  EXPECT_EQ(base::PathExists(SqliteDbPath()),
            stage() == DomStorageSqliteRolloutStage::kUseSqliteOnly);
  EXPECT_TRUE(LevelDbDirHasContents());
  EXPECT_FALSE(base::PathExists(ExpTagPath()));
  histograms.ExpectUniqueSample("Storage.SessionStorage.OpenDatabase.OnDisk",
                                /*sample=*/0,
                                /*expected_bucket_count=*/1);
}

TEST_P(SessionStorageImplOnDiskSQLiteRolloutTest, PreExistingSqliteDb) {
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  // Persist data to a SQLite database, mimicking a profile that previously
  // used SQLite.
  {
    base::test::ScopedFeatureList sqlite_feature_list;
    sqlite_feature_list.InitAndEnableFeature(kDomStorageSqlite);
    DoTestPut(namespace_id, storage_key, "key", "value",
              /*should_persist=*/true);
    ShutDownSessionStorage();
  }
  ASSERT_TRUE(base::PathExists(SqliteDbPath()));
  ASSERT_FALSE(LevelDbDirHasContents());

  // Every stage except the LevelDB-only stages keeps using the existing SQLite
  // database. The LevelDB-only stages create a new LevelDB, orphaning the
  // SQLite database and its data.
  const bool uses_existing_sqlite =
      stage() != DomStorageSqliteRolloutStage::kUseLevelDbOnly &&
      stage() != DomStorageSqliteRolloutStage::kUseLevelDbAsControl;
  base::HistogramTester histograms;
  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"),
            uses_existing_sqlite
                ? std::optional(StringViewToUint8Vector("value"))
                : std::nullopt);
  ShutDownSessionStorage();

  EXPECT_TRUE(base::PathExists(SqliteDbPath()));
  EXPECT_EQ(LevelDbDirHasContents(), !uses_existing_sqlite);
  histograms.ExpectUniqueSample(
      IsExperimentalStage()
          ? "Storage.SessionStorage.OpenDatabase.OnDiskExperimental"
          : "Storage.SessionStorage.OpenDatabase.OnDisk",
      /*sample=*/0, /*expected_bucket_count=*/1);
}

TEST_P(SessionStorageImplOnDiskSQLiteRolloutTest, PreExistingTaggedLevelDb) {
  ASSERT_NO_FATAL_FAILURE(CreateOnDiskLevelDb(/*with_tag=*/true));
  base::HistogramTester histograms;
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  // The value round-trips through the active backend (SQLite for
  // kUseSqliteOnly, the reused LevelDB otherwise), proving the write landed
  // there rather than in an orphaned LevelDB.
  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"),
            StringViewToUint8Vector("value"));
  ShutDownSessionStorage();

  // kUseSqliteOnly creates a SQLite database, orphaning the existing LevelDB;
  // the other stages reuse it. The LevelDB directory and its tag stay on disk.
  EXPECT_EQ(base::PathExists(SqliteDbPath()),
            stage() == DomStorageSqliteRolloutStage::kUseSqliteOnly);
  EXPECT_TRUE(LevelDbDirHasContents());
  EXPECT_TRUE(base::PathExists(ExpTagPath()));
  // Only the control arm attributes a previously-tagged LevelDB to the
  // experiment; the other stages emit to "OnDisk".
  histograms.ExpectUniqueSample(
      stage() == DomStorageSqliteRolloutStage::kUseLevelDbAsControl
          ? "Storage.SessionStorage.OpenDatabase.OnDiskExperimental"
          : "Storage.SessionStorage.OpenDatabase.OnDisk",
      /*sample=*/0, /*expected_bucket_count=*/1);
}

// Exercises the destroy-then-open path of the factory under each rollout stage.
// `kClearDiskStateOnOpen` destroys any pre-existing on-disk database before
// opening. Verifies the persisted data is cleared and the resolved backend
// matches the stage's choice for a new database.
TEST_P(SessionStorageImplOnDiskSQLiteRolloutTest,
       DestroyAndOpenNewOnDiskDatabase) {
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example.com");

  // Persist data to disk using the stage's backend.
  DoTestPut(namespace_id, storage_key, "key", "value", /*should_persist=*/true);
  ShutDownSessionStorage();

  // Reopen without clearing and read the value back, proving it actually
  // persisted to disk.
  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"),
            StringViewToUint8Vector("value"));
  ShutDownSessionStorage();

  // Reopen with `kClearDiskStateOnOpen`, which destroys the pre-existing
  // on-disk database, and create a new one in its place based on the
  // rollout stage.
  SetBackingMode(SessionStorageImpl::BackingMode::kClearDiskStateOnOpen);
  base::HistogramTester histograms;
  // The previously persisted value is gone, proving the destroy ran.
  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"), std::nullopt);
  ShutDownSessionStorage();

  // The final backend should match the stage's choice for a new database.
  if (UsesSqliteForNewDb()) {
    EXPECT_TRUE(base::PathExists(SqliteDbPath()));
    EXPECT_FALSE(LevelDbDirHasContents());
  } else {
    EXPECT_FALSE(base::PathExists(SqliteDbPath()));
    EXPECT_TRUE(LevelDbDirHasContents());
  }
  // Only the control arm tags a newly-created LevelDB.
  EXPECT_EQ(base::PathExists(ExpTagPath()),
            stage() == DomStorageSqliteRolloutStage::kUseLevelDbAsControl);
  histograms.ExpectUniqueSample(
      IsExperimentalStage()
          ? "Storage.SessionStorage.OpenDatabase.OnDiskExperimental"
          : "Storage.SessionStorage.OpenDatabase.OnDisk",
      /*sample=*/0, /*expected_bucket_count=*/1);
}

// Test fixture for migrating an existing on-disk LevelDB to SQLite. Uses mock
// time to control when the migration inactivity timer fires.
class SessionStorageImplMigrationTest
    : public SessionStorageImplOnDiskSQLiteRolloutTestBase {
 public:
  // The inactivity timeout must elapse before an idle on-disk LevelDB
  // migrates to SQLite.
  static constexpr base::TimeDelta kExceedMigrationInactivityTimeout =
      kDomStorageSqliteMigrationInactivityTimeout +
      kDomStorageSqliteMigrationInactivityTimeout / 2;

  SessionStorageImplMigrationTest()
      : SessionStorageImplMigrationTest(/*enable_verification=*/true) {}

  bool IsSqlite() {
    return session_storage_impl()->GetDatabaseForTesting()->is_sqlite();
  }

  // Uses `SessionStorageImpl` with migration disabled to persist each of
  // `entries` to an on-disk LevelDB, mimicking a profile from before the
  // migration rollout. Each entry is a namespace ID, storage key, key and
  // value. Shuts down session storage afterwards.
  void CreateLevelDbWithEntries(
      const std::vector<
          std::tuple<std::string, blink::StorageKey, std::string, std::string>>&
          entries) {
    {
      base::test::ScopedFeatureList disabled_feature_list;
      disabled_feature_list.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{kDomStorageSqliteMigration, kDomStorageSqlite,
                                 kDomStorageSqliteNewDatabases});

      for (const auto& [namespace_id, storage_key, key, value] : entries) {
        DoTestPut(namespace_id, storage_key, key, value,
                  /*should_persist=*/true);
      }
      ASSERT_FALSE(IsSqlite());
      ShutDownSessionStorage();
    }
    ASSERT_TRUE(LevelDbDirHasContents());
    ASSERT_FALSE(base::PathExists(SqliteDbPath()));
  }

  // Verifies the database map for `storage_key` in `namespace_id` contains
  // `expected_entries`.
  void ExpectMapEquals(
      const std::string& namespace_id,
      const blink::StorageKey& storage_key,
      const std::map<DomStorageDatabase::Key, DomStorageDatabase::Value>&
          expected_entries) {
    const SessionStorageMetadata::NamespaceStorageKeyMap&
        namespace_storage_key_map = session_storage_impl()
                                        ->GetMetadataForTesting()
                                        .namespace_storage_key_map();
    auto namespace_it = namespace_storage_key_map.find(namespace_id);
    ASSERT_NE(namespace_it, namespace_storage_key_map.end());

    auto storage_key_it = namespace_it->second.find(storage_key);
    ASSERT_NE(storage_key_it, namespace_it->second.end());

    const DomStorageDatabase::MapLocator& map_locator = *storage_key_it->second;
    std::map<DomStorageDatabase::Key, DomStorageDatabase::Value> actual_entries;
    ASSERT_NO_FATAL_FAILURE(
        ReadMapKeyValuesSync(*session_storage_impl()->GetDatabaseForTesting(),
                             map_locator.Clone(), &actual_entries));
    EXPECT_EQ(actual_entries, expected_entries);
  }

 protected:
  explicit SessionStorageImplMigrationTest(bool enable_verification) {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{kDomStorageSqliteMigration,
                               {{kDomStorageSqliteMigrationVerification.name,
                                 enable_verification ? "true" : "false"}}}},
        /*disabled_features=*/{kDomStorageSqlite,
                               kDomStorageSqliteNewDatabases});
    InitializeTaskEnvironment(
        base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  }
};

TEST_F(SessionStorageImplMigrationTest, MigratesAfterInactivity) {
  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://example1.com");

  const blink::StorageKey storage_key2 =
      blink::StorageKey::CreateFromStringForTesting("http://example2.com");

  const DomStorageDatabase::Key key1 = StringViewToUint8Vector("key1");
  const DomStorageDatabase::Value value1 = StringViewToUint8Vector("value1");

  const DomStorageDatabase::Key key2 = StringViewToUint8Vector("key2");
  const DomStorageDatabase::Value value2 = StringViewToUint8Vector("value2");

  const DomStorageDatabase::Key key3 = StringViewToUint8Vector("key3");
  const DomStorageDatabase::Value value3 = StringViewToUint8Vector("value3");

  ASSERT_NO_FATAL_FAILURE(CreateLevelDbWithEntries(
      {{namespace_id, storage_key1, "key1", "value1"},
       {namespace_id, storage_key2, "key2", "value2"}}));

  // With migration enabled, `SessionStorageImpl` continues to use the existing
  // LevelDB until the database becomes idle.
  EnsureDatabaseOpen();
  EXPECT_FALSE(IsSqlite());

  // Keep a storage area bound across the migration to verify it keeps working
  // after the database switches to SQLite.
  session_storage()->CreateNamespace(namespace_id);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  ASSERT_EQ(data.size(), 1u);
  EXPECT_EQ(data[0]->key, key1);
  EXPECT_EQ(data[0]->value, value1);

  // Trigger the migration.
  task_environment().FastForwardBy(kExceedMigrationInactivityTimeout);
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsSqlite(); }));

  // The SQLite database replaces the LevelDB on disk.
  EXPECT_TRUE(base::PathExists(SqliteDbPath()));
  EXPECT_FALSE(base::PathExists(LevelDbDir()));
  EXPECT_FALSE(base::PathExists(
      SqliteDbPath().AddExtensionASCII(kSqliteMigrationStagingExtension)));

  // The migration copied all map entries and metadata.
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key1, /*expected_entries=*/{{key1, value1}}));
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key2, /*expected_entries=*/{{key2, value2}}));

  DomStorageDatabase::Metadata all_metadata;
  ASSERT_NO_FATAL_FAILURE(ReadAllMetadataSync(
      *session_storage_impl()->GetDatabaseForTesting(), &all_metadata));
  EXPECT_EQ(all_metadata.map_metadata.size(), 2u);

  // The storage area bound before the migration must write to SQLite.
  EXPECT_TRUE(test::PutSync(area.get(), key3, value3,
                            /*client_old_value=*/std::nullopt,
                            test::MakeStorageAreaSource()));
  session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);
  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, storage_key1,
                      /*expected_entries=*/{{key1, value1}, {key3, value3}}));
  area.reset();

  // Re-opening must use the migrated SQLite database.
  ShutDownSessionStorage();
  EnsureDatabaseOpen();

  EXPECT_TRUE(IsSqlite());
  EXPECT_FALSE(base::PathExists(LevelDbDir()));

  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, storage_key1,
                      /*expected_entries=*/{{key1, value1}, {key3, value3}}));
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key2, /*expected_entries=*/{{key2, value2}}));
}

// Unloads a storage area with uncommitted changes while migration is in
// progress. The area's changes must persist to the migrated SQLite database.
TEST_F(SessionStorageImplMigrationTest,
       UnloadStorageAreaWithPendingCommitDuringMigration) {
  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example1.com");

  const DomStorageDatabase::Key key1 = StringViewToUint8Vector("key1");
  const DomStorageDatabase::Value value1 = StringViewToUint8Vector("value1");

  const DomStorageDatabase::Key key2 = StringViewToUint8Vector("key2");
  const DomStorageDatabase::Value value2 = StringViewToUint8Vector("value2");

  ASSERT_NO_FATAL_FAILURE(CreateLevelDbWithEntries(
      {{namespace_id, storage_key, "key1", "value1"}}));

  // Pause migration after it starts. The override runs on the database
  // sequence and gives the test a closure that resumes the real migration.
  DomStorageDatabaseFactory::MigrationCallback default_migration_callback =
      GetDefaultMigrationCallback();

  base::test::TestFuture<base::OnceClosure> migration_started_future;
  base::OnceCallback<void(base::OnceClosure)> migration_started_callback =
      migration_started_future.GetSequenceBoundCallback();

  ScopedDomStorageDatabaseFactoryForTesting scoped_database_factory(
      /*migration_callback=*/base::BindLambdaForTesting(
          [&](StorageType storage_type, const base::FilePath& dir_to_open,
              const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&
                  memory_dump_id,
              DomStorageDatabaseFactory::OpenResultCallback callback,
              DomStorageDatabase* source) {
            std::move(migration_started_callback)
                .Run(base::BindPostTaskToCurrentDefault(base::BindOnce(
                    default_migration_callback, storage_type, dir_to_open,
                    memory_dump_id, std::move(callback),
                    base::Unretained(source))));
          }));

  EnsureDatabaseOpen();
  EXPECT_FALSE(IsSqlite());

  // Load the storage area before migration starts.
  session_storage()->CreateNamespace(namespace_id);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  ASSERT_EQ(data.size(), 1u);
  EXPECT_EQ(data[0]->key, key1);
  EXPECT_EQ(data[0]->value, value1);

  // Start the migration and wait for it to pause.
  task_environment().FastForwardBy(kExceedMigrationInactivityTimeout);
  base::OnceClosure resume_migration = migration_started_future.Take();
  EXPECT_FALSE(IsSqlite());

  // Change the storage area during migration, which creates a pending commit.
  EXPECT_TRUE(test::PutSync(area.get(), key2, value2,
                            /*client_old_value=*/std::nullopt,
                            test::MakeStorageAreaSource()));

  // Unbind and then unload the storage area while its commit is pending.
  area.reset();

  SessionStorageNamespaceImpl* namespace_impl =
      session_storage_impl()->GetNamespaceForTesting(namespace_id);
  ASSERT_NE(namespace_impl, nullptr);

  SessionStorageAreaImpl* session_storage_area =
      namespace_impl->GetStorageAreaForTesting(storage_key);
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !session_storage_area->IsBound(); }));

  session_storage_impl()->PurgeMemory();
  EXPECT_TRUE(session_storage_impl()
                  ->GetNamespaceForTesting(namespace_id)
                  ->HasAreaForStorageKeyForTesting(storage_key));

  // Finish the migration.
  std::move(resume_migration).Run();
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsSqlite(); }));

  // The unloaded storage area's change must persist after migration.
  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, storage_key,
                      /*expected_entries=*/{{key1, value1}, {key2, value2}}));

  // The change must also persist after re-opening the migrated database.
  ShutDownSessionStorage();
  EnsureDatabaseOpen();

  EXPECT_TRUE(IsSqlite());
  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, storage_key,
                      /*expected_entries=*/{{key1, value1}, {key2, value2}}));
}

// Commit errors during migration must not delete and recreate the database,
// which would destroy the LevelDB being migrated.
TEST_F(SessionStorageImplMigrationTest,
       CommitErrorsDuringMigrationDoNotRecreateDatabase) {
  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey migrated_storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example0.com");

  const DomStorageDatabase::Key key = StringViewToUint8Vector("key");
  const DomStorageDatabase::Value value = StringViewToUint8Vector("value");
  const DomStorageDatabase::Value new_value =
      StringViewToUint8Vector("new_value");

  ASSERT_NO_FATAL_FAILURE(CreateLevelDbWithEntries(
      {{namespace_id, migrated_storage_key, "key", "value"}}));

  // Pause migration after it starts. The override runs on the database
  // sequence and gives the test a closure that resumes the real migration.
  DomStorageDatabaseFactory::MigrationCallback default_migration_callback =
      GetDefaultMigrationCallback();

  base::test::TestFuture<base::OnceClosure> migration_started_future;
  base::OnceCallback<void(base::OnceClosure)> migration_started_callback =
      migration_started_future.GetSequenceBoundCallback();

  ScopedDomStorageDatabaseFactoryForTesting scoped_database_factory(
      /*migration_callback=*/base::BindLambdaForTesting(
          [&](StorageType storage_type, const base::FilePath& dir_to_open,
              const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&
                  memory_dump_id,
              DomStorageDatabaseFactory::OpenResultCallback callback,
              DomStorageDatabase* source) {
            std::move(migration_started_callback)
                .Run(base::BindPostTaskToCurrentDefault(base::BindOnce(
                    default_migration_callback, storage_type, dir_to_open,
                    memory_dump_id, std::move(callback),
                    base::Unretained(source))));
          }));

  EnsureDatabaseOpen();
  EXPECT_FALSE(IsSqlite());

  // Make all commits to the LevelDB fail.
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(base::BindOnce([](DomStorageDatabase* database) {
        database->MakeAllCommitsFailForTesting();
      }));

  // Change enough storage areas that a single failed commit exceeds the commit
  // error threshold.
  constexpr size_t kAreaCount = kCommitErrorThreshold + 1;
  auto storage_key_for_area = [](size_t index) {
    return blink::StorageKey::CreateFromStringForTesting(
        base::StringPrintf("http://example%zu.com", index + 1));
  };
  session_storage()->CreateNamespace(namespace_id);

  std::vector<mojo::Remote<blink::mojom::StorageArea>> areas(kAreaCount);
  for (size_t i = 0; i < kAreaCount; ++i) {
    base::test::TestFuture<bool> put_future;
    session_storage()->BindStorageArea(storage_key_for_area(i), namespace_id,
                                       areas[i].BindNewPipeAndPassReceiver());
    areas[i]->Put(key, value, /*client_old_value=*/std::nullopt,
                  test::MakeStorageAreaSource(), put_future.GetCallback());
    EXPECT_TRUE(put_future.Take());
  }

  // Block the database sequence, which prevents the commit from completing
  // until after migration starts.
  base::WaitableEvent unblock_database;
  base::ScopedClosureRunner scoped_unblock_database(base::BindOnce(
      &base::WaitableEvent::Signal, base::Unretained(&unblock_database)));
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(
          base::BindLambdaForTesting([&](DomStorageDatabase*) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
            unblock_database.Wait();
          }));

  // Commit all of the storage areas' changes in a single database operation.
  base::HistogramTester histograms;
  session_storage_impl()->GetDatabaseForTesting()->InitiateCommit();

  // Start the migration while the commit is pending.
  session_storage_impl()->GetDatabaseForTesting()->ForceMigrationForTesting();
  EXPECT_TRUE(session_storage_impl()->GetDatabaseForTesting()->is_migrating());

  // Unblock the database. The failed commit completes before the paused
  // migration notifies the test.
  scoped_unblock_database.RunAndReset();
  base::OnceClosure resume_migration = migration_started_future.Take();

  // The commit failed for all storage areas.
  histograms.ExpectTotalCount("Storage.SessionStorage.UpdateMaps.OnDisk", 1);
  EXPECT_EQ(
      histograms.GetBucketCount("Storage.SessionStorage.UpdateMaps.OnDisk", 0),
      0);

  // The commit errors did not recreate the database.
  histograms.ExpectTotalCount("Storage.SessionStorage.CommitErrorCountAtReset",
                              0);
  EXPECT_NE(session_storage_impl()->GetDatabaseForTesting(), nullptr);
  EXPECT_TRUE(session_storage_impl()->GetDatabaseForTesting()->is_migrating());
  EXPECT_TRUE(session_storage_impl()
                  ->GetNamespaceForTesting(namespace_id)
                  ->HasAreaForStorageKeyForTesting(storage_key_for_area(0)));

  // Finish the migration.
  std::move(resume_migration).Run();
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsSqlite(); }));

  // The migration preserved the LevelDB's data.
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(namespace_id, migrated_storage_key,
                                          /*expected_entries=*/{{key, value}}));

  // Commits succeed after migration.
  base::test::TestFuture<bool> put_future;
  areas[0]->Put(key, new_value, /*client_old_value=*/std::nullopt,
                test::MakeStorageAreaSource(), put_future.GetCallback());
  EXPECT_TRUE(put_future.Take());
  session_storage_impl()->FlushAreaForTesting(namespace_id,
                                              storage_key_for_area(0));

  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, storage_key_for_area(0),
                      /*expected_entries=*/{{key, new_value}}));
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Recovery.CommitErrorThresholdExceeded", 0);
}

// Shutting down during migration drops uncommitted changes because commits
// wait for migration to finish. `SessionStorageImpl` must record the dropped
// changes in the `MigrationDroppedChanges` histogram.
TEST_F(SessionStorageImplMigrationTest,
       ShutdownDuringMigrationRecordsDroppedChanges) {
  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey changed_storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example1.com");
  const blink::StorageKey unchanged_storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://example2.com");

  const DomStorageDatabase::Key key1 = StringViewToUint8Vector("key1");
  const DomStorageDatabase::Value value1 = StringViewToUint8Vector("value1");
  const DomStorageDatabase::Value value2 = StringViewToUint8Vector("value2");

  ASSERT_NO_FATAL_FAILURE(CreateLevelDbWithEntries(
      {{namespace_id, changed_storage_key, "key1", "value1"},
       {namespace_id, unchanged_storage_key, "key1", "value2"}}));

  {
    // Pause migration after it starts. The override runs on the database
    // sequence and gives the test a closure that resumes the real migration.
    // The test never resumes the migration.
    DomStorageDatabaseFactory::MigrationCallback default_migration_callback =
        GetDefaultMigrationCallback();

    base::test::TestFuture<base::OnceClosure> migration_started_future;
    base::OnceCallback<void(base::OnceClosure)> migration_started_callback =
        migration_started_future.GetSequenceBoundCallback();

    ScopedDomStorageDatabaseFactoryForTesting scoped_database_factory(
        /*migration_callback=*/base::BindLambdaForTesting(
            [&](StorageType storage_type, const base::FilePath& dir_to_open,
                const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&
                    memory_dump_id,
                DomStorageDatabaseFactory::OpenResultCallback callback,
                DomStorageDatabase* source) {
              std::move(migration_started_callback)
                  .Run(base::BindPostTaskToCurrentDefault(base::BindOnce(
                      default_migration_callback, storage_type, dir_to_open,
                      memory_dump_id, std::move(callback),
                      base::Unretained(source))));
            }));

    EnsureDatabaseOpen();
    EXPECT_FALSE(IsSqlite());

    // Load both storage areas before migration starts.
    session_storage()->CreateNamespace(namespace_id);
    mojo::Remote<blink::mojom::StorageArea> changed_area;
    session_storage()->BindStorageArea(
        changed_storage_key, namespace_id,
        changed_area.BindNewPipeAndPassReceiver());
    EXPECT_EQ(test::GetSync(changed_area.get(), key1), value1);

    mojo::Remote<blink::mojom::StorageArea> unchanged_area;
    session_storage()->BindStorageArea(
        unchanged_storage_key, namespace_id,
        unchanged_area.BindNewPipeAndPassReceiver());
    EXPECT_EQ(test::GetSync(unchanged_area.get(), key1), value2);

    // Start the migration and wait for it to pause.
    task_environment().FastForwardBy(kExceedMigrationInactivityTimeout);
    base::OnceClosure resume_migration = migration_started_future.Take();
    ASSERT_TRUE(
        session_storage_impl()->GetDatabaseForTesting()->is_migrating());

    // Change one storage area during migration, which creates a pending
    // commit.
    base::test::TestFuture<bool> put_future;
    changed_area->Put(key1, value2, /*client_old_value=*/std::nullopt,
                      test::MakeStorageAreaSource(), put_future.GetCallback());
    EXPECT_TRUE(put_future.Take());

    ASSERT_TRUE(session_storage_impl()
                    ->GetNamespaceForTesting(namespace_id)
                    ->GetStorageAreaForTesting(changed_storage_key)
                    ->data_map()
                    ->storage_area()
                    ->HasPendingCommit());
    ASSERT_FALSE(session_storage_impl()
                     ->GetNamespaceForTesting(namespace_id)
                     ->GetStorageAreaForTesting(unchanged_storage_key)
                     ->data_map()
                     ->storage_area()
                     ->HasPendingCommit());

    // Shut down while migrating. Only the changed storage area drops changes.
    base::HistogramTester histograms;
    ShutDownSessionStorage();
    histograms.ExpectBucketCount(
        "Storage.SessionStorage.MigrationDroppedChanges", true, 1);
    histograms.ExpectBucketCount(
        "Storage.SessionStorage.MigrationDroppedChanges", false, 1);
    histograms.ExpectBucketCount(
        "Storage.SessionStorage.ShutdownDroppedChanges", false, 2);
  }

  // The dropped change did not persist to the LevelDB, which shutdown left
  // intact.
  EXPECT_TRUE(LevelDbDirHasContents());
  EnsureDatabaseOpen();
  ASSERT_FALSE(IsSqlite());
  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, changed_storage_key,
                      /*expected_entries=*/{{key1, value1}}));
  ASSERT_NO_FATAL_FAILURE(
      ExpectMapEquals(namespace_id, unchanged_storage_key,
                      /*expected_entries=*/{{key1, value2}}));
}

// Runs migration with the `kDomStorageSqliteMigrationVerification` feature
// parameter disabled, which skips verifying the migrated data.
class SessionStorageImplMigrationWithoutVerificationTest
    : public SessionStorageImplMigrationTest {
 public:
  SessionStorageImplMigrationWithoutVerificationTest()
      : SessionStorageImplMigrationTest(/*enable_verification=*/false) {}
};

TEST_F(SessionStorageImplMigrationWithoutVerificationTest,
       MigratesAfterInactivity) {
  ASSERT_FALSE(kDomStorageSqliteMigrationVerification.Get());

  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://example1.com");

  const blink::StorageKey storage_key2 =
      blink::StorageKey::CreateFromStringForTesting("http://example2.com");

  const DomStorageDatabase::Key key1 = StringViewToUint8Vector("key1");
  const DomStorageDatabase::Value value1 = StringViewToUint8Vector("value1");

  const DomStorageDatabase::Key key2 = StringViewToUint8Vector("key2");
  const DomStorageDatabase::Value value2 = StringViewToUint8Vector("value2");

  ASSERT_NO_FATAL_FAILURE(CreateLevelDbWithEntries(
      {{namespace_id, storage_key1, "key1", "value1"},
       {namespace_id, storage_key2, "key2", "value2"}}));

  EnsureDatabaseOpen();
  EXPECT_FALSE(IsSqlite());

  // Trigger the migration.
  task_environment().FastForwardBy(kExceedMigrationInactivityTimeout);
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsSqlite(); }));

  // The SQLite database replaces the LevelDB on disk.
  EXPECT_TRUE(base::PathExists(SqliteDbPath()));
  EXPECT_FALSE(base::PathExists(LevelDbDir()));
  EXPECT_FALSE(base::PathExists(
      SqliteDbPath().AddExtensionASCII(kSqliteMigrationStagingExtension)));

  // The migration copied all map entries and metadata.
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key1, /*expected_entries=*/{{key1, value1}}));
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key2, /*expected_entries=*/{{key2, value2}}));

  DomStorageDatabase::Metadata all_metadata;
  ASSERT_NO_FATAL_FAILURE(ReadAllMetadataSync(
      *session_storage_impl()->GetDatabaseForTesting(), &all_metadata));
  EXPECT_EQ(all_metadata.map_metadata.size(), 2u);

  // Re-opening must use the migrated SQLite database.
  ShutDownSessionStorage();
  EnsureDatabaseOpen();

  EXPECT_TRUE(IsSqlite());
  EXPECT_FALSE(base::PathExists(LevelDbDir()));

  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key1, /*expected_entries=*/{{key1, value1}}));
  ASSERT_NO_FATAL_FAILURE(ExpectMapEquals(
      namespace_id, storage_key2, /*expected_entries=*/{{key2, value2}}));
}

// Test fixture for tests that use fake database implementations. These tests
// do not depend on the real SQLite/LevelDB backend and run only once.
class SessionStorageImplFakeDbTest : public SessionStorageImplTestBase {
 public:
  SessionStorageImplFakeDbTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kDomStorageSqlite, kDomStorageSqliteInMemory});
    InitializeTaskEnvironment();
  }
};

// Parametrized over the on-disk metrics type to verify that recovery and
// commit-error histograms carry the rollout-experiment suffix
// `.OnDiskExperimental` for the experiment arm and none otherwise. This matches
// the database's reported metrics type.
class SessionStorageImplFakeDbRolloutTest
    : public SessionStorageImplFakeDbTest,
      public testing::WithParamInterface<DatabaseMetricsType> {};

INSTANTIATE_TEST_SUITE_P(
    /*no prefix*/,
    SessionStorageImplFakeDbRolloutTest,
    testing::Values(DatabaseMetricsType::kOnDisk,
                    DatabaseMetricsType::kOnDiskExperimental),
    [](const testing::TestParamInfo<DatabaseMetricsType>& info) {
      return info.param == DatabaseMetricsType::kOnDiskExperimental
                 ? "Experimental"
                 : "NonExperimental";
    });

// After recovery, some commit errors occur but resolve via a successful commit.
// Verifies the kTransientErrorsAfterAttemptedRecovery and commit-error-count
// histograms are emitted with the suffix matching the database's metrics type.
TEST_P(SessionStorageImplFakeDbRolloutTest, TransientErrorsAfterRecovery) {
  const DatabaseMetricsType metrics_type = GetParam();
  base::HistogramTester histograms;

  size_t num_databases_destroyed = 0;

  // Each database starts with UpdateMaps returning IOError. The test switches
  // the second database to OK mid-flight to simulate transient errors. The open
  // override counts the opens that destroy the pre-existing database so we can
  // later assert recovery actually destroyed and re-created the database.
  ScopedDomStorageDatabaseFactoryForTesting scoped_factory(
      base::BindLambdaForTesting(
          [&](StorageType, const base::FilePath& dir_to_open,
              const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&,
              const base::FilePath& dir_to_destroy,
              DomStorageDatabaseFactory::OpenResultCallback callback) {
            if (!dir_to_destroy.empty()) {
              ++num_databases_destroyed;
            }
            auto fake =
                std::make_unique<FakeDomStorageDatabase>(DbStatus::OK());
            fake->SetUpdateMapsStatus(DbStatus::IOError("test"));
            DomStorageDatabaseFactory::OpenResult result;
            result.SetDatabase(GetTaskRunnerForDb(dir_to_open),
                               std::move(fake));
            result.metrics_type = metrics_type;
            result.open_status = DbStatus::OK();
            if (!dir_to_destroy.empty()) {
              result.destroy_outcome =
                  DomStorageDatabaseFactory::DestroyOutcome{DbStatus::OK(),
                                                            metrics_type};
            }
            std::move(callback).Run(std::move(result));
          }));

  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  // Wait for the first database to open, then bind a storage area.
  session_storage()->CreateNamespace(namespace_id);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area.BindNewPipeAndPassReceiver());
  // Make sure the storage area is bound and the database is open before we
  // start the loop.
  FlushMojo();
  EnsureDatabaseOpen();
  WaitForDatabaseTasks();

  // Write data to trigger commit errors and force recovery. Recovery must
  // fire after exactly kCommitErrorThreshold + 1 failing commits.
  auto value = StringViewToUint8Vector("avalue");
  std::optional<std::vector<uint8_t>> old_value = std::nullopt;
  for (int i = 0; i <= kCommitErrorThreshold; ++i) {
    area->Put(StringViewToUint8Vector("key"), value, old_value,
              test::MakeStorageAreaSource(),
              base::BindOnce([](bool success) { EXPECT_TRUE(success); }));
    // Deliver the Put to the impl, immediately commit it to the DB sequence,
    // and wait for the commit's reply. The reply may fire recovery if this
    // commit's failure pushes `commit_error_count_` past
    // `kCommitErrorThreshold`.
    area.FlushForTesting();
    session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);
    WaitForDatabaseTasks();
    old_value = value;
    value[0]++;
  }
  // Recovery recreates `database_` right away and opens and connects to it
  // asynchronously, so `database_` stays non-null during recovery.
  ASSERT_TRUE(session_storage_impl()->GetDatabaseForTesting());
  area.reset();

  // Wait for the post-recovery database to be fully connected before
  // proceeding.
  EnsureDatabaseOpen();
  EXPECT_EQ(1u, num_databases_destroyed);

  // Reconnect and write a few times to accumulate some errors (fewer than the
  // threshold).
  session_storage()->BindStorageArea(storage_key1, namespace_id,
                                     area.BindNewPipeAndPassReceiver());
  old_value = std::nullopt;
  for (int i = 0; i < 3; ++i) {
    // Every write needs to be different to make sure there actually is a
    // change to commit.
    base::test::TestFuture<bool> success_future;
    area->Put(StringViewToUint8Vector("key"), value, old_value,
              test::MakeStorageAreaSource(), success_future.GetCallback());
    EXPECT_TRUE(success_future.Take());
    session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);

    old_value = value;
    value[0]++;
  }

  // Stop failing commits and do one more write so the successful commit
  // triggers the transient errors histogram.
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(
          base::BindLambdaForTesting([](DomStorageDatabase* db) {
            static_cast<FakeDomStorageDatabase*>(db)->SetUpdateMapsStatus(
                DbStatus::OK());
          }));
  {
    base::test::TestFuture<bool> success_future;
    area->Put(StringViewToUint8Vector("key"), value, old_value,
              test::MakeStorageAreaSource(), success_future.GetCallback());
    EXPECT_TRUE(success_future.Take());
  }
  session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key1);
  WaitForDatabaseTasks();
  EXPECT_TRUE(area.is_connected());

  // Verify the transient errors histogram was emitted exactly once.
  const std::string suffix(MaybeGetOnDiskExperimentalSuffix(metrics_type));
  histograms.ExpectBucketCount(
      "Storage.SessionStorage.Recovery.CommitErrorThresholdExceeded" + suffix,
      DomStorageDatabaseRecoveryOutcome::kTransientErrorsAfterAttemptedRecovery,
      1);

  // Verify the commit error count was recorded: once during the initial
  // recovery (kCommitErrorThreshold + 1) and once when the successful commit
  // reset the 3 transient errors.
  histograms.ExpectBucketCount(
      "Storage.SessionStorage.CommitErrorCountAtReset" + suffix,
      kCommitErrorThreshold + 1, 1);
  histograms.ExpectBucketCount(
      "Storage.SessionStorage.CommitErrorCountAtReset" + suffix, 3, 1);
}

// Both disk opens fail, destroy succeeds, in-memory open succeeds. The recovery
// outcome and destroy histograms keep the database's metrics-type suffix even
// though recovery falls back to in-memory, because the metrics type is captured
// when recovery starts.
TEST_P(SessionStorageImplFakeDbRolloutTest,
       FallbackToInMemory_DestroySucceeded) {
  const DatabaseMetricsType metrics_type = GetParam();
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/2,
                                             /*num_destroy_failures=*/0);
  fake_factory.SetOnDiskMetricsType(metrics_type);

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure" +
          std::string(MaybeGetOnDiskExperimentalSuffix(metrics_type)),
      DomStorageDatabaseRecoveryOutcome::
          kRecoveredToInMemoryBothDestroysSucceeded,
      1);
  // Two successful destroys during recovery (one per failed open attempt).
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.DestroyDatabase" +
          std::string(GetHistogramSuffix(metrics_type)),
      /*sample=*/0, 2);
}

// Both disk opens fail, destroy also fails, in-memory open succeeds.
TEST_F(SessionStorageImplFakeDbTest, FallbackToInMemory_DestroyFailed) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/2,
                                             /*num_destroy_failures=*/2);

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToInMemoryBothDestroysFailed,
      1);
  // Sample 5 = DbStatus::Type::kIoError.
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/5, 2);
}

// All three opens fail (disk, disk retry, in-memory), destroys succeed.
TEST_F(SessionStorageImplFakeDbTest, GaveUp_DestroySucceeded) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/3,
                                             /*num_destroy_failures=*/0);

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kGaveUpBothDestroysSucceeded, 1);
  // Two successful destroys during recovery (one per failed open attempt).
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/0, 2);
}

// All three opens fail, destroy also fails.
TEST_F(SessionStorageImplFakeDbTest, GaveUp_DestroyFailed) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/3,
                                             /*num_destroy_failures=*/1);

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kGaveUpFirstDestroyFailed, 1);
}

// First open fails, destroy fails, second open succeeds on disk.
TEST_F(SessionStorageImplFakeDbTest, RecoveredToDisk_DestroyFailed) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(
      /*num_open_failures=*/1,
      /*num_destroy_failures=*/std::numeric_limits<int>::max());

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroyFailed, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/5, 1);
}

// Both disk opens fail, first destroy fails, second succeeds, in-memory open
// succeeds.
TEST_F(SessionStorageImplFakeDbTest, FallbackToInMemory_FirstDestroyFailed) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/2,
                                             /*num_destroy_failures=*/1);

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToInMemoryFirstDestroyFailed,
      1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/0, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/5, 1);
}

// Both disk opens fail, first destroy succeeds, second fails, in-memory open
// succeeds.
TEST_F(SessionStorageImplFakeDbTest, FallbackToInMemory_SecondDestroyFailed) {
  base::HistogramTester histograms;
  // First destroy succeeds, second fails.
  int destroy_count = 0;
  FakeDomStorageDatabaseFactory fake_factory(
      /*num_open_failures=*/2, base::BindLambdaForTesting([&destroy_count]() {
        return destroy_count++ >= 1 ? DbStatus::IOError("test")
                                    : DbStatus::OK();
      }));

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample("Storage.SessionStorage.Recovery.OpenFailure",
                                DomStorageDatabaseRecoveryOutcome::
                                    kRecoveredToInMemorySecondDestroyFailed,
                                1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/0, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/5, 1);
}

// All three opens fail, first destroy succeeds, second fails.
TEST_F(SessionStorageImplFakeDbTest, GaveUp_SecondDestroyFailed) {
  base::HistogramTester histograms;
  // First destroy succeeds, second fails.
  int destroy_count = 0;
  FakeDomStorageDatabaseFactory fake_factory(
      /*num_open_failures=*/3, base::BindLambdaForTesting([&destroy_count]() {
        return destroy_count++ >= 1 ? DbStatus::IOError("test")
                                    : DbStatus::OK();
      }));

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kGaveUpSecondDestroyFailed, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/0, 1);
  histograms.ExpectBucketCount("Storage.SessionStorage.DestroyDatabase.OnDisk",
                               /*sample=*/5, 1);
}

// All three opens fail, both destroys fail.
TEST_F(SessionStorageImplFakeDbTest, GaveUp_BothDestroysFailed) {
  base::HistogramTester histograms;
  FakeDomStorageDatabaseFactory fake_factory(
      /*num_open_failures=*/3,
      /*num_destroy_failures=*/std::numeric_limits<int>::max());

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure",
      DomStorageDatabaseRecoveryOutcome::kGaveUpBothDestroysFailed, 1);
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/5, 2);
}

// In-memory open fails, retry succeeds. No Destroy() because there is nothing
// on disk.
TEST_F(SessionStorageImplFakeDbTest, InMemoryRecovery_Succeeded) {
  base::HistogramTester histograms;
  SetBackingMode(SessionStorageImpl::BackingMode::kNoDisk);

  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/1,
                                             /*num_destroy_failures=*/0);

  EnsureDatabaseOpen();

  // Recovery should succeed.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure.InMemory",
      /*sample=*/true, 1);
}

// Both in-memory opens fail, gave up. No Destroy() because there is nothing on
// disk.
TEST_F(SessionStorageImplFakeDbTest, InMemoryRecovery_GaveUp) {
  base::HistogramTester histograms;
  SetBackingMode(SessionStorageImpl::BackingMode::kNoDisk);

  FakeDomStorageDatabaseFactory fake_factory(/*num_open_failures=*/2,
                                             /*num_destroy_failures=*/0);

  EnsureDatabaseOpen();

  // Recovery should fail.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.OpenFailure.InMemory",
      /*sample=*/false, 1);
}

// ReadAllMetadata fails after a successful open, triggering recovery via the
// MetadataReadFailure path.
TEST_F(SessionStorageImplFakeDbTest, MetadataReadFailure) {
  base::HistogramTester histograms;
  bool first_create = true;
  ScopedDomStorageDatabaseFactoryForTesting scoped_factory(
      base::BindLambdaForTesting(
          [&](StorageType, const base::FilePath& dir_to_open,
              const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&,
              const base::FilePath& dir_to_destroy,
              DomStorageDatabaseFactory::OpenResultCallback callback) {
            auto fake =
                std::make_unique<FakeDomStorageDatabase>(DbStatus::OK());
            if (first_create) {
              first_create = false;
              fake->SetReadAllMetadataResult(
                  base::unexpected(DbStatus::Corruption("test")));
            }
            DomStorageDatabaseFactory::OpenResult result;
            result.SetDatabase(GetTaskRunnerForDb(dir_to_open),
                               std::move(fake));
            result.metrics_type = DatabaseMetricsType::kOnDisk;
            result.open_status = DbStatus::OK();
            if (!dir_to_destroy.empty()) {
              result.destroy_outcome =
                  DomStorageDatabaseFactory::DestroyOutcome{
                      DbStatus::OK(), DatabaseMetricsType::kOnDisk};
            }
            std::move(callback).Run(std::move(result));
          }));

  EnsureDatabaseOpen();

  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.Recovery.MetadataReadFailure",
      DomStorageDatabaseRecoveryOutcome::kRecoveredToDiskDestroySucceeded, 1);
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/0, 1);
}

TEST_P(SessionStorageImplTest, GetUsage) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());
  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  base::RunLoop loop;
  session_storage()->GetUsage(base::BindLambdaForTesting(
      [&](std::vector<mojom::SessionStorageUsageInfoPtr> usage) {
        loop.Quit();
        ASSERT_EQ(1u, usage.size());
        EXPECT_EQ(storage_key1, usage[0]->storage_key);
        EXPECT_EQ(namespace_id1, usage[0]->namespace_id);
      }));
  loop.Run();
}

TEST_P(SessionStorageImplTest, DeleteStorage) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  // First, test deleting data for a namespace that is open.
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  session_storage()->DeleteStorage(storage_key1, namespace_id1,
                                   base::DoNothing());

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  // Next, test that it deletes the data even if there isn't a namespace open.
  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  area.reset();

  // Delete the namespace and shutdown Session Storage, BUT persist the
  // namespace so it can be loaded again.
  session_storage()->DeleteNamespace(namespace_id1, true);
  ShutDownSessionStorage();

  // Ensure the database is fully open before calling methods.
  EnsureDatabaseOpen();

  base::HistogramTester histograms;
  session_storage()->DeleteStorage(storage_key1, namespace_id1,
                                   base::DoNothing());

  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());
  data.clear();
  data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  WaitForDatabaseTasks();
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.DeleteStorageKeysFromSession.OnDisk", 0, 1);
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.DeleteStorageKeysFromSession.OnDisk", 1);

  // Run `CleanUpStorage()` to remove any traces of deleted data.
  base::RunLoop run_loop;
  session_storage()->CleanUpStorage(run_loop.QuitClosure());
  run_loop.Run();

  // `CleanUpStorage()` must succeed.
  histograms.ExpectUniqueSample(
      "Storage.SessionStorage.CleanUpStaleData.OnDisk",
      /*sample=*/0, 1);
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.CleanUpStaleData.OnDisk", 1);
}

TEST_P(SessionStorageImplTest, PurgeInactiveWrappers) {
  DomStorageDatabase::Key key = StringViewToUint8Vector("key1");
  DomStorageDatabase::Key value = StringViewToUint8Vector("value1");

  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());

  // Write a key/value pair to the map in `area`.
  EXPECT_TRUE(
      test::PutSync(area.get(), key, value, std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  session_storage_impl()->FlushAreaForTesting(namespace_id1, storage_key1);
  area.reset();

  // Find the `MapLocator` required to modify the map's key/values in the
  // database.
  const SessionStorageMetadata::NamespaceStorageKeyMap&
      namespace_storage_key_map = session_storage_impl()
                                      ->GetMetadataForTesting()
                                      .namespace_storage_key_map();
  auto namespace_it = namespace_storage_key_map.find(namespace_id1);
  ASSERT_NE(namespace_it, namespace_storage_key_map.end());

  const std::map<blink::StorageKey,
                 scoped_refptr<DomStorageDatabase::SharedMapLocator>>&
      storage_key_map = namespace_it->second;
  auto storage_key_it = storage_key_map.find(storage_key1);
  ASSERT_NE(storage_key_it, storage_key_map.end());

  // Verify the key/value pair exists in the database.
  const DomStorageDatabase::MapLocator& map_locator = *storage_key_it->second;
  std::map<DomStorageDatabase::Key, DomStorageDatabase::Value> map_entries;
  ASSERT_NO_FATAL_FAILURE(
      ReadMapKeyValuesSync(*session_storage_impl()->GetDatabaseForTesting(),
                           map_locator.Clone(), &map_entries));
  EXPECT_EQ(map_entries.size(), 1u);
  EXPECT_EQ(map_entries[key], value);

  // Delete the key/value pair from the database.
  FakeCommitter committer(session_storage_impl()->GetDatabaseForTesting(),
                          map_locator.Clone());
  committer.ClearMapSync();

  // Verify the key/value pair no longer exists in the database.
  ASSERT_NO_FATAL_FAILURE(
      ReadMapKeyValuesSync(*session_storage_impl()->GetDatabaseForTesting(),
                           map_locator.Clone(), &map_entries));
  EXPECT_EQ(map_entries.size(), 0u);

  // Now open many new wrappers (for different storage_keys) to trigger clean
  // up.
  for (int i = 1; i <= 100; ++i) {
    blink::StorageKey storage_key =
        blink::StorageKey::CreateFromStringForTesting(
            base::StringPrintf("http://example.com:%d", i));
    session_storage()->BindStorageArea(storage_key, namespace_id1,
                                       area.BindNewPipeAndPassReceiver());
    FlushMojo();
    area.reset();
  }

  // And make sure caches were actually cleared.
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());
}

// TODO(crbug.com/40650136): Flakes when verifying no data found.
TEST_P(SessionStorageImplTest, ClearDiskState) {
  SetBackingMode(SessionStorageImpl::BackingMode::kClearDiskStateOnOpen);
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());

  // Verify no data.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  area.reset();

  // Delete the namespace and shut down Session Storage, BUT persist the
  // namespace on disk.
  session_storage()->DeleteNamespace(namespace_id1, true);
  ShutDownSessionStorage();

  // This will re-initialize Session Storage and load the persisted namespace,
  // but it should have been deleted due to our backing mode.
  base::HistogramTester histograms;
  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area.BindNewPipeAndPassReceiver());

  // The data from before should not be here, because SessionStorageImpl
  // clears disk space on open.
  data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  // BackingMode::kClearDiskStateOnOpen should record its Destroy result and
  // its duration.
  histograms.ExpectUniqueSample("Storage.SessionStorage.DestroyDatabase.OnDisk",
                                /*sample=*/0, 1);
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.DestroyDatabase.OnDisk", 1);
}

TEST_P(SessionStorageImplTest, ClearDiskStateOnOpenWithEmptyPathUsesInMemory) {
  // When kClearDiskStateOnOpen is set but the path is empty (in-memory
  // profile), the DB should be opened in-memory.
  SetBackingMode(SessionStorageImpl::BackingMode::kNoDisk);

  mojo::Remote<mojom::SessionStorageControl> remote;
  auto impl = std::make_unique<SessionStorageImpl>(
      base::FilePath(), SessionStorageImpl::BackingMode::kClearDiskStateOnOpen,
      base::DoNothing(), remote.BindNewPipeAndPassReceiver());

  // Trigger connection and verify data operations work.
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  remote->CreateNamespace(namespace_id);
  mojo::Remote<blink::mojom::StorageArea> area;
  remote->BindStorageArea(
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com"),
      namespace_id, area.BindNewPipeAndPassReceiver());
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  EXPECT_EQ(0ul, data.size());

  // Verify in-memory mode was used despite kClearDiskStateOnOpen.
  EXPECT_TRUE(impl->in_memory_);
}

TEST_P(SessionStorageImplTest, InterruptedCloneWithDelete) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->DeleteNamespace(namespace_id1, false);

  // Open the second namespace which should be initialized and empty.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(0ul, data.size());
}

TEST_P(SessionStorageImplTest, InterruptedCloneChainWithDelete) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id3 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->CloneNamespace(
      namespace_id2, namespace_id3,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->DeleteNamespace(namespace_id2, false);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n3;
  session_storage()->BindStorageArea(storage_key1, namespace_id3,
                                     area_n3.BindNewPipeAndPassReceiver());

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n3.get());
  EXPECT_EQ(0ul, data.size());
}

TEST_P(SessionStorageImplTest, InterruptedTripleCloneChain) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id3 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id4 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->CloneNamespace(
      namespace_id2, namespace_id3,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->CloneNamespace(
      namespace_id3, namespace_id4,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->DeleteNamespace(namespace_id3, false);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n4;
  session_storage()->BindStorageArea(storage_key1, namespace_id4,
                                     area_n4.BindNewPipeAndPassReceiver());

  // Trigger the populated of namespace 2 by deleting namespace 1.
  session_storage()->DeleteNamespace(namespace_id1, false);

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n4.get());
  EXPECT_EQ(0ul, data.size());
}

TEST_P(SessionStorageImplTest, TotalCloneChainDeletion) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id3 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id4 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->CloneNamespace(
      namespace_id2, namespace_id3,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->CloneNamespace(
      namespace_id3, namespace_id4,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  session_storage()->DeleteNamespace(namespace_id2, false);
  session_storage()->DeleteNamespace(namespace_id3, false);
  session_storage()->DeleteNamespace(namespace_id1, false);
  session_storage()->DeleteNamespace(namespace_id4, false);
}

TEST_P(SessionStorageImplTest, PurgeMemoryDoesNotCrashOrHang) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  session_storage()->CreateNamespace(namespace_id2);
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // Put some data in both.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));
  EXPECT_TRUE(
      test::PutSync(area_n2.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value2"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  session_storage_impl()->FlushAreaForTesting(namespace_id1, storage_key1);

  area_n2.reset();

  FlushMojo();

  // Verify this doesn't crash or hang.
  session_storage_impl()->PurgeMemory();

  size_t memory_used = session_storage_impl()
                           ->GetNamespaceForTesting(namespace_id1)
                           ->storage_key_areas_[storage_key1]
                           ->data_map()
                           ->storage_area()
                           ->memory_used();
  EXPECT_EQ(0ul, memory_used);

  // Test the values is still there.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n1.get());
  EXPECT_EQ(1ul, data.size());

  std::optional<std::vector<uint8_t>> opt_value2 =
      DoTestGet(namespace_id2, storage_key1, "key1");
  ASSERT_TRUE(opt_value2);
  EXPECT_EQ(StringViewToUint8Vector("value2"), opt_value2.value());
}

TEST_P(SessionStorageImplTest, DeleteWithPersistBeforeBrowserClone) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Delete the storage_key namespace, but save it.
  session_storage()->DeleteNamespace(namespace_id1, true);

  // Do the browser-side clone.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // The data should be in namespace 2.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(1ul, data.size());
}

TEST_P(SessionStorageImplTest, DeleteWithoutPersistBeforeBrowserClone) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Delete the storage_key namespace and don't save it.
  session_storage()->DeleteNamespace(namespace_id1, false);

  // Do the browser-side clone.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // The data should be gone, because the first namespace wasn't saved to disk.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(0ul, data.size());
}

TEST_P(SessionStorageImplTest, DeleteAfterCloneWithoutMojoClone) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // Do the browser-side clone.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);

  // Delete the storage_key namespace and don't save it.
  session_storage()->DeleteNamespace(namespace_id1, false);

  // Open the second namespace.
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());

  // The data should be there, as the namespace should clone to all pending
  // namespaces on destruction if it didn't get a 'Clone' from mojo.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(1ul, data.size());
}

TEST_P(SessionStorageImplTest, UppercaseNamespaceIdPersists) {
  const std::string namespace_id = "36356E0B_1627_4492_A474_DB76A8996BED";
  const blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("https://example.com");

  session_storage()->CreateNamespace(namespace_id);
  FlushMojo();
  ASSERT_FALSE(bad_message_called_);

  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/true);
  ShutDownSessionStorage();

  EXPECT_EQ(DoTestGet(namespace_id, storage_key, "key"),
            StringViewToUint8Vector("value"));
  EXPECT_FALSE(bad_message_called_);
}

// Regression test for https://crbug.com/574512015.
TEST_P(SessionStorageImplTest,
       InvalidNamespaceDeletionDoesNotLeakDataAcrossOrigins) {
  // Create a new session that contains a map with one key/value pair.
  const std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  const blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting(
          "https://source-origin.test");

  session_storage()->CreateNamespace(namespace_id);

  mojo::Remote<blink::mojom::StorageArea> area;
  session_storage()->BindStorageArea(storage_key, namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  ASSERT_TRUE(test::PutSync(area.get(), StringViewToUint8Vector("source_key"),
                            StringViewToUint8Vector("source_value"),
                            std::nullopt, test::MakeStorageAreaSource()));
  session_storage_impl()->FlushAreaForTesting(namespace_id, storage_key);
  WaitForDatabaseTasks();

  // Deleting an invalid namespace must not corrupt the database.  In LevelDB,
  // the prefix for the invalid namespace overlaps with the valid namespace
  // from above.  This incorrectly deletes the metadata for both namespaces
  // while leaving the key/value pairs intact.
  const std::string invalid_namespace_id = namespace_id + "-https://source";
  session_storage()->DeleteNamespace(invalid_namespace_id,
                                     /*should_persist=*/false);
  FlushMojo();
  WaitForDatabaseTasks();

  // `SessionStorageImpl` must report the invalid namespace ID as a bad message.
  EXPECT_TRUE(bad_message_called_);

  // Reopening recomputes the next map ID from the stored metadata. A new origin
  // must not inherit data from an orphaned map's key/value pairs because it
  // reuses the orphaned map's ID.
  area.reset();
  ShutDownSessionStorage();

  const std::string new_namespace_id =
      blink::AllocateSessionStorageNamespaceId();

  const blink::StorageKey new_storage_key =
      blink::StorageKey::CreateFromStringForTesting(
          "https://other-origin.test");

  session_storage()->CreateNamespace(new_namespace_id);
  session_storage()->BindStorageArea(new_storage_key, new_namespace_id,
                                     area.BindNewPipeAndPassReceiver());

  // Since its brand new, the namespace does not attempt to load any key/value
  // pairs from the database.
  EXPECT_TRUE(test::GetAllSync(area.get()).empty());

  // Force the new namespace to read its key/value pairs from the database.
  const auto new_key = StringViewToUint8Vector("new_key");
  const auto new_value = StringViewToUint8Vector("new_value");
  ASSERT_TRUE(test::PutSync(area.get(), new_key, new_value, std::nullopt,
                            test::MakeStorageAreaSource()));
  session_storage_impl()->FlushAreaForTesting(new_namespace_id,
                                              new_storage_key);
  WaitForDatabaseTasks();

  // The new namespace must not contained any orphaned key/value pairs from
  // another origin.
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area.get());
  ASSERT_EQ(1u, data.size());
  EXPECT_EQ(new_key, data[0]->key);
  EXPECT_EQ(new_value, data[0]->value);
}

// Regression test for https://crbug.com/40761980: when the namespace a clone
// was destined for is deleted before the renderer's `Clone()` call arrives,
// that call must be dropped. Recreating the namespace would leak it, as the
// object that would have deleted it is already gone.
TEST_P(SessionStorageImplTest, CloneAfterDeleteOfPendingNamespace) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data, so the clone would have something to share.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  // The browser registers the namespace for the window it is about to create,
  // and then refuses to create that window, releasing the namespace again. Both
  // calls arrive before the renderer's `Clone()`, which is in flight on a
  // different pipe.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  session_storage()->DeleteNamespace(namespace_id2, /*should_persist=*/false);
  FlushMojo();

  ss_namespace1->Clone(namespace_id2);
  ss_namespace1.FlushForTesting();

  // The clone should have been dropped, leaving nothing behind for the deleted
  // namespace.
  EXPECT_FALSE(session_storage_impl()->GetNamespaceForTesting(namespace_id2));
  EXPECT_FALSE(session_storage_impl()
                   ->GetMetadataForTesting()
                   .namespace_storage_key_map()
                   .contains(namespace_id2));
  EXPECT_FALSE(bad_message_called_);
}

// A namespace deleted with `should_persist` set belonged to a window that was
// created, not one that was refused, so its clone must still be populated for
// session restore rather than dropped.
TEST_P(SessionStorageImplTest, CloneAfterPersistedDeleteOfPendingNamespace) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key1 =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(storage_key1, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());

  // Put some data, so the clone has something to share.
  EXPECT_TRUE(
      test::PutSync(area_n1.get(), StringViewToUint8Vector("key1"),
                    StringViewToUint8Vector("value1"), std::nullopt,
                    test::MakeStorageAreaSource(GURL(), kTestSourceToken)));

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  session_storage()->DeleteNamespace(namespace_id2, /*should_persist=*/true);
  FlushMojo();

  ss_namespace1->Clone(namespace_id2);
  ss_namespace1.FlushForTesting();

  // The clone was not dropped, so the data is there for a later restore.
  EXPECT_TRUE(session_storage_impl()
                  ->GetMetadataForTesting()
                  .namespace_storage_key_map()
                  .contains(namespace_id2));
  EXPECT_FALSE(bad_message_called_);

  // And re-opening the namespace sees the cloned data.
  session_storage()->CreateNamespace(namespace_id2);
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(storage_key1, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());
  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n2.get());
  EXPECT_EQ(1ul, data.size());
}

// Regression test for https://crbug.com/1128318
TEST_P(SessionStorageImplTest, Bug1128318) {
  std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  std::string namespace_id3 = blink::AllocateSessionStorageNamespaceId();

  // Create two namespaces by cloning.
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  session_storage()->CloneNamespace(
      namespace_id2, namespace_id3,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  // And delete both namespaces again. Since namespace_id2 has child namespaces
  // that are waiting for a clone (namespace_id3), the delete will not complete
  // until the database has been initialized.
  session_storage()->DeleteNamespace(namespace_id2, false);
  session_storage()->DeleteNamespace(namespace_id3, false);
  // Now recreate one of the namespaces. The previous delete should have fully
  // completed before the namespace is recreated to prevent any dangling
  // references.
  session_storage()->CloneNamespace(
      namespace_id2, namespace_id3,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  EnsureDatabaseOpen();
  FlushMojo();

  // At this point `namespace_id3` should be alive. It should not exist in meta
  // data yet, as that would only be populated once the actual clone happens.
  // As such, the namespace_entry for the namespace should be null.
  auto* ns = session_storage_impl()->GetNamespaceForTesting(namespace_id3);
  EXPECT_TRUE(ns);
  EXPECT_FALSE(session_storage_impl()
                   ->GetMetadataForTesting()
                   .namespace_storage_key_map()
                   .contains(namespace_id3));
}

TEST_P(SessionStorageImplTest, DeleteSessionsHistogram) {
  base::HistogramTester histograms;
  std::string namespace_id = blink::AllocateSessionStorageNamespaceId();
  blink::StorageKey storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://foobar.com");

  // Ensure the database is fully open before calling methods.
  EnsureDatabaseOpen();

  // Put some data, and delete it without persisting. Also Flush to ensure the
  // delete is dispatched. This should fire the histogram.
  DoTestPut(namespace_id, storage_key, "key", "value",
            /*should_persist=*/false);
  FlushMojo();

  WaitForDatabaseTasks();
  histograms.ExpectUniqueSample("Storage.SessionStorage.DeleteSessions.OnDisk",
                                0, 1);
  histograms.ExpectTotalCount(
      "Storage.SessionStorage.Duration.DeleteSessions.OnDisk", 1);
}

TEST_P(SessionStorageImplTest,
       CloneNamespaceImmediateToPopulatedWithoutMetadataRejected) {
  const std::string ns1 = blink::AllocateSessionStorageNamespaceId();
  const std::string ns2 = blink::AllocateSessionStorageNamespaceId();
  session_storage()->CreateNamespace(ns1);
  session_storage()->CreateNamespace(ns2);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(ns1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace2;
  session_storage()->BindNamespace(ns2,
                                   ss_namespace2.BindNewPipeAndPassReceiver());
  FlushMojo();
  EnsureDatabaseOpen();
  ss_namespace1.FlushForTesting();
  ss_namespace2.FlushForTesting();

  SessionStorageNamespaceImpl* ns2_impl =
      session_storage_impl()->GetNamespaceForTesting(ns2);
  ASSERT_NE(ns2_impl, nullptr);
  ASSERT_TRUE(ns2_impl->IsPopulated());
  const SessionStorageMetadata::NamespaceStorageKeyMap&
      namespace_storage_key_map = session_storage_impl()
                                      ->GetMetadataForTesting()
                                      .namespace_storage_key_map();
  ASSERT_TRUE(namespace_storage_key_map.contains(ns2));
  EXPECT_TRUE(namespace_storage_key_map.at(ns2).empty());

  session_storage()->CloneNamespace(ns1, ns2,
                                    mojom::SessionStorageCloneType::kImmediate);
  FlushMojo();
  EXPECT_TRUE(bad_message_called_);
}

TEST_P(SessionStorageImplTest,
       CloneNamespaceDirectCallOutsideMojoDispatchDoesNotCrash) {
  const std::string ns1 = blink::AllocateSessionStorageNamespaceId();
  const std::string ns2 = blink::AllocateSessionStorageNamespaceId();
  PersistVictimNamespaces(ns1, ns2);
  EnsureDatabaseOpen();

  session_storage_impl()->CloneNamespace(
      ns2, ns1, mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  EXPECT_FALSE(bad_message_called_);
  EXPECT_TRUE(IsSessionStorageConnected());

  session_storage()->DeleteNamespace(ns2, /*should_persist=*/false);
  FlushMojo();
  WaitForDatabaseTasks();
  ShutDownSessionStorage();

  VerifyAttackerAreaHasNoLeakedData();
}

TEST_P(SessionStorageImplTest, CloneOntoUnpopulatedNamespaceWithMetadata) {
  const std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  const std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  PersistVictimNamespaces(namespace_id1, namespace_id2);

  session_storage()->CreateNamespace(namespace_id1);
  session_storage()->CreateNamespace(namespace_id2);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace2;
  session_storage()->BindNamespace(namespace_id2,
                                   ss_namespace2.BindNewPipeAndPassReceiver());
  FlushMojo();
  EnsureDatabaseOpen();
  ss_namespace2.FlushForTesting();

  ss_namespace2->Clone(namespace_id1);
  ss_namespace2.FlushForTesting();

  EXPECT_TRUE(bad_message_called_);
  EXPECT_TRUE(IsSessionStorageConnected());

  ss_namespace2.reset();
  session_storage()->DeleteNamespace(namespace_id2, /*should_persist=*/false);
  session_storage()->DeleteNamespace(namespace_id1, /*should_persist=*/true);
  FlushMojo();
  WaitForDatabaseTasks();
  ShutDownSessionStorage();

  VerifyAttackerAreaHasNoLeakedData();
}

TEST_P(SessionStorageImplTest, CloneNamespaceOntoExistingMetadata) {
  const std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  const std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  PersistVictimNamespaces(namespace_id1, namespace_id2);

  EnsureDatabaseOpen();
  session_storage()->CloneNamespace(
      namespace_id2, namespace_id1,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  FlushMojo();

  EXPECT_TRUE(bad_message_called_);

  ShutDownSessionStorage();
  session_storage()->DeleteNamespace(namespace_id2, /*should_persist=*/false);
  FlushMojo();
  WaitForDatabaseTasks();
  ShutDownSessionStorage();

  VerifyAttackerAreaHasNoLeakedData();
}

TEST_P(SessionStorageImplTest, SelfCloneDoesNotDisconnectControlPipe) {
  const std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  FlushMojo();
  EnsureDatabaseOpen();
  ss_namespace1.FlushForTesting();

  ss_namespace1->Clone(namespace_id1);
  ss_namespace1.FlushForTesting();
  FlushMojo();

  EXPECT_TRUE(bad_message_called_);
  EXPECT_TRUE(IsSessionStorageConnected());
}

TEST_P(SessionStorageImplTest, CloneNamespaceSelfCloneInNamespaces) {
  const std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  session_storage()->CreateNamespace(namespace_id1);
  FlushMojo();
  EnsureDatabaseOpen();

  session_storage()->CloneNamespace(
      namespace_id1, namespace_id1,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  FlushMojo();

  EXPECT_TRUE(bad_message_called_);
}

// Verifies that deleting a namespace while a map still has queued writes does
// not commit orphaned entries that leak across origins after reopening.
TEST_P(SessionStorageImplTest,
       UnreferencedMapDoesNotLeakCrossOriginAfterReopen) {
  const std::string namespace_id1 = blink::AllocateSessionStorageNamespaceId();
  const std::string namespace_id2 = blink::AllocateSessionStorageNamespaceId();
  const std::string namespace_id3 = blink::AllocateSessionStorageNamespaceId();
  const blink::StorageKey source_storage_key =
      blink::StorageKey::CreateFromStringForTesting("https://source-site.test");
  const blink::StorageKey other_storage_key =
      blink::StorageKey::CreateFromStringForTesting("https://other-site.test");

  // Persist initial data in `namespace_id1`, then shut down so map 0 starts
  // unloaded on disk upon reopen.
  DoTestPut(namespace_id1, source_storage_key, "initial_key", "initial_value",
            /*should_persist=*/true);
  ShutDownSessionStorage();

  // Reopen `namespace_id1` and shallow-clone it into `namespace_id2`. Both
  // namespaces share unloaded map 0.
  session_storage()->CreateNamespace(namespace_id1);
  mojo::Remote<blink::mojom::SessionStorageNamespace> ss_namespace1;
  session_storage()->BindNamespace(namespace_id1,
                                   ss_namespace1.BindNewPipeAndPassReceiver());
  session_storage()->CloneNamespace(
      namespace_id1, namespace_id2,
      mojom::SessionStorageCloneType::kWaitForCloneOnNamespace);
  FlushMojo();

  ss_namespace1->Clone(namespace_id2);
  ss_namespace1.FlushForTesting();

  mojo::Remote<blink::mojom::StorageArea> area_n1;
  session_storage()->BindStorageArea(source_storage_key, namespace_id1,
                                     area_n1.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::StorageArea> area_n2;
  session_storage()->BindStorageArea(source_storage_key, namespace_id2,
                                     area_n2.BindNewPipeAndPassReceiver());
  FlushMojo();

  // Block the database sequence so `ReadMapKeyValues()` for map 0 stays pending
  // while `area_n1` queues a write and `namespace_id1` is deleted.
  base::WaitableEvent unblock_database;
  base::ScopedClosureRunner scoped_unblock_database(base::BindOnce(
      &base::WaitableEvent::Signal, base::Unretained(&unblock_database)));
  session_storage_impl()
      ->GetDatabaseForTesting()
      ->database()
      .PostTaskWithThisObject(
          base::BindLambdaForTesting([&](DomStorageDatabase*) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
            unblock_database.Wait();
          }));

  // Writing to `area_n2` forks map 0 to map 1 and starts loading map 0.
  base::test::TestFuture<bool> fork_put_future;
  area_n2->Put(StringViewToUint8Vector("fork_key"),
               StringViewToUint8Vector("fork_value"),
               /*client_old_value=*/std::nullopt, test::MakeStorageAreaSource(),
               fork_put_future.GetCallback());
  area_n2.FlushForTesting();

  // Writing to `area_n1` queues on loading map 0.
  area_n1->Put(StringViewToUint8Vector("pending_key"),
               StringViewToUint8Vector("pending_value"),
               /*client_old_value=*/std::nullopt, test::MakeStorageAreaSource(),
               base::DoNothing());
  area_n1.FlushForTesting();

  // Deleting `namespace_id1` removes the last session reference from map 0
  // and queues `DeleteSessions()` behind the pending read.
  session_storage()->DeleteNamespace(namespace_id1, /*should_persist=*/false);
  FlushMojo();

  EXPECT_FALSE(fork_put_future.IsReady());
  scoped_unblock_database.RunAndReset();
  EXPECT_TRUE(fork_put_future.Take());

  session_storage_impl()->FlushAreaForTesting(namespace_id2,
                                              source_storage_key);
  WaitForDatabaseTasks();

  area_n1.reset();
  area_n2.reset();
  ss_namespace1.reset();
  session_storage()->DeleteNamespace(namespace_id2, /*should_persist=*/false);
  ShutDownSessionStorage();

  // Reopen with a new origin that reuses map ID 0. Unloading `area_n3` after
  // its initial commit forces `GetAll()` to read map 0 from disk.
  session_storage()->CreateNamespace(namespace_id3);
  mojo::Remote<blink::mojom::StorageArea> area_n3;
  session_storage()->BindStorageArea(other_storage_key, namespace_id3,
                                     area_n3.BindNewPipeAndPassReceiver());
  const auto other_key = StringViewToUint8Vector("other_key");
  const auto other_value = StringViewToUint8Vector("other_value");
  EXPECT_TRUE(test::PutSync(area_n3.get(), other_key, other_value, std::nullopt,
                            test::MakeStorageAreaSource()));
  session_storage_impl()->FlushAreaForTesting(namespace_id3, other_storage_key);
  WaitForDatabaseTasks();

  std::vector<blink::mojom::KeyValuePtr> data = test::GetAllSync(area_n3.get());
  ASSERT_EQ(1u, data.size());
  EXPECT_EQ(other_key, data[0]->key);
  EXPECT_EQ(other_value, data[0]->value);
}

}  // namespace storage
