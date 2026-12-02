// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/scoped_file.h"

#include <utility>

#include "base/files/file_util.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/task/task_runner.h"

namespace storage {

ScopedFile::ScopedFile() = default;

ScopedFile::ScopedFile(const base::FilePath& path,
                       scoped_refptr<base::TaskRunner> file_task_runner)
    : path_(path),
      file_task_runner_(std::move(file_task_runner)) {
  CHECK(path.empty() || file_task_runner_.get())
      << "path:" << path.value() << " runner:" << file_task_runner_.get();
}

ScopedFile::ScopedFile(ScopedFile&& other) {
  MoveFrom(other);
}

ScopedFile::~ScopedFile() {
  Reset();
}

void ScopedFile::AddScopeOutCallback(ScopeOutCallback callback) {
  scope_out_callbacks_.push_back(std::move(callback));
}

base::FilePath ScopedFile::Release() {
  base::FilePath path = path_;
  path_.clear();
  scope_out_callbacks_.clear();
  return path;
}

void ScopedFile::Reset() {
  if (path_.empty())
    return;

  std::vector<ScopeOutCallback> callbacks;
  callbacks.swap(scope_out_callbacks_);
  for (auto iter = callbacks.rbegin(); iter != callbacks.rend(); ++iter) {
    std::move(*iter).Run(path_);
  }

  DVLOG(1) << "ScopedFile::Reset(): Deleting " << path_.value();

  file_task_runner_->PostTask(FROM_HERE, base::GetDeleteFileCallback(path_));

  // Clear all fields.
  Release();
}

void ScopedFile::MoveFrom(ScopedFile& other) {
  Reset();

  scope_out_callbacks_.swap(other.scope_out_callbacks_);
  file_task_runner_ = other.file_task_runner_;
  path_ = other.Release();
}

}  // namespace storage
