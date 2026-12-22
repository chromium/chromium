// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_service.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "chrome/browser/tab/collection_storage_observer.h"
#include "chrome/browser/tab/node_hash_cache.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/storage_collection_synchronizer.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/storage_package.h"
#include "chrome/browser/tab/storage_pending_updates.h"
#include "chrome/browser/tab/storage_restore_orchestrator.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_test_util.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"
#include "chrome/browser/tab/tab_state_storage_updater_builder.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/fake_tab_interface.h"
#include "components/tabs/public/pinned_tab_collection.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "components/tabs/public/unpinned_tab_collection.h"
#include "sql/database.h"
#include "sql/statement.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {
namespace {

class TestPayload : public Payload {
 public:
  TestPayload() = default;
  ~TestPayload() override = default;
  std::vector<uint8_t> SerializePayload() const override { return {}; }
};

class TestStoragePackage : public StoragePackage {
 public:
  TestStoragePackage() = default;
  ~TestStoragePackage() override = default;

  std::vector<uint8_t> SerializePayload() const override { return {}; }
  std::vector<uint8_t> SerializeChildren() const override { return {}; }
};

class TestTabStoragePackager : public TabStoragePackager {
 public:
  TestTabStoragePackager() = default;
  ~TestTabStoragePackager() override = default;

  std::unique_ptr<StoragePackage> Package(const TabInterface* tab) override {
    return std::make_unique<TestStoragePackage>();
  }

  bool IsOffTheRecord(const TabCollection* collection) const override {
    return is_off_the_record_;
  }

  void set_is_off_the_record(bool is_off_the_record) {
    is_off_the_record_ = is_off_the_record;
  }

  std::string GetWindowTag(const TabCollection* collection) const override {
    return window_tag_;
  }

  void set_window_tag(std::string window_tag) {
    window_tag_ = std::move(window_tag);
  }

  int package_tab_strip_count() const { return package_tab_strip_count_; }
  void reset_package_tab_strip_count() { package_tab_strip_count_ = 0; }

 protected:
  std::unique_ptr<Payload> PackageTabStripCollectionData(
      const TabStripCollection* collection,
      StorageIdMapping& mapping) override {
    ++package_tab_strip_count_;
    return std::make_unique<TestPayload>();
  }

 private:
  int package_tab_strip_count_ = 0;
  bool is_off_the_record_ = false;
  std::string window_tag_ = "test_window";
};

struct WindowTabSeed {
  std::string_view window_tag;
  int tab_id;
};

std::unique_ptr<TabStateStorageDatabase> SeedAndCorruptIndexDatabase(
    base::ScopedTempDir& db_dir,
    const std::vector<WindowTabSeed>& seeds,
    std::vector<bool>* recovery_razed_events) {
  if (!db_dir.CreateUniqueTempDir()) {
    ADD_FAILURE() << "Failed to create temporary directory.";
    return nullptr;
  }
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    if (!db) {
      return nullptr;
    }
    for (const auto& seed : seeds) {
      SeedSingleTabTree(*db, seed.window_tag, seed.tab_id);
    }
  }
  if (!sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                       "nodes_window_index")) {
    ADD_FAILURE() << "Failed to corrupt nodes_window_index.";
    return nullptr;
  }
  auto recovered_db = std::make_unique<TabStateStorageDatabase>(
      CreateDatabaseConnection(
          db_dir.GetPath(),
          base::BindLambdaForTesting([recovery_razed_events](bool razed) {
            recovery_razed_events->push_back(razed);
          })),
      /*support_off_the_record_data=*/false);
  if (!recovered_db->Initialize()) {
    ADD_FAILURE() << "Failed to initialize recovered database.";
    return nullptr;
  }
  return recovered_db;
}

RestoreEntityTrackerFactory CreateTestTrackerFactory() {
  return base::BindRepeating(
      [](OnTabAssociation,
         OnCollectionAssociation) -> std::unique_ptr<RestoreEntityTracker> {
        return std::make_unique<TestRestoreEntityTracker>();
      });
}

class RecordingServiceObserver : public TabStateStorageService::Observer {
 public:
  void OnDatabaseRazed() override { ++razed_count_; }
  void OnDatabaseRecovered() override { ++recovered_count_; }

  int razed_count() const { return razed_count_; }
  int recovered_count() const { return recovered_count_; }

 private:
  int razed_count_ = 0;
  int recovered_count_ = 0;
};

class UserDataObserverBridge : public base::SupportsUserData::Data,
                               public TabStateStorageService::Observer {
 public:
  UserDataObserverBridge(TabStateStorageService* service,
                         bool* destroyed_flag,
                         RecordingServiceObserver* recording)
      : destroyed_flag_(destroyed_flag), recording_(recording) {
    observation_.Observe(service);
  }

  ~UserDataObserverBridge() override { *destroyed_flag_ = true; }

  void OnDatabaseRazed() override { recording_->OnDatabaseRazed(); }
  void OnDatabaseRecovered() override { recording_->OnDatabaseRecovered(); }

 private:
  raw_ptr<bool> destroyed_flag_;
  raw_ptr<RecordingServiceObserver> recording_;
  base::ScopedObservation<TabStateStorageService,
                          TabStateStorageService::Observer>
      observation_{this};
};

int CountTabsForWindow(TabStateStorageService& service,
                       std::string_view window_tag,
                       bool is_off_the_record = false) {
  base::RunLoop loop;
  int tab_count = -1;
  service.CountTabsForWindow(window_tag, is_off_the_record,
                             base::BindLambdaForTesting([&](int count) {
                               tab_count = count;
                               loop.Quit();
                             }));
  loop.Run();
  return tab_count;
}

LoadedWindowNodes LoadAllNodes(TabStateStorageService& service,
                               std::string_view window_tag,
                               bool is_off_the_record = false) {
  base::RunLoop loop;
  LoadedWindowNodes result;
  service.LoadAllNodes(
      window_tag, is_off_the_record,
      base::BindLambdaForTesting(
          [&](std::unique_ptr<StorageLoadedData> loaded_data)
              -> base::OnceClosure {
            return base::BindOnce(
                [](LoadedWindowNodes* out, base::RunLoop* run_loop,
                   std::unique_ptr<StorageLoadedData> data) {
                  out->data = std::move(data);
                  run_loop->Quit();
                },
                &result, &loop, std::move(loaded_data));
          }));
  loop.Run();
  return result;
}

void FlushServiceOperations(TabStateStorageService& service) {
  base::RunLoop loop;
  service.WaitForAllPendingOperations(loop.QuitClosure());
  loop.Run();
}

std::unique_ptr<TabStateStorageService> CreateInitializedOtrService(
    base::ScopedTempDir& temp_dir) {
  if (!temp_dir.CreateUniqueTempDir()) {
    ADD_FAILURE() << "Failed to create temporary directory.";
    return nullptr;
  }
  auto packager = std::make_unique<TestTabStoragePackager>();
  packager->set_is_off_the_record(true);
  auto service = std::make_unique<TabStateStorageService>(
      temp_dir.GetPath(), /*support_off_the_record_data=*/true,
      std::move(packager), CreateTestTrackerFactory());
  FlushServiceOperations(*service);
  return service;
}

std::unique_ptr<StorageCollectionSynchronizer> CreateObservedSynchronizer(
    TabStripCollection& tab_strip,
    TabStateStorageService& service) {
  auto synchronizer =
      std::make_unique<StorageCollectionSynchronizer>(&tab_strip, &service);
  synchronizer->SetCollectionObserver(
      std::make_unique<CollectionStorageObserver>(&tab_strip, &service));
  return synchronizer;
}

void FlushStructureSnapshot(StorageCollectionSynchronizer& synchronizer,
                            bool* callback_executed = nullptr) {
  synchronizer.SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      callback_executed
          ? base::BindOnce([](bool* executed) { *executed = true; },
                           callback_executed)
          : base::NullCallback());
  synchronizer.FlushPendingStructureSnapshot();
}

class TabStateStorageServiceTest : public ::testing::Test {
 public:
  TabStateStorageServiceTest() = default;
  ~TabStateStorageServiceTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    auto packager = std::make_unique<TestTabStoragePackager>();
    packager_ = packager.get();
    service_ = std::make_unique<TabStateStorageService>(
        temp_dir_.GetPath(), /*support_off_the_record_data=*/false,
        std::move(packager), CreateTestTrackerFactory());
  }

  void TearDown() override { DestroyService(); }

  TabStateStorageService* service() { return service_.get(); }
  TestTabStoragePackager* packager() { return packager_; }

  void FlushOperations() { FlushServiceOperations(*service_); }

  void DestroyService() {
    packager_ = nullptr;
    service_.reset();
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TabStateStorageService> service_;
  raw_ptr<TestTabStoragePackager> packager_ = nullptr;
};

// Tests that an empty ScopedBatch executes callbacks upon destruction.
TEST_F(TabStateStorageServiceTest, EmptyScopedBatchExecutesCallbacks) {
  bool callback_executed = false;
  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
  }
  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests nested ScopedBatch lifetimes to ensure updates are deferred until all
// open batches are destroyed.
TEST_F(TabStateStorageServiceTest, NestedScopedBatchLifetime) {
  bool callback1_executed = false;
  bool callback2_executed = false;

  TabStateStorageService::ScopedBatch batch1 = service()->CreateScopedBatch();
  batch1.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                    &callback1_executed));

  {
    TabStateStorageService::ScopedBatch batch2 = service()->CreateScopedBatch();
    batch2.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                      &callback2_executed));
  }

  // batch2 is destroyed, but batch1 is still alive. Callbacks should not have
  // run yet.
  EXPECT_FALSE(callback1_executed);
  EXPECT_FALSE(callback2_executed);

  // Destroy batch1.
  batch1 = TabStateStorageService::ScopedBatch();
  FlushOperations();

  EXPECT_TRUE(callback1_executed);
  EXPECT_TRUE(callback2_executed);
}

// Tests that a ScopedBatch outliving TabStateStorageService does not crash or
// invoke added callbacks.
TEST_F(TabStateStorageServiceTest, ScopedBatchOutlivesService_DoesNotCrash) {
  TabStripCollection collection;
  TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
  service()->Save(&collection);

  DestroyService();

  bool callback_executed = false;
  batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                   &callback_executed));
  bool completion_executed = false;
  batch.AddCompletionCallback(base::BindOnce(
      [](bool* executed, bool) { *executed = true; }, &completion_executed));
  batch = TabStateStorageService::ScopedBatch();
  EXPECT_FALSE(callback_executed);
  EXPECT_FALSE(completion_executed);
}

// Tests that move-assigning, move-constructing, and self-moving ScopedBatches
// commits replaced batches while keeping the remaining active batch alive.
TEST_F(TabStateStorageServiceTest,
       ScopedBatchMoveAssignment_CommitsReplacedBatch) {
  bool callback1_executed = false;
  bool callback2_executed = false;

  TabStateStorageService::ScopedBatch batch1 = service()->CreateScopedBatch();
  batch1.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                    &callback1_executed));

  TabStateStorageService::ScopedBatch batch2 = service()->CreateScopedBatch();
  batch2.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                    &callback2_executed));

  batch1 = std::move(batch2);
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(callback1_executed);
  EXPECT_FALSE(callback2_executed);

  // `batch2` was moved-from, so resetting it must not commit the active batch.
  batch2 = TabStateStorageService::ScopedBatch();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(callback1_executed);
  EXPECT_FALSE(callback2_executed);

  TabStateStorageService::ScopedBatch moved_batch(std::move(batch1));
  batch1 = TabStateStorageService::ScopedBatch();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(callback1_executed);
  EXPECT_FALSE(callback2_executed);

  TabStateStorageService::ScopedBatch& alias = moved_batch;
  moved_batch = std::move(alias);
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(callback1_executed);
  EXPECT_FALSE(callback2_executed);

  moved_batch = TabStateStorageService::ScopedBatch();
  FlushOperations();

  EXPECT_TRUE(callback1_executed);
  EXPECT_TRUE(callback2_executed);
}

// Tests ScopedBatch operation coalescing when calling Save multiple times on
// the same collection.
TEST_F(TabStateStorageServiceTest, CoalesceSaveNodeDuplicates) {
  TabStripCollection collection;
  bool callback_executed = false;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
    service()->Save(&collection);
    service()->Save(&collection);
    service()->Save(&collection);
  }

  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests ScopedBatch operation coalescing: Save followed by SavePayload.
TEST_F(TabStateStorageServiceTest, CoalesceSaveNodeAndSavePayload) {
  TabStripCollection collection;
  bool callback_executed = false;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
    service()->Save(&collection);
    service()->SavePayload(&collection);
  }

  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests ScopedBatch operation coalescing: SaveChildren followed by SavePayload
// squashes into SaveNode.
TEST_F(TabStateStorageServiceTest,
       CoalesceSaveChildrenAndSavePayloadSquashesToSaveNode) {
  TabStripCollection collection;
  bool callback_executed = false;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
    service()->SaveChildren(&collection);
    service()->SavePayload(&collection);
  }

  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests ScopedBatch operation coalescing: Save followed by Remove.
TEST_F(TabStateStorageServiceTest, CoalesceSaveNodeThenRemoveNode) {
  TabStripCollection collection;
  bool callback_executed = false;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
    service()->Save(&collection);
    service()->Remove(&collection);
  }

  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests ScopedBatch operation coalescing: Remove followed by Save.
TEST_F(TabStateStorageServiceTest, CoalesceRemoveNodeThenSaveNode) {
  TabStripCollection collection;
  bool callback_executed = false;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &callback_executed));
    service()->Remove(&collection);
    service()->Save(&collection);
  }

  FlushOperations();
  EXPECT_TRUE(callback_executed);
}

// Tests high volume batched operations across multiple collections to verify
// state consistency.
TEST_F(TabStateStorageServiceTest, HighVolumeOperationCoalescing) {
  constexpr int kCollectionCount = 20;
  std::vector<std::unique_ptr<TabStripCollection>> collections;
  collections.reserve(kCollectionCount);
  for (int i = 0; i < kCollectionCount; ++i) {
    collections.push_back(std::make_unique<TabStripCollection>());
  }

  bool batch_committed = false;
  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    batch.AddCallback(base::BindOnce([](bool* executed) { *executed = true; },
                                     &batch_committed));

    for (int cycle = 0; cycle < 5; ++cycle) {
      for (const auto& collection : collections) {
        service()->Save(collection.get());
        service()->SavePayload(collection.get());
        service()->SaveChildren(collection.get());
      }
    }
  }

  FlushOperations();
  EXPECT_TRUE(batch_committed);
}

TEST_F(TabStateStorageServiceTest, SaveStructureSnapshot_DeltaDiffing) {
  TabStripCollection tab_strip;
  StorageCollectionSynchronizer synchronizer(&tab_strip, service());
  CollectionStorageObserver observer(&tab_strip, service());
  observer.SetSynchronizer(&synchronizer);
  tab_strip.AddObserver(&observer);

  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();
  split_tabs::SplitTabVisualData visual_data(
      split_tabs::SplitTabLayout::kSideBySide, 0.5);
  auto split = std::make_unique<SplitTabCollection>(split_id, visual_data);
  split->AddTab(std::make_unique<FakeTabInterface>(), 0);
  SplitTabCollection* split_ptr = split.get();
  tab_strip.unpinned_collection()->AddCollection(std::move(split), 0);

  StorageId split_storage_id = service()->GetStorageId(split_ptr);
  StorageId tab_strip_storage_id = service()->GetStorageId(&tab_strip);

  // Initial snapshot writes all collections and populates NodeHashCache.
  EXPECT_EQ(0u, synchronizer.hash_cache().size());
  packager()->reset_package_tab_strip_count();

  observer.SaveStructureSnapshot(/*clear_unused_nodes=*/false);
  FlushOperations();

  EXPECT_EQ(4u, synchronizer.hash_cache().size());
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(split_storage_id));
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(tab_strip_storage_id));
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(
      service()->GetStorageId(tab_strip.pinned_collection())));
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(
      service()->GetStorageId(tab_strip.unpinned_collection())));
  // Root tab strip was packaged once for Save during initial snapshot.
  EXPECT_EQ(1, packager()->package_tab_strip_count());

  std::optional<NodeHashes> initial_split_hashes =
      synchronizer.hash_cache().GetNodeHashes(split_storage_id);
  ASSERT_TRUE(initial_split_hashes.has_value());
  size_t original_payload_hash = initial_split_hashes->payload_hash;
  size_t original_children_hash = initial_split_hashes->children_hash;
  EXPECT_NE(NodeHashes::kEmptyHash, original_payload_hash);
  EXPECT_NE(NodeHashes::kEmptyHash, original_children_hash);

  // Subsequent snapshot persists root TabStripCollection payload (to
  // preserve platform active tab state), but bypasses unchanged child
  // collections.
  packager()->reset_package_tab_strip_count();
  observer.SaveStructureSnapshot(/*clear_unused_nodes=*/false);
  FlushOperations();

  // Root tab strip payload is packaged once per snapshot.
  EXPECT_EQ(1, packager()->package_tab_strip_count());
  std::optional<NodeHashes> noop_split_hashes =
      synchronizer.hash_cache().GetNodeHashes(split_storage_id);
  ASSERT_TRUE(noop_split_hashes.has_value());
  EXPECT_EQ(original_payload_hash, noop_split_hashes->payload_hash);
  EXPECT_EQ(original_children_hash, noop_split_hashes->children_hash);

  // Split visual metadata change writes only SavePayload for that split.
  split_ptr->data()->visual_data()->set_split_ratio(0.8);
  packager()->reset_package_tab_strip_count();
  observer.SaveStructureSnapshot(/*clear_unused_nodes=*/false);
  FlushOperations();

  EXPECT_EQ(1, packager()->package_tab_strip_count());
  std::optional<NodeHashes> payload_changed_hashes =
      synchronizer.hash_cache().GetNodeHashes(split_storage_id);
  ASSERT_TRUE(payload_changed_hashes.has_value());
  // Payload hash changed, but children hash remained identical.
  EXPECT_NE(original_payload_hash, payload_changed_hashes->payload_hash);
  EXPECT_EQ(original_children_hash, payload_changed_hashes->children_hash);

  // Child addition/move writes only SaveChildren for the affected
  // collection.
  split_ptr->AddTab(std::make_unique<FakeTabInterface>(), 1);
  packager()->reset_package_tab_strip_count();
  observer.SaveStructureSnapshot(/*clear_unused_nodes=*/false);
  FlushOperations();

  EXPECT_EQ(1, packager()->package_tab_strip_count());
  std::optional<NodeHashes> children_changed_hashes =
      synchronizer.hash_cache().GetNodeHashes(split_storage_id);
  ASSERT_TRUE(children_changed_hashes.has_value());
  // Children hash changed, but payload hash remained identical to the updated
  // payload.
  EXPECT_EQ(payload_changed_hashes->payload_hash,
            children_changed_hashes->payload_hash);
  EXPECT_NE(original_children_hash, children_changed_hashes->children_hash);

  // ClearSubTree immediately evicts the node from cache.
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(split_storage_id));
  CollectionStorageObserver::ClearSubTree(split_ptr, service(),
                                          &synchronizer.hash_cache());
  EXPECT_FALSE(synchronizer.hash_cache().HasNode(split_storage_id));
  EXPECT_TRUE(
      tab_strip.unpinned_collection()->MaybeRemoveCollection(split_ptr));

  // PruneExcept removes unreferenced entries when clear_unused_nodes is true.
  StorageId synthetic_id = base::UnguessableToken::Create();
  synchronizer.hash_cache().SetNodeHashes(synthetic_id, NodeHashes{123u, 456u});
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(synthetic_id));
  observer.SaveStructureSnapshot(/*clear_unused_nodes=*/true);
  FlushOperations();
  EXPECT_FALSE(synchronizer.hash_cache().HasNode(synthetic_id));
  tab_strip.RemoveObserver(&observer);
}

TEST_F(TabStateStorageServiceTest,
       FlushPendingStructureSnapshot_ExecutesImmediately) {
  TabStripCollection tab_strip;
  StorageCollectionSynchronizer synchronizer(&tab_strip, service());
  synchronizer.SetCollectionObserver(
      std::make_unique<CollectionStorageObserver>(&tab_strip, service()));

  packager()->reset_package_tab_strip_count();
  bool unbatched_callback_executed = false;
  synchronizer.SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      base::BindOnce([](bool* executed) { *executed = true; },
                     &unbatched_callback_executed));
  EXPECT_EQ(0, packager()->package_tab_strip_count());

  synchronizer.FlushPendingStructureSnapshot();
  EXPECT_EQ(1, packager()->package_tab_strip_count());

  // Subsequent idle run invokes the completion callback without re-executing
  // the already-flushed snapshot.
  FlushOperations();
  EXPECT_TRUE(unbatched_callback_executed);
  EXPECT_EQ(1, packager()->package_tab_strip_count());

  // When flushed inside an enclosing ScopedBatch, completion callbacks wait
  // until the outer batch commits to the database task runner.
  packager()->reset_package_tab_strip_count();
  bool batched_callback_executed = false;
  synchronizer.SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      base::BindOnce([](bool* executed) { *executed = true; },
                     &batched_callback_executed));
  {
    TabStateStorageService::ScopedBatch outer_batch =
        service()->CreateScopedBatch();
    synchronizer.FlushPendingStructureSnapshot();
    EXPECT_FALSE(batched_callback_executed);
  }
  EXPECT_EQ(1, packager()->package_tab_strip_count());
  FlushOperations();
  EXPECT_TRUE(batched_callback_executed);
  EXPECT_EQ(1, packager()->package_tab_strip_count());

  // Verify a subsequent snapshot with unused-node clearing disabled preserves
  // `hash_cache_` once the prior snapshot has finished.
  StorageId synthetic_id = StorageId::Create();
  synchronizer.hash_cache().SetNodeHashes(synthetic_id, NodeHashes{123u, 456u});
  synchronizer.SaveStructureSnapshot(/*clear_unused_nodes=*/false);
  synchronizer.FlushPendingStructureSnapshot();
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(synthetic_id));
  FlushOperations();
  EXPECT_TRUE(synchronizer.hash_cache().HasNode(synthetic_id));
}

TEST_F(TabStateStorageServiceTest, LoadAllNodes_RunsBackgroundTransform) {
  scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner =
      base::SingleThreadTaskRunner::GetCurrentDefault();
  base::RunLoop run_loop;
  bool ran_off_ui_thread = false;
  bool ui_closure_executed = false;

  service()->LoadAllNodes(
      "test_window", /*is_off_the_record=*/false,
      base::BindLambdaForTesting(
          [&](std::unique_ptr<StorageLoadedData> loaded_data)
              -> base::OnceClosure {
            ran_off_ui_thread = !ui_task_runner->BelongsToCurrentThread();
            EXPECT_NE(nullptr, loaded_data);
            return base::BindLambdaForTesting([&]() {
              EXPECT_TRUE(ui_task_runner->BelongsToCurrentThread());
              ui_closure_executed = true;
              run_loop.Quit();
            });
          }));
  run_loop.Run();

  EXPECT_TRUE(ran_off_ui_thread);
  EXPECT_TRUE(ui_closure_executed);
}

TEST_F(TabStateStorageServiceTest, SaveAndLoadOffTheRecordData) {
  base::ScopedTempDir otr_temp_dir;
  ASSERT_TRUE(otr_temp_dir.CreateUniqueTempDir());
  auto packager = std::make_unique<TestTabStoragePackager>();
  packager->set_is_off_the_record(true);
  TabStateStorageService otr_service(otr_temp_dir.GetPath(),
                                     /*support_off_the_record_data=*/true,
                                     std::move(packager),
                                     CreateTestTrackerFactory());
  otr_service.GenerateKey("test_window");

  TabStripCollection tab_strip;
  auto tab = std::make_unique<FakeTabInterface>();
  TabInterface* tab_ptr = tab.get();
  tab_strip.unpinned_collection()->AddTab(std::move(tab), 0);

  otr_service.Save(&tab_strip);
  otr_service.Save(tab_strip.pinned_collection());
  otr_service.Save(tab_strip.unpinned_collection());
  otr_service.Save(tab_ptr);

  base::RunLoop flush_loop;
  otr_service.WaitForAllPendingOperations(flush_loop.QuitClosure());
  flush_loop.Run();

  base::RunLoop count_loop;
  int otr_tab_count = 0;
  otr_service.CountTabsForWindow("test_window", /*is_off_the_record=*/true,
                                 base::BindLambdaForTesting([&](int count) {
                                   otr_tab_count = count;
                                   count_loop.Quit();
                                 }));
  count_loop.Run();
  EXPECT_EQ(1, otr_tab_count);

  base::RunLoop load_loop;
  size_t loaded_tab_count = 0;
  bool loaded_is_off_the_record = false;
  otr_service.LoadAllNodes(
      "test_window", /*is_off_the_record=*/true,
      base::BindLambdaForTesting([&](std::unique_ptr<StorageLoadedData>
                                         loaded_data) -> base::OnceClosure {
        EXPECT_NE(nullptr, loaded_data);
        return base::BindLambdaForTesting([&, data = std::move(loaded_data)]() {
          loaded_tab_count = data->GetLoadedTabs().size();
          loaded_is_off_the_record = data->IsOffTheRecord();
          load_loop.Quit();
        });
      }));
  load_loop.Run();

  EXPECT_EQ(1u, loaded_tab_count);
  EXPECT_TRUE(loaded_is_off_the_record);
}

TEST_F(TabStateStorageServiceTest,
       SaveStructureSnapshot_AtomicShadowSwapPreservesNewNodesAndClearsOld) {
  TabStripCollection old_strip;
  auto old_tab_1 = std::make_unique<FakeTabInterface>();
  auto old_tab_2 = std::make_unique<FakeTabInterface>();
  TabInterface* old_tab_1_ptr = old_tab_1.get();
  TabInterface* old_tab_2_ptr = old_tab_2.get();
  old_strip.unpinned_collection()->AddTab(std::move(old_tab_1), 0);
  old_strip.unpinned_collection()->AddTab(std::move(old_tab_2), 1);

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    service()->Save(old_tab_1_ptr);
    service()->Save(old_tab_2_ptr);
    CollectionStorageObserver old_observer(&old_strip, service());
    old_observer.SaveStructureSnapshot(/*clear_unused_nodes=*/true);
  }
  FlushOperations();

  StorageId old_strip_id = service()->GetStorageId(&old_strip);

  // Atomically replace old_strip + 2 old tabs with new_strip + 1 new tab inside
  // a single ScopedBatch.
  TabStripCollection new_strip;
  auto new_tab = std::make_unique<FakeTabInterface>();
  TabInterface* new_tab_ptr = new_tab.get();
  new_strip.unpinned_collection()->AddTab(std::move(new_tab), 0);

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    service()->Save(new_tab_ptr);
    CollectionStorageObserver new_observer(&new_strip, service());
    new_observer.SaveStructureSnapshot(/*clear_unused_nodes=*/true);
    // ClearNodesForWindowExcept must be deferred until ~ScopedBatch(), leaving
    // the 2 old tabs intact while the batch is open.
    EXPECT_EQ(2, CountTabsForWindow(*service(), "test_window"));
  }
  FlushOperations();

  EXPECT_EQ(1, CountTabsForWindow(*service(), "test_window"));

  StorageId new_strip_id = service()->GetStorageId(&new_strip);
  StorageId new_pinned_id =
      service()->GetStorageId(new_strip.pinned_collection());
  StorageId new_unpinned_id =
      service()->GetStorageId(new_strip.unpinned_collection());

  LoadedWindowNodes loaded = LoadAllNodes(*service(), "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  EXPECT_EQ(1u, loaded.data->GetLoadedTabs().size());
  EXPECT_FALSE(loaded.tracker()->HasRegisteredCollection(old_strip_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(new_strip_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(new_pinned_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(new_unpinned_id));
}

TEST_F(TabStateStorageServiceTest,
       ClearNodesForWindowExcept_EmptyIdsClearsOnlyTargetWindowAndOtr) {
  base::ScopedTempDir otr_temp_dir;
  ASSERT_TRUE(otr_temp_dir.CreateUniqueTempDir());
  auto packager = std::make_unique<TestTabStoragePackager>();
  TestTabStoragePackager* packager_ptr = packager.get();
  TabStateStorageService otr_service(otr_temp_dir.GetPath(),
                                     /*support_off_the_record_data=*/true,
                                     std::move(packager),
                                     CreateTestTrackerFactory());
  otr_service.GenerateKey("test_window");
  otr_service.GenerateKey("other_window");

  // Save regular and OTR tabs for "test_window", plus regular for
  // "other_window".
  TabStripCollection regular_strip;
  auto regular_tab = std::make_unique<FakeTabInterface>();
  TabInterface* regular_tab_ptr = regular_tab.get();
  regular_strip.unpinned_collection()->AddTab(std::move(regular_tab), 0);
  packager_ptr->set_window_tag("test_window");
  packager_ptr->set_is_off_the_record(false);
  otr_service.Save(&regular_strip);
  otr_service.Save(regular_tab_ptr);

  TabStripCollection otr_strip;
  auto otr_tab = std::make_unique<FakeTabInterface>();
  TabInterface* otr_tab_ptr = otr_tab.get();
  otr_strip.unpinned_collection()->AddTab(std::move(otr_tab), 0);
  packager_ptr->set_is_off_the_record(true);
  otr_service.Save(&otr_strip);
  otr_service.Save(otr_tab_ptr);

  TabStripCollection other_strip;
  auto other_tab = std::make_unique<FakeTabInterface>();
  TabInterface* other_tab_ptr = other_tab.get();
  other_strip.unpinned_collection()->AddTab(std::move(other_tab), 0);
  packager_ptr->set_window_tag("other_window");
  packager_ptr->set_is_off_the_record(false);
  otr_service.Save(&other_strip);
  otr_service.Save(other_tab_ptr);

  // Clear only ("test_window", is_off_the_record=false) with empty ids.
  otr_service.ClearNodesForWindowExcept("test_window",
                                        /*is_off_the_record=*/false, {});

  base::RunLoop flush_loop;
  otr_service.WaitForAllPendingOperations(flush_loop.QuitClosure());
  flush_loop.Run();

  EXPECT_EQ(0, CountTabsForWindow(otr_service, "test_window", false));
  EXPECT_EQ(1, CountTabsForWindow(otr_service, "test_window", true));
  EXPECT_EQ(1, CountTabsForWindow(otr_service, "other_window", false));

  // Verify collection rows for ("test_window", false) were also deleted.
  LoadedWindowNodes loaded =
      LoadAllNodes(otr_service, "test_window", /*is_off_the_record=*/false);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(0u, loaded.tracker()->registered_collection_count());
}

TEST_F(TabStateStorageServiceTest,
       ScopedBatch_ClearNodesForWindowExcept_PreservesSubsequentSaves) {
  TabStripCollection old_strip;
  auto old_tab = std::make_unique<FakeTabInterface>();
  TabInterface* old_tab_ptr = old_tab.get();
  old_strip.unpinned_collection()->AddTab(std::move(old_tab), 0);

  TabStripCollection new_strip;
  auto new_tab = std::make_unique<FakeTabInterface>();
  TabInterface* new_tab_ptr = new_tab.get();
  new_strip.unpinned_collection()->AddTab(std::move(new_tab), 0);

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    service()->Save(&old_strip);
    service()->Save(old_strip.pinned_collection());
    service()->Save(old_strip.unpinned_collection());
    service()->Save(old_tab_ptr);
    service()->ClearNodesForWindowExcept("test_window",
                                         /*is_off_the_record=*/false, {});
    service()->Save(&new_strip);
    service()->Save(new_strip.pinned_collection());
    service()->Save(new_strip.unpinned_collection());
    service()->Save(new_tab_ptr);
  }
  FlushOperations();

  EXPECT_EQ(1, CountTabsForWindow(*service(), "test_window"));

  StorageId old_strip_id = service()->GetStorageId(&old_strip);
  StorageId new_strip_id = service()->GetStorageId(&new_strip);
  StorageId new_unpinned_id =
      service()->GetStorageId(new_strip.unpinned_collection());
  StorageId new_tab_id = service()->GetStorageId(new_tab_ptr);

  LoadedWindowNodes loaded = LoadAllNodes(*service(), "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_FALSE(loaded.tracker()->HasRegisteredCollection(old_strip_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(new_strip_id));
  EXPECT_EQ(loaded.tracker()->GetRegisteredChildren(new_unpinned_id),
            std::vector<StorageId>{new_tab_id});
}

TEST_F(TabStateStorageServiceTest,
       ScopedBatch_ClearDivergentNodesForWindow_ClearsPrecedingDivergentSaves) {
  TabStripCollection strip;
  auto tab_1 = std::make_unique<FakeTabInterface>();
  auto tab_2 = std::make_unique<FakeTabInterface>();
  TabInterface* tab_1_ptr = tab_1.get();
  TabInterface* tab_2_ptr = tab_2.get();
  strip.unpinned_collection()->AddTab(std::move(tab_1), 0);
  strip.unpinned_collection()->AddTab(std::move(tab_2), 1);

  service()->Save(&strip);
  service()->Save(strip.pinned_collection());
  service()->Save(strip.unpinned_collection());
  service()->Save(tab_1_ptr);
  service()->Save(tab_2_ptr);
  FlushOperations();

  StorageId unpinned_id = service()->GetStorageId(strip.unpinned_collection());
  StorageId tab_1_id = service()->GetStorageId(tab_1_ptr);
  StorageId tab_2_id = service()->GetStorageId(tab_2_ptr);

  LoadedWindowNodes initial_load = LoadAllNodes(*service(), "test_window");
  ASSERT_NE(initial_load.data, nullptr);
  EXPECT_EQ(initial_load.tracker()->GetRegisteredChildren(unpinned_id),
            (std::vector<StorageId>{tab_1_id, tab_2_id}));

  // Reorder to {tab_2, tab_1} in memory, then inside one ScopedBatch save
  // divergent children FIRST and ClearDivergentNodesForWindow SECOND. If
  // ClearDivergentNodesForWindow bypassed ScopedBatch, it would run on
  // db_task_runner_ before ~ScopedBatch() commits the divergent save, leaving
  // {tab_2, tab_1} in divergent_nodes.
  strip.MoveTabRecursive(/*initial_index=*/1, /*final_index=*/0, std::nullopt,
                         /*new_pinned_state=*/false);
  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    StorageRestoreOrchestrator orchestrator(&strip, service(),
                                            initial_load.data.get());
    // Prevent ~StorageRestoreOrchestrator() from emitting a second clear.
    orchestrator.OnRestoreCancelled();
    service()->ClearDivergentNodesForWindow("test_window",
                                            /*is_off_the_record=*/false);
  }
  FlushOperations();

  // First load reconciles any un-cleared divergent entry into canonical nodes;
  // second load verifies the persisted canonical order.
  ASSERT_NE(LoadAllNodes(*service(), "test_window").data, nullptr);
  LoadedWindowNodes final_load = LoadAllNodes(*service(), "test_window");
  ASSERT_NE(final_load.data, nullptr);
  EXPECT_EQ(final_load.tracker()->GetRegisteredChildren(unpinned_id),
            (std::vector<StorageId>{tab_1_id, tab_2_id}));
}

TEST_F(TabStateStorageServiceTest,
       UpdaterBuilder_ClearDivergentNodesForWindow_PreservesSubsequentSaves) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir.GetPath());
  ASSERT_NE(db, nullptr);

  TabStripCollection strip;
  StorageId strip_id = service()->GetStorageId(&strip);
  StorageId pinned_id = service()->GetStorageId(strip.pinned_collection());
  StorageId unpinned_id = service()->GetStorageId(strip.unpinned_collection());

  // Seed initial collection tree with empty pinned/unpinned collections.
  TabStateStorageUpdaterBuilder seed_builder(*service(), packager());
  seed_builder.SaveNode(strip_id, "test_window", /*is_off_the_record=*/false,
                        TabStorageType::kTabStrip, strip.GetHandle());
  seed_builder.SaveNode(pinned_id, "test_window", /*is_off_the_record=*/false,
                        TabStorageType::kPinned,
                        strip.pinned_collection()->GetHandle());
  seed_builder.SaveNode(unpinned_id, "test_window", /*is_off_the_record=*/false,
                        TabStorageType::kUnpinned,
                        strip.unpinned_collection()->GetHandle());
  ASSERT_TRUE(seed_builder.Build()->Execute(db.get()));

  auto cleared_tab = std::make_unique<FakeTabInterface>();
  strip.unpinned_collection()->AddTab(std::move(cleared_tab), 0);

  auto preserved_tab = std::make_unique<FakeTabInterface>();
  TabInterface* preserved_tab_ptr = preserved_tab.get();
  StorageId preserved_tab_id = service()->GetStorageId(preserved_tab_ptr);
  strip.pinned_collection()->AddTab(std::move(preserved_tab), 0);

  // Divergent write before ClearDivergentNodesForWindow should be wiped;
  // divergent write after ClearDivergentNodesForWindow should survive.
  TabStateStorageUpdaterBuilder builder(*service(), packager());
  builder.SaveDivergentChildren(unpinned_id, strip.unpinned_collection());
  builder.ClearDivergentNodesForWindow("test_window",
                                       /*is_off_the_record=*/false);
  builder.SaveDivergentChildren(pinned_id, strip.pinned_collection());
  ASSERT_TRUE(builder.Build()->Execute(db.get()));

  // Load once to reconcile divergent nodes into canonical node rows, then load
  // again to observe the reconciled canonical children registered with the
  // tracker.
  ASSERT_NE(LoadWindowNodes(*db, "test_window").data, nullptr);

  LoadedWindowNodes loaded = LoadWindowNodes(*db, "test_window");
  ASSERT_NE(loaded.data, nullptr);

  EXPECT_TRUE(loaded.tracker()->GetRegisteredChildren(unpinned_id).empty());
  EXPECT_EQ(loaded.tracker()->GetRegisteredChildren(pinned_id),
            std::vector<StorageId>{preserved_tab_id});
}

TEST_F(
    TabStateStorageServiceTest,
    UpdaterBuilder_ClearNodesForWindowExcept_FlushesAndPreservesSubsequentSaves) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir.GetPath());
  ASSERT_NE(db, nullptr);

  PinnedTabCollection dropped_collection;
  PinnedTabCollection kept_collection;
  UnpinnedTabCollection resaved_collection;
  PinnedTabCollection post_clear_collection;

  StorageId dropped_id = service()->GetStorageId(&dropped_collection);
  StorageId kept_id = service()->GetStorageId(&kept_collection);
  StorageId resaved_id = service()->GetStorageId(&resaved_collection);
  StorageId post_clear_id = service()->GetStorageId(&post_clear_collection);

  // Save dropped_id, kept_id, and resaved_id before the clear barrier, then
  // re-save resaved_id (now containing a child tab) and save post_clear_id
  // after the barrier.
  TabStateStorageUpdaterBuilder builder(*service(), packager());
  builder.SaveNode(dropped_id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kPinned, dropped_collection.GetHandle());
  builder.SaveNode(kept_id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kPinned, kept_collection.GetHandle());
  builder.SaveNode(resaved_id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, resaved_collection.GetHandle());
  builder.ClearNodesForWindowExcept("test_window", /*is_off_the_record=*/false,
                                    {kept_id});

  auto post_clear_tab = std::make_unique<FakeTabInterface>();
  StorageId post_clear_tab_id = service()->GetStorageId(post_clear_tab.get());
  resaved_collection.AddTab(std::move(post_clear_tab), 0);

  builder.SaveNode(resaved_id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, resaved_collection.GetHandle());
  builder.SaveNode(post_clear_id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kPinned, post_clear_collection.GetHandle());
  ASSERT_TRUE(builder.Build()->Execute(db.get()));

  LoadedWindowNodes loaded = LoadWindowNodes(*db, "test_window");
  ASSERT_NE(loaded.data, nullptr);

  EXPECT_FALSE(loaded.tracker()->HasRegisteredCollection(dropped_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(kept_id));
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(resaved_id));
  EXPECT_EQ(loaded.tracker()->GetRegisteredChildren(resaved_id),
            std::vector<StorageId>{post_clear_tab_id});
  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(post_clear_id));
}

TEST_F(TabStateStorageServiceTest,
       UpdaterBuilder_ClearDivergentNodesForWindow_PreservesNodeCoalescing) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir.GetPath());
  ASSERT_NE(db, nullptr);

  UnpinnedTabCollection collection;
  auto tab = std::make_unique<FakeTabInterface>();
  StorageId tab_id = service()->GetStorageId(tab.get());
  collection.AddTab(std::move(tab), 0);
  StorageId collection_id = service()->GetStorageId(&collection);

  // SaveChildren + SaveNodePayload on an unsaved collection only inserts a row
  // into `nodes` if SquashIntoSaveNode coalesces them across the
  // ClearDivergentNodesForWindow barrier (i.e. `update_for_id_` is not
  // flushed by ClearDivergentNodesForWindow).
  TabStateStorageUpdaterBuilder builder(*service(), packager());
  builder.SaveChildren(collection_id, &collection);
  builder.ClearDivergentNodesForWindow("test_window",
                                       /*is_off_the_record=*/false);
  builder.SaveNodePayload(collection_id, collection.GetHandle());
  ASSERT_TRUE(builder.Build()->Execute(db.get()));

  LoadedWindowNodes loaded = LoadWindowNodes(*db, "test_window");
  ASSERT_NE(loaded.data, nullptr);

  EXPECT_TRUE(loaded.tracker()->HasRegisteredCollection(collection_id));
  EXPECT_EQ(loaded.tracker()->GetRegisteredChildren(collection_id),
            std::vector<StorageId>{tab_id});
}

TEST_F(TabStateStorageServiceTest,
       FailedOpen_TransactionAndLoadFailGracefully) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  // Create a regular file where the Tabs directory would be so opening fails.
  ASSERT_TRUE(base::WriteFile(
      db_dir.GetPath().Append(FILE_PATH_LITERAL("Tabs")), "blocking file"));

  TabStateStorageDatabase db(CreateDatabaseConnection(db_dir.GetPath()),
                             /*support_off_the_record_data=*/false);
  EXPECT_FALSE(db.Initialize());
  EXPECT_EQ(db.CreateTransaction(), nullptr);
  EXPECT_EQ(db.CountTabsForWindow("test_window", false), 0);
  db.ClearAllNodes();
  db.ClearWindow("test_window");
  EXPECT_FALSE(db.ClearAllWindowsExcept({"test_window"}));

  TabStateStorageUpdaterBuilder updater_builder(*service(), packager());
  bool callback_invoked = false;
  updater_builder.AddCallback(base::BindLambdaForTesting(
      [&callback_invoked]() { callback_invoked = true; }));
  EXPECT_FALSE(updater_builder.Build()->Execute(&db));
  EXPECT_FALSE(callback_invoked);

  LoadedWindowNodes loaded = LoadWindowNodes(db, "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadedTabs().empty());
  ASSERT_EQ(loaded.data->GetLoadingContext().warnings().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadingContext().warnings()[0].status,
            StorageLoadWarningCode::kDatabaseError);
}

TEST_F(TabStateStorageServiceTest,
       LoadAllNodes_QueryFailure_EmitsDatabaseError) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  const base::FilePath db_path = GetTabDbPath(db_dir.GetPath());

  {
    TabStateStorageDatabase db(CreateDatabaseConnection(db_dir.GetPath()),
                               /*support_off_the_record_data=*/false);
    ASSERT_TRUE(db.Initialize());
    auto* tx = db.CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db.SaveNode(tx, StorageId::Create(), "test_window", false,
                            TabStorageType::kTab, {}, {}));
    ASSERT_TRUE(db.CloseTransaction(tx));
  }

  auto connection = std::make_unique<StorageDatabaseConnection>(
      db_path, sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"));
  TabStateStorageDatabase db(std::move(connection),
                             /*support_off_the_record_data=*/false);
  ASSERT_TRUE(db.Initialize());
  // Warm the cached query statement before acquiring an exclusive lock so
  // LoadAllNodes fails at query step time rather than statement preparation.
  LoadedWindowNodes warm = LoadWindowNodes(db, "other_window");
  ASSERT_NE(warm.data, nullptr);
  EXPECT_TRUE(warm.data->GetLoadingContext().warnings().empty());

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(db_path));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  LoadedWindowNodes loaded = LoadWindowNodes(db, "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadedTabs().empty());
  ASSERT_EQ(loaded.data->GetLoadingContext().warnings().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadingContext().warnings()[0].status,
            StorageLoadWarningCode::kDatabaseError);

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();
}

TEST_F(TabStateStorageServiceTest,
       DatabaseRecovery_CorruptIndexMidTransaction_RollsBackSafelyAndReopens) {
  base::ScopedTempDir db_dir;
  std::vector<bool> recovery_razed_events;
  std::unique_ptr<TabStateStorageDatabase> recovered_db =
      SeedAndCorruptIndexDatabase(db_dir, {{"test_window", 55}},
                                  &recovery_razed_events);
  ASSERT_NE(recovered_db, nullptr);

  auto* tx = recovered_db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_FALSE(tx->HasFailed());
  EXPECT_FALSE(
      recovered_db->ClearNodesForWindowExcept(tx, "test_window", false, {}));
  tx->MarkFailed();
  EXPECT_FALSE(recovered_db->CloseTransaction(tx));
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});

  EXPECT_EQ(1, recovered_db->CountTabsForWindow("test_window", false));
}

TEST_F(
    TabStateStorageServiceTest,
    ClearAllNodes_CorruptDatabase_DeletesAndRecreatesCleanDatabaseWithoutCallback) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  base::FilePath blocking_file =
      db_dir.GetPath().Append(FILE_PATH_LITERAL("Tabs"));
  ASSERT_TRUE(base::WriteFile(blocking_file, "blocking file"));

  std::vector<bool> recovery_razed_events;
  TabStateStorageDatabase db(
      CreateDatabaseConnection(db_dir.GetPath(),
                               base::BindLambdaForTesting([&](bool razed) {
                                 recovery_razed_events.push_back(razed);
                               })),
      /*support_off_the_record_data=*/false);
  EXPECT_FALSE(db.Initialize());

  ASSERT_TRUE(base::DeleteFile(blocking_file));
  ASSERT_TRUE(base::CreateDirectory(GetTabDbPath(db_dir.GetPath()).DirName()));
  ASSERT_TRUE(base::WriteFile(GetTabDbPath(db_dir.GetPath()),
                              "not a valid sqlite database header"));

  db.ClearAllNodes();
  EXPECT_TRUE(recovery_razed_events.empty());
  EXPECT_EQ(0, db.CountTabsForWindow("test_window", false));

  SeedSingleTabTree(db, "test_window", 102);
  EXPECT_EQ(1, db.CountTabsForWindow("test_window", false));
}

TEST_F(TabStateStorageServiceTest,
       ClearAllDivergentNodes_CorruptIndex_RecoversWithoutCallback) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 103);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "test_window",
                                      false, SerializeChildrenIds({})));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "divergent_nodes_window_index"));

  std::vector<bool> recovery_razed_events;
  {
    TabStateStorageDatabase db(
        CreateDatabaseConnection(db_dir.GetPath(),
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_razed_events.push_back(razed);
                                 })),
        /*support_off_the_record_data=*/false);
    ASSERT_TRUE(db.Initialize());

    db.ClearAllDivergentNodes();
    EXPECT_TRUE(recovery_razed_events.empty());
    EXPECT_EQ(1, db.CountTabsForWindow("test_window", false));
  }

  sql::Database check_db(sql::test::kTestTag);
  ASSERT_TRUE(check_db.Open(GetTabDbPath(db_dir.GetPath())));
  size_t divergent_count = 1;
  ASSERT_TRUE(sql::test::CountTableRows(&check_db, "divergent_nodes",
                                        &divergent_count));
  EXPECT_EQ(0u, divergent_count);
}

TEST_F(TabStateStorageServiceTest,
       ClearAllNodes_HealthyDatabase_PreservesDivergentNodes) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir.GetPath());
  ASSERT_NE(db, nullptr);

  SeedSingleTabTree(*db, "test_window", 105);
  StorageId divergent_id = StorageId::Create();
  auto* tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_TRUE(db->SaveDivergentNode(tx, divergent_id, "test_window", false,
                                    SerializeChildrenIds({})));
  ASSERT_TRUE(db->CloseTransaction(tx));

  db->ClearAllNodes();
  EXPECT_EQ(0, db->CountTabsForWindow("test_window", false));
  db.reset();

  const base::FilePath db_path = GetTabDbPath(db_dir.GetPath());
  {
    sql::Database check_db(sql::test::kTestTag);
    ASSERT_TRUE(check_db.Open(db_path));
    size_t divergent_count = 0;
    ASSERT_TRUE(sql::test::CountTableRows(&check_db, "divergent_nodes",
                                          &divergent_count));
    EXPECT_EQ(1u, divergent_count);
  }

  db = std::make_unique<TabStateStorageDatabase>(
      CreateDatabaseConnection(db_dir.GetPath()),
      /*support_off_the_record_data=*/false);
  ASSERT_TRUE(db->Initialize());
  LoadedWindowNodes loaded = LoadWindowNodes(*db, "test_window");
  ASSERT_NE(loaded.data, nullptr);
  db.reset();

  // ReconcileDivergentNodes should clear the preserved divergent row during
  // load.
  {
    sql::Database check_db(sql::test::kTestTag);
    ASSERT_TRUE(check_db.Open(db_path));
    size_t divergent_count = 1;
    ASSERT_TRUE(sql::test::CountTableRows(&check_db, "divergent_nodes",
                                          &divergent_count));
    EXPECT_EQ(0u, divergent_count);
  }
}

TEST_F(TabStateStorageServiceTest,
       CountTabsForWindow_CorruptIndex_RecoversAndReturnsCount) {
  base::ScopedTempDir db_dir;
  std::vector<bool> recovery_razed_events;
  std::unique_ptr<TabStateStorageDatabase> db = SeedAndCorruptIndexDatabase(
      db_dir, {{"test_window", 401}}, &recovery_razed_events);
  ASSERT_NE(db, nullptr);
  EXPECT_TRUE(recovery_razed_events.empty());

  EXPECT_EQ(1, db->CountTabsForWindow("test_window", false));
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
}

TEST_F(
    TabStateStorageServiceTest,
    ClearDivergenceWindow_CorruptIndex_SalvagesSiblingWindowAndClearsTargetWindow) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "target_window", 501);
    SeedSingleTabTree(*db, "sibling_window", 502);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "target_window",
                                      false, SerializeChildrenIds({})));
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "sibling_window",
                                      false, SerializeChildrenIds({})));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "divergent_nodes_window_index"));

  std::vector<bool> recovery_razed_events;
  {
    TabStateStorageDatabase db(
        CreateDatabaseConnection(db_dir.GetPath(),
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_razed_events.push_back(razed);
                                 })),
        /*support_off_the_record_data=*/false);
    ASSERT_TRUE(db.Initialize());

    db.ClearDivergenceWindow("target_window");
    EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
    EXPECT_EQ(1, db.CountTabsForWindow("target_window", false));
    EXPECT_EQ(1, db.CountTabsForWindow("sibling_window", false));
  }

  sql::Database check_db(sql::test::kTestTag);
  ASSERT_TRUE(check_db.Open(GetTabDbPath(db_dir.GetPath())));
  sql::Statement count_stmt(check_db.GetUniqueStatement(
      "SELECT COUNT(*) FROM divergent_nodes WHERE window_tag = ?"));
  count_stmt.BindString(0, "target_window");
  ASSERT_TRUE(count_stmt.Step());
  EXPECT_EQ(0, count_stmt.ColumnInt(0));

  count_stmt.Reset(/*clear_bound_vars=*/true);
  count_stmt.BindString(0, "sibling_window");
  ASSERT_TRUE(count_stmt.Step());
  EXPECT_EQ(1, count_stmt.ColumnInt(0));
}

TEST_F(TabStateStorageServiceTest,
       ClearWindow_CorruptIndex_SalvagesSiblingWindowAndClearsTargetWindow) {
  base::ScopedTempDir db_dir;
  std::vector<bool> recovery_razed_events;
  std::unique_ptr<TabStateStorageDatabase> db = SeedAndCorruptIndexDatabase(
      db_dir, {{"target_window", 201}, {"sibling_window", 202}},
      &recovery_razed_events);
  ASSERT_NE(db, nullptr);

  db->ClearWindow("target_window");
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
  EXPECT_EQ(0, db->CountTabsForWindow("target_window", false));
  EXPECT_EQ(1, db->CountTabsForWindow("sibling_window", false));
}

TEST_F(TabStateStorageServiceTest,
       ClearAllWindowsExcept_CorruptIndex_SalvagesKeptWindow) {
  base::ScopedTempDir db_dir;
  std::vector<bool> recovery_razed_events;
  std::unique_ptr<TabStateStorageDatabase> db = SeedAndCorruptIndexDatabase(
      db_dir, {{"drop_window", 301}, {"keep_window", 302}},
      &recovery_razed_events);
  ASSERT_NE(db, nullptr);

  EXPECT_TRUE(db->ClearAllWindowsExcept({"keep_window"}));
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
  EXPECT_EQ(0, db->CountTabsForWindow("drop_window", false));
  EXPECT_EQ(1, db->CountTabsForWindow("keep_window", false));
}

TEST_F(
    TabStateStorageServiceTest,
    LoadAllNodes_MidQueryUnrecoverableError_ResetsPartialRowsAndEmitsDatabaseError) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 42);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "test_window",
                                      false, SerializeChildrenIds({})));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "divergent_nodes_window_index"));

  std::vector<bool> recovery_razed_events;
  auto connection = std::make_unique<StorageDatabaseConnection>(
      GetTabDbPath(db_dir.GetPath()),
      sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"),
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_razed_events.push_back(razed); }));
  TabStateStorageDatabase recovered_db(std::move(connection),
                                       /*support_off_the_record_data=*/false);
  ASSERT_TRUE(recovered_db.Initialize());

  // Removing the meta version row causes kRecoverWithMetaVersionOrRaze to fail
  // and raze the database when the query hits the corrupt divergent index after
  // streaming the intact `nodes` rows.
  sql::Database helper_db(sql::DatabaseOptions().set_exclusive_locking(false),
                          sql::test::kTestTag);
  ASSERT_TRUE(helper_db.Open(GetTabDbPath(db_dir.GetPath())));
  ASSERT_TRUE(helper_db.Execute("DELETE FROM meta WHERE key = 'version'"));
  helper_db.Close();

  LoadedWindowNodes loaded = LoadWindowNodes(recovered_db, "test_window");
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{true});
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadedTabs().empty());
  ASSERT_NE(loaded.tracker(), nullptr);
  EXPECT_EQ(0u, loaded.tracker()->registered_collection_count());
  ASSERT_EQ(loaded.data->GetLoadingContext().warnings().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadingContext().warnings()[0].status,
            StorageLoadWarningCode::kDatabaseError);
}

TEST_F(TabStateStorageServiceTest,
       LoadAllNodes_CorruptIndex_SalvagesIntactRowsAndNotifiesRecovered) {
  base::ScopedTempDir db_dir;
  std::vector<bool> recovery_razed_events;
  std::unique_ptr<TabStateStorageDatabase> recovered_db =
      SeedAndCorruptIndexDatabase(db_dir, {{"test_window", 42}},
                                  &recovery_razed_events);
  ASSERT_NE(recovered_db, nullptr);

  LoadedWindowNodes loaded = LoadWindowNodes(*recovered_db, "test_window");
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 42);

  SeedSingleTabTree(*recovered_db, "other_window", 43);
  EXPECT_EQ(1, recovered_db->CountTabsForWindow("test_window", false));
  EXPECT_EQ(1, recovered_db->CountTabsForWindow("other_window", false));
}

TEST_F(TabStateStorageServiceTest,
       LoadAllNodes_CorruptDivergentIndex_RetriesWithoutDuplicateNodesWarning) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 42);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "test_window",
                                      false, SerializeChildrenIds({})));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "divergent_nodes_window_index"));

  std::vector<bool> recovery_razed_events;
  TabStateStorageDatabase recovered_db(
      CreateDatabaseConnection(db_dir.GetPath(),
                               base::BindLambdaForTesting([&](bool razed) {
                                 recovery_razed_events.push_back(razed);
                               })),
      /*support_off_the_record_data=*/false);
  ASSERT_TRUE(recovered_db.Initialize());

  LoadedWindowNodes loaded = LoadWindowNodes(recovered_db, "test_window");
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 42);
}

TEST_F(TabStateStorageServiceTest,
       CorruptHeader_NotifiesServiceObserverDatabaseRazed) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 77);
  }
  ASSERT_TRUE(base::WriteFile(GetTabDbPath(db_dir.GetPath()),
                              "not a valid sqlite database header"));

  TabStateStorageService razed_service(
      db_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory());
  RecordingServiceObserver observer;
  razed_service.AddObserver(&observer);

  base::RunLoop loop;
  razed_service.WaitForAllPendingOperations(loop.QuitClosure());
  loop.Run();

  EXPECT_EQ(observer.razed_count(), 1);
  EXPECT_EQ(observer.recovered_count(), 0);
  razed_service.RemoveObserver(&observer);
  razed_service.Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       CorruptIndex_NotifiesServiceObserverDatabaseRecovered) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 88);
  }
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "nodes_window_index"));

  TabStateStorageService recovered_service(
      db_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory());
  RecordingServiceObserver observer;
  recovered_service.AddObserver(&observer);

  EXPECT_EQ(CountTabsForWindow(recovered_service, "test_window"), 1);
  base::RunLoop loop;
  recovered_service.WaitForAllPendingOperations(loop.QuitClosure());
  loop.Run();

  EXPECT_EQ(observer.recovered_count(), 1);
  EXPECT_EQ(observer.razed_count(), 0);

  recovered_service.RemoveObserver(&observer);
  recovered_service.Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       ShutdownAndDestruction_SuppressesPendingRecoveryAndDetachesUserData) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 99);
  }
  ASSERT_TRUE(base::WriteFile(GetTabDbPath(db_dir.GetPath()),
                              "not a valid sqlite database header"));

  auto test_service = std::make_unique<TabStateStorageService>(
      db_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory());

  bool user_data_destroyed = false;
  RecordingServiceObserver observer;
  static constexpr char kTestUserDataKey[] = "test_observer_bridge";
  test_service->SetUserData(
      kTestUserDataKey,
      std::make_unique<UserDataObserverBridge>(
          test_service.get(), &user_data_destroyed, &observer));

  // Shutdown suppresses pending recovery notifications while keeping UserData
  // attached until service destruction.
  test_service->Shutdown();
  EXPECT_FALSE(user_data_destroyed);

  base::RunLoop loop;
  test_service->WaitForAllPendingOperations(loop.QuitClosure());
  loop.Run();

  EXPECT_EQ(observer.razed_count(), 0);
  EXPECT_EQ(observer.recovered_count(), 0);
  EXPECT_FALSE(user_data_destroyed);

  // Destructor clears UserData so ScopedObservation detaches cleanly.
  test_service.reset();
  EXPECT_TRUE(user_data_destroyed);
}

TEST_F(TabStateStorageServiceTest,
       Initialize_WithExpectedClientVersion_RazesMismatchAndPreservesMatch) {
  base::ScopedTempDir mismatch_dir;
  ASSERT_TRUE(mismatch_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db = CreateInitializedDatabase(
        mismatch_dir.GetPath(), /*support_off_the_record_data=*/false,
        /*expected_client_version=*/4);
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 42);
  }
  TabStateStorageService mismatch_service(
      mismatch_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory(),
      /*expected_client_version=*/5);
  EXPECT_EQ(0, CountTabsForWindow(mismatch_service, "test_window"));
  mismatch_service.Shutdown();

  base::ScopedTempDir match_dir;
  ASSERT_TRUE(match_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db = CreateInitializedDatabase(
        match_dir.GetPath(), /*support_off_the_record_data=*/false,
        /*expected_client_version=*/5);
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 42);
  }
  TabStateStorageService match_service(
      match_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory(),
      /*expected_client_version=*/5);
  EXPECT_EQ(1, CountTabsForWindow(match_service, "test_window"));
  match_service.Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithNoOpenBatch_RecordsZeroLostOperations) {
  base::HistogramTester histogram_tester;

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 0);
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithCommittedBatch_RecordsZeroLostOperations) {
  TabStripCollection collection;
  base::HistogramTester histogram_tester;

  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    service()->Save(&collection);
  }
  FlushOperations();

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 0);
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithEmptyOpenBatch_RecordsZeroLostOperations) {
  base::HistogramTester histogram_tester;

  TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 0);
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithOpenBatch_RecordsLostUnitsAndSessionTotal) {
  TabStripCollection collection1;
  TabStripCollection collection2;
  TabStripCollection collection3;
  TabStripCollection collection4;
  TabStripCollection collection5;
  base::HistogramTester histogram_tester;

  TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
  service()->Save(&collection1);
  service()->SavePayload(&collection2);
  service()->SaveChildren(&collection3);
  service()->Save(&collection4);
  service()->Remove(&collection4);
  service()->SaveChildren(&collection5);
  service()->SavePayload(&collection5);

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 5, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveNode, 2);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSavePayload, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveChildren, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kRemoveNode, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 5);
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithNestedOpenBatch_RecordsLostOperations) {
  TabStripCollection collection1;
  TabStripCollection collection2;
  base::HistogramTester histogram_tester;

  TabStateStorageService::ScopedBatch batch1 = service()->CreateScopedBatch();
  service()->Save(&collection1);
  {
    TabStateStorageService::ScopedBatch batch2 = service()->CreateScopedBatch();
    service()->SaveChildren(&collection2);
  }

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 2, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveNode, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveChildren, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 2);
}

TEST_F(TabStateStorageServiceTest,
       DestroyWithOpenBatchAndClearBarrier_RecordsAllLostUnits) {
  TabStripCollection collection1;
  TabStripCollection collection2;
  base::HistogramTester histogram_tester;

  TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
  service()->Save(&collection1);
  service()->ClearNodesForWindowExcept("test_window",
                                       /*is_off_the_record=*/false,
                                       {service()->GetStorageId(&collection1)});
  service()->ClearDivergentNodesForWindow("test_window",
                                          /*is_off_the_record=*/false);
  service()->SaveChildren(&collection2);

  DestroyService();

  histogram_tester.ExpectUniqueSample(
      "Tabs.TabStateStore.OperationsLostOnDestroy.PerSession", 4, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveNode, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kClearNodesForWindowExcept, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kClearDivergentNodesForWindow, 1);
  histogram_tester.ExpectBucketCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType",
      UnitType::kSaveChildren, 1);
  histogram_tester.ExpectTotalCount(
      "Tabs.TabStateStore.OperationsLostOnDestroy.UnitType", 4);
}

TEST_F(TabStateStorageServiceTest,
       ScopedBatch_AddCompletionCallback_LifecycleAndNullCallback) {
  std::optional<bool> nested_result;
  {
    TabStateStorageService::ScopedBatch outer = service()->CreateScopedBatch();
    outer.AddCompletionCallback(base::NullCallback());
    {
      TabStateStorageService::ScopedBatch inner =
          service()->CreateScopedBatch();
      inner.AddCompletionCallback(base::BindLambdaForTesting(
          [&](bool success) { nested_result = success; }));
    }
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(nested_result.has_value());
  }
  FlushOperations();
  EXPECT_EQ(nested_result, std::optional<bool>(true));
}

TEST_F(
    TabStateStorageServiceTest,
    ScopedBatch_ServiceDestroyedWhileUpdateInFlight_DropsCompletionCallback) {
  TabStripCollection collection;
  bool callback_executed = false;
  {
    TabStateStorageService::ScopedBatch batch = service()->CreateScopedBatch();
    service()->Save(&collection);
    batch.AddCompletionCallback(
        base::BindLambdaForTesting([&](bool) { callback_executed = true; }));
  }
  DestroyService();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(callback_executed);
}

TEST_F(TabStateStorageServiceTest,
       SaveStructureSnapshot_FailedDbInitialize_SkipsCallbackAndClearsCache) {
  // Create a file at "Tabs" so creating the TabDB directory fails.
  base::ScopedTempDir blocking_dir;
  ASSERT_TRUE(blocking_dir.CreateUniqueTempDir());
  ASSERT_TRUE(
      base::WriteFile(blocking_dir.GetPath().Append(FILE_PATH_LITERAL("Tabs")),
                      "blocking file"));

  TabStateStorageService failing_service(
      blocking_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory());

  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, failing_service);

  // Flushing populates `hash_cache_` synchronously before the DB write runs.
  bool callback_executed = false;
  {
    TabStateStorageService::ScopedBatch batch =
        failing_service.CreateScopedBatch();
    FlushStructureSnapshot(*synchronizer, &callback_executed);
    EXPECT_FALSE(callback_executed);
  }
  EXPECT_FALSE(synchronizer->hash_cache().empty());

  // Once the failed DB write replies, drop the callback and clear the cache.
  FlushServiceOperations(failing_service);
  EXPECT_FALSE(callback_executed);
  EXPECT_TRUE(synchronizer->hash_cache().empty());
  failing_service.Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       SaveStructureSnapshot_WriteFailureDoesNotPoisonSubsequentBatch) {
  base::ScopedTempDir otr_temp_dir;
  std::unique_ptr<TabStateStorageService> otr_service =
      CreateInitializedOtrService(otr_temp_dir);
  ASSERT_NE(otr_service, nullptr);

  TabStripCollection tab_strip;
  tab_strip.unpinned_collection()->AddTab(std::make_unique<FakeTabInterface>(),
                                          0);
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *otr_service);

  // Missing encryption key causes Seal() to fail inside the batch transaction.
  bool failed_callback_executed = false;
  {
    TabStateStorageService::ScopedBatch batch =
        otr_service->CreateScopedBatch();
    FlushStructureSnapshot(*synchronizer, &failed_callback_executed);
  }
  FlushServiceOperations(*otr_service);
  EXPECT_FALSE(failed_callback_executed);
  EXPECT_TRUE(synchronizer->hash_cache().empty());

  // Providing the key allows the next batch to succeed without being poisoned,
  // and clearing `hash_cache_` ensures all collection rows are persisted.
  otr_service->GenerateKey("test_window");
  bool ok_callback_executed = false;
  {
    TabStateStorageService::ScopedBatch batch =
        otr_service->CreateScopedBatch();
    FlushStructureSnapshot(*synchronizer, &ok_callback_executed);
  }
  FlushServiceOperations(*otr_service);
  EXPECT_TRUE(ok_callback_executed);

  LoadedWindowNodes loaded =
      LoadAllNodes(*otr_service, "test_window", /*is_off_the_record=*/true);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(loaded.tracker()->registered_collection_count(), 3u);
  otr_service->Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       SaveStructureSnapshot_EmptyCallbackFailureClearsHashCache) {
  base::ScopedTempDir otr_temp_dir;
  std::unique_ptr<TabStateStorageService> otr_service =
      CreateInitializedOtrService(otr_temp_dir);
  ASSERT_NE(otr_service, nullptr);

  TabStripCollection tab_strip;
  tab_strip.unpinned_collection()->AddTab(std::make_unique<FakeTabInterface>(),
                                          0);
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *otr_service);

  // Missing encryption key causes the write to fail even when no caller
  // callback is provided.
  FlushStructureSnapshot(*synchronizer);
  EXPECT_FALSE(synchronizer->hash_cache().empty());
  FlushServiceOperations(*otr_service);
  EXPECT_TRUE(synchronizer->hash_cache().empty());

  // Providing the key allows a subsequent snapshot to persist all 3
  // collections rather than skipping cached hashes.
  otr_service->GenerateKey("test_window");
  FlushStructureSnapshot(*synchronizer);
  FlushServiceOperations(*otr_service);

  LoadedWindowNodes loaded =
      LoadAllNodes(*otr_service, "test_window", /*is_off_the_record=*/true);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(loaded.tracker()->registered_collection_count(), 3u);
  otr_service->Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       SaveStructureSnapshot_CorruptIndexRecovery_FailsSnapshotAndClearsCache) {
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  {
    std::unique_ptr<TabStateStorageDatabase> db =
        CreateInitializedDatabase(db_dir.GetPath());
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "test_window", 42);
  }
  // Corrupt `nodes_window_index` so the first write triggers salvage recovery.
  ASSERT_TRUE(sql::test::CorruptIndexRootPage(GetTabDbPath(db_dir.GetPath()),
                                              "nodes_window_index"));

  TabStateStorageService recovered_service(
      db_dir.GetPath(), /*support_off_the_record_data=*/false,
      std::make_unique<TestTabStoragePackager>(), CreateTestTrackerFactory());
  RecordingServiceObserver observer;
  base::ScopedObservation<TabStateStorageService,
                          TabStateStorageService::Observer>
      observation{&observer};
  observation.Observe(&recovered_service);

  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, recovered_service);

  // The first snapshot fails on the corrupted index, skips its callback,
  // clears `hash_cache_`, and notifies observers of salvage recovery.
  bool failed_callback_executed = false;
  FlushStructureSnapshot(*synchronizer, &failed_callback_executed);
  FlushServiceOperations(recovered_service);

  EXPECT_FALSE(failed_callback_executed);
  EXPECT_TRUE(synchronizer->hash_cache().empty());
  EXPECT_EQ(observer.recovered_count(), 1);
  EXPECT_EQ(observer.razed_count(), 0);

  // Re-running the snapshot succeeds against the recovered database and
  // persists all collection rows.
  bool retry_callback_executed = false;
  FlushStructureSnapshot(*synchronizer, &retry_callback_executed);
  FlushServiceOperations(recovered_service);

  EXPECT_TRUE(retry_callback_executed);
  LoadedWindowNodes loaded = LoadAllNodes(recovered_service, "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(loaded.tracker()->registered_collection_count(), 3u);

  recovered_service.Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       StorageCollectionSynchronizer_CancelRestore_DropsCallbacks) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool cancelled_executed = false;
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      base::BindLambdaForTesting([&]() { cancelled_executed = true; }));
  synchronizer->CancelRestore();
  FlushOperations();
  EXPECT_FALSE(cancelled_executed);

  // Subsequent snapshot with no observer also drops the callback.
  bool no_observer_executed = false;
  FlushStructureSnapshot(*synchronizer, &no_observer_executed);
  FlushOperations();
  EXPECT_FALSE(no_observer_executed);
}

TEST_F(TabStateStorageServiceTest,
       StorageCollectionSynchronizer_CancelRestore_DropsInFlightCallback) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool in_flight_executed = false;
  {
    TabStateStorageService::ScopedBatch outer_batch =
        service()->CreateScopedBatch();
    FlushStructureSnapshot(*synchronizer, &in_flight_executed);
    synchronizer->CancelRestore();
  }
  FlushOperations();
  EXPECT_FALSE(in_flight_executed);
}

TEST_F(
    TabStateStorageServiceTest,
    StorageCollectionSynchronizer_CancelRestoreThenDestroy_DropsInFlightCallback) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool in_flight_executed = false;
  FlushStructureSnapshot(*synchronizer, &in_flight_executed);
  synchronizer->CancelRestore();
  synchronizer.reset();

  FlushOperations();
  EXPECT_FALSE(in_flight_executed);
}

TEST_F(
    TabStateStorageServiceTest,
    StorageCollectionSynchronizer_CancelRestore_ResetsInFlightStateForNextSnapshot) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool cancelled_executed = false;
  FlushStructureSnapshot(*synchronizer, &cancelled_executed);
  synchronizer->CancelRestore();

  synchronizer->SetCollectionObserver(
      std::make_unique<CollectionStorageObserver>(&tab_strip, service()));
  bool subsequent_executed = false;
  FlushStructureSnapshot(*synchronizer, &subsequent_executed);

  FlushOperations();
  EXPECT_FALSE(cancelled_executed);
  EXPECT_TRUE(subsequent_executed);

  // Verify `in_flight_snapshots_` was reset so a follow-up snapshot with
  // unused-node clearing disabled preserves existing `hash_cache_` entries.
  StorageId synthetic_id = StorageId::Create();
  synchronizer->hash_cache().SetNodeHashes(synthetic_id,
                                           NodeHashes{123u, 456u});
  bool preserved_cache_executed = false;
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/false,
      base::BindLambdaForTesting([&]() { preserved_cache_executed = true; }));
  synchronizer->FlushPendingStructureSnapshot();
  FlushOperations();
  EXPECT_TRUE(preserved_cache_executed);
  EXPECT_TRUE(synchronizer->hash_cache().HasNode(synthetic_id));
}

TEST_F(
    TabStateStorageServiceTest,
    StorageCollectionSynchronizer_DestroyedWhileFailingSnapshot_DropsCallback) {
  base::ScopedTempDir otr_temp_dir;
  std::unique_ptr<TabStateStorageService> otr_service =
      CreateInitializedOtrService(otr_temp_dir);
  ASSERT_NE(otr_service, nullptr);

  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *otr_service);

  bool callback_executed = false;
  FlushStructureSnapshot(*synchronizer, &callback_executed);
  synchronizer.reset();

  FlushServiceOperations(*otr_service);
  EXPECT_FALSE(callback_executed);
  otr_service->Shutdown();
}

TEST_F(
    TabStateStorageServiceTest,
    StorageCollectionSynchronizer_DestroyedWhileSucceedingSnapshot_DropsCallback) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool callback_executed = false;
  FlushStructureSnapshot(*synchronizer, &callback_executed);
  synchronizer.reset();

  FlushOperations();
  EXPECT_FALSE(callback_executed);
}

TEST_F(TabStateStorageServiceTest,
       StorageCollectionSynchronizer_OverlappingSnapshots_LateFailureIgnored) {
  base::ScopedTempDir otr_temp_dir;
  std::unique_ptr<TabStateStorageService> otr_service =
      CreateInitializedOtrService(otr_temp_dir);
  ASSERT_NE(otr_service, nullptr);

  TabStripCollection tab_strip;
  tab_strip.unpinned_collection()->AddTab(std::make_unique<FakeTabInterface>(),
                                          0);
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *otr_service);

  // Snapshot #1 fails in flight (missing encryption key) while Snapshot #2 is
  // queued before Snapshot #1's failure reply reaches the UI thread.
  bool snapshot1_executed = false;
  FlushStructureSnapshot(*synchronizer, &snapshot1_executed);
  EXPECT_EQ(synchronizer->hash_cache().size(), 3u);

  otr_service->GenerateKey("test_window");
  bool snapshot2_executed = false;
  FlushStructureSnapshot(*synchronizer, &snapshot2_executed);
  EXPECT_EQ(synchronizer->hash_cache().size(), 3u);

  FlushServiceOperations(*otr_service);
  EXPECT_FALSE(snapshot1_executed);
  EXPECT_TRUE(snapshot2_executed);
  EXPECT_EQ(synchronizer->hash_cache().size(), 3u);

  LoadedWindowNodes loaded =
      LoadAllNodes(*otr_service, "test_window", /*is_off_the_record=*/true);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(loaded.tracker()->registered_collection_count(), 3u);
  otr_service->Shutdown();
}

TEST_F(
    TabStateStorageServiceTest,
    StorageCollectionSynchronizer_OverlappingSnapshots_SecondFailureClearsCache) {
  base::ScopedTempDir otr_temp_dir;
  std::unique_ptr<TabStateStorageService> otr_service =
      CreateInitializedOtrService(otr_temp_dir);
  ASSERT_NE(otr_service, nullptr);
  otr_service->GenerateKey("test_window");

  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *otr_service);

  bool snapshot1_executed = false;
  FlushStructureSnapshot(*synchronizer, &snapshot1_executed);

  // Snapshot #2 overlaps while Snapshot #1 is in flight and fails Seal() after
  // removing the encryption key.
  auto split = std::make_unique<SplitTabCollection>(
      split_tabs::SplitTabId::GenerateNew(),
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     0.5));
  tab_strip.unpinned_collection()->AddCollection(std::move(split), 0);
  otr_service->RemoveKey("test_window");
  bool snapshot2_executed = false;
  FlushStructureSnapshot(*synchronizer, &snapshot2_executed);

  FlushServiceOperations(*otr_service);
  EXPECT_TRUE(snapshot1_executed);
  EXPECT_FALSE(snapshot2_executed);
  EXPECT_TRUE(synchronizer->hash_cache().empty());

  // Restoring the key allows Snapshot #3 to persist all 4 collections cleanly.
  otr_service->GenerateKey("test_window");
  bool snapshot3_executed = false;
  FlushStructureSnapshot(*synchronizer, &snapshot3_executed);
  FlushServiceOperations(*otr_service);
  EXPECT_TRUE(snapshot3_executed);

  LoadedWindowNodes loaded =
      LoadAllNodes(*otr_service, "test_window", /*is_off_the_record=*/true);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_EQ(loaded.tracker()->registered_collection_count(), 4u);
  otr_service->Shutdown();
}

TEST_F(TabStateStorageServiceTest,
       StorageCollectionSynchronizer_ReentrantCancel_DropsRemainingCallbacks) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool first_executed = false;
  bool second_executed = false;
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/true, base::BindLambdaForTesting([&]() {
        first_executed = true;
        synchronizer->CancelRestore();
      }));
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      base::BindLambdaForTesting([&]() { second_executed = true; }));
  synchronizer->FlushPendingStructureSnapshot();

  FlushOperations();
  EXPECT_TRUE(first_executed);
  EXPECT_FALSE(second_executed);
}

TEST_F(TabStateStorageServiceTest,
       StorageCollectionSynchronizer_ReentrantDestroy_DropsRemainingCallbacks) {
  TabStripCollection tab_strip;
  auto synchronizer = CreateObservedSynchronizer(tab_strip, *service());

  bool first_executed = false;
  bool second_executed = false;
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/true, base::BindLambdaForTesting([&]() {
        first_executed = true;
        synchronizer.reset();
      }));
  synchronizer->SaveStructureSnapshot(
      /*clear_unused_nodes=*/true,
      base::BindLambdaForTesting([&]() { second_executed = true; }));
  synchronizer->FlushPendingStructureSnapshot();

  FlushOperations();
  EXPECT_TRUE(first_executed);
  EXPECT_FALSE(second_executed);
}

}  // namespace
}  // namespace tabs
