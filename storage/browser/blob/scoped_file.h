// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef STORAGE_BROWSER_BLOB_SCOPED_FILE_H_
#define STORAGE_BROWSER_BLOB_SCOPED_FILE_H_

#include <vector>

#include "base/component_export.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"

namespace base {
class TaskRunner;
}

namespace storage {

// A scoped reference for a FilePath that schedules the file to be deleted and
// optionally notifies a consumer when it is going to be scoped out.
// Consumers can pass the ownership of a ScopedFile via std::move().
//
// TODO(kinuko): Probably this can be moved under base or somewhere more
// common place.
class COMPONENT_EXPORT(STORAGE_BROWSER) ScopedFile {
 public:
  using ScopeOutCallback = base::OnceCallback<void(const base::FilePath&)>;

  ScopedFile();

  // |file_task_runner| is used to schedule file deletion.
  ScopedFile(const base::FilePath& path,
             scoped_refptr<base::TaskRunner> file_task_runner);

  ScopedFile(ScopedFile&& other);
  ScopedFile& operator=(ScopedFile&& rhs) {
    MoveFrom(rhs);
    return *this;
  }

  ScopedFile(const ScopedFile&) = delete;
  ScopedFile& operator=(const ScopedFile&) = delete;

  ~ScopedFile();

  // The |callback| runs synchronously when the file is scoped out, before
  // deletion is scheduled. The callbacks run in reverse of the order they were
  // added, as LIFO generally makes most sense for cleanup work.
  void AddScopeOutCallback(ScopeOutCallback callback);

  // The full file path.
  const base::FilePath& path() const { return path_; }

  // Releases the file. After calling this, this instance will hold
  // an empty file path and scoping out won't make any file deletion
  // or callback dispatch. (If an owned pointer is attached to any of
  // callbacks the pointer will be deleted.)
  base::FilePath Release();

  void Reset();

 private:
  // Performs destructive move from |other| to this.
  void MoveFrom(ScopedFile& other);

  base::FilePath path_;
  scoped_refptr<base::TaskRunner> file_task_runner_;
  std::vector<ScopeOutCallback> scope_out_callbacks_;
};

}  // namespace storage

#endif  // STORAGE_BROWSER_BLOB_SCOPED_FILE_H_
