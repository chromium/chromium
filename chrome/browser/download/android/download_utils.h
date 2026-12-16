// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DOWNLOAD_ANDROID_DOWNLOAD_UTILS_H_
#define CHROME_BROWSER_DOWNLOAD_ANDROID_DOWNLOAD_UTILS_H_

#include <string>

#include "base/files/file_path.h"
#include "chrome/browser/download/android/download_open_source.h"

namespace download {
class DownloadItem;
}

class GURL;

// Native side of DownloadUtils.java.
class DownloadUtils {
 public:
  static base::FilePath GetUriStringForPath(const base::FilePath& file_path);
  static int GetAutoResumptionSizeLimit();
  static void OpenDownload(download::DownloadItem* item,
                           DownloadOpenSource open_source);
  static std::string RemapGenericMimeType(const std::string& mime_type,
                                          const GURL& url,
                                          const std::string& file_name);
  // Returns whether `mime_type` is consistent with `path`'s extension for
  // Android auto-open checks. Allows empty and generic MIME types, rejects
  // malformed, wildcard, or non-generic non-standard top-level MIME types and
  // missing/trailing-dot extensions, and rejects known MIME types paired with
  // an unknown or mismatched extension.
  static bool IsMimeTypeConsistentWithExtension(const base::FilePath& path,
                                                const std::string& mime_type);
  static bool ShouldAutoOpenDownload(download::DownloadItem* item);
  static bool IsDownloadUserInitiated(download::DownloadItem* download);
};

#endif  // CHROME_BROWSER_DOWNLOAD_ANDROID_DOWNLOAD_UTILS_H_
