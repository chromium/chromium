// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_INDEXED_DB_INSTANCE_MOCK_BLOB_STORAGE_CONTEXT_H_
#define CONTENT_BROWSER_INDEXED_DB_INSTANCE_MOCK_BLOB_STORAGE_CONTEXT_H_

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "components/services/storage/public/mojom/blob_storage_context.mojom.h"
#include "content/browser/indexed_db/indexed_db_external_object_storage.h"
#include "content/browser/indexed_db/instance/backing_store.h"
#include "mojo/public/cpp/bindings/receiver_set.h"

namespace content::indexed_db {

class MockBlobStorageContext : public ::storage::mojom::BlobStorageContext {
 public:
  struct BlobWrite {
    BlobWrite();
    BlobWrite(BlobWrite&& other);
    BlobWrite(mojo::Remote<::blink::mojom::Blob> blob, base::FilePath path);
    ~BlobWrite();

    int64_t GetBlobNumber() const;

    mojo::Remote<::blink::mojom::Blob> blob;
    base::FilePath path;
  };

  MockBlobStorageContext();
  ~MockBlobStorageContext() override;

  void RegisterFromDataItem(mojo::PendingReceiver<::blink::mojom::Blob> blob,
                            const std::string& uuid,
                            storage::mojom::BlobDataItemPtr item) override;
  void WriteBlobToFile(mojo::PendingRemote<::blink::mojom::Blob> blob,
                       const base::FilePath& path,
                       bool flush_on_write,
                       std::optional<base::Time> last_modified,
                       uint64_t expected_size,
                       WriteBlobToFileCallback callback) override;
  void Clone(mojo::PendingReceiver<::storage::mojom::BlobStorageContext>
                 receiver) override;

  static BlobWriteCallback CreateBlobWriteCallback(
      bool* succeeded,
      base::OnceClosure on_done = base::DoNothing());

  void ClearWrites();

  const std::vector<BlobWrite>& writes() const { return writes_; }

  // If true (the default), writes each blob's data to disk at the requested
  // path. LevelDB backing store tests require this so staged blob files can be
  // moved into their final location.
  void SetWriteFilesToDisk(bool write) { write_files_to_disk_ = write; }

  // If true, delays writing to disk and running the WriteBlobToFile callback
  // until `RunDelayedWrites()` is called.
  void SetDelayWrites(bool delay) { delay_writes_ = delay; }
  void RunDelayedWrites();

 private:
  void CompleteWrite(const base::FilePath& path,
                     std::string data,
                     storage::mojom::WriteBlobToFileResult result,
                     WriteBlobToFileCallback callback);

  std::vector<BlobWrite> writes_;
  std::vector<base::OnceClosure> delayed_writes_;
  bool write_files_to_disk_ = true;
  bool delay_writes_ = false;
  mojo::ReceiverSet<::storage::mojom::BlobStorageContext> receivers_;
};

}  // namespace content::indexed_db

#endif  // CONTENT_BROWSER_INDEXED_DB_INSTANCE_MOCK_BLOB_STORAGE_CONTEXT_H_
