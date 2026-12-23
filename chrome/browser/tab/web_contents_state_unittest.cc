// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/web_contents_state.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "base/pickle.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

base::Pickle BuildTestStatePickle(
    bool is_off_the_record,
    int current_entry_index,
    const std::vector<std::pair<std::string, std::u16string>>& entries) {
  base::Pickle pickle;
  pickle.WriteBool(is_off_the_record);
  pickle.WriteInt(static_cast<int>(entries.size()));
  pickle.WriteInt(current_entry_index);
  for (size_t i = 0; i < entries.size(); ++i) {
    base::Pickle entry_pickle;
    entry_pickle.WriteInt(static_cast<int>(i));
    entry_pickle.WriteString(entries[i].first);
    entry_pickle.WriteString16(entries[i].second);
    pickle.WriteData(entry_pickle.AsBytes());
  }
  return pickle;
}

TEST(WebContentsStateTest, ExtractMetadataSingleEntry) {
  base::Pickle pickle = BuildTestStatePickle(
      /*is_off_the_record=*/false, /*current_entry_index=*/0,
      {{"https://example.com/", u"Example"}});

  bool is_off_the_record = true;
  int entry_count = 0;
  std::u16string title;
  std::string virtual_url;
  ASSERT_TRUE(WebContentsState::ExtractMetadata(
      pickle.AsBytes(), WebContentsState::kCurrentVersion, &is_off_the_record,
      &entry_count, &title, &virtual_url));
  EXPECT_FALSE(is_off_the_record);
  EXPECT_EQ(1, entry_count);
  EXPECT_EQ(u"Example", title);
  EXPECT_EQ("https://example.com/", virtual_url);
}

TEST(WebContentsStateTest, ExtractMetadataMultiEntryReportsEntryCount) {
  base::Pickle pickle = BuildTestStatePickle(
      /*is_off_the_record=*/true, /*current_entry_index=*/1,
      {{"https://example.com/", u"Example"},
       {"chrome-native://newtab/", u"New Tab"}});

  bool is_off_the_record = false;
  int entry_count = 0;
  std::u16string title;
  std::string virtual_url;
  ASSERT_TRUE(WebContentsState::ExtractMetadata(
      pickle.AsBytes(), WebContentsState::kCurrentVersion, &is_off_the_record,
      &entry_count, &title, &virtual_url));
  EXPECT_TRUE(is_off_the_record);
  EXPECT_EQ(2, entry_count);
  EXPECT_EQ(u"New Tab", title);
  EXPECT_EQ("chrome-native://newtab/", virtual_url);
}

TEST(WebContentsStateTest, ExtractMetadataInvalidBoundsReturnsFalse) {
  base::Pickle pickle = BuildTestStatePickle(
      /*is_off_the_record=*/true, /*current_entry_index=*/2,
      {{"https://example.com/", u"Example"}});

  bool is_off_the_record = false;
  int entry_count = -1;
  std::u16string title = u"untouched";
  std::string virtual_url = "untouched";
  EXPECT_FALSE(WebContentsState::ExtractMetadata(
      pickle.AsBytes(), WebContentsState::kCurrentVersion, &is_off_the_record,
      &entry_count, &title, &virtual_url));
  EXPECT_FALSE(is_off_the_record);
  EXPECT_EQ(-1, entry_count);
  EXPECT_EQ(u"untouched", title);
  EXPECT_EQ("untouched", virtual_url);
}

TEST(WebContentsStateTest, ExtractMetadataUnsupportedVersionReturnsFalse) {
  base::Pickle pickle = BuildTestStatePickle(
      /*is_off_the_record=*/false, /*current_entry_index=*/0,
      {{"https://example.com/", u"Example"}});

  bool is_off_the_record = false;
  int entry_count = 0;
  std::u16string title;
  std::string virtual_url;
  EXPECT_FALSE(WebContentsState::ExtractMetadata(
      pickle.AsBytes(), WebContentsState::kCurrentVersion + 1,
      &is_off_the_record, &entry_count, &title, &virtual_url));
}

}  // namespace
