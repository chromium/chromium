// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MEDIA_MEDIA_ENGAGEMENT_PRELOADED_LIST_H_
#define CHROME_BROWSER_MEDIA_MEDIA_ENGAGEMENT_PRELOADED_LIST_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"

namespace base {
class FilePath;
}  // namespace base

namespace url {
class Origin;
}  // namespace url

class MediaEngagementPreloadedList {
 public:
  static MediaEngagementPreloadedList* GetInstance();

  // Reads and parses the preloaded DAFSA data from `path`. Safe to call on any
  // sequence (performs blocking file I/O). Returns `std::nullopt` on failure.
  static std::optional<std::vector<uint8_t>> ParseFromFile(
      const base::FilePath& path);

  MediaEngagementPreloadedList();

  MediaEngagementPreloadedList(const MediaEngagementPreloadedList&) = delete;
  MediaEngagementPreloadedList& operator=(const MediaEngagementPreloadedList&) =
      delete;

  ~MediaEngagementPreloadedList();

  // Load the contents from `path` on the owning sequence.
  bool LoadFromFile(const base::FilePath& path);

  // Replaces the preloaded DAFSA data with `dafsa` on the owning sequence.
  void LoadFromData(std::vector<uint8_t> dafsa);

  // Checks whether |origin| has a high global engagement and is present in the
  // preloaded list.
  bool CheckOriginIsPresent(const url::Origin& origin) const;

  // Check whether we have loaded a list.
  bool loaded() const;

  // Check whether the list we have loaded is empty.
  bool empty() const;

  base::WeakPtr<MediaEngagementPreloadedList> GetWeakPtr();

 protected:
  friend class MediaEngagementPreloadedListTest;

  enum class DafsaResult {
    // The string was not found.
    kNotFound = -1,

    // The string was found.
    kFoundHttpsOnly,

    // The string was found and should allow both HTTP and HTTPS origins.
    kFoundHttpOrHttps,
  };

  // Checks if |input| is present in the preloaded data.
  DafsaResult CheckStringIsPresent(const std::string& input) const;

 private:
  // The preloaded data in dafsa format.
  std::vector<uint8_t> dafsa_ GUARDED_BY_CONTEXT(sequence_checker_);

  // If a list has been successfully loaded.
  bool is_loaded_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<MediaEngagementPreloadedList> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_MEDIA_MEDIA_ENGAGEMENT_PRELOADED_LIST_H_
