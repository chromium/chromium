// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/download_extension_actor_data.h"

#include <optional>

#include "components/download/public/common/mock_download_item.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_connectors {
namespace {

using ::testing::NiceMock;

TEST(DownloadExtensionActorDataTest, NoActorByDefault) {
  NiceMock<download::MockDownloadItem> item;
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(&item));
  EXPECT_EQ(std::nullopt, DownloadExtensionActorData::Get(nullptr));
}

TEST(DownloadExtensionActorDataTest, AttachedActorIsReturned) {
  NiceMock<download::MockDownloadItem> item;
  DownloadExtensionActorData::CreateAndAttachToItem(&item, "extension_alpha");
  EXPECT_EQ("extension_alpha", DownloadExtensionActorData::Get(&item));
}

TEST(DownloadExtensionActorDataTest, AttachingAgainReplacesActor) {
  NiceMock<download::MockDownloadItem> item;
  DownloadExtensionActorData::CreateAndAttachToItem(&item, "extension_alpha");
  DownloadExtensionActorData::CreateAndAttachToItem(&item, "extension_beta");
  EXPECT_EQ("extension_beta", DownloadExtensionActorData::Get(&item));
}

}  // namespace
}  // namespace enterprise_connectors
