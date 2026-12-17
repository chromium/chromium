// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_updater_builder.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/unguessable_token.h"
#include "chrome/browser/tab/payload.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_id_mapping.h"
#include "chrome/browser/tab/storage_package.h"
#include "chrome/browser/tab/storage_pending_updates.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "components/tabs/public/fake_tab_interface.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "components/tabs/public/unpinned_tab_collection.h"
#include "testing/gmock/include/gmock/gmock.h"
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

class FakeStorageIdMapping : public StorageIdMapping {
 public:
  StorageId GetStorageId(const TabCollection* collection) override {
    auto [it, inserted] = collection_ids_.try_emplace(collection);
    if (inserted) {
      it->second = base::UnguessableToken::Create();
    }
    return it->second;
  }

  StorageId GetStorageId(const TabInterface* tab) override {
    auto [it, inserted] = tab_ids_.try_emplace(tab);
    if (inserted) {
      it->second = base::UnguessableToken::Create();
    }
    return it->second;
  }

 private:
  std::map<const TabCollection*, StorageId> collection_ids_;
  std::map<const TabInterface*, StorageId> tab_ids_;
};

class TestTabStoragePackager : public TabStoragePackager {
 public:
  TestTabStoragePackager() = default;
  ~TestTabStoragePackager() override = default;

  std::unique_ptr<StoragePackage> Package(const TabInterface* tab) override {
    return std::make_unique<TestStoragePackage>();
  }

  bool IsOffTheRecord(const TabCollection* collection) const override {
    return false;
  }

  std::string GetWindowTag(const TabCollection* collection) const override {
    return "test_window";
  }

 protected:
  std::unique_ptr<Payload> PackageTabStripCollectionData(
      const TabStripCollection* collection,
      StorageIdMapping& mapping) override {
    return std::make_unique<TestPayload>();
  }
};

class TabStateStorageUpdaterBuilderTest : public ::testing::Test {
 protected:
  FakeStorageIdMapping mapping_;
  TestTabStoragePackager packager_;
};

TEST_F(TabStateStorageUpdaterBuilderTest, EmptyBuilder_ReturnsEmpty) {
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);

  EXPECT_THAT(builder.GetPendingUnitTypes(), testing::IsEmpty());
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       SaveOperations_ReturnExpectedUnitTypes) {
  UnpinnedTabCollection unpinned;
  TabInterface* tab = unpinned.AddTab(std::make_unique<FakeTabInterface>(), 0);
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id1 = base::UnguessableToken::Create();
  const StorageId id2 = base::UnguessableToken::Create();
  const StorageId id3 = base::UnguessableToken::Create();
  const StorageId id4 = base::UnguessableToken::Create();
  const StorageId id5 = base::UnguessableToken::Create();

  builder.SaveNode(id1, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, unpinned.GetHandle());
  builder.SaveNodePayload(id2, tab->GetHandle());
  builder.SaveChildren(id3, &unpinned);
  builder.RemoveNode(id4);
  builder.SaveDivergentChildren(id5, &unpinned);

  EXPECT_THAT(
      builder.GetPendingUnitTypes(),
      testing::UnorderedElementsAre(
          UnitType::kSaveNode, UnitType::kSavePayload, UnitType::kSaveChildren,
          UnitType::kRemoveNode, UnitType::kSaveDivergentChildren));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       ClearNodesForWindowExcept_PreservesFlushedAndClearUnitTypes) {
  UnpinnedTabCollection unpinned;
  TabInterface* tab = unpinned.AddTab(std::make_unique<FakeTabInterface>(), 0);
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id1 = base::UnguessableToken::Create();
  const StorageId id2 = base::UnguessableToken::Create();
  const StorageId id3 = base::UnguessableToken::Create();
  const StorageId id4 = base::UnguessableToken::Create();
  const StorageId id5 = base::UnguessableToken::Create();

  builder.SaveNode(id1, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, unpinned.GetHandle());
  builder.SaveNodePayload(id2, tab->GetHandle());
  builder.SaveChildren(id3, &unpinned);
  builder.RemoveNode(id4);
  builder.ClearNodesForWindowExcept("test_window", /*is_off_the_record=*/false,
                                    {id1});
  builder.SaveNodePayload(id5, tab->GetHandle());

  EXPECT_THAT(
      builder.GetPendingUnitTypes(),
      testing::UnorderedElementsAre(
          UnitType::kSaveNode, UnitType::kSavePayload, UnitType::kSaveChildren,
          UnitType::kRemoveNode, UnitType::kClearNodesForWindowExcept,
          UnitType::kSavePayload));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       ClearDivergentNodesForWindow_PreservesFlushedAndClearUnitTypes) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id = base::UnguessableToken::Create();

  builder.SaveDivergentChildren(id, &unpinned);
  builder.ClearDivergentNodesForWindow("test_window",
                                       /*is_off_the_record=*/false);
  builder.SaveDivergentChildren(id, &unpinned);

  EXPECT_THAT(
      builder.GetPendingUnitTypes(),
      testing::UnorderedElementsAre(UnitType::kSaveDivergentChildren,
                                    UnitType::kClearDivergentNodesForWindow,
                                    UnitType::kSaveDivergentChildren));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       CoalesceSavePayloadAndSaveChildren_SquashesToSaveNode) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id = base::UnguessableToken::Create();

  builder.SaveNodePayload(id, unpinned.GetHandle());
  builder.SaveChildren(id, &unpinned);

  EXPECT_THAT(builder.GetPendingUnitTypes(),
              testing::UnorderedElementsAre(UnitType::kSaveNode));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       CoalesceSaveNodeThenRemoveNode_ReplacesWithRemoveNode) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id = base::UnguessableToken::Create();

  builder.SaveNode(id, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, unpinned.GetHandle());
  builder.RemoveNode(id);

  EXPECT_THAT(builder.GetPendingUnitTypes(),
              testing::UnorderedElementsAre(UnitType::kRemoveNode));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       SaveChildrenAndSaveDivergentChildren_TrackedSeparately) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id = base::UnguessableToken::Create();

  builder.SaveChildren(id, &unpinned);
  builder.SaveDivergentChildren(id, &unpinned);

  EXPECT_THAT(builder.GetPendingUnitTypes(),
              testing::UnorderedElementsAre(UnitType::kSaveChildren,
                                            UnitType::kSaveDivergentChildren));
}

TEST_F(TabStateStorageUpdaterBuilderTest,
       DuplicateDivergentChildren_CoalescedToSingleUnit) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id = base::UnguessableToken::Create();

  builder.SaveDivergentChildren(id, &unpinned);
  builder.SaveDivergentChildren(id, &unpinned);

  EXPECT_THAT(builder.GetPendingUnitTypes(),
              testing::UnorderedElementsAre(UnitType::kSaveDivergentChildren));
}

TEST_F(TabStateStorageUpdaterBuilderTest, Build_ClearsPendingUnitTypes) {
  UnpinnedTabCollection unpinned;
  TabStateStorageUpdaterBuilder builder(mapping_, &packager_);
  const StorageId id1 = base::UnguessableToken::Create();
  const StorageId id2 = base::UnguessableToken::Create();
  const StorageId id3 = base::UnguessableToken::Create();

  builder.SaveNode(id1, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, unpinned.GetHandle());
  builder.ClearNodesForWindowExcept("test_window", /*is_off_the_record=*/false,
                                    {id1});
  builder.SaveNode(id2, "test_window", /*is_off_the_record=*/false,
                   TabStorageType::kUnpinned, unpinned.GetHandle());
  builder.SaveDivergentChildren(id3, &unpinned);

  std::unique_ptr<TabStateStorageUpdater> updater = builder.Build();

  EXPECT_NE(updater, nullptr);
  EXPECT_THAT(builder.GetPendingUnitTypes(), testing::IsEmpty());
}

}  // namespace
}  // namespace tabs
