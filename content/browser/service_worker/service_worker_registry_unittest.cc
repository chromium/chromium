// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_registry.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/services/storage/public/mojom/service_worker_database.mojom.h"
#include "components/services/storage/public/mojom/service_worker_storage_control.mojom.h"
#include "components/services/storage/service_worker/service_worker_database.h"
#include "components/services/storage/service_worker/service_worker_storage.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_core_observer.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_utils.h"
#include "net/base/schemeful_site.h"
#include "net/base/test_completion_callback.h"
#include "net/disk_cache/disk_cache.h"
#include "net/http/http_response_headers.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/network/public/cpp/connection_allowlist.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "storage/browser/test/mock_special_storage_policy.h"
#include "storage/browser/test/quota_manager_proxy_sync.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/origin_trials/scoped_test_origin_trial_policy.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_database.mojom-forward.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"

namespace content {

namespace {

using ::testing::Eq;
using ::testing::Pointee;

struct ReadResponseHeadResult {
  int result;
  network::mojom::URLResponseHeadPtr response_head;
  std::optional<mojo_base::BigBuffer> metadata;
};

struct GetStorageUsageForStorageKeyResult {
  blink::ServiceWorkerStatusCode status;
  int64_t usage;
};

storage::mojom::ServiceWorkerResourceRecordPtr CreateResourceRecord(
    int64_t resource_id,
    const GURL& url,
    base::ByteSize size) {
  EXPECT_TRUE(url.is_valid());
  return storage::mojom::ServiceWorkerResourceRecord::New(
      resource_id, url, size, /*sha256_checksum=*/"");
}

storage::mojom::ServiceWorkerRegistrationDataPtr CreateRegistrationData(
    int64_t registration_id,
    int64_t version_id,
    const GURL& scope,
    const blink::StorageKey& key,
    const GURL& script_url,
    const std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>&
        resources) {
  auto data = storage::mojom::ServiceWorkerRegistrationData::New();
  data->registration_id = registration_id;
  data->version_id = version_id;
  data->scope = scope;
  data->key = key;
  data->script = script_url;
  data->navigation_preload_state = blink::mojom::NavigationPreloadState::New();
  data->is_active = true;

  base::ByteSize resources_total_size;
  for (auto& resource : resources) {
    resources_total_size += resource->size.value();
  }
  data->resources_total_size = resources_total_size;

  return data;
}

int WriteResponse(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id,
    const std::string& headers,
    mojo_base::BigBuffer body) {
  mojo::Remote<storage::mojom::ServiceWorkerResourceWriter> writer;
  storage->CreateResourceWriter(id, writer.BindNewPipeAndPassReceiver());

  int rv = 0;
  {
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->request_time = base::Time::Now();
    response_head->response_time = base::Time::Now();
    response_head->headers = new net::HttpResponseHeaders(headers);
    response_head->content_length = body.size();

    base::RunLoop loop;
    writer->WriteResponseHead(std::move(response_head),
                              base::BindLambdaForTesting([&](int result) {
                                rv = result;
                                loop.Quit();
                              }));
    loop.Run();
    if (rv < 0)
      return rv;
  }

  {
    base::RunLoop loop;
    writer->WriteData(std::move(body),
                      base::BindLambdaForTesting([&](int result) {
                        rv = result;
                        loop.Quit();
                      }));
    loop.Run();
  }

  return rv;
}

int WriteStringResponse(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id,
    const std::string& headers,
    const std::string& body) {
  mojo_base::BigBuffer buffer(base::as_byte_span(body));
  return WriteResponse(storage, id, headers, std::move(buffer));
}

int WriteBasicResponse(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id) {
  const char kHttpHeaders[] = "HTTP/1.0 200 HONKYDORY\0Content-Length: 5\0\0";
  const char kHttpBody[] = "Hello";
  std::string headers(kHttpHeaders, std::size(kHttpHeaders));
  return WriteStringResponse(storage, id, headers, std::string(kHttpBody));
}

ReadResponseHeadResult ReadResponseHead(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id) {
  mojo::Remote<storage::mojom::ServiceWorkerResourceReader> reader;
  storage->CreateResourceReader(id, /*sha256_checksum=*/std::nullopt,
                                reader.BindNewPipeAndPassReceiver());

  ReadResponseHeadResult out;
  base::RunLoop loop;
  reader->ReadResponseHead(base::BindLambdaForTesting(
      [&](int result, network::mojom::URLResponseHeadPtr response_head,
          std::optional<mojo_base::BigBuffer> metadata) {
        out.result = result;
        out.response_head = std::move(response_head);
        out.metadata = std::move(metadata);
        loop.Quit();
      }));
  loop.Run();
  return out;
}

bool VerifyBasicResponse(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id,
    bool expected_positive_result) {
  const std::string kExpectedHttpBody("Hello");
  ReadResponseHeadResult out = ReadResponseHead(storage, id);
  if (expected_positive_result)
    EXPECT_LT(0, out.result);
  if (out.result <= 0)
    return false;

  mojo::Remote<storage::mojom::ServiceWorkerResourceReader> reader;
  storage->CreateResourceReader(id, /*sha256_checksum=*/std::nullopt,
                                reader.BindNewPipeAndPassReceiver());

  const int kBigEnough = 512;
  mojo::ScopedDataPipeConsumerHandle data_consumer;
  base::RunLoop loop;
  reader->PrepareReadData(
      kBigEnough,
      base::BindLambdaForTesting([&](mojo::ScopedDataPipeConsumerHandle pipe) {
        data_consumer = std::move(pipe);
        loop.Quit();
      }));
  loop.Run();

  int32_t rv;
  base::RunLoop loop2;
  reader->ReadData(base::BindLambdaForTesting([&](int32_t status) {
    rv = status;
    loop2.Quit();
  }));

  std::string body = ReadDataPipe(std::move(data_consumer));
  loop2.Run();

  EXPECT_EQ(static_cast<int>(kExpectedHttpBody.size()), rv);
  if (rv <= 0)
    return false;

  bool status_match =
      std::string("HONKYDORY") == out.response_head->headers->GetStatusText();
  bool data_match = kExpectedHttpBody == body;

  EXPECT_EQ(out.response_head->headers->GetStatusText(), "HONKYDORY");
  EXPECT_EQ(body, kExpectedHttpBody);
  return status_match && data_match;
}

int WriteResponseMetadata(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id,
    const std::string& metadata) {
  mojo_base::BigBuffer buffer(base::as_byte_span(metadata));

  mojo::Remote<storage::mojom::ServiceWorkerResourceMetadataWriter>
      metadata_writer;
  storage->CreateResourceMetadataWriter(
      id, metadata_writer.BindNewPipeAndPassReceiver());
  int rv = 0;
  base::RunLoop loop;
  metadata_writer->WriteMetadata(std::move(buffer),
                                 base::BindLambdaForTesting([&](int result) {
                                   rv = result;
                                   loop.Quit();
                                 }));
  loop.Run();
  return rv;
}

int WriteMetadata(ServiceWorkerVersion* version,
                  const GURL& url,
                  const std::string& metadata) {
  const std::vector<uint8_t> data(metadata.begin(), metadata.end());
  EXPECT_TRUE(version);
  net::TestCompletionCallback cb;
  version->script_cache_map()->WriteMetadata(url, data, cb.callback());
  return cb.WaitForResult();
}

int ClearMetadata(ServiceWorkerVersion* version, const GURL& url) {
  EXPECT_TRUE(version);
  net::TestCompletionCallback cb;
  version->script_cache_map()->ClearMetadata(url, cb.callback());
  return cb.WaitForResult();
}

bool VerifyResponseMetadata(
    mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage,
    int64_t id,
    const std::string& expected_metadata) {
  mojo::Remote<storage::mojom::ServiceWorkerResourceReader> reader;
  storage->CreateResourceReader(id, /*sha256_checksum=*/std::nullopt,
                                reader.BindNewPipeAndPassReceiver());
  ReadResponseHeadResult out = ReadResponseHead(storage, id);
  if (!out.metadata.has_value())
    return false;
  UNSAFE_TODO(
      EXPECT_EQ(0, memcmp(expected_metadata.data(), out.metadata->data(),
                          expected_metadata.length())));
  return true;
}

}  // namespace

class ServiceWorkerRegistryTest : public testing::Test {
 public:
  ServiceWorkerRegistryTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP) {}

  void SetUp() override {
    CHECK(user_data_directory_.CreateUniqueTempDir());
    user_data_directory_path_ = user_data_directory_.GetPath();
    special_storage_policy_ =
        base::MakeRefCounted<storage::MockSpecialStoragePolicy>();
    InitializeTestHelper();
  }

  void TearDown() override {
    helper_.reset();
    disk_cache::FlushCacheThreadForTesting();
    content::RunAllTasksUntilIdle();
  }

  EmbeddedWorkerTestHelper* helper() { return helper_.get(); }
  ServiceWorkerContextCore* context() { return helper_->context(); }
  ServiceWorkerRegistry& registry() { return context()->registry(); }
  mojo::Remote<storage::mojom::ServiceWorkerStorageControl>& storage_control() {
    return registry().GetRemoteStorageControl();
  }

  storage::MockSpecialStoragePolicy* special_storage_policy() {
    return special_storage_policy_.get();
  }

  storage::QuotaManagerProxy* quota_manager_proxy() {
    return registry().quota_manager_proxy_.get();
  }

  size_t inflight_call_count() { return registry().inflight_calls_.size(); }

  base::LRUCache<blink::StorageKey, std::set<GURL>>&
  registration_scope_cache() {
    return registry().registration_scope_cache_;
  }

  std::set<blink::StorageKey> registration_scope_cache_keys() {
    std::set<blink::StorageKey> keys;
    for (const auto& it : registry().registration_scope_cache_) {
      keys.insert(it.first);
    }
    return keys;
  }

  base::LRUCache<std::pair<GURL, blink::StorageKey>, int64_t>&
  registration_id_cache() {
    return registry().registration_id_cache_;
  }

  std::set<GURL> registration_id_cache_urls() {
    std::set<GURL> set;
    for (const auto& it : registry().registration_id_cache_) {
      set.insert(it.first.first);
    }
    return set;
  }

  void InitializeTestHelper() {
    helper_ = std::make_unique<EmbeddedWorkerTestHelper>(
        user_data_directory_path_, special_storage_policy_.get());
  }

  void SimulateRestart() {
    // Need to reset |helper_| then wait for scheduled tasks to be finished
    // because |helper_| has TestBrowserContext and the dtor schedules storage
    // cleanup tasks.
    helper_.reset();
    base::RunLoop().RunUntilIdle();
    InitializeTestHelper();
  }

  void EnsureRemoteCallsAreExecuted() {
    storage_control().FlushForTesting();
    // ServiceWorkerRegistry has an internal queue for inflight remote calls.
    // Run all tasks until all calls in the queue are executed.
    content::RunAllTasksUntilIdle();
  }

  std::vector<blink::StorageKey> GetRegisteredStorageKeys() {
    std::vector<blink::StorageKey> result;
    base::RunLoop loop;
    registry().GetRegisteredStorageKeys(base::BindLambdaForTesting(
        [&](const std::vector<blink::StorageKey>& storage_keys) {
          result = storage_keys;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode FindRegistrationForClientUrl(
      const GURL& document_url,
      const blink::StorageKey& key,
      scoped_refptr<ServiceWorkerRegistration>& out_registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation, document_url, key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              result = status;
              out_registration = std::move(registration);
              loop.Quit();
            }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode FindRegistrationForScope(
      const GURL& scope,
      const blink::StorageKey& key,
      scoped_refptr<ServiceWorkerRegistration>& out_registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().FindRegistrationForScope(
        scope, key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              result = status;
              out_registration = std::move(registration);
              loop.Quit();
            }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode FindRegistrationForId(
      int64_t registration_id,
      const blink::StorageKey& key,
      scoped_refptr<ServiceWorkerRegistration>& out_registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().FindRegistrationForId(
        registration_id, key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              result = status;
              out_registration = std::move(registration);
              loop.Quit();
            }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode FindRegistrationForIdOnly(
      int64_t registration_id,
      scoped_refptr<ServiceWorkerRegistration>& out_registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().FindRegistrationForIdOnly(
        registration_id,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              result = status;
              out_registration = std::move(registration);
              loop.Quit();
            }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode StoreRegistration(
      scoped_refptr<ServiceWorkerRegistration> registration,
      scoped_refptr<ServiceWorkerVersion> version) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().StoreRegistration(
        registration.get(), version.get(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode DeleteRegistration(
      scoped_refptr<ServiceWorkerRegistration> registration) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().DeleteRegistration(
        registration,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode UpdateToActiveState(
      const ServiceWorkerRegistration* registration) {
    base::RunLoop loop;
    blink::ServiceWorkerStatusCode result;
    registry().UpdateToActiveState(
        registration->id(), registration->key(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode UpdateLastUpdateCheckTime(
      const ServiceWorkerRegistration* registration) {
    base::RunLoop loop;
    blink::ServiceWorkerStatusCode result;
    registry().UpdateLastUpdateCheckTime(
        registration->id(), registration->key(),
        registration->last_update_check(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode UpdateFetchHandlerType(
      const ServiceWorkerRegistration* registration,
      ServiceWorkerVersion::FetchHandlerType fetch_handler_type) {
    base::RunLoop loop;
    blink::ServiceWorkerStatusCode result;
    registry().UpdateFetchHandlerType(
        registration->id(), registration->key(), fetch_handler_type,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode UpdateResourceSha256Checksums(
      const ServiceWorkerRegistration* registration,
      const base::flat_map<int64_t, std::string>& updated_sha256_checksums) {
    base::RunLoop loop;
    blink::ServiceWorkerStatusCode result;
    registry().UpdateResourceSha256Checksums(
        registration->id(), registration->key(), updated_sha256_checksums,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          result = status;
          loop.Quit();
        }));
    loop.Run();
    return result;
  }

  GetStorageUsageForStorageKeyResult GetStorageUsageForStorageKey(
      const blink::StorageKey& key) {
    GetStorageUsageForStorageKeyResult result;
    base::RunLoop loop;
    registry().GetStorageUsageForStorageKey(
        key, base::BindLambdaForTesting(
                 [&](blink::ServiceWorkerStatusCode status, int64_t usage) {
                   result.status = status;
                   result.usage = usage;
                   loop.Quit();
                 }));
    loop.Run();
    return result;
  }

  blink::ServiceWorkerStatusCode GetAllRegistrationsInfos(
      std::vector<ServiceWorkerRegistrationInfo>* registrations) {
    std::optional<blink::ServiceWorkerStatusCode> result;
    base::RunLoop loop;
    registry().GetAllRegistrationsInfos(base::BindLambdaForTesting(
        [&](blink::ServiceWorkerStatusCode status,
            const std::vector<ServiceWorkerRegistrationInfo>& infos) {
          result = status;
          *registrations = infos;
          loop.Quit();
        }));
    EXPECT_FALSE(result.has_value());  // always async
    loop.Run();
    return result.value();
  }

  blink::ServiceWorkerStatusCode GetRegistrationsForStorageKey(
      const blink::StorageKey& key,
      std::vector<scoped_refptr<ServiceWorkerRegistration>>& registrations) {
    blink::ServiceWorkerStatusCode result;
    base::RunLoop loop;
    registry().GetRegistrationsForStorageKey(
        key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                const std::vector<scoped_refptr<ServiceWorkerRegistration>>&
                    found_registrations) {
              result = status;
              registrations = found_registrations;
              loop.Quit();
            }));
    loop.Run();
    return result;
  }

  std::vector<int64_t> GetPurgeableResourceIds() {
    std::vector<int64_t> ids;
    base::RunLoop loop;
    storage_control()->GetPurgeableResourceIdsForTest(
        base::BindLambdaForTesting(
            [&](storage::mojom::ServiceWorkerDatabaseStatus status,
                const std::vector<int64_t>& resource_ids) {
              EXPECT_EQ(status,
                        storage::mojom::ServiceWorkerDatabaseStatus::kOk);
              ids = resource_ids;
              loop.Quit();
            }));
    loop.Run();
    return ids;
  }

  std::vector<int64_t> GetPurgingResources() {
    std::vector<int64_t> ids;
    base::RunLoop loop;
    storage_control()->GetPurgingResourceIdsForTest(base::BindLambdaForTesting(
        [&](storage::mojom::ServiceWorkerDatabaseStatus status,
            const std::vector<int64_t>& resource_ids) {
          EXPECT_EQ(status, storage::mojom::ServiceWorkerDatabaseStatus::kOk);
          ids = resource_ids;
          loop.Quit();
        }));
    loop.Run();
    return ids;
  }

  void StoreRegistrationData(
      storage::mojom::ServiceWorkerRegistrationDataPtr registration_data,
      std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources) {
    base::RunLoop loop;
    storage_control()->StoreRegistration(
        std::move(registration_data), std::move(resources),
        base::BindLambdaForTesting(
            [&](storage::mojom::ServiceWorkerDatabaseStatus status,
                uint64_t /*deleted_resources_size*/) {
              ASSERT_EQ(storage::mojom::ServiceWorkerDatabaseStatus::kOk,
                        status);
              loop.Quit();
            }));
    loop.Run();
  }

  void StoreSyntheticResponseEntry(const blink::StorageKey& key,
                                   const GURL& scope) {
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    response_head->headers->AddHeader("Service-Worker-Synthetic-Response",
                                      "?1");
    response_head->headers->AddHeader("Content-Security-Policy",
                                      "default-src 'self'");
    registry().StoreSyntheticResponseEntry(key, scope,
                                           std::move(response_head));
  }

  storage::mojom::ServiceWorkerSyntheticResponseEntryPtr
  GetSyntheticResponseEntry(const blink::StorageKey& key) {
    base::test::TestFuture<
        storage::mojom::ServiceWorkerDatabaseStatus,
        storage::mojom::ServiceWorkerSyntheticResponseEntryPtr>
        future;
    storage_control()->GetSyntheticResponseEntry(key, future.GetCallback());
    return std::get<1>(future.Take());
  }

  void DeleteSyntheticResponseEntries(
      const std::vector<blink::StorageKey>& keys) {
    base::test::TestFuture<void> future;
    registry().DeleteSyntheticResponseEntries(keys, future.GetCallback());
    EXPECT_TRUE(future.Wait());
  }

  // Publishes `registered_keys` and `synthetic_entries` into
  // `StorageSharedBuffer`, matching what the storage thread writes before its
  // startup Mojo replies reach the registry.
  void PublishStartupSharedBuffer(
      std::vector<blink::StorageKey> registered_keys,
      storage::ServiceWorkerStorage::StorageSharedBuffer::
          SyntheticResponseEntryMap synthetic_entries) {
    registry().storage_shared_buffer().PutRegisteredKeys(
        std::move(registered_keys));
    registry().storage_shared_buffer().PutSyntheticResponseEntries(
        std::move(synthetic_entries));
  }

 private:
  // |user_data_directory_| must be declared first to preserve destructor order.
  base::ScopedTempDir user_data_directory_;
  base::FilePath user_data_directory_path_;

  BrowserTaskEnvironment task_environment_;
  scoped_refptr<storage::MockSpecialStoragePolicy> special_storage_policy_;
  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
};

TEST_F(ServiceWorkerRegistryTest, RegisteredStorageKeyCount) {
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(GetRegisteredStorageKeys().empty());
    histogram_tester.ExpectUniqueSample(
        "ServiceWorker.RegisteredStorageKeyCount", 0, 1);
  }

  std::pair<GURL, GURL> scope_and_script_pairs[] = {
      {GURL("https://www.example.com/scope/"),
       GURL("https://www.example.com/script.js")},
      {GURL("https://www.example.com/scope/foo"),
       GURL("https://www.example.com/script.js")},
      {GURL("https://www.test.com/scope/foobar"),
       GURL("https://www.test.com/script.js")},
      {GURL("https://example.com/scope/"),
       GURL("https://example.com/script.js")},
  };
  std::vector<scoped_refptr<ServiceWorkerRegistration>> registrations;
  int64_t dummy_resource_id = 1;
  for (const auto& pair : scope_and_script_pairs) {
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(pair.first));
    registrations.emplace_back(CreateServiceWorkerRegistrationAndVersion(
        context(), pair.first, pair.second, key, dummy_resource_id));
    ++dummy_resource_id;
  }

  // Store all registrations.
  for (const auto& registration : registrations) {
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
              StoreRegistration(registration, registration->waiting_version()));
  }

  SimulateRestart();

  {
    base::HistogramTester histogram_tester;
    EXPECT_EQ(3UL, GetRegisteredStorageKeys().size());
    histogram_tester.ExpectUniqueSample(
        "ServiceWorker.RegisteredStorageKeyCount", 3, 1);
  }

  // Re-initializing shouldn't re-record the histogram.
  {
    base::HistogramTester histogram_tester;
    EXPECT_EQ(3UL, GetRegisteredStorageKeys().size());
    histogram_tester.ExpectTotalCount("ServiceWorker.RegisteredStorageKeyCount",
                                      0);
  }
}

TEST_F(ServiceWorkerRegistryTest, CreateNewRegistration) {
  EnsureRemoteCallsAreExecuted();

  const GURL kScope("http://www.test.not/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));

  scoped_refptr<ServiceWorkerRegistration> registration;

  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;

  storage::QuotaManagerProxySync quota_manager_proxy_sync(
      quota_manager_proxy());

  base::RunLoop loop;
  registry().CreateNewRegistration(
      std::move(options), kKey, blink::mojom::AncestorFrameType::kNormalFrame,
      base::BindLambdaForTesting(
          [&](scoped_refptr<ServiceWorkerRegistration> new_registration) {
            EXPECT_EQ(new_registration->scope(), kScope);
            registration = new_registration;
            loop.Quit();
          }));
  loop.Run();

  // Check default bucket exists.com.
  ASSERT_OK_AND_ASSIGN(
      storage::BucketInfo result,
      quota_manager_proxy_sync.GetBucket(kKey, storage::kDefaultBucketName));
  EXPECT_EQ(result.name, storage::kDefaultBucketName);
  EXPECT_EQ(result.storage_key, kKey);
  EXPECT_GT(result.id.value(), 0);
}

TEST_F(ServiceWorkerRegistryTest, GetOrCreateBucketError) {
  const GURL kScope("http://www.test.not/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));

  scoped_refptr<ServiceWorkerRegistration> registration;

  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;

  helper()->quota_manager()->SetDisableDatabase(true);
  storage::QuotaManagerProxySync quota_manager_proxy_sync(
      quota_manager_proxy());

  base::RunLoop loop;
  registry().CreateNewRegistration(
      std::move(options), kKey, blink::mojom::AncestorFrameType::kNormalFrame,
      base::BindLambdaForTesting(
          [&](scoped_refptr<ServiceWorkerRegistration> new_registration) {
            EXPECT_EQ(new_registration, nullptr);
            loop.Quit();
          }));
  loop.Run();
}

TEST_F(ServiceWorkerRegistryTest, StoreFindUpdateDeleteRegistration) {
  const GURL kScope("http://www.test.not/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kDocumentUrl("http://www.test.not/scope/document.html");
  const GURL kResource1("http://www.test.not/scope/resource1.js");
  const base::ByteSize kResource1Size = base::ByteSize(1591234);
  const GURL kResource2("http://www.test.not/scope/resource2.js");
  const base::ByteSize kResource2Size = base::ByteSize(51);
  const int64_t kRegistrationId = 0;
  const int64_t kVersionId = 0;
  const base::Time kToday = base::Time::Now();
  const base::Time kYesterday = kToday - base::Days(1);
  std::set<blink::mojom::WebFeature> used_features = {
      blink::mojom::WebFeature::kServiceWorkerControlledPage,
      blink::mojom::WebFeature::kReferrerPolicyHeader,
      blink::mojom::WebFeature::kLocationOrigin};

  scoped_refptr<ServiceWorkerRegistration> found_registration;

  // We shouldn't find anything without having stored anything.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kErrorNotFound,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForId(kRegistrationId, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  // Because nothing was found we shouldn't have notified the quota manager
  // about any accesses.
  EXPECT_EQ(0, helper()->quota_manager_proxy()->notify_bucket_accessed_count());

  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources;
  resources.push_back(CreateResourceRecord(1, kResource1, kResource1Size));
  resources.push_back(CreateResourceRecord(2, kResource2, kResource2Size));

  // Store something.
  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;
  scoped_refptr<ServiceWorkerRegistration> live_registration =
      ServiceWorkerRegistration::Create(
          options, kKey, kRegistrationId, context()->AsWeakPtr(),
          blink::mojom::AncestorFrameType::kNormalFrame);
  scoped_refptr<ServiceWorkerVersion> live_version =
      base::MakeRefCounted<ServiceWorkerVersion>(
          live_registration.get(), kResource1,
          blink::mojom::ScriptType::kClassic, kVersionId,
          mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
          context()->AsWeakPtr(),
          /*creator_network_restrictions_id=*/std::nullopt,
          /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies());
  live_version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  live_version->SetStatus(ServiceWorkerVersion::INSTALLED);
  live_version->script_cache_map()->SetResources(resources);
  live_version->set_used_features(
      std::set<blink::mojom::WebFeature>(used_features));
  network::CrossOriginEmbedderPolicy coep_require_corp;
  coep_require_corp.value =
      network::mojom::CrossOriginEmbedderPolicyValue::kRequireCorp;
  network::ConnectionAllowlists expected_allowlists;
  expected_allowlists.response_url = kResource1;
  network::ConnectionAllowlist enforced_allowlist;
  enforced_allowlist.allowlist = {"http://www.example.com/*"};
  enforced_allowlist.reporting_endpoint = "enforced-ep";
  enforced_allowlist.redirect_behavior =
      network::ConnectionAllowlist::RedirectBehavior::kAllow;
  enforced_allowlist.webrtc_behavior =
      network::ConnectionAllowlist::WebRtcBehavior::kAllow;
  expected_allowlists.enforced = std::move(enforced_allowlist);
  network::ConnectionAllowlist report_only_allowlist;
  report_only_allowlist.allowlist = {"http://www.example.com/api/*"};
  report_only_allowlist.reporting_endpoint = "report-ep";
  expected_allowlists.report_only = std::move(report_only_allowlist);

  PolicyContainerPolicies initial_policies;
  initial_policies.cross_origin_embedder_policy = coep_require_corp;
  initial_policies.connection_allowlists = expected_allowlists;
  auto policy_container_host =
      base::MakeRefCounted<PolicyContainerHost>(std::move(initial_policies));
  live_version->SetPolicyContainerHost(std::move(policy_container_host));
  live_registration->SetWaitingVersion(live_version);
  live_registration->set_last_update_check(kYesterday);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(live_registration, live_version));

  // Should have notified for the store.
  EXPECT_EQ(1, helper()->quota_manager_proxy()->notify_bucket_modified_count());
  // Still shouldn't have notified any accesses.
  EXPECT_EQ(0, helper()->quota_manager_proxy()->notify_bucket_accessed_count());

  // Now we should find it and get the live ptr back immediately.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(1, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  EXPECT_EQ(live_registration, found_registration);
  EXPECT_EQ(kResource1Size + kResource2Size,
            live_registration->resources_total_size());
  EXPECT_EQ(kResource1Size + kResource2Size,
            found_registration->resources_total_size());
  EXPECT_EQ(used_features,
            found_registration->waiting_version()->used_features());
  EXPECT_THAT(
      found_registration->waiting_version()->cross_origin_embedder_policy(),
      Pointee(Eq(coep_require_corp)));
  found_registration = nullptr;

  // But FindRegistrationForScope is always async.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_EQ(2, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  // Can be found by id too.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForId(kRegistrationId, kKey, found_registration));
  EXPECT_EQ(3, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  ASSERT_TRUE(found_registration.get());
  EXPECT_EQ(kRegistrationId, found_registration->id());
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  // Can be found by just the id too.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForIdOnly(kRegistrationId, found_registration));
  EXPECT_EQ(4, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  ASSERT_TRUE(found_registration.get());
  EXPECT_EQ(kRegistrationId, found_registration->id());
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  // Drop the live registration, but keep the version live.
  live_registration = nullptr;

  // Now FindRegistrationForClientUrl should be async.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(5, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  ASSERT_TRUE(found_registration.get());
  EXPECT_EQ(kRegistrationId, found_registration->id());
  EXPECT_TRUE(found_registration->HasOneRef());

  // Check that sizes are populated correctly
  EXPECT_EQ(live_version.get(), found_registration->waiting_version());
  EXPECT_EQ(kResource1Size + kResource2Size,
            found_registration->resources_total_size());
  std::vector<ServiceWorkerRegistrationInfo> all_registrations;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetAllRegistrationsInfos(&all_registrations));
  EXPECT_EQ(1u, all_registrations.size());
  ServiceWorkerRegistrationInfo info = all_registrations[0];
  EXPECT_EQ(kResource1Size + kResource2Size, info.stored_version_size);
  all_registrations.clear();

  // Finding by StorageKey should provide the same result if the StorageKey's
  // origin is kScope.
  std::vector<scoped_refptr<ServiceWorkerRegistration>>
      registrations_for_storage_key;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetRegistrationsForStorageKey(kKey, registrations_for_storage_key));
  EXPECT_EQ(1u, registrations_for_storage_key.size());
  registrations_for_storage_key.clear();

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      GetRegistrationsForStorageKey(
          blink::StorageKey::CreateFromStringForTesting("http://example.com/"),
          registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  found_registration = nullptr;

  // Drop the live version too.
  live_version = nullptr;

  // And FindRegistrationForScope is always async.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_EQ(6, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  ASSERT_TRUE(found_registration.get());
  EXPECT_EQ(kRegistrationId, found_registration->id());
  EXPECT_TRUE(found_registration->HasOneRef());
  EXPECT_FALSE(found_registration->active_version());
  ASSERT_TRUE(found_registration->waiting_version());
  EXPECT_EQ(kYesterday, found_registration->last_update_check());
  EXPECT_EQ(ServiceWorkerVersion::INSTALLED,
            found_registration->waiting_version()->status());
  ASSERT_TRUE(found_registration->waiting_version()->policy_container_host());
  EXPECT_EQ(expected_allowlists, found_registration->waiting_version()
                                     ->policy_container_host()
                                     ->policies()
                                     .connection_allowlists);

  // Update to active and update the last check time.
  scoped_refptr<ServiceWorkerVersion> temp_version =
      found_registration->waiting_version();
  temp_version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  found_registration->SetActiveVersion(temp_version);
  temp_version = nullptr;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            UpdateToActiveState(found_registration.get()));
  found_registration->set_last_update_check(kToday);
  ASSERT_EQ(UpdateLastUpdateCheckTime(found_registration.get()),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(UpdateFetchHandlerType(
                found_registration.get(),
                ServiceWorkerVersion::FetchHandlerType::kEmptyFetchHandler),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(UpdateResourceSha256Checksums(
                found_registration.get(),
                base::flat_map<int64_t, std::string>(
                    {{resources[0]->resource_id, "fakevalue1"},
                     {resources[1]->resource_id, "fakevalue2"}})),
            blink::ServiceWorkerStatusCode::kOk);

  found_registration = nullptr;

  // Trying to update a unstored registration to active should fail.
  scoped_refptr<ServiceWorkerRegistration> unstored_registration =
      ServiceWorkerRegistration::Create(
          options, kKey, kRegistrationId + 1, context()->AsWeakPtr(),
          blink::mojom::AncestorFrameType::kNormalFrame);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            UpdateToActiveState(unstored_registration.get()));
  unstored_registration = nullptr;

  // The Find methods should return a registration with an active version
  // and the expected update time.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(7, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  ASSERT_TRUE(found_registration.get());
  EXPECT_EQ(kRegistrationId, found_registration->id());
  EXPECT_TRUE(found_registration->HasOneRef());
  EXPECT_FALSE(found_registration->waiting_version());
  ASSERT_TRUE(found_registration->active_version());
  EXPECT_EQ(ServiceWorkerVersion::ACTIVATED,
            found_registration->active_version()->status());
  EXPECT_EQ(kToday, found_registration->last_update_check());
  EXPECT_EQ(ServiceWorkerVersion::FetchHandlerType::kEmptyFetchHandler,
            found_registration->active_version()->fetch_handler_type());
  ASSERT_TRUE(found_registration->active_version()->policy_container_host());
  EXPECT_EQ(expected_allowlists, found_registration->active_version()
                                     ->policy_container_host()
                                     ->policies()
                                     .connection_allowlists);

  // Confirm that we only notified a modification once.
  EXPECT_EQ(1, helper()->quota_manager_proxy()->notify_bucket_modified_count());
}

TEST_F(ServiceWorkerRegistryTest, InstallingRegistrationsAreFindable) {
  const GURL kScope("http://www.test.not/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("http://www.test.not/script.js");
  const GURL kDocumentUrl("http://www.test.not/scope/document.html");
  const int64_t kVersionId = 0;

  scoped_refptr<ServiceWorkerRegistration> found_registration;

  // Create an unstored registration.
  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;
  scoped_refptr<ServiceWorkerRegistration> live_registration =
      CreateNewServiceWorkerRegistration(registry(), options, kKey);
  scoped_refptr<ServiceWorkerVersion> live_version = new ServiceWorkerVersion(
      live_registration.get(), kScript, blink::mojom::ScriptType::kClassic,
      kVersionId,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      context()->AsWeakPtr(),
      /*creator_network_restrictions_id=*/std::nullopt,
      /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies());
  live_version->SetStatus(ServiceWorkerVersion::INSTALLING);
  live_registration->SetWaitingVersion(live_version);

  const int64_t kRegistrationId = live_registration->id();

  // Should not be findable, including by GetAllRegistrationsInfos.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForId(kRegistrationId, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForIdOnly(kRegistrationId, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kErrorNotFound,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  std::vector<ServiceWorkerRegistrationInfo> all_registrations;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetAllRegistrationsInfos(&all_registrations));
  EXPECT_TRUE(all_registrations.empty());

  std::vector<scoped_refptr<ServiceWorkerRegistration>>
      registrations_for_storage_key;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetRegistrationsForStorageKey(kKey, registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      GetRegistrationsForStorageKey(
          blink::StorageKey::CreateFromStringForTesting("http://example.com/"),
          registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  // Notify storage of it being installed.
  registry().NotifyInstallingRegistration(live_registration.get());

  // Now should be findable.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForId(kRegistrationId, kKey, found_registration));
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForIdOnly(kRegistrationId, found_registration));
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_EQ(live_registration, found_registration);
  found_registration = nullptr;

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetAllRegistrationsInfos(&all_registrations));
  EXPECT_EQ(1u, all_registrations.size());
  all_registrations.clear();

  // Finding by StorageKey should provide the same result if the StorageKey's
  // origin is kScope.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetRegistrationsForStorageKey(kKey, registrations_for_storage_key));
  EXPECT_EQ(1u, registrations_for_storage_key.size());
  registrations_for_storage_key.clear();

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      GetRegistrationsForStorageKey(
          blink::StorageKey::CreateFromStringForTesting("http://example.com/"),
          registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  // Notify storage of installation no longer happening.
  registry().NotifyDoneInstallingRegistration(
      live_registration.get(), nullptr, blink::ServiceWorkerStatusCode::kOk);

  // Once again, should not be findable.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForId(kRegistrationId, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForIdOnly(kRegistrationId, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kErrorNotFound,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorNotFound,
            FindRegistrationForScope(kScope, kKey, found_registration));
  EXPECT_FALSE(found_registration.get());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetAllRegistrationsInfos(&all_registrations));
  EXPECT_TRUE(all_registrations.empty());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            GetRegistrationsForStorageKey(kKey, registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      GetRegistrationsForStorageKey(
          blink::StorageKey::CreateFromStringForTesting("http://example.com/"),
          registrations_for_storage_key));
  EXPECT_TRUE(registrations_for_storage_key.empty());

  // Installing registrations should not trigger accessed count
  EXPECT_EQ(0, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
}

TEST_F(ServiceWorkerRegistryTest, FindRegistration_LongestScopeMatch) {
  const GURL kDocumentUrl("http://www.example.com/scope/foo");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kDocumentUrl));
  scoped_refptr<ServiceWorkerRegistration> found_registration;

  // Registration for "/scope/".
  const GURL kScope1("http://www.example.com/scope/");
  const GURL kScript1("http://www.example.com/script1.js");
  scoped_refptr<ServiceWorkerRegistration> live_registration1 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope1, kScript1,
                                                kKey,
                                                /*resource_id=*/1);

  // Registration for "/scope/foo".
  const GURL kScope2("http://www.example.com/scope/foo");
  const GURL kScript2("http://www.example.com/script2.js");
  scoped_refptr<ServiceWorkerRegistration> live_registration2 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope2, kScript2,
                                                kKey,
                                                /*resource_id=*/2);

  // Registration for "/scope/foobar".
  const GURL kScope3("http://www.example.com/scope/foobar");
  const GURL kScript3("http://www.example.com/script3.js");
  scoped_refptr<ServiceWorkerRegistration> live_registration3 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope3, kScript3,
                                                kKey,
                                                /*resource_id=*/3);

  // Notify storage of them being installed.
  registry().NotifyInstallingRegistration(live_registration1.get());
  registry().NotifyInstallingRegistration(live_registration2.get());
  registry().NotifyInstallingRegistration(live_registration3.get());

  // Registrations in the installing state shouldn't trigger a modified
  // notification.
  EXPECT_EQ(0, helper()->quota_manager_proxy()->notify_bucket_modified_count());

  // Find a registration among installing ones.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(live_registration2, found_registration);
  found_registration = nullptr;

  // Store registrations.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(live_registration1,
                              live_registration1->waiting_version()));
  EXPECT_EQ(1, helper()->quota_manager_proxy()->notify_bucket_modified_count());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(live_registration2,
                              live_registration2->waiting_version()));
  EXPECT_EQ(2, helper()->quota_manager_proxy()->notify_bucket_modified_count());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(live_registration3,
                              live_registration3->waiting_version()));
  EXPECT_EQ(3, helper()->quota_manager_proxy()->notify_bucket_modified_count());

  // Notify storage of installations no longer happening.
  registry().NotifyDoneInstallingRegistration(
      live_registration1.get(), nullptr, blink::ServiceWorkerStatusCode::kOk);
  registry().NotifyDoneInstallingRegistration(
      live_registration2.get(), nullptr, blink::ServiceWorkerStatusCode::kOk);
  registry().NotifyDoneInstallingRegistration(
      live_registration3.get(), nullptr, blink::ServiceWorkerStatusCode::kOk);

  EXPECT_EQ(0, helper()->quota_manager_proxy()->notify_bucket_accessed_count());

  // Find a registration among installed ones.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      FindRegistrationForClientUrl(kDocumentUrl, kKey, found_registration));
  EXPECT_EQ(1, helper()->quota_manager_proxy()->notify_bucket_accessed_count());
  EXPECT_EQ(live_registration2, found_registration);
}

class ServiceWorkerRegistryMergeTest
    : public ServiceWorkerRegistryTest,
      public testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerRegistryMergeTest,
    testing::Bool(),
    [](const testing::TestParamInfo<ServiceWorkerRegistryMergeTest::ParamType>&
           info) { return info.param ? "EnableMerging" : "DisableMerging"; });

TEST_P(ServiceWorkerRegistryMergeTest, MergeDuplicateFindRegistrationCalls) {
  base::test::ScopedFeatureList scoped_feature_list;
  if (GetParam()) {
    scoped_feature_list.InitAndEnableFeature(
        kServiceWorkerMergeFindRegistrationForClientUrl);
  } else {
    scoped_feature_list.InitAndDisableFeature(
        kServiceWorkerMergeFindRegistrationForClientUrl);
  }
  const GURL kScope("http://www.example.com/scope/");
  const GURL kScript("http://www.example.com/script.js");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);

  ServiceWorkerVersion* version = registration->waiting_version();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(registration, version));

  const int kCallCount = 3;
  int done_count = 0;
  base::RunLoop loop;
  for (int i = 0; i < kCallCount; i++) {
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation, kScope, kKey,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> found_registration) {
              EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
              EXPECT_EQ(registration, found_registration);
              done_count++;
              if (done_count == kCallCount) {
                loop.Quit();
              }
            }));
  }
  if (GetParam()) {
    // When kServiceWorkerMergeFindRegistrationForClientUrl is enabled,
    // Even when FindRegistrationForClientUrl is called 3 times, the in-flight
    // calls of FindRegistrationForClientUrl must be merged into one internally.
    // The following check expects that the
    // `registry()->FindRegistrationForClientUrl()` implementation keeps track
    // of `inflight_call_count()` synchronously.
    EXPECT_EQ(inflight_call_count(), 1U);
  } else {
    // When kServiceWorkerMergeFindRegistrationForClientUrl is disabled,
    // FindRegistrationForClientUrl will never be merged. So
    // inflight_call_count() returns 3 (= kCallCount).
    EXPECT_EQ(inflight_call_count(), base::checked_cast<size_t>(kCallCount));
  }
  loop.Run();
}

class ServiceWorkerScopeAndRegistrationCacheTest
    : public ServiceWorkerRegistryTest {
 public:
  scoped_refptr<ServiceWorkerRegistration> RegisterServiceWorker(
      const GURL& scope,
      const GURL& script,
      int64_t resource_id,
      int expected_registration_scope_cache_size,
      int expected_registration_id_cache_size,
      const base::Location& location = FROM_HERE) {
    scoped_refptr<ServiceWorkerRegistration> registration =
        CreateServiceWorkerRegistrationAndVersion(
            context(), scope, script,
            blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)),
            resource_id);
    ServiceWorkerVersion* version = registration->waiting_version();
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
              StoreRegistration(registration, version))
        << location.ToString();
    EXPECT_EQ(static_cast<size_t>(expected_registration_scope_cache_size),
              registration_scope_cache().size())
        << location.ToString();
    EXPECT_EQ(static_cast<size_t>(expected_registration_id_cache_size),
              registration_id_cache().size())
        << location.ToString();
    return registration;
  }

  void CheckRegistration(
      const GURL& scope,
      blink::ServiceWorkerStatusCode expected_status,
      scoped_refptr<ServiceWorkerRegistration> expected_registration,
      int expected_inflight_call_count,
      int expected_registration_scope_cache_size,
      int expected_registration_id_cache_size,
      const base::Location& location = FROM_HERE) {
    base::RunLoop loop;
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation, scope,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)),
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> found_registration) {
              EXPECT_EQ(expected_status, status) << location.ToString();
              EXPECT_EQ(expected_registration, found_registration)
                  << location.ToString();
              EXPECT_EQ(
                  static_cast<size_t>(expected_registration_scope_cache_size),
                  registration_scope_cache().size())
                  << location.ToString();
              EXPECT_EQ(
                  static_cast<size_t>(expected_registration_id_cache_size),
                  registration_id_cache().size())
                  << location.ToString();
              loop.Quit();
            }));
    EXPECT_EQ(static_cast<size_t>(expected_inflight_call_count),
              inflight_call_count())
        << location.ToString();
    loop.Run();
  }
};

TEST_F(ServiceWorkerScopeAndRegistrationCacheTest, SkipMojoCallIfPossible) {
  const GURL kScript("http://www.example.com/script.js");
  const GURL kScope1("http://www.example.com/scope1/");
  const GURL kScope2("http://www.example.com/scope2/");
  const GURL kOutOfScope("http://www.example.com/");
  const GURL kDifferentOrigin("http://different.origin.com/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope1));
  EXPECT_EQ(kKey,
            blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2)));
  EXPECT_EQ(kKey, blink::StorageKey::CreateFirstParty(
                      url::Origin::Create(kOutOfScope)));
  const blink::StorageKey kDifferentOriginKey =
      blink::StorageKey::CreateFirstParty(
          url::Origin::Create(kDifferentOrigin));
  EXPECT_NE(kKey, kDifferentOriginKey);

  // Register kScope1.
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      RegisterServiceWorker(kScope1, kScript, /*resource_id=*/1,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // FindRegistrationForClientUrl adds a registration_scope_cache entry.
  CheckRegistration(kScope1, blink::ServiceWorkerStatusCode::kOk, registration1,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope1}), registration_id_cache_urls());

  // The second call does not require a mojo API call. Hence
  // expected_inflight_call_count should be 0.
  CheckRegistration(kScope1, blink::ServiceWorkerStatusCode::kOk, registration1,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);

  // Register kScope2. Registering ServiceWorker clears caches.
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      RegisterServiceWorker(kScope2, kScript, /*resource_id=*/2,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // FindRegistrationForClientUrl adds cache entries.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // The second call does not require a mojo API call. Hence
  // expected_inflight_call_count should be 0.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // When registration_scope_cache has an entry for StorageKey, and when scope
  // doesn't match, the FindRegistrationForClientUrl mojo shouldn't be
  // called.
  CheckRegistration(kOutOfScope, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);

  // When registration_scope_cache doesn't have an entry,
  // expected_inflight_call_count should be 1 because we don't know if there is
  // a registration or not. After this call, registration_scope_cache should
  // not have an additional entry for `kDifferentOrigin` because
  // `kDifferentOrigin` does not have any registration.
  EXPECT_EQ(registration_scope_cache().Peek(kDifferentOriginKey),
            registration_scope_cache().end());
  CheckRegistration(kDifferentOrigin,
                    blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(registration_scope_cache().Peek(kDifferentOriginKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // Delete registration1. Deleting ServiceWorker clears caches.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration1));
  EXPECT_TRUE(registration_scope_cache().empty());
  EXPECT_TRUE(registration_id_cache_urls().empty());

  // Delete registration2. Deleting ServiceWorker clears caches.
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration2));
  EXPECT_TRUE(registration_scope_cache().empty());
  EXPECT_TRUE(registration_id_cache_urls().empty());
}

TEST_F(ServiceWorkerScopeAndRegistrationCacheTest,
       RegistrationCacheSizeAndScopeCacheLimitPerKey) {
  const size_t kMaxScopeUrlCount = 2;
  storage::OverrideMaxServiceWorkerScopeUrlCountForTesting(kMaxScopeUrlCount);
  base::ScopedClosureRunner reset(base::BindOnce([]() {
    storage::OverrideMaxServiceWorkerScopeUrlCountForTesting(std::nullopt);
  }));

  // Restart to apply the above feature params.
  SimulateRestart();
  {
    base::LRUCache<blink::StorageKey, std::set<GURL>>
        registration_scope_cache_for_testing(/*max_size=*/2);
    registration_scope_cache().Swap(registration_scope_cache_for_testing);

    base::LRUCache<std::pair<GURL, blink::StorageKey>, int64_t>
        registration_id_cache_for_testing(/*max_size=*/1);
    registration_id_cache().Swap(registration_id_cache_for_testing);
  }
  EXPECT_EQ(2U, registration_scope_cache().max_size());
  EXPECT_EQ(1U, registration_id_cache().max_size());

  const GURL kScript("http://www.example.com/script.js");
  const GURL kScope1("http://www.example.com/scope1/");
  const GURL kScope2("http://www.example.com/scope2/");
  const GURL kScope3("http://www.example.com/scope3/");
  const GURL kOutOfScope("http://www.example.com/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope1));
  EXPECT_EQ(kKey,
            blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2)));
  EXPECT_EQ(kKey,
            blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope3)));
  EXPECT_EQ(kKey, blink::StorageKey::CreateFirstParty(
                      url::Origin::Create(kOutOfScope)));

  // Register kScope1.
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      RegisterServiceWorker(kScope1, kScript, /*resource_id=*/1,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // Check registration for kScope1.
  CheckRegistration(kScope1, blink::ServiceWorkerStatusCode::kOk, registration1,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope1}), registration_id_cache_urls());

  // The second call does not require a mojo API call. Hence
  // expected_inflight_call_count should be 0.
  CheckRegistration(kScope1, blink::ServiceWorkerStatusCode::kOk, registration1,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope1}), registration_id_cache_urls());

  // Confirm that finding kOutOfScope don't trigger mojo call.
  CheckRegistration(kOutOfScope, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);

  // Register kScope2. Registering ServiceWorker clears caches.
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      RegisterServiceWorker(kScope2, kScript, /*resource_id=*/2,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // Check registration for kScope2.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  // Since registration_id_cache is size=1 LRU cache, the kScope1 will be
  // removed from cache, and kScope2 will be stored instead.
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // The second call does not require a mojo API call. Hence
  // expected_inflight_call_count should be 0.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // Since kScop1 is already removed from registration_id_cache,
  // expected_inflight_call_count must be 1.
  CheckRegistration(kScope1, blink::ServiceWorkerStatusCode::kOk, registration1,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  // kScope2 must be removed, and kScope1 must be cached instead.
  EXPECT_EQ(std::set<GURL>({kScope1}), registration_id_cache_urls());

  // Confirm that finding kOutOfScope doesn't trigger mojo call.
  CheckRegistration(kOutOfScope, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);

  // Register kScope3. Registering ServiceWorker clears caches.
  scoped_refptr<ServiceWorkerRegistration> registration3 =
      RegisterServiceWorker(kScope3, kScript, /*resource_id=*/3,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // Confirm that finding kOutOfScope doesn't trigger mojo call.
  CheckRegistration(kOutOfScope, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/0,
                    /*expected_registration_id_cache_size=*/0);

  // Check registration for kScope3. This time, the scope count exceeds
  // the kMaxScopeUrlCount, and the scope_cache will be
  // cleared.
  CheckRegistration(kScope3, blink::ServiceWorkerStatusCode::kOk, registration3,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/0,
                    /*expected_registration_id_cache_size=*/1);

  // Confirm that finding kOutOfScope triggers mojo call. The scope
  // cache must be empty because the scope count exceeds the
  // kMaxScopeUrlCount.
  CheckRegistration(kOutOfScope, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    /*expected_registration=*/nullptr,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/0,
                    /*expected_registration_id_cache_size=*/0);
}

TEST_F(ServiceWorkerScopeAndRegistrationCacheTest, CanHandleNewRegistration) {
  const GURL kScript("http://www.example.com/script.js");
  const GURL kScope1("http://www.example.com/scope/");
  const GURL kScope2("http://www.example.com/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope1));
  EXPECT_EQ(kKey,
            blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2)));

  // Register kScope1.
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      RegisterServiceWorker(kScope1, kScript, /*resource_id=*/1,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // Finding kScope2 ends up with kErrorNotFound, but adds a
  // registration_scope_cache entry.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    nullptr,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/0);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1}),
            registration_scope_cache().Peek(kKey)->second);

  // Confirm that finding kScope2 doesn't call mojo function for the 2nd time.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kErrorNotFound,
                    nullptr,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/0);

  // Register kScope2. Registering ServiceWorker clears caches.
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      RegisterServiceWorker(kScope2, kScript, /*resource_id=*/2,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // New registration clears `registration_scope_cache`.
  EXPECT_EQ(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());

  // kScope2 must be found.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());

  // The second call does not require a mojo API call. Hence
  // expected_inflight_call_count should be 0.
  CheckRegistration(kScope2, blink::ServiceWorkerStatusCode::kOk, registration2,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kScope1, kScope2}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_EQ(std::set<GURL>({kScope2}), registration_id_cache_urls());
}

TEST_F(ServiceWorkerScopeAndRegistrationCacheTest,
       ServiceWorkerScopeCacheLimit) {
  // Restart to apply the above feature params.
  SimulateRestart();
  {
    base::LRUCache<blink::StorageKey, std::set<GURL>>
        registration_scope_cache_for_testing(2);
    registration_scope_cache().Swap(registration_scope_cache_for_testing);
  }
  EXPECT_EQ(2U, registration_scope_cache().max_size());

  // const GURL("http://www.example.com/script.js");
  const GURL kOriginA("http://a.com/");
  const GURL kOriginB("http://b.com/");
  const GURL kOriginC("http://c.com/");
  const blink::StorageKey kKeyA =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kOriginA));
  const blink::StorageKey kKeyB =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kOriginB));
  const blink::StorageKey kKeyC =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kOriginC));

  scoped_refptr<ServiceWorkerRegistration> registration_a =
      RegisterServiceWorker(kOriginA, GURL("http://a.com/script.js"),
                            /*resource_id=*/1,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  scoped_refptr<ServiceWorkerRegistration> registration_b =
      RegisterServiceWorker(kOriginB, GURL("http://b.com/script.js"),
                            /*resource_id=*/2,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  scoped_refptr<ServiceWorkerRegistration> registration_c =
      RegisterServiceWorker(kOriginC, GURL("http://c.com/script.js"),
                            /*resource_id=*/3,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);

  // Check registration for kOriginA.
  CheckRegistration(kOriginA, blink::ServiceWorkerStatusCode::kOk,
                    registration_a,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(std::set<blink::StorageKey>({kKeyA}),
            registration_scope_cache_keys());

  // Check registration for kOriginB.
  CheckRegistration(kOriginB, blink::ServiceWorkerStatusCode::kOk,
                    registration_b,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/2,
                    /*expected_registration_id_cache_size=*/2);
  EXPECT_EQ(std::set<blink::StorageKey>({kKeyA, kKeyB}),
            registration_scope_cache_keys());

  // Check registration for kOriginC.
  CheckRegistration(kOriginC, blink::ServiceWorkerStatusCode::kOk,
                    registration_c,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/2,
                    /*expected_registration_id_cache_size=*/3);
  EXPECT_EQ(std::set<blink::StorageKey>({kKeyB, kKeyC}),
            registration_scope_cache_keys());

  // Check registration for kOriginB.
  CheckRegistration(kOriginB, blink::ServiceWorkerStatusCode::kOk,
                    registration_b,
                    /*expected_inflight_call_count=*/0,
                    /*expected_registration_scope_cache_size=*/2,
                    /*expected_registration_id_cache_size=*/3);
  EXPECT_EQ(std::set<blink::StorageKey>({kKeyB, kKeyC}),
            registration_scope_cache_keys());

  // Check registration for kOriginA.
  CheckRegistration(kOriginA, blink::ServiceWorkerStatusCode::kOk,
                    registration_a,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/2,
                    /*expected_registration_id_cache_size=*/3);
  EXPECT_EQ(std::set<blink::StorageKey>({kKeyA, kKeyB}),
            registration_scope_cache_keys());
}

// Verifies that real stored service worker registrations always take priority
// over synthetic registrations even when `registration_scope_cache_` or
// `registration_id_cache_` is cold, while preserving the zero-IPC fast path for
// origins or scopes without matching real registrations (crbug.com/582423396).
TEST_F(ServiceWorkerScopeAndRegistrationCacheTest,
       RealRegistrationPrioritizedOverSyntheticResponse) {
  class SyntheticResponseBrowserClient : public TestContentBrowserClient {
   public:
    bool IsServiceWorkerSyntheticResponseAllowed(BrowserContext*,
                                                 const GURL& url) override {
      return url.GetPath().starts_with("/target");
    }
  };

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kServiceWorkerSyntheticResponse);
  SyntheticResponseBrowserClient test_browser_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&test_browser_client);
  base::ScopedClosureRunner restore_client(base::BindLambdaForTesting(
      [&]() { SetBrowserClientForTesting(old_browser_client); }));

  registry().WaitForRegistrationsInitializedForTest();

  auto find_for_navigation = [&](const GURL& url, const blink::StorageKey& key,
                                 size_t expected_inflight_delta)
      -> scoped_refptr<ServiceWorkerRegistration> {
    const size_t initial_inflight = inflight_call_count();
    scoped_refptr<ServiceWorkerRegistration> result;
    base::RunLoop loop;
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNavigation, url, key,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> found) {
              EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
              result = std::move(found);
              loop.Quit();
            }));
    EXPECT_EQ(initial_inflight + expected_inflight_delta,
              inflight_call_count());
    loop.Run();
    return result;
  };

  // 1. Origin with zero stored registrations takes the synchronous zero-IPC
  // synthetic registration path without populating scope/id caches.
  const GURL kNoSwUrl("https://no-sw.example.com/target/page?q=1");
  const blink::StorageKey kNoSwKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kNoSwUrl));
  scoped_refptr<ServiceWorkerRegistration> no_sw_found =
      find_for_navigation(kNoSwUrl, kNoSwKey, /*expected_inflight_delta=*/0u);
  ASSERT_TRUE(no_sw_found);
  EXPECT_LE(no_sw_found->id(),
            blink::mojom::kSyntheticResponseServiceWorkerRegistrationId);
  EXPECT_TRUE(registration_scope_cache().empty());
  EXPECT_TRUE(registration_id_cache().empty());

  // 2. Origin with a stored real registration on a non-matching scope
  // (`/other/`): first lookup on `/target/page` queries storage once to
  // populate `registration_scope_cache_` and falls back to a synthetic
  // registration without poisoning `registration_id_cache_`; the second lookup
  // skips Mojo via `no_registration`.
  const GURL kScript("https://www.example.com/script.js");
  const GURL kOtherScope("https://www.example.com/other/");
  const GURL kMatchingScope("https://www.example.com/target");
  const GURL kEligibleUrl1("https://www.example.com/target/page?q=1");
  const GURL kEligibleUrl2("https://www.example.com/target/page?q=2");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kEligibleUrl1));

  scoped_refptr<ServiceWorkerRegistration> other_registration =
      RegisterServiceWorker(kOtherScope, kScript, /*resource_id=*/1,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);
  ASSERT_TRUE(other_registration);

  scoped_refptr<ServiceWorkerRegistration> cold_fallback =
      find_for_navigation(kEligibleUrl1, kKey, /*expected_inflight_delta=*/1u);
  ASSERT_TRUE(cold_fallback);
  EXPECT_LE(cold_fallback->id(),
            blink::mojom::kSyntheticResponseServiceWorkerRegistrationId);
  ASSERT_NE(registration_scope_cache().Peek(kKey),
            registration_scope_cache().end());
  EXPECT_EQ(std::set<GURL>({kOtherScope}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_TRUE(registration_id_cache().empty());

  scoped_refptr<ServiceWorkerRegistration> warm_fallback =
      find_for_navigation(kEligibleUrl2, kKey, /*expected_inflight_delta=*/0u);
  ASSERT_TRUE(warm_fallback);
  EXPECT_LE(warm_fallback->id(),
            blink::mojom::kSyntheticResponseServiceWorkerRegistrationId);
  EXPECT_EQ(std::set<GURL>({kOtherScope}),
            registration_scope_cache().Peek(kKey)->second);
  EXPECT_TRUE(registration_id_cache().empty());

  // 3. Register a real service worker whose scope covers `kEligibleUrl1`.
  // Both when `registration_scope_cache_` is cold and when `matched_scope` hits
  // while `registration_id_cache_` misses, lookup must return the real
  // registration rather than a synthetic one.
  scoped_refptr<ServiceWorkerRegistration> matching_registration =
      RegisterServiceWorker(kMatchingScope, kScript, /*resource_id=*/2,
                            /*expected_registration_scope_cache_size=*/0,
                            /*expected_registration_id_cache_size=*/0);
  const int64_t real_registration_id = matching_registration->id();
  ASSERT_GE(real_registration_id, 0);

  CheckRegistration(kEligibleUrl1, blink::ServiceWorkerStatusCode::kOk,
                    matching_registration,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(real_registration_id,
            registration_id_cache().Peek({kMatchingScope, kKey})->second);

  // Evict `registration_id_cache_` while keeping `registration_scope_cache_`
  // warm (`matched_scope` hit, id-cache miss).
  registration_id_cache().Clear();
  CheckRegistration(kEligibleUrl1, blink::ServiceWorkerStatusCode::kOk,
                    matching_registration,
                    /*expected_inflight_call_count=*/1,
                    /*expected_registration_scope_cache_size=*/1,
                    /*expected_registration_id_cache_size=*/1);
  EXPECT_EQ(real_registration_id,
            registration_id_cache().Peek({kMatchingScope, kKey})->second);

  // 4. Simulate a cold restart before `registrations_initialized_` completes;
  // lookup must still query storage and return the stored real registration.
  other_registration.reset();
  matching_registration.reset();
  SimulateRestart();
  scoped_refptr<ServiceWorkerRegistration> restart_found =
      find_for_navigation(kEligibleUrl1, kKey, /*expected_inflight_delta=*/1u);
  ASSERT_TRUE(restart_found);
  EXPECT_EQ(real_registration_id, restart_found->id());
}

// Tests that fields of ServiceWorkerRegistrationInfo are filled correctly.
TEST_F(ServiceWorkerRegistryTest, RegistrationInfoFields) {
  const GURL kScope("http://www.example.com/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("http://www.example.com/script1.js");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);

  // Set some fields to check ServiceWorkerStorage serializes/deserializes
  // these fields correctly.
  registration->SetUpdateViaCache(
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  registration->EnableNavigationPreload(true);
  registration->SetNavigationPreloadHeader("header");

  registry().NotifyInstallingRegistration(registration.get());
  ASSERT_EQ(StoreRegistration(registration, registration->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);

  std::vector<ServiceWorkerRegistrationInfo> all_registrations;
  EXPECT_EQ(GetAllRegistrationsInfos(&all_registrations),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_EQ(all_registrations.size(), 1UL);

  ServiceWorkerRegistrationInfo info = all_registrations[0];
  EXPECT_EQ(info.scope, registration->scope());
  EXPECT_EQ(info.key, registration->key());
  EXPECT_EQ(info.update_via_cache, registration->update_via_cache());
  EXPECT_EQ(info.registration_id, registration->id());
  EXPECT_EQ(info.navigation_preload_enabled,
            registration->navigation_preload_state().enabled);
  EXPECT_EQ(info.navigation_preload_header_length,
            registration->navigation_preload_state().header.size());
}

TEST_F(ServiceWorkerRegistryTest, OriginTrialsAbsentEntryAndEmptyEntry) {
  const GURL origin1("http://www1.example.com");
  const blink::StorageKey key1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(origin1));
  const GURL scope1("http://www1.example.com/foo/");
  const GURL script1(origin1.spec() + "/script.js");
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources1;
  resources1.push_back(CreateResourceRecord(1, script1, base::ByteSize(100)));
  storage::mojom::ServiceWorkerRegistrationDataPtr data1 =
      CreateRegistrationData(
          /*registration_id=*/100,
          /*version_id=*/1000,
          /*scope=*/scope1,
          /*key=*/key1,
          /*script_url=*/script1, resources1);
  // Don't set origin_trial_tokens to simulate old database entry.
  StoreRegistrationData(std::move(data1), std::move(resources1));

  const GURL origin2("http://www2.example.com");
  const blink::StorageKey key2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(origin2));
  const GURL scope2("http://www2.example.com/foo/");
  const GURL script2(origin2.spec() + "/script.js");
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources2;
  resources2.push_back(CreateResourceRecord(2, script2, base::ByteSize(200)));
  storage::mojom::ServiceWorkerRegistrationDataPtr data2 =
      CreateRegistrationData(
          /*registration_id=*/200,
          /*version_id=*/2000,
          /*scope=*/scope2,
          /*key=*/key2,
          /*script_url=*/script2, resources2);
  // Set empty origin_trial_tokens.
  data2->origin_trial_tokens = blink::TrialTokenValidator::FeatureToTokensMap();
  StoreRegistrationData(std::move(data2), std::move(resources2));

  scoped_refptr<ServiceWorkerRegistration> found_registration;

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(scope1, key1, found_registration));
  ASSERT_TRUE(found_registration->active_version());
  // origin_trial_tokens must be unset.
  EXPECT_FALSE(found_registration->active_version()->origin_trial_tokens());

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(scope2, key2, found_registration));
  ASSERT_TRUE(found_registration->active_version());
  // Empty origin_trial_tokens must exist.
  ASSERT_TRUE(found_registration->active_version()->origin_trial_tokens());
  EXPECT_TRUE(
      found_registration->active_version()->origin_trial_tokens()->empty());
}

// Tests loading a registration that has no navigation preload state.
TEST_F(ServiceWorkerRegistryTest, AbsentNavigationPreloadState) {
  const GURL origin1("http://www1.example.com");
  const blink::StorageKey key1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(origin1));
  const GURL scope1("http://www1.example.com/foo/");
  const GURL script1(origin1.spec() + "/script.js");
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources1;
  resources1.push_back(CreateResourceRecord(1, script1, base::ByteSize(100)));
  storage::mojom::ServiceWorkerRegistrationDataPtr data1 =
      CreateRegistrationData(
          /*registration_id=*/100,
          /*version_id=*/1000,
          /*scope=*/scope1,
          /*key=*/key1,
          /*script_url=*/script1, resources1);
  // Don't set navigation preload state to simulate old database entry.
  StoreRegistrationData(std::move(data1), std::move(resources1));

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(scope1, key1, found_registration));
  const blink::mojom::NavigationPreloadState& registration_state =
      found_registration->navigation_preload_state();
  EXPECT_FALSE(registration_state.enabled);
  EXPECT_EQ("true", registration_state.header);
  ASSERT_TRUE(found_registration->active_version());
  const blink::mojom::NavigationPreloadState& state =
      found_registration->active_version()->navigation_preload_state();
  EXPECT_FALSE(state.enabled);
  EXPECT_EQ("true", state.header);
}

// Tests loading a registration with an enabled navigation preload state, as
// well as a custom header value.
TEST_F(ServiceWorkerRegistryTest, EnabledNavigationPreloadState) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");
  const std::string kHeaderValue("custom header value");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);
  registration->EnableNavigationPreload(true);
  registration->SetNavigationPreloadHeader(kHeaderValue);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  const blink::mojom::NavigationPreloadState& registration_state =
      found_registration->navigation_preload_state();
  EXPECT_TRUE(registration_state.enabled);
  EXPECT_EQ(registration_state.header, kHeaderValue);
  ASSERT_TRUE(found_registration->active_version());
  const blink::mojom::NavigationPreloadState& state =
      found_registration->active_version()->navigation_preload_state();
  EXPECT_TRUE(state.enabled);
  EXPECT_EQ(state.header, kHeaderValue);
}

// Tests storing the script response time for DevTools.
TEST_F(ServiceWorkerRegistryTest, ScriptResponseTime) {
  // Make a registration.
  const GURL kScope("https://example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://example.com/script.js");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();

  // Give it a main script response info.
  network::mojom::URLResponseHead response_head;
  response_head.headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  response_head.response_time =
      base::Time::FromMillisecondsSinceUnixEpoch(19940123);
  version->SetMainScriptResponse(
      std::make_unique<ServiceWorkerVersion::MainScriptResponse>(
          response_head));
  EXPECT_TRUE(version->main_script_response_);
  EXPECT_EQ(response_head.response_time,
            version->script_response_time_for_devtools_);
  EXPECT_EQ(response_head.response_time,
            version->GetInfo().script_response_time);

  // Store the registration.
  EXPECT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  // Read the registration. The main script's response time should be gettable.
  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(kScope, kKey, found_registration));
  ASSERT_TRUE(found_registration);
  auto* waiting_version = found_registration->waiting_version();
  ASSERT_TRUE(waiting_version);
  EXPECT_FALSE(waiting_version->main_script_response_);
  EXPECT_EQ(response_head.response_time,
            waiting_version->script_response_time_for_devtools_);
  EXPECT_EQ(response_head.response_time,
            waiting_version->GetInfo().script_response_time);
}

// Tests loading a registration with a disabled navigation preload
// state.
TEST_F(ServiceWorkerRegistryTest, DisabledNavigationPreloadState) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);
  registration->EnableNavigationPreload(false);

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(registration, version));

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(kScope, kKey, found_registration));
  const blink::mojom::NavigationPreloadState& registration_state =
      found_registration->navigation_preload_state();
  EXPECT_FALSE(registration_state.enabled);
  EXPECT_EQ("true", registration_state.header);
  ASSERT_TRUE(found_registration->active_version());
  const blink::mojom::NavigationPreloadState& state =
      found_registration->active_version()->navigation_preload_state();
  EXPECT_FALSE(state.enabled);
  EXPECT_EQ("true", state.header);
}

// Tests that storage policy changes are observed.
TEST_F(ServiceWorkerRegistryTest, StoragePolicyChange) {
  const GURL kScope("http://www.example.com/scope/");
  const GURL kScriptUrl("http://www.example.com/script.js");
  const auto kOrigin(url::Origin::Create(kScope));
  const blink::StorageKey kKey = blink::StorageKey::CreateFirstParty(kOrigin);

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScriptUrl,
                                                kKey,
                                                /*resource_id=*/1);

  ASSERT_EQ(StoreRegistration(registration, registration->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_FALSE(registry().ShouldPurgeOnShutdownForTesting(kKey));

  {
    // Update storage policy to mark the origin should be purged on shutdown.
    special_storage_policy()->AddSessionOnly(kOrigin.GetURL());
    special_storage_policy()->NotifyPolicyChanged();
    base::RunLoop().RunUntilIdle();
  }

  EXPECT_TRUE(registry().ShouldPurgeOnShutdownForTesting(kKey));
}

// Tests that callbacks of storage operations are always called even when the
// remote storage is disconnected.
TEST_F(ServiceWorkerRegistryTest, RemoteStorageDisconnection) {
  const GURL kScope("http://www.example.com/scope/");
  const GURL kScriptUrl("http://www.example.com/script.js");
  const auto kOrigin(url::Origin::Create(kScope));
  const blink::StorageKey kKey = blink::StorageKey::CreateFirstParty(kOrigin);

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScriptUrl,
                                                kKey,
                                                /*resource_id=*/1);

  ASSERT_EQ(StoreRegistration(registration, registration->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);

  GetStorageUsageForStorageKeyResult result =
      GetStorageUsageForStorageKey(kKey);
  ASSERT_EQ(result.status, blink::ServiceWorkerStatusCode::kOk);

  // This will disconnect mojo connection of the remote storage.
  helper()->SimulateStorageRestartForTesting();

  // The connection should be recovered and inflight calls should be retried
  // automatically.
  result = GetStorageUsageForStorageKey(kKey);
  ASSERT_EQ(result.status, blink::ServiceWorkerStatusCode::kOk);
  result = GetStorageUsageForStorageKey(kKey);
  ASSERT_EQ(result.status, blink::ServiceWorkerStatusCode::kOk);
}

// Tests that inflight remote calls are retried after the remote storage is
// restarted.
TEST_F(ServiceWorkerRegistryTest, RetryInflightCalls) {
  EnsureRemoteCallsAreExecuted();

  const GURL kScope1("https://www.example.com/scope/");
  const GURL kScriptUrl1("https://www.example.com/script.js");
  const blink::StorageKey kKey1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope1));
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope1, kScriptUrl1,
                                                kKey1,
                                                /*resource_id=*/1);

  const GURL kScope2("https://www2.example.com/scope/foo");
  const GURL kScriptUrl2("https://www2.example.com/foo/script.js");
  const blink::StorageKey kKey2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2));
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope2, kScriptUrl2,
                                                kKey2,
                                                /*resource_id=*/2);

  // Store two registrations. Restart the remote storage several times.
  {
    helper()->SimulateStorageRestartForTesting();

    base::RunLoop loop1;
    registry().StoreRegistration(
        registration1.get(), registration1->waiting_version(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop1.Quit();
        }));

    helper()->SimulateStorageRestartForTesting();

    base::RunLoop loop2;
    registry().StoreRegistration(
        registration2.get(), registration2->waiting_version(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop2.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 2U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Get registered storage keys.
  {
    base::RunLoop loop;
    registry().GetRegisteredStorageKeys(base::BindLambdaForTesting(
        [&](const std::vector<blink::StorageKey>& storage_keys) {
          EXPECT_THAT(storage_keys,
                      testing::UnorderedElementsAreArray({kKey1, kKey2}));
          loop.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 1U);
    helper()->SimulateStorageRestartForTesting();

    loop.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Finding registrations stored in the previous block.
  {
    base::RunLoop loop1;
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation, kScope1, kKey1,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> found_registration) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
              EXPECT_EQ(found_registration, registration1);
              loop1.Quit();
            }));

    base::RunLoop loop2;
    const GURL kNotInScope("http://www.example.com/not-in-scope");
    registry().FindRegistrationForScope(
        kNotInScope,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(kNotInScope)),
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                scoped_refptr<ServiceWorkerRegistration> found_registration) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorNotFound);
              EXPECT_EQ(found_registration, nullptr);
              loop2.Quit();
            }));

    EXPECT_EQ(inflight_call_count(), 2U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Get both of the registrations by these APIs.
  {
    base::RunLoop loop1;
    registry().GetRegistrationsForStorageKey(
        kKey1,
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                const std::vector<scoped_refptr<ServiceWorkerRegistration>>&
                    registrations) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
              EXPECT_EQ(registrations.size(), 1U);
              loop1.Quit();
            }));

    base::RunLoop loop2;
    registry().GetAllRegistrationsInfos(base::BindLambdaForTesting(
        [&](blink::ServiceWorkerStatusCode status,
            const std::vector<ServiceWorkerRegistrationInfo>& registrations) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          EXPECT_EQ(registrations.size(), 2U);
          loop2.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 2U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Delete `registrations` from the storage.
  {
    base::RunLoop loop;
    registry().DeleteRegistration(
        registration2,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 1U);
    helper()->SimulateStorageRestartForTesting();

    loop.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Update fields of `registration1` in the storage.
  {
    base::RunLoop loop1;
    registry().UpdateToActiveState(
        registration1->id(), kKey1,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop1.Quit();
        }));

    base::RunLoop loop2;
    registry().UpdateLastUpdateCheckTime(
        registration1->id(), kKey1, base::Time::Now(),
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop2.Quit();
        }));

    base::RunLoop loop3;
    registry().UpdateNavigationPreloadEnabled(
        registration1->id(), kKey1, /*enable=*/true,
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop3.Quit();
        }));

    base::RunLoop loop4;
    registry().UpdateNavigationPreloadHeader(
        registration1->id(), kKey1, "header",
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop4.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 4U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    loop3.Run();
    loop4.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }
}

// Tests that FindRegistrationForId methods are retried after the remote storage
// is restarted. Separated from other FindRegistration method tests because
// these methods skip remote calls when live registrations are alive.
TEST_F(ServiceWorkerRegistryTest, RetryInflightCalls_FindRegistrationForId) {
  // Prerequisite: Store two registrations.
  const GURL origin1("https://www.example.com");
  const blink::StorageKey key1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(origin1));
  const GURL scope1("https://www.example.com/foo/");
  const GURL script1(origin1.spec() + "/script.js");
  const int64_t registration_id1 = 1;
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources1;
  resources1.push_back(CreateResourceRecord(1, script1, base::ByteSize(100)));
  storage::mojom::ServiceWorkerRegistrationDataPtr data1 =
      CreateRegistrationData(registration_id1,
                             /*version_id=*/1000,
                             /*scope=*/scope1,
                             /*key=*/key1,
                             /*script_url=*/script1, resources1);
  StoreRegistrationData(std::move(data1), std::move(resources1));

  const GURL origin2("https://www.example.com");
  const blink::StorageKey key2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(origin2));
  const GURL scope2("https://www.example.com/bar/");
  const GURL script2(origin2.spec() + "/script.js");
  const int64_t registration_id2 = 2;
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources2;
  resources2.push_back(CreateResourceRecord(2, script2, base::ByteSize(200)));
  storage::mojom::ServiceWorkerRegistrationDataPtr data2 =
      CreateRegistrationData(registration_id2,
                             /*version_id=*/2000,
                             /*scope=*/scope2,
                             /*key=*/key2,
                             /*script_url=*/script2, resources2);
  StoreRegistrationData(std::move(data2), std::move(resources2));

  base::RunLoop loop1;
  registry().FindRegistrationForId(
      registration_id1, key1,
      base::BindLambdaForTesting(
          [&](blink::ServiceWorkerStatusCode status,
              scoped_refptr<ServiceWorkerRegistration> found_registration) {
            EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
            EXPECT_EQ(found_registration->id(), registration_id1);
            loop1.Quit();
          }));

  base::RunLoop loop2;
  registry().FindRegistrationForIdOnly(
      registration_id2,
      base::BindLambdaForTesting(
          [&](blink::ServiceWorkerStatusCode status,
              scoped_refptr<ServiceWorkerRegistration> found_registration) {
            EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
            EXPECT_EQ(found_registration->id(), registration_id2);
            loop2.Quit();
          }));

  EXPECT_EQ(inflight_call_count(), 2U);
  helper()->SimulateStorageRestartForTesting();

  loop1.Run();
  loop2.Run();
  EXPECT_EQ(inflight_call_count(), 0U);
}

TEST_F(ServiceWorkerRegistryTest,
       RetryInflightCalls_CreateNewRegistrationAndVersion) {
  EnsureRemoteCallsAreExecuted();

  const GURL kScope("http://www.example.com/scope/");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScriptUrl("http://www.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration;

  {
    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = kScope;
    storage::QuotaManagerProxySync quota_manager_proxy_sync(
        quota_manager_proxy());

    base::RunLoop loop;
    registry().CreateNewRegistration(
        std::move(options), kKey, blink::mojom::AncestorFrameType::kNormalFrame,
        base::BindLambdaForTesting(
            [&](scoped_refptr<ServiceWorkerRegistration> new_registration) {
              EXPECT_EQ(new_registration->scope(), kScope);
              registration = new_registration;
              loop.Quit();
            }));

    helper()->SimulateStorageRestartForTesting();
    EXPECT_EQ(inflight_call_count(), 1U);

    loop.Run();
    EXPECT_EQ(inflight_call_count(), 0U);

    // Check default bucket exists.com.
    ASSERT_OK_AND_ASSIGN(
        storage::BucketInfo result,
        quota_manager_proxy_sync.GetBucket(kKey, storage::kDefaultBucketName));
    EXPECT_EQ(result.name, storage::kDefaultBucketName);
    EXPECT_EQ(result.storage_key, kKey);
    EXPECT_GT(result.id.value(), 0);
  }

  {
    base::RunLoop loop;
    registry().CreateNewVersion(
        registration, kScriptUrl, blink::mojom::ScriptType::kClassic,
        /*creator_network_restrictions_id=*/std::nullopt,
        /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies(),
        base::BindLambdaForTesting(
            [&](scoped_refptr<ServiceWorkerVersion> new_version) {
              EXPECT_EQ(new_version->script_url(), kScriptUrl);
              EXPECT_EQ(new_version->registration_id(), registration->id());
              loop.Quit();
            }));

    helper()->SimulateStorageRestartForTesting();
    EXPECT_EQ(inflight_call_count(), 1U);

    loop.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }
}

TEST_F(ServiceWorkerRegistryTest, RetryInflightCalls_UserData) {
  // Prerequisite: Store two registrations.
  const GURL kScope1("http://www.example.com/scope/");
  const GURL kScriptUrl1("http://www.example.com/script.js");
  const auto kOrigin1(url::Origin::Create(kScope1));
  const blink::StorageKey kKey1 = blink::StorageKey::CreateFirstParty(kOrigin1);
  scoped_refptr<ServiceWorkerRegistration> registration1 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope1, kScriptUrl1,
                                                kKey1,
                                                /*resource_id=*/1);
  ASSERT_EQ(StoreRegistration(registration1, registration1->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);

  const GURL kScope2("http://www.example.com/scope/foo");
  const GURL kScriptUrl2("http://www.example.com/fooscript.js");
  const auto kOrigin2(url::Origin::Create(kScope2));
  const blink::StorageKey kKey2 = blink::StorageKey::CreateFirstParty(kOrigin2);
  scoped_refptr<ServiceWorkerRegistration> registration2 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope2, kScriptUrl2,
                                                kKey2,
                                                /*resource_id=*/2);
  ASSERT_EQ(StoreRegistration(registration2, registration2->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);

  // Store some user data.
  {
    base::RunLoop loop1;
    registry().StoreUserData(
        registration1->id(), kKey1,
        {{"key1", "value1"}, {"prefixed_key1", "prefixed_value1"}},
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop1.Quit();
        }));

    base::RunLoop loop2;
    registry().StoreUserData(
        registration2->id(), kKey2,
        {{"key2", "value2"}, {"prefixed_key2", "prefixed_value2"}},
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop2.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 2U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Tests that get methods for `registration1` work.
  {
    base::RunLoop loop1;
    registry().GetUserData(
        registration1->id(), {{"key1"}},
        base::BindLambdaForTesting([&](const std::vector<std::string>& values,
                                       blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          EXPECT_EQ(values.size(), 1U);
          loop1.Quit();
        }));

    base::RunLoop loop2;
    registry().GetUserDataByKeyPrefix(
        registration1->id(), "prefixed",
        base::BindLambdaForTesting([&](const std::vector<std::string>& values,
                                       blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          EXPECT_EQ(values.size(), 1U);
          loop2.Quit();
        }));

    base::RunLoop loop3;
    registry().GetUserKeysAndDataByKeyPrefix(
        registration1->id(), "prefixed",
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status,
                const base::flat_map<std::string, std::string>& user_data) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
              EXPECT_EQ(user_data.size(), 1U);
              loop3.Quit();
            }));

    EXPECT_EQ(inflight_call_count(), 3U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    loop3.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Tests that get methods for all registrations work.
  {
    base::RunLoop loop1;
    registry().GetUserDataForAllRegistrations(
        "key2",
        base::BindLambdaForTesting(
            [&](const std::vector<std::pair<int64_t, std::string>>& user_data,
                blink::ServiceWorkerStatusCode status) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
              EXPECT_EQ(user_data.size(), 1U);
              loop1.Quit();
            }));

    base::RunLoop loop2;
    registry().GetUserDataForAllRegistrationsByKeyPrefix(
        "prefixed",
        base::BindLambdaForTesting(
            [&](const std::vector<std::pair<int64_t, std::string>>& user_data,
                blink::ServiceWorkerStatusCode status) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
              EXPECT_EQ(user_data.size(), 2U);
              loop2.Quit();
            }));

    EXPECT_EQ(inflight_call_count(), 2U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }

  // Tests that clear methods work.
  {
    base::RunLoop loop1;
    registry().ClearUserData(
        registration1->id(), {{"key1"}},
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop1.Quit();
        }));

    base::RunLoop loop2;
    registry().ClearUserDataByKeyPrefixes(
        registration2->id(), {{"key2"}},
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop2.Quit();
        }));

    base::RunLoop loop3;
    registry().ClearUserDataForAllRegistrationsByKeyPrefix(
        "prefixed",
        base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
          EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kOk);
          loop3.Quit();
        }));

    EXPECT_EQ(inflight_call_count(), 3U);
    helper()->SimulateStorageRestartForTesting();

    loop1.Run();
    loop2.Run();
    loop3.Run();
    EXPECT_EQ(inflight_call_count(), 0U);
  }
}

// Similar to `StoragePolicyChange` test but restart the remote storage to make
// sure ApplyPolicyUpdates() is retried.
TEST_F(ServiceWorkerRegistryTest, RetryInflightCalls_ApplyPolicyUpdates) {
  EnsureRemoteCallsAreExecuted();

  const GURL kScope("http://www.example.com/scope/");
  const GURL kScriptUrl("http://www.example.com/script.js");
  const auto kOrigin(url::Origin::Create(kScope));
  const blink::StorageKey kKey = blink::StorageKey::CreateFirstParty(kOrigin);

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScriptUrl,
                                                kKey,
                                                /*resource_id=*/1);

  ASSERT_EQ(StoreRegistration(registration, registration->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_FALSE(registry().ShouldPurgeOnShutdownForTesting(kKey));

  // Update storage policy to mark the origin should be purged on shutdown.
  special_storage_policy()->AddSessionOnly(kOrigin.GetURL());
  special_storage_policy()->NotifyPolicyChanged();

  helper()->SimulateStorageRestartForTesting();

  EnsureRemoteCallsAreExecuted();
  // All Mojo calls must be done at this point.
  EXPECT_EQ(inflight_call_count(), 0U);

  EXPECT_TRUE(registry().ShouldPurgeOnShutdownForTesting(kKey));
}

// Synthetic response entries can be stored, read and deleted. Startup origin
// tracking for session-only purge is gated on persistence being enabled so
// non-persistence profiles do not scan on startup, and when enabled it purges
// persisted entries at shutdown even when the origin has no registration.
TEST_F(ServiceWorkerRegistryTest, SyntheticResponseEntries) {
  const GURL kScope("https://www.example.com/app");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));

  registry().WaitForRegistrationsInitializedForTest();
  StoreSyntheticResponseEntry(kKey, kScope);
  storage::mojom::ServiceWorkerSyntheticResponseEntryPtr entry =
      GetSyntheticResponseEntry(kKey);
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->scope, kScope);
  EXPECT_FALSE(entry->captured_time.is_null());
  EXPECT_TRUE(entry->response_head);

  DeleteSyntheticResponseEntries({kKey});
  EXPECT_FALSE(GetSyntheticResponseEntry(kKey));

  // With persistence disabled (even when the base feature is enabled), startup
  // skips scanning synthetic entries so session-only policy updates after
  // restart do not track or purge the origin.
  {
    base::test::ScopedFeatureList persistence_disabled;
    persistence_disabled.InitAndEnableFeature(
        blink::features::kServiceWorkerSyntheticResponse);
    StoreSyntheticResponseEntry(kKey, kScope);
    EnsureRemoteCallsAreExecuted();
    SimulateRestart();
    special_storage_policy()->AddSessionOnly(kKey.origin().GetURL());
    special_storage_policy()->NotifyPolicyChanged();
    EnsureRemoteCallsAreExecuted();
    SimulateRestart();
    EXPECT_TRUE(GetSyntheticResponseEntry(kKey));
  }

  // With persistence enabled, startup tracks the persisted entry's origin and
  // purges it at shutdown under the session-only storage policy.
  base::test::ScopedFeatureList enabled_feature;
  enabled_feature.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"}});
  SimulateRestart();
  EnsureRemoteCallsAreExecuted();
  SimulateRestart();
  EXPECT_FALSE(GetSyntheticResponseEntry(kKey));

  // Deleting a non-first-party key for the same origin must not stop tracking
  // the origin for a co-existing first-party synthetic response entry.
  registry().WaitForRegistrationsInitializedForTest();
  const GURL kScope2("https://other.example.com/app");
  const blink::StorageKey kKey2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2));
  const blink::StorageKey kThirdPartyKey2 = blink::StorageKey::Create(
      url::Origin::Create(kScope2),
      net::SchemefulSite(GURL("https://embedder.other-example.test")),
      blink::mojom::AncestorChainBit::kCrossSite);
  StoreSyntheticResponseEntry(kKey2, kScope2);
  DeleteSyntheticResponseEntries({kThirdPartyKey2});
  special_storage_policy()->AddSessionOnly(kKey2.origin().GetURL());
  special_storage_policy()->NotifyPolicyChanged();
  EnsureRemoteCallsAreExecuted();
  SimulateRestart();
  EXPECT_FALSE(GetSyntheticResponseEntry(kKey2));
}

// Deleting a registration or a synthetic response entry for an origin that has
// both keeps the other intact and keeps tracking the origin for session-only
// shutdown purge until both are gone.
TEST_F(ServiceWorkerRegistryTest,
       SyntheticResponseEntriesCoexistWithRegistration) {
  registry().WaitForRegistrationsInitializedForTest();

  // Origin 1: deleting the registration leaves the synthetic entry intact and
  // keeps tracking the origin so session-only shutdown purges the entry.
  const GURL kScope1("https://one.example.com/app");
  const GURL kScriptUrl1("https://one.example.com/script.js");
  const blink::StorageKey kKey1 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope1));
  scoped_refptr<ServiceWorkerRegistration> reg1 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope1, kScriptUrl1,
                                                kKey1, /*resource_id=*/1);
  ASSERT_EQ(StoreRegistration(reg1, reg1->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);
  StoreSyntheticResponseEntry(kKey1, kScope1);
  ASSERT_EQ(DeleteRegistration(reg1), blink::ServiceWorkerStatusCode::kOk);
  reg1.reset();
  EXPECT_TRUE(GetSyntheticResponseEntry(kKey1));

  // Origin 2: deleting the synthetic entry leaves the registration intact and
  // keeps tracking the origin so session-only shutdown purges the registration.
  const GURL kScope2("https://two.example.com/app");
  const GURL kScriptUrl2("https://two.example.com/script.js");
  const blink::StorageKey kKey2 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope2));
  scoped_refptr<ServiceWorkerRegistration> reg2 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope2, kScriptUrl2,
                                                kKey2, /*resource_id=*/2);
  const int64_t reg2_id = reg2->id();
  ASSERT_EQ(StoreRegistration(reg2, reg2->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);
  StoreSyntheticResponseEntry(kKey2, kScope2);
  DeleteSyntheticResponseEntries({kKey2});
  EXPECT_FALSE(GetSyntheticResponseEntry(kKey2));
  scoped_refptr<ServiceWorkerRegistration> found_reg2;
  EXPECT_EQ(FindRegistrationForIdOnly(reg2_id, found_reg2),
            blink::ServiceWorkerStatusCode::kOk);
  reg2.reset();
  found_reg2.reset();

  // Origin 3: when both remain, session-only shutdown purges both.
  const GURL kScope3("https://three.example.com/app");
  const GURL kScriptUrl3("https://three.example.com/script.js");
  const blink::StorageKey kKey3 =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope3));
  scoped_refptr<ServiceWorkerRegistration> reg3 =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope3, kScriptUrl3,
                                                kKey3, /*resource_id=*/3);
  const int64_t reg3_id = reg3->id();
  ASSERT_EQ(StoreRegistration(reg3, reg3->waiting_version()),
            blink::ServiceWorkerStatusCode::kOk);
  StoreSyntheticResponseEntry(kKey3, kScope3);
  reg3.reset();

  // Synthetic-only Origin 1 is not reported as a registered storage key.
  EXPECT_THAT(GetRegisteredStorageKeys(),
              testing::UnorderedElementsAre(kKey2, kKey3));

  special_storage_policy()->AddSessionOnly(kKey1.origin().GetURL());
  special_storage_policy()->AddSessionOnly(kKey2.origin().GetURL());
  special_storage_policy()->AddSessionOnly(kKey3.origin().GetURL());
  special_storage_policy()->NotifyPolicyChanged();
  EnsureRemoteCallsAreExecuted();
  SimulateRestart();

  EXPECT_FALSE(GetSyntheticResponseEntry(kKey1));
  scoped_refptr<ServiceWorkerRegistration> restarted_reg2;
  EXPECT_EQ(FindRegistrationForIdOnly(reg2_id, restarted_reg2),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
  scoped_refptr<ServiceWorkerRegistration> restarted_reg3;
  EXPECT_EQ(FindRegistrationForIdOnly(reg3_id, restarted_reg3),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
  EXPECT_FALSE(GetSyntheticResponseEntry(kKey3));
}

// Test fixture for synchronous hydration of synthetic versions from the
// startup snapshot published in `StorageSharedBuffer`.
class ServiceWorkerRegistrySyntheticResponseSnapshotTest
    : public ServiceWorkerRegistryTest {
 protected:
  class AllowAllBrowserClient : public TestContentBrowserClient {
   public:
    bool IsServiceWorkerSyntheticResponseAllowed(BrowserContext*,
                                                 const GURL&) override {
      return true;
    }
  };

  static constexpr size_t kMaxEntries =
      storage::ServiceWorkerDatabase::kMaxSyntheticResponseEntries;

  ServiceWorkerRegistrySyntheticResponseSnapshotTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        blink::features::kServiceWorkerSyntheticResponse,
        {{blink::features::
              kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
          "true"},
         {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge
              .name,
          "24h"}});
  }

  void SetUp() override {
    ServiceWorkerRegistryTest::SetUp();
    browser_client_setting_.emplace(&browser_client_);
  }

  void TearDown() override {
    browser_client_setting_.reset();
    ServiceWorkerRegistryTest::TearDown();
  }

  static GURL SiteScope(size_t site) {
    return GURL(base::StrCat(
        {"https://site", base::NumberToString(site), ".example.com/app"}));
  }

  static blink::StorageKey SiteKey(size_t site) {
    return blink::StorageKey::CreateFirstParty(
        url::Origin::Create(SiteScope(site)));
  }

  static network::mojom::URLResponseHeadPtr MakeEligibleHead(
      std::string_view source) {
    auto head = network::mojom::URLResponseHead::New();
    head->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    head->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
    head->headers->AddHeader("Content-Security-Policy", "default-src 'self'");
    head->headers->AddHeader("X-Source", source);
    return head;
  }

  // Returns the synthetic version for `site`, asserting that the lookup
  // completes synchronously without running the message loop.
  scoped_refptr<ServiceWorkerVersion> FindSyntheticVersionSync(
      size_t site,
      const blink::StorageKey& lookup_key) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode,
                           scoped_refptr<ServiceWorkerRegistration>>
        future;
    registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation,
        GURL(SiteScope(site).spec() + "/page?q=1"), lookup_key,
        future.GetCallback());
    if (!future.IsReady()) {
      ADD_FAILURE() << "The lookup for site " << site << " was not synchronous";
      return nullptr;
    }
    scoped_refptr<ServiceWorkerRegistration> registration =
        std::get<1>(future.Take());
    return registration ? registration->active_version() : nullptr;
  }

  bool HasHydratedHead(size_t site, const blink::StorageKey& lookup_key) {
    scoped_refptr<ServiceWorkerVersion> found =
        FindSyntheticVersionSync(site, lookup_key);
    EXPECT_TRUE(found);
    return found && found->GetResponseHeadForSyntheticResponse();
  }

  static storage::ServiceWorkerStorage::StorageSharedBuffer::
      SyntheticResponseEntryMap
      MakeFullValidSnapshot(base::Time now) {
    storage::ServiceWorkerStorage::StorageSharedBuffer::
        SyntheticResponseEntryMap snapshot;
    for (size_t site = 0; site < kMaxEntries; ++site) {
      snapshot.emplace(
          SiteKey(site),
          storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
              SiteScope(site), now - base::Minutes(kMaxEntries - site),
              MakeEligibleHead("snapshot")));
    }
    return snapshot;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  AllowAllBrowserClient browser_client_;
  std::optional<ScopedContentBrowserClientSetting> browser_client_setting_;
};

// Applying the startup snapshot hydrates valid entries synchronously, drops
// invalid future-timestamped and third-party entries before eviction so they
// cannot evict valid entries, and keeps a pre-snapshot store over an expired
// snapshot entry for the same key.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       HydratesSynchronouslyAndEvictsOldestValidEntry) {
  constexpr size_t kPreStoredNewSite = kMaxEntries;
  constexpr size_t kFutureSite = kMaxEntries + 1;
  constexpr size_t kThirdPartySite = kMaxEntries + 2;
  const blink::StorageKey third_party_key = blink::StorageKey::Create(
      url::Origin::Create(SiteScope(kThirdPartySite)),
      net::SchemefulSite(GURL("https://embedder.other-example.test")),
      blink::mojom::AncestorChainBit::kCrossSite);

  SimulateRestart();
  const base::Time now = base::Time::Now();
  auto snapshot = MakeFullValidSnapshot(now);
  snapshot.emplace(
      third_party_key,
      storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
          SiteScope(kThirdPartySite), now, MakeEligibleHead("snapshot")));
  snapshot.emplace(SiteKey(kFutureSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kFutureSite), now + base::Hours(48),
                       MakeEligibleHead("snapshot")));
  snapshot.emplace(SiteKey(kPreStoredNewSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kPreStoredNewSite), now - base::Hours(48),
                       MakeEligibleHead("expired")));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));

  // Storing one distinct key before snapshot apply pushes the merge to 33
  // valid entries and evicts only the oldest valid entry (`site 0`).
  registry().StoreSyntheticResponseEntry(SiteKey(kPreStoredNewSite),
                                         SiteScope(kPreStoredNewSite),
                                         MakeEligibleHead("store"));

  scoped_refptr<ServiceWorkerVersion> version =
      FindSyntheticVersionSync(1, SiteKey(1));
  ASSERT_TRUE(version);
  ASSERT_TRUE(version->GetResponseHeadForSyntheticResponse());
  EXPECT_EQ("snapshot", version->GetResponseHeadForSyntheticResponse()
                            ->headers->GetNormalizedHeader("X-Source"));
  version.reset();
  EXPECT_FALSE(HasHydratedHead(0, SiteKey(0)));
  EXPECT_TRUE(HasHydratedHead(kPreStoredNewSite, SiteKey(kPreStoredNewSite)));
  EXPECT_FALSE(HasHydratedHead(kFutureSite, SiteKey(kFutureSite)));
  EXPECT_FALSE(HasHydratedHead(kThirdPartySite, third_party_key));
}

// Snapshot entries that fail synthetic-response eligibility (non-2xx, missing
// opt-in, or missing CSP) are rejected and deleted from storage; valid entries
// have cookies and `parsed_headers` stripped on ingestion.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       RejectsIneligibleSnapshotEntriesAndSanitizesValidOnes) {
  constexpr size_t kValidSite = 0;
  constexpr size_t kNon2xxSite = 1;
  constexpr size_t kNoOptInSite = 2;
  constexpr size_t kNoCspSite = 3;

  // Seed ineligible entries on disk to confirm ingestion deletes them.
  auto make_non_2xx = [] {
    auto head = MakeEligibleHead("non2xx");
    head->headers->ReplaceStatusLine("HTTP/1.1 404 Not Found");
    return head;
  };
  auto make_no_opt_in = [] {
    auto head = MakeEligibleHead("no-opt-in");
    head->headers->RemoveHeader("Service-Worker-Synthetic-Response");
    return head;
  };
  auto make_no_csp = [] {
    auto head = MakeEligibleHead("no-csp");
    head->headers->RemoveHeader("Content-Security-Policy");
    return head;
  };
  registry().StoreSyntheticResponseEntry(
      SiteKey(kNon2xxSite), SiteScope(kNon2xxSite), make_non_2xx());
  registry().StoreSyntheticResponseEntry(
      SiteKey(kNoOptInSite), SiteScope(kNoOptInSite), make_no_opt_in());
  registry().StoreSyntheticResponseEntry(SiteKey(kNoCspSite),
                                         SiteScope(kNoCspSite), make_no_csp());
  EnsureRemoteCallsAreExecuted();

  SimulateRestart();
  const base::Time now = base::Time::Now();
  storage::ServiceWorkerStorage::StorageSharedBuffer::SyntheticResponseEntryMap
      snapshot;
  auto valid_head = MakeEligibleHead("snapshot");
  valid_head->headers->AddHeader("Set-Cookie", "sid=secret");
  valid_head->request_cookies = {{"session", "secret"}};
  valid_head->parsed_headers = network::mojom::ParsedHeaders::New();
  snapshot.emplace(SiteKey(kValidSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kValidSite), now, std::move(valid_head)));
  snapshot.emplace(SiteKey(kNon2xxSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kNon2xxSite), now, make_non_2xx()));
  snapshot.emplace(SiteKey(kNoOptInSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kNoOptInSite), now, make_no_opt_in()));
  snapshot.emplace(SiteKey(kNoCspSite),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(kNoCspSite), now, make_no_csp()));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));

  scoped_refptr<ServiceWorkerVersion> valid_version =
      FindSyntheticVersionSync(kValidSite, SiteKey(kValidSite));
  ASSERT_TRUE(valid_version);
  const network::mojom::URLResponseHeadPtr& hydrated =
      valid_version->GetResponseHeadForSyntheticResponse();
  ASSERT_TRUE(hydrated);
  EXPECT_FALSE(hydrated->headers->HasHeader("Set-Cookie"));
  EXPECT_THAT(hydrated->request_cookies, testing::IsEmpty());
  EXPECT_FALSE(hydrated->parsed_headers);
  EXPECT_FALSE(HasHydratedHead(kNon2xxSite, SiteKey(kNon2xxSite)));
  EXPECT_FALSE(HasHydratedHead(kNoOptInSite, SiteKey(kNoOptInSite)));
  EXPECT_FALSE(HasHydratedHead(kNoCspSite, SiteKey(kNoCspSite)));

  EnsureRemoteCallsAreExecuted();
  EXPECT_FALSE(GetSyntheticResponseEntry(SiteKey(kNon2xxSite)));
  EXPECT_FALSE(GetSyntheticResponseEntry(SiteKey(kNoOptInSite)));
  EXPECT_FALSE(GetSyntheticResponseEntry(SiteKey(kNoCspSite)));
}

// An entry stored before the startup snapshot is applied wins over the
// snapshot's copy, with cookies and `parsed_headers` stripped.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       PreSnapshotStoreWinsOverSnapshotAndStripsSensitiveFields) {
  SimulateRestart();
  const base::Time now = base::Time::Now();
  storage::ServiceWorkerStorage::StorageSharedBuffer::SyntheticResponseEntryMap
      snapshot;
  snapshot.emplace(SiteKey(2),
                   storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
                       SiteScope(2), now, MakeEligibleHead("snapshot")));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));

  network::mojom::URLResponseHeadPtr stored_head = MakeEligibleHead("store");
  stored_head->headers->AddHeader("Set-Cookie", "sid=secret");
  stored_head->request_cookies = {{"session", "secret"}};
  stored_head->parsed_headers = network::mojom::ParsedHeaders::New();
  registry().StoreSyntheticResponseEntry(SiteKey(2), SiteScope(2),
                                         std::move(stored_head));

  scoped_refptr<ServiceWorkerVersion> version =
      FindSyntheticVersionSync(2, SiteKey(2));
  ASSERT_TRUE(version);
  ASSERT_TRUE(version->GetResponseHeadForSyntheticResponse());
  EXPECT_EQ("store", version->GetResponseHeadForSyntheticResponse()
                         ->headers->GetNormalizedHeader("X-Source"));
  EXPECT_FALSE(
      version->GetResponseHeadForSyntheticResponse()->headers->HasHeader(
          "Set-Cookie"));
  EXPECT_THAT(version->GetResponseHeadForSyntheticResponse()->request_cookies,
              testing::IsEmpty());
  EXPECT_FALSE(version->GetResponseHeadForSyntheticResponse()->parsed_headers);
}

// A cross-origin lookup neither hydrates nor deletes the key's valid persisted
// entry.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       CrossOriginLookupDoesNotHydrateOrDeleteEntry) {
  SimulateRestart();
  storage::ServiceWorkerStorage::StorageSharedBuffer::SyntheticResponseEntryMap
      snapshot;
  snapshot.emplace(
      SiteKey(1),
      storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
          SiteScope(1), base::Time::Now(), MakeEligibleHead("snapshot")));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));

  EXPECT_FALSE(HasHydratedHead(3, SiteKey(1)));
  EXPECT_TRUE(HasHydratedHead(1, SiteKey(1)));
}

// Storing a new entry after the snapshot is applied evicts the oldest entry
// once the cache exceeds `kMaxEntries`.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       PostApplyStoreEvictsOldestEntry) {
  constexpr size_t kPostApplyStoreSite = kMaxEntries;
  SimulateRestart();
  PublishStartupSharedBuffer(/*registered_keys=*/{},
                             MakeFullValidSnapshot(base::Time::Now()));
  ASSERT_TRUE(HasHydratedHead(0, SiteKey(0)));

  registry().StoreSyntheticResponseEntry(SiteKey(kPostApplyStoreSite),
                                         SiteScope(kPostApplyStoreSite),
                                         MakeEligibleHead("store"));
  EXPECT_FALSE(HasHydratedHead(0, SiteKey(0)));
  EXPECT_TRUE(HasHydratedHead(1, SiteKey(1)));
  EXPECT_TRUE(
      HasHydratedHead(kPostApplyStoreSite, SiteKey(kPostApplyStoreSite)));
}

// Deleting an entry after the snapshot is applied erases it synchronously for
// same-session lookups without pumping the startup Mojo reply.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       PostApplyDeleteErasesSynchronously) {
  SimulateRestart();
  storage::ServiceWorkerStorage::StorageSharedBuffer::SyntheticResponseEntryMap
      snapshot;
  snapshot.emplace(
      SiteKey(3),
      storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
          SiteScope(3), base::Time::Now(), MakeEligibleHead("snapshot")));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));
  ASSERT_TRUE(HasHydratedHead(3, SiteKey(3)));

  registry().DeleteSyntheticResponseEntries({SiteKey(3)});
  EXPECT_FALSE(HasHydratedHead(3, SiteKey(3)));
}

// When the startup Mojo reply arrives after the shared-buffer snapshot was
// already applied, it does not overwrite stores or restore evicted/deleted
// keys.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       StartupMojoReplyDoesNotOverwriteAppliedSnapshotState) {
  constexpr size_t kPreStoredNewSite = kMaxEntries;
  registry().StoreSyntheticResponseEntry(SiteKey(0), SiteScope(0),
                                         MakeEligibleHead("disk"));
  registry().StoreSyntheticResponseEntry(SiteKey(2), SiteScope(2),
                                         MakeEligibleHead("disk"));
  registry().StoreSyntheticResponseEntry(SiteKey(3), SiteScope(3),
                                         MakeEligibleHead("disk"));
  EnsureRemoteCallsAreExecuted();

  SimulateRestart();
  PublishStartupSharedBuffer(/*registered_keys=*/{},
                             MakeFullValidSnapshot(base::Time::Now()));
  registry().StoreSyntheticResponseEntry(SiteKey(2), SiteScope(2),
                                         MakeEligibleHead("store"));
  registry().StoreSyntheticResponseEntry(SiteKey(kPreStoredNewSite),
                                         SiteScope(kPreStoredNewSite),
                                         MakeEligibleHead("store"));
  // Trigger snapshot apply (evicting `site 0`), then delete `site 3`.
  ASSERT_TRUE(HasHydratedHead(1, SiteKey(1)));
  registry().DeleteSyntheticResponseEntries({SiteKey(3)});

  EnsureRemoteCallsAreExecuted();
  EXPECT_FALSE(HasHydratedHead(0, SiteKey(0)));
  EXPECT_FALSE(HasHydratedHead(3, SiteKey(3)));
  scoped_refptr<ServiceWorkerVersion> version =
      FindSyntheticVersionSync(2, SiteKey(2));
  ASSERT_TRUE(version);
  ASSERT_TRUE(version->GetResponseHeadForSyntheticResponse());
  EXPECT_EQ("store", version->GetResponseHeadForSyntheticResponse()
                         ->headers->GetNormalizedHeader("X-Source"));
}

// A registry whose storage is disabled does not hydrate cached entries.
TEST_F(ServiceWorkerRegistrySyntheticResponseSnapshotTest,
       DisabledStorageDoesNotHydrateCachedEntries) {
  SimulateRestart();
  storage::ServiceWorkerStorage::StorageSharedBuffer::SyntheticResponseEntryMap
      snapshot;
  snapshot.emplace(
      SiteKey(2),
      storage::mojom::ServiceWorkerSyntheticResponseEntry::New(
          SiteScope(2), base::Time::Now(), MakeEligibleHead("snapshot")));
  PublishStartupSharedBuffer(/*registered_keys=*/{}, std::move(snapshot));
  ASSERT_TRUE(HasHydratedHead(2, SiteKey(2)));

  registry().PrepareForDeleteAndStartOver();
  EXPECT_FALSE(HasHydratedHead(2, SiteKey(2)));
}

// Regression test for https://crbug.com/1165784.
// Tests that callbacks of ServiceWorkerRegistry are always called. Calls
// ServiceWorkerRegistry methods and destroys the instance immediately by
// simulating restarts.
TEST_F(ServiceWorkerRegistryTest, DestroyRegistryDuringInflightCall) {
  {
    base::RunLoop loop;
    registry().GetRegisteredStorageKeys(base::BindLambdaForTesting(
        [&](const std::vector<blink::StorageKey>& storage_keys) {
          EXPECT_TRUE(storage_keys.empty());
          loop.Quit();
        }));
    SimulateRestart();
    loop.Run();
  }

  {
    base::RunLoop loop;
    registry().GetStorageUsageForStorageKey(
        blink::StorageKey::CreateFromStringForTesting("https://example.com/"),
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode status, int64_t usage) {
              EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
              loop.Quit();
            }));
    SimulateRestart();
    loop.Run();
  }

  {
    base::RunLoop loop;
    registry().PerformStorageCleanup(loop.QuitClosure());
    SimulateRestart();
    loop.Run();
  }
}

TEST_F(ServiceWorkerRegistryTest,
       DestroyRegistryDuringInflightCall_StoreUserData) {
  base::RunLoop loop;
  registry().StoreUserData(
      /*registration_id=*/1,
      blink::StorageKey::CreateFromStringForTesting("https://example.com/"),
      {{"key", "value"}},
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
        loop.Quit();
      }));
  SimulateRestart();
  loop.Run();
}

TEST_F(ServiceWorkerRegistryTest,
       DestroyRegistryDuringInflightCall_ClearUserData) {
  base::RunLoop loop;
  registry().ClearUserData(
      /*registration_id=*/1, {{"key"}},
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
        loop.Quit();
      }));
  SimulateRestart();
  loop.Run();
}

TEST_F(ServiceWorkerRegistryTest,
       DestroyRegistryDuringInflightCall_ClearUserDataByKeyPrefixes) {
  base::RunLoop loop;
  registry().ClearUserDataByKeyPrefixes(
      /*registration_id=*/1, {{"prefix"}},
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
        loop.Quit();
      }));
  SimulateRestart();
  loop.Run();
}

TEST_F(
    ServiceWorkerRegistryTest,
    DestroyRegistryDuringInflightCall_ClearUserDataForAllRegistrationsByKeyPrefix) {
  base::RunLoop loop;
  registry().ClearUserDataForAllRegistrationsByKeyPrefix(
      "prefix",
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
        loop.Quit();
      }));
  SimulateRestart();
  loop.Run();
}

TEST_F(ServiceWorkerRegistryTest,
       DestroyRegistryDuringInflightCall_GetUserDataForAllRegistrations) {
  base::RunLoop loop;
  registry().GetUserDataForAllRegistrations(
      "key",
      base::BindLambdaForTesting(
          [&](const std::vector<std::pair<int64_t, std::string>>& user_data,
              blink::ServiceWorkerStatusCode status) {
            EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
            loop.Quit();
          }));
  SimulateRestart();
  loop.Run();
}

TEST_F(
    ServiceWorkerRegistryTest,
    DestroyRegistryDuringInflightCall_GetUserDataForAllRegistrationsByKeyPrefix) {
  base::RunLoop loop;
  registry().GetUserDataForAllRegistrationsByKeyPrefix(
      "prefix",
      base::BindLambdaForTesting(
          [&](const std::vector<std::pair<int64_t, std::string>>& user_data,
              blink::ServiceWorkerStatusCode status) {
            EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorFailed);
            loop.Quit();
          }));
  SimulateRestart();
  loop.Run();
}

TEST_F(ServiceWorkerRegistryTest, InvalidUserDataArgumentsDoNotWipeStorage) {
  EnsureRemoteCallsAreExecuted();

  struct StorageWipeObserver : public ServiceWorkerContextCoreObserver {
    void OnDeleteAndStartOver() override { ++delete_and_start_over_count; }
    void OnStorageWiped() override { ++storage_wiped_count; }
    int delete_and_start_over_count = 0;
    int storage_wiped_count = 0;
  } observer;

  base::ScopedObservation<ServiceWorkerContextWrapper,
                          ServiceWorkerContextCoreObserver>
      observation(&observer);
  observation.Observe(helper()->context_wrapper());

  // Store two registrations on distinct origins with script resources and user
  // data.
  const GURL kScopeA("https://a.example.com/scope/");
  const GURL kScriptA("https://a.example.com/sw.js");
  const blink::StorageKey kKeyA =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScopeA));
  constexpr int64_t kResourceIdA = 1;
  ASSERT_LT(0, WriteBasicResponse(storage_control(), kResourceIdA));
  scoped_refptr<ServiceWorkerRegistration> registration_a =
      CreateServiceWorkerRegistrationAndVersion(context(), kScopeA, kScriptA,
                                                kKeyA, kResourceIdA);
  const int64_t kRegistrationIdA = registration_a->id();
  ASSERT_EQ(
      StoreRegistration(registration_a, registration_a->waiting_version()),
      blink::ServiceWorkerStatusCode::kOk);

  const GURL kScopeB("https://b.example.com/scope/");
  const GURL kScriptB("https://b.example.com/sw.js");
  const blink::StorageKey kKeyB =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScopeB));
  constexpr int64_t kResourceIdB = 2;
  ASSERT_LT(0, WriteBasicResponse(storage_control(), kResourceIdB));
  scoped_refptr<ServiceWorkerRegistration> registration_b =
      CreateServiceWorkerRegistrationAndVersion(context(), kScopeB, kScriptB,
                                                kKeyB, kResourceIdB);
  const int64_t kRegistrationIdB = registration_b->id();
  ASSERT_EQ(
      StoreRegistration(registration_b, registration_b->waiting_version()),
      blink::ServiceWorkerStatusCode::kOk);

  {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> future;
    registry().StoreUserData(
        kRegistrationIdA, kKeyA,
        {{"sample_key", "value_a"}, {"prefixed_key", "prefixed_a"}},
        future.GetCallback());
    ASSERT_EQ(future.Get(), blink::ServiceWorkerStatusCode::kOk);
  }
  {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> future;
    registry().StoreUserData(kRegistrationIdB, kKeyB,
                             {{"sample_key", "value_b"}}, future.GetCallback());
    ASSERT_EQ(future.Get(), blink::ServiceWorkerStatusCode::kOk);
  }
  EnsureRemoteCallsAreExecuted();

  // Exercise all 9 UserData methods with invalid registration IDs and empty
  // key/prefix arguments; each must fail with kErrorFailed without issuing
  // remote storage calls or scheduling storage recovery.
  auto expect_get_failed = [&](auto invoke_fn) {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        future;
    invoke_fn(future.GetCallback());
    EXPECT_EQ(inflight_call_count(), 0U);
    EXPECT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kErrorFailed);
    EXPECT_TRUE(future.Get<0>().empty());
  };

  expect_get_failed([&](ServiceWorkerRegistry::GetUserDataCallback cb) {
    registry().GetUserData(blink::mojom::kInvalidServiceWorkerRegistrationId,
                           {"sample_key"}, std::move(cb));
  });
  expect_get_failed([&](ServiceWorkerRegistry::GetUserDataCallback cb) {
    registry().GetUserData(kRegistrationIdA, {}, std::move(cb));
  });
  expect_get_failed([&](ServiceWorkerRegistry::GetUserDataCallback cb) {
    registry().GetUserData(kRegistrationIdA, {"sample_key", ""}, std::move(cb));
  });
  expect_get_failed([&](ServiceWorkerRegistry::GetUserDataCallback cb) {
    registry().GetUserDataByKeyPrefix(
        blink::mojom::kInvalidServiceWorkerRegistrationId, "prefixed_",
        std::move(cb));
  });
  expect_get_failed([&](ServiceWorkerRegistry::GetUserDataCallback cb) {
    registry().GetUserDataByKeyPrefix(kRegistrationIdA, "", std::move(cb));
  });

  for (const auto& [reg_id, prefix] :
       std::vector<std::pair<int64_t, std::string>>{
           {blink::mojom::kInvalidServiceWorkerRegistrationId, "prefixed_"},
           {kRegistrationIdA, ""}}) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode,
                           const base::flat_map<std::string, std::string>&>
        future;
    registry().GetUserKeysAndDataByKeyPrefix(reg_id, prefix,
                                             future.GetCallback());
    EXPECT_EQ(inflight_call_count(), 0U);
    EXPECT_EQ(future.Get<0>(), blink::ServiceWorkerStatusCode::kErrorFailed);
    EXPECT_TRUE(future.Get<1>().empty());
  }

  auto expect_status_failed = [&](auto invoke_fn) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode> future;
    invoke_fn(future.GetCallback());
    EXPECT_EQ(inflight_call_count(), 0U);
    EXPECT_EQ(future.Get(), blink::ServiceWorkerStatusCode::kErrorFailed);
  };

  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().StoreUserData(blink::mojom::kInvalidServiceWorkerRegistrationId,
                             kKeyA, {{"sample_key", "v"}}, std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().StoreUserData(kRegistrationIdA, kKeyA, {}, std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().StoreUserData(kRegistrationIdA, kKeyA,
                             {{"sample_key", "v"}, {"", "empty_key_value"}},
                             std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserData(blink::mojom::kInvalidServiceWorkerRegistrationId,
                             {"sample_key"}, std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserData(kRegistrationIdA, {}, std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserData(kRegistrationIdA, {"sample_key", ""},
                             std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserDataByKeyPrefixes(
        blink::mojom::kInvalidServiceWorkerRegistrationId, {"prefixed_"},
        std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserDataByKeyPrefixes(kRegistrationIdA, {}, std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserDataByKeyPrefixes(kRegistrationIdA, {"prefixed_", ""},
                                          std::move(cb));
  });
  expect_status_failed([&](ServiceWorkerRegistry::StatusCallback cb) {
    registry().ClearUserDataForAllRegistrationsByKeyPrefix("", std::move(cb));
  });

  {
    base::test::TestFuture<const std::vector<std::pair<int64_t, std::string>>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserDataForAllRegistrations("", future.GetCallback());
    EXPECT_EQ(inflight_call_count(), 0U);
    EXPECT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kErrorFailed);
    EXPECT_TRUE(future.Get<0>().empty());
  }
  {
    base::test::TestFuture<const std::vector<std::pair<int64_t, std::string>>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserDataForAllRegistrationsByKeyPrefix("",
                                                         future.GetCallback());
    EXPECT_EQ(inflight_call_count(), 0U);
    EXPECT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kErrorFailed);
    EXPECT_TRUE(future.Get<0>().empty());
  }

  // Non-existent positive IDs and synthetic response registration IDs (<= -10)
  // must return kErrorNotFound without wiping storage.
  {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserData(/*registration_id=*/9999, {"sample_key"},
                           future.GetCallback());
    EXPECT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kErrorNotFound);
  }
  {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserData(
        blink::mojom::kSyntheticResponseServiceWorkerRegistrationId,
        {"sample_key"}, future.GetCallback());
    EXPECT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kErrorNotFound);
  }

  EnsureRemoteCallsAreExecuted();
  EXPECT_EQ(0, observer.delete_and_start_over_count);
  EXPECT_EQ(0, observer.storage_wiped_count);

  observation.Reset();
  registration_a.reset();
  registration_b.reset();
  SimulateRestart();

  // Verify registrations, script resources, and user data for both origins
  // remain intact across restarts.
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), kResourceIdA, true));
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), kResourceIdB, true));

  scoped_refptr<ServiceWorkerRegistration> found_a;
  EXPECT_EQ(FindRegistrationForScope(kScopeA, kKeyA, found_a),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_TRUE(found_a);

  scoped_refptr<ServiceWorkerRegistration> found_b;
  EXPECT_EQ(FindRegistrationForScope(kScopeB, kKeyB, found_b),
            blink::ServiceWorkerStatusCode::kOk);
  ASSERT_TRUE(found_b);

  {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserData(kRegistrationIdA, {"sample_key"},
                           future.GetCallback());
    ASSERT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kOk);
    EXPECT_THAT(future.Get<0>(), testing::ElementsAre("value_a"));
  }
  {
    base::test::TestFuture<const std::vector<std::string>&,
                           blink::ServiceWorkerStatusCode>
        future;
    registry().GetUserData(kRegistrationIdB, {"sample_key"},
                           future.GetCallback());
    ASSERT_EQ(future.Get<1>(), blink::ServiceWorkerStatusCode::kOk);
    EXPECT_THAT(future.Get<0>(), testing::ElementsAre("value_b"));
  }
}

// Tests loading registration that has hid event handlers.
TEST_F(ServiceWorkerRegistryTest, HasHidEventHandler) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->set_has_hid_event_handlers(true);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  version = found_registration->active_version();
  EXPECT_NE(version, nullptr);
  EXPECT_TRUE(version->has_hid_event_handlers());
}

// Tests loading registration that does not have hid event handlers.
TEST_F(ServiceWorkerRegistryTest, NoHidEventHandler) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->set_has_hid_event_handlers(false);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  version = found_registration->active_version();
  EXPECT_NE(version, nullptr);
  EXPECT_FALSE(version->has_hid_event_handlers());
}

// Tests loading registration that has usb event handlers.
TEST_F(ServiceWorkerRegistryTest, HasUsbEventHandler) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->set_has_usb_event_handlers(true);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  version = found_registration->active_version();
  EXPECT_NE(version, nullptr);
  EXPECT_TRUE(version->has_usb_event_handlers());
}

// Tests loading registration that does not have usb event handlers.
TEST_F(ServiceWorkerRegistryTest, NoUsbEventHandler) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  ServiceWorkerVersion* version = registration->waiting_version();
  version->set_has_usb_event_handlers(false);
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  version = found_registration->active_version();
  EXPECT_NE(version, nullptr);
  EXPECT_FALSE(version->has_usb_event_handlers());
}

TEST_F(ServiceWorkerRegistryTest, LiveRegistrationKeyMatchedHistogram) {
  base::HistogramTester histogram_tester;
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");

  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(context(), kScope, kScript,
                                                kKey,
                                                /*resource_id=*/1);
  const int64_t stored_reg_id = registration->id();
  ServiceWorkerVersion* version = registration->waiting_version();
  version->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration->SetActiveVersion(version);

  ASSERT_EQ(StoreRegistration(registration, version),
            blink::ServiceWorkerStatusCode::kOk);

  // 1. Finding registration when live registration exists with matching key.
  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.LiveRegistrationKeyMatched", true, 1);

  // 2. Simulate browser restart so live_registrations_ and live_versions_ are
  // cleared.
  found_registration = nullptr;
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  // 3. Create a conflicting live registration in memory with a different
  // StorageKey.
  const blink::StorageKey kConflictingKey = blink::StorageKey::CreateFirstParty(
      url::Origin::Create(GURL("https://other.example.com/")));
  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;
  scoped_refptr<ServiceWorkerRegistration> conflicting_registration =
      ServiceWorkerRegistration::Create(
          options, kConflictingKey, stored_reg_id, context()->AsWeakPtr(),
          blink::mojom::AncestorFrameType::kNormalFrame);

  // When FindRegistration is performed for kKey, the disk returns stored data
  // for kKey, but GetOrCreateRegistration finds conflicting_registration in
  // memory.
  EXPECT_EQ(FindRegistrationForClientUrl(kScope, kKey, found_registration),
            blink::ServiceWorkerStatusCode::kOk);
  histogram_tester.ExpectBucketCount("ServiceWorker.LiveRegistrationKeyMatched",
                                     false, 1);
  histogram_tester.ExpectTotalCount("ServiceWorker.LiveRegistrationKeyMatched",
                                    2);
}

class ServiceWorkerRegistryOriginTrialsTest : public ServiceWorkerRegistryTest {
 private:
  blink::ScopedTestOriginTrialPolicy origin_trial_policy_;
};

TEST_F(ServiceWorkerRegistryOriginTrialsTest, FromMainScript) {
  const GURL kScope("https://valid.example.com/scope");
  const blink::StorageKey kKey =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(kScope));
  const GURL kScript("https://valid.example.com/script.js");
  const int64_t kRegistrationId = 1;
  const int64_t kVersionId = 1;
  blink::mojom::ServiceWorkerRegistrationOptions options;
  options.scope = kScope;
  scoped_refptr<ServiceWorkerRegistration> registration =
      ServiceWorkerRegistration::Create(
          options, kKey, kRegistrationId, context()->AsWeakPtr(),
          blink::mojom::AncestorFrameType::kNormalFrame);
  scoped_refptr<ServiceWorkerVersion> version = new ServiceWorkerVersion(
      registration.get(), kScript, blink::mojom::ScriptType::kClassic,
      kVersionId,
      mojo::PendingRemote<storage::mojom::ServiceWorkerLiveVersionRef>(),
      context()->AsWeakPtr(),
      /*creator_network_restrictions_id=*/std::nullopt,
      /*network_restrictions_id=*/std::nullopt, PolicyContainerPolicies());

  network::mojom::URLResponseHead response_head;
  response_head.ssl_info = net::SSLInfo();
  response_head.ssl_info->cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  EXPECT_TRUE(response_head.ssl_info->is_valid());
  // SSL3 TLS_DHE_RSA_WITH_AES_256_CBC_SHA
  response_head.ssl_info->connection_status = 0x300039;

  const std::string kOriginTrial("Origin-Trial");
  // Test features declared in runtime_enabled_features.json5
  const std::string kFeature1Name("Frobulate");
  const std::string kFeature2Name("FrobulateDeprecation");
  // Token for Feature1 which expires 2033-05-18.
  // generate_token.py valid.example.com Frobulate --expire-timestamp=2000000000
  // TODO(horo): Generate this sample token during the build.
  const std::string kFeature1Token(
      "A3hKfIvnlYdXEp9a7ikD4hSZoQgqQhJIP3HF3ny2Faoeu7HNSnhstN7lcQM1N81y9OkxIT6b"
      "mSXYFpoMRZ862AoAAABZeyJvcmlnaW4iOiAiaHR0cHM6Ly92YWxpZC5leGFtcGxlLmNvbTo0"
      "NDMiLCAiZmVhdHVyZSI6ICJGcm9idWxhdGUiLCAiZXhwaXJ5IjogMjAwMDAwMDAwMH0=");
  // Token for Feature2 which expires 2033-05-18.
  // generate_token.py valid.example.com FrobulateDeprecation
  // --expire-timestamp=2000000000
  // TODO(horo): Generate this sample token during the build.
  const std::string kFeature2Token1(
      "AzkSdDq68kCktuJuhqg9LRcN7ytUGZHibfhTUV8Sa7TEUv/9HOP1tKAYvQPaCEv0chewHpgh"
      "iAVci8x2guhMNgkAAABkeyJvcmlnaW4iOiAiaHR0cHM6Ly92YWxpZC5leGFtcGxlLmNvbTo0"
      "NDMiLCAiZmVhdHVyZSI6ICJGcm9idWxhdGVEZXByZWNhdGlvbiIsICJleHBpcnkiOiAyMDAw"
      "MDAwMDAwfQ==");
  // Token for Feature2 which expires 2036-07-18.
  // generate_token.py valid.example.com FrobulateDeprecation
  // --expire-timestamp=2100000000
  // TODO(horo): Generate this sample token during the build.
  const std::string kFeature2Token2(
      "AzO+RDF5GwnZ+9OzbhWrpNV3+Gnx9ce4si8EdVded/1V5rreParDE+Q/mBGl+vb3YYA6uis1"
      "zpQXSxoVTp1prAYAAABkeyJvcmlnaW4iOiAiaHR0cHM6Ly92YWxpZC5leGFtcGxlLmNvbTo0"
      "NDMiLCAiZmVhdHVyZSI6ICJGcm9idWxhdGVEZXByZWNhdGlvbiIsICJleHBpcnkiOiAyMTAw"
      "MDAwMDAwfQ==");
  // Token for Feature3 which expired 2001-09-09.
  // generate_token.py valid.example.com FrobulateThirdParty
  // --expire-timestamp=1000000000
  const std::string kFeature3ExpiredToken(
      "A4qtahM+1dC9dllCTPmjAHG8WJpDIcJuhYRM+lwfpd+7OBYQntbKpi1RXMNdDSldi974UrYW"
      "5gEr+86Z9I+9BwQAAABjeyJvcmlnaW4iOiAiaHR0cHM6Ly92YWxpZC5leGFtcGxlLmNvbTo0"
      "NDMiLCAiZmVhdHVyZSI6ICJGcm9idWxhdGVUaGlyZFBhcnR5IiwgImV4cGlyeSI6IDEwMDAw"
      "MDAwMDB9");
  response_head.headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
  response_head.headers->AddHeader(kOriginTrial, kFeature1Token);
  response_head.headers->AddHeader(kOriginTrial, kFeature2Token1);
  response_head.headers->AddHeader(kOriginTrial, kFeature2Token2);
  response_head.headers->AddHeader(kOriginTrial, kFeature3ExpiredToken);
  version->SetMainScriptResponse(
      std::make_unique<ServiceWorkerVersion::MainScriptResponse>(
          response_head));
  ASSERT_TRUE(version->origin_trial_tokens());
  const blink::TrialTokenValidator::FeatureToTokensMap& tokens =
      *version->origin_trial_tokens();
  ASSERT_EQ(2UL, tokens.size());
  ASSERT_EQ(1UL, tokens.at(kFeature1Name).size());
  EXPECT_EQ(kFeature1Token, tokens.at(kFeature1Name)[0]);
  ASSERT_EQ(2UL, tokens.at(kFeature2Name).size());
  EXPECT_EQ(kFeature2Token1, tokens.at(kFeature2Name)[0]);
  EXPECT_EQ(kFeature2Token2, tokens.at(kFeature2Name)[1]);

  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
  records.push_back(storage::mojom::ServiceWorkerResourceRecord::New(
      1, kScript, base::ByteSize(100), /*sha256_checksum=*/""));
  version->script_cache_map()->SetResources(records);
  version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);
  version->SetStatus(ServiceWorkerVersion::INSTALLED);
  registration->SetActiveVersion(version);

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            StoreRegistration(registration, version));
  // Simulate browser shutdown and restart.
  registration = nullptr;
  version = nullptr;
  SimulateRestart();

  scoped_refptr<ServiceWorkerRegistration> found_registration;
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            FindRegistrationForClientUrl(kScope, kKey, found_registration));
  ASSERT_TRUE(found_registration->active_version());
  const blink::TrialTokenValidator::FeatureToTokensMap& found_tokens =
      *found_registration->active_version()->origin_trial_tokens();
  ASSERT_EQ(2UL, found_tokens.size());
  ASSERT_EQ(1UL, found_tokens.at(kFeature1Name).size());
  EXPECT_EQ(kFeature1Token, found_tokens.at(kFeature1Name)[0]);
  ASSERT_EQ(2UL, found_tokens.at(kFeature2Name).size());
  EXPECT_EQ(kFeature2Token1, found_tokens.at(kFeature2Name)[0]);
  EXPECT_EQ(kFeature2Token2, found_tokens.at(kFeature2Name)[1]);
}

class ServiceWorkerRegistryResourceTest : public ServiceWorkerRegistryTest {
 public:
  void SetUp() override {
    ServiceWorkerRegistryTest::SetUp();

    scope_ = GURL("http://www.test.not/scope/");
    key_ = blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_));
    script_ = GURL("http://www.test.not/script.js");
    import_ = GURL("http://www.test.not/import.js");
    document_url_ = GURL("http://www.test.not/scope/document.html");
    resource_id1_ = GetNewResourceIdSync(storage_control());
    resource_id2_ = GetNewResourceIdSync(storage_control());
    resource_id1_size_ = base::ByteSize(239193);
    resource_id2_size_ = base::ByteSize(59923);

    // Cons up a new registration+version with two script resources.
    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = scope_;
    registration_ =
        CreateNewServiceWorkerRegistration(registry(), options, key_);
    scoped_refptr<ServiceWorkerVersion> version = CreateNewServiceWorkerVersion(
        registry(), registration_.get(), script_, options.type);
    version->set_fetch_handler_type(
        ServiceWorkerVersion::FetchHandlerType::kNoHandler);
    version->SetStatus(ServiceWorkerVersion::INSTALLED);

    std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources;
    resources.push_back(
        CreateResourceRecord(resource_id1_, script_, resource_id1_size_));
    resources.push_back(
        CreateResourceRecord(resource_id2_, import_, resource_id2_size_));
    version->script_cache_map()->SetResources(resources);

    registration_->SetWaitingVersion(version);

    registration_id_ = registration_->id();
    version_id_ = version->version_id();

    // Add the resources ids to the uncommitted list.
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_));
    registry().StoreUncommittedResourceId(resource_id1_, key);
    registry().StoreUncommittedResourceId(resource_id2_, key);
    EnsureRemoteCallsAreExecuted();

    std::vector<int64_t> verify_ids = GetUncommittedResourceIds();
    EXPECT_EQ(2u, verify_ids.size());

    // And dump something in the disk cache for them.
    WriteBasicResponse(storage_control(), resource_id1_);
    WriteBasicResponse(storage_control(), resource_id2_);
    EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
    EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, true));

    // Storing the registration/version should take the resources ids out
    // of the uncommitted list.
    EXPECT_EQ(
        blink::ServiceWorkerStatusCode::kOk,
        StoreRegistration(registration_, registration_->waiting_version()));
    verify_ids = GetUncommittedResourceIds();
    EXPECT_TRUE(verify_ids.empty());
  }

  std::vector<int64_t> GetUncommittedResourceIds() {
    std::vector<int64_t> ids;
    base::RunLoop loop;
    storage_control()->GetUncommittedResourceIdsForTest(
        base::BindLambdaForTesting(
            [&](storage::mojom::ServiceWorkerDatabaseStatus status,
                const std::vector<int64_t>& resource_ids) {
              EXPECT_EQ(status,
                        storage::mojom::ServiceWorkerDatabaseStatus::kOk);
              ids = resource_ids;
              loop.Quit();
            }));
    loop.Run();
    return ids;
  }

 protected:
  GURL scope_;
  blink::StorageKey key_;
  GURL script_;
  GURL import_;
  GURL document_url_;
  int64_t registration_id_;
  int64_t version_id_;
  int64_t resource_id1_;
  base::ByteSize resource_id1_size_;
  int64_t resource_id2_;
  base::ByteSize resource_id2_size_;
  scoped_refptr<ServiceWorkerRegistration> registration_;
};

TEST_F(ServiceWorkerRegistryResourceTest,
       WriteMetadataWithServiceWorkerResponseMetadataWriter) {
  const char kMetadata1[] = "Test metadata";
  const char kMetadata2[] = "small";
  int64_t new_resource_id_ = GetNewResourceIdSync(storage_control());
  // Writing metadata to nonexistent resoirce ID must fail.
  EXPECT_GE(0, WriteResponseMetadata(storage_control(), new_resource_id_,
                                     kMetadata1));

  // Check metadata is written.
  EXPECT_EQ(
      static_cast<int>(strlen(kMetadata1)),
      WriteResponseMetadata(storage_control(), resource_id1_, kMetadata1));
  EXPECT_TRUE(
      VerifyResponseMetadata(storage_control(), resource_id1_, kMetadata1));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));

  // Check metadata is written and truncated.
  EXPECT_EQ(
      static_cast<int>(strlen(kMetadata2)),
      WriteResponseMetadata(storage_control(), resource_id1_, kMetadata2));
  EXPECT_TRUE(
      VerifyResponseMetadata(storage_control(), resource_id1_, kMetadata2));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));

  // Check metadata is deleted.
  EXPECT_EQ(0, WriteResponseMetadata(storage_control(), resource_id1_, ""));
  EXPECT_FALSE(VerifyResponseMetadata(storage_control(), resource_id1_, ""));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
}

TEST_F(ServiceWorkerRegistryResourceTest,
       WriteMetadataWithServiceWorkerScriptCacheMap) {
  const char kMetadata1[] = "Test metadata";
  const char kMetadata2[] = "small";
  ServiceWorkerVersion* version = registration_->waiting_version();
  EXPECT_TRUE(version);

  // Writing metadata to nonexistent URL must fail.
  EXPECT_GE(0,
            WriteMetadata(version, GURL("http://www.test.not/nonexistent.js"),
                          kMetadata1));
  // Clearing metadata of nonexistent URL must fail.
  EXPECT_GE(0,
            ClearMetadata(version, GURL("http://www.test.not/nonexistent.js")));

  // Check metadata is written.
  EXPECT_EQ(static_cast<int>(strlen(kMetadata1)),
            WriteMetadata(version, script_, kMetadata1));
  EXPECT_TRUE(
      VerifyResponseMetadata(storage_control(), resource_id1_, kMetadata1));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));

  // Check metadata is written and truncated.
  EXPECT_EQ(static_cast<int>(strlen(kMetadata2)),
            WriteMetadata(version, script_, kMetadata2));
  EXPECT_TRUE(
      VerifyResponseMetadata(storage_control(), resource_id1_, kMetadata2));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));

  // Check metadata is deleted.
  EXPECT_EQ(0, ClearMetadata(version, script_));
  EXPECT_FALSE(VerifyResponseMetadata(storage_control(), resource_id1_, ""));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
}

TEST_F(ServiceWorkerRegistryResourceTest, DeleteRegistration_NoLiveVersion) {
  // Deleting the registration should result in the resources being added to the
  // purgeable list and then doomed in the disk cache and removed from that
  // list.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration_));
  // At this point registration_->waiting_version() has a remote reference, so
  // the resources should be in the purgeable list.
  EXPECT_EQ(2u, GetPurgeableResourceIds().size());

  registration_->SetWaitingVersion(nullptr);
  loop.Run();

  // registration_->waiting_version() is cleared. The resources should be
  // purged at this point.
  EXPECT_TRUE(GetPurgeableResourceIds().empty());
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

TEST_F(ServiceWorkerRegistryResourceTest, DeleteRegistration_WaitingVersion) {
  // Deleting the registration should result in the resources being added to the
  // purgeable list and then doomed in the disk cache and removed from that
  // list.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration_));
  EXPECT_EQ(2u, GetPurgeableResourceIds().size());

  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, false));

  // Doom the version. The resources should be purged.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  registration_->waiting_version()->Doom();
  loop.Run();
  EXPECT_TRUE(GetPurgeableResourceIds().empty());

  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

TEST_F(ServiceWorkerRegistryResourceTest, DeleteRegistration_ActiveVersion) {
  // Promote the worker to active and add a controllee.
  registration_->SetActiveVersion(registration_->waiting_version());
  registration_->active_version()->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registry().UpdateToActiveState(registration_->id(), registration_->key(),
                                 base::DoNothing());
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context());
  registration_->active_version()->AddControllee(service_worker_client.get());

  // Deleting the registration should move the resources to the purgeable list
  // but keep them available.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration_));
  EXPECT_EQ(2u, GetPurgeableResourceIds().size());

  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, true));

  // Dooming the version should cause the resources to be deleted.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  registration_->active_version()->RemoveControllee(
      service_worker_client->client_uuid());
  registration_->active_version()->Doom();
  loop.Run();
  EXPECT_TRUE(GetPurgeableResourceIds().empty());

  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

TEST_F(ServiceWorkerRegistryResourceTest, UpdateRegistration) {
  // Promote the worker to active worker and add a controllee.
  registration_->SetActiveVersion(registration_->waiting_version());
  registration_->active_version()->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registry().UpdateToActiveState(registration_->id(), registration_->key(),
                                 base::DoNothing());
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context());
  registration_->active_version()->AddControllee(service_worker_client.get());

  // Make an updated registration.
  scoped_refptr<ServiceWorkerVersion> live_version =
      CreateNewServiceWorkerVersion(registry(), registration_.get(), script_,
                                    blink::mojom::ScriptType::kClassic);
  live_version->SetStatus(ServiceWorkerVersion::NEW);
  registration_->SetWaitingVersion(live_version);
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
  records.push_back(CreateResourceRecord(10, live_version->script_url(),
                                         base::ByteSize(100)));
  live_version->script_cache_map()->SetResources(records);
  live_version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);

  // Writing the registration should move the old version's resources to the
  // purgeable list but keep them available.
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      StoreRegistration(registration_.get(), registration_->waiting_version()));
  EXPECT_EQ(2u, GetPurgeableResourceIds().size());
  EXPECT_TRUE(GetPurgingResources().empty());

  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, false));

  // Remove the controllee to allow the new version to become active, making the
  // old version redundant.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  scoped_refptr<ServiceWorkerVersion> old_version(
      registration_->active_version());
  old_version->RemoveControllee(service_worker_client->client_uuid());
  registration_->ActivateWaitingVersionWhenReady();
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, old_version->status());

  // Its resources should be purged.
  loop.Run();
  EXPECT_TRUE(GetPurgeableResourceIds().empty());
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

TEST_F(ServiceWorkerRegistryResourceTest, UpdateRegistration_NoLiveVersion) {
  // Promote the worker to active worker and add a controllee.
  registration_->SetActiveVersion(registration_->waiting_version());
  registry().UpdateToActiveState(registration_->id(), registration_->key(),
                                 base::DoNothing());

  // Make an updated registration.
  scoped_refptr<ServiceWorkerVersion> live_version =
      CreateNewServiceWorkerVersion(registry(), registration_.get(), script_,
                                    blink::mojom::ScriptType::kClassic);
  live_version->SetStatus(ServiceWorkerVersion::NEW);
  registration_->SetWaitingVersion(live_version);
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> records;
  records.push_back(CreateResourceRecord(10, live_version->script_url(),
                                         base::ByteSize(100)));
  live_version->script_cache_map()->SetResources(records);
  live_version->set_fetch_handler_type(
      ServiceWorkerVersion::FetchHandlerType::kNotSkippable);

  // Writing the registration should purge the old version's resources,
  // since it's not live.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  EXPECT_EQ(
      blink::ServiceWorkerStatusCode::kOk,
      StoreRegistration(registration_.get(), registration_->waiting_version()));
  EXPECT_EQ(2u, GetPurgeableResourceIds().size());

  // Destroy the active version.
  registration_->UnsetVersion(registration_->active_version());

  // The resources should be purged.
  loop.Run();
  EXPECT_TRUE(GetPurgeableResourceIds().empty());
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

TEST_F(ServiceWorkerRegistryResourceTest, CleanupOnRestart) {
  // Promote the worker to active and add a controllee.
  registration_->SetActiveVersion(registration_->waiting_version());
  registration_->active_version()->SetStatus(ServiceWorkerVersion::ACTIVATED);
  registration_->SetWaitingVersion(nullptr);
  registry().UpdateToActiveState(registration_->id(), registration_->key(),
                                 base::DoNothing());
  ScopedServiceWorkerClient service_worker_client =
      CreateServiceWorkerClient(context());
  registration_->active_version()->AddControllee(service_worker_client.get());

  // Deleting the registration should move the resources to the purgeable list
  // but keep them available.
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            DeleteRegistration(registration_));
  std::vector<int64_t> verify_ids = GetPurgeableResourceIds();
  EXPECT_EQ(2u, verify_ids.size());

  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, true));

  // Also add an uncommitted resource.
  int64_t kStaleUncommittedResourceId = GetNewResourceIdSync(storage_control());
  registry().StoreUncommittedResourceId(kStaleUncommittedResourceId,
                                        registration_->key());
  EnsureRemoteCallsAreExecuted();
  verify_ids = GetUncommittedResourceIds();
  EXPECT_EQ(1u, verify_ids.size());
  WriteBasicResponse(storage_control(), kStaleUncommittedResourceId);
  EXPECT_TRUE(VerifyBasicResponse(storage_control(),
                                  kStaleUncommittedResourceId, true));

  // Simulate browser shutdown. The purgeable and uncommitted resources are now
  // stale.
  SimulateRestart();

  // Store a new uncommitted resource. This triggers stale resource cleanup.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  int64_t kNewResourceId = GetNewResourceIdSync(storage_control());
  WriteBasicResponse(storage_control(), kNewResourceId);
  registry().StoreUncommittedResourceId(kNewResourceId, registration_->key());
  loop.Run();

  // The stale resources should be purged, but the new resource should persist.
  verify_ids = GetUncommittedResourceIds();
  ASSERT_EQ(1u, verify_ids.size());
  EXPECT_EQ(kNewResourceId, *verify_ids.begin());

  verify_ids = GetPurgeableResourceIds();
  EXPECT_TRUE(verify_ids.empty());
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
  EXPECT_FALSE(VerifyBasicResponse(storage_control(),
                                   kStaleUncommittedResourceId, false));
  EXPECT_TRUE(VerifyBasicResponse(storage_control(), kNewResourceId, true));
}

// Tests resource purging with storage service restarts.
TEST_F(ServiceWorkerRegistryResourceTest, Restart_LiveVersion) {
  // Precondition: One registration with two resources is stored. There is a
  // waiting version associated with the registration.

  // Restarting should not schedule resource purging.
  helper()->SimulateStorageRestartForTesting();
  storage_control().FlushForTesting();

  ASSERT_EQ(GetPurgeableResourceIds().size(), 0u);
  ASSERT_EQ(GetPurgingResources().size(), 0u);

  // Delete the registration. The resources should be on the purgeable list but
  // should not be purged yet.
  ASSERT_EQ(DeleteRegistration(registration_),
            blink::ServiceWorkerStatusCode::kOk);

  EXPECT_THAT(GetPurgeableResourceIds(), testing::UnorderedElementsAreArray(
                                             {resource_id1_, resource_id2_}));
  EXPECT_TRUE(GetPurgingResources().empty());
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, true));

  // Restarting should not change the situation.
  helper()->SimulateStorageRestartForTesting();
  storage_control().FlushForTesting();

  EXPECT_THAT(GetPurgeableResourceIds(), testing::UnorderedElementsAreArray(
                                             {resource_id1_, resource_id2_}));
  EXPECT_TRUE(GetPurgingResources().empty());
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), resource_id1_, true));
  ASSERT_TRUE(VerifyBasicResponse(storage_control(), resource_id2_, true));

  // Doom the version. The resources should be purged.
  base::RunLoop loop;
  storage_control()->SetPurgingCompleteCallbackForTest(loop.QuitClosure());
  registration_->waiting_version()->Doom();
  loop.Run();

  ASSERT_EQ(GetPurgeableResourceIds().size(), 0u);
  ASSERT_EQ(GetPurgingResources().size(), 0u);
  ASSERT_FALSE(VerifyBasicResponse(storage_control(), resource_id1_, false));
  ASSERT_FALSE(VerifyBasicResponse(storage_control(), resource_id2_, false));
}

// Tests that StoreUncommittedResourceId() and DoomUncommittedResource() are
// automatically retried after storage restarts.
TEST_F(ServiceWorkerRegistryResourceTest, RetryInflightCalls_Resources) {
  const int64_t kResourceId = GetNewResourceIdSync(storage_control());

  registry().StoreUncommittedResourceId(kResourceId, registration_->key());
  EXPECT_EQ(inflight_call_count(), 1U);

  helper()->SimulateStorageRestartForTesting();
  EnsureRemoteCallsAreExecuted();

  EXPECT_EQ(inflight_call_count(), 0U);
  EXPECT_THAT(GetUncommittedResourceIds(),
              testing::UnorderedElementsAreArray({kResourceId}));

  registry().DoomUncommittedResource(kResourceId);
  EXPECT_EQ(inflight_call_count(), 1U);

  helper()->SimulateStorageRestartForTesting();
  EnsureRemoteCallsAreExecuted();

  EXPECT_EQ(inflight_call_count(), 0U);
  EXPECT_EQ(GetUncommittedResourceIds().size(), 0U);
}

}  // namespace content
