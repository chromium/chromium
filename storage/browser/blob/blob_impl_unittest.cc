// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/blob_impl.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "components/file_access/scoped_file_access_delegate.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "net/base/io_buffer.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/features.h"
#include "storage/browser/blob/blob_data_builder.h"
#include "storage/browser/blob/blob_data_handle.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "storage/browser/file_system/file_stream_reader.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/test_file_system_backend.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

namespace storage {

namespace {

class DataPipeReader : public mojo::DataPipeDrainer::Client {
 public:
  DataPipeReader(std::string* data_out, base::OnceClosure done_callback)
      : data_out_(data_out), done_callback_(std::move(done_callback)) {}

  void OnDataAvailable(base::span<const uint8_t> data) override {
    data_out_->append(base::as_string_view(data));
  }

  void OnDataComplete() override { std::move(done_callback_).Run(); }

 private:
  raw_ptr<std::string> data_out_;
  base::OnceClosure done_callback_;
};

class MockBlobReaderClient : public blink::mojom::BlobReaderClient {
 public:
  void OnCalculatedSize(uint64_t total_size,
                        uint64_t expected_content_size) override {
    total_size_ = total_size;
    expected_content_size_ = expected_content_size;
    calculated_size_ = true;
  }

  void OnComplete(int32_t status, uint64_t data_length) override {
    status_ = static_cast<net::Error>(status);
    data_length_ = data_length;
    completed_ = true;
    if (on_complete_) {
      std::move(on_complete_).Run();
    }
  }

  bool calculated_size_ = false;
  uint64_t total_size_ = 0;
  uint64_t expected_content_size_ = 0;
  bool completed_ = false;
  net::Error status_ = net::OK;
  uint64_t data_length_ = 0;
  base::OnceClosure on_complete_;
};

// FileStreamReader that posts a worker-thread write into the supplied IOBuffer
// while asynchronously failing the read callback before the worker runs. This
// models a background file read whose buffer outlives an error completion.
class DelayedWriteFileStreamReader : public FileStreamReader {
 public:
  using SharedWaitableEvent = base::RefCountedData<base::WaitableEvent>;

  DelayedWriteFileStreamReader(
      std::string contents,
      base::OnceClosure on_worker_started,
      scoped_refptr<SharedWaitableEvent> allow_worker_write,
      base::OnceClosure on_worker_finished)
      : contents_(std::move(contents)),
        on_worker_started_(std::move(on_worker_started)),
        allow_worker_write_(std::move(allow_worker_write)),
        on_worker_finished_(std::move(on_worker_finished)) {}

  ~DelayedWriteFileStreamReader() override = default;

  int Read(scoped_refptr<net::IOBuffer> buf,
           int buf_length,
           net::CompletionOnceCallback done) override {
    const size_t write_len =
        std::min(base::checked_cast<size_t>(buf_length), contents_.size());
    scoped_refptr<base::SequencedTaskRunner> reply_runner =
        base::SequencedTaskRunner::GetCurrentDefault();
    reply_runner->PostTask(FROM_HERE,
                           base::BindOnce(std::move(done), net::ERR_ABORTED));
    base::ThreadPool::PostTaskAndReply(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](scoped_refptr<net::IOBuffer> buf, std::string data,
               scoped_refptr<base::SequencedTaskRunner> reply_runner,
               base::OnceClosure on_worker_started,
               scoped_refptr<SharedWaitableEvent> allow_worker_write) {
              base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
              if (on_worker_started) {
                reply_runner->PostTask(FROM_HERE, std::move(on_worker_started));
              }
              allow_worker_write->data.Wait();
              buf->first(data.size()).copy_from(base::as_byte_span(data));
            },
            std::move(buf), contents_.substr(0, write_len),
            std::move(reply_runner), std::move(on_worker_started_),
            allow_worker_write_),
        std::move(on_worker_finished_));
    return net::ERR_IO_PENDING;
  }

  int64_t GetLength(GetLengthCallback size_callback) override {
    return base::checked_cast<int64_t>(contents_.size());
  }

 private:
  const std::string contents_;
  base::OnceClosure on_worker_started_;
  scoped_refptr<SharedWaitableEvent> allow_worker_write_;
  base::OnceClosure on_worker_finished_;
};

class DelayedWriteFileSystemBackend : public TestFileSystemBackend {
 public:
  using SharedWaitableEvent = DelayedWriteFileStreamReader::SharedWaitableEvent;

  DelayedWriteFileSystemBackend(
      base::SequencedTaskRunner* task_runner,
      const base::FilePath& base_path,
      std::string contents,
      base::RepeatingClosure on_worker_started,
      scoped_refptr<SharedWaitableEvent> allow_worker_write,
      base::RepeatingClosure on_worker_finished)
      : TestFileSystemBackend(task_runner, base_path),
        contents_(std::move(contents)),
        on_worker_started_(std::move(on_worker_started)),
        allow_worker_write_(std::move(allow_worker_write)),
        on_worker_finished_(std::move(on_worker_finished)) {}

  std::unique_ptr<FileStreamReader> CreateFileStreamReader(
      const FileSystemURL& url,
      int64_t offset,
      int64_t max_bytes_to_read,
      const base::Time& expected_modification_time,
      FileSystemContext* context,
      file_access::ScopedFileAccessDelegate::RequestFilesAccessIOCallback
          file_access) const override {
    return std::make_unique<DelayedWriteFileStreamReader>(
        contents_, on_worker_started_, allow_worker_write_,
        on_worker_finished_);
  }

 private:
  const std::string contents_;
  base::RepeatingClosure on_worker_started_;
  scoped_refptr<SharedWaitableEvent> allow_worker_write_;
  base::RepeatingClosure on_worker_finished_;
};

}  // namespace

class BlobImplTest : public testing::Test {
 public:
  void SetUp() override { context_ = std::make_unique<BlobStorageContext>(); }

  std::unique_ptr<BlobDataHandle> CreateBlobFromString(
      const std::string& uuid,
      const std::string& contents) {
    auto builder = std::make_unique<BlobDataBuilder>(uuid);
    builder->set_content_type("text/plain");
    builder->AppendDataForTesting(contents);
    return context_->AddFinishedBlob(std::move(builder));
  }

  std::string UUIDFromBlob(blink::mojom::Blob* blob) {
    base::RunLoop loop;
    std::string received_uuid;
    blob->GetInternalUUID(base::BindOnce(
        [](base::OnceClosure quit_closure, std::string* uuid_out,
           const std::string& uuid) {
          *uuid_out = uuid;
          std::move(quit_closure).Run();
        },
        loop.QuitClosure(), &received_uuid));
    loop.Run();
    return received_uuid;
  }

  std::string ReadDataPipe(mojo::ScopedDataPipeConsumerHandle pipe) {
    base::RunLoop loop;
    std::string data;
    DataPipeReader reader(&data, loop.QuitClosure());
    mojo::DataPipeDrainer drainer(&reader, std::move(pipe));
    loop.Run();
    return data;
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<BlobStorageContext> context_;
};

TEST_F(BlobImplTest, GetInternalUUID) {
  const std::string kId = "id";
  auto handle = CreateBlobFromString(kId, "hello world");

  mojo::Remote<blink::mojom::Blob> remote;
  auto blob =
      BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ(kId, UUIDFromBlob(blob.get()));
  EXPECT_EQ(kId, UUIDFromBlob(remote.get()));
}

TEST_F(BlobImplTest, GetMetadataForMissingFile) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  std::unique_ptr<BlobDataBuilder> builder =
      std::make_unique<BlobDataBuilder>("missing");
  builder->AppendFile(dir.GetPath().AppendASCII("missing"), 0, std::nullopt,
                      base::Time());
  mojo::Remote<blink::mojom::Blob> blob;
  BlobImpl::Create(context_->AddFinishedBlob(std::move(builder)),
                   blob.BindNewPipeAndPassReceiver());
  base::test::TestFuture<blink::mojom::BlobMetadataPtr> metadata;

  blob->GetMetadata(metadata.GetCallback());

  EXPECT_FALSE(metadata.Get());
}

TEST_F(BlobImplTest, GetMetadataResolvesUnknownSizeAndModificationTime) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::FilePath path = dir.GetPath().AppendASCII("file");
  ASSERT_TRUE(base::WriteFile(path, "body"));
  const base::Time unknown_modification_time = base::Time();
  std::unique_ptr<BlobDataBuilder> builder =
      std::make_unique<BlobDataBuilder>("unknown-size");
  builder->set_content_type("image/png");
  builder->AppendFile(path, 0, std::nullopt, unknown_modification_time);
  mojo::Remote<blink::mojom::Blob> blob;
  BlobImpl::Create(context_->AddFinishedBlob(std::move(builder)),
                   blob.BindNewPipeAndPassReceiver());
  base::test::TestFuture<blink::mojom::BlobMetadataPtr> metadata;

  blob->GetMetadata(metadata.GetCallback());

  ASSERT_TRUE(metadata.Get());
  EXPECT_EQ(4u, metadata.Get()->length);
  EXPECT_NE(unknown_modification_time, metadata.Get()->modification_time);
  EXPECT_EQ("image/png", metadata.Get()->content_type);
}

TEST_F(BlobImplTest, CloneAndLifetime) {
  const std::string kId = "id";
  auto handle = CreateBlobFromString(kId, "hello world");

  mojo::Remote<blink::mojom::Blob> remote;
  auto blob =
      BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ(kId, UUIDFromBlob(remote.get()));

  // Blob should exist in registry as long as connection is alive.
  EXPECT_TRUE(context_->registry().HasEntry(kId));
  EXPECT_TRUE(blob);

  mojo::Remote<blink::mojom::Blob> clone;
  blob->Clone(clone.BindNewPipeAndPassReceiver());
  EXPECT_EQ(kId, UUIDFromBlob(clone.get()));
  clone.FlushForTesting();

  remote.reset();
  blob->FlushForTesting();
  EXPECT_TRUE(context_->registry().HasEntry(kId));
  EXPECT_TRUE(blob);

  clone.reset();
  blob->FlushForTesting();
  EXPECT_FALSE(context_->registry().HasEntry(kId));
  EXPECT_FALSE(blob);
}

TEST_F(BlobImplTest, ReadAll) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);

  remote->ReadAll(std::move(producer_handle),
                  client_receiver.BindNewPipeAndPassRemote());
  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents, received);

  client_receiver.FlushForTesting();
  EXPECT_TRUE(client.calculated_size_);
  EXPECT_EQ(kContents.size(), client.total_size_);
  EXPECT_EQ(kContents.size(), client.expected_content_size_);

  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::OK, client.status_);
  EXPECT_EQ(kContents.size(), client.data_length_);
}

TEST_F(BlobImplTest, ReadAll_WithoutClient) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadAll(std::move(producer_handle), mojo::NullRemote());
  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents, received);
}

TEST_F(BlobImplTest, ReadAll_BrokenBlob) {
  const std::string kId = "id";
  auto handle = context_->AddBrokenBlob(
      kId, "", BlobStatus::ERR_INVALID_CONSTRUCTION_ARGUMENTS);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadAll(std::move(producer_handle),
                  client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ("", received);

  client_receiver.FlushForTesting();
  EXPECT_FALSE(client.calculated_size_);
  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::ERR_BLOB_INVALID_CONSTRUCTION_ARGUMENTS, client.status_);
  EXPECT_EQ(0u, client.data_length_);
}

TEST_F(BlobImplTest, ReadRange) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(2, 5, std::move(producer_handle),
                    client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents.substr(2, 5), received);

  client_receiver.FlushForTesting();
  EXPECT_TRUE(client.calculated_size_);
  EXPECT_EQ(kContents.size(), client.total_size_);
  EXPECT_EQ(5u, client.expected_content_size_);

  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::OK, client.status_);
  EXPECT_EQ(5u, client.data_length_);
}

TEST_F(BlobImplTest, ReadRange_WithoutClient) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(2, 5, std::move(producer_handle), mojo::NullRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents.substr(2, 5), received);
}

TEST_F(BlobImplTest, ReadRange_TooLargeLength) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(2, 15, std::move(producer_handle),
                    client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents.substr(2, 15), received);

  client_receiver.FlushForTesting();
  EXPECT_TRUE(client.calculated_size_);
  EXPECT_EQ(kContents.size(), client.total_size_);
  EXPECT_EQ(kContents.size() - 2, client.expected_content_size_);

  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::OK, client.status_);
  EXPECT_EQ(kContents.size() - 2, client.data_length_);
}

TEST_F(BlobImplTest, ReadRange_UnboundedLength) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(2, std::numeric_limits<uint64_t>::max(),
                    std::move(producer_handle),
                    client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ(kContents.substr(2, kContents.size()), received);

  client_receiver.FlushForTesting();
  EXPECT_TRUE(client.calculated_size_);
  EXPECT_EQ(kContents.size(), client.total_size_);
  EXPECT_EQ(kContents.size() - 2, client.expected_content_size_);

  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::OK, client.status_);
  EXPECT_EQ(kContents.size() - 2, client.data_length_);
}

TEST_F(BlobImplTest, ReadRange_BrokenBlob) {
  const std::string kId = "id";
  auto handle = context_->AddBrokenBlob(
      kId, "", BlobStatus::ERR_INVALID_CONSTRUCTION_ARGUMENTS);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(2, 5, std::move(producer_handle),
                    client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ("", received);

  client_receiver.FlushForTesting();
  EXPECT_FALSE(client.calculated_size_);
  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::ERR_BLOB_INVALID_CONSTRUCTION_ARGUMENTS, client.status_);
  EXPECT_EQ(0u, client.data_length_);
}

TEST_F(BlobImplTest, ReadRange_InvalidRange) {
  const std::string kId = "id";
  const std::string kContents = "hello world";
  auto handle = CreateBlobFromString(kId, kContents);

  mojo::Remote<blink::mojom::Blob> remote;
  BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  MockBlobReaderClient client;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  base::RunLoop loop;
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  remote->ReadRange(15, 4, std::move(producer_handle),
                    client_receiver.BindNewPipeAndPassRemote());

  std::string received = ReadDataPipe(std::move(consumer_handle));
  EXPECT_EQ("", received);

  client_receiver.FlushForTesting();
  EXPECT_FALSE(client.calculated_size_);
  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::ERR_REQUEST_RANGE_NOT_SATISFIABLE, client.status_);
  EXPECT_EQ(0u, client.data_length_);
}

class BlobImplNetToMojoStagingTest : public testing::TestWithParam<bool> {
 public:
  BlobImplNetToMojoStagingTest() {
    // Initialize the feature list before TaskEnvironment spawns worker threads.
    feature_list_.InitWithFeatureState(network::features::kStageNetToMojoBuffer,
                                       GetParam());
  }

  void SetUp() override { context_ = std::make_unique<BlobStorageContext>(); }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<BlobStorageContext> context_;
};

TEST_P(BlobImplNetToMojoStagingTest, ReadAll_ErrorWhileWorkerBufferInFlight) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const std::string kFileContents(64, 'X');
  base::RunLoop worker_started_loop;
  auto allow_worker_write =
      base::MakeRefCounted<DelayedWriteFileStreamReader::SharedWaitableEvent>();
  base::RunLoop worker_finished_loop;

  std::vector<std::unique_ptr<FileSystemBackend>> additional_providers;
  additional_providers.push_back(
      std::make_unique<DelayedWriteFileSystemBackend>(
          base::SingleThreadTaskRunner::GetCurrentDefault().get(),
          temp_dir.GetPath(), kFileContents, worker_started_loop.QuitClosure(),
          allow_worker_write, worker_finished_loop.QuitClosure()));
  scoped_refptr<FileSystemContext> file_system_context =
      CreateFileSystemContextWithAdditionalProvidersForTesting(
          base::SingleThreadTaskRunner::GetCurrentDefault(),
          base::SingleThreadTaskRunner::GetCurrentDefault(),
          /*quota_manager_proxy=*/nullptr, std::move(additional_providers),
          temp_dir.GetPath());

  const FileSystemURL file_url =
      file_system_context->CreateCrackedFileSystemURL(
          blink::StorageKey::CreateFromStringForTesting("https://example.com"),
          kFileSystemTypeTest, base::FilePath::FromUTF8Unsafe("delayed.bin"));

  auto builder = std::make_unique<BlobDataBuilder>("delayed-error-blob");
  builder->AppendFileSystemFile(file_url, /*offset=*/0, kFileContents.size(),
                                base::Time(), file_system_context);
  std::unique_ptr<BlobDataHandle> handle =
      context_->AddFinishedBlob(std::move(builder));

  mojo::Remote<blink::mojom::Blob> remote;
  base::WeakPtr<BlobImpl> blob =
      BlobImpl::Create(std::move(handle), remote.BindNewPipeAndPassReceiver());

  base::RunLoop complete_loop;
  MockBlobReaderClient client;
  client.on_complete_ = complete_loop.QuitClosure();
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);

  remote->ReadAll(std::move(producer_handle),
                  client_receiver.BindNewPipeAndPassRemote());

  worker_started_loop.Run();
  complete_loop.Run();

  EXPECT_TRUE(client.completed_);
  EXPECT_EQ(net::ERR_ABORTED, client.status_);
  EXPECT_EQ(0u, client.data_length_);
  if (!GetParam()) {
    // In unstaged mode, the producer handle stays alive while the worker still
    // holds a NetToMojoIOBuffer pointing into the pipe's shared-memory mapping.
    EXPECT_FALSE(consumer_handle->QuerySignalsState().peer_closed());
  }

  // Drop the consumer handle as well so the only remaining owner of the pipe
  // mapping in unstaged mode is the worker's NetToMojoIOBuffer.
  consumer_handle.reset();
  allow_worker_write->data.Signal();
  worker_finished_loop.Run();

  remote.reset();
  if (blob) {
    blob->FlushForTesting();
  }
}

INSTANTIATE_TEST_SUITE_P(All, BlobImplNetToMojoStagingTest, testing::Bool());

}  // namespace storage
