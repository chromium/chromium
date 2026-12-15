// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "content/browser/bad_message.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_file_handle_impl.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_file_writer_impl.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_manager_impl.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_registry.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_staging_writer.h"
#include "content/browser/cross_origin_storage/cross_origin_storage_types.h"
#include "content/browser/file_system_access/file_system_access_file_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/file_system_access/fixed_file_system_access_permission_grant.h"
#include "content/browser/network/cross_origin_embedder_policy_reporter.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/dedicated_worker_service_impl.h"
#include "content/browser/worker_host/mock_shared_worker.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/worker_host/shared_worker_service_impl.h"
#include "content/browser/worker_host/worker_script_fetcher.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/shared_worker_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/test/test_render_frame_host.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/base/schemeful_site.h"
#include "net/http/http_response_headers.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features_bitset.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/browser/test/mock_quota_manager.h"
#include "storage/browser/test/mock_quota_manager_proxy.h"
#include "storage/browser/test/mock_special_storage_policy.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_factory_bundle.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/blob/blob.mojom.h"
#include "third_party/blink/public/mojom/blob/serialized_blob.mojom.h"
#include "third_party/blink/public/mojom/browser_interface_broker.mojom.h"
#include "third_party/blink/public/mojom/cross_origin_storage/cross_origin_storage.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_access_handle_host.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_cloud_identifier.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_directory_handle.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_handle.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_writer.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_manager.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_transfer_token.mojom.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/blink/public/mojom/script/script_type.mojom.h"
#include "third_party/blink/public/mojom/service_worker/controller_service_worker.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_container.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_creation_context_type.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_host.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
namespace {

using blink::mojom::FileSystemAccessErrorPtr;
using blink::mojom::FileSystemAccessPermissionMode;
using blink::mojom::FileSystemAccessStatus;
using blink::mojom::PermissionStatus;

CrossOriginStorageHash ComputeHashForString(std::string_view payload) {
  auto digest = crypto::hash::Sha256(base::as_byte_span(payload));
  std::string hex = base::HexEncodeLower(digest);
  auto hash = CrossOriginStorageHash::Create(
      blink::mojom::CrossOriginStorageAlgorithm::kSha256, hex);
  CHECK(hash.has_value());
  return *hash;
}

blink::mojom::CrossOriginStorageHashPtr ToMojoHash(
    const CrossOriginStorageHash& hash) {
  return blink::mojom::CrossOriginStorageHash::New(hash.algorithm(),
                                                   hash.value());
}

mojo::ScopedDataPipeConsumerHandle CreateDataPipeWithPayload(
    std::string_view payload) {
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  uint32_t capacity = std::max<uint32_t>(
      64 * 1024, base::checked_cast<uint32_t>(payload.size() + 1));
  CHECK_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(capacity, producer, consumer));
  CHECK_EQ(MOJO_RESULT_OK, producer->WriteAllData(base::as_byte_span(payload)));
  producer.reset();
  return consumer;
}

class TestBlobReaderClient : public blink::mojom::BlobReaderClient {
 public:
  void OnCalculatedSize(uint64_t total_size,
                        uint64_t expected_content_size) override {}

  void OnComplete(int32_t status, uint64_t data_length) override {
    complete_future_.SetValue(status, data_length);
  }

  std::pair<int32_t, uint64_t> WaitForComplete() {
    return complete_future_.Take();
  }

 private:
  base::test::TestFuture<int32_t, uint64_t> complete_future_;
};

std::string ReadBlobContents(
    mojo::PendingRemote<blink::mojom::Blob> pending_blob) {
  mojo::Remote<blink::mojom::Blob> blob_remote(std::move(pending_blob));
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  CHECK_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(64 * 1024, producer, consumer));

  TestBlobReaderClient client_impl;
  mojo::Receiver<blink::mojom::BlobReaderClient> client_receiver(&client_impl);
  blob_remote->ReadAll(std::move(producer),
                       client_receiver.BindNewPipeAndPassRemote());
  auto [status, data_length] = client_impl.WaitForComplete();
  EXPECT_EQ(status, net::OK);

  std::string result;
  CHECK(mojo::BlockingCopyToString(std::move(consumer), &result));
  EXPECT_EQ(result.size(), data_length);
  return result;
}

class DummyWorkerHost : public base::SupportsUserData {};

}  // namespace

class CrossOriginStorageImplTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    browser_context_ = std::make_unique<TestBrowserContext>();

    blob_storage_context_ = base::MakeRefCounted<ChromeBlobStorageContext>();
    blob_storage_context_->InitializeOnIOThread(base::FilePath(),
                                                base::FilePath(), nullptr);

    quota_manager_ = base::MakeRefCounted<storage::MockQuotaManager>(
        /*is_incognito=*/false, temp_dir_.GetPath(),
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        base::MakeRefCounted<storage::MockSpecialStoragePolicy>());
    quota_manager_proxy_ = base::MakeRefCounted<storage::MockQuotaManagerProxy>(
        quota_manager_.get(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    file_system_context_ = storage::CreateFileSystemContextForTesting(
        quota_manager_proxy_.get(), temp_dir_.GetPath());
    fsa_manager_ = base::MakeRefCounted<FileSystemAccessManagerImpl>(
        file_system_context_, blob_storage_context_,
        /*permission_context=*/nullptr,
        /*off_the_record=*/false);
  }

  void TearDown() override {
    if (auto* reg = CrossOriginStorageRegistry::GetOrCreateForBrowserContext(
            browser_context_.get())) {
      reg->SynchronouslyResetBackendForTesting();
    }
    fsa_manager_.reset();
    browser_context_.reset();
  }

  CrossOriginStorageRegistry* registry() {
    return CrossOriginStorageRegistry::GetOrCreateForBrowserContext(
        browser_context_.get());
  }

  std::unique_ptr<CrossOriginStorageManagerImpl> CreateManager(
      const blink::StorageKey& storage_key,
      base::flat_set<url::Origin> cos_scope_ceiling = {},
      WeakDocumentPtr creator_document = {}) {
    return std::make_unique<CrossOriginStorageManagerImpl>(
        registry()->GetWeakPtr(), blob_storage_context_,
        fsa_manager_->AsWeakPtr(), storage_key, std::move(cos_scope_ceiling),
        std::move(creator_document));
  }

  std::unique_ptr<CrossOriginStorageFileHandleImpl> CreateHandle(
      const CrossOriginStorageHash& hash,
      const url::Origin& origin,
      CrossOriginStorageAccessSpec access_spec,
      bool is_writable,
      bool may_read) {
    return std::make_unique<CrossOriginStorageFileHandleImpl>(
        registry()->GetWeakPtr(), blob_storage_context_,
        fsa_manager_->AsWeakPtr(), hash, origin, std::move(access_spec),
        is_writable, may_read);
  }

  void WaitForRegistryInitialization() {
    base::test::TestFuture<CrossOriginStorageOpenResult> init_barrier;
    registry()->OpenForRead(ComputeHashForString(""), kOriginA,
                            /*update_access_time=*/false,
                            init_barrier.GetCallback());
    CHECK(init_barrier.Wait());
  }

  base::SequenceBound<CrossOriginStorageStagingWriter> CreateStagingWriter(
      base::FilePath* out_staging_path = nullptr) {
    if (!out_staging_path) {
      base::test::TestFuture<
          base::SequenceBound<CrossOriginStorageStagingWriter>>
          create_future;
      registry()->CreateStagingWriter(
          blink::mojom::CrossOriginStorageAlgorithm::kSha256,
          create_future.GetCallback());
      base::SequenceBound<CrossOriginStorageStagingWriter> writer =
          create_future.Take();
      CHECK(writer);
      return writer;
    }
    // Ensure `StorageBackend::Initialize()`'s startup sweep of `staging/` has
    // completed before creating `*out_staging_path`.
    WaitForRegistryInitialization();

    base::FilePath staging_dir = browser_context_->GetPath()
                                     .AppendASCII("CrossOriginStorage")
                                     .AppendASCII("staging");
    CHECK(base::CreateDirectory(staging_dir));
    base::File file =
        base::CreateAndOpenTemporaryFileInDir(staging_dir, out_staging_path);
    CHECK(file.IsValid());
    return base::SequenceBound<CrossOriginStorageStagingWriter>(
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_VISIBLE}),
        blink::mojom::CrossOriginStorageAlgorithm::kSha256, *out_staging_path,
        std::move(file));
  }

  void CommitPayloadInRegistry(const url::Origin& origin,
                               const CrossOriginStorageHash& hash,
                               std::string_view payload,
                               CrossOriginStorageAccessSpec spec = {}) {
    base::test::TestFuture<base::SequenceBound<CrossOriginStorageStagingWriter>>
        create_future;
    registry()->CreateStagingWriter(hash.algorithm(),
                                    create_future.GetCallback());
    base::SequenceBound<CrossOriginStorageStagingWriter> writer =
        create_future.Take();
    ASSERT_TRUE(writer);

    std::vector<uint8_t> bytes(payload.begin(), payload.end());
    base::test::TestFuture<CrossOriginStorageStatus> append_future;
    writer.AsyncCall(&CrossOriginStorageStagingWriter::Append)
        .WithArgs(std::move(bytes))
        .Then(append_future.GetCallback());
    ASSERT_EQ(append_future.Get(), CrossOriginStorageStatus::kSuccess);

    base::test::TestFuture<CrossOriginStorageStagingWriter::Result>
        finish_future;
    writer.AsyncCall(&CrossOriginStorageStagingWriter::Finish)
        .WithArgs(nullptr)
        .Then(finish_future.GetCallback());
    CrossOriginStorageStagingWriter::Result result = finish_future.Take();
    ASSERT_EQ(result.status, CrossOriginStorageStatus::kSuccess);

    base::test::TestFuture<CrossOriginStorageStatus> commit_future;
    registry()->Commit(hash, origin, std::move(spec), std::move(result),
                       commit_future.GetCallback());
    ASSERT_EQ(commit_future.Get(), CrossOriginStorageStatus::kSuccess);
  }

  const url::Origin kOriginA =
      url::Origin::Create(GURL("https://a.example.com"));
  const url::Origin kOriginB =
      url::Origin::Create(GURL("https://b.other.test"));

  BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestBrowserContext> browser_context_;
  scoped_refptr<ChromeBlobStorageContext> blob_storage_context_;
  scoped_refptr<storage::MockQuotaManager> quota_manager_;
  scoped_refptr<storage::MockQuotaManagerProxy> quota_manager_proxy_;
  scoped_refptr<storage::FileSystemContext> file_system_context_;
  scoped_refptr<FileSystemAccessManagerImpl> fsa_manager_;
};

// =============================================================================
// CrossOriginStorageTypes Tests
// =============================================================================

TEST(CrossOriginStorageTypesTest, ParseCrossOriginStorageAllowOrigin) {
  // Single valid HTTPS origin.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("https://a.example.com"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com"))));
  EXPECT_THAT(
      ParseCrossOriginStorageAllowOriginValue("https://a.example.com:8443"),
      testing::UnorderedElementsAre(
          url::Origin::Create(GURL("https://a.example.com:8443"))));

  // Multiple comma-separated HTTPS origins.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(
                  "https://a.example.com, https://b.example.com"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com")),
                  url::Origin::Create(GURL("https://b.example.com"))));

  // Duplicate origins are deduplicated.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(
                  "https://a.example.com, https://a.example.com"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com"))));

  // Leading, trailing, and inter-token ASCII whitespace trimming.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(
                  "  \t https://a.example.com  ,\n  https://b.example.com \t "),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com")),
                  url::Origin::Create(GURL("https://b.example.com"))));

  // Potentially trustworthy loopback HTTP origin is permitted.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("http://127.0.0.1:8080"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("http://127.0.0.1:8080"))));
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("http://localhost:8080"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("http://localhost:8080"))));

  // Insecure remote HTTP origin fails closed (returns empty set).
  EXPECT_THAT(
      ParseCrossOriginStorageAllowOriginValue("http://insecure.example.com"),
      testing::IsEmpty());

  // Wildcard '*' is rejected and fails closed.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("*"), testing::IsEmpty());
  EXPECT_THAT(
      ParseCrossOriginStorageAllowOriginValue("https://a.example.com, *"),
      testing::IsEmpty());

  // Non-HTTP(S) schemes fail closed.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("ftp://a.example.com"),
              testing::IsEmpty());
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("data:text/plain,hello"),
              testing::IsEmpty());

  // Malformed URLs fail closed.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("not-a-valid-url"),
              testing::IsEmpty());
  EXPECT_THAT(
      ParseCrossOriginStorageAllowOriginValue("https://valid.com, not_a_url"),
      testing::IsEmpty());

  // Empty strings and comma-only values return an empty set.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(""), testing::IsEmpty());
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue("   "),
              testing::IsEmpty());
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(","), testing::IsEmpty());
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(",,,  ,  ,"),
              testing::IsEmpty());

  // Empty tokens between valid entries are ignored.
  EXPECT_THAT(ParseCrossOriginStorageAllowOriginValue(
                  "https://a.example.com, , https://b.example.com"),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com")),
                  url::Origin::Create(GURL("https://b.example.com"))));

  // HttpResponseHeaders normalization with multiple header lines.
  EXPECT_THAT(ParseCrossOriginStorageAllowOrigin(nullptr), testing::IsEmpty());

  auto empty_headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
  EXPECT_THAT(ParseCrossOriginStorageAllowOrigin(empty_headers.get()),
              testing::IsEmpty());

  auto multi_headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
  multi_headers->AddHeader("Cross-Origin-Storage-Allow-Origin",
                           "https://a.example.com");
  multi_headers->AddHeader("Cross-Origin-Storage-Allow-Origin",
                           "https://b.example.com");
  EXPECT_THAT(ParseCrossOriginStorageAllowOrigin(multi_headers.get()),
              testing::UnorderedElementsAre(
                  url::Origin::Create(GURL("https://a.example.com")),
                  url::Origin::Create(GURL("https://b.example.com"))));
}

// =============================================================================
// CrossOriginStorageManagerImpl Tests
// =============================================================================

TEST_F(CrossOriginStorageImplTest,
       ManagerRejectsDisallowedStorageKeysAndOrigins) {
  const CrossOriginStorageHash kHash = ComputeHashForString("test payload");

  const blink::StorageKey kDisallowedKeys[] = {
      // Nonce-partitioned `StorageKey` (e.g., credentialless iframe) where
      // `ForbidsUnpartitionedStorageAccess()` is `true`.
      blink::StorageKey::CreateWithNonce(kOriginA,
                                         base::UnguessableToken::Create()),
      // Third-party partitioned StorageKey where IsThirdPartyContext() is true.
      blink::StorageKey::Create(kOriginA, net::SchemefulSite(kOriginB),
                                blink::mojom::AncestorChainBit::kCrossSite),
      // Opaque origin.
      blink::StorageKey::CreateFirstParty(url::Origin()),
      // Non-HTTP(S) origin.
      blink::StorageKey::CreateFirstParty(
          url::Origin::Create(GURL("file:///tmp/test.html"))),
      // Non-trustworthy HTTP origin.
      blink::StorageKey::CreateFirstParty(
          url::Origin::Create(GURL("http://insecure.example.com"))),
  };

  for (const blink::StorageKey& key : kDisallowedKeys) {
    std::unique_ptr<CrossOriginStorageManagerImpl> manager = CreateManager(key);

    // Read mode (`create_origins == nullptr`) must reject with
    // kPermissionDenied.
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future;
      manager->GetFileHandle(ToMojoHash(kHash), /*create_origins=*/nullptr,
                             future.GetCallback());
      auto [error, handle] = future.Take();
      EXPECT_EQ(error->status, FileSystemAccessStatus::kPermissionDenied);
      EXPECT_FALSE(handle.is_valid());
    }

    // Write mode (`create_origins != nullptr`) must also reject with
    // kPermissionDenied.
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future;
      manager->GetFileHandle(
          ToMojoHash(kHash),
          blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
          future.GetCallback());
      auto [error, handle] = future.Take();
      EXPECT_EQ(error->status, FileSystemAccessStatus::kPermissionDenied);
      EXPECT_FALSE(handle.is_valid());
    }
  }
}

TEST_F(CrossOriginStorageImplTest,
       ManagerReportsBadMessageOnMalformedMojoInputs) {
  const CrossOriginStorageHash kValidHash =
      ComputeHashForString("valid payload");

  auto bind_manager = [&]() {
    auto manager = CreateManager(blink::StorageKey::CreateFirstParty(kOriginA));
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    manager->AddReceiver(remote.BindNewPipeAndPassReceiver());
    return std::make_pair(std::move(manager), std::move(remote));
  };

  // 1. Null hash struct passed to HandleGetFileHandle returns
  // "Missing CrossOriginStorage hash" (on a Mojo pipe, Mojom wire validation
  // rejects a null non-nullable struct before dispatch).
  {
    auto manager = CreateManager(blink::StorageKey::CreateFirstParty(kOriginA));
    blink::mojom::CrossOriginStorageManager::GetFileHandleCallback callback =
        base::DoNothing();
    EXPECT_EQ(manager->HandleGetFileHandle(
                  /*hash=*/nullptr, /*create_origins=*/nullptr, callback),
              "Missing CrossOriginStorage hash");
  }

  // 2. Invalid hash values (empty, wrong length, uppercase hex, non-hex char).
  const std::string kInvalidHashes[] = {
      "",
      std::string(63, 'a'),
      std::string(65, 'a'),
      "BA7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ag",
  };
  for (const std::string& invalid_hex : kInvalidHashes) {
    auto [manager, remote] = bind_manager();
    mojo::test::BadMessageObserver bad_message_observer;
    remote->GetFileHandle(
        blink::mojom::CrossOriginStorageHash::New(
            blink::mojom::CrossOriginStorageAlgorithm::kSha256, invalid_hex),
        /*create_origins=*/nullptr, base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Invalid CrossOriginStorage hash");
  }

  // 3. Invalid `create_origins` (opaque origin, untrustworthy HTTP origin,
  // non-HTTP(S) origin, and exceeding kMaxTargetOriginsLength).
  {
    auto [manager, remote] = bind_manager();
    mojo::test::BadMessageObserver bad_message_observer;
    remote->GetFileHandle(
        ToMojoHash(kValidHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({url::Origin()}),
        base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Invalid CrossOriginStorage access spec");
  }
  {
    auto [manager, remote] = bind_manager();
    mojo::test::BadMessageObserver bad_message_observer;
    remote->GetFileHandle(
        ToMojoHash(kValidHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins(
            {url::Origin::Create(GURL("http://untrustworthy.example.com"))}),
        base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Invalid CrossOriginStorage access spec");
  }
  {
    auto [manager, remote] = bind_manager();
    mojo::test::BadMessageObserver bad_message_observer;
    remote->GetFileHandle(
        ToMojoHash(kValidHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins(
            {url::Origin::Create(GURL("file:///tmp/test.html"))}),
        base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Invalid CrossOriginStorage access spec");
  }
  {
    auto [manager, remote] = bind_manager();
    mojo::test::BadMessageObserver bad_message_observer;
    std::vector<url::Origin> too_many_origins(
        cos_constants::kMaxTargetOriginsLength + 1, kOriginB);
    remote->GetFileHandle(ToMojoHash(kValidHash),
                          blink::mojom::CrossOriginStorageOrigins::NewOrigins(
                              std::move(too_many_origins)),
                          base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Invalid CrossOriginStorage access spec");
  }
}

TEST_F(CrossOriginStorageImplTest,
       ManagerFailsWhenRegistryOrBlobContextIsNull) {
  const CrossOriginStorageHash kHash = ComputeHashForString("payload");
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOriginA);

  // Null registry.
  {
    CrossOriginStorageManagerImpl manager(
        /*registry=*/nullptr, blob_storage_context_, fsa_manager_->AsWeakPtr(),
        kStorageKey, /*cos_scope_ceiling=*/{}, /*creator_document=*/{});
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    manager.GetFileHandle(ToMojoHash(kHash), /*create_origins=*/nullptr,
                          future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOperationFailed);
    EXPECT_FALSE(handle.is_valid());
  }

  // Null blob storage context.
  {
    CrossOriginStorageManagerImpl manager(
        registry()->GetWeakPtr(), /*blob_storage_context=*/nullptr,
        fsa_manager_->AsWeakPtr(), kStorageKey, /*cos_scope_ceiling=*/{},
        /*creator_document=*/{});
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    manager.GetFileHandle(
        ToMojoHash(kHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
        future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOperationFailed);
    EXPECT_FALSE(handle.is_valid());
  }
}

TEST_F(CrossOriginStorageImplTest, ManagerGetFileHandleReadMissAndSuccess) {
  constexpr std::string_view kPayload = "committed content";
  const CrossOriginStorageHash kHash = ComputeHashForString(kPayload);
  auto manager_a = CreateManager(blink::StorageKey::CreateFirstParty(kOriginA),
                                 /*cos_scope_ceiling=*/{kOriginB});
  auto manager_b = CreateManager(blink::StorageKey::CreateFirstParty(kOriginB));

  // 1. Reading a non-existent entry maps kNotFound to FILE_ERROR_NOT_FOUND.
  {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    manager_a->GetFileHandle(ToMojoHash(kHash), /*create_origins=*/nullptr,
                             future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kFileError);
    EXPECT_EQ(error->file_error, base::File::FILE_ERROR_NOT_FOUND);
    EXPECT_FALSE(handle.is_valid());
  }

  // 2. Obtaining a writable handle via GetFileHandle (`create_origins !=
  // nullptr`) grants kReadWrite, starts unreadable (`AsBlob()` returns
  // kPermissionDenied), and commits via CreateFileWriter().
  {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        create_future;
    manager_a->GetFileHandle(
        ToMojoHash(kHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({kOriginB}),
        create_future.GetCallback());
    auto [create_err, pending_write_handle] = create_future.Take();
    ASSERT_EQ(create_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_write_handle.is_valid());

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> write_handle(
        std::move(pending_write_handle));
    base::test::TestFuture<PermissionStatus> write_perm;
    write_handle->GetPermissionStatus(
        FileSystemAccessPermissionMode::kReadWrite, write_perm.GetCallback());
    EXPECT_EQ(write_perm.Get(), PermissionStatus::GRANTED);

    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        unwritten_blob_future;
    write_handle->AsBlob(unwritten_blob_future.GetCallback());
    EXPECT_EQ(unwritten_blob_future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    write_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kPayload),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    ASSERT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);
  }

  // 3. Both `kOriginA` (the writer) and `kOriginB` (granted via `origins`) can
  // now open the entry in read mode and read the committed bytes.
  for (CrossOriginStorageManagerImpl* mgr :
       {manager_a.get(), manager_b.get()}) {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    mgr->GetFileHandle(ToMojoHash(kHash), /*create_origins=*/nullptr,
                       future.GetCallback());
    auto [error, pending_handle] = future.Take();
    ASSERT_EQ(error->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_handle.is_valid());

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
        std::move(pending_handle));
    base::test::TestFuture<PermissionStatus> read_perm;
    handle->GetPermissionStatus(FileSystemAccessPermissionMode::kRead,
                                read_perm.GetCallback());
    EXPECT_EQ(read_perm.Get(), PermissionStatus::GRANTED);

    base::test::TestFuture<PermissionStatus> write_perm;
    handle->GetPermissionStatus(FileSystemAccessPermissionMode::kReadWrite,
                                write_perm.GetCallback());
    EXPECT_EQ(write_perm.Get(), PermissionStatus::DENIED);

    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        blob_future;
    handle->AsBlob(blob_future.GetCallback());
    auto [blob_err, blob_info, blob] = blob_future.Take();
    ASSERT_EQ(blob_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(blob);
    EXPECT_EQ(ReadBlobContents(std::move(blob->blob)), kPayload);
  }

  // 4. Obtaining a writable handle with `NewAnyOrigin` (`origins: '*'`)
  // commits a globally disclosable ('*') grant (WICG § 2.2 & § 3.5) that
  // `kOriginB` can open in read mode.
  {
    constexpr std::string_view kWildcardPayload = "wildcard content";
    const CrossOriginStorageHash kWildcardHash =
        ComputeHashForString(kWildcardPayload);

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        create_future;
    manager_a->GetFileHandle(
        ToMojoHash(kWildcardHash),
        blink::mojom::CrossOriginStorageOrigins::NewAnyOrigin(
            blink::mojom::CrossOriginStorageAnyOrigin::New()),
        create_future.GetCallback());
    auto [create_err, pending_write_handle] = create_future.Take();
    ASSERT_EQ(create_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_write_handle.is_valid());

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> write_handle(
        std::move(pending_write_handle));
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    write_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kWildcardPayload),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    ASSERT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        read_future;
    manager_b->GetFileHandle(ToMojoHash(kWildcardHash),
                             /*create_origins=*/nullptr,
                             read_future.GetCallback());
    auto [read_err, pending_read_handle] = read_future.Take();
    ASSERT_EQ(read_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_read_handle.is_valid());
  }

  // 5. When `OpenForRead` returns a status other than `kSuccess` or `kNotFound`
  // (e.g., `kOperationFailed` when `<profile>/CrossOriginStorage` is blocked by
  // a regular file so `StorageBackend::Initialize()` fails), both
  // `CrossOriginStorageManagerImpl::OnOpenedForRead` and
  // `CrossOriginStorageFileHandleImpl::OnOpenedForRead` map the status to
  // `base::File::FILE_ERROR_FAILED`.
  {
    TestBrowserContext broken_context;
    ASSERT_TRUE(base::WriteFile(
        broken_context.GetPath().AppendASCII("CrossOriginStorage"),
        "blocking file"));
    CrossOriginStorageRegistry* broken_reg =
        CrossOriginStorageRegistry::GetOrCreateForBrowserContext(
            &broken_context);
    ASSERT_TRUE(broken_reg);

    CrossOriginStorageManagerImpl broken_manager(
        broken_reg->GetWeakPtr(), blob_storage_context_,
        fsa_manager_->AsWeakPtr(),
        blink::StorageKey::CreateFirstParty(kOriginA),
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{});
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        mgr_future;
    broken_manager.GetFileHandle(ToMojoHash(kHash), /*create_origins=*/nullptr,
                                 mgr_future.GetCallback());
    auto [mgr_err, mgr_handle] = mgr_future.Take();
    EXPECT_EQ(mgr_err->status, FileSystemAccessStatus::kFileError);
    EXPECT_EQ(mgr_err->file_error, base::File::FILE_ERROR_FAILED);
    EXPECT_FALSE(mgr_handle.is_valid());

    CrossOriginStorageFileHandleImpl broken_handle(
        broken_reg->GetWeakPtr(), blob_storage_context_,
        fsa_manager_->AsWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), /*is_writable=*/false,
        /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        blob_future;
    broken_handle.AsBlob(blob_future.GetCallback());
    auto [blob_err, blob_info, blob] = blob_future.Take();
    EXPECT_EQ(blob_err->status, FileSystemAccessStatus::kFileError);
    EXPECT_EQ(blob_err->file_error, base::File::FILE_ERROR_FAILED);
    EXPECT_FALSE(blob);

    broken_reg->SynchronouslyResetBackendForTesting();
  }
}

TEST_F(CrossOriginStorageImplTest,
       ManagerGetFileHandleCeilingFiltersAllowedOriginsAndFallback) {
  const url::Origin kOriginC =
      url::Origin::Create(GURL("https://c.third.test"));

  // 1. Manager with ceiling {kOriginB}. Write specifies candidate origins
  // {kOriginB, kOriginC}. kOriginB is preserved, kOriginC is dropped.
  {
    constexpr std::string_view kPayload1 = "partial ceiling payload";
    const CrossOriginStorageHash kHash1 = ComputeHashForString(kPayload1);

    auto manager_a =
        CreateManager(blink::StorageKey::CreateFirstParty(kOriginA),
                      /*cos_scope_ceiling=*/{kOriginB});
    auto manager_b =
        CreateManager(blink::StorageKey::CreateFirstParty(kOriginB));
    auto manager_c =
        CreateManager(blink::StorageKey::CreateFirstParty(kOriginC));

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        create_future;
    manager_a->GetFileHandle(
        ToMojoHash(kHash1),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins(
            {kOriginB, kOriginC}),
        create_future.GetCallback());
    auto [create_err, pending_write_handle] = create_future.Take();
    ASSERT_EQ(create_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_write_handle.is_valid());

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> write_handle(
        std::move(pending_write_handle));
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    write_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kPayload1),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);

    // kOriginB can read the entry.
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          read_b_future;
      manager_b->GetFileHandle(ToMojoHash(kHash1), /*create_origins=*/nullptr,
                               read_b_future.GetCallback());
      auto [read_b_err, read_b_handle] = read_b_future.Take();
      EXPECT_EQ(read_b_err->status, FileSystemAccessStatus::kOk);
      EXPECT_TRUE(read_b_handle.is_valid());
    }

    // kOriginC cannot read the entry (was dropped by ceiling).
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          read_c_future;
      manager_c->GetFileHandle(ToMojoHash(kHash1), /*create_origins=*/nullptr,
                               read_c_future.GetCallback());
      auto [read_c_err, read_c_handle] = read_c_future.Take();
      EXPECT_EQ(read_c_err->status, FileSystemAccessStatus::kFileError);
      EXPECT_EQ(read_c_err->file_error, base::File::FILE_ERROR_NOT_FOUND);
      EXPECT_FALSE(read_c_handle.is_valid());
    }
  }

  // 2. Manager with empty ceiling {}. Candidate origins {kOriginB} are all
  // dropped -> falls back to same-site baseline (only creator can read).
  {
    constexpr std::string_view kPayload2 = "all dropped fallback payload";
    const CrossOriginStorageHash kHash2 = ComputeHashForString(kPayload2);

    auto manager_a =
        CreateManager(blink::StorageKey::CreateFirstParty(kOriginA),
                      /*cos_scope_ceiling=*/{});
    auto manager_b =
        CreateManager(blink::StorageKey::CreateFirstParty(kOriginB));

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        create_future;
    manager_a->GetFileHandle(
        ToMojoHash(kHash2),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({kOriginB}),
        create_future.GetCallback());
    auto [create_err, pending_write_handle] = create_future.Take();
    ASSERT_EQ(create_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(pending_write_handle.is_valid());

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> write_handle(
        std::move(pending_write_handle));
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    write_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kPayload2),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);

    // kOriginB cannot read the entry.
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          read_b_future;
      manager_b->GetFileHandle(ToMojoHash(kHash2), /*create_origins=*/nullptr,
                               read_b_future.GetCallback());
      auto [read_b_err, read_b_handle] = read_b_future.Take();
      EXPECT_EQ(read_b_err->status, FileSystemAccessStatus::kFileError);
      EXPECT_EQ(read_b_err->file_error, base::File::FILE_ERROR_NOT_FOUND);
      EXPECT_FALSE(read_b_handle.is_valid());
    }

    // kOriginA (the creator) can read it (same-site baseline).
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          read_a_future;
      manager_a->GetFileHandle(ToMojoHash(kHash2), /*create_origins=*/nullptr,
                               read_a_future.GetCallback());
      auto [read_a_err, read_a_handle] = read_a_future.Take();
      EXPECT_EQ(read_a_err->status, FileSystemAccessStatus::kOk);
      EXPECT_TRUE(read_a_handle.is_valid());
    }
  }
}

class CrossOriginStorageBinderTest : public RenderViewHostTestHarness {
 protected:
  void TearDown() override {
    if (browser_context()) {
      if (auto* reg = CrossOriginStorageRegistry::GetOrCreateForBrowserContext(
              browser_context())) {
        reg->SynchronouslyResetBackendForTesting();
      }
    }
    RenderViewHostTestHarness::TearDown();
  }

  mojo::Remote<blink::mojom::CrossOriginStorageManager>
  NavigateAndBindWithAllowOrigin(
      const GURL& url,
      std::optional<std::string_view> allow_origin_header = std::nullopt) {
    auto simulator =
        NavigationSimulator::CreateBrowserInitiated(url, web_contents());
    if (allow_origin_header) {
      auto headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
      headers->AddHeader("Cross-Origin-Storage-Allow-Origin",
                         *allow_origin_header);
      simulator->SetResponseHeaders(headers);
    }
    simulator->Commit();
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForFrame(
        main_rfh(), remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    RenderFrameHostTester::For(main_rfh())->ClearConsoleMessages();
    return remote;
  }
};

TEST_F(CrossOriginStorageBinderTest, BindForWorkerValidationAndReceiverReuse) {
  const url::Origin kOriginA =
      url::Origin::Create(GURL("https://a.example.com"));
  const url::Origin kOriginB =
      url::Origin::Create(GURL("https://b.other.test"));
  const blink::StorageKey kValidKey =
      blink::StorageKey::CreateFirstParty(kOriginA);
  const blink::StorageKey kMismatchedKey =
      blink::StorageKey::CreateFirstParty(kOriginB);

  // Navigate `main_rfh()` to `kOriginA` so `process()` is locked to `kOriginA`
  // in `ChildProcessSecurityPolicy`.
  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  RenderProcessHost* locked_process_host = main_rfh()->GetProcess();
  DummyWorkerHost worker_host;

  // 1. Null worker_host or null process_host drops the receiver cleanly.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        /*worker_host=*/nullptr, locked_process_host, kValidKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, /*process_host=*/nullptr, kValidKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }

  // 2. Mismatched origin (`kOriginB` on a process locked to `kOriginA`) fails
  // ChildProcessSecurityPolicy::CanAccessDataForOrigin and drops the receiver.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, locked_process_host, kMismatchedKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }

  // 3. In-memory or non-default StoragePartitionConfig drops the receiver
  // (using an opaque-origin StorageKey so CanAccessDataForOrigin passes on the
  // unlocked MockRenderProcessHost and execution reaches the
  // StoragePartitionConfig check).
  {
    StoragePartitionConfig in_memory_config = StoragePartitionConfig::Create(
        browser_context(), "custom_domain", "custom_partition",
        /*in_memory=*/true);
    MockRenderProcessHost in_memory_process_host(browser_context(),
                                                 in_memory_config,
                                                 /*is_for_guests_only=*/false);
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, &in_memory_process_host,
        blink::StorageKey::CreateFirstParty(url::Origin()),
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }
  {
    StoragePartitionConfig non_default_persistent_config =
        StoragePartitionConfig::Create(browser_context(), "custom_domain",
                                       "custom_partition",
                                       /*in_memory=*/false);
    MockRenderProcessHost custom_process_host(browser_context(),
                                              non_default_persistent_config,
                                              /*is_for_guests_only=*/false);
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, &custom_process_host,
        blink::StorageKey::CreateFirstParty(url::Origin()),
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }

  // 4. Off-the-record BrowserContext drops the receiver.
  {
    TestBrowserContext otr_context;
    otr_context.set_is_off_the_record(true);
    MockRenderProcessHost otr_process_host(&otr_context);
    DummyWorkerHost otr_worker_host;
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &otr_worker_host, &otr_process_host,
        blink::StorageKey::CreateFirstParty(url::Origin()),
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }

  // 5. Valid worker binding succeeds, attaches to worker_host user data, and
  // reuses the existing manager for subsequent receivers (while still enforcing
  // CanAccessDataForOrigin on reuse and isolating bad-message disconnects to
  // the offending receiver).
  {
    const CrossOriginStorageHash kValidHash =
        ComputeHashForString("worker payload");
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote1;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, locked_process_host, kValidKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote1.BindNewPipeAndPassReceiver());
    remote1.FlushForTesting();
    EXPECT_TRUE(remote1.is_connected());

    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote2;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, locked_process_host, kValidKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        remote2.BindNewPipeAndPassReceiver());
    remote2.FlushForTesting();
    EXPECT_TRUE(remote2.is_connected());

    // Attempting to bind a receiver with a mismatched origin (`kOriginB`) on
    // the same worker_host must still fail CanAccessDataForOrigin and drop the
    // new receiver without disconnecting remote1 or remote2.
    mojo::Remote<blink::mojom::CrossOriginStorageManager> bad_origin_remote;
    CrossOriginStorageManagerImpl::BindForWorker(
        &worker_host, locked_process_host, kMismatchedKey,
        /*cos_scope_ceiling=*/{}, /*creator_document=*/{},
        bad_origin_remote.BindNewPipeAndPassReceiver());
    bad_origin_remote.FlushForTesting();
    EXPECT_FALSE(bad_origin_remote.is_connected());
    EXPECT_TRUE(remote1.is_connected());
    EXPECT_TRUE(remote2.is_connected());

    // Verify RPC execution on `remote1`.
    {
      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future;
      remote1->GetFileHandle(
          ToMojoHash(kValidHash),
          blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
          future.GetCallback());
      auto [error, handle] = future.Take();
      EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
      EXPECT_TRUE(handle.is_valid());
    }

    // Sending a malformed hash on `remote1` triggers
    // `receivers_.ReportBadMessage` and disconnects only `remote1`, while
    // `remote2` remains connected and functional.
    {
      mojo::test::BadMessageObserver bad_message_observer;
      remote1->GetFileHandle(
          blink::mojom::CrossOriginStorageHash::New(
              blink::mojom::CrossOriginStorageAlgorithm::kSha256, "bad-hex"),
          /*create_origins=*/nullptr, base::DoNothing());
      EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
                "Invalid CrossOriginStorage hash");
      remote1.FlushForTesting();
      EXPECT_FALSE(remote1.is_connected());
      EXPECT_TRUE(remote2.is_connected());

      base::test::TestFuture<
          FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future2;
      remote2->GetFileHandle(
          ToMojoHash(kValidHash),
          blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
          future2.GetCallback());
      auto [error2, handle2] = future2.Take();
      EXPECT_EQ(error2->status, FileSystemAccessStatus::kOk);
      EXPECT_TRUE(handle2.is_valid());
    }
  }
}

TEST_F(CrossOriginStorageBinderTest,
       BindForFrameValidationAndBadMessageDeletesService) {
  const CrossOriginStorageHash kValidHash =
      ComputeHashForString("frame payload");

  // 1. Null RenderFrameHost drops the receiver cleanly.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    CrossOriginStorageManagerImpl::BindForFrame(
        /*frame_host=*/nullptr, remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
  }

  // 2. Verify that when `CreateManagerIfAllowed` fails (e.g., an off-the-record
  // BrowserContext whose default StoragePartitionConfig is in-memory),
  // `BindForFrame` drops the receiver cleanly.
  {
    auto* test_browser_context =
        static_cast<TestBrowserContext*>(browser_context());
    test_browser_context->set_is_off_the_record(true);
    std::unique_ptr<WebContents> otr_contents = CreateTestWebContents();
    mojo::Remote<blink::mojom::CrossOriginStorageManager> otr_remote;
    CrossOriginStorageManagerImpl::BindForFrame(
        otr_contents->GetPrimaryMainFrame(),
        otr_remote.BindNewPipeAndPassReceiver());
    otr_remote.FlushForTesting();
    EXPECT_FALSE(otr_remote.is_connected());
    otr_contents.reset();
    test_browser_context->set_is_off_the_record(false);
  }

  // 3. Navigate to a trustworthy HTTPS origin in a normal BrowserContext, bind
  // a frame manager, and verify that a valid GetFileHandle call succeeds
  // through FrameCrossOriginStorageManager.
  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
  CrossOriginStorageManagerImpl::BindForFrame(
      main_rfh(), remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  ASSERT_TRUE(remote.is_connected());
  {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    remote->GetFileHandle(
        ToMojoHash(kValidHash),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
        future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(handle.is_valid());
  }

  // 4. Navigating the frame to a new document (with BackForwardCache disabled
  // so the previous RenderFrameHost is not cached) destroys the document-scoped
  // DocumentService and disconnects `remote`.
  web_contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);
  NavigateAndCommit(GURL("https://b.other.test/index.html"));
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());

  // 5. Re-bind on the new document and verify that sending a malformed hash
  // triggers ReportBadMessageAndDeleteThis on the DocumentService and
  // disconnects the Mojo pipe.
  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote2;
  CrossOriginStorageManagerImpl::BindForFrame(
      main_rfh(), remote2.BindNewPipeAndPassReceiver());
  remote2.FlushForTesting();
  ASSERT_TRUE(remote2.is_connected());

  mojo::test::BadMessageObserver bad_message_observer;
  remote2->GetFileHandle(
      blink::mojom::CrossOriginStorageHash::New(
          blink::mojom::CrossOriginStorageAlgorithm::kSha256, "invalid-hex"),
      /*create_origins=*/nullptr, base::DoNothing());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Invalid CrossOriginStorage hash");
  remote2.FlushForTesting();
  EXPECT_FALSE(remote2.is_connected());
}

TEST_F(CrossOriginStorageBinderTest,
       CeilingFiltersAllowedOriginsAndLogsConsoleWarnings) {
  const url::Origin kOriginA =
      url::Origin::Create(GURL("https://a.example.com"));
  const url::Origin kOriginB =
      url::Origin::Create(GURL("https://b.other.test"));
  const url::Origin kOriginC =
      url::Origin::Create(GURL("https://c.third.test"));
  const CrossOriginStorageHash kHash1 = ComputeHashForString("payload 1");
  const CrossOriginStorageHash kHash2 = ComputeHashForString("payload 2");
  const CrossOriginStorageHash kHash3 = ComputeHashForString("payload 3");

  // Navigate frame A with Cross-Origin-Storage-Allow-Origin:
  // https://b.other.test.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote =
        NavigateAndBindWithAllowOrigin(GURL("https://a.example.com/index.html"),
                                       "https://b.other.test");

    // Request writable handle with origins [kOriginB, kOriginC].
    // kOriginB is authorized by the ceiling; kOriginC is dropped with a console
    // warning.
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    remote->GetFileHandle(ToMojoHash(kHash1),
                          blink::mojom::CrossOriginStorageOrigins::NewOrigins(
                              {kOriginB, kOriginC}),
                          future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(handle.is_valid());

    EXPECT_THAT(RenderFrameHostTester::For(main_rfh())->GetConsoleMessages(),
                testing::ElementsAre(testing::AllOf(
                    testing::HasSubstr("https://c.third.test"),
                    testing::HasSubstr("Cross-Origin-Storage-Allow-Origin"))));
  }

  // Navigate frame A without Cross-Origin-Storage-Allow-Origin header.
  // Ceilings fail closed to empty set. All candidate origins dropped with
  // console warnings.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote =
        NavigateAndBindWithAllowOrigin(
            GURL("https://a.example.com/no_header.html"));

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    remote->GetFileHandle(
        ToMojoHash(kHash2),
        blink::mojom::CrossOriginStorageOrigins::NewOrigins({kOriginB}),
        future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(handle.is_valid());

    EXPECT_THAT(RenderFrameHostTester::For(main_rfh())->GetConsoleMessages(),
                testing::ElementsAre(testing::AllOf(
                    testing::HasSubstr("https://b.other.test"),
                    testing::HasSubstr("Cross-Origin-Storage-Allow-Origin"))));
  }

  // Wildcard (any_origin: true) is not filtered by ceiling and emits no
  // warnings.
  {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote =
        NavigateAndBindWithAllowOrigin(
            GURL("https://a.example.com/wildcard.html"),
            "https://b.other.test");

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        future;
    remote->GetFileHandle(ToMojoHash(kHash3),
                          blink::mojom::CrossOriginStorageOrigins::NewAnyOrigin(
                              blink::mojom::CrossOriginStorageAnyOrigin::New()),
                          future.GetCallback());
    auto [error, handle] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(handle.is_valid());

    EXPECT_THAT(RenderFrameHostTester::For(main_rfh())->GetConsoleMessages(),
                testing::IsEmpty());
  }
}

TEST_F(CrossOriginStorageBinderTest, BindForFramePermissionsPolicy) {
  const CrossOriginStorageHash kValidHash =
      ComputeHashForString("frame policy payload");

  // When a frame commits with `Permissions-Policy` disallowing
  // `cross-origin-storage` and is bound directly via `BindForFrame`, calling
  // `GetFileHandle()` fails closed with `kPermissionDenied` rather than
  // terminating the renderer (since synchronous `about:blank` commits can
  // downgrade policy without replacing `DocumentAssociatedData`).
  network::ParsedPermissionsPolicy permissions_policy;
  permissions_policy.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);

  auto navigation_simulator = NavigationSimulator::CreateRendererInitiated(
      GURL("https://a.example.com/index.html"), main_rfh());
  navigation_simulator->SetPermissionsPolicyHeader(permissions_policy);
  navigation_simulator->Commit();

  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
  CrossOriginStorageManagerImpl::BindForFrame(
      main_rfh(), remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  ASSERT_TRUE(remote.is_connected());

  base::test::TestFuture<
      FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      disallowed_future;
  remote->GetFileHandle(ToMojoHash(kValidHash),
                        blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
                        disallowed_future.GetCallback());
  auto [disallowed_error, disallowed_handle] = disallowed_future.Take();
  EXPECT_EQ(disallowed_error->status,
            FileSystemAccessStatus::kPermissionDenied);
  EXPECT_FALSE(disallowed_handle.is_valid());
  EXPECT_TRUE(remote.is_connected());

  // When navigated without disabling the feature, `BindForFrame` succeeds
  // because the default allowlist is `'self'`, and `GetFileHandle()` succeeds.
  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote_allowed;
  CrossOriginStorageManagerImpl::BindForFrame(
      main_rfh(), remote_allowed.BindNewPipeAndPassReceiver());
  remote_allowed.FlushForTesting();
  ASSERT_TRUE(remote_allowed.is_connected());

  base::test::TestFuture<
      FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  remote_allowed->GetFileHandle(
      ToMojoHash(kValidHash),
      blink::mojom::CrossOriginStorageOrigins::NewOrigins({}),
      future.GetCallback());
  auto [error, handle] = future.Take();
  EXPECT_EQ(error->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(handle.is_valid());
}

struct DedicatedWorkerHostTestOptions {
  network::ParsedPermissionsPolicy allow_parameter;
  std::optional<GURL> final_response_url;
  std::optional<network::ParsedPermissionsPolicy> header_policy;
  raw_ptr<DedicatedWorkerHost> creator_worker = nullptr;
};

class TestDedicatedWorkerHostFactoryClient
    : public blink::mojom::DedicatedWorkerHostFactoryClient {
 public:
  TestDedicatedWorkerHostFactoryClient() = default;
  ~TestDedicatedWorkerHostFactoryClient() override = default;

  mojo::Remote<blink::mojom::DedicatedWorkerHostFactoryClient>
  BindNewPipeAndPassRemote() {
    return mojo::Remote<blink::mojom::DedicatedWorkerHostFactoryClient>(
        receiver_.BindNewPipeAndPassRemote());
  }

  bool WaitForScriptLoadStarted() { return script_load_future_.Take(); }

  // blink::mojom::DedicatedWorkerHostFactoryClient:
  void OnWorkerHostCreated(
      mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
          browser_interface_broker,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHost> host,
      const url::Origin& origin,
      const blink::DevToolsWorkerToken& devtools_worker_token) override {}

  void OnScriptLoadStarted(
      blink::mojom::ServiceWorkerContainerInfoForClientPtr
          service_worker_container_info,
      blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params,
      std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
          subresource_loader_factories,
      mojo::PendingReceiver<blink::mojom::SubresourceLoaderUpdater>
          subresource_loader_updater,
      blink::mojom::ControllerServiceWorkerInfoPtr controller_info,
      mojo::PendingRemote<blink::mojom::BackForwardCacheControllerHost>
          back_forward_cache_controller_host,
      blink::mojom::PolicyContainerPtr policy_container,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          coep_reporting_observer_receiver,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          dip_reporting_observer_receiver,
      const std::optional<url::Origin>& updated_origin) override {
    script_load_future_.SetValue(true);
  }

  void OnScriptLoadStartFailed() override {
    script_load_future_.SetValue(false);
  }

 private:
  mojo::Receiver<blink::mojom::DedicatedWorkerHostFactoryClient> receiver_{
      this};
  base::test::TestFuture<bool> script_load_future_;
};

class CrossOriginStorageBinderFeatureEnabledTest
    : public CrossOriginStorageBinderTest {
 public:
  explicit CrossOriginStorageBinderFeatureEnabledTest(
      std::vector<base::test::FeatureRef> enabled_features =
          {blink::features::kCrossOriginStorage,
           blink::features::kPermissionsPolicyForSharedWorkers},
      std::vector<base::test::FeatureRef> disabled_features = {
          blink::features::kPermissionsPolicyForDedicatedWorkers}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

 protected:
  TestRenderFrameHost* main_test_rfh() {
    return static_cast<TestRenderFrameHost*>(main_rfh());
  }

  template <typename Host>
  static mojo::Remote<blink::mojom::CrossOriginStorageManager>
  BindCrossOriginStorageManagerForTesting(Host* host) {
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    host->browser_interface_broker_receiver_for_testing()
        .internal_state()
        ->impl()
        ->GetInterface(remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  static void ExpectBrokerBindRejected(
      blink::mojom::BrowserInterfaceBroker* broker,
      MockRenderProcessHost* process,
      bool expect_bad_message) {
    base::HistogramTester histogram_tester;
    const int prior_bad_msgs = process->bad_msg_count();
    mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
    broker->GetInterface(remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
    if (expect_bad_message) {
      EXPECT_EQ(prior_bad_msgs + 1, process->bad_msg_count());
      histogram_tester.ExpectUniqueSample(
          "Stability.BadMessageTerminated.Content",
          bad_message::BadMessageReason::
              BIBI_BIND_CROSS_ORIGIN_STORAGE_MANAGER_BLOCKED_BY_PERMISSIONS_POLICY,
          1);
    } else {
      EXPECT_EQ(prior_bad_msgs, process->bad_msg_count());
      histogram_tester.ExpectTotalCount(
          "Stability.BadMessageTerminated.Content", 0);
    }
  }

  template <typename Host>
  static void ExpectBindRejected(Host* host,
                                 MockRenderProcessHost* process,
                                 bool expect_bad_message) {
    ExpectBrokerBindRejected(
        host->browser_interface_broker_receiver_for_testing()
            .internal_state()
            ->impl(),
        process, expect_bad_message);
  }

  struct StartedSharedWorkerHost {
    std::unique_ptr<SharedWorkerServiceImpl> worker_service;
    std::unique_ptr<MockSharedWorkerFactory> factory;
    std::unique_ptr<SharedWorkerHost> host;
  };

  StartedSharedWorkerHost CreateSharedWorkerHost(
      const GURL& worker_url,
      const network::PermissionsPolicyFeaturesBitset& policy,
      std::optional<network::ParsedPermissionsPolicy> header_policy) {
    auto worker_service = std::make_unique<SharedWorkerServiceImpl>(
        static_cast<StoragePartitionImpl*>(
            browser_context()->GetDefaultStoragePartition()),
        /*service_worker_context=*/nullptr);
    const url::Origin origin = url::Origin::Create(worker_url);
    const blink::StorageKey storage_key =
        blink::StorageKey::CreateFirstParty(origin);
    auto* site_instance =
        static_cast<SiteInstanceImpl*>(main_rfh()->GetSiteInstance());
    SharedWorkerInstance instance(
        worker_url, blink::mojom::ScriptType::kClassic,
        network::mojom::CredentialsMode::kSameOrigin, "worker", storage_key,
        storage_key, origin,
        blink::mojom::SharedWorkerCreationContextType::kSecure,
        blink::mojom::SharedWorkerSameSiteCookies::kAll,
        /*extended_lifetime=*/false, policy);
    auto host = std::make_unique<SharedWorkerHost>(
        worker_service.get(), instance, site_instance,
        std::vector<network::mojom::ContentSecurityPolicyPtr>(),
        base::MakeRefCounted<PolicyContainerHost>(),
        net::StorageAccessApiStatus::kNone);

    // `Start()` initializes `pending_broker_receiver_` when
    // `kPermissionsPolicyForSharedWorkers` is enabled, which
    // `SetPermissionsPolicyHeader()` requires before binding
    // `broker_receiver_`.
    mojo::PendingRemote<blink::mojom::SharedWorkerFactory> factory_remote;
    auto factory = std::make_unique<MockSharedWorkerFactory>(
        factory_remote.InitWithNewPipeAndPassReceiver());
    auto main_script_load_params =
        blink::mojom::WorkerMainScriptLoadParams::New();
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->parsed_headers = network::mojom::ParsedHeaders::New();
    main_script_load_params->response_head = std::move(response_head);
    mojo::ScopedDataPipeProducerHandle producer_handle;
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    CHECK_EQ(MOJO_RESULT_OK,
             mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle));
    main_script_load_params->response_body = std::move(consumer_handle);

    auto outside_policies = blink::mojom::PolicyContainerPolicies::New();
    outside_policies->referrer_policy =
        network::mojom::ReferrerPolicy::kDefault;
    host->Start(std::move(factory_remote),
                blink::mojom::FetchClientSettingsObject::New(
                    std::move(outside_policies), /*outgoing_referrer=*/GURL(),
                    blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
                /*outside_settings_reporter=*/mojo::NullRemote(),
                GetContentClientForTesting()->browser(),
                WorkerScriptFetcherResult(
                    std::make_unique<blink::PendingURLLoaderFactoryBundle>(),
                    std::move(main_script_load_params),
                    PolicyContainerPolicies(), worker_url));

    if (header_policy.has_value()) {
      static_cast<blink::mojom::SharedWorkerHost*>(host.get())
          ->SetPermissionsPolicyHeader(*header_policy);
    }
    return {std::move(worker_service), std::move(factory), std::move(host)};
  }

  TestRenderFrameHost* CreateDisallowedSubframe(const GURL& url) {
    network::ParsedPermissionsPolicy permissions_policy;
    permissions_policy.emplace_back(
        network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
    TestRenderFrameHost* child_rfh =
        main_test_rfh()->AppendChildWithPolicy("subframe", permissions_policy);
    auto navigation =
        NavigationSimulator::CreateRendererInitiated(url, child_rfh);
    navigation->Commit();
    EXPECT_FALSE(child_rfh->IsFeatureEnabled(
        network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));
    return child_rfh;
  }

  DedicatedWorkerHost* CreateDedicatedWorkerHost(
      TestRenderFrameHost* ancestor_rfh,
      const url::Origin& origin,
      const blink::StorageKey& storage_key,
      mojo::Remote<blink::mojom::DedicatedWorkerHost>* host_remote,
      mojo::Remote<blink::mojom::BrowserInterfaceBroker>* broker,
      DedicatedWorkerHostTestOptions options = {}) {
    DedicatedWorkerServiceImpl* worker_service =
        static_cast<StoragePartitionImpl*>(
            browser_context()->GetDefaultStoragePartition())
            ->GetDedicatedWorkerService();
    DedicatedWorkerCreator creator =
        options.creator_worker
            ? DedicatedWorkerCreator(options.creator_worker->GetToken())
            : DedicatedWorkerCreator(ancestor_rfh->GetGlobalId());
    const network::PermissionsPolicy* creator_permissions_policy =
        options.creator_worker ? options.creator_worker->GetPermissionsPolicy()
                               : ancestor_rfh->GetPermissionsPolicy();
    base::WeakPtr<CrossOriginEmbedderPolicyReporter> creator_coep_reporter =
        ancestor_rfh->coep_reporter()
            ? ancestor_rfh->coep_reporter()->GetWeakPtr()
            : nullptr;
    DedicatedWorkerHost* host = new DedicatedWorkerHost(
        worker_service, blink::DedicatedWorkerToken(),
        ancestor_rfh->GetProcess(), creator, ancestor_rfh->GetWeakDocumentPtr(),
        origin, storage_key, origin,
        net::IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
        network::mojom::ClientSecurityState::New(), PolicyContainerPolicies(),
        std::move(creator_coep_reporter),
        /*creator_network_restrictions_id=*/base::UnguessableToken::Create(),
        host_remote->BindNewPipeAndPassReceiver(),
        net::StorageAccessApiStatus::kNone, creator_permissions_policy,
        std::move(options.allow_parameter));
    if (options.header_policy.has_value()) {
      CHECK(options.final_response_url.has_value());
    }
    host->BindBrowserInterfaceBrokerReceiver(
        broker->BindNewPipeAndPassReceiver());
    if (options.final_response_url.has_value()) {
      const GURL worker_url = *options.final_response_url;
      URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
          [worker_url](URLLoaderInterceptor::RequestParams* params) {
            if (params->url_request.url != worker_url) {
              return false;
            }
            URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
                /*body=*/"", params->client.get(),
                /*ssl_info=*/std::nullopt, worker_url);
            return true;
          }));

      blink::mojom::FetchClientSettingsObjectPtr fetch_client_settings =
          blink::mojom::FetchClientSettingsObject::New();
      fetch_client_settings->policy_container_policies =
          blink::mojom::PolicyContainerPolicies::New();

      TestDedicatedWorkerHostFactoryClient factory_client;
      host->StartScriptLoad(worker_url,
                            network::mojom::CredentialsMode::kSameOrigin,
                            std::move(fetch_client_settings),
                            /*blob_url_token=*/mojo::NullRemote(),
                            factory_client.BindNewPipeAndPassRemote(),
                            net::StorageAccessApiStatus::kNone);
      EXPECT_TRUE(factory_client.WaitForScriptLoadStarted());
      EXPECT_EQ(worker_url, host->GetFinalResponseURL());
    } else {
      host->MarkScriptLoadStartedForTesting();
    }
    if (options.header_policy.has_value()) {
      (*host_remote)->SetPermissionsPolicyHeader(*options.header_policy);
      host_remote->FlushForTesting();
      EXPECT_NE(nullptr, host->GetPermissionsPolicy());
    }
    return host;
  }

  void ResetDedicatedWorkerHost(
      DedicatedWorkerHost* host,
      mojo::Remote<blink::mojom::BrowserInterfaceBroker>& broker,
      mojo::Remote<blink::mojom::DedicatedWorkerHost>& host_remote) {
    base::WeakPtr<DedicatedWorkerHost> weak_host = host->GetWeakPtr();
    broker.reset();
    host_remote.reset();
    EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_host; }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerFrameAllowed) {
  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote =
      BindCrossOriginStorageManagerForTesting(main_test_rfh());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerFrameDisallowed) {
  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  TestRenderFrameHost* child_rfh =
      CreateDisallowedSubframe(GURL("https://a.example.com/subframe.html"));
  ExpectBindRejected(child_rfh, child_rfh->GetProcess(),
                     /*expect_bad_message=*/false);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerFrameInitialEmptyDocPolicyChange) {
  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  TestRenderFrameHost* subframe = main_test_rfh()->AppendChild("subframe");
  ASSERT_TRUE(subframe->frame_tree_node()->is_on_initial_empty_document());
  ASSERT_EQ(subframe->lifecycle_state(),
            RenderFrameHostImpl::LifecycleStateImpl::kActive);
  ASSERT_TRUE(subframe->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  // First same-origin commit off the initial empty document reuses the active
  // `RenderFrameHost` while tightening `Permissions-Policy`; binding after
  // commit must drop the receiver cleanly without reporting a bad message.
  network::ParsedPermissionsPolicy permissions_policy;
  permissions_policy.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  auto navigation = NavigationSimulator::CreateRendererInitiated(
      GURL("https://a.example.com/restricted.html"), subframe);
  navigation->SetPermissionsPolicyHeader(permissions_policy);
  navigation->Commit();

  ASSERT_EQ(navigation->GetFinalRenderFrameHost(), subframe);
  ASSERT_EQ(subframe->lifecycle_state(),
            RenderFrameHostImpl::LifecycleStateImpl::kActive);
  ASSERT_FALSE(subframe->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));
  ExpectBindRejected(subframe, subframe->GetProcess(),
                     /*expect_bad_message=*/false);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerFramePreCommitDropsCleanly) {
  network::ParsedPermissionsPolicy disallow_policy;
  disallow_policy.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);

  for (bool parent_allows_feature : {false, true}) {
    auto parent_nav = NavigationSimulator::CreateBrowserInitiated(
        GURL("https://a.example.com/parent.html"), web_contents());
    if (!parent_allows_feature) {
      parent_nav->SetPermissionsPolicyHeader(disallow_policy);
    }
    parent_nav->Commit();
    ASSERT_EQ(
        main_test_rfh()->IsFeatureEnabled(
            network::mojom::PermissionsPolicyFeature::kCrossOriginStorage),
        parent_allows_feature);

    TestRenderFrameHost* subframe = main_test_rfh()->AppendChild("subframe");
    NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://a.example.com/subframe.html"), subframe);

    auto pending_nav = NavigationSimulator::CreateRendererInitiated(
        GURL("https://b.other.test/subframe.html"), subframe);
    pending_nav->Start();
    auto* speculative_rfh =
        static_cast<TestRenderFrameHost*>(subframe->frame_tree_node()
                                              ->render_manager()
                                              ->speculative_frame_host());
    ASSERT_TRUE(speculative_rfh);
    ASSERT_EQ(speculative_rfh->lifecycle_state(),
              RenderFrameHostImpl::LifecycleStateImpl::kSpeculative);
    ExpectBindRejected(speculative_rfh, speculative_rfh->GetProcess(),
                       /*expect_bad_message=*/false);

    pending_nav->ReadyToCommit();
    auto* pending_rfh = static_cast<TestRenderFrameHost*>(
        pending_nav->GetFinalRenderFrameHost());
    ASSERT_TRUE(pending_rfh);
    ASSERT_EQ(pending_rfh->lifecycle_state(),
              RenderFrameHostImpl::LifecycleStateImpl::kPendingCommit);
    ExpectBindRejected(pending_rfh, pending_rfh->GetProcess(),
                       /*expect_bad_message=*/false);
    pending_nav->Commit();
  }
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerAllowed) {
  const url::Origin kOrigin =
      url::Origin::Create(GURL("https://a.example.com"));
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &host_remote, &broker);

  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
  broker->GetInterface(remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDisallowed) {
  const url::Origin kOrigin =
      url::Origin::Create(GURL("https://a.example.com"));
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  TestRenderFrameHost* child_rfh =
      CreateDisallowedSubframe(GURL("https://a.example.com/subframe.html"));

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      child_rfh, kOrigin, kStorageKey, &host_remote, &broker);

  ExpectBrokerBindRejected(broker.get(), child_rfh->GetProcess(),
                           /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDetachedAncestor) {
  const url::Origin kOrigin =
      url::Origin::Create(GURL("https://a.example.com"));
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  TestRenderFrameHost* child_rfh =
      CreateDisallowedSubframe(GURL("https://a.example.com/subframe.html"));

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      child_rfh, kOrigin, kStorageKey, &host_remote, &broker);
  RenderFrameHostTester::For(child_rfh)->Detach();
  ASSERT_EQ(nullptr, host->GetAncestorRenderFrameHost());

  ExpectBrokerBindRejected(
      broker.get(), static_cast<MockRenderProcessHost*>(host->GetProcessHost()),
      /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

class CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest
    : public CrossOriginStorageBinderFeatureEnabledTest {
 public:
  CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest()
      : CrossOriginStorageBinderFeatureEnabledTest(
            /*enabled_features=*/
            {blink::features::kCrossOriginStorage,
             blink::features::kPermissionsPolicyForDedicatedWorkers},
            /*disabled_features=*/{}) {}
};

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerAllowedWithPolicyFlag) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &host_remote, &broker,
      {.final_response_url = kWorkerUrl,
       .header_policy = network::ParsedPermissionsPolicy()});

  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
  broker->GetInterface(remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDisallowedByCreatorPolicy) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  TestRenderFrameHost* child_rfh =
      CreateDisallowedSubframe(GURL("https://a.example.com/subframe.html"));

  // Even a permissive worker `Permissions-Policy` header cannot escalate past
  // a disallowed creator document.
  network::ParsedPermissionsPolicy permissive_header;
  permissive_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage,
      std::vector<network::OriginWithPossibleWildcards>(),
      /*self_if_matches=*/std::nullopt, /*matches_all_origins=*/true,
      /*matches_opaque_src=*/false);

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      child_rfh, kOrigin, kStorageKey, &host_remote, &broker,
      {.final_response_url = kWorkerUrl, .header_policy = permissive_header});

  ExpectBrokerBindRejected(broker.get(), child_rfh->GetProcess(),
                           /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDisallowedByWorkerHeader) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  ASSERT_TRUE(main_test_rfh()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  network::ParsedPermissionsPolicy disallow_header;
  disallow_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &host_remote, &broker,
      {.final_response_url = kWorkerUrl, .header_policy = disallow_header});

  ExpectBrokerBindRejected(broker.get(), main_test_rfh()->GetProcess(),
                           /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDisallowedByAllowParameter) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  ASSERT_TRUE(main_test_rfh()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  network::ParsedPermissionsPolicy disallow_allow_parameter;
  disallow_allow_parameter.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);

  // Even a permissive worker `Permissions-Policy` header cannot override
  // `WorkerOptions.allow`.
  network::ParsedPermissionsPolicy permissive_header;
  permissive_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage,
      std::vector<network::OriginWithPossibleWildcards>(),
      /*self_if_matches=*/std::nullopt, /*matches_all_origins=*/true,
      /*matches_opaque_src=*/false);

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &host_remote, &broker,
      {.allow_parameter = std::move(disallow_allow_parameter),
       .final_response_url = kWorkerUrl,
       .header_policy = permissive_header});

  ExpectBrokerBindRejected(broker.get(), main_test_rfh()->GetProcess(),
                           /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerUnsetPolicyHeader) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  // `DedicatedWorkerHost::BindBrowserInterfaceBrokerReceiver()` defers binding
  // `broker_receiver_` until `SetPermissionsPolicyHeader()` runs. Direct
  // invocation before policy initialization must fail closed cleanly, and a
  // queued `GetInterface()` call on `broker` must succeed once an allowing
  // header arrives.
  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &host_remote, &broker,
      {.final_response_url = kWorkerUrl});
  ASSERT_FALSE(
      host->browser_interface_broker_receiver_for_testing().is_bound());

  ExpectBindRejected(host, main_test_rfh()->GetProcess(),
                     /*expect_bad_message=*/false);

  mojo::Remote<blink::mojom::CrossOriginStorageManager> queued_remote;
  broker->GetInterface(queued_remote.BindNewPipeAndPassReceiver());
  host_remote->SetPermissionsPolicyHeader(network::ParsedPermissionsPolicy());
  host_remote.FlushForTesting();
  ASSERT_TRUE(host->browser_interface_broker_receiver_for_testing().is_bound());
  queued_remote.FlushForTesting();
  EXPECT_TRUE(queued_remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());

  ResetDedicatedWorkerHost(host, broker, host_remote);

  // Symmetric negative path: a queued `GetInterface()` call must be dropped
  // cleanly without a bad message when a disallowing header arrives.
  mojo::Remote<blink::mojom::DedicatedWorkerHost> disallowed_host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> disallowed_broker;
  DedicatedWorkerHost* disallowed_host = CreateDedicatedWorkerHost(
      main_test_rfh(), kOrigin, kStorageKey, &disallowed_host_remote,
      &disallowed_broker, {.final_response_url = kWorkerUrl});
  ASSERT_FALSE(disallowed_host->browser_interface_broker_receiver_for_testing()
                   .is_bound());

  mojo::Remote<blink::mojom::CrossOriginStorageManager>
      disallowed_queued_remote;
  disallowed_broker->GetInterface(
      disallowed_queued_remote.BindNewPipeAndPassReceiver());
  network::ParsedPermissionsPolicy disallow_header;
  disallow_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  disallowed_host_remote->SetPermissionsPolicyHeader(disallow_header);
  disallowed_host_remote.FlushForTesting();
  ASSERT_TRUE(disallowed_host->browser_interface_broker_receiver_for_testing()
                  .is_bound());
  disallowed_queued_remote.FlushForTesting();
  EXPECT_FALSE(disallowed_queued_remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());

  ResetDedicatedWorkerHost(disallowed_host, disallowed_broker,
                           disallowed_host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerDedicatedWorkerDetachedAncestor) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");
  const url::Origin kOrigin = url::Origin::Create(kWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://a.example.com/subframe.html"), child_rfh);
  ASSERT_TRUE(child_rfh->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  mojo::Remote<blink::mojom::DedicatedWorkerHost> host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker;
  DedicatedWorkerHost* host = CreateDedicatedWorkerHost(
      child_rfh, kOrigin, kStorageKey, &host_remote, &broker,
      {.final_response_url = kWorkerUrl,
       .header_policy = network::ParsedPermissionsPolicy()});
  RenderFrameHostTester::For(child_rfh)->Detach();
  ASSERT_EQ(nullptr, host->GetAncestorRenderFrameHost());

  // With `PermissionsPolicyForDedicatedWorkers` enabled, the worker checks its
  // own initialized `permissions_policy_` rather than the ancestor frame.
  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote;
  broker->GetInterface(remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, static_cast<MockRenderProcessHost*>(host->GetProcessHost())
                   ->bad_msg_count());

  ResetDedicatedWorkerHost(host, broker, host_remote);
}

TEST_F(CrossOriginStorageBinderDedicatedWorkerPolicyEnabledTest,
       BindCrossOriginStorageManagerNestedDedicatedWorkerDisallowedByParent) {
  const GURL kParentWorkerUrl("https://a.example.com/parent_worker.js");
  const GURL kNestedWorkerUrl("https://a.example.com/nested_worker.js");
  const url::Origin kOrigin = url::Origin::Create(kParentWorkerUrl);
  const blink::StorageKey kStorageKey =
      blink::StorageKey::CreateFirstParty(kOrigin);

  NavigateAndCommit(GURL("https://a.example.com/index.html"));
  ASSERT_TRUE(main_test_rfh()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  network::ParsedPermissionsPolicy disallow_header;
  disallow_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);

  mojo::Remote<blink::mojom::DedicatedWorkerHost> parent_host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> parent_broker;
  DedicatedWorkerHost* parent_host =
      CreateDedicatedWorkerHost(main_test_rfh(), kOrigin, kStorageKey,
                                &parent_host_remote, &parent_broker,
                                {.final_response_url = kParentWorkerUrl,
                                 .header_policy = disallow_header});
  ASSERT_FALSE(parent_host->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage));

  // Nested worker created by the disallowed parent worker must be rejected even
  // when the ancestor `RenderFrameHost` allows `cross-origin-storage` and the
  // nested worker serves a permissive `Permissions-Policy` header.
  network::ParsedPermissionsPolicy permissive_header;
  permissive_header.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage,
      std::vector<network::OriginWithPossibleWildcards>(),
      /*self_if_matches=*/std::nullopt, /*matches_all_origins=*/true,
      /*matches_opaque_src=*/false);

  mojo::Remote<blink::mojom::DedicatedWorkerHost> nested_host_remote;
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> nested_broker;
  DedicatedWorkerHost* nested_host =
      CreateDedicatedWorkerHost(main_test_rfh(), kOrigin, kStorageKey,
                                &nested_host_remote, &nested_broker,
                                {.final_response_url = kNestedWorkerUrl,
                                 .header_policy = permissive_header,
                                 .creator_worker = parent_host});

  ExpectBrokerBindRejected(nested_broker.get(), main_test_rfh()->GetProcess(),
                           /*expect_bad_message=*/false);

  ResetDedicatedWorkerHost(nested_host, nested_broker, nested_host_remote);
  ResetDedicatedWorkerHost(parent_host, parent_broker, parent_host_remote);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerSharedWorkerAllowed) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  network::PermissionsPolicyFeaturesBitset allowed_policy;
  allowed_policy.Add(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  StartedSharedWorkerHost worker = CreateSharedWorkerHost(
      kWorkerUrl, allowed_policy, network::ParsedPermissionsPolicy());

  mojo::Remote<blink::mojom::CrossOriginStorageManager> remote =
      BindCrossOriginStorageManagerForTesting(worker.host.get());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());
  EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerSharedWorkerDisallowedByBitset) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  StartedSharedWorkerHost worker = CreateSharedWorkerHost(
      kWorkerUrl, network::PermissionsPolicyFeaturesBitset(),
      network::ParsedPermissionsPolicy());

  ExpectBindRejected(worker.host.get(), main_test_rfh()->GetProcess(),
                     /*expect_bad_message=*/true);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerSharedWorkerDisallowedByHeader) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  network::PermissionsPolicyFeaturesBitset allowed_policy;
  allowed_policy.Add(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  network::ParsedPermissionsPolicy header_policy;
  header_policy.emplace_back(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  StartedSharedWorkerHost worker =
      CreateSharedWorkerHost(kWorkerUrl, allowed_policy, header_policy);

  ExpectBindRejected(worker.host.get(), main_test_rfh()->GetProcess(),
                     /*expect_bad_message=*/true);
}

TEST_F(CrossOriginStorageBinderFeatureEnabledTest,
       BindCrossOriginStorageManagerSharedWorkerUnsetPolicyHeader) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  // `SharedWorker` binder invoked before `SetPermissionsPolicyHeader()`
  // initializes `permissions_policy_` fails closed with `ReceivedBadMessage`
  // and drops the receiver (in production, `SharedWorkerHost::Start()` defers
  // binding `broker_receiver_` via `pending_broker_receiver_` until
  // `SetPermissionsPolicyHeader()` runs).
  network::PermissionsPolicyFeaturesBitset allowed_policy;
  allowed_policy.Add(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  StartedSharedWorkerHost worker =
      CreateSharedWorkerHost(kWorkerUrl, allowed_policy, std::nullopt);
  ASSERT_FALSE(
      worker.host->browser_interface_broker_receiver_for_testing().is_bound());

  ExpectBindRejected(worker.host.get(), main_test_rfh()->GetProcess(),
                     /*expect_bad_message=*/true);
}

class CrossOriginStorageBinderSharedWorkerFlagDisabledTest
    : public CrossOriginStorageBinderFeatureEnabledTest {
 public:
  CrossOriginStorageBinderSharedWorkerFlagDisabledTest()
      : CrossOriginStorageBinderFeatureEnabledTest(
            /*enabled_features=*/{blink::features::kCrossOriginStorage},
            /*disabled_features=*/{
                blink::features::kPermissionsPolicyForSharedWorkers}) {}
};

TEST_F(CrossOriginStorageBinderSharedWorkerFlagDisabledTest,
       BindCrossOriginStorageManagerSharedWorkerPolicyFlagDisabled) {
  const GURL kWorkerUrl("https://a.example.com/worker.js");

  NavigateAndCommit(GURL("https://a.example.com/index.html"));

  // Even if the instance allows `cross-origin-storage`, `SharedWorker` binding
  // is rejected when `PermissionsPolicyForSharedWorkers` is disabled.
  network::PermissionsPolicyFeaturesBitset allowed_policy;
  allowed_policy.Add(
      network::mojom::PermissionsPolicyFeature::kCrossOriginStorage);
  StartedSharedWorkerHost worker =
      CreateSharedWorkerHost(kWorkerUrl, allowed_policy, std::nullopt);

  ExpectBindRejected(worker.host.get(), main_test_rfh()->GetProcess(),
                     /*expect_bad_message=*/true);
}

// =============================================================================
// CrossOriginStorageFileHandleImpl Tests
// =============================================================================

TEST_F(CrossOriginStorageImplTest,
       FileHandleGetPermissionStatusAndRequestPermission) {
  const CrossOriginStorageHash kHash = ComputeHashForString("payload");

  // Read-only handle: kRead is GRANTED, kReadWrite is DENIED.
  auto read_only_handle =
      CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                   /*is_writable=*/false, /*may_read=*/true);
  {
    base::test::TestFuture<PermissionStatus> status_future;
    read_only_handle->GetPermissionStatus(FileSystemAccessPermissionMode::kRead,
                                          status_future.GetCallback());
    EXPECT_EQ(status_future.Get(), PermissionStatus::GRANTED);

    base::test::TestFuture<PermissionStatus> write_status_future;
    read_only_handle->GetPermissionStatus(
        FileSystemAccessPermissionMode::kReadWrite,
        write_status_future.GetCallback());
    EXPECT_EQ(write_status_future.Get(), PermissionStatus::DENIED);

    base::test::TestFuture<FileSystemAccessErrorPtr, PermissionStatus>
        req_read_future;
    read_only_handle->RequestPermission(FileSystemAccessPermissionMode::kRead,
                                        req_read_future.GetCallback());
    EXPECT_EQ(req_read_future.Get<0>()->status, FileSystemAccessStatus::kOk);
    EXPECT_EQ(req_read_future.Get<1>(), PermissionStatus::GRANTED);

    base::test::TestFuture<FileSystemAccessErrorPtr, PermissionStatus>
        req_write_future;
    read_only_handle->RequestPermission(
        FileSystemAccessPermissionMode::kReadWrite,
        req_write_future.GetCallback());
    EXPECT_EQ(req_write_future.Get<0>()->status, FileSystemAccessStatus::kOk);
    EXPECT_EQ(req_write_future.Get<1>(), PermissionStatus::DENIED);
  }

  // Writable handle: both kRead and kReadWrite are GRANTED.
  auto writable_handle =
      CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                   /*is_writable=*/true, /*may_read=*/false);
  {
    base::test::TestFuture<PermissionStatus> write_status_future;
    writable_handle->GetPermissionStatus(
        FileSystemAccessPermissionMode::kReadWrite,
        write_status_future.GetCallback());
    EXPECT_EQ(write_status_future.Get(), PermissionStatus::GRANTED);

    base::test::TestFuture<FileSystemAccessErrorPtr, PermissionStatus>
        req_write_future;
    writable_handle->RequestPermission(
        FileSystemAccessPermissionMode::kReadWrite,
        req_write_future.GetCallback());
    EXPECT_EQ(req_write_future.Get<0>()->status, FileSystemAccessStatus::kOk);
    EXPECT_EQ(req_write_future.Get<1>(), PermissionStatus::GRANTED);
  }
}

TEST_F(CrossOriginStorageImplTest, FileHandleAsBlobErrorAndSuccessPaths) {
  constexpr std::string_view kPayload = "hello cross-origin storage";
  const CrossOriginStorageHash kHash = ComputeHashForString(kPayload);
  const CrossOriginStorageHash kEmptyHash = ComputeHashForString("");

  // 1. Unwritten create handle (`may_read == false`) rejects AsBlob() with
  // kPermissionDenied so `{create: true}` cannot act as an existence oracle.
  {
    auto unwritten_handle =
        CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                     /*is_writable=*/true, /*may_read=*/false);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    unwritten_handle->AsBlob(future.GetCallback());
    auto [error, info, blob] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(blob);
  }

  // 2. Null registry or null blob_storage_context rejects AsBlob() with
  // kOperationFailed.
  {
    CrossOriginStorageFileHandleImpl handle_no_registry(
        /*registry=*/nullptr, blob_storage_context_, fsa_manager_->AsWeakPtr(),
        kHash, kOriginA, CrossOriginStorageAccessSpec(),
        /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    handle_no_registry.AsBlob(future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kOperationFailed);
  }
  {
    CrossOriginStorageFileHandleImpl handle_no_blob_ctx(
        registry()->GetWeakPtr(), /*blob_storage_context=*/nullptr,
        fsa_manager_->AsWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(),
        /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    handle_no_blob_ctx.AsBlob(future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kOperationFailed);
  }

  // 3. Missing/evicted file in registry maps kNotFound to FILE_ERROR_NOT_FOUND.
  {
    auto missing_handle =
        CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                     /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    missing_handle->AsBlob(future.GetCallback());
    auto [error, info, blob] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kFileError);
    EXPECT_EQ(error->file_error, base::File::FILE_ERROR_NOT_FOUND);
    EXPECT_FALSE(blob);
  }

  // 4. Committed non-empty and 0-byte files succeed with
  // "application/octet-stream", UnixEpoch() last_modified timestamp, and exact
  // payload bytes.
  CommitPayloadInRegistry(kOriginA, kHash, kPayload);
  CommitPayloadInRegistry(kOriginA, kEmptyHash, "");
  {
    auto handle = CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                               /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    handle->AsBlob(future.GetCallback());
    auto [error, info, blob] = future.Take();
    ASSERT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_EQ(info.size, static_cast<int64_t>(kPayload.size()));
    EXPECT_FALSE(info.is_directory);
    EXPECT_EQ(info.last_modified, base::Time::UnixEpoch());
    ASSERT_TRUE(blob);
    EXPECT_EQ(blob->content_type, "application/octet-stream");
    EXPECT_EQ(blob->size, kPayload.size());
    ASSERT_TRUE(blob->blob.is_valid());
    EXPECT_EQ(ReadBlobContents(std::move(blob->blob)), kPayload);
  }
  {
    auto empty_handle =
        CreateHandle(kEmptyHash, kOriginA, CrossOriginStorageAccessSpec(),
                     /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        future;
    empty_handle->AsBlob(future.GetCallback());
    auto [error, info, blob] = future.Take();
    ASSERT_EQ(error->status, FileSystemAccessStatus::kOk);
    EXPECT_EQ(info.size, 0);
    EXPECT_EQ(info.last_modified, base::Time::UnixEpoch());
    ASSERT_TRUE(blob);
    EXPECT_EQ(blob->content_type, "application/octet-stream");
    EXPECT_EQ(blob->size, 0u);
    ASSERT_TRUE(blob->blob.is_valid());
    EXPECT_EQ(ReadBlobContents(std::move(blob->blob)), "");
  }
}

TEST_F(CrossOriginStorageImplTest, FileHandleCreateFileWriterErrorPaths) {
  const CrossOriginStorageHash kHash = ComputeHashForString("payload");

  // 1. Read-only handle rejects CreateFileWriter with kPermissionDenied.
  {
    auto read_only_handle =
        CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                     /*is_writable=*/false, /*may_read=*/true);
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        future;
    read_only_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        future.GetCallback());
    auto [error, writer] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(writer.is_valid());
  }

  // 2. Null registry rejects CreateFileWriter with kOperationFailed.
  {
    CrossOriginStorageFileHandleImpl handle_no_registry(
        /*registry=*/nullptr, blob_storage_context_, fsa_manager_->AsWeakPtr(),
        kHash, kOriginA, CrossOriginStorageAccessSpec(),
        /*is_writable=*/true, /*may_read=*/false);
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        future;
    handle_no_registry.CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        future.GetCallback());
    auto [error, writer] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOperationFailed);
    EXPECT_FALSE(writer.is_valid());
  }

  // 3. When staging file creation fails on disk (e.g., staging directory is
  // replaced by a regular file), CreateFileWriter returns kOperationFailed.
  {
    auto writable_handle =
        CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                     /*is_writable=*/true, /*may_read=*/false);
    // Ensure registry initialization completes first, then replace `staging`
    // directory with a regular file so `StorageBackend::CreateStagingWriter` /
    // `base::CreateDirectory(StagingDirectory())` fails.
    CommitPayloadInRegistry(kOriginA, kHash, "payload");
    base::FilePath staging_dir = browser_context_->GetPath()
                                     .AppendASCII("CrossOriginStorage")
                                     .AppendASCII("staging");
    ASSERT_TRUE(base::DeletePathRecursively(staging_dir));
    ASSERT_TRUE(base::WriteFile(staging_dir, "not a directory"));

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        future;
    writable_handle->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        future.GetCallback());
    auto [error, writer] = future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kOperationFailed);
    EXPECT_FALSE(writer.is_valid());
    ASSERT_TRUE(base::DeleteFile(staging_dir));
  }
}

TEST_F(CrossOriginStorageImplTest,
       FileHandleHardBlockedAndUnsupportedOperations) {
  const CrossOriginStorageHash kHash = ComputeHashForString("payload");
  auto handle = CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec(),
                             /*is_writable=*/true, /*may_read=*/true);

  // Move, Rename, and Remove must return kPermissionDenied.
  {
    base::test::TestFuture<FileSystemAccessErrorPtr> move_future;
    handle->Move(mojo::NullRemote(), "new_name.txt", move_future.GetCallback());
    EXPECT_EQ(move_future.Get()->status,
              FileSystemAccessStatus::kPermissionDenied);

    base::test::TestFuture<FileSystemAccessErrorPtr> rename_future;
    handle->Rename("new_name.txt", rename_future.GetCallback());
    EXPECT_EQ(rename_future.Get()->status,
              FileSystemAccessStatus::kPermissionDenied);

    base::test::TestFuture<FileSystemAccessErrorPtr> remove_future;
    handle->Remove(remove_future.GetCallback());
    EXPECT_EQ(remove_future.Get()->status,
              FileSystemAccessStatus::kPermissionDenied);
  }

  // OpenAccessHandle must return kInvalidState so a renderer can never obtain a
  // direct OS file descriptor to a shared Cross-Origin Storage file.
  {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        blink::mojom::FileSystemAccessAccessHandleFilePtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
        access_future;
    handle->OpenAccessHandle(
        blink::mojom::FileSystemAccessAccessHandleLockMode::kReadOnly,
        access_future.GetCallback());
    auto [error, file, host] = access_future.Take();
    EXPECT_EQ(error->status, FileSystemAccessStatus::kInvalidState);
    EXPECT_FALSE(file);
    EXPECT_FALSE(host.is_valid());
  }

  // GetUniqueId and GetCloudIdentifiers must return kNotSupportedError.
  {
    base::test::TestFuture<FileSystemAccessErrorPtr, const std::string&>
        id_future;
    handle->GetUniqueId(id_future.GetCallback());
    EXPECT_EQ(id_future.Get<0>()->status,
              FileSystemAccessStatus::kNotSupportedError);
    EXPECT_TRUE(id_future.Get<1>().empty());

    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        std::vector<blink::mojom::FileSystemAccessCloudIdentifierPtr>>
        cloud_future;
    handle->GetCloudIdentifiers(cloud_future.GetCallback());
    EXPECT_EQ(cloud_future.Get<0>()->status,
              FileSystemAccessStatus::kNotSupportedError);
    EXPECT_TRUE(cloud_future.Get<1>().empty());
  }
}

TEST_F(CrossOriginStorageImplTest,
       FileHandleTransferAndIsSameEntryValidationAndMayReadCopy) {
  constexpr std::string_view kPayload1 = "payload one";
  constexpr std::string_view kPayload2 = "payload two";
  const CrossOriginStorageHash kHash1 = ComputeHashForString(kPayload1);
  const CrossOriginStorageHash kHash2 = ComputeHashForString(kPayload2);

  auto handle1 = CreateHandle(kHash1, kOriginA, CrossOriginStorageAccessSpec(),
                              /*is_writable=*/true, /*may_read=*/false);
  auto handle2 = CreateHandle(kHash2, kOriginA, CrossOriginStorageAccessSpec(),
                              /*is_writable=*/false, /*may_read=*/true);
  auto cross_origin_handle =
      CreateHandle(kHash1, kOriginB, CrossOriginStorageAccessSpec(),
                   /*is_writable=*/false, /*may_read=*/true);

  // 1. IsSameEntry with invalid token or null fsa_manager returns
  // kPermissionDenied.
  {
    base::test::TestFuture<FileSystemAccessErrorPtr, bool> future;
    handle1->IsSameEntry(mojo::NullRemote(), future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(future.Get<1>());
  }
  {
    CrossOriginStorageFileHandleImpl handle_no_fsa(
        registry()->GetWeakPtr(), blob_storage_context_,
        /*file_system_access_manager=*/nullptr, kHash1, kOriginA,
        CrossOriginStorageAccessSpec(), /*is_writable=*/false,
        /*may_read=*/true);
    // Transfer with null fsa_manager or invalid receiver is a safe no-op.
    handle_no_fsa.Transfer(mojo::NullReceiver());
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token;
    handle_no_fsa.Transfer(token.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<FileSystemAccessErrorPtr, bool> future;
    handle_no_fsa.IsSameEntry(std::move(token), future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(future.Get<1>());
  }

  // 2. IsSameEntry with a disconnected / unknown transfer token returns
  // kPermissionDenied.
  {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        dangling_token;
    std::ignore = dangling_token.InitWithNewPipeAndPassReceiver();
    base::test::TestFuture<FileSystemAccessErrorPtr, bool> future;
    handle1->IsSameEntry(std::move(dangling_token), future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(future.Get<1>());
  }

  // 3. IsSameEntry with a non-COS FileSystemAccessFileHandleImpl transfer token
  // returns kPermissionDenied.
  {
    storage::FileSystemURL regular_url =
        file_system_context_->CreateCrackedFileSystemURL(
            blink::StorageKey::CreateFirstParty(kOriginA),
            storage::kFileSystemTypeTest,
            base::FilePath::FromUTF8Unsafe("regular.txt"));
    auto allow_grant =
        base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
            FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
            PathInfo());
    FileSystemAccessFileHandleImpl regular_handle(
        fsa_manager_.get(),
        FileSystemAccessManagerImpl::BindingContext(
            blink::StorageKey::CreateFirstParty(kOriginA), kOriginA.GetURL(),
            GlobalRenderFrameHostId()),
        regular_url, "regular.txt",
        FileSystemAccessManagerImpl::SharedHandleState(allow_grant,
                                                       allow_grant));
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        regular_token;
    regular_handle.Transfer(regular_token.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<FileSystemAccessErrorPtr, bool> future;
    handle1->IsSameEntry(std::move(regular_token), future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(future.Get<1>());
  }

  // 4. IsSameEntry with a cross-origin COS transfer token returns
  // kPermissionDenied.
  {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        cross_origin_token;
    cross_origin_handle->Transfer(
        cross_origin_token.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<FileSystemAccessErrorPtr, bool> future;
    handle1->IsSameEntry(std::move(cross_origin_token), future.GetCallback());
    EXPECT_EQ(future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
    EXPECT_FALSE(future.Get<1>());
  }

  // 5. IsSameEntry with same-origin COS tokens returns true when hashes match
  // and false when hashes differ.
  {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token1;
    handle1->Transfer(token1.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessErrorPtr, bool> same_future;
    handle1->IsSameEntry(std::move(token1), same_future.GetCallback());
    EXPECT_EQ(same_future.Get<0>()->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(same_future.Get<1>());

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token2;
    handle2->Transfer(token2.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessErrorPtr, bool> diff_future;
    handle1->IsSameEntry(std::move(token2), diff_future.GetCallback());
    EXPECT_EQ(diff_future.Get<0>()->status, FileSystemAccessStatus::kOk);
    EXPECT_FALSE(diff_future.Get<1>());
  }

  // 6. End-to-end FileSystemAccessManagerImpl token redemption and
  // serialization:
  // - Transfer copies `may_read_` by value (WICG § 4.1): a token transferred
  //   before write commit remains unreadable even after the original handle
  //   commits, whereas a token transferred after commit is readable.
  // - `GetFileHandleFromToken` succeeds for a matching first-party StorageKey
  //   and drops the pipe for cross-origin, third-party, or nonce-partitioned
  //   StorageKeys (`IsValidTransferToken`).
  // - `GetDirectoryHandleFromToken` drops the pipe when given a COS file token.
  // - `FileSystemAccessManagerImpl::SerializeHandle` resolves with empty bytes
  //   `{}` because COS tokens are not `FileSystemURL`-backed, and
  //   `ResolveTransferToken` (URL overload) resolves with `std::nullopt`.
  {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        pre_commit_token;
    handle1->Transfer(pre_commit_token.InitWithNewPipeAndPassReceiver());

    // Write and commit via handle1 so handle1's `may_read_` flips to true.
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    handle1->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kPayload1),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    ASSERT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);

    // Transfer a second token now that handle1 has committed (`may_read_ ==
    // true`).
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        post_commit_token;
    handle1->Transfer(post_commit_token.InitWithNewPipeAndPassReceiver());

    // Bind `FileSystemAccessManager` for first-party `kOriginA`.
    mojo::Remote<blink::mojom::FileSystemAccessManager> fsa_remote_a;
    fsa_manager_->BindReceiver(
        FileSystemAccessManagerImpl::BindingContext(
            blink::StorageKey::CreateFirstParty(kOriginA), kOriginA.GetURL(),
            GlobalRenderFrameHostId()),
        fsa_remote_a.BindNewPipeAndPassReceiver());

    // Redeem `pre_commit_token` via `GetFileHandleFromToken` and verify its
    // reconstructed handle has `may_read == false` (`AsBlob` returns
    // `kPermissionDenied`).
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> redeemed_pre;
    fsa_remote_a->GetFileHandleFromToken(
        std::move(pre_commit_token), redeemed_pre.BindNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        pre_blob_future;
    redeemed_pre->AsBlob(pre_blob_future.GetCallback());
    EXPECT_EQ(pre_blob_future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);

    // Redeem `post_commit_token` via `GetFileHandleFromToken` and verify its
    // reconstructed handle has `may_read == true` (`AsBlob` succeeds and
    // returns the exact payload).
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> redeemed_post;
    fsa_remote_a->GetFileHandleFromToken(
        std::move(post_commit_token),
        redeemed_post.BindNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        post_blob_future;
    redeemed_post->AsBlob(post_blob_future.GetCallback());
    auto [post_error, post_info, post_blob] = post_blob_future.Take();
    EXPECT_EQ(post_error->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(post_blob);
    EXPECT_EQ(ReadBlobContents(std::move(post_blob->blob)), kPayload1);

    // Redeeming a COS token in a cross-origin, third-party, or
    // nonce-partitioned `BindingContext` fails `IsValidTransferToken` and drops
    // the receiver pipe.
    const blink::StorageKey kRejectedRedeemKeys[] = {
        blink::StorageKey::CreateFirstParty(kOriginB),
        blink::StorageKey::Create(kOriginA, net::SchemefulSite(kOriginB),
                                  blink::mojom::AncestorChainBit::kCrossSite),
        blink::StorageKey::CreateWithNonce(kOriginA,
                                           base::UnguessableToken::Create()),
    };
    for (const blink::StorageKey& bad_key : kRejectedRedeemKeys) {
      mojo::Remote<blink::mojom::FileSystemAccessManager> bad_fsa_remote;
      fsa_manager_->BindReceiver(
          FileSystemAccessManagerImpl::BindingContext(
              bad_key, bad_key.origin().GetURL(), GlobalRenderFrameHostId()),
          bad_fsa_remote.BindNewPipeAndPassReceiver());

      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token;
      handle1->Transfer(token.InitWithNewPipeAndPassReceiver());

      mojo::Remote<blink::mojom::FileSystemAccessFileHandle> bad_handle;
      bad_fsa_remote->GetFileHandleFromToken(
          std::move(token), bad_handle.BindNewPipeAndPassReceiver());
      bad_handle.FlushForTesting();
      EXPECT_FALSE(bad_handle.is_connected());
    }

    // Redeeming a COS file token via `GetDirectoryHandleFromToken` fails
    // `IsValidTransferToken` (`token->type() != HandleType::kDirectory`) and
    // drops the directory handle pipe.
    {
      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token;
      handle1->Transfer(token.InitWithNewPipeAndPassReceiver());
      mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> dir_handle;
      fsa_remote_a->GetDirectoryHandleFromToken(
          std::move(token), dir_handle.BindNewPipeAndPassReceiver());
      dir_handle.FlushForTesting();
      EXPECT_FALSE(dir_handle.is_connected());
    }

    // `SerializeHandle` resolves with empty bytes `{}` for a COS token, and
    // `ResolveTransferToken` (the `FileSystemURL` overload) resolves with
    // `std::nullopt`.
    {
      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
          serialize_token;
      handle1->Transfer(serialize_token.InitWithNewPipeAndPassReceiver());
      base::test::TestFuture<const std::vector<uint8_t>&> serialize_future;
      fsa_manager_->SerializeHandle(
          blink::StorageKey::CreateFirstParty(kOriginA),
          std::move(serialize_token), serialize_future.GetCallback());
      EXPECT_TRUE(serialize_future.Get().empty());

      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
          url_token;
      handle1->Transfer(url_token.InitWithNewPipeAndPassReceiver());
      base::test::TestFuture<std::optional<storage::FileSystemURL>> url_future;
      fsa_manager_->ResolveTransferToken(std::move(url_token),
                                         url_future.GetCallback());
      EXPECT_FALSE(url_future.Get().has_value());
    }
  }
}

// =============================================================================
// CrossOriginStorageFileWriterImpl Tests
// =============================================================================

TEST_F(CrossOriginStorageImplTest,
       FileWriterRejectsConcurrentAndPostCloseOperationsWithInvalidState) {
  constexpr std::string_view kPayload = "streamed payload";
  const CrossOriginStorageHash kHash = ComputeHashForString(kPayload);

  bool committed = false;
  CrossOriginStorageFileWriterImpl writer(
      registry()->GetWeakPtr(), kHash, kOriginA, CrossOriginStorageAccessSpec(),
      CreateStagingWriter(),
      base::BindLambdaForTesting([&]() { committed = true; }));

  // Create a DataPipe and keep the producer handle open so the first Write()
  // remains in-flight.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(/*options=*/nullptr, producer, consumer));
  ASSERT_TRUE(mojo::BlockingCopyFromString(std::string(kPayload), producer));

  base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> first_write_future;
  writer.Write(0, std::move(consumer), first_write_future.GetCallback());
  EXPECT_FALSE(first_write_future.IsReady());

  // While `first_write_future` is in-flight (`has_pending_operation()`),
  // concurrent Write, Truncate, and Close calls must immediately reject with
  // kInvalidState.
  {
    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t>
        concurrent_write_future;
    writer.Write(0, CreateDataPipeWithPayload("extra"),
                 concurrent_write_future.GetCallback());
    EXPECT_EQ(concurrent_write_future.Get<0>()->status,
              FileSystemAccessStatus::kInvalidState);
    EXPECT_EQ(concurrent_write_future.Get<1>(), 0u);

    base::test::TestFuture<FileSystemAccessErrorPtr> concurrent_truncate_future;
    writer.Truncate(0, concurrent_truncate_future.GetCallback());
    EXPECT_EQ(concurrent_truncate_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);

    base::test::TestFuture<FileSystemAccessErrorPtr> concurrent_close_future;
    writer.Close(concurrent_close_future.GetCallback());
    EXPECT_EQ(concurrent_close_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);
  }

  // Close the producer handle so the in-flight Write finishes.
  producer.reset();
  ASSERT_EQ(first_write_future.Get<0>()->status, FileSystemAccessStatus::kOk);
  EXPECT_EQ(first_write_future.Get<1>(), kPayload.size());

  // Truncate to current size and then Close().
  {
    base::test::TestFuture<FileSystemAccessErrorPtr> truncate_future;
    writer.Truncate(kPayload.size(), truncate_future.GetCallback());
    ASSERT_EQ(truncate_future.Get()->status, FileSystemAccessStatus::kOk);
  }
  {
    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer.Close(close_future.GetCallback());
    // While Close() is in-flight (`closed_or_aborted_ == true`), calling
    // Abort() must reject with kInvalidState and must NOT cancel the commit.
    base::test::TestFuture<FileSystemAccessErrorPtr> abort_during_close_future;
    writer.Abort(abort_during_close_future.GetCallback());
    EXPECT_EQ(abort_during_close_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);

    ASSERT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);
    EXPECT_TRUE(committed);
  }

  // After Close(), all operations (Write, Truncate, Close, Abort) must reject
  // with kInvalidState.
  {
    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t>
        post_close_write_future;
    writer.Write(0, CreateDataPipeWithPayload("x"),
                 post_close_write_future.GetCallback());
    EXPECT_EQ(post_close_write_future.Get<0>()->status,
              FileSystemAccessStatus::kInvalidState);

    base::test::TestFuture<FileSystemAccessErrorPtr> post_close_truncate_future;
    writer.Truncate(0, post_close_truncate_future.GetCallback());
    EXPECT_EQ(post_close_truncate_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);

    base::test::TestFuture<FileSystemAccessErrorPtr> post_close_close_future;
    writer.Close(post_close_close_future.GetCallback());
    EXPECT_EQ(post_close_close_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);

    base::test::TestFuture<FileSystemAccessErrorPtr> post_close_abort_future;
    writer.Abort(post_close_abort_future.GetCallback());
    EXPECT_EQ(post_close_abort_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);
  }
}

TEST_F(CrossOriginStorageImplTest,
       FileWriterAbortWhileWriteInFlightCancelsWriteAndCleansUpStagingFile) {
  const CrossOriginStorageHash kHash = ComputeHashForString("partial data");

  // 1. Abort() while Write() is in-flight resolves Write() with
  // kOperationAborted, resolves Abort() with kOk, and deletes the staging file.
  {
    base::FilePath staging_path;
    bool committed = false;

    CrossOriginStorageFileWriterImpl writer(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), CreateStagingWriter(&staging_path),
        base::BindLambdaForTesting([&]() { committed = true; }));

    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(4u, producer, consumer));
    ASSERT_EQ(MOJO_RESULT_OK,
              producer->WriteAllData(base::byte_span_from_cstring("part")));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer.Write(0, std::move(consumer), write_future.GetCallback());

    // Wait until the background staging writer drains "part" and parks on
    // MOJO_RESULT_SHOULD_WAIT before calling Abort().
    base::test::TestFuture<MojoResult> drained_future;
    mojo::SimpleWatcher watcher(FROM_HERE,
                                mojo::SimpleWatcher::ArmingPolicy::AUTOMATIC);
    watcher.Watch(producer.get(), MOJO_HANDLE_SIGNAL_WRITABLE,
                  base::BindLambdaForTesting([&](MojoResult result) {
                    if (!drained_future.IsReady()) {
                      drained_future.SetValue(result);
                    }
                  }));
    ASSERT_EQ(drained_future.Get(), MOJO_RESULT_OK);
    watcher.Cancel();

    base::test::TestFuture<FileSystemAccessErrorPtr> abort_future;
    writer.Abort(abort_future.GetCallback());

    ASSERT_EQ(write_future.Get<0>()->status,
              FileSystemAccessStatus::kOperationAborted);
    EXPECT_EQ(write_future.Get<1>(), 0u);
    ASSERT_EQ(abort_future.Get()->status, FileSystemAccessStatus::kOk);
    EXPECT_FALSE(committed);
    EXPECT_FALSE(base::PathExists(staging_path));

    producer.reset();
  }

  // 2. Abort() while Truncate() is in-flight resolves Truncate() with
  // kOperationAborted, resolves Abort() with kOk, and deletes the staging file.
  {
    base::FilePath staging_path;
    bool committed = false;

    CrossOriginStorageFileWriterImpl writer(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), CreateStagingWriter(&staging_path),
        base::BindLambdaForTesting([&]() { committed = true; }));

    base::test::TestFuture<FileSystemAccessErrorPtr> truncate_future;
    writer.Truncate(16, truncate_future.GetCallback());

    base::test::TestFuture<FileSystemAccessErrorPtr> abort_future;
    writer.Abort(abort_future.GetCallback());

    ASSERT_EQ(truncate_future.Get()->status,
              FileSystemAccessStatus::kOperationAborted);
    ASSERT_EQ(abort_future.Get()->status, FileSystemAccessStatus::kOk);
    EXPECT_FALSE(committed);
    EXPECT_FALSE(base::PathExists(staging_path));
  }
}

TEST_F(CrossOriginStorageImplTest,
       FileWriterQuotaExceededOnWriteAndTruncateLatchesClosedState) {
  const CrossOriginStorageHash kHash = ComputeHashForString("123456789");

  // 1. Write exceeding max_size_bytes returns kQuotaExceededError and latches
  // closed_or_aborted_.
  {
    base::SequenceBound<CrossOriginStorageStagingWriter> staging_writer =
        CreateStagingWriter();
    staging_writer
        .AsyncCall(&CrossOriginStorageStagingWriter::SetMaxSizeBytesForTesting)
        .WithArgs(8u);

    CrossOriginStorageFileWriterImpl writer(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), std::move(staging_writer),
        base::DoNothing());

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer.Write(0, CreateDataPipeWithPayload("123456789"),
                 write_future.GetCallback());
    EXPECT_EQ(write_future.Get<0>()->status,
              FileSystemAccessStatus::kQuotaExceededError);
    EXPECT_EQ(write_future.Get<1>(), 0u);

    // Subsequent operations must return kInvalidState because the writer is now
    // closed.
    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer.Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);
  }

  // 2. Truncate exceeding max_size_bytes returns kQuotaExceededError and
  // latches closed_or_aborted_.
  {
    base::SequenceBound<CrossOriginStorageStagingWriter> staging_writer =
        CreateStagingWriter();
    staging_writer
        .AsyncCall(&CrossOriginStorageStagingWriter::SetMaxSizeBytesForTesting)
        .WithArgs(8u);

    CrossOriginStorageFileWriterImpl writer(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), std::move(staging_writer),
        base::DoNothing());

    base::test::TestFuture<FileSystemAccessErrorPtr> truncate_future;
    writer.Truncate(9, truncate_future.GetCallback());
    EXPECT_EQ(truncate_future.Get()->status,
              FileSystemAccessStatus::kQuotaExceededError);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer.Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status,
              FileSystemAccessStatus::kInvalidState);
  }
}

TEST_F(CrossOriginStorageImplTest,
       FileWriterCloseDigestMismatchNullRegistryAndWriterDestruction) {
  constexpr std::string_view kExpectedPayload = "expected payload";
  constexpr std::string_view kWrongPayload = "wrong payload";
  const CrossOriginStorageHash kHash = ComputeHashForString(kExpectedPayload);

  // 1. Digest mismatch on Close() returns kDataError and does not invoke
  // on_write_committed.
  {
    bool committed = false;
    CrossOriginStorageFileWriterImpl writer(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), CreateStagingWriter(),
        base::BindLambdaForTesting([&]() { committed = true; }));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer.Write(0, CreateDataPipeWithPayload(kWrongPayload),
                 write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer.Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status, FileSystemAccessStatus::kDataError);
    EXPECT_FALSE(committed);
  }

  // 2. Null registry on Close() returns kOperationFailed.
  {
    bool committed = false;
    CrossOriginStorageFileWriterImpl writer(
        /*registry=*/nullptr, kHash, kOriginA, CrossOriginStorageAccessSpec(),
        CreateStagingWriter(),
        base::BindLambdaForTesting([&]() { committed = true; }));

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer.Write(0, CreateDataPipeWithPayload(kExpectedPayload),
                 write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer.Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status,
              FileSystemAccessStatus::kOperationFailed);
    EXPECT_FALSE(committed);
  }

  // 3. Destroying the writer after Close() has dispatched Commit() to the
  // registry (so `!self` is true in `OnCommitted`) still invokes
  // `on_write_committed`.
  {
    // Bind `staging_writer` to the current single-thread runner so `Finish()`,
    // `OnStagingFinished`, and `writer.reset()` execute in strict FIFO order on
    // the UI thread before `registry_->Commit()` posts `OnCommitted` back from
    // the registry's background sequence.
    WaitForRegistryInitialization();
    scoped_refptr<base::SequencedTaskRunner> staging_runner =
        base::SingleThreadTaskRunner::GetCurrentDefault();
    base::FilePath staging_dir = browser_context_->GetPath()
                                     .AppendASCII("CrossOriginStorage")
                                     .AppendASCII("staging");
    ASSERT_TRUE(base::CreateDirectory(staging_dir));
    base::FilePath staging_path;
    base::File file =
        base::CreateAndOpenTemporaryFileInDir(staging_dir, &staging_path);
    ASSERT_TRUE(file.IsValid());
    base::SequenceBound<CrossOriginStorageStagingWriter> staging_writer(
        staging_runner, blink::mojom::CrossOriginStorageAlgorithm::kSha256,
        staging_path, std::move(file));

    base::test::TestFuture<void> committed_future;
    auto writer = std::make_unique<CrossOriginStorageFileWriterImpl>(
        registry()->GetWeakPtr(), kHash, kOriginA,
        CrossOriginStorageAccessSpec(), std::move(staging_writer),
        committed_future.GetCallback());

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write_future;
    writer->Write(0, CreateDataPipeWithPayload(kExpectedPayload),
                  write_future.GetCallback());
    ASSERT_EQ(write_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    bool close_callback_ran = false;
    writer->Close(base::BindLambdaForTesting(
        [&](FileSystemAccessErrorPtr) { close_callback_ran = true; }));

    // Queue a task on `staging_runner` after `Finish()` whose reply runs
    // immediately after `OnStagingFinished` has dispatched
    // `registry_->Commit()`, destroying `writer` before `OnCommitted` runs.
    staging_runner->PostTaskAndReply(
        FROM_HERE, base::DoNothing(),
        base::BindLambdaForTesting([&]() { writer.reset(); }));

    ASSERT_TRUE(committed_future.Wait());
    EXPECT_FALSE(writer);
    EXPECT_FALSE(close_callback_ran);
  }
}

TEST_F(CrossOriginStorageImplTest, FileWriterEndToEndCommitFlipsHandleMayRead) {
  constexpr std::string_view kPayload = "hello world";
  const CrossOriginStorageHash kHash = ComputeHashForString(kPayload);

  // 1. Write at offset 0 followed by a non-zero offset write (exercising
  // `needs_rehash_` and `RehashFromDisk()` on `Close()`), and verify committing
  // flips `may_read_` on the handle and produces a blob with exact bytes.
  auto handle_a =
      CreateHandle(kHash, kOriginA, CrossOriginStorageAccessSpec::AnyOrigin(),
                   /*is_writable=*/true, /*may_read=*/false);
  {
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    handle_a->CreateFileWriter(
        /*keep_existing_data=*/false, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);

    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));
    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write1_future;
    writer->Write(0, CreateDataPipeWithPayload("hello XXXXX"),
                  write1_future.GetCallback());
    ASSERT_EQ(write1_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr, uint64_t> write2_future;
    writer->Write(6, CreateDataPipeWithPayload("world"),
                  write2_future.GetCallback());
    ASSERT_EQ(write2_future.Get<0>()->status, FileSystemAccessStatus::kOk);

    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    ASSERT_EQ(close_future.Get()->status, FileSystemAccessStatus::kOk);

    writer.reset();
    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        blob_future;
    handle_a->AsBlob(blob_future.GetCallback());
    auto [blob_err, blob_info, serialized_blob] = blob_future.Take();
    EXPECT_EQ(blob_err->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(serialized_blob);
    EXPECT_EQ(ReadBlobContents(std::move(serialized_blob->blob)), kPayload);
  }

  // 2. Per WICG § 3.3, `FileSystemFileHandle.createWritable()` (implemented in
  // the browser via `CreateFileWriter`) must produce a stream whose contents
  // start empty regardless of `keepExistingData` (`keep_existing_data`), even
  // when `kHash` already has an entry in the registry. Calling `Close()`
  // without writing must fail with kDataError and leave `kOriginB`'s handle
  // unreadable.
  {
    auto handle_b =
        CreateHandle(kHash, kOriginB, CrossOriginStorageAccessSpec::AnyOrigin(),
                     /*is_writable=*/true, /*may_read=*/false);
    base::test::TestFuture<
        FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        writer_future;
    handle_b->CreateFileWriter(
        /*keep_existing_data=*/true, /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
        writer_future.GetCallback());
    auto [writer_err, pending_writer] = writer_future.Take();
    ASSERT_EQ(writer_err->status, FileSystemAccessStatus::kOk);

    mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer(
        std::move(pending_writer));
    base::test::TestFuture<FileSystemAccessErrorPtr> close_future;
    writer->Close(close_future.GetCallback());
    EXPECT_EQ(close_future.Get()->status, FileSystemAccessStatus::kDataError);

    base::test::TestFuture<FileSystemAccessErrorPtr, const base::File::Info&,
                           blink::mojom::SerializedBlobPtr>
        blob_future;
    handle_b->AsBlob(blob_future.GetCallback());
    EXPECT_EQ(blob_future.Get<0>()->status,
              FileSystemAccessStatus::kPermissionDenied);
  }
}

}  // namespace content
