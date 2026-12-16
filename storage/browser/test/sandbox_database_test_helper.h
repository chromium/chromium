// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef STORAGE_BROWSER_TEST_SANDBOX_DATABASE_TEST_HELPER_H_
#define STORAGE_BROWSER_TEST_SANDBOX_DATABASE_TEST_HELPER_H_

#include <stddef.h>

#include <string>

#include "third_party/leveldatabase/src/db/filename.h"
#include "third_party/leveldatabase/src/include/leveldb/env.h"

namespace base {
class FilePath;
}

namespace storage {

void CorruptDatabase(const base::FilePath& db_path,
                     leveldb::FileType type,
                     ptrdiff_t offset,
                     size_t size);

void DeleteDatabaseFile(const base::FilePath& db_path,
                        leveldb::FileType type);

// While `fail_opens` is set, fails to lock databases and to open files for
// reading, as if the process had run out of file descriptors.
class TooManyOpenFilesEnv : public leveldb::EnvWrapper {
 public:
  TooManyOpenFilesEnv();
  ~TooManyOpenFilesEnv() override;

  void set_fail_opens(bool fail_opens) { fail_opens_ = fail_opens; }

  // leveldb::EnvWrapper:
  leveldb::Status NewSequentialFile(const std::string& fname,
                                    leveldb::SequentialFile** result) override;
  leveldb::Status LockFile(const std::string& fname,
                           leveldb::FileLock** lock) override;

 private:
  bool fail_opens_ = false;
};

}  // namespace storage

#endif  // STORAGE_BROWSER_TEST_SANDBOX_DATABASE_TEST_HELPER_H_
