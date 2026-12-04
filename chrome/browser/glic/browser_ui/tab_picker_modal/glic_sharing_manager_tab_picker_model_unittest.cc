// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/tab_picker_modal/glic_sharing_manager_tab_picker_model.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

struct Operation {
  enum class Kind { kUnpin, kPin };
  Kind kind;
  std::vector<tabs::TabHandle> handles;
  std::optional<GlicPinTrigger> pin_trigger;
  std::optional<GlicUnpinTrigger> unpin_trigger;
};

class FakeGlicSharingManager final : public GlicSharingManager {
 public:
  FakeGlicSharingManager() = default;
  ~FakeGlicSharingManager() override = default;

  void set_pinned_tabs(std::vector<raw_ptr<tabs::TabInterface>> tabs) {
    pinned_tabs_ = std::move(tabs);
  }

  void set_max_pinned_tabs(int32_t max_pinned_tabs) {
    max_pinned_tabs_ = max_pinned_tabs;
  }

  void set_on_unpin_callback(base::OnceClosure callback) {
    on_unpin_callback_ = std::move(callback);
  }

  void NotifyPinningChanged(tabs::TabInterface* tab, bool pinned) {
    pinning_callbacks_.Notify(tab, pinned);
  }

  const std::vector<Operation>& operations() const { return operations_; }

  // GlicSharingManager:
  base::CallbackListSubscription AddTabPinningStatusChangedCallback(
      TabPinningStatusChangedCallback callback) override {
    return pinning_callbacks_.Add(std::move(callback));
  }
  bool PinTabs(base::span<const tabs::TabHandle> tab_handles,
               GlicPinTrigger trigger) override {
    operations_.push_back({Operation::Kind::kPin,
                           {tab_handles.begin(), tab_handles.end()},
                           trigger,
                           std::nullopt});
    return true;
  }
  bool UnpinTabs(base::span<const tabs::TabHandle> tab_handles,
                 GlicUnpinTrigger trigger) override {
    operations_.push_back({Operation::Kind::kUnpin,
                           {tab_handles.begin(), tab_handles.end()},
                           std::nullopt,
                           trigger});
    if (on_unpin_callback_) {
      std::move(on_unpin_callback_).Run();
    }
    return true;
  }
  std::vector<raw_ptr<tabs::TabInterface>> GetPinnedTabs() const override {
    return pinned_tabs_;
  }
  int32_t GetMaxPinnedTabs() const override { return max_pinned_tabs_; }
  bool IsTabPinned(tabs::TabHandle tab_handle) const override { return false; }
  bool IsTabShared(tabs::TabInterface* tab) const override { return false; }
  base::WeakPtr<GlicSharingManager> GetSharingManagerWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  int32_t max_pinned_tabs_ = 5;
  std::vector<raw_ptr<tabs::TabInterface>> pinned_tabs_;
  std::vector<Operation> operations_;
  base::OnceClosure on_unpin_callback_;
  base::RepeatingCallbackList<void(tabs::TabInterface*, bool)>
      pinning_callbacks_;
  base::WeakPtrFactory<FakeGlicSharingManager> weak_ptr_factory_{this};
};

TEST(GlicSharingManagerTabPickerModelTest,
     GetSelectedTabsSkipsNullsAndGetMaxSelectedTabsClampsNegative) {
  FakeGlicSharingManager manager;
  tabs::MockTabInterface tab1;
  tabs::MockTabInterface tab2;

  manager.set_pinned_tabs({&tab1, nullptr, &tab2});
  manager.set_max_pinned_tabs(3);

  GlicSharingManagerTabPickerModel model(manager);
  EXPECT_THAT(model.GetSelectedTabs(),
              UnorderedElementsAre(tab1.GetHandle(), tab2.GetHandle()));
  EXPECT_EQ(model.GetMaxSelectedTabs(), 3u);

  manager.set_max_pinned_tabs(-4);
  EXPECT_EQ(model.GetMaxSelectedTabs(), 0u);
}

TEST(GlicSharingManagerTabPickerModelTest,
     ApplySelectionChangesUnpinsBeforePinningWithTabPickerTriggers) {
  FakeGlicSharingManager manager;
  GlicSharingManagerTabPickerModel model(manager);

  const std::vector<tabs::TabHandle> deselect = {tabs::TabHandle(1)};
  const std::vector<tabs::TabHandle> select = {tabs::TabHandle(2),
                                               tabs::TabHandle(3)};
  model.ApplySelectionChanges(deselect, select);

  ASSERT_EQ(manager.operations().size(), 2u);
  EXPECT_EQ(manager.operations()[0].kind, Operation::Kind::kUnpin);
  EXPECT_THAT(manager.operations()[0].handles, ElementsAre(tabs::TabHandle(1)));
  EXPECT_EQ(manager.operations()[0].unpin_trigger,
            GlicUnpinTrigger::kTabPicker);

  EXPECT_EQ(manager.operations()[1].kind, Operation::Kind::kPin);
  EXPECT_THAT(manager.operations()[1].handles,
              ElementsAre(tabs::TabHandle(2), tabs::TabHandle(3)));
  EXPECT_EQ(manager.operations()[1].pin_trigger, GlicPinTrigger::kTabPicker);
}

TEST(GlicSharingManagerTabPickerModelTest,
     ApplySelectionChangesSkipsEmptySpans) {
  FakeGlicSharingManager manager;
  GlicSharingManagerTabPickerModel model(manager);

  model.ApplySelectionChanges({}, {});
  EXPECT_TRUE(manager.operations().empty());

  const std::vector<tabs::TabHandle> select = {tabs::TabHandle(7)};
  model.ApplySelectionChanges({}, select);
  ASSERT_EQ(manager.operations().size(), 1u);
  EXPECT_EQ(manager.operations()[0].kind, Operation::Kind::kPin);

  const std::vector<tabs::TabHandle> deselect = {tabs::TabHandle(7)};
  model.ApplySelectionChanges(deselect, {});
  ASSERT_EQ(manager.operations().size(), 2u);
  EXPECT_EQ(manager.operations()[1].kind, Operation::Kind::kUnpin);
}

TEST(GlicSharingManagerTabPickerModelTest,
     AddSelectionChangedCallbackPropagatesPinAndUnpinAndHonorsReset) {
  FakeGlicSharingManager manager;
  GlicSharingManagerTabPickerModel model(manager);

  int notify_count = 0;
  base::CallbackListSubscription subscription =
      model.AddSelectionChangedCallback(
          base::BindRepeating([](int* count) { ++(*count); }, &notify_count));

  tabs::MockTabInterface tab;
  manager.NotifyPinningChanged(&tab, /*pinned=*/true);
  EXPECT_EQ(notify_count, 1);

  manager.NotifyPinningChanged(&tab, /*pinned=*/false);
  EXPECT_EQ(notify_count, 2);

  subscription = {};
  manager.NotifyPinningChanged(&tab, /*pinned=*/true);
  EXPECT_EQ(notify_count, 2);
}

TEST(GlicSharingManagerTabPickerModelTest,
     ReentrantModelDestructionDuringUnpinDoesNotUafAndCompletesPin) {
  FakeGlicSharingManager manager;
  auto model = std::make_unique<GlicSharingManagerTabPickerModel>(manager);

  manager.set_on_unpin_callback(base::BindOnce(
      [](std::unique_ptr<GlicSharingManagerTabPickerModel>* m) { m->reset(); },
      &model));

  const std::vector<tabs::TabHandle> deselect = {tabs::TabHandle(1)};
  const std::vector<tabs::TabHandle> select = {tabs::TabHandle(2)};
  model->ApplySelectionChanges(deselect, select);

  EXPECT_FALSE(model);
  ASSERT_EQ(manager.operations().size(), 2u);
  EXPECT_EQ(manager.operations()[0].kind, Operation::Kind::kUnpin);
  EXPECT_EQ(manager.operations()[1].kind, Operation::Kind::kPin);
}

TEST(GlicSharingManagerTabPickerModelTest,
     ReentrantManagerDestructionDuringUnpinSkipsPin) {
  auto manager = std::make_unique<FakeGlicSharingManager>();
  GlicSharingManagerTabPickerModel model(*manager);

  manager->set_on_unpin_callback(base::BindOnce(
      [](std::unique_ptr<FakeGlicSharingManager>* m) { m->reset(); },
      &manager));

  const std::vector<tabs::TabHandle> deselect = {tabs::TabHandle(1)};
  const std::vector<tabs::TabHandle> select = {tabs::TabHandle(2)};
  model.ApplySelectionChanges(deselect, select);

  EXPECT_FALSE(manager);
  EXPECT_TRUE(model.GetSelectedTabs().empty());
  EXPECT_EQ(model.GetMaxSelectedTabs(), 0u);
}

TEST(GlicSharingManagerTabPickerModelTest,
     AllMethodsAreSafeNoOpsAfterManagerDestroyed) {
  auto manager = std::make_unique<FakeGlicSharingManager>();
  GlicSharingManagerTabPickerModel model(*manager);
  manager.reset();

  EXPECT_TRUE(model.GetSelectedTabs().empty());
  EXPECT_EQ(model.GetMaxSelectedTabs(), 0u);
  EXPECT_FALSE(model.AddSelectionChangedCallback(base::DoNothing()));
  const std::vector<tabs::TabHandle> handles = {tabs::TabHandle(1)};
  model.ApplySelectionChanges(handles, handles);
}

}  // namespace
}  // namespace glic
