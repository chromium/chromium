// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/blob_impl.h"

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/io_buffer.h"
#include "storage/browser/blob/blob_data_handle.h"
#include "storage/browser/blob/blob_data_item.h"
#include "storage/browser/blob/blob_data_snapshot.h"
#include "storage/browser/blob/mojo_blob_reader.h"
#include "storage/browser/file_system/file_stream_reader.h"
#include "storage/browser/file_system/file_system_context.h"

namespace storage {
namespace {

void GetFileSystemBlobMetadata(
    const BlobDataItem& item,
    const std::string& content_type,
    blink::mojom::Blob::GetMetadataCallback callback) {
  std::unique_ptr<FileStreamReader> reader =
      item.file_system_context()->CreateFileStreamReader(
          item.filesystem_url(), 0, std::numeric_limits<int64_t>::max(),
          item.expected_modification_time(), item.file_access());
  if (!reader) {
    std::move(callback).Run(nullptr);
    return;
  }

  FileStreamReader* reader_ptr = reader.get();
  // Keep the reader alive until the size lookup completes.
  auto callbacks = base::SplitOnceCallback(base::BindOnce(
      [](std::unique_ptr<FileStreamReader> reader,
         blink::mojom::Blob::GetMetadataCallback callback,
         const std::string& content_type, base::Time modification_time,
         base::expected<int64_t, net::Error> size) {
        std::move(callback).Run(
            size.has_value() ? blink::mojom::BlobMetadata::New(
                                   static_cast<uint64_t>(size.value()),
                                   modification_time.is_null()
                                       ? std::nullopt
                                       : std::make_optional(modification_time),
                                   content_type)
                             : nullptr);
      },
      std::move(reader), std::move(callback), content_type,
      item.expected_modification_time()));
  const int64_t result = reader_ptr->GetLength(std::move(callbacks.first));
  if (result >= 0) {
    std::move(callbacks.second).Run(result);
  } else if (result != net::ERR_IO_PENDING) {
    std::move(callbacks.second).Run(base::unexpected(net::ERR_FAILED));
  }
}

class ReaderDelegate : public MojoBlobReader::Delegate {
 public:
  explicit ReaderDelegate(
      mojo::PendingRemote<blink::mojom::BlobReaderClient> client)
      : client_(std::move(client)) {}

  ReaderDelegate(const ReaderDelegate&) = delete;
  ReaderDelegate& operator=(const ReaderDelegate&) = delete;

  void DidCalculateSize(uint64_t total_size, uint64_t content_size) override {
    if (client_) {
      client_->OnCalculatedSize(total_size, content_size);
    }
  }

  void OnComplete(net::Error result, uint64_t total_written_bytes) override {
    if (client_)
      client_->OnComplete(result, total_written_bytes);
  }

 private:
  mojo::Remote<blink::mojom::BlobReaderClient> client_;
};

class DataPipeGetterReaderDelegate : public MojoBlobReader::Delegate {
 public:
  DataPipeGetterReaderDelegate(
      network::mojom::DataPipeGetter::ReadCallback callback)
      : callback_(std::move(callback)) {}

  DataPipeGetterReaderDelegate(const DataPipeGetterReaderDelegate&) = delete;
  DataPipeGetterReaderDelegate& operator=(const DataPipeGetterReaderDelegate&) =
      delete;

  void DidCalculateSize(uint64_t total_size, uint64_t content_size) override {
    // Check if null since it's conceivable OnComplete() was already called
    // with error.
    if (!callback_.is_null())
      std::move(callback_).Run(base::ByteSize(content_size));
  }

  void OnComplete(net::Error result, uint64_t total_written_bytes) override {
    // Check if null since DidCalculateSize() may have already been called
    // and an error occurred later.
    if (!callback_.is_null() && result != net::OK) {
      // On error, signal failure immediately. On success, OnCalculatedSize()
      // is guaranteed to be called, and the result will be signaled from
      // there.
      std::move(callback_).Run(base::unexpected(result));
    }
  }

 private:
  network::mojom::DataPipeGetter::ReadCallback callback_;
};

}  // namespace

// static
base::WeakPtr<BlobImpl> BlobImpl::Create(
    std::unique_ptr<BlobDataHandle> handle,
    mojo::PendingReceiver<blink::mojom::Blob> receiver) {
  return (new BlobImpl(std::move(handle), std::move(receiver)))
      ->weak_ptr_factory_.GetWeakPtr();
}

void BlobImpl::UpdateHandle(std::unique_ptr<BlobDataHandle> new_handle) {
  DCHECK_EQ(handle_->uuid(), new_handle->uuid());
  handle_ = std::move(new_handle);
}

void BlobImpl::Clone(mojo::PendingReceiver<blink::mojom::Blob> receiver) {
  receivers_.Add(this, std::move(receiver));
}

void BlobImpl::AsDataPipeGetter(
    mojo::PendingReceiver<network::mojom::DataPipeGetter> receiver) {
  data_pipe_getter_receivers_.Add(this, std::move(receiver));
}

void BlobImpl::ReadRange(
    uint64_t offset,
    uint64_t length,
    mojo::ScopedDataPipeProducerHandle handle,
    mojo::PendingRemote<blink::mojom::BlobReaderClient> client) {
  MojoBlobReader::Create(
      handle_.get(),
      (length == std::numeric_limits<uint64_t>::max())
          ? net::HttpByteRange::RightUnbounded(offset)
          : net::HttpByteRange::Bounded(offset, offset + length - 1),
      std::make_unique<ReaderDelegate>(std::move(client)), std::move(handle));
}

void BlobImpl::ReadAll(
    mojo::ScopedDataPipeProducerHandle handle,
    mojo::PendingRemote<blink::mojom::BlobReaderClient> client) {
  MojoBlobReader::Create(handle_.get(), net::HttpByteRange(),
                         std::make_unique<ReaderDelegate>(std::move(client)),
                         std::move(handle));
}

void BlobImpl::GetMetadata(GetMetadataCallback callback) {
  handle_->RunOnConstructionComplete(base::BindOnce(
      [](base::WeakPtr<BlobImpl> blob_impl, GetMetadataCallback callback,
         BlobStatus status) {
        if (!blob_impl) {
          // No need to call callback, since blob_impl is only destroyed if the
          // mojo pipe is disconnected.
          return;
        }

        auto* handle = blob_impl->handle_.get();

        if (status != BlobStatus::DONE) {
          DCHECK(BlobStatusIsError(status));
          std::move(callback).Run(nullptr);
          return;
        }

        auto snapshot = handle->CreateSnapshot();
        // Only blobs consisting of a single file can have a modification
        // time.
        const auto& items = snapshot->items();
        if (items.size() != 1) {
          std::move(callback).Run(blink::mojom::BlobMetadata::New(
              handle->size().value(), std::nullopt, handle->content_type()));
          return;
        }

        const auto& item = items[0];
        // Some file system files (namely: ARC documents) can have an unknown
        // size.
        if (item->type() == BlobDataItem::Type::kFileFilesystem &&
            !handle->size()) {
          GetFileSystemBlobMetadata(*item, handle->content_type(),
                                    std::move(callback));
          return;
        }
        if (item->type() != BlobDataItem::Type::kFile) {
          std::move(callback).Run(blink::mojom::BlobMetadata::New(
              handle->size().value(), std::nullopt, handle->content_type()));
          return;
        }

        base::Time modification_time = item->expected_modification_time();
        if (!modification_time.is_null() && handle->size()) {
          std::move(callback).Run(blink::mojom::BlobMetadata::New(
              *handle->size(), modification_time, handle->content_type()));
          return;
        }

        base::ThreadPool::PostTaskAndReplyWithResult(
            FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
            base::BindOnce(
                [](const base::FilePath& path, std::optional<uint64_t> size,
                   base::Time modification_time,
                   const std::string& content_type)
                    -> blink::mojom::BlobMetadataPtr {
                  base::File::Info info;
                  if (!base::GetFileInfo(path, &info)) {
                    return nullptr;
                  }
                  // TODO(crbug.com/587861740): The modification time and the
                  // size may describe different versions of the file. Is that a
                  // problem?
                  return blink::mojom::BlobMetadata::New(
                      size.value_or(static_cast<uint64_t>(info.size)),
                      modification_time.is_null() ? info.last_modified
                                                  : modification_time,
                      content_type);
                },
                item->path(), handle->size(), modification_time,
                handle->content_type()),
            std::move(callback));
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void BlobImpl::GetInternalUUID(GetInternalUUIDCallback callback) {
  std::move(callback).Run(handle_->uuid());
}

void BlobImpl::Clone(
    mojo::PendingReceiver<network::mojom::DataPipeGetter> receiver) {
  data_pipe_getter_receivers_.Add(this, std::move(receiver));
}

void BlobImpl::Read(mojo::ScopedDataPipeProducerHandle handle,
                    ReadCallback callback) {
  MojoBlobReader::Create(
      handle_.get(), net::HttpByteRange(),
      std::make_unique<DataPipeGetterReaderDelegate>(std::move(callback)),
      std::move(handle));
}

void BlobImpl::FlushForTesting() {
  auto weak_self = weak_ptr_factory_.GetWeakPtr();
  receivers_.FlushForTesting();
  if (!weak_self)
    return;
  data_pipe_getter_receivers_.FlushForTesting();
  if (!weak_self)
    return;
  if (receivers_.empty() && data_pipe_getter_receivers_.empty())
    delete this;
}

BlobImpl::BlobImpl(std::unique_ptr<BlobDataHandle> handle,
                   mojo::PendingReceiver<blink::mojom::Blob> receiver)
    : handle_(std::move(handle)) {
  DCHECK(handle_);
  receivers_.Add(this, std::move(receiver));
  receivers_.set_disconnect_handler(
      base::BindRepeating(&BlobImpl::OnMojoDisconnect, base::Unretained(this)));
  data_pipe_getter_receivers_.set_disconnect_handler(
      base::BindRepeating(&BlobImpl::OnMojoDisconnect, base::Unretained(this)));
}

BlobImpl::~BlobImpl() = default;

void BlobImpl::OnMojoDisconnect() {
  if (!receivers_.empty())
    return;
  if (!data_pipe_getter_receivers_.empty())
    return;
  delete this;
}

}  // namespace storage
