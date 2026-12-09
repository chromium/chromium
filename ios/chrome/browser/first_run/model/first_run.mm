// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/model/first_run.h"

#import <string_view>
#import <utility>

#import "base/files/file.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/no_destructor.h"
#import "base/path_service.h"
#import "base/synchronization/lock.h"
#import "base/thread_annotations.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/startup_metric_utils/browser/startup_metric_utils.h"
#import "ios/chrome/browser/shared/model/paths/paths.h"

namespace {

// The absence of kSentinelFile file will tell us it is a first run.
const base::FilePath::CharType kSentinelFile[] = FILE_PATH_LITERAL("First Run");

// RLZ ping delay pref name.
const char kPingDelayPrefName[] = "distribution.ping_delay";

// Thread-safe storage for the cached First Run sentinel file info.
// `CreateSentinel()` and `LoadSentinelInfo()` may run on a ThreadPool worker
// while `GetSentinelInfo()` runs on the UI thread.
//
// A `base::Lock` is used intentionally here instead of keeping the cache
// sequence-bound on the UI thread: this is a `base::NoDestructor` cache of a
// single value (no teardown ordering concerns), the lock is uncontended during
// startup and read only a few times per session, and keeping synchronization
// internal avoids changing `CreateSentinel()`'s synchronous API across tests.
class SentinelInfoStorage {
 public:
  std::optional<base::File::Info> Get() const {
    base::AutoLock lock(lock_);
    return info_;
  }

  bool HasValue() const {
    base::AutoLock lock(lock_);
    return info_.has_value();
  }

  void Set(std::optional<base::File::Info> info) {
    base::AutoLock lock(lock_);
    info_ = std::move(info);
  }

 private:
  mutable base::Lock lock_;
  std::optional<base::File::Info> info_ GUARDED_BY(lock_);
};

SentinelInfoStorage& GetSentinelInfoStorage() {
  static base::NoDestructor<SentinelInfoStorage> instance;
  return *instance;
}

}  // namespace

FirstRun::FirstRunState FirstRun::first_run_ = FIRST_RUN_UNKNOWN;

// static
bool FirstRun::GetFirstRunSentinelFilePath(base::FilePath* path) {
  base::FilePath first_run_sentinel;
  if (!base::PathService::Get(ios::DIR_USER_DATA, &first_run_sentinel)) {
    DUMP_WILL_BE_NOTREACHED();
    return false;
  }
  *path = first_run_sentinel.Append(kSentinelFile);
  return true;
}

// static
bool FirstRun::IsChromeFirstRun() {
  if (first_run_ != FIRST_RUN_UNKNOWN) {
    return first_run_ == FIRST_RUN_TRUE;
  }

  base::FilePath first_run_sentinel;
  if (!GetFirstRunSentinelFilePath(&first_run_sentinel) ||
      base::PathExists(first_run_sentinel)) {
    LoadSentinelInfo();
    first_run_ = FIRST_RUN_FALSE;
    return false;
  }
  first_run_ = FIRST_RUN_TRUE;
  return true;
}

// static
std::optional<base::File::Info> FirstRun::GetSentinelInfo() {
  return GetSentinelInfoStorage().Get();
}

// static
bool FirstRun::RemoveSentinel() {
  base::FilePath first_run_sentinel;
  if (!GetFirstRunSentinelFilePath(&first_run_sentinel)) {
    return false;
  }
  return base::DeleteFile(first_run_sentinel);
}

// static
startup_metric_utils::FirstRunSentinelCreationResult FirstRun::CreateSentinel(
    base::File::Error* error) {
  base::FilePath first_run_sentinel;
  if (!GetFirstRunSentinelFilePath(&first_run_sentinel)) {
    return startup_metric_utils::FirstRunSentinelCreationResult::
        kFailedToGetPath;
  }
  if (base::PathExists(first_run_sentinel)) {
    return startup_metric_utils::FirstRunSentinelCreationResult::
        kFilePathExists;
  }
  GetSentinelInfoStorage().Set(std::nullopt);
  bool success = base::WriteFile(first_run_sentinel, std::string_view());
  if (error) {
    *error = base::File::GetLastFileError();
  }

  if (success) {
    LoadSentinelInfo();
  }
  return success
             ? startup_metric_utils::FirstRunSentinelCreationResult::kSuccess
             : startup_metric_utils::FirstRunSentinelCreationResult::
                   kFileSystemError;
}

// static
void FirstRun::LoadSentinelInfo() {
  SentinelInfoStorage& storage = GetSentinelInfoStorage();
  if (storage.HasValue()) {
    return;
  }
  // Keep file I/O outside the lock. If two threads race here, both read and
  // store the same sentinel file info.
  base::FilePath first_run_sentinel;
  base::File::Info sentinel_info;
  if (GetFirstRunSentinelFilePath(&first_run_sentinel) &&
      base::PathExists(first_run_sentinel) &&
      base::GetFileInfo(first_run_sentinel, &sentinel_info)) {
    storage.Set(sentinel_info);
  }
}

// static
const char* FirstRun::GetPingDelayPrefName() {
  return kPingDelayPrefName;
}

// static
void FirstRun::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterIntegerPref(GetPingDelayPrefName(), 0);
}

// static
void FirstRun::ClearStateForTesting() {
  GetSentinelInfoStorage().Set(std::nullopt);
  first_run_ = FIRST_RUN_UNKNOWN;
}
