// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/batch_upload_handler.h"

#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/to_string.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/ui/webui/signin/batch_upload/batch_upload.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/data_type.h"
#include "components/sync/service/local_data_description.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using SelectedDataMap =
    std::map<syncer::DataType, std::vector<syncer::LocalDataItemModel::DataId>>;

class MockBatchUploadPage : public batch_upload::mojom::Page {
 public:
  MockBatchUploadPage() = default;
  ~MockBatchUploadPage() override = default;

  mojo::PendingRemote<batch_upload::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // batch_upload::mojom::Page:
  void SendBatchUploadData(
      batch_upload::mojom::BatchUploadDataPtr data) override {
    received_data_ = std::move(data);
    ++send_count_;
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  const batch_upload::mojom::BatchUploadData* received_data() const {
    return received_data_.get();
  }
  int send_count() const { return send_count_; }

 private:
  mojo::Receiver<batch_upload::mojom::Page> receiver_{this};
  batch_upload::mojom::BatchUploadDataPtr received_data_;
  int send_count_ = 0;
};

AccountInfo CreateTestAccountInfo() {
  return AccountInfo::Builder(GaiaId("test_gaia_id"), "test@example.com")
      .Build();
}

std::vector<syncer::LocalDataDescription> CreateTestDescriptions() {
  std::vector<syncer::LocalDataDescription> descriptions;

  syncer::LocalDataDescription contacts;
  contacts.type = syncer::DataType::CONTACT_INFO;
  for (int i = 0; i < 2; ++i) {
    syncer::LocalDataItemModel item;
    item.id = "contact_" + base::ToString(i);
    item.title = "Contact " + base::ToString(i);
    item.subtitle = "Details " + base::ToString(i);
    contacts.local_data_models.push_back(std::move(item));
  }
  descriptions.push_back(std::move(contacts));

  syncer::LocalDataDescription bookmarks;
  bookmarks.type = syncer::DataType::BOOKMARKS;
  syncer::LocalDataItemModel bookmark;
  bookmark.id = std::string("bookmark_0");
  bookmark.title = "Bookmark 0";
  bookmark.subtitle = "Folder";
  bookmarks.local_data_models.push_back(std::move(bookmark));
  descriptions.push_back(std::move(bookmarks));

  return descriptions;
}

class BatchUploadHandlerTest : public testing::Test {
 protected:
  void CreateHandler(
      base::RepeatingCallback<void(int)> update_height_cb = base::DoNothing(),
      base::RepeatingCallback<void(bool)> allow_input_cb = base::DoNothing(),
      BatchUploadSelectedDataTypeItemsCallback completion_cb =
          base::DoNothing()) {
    handler_remote_.reset();
    handler_.reset();
    page_ = std::make_unique<MockBatchUploadPage>();
    handler_ = std::make_unique<BatchUploadHandler>(
        handler_remote_.BindNewPipeAndPassReceiver(), page_->BindAndGetRemote(),
        CreateTestAccountInfo(), &profile_, CreateTestDescriptions(),
        std::move(update_height_cb), std::move(allow_input_cb),
        std::move(completion_cb));
    page_->FlushForTesting();
    ASSERT_TRUE(page_->received_data());
    ASSERT_EQ(1, page_->send_count());
    ASSERT_EQ(2u, page_->received_data()->data_containers.size());
    ASSERT_EQ(2u,
              page_->received_data()->data_containers[0]->data_items.size());
    ASSERT_EQ(1u,
              page_->received_data()->data_containers[1]->data_items.size());
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<MockBatchUploadPage> page_;
  mojo::Remote<batch_upload::mojom::PageHandler> handler_remote_;
  std::unique_ptr<BatchUploadHandler> handler_;
};

TEST_F(BatchUploadHandlerTest, ConstructsAndSendsInitialData) {
  ASSERT_NO_FATAL_FAILURE(CreateHandler());

  EXPECT_EQ("test@example.com", page_->received_data()->account_info->email);
  EXPECT_EQ(2u, page_->received_data()->data_containers[0]->data_items.size());
  EXPECT_EQ(1u, page_->received_data()->data_containers[1]->data_items.size());
}

TEST_F(BatchUploadHandlerTest,
       SaveToAccountValidIdsMapsBackAndIgnoresFollowUps) {
  base::MockCallback<base::RepeatingCallback<void(int)>> height_cb;
  base::MockCallback<base::RepeatingCallback<void(bool)>> allow_input_cb;
  base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
  ASSERT_NO_FATAL_FAILURE(CreateHandler(height_cb.Get(), allow_input_cb.Get(),
                                        completion_cb.Get()));

  const int32_t second_contact_id =
      page_->received_data()->data_containers[0]->data_items[1]->id;
  const int32_t bookmark_id =
      page_->received_data()->data_containers[1]->data_items[0]->id;

  SelectedDataMap expected = {
      {syncer::DataType::CONTACT_INFO,
       {syncer::LocalDataItemModel::DataId(std::string("contact_1"))}},
      {syncer::DataType::BOOKMARKS,
       {syncer::LocalDataItemModel::DataId(std::string("bookmark_0"))}},
  };
  EXPECT_CALL(allow_input_cb, Run(true)).Times(1);
  EXPECT_CALL(completion_cb, Run(expected)).Times(1);
  EXPECT_CALL(height_cb, Run(testing::_)).Times(0);

  handler_remote_->SaveToAccount({{second_contact_id}, {bookmark_id}});
  // Follow-up calls after completion must be ignored without invoking the
  // completion callback again or reporting a bad message.
  handler_remote_->SaveToAccount({{second_contact_id}, {bookmark_id}});
  handler_remote_->Close();
  handler_remote_->UpdateViewHeight(250u);
  handler_remote_.FlushForTesting();
}

TEST_F(BatchUploadHandlerTest, SaveToAccountAllowsPartialSectionSelections) {
  base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
  ASSERT_NO_FATAL_FAILURE(
      CreateHandler(base::DoNothing(), base::DoNothing(), completion_cb.Get()));

  const int32_t bookmark_id =
      page_->received_data()->data_containers[1]->data_items[0]->id;

  SelectedDataMap expected = {
      {syncer::DataType::CONTACT_INFO, {}},
      {syncer::DataType::BOOKMARKS,
       {syncer::LocalDataItemModel::DataId(std::string("bookmark_0"))}},
  };
  EXPECT_CALL(completion_cb, Run(expected)).Times(1);

  handler_remote_->SaveToAccount({{}, {bookmark_id}});
  handler_remote_.FlushForTesting();
}

TEST_F(BatchUploadHandlerTest, CloseInvokesCompletionOnceAndIgnoresFollowUps) {
  base::MockCallback<base::RepeatingCallback<void(int)>> height_cb;
  base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
  ASSERT_NO_FATAL_FAILURE(
      CreateHandler(height_cb.Get(), base::DoNothing(), completion_cb.Get()));

  EXPECT_CALL(completion_cb, Run(SelectedDataMap())).Times(1);
  EXPECT_CALL(height_cb, Run(testing::_)).Times(0);

  handler_remote_->Close();
  handler_remote_->Close();
  handler_remote_->SaveToAccount({{}, {}});
  handler_remote_->UpdateViewHeight(300u);
  handler_remote_.FlushForTesting();
}

TEST_F(BatchUploadHandlerTest, CloseAndSaveCanSynchronouslyDestroyHandler) {
  // Synchronous destruction from Close().
  {
    bool invoked = false;
    ASSERT_NO_FATAL_FAILURE(
        CreateHandler(base::DoNothing(), base::DoNothing(),
                      base::BindOnce(
                          [](std::unique_ptr<BatchUploadHandler>* handler_slot,
                             bool* was_invoked, const SelectedDataMap& items) {
                            *was_invoked = true;
                            EXPECT_TRUE(items.empty());
                            handler_slot->reset();
                          },
                          &handler_, &invoked)));

    handler_remote_->Close();
    handler_remote_.FlushForTesting();
    EXPECT_TRUE(invoked);
    EXPECT_EQ(nullptr, handler_);
  }

  // Synchronous destruction from SaveToAccount().
  {
    bool invoked = false;
    ASSERT_NO_FATAL_FAILURE(
        CreateHandler(base::DoNothing(), base::DoNothing(),
                      base::BindOnce(
                          [](std::unique_ptr<BatchUploadHandler>* handler_slot,
                             bool* was_invoked, const SelectedDataMap& items) {
                            *was_invoked = true;
                            EXPECT_EQ(2u, items.size());
                            handler_slot->reset();
                          },
                          &handler_, &invoked)));

    const int32_t contact_id =
        page_->received_data()->data_containers[0]->data_items[0]->id;
    handler_remote_->SaveToAccount({{contact_id}, {}});
    handler_remote_.FlushForTesting();
    EXPECT_TRUE(invoked);
    EXPECT_EQ(nullptr, handler_);
  }
}

TEST_F(BatchUploadHandlerTest, SaveToAccountInvalidInputsReportBadMessage) {
  // Mismatched section count (empty).
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }

  // Mismatched section count (too few).
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({{}});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }

  // All sections empty (no items selected).
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({{}, {}});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }

  // Too many item IDs in a section.
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    const int32_t bookmark_id =
        page_->received_data()->data_containers[1]->data_items[0]->id;
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({{}, {bookmark_id, bookmark_id + 1}});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }

  // Duplicate item ID within a section (count <= section size).
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    const int32_t contact_id =
        page_->received_data()->data_containers[0]->data_items[0]->id;
    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({{contact_id, contact_id}, {}});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }

  // Unknown item ID.
  {
    base::MockCallback<BatchUploadSelectedDataTypeItemsCallback> completion_cb;
    EXPECT_CALL(completion_cb, Run(testing::_)).Times(0);
    ASSERT_NO_FATAL_FAILURE(CreateHandler(base::DoNothing(), base::DoNothing(),
                                          completion_cb.Get()));

    mojo::test::BadMessageObserver bad_message_observer;
    handler_remote_->SaveToAccount({{999}, {}});
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  }
}

TEST_F(BatchUploadHandlerTest, UpdateViewHeightSaturatesLargeValues) {
  base::MockCallback<base::RepeatingCallback<void(int)>> height_cb;
  ASSERT_NO_FATAL_FAILURE(
      CreateHandler(height_cb.Get(), base::DoNothing(), base::DoNothing()));

  EXPECT_CALL(height_cb, Run(320)).Times(1);
  EXPECT_CALL(height_cb, Run(std::numeric_limits<int>::max())).Times(1);

  handler_remote_->UpdateViewHeight(320u);
  handler_remote_->UpdateViewHeight(std::numeric_limits<uint32_t>::max());
  handler_remote_.FlushForTesting();
}

}  // namespace
