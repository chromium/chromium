// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/blob_url_loader.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/test/test_url_loader_client.h"
#include "storage/browser/blob/blob_data_builder.h"
#include "storage/browser/blob/blob_impl.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "storage/browser/blob/features.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/fake_blob.h"
#include "storage/browser/test/test_file_system_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"

namespace storage {
namespace {

class ControlledBlob : public FakeBlob {
 public:
  ControlledBlob() : FakeBlob("controlled") {}

  void GetMetadata(GetMetadataCallback callback) override {
    std::move(callback).Run(
        blink::mojom::BlobMetadata::New(4, std::nullopt, "text/plain"));
  }

  void ReadAll(mojo::ScopedDataPipeProducerHandle pipe,
               mojo::PendingRemote<blink::mojom::BlobReaderClient>
                   pending_client) override {
    producer = std::move(pipe);
    client.Bind(std::move(pending_client));
    started.SetValue();
  }

  mojo::Receiver<blink::mojom::Blob> receiver{this};
  mojo::Remote<blink::mojom::BlobReaderClient> client;
  mojo::ScopedDataPipeProducerHandle producer;
  base::test::TestFuture<void> started;
};

class BlobURLLoaderTest : public testing::Test {
 protected:
  void Start(mojo::PendingRemote<blink::mojom::Blob> blob,
             const std::string& range = "") {
    network::ResourceRequest request;
    request.method = "GET";
    if (!range.empty()) {
      request.headers.SetHeader(net::HttpRequestHeaders::kRange, range);
    }
    BlobURLLoader::CreateAndStart(loader_.BindNewPipeAndPassReceiver(), request,
                                  client_.CreateRemote(), std::move(blob));
  }

  void Start(std::unique_ptr<BlobDataHandle> handle,
             const std::string& range = "") {
    mojo::PendingRemote<blink::mojom::Blob> blob;
    BlobImpl::Create(std::move(handle), blob.InitWithNewPipeAndPassReceiver());
    Start(std::move(blob), range);
  }

  void Start(ControlledBlob& blob) {
    Start(blob.receiver.BindNewPipeAndPassRemote());
    ASSERT_TRUE(blob.started.Wait());
  }

  std::string ReadBody() {
    std::string body;
    EXPECT_TRUE(
        mojo::BlockingCopyToString(client_.response_body_release(), &body));
    return body;
  }

  // Feature overrides must outlive the task environment's worker threads.
  base::test::ScopedFeatureList scoped_feature_list_{
      {},
      {features::kBlobURLFetchRangeHeaderValidation}};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  BlobStorageContext context_;
  network::TestURLLoaderClient client_;
  mojo::Remote<network::mojom::URLLoader> loader_;
};

// Resolve suffix bounds against the Blob slice size, not the backing file size.
TEST_F(BlobURLLoaderTest, SuffixRangeOfFileSlice) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::FilePath path = dir.GetPath().AppendASCII("file");
  ASSERT_TRUE(base::WriteFile(path, "0123456789"));
  std::unique_ptr<BlobDataBuilder> builder =
      std::make_unique<BlobDataBuilder>("slice");
  builder->AppendFile(path, 2, 4, base::Time());
  Start(context_.AddFinishedBlob(std::move(builder)), "bytes=-2");
  client_.RunUntilComplete();
  EXPECT_EQ(net::OK, client_.completion_status().error_code);
  EXPECT_EQ("45", ReadBody());
  EXPECT_EQ(
      "bytes 2-3/4",
      client_.response_head()->headers->GetNormalizedHeader("Content-Range"));
}

// Filesystem slices use correct suffix bounds without native-file metadata.
TEST_F(BlobURLLoaderTest, SuffixRangeOfFileSystemBlob) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(dir.GetPath().AppendASCII("file"), "0123456789"));
  scoped_refptr<FileSystemContext> file_system =
      CreateFileSystemContextForTesting(nullptr, dir.GetPath());
  const FileSystemURL url = file_system->CreateCrackedFileSystemURL(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"),
      kFileSystemTypeTest, base::FilePath(FILE_PATH_LITERAL("file")));
  std::unique_ptr<BlobDataBuilder> builder =
      std::make_unique<BlobDataBuilder>("filesystem");
  builder->AppendFileSystemFile(url, 2, 8, base::Time(), file_system);
  Start(context_.AddFinishedBlob(std::move(builder)), "bytes=-2");
  client_.RunUntilComplete();
  EXPECT_EQ(net::OK, client_.completion_status().error_code);
  EXPECT_EQ("89", ReadBody());
  EXPECT_EQ(
      "bytes 6-7/8",
      client_.response_head()->headers->GetNormalizedHeader("Content-Range"));
}

TEST_F(BlobURLLoaderTest, SuffixRangeOfUnknownSizeFileSystemBlob) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(dir.GetPath().AppendASCII("file"), "0123456789"));
  scoped_refptr<FileSystemContext> file_system =
      CreateFileSystemContextForTesting(nullptr, dir.GetPath());
  const FileSystemURL url = file_system->CreateCrackedFileSystemURL(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"),
      kFileSystemTypeTest, base::FilePath(FILE_PATH_LITERAL("file")));
  std::unique_ptr<BlobDataBuilder> builder =
      std::make_unique<BlobDataBuilder>("unknown-filesystem");
  builder->AppendFileSystemFile(url, 0, std::nullopt, base::Time(),
                                file_system);
  Start(context_.AddFinishedBlob(std::move(builder)), "bytes=-2");
  client_.RunUntilComplete();
  ASSERT_EQ(net::OK, client_.completion_status().error_code);
  EXPECT_EQ("89", ReadBody());
  EXPECT_EQ(
      "bytes 8-9/10",
      client_.response_head()->headers->GetNormalizedHeader("Content-Range"));
}

// Empty suffix ranges shouldn't cause invalid zero-length ReadRange.
TEST_F(BlobURLLoaderTest, EmptyLegacySuffixRange) {
  Start(context_.AddFinishedBlob(std::make_unique<BlobDataBuilder>("empty")),
        "bytes=-10");
  client_.RunUntilComplete();
  EXPECT_EQ(net::OK, client_.completion_status().error_code);
  EXPECT_EQ("", ReadBody());
}

// Ignore closing of Blob pipe after read starts.
TEST_F(BlobURLLoaderTest, BlobDisconnectDoesNotRaceWithRead) {
  ControlledBlob blob;
  Start(blob);
  blob.receiver.reset();
  loader_.FlushForTesting();
  ASSERT_TRUE(mojo::BlockingCopyFromString("body", blob.producer));
  blob.producer.reset();
  blob.client->OnCalculatedSize(4, 4);
  blob.client->OnComplete(net::OK, 4);
  blob.client.reset();
  client_.RunUntilComplete();
  EXPECT_EQ(net::OK, client_.completion_status().error_code);
  EXPECT_EQ("body", ReadBody());
}

}  // namespace
}  // namespace storage
