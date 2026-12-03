// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_service.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "chrome/browser/tab/collection_storage_observer.h"
#include "chrome/browser/tab/node_hash_cache.h"
#include "chrome/browser/tab/protocol/children.pb.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/storage_collection_synchronizer.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/storage_package.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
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
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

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
    return "test_window";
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
};

class TestRestoreEntityTracker : public RestoreEntityTracker {
 public:
  TestRestoreEntityTracker() = default;
  ~TestRestoreEntityTracker() override = default;

  void SetLoadingContext(StorageLoadingContext* context) override {}
  void RegisterCollection(StorageId storage_id,
                          TabStorageType type,
                          const tabs_pb::Children& children,
                          std::optional<base::Token> collection_specific_id,
                          base::PassKey<TabStateStorageDatabase>) override {
    std::vector<StorageId> child_ids;
    for (const auto& token_proto : children.storage_id()) {
      child_ids.push_back(StorageIdFromTokenProto(token_proto));
    }
    registered_collection_children_[storage_id] = std::move(child_ids);
  }
  void RegisterTab(StorageId storage_id,
                   const tabs_pb::TabState& tab_state,
                   base::PassKey<TabStateStorageDatabase>) override {}
  bool AssociateTab(const TabInterface* tab) override { return true; }
  bool AssociateCollection(const TabCollection* collection) override {
    return true;
  }
  bool HasTabBeenAssociated(const TabInterface* tab) override { return true; }
  bool HasCollectionBeenAssociated(TabCollection::Handle handle) override {
    return true;
  }
  bool HasNothingToAssociate() override { return true; }

  std::vector<StorageId> GetRegisteredChildren(StorageId id) const {
    auto it = registered_collection_children_.find(id);
    return it != registered_collection_children_.end()
               ? it->second
               : std::vector<StorageId>{};
  }

  bool HasRegisteredCollection(StorageId id) const {
    return registered_collection_children_.contains(id);
  }

 private:
  absl::flat_hash_map<StorageId, std::vector<StorageId>>
      registered_collection_children_;
};

struct LoadedWindowNodes {
  std::unique_ptr<StorageLoadedData> data;
  raw_ptr<TestRestoreEntityTracker> tracker = nullptr;
};

std::unique_ptr<TabStateStorageDatabase> CreateInitializedDatabase(
    base::ScopedTempDir& db_dir) {
  if (!db_dir.CreateUniqueTempDir()) {
    ADD_FAILURE() << "Failed to create temporary directory.";
    return nullptr;
  }
  auto db = std::make_unique<TabStateStorageDatabase>(
      db_dir.GetPath(), /*support_off_the_record_data=*/false);
  if (!db->Initialize()) {
    ADD_FAILURE() << "Failed to initialize TabStateStorageDatabase.";
    return nullptr;
  }
  return db;
}

LoadedWindowNodes LoadWindowNodes(TabStateStorageDatabase& db,
                                  std::string_view window_tag) {
  auto loaded_builder = std::make_unique<StorageLoadedData::Builder>(
      window_tag, /*is_off_the_record=*/false,
      std::make_unique<TestRestoreEntityTracker>());
  std::unique_ptr<StorageLoadedData> data = db.LoadAllNodes(
      window_tag, /*is_off_the_record=*/false, std::move(loaded_builder));
  TestRestoreEntityTracker* tracker =
      data ? static_cast<TestRestoreEntityTracker*>(data->GetTracker())
           : nullptr;
  return {std::move(data), tracker};
}

class TabStateStorageServiceTest : public ::testing::Test {
 public:
  TabStateStorageServiceTest() = default;
  ~TabStateStorageServiceTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    auto packager = std::make_unique<TestTabStoragePackager>();
    packager_ = packager.get();
    RestoreEntityTrackerFactory tracker_factory = base::BindRepeating(
        [](OnTabAssociation,
           OnCollectionAssociation) -> std::unique_ptr<RestoreEntityTracker> {
          return std::make_unique<TestRestoreEntityTracker>();
        });

    service_ = std::make_unique<TabStateStorageService>(
        temp_dir_.GetPath(), /*support_off_the_record_data=*/false,
        std::move(packager), tracker_factory);
  }

  void TearDown() override { service_.reset(); }

  TabStateStorageService* service() { return service_.get(); }
  TestTabStoragePackager* packager() { return packager_; }

  void FlushOperations() {
    base::RunLoop run_loop;
    service_->WaitForAllPendingOperations(run_loop.QuitClosure());
    run_loop.Run();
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
  RestoreEntityTrackerFactory tracker_factory = base::BindRepeating(
      [](OnTabAssociation,
         OnCollectionAssociation) -> std::unique_ptr<RestoreEntityTracker> {
        return std::make_unique<TestRestoreEntityTracker>();
      });

  TabStateStorageService otr_service(otr_temp_dir.GetPath(),
                                     /*support_off_the_record_data=*/true,
                                     std::move(packager), tracker_factory);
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
       UpdaterBuilder_ClearDivergentNodesForWindow_PreservesSubsequentSaves) {
  base::ScopedTempDir db_dir;
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir);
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

  EXPECT_TRUE(loaded.tracker->GetRegisteredChildren(unpinned_id).empty());
  EXPECT_EQ(loaded.tracker->GetRegisteredChildren(pinned_id),
            std::vector<StorageId>{preserved_tab_id});
}

TEST_F(
    TabStateStorageServiceTest,
    UpdaterBuilder_ClearNodesForWindowExcept_FlushesAndPreservesSubsequentSaves) {
  base::ScopedTempDir db_dir;
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir);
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

  EXPECT_FALSE(loaded.tracker->HasRegisteredCollection(dropped_id));
  EXPECT_TRUE(loaded.tracker->HasRegisteredCollection(kept_id));
  EXPECT_TRUE(loaded.tracker->HasRegisteredCollection(resaved_id));
  EXPECT_EQ(loaded.tracker->GetRegisteredChildren(resaved_id),
            std::vector<StorageId>{post_clear_tab_id});
  EXPECT_TRUE(loaded.tracker->HasRegisteredCollection(post_clear_id));
}

TEST_F(TabStateStorageServiceTest,
       UpdaterBuilder_ClearDivergentNodesForWindow_PreservesNodeCoalescing) {
  base::ScopedTempDir db_dir;
  std::unique_ptr<TabStateStorageDatabase> db =
      CreateInitializedDatabase(db_dir);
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

  EXPECT_TRUE(loaded.tracker->HasRegisteredCollection(collection_id));
  EXPECT_EQ(loaded.tracker->GetRegisteredChildren(collection_id),
            std::vector<StorageId>{tab_id});
}

}  // namespace
}  // namespace tabs
