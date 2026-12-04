// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/repeating_test_future.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/web_package/mojom/web_bundle_parser.mojom.h"
#include "components/web_package/signed_web_bundles/ed25519_public_key.h"
#include "components/web_package/signed_web_bundles/signed_web_bundle_id.h"
#include "components/web_package/signed_web_bundles/signed_web_bundle_integrity_block.h"
#include "components/web_package/test_support/mock_web_bundle_parser_factory.h"
#include "components/web_package/test_support/signed_web_bundles/key_pair.h"
#include "components/web_package/test_support/signed_web_bundles/signature_verifier_test_utils.h"
#include "components/webapps/isolated_web_apps/error/uma_logging.h"
#include "components/webapps/isolated_web_apps/error/unusable_swbn_file_error.h"
#include "components/webapps/isolated_web_apps/identity/iwa_identity_validator.h"
#include "components/webapps/isolated_web_apps/reading/response_reader.h"
#include "components/webapps/isolated_web_apps/reading/response_reader_factory.h"
#include "components/webapps/isolated_web_apps/reading/response_reader_registry.h"
#include "components/webapps/isolated_web_apps/reading/signed_web_bundle_reader.h"
#include "components/webapps/isolated_web_apps/reading/validator.h"
#include "components/webapps/isolated_web_apps/test_support/fake_iwa_runtime_data_provider.h"
#include "components/webapps/isolated_web_apps/test_support/signed_web_bundle_utils.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#include "components/webapps/isolated_web_apps/test_support/test_iwa_client.h"
#include "components/webapps/isolated_web_apps/test_support/test_signed_web_bundle_builder.h"
#include "components/webapps/isolated_web_apps/types/iwa_origin.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_constants.h"

namespace web_app {

namespace {

using base::test::ErrorIs;
using base::test::HasValue;
using base::test::RunOnceCallback;
using testing::_;
using testing::AllOf;
using testing::ElementsAre;
using testing::Field;
using testing::HasSubstr;
using testing::Return;

using ReadResponseError = IsolatedWebAppReaderRegistry::ReadResponseError;
using VerifierError = web_package::SignedWebBundleSignatureVerifier::Error;

constexpr uint8_t kEd25519PublicKey[32] = {0, 0, 0, 0, 2, 2, 2, 0, 0, 0, 0,
                                           0, 0, 0, 0, 2, 0, 2, 0, 0, 0, 0,
                                           0, 0, 0, 0, 2, 2, 2, 0, 0, 0};

constexpr uint8_t kEd25519Signature[64] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 7, 7, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0, 7, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 7, 7, 0, 0};

class CloseObservingResponseReader : public IsolatedWebAppResponseReader {
 public:
  CloseObservingResponseReader(
      std::unique_ptr<IsolatedWebAppResponseReader> inner,
      base::OnceClosure on_closed)
      : inner_(std::move(inner)), on_closed_(std::move(on_closed)) {}

  web_package::SignedWebBundleIntegrityBlock GetIntegrityBlock() override {
    return inner_->GetIntegrityBlock();
  }

  void ReadResponse(const network::ResourceRequest& resource_request,
                    ReadResponseCallback callback) override {
    inner_->ReadResponse(resource_request, std::move(callback));
  }

  void Close(base::OnceClosure callback) override {
    inner_->Close(std::move(callback).Then(std::move(on_closed_)));
  }

 private:
  std::unique_ptr<IsolatedWebAppResponseReader> inner_;
  base::OnceClosure on_closed_;
};

class CallbackInterceptingReaderFactory
    : public IsolatedWebAppResponseReaderFactory {
 public:
  CallbackInterceptingReaderFactory(content::BrowserContext* context,
                                    base::RepeatingClosure before_callback,
                                    base::OnceClosure on_reader_closed)
      : IsolatedWebAppResponseReaderFactory(context),
        before_callback_(std::move(before_callback)),
        on_reader_closed_(std::move(on_reader_closed)) {}

  void CreateResponseReader(const base::FilePath& web_bundle_path,
                            const web_package::SignedWebBundleId& web_bundle_id,
                            bool verify_signatures,
                            Callback callback) override {
    IsolatedWebAppResponseReaderFactory::CreateResponseReader(
        web_bundle_path, web_bundle_id, verify_signatures,
        base::BindOnce(
            [](base::RepeatingClosure before_callback,
               base::OnceClosure on_reader_closed, Callback callback,
               base::expected<std::unique_ptr<IsolatedWebAppResponseReader>,
                              UnusableSwbnFileError> result) {
              before_callback.Run();
              if (result.has_value() && on_reader_closed) {
                result = std::make_unique<CloseObservingResponseReader>(
                    std::move(*result), std::move(on_reader_closed));
              }
              std::move(callback).Run(std::move(result));
            },
            before_callback_, std::move(on_reader_closed_),
            std::move(callback)));
  }

 private:
  base::RepeatingClosure before_callback_;
  base::OnceClosure on_reader_closed_;
};

class FakeResponseReader : public IsolatedWebAppResponseReader {
 public:
  explicit FakeResponseReader(
      web_package::SignedWebBundleIntegrityBlock integrity_block)
      : integrity_block_(std::move(integrity_block)) {}

  web_package::SignedWebBundleIntegrityBlock GetIntegrityBlock() override {
    return integrity_block_;
  }

  void ReadResponse(const network::ResourceRequest& resource_request,
                    ReadResponseCallback callback) override {
    auto head = web_package::mojom::BundleResponse::New();
    head->response_code = 200;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       Response(std::move(head), /*reader=*/nullptr)));
  }

  void Close(base::OnceClosure callback) override { std::move(callback).Run(); }

 private:
  web_package::SignedWebBundleIntegrityBlock integrity_block_;
};

class ManualResponseReaderFactory : public IsolatedWebAppResponseReaderFactory {
 public:
  explicit ManualResponseReaderFactory(content::BrowserContext* context)
      : IsolatedWebAppResponseReaderFactory(context) {}

  void CreateResponseReader(const base::FilePath& web_bundle_path,
                            const web_package::SignedWebBundleId& web_bundle_id,
                            bool verify_signatures,
                            Callback callback) override {
    auto [it, inserted] =
        pending_callbacks_.emplace(web_bundle_path, std::move(callback));
    EXPECT_TRUE(inserted);
  }

  bool HasPendingCallback(const base::FilePath& web_bundle_path) const {
    return pending_callbacks_.contains(web_bundle_path);
  }

  void Complete(const base::FilePath& web_bundle_path,
                base::expected<std::unique_ptr<IsolatedWebAppResponseReader>,
                               UnusableSwbnFileError> result) {
    auto it = pending_callbacks_.find(web_bundle_path);
    ASSERT_NE(it, pending_callbacks_.end());
    Callback callback = std::move(it->second);
    pending_callbacks_.erase(it);
    std::move(callback).Run(std::move(result));
  }

 private:
  base::flat_map<base::FilePath, Callback> pending_callbacks_;
};

}  // namespace

using ReadResult =
    base::expected<IsolatedWebAppResponseReader::Response, ReadResponseError>;

class IsolatedWebAppReaderRegistryTest : public ::testing::Test {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(features::kIsolatedWebApps);
    IwaIdentityValidator::CreateSingleton();

    browser_context_ = std::make_unique<content::TestBrowserContext>();

    parser_factory_ = std::make_unique<web_package::MockWebBundleParserFactory>(
        on_create_parser_future_.GetCallback());

    response_ = web_package::mojom::BundleResponse::New();
    response_->response_code = 200;
    response_->payload_offset = 0;
    response_->payload_length = sizeof(kResponseBody) - 1;

    base::flat_map<GURL, web_package::mojom::BundleResponseLocationPtr>
        requests;
    requests.insert(
        {kUrl, web_package::mojom::BundleResponseLocation::New(
                   response_->payload_offset, response_->payload_length)});

    metadata_ = web_package::mojom::BundleMetadata::New();
    metadata_->requests = std::move(requests);

    auto signature_info_ed25519 =
        web_package::mojom::SignatureInfoEd25519::New();
    signature_info_ed25519->public_key =
        web_package::Ed25519PublicKey::Create(base::span(kEd25519PublicKey));
    signature_info_ed25519->signature =
        web_package::Ed25519Signature::Create(base::span(kEd25519Signature));

    web_package::mojom::BundleIntegrityBlockSignatureStackEntryPtr
        signature_stack_entry =
            web_package::mojom::BundleIntegrityBlockSignatureStackEntry::New();
    signature_stack_entry->signature_info =
        web_package::mojom::SignatureInfo::NewEd25519(
            std::move(signature_info_ed25519));

    std::vector<web_package::mojom::BundleIntegrityBlockSignatureStackEntryPtr>
        signature_stack;
    signature_stack.push_back(std::move(signature_stack_entry));

    integrity_block_ = web_package::mojom::BundleIntegrityBlock::New();
    integrity_block_->size = 42;
    integrity_block_->signature_stack = std::move(signature_stack);
    integrity_block_->attributes =
        web_package::test::GetAttributesForSignedWebBundleId(kWebBundleId.id());

    registry_ = std::make_unique<IsolatedWebAppReaderRegistry>(
        browser_context_.get(),
        std::make_unique<IsolatedWebAppResponseReaderFactory>(
            browser_context_.get()));

    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
    EXPECT_TRUE(
        CreateTemporaryFileInDir(temp_dir_.GetPath(), &web_bundle_path_));
    EXPECT_TRUE(base::WriteFile(web_bundle_path_, kResponseBody));
  }

  void TearDown() override {
    registry_.reset();
    browser_context_.reset();
  }

  void FulfillIntegrityBlock() {
    parser_factory_->RunIntegrityBlockCallback(integrity_block_->Clone());
  }

  void FulfillMetadata() {
    parser_factory_->RunMetadataCallback(integrity_block_->size,
                                         metadata_->Clone());
  }

  void FulfillResponse(const network::ResourceRequest& resource_request) {
    parser_factory_->RunResponseCallback(
        web_package::mojom::BundleResponseLocation::New(
            response_->payload_offset, response_->payload_length),
        response_->Clone());
  }

  ReadResult ReadAndFulfillResponse() {
    network::ResourceRequest resource_request;
    resource_request.url = kUrl;
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());
    FulfillIntegrityBlock();
    FulfillMetadata();
    FulfillResponse(resource_request);
    return read_response_future.Take();
  }

  void BindParserFactory(
      mojo::PendingReceiver<web_package::mojom::WebBundleParserFactory>
          receiver) {
    parser_factory_->AddReceiver(std::move(receiver));
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  base::FilePath web_bundle_path_;
  base::test::RepeatingTestFuture<std::optional<GURL>> on_create_parser_future_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;

  const web_package::SignedWebBundleId kWebBundleId =
      *web_package::SignedWebBundleId::Create(
          "aaaaaaacaibaaaaaaaaaaaaaaiaaeaaaaaaaaaaaaabaeaqaaaaaaaic");
  const GURL kUrl = GURL("isolated-app://" + kWebBundleId.id());

  constexpr static char kResponseBody[] = "test";

  constexpr static char kInvalidIsolatedWebAppUrl[] = "isolated-app://foo/";

  std::unique_ptr<IsolatedWebAppReaderRegistry> registry_;
  std::unique_ptr<web_package::MockWebBundleParserFactory> parser_factory_;
  base::AutoReset<SignedWebBundleReader::WebBundleParserFactoryBinder>
      reset_parser_factory_binder_ =
          SignedWebBundleReader::SetWebBundleParserFactoryBinderForTesting(
              base::BindRepeating(
                  &IsolatedWebAppReaderRegistryTest::BindParserFactory,
                  base::Unretained(this)));
  web_package::mojom::BundleIntegrityBlockPtr integrity_block_;
  web_package::mojom::BundleMetadataPtr metadata_;
  web_package::mojom::BundleResponsePtr response_;
  testing::StrictMock<web_package::test::MockSignatureVerifier>
      signature_verifier_;
  base::AutoReset<web_package::SignedWebBundleSignatureVerifier*>
      reset_signature_verifier_ =
          web_app::SignedWebBundleReader::SetSignatureVerifierForTesting(
              &signature_verifier_);
  test::TestIwaClient iwa_client_;
};

TEST_F(IsolatedWebAppReaderRegistryTest, TestSingleRequest) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();
  FulfillResponse(resource_request);

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                       read_response_future.Take());
  EXPECT_EQ(response.head()->response_code, 200);

  EXPECT_EQ(IwaOrigin(kWebBundleId).origin().GetURL(),
            on_create_parser_future_.Take());

  histogram_tester.ExpectBucketCount(
      ToSuccessHistogramName("WebApp.Isolated.SwbnFileUsability"),
      /*success*/ 1, 1);

  std::string response_body = ReadAndFulfillResponseBody(
      response.head()->payload_length,
      base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                     base::Unretained(&response)));
  EXPECT_EQ(kResponseBody, response_body);
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       ReadResponseWhenBundleIsNoLongerTrusted) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  {
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());

    FulfillIntegrityBlock();
    FulfillMetadata();
    FulfillResponse(resource_request);

    EXPECT_THAT(read_response_future.Take(), HasValue());
  }
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       TestSingleRequestWithQueryAndFragment) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  network::ResourceRequest resource_request;
  resource_request.url = kUrl.Resolve("/?bar=baz#foo");

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();
  FulfillResponse(resource_request);

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                       read_response_future.Take());
  EXPECT_EQ(response.head()->response_code, 200);

  std::string response_body = ReadAndFulfillResponseBody(
      response.head()->payload_length,
      base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                     base::Unretained(&response)));
  EXPECT_EQ(kResponseBody, response_body);
}

TEST_F(IsolatedWebAppReaderRegistryTest, TestMixedDevModeAndProdModeRequests) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  // First, simulate a successful parsing of the integrity block, and read a
  // response.
  {
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());
    FulfillIntegrityBlock();
    FulfillMetadata();
    FulfillResponse(resource_request);
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future.Take());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  {
    // A request to the already opened bundle should still succeed.
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());
    FulfillResponse(resource_request);
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future.Take());
    EXPECT_EQ(response.head()->response_code, 200);
  }
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       TestReadingResponseAfterSignedWebBundleReaderIsDeleted) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();
  FulfillResponse(resource_request);

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                       read_response_future.Take());
  EXPECT_EQ(response.head()->response_code, 200);

  // Delete the registry so that the `SignedWebBundleReader`, which `response`
  // holds onto weakly, is deleted, which should make `response.ReadBody()`
  // fail with `net::ERR_FAILED`.
  registry_.reset();

  base::test::TestFuture<net::Error> error_future;
  ReadResponseBody(
      response.head()->payload_length,
      base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                     base::Unretained(&response)),
      error_future.GetCallback());
  EXPECT_EQ(net::ERR_FAILED, error_future.Take());
}

TEST_F(IsolatedWebAppReaderRegistryTest, TestRequestToNonExistingResponse) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = GURL(kUrl.spec() + "foo");

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type,
                ReadResponseError::Type::kResponseNotFound),
          Field(
              &ReadResponseError::message,
              "Failed to read response from Signed Web Bundle: The Web Bundle "
              "does not contain a response for the provided URL: "
              "isolated-app://"
              "aaaaaaacaibaaaaaaaaaaaaaaiaaeaaaaaaaaaaaaabaeaqaaaaaaaic/"
              "foo"))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.ReadResponseHead"),
      IsolatedWebAppReaderRegistry::ReadResponseHeadError::
          kResponseNotFoundError,
      1);
}

TEST_F(IsolatedWebAppReaderRegistryTest, TestSignedWebBundleReaderLifetime) {
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

// signatures only verified once per session even for multiple calls
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  // Verify that the cache cleanup timer has not yet started.
  EXPECT_FALSE(registry_->IsCleanupTimerRunningForTesting());

  {
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());

    // `SignedWebBundleReader`s should not be evicted from the cache while they
    // are still parsing integrity block and metadata, thus the following two
    // calls to fast forward time should not have any effect.
    task_environment_.FastForwardBy(base::Hours(1));

    FulfillIntegrityBlock();

    task_environment_.FastForwardBy(base::Hours(1));

    FulfillMetadata();
    FulfillResponse(resource_request);

    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future.Take());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  // Verify that the cache cleanup timer has started.
  EXPECT_TRUE(registry_->IsCleanupTimerRunningForTesting());

  {
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());

    // Notably, no `FulfillIntegrityBlock` or `FulfillMetadata` here, since the
    // `SignedWebBundleReader` should still be cached.
    FulfillResponse(resource_request);

    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future.Take());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  // Verify that the cache cleanup timer is still running.
  EXPECT_TRUE(registry_->IsCleanupTimerRunningForTesting());

  // After some time has passed, the `SignedWebBundleReader` should be evicted
  // from the cache.
  task_environment_.FastForwardBy(base::Hours(1));

  // Verify that the cache cleanup timer has stopped, given that the cache is
  // now empty again.
  EXPECT_FALSE(registry_->IsCleanupTimerRunningForTesting());

  {
    base::test::TestFuture<ReadResult> read_response_future;
    registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                            read_response_future.GetCallback());

    // Since the SignedWebBundleReader has been evicted from cache, integrity
    // block and metadata have to be read again.
    FulfillIntegrityBlock();
    FulfillMetadata();
    FulfillResponse(resource_request);

    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future.Take());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  // Verify that the cache cleanup timer has started again.
  EXPECT_TRUE(registry_->IsCleanupTimerRunningForTesting());
}

class IsolatedWebAppReaderRegistryIntegrityBlockParserErrorTest
    : public IsolatedWebAppReaderRegistryTest,
      public ::testing::WithParamInterface<
          std::pair<web_package::mojom::BundleParseErrorType,
                    UnusableSwbnFileError::Error>> {};

TEST_P(IsolatedWebAppReaderRegistryIntegrityBlockParserErrorTest,
       TestIntegrityBlockParserError) {
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  auto error = web_package::mojom::BundleIntegrityBlockParseError::New();
  error->type = GetParam().first;
  error->message = "test error";
  parser_factory_->RunIntegrityBlockCallback(nullptr, std::move(error));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                "Failed to parse integrity block: test error"))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.SwbnFileUsability"),
      GetParam().second, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsolatedWebAppReaderRegistryIntegrityBlockParserErrorTest,
    ::testing::Values(
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kParserInternalError,
            UnusableSwbnFileError::Error::kIntegrityBlockParserInternalError),
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kVersionError,
            UnusableSwbnFileError::Error::kIntegrityBlockParserVersionError),
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kFormatError,
            UnusableSwbnFileError::Error::kIntegrityBlockParserFormatError)));

TEST_F(IsolatedWebAppReaderRegistryTest, TestInvalidIntegrityBlockContents) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  auto integrity_block = integrity_block_->Clone();
  // Simulate a failed validation by returning a different ID.
  integrity_block->attributes =
      web_package::test::GetAttributesForSignedWebBundleId(
          web_package::test::GetDefaultEcdsaP256WebBundleId().id());
  parser_factory_->RunIntegrityBlockCallback(std::move(integrity_block));
  FulfillMetadata();

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                testing::HasSubstr("Failed to validate integrity block")))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.SwbnFileUsability"),
      UnusableSwbnFileError::Error::kIntegrityBlockValidationError, 1);
}

class IsolatedWebAppReaderRegistrySignatureVerificationErrorTest
    : public IsolatedWebAppReaderRegistryTest,
      public ::testing::WithParamInterface<VerifierError> {};

TEST_P(IsolatedWebAppReaderRegistrySignatureVerificationErrorTest,
       SignatureVerificationError) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::unexpected(GetParam())));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, signatures are only verified at installation-time, thus the
  // `web_package::test::FakeSignatureVerifier` set up above will never be
  // called.
  FulfillMetadata();
  FulfillResponse(resource_request);

  EXPECT_THAT(read_response_future.Take(), HasValue());

  histogram_tester.ExpectBucketCount(
      ToSuccessHistogramName("WebApp.Isolated.SwbnFileUsability"),
      /*success*/ 1, 1);
#else
  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                base::StringPrintf("Failed to verify signatures: %s",
                                   GetParam().message.c_str())))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.SwbnFileUsability"),
      UnusableSwbnFileError::Error::kSignatureVerificationError, 1);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsolatedWebAppReaderRegistrySignatureVerificationErrorTest,
    ::testing::Values(VerifierError::ForInternalError("internal error"),
                      VerifierError::ForInvalidSignature("invalid signature")));

class IsolatedWebAppReaderRegistryMetadataParserErrorTest
    : public IsolatedWebAppReaderRegistryTest,
      public ::testing::WithParamInterface<
          std::pair<web_package::mojom::BundleParseErrorType,
                    UnusableSwbnFileError::Error>> {};

TEST_P(IsolatedWebAppReaderRegistryMetadataParserErrorTest,
       TestMetadataParserError) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  auto error = web_package::mojom::BundleMetadataParseError::New();
  error->message = "test error";
  error->type = GetParam().first;
  parser_factory_->RunMetadataCallback(integrity_block_->size, nullptr,
                                       std::move(error));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(result,
              ErrorIs(AllOf(Field(&ReadResponseError::type,
                                  ReadResponseError::Type::kOtherError),
                            Field(&ReadResponseError::message,
                                  "Failed to parse metadata: test error"))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.SwbnFileUsability"),
      GetParam().second, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsolatedWebAppReaderRegistryMetadataParserErrorTest,
    ::testing::Values(
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kParserInternalError,
            UnusableSwbnFileError::Error::kMetadataParserInternalError),
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kVersionError,
            UnusableSwbnFileError::Error::kMetadataParserVersionError),
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kFormatError,
            UnusableSwbnFileError::Error::kMetadataParserFormatError)));

TEST_F(IsolatedWebAppReaderRegistryTest, TestInvalidMetadataPrimaryUrl) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  auto metadata = metadata_->Clone();
  metadata->primary_url = kUrl;
  parser_factory_->RunMetadataCallback(integrity_block_->size,
                                       std::move(metadata));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                base::StringPrintf(
                    "Failed to validate metadata: Primary URL must "
                    "not be present, but was %s",
                    kUrl.spec().c_str())))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.SwbnFileUsability"),
      UnusableSwbnFileError::Error::kMetadataValidationError, 1);
}

TEST_F(IsolatedWebAppReaderRegistryTest, TestInvalidMetadataInvalidExchange) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  auto metadata = metadata_->Clone();
  metadata->requests.insert_or_assign(
      GURL(kInvalidIsolatedWebAppUrl),
      web_package::mojom::BundleResponseLocation::New());
  parser_factory_->RunMetadataCallback(integrity_block_->size,
                                       std::move(metadata));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                HasSubstr(
                    "Failed to validate metadata: The URL of an exchange is "
                    "invalid")))));
}

class IsolatedWebAppReaderRegistryResponseHeadParserErrorTest
    : public IsolatedWebAppReaderRegistryTest,
      public ::testing::WithParamInterface<
          std::pair<web_package::mojom::BundleParseErrorType,
                    IsolatedWebAppReaderRegistry::ReadResponseHeadError>> {};

TEST_P(IsolatedWebAppReaderRegistryResponseHeadParserErrorTest,
       TestResponseHeadParserError) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();

  auto error = web_package::mojom::BundleResponseParseError::New();
  error->message = "test error";
  error->type = GetParam().first;
  parser_factory_->RunResponseCallback(
      web_package::mojom::BundleResponseLocation::New(
          response_->payload_offset, response_->payload_length),
      nullptr, std::move(error));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                "Failed to parse response head: test error"))));

  histogram_tester.ExpectBucketCount(
      ToErrorHistogramName("WebApp.Isolated.ReadResponseHead"),
      GetParam().second, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsolatedWebAppReaderRegistryResponseHeadParserErrorTest,
    ::testing::Values(
        std::make_pair(
            web_package::mojom::BundleParseErrorType::kParserInternalError,
            IsolatedWebAppReaderRegistry::ReadResponseHeadError::
                kResponseHeadParserInternalError),
        std::make_pair(web_package::mojom::BundleParseErrorType::kFormatError,
                       IsolatedWebAppReaderRegistry::ReadResponseHeadError::
                           kResponseHeadParserFormatError)));

TEST_F(IsolatedWebAppReaderRegistryTest, TestConcurrentRequests) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  using ReaderCacheState = IsolatedWebAppReaderRegistry::ReaderCacheState;
  base::HistogramTester histogram_tester;

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  // Simulate two simultaneous requests for the same web bundle
  base::test::TestFuture<ReadResult> read_response_future_1;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future_1.GetCallback());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "WebApp.Isolated.ResponseReaderCacheState"),
              ElementsAre(base::Bucket(ReaderCacheState::kNotCached, 1)));

  base::test::TestFuture<ReadResult> read_response_future_2;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future_2.GetCallback());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "WebApp.Isolated.ResponseReaderCacheState"),
              ElementsAre(base::Bucket(ReaderCacheState::kNotCached, 1),
                          base::Bucket(ReaderCacheState::kCachedPending, 1)));

  FulfillIntegrityBlock();
  FulfillMetadata();
  FulfillResponse(resource_request);
  {
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future_1.Take());
    EXPECT_EQ(response.head()->response_code, 200);
    std::string response_body = ReadAndFulfillResponseBody(
        response.head()->payload_length,
        base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                       base::Unretained(&response)));
    EXPECT_EQ(kResponseBody, response_body);
  }

  FulfillResponse(resource_request);
  {
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future_2.Take());
    EXPECT_EQ(response.head()->response_code, 200);
    std::string response_body = ReadAndFulfillResponseBody(
        response.head()->payload_length,
        base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                       base::Unretained(&response)));
    EXPECT_EQ(kResponseBody, response_body);
  }

  base::test::TestFuture<ReadResult> read_response_future_3;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future_3.GetCallback());
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "WebApp.Isolated.ResponseReaderCacheState"),
              ElementsAre(base::Bucket(ReaderCacheState::kNotCached, 1),
                          base::Bucket(ReaderCacheState::kCachedReady, 1),
                          base::Bucket(ReaderCacheState::kCachedPending, 1)));

  FulfillResponse(resource_request);
  {
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         read_response_future_3.Take());
    EXPECT_EQ(response.head()->response_code, 200);
    std::string response_body = ReadAndFulfillResponseBody(
        response.head()->payload_length,
        base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                       base::Unretained(&response)));
    EXPECT_EQ(kResponseBody, response_body);
  }
}

// Check that we can close the cached reader that keeps
// the signed web bundle file opened.
TEST_F(IsolatedWebAppReaderRegistryTest, Close) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                       ReadAndFulfillResponse());
  EXPECT_EQ(response.head()->response_code, 200);

  base::test::TestFuture<void> close_future;
  registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());
  ASSERT_TRUE(close_future.Wait());

  base::test::TestFuture<net::Error> error_future;
  ReadResponseBody(
      response.head()->payload_length,
      base::BindOnce(&IsolatedWebAppResponseReader::Response::ReadBody,
                     base::Unretained(&response)),
      error_future.GetCallback());
  EXPECT_EQ(net::ERR_FAILED, error_future.Take());

  // Check that the file is closed and thus can be deleted.
  ASSERT_TRUE(base::DeleteFile(web_bundle_path_));
}

// Check the case when the close request is coming while the reader
// is being created.
TEST_F(IsolatedWebAppReaderRegistryTest, CloseOnArrival) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  base::test::TestFuture<void> close_future;
  registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(result, ErrorIs(AllOf(Field(&ReadResponseError::type,
                                          ReadResponseError::Type::kOtherError),
                                    Field(&ReadResponseError::message,
                                          "The bundle is waiting to close"))));
  ASSERT_TRUE(close_future.Wait());

  // Check that the file is closed and thus can be deleted.
  ASSERT_TRUE(base::DeleteFile(web_bundle_path_));
}

// Closing unopened signed web bundle should not cause problems.
TEST_F(IsolatedWebAppReaderRegistryTest, CloseEmpty) {
  base::test::TestFuture<void> close_future;
  registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());
  ASSERT_TRUE(close_future.Wait());
}

// Reopen of the closed file should work and re-verify signatures on
// non-ChromeOS platforms because ClearCacheForPath evicts verified_files_.
TEST_F(IsolatedWebAppReaderRegistryTest, OpenCloseOpen) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()))
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif
  // Open the signed web bundle for the first time.
  {
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         ReadAndFulfillResponse());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  // Close the file and reopen the signed web bundle without any issues.
  {
    base::test::TestFuture<void> close_future;
    registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());
    ASSERT_TRUE(close_future.Wait());

    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response new_response,
                         ReadAndFulfillResponse());
    EXPECT_EQ(new_response.head()->response_code, 200);
  }
}

TEST_F(IsolatedWebAppReaderRegistryTest, CloseMultipleTimesWhilePending) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  base::test::TestFuture<void> close_future_1;
  base::test::TestFuture<void> close_future_2;
  registry_->ClearCacheForPath(web_bundle_path_, close_future_1.GetCallback());
  registry_->ClearCacheForPath(web_bundle_path_, close_future_2.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(result, ErrorIs(AllOf(Field(&ReadResponseError::type,
                                          ReadResponseError::Type::kOtherError),
                                    Field(&ReadResponseError::message,
                                          "The bundle is waiting to close"))));
  ASSERT_TRUE(close_future_1.Wait());
  ASSERT_TRUE(close_future_2.Wait());
  ASSERT_TRUE(base::DeleteFile(web_bundle_path_));
}

TEST_F(IsolatedWebAppReaderRegistryTest, CloseWhilePendingReaderCreationError) {
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry_->ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                          read_response_future.GetCallback());

  base::test::TestFuture<void> close_future;
  registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());

  auto error = web_package::mojom::BundleIntegrityBlockParseError::New();
  error->type = web_package::mojom::BundleParseErrorType::kFormatError;
  error->message = "test error";
  parser_factory_->RunIntegrityBlockCallback(nullptr, std::move(error));

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                "Failed to parse integrity block: test error"))));
  ASSERT_TRUE(close_future.Wait());
  ASSERT_TRUE(base::DeleteFile(web_bundle_path_));
}

TEST_F(IsolatedWebAppReaderRegistryTest, CloseOnIdentityValidationError) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  FakeIwaRuntimeDataProvider runtime_data_provider;
  iwa_client_.SetRuntimeDataProvider(&runtime_data_provider);
  base::ScopedClosureRunner reset_provider(
      base::BindOnce(&test::TestIwaClient::SetRuntimeDataProvider,
                     base::Unretained(&iwa_client_), nullptr));

  base::test::TestFuture<void> reader_closed_future;
  IsolatedWebAppReaderRegistry registry(
      browser_context_.get(),
      std::make_unique<CallbackInterceptingReaderFactory>(
          browser_context_.get(), base::BindLambdaForTesting([&] {
            runtime_data_provider.Update([&](auto& update) {
              constexpr uint8_t kRotatedPublicKey[32] = {1, 2, 3, 4};
              update.AddToKeyRotations(kWebBundleId, kRotatedPublicKey);
            });
          }),
          reader_closed_future.GetCallback()));

  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_response_future;
  registry.ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                        read_response_future.GetCallback());

  FulfillIntegrityBlock();
  FulfillMetadata();

  ReadResult result = read_response_future.Take();
  EXPECT_THAT(
      result,
      ErrorIs(AllOf(
          Field(&ReadResponseError::type, ReadResponseError::Type::kOtherError),
          Field(&ReadResponseError::message,
                HasSubstr("Rotated key for Web Bundle ID")))));

  // Ensure the asynchronous reader close completes cleanly when no close
  // callback was queued on PendingState.
  ASSERT_TRUE(reader_closed_future.Wait());
  ASSERT_TRUE(base::DeleteFile(web_bundle_path_));
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       ClearCacheAfterIdleEvictionReverifiesSignatures) {
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(signature_verifier_, VerifySignatures)
      .WillOnce(RunOnceCallback<2>(base::ok()))
      .WillOnce(RunOnceCallback<2>(base::ok()));
#endif

  {
    ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                         ReadAndFulfillResponse());
    EXPECT_EQ(response.head()->response_code, 200);
  }

  // Let the idle cleanup timer evict the cached ReadyState while keeping the
  // path in `verified_files_`.
  task_environment_.FastForwardBy(base::Hours(1));

  // ClearCacheForPath hits a cache miss (completing synchronously), but must
  // still evict `verified_files_` so reopening re-verifies signatures.
  base::test::TestFuture<void> close_future;
  registry_->ClearCacheForPath(web_bundle_path_, close_future.GetCallback());
  EXPECT_TRUE(close_future.IsReady());

  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response new_response,
                       ReadAndFulfillResponse());
  EXPECT_EQ(new_response.head()->response_code, 200);
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       ReentrantCallsDuringPendingReaderCreationError) {
  auto factory =
      std::make_unique<ManualResponseReaderFactory>(browser_context_.get());
  auto* factory_ptr = factory.get();
  IsolatedWebAppReaderRegistry registry(browser_context_.get(),
                                        std::move(factory));

  const base::FilePath second_path =
      temp_dir_.GetPath().AppendASCII("second.swbn");
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<void> reentrant_close_future;
  base::test::TestFuture<ReadResult> second_read_future;
  base::test::TestFuture<ReadResult> first_read_future;
  registry.ReadResponse(
      web_bundle_path_, kWebBundleId, resource_request,
      base::BindLambdaForTesting([&](ReadResult result) {
        // Re-entering ClearCacheForPath on the same path must observe that the
        // failed entry was already erased, and inserting a new path into the
        // flat_map must not invalidate iterators/references in the caller.
        registry.ClearCacheForPath(web_bundle_path_,
                                   reentrant_close_future.GetCallback());
        registry.ReadResponse(second_path, kWebBundleId, resource_request,
                              second_read_future.GetCallback());
        first_read_future.SetValue(std::move(result));
      }));

  base::test::TestFuture<void> pending_close_future;
  registry.ClearCacheForPath(web_bundle_path_,
                             pending_close_future.GetCallback());

  factory_ptr->Complete(
      web_bundle_path_,
      base::unexpected(UnusableSwbnFileError(
          UnusableSwbnFileError::Error::kIntegrityBlockParserFormatError,
          "test error")));

  EXPECT_THAT(first_read_future.Take(), ErrorIs(_));
  EXPECT_TRUE(reentrant_close_future.IsReady());
  EXPECT_TRUE(pending_close_future.IsReady());
  EXPECT_TRUE(factory_ptr->HasPendingCallback(second_path));
}

TEST_F(IsolatedWebAppReaderRegistryTest, ReentrantReadDuringCloseOnArrival) {
  auto factory =
      std::make_unique<ManualResponseReaderFactory>(browser_context_.get());
  auto* factory_ptr = factory.get();
  IsolatedWebAppReaderRegistry registry(browser_context_.get(),
                                        std::move(factory));

  const base::FilePath second_path =
      temp_dir_.GetPath().AppendASCII("second.swbn");
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> second_read_future;
  base::test::TestFuture<ReadResult> first_read_future;
  registry.ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                        base::BindLambdaForTesting([&](ReadResult result) {
                          // Inserting a second path forces `base::flat_map`
                          // mutation while `OnResponseReaderCreated` is
                          // rejecting the first entry.
                          registry.ReadResponse(
                              second_path, kWebBundleId, resource_request,
                              second_read_future.GetCallback());
                          first_read_future.SetValue(std::move(result));
                        }));

  base::test::TestFuture<void> close_future;
  registry.ClearCacheForPath(web_bundle_path_, close_future.GetCallback());

  ASSERT_OK_AND_ASSIGN(auto integrity_block,
                       web_package::SignedWebBundleIntegrityBlock::Create(
                           integrity_block_->Clone()));
  factory_ptr->Complete(web_bundle_path_, std::make_unique<FakeResponseReader>(
                                              std::move(integrity_block)));

  EXPECT_THAT(first_read_future.Take(),
              ErrorIs(AllOf(Field(&ReadResponseError::type,
                                  ReadResponseError::Type::kOtherError),
                            Field(&ReadResponseError::message,
                                  "The bundle is waiting to close"))));
  EXPECT_TRUE(close_future.IsReady());
  EXPECT_TRUE(factory_ptr->HasPendingCallback(second_path));
}

TEST_F(IsolatedWebAppReaderRegistryTest,
       ReentrantCallsDuringSynchronousReadyClose) {
  auto factory =
      std::make_unique<ManualResponseReaderFactory>(browser_context_.get());
  auto* factory_ptr = factory.get();
  IsolatedWebAppReaderRegistry registry(browser_context_.get(),
                                        std::move(factory));

  const base::FilePath second_path =
      temp_dir_.GetPath().AppendASCII("second.swbn");
  network::ResourceRequest resource_request;
  resource_request.url = kUrl;

  base::test::TestFuture<ReadResult> read_future;
  registry.ReadResponse(web_bundle_path_, kWebBundleId, resource_request,
                        read_future.GetCallback());

  ASSERT_OK_AND_ASSIGN(auto integrity_block,
                       web_package::SignedWebBundleIntegrityBlock::Create(
                           integrity_block_->Clone()));
  factory_ptr->Complete(web_bundle_path_, std::make_unique<FakeResponseReader>(
                                              std::move(integrity_block)));
  ASSERT_OK_AND_ASSIGN(IsolatedWebAppResponseReader::Response response,
                       read_future.Take());
  EXPECT_EQ(response.head()->response_code, 200);

  base::test::TestFuture<void> nested_close_future;
  base::test::TestFuture<ReadResult> second_read_future;
  base::test::TestFuture<void> close_future;
  registry.ClearCacheForPath(
      web_bundle_path_, base::BindLambdaForTesting([&] {
        // Re-entering on the same path must not observe a ReadyState with a
        // stolen null reader, and inserting a new path must not invalidate an
        // iterator about to be erased.
        registry.ClearCacheForPath(web_bundle_path_,
                                   nested_close_future.GetCallback());
        registry.ReadResponse(second_path, kWebBundleId, resource_request,
                              second_read_future.GetCallback());
        close_future.SetValue();
      }));

  EXPECT_TRUE(close_future.IsReady());
  EXPECT_TRUE(nested_close_future.IsReady());
  EXPECT_TRUE(factory_ptr->HasPendingCallback(second_path));
}

// TODO(crbug.com/40239531): Add a test that checks the behavior when
// `SignedWebBundleReader`s for two different Web Bundle IDs are requested
// concurrently. Testing this is currently not possible, since watching for two
// `MockWebBundleParser`s being created in parallel is flaky.

}  // namespace web_app
