// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tells what user data Safari holds on this Mac for Chrome to import: which
// kinds of data, the files and folders which hold them, and whether Chrome
// can read them. Reading and importing the data itself is done elsewhere.

#ifndef CHROME_COMMON_IMPORTER_SAFARI_IMPORTER_UTILS_H_
#define CHROME_COMMON_IMPORTER_SAFARI_IMPORTER_UTILS_H_

#include <stdint.h>

#include <vector>

#include "base/files/file_path.h"

// Does this user account have a Safari Profile and if so, what items
// are supported?
// in: library_dir - ~/Library or a standin for testing purposes.
// out: services_supported - the service supported for import.
// Returns true if we can import the Safari profile.
bool SafariImporterCanImport(const base::FilePath& library_dir,
                             uint16_t* services_supported);

// The kinds of user data which Safari stores in files of its own.
enum class SafariDataType {
  // Bookmarks and the Reading List, which Safari stores in the same file.
  kBookmarksAndReadingList,
  kHistory,
  // The tabs and tab groups which are open on this device.
  kOpenTabs,
  // The tabs which are open on the user's other devices.
  kCloudTabs,
  kCookies,
};

// The folders which hold Safari's user data. macOS doesn't let other apps read
// them, unless the user gives the app access to the folder.
enum class SafariProtectedFolder {
  // ~/Library/Safari
  kSafari,
  // ~/Library/Containers/com.apple.Safari/Data/Library
  // Access to it is only needed to read the cookies which it may hold.
  kContainer,
  // ~/Library/Containers/com.apple.Safari/Data/Library/Safari
  // The part of `kContainer` which holds the tabs. Access to `kContainer` also
  // gives access to it.
  kTabs,
  // ~/Library/Cookies
  kCookies,
};

// Whether a file which holds Safari's user data can be read.
enum class SafariStoreState {
  // The file can be read.
  kReadable,
  // The file can't be read, for instance because macOS denies access to its
  // folder.
  kBlocked,
  // There is no such file.
  kMissing,
};

// Where Safari stores a kind of user data, and whether it can be read.
struct SafariDataStore {
  friend bool operator==(const SafariDataStore&,
                         const SafariDataStore&) = default;

  SafariDataType data_type;
  // The file which holds the data.
  base::FilePath file;
  // The smallest folder to which access is needed to read `file`.
  SafariProtectedFolder folder;
  SafariStoreState state;
};

// Returns the path of `folder`, given the path of ~/Library, or of a standin
// for testing purposes.
base::FilePath GetSafariProtectedFolderPath(const base::FilePath& library_dir,
                                            SafariProtectedFolder folder);

// Returns where Safari stores each kind of user data, with one entry per
// `SafariDataType`, in the order of the enum. `library_dir` is the path of
// ~/Library, or of a standin for testing purposes. Reads the file system, so
// must be called where blocking is allowed.
std::vector<SafariDataStore> GetSafariDataStores(
    const base::FilePath& library_dir);

#endif  // CHROME_COMMON_IMPORTER_SAFARI_IMPORTER_UTILS_H_
