// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/common/importer/safari_importer_utils.h"

#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/notreached.h"
#include "components/user_data_importer/common/importer_data_types.h"

namespace {

// Returns whether the file at `path` can be read. The file is opened, since
// the access checks which don't open it are not reliable for the folders that
// macOS protects.
SafariStoreState GetStoreState(const base::FilePath& path) {
  // macOS lets apps see whether a file exists in the folders that it protects.
  // Check this first, as opening a file which doesn't exist could be denied
  // like opening one which does. The user would then be asked for access to a
  // folder which doesn't hold the data.
  base::stat_wrapper_t info;
  if (base::File::Stat(path, &info) != 0) {
    const base::File::Error error = base::File::GetLastFileError();
    if (error == base::File::FILE_ERROR_NOT_FOUND ||
        error == base::File::FILE_ERROR_NOT_A_DIRECTORY) {
      return SafariStoreState::kMissing;
    }
  }

  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (file.IsValid()) {
    return SafariStoreState::kReadable;
  }
  switch (file.error_details()) {
    case base::File::FILE_ERROR_NOT_FOUND:
    case base::File::FILE_ERROR_NOT_A_DIRECTORY:
      return SafariStoreState::kMissing;
    default:
      return SafariStoreState::kBlocked;
  }
}

// Returns where Safari stores its cookies. Depending on the system, the
// cookies are either in the container of Safari, or in ~/Library/Cookies. In
// the latter case, the container holds a link to that folder.
SafariDataStore GetCookieStore(const base::FilePath& library_dir) {
  const base::FilePath container_cookies_dir =
      GetSafariProtectedFolderPath(library_dir,
                                   SafariProtectedFolder::kContainer)
          .Append("Cookies");
  const base::FilePath container_file =
      container_cookies_dir.Append("Cookies.binarycookies");
  const base::FilePath library_file =
      GetSafariProtectedFolderPath(library_dir, SafariProtectedFolder::kCookies)
          .Append("Cookies.binarycookies");

  // Access to the container doesn't give access to the folder which it links
  // to.
  if (base::IsLink(container_cookies_dir)) {
    return {SafariDataType::kCookies, library_file,
            SafariProtectedFolder::kCookies, GetStoreState(library_file)};
  }

  const SafariStoreState container_state = GetStoreState(container_file);
  if (container_state != SafariStoreState::kMissing) {
    return {SafariDataType::kCookies, container_file,
            SafariProtectedFolder::kContainer, container_state};
  }

  const SafariStoreState library_state = GetStoreState(library_file);
  if (library_state != SafariStoreState::kMissing) {
    return {SafariDataType::kCookies, library_file,
            SafariProtectedFolder::kCookies, library_state};
  }

  return {SafariDataType::kCookies, container_file,
          SafariProtectedFolder::kContainer, SafariStoreState::kMissing};
}

}  // namespace

bool SafariImporterCanImport(const base::FilePath& library_dir,
                             uint16_t* services_supported) {
  DCHECK(services_supported);
  *services_supported = user_data_importer::NONE;

  // Only support the importing of bookmarks from Safari, if there is access to
  // the bookmarks storage file.

  // As for history import, this code used to support that, dependent on the
  // existence of the "History.plist" file. Long before macOS 10.10, Safari
  // switched to a database for the history file, and no one noticed that the
  // history importing broke. Given the file access restrictions in macOS 10.14
  // (https://crbug.com/40579636) it's probably not worth fixing it, and so it
  // was removed.

  base::FilePath safari_dir = library_dir.Append("Safari");
  base::FilePath bookmarks_path = safari_dir.Append("Bookmarks.plist");

  if (base::PathIsReadable(bookmarks_path))
    *services_supported |= user_data_importer::FAVORITES;

  return *services_supported != user_data_importer::NONE;
}

base::FilePath GetSafariProtectedFolderPath(const base::FilePath& library_dir,
                                            SafariProtectedFolder folder) {
  switch (folder) {
    case SafariProtectedFolder::kSafari:
      return library_dir.Append("Safari");
    case SafariProtectedFolder::kContainer:
      return library_dir.Append("Containers")
          .Append("com.apple.Safari")
          .Append("Data")
          .Append("Library");
    case SafariProtectedFolder::kTabs:
      // Safari keeps its tabs in a folder of its container which is also named
      // "Safari".
      return GetSafariProtectedFolderPath(library_dir,
                                          SafariProtectedFolder::kContainer)
          .Append("Safari");
    case SafariProtectedFolder::kCookies:
      return library_dir.Append("Cookies");
  }
  NOTREACHED();
}

std::vector<SafariDataStore> GetSafariDataStores(
    const base::FilePath& library_dir) {
  const base::FilePath safari_dir =
      GetSafariProtectedFolderPath(library_dir, SafariProtectedFolder::kSafari);
  const base::FilePath tabs_dir =
      GetSafariProtectedFolderPath(library_dir, SafariProtectedFolder::kTabs);

  const base::FilePath bookmarks_file = safari_dir.Append("Bookmarks.plist");
  const base::FilePath history_file = safari_dir.Append("History.db");
  const base::FilePath open_tabs_file = tabs_dir.Append("SafariTabs.db");
  const base::FilePath cloud_tabs_file = tabs_dir.Append("CloudTabs.db");

  return {
      {SafariDataType::kBookmarksAndReadingList, bookmarks_file,
       SafariProtectedFolder::kSafari, GetStoreState(bookmarks_file)},
      {SafariDataType::kHistory, history_file, SafariProtectedFolder::kSafari,
       GetStoreState(history_file)},
      {SafariDataType::kOpenTabs, open_tabs_file, SafariProtectedFolder::kTabs,
       GetStoreState(open_tabs_file)},
      {SafariDataType::kCloudTabs, cloud_tabs_file,
       SafariProtectedFolder::kTabs, GetStoreState(cloud_tabs_file)},
      GetCookieStore(library_dir),
  };
}
