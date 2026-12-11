// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef STORAGE_BROWSER_FILE_SYSTEM_LOCAL_FILE_STREAM_READER_H_
#define STORAGE_BROWSER_FILE_SYSTEM_LOCAL_FILE_STREAM_READER_H_

#include <stdint.h>

#include <memory>
#include <optional>

#include "base/byte_size.h"
#include "base/component_export.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "components/file_access/scoped_file_access.h"
#include "components/file_access/scoped_file_access_delegate.h"
#include "net/base/completion_once_callback.h"
#include "net/base/net_errors.h"
#include "storage/browser/file_system/file_stream_reader.h"
#include "storage/browser/file_system/file_system_url.h"

namespace base {
class TaskRunner;
}

namespace net {
class FileStream;
}

namespace storage {

// A thin wrapper of net::FileStream with range support for sliced file
// handling.
class COMPONENT_EXPORT(STORAGE_BROWSER) LocalFileStreamReader
    : public FileStreamReader {
 public:
  LocalFileStreamReader(
      scoped_refptr<base::TaskRunner> task_runner,
      const base::FilePath& file_path,
      int64_t initial_offset,
      const base::Time& expected_modification_time,
      base::PassKey<FileStreamReader> pass_key,
      file_access::ScopedFileAccessDelegate::RequestFilesAccessIOCallback
          file_access,
      std::optional<LocalRootScope> root_scope = std::nullopt);
  ~LocalFileStreamReader() override;

  // FileStreamReader overrides.
  int Read(scoped_refptr<net::IOBuffer> buf,
           int buf_len,
           net::CompletionOnceCallback callback) override;
  int64_t GetLength(GetLengthCallback callback) override;

 private:
  void Open(net::CompletionOnceCallback callback);

  // Callbacks that are chained from Open for Read.
  void OnScopedFileAccessRequested(
      net::CompletionOnceCallback callback,
      file_access::ScopedFileAccess scoped_file_access);
  void DidVerifyForOpen(net::CompletionOnceCallback callback,
                        file_access::ScopedFileAccess scoped_file_access,
                        base::expected<int64_t, net::Error> get_length_result);
  void DidOpenFileStream(file_access::ScopedFileAccess /*scoped_file_access*/,
                         net::Error result);
  void DidSeekFileStream(base::expected<int64_t, net::Error> seek_result);
  void DidOpenForRead(scoped_refptr<net::IOBuffer> buf,
                      int buf_len,
                      net::CompletionOnceCallback callback,
                      int open_result);
  void OnRead(base::expected<base::ByteSize, net::Error> read_result);

  void DidGetFileInfoForGetLength(GetLengthCallback callback,
                                  base::FileErrorOr<base::File::Info> result);

  net::CompletionOnceCallback callback_;
  scoped_refptr<base::TaskRunner> task_runner_;
  std::unique_ptr<net::FileStream> stream_impl_;
  const base::FilePath file_path_;
  const std::optional<LocalRootScope> root_scope_;
  const int64_t initial_offset_;
  const base::Time expected_modification_time_;
  bool has_pending_open_ = false;
  file_access::ScopedFileAccessDelegate::RequestFilesAccessIOCallback
      file_access_;
  base::WeakPtrFactory<LocalFileStreamReader> weak_factory_{this};
};

}  // namespace storage

#endif  // STORAGE_BROWSER_FILE_SYSTEM_LOCAL_FILE_STREAM_READER_H_
