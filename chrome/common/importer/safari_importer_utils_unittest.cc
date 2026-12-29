// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/importer/safari_importer_utils.h"

#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using testing::ElementsAre;

class SafariDataStoresTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  void TearDown() override {
    // Let the temporary directory be deleted.
    for (const base::FilePath& path : inaccessible_paths_) {
      EXPECT_TRUE(
          base::SetPosixFilePermissions(path, base::FILE_PERMISSION_USER_MASK));
    }
  }

  // The standin for ~/Library.
  const base::FilePath& library_dir() const { return temp_dir_.GetPath(); }

  base::FilePath FolderPath(SafariProtectedFolder folder) const {
    return GetSafariProtectedFolderPath(library_dir(), folder);
  }

  // The files where Safari stores its data.
  base::FilePath BookmarksFile() const {
    return FolderPath(SafariProtectedFolder::kSafari).Append("Bookmarks.plist");
  }
  base::FilePath HistoryFile() const {
    return FolderPath(SafariProtectedFolder::kSafari).Append("History.db");
  }
  base::FilePath OpenTabsFile() const {
    return FolderPath(SafariProtectedFolder::kTabs).Append("SafariTabs.db");
  }
  base::FilePath CloudTabsFile() const {
    return FolderPath(SafariProtectedFolder::kTabs).Append("CloudTabs.db");
  }
  base::FilePath ContainerCookiesFile() const {
    return FolderPath(SafariProtectedFolder::kContainer)
        .Append("Cookies")
        .Append("Cookies.binarycookies");
  }
  base::FilePath LibraryCookiesFile() const {
    return FolderPath(SafariProtectedFolder::kCookies)
        .Append("Cookies.binarycookies");
  }

  // Creates the file at `path`, and the folders which hold it.
  void CreateFile(const base::FilePath& path) {
    ASSERT_TRUE(base::CreateDirectory(path.DirName()));
    ASSERT_TRUE(base::WriteFile(path, "data"));
  }

  // Makes the file or folder at `path` inaccessible, as if macOS denied access
  // to it.
  void DenyAccess(const base::FilePath& path) {
    ASSERT_TRUE(base::SetPosixFilePermissions(path, 0));
    inaccessible_paths_.push_back(path);
  }

  // Returns the store of `data_type`.
  SafariDataStore GetStore(SafariDataType data_type) {
    for (const SafariDataStore& store : GetSafariDataStores(library_dir())) {
      if (store.data_type == data_type) {
        return store;
      }
    }
    ADD_FAILURE() << "No store for the data type.";
    return SafariDataStore();
  }

  base::ScopedTempDir temp_dir_;
  std::vector<base::FilePath> inaccessible_paths_;
};

TEST_F(SafariDataStoresTest, ProtectedFolderPaths) {
  const base::FilePath library_dir(FILE_PATH_LITERAL("/Users/user/Library"));

  EXPECT_EQ(
      GetSafariProtectedFolderPath(library_dir, SafariProtectedFolder::kSafari),
      base::FilePath(FILE_PATH_LITERAL("/Users/user/Library/Safari")));
  EXPECT_EQ(GetSafariProtectedFolderPath(library_dir,
                                         SafariProtectedFolder::kContainer),
            base::FilePath(FILE_PATH_LITERAL(
                "/Users/user/Library/Containers/com.apple.Safari/Data/"
                "Library")));
  EXPECT_EQ(
      GetSafariProtectedFolderPath(library_dir, SafariProtectedFolder::kTabs),
      base::FilePath(FILE_PATH_LITERAL(
          "/Users/user/Library/Containers/com.apple.Safari/Data/"
          "Library/Safari")));
  EXPECT_EQ(GetSafariProtectedFolderPath(library_dir,
                                         SafariProtectedFolder::kCookies),
            base::FilePath(FILE_PATH_LITERAL("/Users/user/Library/Cookies")));
}

// Tests that every kind of data is reported, with its file and folder, when
// Safari has stored nothing.
TEST_F(SafariDataStoresTest, NothingStored) {
  EXPECT_THAT(
      GetSafariDataStores(library_dir()),
      ElementsAre(
          SafariDataStore{SafariDataType::kBookmarksAndReadingList,
                          BookmarksFile(), SafariProtectedFolder::kSafari,
                          SafariStoreState::kMissing},
          SafariDataStore{SafariDataType::kHistory, HistoryFile(),
                          SafariProtectedFolder::kSafari,
                          SafariStoreState::kMissing},
          SafariDataStore{SafariDataType::kOpenTabs, OpenTabsFile(),
                          SafariProtectedFolder::kTabs,
                          SafariStoreState::kMissing},
          SafariDataStore{SafariDataType::kCloudTabs, CloudTabsFile(),
                          SafariProtectedFolder::kTabs,
                          SafariStoreState::kMissing},
          SafariDataStore{SafariDataType::kCookies, ContainerCookiesFile(),
                          SafariProtectedFolder::kContainer,
                          SafariStoreState::kMissing}));
}

TEST_F(SafariDataStoresTest, ReadableStores) {
  CreateFile(BookmarksFile());
  CreateFile(HistoryFile());
  CreateFile(OpenTabsFile());
  CreateFile(CloudTabsFile());
  CreateFile(ContainerCookiesFile());

  EXPECT_THAT(
      GetSafariDataStores(library_dir()),
      ElementsAre(
          SafariDataStore{SafariDataType::kBookmarksAndReadingList,
                          BookmarksFile(), SafariProtectedFolder::kSafari,
                          SafariStoreState::kReadable},
          SafariDataStore{SafariDataType::kHistory, HistoryFile(),
                          SafariProtectedFolder::kSafari,
                          SafariStoreState::kReadable},
          SafariDataStore{SafariDataType::kOpenTabs, OpenTabsFile(),
                          SafariProtectedFolder::kTabs,
                          SafariStoreState::kReadable},
          SafariDataStore{SafariDataType::kCloudTabs, CloudTabsFile(),
                          SafariProtectedFolder::kTabs,
                          SafariStoreState::kReadable},
          SafariDataStore{SafariDataType::kCookies, ContainerCookiesFile(),
                          SafariProtectedFolder::kContainer,
                          SafariStoreState::kReadable}));
}

// Tests that a file is blocked, rather than missing, when it exists but can't
// be opened.
TEST_F(SafariDataStoresTest, BlockedFile) {
  CreateFile(BookmarksFile());
  CreateFile(HistoryFile());
  DenyAccess(HistoryFile());

  EXPECT_EQ(GetStore(SafariDataType::kBookmarksAndReadingList).state,
            SafariStoreState::kReadable);
  EXPECT_EQ(GetStore(SafariDataType::kHistory).state,
            SafariStoreState::kBlocked);
}

// Tests that the files of a folder are blocked, rather than missing, when the
// folder can't be accessed.
TEST_F(SafariDataStoresTest, BlockedFolder) {
  CreateFile(BookmarksFile());
  CreateFile(OpenTabsFile());
  DenyAccess(FolderPath(SafariProtectedFolder::kSafari));

  EXPECT_EQ(GetStore(SafariDataType::kBookmarksAndReadingList).state,
            SafariStoreState::kBlocked);
  // Whether the file exists can't be told.
  EXPECT_EQ(GetStore(SafariDataType::kHistory).state,
            SafariStoreState::kBlocked);
  EXPECT_EQ(GetStore(SafariDataType::kOpenTabs).state,
            SafariStoreState::kReadable);
}

// Tests that tabs only depend on the folder which holds them, and not on the
// rest of the container.
TEST_F(SafariDataStoresTest, BlockedTabsFolder) {
  CreateFile(OpenTabsFile());
  CreateFile(CloudTabsFile());
  CreateFile(ContainerCookiesFile());
  DenyAccess(FolderPath(SafariProtectedFolder::kTabs));

  EXPECT_EQ(GetStore(SafariDataType::kOpenTabs),
            (SafariDataStore{SafariDataType::kOpenTabs, OpenTabsFile(),
                             SafariProtectedFolder::kTabs,
                             SafariStoreState::kBlocked}));
  EXPECT_EQ(GetStore(SafariDataType::kCloudTabs),
            (SafariDataStore{SafariDataType::kCloudTabs, CloudTabsFile(),
                             SafariProtectedFolder::kTabs,
                             SafariStoreState::kBlocked}));
  EXPECT_EQ(GetStore(SafariDataType::kCookies).state,
            SafariStoreState::kReadable);
}

// Tests the layout in which the container of Safari holds a link to the folder
// which holds the cookies.
TEST_F(SafariDataStoresTest, CookiesInLibraryWithLinkInContainer) {
  CreateFile(LibraryCookiesFile());
  ASSERT_TRUE(
      base::CreateDirectory(FolderPath(SafariProtectedFolder::kContainer)));
  ASSERT_TRUE(base::CreateSymbolicLink(
      FolderPath(SafariProtectedFolder::kCookies),
      FolderPath(SafariProtectedFolder::kContainer).Append("Cookies")));

  // The cookies could be read through the link, but access to the container
  // doesn't give access to the folder which the link leads to.
  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, LibraryCookiesFile(),
                             SafariProtectedFolder::kCookies,
                             SafariStoreState::kReadable}));
}

TEST_F(SafariDataStoresTest, BlockedCookiesInLibraryWithLinkInContainer) {
  CreateFile(LibraryCookiesFile());
  ASSERT_TRUE(
      base::CreateDirectory(FolderPath(SafariProtectedFolder::kContainer)));
  ASSERT_TRUE(base::CreateSymbolicLink(
      FolderPath(SafariProtectedFolder::kCookies),
      FolderPath(SafariProtectedFolder::kContainer).Append("Cookies")));
  DenyAccess(FolderPath(SafariProtectedFolder::kCookies));

  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, LibraryCookiesFile(),
                             SafariProtectedFolder::kCookies,
                             SafariStoreState::kBlocked}));
}

// Tests that the cookies are found in ~/Library/Cookies when the container of
// Safari holds neither cookies nor a link.
TEST_F(SafariDataStoresTest, CookiesInLibraryWithoutLink) {
  CreateFile(LibraryCookiesFile());

  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, LibraryCookiesFile(),
                             SafariProtectedFolder::kCookies,
                             SafariStoreState::kReadable}));
}

// Tests that the folder which holds the cookies is found before Chrome has
// access to them, so that access to the other one is not asked for.
TEST_F(SafariDataStoresTest, BlockedCookiesInLibraryWithoutLink) {
  CreateFile(LibraryCookiesFile());
  DenyAccess(LibraryCookiesFile());

  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, LibraryCookiesFile(),
                             SafariProtectedFolder::kCookies,
                             SafariStoreState::kBlocked}));
}

TEST_F(SafariDataStoresTest, BlockedCookiesInContainer) {
  CreateFile(ContainerCookiesFile());
  DenyAccess(ContainerCookiesFile());

  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, ContainerCookiesFile(),
                             SafariProtectedFolder::kContainer,
                             SafariStoreState::kBlocked}));
}

// Tests that the cookies of the container are preferred when both folders hold
// cookies and the container doesn't link to the other one.
TEST_F(SafariDataStoresTest, CookiesInContainerAndLibrary) {
  CreateFile(ContainerCookiesFile());
  CreateFile(LibraryCookiesFile());

  EXPECT_EQ(GetStore(SafariDataType::kCookies),
            (SafariDataStore{SafariDataType::kCookies, ContainerCookiesFile(),
                             SafariProtectedFolder::kContainer,
                             SafariStoreState::kReadable}));
}

}  // namespace
